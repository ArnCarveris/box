/**
 * @file terrain/query_control.c
 * @brief The materials of the query tiles of a Terrain with a biome: once a query of its
 * materials asks for them, each query tile evaluates the rule images of its stack over its window
 * grown by a cell and a texel, reads them back and resolves the control of its cells on the CPU,
 * as the GPU resolves the drawn tiles, which box_terrain_material and the script functions read.
 */

#include "query.h"
#include "../texture/texture.h"
#include <math.h>

/** Get the rectangle of the rule images of a query tile: its cells grown by a cell and a texel.
 *
 * @param s The settings of the query tiles
 * @param t The tile
 * @param window Receives x and z of the first texel and the meters across
 * @return Texels along an edge
 */
static int32_t box_terrain_query_rule_window(
    const box_terrain_query_settings_t *s,
    const box_terrain_query_tile_t *t,
    double window[3])
{
    double spacing = box_terrain_query_spacing(s, t->level);
    double edge = box_terrain_query_edge(s, t->level);
    int32_t texels = box_terrain_resolve_texels(BOX_TERRAIN_QUERY_CONTROL_CELLS,
        BOX_TERRAIN_QUERY_CELL);
    double margin = spacing * (double)(BOX_TERRAIN_QUERY_CELL + 1);
    window[0] = (double)t->ix * edge - margin;
    window[1] = (double)t->iz * edge - margin;
    window[2] = spacing * (double)(texels - 1);

    return texels;
}

bool box_terrain_query_controlled(
    const box_terrain_query_t *q,
    const box_terrain_query_tile_t *t)
{
    return !q->controlled || (t->control && t->control->cells.ids);
}

/** Delete the rule images of a control.
 *
 * @param world The world or a stage
 * @param c The control
 * @param entities Whether to delete the texture entities
 */
static void box_terrain_query_rules_clear(
    ecs_world_t *world,
    box_terrain_query_control_t *c,
    bool entities)
{
    int32_t i;
    for (i = 0; i < c->rule_count; i ++) {
        if (entities && c->rules[i] && !ecs_is_fini(world) && ecs_is_alive(world, c->rules[i])) {
            ecs_delete(world, c->rules[i]);
        }

        c->rules[i] = 0;
    }

    c->rule_count = 0;
}

void box_terrain_query_control_drop(
    ecs_world_t *world,
    box_terrain_query_tile_t *t,
    bool entities)
{
    box_terrain_query_control_t *c = t->control;
    if (c) {
        box_terrain_query_rules_clear(world, c, entities);
        box_terrain_control_fini(&c->cells);
        ecs_os_free(c);
        t->control = NULL;
    }
}

/** Compose the stack of a query tile from the palette and the areas that touch its rule window
 * and make its rule images, keeping those it has when they read the same nodes.
 *
 * @param world The world
 * @param q The tiles of the terrain
 * @param p The palette of the terrain
 * @param t The tile
 */
static void box_terrain_query_compose(
    ecs_world_t *world,
    box_terrain_query_t *q,
    const TerrainPalette *p,
    box_terrain_query_tile_t *t)
{
    const box_terrain_query_settings_t *s = &q->settings;
    box_terrain_query_control_t *c = t->control;
    box_terrain_area_t *areas[BOX_TERRAIN_TILE_AREAS];
    ecs_entity_t nodes[BOX_TERRAIN_TILE_RULES];
    double window[3], rect[4];
    int32_t i, j, count = 0, n;
    if (!c) {
        c = t->control = ecs_os_calloc_t(box_terrain_query_control_t);
    }

    uint32_t before = c->stack.hash;
    c->texels = box_terrain_query_rule_window(s, t, window);
    ecs_os_memcpy_n(c->window, window, double, 3);
    rect[0] = window[0];
    rect[1] = window[1];
    rect[2] = window[0] + window[2];
    rect[3] = window[1] + window[2];
    n = box_terrain_tile_compose(p, rect, &c->stack, areas);
    for (i = 0; i < p->rules && count < BOX_TERRAIN_TILE_RULES; i ++) {
        nodes[count ++] = p->outputs[i];
    }

    for (i = 0; i < n; i ++) {
        for (j = 0; j < areas[i]->images && count < BOX_TERRAIN_TILE_RULES; j ++) {
            nodes[count ++] = areas[i]->outputs[j];
        }
    }

    bool same = count == c->rule_count;
    for (i = 0; i < count && same; i ++) {
        const TextureGraph *g = c->rules[i] && ecs_is_alive(world, c->rules[i])
            ? ecs_get(world, c->rules[i], TextureGraph) : NULL;
        same = g && g->output == nodes[i];
    }

    if (!same) {
        ecs_entity_t chain = t->chain ? t->chain->output : 0;
        box_terrain_match_rules(world, NULL, c->rules, c->rule_count, nodes, count);
        for (i = 0; i < count; i ++) {
            if (c->rules[i]) {
                box_terrain_graph_heights(world, c->rules[i], s->height, chain);
                continue;
            }

            ecs_entity_t g = ecs_new_w_pair(world, EcsChildOf, q->set.container);
            ecs_set(world, g, TextureGraph, {
                .output = nodes[i],
                .width = c->texels,
                .height = c->texels,
                .domain = DomainWorld,
                .window = {
                    .x = window[0],
                    .z = window[1],
                    .width = (float)window[2],
                    .depth = (float)window[2]
                },
                .format = GraphLinear,
                .priority = (float)-t->distance
            });
            ecs_get(world, g, TextureEntry)->texture->base_only = true;
            ecs_set(world, g, TextureReadback, { .level = 0, .keep = true });
            box_terrain_graph_heights(world, g, s->height, chain);
            c->rules[i] = g;
        }

        c->rule_count = count;
    }

    if (!same || before != c->stack.hash) {
        c->key = 0;
        q->control_pending = true;
    }
}

/** Resolve the control of a query tile from the copies of its rule images when they changed.
 *
 * @param world The world
 * @param p The palette of the terrain
 * @param t The tile, with its rule images
 * @return Whether its control changed
 */
static bool box_terrain_query_resolve(
    const ecs_world_t *world,
    const TerrainPalette *p,
    box_terrain_query_tile_t *t)
{
    box_terrain_query_control_t *c = t->control;
    box_texture_copy_t copy;
    uint64_t key = box_hash_bytes(BOX_HASH_SEED, &c->stack.hash, ECS_SIZEOF(uint32_t));
    int32_t i, x, z, n = c->texels * c->texels;
    bool result = false;
    for (i = 0; i < c->rule_count; i ++) {
        const TextureStatus *status = ecs_get(world, c->rules[i], TextureStatus);
        if (!status || status->state != LoadReady ||
            !box_texture_readback(world, c->rules[i], &copy) || copy.revision < status->revision ||
            copy.width != c->texels || copy.height != c->texels)
        {
            goto done;
        }

        uint64_t v[2] = { c->rules[i], (uint64_t)(uint32_t)copy.revision };
        key = box_hash_bytes(key, v, ECS_SIZEOF(v));
    }

    key |= 1u;
    if (key == c->key) {
        goto done;
    }

    uint8_t *rules = ecs_os_malloc_n(uint8_t, (int64_t)c->rule_count * n * 4);
    for (i = 0; i < c->rule_count; i ++) {
        box_texture_readback(world, c->rules[i], &copy);
        uint8_t *image = &rules[(size_t)i * (size_t)n * 4u];
        if (copy.format == ReadbackRGBA8) {
            ecs_os_memcpy(image, copy.data, n * 4);
            continue;
        }

        for (z = 0; z < c->texels; z ++) {
            for (x = 0; x < c->texels; x ++) {
                float v[4];
                int32_t k;
                box_texture_copy_texel(&copy, x, z, v);
                for (k = 0; k < 4; k ++) {
                    image[(z * c->texels + x) * 4 + k] = box_texture_cpu_byte((double)v[k]);
                }
            }
        }
    }

    box_terrain_control_fini(&c->cells);
    c->cells.cells = BOX_TERRAIN_QUERY_CONTROL_CELLS;
    c->cells.cell = BOX_TERRAIN_QUERY_CELL;
    box_terrain_control_compact(&c->stack, rules, &c->cells);
    ecs_os_memcpy_n(c->materials, p->materials, ecs_entity_t, BOX_TERRAIN_MATERIALS);
    c->key = key;
    ecs_os_free(rules);
    result = true;
done:
    return result;
}

bool box_terrain_query_control_update(
    ecs_world_t *world,
    box_terrain_query_t *q,
    const box_terrain_frame_t *f)
{
    const TerrainPalette *p = q->control && f->palette
        ? ecs_get(world, f->entity, TerrainPalette) : NULL;
    const box_textures_t *textures = box_textures_get(world);
    uint32_t serial = textures ? textures->readback_serial : 0;
    int32_t i, count = box_terrain_tileset_count(&q->set), budget = q->settings.budget;
    bool result = false;
    if (!p || !p->rules) {
        for (i = 0; i < count; i ++) {
            box_terrain_query_tile_t *t = box_terrain_tileset_get(&q->set, i);
            result |= t->control != NULL;
            box_terrain_query_control_drop(world, t, true);
        }

        q->control_stack = 0;
        q->control_pending = false;
        q->controlled = false;
        goto done;
    }

    result = !q->controlled;
    q->controlled = true;
    bool repalette = p->stack != q->control_stack;
    bool edited = p->areas && ecs_vec_count(&p->areas->dirty);
    q->control_stack = p->stack;
    for (i = 0; i < count; i ++) {
        box_terrain_query_tile_t *t = box_terrain_tileset_get(&q->set, i);
        bool compose = !t->control || repalette;
        if (!compose && edited) {
            const double *w = t->control->window;
            double rect[4] = { w[0], w[1], w[0] + w[2], w[1] + w[2] };
            compose = box_terrain_areas_touch(p, rect);
        }

        if (compose) {
            box_terrain_query_compose(world, q, p, t);
        }
    }

    if (serial == q->control_serial && !q->control_pending) {
        goto done;
    }

    q->control_serial = serial;
    q->control_pending = false;
    int32_t start = q->control_cursor;
    for (i = 0; i < count; i ++) {
        int32_t index = (start + i) % count;
        box_terrain_query_tile_t *t = box_terrain_tileset_get(&q->set, index);
        if (box_terrain_query_resolve(world, p, t)) {
            result = true;
            if (!-- budget || (f->deadline && ecs_os_now() >= f->deadline)) {
                q->control_cursor = index + 1;
                q->control_pending = i + 1 < count;
                break;
            }
        }
    }

done:
    return result;
}

/** Sample the control of a query tile at a point: the materials of the cell it is in and their
 * weights bilinear between the texels of the cell.
 *
 * @param q The tiles of the terrain
 * @param t The tile, with a resolved control
 * @param x X in the frame of the terrain
 * @param z Z in the frame of the terrain
 * @param materials Receives the material of each slot of the cell, 0 for an empty slot
 * @param weights Receives the weight of each slot
 */
static void box_terrain_query_control_sample(
    const box_terrain_query_t *q,
    const box_terrain_query_tile_t *t,
    double x,
    double z,
    ecs_entity_t materials[4],
    float weights[4])
{
    const box_terrain_query_control_t *c = t->control;
    int32_t cells = c->cells.cells, side = c->cells.cell + 1, k;
    double edge = box_terrain_query_edge(&q->settings, t->level);
    double size = edge / (double)cells;
    double lx = (x - (double)t->ix * edge) / size, lz = (z - (double)t->iz * edge) / size;
    int32_t cx = (int32_t)floor(lx), cz = (int32_t)floor(lz);
    cx = cx < 0 ? 0 : cx >= cells ? cells - 1 : cx;
    cz = cz < 0 ? 0 : cz >= cells ? cells - 1 : cz;
    double fx = fmin(fmax(lx - (double)cx, 0.0), 1.0) * (double)c->cells.cell;
    double fz = fmin(fmax(lz - (double)cz, 0.0), 1.0) * (double)c->cells.cell;
    int32_t tx = (int32_t)floor(fx), tz = (int32_t)floor(fz);
    tx = tx >= side - 1 ? side - 2 : tx;
    tz = tz >= side - 1 ? side - 2 : tz;
    float ax = (float)(fx - (double)tx), az = (float)(fz - (double)tz);
    int32_t index = cz * cells + cx;
    const float *w = &c->cells.weights[(size_t)index * (size_t)(side * side) * 4u];
    const uint8_t *ids = &c->cells.ids[index * 4];
    for (k = 0; k < 4; k ++) {
        float w00 = w[(tz * side + tx) * 4 + k], w10 = w[(tz * side + tx + 1) * 4 + k];
        float w01 = w[((tz + 1) * side + tx) * 4 + k];
        float w11 = w[((tz + 1) * side + tx + 1) * 4 + k];
        float top = w00 + (w10 - w00) * ax, bottom = w01 + (w11 - w01) * ax;
        bool empty = ids[k] == BOX_TERRAIN_NO_ID || ids[k] >= BOX_TERRAIN_MATERIALS;
        materials[k] = empty ? 0 : c->materials[ids[k]];
        weights[k] = empty || !materials[k] ? 0.0f : top + (bottom - top) * az;
    }
}

bool box_terrain_material(
    const ecs_world_t *world,
    ecs_entity_t terrain,
    double x,
    double z,
    ecs_entity_t materials[4],
    float weights[4])
{
    const box_terrain_query_t *q = box_terrain_query_get(world, terrain);
    ecs_entity_t m[4] = {0};
    float w[4] = {0};
    int32_t l, i, j, n = 0;
    bool result = false;
    for (i = 0; i < 4; i ++) {
        materials[i] = 0;
        weights[i] = 0.0f;
    }

    if (!q || !isfinite(x) || !isfinite(z) || !box_terrain_query_within(&q->settings, x, z)) {
        goto done;
    }

    if (!q->control) {
        ECS_CONST_CAST(box_terrain_query_t*, q)->control = true;
    }

    for (l = 0; l < BOX_TERRAIN_QUERY_LEVELS && !result; l ++) {
        double edge = box_terrain_query_edge(&q->settings, l);
        const box_terrain_query_tile_t *t = box_terrain_query_find(q, l,
            box_terrain_query_index(x, edge), box_terrain_query_index(z, edge));
        result = t && t->control && t->control->cells.ids;
        if (result) {
            box_terrain_query_control_sample(q, t, x, z, m, w);
        }
    }

    for (i = 0; i < 4; i ++) {
        if (!m[i] || !(w[i] > 0.0f)) {
            continue;
        }

        j = 0;
        while (j < n && materials[j] != m[i]) {
            j ++;
        }

        if (j == n) {
            materials[n ++] = m[i];
        }

        weights[j] += w[i];
    }

    for (i = 1; i < n; i ++) {
        for (j = i; j > 0 && weights[j - 1] < weights[j]; j --) {
            ecs_entity_t me = materials[j];
            float we = weights[j];
            materials[j] = materials[j - 1];
            weights[j] = weights[j - 1];
            materials[j - 1] = me;
            weights[j - 1] = we;
        }
    }

done:
    return result;
}

bool box_terrain_material_weight(
    const ecs_world_t *world,
    ecs_entity_t terrain,
    double x,
    double z,
    ecs_entity_t material,
    float *out)
{
    ecs_entity_t m[4];
    float w[4], sum = 0.0f;
    int32_t i;
    bool result = box_terrain_material(world, terrain, x, z, m, w);
    for (i = 0; i < 4; i ++) {
        sum += material && m[i] == material ? w[i] : 0.0f;
    }

    if (out) {
        *out = sum;
    }

    return result;
}

bool box_terrain_deficit(
    const ecs_world_t *world,
    ecs_entity_t terrain,
    double x,
    double z,
    float *out)
{
    const box_terrain_query_t *q = box_terrain_query_get(world, terrain);
    float deficit = 0.0f;
    int32_t l;
    bool result = false;
    if (!q || !isfinite(x) || !isfinite(z) || !box_terrain_query_within(&q->settings, x, z)) {
        goto done;
    }

    if (!q->control) {
        ECS_CONST_CAST(box_terrain_query_t*, q)->control = true;
    }

    for (l = 0; l < BOX_TERRAIN_QUERY_LEVELS && !result; l ++) {
        double edge = box_terrain_query_edge(&q->settings, l);
        const box_terrain_query_tile_t *t = box_terrain_query_find(q, l,
            box_terrain_query_index(x, edge), box_terrain_query_index(z, edge));
        result = t && t->control && t->control->cells.deficits;
        if (result) {
            const box_terrain_control_t *c = &t->control->cells;
            double size = edge / (double)c->cells;
            int32_t cx = (int32_t)floor((x - (double)t->ix * edge) / size);
            int32_t cz = (int32_t)floor((z - (double)t->iz * edge) / size);
            cx = cx < 0 ? 0 : cx >= c->cells ? c->cells - 1 : cx;
            cz = cz < 0 ? 0 : cz >= c->cells ? c->cells - 1 : cz;
            deficit = c->deficits[cz * c->cells + cx];
        }
    }

done:
    if (out) {
        *out = deficit;
    }

    return result;
}
