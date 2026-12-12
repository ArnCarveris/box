/**
 * @file pcg/area.c
 * @brief pcg.Area: a rule started on a region, evaluated in chunks within a budget, its instances
 * named children of the area diffed by id. The chunks are the loaded cells of a ChunkGrid on the
 * entity or tiles over its shape; each keeps what lands in it, so neighbors join without doubles.
 */

#include "pcg.h"
#include "../terrain/terrain.h"
#include "../terrain/tileset.h"
#include <math.h>
#include <stdlib.h>

ECS_TAG_DECLARE(PcgRule);
ECS_TAG_DECLARE(PcgPlaced);

/** Tiles of an area without a ChunkGrid at most, beyond which it is invalid */
#define BOX_PCG_AREA_TILES (65536)

/** A chunk of an area: a cell of its grid or a tile over its shape */
typedef struct box_pcg_chunk_t {
    int64_t key;               /**< Key of the chunk in the area */
    double rect[4];            /**< Absolute x0, z0, x1, z1 */
    bool dirty;                /**< Waits for an evaluation */
    bool queued;               /**< In the queue of the area */
    bool done;                 /**< Evaluated at least once */
    uint64_t ground;           /**< Fingerprint of the ground it read */
    uint64_t seen;             /**< Refresh of the tiles that last found it */
    ecs_vec_t entities;        /**< ecs_entity_t of its instances */
} box_pcg_chunk_t;

/** The runtime of a pcg.Area */
typedef struct box_pcg_area_t {
    ecs_map_t chunks;          /**< Key to box_pcg_chunk_t* */
    ecs_map_t owners;          /**< Instance entity to the key of the chunk that holds it */
    ecs_vec_t queue;           /**< int64_t keys of the chunks waiting for an evaluation */
    box_pcg_program_t program; /**< The rules it runs */
    bool compiled;             /**< Whether program holds a compilation */
    uint64_t revision;         /**< Revision of the rules program was compiled at */
    ecs_entity_t rule;         /**< Rule program was compiled from */
    bool materials;            /**< Whether program was compiled with the material rules */
    uint64_t inputs;           /**< Hash of what every chunk depends on */
    uint64_t terrain;          /**< box_terrain_revision of the last check of the ground */
    uint64_t seen;             /**< Refresh of the tiles */
    bool scanned;              /**< Whether the loaded cells of its grid were added */
    box_pcg_shape_t shape;     /**< Its region */
    uint64_t shape_hash;       /**< Hash of what the shape was measured from */
    ecs_entity_t ground;       /**< Its ground terrain */
    double anchor[3];          /**< World position of the entity */
    int32_t instances;         /**< Instances of all chunks */
    int32_t evaluations;       /**< Chunk evaluations */
} box_pcg_area_t;

/** Engine state of a pcg.Area, added with it */
typedef struct PcgAreaState {
    box_pcg_area_t *area;      /**< The runtime, created by the first run of the system */
} PcgAreaState;

static ECS_COMPONENT_DECLARE(PcgAreaState);

/** What the observers of the rules share with the system */
typedef struct box_pcg_ctx_t {
    uint64_t revision;         /**< Raised by a change of any rule, production or material */
} box_pcg_ctx_t;

/** Get the key of a chunk.
 *
 * @param cx Column of the chunk
 * @param cz Row of the chunk
 * @return The key
 */
static int64_t box_pcg_chunk_key(
    int64_t cx,
    int64_t cz)
{
    return (int64_t)(((uint64_t)(uint32_t)(int32_t)cx << 32) | (uint64_t)(uint32_t)(int32_t)cz);
}

/** Queue a chunk for an evaluation.
 *
 * @param a The area
 * @param c The chunk
 */
static void box_pcg_chunk_dirty(
    box_pcg_area_t *a,
    box_pcg_chunk_t *c)
{
    c->dirty = true;
    if (!c->queued) {
        c->queued = true;
        *ecs_vec_append_t(NULL, &a->queue, int64_t) = c->key;
    }
}

/** Get a chunk of an area, made when missing.
 *
 * @param a The area
 * @param key Key of the chunk
 * @param rect Absolute rectangle of the chunk
 * @return The chunk
 */
static box_pcg_chunk_t* box_pcg_chunk_ensure(
    box_pcg_area_t *a,
    int64_t key,
    const double rect[4])
{
    box_pcg_chunk_t *c = ecs_map_get_deref(&a->chunks, box_pcg_chunk_t, key);
    if (!c) {
        c = ecs_os_calloc_t(box_pcg_chunk_t);
        c->key = key;
        ecs_os_memcpy_n(c->rect, rect, double, 4);
        ecs_vec_init_t(NULL, &c->entities, ecs_entity_t, 0);
        ecs_map_insert_ptr(&a->chunks, key, c);
        box_pcg_chunk_dirty(a, c);
    }

    return c;
}

/** Release the instances a chunk holds.
 *
 * @param world The world
 * @param a The area
 * @param c The chunk
 * @param deleting Whether the instances go with the area entity, which deletes them
 * @return Instances released
 */
static int32_t box_pcg_chunk_clear(
    ecs_world_t *world,
    box_pcg_area_t *a,
    box_pcg_chunk_t *c,
    bool deleting)
{
    const ecs_entity_t *e = ecs_vec_first_t(&c->entities, ecs_entity_t);
    int32_t i, result = 0;
    for (i = 0; i < ecs_vec_count(&c->entities); i ++) {
        const ecs_map_val_t *owner = ecs_map_get(&a->owners, e[i]);
        if (owner && (int64_t)*owner == c->key) {
            ecs_map_remove(&a->owners, e[i]);
            if (!deleting) {
                box_pcg_release(world, e[i], PcgPlaced);
            }

            result ++;
        }
    }

    ecs_vec_clear(&c->entities);
    a->instances -= result;

    return result;
}

/** Remove a chunk of an area and release its instances.
 *
 * @param world The world
 * @param a The area
 * @param key Key of the chunk
 * @param deleting Whether the instances go with the area entity
 */
static void box_pcg_chunk_remove(
    ecs_world_t *world,
    box_pcg_area_t *a,
    int64_t key,
    bool deleting)
{
    box_pcg_chunk_t *c = ecs_map_get_deref(&a->chunks, box_pcg_chunk_t, key);
    if (c) {
        box_pcg_chunk_clear(world, a, c, deleting);
        ecs_vec_fini_t(NULL, &c->entities, ecs_entity_t);
        ecs_map_remove(&a->chunks, key);
        ecs_os_free(c);
    }
}

/** Free the runtime of an area, releasing its instances unless they go with the entity.
 *
 * @param world The world
 * @param a The area
 * @param deleting Whether the instances go with the area entity
 */
static void box_pcg_area_free(
    ecs_world_t *world,
    box_pcg_area_t *a,
    bool deleting)
{
    ecs_vec_t keys;
    int32_t i;
    ecs_vec_init_t(NULL, &keys, int64_t, 0);
    ecs_map_iter_t it = ecs_map_iter(&a->chunks);
    while (ecs_map_next(&it)) {
        *ecs_vec_append_t(NULL, &keys, int64_t) = (int64_t)ecs_map_key(&it);
    }

    for (i = 0; i < ecs_vec_count(&keys); i ++) {
        box_pcg_chunk_remove(world, a, *ecs_vec_get_t(&keys, int64_t, i), deleting);
    }

    ecs_vec_fini_t(NULL, &keys, int64_t);
    ecs_map_fini(&a->chunks);
    ecs_map_fini(&a->owners);
    ecs_vec_fini_t(NULL, &a->queue, int64_t);
    box_pcg_program_fini(&a->program);
    box_pcg_shape_fini(&a->shape);
    ecs_os_free(a);
}

/** Construct PcgAreaState values without a runtime.
 *
 * @param ptr The components
 * @param count Number of components
 * @param ti Type info
 */
static void box_pcg_state_ctor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    (void)ti;
    ecs_os_memset(ptr, 0, ECS_SIZEOF(PcgAreaState) * count);
}

/** Free the runtimes of PcgAreaState values, without deleting the instances.
 *
 * @param ptr The components
 * @param count Number of components
 * @param ti Type info
 */
static void box_pcg_state_dtor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    PcgAreaState *values = ptr;
    int32_t i;
    (void)ti;
    for (i = 0; i < count; i ++) {
        if (values[i].area) {
            box_pcg_area_free(NULL, values[i].area, true);
            values[i].area = NULL;
        }
    }
}

/** Move PcgAreaState values, the runtime with them.
 *
 * @param dst_ptr The destination components, constructed
 * @param src_ptr The source components, left without a runtime
 * @param count Number of components
 * @param ti Type info
 */
static void box_pcg_state_move(
    void *dst_ptr,
    void *src_ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    PcgAreaState *dst = dst_ptr, *src = src_ptr;
    int32_t i;
    box_pcg_state_dtor(dst_ptr, count, ti);
    for (i = 0; i < count; i ++) {
        dst[i] = src[i];
        src[i].area = NULL;
    }
}

/** Copy PcgAreaState values as new ones: the instances belong to the source.
 *
 * @param dst_ptr The destination components, constructed
 * @param src_ptr The source components
 * @param count Number of components
 * @param ti Type info
 */
static void box_pcg_state_copy(
    void *dst_ptr,
    const void *src_ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    (void)src_ptr;
    box_pcg_state_dtor(dst_ptr, count, ti);
    box_pcg_state_ctor(dst_ptr, count, ti);
}

/** Release the instances of areas whose pcg.Area is removed, unless the entity is deleted with
 * them.
 *
 * @param it The iterator
 */
static void box_pcg_area_on_remove(
    ecs_iter_t *it)
{
    int32_t i;
    if (ecs_is_fini(it->world)) {
        goto done;
    }

    for (i = 0; i < it->count; i ++) {
        PcgAreaState *s = ecs_get_mut(it->world, it->entities[i], PcgAreaState);
        if (s && s->area) {
            box_pcg_area_t *a = s->area;
            s->area = NULL;
            box_pcg_area_free(it->world, a, false);
        }
    }

done:
    return;
}

/** Raise the revision of the rules for a change of a production, a rule or a condition.
 *
 * @param it The iterator, its ctx the shared state
 */
static void box_pcg_rules_changed(
    ecs_iter_t *it)
{
    box_pcg_ctx_t *ctx = it->ctx;
    if (!box_types_fini(it->world)) {
        ctx->revision ++;
    }
}

/** Find the entity whose shape is the region of an area, and the width of its band.
 *
 * @param world The world
 * @param e The area entity
 * @param config The area
 * @param width Receives the width of the band along an outline
 * @return The shape entity, 0 for none
 */
static ecs_entity_t box_pcg_area_shape(
    const ecs_world_t *world,
    ecs_entity_t e,
    const PcgArea *config,
    float *width)
{
    const TerrainArea *ta = ecs_id(TerrainArea) ? ecs_get(world, e, TerrainArea) : NULL;
    ecs_entity_t result = 0;
    *width = 0;
    if (config->shape) {
        result = config->shape;
    } else if (ta) {
        result = ta->shape ? ta->shape : e;
        *width = ta->width;
    } else if (ecs_has(world, e, Path2D) || ecs_has(world, e, Path3D) ||
        (ecs_id(Ellipse) && ecs_has(world, e, Ellipse)) ||
        (ecs_id(Rectangle) && ecs_has(world, e, Rectangle)))
    {
        result = e;
    }

    return result;
}

/** Find the terrain an area places on: its ground, else its nearest Terrain ancestor.
 *
 * @param world The world
 * @param e The area entity
 * @param config The area
 * @return The terrain, 0 for the plane
 */
static ecs_entity_t box_pcg_area_ground(
    const ecs_world_t *world,
    ecs_entity_t e,
    const PcgArea *config)
{
    ecs_entity_t result = box_pcg_terrain(world, config->ground);
    ecs_entity_t cur = config->ground ? 0 : ecs_get_parent(world, e);
    while (cur && !result) {
        result = box_pcg_terrain(world, cur);
        cur = ecs_get_parent(world, cur);
    }

    return result;
}

/** Hash the fields of an area that its chunks depend on.
 *
 * @param config The area
 * @param h The running hash
 * @return The hash
 */
static uint64_t box_pcg_config_hash(
    const PcgArea *config,
    uint64_t h)
{
    h = box_hash_bytes(h, &config->rule, ECS_SIZEOF(ecs_entity_t));
    h = box_hash_bytes(h, &config->seed, ECS_SIZEOF(int32_t));
    h = box_hash_bytes(h, &config->ground, ECS_SIZEOF(ecs_entity_t));
    h = box_hash_bytes(h, &config->shape, ECS_SIZEOF(ecs_entity_t));
    h = box_hash_bytes(h, &config->materials, ECS_SIZEOF(bool));
    h = box_hash_bytes(h, &config->chunk, ECS_SIZEOF(float));
    h = box_hash_bytes(h, &config->cap, ECS_SIZEOF(int32_t));

    return h;
}

/** Bring the program, shape, ground and anchor of an area up to date and dirty every chunk when
 * any of them changed.
 *
 * @param world The world
 * @param e The area entity
 * @param config The area
 * @param a The area runtime
 * @param revision Revision of the rules
 */
static void box_pcg_area_inputs(
    ecs_world_t *world,
    ecs_entity_t e,
    const PcgArea *config,
    box_pcg_area_t *a,
    uint64_t revision)
{
    WorldTransform t;
    float width = 0;
    int32_t i;
    bool first = !a->compiled;
    if (!a->compiled || a->revision != revision || a->rule != config->rule ||
        a->materials != config->materials)
    {
        box_pcg_program_fini(&a->program);
        box_pcg_compile(world, config, &a->program);
        a->compiled = true;
        a->revision = revision;
        a->rule = config->rule;
        a->materials = config->materials;
    }

    ecs_entity_t shape = box_pcg_area_shape(world, e, config, &width);
    uint64_t sh = box_hash_bytes(BOX_HASH_SEED, &shape, ECS_SIZEOF(ecs_entity_t));
    sh = box_hash_bytes(sh, &width, ECS_SIZEOF(float));
    if (shape && ecs_is_alive(world, shape)) {
        sh = box_terrain_shape_hash(world, shape, sh);
    }

    if (sh != a->shape_hash || first) {
        a->shape_hash = sh;
        box_pcg_shape_fini(&a->shape);
        if (shape) {
            box_pcg_shape_init(world, shape, width, &a->shape);
        }
    }

    box_terrain_transform(world, e, &t);
    a->ground = box_pcg_area_ground(world, e, config);
    uint64_t h = box_pcg_config_hash(config, BOX_HASH_SEED);
    h = box_hash_bytes(h, &a->program.hash, ECS_SIZEOF(uint64_t));
    h = box_hash_bytes(h, &shape, ECS_SIZEOF(ecs_entity_t));
    h = box_pcg_shape_hash(&a->shape, h);
    h = box_hash_bytes(h, &a->ground, ECS_SIZEOF(ecs_entity_t));
    h = box_hash_bytes(h, t.position, ECS_SIZEOF(dvec3));
    for (i = 0; i < 3; i ++) {
        a->anchor[i] = t.position[i];
    }

    if (a->ground) {
        double frame[3];
        box_terrain_origin(world, a->ground, frame);
        h = box_hash_bytes(h, frame, ECS_SIZEOF(frame));
    }

    if (h != a->inputs) {
        a->inputs = h;
        ecs_map_iter_t it = ecs_map_iter(&a->chunks);
        while (ecs_map_next(&it)) {
            box_pcg_chunk_dirty(a, ecs_map_ptr(&it));
        }
    }
}

/** Make the chunks of an area without a grid: the tiles over its shape, removing those that no
 * longer touch it.
 *
 * @param world The world
 * @param config The area
 * @param a The area runtime
 * @return Whether the tiles fit, false for an area too large or without a shape
 */
static bool box_pcg_area_tiles(
    ecs_world_t *world,
    const PcgArea *config,
    box_pcg_area_t *a)
{
    double size = config->chunk > 0 && isfinite(config->chunk) ? (double)config->chunk : 64.0;
    const double *b = a->shape.bounds;
    int64_t x0 = 0, x1 = -1, z0 = 0, z1 = -1, cx, cz;
    bool result = a->shape.valid;
    if (result) {
        x0 = (int64_t)floor(b[0] / size);
        x1 = (int64_t)floor(b[2] / size);
        z0 = (int64_t)floor(b[1] / size);
        z1 = (int64_t)floor(b[3] / size);
        result = (double)(x1 - x0 + 1) * (double)(z1 - z0 + 1) <= BOX_PCG_AREA_TILES;
    }

    a->seen ++;
    for (cz = z0; cz <= z1 && result; cz ++) {
        for (cx = x0; cx <= x1; cx ++) {
            double rect[4] = { (double)cx * size, (double)cz * size,
                (double)(cx + 1) * size, (double)(cz + 1) * size };
            box_pcg_chunk_ensure(a, box_pcg_chunk_key(cx, cz), rect)->seen = a->seen;
        }
    }

    ecs_vec_t stale;
    ecs_vec_init_t(NULL, &stale, int64_t, 0);
    ecs_map_iter_t it = ecs_map_iter(&a->chunks);
    while (ecs_map_next(&it)) {
        box_pcg_chunk_t *c = ecs_map_ptr(&it);
        if (c->seen != a->seen) {
            *ecs_vec_append_t(NULL, &stale, int64_t) = c->key;
        }
    }

    for (cx = 0; cx < ecs_vec_count(&stale); cx ++) {
        box_pcg_chunk_remove(world, a, *ecs_vec_get_t(&stale, int64_t, (int32_t)cx), false);
    }

    ecs_vec_fini_t(NULL, &stale, int64_t);

    return result;
}

/** Add a loaded cell of the grid of an area as a chunk.
 *
 * @param a The area runtime
 * @param cell The cell
 */
static void box_pcg_area_cell(
    box_pcg_area_t *a,
    const ChunkGridCell *cell)
{
    double rect[4] = {
        (double)cell->cell[0] * (double)cell->size[0],
        (double)cell->cell[2] * (double)cell->size[2],
        (double)(cell->cell[0] + 1) * (double)cell->size[0],
        (double)(cell->cell[2] + 1) * (double)cell->size[2]
    };
    if (cell->size[0] > 0 && cell->size[2] > 0 && !cell->cell[1]) {
        box_pcg_chunk_ensure(a, box_pcg_chunk_key(cell->cell[0], cell->cell[2]), rect);
    }
}

/** Add the cells its grid loaded before the area had a runtime.
 *
 * @param world The world
 * @param e The area entity
 * @param a The area runtime
 */
static void box_pcg_area_scan(
    const ecs_world_t *world,
    ecs_entity_t e,
    box_pcg_area_t *a)
{
    int32_t i;
    ecs_iter_t it = ecs_children(world, e);
    while (ecs_children_next(&it)) {
        for (i = 0; i < it.count; i ++) {
            const ChunkGridCell *cell = ecs_get(world, it.entities[i], ChunkGridCell);
            if (cell) {
                box_pcg_area_cell(a, cell);
            }
        }
    }

    a->scanned = true;
}

/** Get the runtime of the area that is the parent of a cell, when it has one.
 *
 * @param world The world
 * @param cell The cell entity
 * @return The runtime, NULL for none
 */
static box_pcg_area_t* box_pcg_cell_area(
    ecs_world_t *world,
    ecs_entity_t cell)
{
    ecs_entity_t parent = ecs_get_parent(world, cell);
    PcgAreaState *s = parent && ecs_has(world, parent, PcgArea) ?
        ecs_get_mut(world, parent, PcgAreaState) : NULL;

    return s ? s->area : NULL;
}

/** Add the cells a grid loads to its area as chunks.
 *
 * @param it The iterator
 */
static void box_pcg_cell_set(
    ecs_iter_t *it)
{
    const ChunkGridCell *cells = ecs_field(it, ChunkGridCell, 0);
    int32_t i;
    for (i = 0; i < it->count; i ++) {
        box_pcg_area_t *a = box_pcg_cell_area(it->world, it->entities[i]);
        if (a && a->scanned) {
            box_pcg_area_cell(a, &cells[i]);
        }
    }
}

/** Remove the cells a grid unloads from its area, with their instances.
 *
 * @param it The iterator
 */
static void box_pcg_cell_remove(
    ecs_iter_t *it)
{
    const ChunkGridCell *cells = ecs_field(it, ChunkGridCell, 0);
    int32_t i;
    if (ecs_is_fini(it->world)) {
        goto done;
    }

    for (i = 0; i < it->count; i ++) {
        box_pcg_area_t *a = box_pcg_cell_area(it->world, it->entities[i]);
        if (a) {
            box_pcg_chunk_remove(it->world, a,
                box_pcg_chunk_key(cells[i].cell[0], cells[i].cell[2]), false);
        }
    }

done:
    return;
}

/** Fingerprint the ground a chunk reads.
 *
 * @param world The world
 * @param a The area runtime
 * @param c The chunk
 * @param out Receives the fingerprint
 * @return Whether the ground is resident
 */
static bool box_pcg_chunk_ground(
    const ecs_world_t *world,
    const box_pcg_area_t *a,
    const box_pcg_chunk_t *c,
    uint64_t *out)
{
    double frame[3], m = a->program.margin + 1.0;
    bool result = true;
    *out = 0;
    if (a->ground) {
        box_terrain_origin(world, a->ground, frame);
        result = box_terrain_signature(world, a->ground, c->rect[0] - m - frame[0],
            c->rect[1] - m - frame[2], c->rect[2] + m - frame[0], c->rect[3] + m - frame[2],
            out);
    }

    return result;
}

/** Dirty the evaluated chunks whose ground changed since their evaluation.
 *
 * @param world The world
 * @param a The area runtime
 */
static void box_pcg_area_terrain(
    const ecs_world_t *world,
    box_pcg_area_t *a)
{
    uint64_t revision = ecs_id(Terrain) ? box_terrain_revision(world) : 0;
    if (a->ground && revision != a->terrain) {
        a->terrain = revision;
        ecs_map_iter_t it = ecs_map_iter(&a->chunks);
        while (ecs_map_next(&it)) {
            box_pcg_chunk_t *c = ecs_map_ptr(&it);
            uint64_t h;
            if (c->done && !c->dirty && box_pcg_chunk_ground(world, a, c, &h) &&
                h != c->ground)
            {
                box_pcg_chunk_dirty(a, c);
            }
        }
    }
}

/** Evaluate a chunk and diff its instances by id.
 *
 * @param world The world
 * @param e The area entity
 * @param config The area
 * @param a The area runtime
 * @param c The chunk
 * @param status Counts the evaluation
 * @return Whether it evaluated, false while it waits for the ground
 */
static bool box_pcg_chunk_eval(
    ecs_world_t *world,
    ecs_entity_t e,
    const PcgArea *config,
    box_pcg_area_t *a,
    box_pcg_chunk_t *c,
    PcgStatus *status)
{
    box_pcg_ground_t ground;
    box_pcg_eval_t ev;
    ecs_vec_t placements, next;
    int32_t i, held = ecs_vec_count(&c->entities);
    box_pcg_ground_init(world, a->ground, a->anchor[1], &ground);
    if (a->program.materials && ground.terrain) {
        box_terrain_material_weight(world, ground.terrain, 0, 0, 0, NULL);
    }

    bool result = box_pcg_ground_ready(&ground, c->rect, a->program.margin + 1.0, true);
    if (!result) {
        goto done;
    }

    ecs_vec_init_t(NULL, &placements, box_pcg_placement_t, 0);
    ecs_vec_init_t(NULL, &next, ecs_entity_t, 0);
    box_pcg_eval_init(&ev, world, &a->program, &ground, c->rect, &placements);
    ev.shape = a->shape.valid ? &a->shape : NULL;
    ev.cap = config->cap > 0 ? config->cap - (a->instances - held) : 0;
    ev.cap = config->cap > 0 && ev.cap <= 0 ? -1 : ev.cap;
    if (ev.cap >= 0) {
        box_pcg_eval_run(&ev, config->seed);
    }

    box_pcg_placements_sort(&placements);
    status->created += box_pcg_named_apply(world, e, PcgPlaced, &placements, a->anchor,
        &next);
    status->candidates += ev.stats.candidates;
    status->thinned += ev.stats.thinned;
    status->filtered += ev.stats.filtered;

    const ecs_entity_t *n = ecs_vec_first_t(&next, ecs_entity_t);
    ecs_map_t kept;
    ecs_map_init(&kept, NULL);
    for (i = 0; i < ecs_vec_count(&next); i ++) {
        ecs_map_ensure(&kept, n[i]);
    }

    const ecs_entity_t *old = ecs_vec_first_t(&c->entities, ecs_entity_t);
    for (i = 0; i < held; i ++) {
        const ecs_map_val_t *owner = ecs_map_get(&a->owners, old[i]);
        if (!ecs_map_get(&kept, old[i]) && owner && (int64_t)*owner == c->key) {
            ecs_map_remove(&a->owners, old[i]);
            box_pcg_release(world, old[i], PcgPlaced);
            status->deleted ++;
            a->instances --;
        }
    }

    for (i = 0; i < ecs_vec_count(&next); i ++) {
        ecs_map_val_t *owner = ecs_map_get(&a->owners, n[i]);
        if (!owner) {
            ecs_map_insert(&a->owners, n[i], (ecs_map_val_t)c->key);
            a->instances ++;
        } else {
            *owner = (ecs_map_val_t)c->key;
        }
    }

    ecs_map_fini(&kept);
    ecs_vec_fini_t(NULL, &c->entities, ecs_entity_t);
    c->entities = next;
    ecs_vec_fini_t(NULL, &placements, box_pcg_placement_t);
    box_pcg_chunk_ground(world, a, c, &c->ground);
    c->done = true;
    c->dirty = false;
    a->evaluations ++;
done:
    return result;
}

/** Get the milliseconds an area may evaluate for this frame: what the budget of its grid left,
 * else its own budget; 0 for no limit.
 *
 * @param world The world
 * @param e The area entity
 * @param config The area
 * @return The milliseconds, negative when the grid used its budget
 */
static double box_pcg_area_budget(
    const ecs_world_t *world,
    ecs_entity_t e,
    const PcgArea *config)
{
    const ChunkGrid *grid = ecs_get(world, e, ChunkGrid);
    const ChunkGridStatus *gs = grid ? ecs_get(world, e, ChunkGridStatus) : NULL;
    double result = grid ? (double)grid->budget_ms : (double)config->budget_ms;
    if (grid && result > 0) {
        result -= gs ? (double)gs->time_ms : 0.0;
        result = result > 0 ? result : -1.0;
    }

    return result;
}

/** Evaluate the chunks of an area that wait, nearest the queue first, within the budget.
 *
 * @param world The world
 * @param e The area entity
 * @param config The area
 * @param a The area runtime
 * @param status Counts the evaluations
 */
static void box_pcg_area_run(
    ecs_world_t *world,
    ecs_entity_t e,
    const PcgArea *config,
    box_pcg_area_t *a,
    PcgStatus *status)
{
    double budget = box_pcg_area_budget(world, e, config);
    int32_t i, count = ecs_vec_count(&a->queue), evaluated = 0;
    ecs_vec_t left;
    ecs_time_t start;
    ecs_os_get_time(&start);
    ecs_vec_init_t(NULL, &left, int64_t, 0);
    for (i = 0; i < count; i ++) {
        int64_t key = *ecs_vec_get_t(&a->queue, int64_t, i);
        box_pcg_chunk_t *c = ecs_map_get_deref(&a->chunks, box_pcg_chunk_t, key);
        bool over = budget != 0 && evaluated &&
            ecs_time_measure(&(ecs_time_t){ start.sec, start.nanosec }) * 1000.0 >= budget;
        if (!c || !c->dirty) {
            if (c) {
                c->queued = false;
            }
        } else if (over || !box_pcg_chunk_eval(world, e, config, a, c, status)) {
            *ecs_vec_append_t(NULL, &left, int64_t) = key;
            status->waiting += !over;
        } else {
            c->queued = false;
            evaluated ++;
        }
    }

    ecs_vec_fini_t(NULL, &a->queue, int64_t);
    a->queue = left;
    status->pending = ecs_vec_count(&left);
    status->time_ms = (float)(ecs_time_measure(&start) * 1000.0);
}

/** Evaluate the pcg.Area entities: bring their inputs up to date, make their chunks and
 * evaluate those that wait within the budget, then write their status.
 *
 * @param it The iterator of the system
 */
static void BoxPcgUpdate(
    ecs_iter_t *it)
{
    ecs_world_t *world = it->world;
    const box_pcg_ctx_t *ctx = it->ctx;
    ecs_vec_t areas;
    int32_t i;
    ecs_vec_init_t(NULL, &areas, ecs_entity_t, 0);
    while (ecs_query_next(it)) {
        for (i = 0; i < it->count; i ++) {
            *ecs_vec_append_t(NULL, &areas, ecs_entity_t) = it->entities[i];
        }
    }

    for (i = 0; i < ecs_vec_count(&areas); i ++) {
        ecs_entity_t e = *ecs_vec_get_t(&areas, ecs_entity_t, i);
        PcgArea config = *ecs_get(world, e, PcgArea);
        PcgStatus status = {0};
        PcgAreaState *s = ecs_ensure(world, e, PcgAreaState);
        if (!s->area) {
            s->area = ecs_os_calloc_t(box_pcg_area_t);
            ecs_map_init(&s->area->chunks, NULL);
            ecs_map_init(&s->area->owners, NULL);
            ecs_vec_init_t(NULL, &s->area->queue, int64_t, 0);
        }

        box_pcg_area_t *a = s->area;
        bool grid = ecs_has(world, e, ChunkGrid), valid = true;
        box_pcg_area_inputs(world, e, &config, a, ctx->revision);
        if (grid && !a->scanned) {
            box_pcg_area_scan(world, e, a);
        } else if (!grid) {
            valid = box_pcg_area_tiles(world, &config, a);
        }

        box_pcg_area_terrain(world, a);
        box_pcg_area_run(world, e, &config, a, &status);
        status.invalid = !valid || a->program.invalid;
        status.instances = a->instances;
        status.chunks = (int32_t)ecs_map_count(&a->chunks);
        status.evaluations = a->evaluations;
        const PcgStatus *last = ecs_get(world, e, PcgStatus);
        if (!last || ecs_os_memcmp_t(last, &status, PcgStatus)) {
            ecs_set_ptr(world, e, PcgStatus, &status);
        }
    }

    ecs_vec_fini_t(NULL, &areas, ecs_entity_t);
}

ecs_entity_t box_pcg_instance(
    const ecs_world_t *world,
    ecs_entity_t area,
    uint64_t id)
{
    char name[32];
    box_pcg_slot_name(id, name);
    ecs_entity_t result = ecs_lookup_child(world, area, name);

    return result && ecs_has_id(world, result, PcgPlaced) ? result : 0;
}

uint64_t box_pcg_instance_id(
    const ecs_world_t *world,
    ecs_entity_t instance)
{
    const char *name = ecs_get_name(world, instance);
    uint64_t result = 0;
    if (name && name[0] == 'p' && ecs_os_strlen(name) == 17 &&
        ecs_has_id(world, instance, PcgPlaced))
    {
        result = (uint64_t)strtoull(name + 1, NULL, 16);
    }

    return result;
}

/** Free the state the observers share with the system.
 *
 * @param ptr The state
 */
static void box_pcg_ctx_free(
    void *ptr)
{
    ecs_os_free(ptr);
}

void box_world_pcg_import(
    ecs_world_t *world)
{
    box_pcg_ctx_t *ctx = ecs_os_calloc_t(box_pcg_ctx_t);
    ECS_COMPONENT_DEFINE(world, PcgAreaState);
    ecs_set_hooks(world, PcgAreaState, {
        .ctor = box_pcg_state_ctor,
        .dtor = box_pcg_state_dtor,
        .move = box_pcg_state_move,
        .copy = box_pcg_state_copy
    });
    ecs_set_hooks(world, PcgArea, { .on_remove = box_pcg_area_on_remove });
    ecs_add_pair(world, ecs_id(PcgArea), EcsWith, ecs_id(PcgAreaState));
    ecs_add_pair(world, ecs_id(PcgArea), EcsWith, ecs_id(PcgStatus));
    ecs_add_pair(world, PcgRule, EcsWith, EcsOrderedChildren);
    ecs_add_pair(world, PcgPlaced, EcsOnInstantiate, EcsDontInherit);

    ecs_id_t watched[] = { ecs_id(PcgScatter), ecs_id(PcgCluster), ecs_id(PcgPlace),
        ecs_id(PcgChoice), ecs_id(PcgWhen), PcgRule };
    for (int32_t i = 0; i < 6; i ++) {
        ecs_observer(world, {
            .query.terms = {{ .id = watched[i] }},
            .events = { EcsOnAdd, EcsOnSet, EcsOnRemove },
            .callback = box_pcg_rules_changed,
            .ctx = ctx
        });
    }

    ecs_observer(world, {
        .query.terms = {{ .id = ecs_id(ChunkGridCell) }},
        .events = { EcsOnSet },
        .callback = box_pcg_cell_set
    });
    ecs_observer(world, {
        .query.terms = {{ .id = ecs_id(ChunkGridCell) }},
        .events = { EcsOnRemove },
        .callback = box_pcg_cell_remove
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "PcgUpdate" }),
        .query.terms = {{ .id = ecs_id(PcgArea), .inout = EcsIn }},
        .phase = EcsPostUpdate,
        .run = BoxPcgUpdate,
        .ctx = ctx,
        .ctx_free = box_pcg_ctx_free,
        .immediate = true
    });
}
