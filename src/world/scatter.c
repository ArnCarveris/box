/**
 * @file world/scatter.c
 * @brief Scatter: deterministic placement of weighted prefab instances over a region or a
 * ChunkGrid cell, by density and spacing, filtered by the ground and created in bulk as root
 * entities that the scatter owns, so the instances of all scatters share tables.
 *
 * Candidates lie on a lattice in absolute world coordinates, each a function of its lattice
 * cell and the seed, so a region only picks the candidates within it and adjacent regions join.
 */

#include "world.h"
#include "../terrain/terrain.h"
#include <math.h>

/** Candidates an evaluation visits at most, beyond which a Scatter places nothing */
#define BOX_SCATTER_MAX_CANDIDATES (1 << 22)

/** Intensity of the Poisson disk process of a spacing d, times d squared: (1 - e^-2pi) / pi */
#define BOX_SCATTER_POISSON_RATE (0.31769)

/** Salts of the random values of a candidate */
#define BOX_SCATTER_SALT_X (1u)
#define BOX_SCATTER_SALT_Z (2u)
#define BOX_SCATTER_SALT_PRIORITY (3u)
#define BOX_SCATTER_SALT_KEEP (4u)
#define BOX_SCATTER_SALT_MASK (5u)
#define BOX_SCATTER_SALT_ITEM (6u)
#define BOX_SCATTER_SALT_YAW (7u)
#define BOX_SCATTER_SALT_SCALE (8u)
#define BOX_SCATTER_SALT_KIND (9u)

/** Tiles at most that the band of kind_edge reaches */
#define BOX_SCATTER_KIND_REACH (32)

/** Values of a tile of the kind filter */
#define BOX_SCATTER_TILE_NONE (0)
#define BOX_SCATTER_TILE_PASS (1)
#define BOX_SCATTER_TILE_EXCLUDED (2)

/** Outcomes of a candidate */
#define BOX_SCATTER_KEPT (0)
#define BOX_SCATTER_THINNED (1)
#define BOX_SCATTER_FILTERED (2)

/** What the last finished evaluation of a Scatter read, to tell whether it has to run again */
typedef struct box_scatter_track_t {
    uint64_t ground;           /**< Fingerprint of the heights and masks it read */
    uint64_t placement;        /**< Fingerprint of where it read them: its region, the plane it
                                *   placed on, the regions of the scatters it avoids and the
                                *   frames of the terrains */
    uint64_t placed;           /**< Hash of the instances it placed */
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
    ecs_vec_t instances;       /**< ecs_entity_t of the instances it placed */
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

/** A Scatter prepared for sampling */
typedef struct box_scatter_ctx_t {
    ecs_world_t *world;        /**< The world */
    const Scatter *config;     /**< The scatter */
    ecs_entity_t terrain;      /**< Ground Terrain, 0 for the plane */
    bool masks;                /**< Filters by a mask channel of the terrain */
    bool normals;              /**< Needs the normal of the ground */
    bool kinds;                /**< Filters by the kind of the tile of the ground */
    bool materials;            /**< Filters by the materials of the ground */
    uint8_t *tiles;            /**< Per tile of its grid, rows from -z, 1 where the kind passes,
                                *   2 where it is excluded */
    int32_t columns;           /**< Tiles along x of the grid */
    int32_t rows;              /**< Tiles along z of the grid */
    double tile;               /**< Edge of a tile */
    bool outside;              /**< Whether a point outside the grid passes the kind filter */
    int32_t reach;             /**< Tiles that the band of kind_edge reaches */
    double edge;               /**< Width of the band, at most reach tiles */
    double frame[3];           /**< World position of the origin of the frame of the terrain */
    double plane;              /**< Absolute Y of the plane without a terrain */
    double lattice;            /**< Edge of a cell of the lattice of candidates */
    double spacing;            /**< Least distance between instances */
    double jitter;             /**< Range of a candidate within its lattice cell */
    double keep;               /**< Chance that a spaced candidate stays */
    bool clip;                 /**< Candidates must be within rect */
    double rect[4];            /**< Absolute region: x0, z0, x1, z1, x1 and z1 excluded */
    float weight;              /**< Sum of the weights of the items */
} box_scatter_ctx_t;

/** The ground under a candidate */
typedef struct box_scatter_ground_t {
    double y;                  /**< Absolute Y of the ground */
    float height;              /**< Height that the filter reads: of the terrain, 0 on a plane */
    vec3 normal;               /**< Unit normal */
    float slope;               /**< Slope in degrees */
    float mask;                /**< Value of the filtering mask channel, 1 without */
    float kind;                /**< Weight of the kind filter, 1 without */
    float material;            /**< Summed weight of the listed materials, 1 without */
} box_scatter_ground_t;

/** An instance waiting for creation */
typedef struct box_scatter_instance_t {
    int32_t item;              /**< Index of the item */
    Position p;                /**< Absolute position */
    Rotation r;                /**< Rotation */
    Scale s;                   /**< Scale */
} box_scatter_instance_t;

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
        ecs_vec_init_t(NULL, &values[i].instances, ecs_entity_t, 0);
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
        ecs_vec_fini_t(NULL, &values[i].instances, ecs_entity_t);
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
        ecs_vec_fini_t(NULL, &dst[i].instances, ecs_entity_t);
        dst[i] = src[i];
        ecs_vec_init_t(NULL, &src[i].instances, ecs_entity_t, 0);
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

/** Delete instances that are still alive.
 *
 * @param world The world
 * @param instances The ecs_entity_t
 */
static void box_scatter_delete(
    ecs_world_t *world,
    const ecs_vec_t *instances)
{
    const ecs_entity_t *entities = ecs_vec_first_t(instances, ecs_entity_t);
    int32_t i, count = ecs_vec_count(instances);
    for (i = 0; i < count; i ++) {
        if (ecs_is_alive(world, entities[i])) {
            ecs_delete(world, entities[i]);
        }
    }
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
        box_scatter_delete(it->world, &states[i].instances);
        ecs_vec_clear(&states[i].instances);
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
            box_scatter_delete(it->world, &state->instances);
            ecs_vec_clear(&state->instances);
            state->done = false;
        }
    }

done:
    return;
}

/** Hash a lattice cell of a seed for a salt.
 *
 * @param seed The seed
 * @param ix Column of the lattice cell
 * @param iz Row of the lattice cell
 * @param salt What the value is for
 * @return The hash
 */
static uint64_t box_scatter_hash(
    int32_t seed,
    int64_t ix,
    int64_t iz,
    uint32_t salt)
{
    uint64_t h = box_random_mix((uint64_t)(uint32_t)seed ^ ((uint64_t)salt << 32));
    h = box_random_mix(h ^ ((uint64_t)ix * BOX_RANDOM_GOLDEN));
    h = box_random_mix(h ^ ((uint64_t)iz * 0xC2B2AE3D27D4EB4Full));

    return h;
}

/** Get a random value of a lattice cell in [0, 1).
 *
 * @param ctx The scatter
 * @param ix Column of the lattice cell
 * @param iz Row of the lattice cell
 * @param salt What the value is for
 * @return The value
 */
static double box_scatter_random(
    const box_scatter_ctx_t *ctx,
    int64_t ix,
    int64_t iz,
    uint32_t salt)
{
    uint64_t h = box_scatter_hash(ctx->config->seed, ix, iz, salt);

    return box_random_double(h);
}

/** Get the position of the candidate of a lattice cell in absolute X and Z.
 *
 * @param ctx The scatter
 * @param ix Column of the lattice cell
 * @param iz Row of the lattice cell
 * @param out Receives X and Z
 */
static void box_scatter_candidate(
    const box_scatter_ctx_t *ctx,
    int64_t ix,
    int64_t iz,
    double out[2])
{
    double margin = (ctx->lattice - ctx->jitter) * 0.5;
    out[0] = (double)ix * ctx->lattice + margin +
        box_scatter_random(ctx, ix, iz, BOX_SCATTER_SALT_X) * ctx->jitter;
    out[1] = (double)iz * ctx->lattice + margin +
        box_scatter_random(ctx, ix, iz, BOX_SCATTER_SALT_Z) * ctx->jitter;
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
    ecs_entity_t result = 0;
    if (config->ground && ecs_id(Terrain) && ecs_is_alive(world, config->ground) &&
        ecs_has(world, config->ground, Terrain))
    {
        result = config->ground;
    }

    return result;
}

/** Get the entities a scatter reads: its ground, the scatters it avoids and their grounds.
 *
 * @param world The world
 * @param e The scatter entity
 * @param config The scatter
 * @param out Receives the entities, 1 + 2 * BOX_WORLD_SCATTER_AVOID at most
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
    if (terrain) {
        out[result ++] = terrain;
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
}

/** Prepare the kind filter of a scatter: the tiles of the TileTerrain of its ground that pass.
 *
 * A tile passes when its kind is one of kinds, or kinds is empty, and none of exclude_kinds. A
 * tile of an excluded kind is marked as such, which the band of kind_edge never reaches.
 *
 * @param ctx The scatter, with its terrain
 */
static void box_scatter_prepare_kinds(
    box_scatter_ctx_t *ctx)
{
    const Scatter *c = ctx->config;
    const TileTerrain *t = ecs_get(ctx->world, ctx->terrain, TileTerrain);
    bool include = false, exclude = false;
    int32_t i, k;
    for (i = 0; i < BOX_WORLD_SCATTER_KINDS; i ++) {
        include |= c->kinds[i] != 0;
        exclude |= c->exclude_kinds[i] != 0;
    }

    if (t && (include || exclude)) {
        const TileKind *kinds = ecs_vec_first_t(&t->kinds, TileKind);
        int32_t count = ecs_vec_count(&t->kinds);
        uint8_t pass[BOX_TERRAIN_KINDS];
        char unknown;
        double size = (double)box_tile_terrain_size(t);
        int32_t n = count < BOX_TERRAIN_KINDS ? count : BOX_TERRAIN_KINDS;
        for (k = 0; k < BOX_TERRAIN_KINDS; k ++) {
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

        box_terrain_dims(t->tiles, &ctx->columns, &ctx->rows);
        ctx->tiles = box_tile_terrain_indices(t, ctx->columns, ctx->rows, &unknown);
        for (i = 0; i < ctx->columns * ctx->rows; i ++) {
            ctx->tiles[i] = pass[ctx->tiles[i]];
        }

        ctx->kinds = true;
        ctx->tile = size;
        ctx->outside = !include;
        ctx->reach = c->kind_edge > 0 && isfinite(c->kind_edge) ?
            (int32_t)fmin(ceil((double)c->kind_edge / size), BOX_SCATTER_KIND_REACH) : 0;
        ctx->edge = fmin((double)c->kind_edge, (double)ctx->reach * size);
    }
}

/** Prepare a scatter for sampling: its lattice, spacing, chance to keep and ground.
 *
 * @param world The world
 * @param config The scatter
 * @param ctx Receives the prepared scatter
 * @return Whether the scatter places anything
 */
static bool box_scatter_prepare(
    ecs_world_t *world,
    const Scatter *config,
    box_scatter_ctx_t *ctx)
{
    double density = (double)config->density / 100.0;
    double spacing = config->spacing > 0 ? (double)config->spacing : 0.0;
    int32_t i;
    *ctx = (box_scatter_ctx_t){ .world = world, .config = config };
    for (i = 0; i < BOX_WORLD_SCATTER_ITEMS; i ++) {
        if (config->items[i].prefab && config->items[i].weight > 0) {
            ctx->weight += config->items[i].weight;
        }
    }

    bool result = density > 0 && isfinite(density) && ctx->weight > 0 && isfinite(spacing);
    if (result && config->mode == ScatterPoisson) {
        double d = spacing > 0 ? spacing : sqrt(BOX_SCATTER_POISSON_RATE / density);
        double rate = BOX_SCATTER_POISSON_RATE / (d * d);
        ctx->spacing = d;
        ctx->lattice = d / sqrt(2.0);
        ctx->jitter = ctx->lattice;
        ctx->keep = density < rate ? density / rate : 1.0;
    } else if (result) {
        double lattice = sqrt(1.0 / density);
        ctx->lattice = lattice > spacing ? lattice : spacing;
        ctx->spacing = spacing;
        ctx->jitter = ctx->lattice - spacing;
        ctx->keep = density * ctx->lattice * ctx->lattice;
        ctx->keep = ctx->keep < 1.0 ? ctx->keep : 1.0;
    }

    ctx->terrain = box_scatter_terrain(world, config);
    if (ctx->terrain) {
        const Terrain *t = ecs_get(world, ctx->terrain, Terrain);
        box_terrain_origin(world, ctx->terrain, ctx->frame);

        ctx->masks = t->masks && config->mask_channel >= 0 && config->mask_channel < 4;
        box_scatter_prepare_kinds(ctx);
        for (i = 0; i < 8; i ++) {
            ctx->materials |= config->materials[i] != 0;
        }

        if (ctx->materials) {
            box_terrain_material_weight(world, ctx->terrain, 0, 0, 0, NULL);
        }
    }

    ctx->normals = config->align > 0 || config->slope_min > 0 || config->slope_max < 90;
    result = result && ctx->lattice > 0;
    if (!result) {
        box_scatter_release(ctx);
    }

    return result;
}

/** Check that the candidate of a lattice cell is spaced from its neighbors and survives the
 * thinning of the density.
 *
 * In Poisson mode a candidate stays when no candidate within the spacing has a higher
 * priority, which only the candidates of the two lattice cells around can be.
 *
 * @param ctx The scatter
 * @param ix Column of the lattice cell
 * @param iz Row of the lattice cell
 * @param p The candidate
 * @return Whether it stays
 */
static bool box_scatter_spaced(
    const box_scatter_ctx_t *ctx,
    int64_t ix,
    int64_t iz,
    const double p[2])
{
    bool result = true;
    int32_t dx, dz;
    if (ctx->config->mode == ScatterPoisson) {
        uint64_t own = box_scatter_hash(ctx->config->seed, ix, iz, BOX_SCATTER_SALT_PRIORITY);
        double d2 = ctx->spacing * ctx->spacing;
        for (dz = -2; dz <= 2 && result; dz ++) {
            for (dx = -2; dx <= 2 && result; dx ++) {
                uint64_t other = box_scatter_hash(ctx->config->seed, ix + dx, iz + dz,
                    BOX_SCATTER_SALT_PRIORITY);
                bool higher = other > own || (other == own && (dz > 0 || (!dz && dx > 0)));
                double q[2];
                if ((!dx && !dz) || !higher) {
                    continue;
                }

                box_scatter_candidate(ctx, ix + dx, iz + dz, q);
                result = (q[0] - p[0]) * (q[0] - p[0]) + (q[1] - p[1]) * (q[1] - p[1]) >= d2;
            }
        }
    }

    if (result && ctx->keep < 1.0) {
        result = box_scatter_random(ctx, ix, iz, BOX_SCATTER_SALT_KEEP) < ctx->keep;
    }

    return result;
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
 * @param x X in the frame of the terrain
 * @param z Z in the frame of the terrain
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

/** Sample the ground of a scatter under a point.
 *
 * @param ctx The scatter
 * @param p Absolute X and Z
 * @param out Receives the ground
 * @return Whether the ground there is known
 */
static bool box_scatter_ground(
    const box_scatter_ctx_t *ctx,
    const double p[2],
    box_scatter_ground_t *out)
{
    bool result = true;
    *out = (box_scatter_ground_t){ .y = ctx->plane, .normal = {0, 1, 0}, .mask = 1, .kind = 1,
        .material = 1 };
    if (ctx->terrain) {
        double x = p[0] - ctx->frame[0], z = p[1] - ctx->frame[2];
        float h = 0;
        result = box_terrain_height(ctx->world, ctx->terrain, x, z, &h);
        out->y = ctx->frame[1] + (double)h;
        out->height = h;
        if (result && ctx->normals) {
            result = box_terrain_normal(ctx->world, ctx->terrain, x, z, out->normal);
            float ny = out->normal[1] < -1 ? -1 : out->normal[1] > 1 ? 1 : out->normal[1];
            out->slope = acosf(ny) * (float)(180.0 / GLM_PI);
        }

        if (result && ctx->masks) {
            vec4 m = {0, 0, 0, 0};
            result = box_terrain_mask(ctx->world, ctx->terrain, x, z, m);
            out->mask = m[ctx->config->mask_channel];
        }

        if (result && ctx->kinds) {
            out->kind = box_scatter_kind_weight(ctx, x, z);
        }

        if (result && ctx->materials) {
            ecs_entity_t m[4];
            float w[4];
            int32_t i, k;
            result = box_terrain_material(ctx->world, ctx->terrain, x, z, m, w);
            out->material = 0;
            for (i = 0; i < 4; i ++) {
                for (k = 0; m[i] && k < 8; k ++) {
                    out->material += ctx->config->materials[k] == m[i] ? w[i] : 0.0f;
                }
            }
        }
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

/** Check the filters of a scatter on the ground of a candidate.
 *
 * @param ctx The scatter
 * @param ix Column of the lattice cell
 * @param iz Row of the lattice cell
 * @param g The ground
 * @return Whether the candidate passes
 */
static bool box_scatter_filter(
    const box_scatter_ctx_t *ctx,
    int64_t ix,
    int64_t iz,
    const box_scatter_ground_t *g)
{
    const Scatter *c = ctx->config;
    bool result = true;
    if (c->height_min < c->height_max) {
        result = g->height >= c->height_min && g->height <= c->height_max;
    }

    if (result && ctx->normals) {
        result = g->slope >= c->slope_min && g->slope <= c->slope_max;
    }

    if (result && ctx->masks) {
        float w = box_scatter_mask_weight(c, g->mask);
        result = w >= 1.0f ||
            (w > 0 && box_scatter_random(ctx, ix, iz, BOX_SCATTER_SALT_MASK) < (double)w);
    }

    if (result && ctx->kinds) {
        float w = g->kind;
        result = w >= 1.0f ||
            (w > 0 && box_scatter_random(ctx, ix, iz, BOX_SCATTER_SALT_KIND) < (double)w);
    }

    if (result && ctx->materials) {
        result = g->material >= c->material_min;
    }

    return result;
}

/** Decide on the candidate of a lattice cell, without avoid.
 *
 * @param ctx The scatter
 * @param ix Column of the lattice cell
 * @param iz Row of the lattice cell
 * @param p The candidate
 * @param g Receives the ground of a kept candidate
 * @return BOX_SCATTER_KEPT, BOX_SCATTER_THINNED or BOX_SCATTER_FILTERED
 */
static int32_t box_scatter_accept(
    const box_scatter_ctx_t *ctx,
    int64_t ix,
    int64_t iz,
    const double p[2],
    box_scatter_ground_t *g)
{
    int32_t result = BOX_SCATTER_KEPT;
    if (!box_scatter_spaced(ctx, ix, iz, p)) {
        result = BOX_SCATTER_THINNED;
    } else if (!box_scatter_ground(ctx, p, g) || !box_scatter_filter(ctx, ix, iz, g)) {
        result = BOX_SCATTER_FILTERED;
    }

    return result;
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
    const box_scatter_ctx_t *ctx,
    const double p[2],
    double radius)
{
    int64_t x0 = (int64_t)floor((p[0] - radius) / ctx->lattice);
    int64_t x1 = (int64_t)floor((p[0] + radius) / ctx->lattice);
    int64_t z0 = (int64_t)floor((p[1] - radius) / ctx->lattice);
    int64_t z1 = (int64_t)floor((p[1] + radius) / ctx->lattice);
    int64_t ix, iz;
    bool result = false;
    for (iz = z0; iz <= z1 && !result; iz ++) {
        for (ix = x0; ix <= x1 && !result; ix ++) {
            box_scatter_ground_t g;
            double q[2];
            box_scatter_candidate(ctx, ix, iz, q);
            double dx = q[0] - p[0], dz = q[1] - p[1];
            if (dx * dx + dz * dz >= radius * radius) {
                continue;
            }

            if (ctx->clip && (q[0] < ctx->rect[0] || q[1] < ctx->rect[1] ||
                q[0] >= ctx->rect[2] || q[1] >= ctx->rect[3]))
            {
                continue;
            }

            result = box_scatter_accept(ctx, ix, iz, q, &g) == BOX_SCATTER_KEPT;
        }
    }

    return result;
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

/** Prepare the scatters a scatter avoids.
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
    double anchor[3];
    for (i = 0; i < BOX_WORLD_SCATTER_AVOID && config->avoid_radius > 0; i ++) {
        ecs_entity_t a = config->avoid[i];
        const Scatter *other = a && a != e && ecs_is_alive(world, a) ?
            ecs_get(world, a, Scatter) : NULL;
        if (!other || !box_scatter_prepare(world, other, &out[result])) {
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
    ecs_entity_t reads[1 + 2 * BOX_WORLD_SCATTER_AVOID];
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
    }

    return hash;
}

/** Check whether the heights of a terrain are resident over a region with a margin, asking the
 * terrain for them when not.
 *
 * @param ctx The scatter whose terrain to check
 * @param rect The absolute region
 * @param margin Meters around the region that must be resident too
 * @return Whether they are, always without a terrain
 */
static bool box_scatter_ground_ready(
    const box_scatter_ctx_t *ctx,
    const double rect[4],
    double margin)
{
    bool result = true;
    if (ctx->terrain) {
        double x0 = rect[0] - margin - ctx->frame[0], z0 = rect[1] - margin - ctx->frame[2];
        double x1 = rect[2] + margin - ctx->frame[0], z1 = rect[3] + margin - ctx->frame[2];
        result = box_terrain_resident(ctx->world, ctx->terrain, x0, z0, x1, z1);
        if (!result) {
            box_terrain_request(ctx->world, ctx->terrain, x0, z0, x1, z1);
        }
    }

    return result;
}

/** Pick the item of a candidate by the weights of the items.
 *
 * @param ctx The scatter
 * @param ix Column of the lattice cell
 * @param iz Row of the lattice cell
 * @return Index of the item
 */
static int32_t box_scatter_item(
    const box_scatter_ctx_t *ctx,
    int64_t ix,
    int64_t iz)
{
    const Scatter *c = ctx->config;
    float r = (float)box_scatter_random(ctx, ix, iz, BOX_SCATTER_SALT_ITEM) * ctx->weight;
    int32_t result = -1, i;
    for (i = 0; i < BOX_WORLD_SCATTER_ITEMS; i ++) {
        if (!c->items[i].prefab || c->items[i].weight <= 0) {
            continue;
        }

        result = i;
        r -= c->items[i].weight;
        if (r < 0) {
            break;
        }
    }

    return result;
}

/** Fill the pose of an instance: its absolute position on the ground, a random yaw, the tilt
 * toward the normal of the ground by align and a random scale.
 *
 * The rotation is yaw, then pitch, then roll (Ry * Rx * Rz), so its up (-sin roll,
 * cos roll cos pitch, cos roll sin pitch) before the yaw is the tilted up turned back by it.
 *
 * @param ctx The scatter
 * @param ix Column of the lattice cell
 * @param iz Row of the lattice cell
 * @param p The candidate
 * @param g Its ground
 * @param out Receives the pose
 */
static void box_scatter_pose(
    const box_scatter_ctx_t *ctx,
    int64_t ix,
    int64_t iz,
    const double p[2],
    const box_scatter_ground_t *g,
    box_scatter_instance_t *out)
{
    const Scatter *c = ctx->config;
    float align = c->align < 0 ? 0 : c->align > 1 ? 1 : c->align;
    float yaw = (float)(box_scatter_random(ctx, ix, iz, BOX_SCATTER_SALT_YAW) *
        (double)c->yaw * GLM_PI / 180.0);
    float t = (float)box_scatter_random(ctx, ix, iz, BOX_SCATTER_SALT_SCALE);
    float scale = c->scale_min + (c->scale_max - c->scale_min) * t;
    vec3 up = {0, 1, 0}, n;
    glm_vec3_lerp(up, ECS_CONST_CAST(float*, g->normal), align, n);
    if (glm_vec3_norm(n) > 1e-6f) {
        glm_vec3_normalize(n);
    } else {
        glm_vec3_copy(up, n);
    }

    float cy = cosf(yaw), sy = sinf(yaw);
    float nx = n[0] * cy - n[2] * sy, nz = n[0] * sy + n[2] * cy;
    nx = nx < -1 ? -1 : nx > 1 ? 1 : nx;
    out->p = (Position){ p[0], g->y - (double)c->sink, p[1] };
    out->r = (Rotation){ atan2f(nz, n[1]), yaw, asinf(-nx) };
    out->s = (Scale){ scale, scale, scale };
}

/** Find the instances of a scatter over its region.
 *
 * @param ctx The scatter
 * @param avoid The scatters it avoids
 * @param avoid_count Number of them
 * @param rect The absolute region
 * @param out Receives box_scatter_instance_t
 * @param status Counts the candidates
 */
static void box_scatter_place(
    const box_scatter_ctx_t *ctx,
    const box_scatter_ctx_t *avoid,
    int32_t avoid_count,
    const double rect[4],
    ecs_vec_t *out,
    ScatterStatus *status)
{
    int64_t x0 = (int64_t)floor(rect[0] / ctx->lattice);
    int64_t x1 = (int64_t)floor(rect[2] / ctx->lattice);
    int64_t z0 = (int64_t)floor(rect[1] / ctx->lattice);
    int64_t z1 = (int64_t)floor(rect[3] / ctx->lattice);
    double radius = (double)ctx->config->avoid_radius;
    int64_t ix, iz;
    int32_t a;
    if ((double)(x1 - x0 + 1) * (double)(z1 - z0 + 1) > BOX_SCATTER_MAX_CANDIDATES) {
        ecs_warn("Scatter: more than %d candidates, density too high for the region",
            BOX_SCATTER_MAX_CANDIDATES);
        goto done;
    }

    for (iz = z0; iz <= z1; iz ++) {
        for (ix = x0; ix <= x1; ix ++) {
            box_scatter_ground_t g;
            double p[2];
            box_scatter_candidate(ctx, ix, iz, p);
            if (p[0] < rect[0] || p[1] < rect[1] || p[0] >= rect[2] || p[1] >= rect[3]) {
                continue;
            }

            status->candidates ++;
            int32_t outcome = box_scatter_accept(ctx, ix, iz, p, &g);
            if (outcome == BOX_SCATTER_THINNED) {
                status->thinned ++;
                continue;
            } else if (outcome == BOX_SCATTER_FILTERED) {
                status->filtered ++;
                continue;
            }

            bool avoided = false;
            for (a = 0; a < avoid_count && !avoided; a ++) {
                avoided = box_scatter_near(&avoid[a], p, radius);
            }

            if (avoided) {
                status->avoided ++;
                continue;
            }

            box_scatter_instance_t *inst = ecs_vec_append_t(NULL, out, box_scatter_instance_t);
            inst->item = box_scatter_item(ctx, ix, iz);
            box_scatter_pose(ctx, ix, iz, p, &g, inst);
        }
    }

done:
    return;
}

/** Create the instances of a scatter in bulk, a batch per item: root entities, IsA its prefab,
 * with Position, Rotation, Scale and optionally SpatialIgnore.
 *
 * @param world The world
 * @param config The scatter
 * @param instances The box_scatter_instance_t
 * @param out Receives the ecs_entity_t of the instances
 */
static void box_scatter_create(
    ecs_world_t *world,
    const Scatter *config,
    const ecs_vec_t *instances,
    ecs_vec_t *out)
{
    int32_t count = ecs_vec_count(instances), i, item;
    const box_scatter_instance_t *src = ecs_vec_first_t(instances, box_scatter_instance_t);
    int32_t offset[BOX_WORLD_SCATTER_ITEMS + 1] = {0};
    int32_t fill[BOX_WORLD_SCATTER_ITEMS];
    Position *p = ecs_os_malloc_n(Position, count ? count : 1);
    Rotation *r = ecs_os_malloc_n(Rotation, count ? count : 1);
    Scale *s = ecs_os_malloc_n(Scale, count ? count : 1);
    for (i = 0; i < count; i ++) {
        offset[src[i].item + 1] ++;
    }

    for (item = 0; item < BOX_WORLD_SCATTER_ITEMS; item ++) {
        offset[item + 1] += offset[item];
        fill[item] = offset[item];
    }

    for (i = 0; i < count; i ++) {
        int32_t at = fill[src[i].item] ++;
        p[at] = src[i].p;
        r[at] = src[i].r;
        s[at] = src[i].s;
    }

    for (item = 0; item < BOX_WORLD_SCATTER_ITEMS; item ++) {
        int32_t n = offset[item + 1] - offset[item];
        ecs_entity_t prefab = config->items[item].prefab;
        if (!n || !ecs_is_alive(world, prefab)) {
            continue;
        }

        ecs_bulk_desc_t desc = {
            .count = n,
            .ids = {
                ecs_pair(EcsIsA, prefab),
                ecs_id(Position),
                ecs_id(Rotation),
                ecs_id(Scale),
                config->spatial_ignore && SpatialIgnore ? SpatialIgnore : 0
            },
            .data = (void*[]){ NULL, &p[offset[item]], &r[offset[item]], &s[offset[item]],
                NULL }
        };
        const ecs_entity_t *created = ecs_bulk_init(world, &desc);
        ecs_os_memcpy_n(ecs_vec_grow_t(NULL, out, ecs_entity_t, n), created, ecs_entity_t, n);
    }

    ecs_os_free(p);
    ecs_os_free(r);
    ecs_os_free(s);
}

/** Hash the instances a scatter is about to create.
 *
 * @param instances The box_scatter_instance_t
 * @return The hash
 */
static uint64_t box_scatter_hash_instances(
    const ecs_vec_t *instances)
{
    const box_scatter_instance_t *src = ecs_vec_first_t(instances, box_scatter_instance_t);
    int32_t i, count = ecs_vec_count(instances);
    uint64_t result = box_random_mix((uint64_t)count);
    for (i = 0; i < count; i ++) {
        const double v[10] = { (double)src[i].item, src[i].p.x, src[i].p.y, src[i].p.z,
            (double)src[i].r.x, (double)src[i].r.y, (double)src[i].r.z,
            (double)src[i].s.x, (double)src[i].s.y, (double)src[i].s.z };
        uint64_t bits[10];
        int32_t j;
        ecs_os_memcpy(bits, v, ECS_SIZEOF(bits));
        for (j = 0; j < 10; j ++) {
            result = box_random_mix(result ^ bits[j]);
        }
    }

    return result;
}

/** Check that the instances of a scatter are all alive.
 *
 * @param world The world
 * @param owned The ecs_entity_t of the instances
 * @param count Number of instances it has to be
 * @return Whether they are
 */
static bool box_scatter_intact(
    const ecs_world_t *world,
    const ecs_vec_t *owned,
    int32_t count)
{
    const ecs_entity_t *entities = ecs_vec_first_t(owned, ecs_entity_t);
    bool result = ecs_vec_count(owned) == count;
    int32_t i;
    for (i = 0; result && i < count; i ++) {
        result = ecs_is_alive(world, entities[i]);
    }

    return result;
}

/** Evaluate a scatter: wait for its ground, then replace its instances.
 *
 * @param world The world
 * @param e The scatter entity
 * @param config The scatter
 * @param refresh Whether the config is the one of the last evaluation, so that the instances
 * stay when the evaluation places the same
 * @param owned The ecs_entity_t of its instances, replaced when it finishes
 * @param track What the last evaluation read, replaced when it finishes
 * @param status Receives the counts and times
 * @return Whether it finished, false while it waits for the ground
 */
static bool box_scatter_evaluate(
    ecs_world_t *world,
    ecs_entity_t e,
    const Scatter *config,
    bool refresh,
    ecs_vec_t *owned,
    box_scatter_track_t *track,
    ScatterStatus *status)
{
    box_scatter_ctx_t ctx, avoid[BOX_WORLD_SCATTER_AVOID];
    uint64_t placed = track->placed;
    double rect[4] = {0, 0, 0, 0}, anchor[3] = {0, 0, 0}, margin = 1.0;
    int32_t avoid_count = 0, a;
    bool result = true, valid;
    ecs_vec_t instances;
    ecs_time_t start, t;
    ecs_os_get_time(&start);
    ecs_vec_init_t(NULL, &instances, box_scatter_instance_t, 0);
    valid = box_scatter_prepare(world, config, &ctx);
    valid = box_scatter_region(world, e, config, rect, anchor, &ctx.plane) && valid;
    if (valid) {
        avoid_count = box_scatter_avoid_prepare(world, e, config, avoid);
    }

    for (a = 0; a < avoid_count; a ++) {
        double m = (double)config->avoid_radius + 3.0 * avoid[a].lattice + 1.0;
        margin = m > margin ? m : margin;
    }

    result = !valid || box_scatter_ground_ready(&ctx, rect, margin);
    for (a = 0; a < avoid_count && result; a ++) {
        result = box_scatter_ground_ready(&avoid[a], rect, margin);
    }

    if (!result) {
        status->waiting = true;
        goto done;
    }

    *track = (box_scatter_track_t){0};
    if (valid) {
        box_scatter_place(&ctx, avoid, avoid_count, rect, &instances, status);
        ecs_os_memcpy_n(track->rect, rect, double, 4);
        track->margin = margin;
        box_scatter_signature(world, e, config, rect, margin, &track->ground);
    }

    track->placement = box_scatter_placement(world, e, config);
    track->placed = box_scatter_hash_instances(&instances);
    if (refresh && track->placed == placed && box_scatter_intact(world, owned,
        ecs_vec_count(&instances)))
    {
        status->instances = ecs_vec_count(&instances);
        goto done;
    }

    ecs_os_get_time(&t);
    box_scatter_delete(world, owned);
    ecs_vec_clear(owned);
    status->delete_ms = (float)(ecs_time_measure(&t) * 1000.0);
    ecs_os_get_time(&t);
    box_scatter_create(world, config, &instances, owned);
    status->create_ms = (float)(ecs_time_measure(&t) * 1000.0);
    status->instances = ecs_vec_count(&instances);

done:
    box_scatter_release(&ctx);
    for (a = 0; a < avoid_count; a ++) {
        box_scatter_release(&avoid[a]);
    }

    status->time_ms = (float)(ecs_time_measure(&start) * 1000.0);
    status->per_ms = status->time_ms > 0 ? (float)status->instances / status->time_ms : 0;
    ecs_vec_fini_t(NULL, &instances, box_scatter_instance_t);

    return result;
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
 * A scatter also evaluates again when what it read changed: an avoided scatter, a TileTerrain,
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
        ecs_entity_t reads[1 + 2 * BOX_WORLD_SCATTER_AVOID];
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

        Scatter config;
        ScatterStatus status = {0};
        ecs_os_memcpy_t(&config, ptr, Scatter);
        state = ecs_ensure(world, e, ScatterState);
        ecs_vec_t owned = state->instances;
        ecs_vec_init_t(NULL, &state->instances, ecs_entity_t, 0);
        box_scatter_track_t track = state->track;
        box_scatter_watch(queue, e, reads, read_count);
        box_scatter_watch(queue, e, &e, 1);
        bool done = box_scatter_evaluate(world, e, &config, refresh, &owned, &track, &status);
        state = ecs_ensure(world, e, ScatterState);
        ecs_vec_fini_t(NULL, &state->instances, ecs_entity_t);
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

const ecs_entity_t* box_scatter_instances(
    const ecs_world_t *world,
    ecs_entity_t e,
    int32_t *count)
{
    const ScatterState *state = ecs_get(world, e, ScatterState);
    *count = state ? ecs_vec_count(&state->instances) : 0;

    return state ? ecs_vec_first_t(&state->instances, ecs_entity_t) : NULL;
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
