/**
 * @file render/terrain.c
 * @brief Draw path of the terrain tiles: the tiles that draw of a terrain are the instances of a
 * batch of its own (box_render_terrain_draws), written from the tiles box.terrain keeps, which are
 * not entities. The extract appends the heights each tile that draws needs in the surface assets
 * of its grid mesh and its masks in the mask atlas of the mesh to the packet for the backend
 * (box_gpu_terrain_heights), the grid of the tiles that draw of each terrain with TerrainSampled
 * (box_gpu_terrain_samples), the bakes of the tiles with masks and the order of the tiles in
 * their draw.
 */

#include "render.h"
#include "../texture/texture.h"
#include "../terrain/terrain.h"
#include "../geometry/mesh_cache.h"
#include "draw.h"
#include "draw_batch.h"
#include "draw_material.h"
#include "draw_mover.h"
#include "packet_material.h"
#include "packet_terrain.h"
#include "render_test.h"
#include <math.h>

/** Private component of a terrain with TerrainSampled, added with the tag: the terrain as it was
 * last appended to a packet */
typedef struct RenderTerrainSample {
    box_render_terrain_sample_t sample; /**< The terrain, its grid not set */
    uint32_t *grid;         /**< The grid of the windows of its levels, NULL without one */
    uint32_t size;          /**< Bytes of grid */
    int32_t updates;        /**< Updates of the tiles of the terrain the grid was built at */
    int32_t version;        /**< Version of the heights the grid was built at */
    bool complete;          /**< Every tile that draws had its heights and its mesh */
    bool valid;             /**< The other members are set */
} RenderTerrainSample;

static ECS_COMPONENT_DECLARE(RenderTerrainSample);

/** Private component of a Terrain with the instances of its tiles in its batch, added with it */
typedef struct RenderTerrainDraw {
    ecs_entity_t terrain;   /**< The terrain entity, 0 before the extract visits it */
    int32_t batch;          /**< Index of its batch, -1 for none */
    uint32_t mesh, flat_mesh, materials[2]; /**< Grid mesh of its tiles, a reference taken from the
                             *   mesh cache, 0 for none */
    int32_t vertices, flat_count; /**< Vertices per edge of the grid mesh */
    int32_t version;        /**< Version of the tiles its instances were written for
                             *   (box_terrain_tiles_version), -1 to write them again */
    box_render_mesh_shading_t shading; /**< Shading of every instance */
    bool masked;            /**< Its material takes the world mapping of a terrain with a biome
                             *   without a TextureMapping */
    bool placed;            /**< Its instances were written for a terrain with a biome, whose
                             *   surfaces place the tiles in meters of its frame */
    ecs_vec_t tiles;        /**< TerrainTile per slot of its batch */
    ecs_vec_t waiting;      /**< TerrainTile of the tiles that wait for their control, which
                             *   the backend resolves before they draw */
    ecs_vec_t retained;     /**< TerrainTile of the tiles kept resident under finer tiles that
                             *   do not draw, whose heights GPU placement reads */
    int32_t waited;         /**< Version of the tiles waiting was built for, -1 to build it */
    int64_t tick;           /**< Extract of the draws that last saw the terrain, -1 after
                             *   an extract that did not see it emptied the instances */
} RenderTerrainDraw;

static ECS_COMPONENT_DECLARE(RenderTerrainDraw);

uint64_t box_render_terrain_materials(
    const ecs_world_t *world,
    ecs_entity_t terrain)
{
    const RenderTerrainDraw *draw = ecs_id(RenderTerrainDraw)
        ? ecs_get(world, terrain, RenderTerrainDraw) : NULL;

    uint64_t mask = draw ? draw->materials[0] | ((uint64_t)draw->materials[1] << 32) : 0;

    return mask ? mask : UINT64_MAX;
}

/** State of the extract of the terrain tiles */
typedef struct box_render_terrain_t {
    ecs_query_t *terrains;  /**< The terrains, whose tiles draw, and their RenderTerrainDraw */
    ecs_query_t *draws;     /**< Every RenderTerrainDraw, of disabled terrains too */
    ecs_vec_t released;     /**< RenderTerrainDraw of terrains that lost theirs, emptied by the
                             *   next extract of the draws */
    bool dirty;             /**< The instances of a terrain were written since heights was
                             *   built */
    ecs_vec_t heights;      /**< box_render_terrain_height_t, the heights last built */
    ecs_vec_t stacks;       /**< box_render_terrain_stack_t, the stacks of the terrains with a
                             *   biome of heights */
    ecs_vec_t budgets;      /**< box_render_terrain_budget_t taken from the backend */
    ecs_vec_t resolves;     /**< box_render_terrain_resolve_t taken from the backend */
    bool resolver;          /**< The backend resolves the control of the tiles */
    int32_t version;        /**< Times heights was built */
    int32_t grids;          /**< Times the grid of a sampled terrain was built */
    bool complete;          /**< Every tile that draws had its heights and its mesh, so heights
                             *   holds until the instances of a terrain are written */
} box_render_terrain_t;

/** Singleton that owns the state of the extract of the terrain tiles */
typedef struct RenderTerrain {
    box_render_terrain_t *state; /**< The state */
} RenderTerrain;

static ECS_COMPONENT_DECLARE(RenderTerrain);

/** Compute the key of the batch of the tiles of a Terrain and the material its instances draw
 * with, as box_draws_key does for a shape: from the components of the terrain entity, with the
 * mesh and surface of the tiles.
 *
 * The batch is the terrain's own (box_draw_key_t.terrain), its transforms are static and not
 * relative to a mover, and its material has no frame.
 *
 * @param world The world
 * @param d The state
 * @param terrain The terrain entity
 * @param shape The grid mesh of the tiles
 * @param surface The surface of the tiles
 * @param key Receives the key
 * @param material Receives the material, whose pointers stay valid until the terrain changes
 */
static void box_draws_terrain_key(
    ecs_world_t *world,
    box_render_draws_t *d,
    ecs_entity_t terrain,
    const ShapeMesh *shape,
    const ShapeSurface *surface,
    box_draw_key_t *key,
    box_draw_material_t *material)
{
    DrawSlot slot = { .batch = -1, .slot = -1, .fade = 1.0f, .tint = { .keep = 1.0f } };
    box_draws_shape_material(world, terrain, &slot, material);
    material->inherited = NULL;
    d->scene_table = NULL;
    box_draws_key(world, d, terrain, shape, surface, material, key);
    d->scene_table = NULL;
    key->mover = false;
    key->dynamic_transform = false;
    key->frame = false;
    key->terrain = terrain;
}

/** Get the state of the extract of the terrain tiles.
 *
 * @param world The world
 * @return The state, NULL before the extract is imported
 */
static box_render_terrain_t* box_render_terrain_state(
    const ecs_world_t *world)
{
    return box_state(world, RenderTerrain);
}

/** Prepare empty instances of the tiles of terrains.
 *
 * @param ptr The values
 * @param count Number of values
 * @param ti Type info
 */
static void box_render_terrain_draw_ctor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    RenderTerrainDraw *td = ptr;
    int32_t i;
    (void)ti;
    for (i = 0; i < count; i ++) {
        ecs_os_memset_t(&td[i], 0, RenderTerrainDraw);
        ecs_vec_init_t(NULL, &td[i].tiles, TerrainTile, 0);
        ecs_vec_init_t(NULL, &td[i].waiting, TerrainTile, 0);
        ecs_vec_init_t(NULL, &td[i].retained, TerrainTile, 0);
        td[i].batch = -1;
        td[i].version = -1;
        td[i].waited = -1;
        td[i].tick = -1;
    }
}

/** Free the tiles of the instances of terrains.
 *
 * @param ptr The values
 * @param count Number of values
 * @param ti Type info
 */
static void box_render_terrain_draw_dtor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    RenderTerrainDraw *td = ptr;
    int32_t i;
    (void)ti;
    for (i = 0; i < count; i ++) {
        ecs_vec_fini_t(NULL, &td[i].tiles, TerrainTile);
        ecs_vec_fini_t(NULL, &td[i].waiting, TerrainTile);
        ecs_vec_fini_t(NULL, &td[i].retained, TerrainTile);
    }
}

/** Hand instances over to the destination, which leaves the sources empty.
 *
 * @param dst_ptr The destination values
 * @param src_ptr The source values
 * @param count Number of values
 * @param ti Type info
 */
static void box_render_terrain_draw_move(
    void *dst_ptr,
    void *src_ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    RenderTerrainDraw *dst = dst_ptr, *src = src_ptr;
    int32_t i;
    for (i = 0; i < count; i ++) {
        if (&dst[i] != &src[i]) {
            box_render_terrain_draw_dtor(&dst[i], 1, ti);
            dst[i] = src[i];
            box_render_terrain_draw_ctor(&src[i], 1, ti);
        }
    }
}

/** Give the copy of the instances of a terrain empty instances, as the batch, the grid mesh and
 * the slots belong to the terrain they were copied from.
 *
 * @param dst_ptr The destination values
 * @param src_ptr The source values
 * @param count Number of values
 * @param ti Type info
 */
static void box_render_terrain_draw_copy(
    void *dst_ptr,
    const void *src_ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    (void)src_ptr;
    box_render_terrain_draw_dtor(dst_ptr, count, ti);
    box_render_terrain_draw_ctor(dst_ptr, count, ti);
}

/** Hand the instances of the terrains that lose them to the next extract of the draws, which
 * takes them out of their batches and releases their grid meshes.
 *
 * @param it The iterator of the hook
 */
static void box_render_terrain_draw_on_remove(
    ecs_iter_t *it)
{
    box_render_terrain_t *state = box_render_terrain_state(it->world);
    RenderTerrainDraw *td = ecs_field(it, RenderTerrainDraw, 0);
    int32_t i;
    for (i = 0; state && !ecs_is_fini(it->world) && i < it->count; i ++) {
        if (td[i].terrain) {
            *ecs_vec_append_t(NULL, &state->released, RenderTerrainDraw) = td[i];
            box_render_terrain_draw_ctor(&td[i], 1, NULL);
        }
    }
}

/** Free the grids of sampled terrains.
 *
 * @param ptr The values
 * @param count Number of values
 * @param ti Type info
 */
static void box_render_terrain_sample_dtor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    RenderTerrainSample *c = ptr;
    int32_t i;
    (void)ti;
    for (i = 0; i < count; i ++) {
        ecs_os_free(c[i].grid);
    }
}

/** Hand sampled terrains over to the destination, which leaves the sources empty.
 *
 * @param dst_ptr The destination values
 * @param src_ptr The source values
 * @param count Number of values
 * @param ti Type info
 */
static void box_render_terrain_sample_move(
    void *dst_ptr,
    void *src_ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    RenderTerrainSample *dst = dst_ptr, *src = src_ptr;
    int32_t i;
    (void)ti;
    for (i = 0; i < count; i ++) {
        if (&dst[i] != &src[i]) {
            ecs_os_free(dst[i].grid);
            dst[i] = src[i];
            ecs_os_memset_t(&src[i], 0, RenderTerrainSample);
        }
    }
}

/** Give the copy of a sampled terrain no grid, so it is built for the copy.
 *
 * @param dst_ptr The destination values
 * @param src_ptr The source values
 * @param count Number of values
 * @param ti Type info
 */
static void box_render_terrain_sample_copy(
    void *dst_ptr,
    const void *src_ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    (void)src_ptr;
    box_render_terrain_sample_dtor(dst_ptr, count, ti);
    ecs_os_memset(dst_ptr, 0, count * ECS_SIZEOF(RenderTerrainSample));
}

/** Take the instances of the tiles of a terrain out of its batch, which is freed when empty.
 *
 * @param world The world
 * @param d The state of the draws
 * @param state The state of the extract
 * @param td The instances
 */
static void box_render_terrain_draw_empty(
    ecs_world_t *world,
    box_render_draws_t *d,
    box_render_terrain_t *state,
    RenderTerrainDraw *td)
{
    box_draw_batch_t *b = td->batch >= 0 ? box_draws_batch(d, td->batch) : NULL;
    if (b && b->alive && b->key.terrain == td->terrain) {
        while (ecs_vec_count(&b->entities)) {
            box_draws_slot_remove(world, d, td->batch, ecs_vec_count(&b->entities) - 1);
        }
    }

    state->dirty = state->dirty || ecs_vec_count(&td->tiles) > 0;
    td->batch = -1;
    td->version = -1;
    ecs_vec_clear(&td->tiles);
}

/** Take the instances of the tiles of a terrain out of its batch and release its grid mesh.
 *
 * @param world The world
 * @param d The state of the draws
 * @param state The state of the extract
 * @param cache The mesh cache
 * @param td The instances
 */
static void box_render_terrain_draw_clear(
    ecs_world_t *world,
    box_render_draws_t *d,
    box_render_terrain_t *state,
    box_mesh_cache_t *cache,
    RenderTerrainDraw *td)
{
    box_render_terrain_draw_empty(world, d, state, td);
    box_mesh_cache_release(cache, td->flat_mesh);
    td->flat_mesh = 0;
    box_mesh_cache_release(cache, td->mesh);
    td->mesh = 0;
    td->vertices = 0;
}

/** Check whether the material of a terrain takes the world mapping of a terrain with a biome
 * that has no TextureMapping (box_draws_material_of).
 *
 * @param world The world
 * @param e The terrain
 * @return Whether it does
 */
static bool box_render_terrain_masked(
    const ecs_world_t *world,
    ecs_entity_t e)
{
    const Terrain *t = ecs_get(world, e, Terrain);

    return t && t->biome && !ecs_has(world, e, TextureMapping);
}

/** Write the instance of a tile into a slot of the batch of its terrain: the tile at its world
 * position scaled to its size, with the surface that tells the vertex stage where its heights are
 * and how it morphs, recording the regions of a caster slot whose instance changed.
 *
 * @param world The world
 * @param d The state of the draws
 * @param b The batch
 * @param slot The slot
 * @param fresh Whether the slot was just added
 * @param tile The tile
 * @param shape The grid mesh of the tiles
 * @param shape_surface Receives the surface of the tile
 * @param placed Whether the terrain has a biome: the surface places the tile in meters of the
 * frame of the terrain (p[6], ground of terrain.wgsl)
 * @return Whether the instance changed
 */
static bool RenderTerrainDrawile(
    ecs_world_t *world,
    box_render_draws_t *d,
    box_draw_batch_t *b,
    int32_t slot,
    bool fresh,
    const box_terrain_tile_t *tile,
    ShapeMesh *shape,
    ShapeSurface *shape_surface,
    bool placed)
{
    WorldTransform world_transform = {
        .position = { tile->position[0], tile->position[1], tile->position[2] },
        .basis = {{ 1.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }, { 0.0f, 0.0f, 1.0f }}
    };
    box_render_transform_t model, was_transform;
    box_render_surface_t surface, was_surface;
    float size = isfinite(tile->shape.size) && tile->shape.size > 0.0f ? tile->shape.size : 1.0f;
    bool result = fresh;
    glm_vec3_copy((vec3){ size, 1.0f, size }, shape->scale);
    box_terrain_tile_surface(&tile->shape, &shape_surface->surface, shape_surface->min,
        shape_surface->max);
    if (placed) {
        shape_surface->surface.p[6][0] = ((float)tile->shape.ix + 0.5f) * size;
        shape_surface->surface.p[6][1] = ((float)tile->shape.iz + 0.5f) * size;
        shape_surface->surface.p[6][2] = size;
        const box_terrain_stack_t *stack = &tile->stack;
        shape_surface->surface.p[6][3] = stack->materials
            ? (float)(stack->ids[stack->materials - 1] + 1) : 0.0f;
    }

    box_draws_transform(&model, &world_transform, shape);
    ecs_os_memset_t(&surface, 0, box_render_surface_t);
    box_draws_surface(&surface, shape_surface);
    box_render_transform_t *transform = box_draws_slot_transform(b, slot);
    box_render_surface_t *own = box_draws_slot_surface(b, slot);
    result = result || ecs_os_memcmp_t(transform, &model, box_render_transform_t) ||
        ecs_os_memcmp_t(own, &surface, box_render_surface_t);
    if (!result) {
        goto done;
    }

    was_transform = *transform;
    was_surface = *own;
    *transform = model;
    *own = surface;
    if (!box_draws_shadow_records(d, b)) {
        goto done;
    }

    if (fresh) {
        box_draws_shadow_slot(world, d, b, slot, 1);
    } else {
        box_draws_shadow_region(world, d, b, &was_transform, &was_surface, -1);
        box_draws_shadow_region(world, d, b, transform, own, 1);
    }

done:
    return result;
}

/** Order tiles coarsest level first, so the tiles that cover the most ground resolve first.
 *
 * @param a The first tile
 * @param b The second tile
 * @return Negative when the first is coarser
 */
static int box_render_terrain_coarser(
    const void *a,
    const void *b)
{
    const TerrainTile *ta = a, *tb = b;

    return (tb->level > ta->level) - (tb->level < ta->level);
}

/** Bring the tiles that draw of a terrain into its batch.
 *
 * The key and the shading follow the components of the terrain, computed in every extract; the
 * instances are written again when the version of the tiles, the key or the shading changed.
 *
 * @param world The world
 * @param d The state of the draws
 * @param state The state of the extract
 * @param cache The mesh cache
 * @param e The terrain
 * @param td The instances of the terrain
 */
static void box_render_terrain_draw(
    ecs_world_t *world,
    box_render_draws_t *d,
    box_render_terrain_t *state,
    box_mesh_cache_t *cache,
    ecs_entity_t e,
    RenderTerrainDraw *td)
{
    box_draw_material_t material;
    box_render_mesh_shading_t shading;
    box_draw_key_t key;
    ShapeMesh shape;
    ShapeSurface shape_surface;
    int32_t count = 0, drawn = 0, first = -1, i, slot = 0;
    box_terrain_tile_t *const *tiles = box_terrain_tiles(world, e, &count);
    int32_t version = box_terrain_tiles_version(world, e);
    td->terrain = e;
    td->tick = d->tick;
    box_terrain_resolver(world, e, state->resolver);
    if (version != td->waited) {
        ecs_vec_clear(&td->waiting);
        ecs_vec_clear(&td->retained);
        for (i = 0; i < count; i ++) {
            if (tiles[i]->waiting) {
                *ecs_vec_append_t(NULL, &td->waiting, TerrainTile) = tiles[i]->shape;
            }

            if (tiles[i]->resident) {
                *ecs_vec_append_t(NULL, &td->retained, TerrainTile) = tiles[i]->shape;
            }
        }

        if (ecs_vec_count(&td->waiting) > 1) {
            qsort(ecs_vec_first(&td->waiting), (size_t)ecs_vec_count(&td->waiting),
                sizeof(TerrainTile), box_render_terrain_coarser);
        }

        state->dirty = true;
        td->waited = version;
    }

    const Terrain *value = ecs_get(world, e, Terrain);
    bool constant = value && value->height && ecs_is_alive(world, value->height) &&
        ecs_has(world, value->height, TexConstant);
    uint32_t materials[2] = {0};
    for (i = 0; i < count; i ++) {
        if (tiles[i]->enabled) {
            const box_terrain_tile_t *tile = tiles[i];
            materials[0] |= tile->stack.candidates[0];
            materials[1] |= tile->stack.candidates[1];
            if (tile->restack_pending || tile->shape.control != tile->resolved) {
                materials[0] |= td->materials[0];
                materials[1] |= td->materials[1];
            }

            first = first < 0 ? i : first;
            drawn ++;
        }
    }

    const TerrainTile *any = drawn ? &tiles[first]->shape : ecs_vec_first(&td->waiting);
    int32_t vertices = any ? box_terrain_vertices(any->resolution) : 0;
    if (!any || vertices != td->vertices) {
        box_render_terrain_draw_clear(world, d, state, cache, td);
    }

    if (!any) {
        goto done;
    }

    if (!td->mesh) {
        const box_shape_t *grid = box_mesh_cache_shape(cache, ecs_id(TerrainTile));
        td->mesh = grid ? box_mesh_cache_acquire(cache, grid, any) : 0;
        td->vertices = vertices;
    }

    if (!td->mesh) {
        goto done;
    }

    if (!drawn) {
        box_render_terrain_draw_empty(world, d, state, td);
        box_draws_mesh_send(box_render_packet(world), d, cache, td->mesh);
        goto done;
    }

    ecs_os_memset_t(&shape, 0, ShapeMesh);
    ecs_os_memset_t(&shape_surface, 0, ShapeSurface);
    shape.mesh = td->mesh;
    glm_vec3_one(shape.scale);
    box_terrain_tile_surface(any, &shape_surface.surface, shape_surface.min,
        shape_surface.max);
    box_draws_terrain_key(world, d, e, &shape, &shape_surface, &key, &material);
    bool masked = box_render_terrain_masked(world, e);
    if (masked != td->masked || materials[0] != td->materials[0] ||
        materials[1] != td->materials[1])
    {
        td->materials[0] = materials[0];
        td->materials[1] = materials[1];
        box_draws_material_changed(d, e);
        td->masked = masked;
    }

    box_draw_batch_t *b = td->batch >= 0 ? box_draws_batch(d, td->batch) : NULL;
    if (!b || !b->alive || ecs_os_memcmp_t(&b->key, &key, box_draw_key_t)) {
        box_render_terrain_draw_empty(world, d, state, td);
        td->batch = box_draws_batch_ensure(d, &key);
    }

    ecs_os_memset_t(&shading, 0, box_render_mesh_shading_t);
    box_draws_mesh_shading(&shading, box_draws_planet_material(
        box_draws_material_id(world, d, e, true, key.dynamic_material), key.planet), &material);
    bool placed = value && value->biome;
    if (placed != td->placed) {
        td->placed = placed;
        td->version = -1;
    }

    bool shaded = td->version == -1 ||
        ecs_os_memcmp_t(&shading, &td->shading, box_render_mesh_shading_t);
    if (version == td->version && !shaded) {
        goto done;
    }

    b = box_draws_batch(d, td->batch);
    int32_t had = ecs_vec_count(&b->entities);
    while (ecs_vec_count(&b->entities) > drawn) {
        box_draws_slot_remove(world, d, td->batch, ecs_vec_count(&b->entities) - 1);
    }

    while (ecs_vec_count(&b->entities) < drawn) {
        box_draws_slot_add(d, td->batch, e);
    }

    bool written = version != td->version;
    td->flat_count = 0;
    ecs_vec_set_count_t(NULL, &td->tiles, TerrainTile, drawn);
    for (i = 0; i < count; i ++) {
        const box_terrain_tile_t *tile = tiles[i];
        uint8_t kinds = 0;
        if (!tile->enabled) {
            continue;
        }

        bool fresh = slot >= had;
        if ((fresh || written) &&
            RenderTerrainDrawile(world, d, b, slot, fresh, tile, &shape,
                &shape_surface, placed))
        {
            kinds |= BOX_DRAW_TRANSFORM | BOX_DRAW_SURFACE;
        }

        if (fresh || shaded) {
            *box_draws_slot_mesh_shading(b, slot) = shading;
            kinds |= BOX_DRAW_SHADING;
        }

        TerrainTile *draw = ecs_vec_get_t(&td->tiles, TerrainTile, slot);
        *draw = tile->shape;
        draw->flat = vertices > 5 && ((tile->measured && tile->low == tile->high) ||
            (constant && !tile->chains[0] && !tile->chains[1]));
        td->flat_count += draw->flat;
        if (kinds) {
            box_draws_slot_changed(b, slot, kinds);
        }

        slot ++;
    }

    if (td->flat_count && !td->flat_mesh) {
        const box_shape_t *grid = box_mesh_cache_shape(cache, ecs_id(TerrainTile));
        TerrainTile flat = *any;
        flat.flat = true;
        td->flat_mesh = box_mesh_cache_acquire(cache, grid, &flat);
    }

    state->dirty = state->dirty || written;
    td->version = version;
    td->shading = shading;
done:
    return;
}

void box_render_terrain_draws(
    ecs_world_t *world,
    box_render_draws_t *d)
{
    box_render_terrain_t *state = box_render_terrain_state(world);
    box_mesh_cache_t *cache = box_mesh_cache_of(world);
    int32_t i;
    if (!state || !cache) {
        goto done;
    }

    for (i = 0; i < ecs_vec_count(&state->released); i ++) {
        RenderTerrainDraw *td = ecs_vec_get_t(&state->released, RenderTerrainDraw, i);
        box_render_terrain_draw_clear(world, d, state, cache, td);
        if (ecs_is_alive(world, td->terrain)) {
            box_draws_material_release(world, d, td->terrain);
        }

        ecs_vec_fini_t(NULL, &td->tiles, TerrainTile);
        ecs_vec_fini_t(NULL, &td->waiting, TerrainTile);
        ecs_vec_fini_t(NULL, &td->retained, TerrainTile);
    }

    ecs_vec_clear(&state->released);
    ecs_iter_t it = ecs_query_iter(world, state->terrains);
    while (ecs_query_next(&it)) {
        RenderTerrainDraw *td = ecs_field(&it, RenderTerrainDraw, 1);
        for (i = 0; i < it.count; i ++) {
            if (td) {
                box_render_terrain_draw(world, d, state, cache, it.entities[i], &td[i]);
            } else {
                ecs_add(world, it.entities[i], RenderTerrainDraw);
            }
        }
    }

    it = ecs_query_iter(world, state->draws);
    while (ecs_query_next(&it)) {
        RenderTerrainDraw *td = ecs_field(&it, RenderTerrainDraw, 0);
        for (i = 0; i < it.count; i ++) {
            if (td[i].tick != d->tick && td[i].tick != -1) {
                box_render_terrain_draw_clear(world, d, state, cache, &td[i]);
                box_draws_material_release(world, d, it.entities[i]);
                td[i].tick = -1;
            }
        }
    }

done:
    return;
}

/** Get the stack of a tile of a terrain, appended to the stacks of the state unless a tile of
 * the terrain appended it before.
 *
 * @param world The world
 * @param state The state of the extract
 * @param first Index of the first stack of the terrain in the stacks of the state
 * @param tile The tile
 * @return The index plus one of the stack, 0 when the tile has none the engine knows
 */
static uint32_t box_render_terrain_stack(
    const ecs_world_t *world,
    box_render_terrain_t *state,
    int32_t first,
    const TerrainTile *tile)
{
    const box_render_terrain_stack_t *list = ecs_vec_first(&state->stacks);
    int32_t i, count = ecs_vec_count(&state->stacks);
    uint32_t result = 0;
    for (i = first; i < count && !result; i ++) {
        result = list[i].hash == tile->stack ? (uint32_t)i + 1u : 0u;
    }

    const box_terrain_stack_t *st = result ? NULL : box_terrain_tile_stack(world, tile);
    if (st) {
        box_render_terrain_stack_t *s = ecs_vec_append_t(NULL, &state->stacks,
            box_render_terrain_stack_t);
        ecs_os_memset_t(s, 0, box_render_terrain_stack_t);
        s->count = (uint32_t)st->count;
        s->materials = st->materials;
        s->fallback = st->lanes[st->fallback];
        s->hash = st->hash;
        s->passes = (uint32_t)st->passes;
        box_terrain_stack_translate(st, s->ops, s->keep);
        for (uint32_t lane = 0; lane < st->materials; lane ++) {
            s->ids[lane / 4u] |= (uint32_t)st->ids[lane] << (8u * (lane % 4u));
        }

        for (i = 0; i <= st->passes; i ++) {
            s->first[i] = st->first[i];
        }

        result = (uint32_t)ecs_vec_count(&state->stacks);
    }

    return result;
}

/** Get the handles of rule images, 0 for those the backend does not have.
 *
 * @param t The textures
 * @param rules The rule entities
 * @param count Rule images
 * @param out Receives the handles
 * @return Whether the backend has every one
 */
static bool box_render_terrain_rules(
    const box_textures_t *t,
    const ecs_entity_t *rules,
    int32_t count,
    uint32_t *out)
{
    bool result = true;
    int32_t i;
    for (i = 0; i < count; i ++) {
        const box_texture_t *tex = rules[i] ? box_texture_entry(t, rules[i]) : NULL;
        out[i] = tex && (tex->sent || tex->graph_sent) ? tex->handle : 0;
        result = result && out[i];
    }

    return result;
}

/** Add the heights of the tiles of a terrain that draw or wait for their control and whose
 * heights the backend has to the heights of the state, complete only while every such tile has
 * them. The tiles with the palette of a biome add their rule images and their stacks.
 *
 * @param world The world
 * @param state The state of the extract
 * @param t The textures
 * @param td The instances of the terrain
 */
static void box_render_terrain_heights(
    const ecs_world_t *world,
    box_render_terrain_t *state,
    const box_textures_t *t,
    const RenderTerrainDraw *td)
{
    const ecs_vec_t *lists[3] = { &td->tiles, &td->waiting, &td->retained };
    int32_t i, k, first = ecs_vec_count(&state->stacks);
    for (k = 0; k < 3; k ++) {
        for (i = 0; i < ecs_vec_count(lists[k]); i ++) {
            const TerrainTile *tile = ecs_vec_get_t(lists[k], TerrainTile, i);
            uint32_t texture = box_textures_handle(t, tile->texture);
            uint32_t rough = tile->rough ? box_textures_handle(t, tile->rough) : 0;
            uint32_t masks = tile->masks ? box_textures_handle(t, tile->masks) : 0;
            uint32_t coarse = tile->coarse ? box_textures_handle(t, tile->coarse) : 0;
            box_render_terrain_height_t h = {
                .mesh = td->mesh,
                .slot = (uint32_t)tile->slot,
                .texture = texture,
                .rough = rough,
                .masks = masks,
                .coarse = coarse,
                .control = tile->control,
                .waits = k == 1
            };
            bool ruled = true;
            if (tile->palette && tile->rule_count > 0 &&
                tile->rule_count <= BOX_RENDER_TERRAIN_RULES)
            {
                uint32_t stack = box_render_terrain_stack(world, state, first, tile);
                ruled = stack &&
                    box_render_terrain_rules(t, tile->rules, tile->rule_count, h.rules) &&
                    (!tile->coarse_rules[0] || box_render_terrain_rules(t, tile->coarse_rules,
                        tile->rule_count, h.coarse_rules));
                h.stack = ruled ? stack : 0u;

                h.rule_count = ruled ? (uint32_t)tile->rule_count : 0u;
                h.tile = tile->texture;
            }

            state->complete = state->complete && texture && (rough || !tile->rough) &&
                td->mesh && ruled && (masks || !tile->masks) && (coarse || !tile->coarse);
            if (!texture || (!rough && tile->rough) || !td->mesh) {
                continue;
            }

            *ecs_vec_append_t(NULL, &state->heights, box_render_terrain_height_t) = h;
        }
    }
}

/** Hand the cells over budget and the controls of the tiles the backend resolved to their
 * terrains.
 *
 * @param world The world
 * @param state The state of the extract
 */
static void box_render_terrain_budgets(
    ecs_world_t *world,
    box_render_terrain_t *state)
{
    int32_t i;
    box_render_gpu_terrain_budgets(world, &state->budgets);
    for (i = 0; i < ecs_vec_count(&state->budgets); i ++) {
        const box_render_terrain_budget_t *b = ecs_vec_get_t(&state->budgets,
            box_render_terrain_budget_t, i);
        box_terrain_tile_budget(world, b->tile, b->cells, b->control);
    }

    state->resolver = box_render_gpu_terrain_resolves(world, &state->resolves);
    for (i = 0; i < ecs_vec_count(&state->resolves); i ++) {
        const box_render_terrain_resolve_t *r = ecs_vec_get_t(&state->resolves,
            box_render_terrain_resolve_t, i);
        box_terrain_tile_resolved(world, r->tile, r->control);
    }
}

/** Hand what the backend resolved to the terrains before they update, so a tile whose control
 * was resolved draws in this frame.
 *
 * @param it The iterator of the system
 */
static void BoxRenderTerrainResolves(
    ecs_iter_t *it)
{
    box_render_terrain_budgets(it->world, it->ctx);
}

/** Append the heights of every terrain tile that draws and whose heights the backend has.
 *
 * The list is built again only when the instances of a terrain were written, or while a tile
 * that draws waits for a texture or its mesh; else the list built before is appended.
 *
 * @param it The iterator of the system
 */
static void BoxRenderExtractTerrain(
    ecs_iter_t *it)
{
    box_render_terrain_t *state = it->ctx;
    ecs_world_t *world = it->world;
    int32_t i, count;
    if (state->dirty || !state->complete) {
        box_textures_t *t = box_textures_get(world);
        ecs_iter_t qit = ecs_query_iter(world, state->draws);
        ecs_vec_clear(&state->heights);
        ecs_vec_clear(&state->stacks);
        state->complete = true;
        state->dirty = false;
        state->version ++;
        while (ecs_query_next(&qit)) {
            const RenderTerrainDraw *td = ecs_field(&qit, RenderTerrainDraw, 0);
            for (i = 0; i < qit.count; i ++) {
                box_render_terrain_heights(world, state, t, &td[i]);
            }
        }
    }

    count = ecs_vec_count(&state->heights);
    if (count) {
        box_render_packet_t *p = box_render_packet(world);
        int32_t base = ecs_vec_count(&p->terrain_stacks);
        int32_t stacks = ecs_vec_count(&state->stacks);
        p->terrain_work = box_terrain_main_work(world);
        box_render_terrain_height_t *h = ecs_vec_grow_t(NULL, &p->terrain_heights,
            box_render_terrain_height_t, count);
        ecs_os_memcpy_n(h, ecs_vec_first(&state->heights), box_render_terrain_height_t, count);
        for (i = 0; base && i < count; i ++) {
            h[i].stack += h[i].stack ? (uint32_t)base : 0u;
        }

        if (stacks) {
            box_render_packet_use(p, BOX_RENDER_SHADER_TERRAIN_RESOLVE);
            box_render_packet_use(p, BOX_RENDER_SHADER_PALETTE_ENCODE);
            ecs_os_memcpy_n(ecs_vec_grow_t(NULL, &p->terrain_stacks,
                box_render_terrain_stack_t, stacks), ecs_vec_first(&state->stacks),
                box_render_terrain_stack_t, stacks);
        }
    }
}

/** Get the index of the tiles of a terrain in a packet, appended on first use: the tiles that
 * draw by level (box_render_terrain_index_t).
 *
 * @param p The packet
 * @param world The world
 * @param terrain The terrain entity
 * @return Index of the terrain index in terrain_indices, -1 without tiles
 */
static int32_t box_render_terrain_index(
    box_render_packet_t *p,
    const ecs_world_t *world,
    ecs_entity_t terrain)
{
    const box_render_terrain_index_t *indices = ecs_vec_first(&p->terrain_indices);
    int32_t i, j, count = ecs_vec_count(&p->terrain_indices), tiles = 0, levels = 0;
    int32_t result = -1;
    int32_t lo[BOX_TERRAIN_LEVELS][2], hi[BOX_TERRAIN_LEVELS][2];
    uint32_t words, offset = 0, cells = 0;
    for (i = 0; i < count; i ++) {
        if (indices[i].terrain == terrain) {
            result = i;
            goto done;
        }
    }

    box_terrain_tile_t* const* list = box_terrain_tiles(world, terrain, &tiles);
    const Terrain *t = ecs_get(world, terrain, Terrain);
    if (!list || !t) {
        goto done;
    }

    for (i = 0; i < tiles; i ++) {
        const box_terrain_tile_t *tile = list[i];
        int32_t l = tile->shape.level;
        if (!tile->drawn || l < 0 || l >= BOX_TERRAIN_LEVELS) {
            continue;
        }

        if (l >= levels) {
            int32_t k;
            for (k = levels; k <= l; k ++) {
                lo[k][0] = lo[k][1] = INT32_MAX;
                hi[k][0] = hi[k][1] = INT32_MIN;
            }

            levels = l + 1;
        }

        lo[l][0] = tile->shape.ix < lo[l][0] ? tile->shape.ix : lo[l][0];
        lo[l][1] = tile->shape.iz < lo[l][1] ? tile->shape.iz : lo[l][1];
        hi[l][0] = tile->shape.ix > hi[l][0] ? tile->shape.ix : hi[l][0];
        hi[l][1] = tile->shape.iz > hi[l][1] ? tile->shape.iz : hi[l][1];
    }

    if (!levels) {
        goto done;
    }

    for (i = 0; i < levels; i ++) {
        if (lo[i][0] > hi[i][0]) {
            lo[i][0] = lo[i][1] = 0;
            hi[i][0] = hi[i][1] = -1;
        }

        cells += (uint32_t)((hi[i][0] - lo[i][0] + 1) * (hi[i][1] - lo[i][1] + 1));
    }

    words = 4u + 4u * (uint32_t)levels + 5u * cells;
    uint32_t *r = box_render_packet_reserve(p, words * (uint32_t)sizeof(uint32_t), &offset);
    float size = isfinite(t->tile_size) && t->tile_size > 0.0f ? t->tile_size : 32.0f;
    ecs_os_memset(r, 0, (ecs_size_t)(words * sizeof(uint32_t)));
    r[0] = (uint32_t)levels;
    ecs_os_memcpy(&r[1], &size, ECS_SIZEOF(float));
    r[2] = cells;
    uint32_t at = 4u + 4u * (uint32_t)levels;
    for (i = 0; i < levels; i ++) {
        int32_t nx = hi[i][0] - lo[i][0] + 1, nz = hi[i][1] - lo[i][1] + 1;
        r[4 + 4 * i] = (uint32_t)lo[i][0];
        r[5 + 4 * i] = (uint32_t)lo[i][1];
        r[6 + 4 * i] = (uint32_t)nx | ((uint32_t)nz << 16);
        r[7 + 4 * i] = at;
        at += (uint32_t)(nx * nz);
    }

    for (i = 0; i < tiles; i ++) {
        const box_terrain_tile_t *tile = list[i];
        int32_t l = tile->shape.level;
        if (!tile->drawn || l < 0 || l >= levels) {
            continue;
        }

        int32_t nx = hi[l][0] - lo[l][0] + 1;
        uint32_t cell = r[7 + 4 * l] +
            (uint32_t)((tile->shape.iz - lo[l][1]) * nx + (tile->shape.ix - lo[l][0]));
        float edge = tile->shape.size > 0.0f ? tile->shape.size : 1.0f;
        float place[4] = { tile->shape.focus[0] / edge, tile->shape.focus[1] / edge,
            tile->shape.morph[0] / edge, tile->shape.morph[1] / edge };
        r[cell] = (uint32_t)tile->shape.slot + 1u;
        for (j = 0; j < 4; j ++) {
            ecs_os_memcpy(&r[cell + cells * (uint32_t)(j + 1)], &place[j], ECS_SIZEOF(float));
        }
    }

    float frame[3] = {0};
    for (i = 0; i < tiles; i ++) {
        const box_terrain_tile_t *tile = list[i];
        if (tile->drawn && tile->shape.level >= 0 && tile->shape.level < levels) {
            double edge = (double)size * (double)(1 << tile->shape.level);
            frame[0] = (float)(tile->position[0] - ((double)tile->shape.ix + 0.5) * edge -
                p->origin[0]);
            frame[1] = (float)(tile->position[1] - p->origin[1]);
            frame[2] = (float)(tile->position[2] - ((double)tile->shape.iz + 0.5) * edge -
                p->origin[2]);
            break;
        }
    }

    result = count;
    *ecs_vec_append_t(NULL, &p->terrain_indices, box_render_terrain_index_t) =
        (box_render_terrain_index_t){ .terrain = terrain, .data = offset, .count = words,
            .frame = { frame[0], frame[1], frame[2] } };
done:
    return result;
}

/** Append a bake of every tile of a terrain batch that draws with masks, with the index of the
 * tiles of its terrain.
 *
 * @param p The packet
 * @param d The draw state
 * @param b The batch of the tiles
 */
static void box_render_terrain_bakes(
    box_render_packet_t *p,
    box_render_draws_t *d,
    box_draw_batch_t *b)
{
    const RenderTerrainDraw *td = ecs_get(d->world, b->key.terrain, RenderTerrainDraw);
    int32_t count = td ? ecs_vec_count(&td->tiles) : 0, i;
    count = count < ecs_vec_count(&b->entities) ? count : ecs_vec_count(&b->entities);
    for (i = 0; i < count; i ++) {
        const TerrainTile *tile = ecs_vec_get_t(&td->tiles, TerrainTile, i);
        if (!tile->palette) {
            continue;
        }

        int32_t index = box_render_terrain_index(p, d->world, tile->terrain);
        if (index < 0) {
            continue;
        }

        const box_render_surface_t *surface = box_draws_slot_surface(b, i);
        float edge = tile->size > 0.0f ? tile->size : 1.0f;
        *ecs_vec_append_t(NULL, &p->terrain_bakes, box_render_terrain_bake_t) =
            (box_render_terrain_bake_t){
                .mesh = b->key.mesh,
                .slot = (uint32_t)tile->slot,
                .batch = b->record,
                .instance = b->first + (uint32_t)i,
                .index = index,
                .level = tile->level,
                .base_only = surface && surface->p[6][3] == 1.0f,
                .ix = tile->ix,
                .iz = tile->iz,
                .low = tile->min_height,
                .high = tile->max_height,
                .focus = { tile->focus[0] / edge, tile->focus[1] / edge },
                .morph = { tile->morph[0] / edge, tile->morph[1] / edge }
            };
    }
}

/** Order instances by their distance to the camera, nearest first, then by slot.
 *
 * @param a The first instance
 * @param b The second instance
 * @return Negative when a draws first
 */
static int box_draws_nearest_cmp(
    const void *a,
    const void *b)
{
    const box_draw_sorted_t *sa = a, *sb = b;
    int result = (sa->depth > sb->depth) - (sa->depth < sb->depth);
    if (!result) {
        result = (sa->slot > sb->slot) - (sa->slot < sb->slot);
    }

    return result;
}

void box_draws_send_nearest(
    box_render_packet_t *p,
    box_render_draws_t *d,
    box_draw_batch_t *b,
    box_render_batch_t *out)
{
    const box_render_view_t *view = NULL;
    const box_render_transform_t *t = ecs_vec_first(&b->streams[BOX_RENDER_STREAM_TRANSFORM]);
    int32_t count = ecs_vec_count(&b->entities), i;
    uint32_t offset = 0;
    if (!count || !b->key.terrain) {
        goto done;
    }

    if (out->texture_blend) {
        box_render_terrain_bakes(p, d, b);
    }

    const RenderTerrainDraw *td = ecs_get(d->world, b->key.terrain, RenderTerrainDraw);
    int32_t flat = 0;
    if (td && td->flat_count && td->flat_mesh && ecs_vec_count(&td->tiles) == count &&
        box_draws_mesh_send(p, d, box_mesh_cache_of(d->world), td->flat_mesh))
    {
        flat = td->flat_count;
    }

    if (flat == count) {
        out->terrain_grid = td->flat_mesh;
    }

    if (count < 2) {
        goto done;
    }

    for (i = 0; i < ecs_vec_count(&p->views) && !view; i ++) {
        const box_render_view_t *v = ecs_vec_get_t(&p->views, box_render_view_t, i);
        view = v->scene == b->key.scene ? v : NULL;
    }

    if (!view) {
        goto done;
    }

    float cx = view->camera_transform[3][0], cz = view->camera_transform[3][2];
    if (b->nearest_dirty || b->key.dynamic_transform || ecs_vec_count(&b->nearest) != count ||
        b->nearest_at[0] != cx || b->nearest_at[1] != cz)
    {
        ecs_vec_clear(&d->sorted);
        box_draw_sorted_t *sorted = ecs_vec_grow_t(NULL, &d->sorted, box_draw_sorted_t, count);
        for (i = 0; i < count; i ++) {
            vec3 offset;
            box_render_transform_offset(&t[i], d->origin, offset);
            float dx = fabsf(cx - offset[0]) - 0.5f * fabsf(t[i].rows[0][0]);
            float dz = fabsf(cz - offset[2]) - 0.5f * fabsf(t[i].rows[2][2]);
            dx = dx > 0.0f ? dx : 0.0f;
            dz = dz > 0.0f ? dz : 0.0f;
            sorted[i] = (box_draw_sorted_t){ .depth = dx * dx + dz * dz, .slot = i };
        }

        qsort(sorted, (size_t)count, sizeof(box_draw_sorted_t), box_draws_nearest_cmp);
        ecs_vec_set_count_t(NULL, &b->nearest, uint32_t, count);
        uint32_t *made = ecs_vec_first_t(&b->nearest, uint32_t);
        for (i = 0; i < count; i ++) {
            made[i] = (uint32_t)sorted[i].slot;
        }

        b->nearest_dirty = false;
        b->nearest_at[0] = cx;
        b->nearest_at[1] = cz;
    }

    const uint32_t *order = ecs_vec_first_t(&b->nearest, uint32_t);
    uint32_t *slots = box_render_packet_reserve(p,
        (uint32_t)count * (uint32_t)sizeof(uint32_t), &offset);
    int32_t detailed = count - flat, next = 0, next_flat = detailed;
    const TerrainTile *tiles = flat ? ecs_vec_first(&td->tiles) : NULL;
    for (i = 0; i < count; i ++) {
        uint32_t slot = order[i];
        int32_t index = tiles && tiles[slot].flat ? next_flat ++ : next ++;
        slots[index] = b->first + slot;
    }

    out->first_instance = 0;
    out->listed = true;
    out->slots = offset;
    if (flat && detailed) {
        out->instance_count = (uint32_t)detailed;
        box_render_batch_t coarse = *out;
        coarse.terrain_grid = td->flat_mesh;
        coarse.instance_count = (uint32_t)flat;
        coarse.slots += (uint32_t)detailed * sizeof(uint32_t);
        *box_render_packet_batch(p) = coarse;
    }
done:
    return;
}

/** Build a terrain with TerrainSampled: the windows of its levels with the slot of the tile
 * that draws at each node, from the tiles that draw this frame, whose heights the extract of the
 * tiles appends.
 *
 * @param world The world
 * @param t The textures
 * @param e The terrain
 * @param mesh Grid mesh of the tiles of the terrain, 0 for none
 * @param c Receives the terrain and its grid
 */
static void box_render_terrain_sample_build(
    ecs_world_t *world,
    box_textures_t *t,
    ecs_entity_t e,
    uint32_t mesh,
    RenderTerrainSample *c)
{
    box_terrain_window_t w;
    box_render_terrain_sample_t *s = &c->sample;
    int32_t count = 0, i, level;
    ecs_os_memset_t(s, 0, box_render_terrain_sample_t);
    s->terrain = e;
    c->complete = true;
    c->size = 0;
    if (!box_terrain_window(world, e, &w)) {
        goto done;
    }

    const Terrain *value = ecs_get(world, e, Terrain);
    uint32_t cells = (uint32_t)(w.cells * w.cells);
    c->size = (uint32_t)w.levels * cells * (uint32_t)sizeof(uint32_t);
    c->grid = ecs_os_realloc(c->grid, (ecs_size_t)(c->size ? c->size : 1));
    uint32_t *grid = c->grid;
    ecs_os_memset(grid, 0, (ecs_size_t)c->size);
    s->levels = w.levels;
    s->cells = w.cells;
    s->resolution = w.resolution;
    s->focus_count = w.focus_count;
    s->masks = value && (value->masks || value->biome);
    s->tile_size = w.tile_size;
    s->extent = w.extent;
    s->extent_z = w.extent_z;
    ecs_os_memcpy_n(s->foci, w.foci, double, BOX_RENDER_TERRAIN_FOCI * 2);
    for (level = 0; level < w.levels; level ++) {
        s->first[level][0] = w.first[level][0];
        s->first[level][1] = w.first[level][1];
        s->morph[level][0] = w.morph[level][0];
        s->morph[level][1] = w.morph[level][1];
    }

    box_terrain_tile_t *const *tiles = box_terrain_tiles(world, e, &count);
    for (i = 0; i < count; i ++) {
        const box_terrain_tile_t *tile = tiles[i];
        level = tile->shape.level;
        int32_t x = tile->shape.ix - w.first[level][0], z = tile->shape.iz - w.first[level][1];
        if ((!tile->enabled && !tile->resident) || level >= w.levels || x < 0 || z < 0 ||
            x >= w.cells || z >= w.cells)
        {
            continue;
        }

        if (!box_textures_handle(t, tile->shape.texture) || !mesh) {
            c->complete = false;
            continue;
        }

        s->mesh = mesh;
        grid[(uint32_t)level * cells + (uint32_t)(z * w.cells + x)] =
            ((uint32_t)tile->shape.slot + 1u) |
            (tile->enabled ? 0u : BOX_RENDER_TERRAIN_SAMPLE_RESIDENT);
    }

done:
    return;
}

/** Append a terrain with TerrainSampled to the packet, at the position it has now.
 *
 * It is built again only when the tiles of the terrain were updated, the heights of the tiles
 * that draw were built again or a tile that draws waits for a texture or its mesh.
 *
 * @param world The world
 * @param state The state of the extract
 * @param t The textures
 * @param e The terrain
 * @param c The terrain as it was last appended
 */
static void box_render_terrain_sample(
    ecs_world_t *world,
    box_render_terrain_t *state,
    box_textures_t *t,
    ecs_entity_t e,
    RenderTerrainSample *c)
{
    box_render_packet_t *p = box_render_packet(world);
    int32_t updates, selects;
    box_terrain_counters(world, e, &updates, &selects);
    if (!c->valid || !c->complete || c->updates != updates || c->version != state->version) {
        const RenderTerrainDraw *td = ecs_get(world, e, RenderTerrainDraw);
        box_render_terrain_sample_build(world, t, e, td ? td->mesh : 0, c);
        c->valid = true;
        c->updates = updates;
        c->version = state->version;
        state->grids ++;
    }

    box_terrain_position(world, e, c->sample.origin);
    box_render_terrain_sample_t *s = ecs_vec_append_t(NULL, &p->terrain_samples,
        box_render_terrain_sample_t);
    *s = c->sample;
    s->scene = box_view_scene_of(world, e);
    box_render_packet_use(p, BOX_RENDER_SHADER_GROUND_MAP);
    if (c->size) {
        uint32_t offset;
        uint32_t *grid = box_render_packet_reserve(p, c->size, &offset);
        ecs_os_memcpy(grid, c->grid, (ecs_size_t)c->size);
        s = ecs_vec_last_t(&p->terrain_samples, box_render_terrain_sample_t);
        s->grid = offset;
    }
}

/** Append every terrain with TerrainSampled to the packet; a terrain that got the tag before the
 * module gets its record at the end of the extract and is appended from the next one.
 *
 * @param it The iterator of the system
 */
static void BoxRenderExtractTerrainSamples(
    ecs_iter_t *it)
{
    box_render_terrain_t *state = it->ctx;
    box_textures_t *t = box_textures_get(it->world);
    int32_t i;
    while (ecs_iter_next(it)) {
        RenderTerrainSample *c = ecs_field(it, RenderTerrainSample, 2);
        for (i = 0; i < it->count; i ++) {
            if (c) {
                box_render_terrain_sample(it->world, state, t, it->entities[i], &c[i]);
            } else {
                ecs_add(it->stage, it->entities[i], RenderTerrainSample);
            }
        }
    }
}

/** Free the state of the extract of the terrain tiles.
 *
 * @param ptr The state
 */
static void box_render_terrain_free(
    void *ptr)
{
    box_render_terrain_t *state = ptr;
    int32_t i;
    for (i = 0; i < ecs_vec_count(&state->released); i ++) {
        ecs_vec_fini_t(NULL, &ecs_vec_get_t(&state->released, RenderTerrainDraw, i)->tiles,
            TerrainTile);
    }

    ecs_vec_fini_t(NULL, &state->released, RenderTerrainDraw);
    ecs_vec_fini_t(NULL, &state->heights, box_render_terrain_height_t);
    ecs_vec_fini_t(NULL, &state->stacks, box_render_terrain_stack_t);
    ecs_vec_fini_t(NULL, &state->budgets, box_render_terrain_budget_t);
    ecs_vec_fini_t(NULL, &state->resolves, box_render_terrain_resolve_t);
    ecs_os_free(state);
}

void box_render_terrain_counters(
    const ecs_world_t *world,
    int32_t *heights,
    int32_t *grids)
{
    const box_render_terrain_t *state = box_render_terrain_state(world);
    *heights = state ? state->version : 0;
    *grids = state ? state->grids : 0;
}

/** Mark the shape of an entity that gains or loses a Terrain, which the tiles of the terrain draw
 * in its place (box_draws_update_shape).
 *
 * @param it The iterator of the observer
 */
static void BoxRenderTerrainOnShape(
    ecs_iter_t *it)
{
    int32_t i;
    for (i = 0; !ecs_is_fini(it->world) && i < it->count; i ++) {
        box_draws_mark(it->world, it->ctx, it->entities[i], BOX_DRAW_ALL | BOX_DRAW_KEY);
    }
}

void box_render_terrain_init(
    ecs_world_t *world)
{
    box_render_terrain_t *state = ecs_os_calloc_t(box_render_terrain_t);
    ecs_vec_init_t(NULL, &state->heights, box_render_terrain_height_t, 0);
    ecs_vec_init_t(NULL, &state->stacks, box_render_terrain_stack_t, 0);
    ecs_vec_init_t(NULL, &state->budgets, box_render_terrain_budget_t, 0);
    ecs_vec_init_t(NULL, &state->resolves, box_render_terrain_resolve_t, 0);
    ecs_vec_init_t(NULL, &state->released, RenderTerrainDraw, 0);
    ECS_COMPONENT_DEFINE(world, RenderTerrain);
    box_state_hooks(world, RenderTerrain, box_render_terrain_free);
    ecs_singleton_set(world, RenderTerrain, { .state = state });
    ECS_COMPONENT_DEFINE(world, RenderTerrainDraw);
    ecs_set_hooks(world, RenderTerrainDraw, {
        .ctor = box_render_terrain_draw_ctor,
        .dtor = box_render_terrain_draw_dtor,
        .move = box_render_terrain_draw_move,
        .copy = box_render_terrain_draw_copy,
        .on_remove = box_render_terrain_draw_on_remove
    });
    ecs_add_pair(world, ecs_id(RenderTerrainDraw), EcsOnInstantiate, EcsDontInherit);
    box_types_status(world, ecs_id(Terrain), ecs_id(RenderTerrainDraw));
    ECS_COMPONENT_DEFINE(world, RenderTerrainSample);
    ecs_set_hooks(world, RenderTerrainSample, {
        .ctor = flecs_default_ctor,
        .dtor = box_render_terrain_sample_dtor,
        .move = box_render_terrain_sample_move,
        .copy = box_render_terrain_sample_copy
    });
    ecs_add_pair(world, ecs_id(RenderTerrainSample), EcsOnInstantiate, EcsDontInherit);
    box_types_status(world, TerrainSampled, ecs_id(RenderTerrainSample));
    state->terrains = ecs_query(world, {
        .entity = ecs_entity(world, { .name = "extract.Terrains" }),
        .terms = {
            { .id = ecs_id(Terrain), .src.id = EcsSelf, .inout = EcsInOutFilter },
            { .id = ecs_id(RenderTerrainDraw), .inout = EcsInOut, .oper = EcsOptional }
        },
        .cache_kind = EcsQueryCacheAuto
    });
    state->draws = ecs_query(world, {
        .entity = ecs_entity(world, { .name = "extract.TerrainDraws" }),
        .terms = {{ .id = ecs_id(RenderTerrainDraw), .inout = EcsInOut }},
        .flags = EcsQueryMatchDisabled,
        .cache_kind = EcsQueryCacheAuto
    });

    box_draws_observer(world, "DrawsOnTerrainShape", (ecs_observer_desc_t){
        .query.terms = {{ .id = ecs_id(Terrain) }, { .id = ecs_id(ShapeMesh) }},
        .events = { EcsOnAdd, EcsOnRemove } }, BoxRenderTerrainOnShape);

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "render.TerrainResolves" }),
        .phase = EcsPreUpdate,
        .run = BoxRenderTerrainResolves,
        .ctx = state
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "extract.TerrainHeights" }),
        .phase = RenderExtract,
        .run = BoxRenderExtractTerrain,
        .ctx = state
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "extract.TerrainSamples" }),
        .phase = RenderExtract,
        .query.terms = {
            { .id = ecs_id(Terrain), .inout = EcsIn },
            { .id = TerrainSampled },
            { .id = ecs_id(RenderTerrainSample), .inout = EcsInOut, .oper = EcsOptional }
        },
        .run = BoxRenderExtractTerrainSamples,
        .ctx = state
    });
}
