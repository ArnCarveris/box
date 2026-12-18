/**
 * @file pcg/program.c
 * @brief The placement program of a pcg.Area with gpu: its compiled and linked productions
 * flattened to words pcg_place.wgsl interprets, with the classes, strata and margins of its
 * places that the tile jobs are scheduled by.
 */

#include "place.h"
#include "../terrain/terrain.h"
#include "../tile_terrain/tile_terrain.h"
#include <math.h>
#include <stdio.h>

/** Kind radius of a place of class 1, twice that of class 2 */
#define BOX_PCG_CLASS_RADIUS (0.75)

/** What a compilation builds the tables of a program in */
typedef struct box_pcg_build_t {
    const ecs_world_t *world;  /**< The world */
    const box_pcg_world_t *pw; /**< The relations */
    const box_pcg_area_t *a;   /**< The area */
    const box_pcg_prod_t *prods; /**< Its productions */
    int32_t prod_count;        /**< Number of productions */
    double frame[3];           /**< Frame of the terrain */
    const TerrainPalette *palette; /**< Palette of the terrain, NULL for none */
    ecs_vec_t nodes;           /**< uint32_t words of the nodes */
    ecs_vec_t options;         /**< uint32_t words of the options */
    ecs_vec_t items;           /**< uint32_t words of the items */
    ecs_vec_t whens;           /**< uint32_t words of the conditions */
    ecs_vec_t rels;            /**< uint32_t words of the relations */
    ecs_vec_t shapes;          /**< uint32_t words of the shapes */
    ecs_vec_t points;          /**< uint32_t words of the points of the shapes */
    ecs_vec_t materials;       /**< uint32_t words of the material masks */
    ecs_vec_t grids;           /**< uint32_t words of the kind grids */
    bool *cpu;                 /**< Productions the layout runs on regions, per production */
    bool *scatter;             /**< Scatters the GPU runs on the regions of the layout, per
                                *   production */
    double tile_size;          /**< Edge of a tile of level 0 of the terrain */
    double lod_distance;       /**< Range of level 0 of the terrain */
    int32_t levels;            /**< Levels of the terrain */
    double rings[BOX_PCG_CLASSES]; /**< Largest range of the root scatters of a class */
    bool unranged[BOX_PCG_CLASSES]; /**< A root scatter of a class has no range */
    uint64_t placed;           /**< Kinds the productions the GPU runs place */
    box_pcg_gpu_t *out;        /**< The program */
} box_pcg_build_t;

/** Get the bits of a float.
 *
 * @param f The float
 * @return Its bits
 */
static uint32_t box_pcg_bits(
    float f)
{
    uint32_t result;
    ecs_os_memcpy(&result, &f, ECS_SIZEOF(uint32_t));

    return result;
}

/** Get a float of its bits.
 *
 * @param u The bits
 * @return The float
 */
static float box_pcg_float(
    uint32_t u)
{
    float result;
    ecs_os_memcpy(&result, &u, ECS_SIZEOF(float));

    return result;
}

/** Append zeroed words to a table.
 *
 * @param v The table
 * @param count Words
 * @return The first of them
 */
static uint32_t* box_pcg_words(
    ecs_vec_t *v,
    int32_t count)
{
    uint32_t *result = ecs_vec_grow_t(NULL, v, uint32_t, count);
    ecs_os_memset_n(result, 0, uint32_t, count);

    return result;
}

/** Convert meters to fixed point, rounded and clamped to int32_t.
 *
 * @param m Meters
 * @return Fixed point units
 */
static int32_t box_pcg_fixed(
    double m)
{
    double v = round(m * (double)BOX_PCG_FIXED);
    v = v < -2147483000.0 ? -2147483000.0 : v > 2147483000.0 ? 2147483000.0 : v;

    return (int32_t)v;
}

/** Write a range as low, high, fade and on, high BOX_PCG_NO_LIMIT for none.
 *
 * @param w The four words
 * @param r The range
 */
static void box_pcg_range_words(
    uint32_t *w,
    const PcgRange *r)
{
    bool on = r->min != 0 || r->max != 0 || r->fade != 0;
    w[0] = box_pcg_bits(r->min);
    w[1] = box_pcg_bits(r->max < r->min ? BOX_PCG_NO_LIMIT : r->max);
    w[2] = box_pcg_bits(r->fade);
    w[3] = on ? 1u : 0u;
}

/** Add the mask of the palette slices of materials, 0 for none.
 *
 * @param b The build
 * @param materials The materials
 * @param count Number of them
 * @return Index of the mask plus one, 0 for none
 */
static uint32_t box_pcg_material_mask(
    box_pcg_build_t *b,
    const ecs_entity_t *materials,
    int32_t count)
{
    uint32_t mask[BOX_PCG_MATERIAL_WORDS] = {0};
    int32_t i, k;
    for (i = 0; b->palette && i < BOX_TERRAIN_MATERIALS; i ++) {
        for (k = 0; k < count; k ++) {
            if (materials[k] && b->palette->materials[i] == materials[k]) {
                mask[i / 32] |= 1u << (i % 32);
            }
        }
    }

    uint32_t *w = box_pcg_words(&b->materials, BOX_PCG_MATERIAL_WORDS);
    ecs_os_memcpy_n(w, mask, uint32_t, BOX_PCG_MATERIAL_WORDS);

    return (uint32_t)(ecs_vec_count(&b->materials) / BOX_PCG_MATERIAL_WORDS);
}

/** Add the kind grid of a condition: per tile of its TileTerrain whether its kind passes.
 *
 * A tile passes when its kind is one of kinds, or kinds is empty, and none of exclude_kinds. A
 * tile of an excluded kind is marked as such, which the fade of kind_edge never reaches.
 *
 * @param b The build
 * @param w The condition
 * @return First word of the grid plus one, 0 for none
 */
static uint32_t box_pcg_grid_add(
    box_pcg_build_t *b,
    const box_pcg_when_t *w)
{
    ecs_entity_t e = w->tiles;
    const TileTerrain *t = e && ecs_is_alive(b->world, e) ? ecs_get(b->world, e, TileTerrain) :
        NULL;
    bool include = false, exclude = false;
    int32_t i, k, columns, rows;
    uint32_t result = 0;
    for (i = 0; i < 8; i ++) {
        include |= w->kinds[i] != 0;
        exclude |= w->exclude_kinds[i] != 0;
    }

    if (!t || !(include || exclude)) {
        goto done;
    }

    const TileKind *kinds = ecs_vec_first_t(&t->kinds, TileKind);
    int32_t count = ecs_vec_count(&t->kinds);
    int32_t n = count < BOX_TILE_TERRAIN_KINDS ? count : BOX_TILE_TERRAIN_KINDS;
    uint8_t pass[BOX_TILE_TERRAIN_KINDS];
    char unknown;
    for (k = 0; k < BOX_TILE_TERRAIN_KINDS; k ++) {
        pass[k] = include ? 0 : 1;
    }

    for (k = 0; k < n; k ++) {
        bool listed = false, excluded = false;
        for (i = 0; i < 8; i ++) {
            listed |= w->kinds[i] && w->kinds[i] == kinds[k].textures;
            excluded |= w->exclude_kinds[i] && w->exclude_kinds[i] == kinds[k].textures;
        }

        pass[k] = excluded ? 2 : (!include || listed) ? 1 : 0;
    }

    WorldTransform buf;
    const WorldTransform *wt = box_transform_world(b->world, e, &buf);
    double size = (double)box_tile_terrain_size(t);
    int32_t reach = w->kind_edge > 0 && isfinite(w->kind_edge) ?
        (int32_t)fmin(ceil((double)w->kind_edge / size), BOX_PCG_KIND_REACH) : 0;
    box_tile_terrain_dims(t->tiles, &columns, &rows);
    uint8_t *tiles = box_tile_terrain_indices(t, columns, rows, &unknown);
    int32_t tile_count = columns * rows;
    result = (uint32_t)ecs_vec_count(&b->grids) + 1u;
    uint32_t *g = box_pcg_words(&b->grids, BOX_PCG_KIND_GRID_WORDS + (tile_count + 15) / 16);
    g[BOX_PCG_K_X] = box_pcg_bits((float)((wt ? wt->position[0] : 0.0) - b->frame[0]));
    g[BOX_PCG_K_Z] = box_pcg_bits((float)((wt ? wt->position[2] : 0.0) - b->frame[2]));
    g[BOX_PCG_K_TILE] = box_pcg_bits((float)size);
    g[BOX_PCG_K_COLUMNS] = (uint32_t)columns;
    g[BOX_PCG_K_ROWS] = (uint32_t)rows;
    g[BOX_PCG_K_OUTSIDE] = include ? 0u : 1u;
    g[BOX_PCG_K_REACH] = (uint32_t)reach;
    g[BOX_PCG_K_EDGE] = box_pcg_bits((float)fmin((double)w->kind_edge, (double)reach * size));
    for (i = 0; i < tile_count; i ++) {
        g[BOX_PCG_KIND_GRID_WORDS + i / 16] |= (uint32_t)pass[tiles[i]] << ((i % 16) * 2);
    }

    ecs_os_free(tiles);
done:
    return result;
}

/** Add the condition of a production.
 *
 * @param b The build
 * @param prod The production
 * @return Index of the condition plus one, 0 for none
 */
static uint32_t box_pcg_when_add(
    box_pcg_build_t *b,
    const box_pcg_prod_t *prod)
{
    const box_pcg_when_t *w = &prod->when;
    int32_t i;
    uint32_t *words = box_pcg_words(&b->whens, BOX_PCG_WHEN_WORDS);
    uint32_t result = (uint32_t)(ecs_vec_count(&b->whens) / BOX_PCG_WHEN_WORDS);
    uint32_t first = (uint32_t)(ecs_vec_count(&b->rels) / BOX_PCG_REL_WORDS);
    uint32_t count = 0;
    uint32_t materials = w->material_count ?
        box_pcg_material_mask(b, w->materials, w->material_count) : 0;
    uint32_t grid = box_pcg_grid_add(b, w);
    words = ecs_vec_get_t(&b->whens, uint32_t, (int32_t)(result - 1) * BOX_PCG_WHEN_WORDS);
    box_pcg_range_words(&words[BOX_PCG_W_SLOPE], &w->slope);
    box_pcg_range_words(&words[BOX_PCG_W_HEIGHT], &w->height);
    box_pcg_range_words(&words[BOX_PCG_W_EDGE], &w->edge);
    box_pcg_range_words(&words[BOX_PCG_W_FIELD], &w->field_range);
    words[BOX_PCG_W_CHANNEL] = w->field >= 0 && w->field < 4 ? (uint32_t)w->field + 1u : 0u;
    words[BOX_PCG_W_CHANCE] = box_pcg_bits(w->chance);
    words[BOX_PCG_W_MATERIAL_MIN] = box_pcg_bits(w->material_min);
    words[BOX_PCG_W_MATERIALS] = materials;
    words[BOX_PCG_W_GRID] = grid;
    for (i = 0; i < w->relation_count; i ++) {
        const box_pcg_relation_t *r = &w->relations[i];
        if (r->index < 0 || r->index >= b->pw->kind_count) {
            continue;
        }

        const box_pcg_kind_t *kind = &b->pw->kinds[r->index];
        float hi = r->max > 0 ? r->max : BOX_PCG_NO_LIMIT;
        float reach = (r->max > 0 ? r->max : r->min) + r->fade + kind->radius;
        uint32_t *rw = box_pcg_words(&b->rels, BOX_PCG_REL_WORDS);
        rw[BOX_PCG_R_KIND] = (uint32_t)r->index;
        rw[BOX_PCG_R_LO] = box_pcg_bits(r->min);
        rw[BOX_PCG_R_HI] = box_pcg_bits(hi);
        rw[BOX_PCG_R_FADE] = box_pcg_bits(r->fade);
        rw[BOX_PCG_R_ON] = r->min != 0 || r->max > 0 || r->fade != 0 ? 1u : 0u;
        rw[BOX_PCG_R_GROUP] = r->group ? 1u : 0u;
        rw[BOX_PCG_R_REACH] = box_pcg_bits(reach);
        rw[BOX_PCG_R_TAG] = kind->tag ? 1u : 0u;
        count ++;
    }

    words = ecs_vec_get_t(&b->whens, uint32_t, (int32_t)(result - 1) * BOX_PCG_WHEN_WORDS);
    words[BOX_PCG_W_REL_FIRST] = first;
    words[BOX_PCG_W_REL_COUNT] = count;

    return result;
}

/** Add a shape in the frame of the terrain.
 *
 * @param b The build
 * @param s The shape
 */
static void box_pcg_shape_add(
    box_pcg_build_t *b,
    const box_pcg_shape_t *s)
{
    const TexAreaDistance *d = &s->d;
    const vec2 *p = ecs_vec_first_t(&d->points, vec2);
    int32_t i, n = ecs_vec_count(&d->points);
    double angle = (double)d->angle * GLM_PI / 180.0;
    uint32_t *w = box_pcg_words(&b->shapes, BOX_PCG_SHAPE_WORDS);
    const float *scales = ecs_vec_first(&d->scales);
    w[BOX_PCG_S_KIND] = scales ? 4u : (uint32_t)d->kind;
    w[BOX_PCG_S_WIDTH] = box_pcg_bits(d->width);
    w[BOX_PCG_S_COS] = box_pcg_bits((float)cos(angle));
    w[BOX_PCG_S_SIN] = box_pcg_bits((float)sin(angle));
    w[BOX_PCG_S_HALF] = box_pcg_bits(d->half[0]);
    w[BOX_PCG_S_HALF + 1] = box_pcg_bits(d->half[1]);
    w[BOX_PCG_S_CENTER] = box_pcg_bits(d->center[0]);
    w[BOX_PCG_S_CENTER + 1] = box_pcg_bits(d->center[1]);
    w[BOX_PCG_S_ORIGIN] = (uint32_t)box_pcg_fixed(d->x - b->frame[0]);
    w[BOX_PCG_S_ORIGIN + 1] = (uint32_t)box_pcg_fixed(d->z - b->frame[2]);
    w[BOX_PCG_S_POINT_FIRST] = (uint32_t)(ecs_vec_count(&b->points) / 2);
    w[BOX_PCG_S_POINT_COUNT] = (uint32_t)n;
    w[BOX_PCG_S_BOUNDS] = (uint32_t)box_pcg_fixed(s->bounds[0] - b->frame[0]);
    w[BOX_PCG_S_BOUNDS + 1] = (uint32_t)box_pcg_fixed(s->bounds[1] - b->frame[2]);
    w[BOX_PCG_S_BOUNDS + 2] = (uint32_t)box_pcg_fixed(s->bounds[2] - b->frame[0]);
    w[BOX_PCG_S_BOUNDS + 3] = (uint32_t)box_pcg_fixed(s->bounds[3] - b->frame[2]);
    for (i = 0; i < n; i ++) {
        uint32_t *pt = box_pcg_words(&b->points, scales ? 4 : 2);
        pt[0] = box_pcg_bits(p[i][0]);
        pt[1] = box_pcg_bits(p[i][1]);
        if (scales) {
            pt[2] = box_pcg_bits(scales[i]);
            pt[3] = 0;
        }
    }
}

/** Add the kinds of the link with the shapes of the area kinds.
 *
 * @param b The build
 * @return Words of the kinds
 */
static ecs_vec_t box_pcg_kinds_add(
    box_pcg_build_t *b)
{
    ecs_vec_t result;
    int32_t i, k;
    ecs_vec_init_t(NULL, &result, uint32_t, 0);
    for (i = 0; i < b->pw->kind_count; i ++) {
        const box_pcg_kind_t *kind = &b->pw->kinds[i];
        const box_pcg_shape_t *s = ecs_vec_first_t(&kind->shapes, box_pcg_shape_t);
        uint32_t *w = box_pcg_words(&result, BOX_PCG_KIND_WORDS);
        w[0] = box_pcg_bits(kind->radius);
        w[1] = (uint32_t)(ecs_vec_count(&b->shapes) / BOX_PCG_SHAPE_WORDS);
        w[3] = kind->tag ? 1u : 0u;
        for (k = 0; !kind->tag && k < ecs_vec_count(&kind->shapes); k ++) {
            if (s[k].valid) {
                box_pcg_shape_add(b, &s[k]);
                w = ecs_vec_get_t(&result, uint32_t, i * BOX_PCG_KIND_WORDS);
                w[2] ++;
            }
        }
    }

    return result;
}

/** Get the class of the instances of kinds: by the largest radius of the kinds, the footprint
 * of what is placed, class 0 for none.
 *
 * @param pw The relations
 * @param kinds The kinds, by link
 * @return The class
 */
static int32_t box_pcg_kinds_class(
    const box_pcg_world_t *pw,
    uint64_t kinds)
{
    double radius = 0;
    int32_t i, result = 0;
    for (i = 0; i < pw->kind_count; i ++) {
        if ((kinds & (1ull << i)) && pw->kinds[i].radius > radius) {
            radius = pw->kinds[i].radius;
        }
    }

    while (result + 1 < BOX_PCG_NEAR_CLASSES &&
        radius >= BOX_PCG_CLASS_RADIUS * (double)(1 << result))
    {
        result ++;
    }

    return result;
}

/** Fill the common words of a node.
 *
 * @param w The words
 * @param op Operation
 * @param prod The production it is or emits for
 */
static void box_pcg_node_words(
    uint32_t *w,
    uint32_t op,
    const box_pcg_prod_t *prod)
{
    w[BOX_PCG_N_OP] = op;
    w[BOX_PCG_N_INDEX] = (uint32_t)prod->index;
    w[BOX_PCG_N_STRATUM] = (uint32_t)(prod->stratum < BOX_PCG_STRATA ? prod->stratum :
        BOX_PCG_STRATA - 1);
    w[BOX_PCG_N_GROUP] = prod->group >= 0 ? (uint32_t)prod->group + 1u : 0u;
    w[BOX_PCG_N_RANK] = (uint32_t)prod->rank;
    w[BOX_PCG_N_FLAGS] = (prod->group_relation ? BOX_PCG_NODE_GROUP_RELATION : 0u) |
        (prod->broken ? BOX_PCG_NODE_BROKEN : 0u);
}

/** Add an item of a place node.
 *
 * @param b The build
 * @param node The place node
 * @param prefab The prefab
 * @param weight Its weight
 * @param kinds Kinds of its instances
 * @param tags Kind tags added to them, NULL for none
 */
static void box_pcg_item_add(
    box_pcg_build_t *b,
    int32_t node,
    ecs_entity_t prefab,
    float weight,
    uint64_t kinds,
    const ecs_entity_t *tags)
{
    uint32_t *w = box_pcg_words(&b->items, BOX_PCG_ITEM_WORDS);
    box_pcg_item_t *item = ecs_vec_append_t(NULL, &b->out->items, box_pcg_item_t);
    w[0] = box_pcg_bits(weight);
    w[1] = (uint32_t)(ecs_vec_count(&b->out->items) - 1);
    w[2] = (uint32_t)kinds;
    w[3] = (uint32_t)(kinds >> 32);
    *item = (box_pcg_item_t){ .prefab = prefab, .kinds = kinds, .node = node };
    if (tags) {
        ecs_os_memcpy_n(item->tags, tags, ecs_entity_t, BOX_PCG_PLACE_KINDS);
    }
}

/** Add a place node for the prefab an emit names, upright with a random yaw.
 *
 * @param b The build
 * @param prod The production that emits it
 * @param emit The emit
 * @return Index of the node
 */
static int32_t box_pcg_emit_node(
    box_pcg_build_t *b,
    const box_pcg_prod_t *prod,
    const box_pcg_emit_t *emit)
{
    int32_t result = ecs_vec_count(&b->nodes) / BOX_PCG_NODE_WORDS;
    uint32_t *w = box_pcg_words(&b->nodes, BOX_PCG_NODE_WORDS);
    uint32_t *a = &w[BOX_PCG_N_ARGS];
    box_pcg_node_words(w, BOX_PCG_OP_PLACE, prod);
    w[BOX_PCG_N_FLAGS] &= ~BOX_PCG_NODE_GROUP_RELATION;
    w[BOX_PCG_N_CLASS] = (uint32_t)box_pcg_kinds_class(b->pw, emit->kinds);
    a[0] = (uint32_t)ecs_vec_count(&b->out->items);
    a[1] = 1;
    a[2] = box_pcg_bits(1.0f);
    a[4] = box_pcg_bits(360.0f);
    a[5] = box_pcg_bits(1.0f);
    a[6] = box_pcg_bits(1.0f);
    a[8] = box_pcg_bits(prod->placement.edge_distance);
    a[9] = box_pcg_bits(prod->placement.edge_scale);
    *ecs_vec_append_t(NULL, &b->out->nodes, int32_t) = -1;
    box_pcg_item_add(b, result, emit->prefab, 1.0f, emit->kinds, NULL);
    b->placed |= b->cpu[prod - b->prods] ? 0u : emit->kinds;

    return result;
}

/** Write what an element is handed to.
 *
 * @param b The build
 * @param prod The production that emits
 * @param emit The emit
 * @param kind Receives BOX_PCG_EMIT_*
 * @param value Receives the rule or node
 */
static void box_pcg_emit_words(
    box_pcg_build_t *b,
    const box_pcg_prod_t *prod,
    const box_pcg_emit_t *emit,
    uint32_t *kind,
    uint32_t *value)
{
    *kind = BOX_PCG_EMIT_NONE;
    *value = 0;
    if (emit->rule >= 0) {
        *kind = BOX_PCG_EMIT_RULE;
        *value = (uint32_t)emit->rule;
    } else if (emit->prefab) {
        *kind = BOX_PCG_EMIT_NODE;
        *value = (uint32_t)box_pcg_emit_node(b, prod, emit);
    }
}

/** Fill the arguments of a scatter node: its lattice in fixed point.
 *
 * @param b The build
 * @param prod The scatter
 * @param a The arguments
 * @return Whether its lattice fits the fixed point jitter of a job
 */
static bool box_pcg_scatter_args(
    box_pcg_build_t *b,
    const box_pcg_prod_t *prod,
    uint32_t *a)
{
    box_pcg_lattice_t lat;
    bool result = box_pcg_lattice_init(&lat, prod->density, prod->spacing, prod->mode, 0);
    int32_t lattice = result ? box_pcg_fixed(lat.lattice) : 0;
    int32_t jitter = result ? box_pcg_fixed(lat.jitter) : 0;
    (void)b;
    result = result && lattice > 0 && lattice < 65536 && jitter >= 0 && jitter < 65536;
    if (result) {
        double spacing = lat.spacing * (double)BOX_PCG_FIXED;
        a[0] = (uint32_t)lattice;
        a[1] = (uint32_t)jitter;
        a[2] = (uint32_t)((lattice - jitter) / 2);
        a[3] = box_pcg_bits((float)lat.keep);
        a[4] = box_pcg_bits((float)(spacing * spacing));
        a[5] = (uint32_t)prod->seed;
        a[6] = prod->fixed_seed ? 1u : 0u;
    }

    return result;
}

/** Add the node of a production.
 *
 * @param b The build
 * @param i Index of the production
 * @return Whether the GPU runs it
 */
static bool box_pcg_node_add(
    box_pcg_build_t *b,
    int32_t i)
{
    const box_pcg_prod_t *prod = &b->prods[i];
    uint32_t op = 0, ek = 0, ev = 0, when = 0, material = 0;
    uint32_t a[BOX_PCG_NODE_WORDS - BOX_PCG_N_ARGS] = {0};
    int32_t k;
    bool result = true;
    if (b->cpu[i]) {
        uint32_t *w = ecs_vec_get_t(&b->nodes, uint32_t, i * BOX_PCG_NODE_WORDS);
        box_pcg_node_words(w, 0, prod);
        if (box_pcg_when_deferred(prod)) {
            int32_t c = (b->levels < BOX_PCG_NEAR_CLASSES ? b->levels : BOX_PCG_NEAR_CLASSES) - 1;
            uint64_t bit = BOX_PCG_MASK_BIT(c, prod->stratum);
            w[BOX_PCG_N_WHEN] = prod->has_when ? box_pcg_when_add(b, prod) : 0u;
            w = ecs_vec_get_t(&b->nodes, uint32_t, i * BOX_PCG_NODE_WORDS);
            w[BOX_PCG_N_MATERIAL] = prod->material ?
                box_pcg_material_mask(b, &prod->material, 1) : 0u;
            w[BOX_PCG_N_FLAGS] |= w[BOX_PCG_N_WHEN] ? BOX_PCG_NODE_WHEN : 0u;
            w[BOX_PCG_N_CLASS] = (uint32_t)c;
            w[BOX_PCG_N_MASK] |= (uint32_t)bit;
            w[BOX_PCG_N_MASK_HI] |= (uint32_t)(bit >> 32);
        }

        goto done;
    }

    if (prod->has_when) {
        when = box_pcg_when_add(b, prod);
    }

    if (prod->material) {
        material = box_pcg_material_mask(b, &prod->material, 1);
    }

    switch (prod->op) {
    case BoxPcgScatter:
        op = BOX_PCG_OP_SCATTER;
        result = box_pcg_scatter_args(b, prod, a);
        box_pcg_emit_words(b, prod, &prod->emit, &ek, &ev);
        break;
    case BoxPcgCluster:
        op = BOX_PCG_OP_CLUSTER;
        a[0] = (uint32_t)prod->count_min;
        a[1] = (uint32_t)(prod->count_max > prod->count_min ? prod->count_max :
            prod->count_min);
        a[2] = box_pcg_bits(prod->radius);
        box_pcg_emit_words(b, prod, &prod->emit, &ek, &ev);
        break;
    case BoxPcgChoice:
        op = BOX_PCG_OP_CHOICE;
        a[0] = (uint32_t)(ecs_vec_count(&b->options) / BOX_PCG_OPTION_WORDS);
        a[1] = (uint32_t)prod->option_count;
        a[2] = box_pcg_bits(prod->option_weight);
        for (k = 0; k < prod->option_count; k ++) {
            uint32_t ok, ov;
            box_pcg_emit_words(b, prod, &prod->options[k], &ok, &ov);
            uint32_t *o = box_pcg_words(&b->options, BOX_PCG_OPTION_WORDS);
            o[0] = box_pcg_bits(prod->weights[k]);
            o[1] = ok;
            o[2] = ov;
        }

        break;
    case BoxPcgPlace:
        op = BOX_PCG_OP_PLACE;
        a[0] = (uint32_t)ecs_vec_count(&b->out->items);
        a[2] = box_pcg_bits(prod->place.weight);
        a[3] = box_pcg_bits(prod->place.align);
        a[4] = box_pcg_bits(prod->place.yaw);
        a[5] = box_pcg_bits(prod->place.scale_min);
        a[6] = box_pcg_bits(prod->place.scale_max);
        a[7] = box_pcg_bits(prod->place.sink);
        a[8] = box_pcg_bits(prod->placement.edge_distance);
        a[9] = box_pcg_bits(prod->placement.edge_scale);
        for (k = 0; k < BOX_PCG_ITEMS; k ++) {
            const box_pcg_weight_t *item = &prod->place.items[k];
            float weight = item->prefab && item->weight > 0 ? item->weight : 0;
            box_pcg_item_add(b, i, item->prefab, weight, prod->place.item_kinds[k],
                prod->place.kinds[0] ? prod->place.kinds : NULL);
            a[1] ++;
        }

        break;
    default:
        result = false;
        break;
    }

    uint32_t *w = ecs_vec_get_t(&b->nodes, uint32_t, i * BOX_PCG_NODE_WORDS);
    box_pcg_node_words(w, op, prod);
    w[BOX_PCG_N_FLAGS] |= when ? BOX_PCG_NODE_WHEN : 0u;
    w[BOX_PCG_N_FLAGS] |= prod->mode == ScatterPoisson ? BOX_PCG_NODE_POISSON : 0u;
    w[BOX_PCG_N_WHEN] = when;
    w[BOX_PCG_N_EMIT_KIND] = ek;
    w[BOX_PCG_N_EMIT] = ev;
    w[BOX_PCG_N_MATERIAL] = material;
    ecs_os_memcpy_n(&w[BOX_PCG_N_ARGS], a, uint32_t, BOX_PCG_NODE_WORDS - BOX_PCG_N_ARGS);
    if (op == BOX_PCG_OP_PLACE) {
        uint64_t kinds = 0;
        for (k = 0; k < BOX_PCG_ITEMS; k ++) {
            kinds |= prod->place.items[k].prefab ? prod->place.item_kinds[k] : 0;
        }

        w[BOX_PCG_N_CLASS] = (uint32_t)box_pcg_kinds_class(b->pw, kinds);
    }

done:
    return result;
}

/** Get the words of a node of a build.
 *
 * @param b The build
 * @param node Index of the node
 * @return Its words
 */
static uint32_t* box_pcg_node_at(
    box_pcg_build_t *b,
    int32_t node)
{
    return ecs_vec_get_t(&b->nodes, uint32_t, node * BOX_PCG_NODE_WORDS);
}

/** What a walk over the nodes below a node passes down and gathers */
typedef struct box_pcg_walk_t {
    uint64_t kinds;            /**< Kinds a node on the path reads */
    double reach;              /**< Meters of the clusters on the path */
    double range;              /**< Range of the root scatter of the path, 0 for none */
    int32_t depth;             /**< Rules on the path */
} box_pcg_walk_t;

static void box_pcg_walk_node(
    box_pcg_build_t *b,
    int32_t node,
    box_pcg_walk_t w,
    int32_t pass,
    box_pcg_masks_t *mask);

/** Get the tag kinds the relations of a condition read.
 *
 * @param b The build
 * @param when Index of the condition plus one, 0 for none
 * @param group Include the relations to a kind of the group of the production
 * @return The kinds, by link
 */
static uint64_t box_pcg_when_reads(
    box_pcg_build_t *b,
    uint32_t when,
    bool group)
{
    uint64_t result = 0;
    uint32_t i;
    if (!when) {
        goto done;
    }

    const uint32_t *w = ecs_vec_get_t(&b->whens, uint32_t,
        (int32_t)(when - 1) * BOX_PCG_WHEN_WORDS);
    for (i = 0; i < w[BOX_PCG_W_REL_COUNT]; i ++) {
        const uint32_t *r = ecs_vec_get_t(&b->rels, uint32_t,
            (int32_t)(w[BOX_PCG_W_REL_FIRST] + i) * BOX_PCG_REL_WORDS);
        if (r[BOX_PCG_R_TAG] && (group || !r[BOX_PCG_R_GROUP])) {
            result |= 1ull << r[BOX_PCG_R_KIND];
        }
    }

done:
    return result;
}

/** Walk what an element handed on reaches.
 *
 * @param b The build
 * @param kind BOX_PCG_EMIT_*
 * @param value The rule or node
 * @param w What the path passes down
 * @param pass 0 to lower classes, 1 to gather the masks and reaches
 * @param mask Receives the bits of the places reached
 */
static void box_pcg_walk_emit(
    box_pcg_build_t *b,
    uint32_t kind,
    uint32_t value,
    box_pcg_walk_t w,
    int32_t pass,
    box_pcg_masks_t *mask)
{
    int32_t i;
    if (kind == BOX_PCG_EMIT_NODE) {
        box_pcg_walk_node(b, (int32_t)value, w, pass, mask);
    } else if (kind == BOX_PCG_EMIT_RULE && w.depth < BOX_PCG_DEPTH) {
        const box_pcg_rule_t *r = ecs_vec_get_t(&b->a->program.rules, box_pcg_rule_t,
            (int32_t)value);
        w.depth ++;
        for (i = 0; i < r->count; i ++) {
            box_pcg_walk_node(b, r->first + i, w, pass, mask);
        }
    }
}

/** Get the finest class of the places of the program that have one of some kinds.
 *
 * @param b The build
 * @param kinds The kinds
 * @return The class, BOX_PCG_CLASSES for none
 */
static int32_t box_pcg_producer_class(
    box_pcg_build_t *b,
    uint64_t kinds)
{
    const box_pcg_item_t *items = ecs_vec_first_t(&b->out->items, box_pcg_item_t);
    int32_t i, result = BOX_PCG_CLASSES;
    for (i = 0; kinds && i < ecs_vec_count(&b->out->items); i ++) {
        if (items[i].prefab && (items[i].kinds & kinds)) {
            int32_t c = (int32_t)box_pcg_node_at(b, items[i].node)[BOX_PCG_N_CLASS];
            result = c < result ? c : result;
        }
    }

    return result;
}

/** Get the finest class whose ring reaches a range on the terrain of a build.
 *
 * @param b The build
 * @param range The range in meters
 * @return The class
 */
static int32_t box_pcg_range_class(
    const box_pcg_build_t *b,
    double range)
{
    double tile = b->tile_size, lod = b->lod_distance;
    int32_t last = b->levels < BOX_PCG_CLASSES ? b->levels - 1 : BOX_PCG_CLASSES - 1, c;
    for (c = 0; c < last; c ++) {
        double size = tile * (double)(1 << c), ring = size * BOX_PCG_RING;
        double reach = lod * (double)(1 << c) * BOX_PCG_RANGE;
        ring = c < b->levels - 1 && reach < ring ? reach : ring;
        if (ring >= range) {
            break;
        }
    }

    return c > 0 ? c : 0;
}

/** Walk a node and what it hands on: in pass 0 a place takes the finest class of what its
 * path reads, in pass 1 the nodes gather the classes and strata of the places below them, in
 * pass 2 a place takes at least the class that the range of its root scatter needs.
 *
 * @param b The build
 * @param node Index of the node
 * @param w What the path passes down
 * @param pass The pass
 * @param mask Receives the bits of the places reached
 */
static void box_pcg_walk_node(
    box_pcg_build_t *b,
    int32_t node,
    box_pcg_walk_t w,
    int32_t pass,
    box_pcg_masks_t *mask)
{
    uint32_t *n = box_pcg_node_at(b, node);
    box_pcg_masks_t below = { .root = mask->root };
    uint32_t op = n[BOX_PCG_N_OP];
    int32_t k;
    if (n[BOX_PCG_N_FLAGS] & BOX_PCG_NODE_BROKEN) {
        goto done;
    }

    w.kinds |= box_pcg_when_reads(b, n[BOX_PCG_N_WHEN], false);
    if (op == BOX_PCG_OP_SCATTER && w.range <= 0 && node < b->prod_count) {
        w.range = (double)b->prods[node].range;
    }

    if (op == BOX_PCG_OP_PLACE) {
        uint32_t c = n[BOX_PCG_N_CLASS], s = n[BOX_PCG_N_STRATUM];
        int32_t finest = box_pcg_producer_class(b, w.kinds);
        int32_t floor = w.range > 0 ? box_pcg_range_class(b, w.range) : 0;
        if (pass == 2 && floor > (int32_t)c) {
            n[BOX_PCG_N_CLASS] = (uint32_t)floor;
        } else if (pass == 0 && finest < (int32_t)c) {
            n[BOX_PCG_N_CLASS] = (uint32_t)finest;
            b->out->demoted ++;
        } else if (pass == 1) {
            below.all = BOX_PCG_MASK_BIT(c, s);
            double *reach = &below.root->reach[c][s];
            *reach = w.reach > *reach ? w.reach : *reach;
            b->out->reach[c] = w.reach > b->out->reach[c] ? w.reach : b->out->reach[c];
            b->rings[c] = w.range > b->rings[c] ? w.range : b->rings[c];
            b->unranged[c] |= w.range <= 0;
            if (n[BOX_PCG_N_GROUP]) {
                below.grouped = below.all;
            }
        }
    } else if (op == BOX_PCG_OP_CLUSTER) {
        w.reach += (double)box_pcg_float(n[BOX_PCG_N_ARGS + 2]);
        box_pcg_walk_emit(b, n[BOX_PCG_N_EMIT_KIND], n[BOX_PCG_N_EMIT], w, pass, &below);
    } else if (op == BOX_PCG_OP_CHOICE) {
        for (k = 0; k < (int32_t)n[BOX_PCG_N_ARGS + 1]; k ++) {
            const uint32_t *o = ecs_vec_get_t(&b->options, uint32_t,
                ((int32_t)n[BOX_PCG_N_ARGS] + k) * BOX_PCG_OPTION_WORDS);
            box_pcg_walk_emit(b, o[1], o[2], w, pass, &below);
        }
    } else if (op == BOX_PCG_OP_SCATTER) {
        box_pcg_walk_emit(b, n[BOX_PCG_N_EMIT_KIND], n[BOX_PCG_N_EMIT], w, pass, &below);
    }

    n = box_pcg_node_at(b, node);
    if (pass == 1) {
        n[BOX_PCG_N_MASK] |= (uint32_t)below.all;
        n[BOX_PCG_N_MASK_HI] |= (uint32_t)(below.all >> 32);
        n[BOX_PCG_N_PRE_MASK] |= (uint32_t)below.grouped;
        n[BOX_PCG_N_PRE_MASK_HI] |= (uint32_t)(below.grouped >> 32);
        mask->all |= below.all;
        mask->grouped |= below.grouped;
    }

done:
    return;
}

/** Give the places of each thinned group the finest class among them.
 *
 * @param b The build
 * @return Whether a place changed class
 */
static bool box_pcg_groups_lower(
    box_pcg_build_t *b)
{
    int32_t count = ecs_vec_count(&b->nodes) / BOX_PCG_NODE_WORDS, i, j;
    bool result = false;
    for (i = 0; i < count; i ++) {
        uint32_t *n = box_pcg_node_at(b, i);
        for (j = 0; n[BOX_PCG_N_OP] == BOX_PCG_OP_PLACE && n[BOX_PCG_N_GROUP] && j < count; j ++) {
            uint32_t *m = box_pcg_node_at(b, j);
            if (m[BOX_PCG_N_OP] == BOX_PCG_OP_PLACE && m[BOX_PCG_N_GROUP] == n[BOX_PCG_N_GROUP] &&
                m[BOX_PCG_N_CLASS] < n[BOX_PCG_N_CLASS])
            {
                n[BOX_PCG_N_CLASS] = m[BOX_PCG_N_CLASS];
                b->out->demoted ++;
                result = true;
            }
        }
    }

    return result;
}

/** Walk the roots of the program.
 *
 * @param b The build
 * @param pass 0 to lower classes, 1 to gather the masks and reaches
 */
static void box_pcg_walk_roots(
    box_pcg_build_t *b,
    int32_t pass)
{
    box_pcg_root_t *roots = ecs_vec_first_t(&b->out->roots, box_pcg_root_t);
    int32_t i;
    for (i = 0; i < ecs_vec_count(&b->out->roots); i ++) {
        box_pcg_masks_t mask = { .root = &roots[i] };
        box_pcg_walk_node(b, roots[i].node, (box_pcg_walk_t){ .depth = 1 }, pass, &mask);
    }
}

/** Raise the margin of the strata a relation of a node reads in the class of the places
 * below it, for the places those strata make outside a tile.
 *
 * @param b The build
 * @param n The node
 */
static void box_pcg_needs_node(
    box_pcg_build_t *b,
    const uint32_t *n)
{
    box_pcg_gpu_t *out = b->out;
    const box_pcg_item_t *items = ecs_vec_first_t(&out->items, box_pcg_item_t);
    uint32_t when = n[BOX_PCG_N_WHEN], i;
    int32_t c, s, k;
    if (!when) {
        goto done;
    }

    const uint32_t *w = ecs_vec_get_t(&b->whens, uint32_t,
        (int32_t)(when - 1) * BOX_PCG_WHEN_WORDS);
    for (i = 0; i < w[BOX_PCG_W_REL_COUNT]; i ++) {
        const uint32_t *r = ecs_vec_get_t(&b->rels, uint32_t,
            (int32_t)(w[BOX_PCG_W_REL_FIRST] + i) * BOX_PCG_REL_WORDS);
        double reach = (double)box_pcg_float(r[BOX_PCG_R_REACH]);
        uint64_t bit = 1ull << r[BOX_PCG_R_KIND];
        if (!r[BOX_PCG_R_TAG]) {
            continue;
        }

        if (r[BOX_PCG_R_GROUP]) {
            out->group_reach = reach > out->group_reach ? reach : out->group_reach;
            continue;
        }

        out->read_reach = reach > out->read_reach ? reach : out->read_reach;
        for (c = 0; c < BOX_PCG_CLASSES; c ++) {
            double reader = 0;
            bool reads = false;
            for (s = 0; s < BOX_PCG_STRATA; s ++) {
                if (box_pcg_gpu_mask(n) & BOX_PCG_MASK_BIT(c, s)) {
                    reader = out->need[c][s] > reader ? out->need[c][s] : reader;
                    reads = true;
                }
            }

            out->reads[c] |= reads ? bit : 0u;
            for (k = 0; reads && k < ecs_vec_count(&out->items); k ++) {
                const uint32_t *p = box_pcg_node_at(b, items[k].node);
                double need = reader + out->reach[c] + reach;
                if (!items[k].prefab || !(items[k].kinds & bit) ||
                    p[BOX_PCG_N_CLASS] != (uint32_t)c)
                {
                    continue;
                }

                s = (int32_t)p[BOX_PCG_N_STRATUM];
                out->need[c][s] = need > out->need[c][s] ? need : out->need[c][s];
            }
        }
    }

done:
    return;
}

/** Find the margins of the strata of each class, from the highest stratum down, clamped to a
 * tile with a warning.
 *
 * @param b The build
 * @param tile_size Edge of a tile of level 0
 */
static void box_pcg_needs(
    box_pcg_build_t *b,
    double tile_size)
{
    box_pcg_gpu_t *out = b->out;
    int32_t count = ecs_vec_count(&b->nodes) / BOX_PCG_NODE_WORDS, i, s, c;
    for (s = BOX_PCG_STRATA - 1; s >= 0; s --) {
        for (i = 0; i < count; i ++) {
            const uint32_t *n = box_pcg_node_at(b, i);
            if ((int32_t)n[BOX_PCG_N_STRATUM] == s) {
                box_pcg_needs_node(b, n);
            }
        }
    }

    for (c = 0; c < BOX_PCG_CLASSES; c ++) {
        double cap = tile_size * (double)(1 << c);
        for (s = 0; s < BOX_PCG_STRATA; s ++) {
            if (out->need[c][s] + out->reach[c] > cap) {
                out->need[c][s] = cap > out->reach[c] ? cap - out->reach[c] : 0;
                out->clamped ++;
            }
        }
    }
}

/** Add a root of the program.
 *
 * @param b The build
 * @param node The node of its scatter
 * @param region Whether it runs on the regions of the layout
 */
static void box_pcg_root_add(
    box_pcg_build_t *b,
    int32_t node,
    bool region)
{
    const uint32_t *a = &box_pcg_node_at(b, node)[BOX_PCG_N_ARGS];
    box_pcg_root_t *root = ecs_vec_append_t(NULL, &b->out->roots, box_pcg_root_t);
    *root = (box_pcg_root_t){ .node = node, .lattice = (int32_t)a[0],
        .jitter = (int32_t)a[1], .margin = (int32_t)a[2], .region = region };
    if (b->a->shape.valid) {
        root->bounds[0] = b->a->shape.bounds[0] - b->frame[0];
        root->bounds[1] = b->a->shape.bounds[1] - b->frame[2];
        root->bounds[2] = b->a->shape.bounds[2] - b->frame[0];
        root->bounds[3] = b->a->shape.bounds[3] - b->frame[2];
    } else {
        root->bounds[0] = root->bounds[1] = -1e9;
        root->bounds[2] = root->bounds[3] = 1e9;
    }
}

/** Add the roots of the program: the scatters of the rules started on the region, and those
 * the GPU runs on the regions of the layout.
 *
 * @param b The build
 * @return Whether only scatters start on the region
 */
static bool box_pcg_roots_add(
    box_pcg_build_t *b)
{
    const box_pcg_program_t *prog = &b->a->program;
    const int32_t *starts = ecs_vec_first_t(&prog->starts, int32_t);
    int32_t i, k;
    bool result = true;
    for (i = 0; i < ecs_vec_count(&prog->starts); i ++) {
        const box_pcg_rule_t *r = ecs_vec_get_t(&prog->rules, box_pcg_rule_t, starts[i]);
        box_pcg_id_t region = box_pcg_id_hash((box_pcg_id_t){ (uint32_t)b->a->seed, 0 },
            (uint32_t)r->key, (uint32_t)(r->key >> 32));
        for (k = 0; k < r->count; k ++) {
            int32_t node = r->first + k;
            uint32_t *n = box_pcg_node_at(b, node);
            if (b->prods[node].broken || b->cpu[node]) {
                continue;
            }

            if (n[BOX_PCG_N_OP] != BOX_PCG_OP_SCATTER) {
                result = false;
                continue;
            }

            uint32_t *a = &n[BOX_PCG_N_ARGS];
            uint32_t seed = a[6] ? a[5] :
                box_pcg_id_hash(region, n[BOX_PCG_N_INDEX], 0).lo ^ a[5];
            a[5] = seed;
            box_pcg_root_add(b, node, false);
        }
    }

    for (i = 0; i < b->prod_count; i ++) {
        if (b->scatter[i] && !b->prods[i].broken) {
            box_pcg_root_add(b, i, true);
        }
    }

    return result;
}

/** Concatenate the tables of a build into the words of its program.
 *
 * @param b The build
 * @param kinds Words of the kinds
 */
static void box_pcg_build_words(
    box_pcg_build_t *b,
    const ecs_vec_t *kinds)
{
    const box_pcg_program_t *prog = &b->a->program;
    const ecs_vec_t *tables[] = { &b->nodes, &b->options, &b->items, &b->whens, &b->rels,
        kinds, &b->shapes, &b->points, &b->materials, &b->grids };
    int32_t heads[] = { BOX_PCG_H_NODES, BOX_PCG_H_OPTIONS, BOX_PCG_H_ITEMS, BOX_PCG_H_WHENS,
        BOX_PCG_H_RELS, BOX_PCG_H_KINDS, BOX_PCG_H_SHAPES, BOX_PCG_H_POINTS,
        BOX_PCG_H_MATERIALS, BOX_PCG_H_GRIDS };
    int32_t i, max = 0;
    uint32_t *h = box_pcg_words(&b->out->words, BOX_PCG_HEADER_WORDS);
    for (i = 0; i < 10; i ++) {
        h = ecs_vec_first_t(&b->out->words, uint32_t);
        h[heads[i]] = (uint32_t)ecs_vec_count(&b->out->words);
        int32_t n = ecs_vec_count(tables[i]);
        if (n) {
            ecs_os_memcpy_n(box_pcg_words(&b->out->words, n), ecs_vec_first(tables[i]),
                uint32_t, n);
        }
    }

    h = ecs_vec_first_t(&b->out->words, uint32_t);
    h[BOX_PCG_H_RULES] = (uint32_t)ecs_vec_count(&b->out->words);
    h[BOX_PCG_H_RULE_COUNT] = (uint32_t)ecs_vec_count(&prog->rules);
    for (i = 0; i < ecs_vec_count(&prog->rules); i ++) {
        const box_pcg_rule_t *r = ecs_vec_get_t(&prog->rules, box_pcg_rule_t, i);
        uint32_t *w = box_pcg_words(&b->out->words, 2);
        w[0] = (uint32_t)r->first;
        w[1] = (uint32_t)r->count;
    }

    for (i = 0; i < ecs_vec_count(&b->nodes) / BOX_PCG_NODE_WORDS; i ++) {
        const uint32_t *n = box_pcg_node_at(b, i);
        if (n[BOX_PCG_N_OP] == BOX_PCG_OP_PLACE && box_pcg_gpu_mask(n)) {
            b->out->classes |= 1u << n[BOX_PCG_N_CLASS];
            max = (int32_t)n[BOX_PCG_N_STRATUM] + 1 > max ? (int32_t)n[BOX_PCG_N_STRATUM] + 1 : max;
            b->out->grouped |= n[BOX_PCG_N_GROUP] ? 1u << n[BOX_PCG_N_STRATUM] : 0u;
        }
    }

    h = ecs_vec_first_t(&b->out->words, uint32_t);
    h[BOX_PCG_H_NODE_COUNT] = (uint32_t)(ecs_vec_count(&b->nodes) / BOX_PCG_NODE_WORDS);
    h[BOX_PCG_H_SHAPE_COUNT] = (uint32_t)(ecs_vec_count(&b->shapes) / BOX_PCG_SHAPE_WORDS);
    h[BOX_PCG_H_REGION] = b->a->shape.valid ? 1u : 0u;
    h[BOX_PCG_H_STRATA] = (uint32_t)max;
    h[BOX_PCG_H_KIND_COUNT] = (uint32_t)b->pw->kind_count;
    h[BOX_PCG_H_PLANE] = b->a->ground ? 0u : 1u;
    h[BOX_PCG_H_PLANE_Y] = box_pcg_bits((float)b->a->anchor[1]);
    b->out->strata = max;
}

void box_pcg_gpu_init(
    box_pcg_gpu_t *p)
{
    ecs_os_memset_t(p, 0, box_pcg_gpu_t);
    ecs_vec_init_t(NULL, &p->words, uint32_t, 0);
    ecs_vec_init_t(NULL, &p->roots, box_pcg_root_t, 0);
    ecs_vec_init_t(NULL, &p->items, box_pcg_item_t, 0);
    ecs_vec_init_t(NULL, &p->nodes, int32_t, 0);
}

void box_pcg_gpu_fini(
    box_pcg_gpu_t *p)
{
    ecs_vec_fini_t(NULL, &p->words, uint32_t);
    ecs_vec_fini_t(NULL, &p->roots, box_pcg_root_t);
    ecs_vec_fini_t(NULL, &p->items, box_pcg_item_t);
    ecs_vec_fini_t(NULL, &p->nodes, int32_t);
    ecs_os_memset_t(p, 0, box_pcg_gpu_t);
}

/** Initialize the tables of a build.
 *
 * @param b The build
 */
static void box_pcg_build_init(
    box_pcg_build_t *b)
{
    ecs_vec_t *v[] = { &b->nodes, &b->options, &b->items, &b->whens, &b->rels, &b->shapes,
        &b->points, &b->materials, &b->grids };
    int32_t i;
    for (i = 0; i < 9; i ++) {
        ecs_vec_init_t(NULL, v[i], uint32_t, 0);
    }
}

/** Free the tables of a build.
 *
 * @param b The build
 */
static void box_pcg_build_fini(
    box_pcg_build_t *b)
{
    ecs_vec_t *v[] = { &b->nodes, &b->options, &b->items, &b->whens, &b->rels, &b->shapes,
        &b->points, &b->materials, &b->grids };
    int32_t i;
    for (i = 0; i < 9; i ++) {
        ecs_vec_fini_t(NULL, v[i], uint32_t);
    }
}

/** Mark the rules a production hands its elements to as run on regions.
 *
 * @param prod The production
 * @param regions Whether each rule runs on regions, updated
 * @param changed Set when a rule was marked
 */
static void box_pcg_regions_mark(
    const box_pcg_prod_t *prod,
    bool *regions,
    bool *changed)
{
    int32_t k;
    if (prod->emit.rule >= 0 && !regions[prod->emit.rule]) {
        regions[prod->emit.rule] = *changed = true;
    }

    for (k = 0; k < prod->option_count; k ++) {
        if (prod->options[k].rule >= 0 && !regions[prod->options[k].rule]) {
            regions[prod->options[k].rule] = *changed = true;
        }
    }
}

/** Find the productions the layout runs on the CPU: those of the rules started on the region
 * but its root scatters, and those of the rules they hand their elements to, and the scatters
 * of those rules, which the GPU runs on each region the layout hands them.
 *
 * Those are places, choices and productions of regions. The GPU cannot run a cluster on a
 * region the layout made, nor a rule run both on regions and on points.
 *
 * @param b The build, with cpu
 * @return Whether the GPU runs the rest
 */
static bool box_pcg_regions_find(
    box_pcg_build_t *b)
{
    const box_pcg_program_t *prog = &b->a->program;
    const box_pcg_rule_t *rules = ecs_vec_first_t(&prog->rules, box_pcg_rule_t);
    const int32_t *starts = ecs_vec_first_t(&prog->starts, int32_t);
    int32_t i, k, nr = ecs_vec_count(&prog->rules);
    bool *regions = ecs_os_calloc_n(bool, nr ? nr : 1), *start = ecs_os_calloc_n(bool,
        nr ? nr : 1), changed = true, result = true;
    for (i = 0; i < ecs_vec_count(&prog->starts); i ++) {
        start[starts[i]] = true;
    }

    while (changed) {
        changed = false;
        for (i = 0; i < nr; i ++) {
            for (k = 0; k < rules[i].count && (regions[i] || start[i]); k ++) {
                const box_pcg_prod_t *prod = &b->prods[rules[i].first + k];
                bool scatter = prod->op == BoxPcgScatter;
                if (scatter && start[i] && !regions[i]) {
                    continue;
                }

                if (scatter && !start[i]) {
                    b->scatter[rules[i].first + k] = true;
                    continue;
                }

                if (scatter || prod->op == BoxPcgCluster) {
                    result = false;
                    continue;
                }

                b->cpu[rules[i].first + k] = true;
                box_pcg_regions_mark(prod, regions, &changed);
            }
        }
    }

    for (i = 0; i < b->prod_count; i ++) {
        const box_pcg_prod_t *prod = &b->prods[i];
        if (b->cpu[i]) {
            box_pcg_op_t op = prod->op;
            result = result && !prod->filter && (box_pcg_when_deferred(prod) ||
                (!prod->material && (!prod->has_when || (!prod->when.material_count &&
                prod->when.field < 0 && !prod->when.relation_count)))) && op != BoxPcgNone;
            b->out->regions = true;
            continue;
        }

        result = result && (prod->emit.rule < 0 || !regions[prod->emit.rule]);
        for (k = 0; k < prod->option_count; k ++) {
            result = result && (prod->options[k].rule < 0 || !regions[prod->options[k].rule]);
        }
    }

    ecs_os_free(regions);
    ecs_os_free(start);

    return result;
}

/** Check that the conditions the GPU tests on the instances of the regions of the layout read
 * no kinds the scatters of the area place, which run after them.
 *
 * @param b The build, its nodes and items added
 * @return Whether they do not
 */
static bool box_pcg_deferred_check(
    const box_pcg_build_t *b)
{
    int32_t i, k;
    bool result = true;
    for (i = 0; i < b->prod_count && result; i ++) {
        const uint32_t *n = ecs_vec_get_t(&b->nodes, uint32_t, i * BOX_PCG_NODE_WORDS);
        uint32_t when = n[BOX_PCG_N_WHEN];
        if (!b->cpu[i] || !when) {
            continue;
        }

        const uint32_t *w = ecs_vec_get_t(&b->whens, uint32_t,
            (int32_t)(when - 1) * BOX_PCG_WHEN_WORDS);
        for (k = 0; k < (int32_t)w[BOX_PCG_W_REL_COUNT] && result; k ++) {
            const uint32_t *r = ecs_vec_get_t(&b->rels, uint32_t,
                (int32_t)(w[BOX_PCG_W_REL_FIRST] + (uint32_t)k) * BOX_PCG_REL_WORDS);
            result = !r[BOX_PCG_R_TAG] || !(b->placed & (1ull << r[BOX_PCG_R_KIND]));
        }
    }

    return result;
}

/** Check that the productions of an area only use what the GPU runs, or what the layout runs on
 * its regions.
 *
 * @param b The build, with cpu
 * @return Whether they do
 */
static bool box_pcg_build_supported(
    box_pcg_build_t *b)
{
    int32_t i;
    bool result = !b->a->program.invalid && !b->a->cyclic &&
        b->pw->kind_count <= BOX_PCG_KINDS && box_pcg_regions_find(b);
    for (i = 0; result && i < b->prod_count; i ++) {
        box_pcg_op_t op = b->prods[i].op;
        result = b->cpu[i] || (!b->prods[i].filter && (op == BoxPcgScatter ||
            op == BoxPcgCluster || op == BoxPcgChoice || op == BoxPcgPlace));
    }

    return result;
}

void box_pcg_gpu_compile(
    const ecs_world_t *world,
    const box_pcg_world_t *pw,
    const box_pcg_area_t *a,
    const double frame[3],
    double tile_size,
    box_pcg_gpu_t *out)
{
    box_pcg_build_t b = {
        .world = world, .pw = pw, .a = a, .out = out,
        .prods = ecs_vec_first_t(&a->program.prods, box_pcg_prod_t),
        .prod_count = ecs_vec_count(&a->program.prods),
        .palette = a->ground && ecs_id(TerrainPalette) ?
            ecs_get(world, a->ground, TerrainPalette) : NULL
    };
    int32_t i, pass;
    box_pcg_build_init(&b);
    ecs_os_memcpy_n(b.frame, frame, double, 3);
    const Terrain *terrain = a->ground ? ecs_get(world, a->ground, Terrain) : NULL;
    b.tile_size = tile_size;
    b.levels = terrain && terrain->levels > 0 ? terrain->levels : 6;
    b.lod_distance = terrain && isfinite(terrain->lod_distance) && terrain->lod_distance > 0 ?
        (double)terrain->lod_distance : 4.0 * tile_size;
    b.lod_distance = b.lod_distance < 3.0 * tile_size ? 3.0 * tile_size :
        b.lod_distance > 16.0 * tile_size ? 16.0 * tile_size : b.lod_distance;
    box_pcg_gpu_fini(out);
    box_pcg_gpu_init(out);
    b.cpu = ecs_os_calloc_n(bool, b.prod_count ? b.prod_count : 1);
    b.scatter = ecs_os_calloc_n(bool, b.prod_count ? b.prod_count : 1);
    out->valid = box_pcg_build_supported(&b);
    if (!out->valid) {
        goto done;
    }

    box_pcg_words(&b.nodes, b.prod_count * BOX_PCG_NODE_WORDS);
    for (i = 0; i < b.prod_count; i ++) {
        *ecs_vec_append_t(NULL, &out->nodes, int32_t) = i;
    }

    if (a->shape.valid) {
        box_pcg_shape_add(&b, &a->shape);
    }

    ecs_vec_t kinds = box_pcg_kinds_add(&b);
    for (i = 0; i < b.prod_count && out->valid; i ++) {
        out->valid = box_pcg_node_add(&b, i);
    }

    out->valid = out->valid && box_pcg_deferred_check(&b) && box_pcg_roots_add(&b);
    if (out->valid) {
        box_pcg_walk_roots(&b, 2);
    }

    for (pass = 0; out->valid && pass < BOX_PCG_CLASSES * 2; pass ++) {
        int32_t before = out->demoted;
        box_pcg_walk_roots(&b, 0);
        box_pcg_groups_lower(&b);
        if (out->demoted == before) {
            break;
        }
    }

    if (out->valid) {
        box_pcg_walk_roots(&b, 1);
        for (i = 0; i < BOX_PCG_CLASSES; i ++) {
            out->ring[i] = b.unranged[i] ? 0 : b.rings[i];
        }

        box_pcg_needs(&b, tile_size);
        box_pcg_build_words(&b, &kinds);
    }

    if (out->valid && (out->demoted || out->clamped)) {
        char *path = ecs_get_path(world, a->entity);
        if (out->demoted) {
            ecs_warn("pcg: %s: %d places moved to a finer class, as their relations read "
                "kinds of finer places", path, out->demoted);
        }

        if (out->clamped) {
            ecs_warn("pcg: %s: the relations of %d strata reach further than a tile, their "
                "margins are clamped", path, out->clamped);
        }

        ecs_os_free(path);
    }

    out->hash = box_hash_bytes(BOX_HASH_SEED, ecs_vec_first(&out->words),
        ecs_vec_count(&out->words) * ECS_SIZEOF(uint32_t));
    ecs_vec_fini_t(NULL, &kinds, uint32_t);
done:
    out->valid = out->valid && (ecs_vec_count(&out->roots) > 0 || out->regions ||
        ecs_vec_count(&a->stations) > 0);
    out->base_items = ecs_vec_count(&out->items);
    ecs_os_free(b.cpu);
    ecs_os_free(b.scatter);
    box_pcg_build_fini(&b);
}

uint64_t box_pcg_gpu_mask(
    const uint32_t *n)
{
    return (uint64_t)n[BOX_PCG_N_MASK] | ((uint64_t)n[BOX_PCG_N_MASK_HI] << 32);
}

const uint32_t* box_pcg_gpu_node(
    const box_pcg_gpu_t *p,
    int32_t node)
{
    const uint32_t *w = ecs_vec_first_t(&p->words, uint32_t);
    const uint32_t *result = NULL;
    if (w && node >= 0 && (uint32_t)node < w[BOX_PCG_H_NODE_COUNT]) {
        result = &w[w[BOX_PCG_H_NODES] + (uint32_t)node * BOX_PCG_NODE_WORDS];
    }

    return result;
}

uint32_t box_pcg_gpu_header(
    const box_pcg_gpu_t *p,
    int32_t word)
{
    const uint32_t *w = ecs_vec_first_t(&p->words, uint32_t);

    return w && word >= 0 && word < BOX_PCG_HEADER_WORDS ? w[word] : 0;
}
