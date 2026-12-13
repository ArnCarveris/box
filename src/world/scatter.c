/**
 * @file world/scatter.c
 * @brief Scatter: the front end of the scatter production of the placement grammar
 * (pcg/eval.c) over a region or a ChunkGrid cell, with the filters of its ground and avoid, whose
 * instances are root entities that the scatter owns, diffed by id and created in bulk.
 *
 * Candidates lie on a lattice in absolute world coordinates, each a function of its lattice
 * cell and the seed, so a region only picks the candidates within it and adjacent regions join.
 */

#include "world.h"
#include "../pcg/pcg.h"
#include "../terrain/terrain.h"
#include "../tile_terrain/tile_terrain.h"
#include <math.h>

/** Tiles at most that the band of kind_edge reaches */
#define BOX_SCATTER_KIND_REACH (32)

/** Entities a scatter reads at most: its ground and tiles, and each scatter it avoids with its
 * ground and tiles */
#define BOX_SCATTER_READS (2 + 3 * BOX_WORLD_SCATTER_AVOID)

/** Values of a tile of the kind filter */
#define BOX_SCATTER_TILE_NONE (0)
#define BOX_SCATTER_TILE_PASS (1)
#define BOX_SCATTER_TILE_EXCLUDED (2)

/** What the last finished evaluation of a Scatter read, to tell whether it has to run again */
typedef struct box_scatter_track_t {
    uint64_t ground;           /**< Fingerprint of the heights and masks it read */
    uint64_t placement;        /**< Fingerprint of where it read them: its region, the plane it
                                *   placed on, the regions of the scatters it avoids and the
                                *   frames of the terrains */
    double rect[4];            /**< Absolute region, empty when it had none */
    double margin;             /**< Meters around the region whose ground it read */
} box_scatter_track_t;

/** Engine state of a Scatter, added with it */
typedef struct ScatterState {
    Scatter config;            /**< Config of the last finished evaluation */
    bool done;                 /**< Whether config holds a finished evaluation */
    int32_t evaluations;       /**< Finished evaluations */
    uint64_t pass;             /**< Run of the system that last visited it */
    uint64_t deps;             /**< Sum of the versions of the entities it read */
    box_scatter_track_t track; /**< What the last evaluation read */
    box_pcg_roots_t instances; /**< The instances it placed, by id */
    ecs_entity_t area;         /**< pcg.Area it places on the GPU through, 0 for none */
    ecs_entity_t rule;         /**< pcg.Rule of the area */
    ecs_entity_t place;        /**< pcg.Rule of the instances of the rule */
    bool warned;               /**< It warned that it cannot place on the GPU */
} ScatterState;

static ECS_COMPONENT_DECLARE(ScatterState);

/** The scatters that the system has to look at, filled by the hooks of Scatter */
typedef struct box_scatter_queue_t {
    ecs_vec_t pending;         /**< ecs_entity_t added, set or enabled, or waiting */
    uint64_t pass;             /**< Number of the run of the system */
    int64_t visits;            /**< Scatters the system compared so far */
    ecs_map_t versions;        /**< Entity to the number of times its Scatter or TileTerrain
                                *   was added, set or removed */
    ecs_map_t watchers;        /**< Entity to the ecs_vec_t* of the scatters whose last
                                *   evaluation read it: its ground or an avoided scatter */
    uint64_t revision;         /**< box_terrain_revision at the last run of the system */
} box_scatter_queue_t;

/** A Scatter prepared for sampling: its production and the filters of its front end */
typedef struct box_scatter_ctx_t {
    ecs_world_t *world;        /**< The world */
    const Scatter *config;     /**< The scatter */
    box_pcg_program_t program; /**< Its production */
    box_pcg_lattice_t lattice; /**< Its lattice */
    box_pcg_eval_t eval;       /**< Its evaluation, for the ground */
    bool valid;                /**< Whether it places anything */
    bool masks;                /**< Filters by a mask channel of the terrain */
    bool normals;              /**< Needs the normal of the ground */
    bool kinds;                /**< Filters by the kind of the tile of its TileTerrain */
    double frame[2];           /**< Absolute X and Z of the TileTerrain entity */
    bool materials;            /**< Filters by the materials of the ground */
    uint8_t *tiles;            /**< Per tile of its grid, rows from -z, 1 where the kind passes,
                                *   2 where it is excluded */
    int32_t columns;           /**< Tiles along x of the grid */
    int32_t rows;              /**< Tiles along z of the grid */
    double tile;               /**< Edge of a tile */
    bool outside;              /**< Whether a point outside the grid passes the kind filter */
    int32_t reach;             /**< Tiles that the band of kind_edge reaches */
    double edge;               /**< Width of the band, at most reach tiles */
    bool clip;                 /**< Candidates of an avoided scatter must be within rect */
    double rect[4];            /**< Absolute region: x0, z0, x1, z1, x1 and z1 excluded */
    struct box_scatter_ctx_t *avoid; /**< The scatters it avoids */
    int32_t avoid_count;       /**< Number of them */
} box_scatter_ctx_t;

/** Construct Scatter values with the defaults, their padding zero so that the system can
 * compare a set value with the last evaluated one by bytes.
 *
 * @param ptr The components
 * @param count Number of components
 * @param ti Type info
 */
static void box_scatter_ctor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    Scatter *values = ptr;
    int32_t i;
    (void)ti;
    ecs_os_memset(values, 0, ECS_SIZEOF(Scatter) * count);
    for (i = 0; i < count; i ++) {
        values[i].density = 1;
        values[i].mask_channel = -1;
        values[i].mask_min = 0.5f;
        values[i].mask_max = 1;
        values[i].material_min = 0.5f;
        values[i].slope_max = 90;
        values[i].yaw = 360;
        values[i].scale_min = 1;
        values[i].scale_max = 1;
    }
}

/** Construct ScatterState values without instances.
 *
 * @param ptr The components
 * @param count Number of components
 * @param ti Type info
 */
static void box_scatter_state_ctor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    ScatterState *values = ptr;
    int32_t i;
    (void)ti;
    ecs_os_memset(values, 0, ECS_SIZEOF(ScatterState) * count);
    for (i = 0; i < count; i ++) {
        box_pcg_roots_init(&values[i].instances);
    }
}

/** Free the instance lists of ScatterState values, without deleting the instances.
 *
 * @param ptr The components
 * @param count Number of components
 * @param ti Type info
 */
static void box_scatter_state_dtor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    ScatterState *values = ptr;
    int32_t i;
    (void)ti;
    for (i = 0; i < count; i ++) {
        box_pcg_roots_fini(&values[i].instances);
    }
}

/** Move ScatterState values, the instances with them.
 *
 * @param dst_ptr The destination components, constructed
 * @param src_ptr The source components, left without instances
 * @param count Number of components
 * @param ti Type info
 */
static void box_scatter_state_move(
    void *dst_ptr,
    void *src_ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    ScatterState *dst = dst_ptr, *src = src_ptr;
    int32_t i;
    (void)ti;
    for (i = 0; i < count; i ++) {
        box_pcg_roots_fini(&dst[i].instances);
        dst[i] = src[i];
        box_pcg_roots_init(&src[i].instances);
    }
}

/** Copy ScatterState values as new ones: the instances belong to the source, so the copy owns
 * none and evaluates its scatter again.
 *
 * @param dst_ptr The destination components, constructed
 * @param src_ptr The source components
 * @param count Number of components
 * @param ti Type info
 */
static void box_scatter_state_copy(
    void *dst_ptr,
    const void *src_ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    (void)src_ptr;
    box_scatter_state_dtor(dst_ptr, count, ti);
    box_scatter_state_ctor(dst_ptr, count, ti);
}

/** Get how often the Scatter or TileTerrain of an entity changed.
 *
 * @param queue The queue
 * @param e The entity
 * @return The version, 0 for an entity that never did
 */
static uint64_t box_scatter_version(
    const box_scatter_queue_t *queue,
    ecs_entity_t e)
{
    const ecs_map_val_t *v = e ? ecs_map_get(&queue->versions, e) : NULL;

    return v ? *v : 0;
}

/** Queue the scatters whose last evaluation read an entity, so that the system compares their
 * inputs again.
 *
 * @param world The world
 * @param queue The queue
 * @param e The entity
 */
static void box_scatter_queue_watchers(
    const ecs_world_t *world,
    box_scatter_queue_t *queue,
    ecs_entity_t e)
{
    ecs_vec_t *list = ecs_map_get_deref(&queue->watchers, ecs_vec_t, e);
    if (list) {
        ecs_entity_t *entities = ecs_vec_first_t(list, ecs_entity_t);
        int32_t i = 0;
        while (i < ecs_vec_count(list)) {
            if (ecs_is_alive(world, entities[i])) {
                *ecs_vec_append_t(NULL, &queue->pending, ecs_entity_t) = entities[i ++];
            } else {
                ecs_vec_remove_t(list, ecs_entity_t, i);
            }
        }
    }
}

/** Record that the Scatter or TileTerrain of an entity changed and queue the scatters whose last
 * evaluation read it, so that the system compares their inputs again.
 *
 * @param world The world
 * @param queue The queue
 * @param e The entity
 */
static void box_scatter_notify(
    const ecs_world_t *world,
    box_scatter_queue_t *queue,
    ecs_entity_t e)
{
    ecs_map_val_t *v = ecs_map_ensure(&queue->versions, e);
    (*v) ++;
    box_scatter_queue_watchers(world, queue, e);
}

/** Add the versions of the entities a scatter reads.
 *
 * @param queue The queue
 * @param reads The entities
 * @param count Number of them
 * @return The sum of the versions
 */
static uint64_t box_scatter_versions(
    const box_scatter_queue_t *queue,
    const ecs_entity_t *reads,
    int32_t count)
{
    uint64_t result = 0;
    int32_t i;
    for (i = 0; i < count; i ++) {
        result += box_scatter_version(queue, reads[i]);
    }

    return result;
}

/** Register a scatter with the entities it reads, so that a change of one queues it.
 *
 * @param queue The queue
 * @param e The scatter entity
 * @param reads The entities
 * @param count Number of them
 */
static void box_scatter_watch(
    box_scatter_queue_t *queue,
    ecs_entity_t e,
    const ecs_entity_t *reads,
    int32_t count)
{
    int32_t i, j;
    for (i = 0; i < count; i ++) {
        ecs_vec_t *list = ecs_map_get_deref(&queue->watchers, ecs_vec_t, reads[i]);
        if (!list) {
            list = ecs_map_insert_alloc_t(&queue->watchers, ecs_vec_t, reads[i]);
            ecs_vec_init_t(NULL, list, ecs_entity_t, 0);
        }

        const ecs_entity_t *entities = ecs_vec_first_t(list, ecs_entity_t);
        bool found = false;
        for (j = 0; j < ecs_vec_count(list) && !found; j ++) {
            found = entities[j] == e;
        }

        if (!found) {
            *ecs_vec_append_t(NULL, list, ecs_entity_t) = e;
        }
    }
}

/** Delete the pcg.Area and pcg.Rule entities a scatter places on the GPU through.
 *
 * @param world The world
 * @param state The state of the scatter
 */
static void box_scatter_lowered_clear(
    ecs_world_t *world,
    ScatterState *state)
{
    ecs_entity_t ents[3] = { state->area, state->rule, state->place };
    int32_t i;
    for (i = 0; i < 3; i ++) {
        if (ents[i] && ecs_is_alive(world, ents[i])) {
            ecs_delete(world, ents[i]);
        }
    }

    state->area = state->rule = state->place = 0;
}

/** Delete the instances of scatters whose ScatterState is removed or deleted.
 *
 * @param it The iterator
 */
static void box_scatter_state_on_remove(
    ecs_iter_t *it)
{
    ScatterState *states = ecs_field(it, ScatterState, 0);
    int32_t i;
    if (ecs_is_fini(it->world)) {
        goto done;
    }

    for (i = 0; i < it->count; i ++) {
        box_pcg_roots_clear(it->world, &states[i].instances);
    }

done:
    return;
}

/** Delete the instances of scatters whose Scatter is removed, and forget the evaluation so that
 * a Scatter added again places them again.
 *
 * @param it The iterator
 */
static void box_scatter_on_remove(
    ecs_iter_t *it)
{
    int32_t i;
    if (ecs_is_fini(it->world)) {
        goto done;
    }

    for (i = 0; i < it->count; i ++) {
        box_scatter_notify(it->world, it->ctx, it->entities[i]);
        ScatterState *state = ecs_get_mut(it->world, it->entities[i], ScatterState);
        if (state) {
            box_pcg_roots_clear(it->world, &state->instances);
            box_scatter_lowered_clear(it->world, state);
            state->done = false;
        }
    }

done:
    return;
}


/** Find the terrain a scatter places on.
 *
 * @param world The world
 * @param config The scatter
 * @return The terrain, 0 for the plane
 */
static ecs_entity_t box_scatter_terrain(
    const ecs_world_t *world,
    const Scatter *config)
{
    return box_pcg_terrain(world, config->ground);
}

/** Get the entity whose TileTerrain the kind filter of a scatter reads.
 *
 * @param world The world
 * @param config The scatter
 * @return The entity, 0 without one or when it has no TileTerrain
 */
static ecs_entity_t box_scatter_tiles(
    const ecs_world_t *world,
    const Scatter *config)
{
    ecs_entity_t e = config->tiles;

    return e && ecs_is_alive(world, e) && ecs_has(world, e, TileTerrain) ? e : 0;
}

/** Get the entities a scatter reads: its ground and tiles, the scatters it avoids and their
 * grounds and tiles.
 *
 * @param world The world
 * @param e The scatter entity
 * @param config The scatter
 * @param out Receives the entities, BOX_SCATTER_READS at most
 * @return Number of entities
 */
static int32_t box_scatter_reads(
    const ecs_world_t *world,
    ecs_entity_t e,
    const Scatter *config,
    ecs_entity_t *out)
{
    int32_t result = 0, i;
    ecs_entity_t terrain = box_scatter_terrain(world, config);
    ecs_entity_t tiles = box_scatter_tiles(world, config);
    if (terrain) {
        out[result ++] = terrain;
    }

    if (tiles) {
        out[result ++] = tiles;
    }

    for (i = 0; i < BOX_WORLD_SCATTER_AVOID && config->avoid_radius > 0; i ++) {
        ecs_entity_t a = config->avoid[i];
        const Scatter *other = a && a != e && ecs_is_alive(world, a) ?
            ecs_get(world, a, Scatter) : NULL;
        if (a && a != e) {
            out[result ++] = a;
        }

        terrain = other ? box_scatter_terrain(world, other) : 0;
        if (terrain) {
            out[result ++] = terrain;
        }

        tiles = other ? box_scatter_tiles(world, other) : 0;
        if (tiles) {
            out[result ++] = tiles;
        }
    }

    return result;
}

/** Fingerprint the heights and masks a scatter reads over a region: those of its ground and of
 * the grounds of the scatters it avoids.
 *
 * @param world The world
 * @param e The scatter entity
 * @param config The scatter
 * @param rect The absolute region
 * @param margin Meters around the region that are read too
 * @param out Receives the fingerprint
 * @return Whether the heights are resident, always without a terrain
 */
static bool box_scatter_signature(
    const ecs_world_t *world,
    ecs_entity_t e,
    const Scatter *config,
    const double rect[4],
    double margin,
    uint64_t *out)
{
    ecs_entity_t terrains[1 + BOX_WORLD_SCATTER_AVOID];
    int32_t count = 0, i;
    bool result = true;
    ecs_entity_t terrain = box_scatter_terrain(world, config);
    uint64_t hash = 0xcbf29ce484222325ull;
    if (terrain) {
        terrains[count ++] = terrain;
    }

    for (i = 0; i < BOX_WORLD_SCATTER_AVOID && config->avoid_radius > 0; i ++) {
        ecs_entity_t a = config->avoid[i];
        const Scatter *other = a && a != e && ecs_is_alive(world, a) ?
            ecs_get(world, a, Scatter) : NULL;
        terrain = other ? box_scatter_terrain(world, other) : 0;
        if (terrain) {
            terrains[count ++] = terrain;
        }
    }

    for (i = 0; i < count; i ++) {
        double frame[3];
        uint64_t signature;
        box_terrain_origin(world, terrains[i], frame);
        result = box_terrain_signature(world, terrains[i],
            rect[0] - margin - frame[0], rect[1] - margin - frame[2],
            rect[2] + margin - frame[0], rect[3] + margin - frame[2], &signature) && result;
        hash = (hash ^ signature) * 0x100000001b3ull;
    }

    *out = hash;

    return result;
}

/** Free what a prepared scatter holds.
 *
 * @param ctx The prepared scatter
 */
static void box_scatter_release(
    box_scatter_ctx_t *ctx)
{
    ecs_os_free(ctx->tiles);
    ctx->tiles = NULL;
    ctx->kinds = false;
    box_pcg_program_fini(&ctx->program);
}

/** Prepare the kind filter of a scatter: the tiles of its TileTerrain that pass.
 *
 * A tile passes when its kind is one of kinds, or kinds is empty, and none of exclude_kinds. A
 * tile of an excluded kind is marked as such, which the band of kind_edge never reaches.
 *
 * @param ctx The scatter
 */
static void box_scatter_prepare_kinds(
    box_scatter_ctx_t *ctx)
{
    const Scatter *c = ctx->config;
    ecs_entity_t e = box_scatter_tiles(ctx->world, c);
    const TileTerrain *t = e ? ecs_get(ctx->world, e, TileTerrain) : NULL;
    WorldTransform buf;
    const WorldTransform *wt = e ? box_transform_world(ctx->world, e, &buf) : NULL;
    bool include = false, exclude = false;
    int32_t i, k;
    for (i = 0; i < BOX_WORLD_SCATTER_KINDS; i ++) {
        include |= c->kinds[i] != 0;
        exclude |= c->exclude_kinds[i] != 0;
    }

    if (t && (include || exclude)) {
        const TileKind *kinds = ecs_vec_first_t(&t->kinds, TileKind);
        int32_t count = ecs_vec_count(&t->kinds);
        uint8_t pass[BOX_TILE_TERRAIN_KINDS];
        char unknown;
        double size = (double)box_tile_terrain_size(t);
        int32_t n = count < BOX_TILE_TERRAIN_KINDS ? count : BOX_TILE_TERRAIN_KINDS;
        for (k = 0; k < BOX_TILE_TERRAIN_KINDS; k ++) {
            pass[k] = !include ? BOX_SCATTER_TILE_PASS : BOX_SCATTER_TILE_NONE;
        }

        for (k = 0; k < n; k ++) {
            bool listed = false, excluded = false;
            for (i = 0; i < BOX_WORLD_SCATTER_KINDS; i ++) {
                listed |= c->kinds[i] && c->kinds[i] == kinds[k].textures;
                excluded |= c->exclude_kinds[i] && c->exclude_kinds[i] == kinds[k].textures;
            }

            pass[k] = excluded ? BOX_SCATTER_TILE_EXCLUDED :
                (!include || listed) ? BOX_SCATTER_TILE_PASS : BOX_SCATTER_TILE_NONE;
        }

        box_tile_terrain_dims(t->tiles, &ctx->columns, &ctx->rows);
        ctx->tiles = box_tile_terrain_indices(t, ctx->columns, ctx->rows, &unknown);
        for (i = 0; i < ctx->columns * ctx->rows; i ++) {
            ctx->tiles[i] = pass[ctx->tiles[i]];
        }

        ctx->kinds = true;
        ctx->frame[0] = wt ? wt->position[0] : 0.0;
        ctx->frame[1] = wt ? wt->position[2] : 0.0;
        ctx->tile = size;
        ctx->outside = !include;
        ctx->reach = c->kind_edge > 0 && isfinite(c->kind_edge) ?
            (int32_t)fmin(ceil((double)c->kind_edge / size), BOX_SCATTER_KIND_REACH) : 0;
        ctx->edge = fmin((double)c->kind_edge, (double)ctx->reach * size);
    }
}
/** Check whether a tile passes the kind filter.
 *
 * @param ctx The scatter
 * @param x Column of the tile, from -x
 * @param z Row of the tile, from -z
 * @return Whether it does, for a tile outside the grid whether a point there does
 */
static bool box_scatter_tile_passes(
    const box_scatter_ctx_t *ctx,
    int32_t x,
    int32_t z)
{
    return x >= 0 && z >= 0 && x < ctx->columns && z < ctx->rows ?
        ctx->tiles[z * ctx->columns + x] == BOX_SCATTER_TILE_PASS : ctx->outside;
}

/** Check whether a tile is of an excluded kind.
 *
 * @param ctx The scatter
 * @param x Column of the tile, from -x
 * @param z Row of the tile, from -z
 * @return Whether it is, never for a tile outside the grid
 */
static bool box_scatter_tile_excluded(
    const box_scatter_ctx_t *ctx,
    int32_t x,
    int32_t z)
{
    return x >= 0 && z >= 0 && x < ctx->columns && z < ctx->rows &&
        ctx->tiles[z * ctx->columns + x] == BOX_SCATTER_TILE_EXCLUDED;
}

/** Get the weight of the kind filter under a point: 1 on a tile that passes, else fading to 0
 * over the band of kind_edge around the tiles that do.
 *
 * @param ctx The scatter
 * @param x X relative to the TileTerrain entity
 * @param z Z relative to the TileTerrain entity
 * @return The weight
 */
static float box_scatter_kind_weight(
    const box_scatter_ctx_t *ctx,
    double x,
    double z)
{
    double fx = x / ctx->tile + (double)ctx->columns * 0.5;
    double fz = z / ctx->tile + (double)ctx->rows * 0.5;
    int32_t cx, cz, dx, dz, r = ctx->reach;
    double best = ctx->edge;
    fx = fmax(fmin(fx, 1e9), -1e9);
    fz = fmax(fmin(fz, 1e9), -1e9);
    cx = (int32_t)floor(fx);
    cz = (int32_t)floor(fz);
    float result = 0.0f;
    if (box_scatter_tile_excluded(ctx, cx, cz)) {
        result = 0.0f;
    } else if (box_scatter_tile_passes(ctx, cx, cz)) {
        result = 1.0f;
    } else if (r > 0 && cx >= -r - 1 && cz >= -r - 1 && cx <= ctx->columns + r &&
        cz <= ctx->rows + r)
    {
        for (dz = -r; dz <= r; dz ++) {
            for (dx = -r; dx <= r; dx ++) {
                int32_t tx = cx + dx, tz = cz + dz;
                double ox = fx < tx ? tx - fx : fx > tx + 1 ? fx - tx - 1 : 0;
                double oz = fz < tz ? tz - fz : fz > tz + 1 ? fz - tz - 1 : 0;
                double d = sqrt(ox * ox + oz * oz) * ctx->tile;
                if (d < best && box_scatter_tile_passes(ctx, tx, tz)) {
                    best = d;
                }
            }
        }

        result = (float)(1.0 - best / ctx->edge);
    }

    return result;
}
/** Get the weight of a mask value: 1 within the range, fading to 0 over the edge outside it.
 *
 * @param config The scatter
 * @param v The value
 * @return The weight
 */
static float box_scatter_mask_weight(
    const Scatter *config,
    float v)
{
    float d = v < config->mask_min ? config->mask_min - v :
        v > config->mask_max ? v - config->mask_max : 0;
    float result = d <= 0 ? 1.0f : config->mask_edge > 0 ? 1.0f - d / config->mask_edge : 0;

    return result > 0 ? result : 0;
}

/** Check whether a scatter places an instance within a radius of a point, wherever its regions
 * are: within its extent when it has one, anywhere for the cells of a grid.
 *
 * @param ctx The scatter
 * @param p Absolute X and Z
 * @param radius The radius
 * @return Whether it does
 */
static bool box_scatter_near(
    box_scatter_ctx_t *ctx,
    const double p[2],
    double radius)
{
    const box_pcg_lattice_t *lat = &ctx->lattice;
    const box_pcg_prod_t *prod = ecs_vec_first_t(&ctx->program.prods, box_pcg_prod_t);
    int64_t x0 = (int64_t)floor((p[0] - radius) / lat->lattice);
    int64_t x1 = (int64_t)floor((p[0] + radius) / lat->lattice);
    int64_t z0 = (int64_t)floor((p[1] - radius) / lat->lattice);
    int64_t z1 = (int64_t)floor((p[1] + radius) / lat->lattice);
    int64_t ix, iz;
    bool result = false;
    for (iz = z0; iz <= z1 && !result; iz ++) {
        for (ix = x0; ix <= x1 && !result; ix ++) {
            box_pcg_elem_t elem;
            box_pcg_sample_t g;
            double q[2];
            box_pcg_lattice_candidate(lat, ix, iz, q);
            double dx = q[0] - p[0], dz = q[1] - p[1];
            if (dx * dx + dz * dz >= radius * radius) {
                continue;
            }

            if (ctx->clip && (q[0] < ctx->rect[0] || q[1] < ctx->rect[1] ||
                q[0] >= ctx->rect[2] || q[1] >= ctx->rect[3]))
            {
                continue;
            }

            result = box_pcg_scatter_accept(&ctx->eval, prod, lat, ix, iz, q, &elem, &g) ==
                BOX_PCG_KEPT;
        }
    }

    return result;
}

/** Read what the filters of a scatter need of the ground under a candidate beyond its height.
 *
 * @param ctx The scatter
 * @param g The ground, its normal read when needed
 * @param mask Receives the value of the filtering mask channel, 1 without
 * @param kind Receives the weight of the kind filter, 1 without
 * @param material Receives the summed weight of the listed materials, 1 without
 * @return Whether the ground there is known
 */
static bool box_scatter_ground(
    box_scatter_ctx_t *ctx,
    box_pcg_sample_t *g,
    float *mask,
    float *kind,
    float *material)
{
    const box_pcg_ground_t *gr = &ctx->eval.ground;
    double x = g->x - gr->frame[0], z = g->z - gr->frame[2];
    bool result = true;
    *mask = *kind = *material = 1.0f;
    if (gr->terrain && ctx->normals) {
        result = box_pcg_sample_normal(gr, g);
    }

    if (result && gr->terrain && ctx->masks) {
        vec4 m = {0, 0, 0, 0};
        result = box_terrain_mask(ctx->world, gr->terrain, x, z, m);
        *mask = m[ctx->config->mask_channel];
    }

    if (result && ctx->kinds) {
        *kind = box_scatter_kind_weight(ctx, g->x - ctx->frame[0], g->z - ctx->frame[1]);
    }

    if (result && gr->terrain && ctx->materials) {
        ecs_entity_t m[4];
        float w[4];
        int32_t i, k;
        result = box_terrain_material(ctx->world, gr->terrain, x, z, m, w);
        *material = 0;
        for (i = 0; i < 4; i ++) {
            for (k = 0; m[i] && k < 8; k ++) {
                *material += ctx->config->materials[k] == m[i] ? w[i] : 0.0f;
            }
        }
    }

    return result;
}

/** Filter a candidate of a scatter by its ground: height, slope, mask, kind and materials, and
 * keep it clear of the instances of the scatters it avoids.
 *
 * @param ev The evaluation
 * @param ptr The scatter
 * @param elem The candidate
 * @param g The ground under it
 * @return BOX_PCG_KEPT, BOX_PCG_FILTERED or BOX_PCG_AVOIDED
 */
static int32_t box_scatter_filter(
    box_pcg_eval_t *ev,
    void *ptr,
    const box_pcg_elem_t *elem,
    box_pcg_sample_t *g)
{
    box_scatter_ctx_t *ctx = ptr;
    const Scatter *c = ctx->config;
    float mask, kind, material;
    bool pass = box_scatter_ground(ctx, g, &mask, &kind, &material);
    int32_t a;
    (void)ev;
    if (pass && c->height_min < c->height_max) {
        pass = g->height >= c->height_min && g->height <= c->height_max;
    }

    if (pass && ctx->normals) {
        pass = g->slope >= c->slope_min && g->slope <= c->slope_max;
    }

    if (pass && ctx->masks) {
        float w = box_scatter_mask_weight(c, mask);
        pass = w >= 1.0f || (w > 0 && box_pcg_random(elem, BOX_PCG_SALT_MASK) < (double)w);
    }

    if (pass && ctx->kinds) {
        pass = kind >= 1.0f ||
            (kind > 0 && box_pcg_random(elem, BOX_PCG_SALT_KIND) < (double)kind);
    }

    if (pass && ctx->materials) {
        pass = material >= c->material_min;
    }

    int32_t result = pass ? BOX_PCG_KEPT : BOX_PCG_FILTERED;
    double p[2] = { elem->x, elem->z };
    for (a = 0; a < ctx->avoid_count && result == BOX_PCG_KEPT; a ++) {
        if (box_scatter_near(&ctx->avoid[a], p, (double)c->avoid_radius)) {
            result = BOX_PCG_AVOIDED;
        }
    }

    return result;
}

/** Prepare a scatter for sampling: its production, its lattice and its ground.
 *
 * @param world The world
 * @param config The scatter
 * @param plane Absolute Y of the plane without a terrain
 * @param ctx Receives the prepared scatter
 * @return Whether the scatter places anything
 */
static bool box_scatter_prepare(
    ecs_world_t *world,
    const Scatter *config,
    double plane,
    box_scatter_ctx_t *ctx)
{
    static const double none[4] = {0, 0, 0, 0};
    PcgItem items[BOX_WORLD_SCATTER_ITEMS];
    int32_t i;
    *ctx = (box_scatter_ctx_t){ .world = world, .config = config };
    for (i = 0; i < BOX_WORLD_SCATTER_ITEMS; i ++) {
        items[i] = (PcgItem){ config->items[i].prefab, config->items[i].weight };
    }

    box_pcg_program_init(&ctx->program);
    box_pcg_program_rule(&ctx->program, 0, 0);
    *ecs_vec_append_t(NULL, &ctx->program.starts, int32_t) = 0;
    box_pcg_prod_t *prod = box_pcg_program_prod(&ctx->program, BoxPcgScatter);
    prod->density = config->density;
    prod->spacing = config->spacing;
    prod->mode = config->mode;
    prod->seed = config->seed;
    prod->fixed_seed = true;
    prod->filter = box_scatter_filter;
    prod->filter_ctx = ctx;
    box_pcg_place_init(&prod->place, items, BOX_WORLD_SCATTER_ITEMS, config->align,
        config->yaw, config->scale_min, config->scale_max, config->sink);
    box_pcg_program_finish(&ctx->program);
    ctx->valid = box_pcg_lattice_init(&ctx->lattice, config->density, config->spacing,
        config->mode, config->seed) && prod->place.weight > 0;

    box_pcg_ground_t ground;
    box_pcg_ground_init(world, box_scatter_terrain(world, config), plane, &ground);
    box_pcg_eval_init(&ctx->eval, world, &ctx->program, &ground, none, NULL);
    if (ground.terrain) {
        const Terrain *t = ecs_get(world, ground.terrain, Terrain);
        ctx->masks = t->masks && config->mask_channel >= 0 && config->mask_channel < 4;
        for (i = 0; i < 8; i ++) {
            ctx->materials |= config->materials[i] != 0;
        }

        if (ctx->materials) {
            box_terrain_material_weight(world, ground.terrain, 0, 0, 0, NULL);
        }
    }

    box_scatter_prepare_kinds(ctx);
    ctx->normals = config->align > 0 || config->slope_min > 0 || config->slope_max < 90;

    return ctx->valid;
}

/** Get the absolute region of a scatter and the absolute position of its entity: its extent
 * from the entity, else the cell of its nearest ChunkGrid ancestor.
 *
 * @param world The world
 * @param e The scatter entity
 * @param config The scatter
 * @param rect Receives the region: x0, z0, x1, z1
 * @param anchor Receives the absolute position of the entity
 * @param plane Receives the absolute Y of the plane Y 0 of the parent, may be NULL
 * @return Whether the scatter has a region
 */
static bool box_scatter_region(
    const ecs_world_t *world,
    ecs_entity_t e,
    const Scatter *config,
    double rect[4],
    double anchor[3],
    double *plane)
{
    const Position *own = ecs_get(world, e, Position);
    const ChunkGridCell *cell = NULL;
    double offset[3] = {0, 0, 0};
    ecs_entity_t cur = e;
    bool result = false;
    int32_t a;
    if (config->extent[0] > 0 && config->extent[1] > 0) {
        box_world_position(world, e, anchor);
        rect[0] = anchor[0];
        rect[1] = anchor[2];
        rect[2] = anchor[0] + (double)config->extent[0];
        rect[3] = anchor[2] + (double)config->extent[1];
        result = true;
        goto done;
    }

    while (cur && !(cell = ecs_get(world, cur, ChunkGridCell))) {
        const Position *p = ecs_get(world, cur, Position);
        if (p) {
            offset[0] += (double)p->x;
            offset[1] += (double)p->y;
            offset[2] += (double)p->z;
        }

        cur = ecs_get_parent(world, cur);
    }

    if (cell && cell->size[0] > 0 && cell->size[2] > 0) {
        for (a = 0; a < 3; a ++) {
            anchor[a] = (double)cell->cell[a] * (double)cell->size[a] + offset[a];
        }

        rect[0] = (double)cell->cell[0] * (double)cell->size[0];
        rect[1] = (double)cell->cell[2] * (double)cell->size[2];
        rect[2] = (double)(cell->cell[0] + 1) * (double)cell->size[0];
        rect[3] = (double)(cell->cell[2] + 1) * (double)cell->size[2];
        result = true;
    }

done:
    if (plane) {
        *plane = result ? anchor[1] - (own ? (double)own->y : 0.0) : 0.0;
    }

    return result;
}

/** Prepare the scatters a scatter avoids, without the scatters they avoid.
 *
 * @param world The world
 * @param e The scatter entity
 * @param config The scatter
 * @param out Receives the prepared scatters, BOX_WORLD_SCATTER_AVOID of them
 * @return Number of prepared scatters
 */
static int32_t box_scatter_avoid_prepare(
    ecs_world_t *world,
    ecs_entity_t e,
    const Scatter *config,
    box_scatter_ctx_t *out)
{
    int32_t result = 0, i;
    double anchor[3], rect[4], plane = 0;
    for (i = 0; i < BOX_WORLD_SCATTER_AVOID && config->avoid_radius > 0; i ++) {
        ecs_entity_t a = config->avoid[i];
        const Scatter *other = a && a != e && ecs_is_alive(world, a) ?
            ecs_get(world, a, Scatter) : NULL;
        if (!other) {
            continue;
        }

        box_scatter_region(world, a, other, rect, anchor, &plane);
        if (!box_scatter_prepare(world, other, plane, &out[result])) {
            box_scatter_release(&out[result]);
            continue;
        }

        out[result].clip = other->extent[0] > 0 && other->extent[1] > 0 &&
            box_scatter_region(world, a, other, out[result].rect, anchor, NULL);
        result ++;
    }

    return result;
}

/** Add a value to a fingerprint by its bits.
 *
 * @param hash The fingerprint
 * @param value The value
 * @return The fingerprint with the value
 */
static uint64_t box_scatter_mix(
    uint64_t hash,
    double value)
{
    uint64_t bits;
    ecs_os_memcpy(&bits, &value, ECS_SIZEOF(bits));
    hash = (hash ^ bits) * 0x100000001b3ull;

    return hash ^ (hash >> 32);
}

/** Fingerprint where a scatter reads: its region and the plane it places on, the regions of the
 * scatters it avoids that clip to one, and the frames of its terrain and of theirs. The
 * instances are roots at absolute positions, so a move of any of these places them elsewhere.
 *
 * @param world The world
 * @param e The scatter entity
 * @param config The scatter
 * @return The fingerprint
 */
static uint64_t box_scatter_placement(
    const ecs_world_t *world,
    ecs_entity_t e,
    const Scatter *config)
{
    ecs_entity_t reads[BOX_SCATTER_READS];
    int32_t count = box_scatter_reads(world, e, config, reads), i, j;
    double rect[4] = {0, 0, 0, 0}, anchor[3], plane = 0;
    uint64_t hash = 0xcbf29ce484222325ull;
    box_scatter_region(world, e, config, rect, anchor, &plane);
    for (j = 0; j < 4; j ++) {
        hash = box_scatter_mix(hash, rect[j]);
    }

    hash = box_scatter_mix(hash, plane);
    for (i = 0; i < count; i ++) {
        if (!ecs_is_alive(world, reads[i])) {
            continue;
        }

        const Scatter *other = ecs_get(world, reads[i], Scatter);
        if (other && other->extent[0] > 0 && other->extent[1] > 0) {
            double other_rect[4] = {0, 0, 0, 0};
            box_scatter_region(world, reads[i], other, other_rect, anchor, NULL);
            for (j = 0; j < 4; j ++) {
                hash = box_scatter_mix(hash, other_rect[j]);
            }
        }

        if (ecs_id(Terrain) && ecs_has(world, reads[i], Terrain)) {
            double frame[3];
            box_terrain_origin(world, reads[i], frame);
            for (j = 0; j < 3; j ++) {
                hash = box_scatter_mix(hash, frame[j]);
            }
        }

        if (ecs_has(world, reads[i], TileTerrain)) {
            WorldTransform buf;
            const WorldTransform *wt = box_transform_world(world, reads[i], &buf);
            for (j = 0; wt && j < 3; j ++) {
                hash = box_scatter_mix(hash, wt->position[j]);
            }
        }
    }

    return hash;
}

/** Evaluate a scatter: wait for its ground, then diff its instances with the placements of its
 * production by id.
 *
 * @param world The world
 * @param e The scatter entity
 * @param config The scatter
 * @param owned Its instances, replaced when it finishes
 * @param track What the last evaluation read, replaced when it finishes
 * @param status Receives the counts and times
 * @return Whether it finished, false while it waits for the ground
 */
static bool box_scatter_evaluate(
    ecs_world_t *world,
    ecs_entity_t e,
    const Scatter *config,
    box_pcg_roots_t *owned,
    box_scatter_track_t *track,
    ScatterStatus *status)
{
    box_scatter_ctx_t ctx, avoid[BOX_WORLD_SCATTER_AVOID];
    double rect[4] = {0, 0, 0, 0}, anchor[3] = {0, 0, 0}, margin = 1.0, plane = 0;
    int32_t avoid_count = 0, a;
    bool result = true, valid;
    ecs_vec_t placements;
    ecs_time_t start;
    ecs_os_get_time(&start);
    ecs_vec_init_t(NULL, &placements, box_pcg_placement_t, 0);
    valid = box_scatter_region(world, e, config, rect, anchor, &plane);
    valid = box_scatter_prepare(world, config, plane, &ctx) && valid;
    if (valid) {
        avoid_count = box_scatter_avoid_prepare(world, e, config, avoid);
        ctx.avoid = avoid;
        ctx.avoid_count = avoid_count;
    }

    for (a = 0; a < avoid_count; a ++) {
        double m = (double)config->avoid_radius + 3.0 * avoid[a].lattice.lattice + 1.0;
        margin = m > margin ? m : margin;
    }

    result = !valid || box_pcg_ground_ready(&ctx.eval.ground, rect, margin, true);
    for (a = 0; a < avoid_count && result; a ++) {
        result = box_pcg_ground_ready(&avoid[a].eval.ground, rect, margin, true);
    }

    if (!result) {
        status->waiting = true;
        goto done;
    }

    *track = (box_scatter_track_t){0};
    if (valid) {
        ctx.eval.out = &placements;
        ecs_os_memcpy_n(ctx.eval.own, rect, double, 4);
        ecs_os_memcpy_n(ctx.eval.rect, rect, double, 4);
        box_pcg_eval_run(&ctx.eval, config->seed);
        status->candidates = ctx.eval.stats.candidates;
        status->thinned = ctx.eval.stats.thinned;
        status->filtered = ctx.eval.stats.filtered;
        status->avoided = ctx.eval.stats.avoided;
        ecs_os_memcpy_n(track->rect, rect, double, 4);
        track->margin = margin;
        box_scatter_signature(world, e, config, rect, margin, &track->ground);
    }

    track->placement = box_scatter_placement(world, e, config);
    box_pcg_roots_apply(world, owned, &placements, config->spatial_ignore,
        &status->create_ms, &status->delete_ms);
    status->instances = ecs_vec_count(&owned->entities);

done:
    box_scatter_release(&ctx);
    for (a = 0; a < avoid_count; a ++) {
        box_scatter_release(&avoid[a]);
    }

    status->time_ms = (float)(ecs_time_measure(&start) * 1000.0);
    status->per_ms = status->time_ms > 0 ? (float)status->instances / status->time_ms : 0;
    ecs_vec_fini_t(NULL, &placements, box_pcg_placement_t);

    return result;
}

/** Check whether a scatter keeps clear of the instances of other scatters.
 *
 * @param config The scatter
 * @return Whether it avoids any
 */
static bool box_scatter_has_avoid(
    const Scatter *config)
{
    bool result = false;
    int32_t i;
    for (i = 0; i < BOX_WORLD_SCATTER_AVOID; i ++) {
        result = result || (config->avoid[i] && config->avoid_radius > 0);
    }

    return result;
}

/** Find the ChunkGrid cell a scatter without an extent places in: its nearest ancestor with a
 * ChunkGridCell, and the offset of the scatter from the corner of the cell.
 *
 * @param world The world
 * @param e The scatter entity
 * @param offset Receives the offset of the scatter from the corner of the cell
 * @return The cell entity, 0 when it has none
 */
static ecs_entity_t box_scatter_cell(
    const ecs_world_t *world,
    ecs_entity_t e,
    double offset[3])
{
    ecs_entity_t cur;
    offset[0] = offset[1] = offset[2] = 0;
    for (cur = e; cur; cur = ecs_get_parent(world, cur)) {
        if (ecs_has(world, cur, ChunkGridCell)) {
            break;
        }

        const Position *p = ecs_get(world, cur, Position);
        if (p) {
            offset[0] += p->x;
            offset[1] += p->y;
            offset[2] += p->z;
        }
    }

    return cur;
}

/** Check whether a scatter places on the GPU: it places on a ground Terrain over an extent or
 * the cell of a ChunkGrid, and avoids no other scatter, which only the scatters of the template
 * of a ChunkGrid can.
 *
 * @param world The world
 * @param e The scatter entity
 * @param config The scatter
 * @return Whether it places on the GPU
 */
static bool box_scatter_lowers(
    const ecs_world_t *world,
    ecs_entity_t e,
    const Scatter *config)
{
    double offset[3];
    bool region = (config->extent[0] > 0 && config->extent[1] > 0) ||
        box_scatter_cell(world, e, offset) != 0;

    return region && box_scatter_terrain(world, config) != 0 && !box_scatter_has_avoid(config);
}

/** Get an entity of the lowering of a scatter, made when missing.
 *
 * @param world The world
 * @param parent The parent of the entity
 * @param cur The entity, 0 when it has none yet
 * @return The entity
 */
static ecs_entity_t box_scatter_lowered_entity(
    ecs_world_t *world,
    ecs_entity_t parent,
    ecs_entity_t cur)
{
    ecs_entity_t result = cur;
    if (!result || !ecs_is_alive(world, result)) {
        result = ecs_new_w_pair(world, EcsChildOf, parent);
    }

    return result;
}

void box_scatter_lower_prod(
    ecs_world_t *world,
    ecs_entity_t prod,
    ecs_entity_t place,
    const Scatter *config,
    const ecs_entity_t *items,
    float range,
    ecs_entity_t kind,
    const ecs_entity_t *avoid,
    int32_t avoid_count)
{
    ecs_entity_t item = 0;
    int32_t i, n = 0;
    ecs_iter_t it = ecs_children(world, place);
    while (ecs_children_next(&it)) {
        item = item ? item : it.entities[0];
    }

    item = item ? item : ecs_new_w_pair(world, EcsChildOf, place);
    ecs_add_id(world, place, PcgRule);
    ecs_set(world, prod, PcgScatter, { .density = config->density,
        .spacing = config->spacing, .mode = config->mode, .seed = config->seed,
        .emit = place, .range = range });

    PcgWhen *when = ecs_ensure(world, prod, PcgWhen);
    ecs_vec_clear(&when->materials);
    ecs_vec_clear(&when->relations);
    when->slope = (PcgRange){0};
    when->height = (PcgRange){0};
    when->field = -1;
    when->field_range = (PcgRange){0};
    when->material_min = config->material_min;
    when->tiles = box_scatter_tiles(world, config);
    when->kind_edge = config->kind_edge;
    ecs_os_memcpy_n(when->kinds, config->kinds, ecs_entity_t, 8);
    ecs_os_memcpy_n(when->exclude_kinds, config->exclude_kinds, ecs_entity_t, 8);
    if (config->slope_min > 0 || config->slope_max < 90) {
        when->slope = (PcgRange){ config->slope_min, config->slope_max, 0 };
    }

    if (config->height_min < config->height_max) {
        when->height = (PcgRange){ config->height_min, config->height_max, 0 };
    }

    if (config->mask_channel >= 0 && config->mask_channel < 4) {
        when->field = config->mask_channel;
        when->field_range = (PcgRange){ config->mask_min, config->mask_max,
            config->mask_edge };
    }

    for (i = 0; i < 8; i ++) {
        if (config->materials[i]) {
            *ecs_vec_append_t(NULL, &when->materials, ecs_entity_t) = config->materials[i];
        }
    }

    for (i = 0; i < avoid_count; i ++) {
        *ecs_vec_append_t(NULL, &when->relations, PcgRelation) = (PcgRelation){
            .kind = avoid[i], .min = config->avoid_radius };
    }

    ecs_modified(world, prod, PcgWhen);

    PcgPlace pl = { .align = config->align, .yaw = config->yaw,
        .scale = { config->scale_min, config->scale_max }, .sink = config->sink,
        .kinds = { kind } };
    for (i = 0; i < BOX_WORLD_SCATTER_ITEMS; i ++) {
        ecs_entity_t prefab = items ? items[i] : config->items[i].prefab;
        if (prefab && config->items[i].weight > 0) {
            pl.items[n ++] = (PcgItem){ prefab, config->items[i].weight };
        }
    }

    ecs_set_ptr(world, item, PcgPlace, &pl);
}

/** Place a scatter on the GPU through a pcg.Area below its entity over its region, its extent
 * or the cell of its ChunkGrid, whose rule the scatter lowers to, and take the counts of the
 * area.
 *
 * @param world The world
 * @param e The scatter entity
 * @param config The scatter
 * @param state Its state, holding the entities of the lowering
 * @param status Receives the counts
 */
static void box_scatter_lower(
    ecs_world_t *world,
    ecs_entity_t e,
    const Scatter *config,
    ScatterState *state,
    ScatterStatus *status)
{
    double offset[3], center[2], size[2];
    float range = 0;
    ecs_entity_t cell = box_scatter_cell(world, e, offset);
    if (config->extent[0] > 0 && config->extent[1] > 0) {
        size[0] = config->extent[0];
        size[1] = config->extent[1];
        center[0] = size[0] * 0.5;
        center[1] = size[1] * 0.5;
    } else {
        const ChunkGridCell *c = ecs_get(world, cell, ChunkGridCell);
        ecs_entity_t grid = ecs_get_parent(world, cell);
        const ChunkGrid *g = grid ? ecs_get(world, grid, ChunkGrid) : NULL;
        int32_t l;
        size[0] = c->size[0];
        size[1] = c->size[2];
        center[0] = size[0] * 0.5 - offset[0];
        center[1] = size[1] * 0.5 - offset[2];
        for (l = 0; g && l < BOX_WORLD_CHUNK_LEVELS && g->levels[l] > 0; l ++) {
            range = g->levels[l] + g->hysteresis;
        }
    }

    bool changed = !state->area || !ecs_is_alive(world, state->area) ||
        ecs_os_memcmp(&state->config, config, ECS_SIZEOF(Scatter));
    ecs_entity_t area = box_scatter_lowered_entity(world, e, state->area);
    ecs_entity_t rule = box_scatter_lowered_entity(world, e, state->rule);
    ecs_entity_t place = box_scatter_lowered_entity(world, e, state->place);
    state->area = area;
    state->rule = rule;
    state->place = place;
    if (changed) {
        ecs_entity_t prod = 0;
        ecs_iter_t it = ecs_children(world, rule);
        while (ecs_children_next(&it)) {
            prod = prod ? prod : it.entities[0];
        }

        prod = prod ? prod : ecs_new_w_pair(world, EcsChildOf, rule);
        ecs_add_id(world, rule, PcgRule);
        box_scatter_lower_prod(world, prod, place, config, NULL, range, 0, NULL, 0);
        ecs_set(world, area, Position, { (float)center[0], 0, (float)center[1] });
        ecs_set(world, area, Rectangle, {{ (float)size[0], (float)size[1] }});
        ecs_set(world, area, PcgArea, { .rule = rule, .seed = config->seed,
            .ground = box_scatter_terrain(world, config), .chunk = 64, .gpu = true });
    }

    const PcgStatus *ps = ecs_get(world, area, PcgStatus);
    if (ps) {
        status->instances = ps->instances;
        status->candidates = ps->candidates;
        status->thinned = ps->thinned;
        status->filtered = ps->filtered;
        status->waiting = ps->pending > 0;
        status->time_ms = ps->time_ms;
        status->evaluations = ps->evaluations;
    }
}

/** Queue the scatters of a hook or observer for the next run of the system.
 *
 * @param it The iterator, its ctx the queue
 */
static void box_scatter_queue_add(
    ecs_iter_t *it)
{
    box_scatter_queue_t *queue = it->ctx;
    int32_t i;
    for (i = 0; i < it->count; i ++) {
        *ecs_vec_append_t(NULL, &queue->pending, ecs_entity_t) = it->entities[i];
        box_scatter_notify(it->world, queue, it->entities[i]);
    }
}

/** Queue the scatters that read an entity whose TileTerrain changed.
 *
 * @param it The iterator, its ctx the queue
 */
static void box_scatter_tiles_changed(
    ecs_iter_t *it)
{
    box_scatter_queue_t *queue = it->ctx;
    int32_t i;
    for (i = 0; i < it->count; i ++) {
        box_scatter_notify(it->world, queue, it->entities[i]);
    }
}

/** Queue the scatters that moved, and those that read an entity that moved: its ground or a
 * scatter it avoids, or an ancestor of either. A move that leaves the placement as it was queues
 * a comparison only.
 *
 * @param world The world
 * @param entities The entities whose static transform changed
 * @param count Number of entities
 * @param ctx The queue
 */
static void box_scatter_moved(
    ecs_world_t *world,
    const ecs_entity_t *entities,
    int32_t count,
    void *ctx)
{
    box_scatter_queue_t *queue = ctx;
    int32_t i;
    for (i = 0; i < count; i ++) {
        box_scatter_queue_watchers(world, queue, entities[i]);
    }
}

/** Free the queue of scatters.
 *
 * @param ptr The queue
 */
static void box_scatter_queue_free(
    void *ptr)
{
    box_scatter_queue_t *queue = ptr;
    ecs_map_iter_t it = ecs_map_iter(&queue->watchers);
    while (ecs_map_next(&it)) {
        ecs_vec_t *list = ecs_map_ptr(&it);
        ecs_vec_fini_t(NULL, list, ecs_entity_t);
        ecs_os_free(list);
    }

    ecs_map_fini(&queue->watchers);
    ecs_map_fini(&queue->versions);
    ecs_vec_fini_t(NULL, &queue->pending, ecs_entity_t);
    ecs_os_free(queue);
}

/** Queue the scatters that read a terrain, when the heights or masks of any terrain may have
 * changed since the last run.
 *
 * @param world The world
 * @param queue The queue
 */
static void box_scatter_terrain_changed(
    const ecs_world_t *world,
    box_scatter_queue_t *queue)
{
    uint64_t revision = ecs_id(Terrain) ? box_terrain_revision(world) : 0;
    if (revision != queue->revision) {
        ecs_map_iter_t it = ecs_map_iter(&queue->watchers);
        queue->revision = revision;
        while (ecs_map_next(&it)) {
            ecs_entity_t terrain = ecs_map_key(&it);
            const ecs_vec_t *list = ecs_map_ptr(&it);
            if (ecs_is_alive(world, terrain) && ecs_has(world, terrain, Terrain)) {
                ecs_os_memcpy_n(ecs_vec_grow_t(NULL, &queue->pending, ecs_entity_t,
                    ecs_vec_count(list)), ecs_vec_first_t(list, ecs_entity_t),
                    ecs_entity_t, ecs_vec_count(list));
            }
        }
    }
}

/** Evaluate the queued scatters: those added, set or enabled since the last run whose config
 * differs from their last evaluation, and those that wait for their ground, which stay queued.
 *
 * A scatter also evaluates again when what it read changed: an avoided scatter, its TileTerrain,
 * the heights and masks over its region, or where it reads them, as when the scatter, its
 * ground, an avoided scatter or an ancestor of one of them moves.
 *
 * Runs after the ChunkGrid cells of the frame were created. A scatter entity without a
 * Position gets one, so that its region has an origin.
 *
 * @param it The iterator of the system
 */
static void BoxWorldScatter(
    ecs_iter_t *it)
{
    ecs_world_t *world = it->world;
    box_scatter_queue_t *queue = it->ctx;
    ecs_vec_t pending;
    int32_t i, count;
    box_scatter_terrain_changed(world, queue);
    pending = queue->pending;
    count = ecs_vec_count(&pending);
    if (!count) {
        goto done;
    }

    ecs_vec_init_t(NULL, &queue->pending, ecs_entity_t, 0);
    queue->pass ++;
    for (i = 0; i < count; i ++) {
        ecs_entity_t e = *ecs_vec_get_t(&pending, ecs_entity_t, i);
        if (!ecs_is_alive(world, e) || ecs_has_id(world, e, EcsPrefab) ||
            ecs_has_id(world, e, EcsDisabled))
        {
            continue;
        }

        const Scatter *ptr = ecs_get(world, e, Scatter);
        ScatterState *state = ptr ? ecs_get_mut(world, e, ScatterState) : NULL;
        if (!state || state->pass == queue->pass) {
            continue;
        }

        state->pass = queue->pass;
        queue->visits ++;
        ecs_entity_t reads[BOX_SCATTER_READS];
        int32_t read_count = box_scatter_reads(world, e, ptr, reads);
        uint64_t deps = box_scatter_versions(queue, reads, read_count);
        bool refresh = state->done && !ecs_os_memcmp(&state->config, ptr, ECS_SIZEOF(Scatter));
        if (refresh) {
            const box_scatter_track_t *track = &state->track;
            uint64_t ground;
            bool stale = deps != state->deps ||
                box_scatter_placement(world, e, ptr) != track->placement;
            if (!stale && track->rect[2] > track->rect[0] && track->rect[3] > track->rect[1]) {
                stale = box_scatter_signature(world, e, ptr, track->rect, track->margin,
                    &ground) && ground != track->ground;
            }

            if (!stale) {
                continue;
            }
        }

        if (!ecs_has(world, e, Position)) {
            ecs_set(world, e, Position, {0, 0, 0});
            ptr = ecs_get(world, e, Scatter);
        }

        if (box_scatter_grid_owns(world, e)) {
            if (state->area) {
                box_scatter_lowered_clear(world, state);
            }

            box_pcg_roots_clear(world, &state->instances);
            state = ecs_ensure(world, e, ScatterState);
            ecs_os_memcpy_t(&state->config, ptr, Scatter);
            state->done = true;
            continue;
        }

        if (box_scatter_lowers(world, e, ptr)) {
            Scatter config;
            ScatterStatus status = {0};
            ecs_os_memcpy_t(&config, ptr, Scatter);
            box_pcg_roots_clear(world, &state->instances);
            state = ecs_ensure(world, e, ScatterState);
            box_scatter_lower(world, e, &config, state, &status);
            state = ecs_ensure(world, e, ScatterState);
            ecs_os_memcpy_t(&state->config, &config, Scatter);
            state->done = false;
            const ScatterStatus *last = ecs_get(world, e, ScatterStatus);
            if (!last || ecs_os_memcmp_t(last, &status, ScatterStatus)) {
                ecs_set_ptr(world, e, ScatterStatus, &status);
            }

            *ecs_vec_append_t(NULL, &queue->pending, ecs_entity_t) = e;
            continue;
        }

        if (state->area) {
            box_scatter_lowered_clear(world, state);
        }

        if (box_scatter_terrain(world, ptr) && !state->warned) {
            char *path = ecs_get_path(world, e);
            ecs_warn("scatter: %s: the GPU places a scatter on a Terrain only over an extent or "
                "a cell, and where it avoids scatters only in a ChunkGrid template, placing on "
                "the CPU", path);
            ecs_os_free(path);
            state->warned = true;
        }

        Scatter config;
        ScatterStatus status = {0};
        ecs_os_memcpy_t(&config, ptr, Scatter);
        state = ecs_ensure(world, e, ScatterState);
        box_pcg_roots_t owned = state->instances;
        box_pcg_roots_init(&state->instances);
        box_scatter_track_t track = state->track;
        box_scatter_watch(queue, e, reads, read_count);
        box_scatter_watch(queue, e, &e, 1);
        bool done = box_scatter_evaluate(world, e, &config, &owned, &track, &status);
        state = ecs_ensure(world, e, ScatterState);
        box_pcg_roots_fini(&state->instances);
        state->instances = owned;
        state->track = track;
        state->deps = deps;
        ecs_os_memcpy_t(&state->config, &config, Scatter);
        state->done = done;
        state->evaluations += done;
        status.evaluations = state->evaluations;
        ecs_set_ptr(world, e, ScatterStatus, &status);
        if (!done) {
            *ecs_vec_append_t(NULL, &queue->pending, ecs_entity_t) = e;
        }
    }

    ecs_vec_fini_t(NULL, &pending, ecs_entity_t);
done:
    return;
}

bool box_scatter_component(
    ecs_id_t id)
{
    return id == ecs_id(Scatter) || id == ecs_id(ScatterState) || id == ecs_id(ScatterStatus);
}

const ecs_entity_t* box_scatter_instances(
    const ecs_world_t *world,
    ecs_entity_t e,
    int32_t *count)
{
    const ScatterState *state = ecs_get(world, e, ScatterState);
    *count = state ? ecs_vec_count(&state->instances.entities) : 0;

    return state ? ecs_vec_first_t(&state->instances.entities, ecs_entity_t) : NULL;
}

int64_t box_scatter_visits(
    const ecs_world_t *world)
{
    const ecs_type_hooks_t *hooks = ecs_get_hooks(world, Scatter);
    const box_scatter_queue_t *queue = hooks ? hooks->ctx : NULL;

    return queue ? queue->visits : 0;
}

void box_world_scatter_import(
    ecs_world_t *world)
{
    box_scatter_queue_t *queue = ecs_os_calloc_t(box_scatter_queue_t);
    ecs_vec_init_t(NULL, &queue->pending, ecs_entity_t, 0);
    ecs_map_init(&queue->versions, NULL);
    ecs_map_init(&queue->watchers, NULL);
    ECS_COMPONENT_DEFINE(world, ScatterState);

    ecs_set_hooks(world, Scatter, {
        .ctor = box_scatter_ctor,
        .on_add = box_scatter_queue_add,
        .on_set = box_scatter_queue_add,
        .on_remove = box_scatter_on_remove,
        .ctx = queue,
        .ctx_free = box_scatter_queue_free
    });
    ecs_set_hooks(world, ScatterState, {
        .ctor = box_scatter_state_ctor,
        .dtor = box_scatter_state_dtor,
        .move = box_scatter_state_move,
        .copy = box_scatter_state_copy,
        .on_remove = box_scatter_state_on_remove
    });
    ecs_add_pair(world, ecs_id(Scatter), EcsWith, ecs_id(ScatterState));
    ecs_add_pair(world, ecs_id(Scatter), EcsWith, ecs_id(ScatterStatus));

    ecs_observer(world, {
        .query.terms = {{ .id = ecs_id(Scatter) }, { .id = EcsDisabled }},
        .events = { EcsOnRemove },
        .callback = box_scatter_queue_add,
        .ctx = queue
    });

    if (ecs_id(TileTerrain)) {
        ecs_observer(world, {
            .query.terms = {{ .id = ecs_id(TileTerrain) }},
            .events = { EcsOnAdd, EcsOnSet, EcsOnRemove },
            .callback = box_scatter_tiles_changed,
            .ctx = queue
        });
    }

    box_transform_on_moved(world, box_scatter_moved, queue, NULL);

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "ScatterPlace" }),
        .phase = EcsPostUpdate,
        .run = BoxWorldScatter,
        .ctx = queue,
        .immediate = true
    });
}
