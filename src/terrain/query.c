/**
 * @file terrain/query.c
 * @brief The query tiles of a Terrain: CPU copies of its heights and masks around the foci and
 * where box_terrain_request asks for them, independent of the tiles it draws, and the height,
 * normal, mask and ray queries and script functions that read them.
 *
 * A query tile of level L is a TextureGraph of BOX_TERRAIN_QUERY_CELLS cells of query_spacing *
 * 8^L meters with a TextureReadback, made within query_radius * 8^L of a focus nearest first.
 * It is dropped once every focus is a tile further away and no request holds it.
 */

#include "modifier.h"
#include "../texture/texture.h"
#include "../world/world.h"
#include "../app/clock.h"
#include <math.h>
#include <float.h>

/** Seconds a request holds the tiles it asked for by default (Terrain.query_hold) */
#define BOX_TERRAIN_QUERY_HOLD (0.25)

/** Query tiles a terrain wants per frame at most */
#define BOX_TERRAIN_QUERY_MAX (4096)

/** Tiles dropped per frame, per tile of the budget */
#define BOX_TERRAIN_QUERY_DROPS (4)

/** Steps a ray marches through a terrain at most */
#define BOX_TERRAIN_RAY_STEPS (8192)

/** Bisections that refine where a ray crosses the surface */
#define BOX_TERRAIN_RAY_REFINE (32)

/** Share of the spacing of the heights a ray marches per step along the ground */
#define BOX_TERRAIN_RAY_STEP (0.5)

/** The values of a Terrain the query tiles follow, with its defaults and limits applied */
typedef struct box_terrain_query_settings_t {
    ecs_entity_t height;    /**< Height node */
    ecs_entity_t masks;     /**< Masks node, 0 for none */
    double spacing;         /**< Meters between the texels of level 0 */
    double radius;          /**< Reach of level 0 around a focus */
    double extent;          /**< Half size, 0 unbounded */
    float min_height;       /**< Bottom of the heights */
    float max_height;       /**< Top of the heights */
    int32_t budget;         /**< Tiles made per frame */
    uint64_t hold;          /**< Microseconds a request holds the tiles it asked for */
    double spacings[BOX_TERRAIN_QUERY_LEVELS]; /**< Meters between the texels of each level */
    double edges[BOX_TERRAIN_QUERY_LEVELS]; /**< Edge of a tile of each level */
    double reaches[BOX_TERRAIN_QUERY_LEVELS]; /**< Reach of each level around a focus */
} box_terrain_query_settings_t;

struct box_terrain_query_ctx_t;

/** A wait of box_terrain_await */
typedef struct box_terrain_wait_t {
    double rect[4];                 /**< Min x, min z, max x, max z in the frame of the terrain */
    box_terrain_ready_t callback;   /**< Function to call once the rectangle is resident */
    void *ctx;                      /**< Context of callback */
} box_terrain_wait_t;

/** The query tiles of a terrain */
typedef struct box_terrain_query_t {
    box_terrain_tileset_t set; /**< The tiles, box_terrain_query_tile_t */
    struct box_terrain_query_ctx_t *ctx; /**< The state of the queries */
    ecs_entity_t entity;    /**< The terrain entity */
    ecs_entity_t scene;     /**< Scene of the terrain when it was last updated */
    ecs_map_t requests;     /**< Key of a requested tile of level 0 to the time of the request
                             *   (box_terrain_query_now) */
    box_terrain_query_settings_t settings; /**< Settings the tiles were made with */
    bool made;              /**< settings holds the settings of the tiles */
    double local[3];        /**< Position of the terrain of the last frame */
    bool placed;            /**< local holds a position */
    double foci[BOX_TERRAIN_FOCI][2]; /**< Foci the tiles were last selected for */
    int32_t focus_count;    /**< Foci in foci, -1 before the first selection */
    uint64_t expiry;        /**< Time from which a request no longer holds */
    uint32_t readbacks;     /**< Serial of the CPU copies the status was computed with */
    int32_t missing;        /**< Tiles wanted that the budget did not make, as of the status */
    int32_t requested;      /**< Requests as of the status */
    bool dirty;             /**< A request asked for a tile no request held */
    bool active;            /**< The last update made or dropped a tile, so the next may too */
    int32_t updates;        /**< Updates that selected the tiles */
    int32_t statuses;       /**< Computations of the status */
    ecs_world_t *world;     /**< The world, for the waits that end when the tiles are freed */
    ecs_vec_t waits;        /**< box_terrain_wait_t, asked for every frame until resident */
    ecs_map_t watches;      /**< Keys of tiles of level 0 that calls of reactive scripts wait
                             *   for, asked for every frame until resident */
    uint32_t settled;       /**< Serial of the CPU copies the waits were last checked with */
    bool unsettled;         /**< A wait was added since the waits were last checked */
} box_terrain_query_t;

/** State of the queries of box.terrain in a world */
typedef struct box_terrain_query_ctx_t {
    uint64_t serial;        /**< Bumped when a terrain gets or loses a query tile or its
                             *   settings, scene or position change (box_terrain_revision) */
    ecs_vec_t nodes;        /**< box_terrain_node_t, the tiles a terrain wants */
    ecs_map_t seen;         /**< Key of a node to its index + 1 in nodes */
    ecs_vec_t expired;      /**< uint64_t, keys of requests that no longer hold */
    ecs_vec_t futures;      /**< box_terrain_future_t*, the awaits of scripts in flight */
} box_terrain_query_ctx_t;

/** A wait for the terrains of a scene, done when the wait of each is */
typedef struct box_terrain_join_t {
    box_terrain_ready_t callback;   /**< Function to call once every terrain is done */
    void *ctx;                      /**< Context of callback */
    int32_t pending;                /**< Waits not done yet */
    bool resident;                  /**< Every wait done so far was resident */
} box_terrain_join_t;

ECS_COMPONENT_DECLARE(TerrainQueryTiles);

/** Get the state of the queries of a world.
 *
 * @param world The world
 * @return The state, NULL before box.terrain is imported
 */
static box_terrain_query_ctx_t* box_terrain_query_ctx(
    const ecs_world_t *world)
{
    const ecs_type_hooks_t *hooks = ecs_id(TerrainQueryTiles)
        ? ecs_get_hooks_id(world, ecs_id(TerrainQueryTiles))
        : NULL;

    return hooks ? hooks->ctx : NULL;
}

/** Apply the defaults and limits of a Terrain to its query tiles.
 *
 * @param t The terrain
 * @param out Receives the settings
 */
static void box_terrain_query_settings(
    const Terrain *t,
    box_terrain_query_settings_t *out)
{
    ecs_os_memset_t(out, 0, box_terrain_query_settings_t);
    out->height = t->height;
    out->masks = t->masks;
    out->spacing = isfinite(t->query_spacing) && t->query_spacing > 0.0f
        ? t->query_spacing : 0.5;
    out->radius = isfinite(t->query_radius) && t->query_radius > 0.0f ? t->query_radius : 64.0;
    out->extent = isfinite(t->extent) && t->extent > 0.0f ? t->extent : 0.0;
    out->min_height = t->min_height;
    out->max_height = t->max_height;
    if (!(isfinite(t->min_height) && isfinite(t->max_height) && t->max_height > t->min_height)) {
        out->min_height = -256.0f;
        out->max_height = 1024.0f;
    }

    out->budget = t->budget > 0 ? t->budget : 4;
    out->hold = (uint64_t)((isfinite(t->query_hold) && t->query_hold > 0.0f
        ? (double)t->query_hold : BOX_TERRAIN_QUERY_HOLD) * 1e6);
    double scale = 1.0;
    int32_t level;
    for (level = 0; level < BOX_TERRAIN_QUERY_LEVELS; level ++) {
        out->spacings[level] = out->spacing * scale;
        out->edges[level] = out->spacings[level] * BOX_TERRAIN_QUERY_CELLS;
        out->reaches[level] = out->radius * scale;
        scale *= (double)BOX_TERRAIN_QUERY_SCALE;
    }
}

/** Read the clock requests are held by: the wall clock, so a hold lasts as long whatever the
 * frame rate.
 *
 * @return Microseconds since an arbitrary epoch
 */
static uint64_t box_terrain_query_now(void)
{
    return (uint64_t)(box_app_wall_time() * 1e6);
}

/** Get the meters between the texels of a level.
 *
 * @param s The settings
 * @param level The level
 * @return Meters
 */
static double box_terrain_query_spacing(
    const box_terrain_query_settings_t *s,
    int32_t level)
{
    return s->spacings[level];
}

/** Get the edge of a tile of a level.
 *
 * @param s The settings
 * @param level The level
 * @return Meters
 */
static double box_terrain_query_edge(
    const box_terrain_query_settings_t *s,
    int32_t level)
{
    return s->edges[level];
}

/** Get the reach of a level around a focus.
 *
 * @param s The settings
 * @param level The level
 * @return Meters
 */
static double box_terrain_query_reach(
    const box_terrain_query_settings_t *s,
    int32_t level)
{
    return s->reaches[level];
}

/** Get the column and row of a key of level 0.
 *
 * @param key The key
 * @param ix Receives the column
 * @param iz Receives the row
 */
static void box_terrain_query_unkey(
    uint64_t key,
    int32_t *ix,
    int32_t *iz)
{
    uint32_t x = (uint32_t)(key >> 29) & 0x1FFFFFFFu, z = (uint32_t)key & 0x1FFFFFFFu;
    *ix = (int32_t)(x & 0x10000000u ? x | 0xE0000000u : x);
    *iz = (int32_t)(z & 0x10000000u ? z | 0xE0000000u : z);
}

/** Get the column or row of the tile of a level a coordinate lies in.
 *
 * @param v The coordinate
 * @param edge Edge of a tile
 * @return The index
 */
static int32_t box_terrain_query_index(
    double v,
    double edge)
{
    double i = floor(v / edge);

    return i < -268435456.0 ? -268435456 : i > 268435455.0 ? 268435455 : (int32_t)i;
}

/** Get the distance from a point to the rectangle of a tile.
 *
 * @param s The settings
 * @param level The level
 * @param ix The column
 * @param iz The row
 * @param x X of the point
 * @param z Z of the point
 * @return Meters
 */
static double box_terrain_query_distance(
    const box_terrain_query_settings_t *s,
    int32_t level,
    int32_t ix,
    int32_t iz,
    double x,
    double z)
{
    double edge = box_terrain_query_edge(s, level);
    double x0 = (double)ix * edge, z0 = (double)iz * edge;
    double dx = fmax(fmax(x0 - x, x - (x0 + edge)), 0.0);
    double dz = fmax(fmax(z0 - z, z - (z0 + edge)), 0.0);

    return sqrt(dx * dx + dz * dz);
}

/** Get the query tiles of a terrain that has settings.
 *
 * @param world The world
 * @param e The terrain
 * @return The tiles, NULL when the terrain has none
 */
static const box_terrain_query_t* box_terrain_query_get(
    const ecs_world_t *world,
    ecs_entity_t e)
{
    const TerrainQueryTiles *c = e && ecs_id(TerrainQueryTiles)
        ? ecs_get(world, e, TerrainQueryTiles) : NULL;
    const box_terrain_query_t *result = c ? c->query : NULL;

    return result && result->made && result->settings.height ? result : NULL;
}

/** Find the query tile of a node.
 *
 * @param q The tiles of the terrain
 * @param level The level
 * @param ix The column
 * @param iz The row
 * @return The tile, NULL when the node has none
 */
static box_terrain_query_tile_t* box_terrain_query_find(
    const box_terrain_query_t *q,
    int32_t level,
    int32_t ix,
    int32_t iz)
{
    return box_terrain_tileset_find(&q->set, level, ix, iz);
}

/** Make the texture entity of a window of a query tile: a TextureGraph of a node over the
 * window and a TextureReadback of it.
 *
 * @param world The world
 * @param parent The container
 * @param node The node
 * @param t The tile
 * @param format Format of the image
 * @return The texture entity
 */
static ecs_entity_t box_terrain_query_texture(
    ecs_world_t *world,
    ecs_entity_t parent,
    ecs_entity_t node,
    const box_terrain_query_tile_t *t,
    TextureGraphFormat format)
{
    ecs_entity_t result = ecs_new_w_pair(world, EcsChildOf, parent);
    ecs_set(world, result, TextureGraph, {
        .output = node,
        .width = t->texels,
        .height = t->texels,
        .domain = DomainWorld,
        .window = {
            .x = t->window[0],
            .z = t->window[1],
            .width = (float)t->window[2],
            .depth = (float)t->window[2]
        },
        .format = format,
        .priority = (float)-t->distance
    });
    ecs_set(world, result, TextureReadback, { .level = 0, .keep = true });

    return result;
}

/** Make the query tile of a node.
 *
 * @param world The world
 * @param set The tiles of the terrain
 * @param node The node
 * @return The tile
 */
static void* box_terrain_query_tile_make(
    ecs_world_t *world,
    box_terrain_tileset_t *set,
    const box_terrain_node_t *node)
{
    box_terrain_query_t *q = (box_terrain_query_t*)set;
    const box_terrain_query_settings_t *s = &q->settings;
    box_terrain_query_tile_t *t = ecs_os_calloc_t(box_terrain_query_tile_t);
    double cell = box_terrain_query_spacing(s, node->level);
    double edge = box_terrain_query_edge(s, node->level);
    t->level = node->level;
    t->ix = node->ix;
    t->iz = node->iz;
    t->distance = node->distance;
    t->texels = BOX_TERRAIN_QUERY_CELLS + 1 + 2 * BOX_TERRAIN_QUERY_BORDER;
    t->window[0] = (double)node->ix * edge - BOX_TERRAIN_QUERY_BORDER * cell;
    t->window[1] = (double)node->iz * edge - BOX_TERRAIN_QUERY_BORDER * cell;
    t->window[2] = cell * (double)(t->texels - 1);
    t->heights = box_terrain_query_texture(world, q->set.container, s->height, t, GraphFloat);
    t->masks = s->masks
        ? box_terrain_query_texture(world, q->set.container, s->masks, t, GraphFloat4)
        : 0;
    box_terrain_query_chain(world, q->entity, s->height, t);
    q->ctx->serial ++;

    return t;
}

/** Mark a query tile wanted by a node.
 *
 * @param tile The tile
 * @param node The node
 */
static void box_terrain_query_tile_want(
    void *tile,
    const box_terrain_node_t *node)
{
    box_terrain_query_tile_t *t = tile;
    t->wanted = true;
    t->distance = node->distance;
}

/** Check whether to keep a query tile: the foci or a request want it, or it is close enough to
 * a focus of the last selection: within the reach of its level plus the edge of a tile, so a
 * focus that moves back and forth does not make and drop it again.
 *
 * @param set The tiles of the terrain
 * @param tile The tile
 * @return Whether to keep it
 */
static bool box_terrain_query_tile_keep(
    const box_terrain_tileset_t *set,
    const void *tile)
{
    const box_terrain_query_t *q = (const box_terrain_query_t*)set;
    const box_terrain_query_tile_t *t = tile;
    const box_terrain_query_settings_t *s = &q->settings;
    int32_t count = q->focus_count;
    double keep = box_terrain_query_reach(s, t->level) + box_terrain_query_edge(s, t->level);
    int32_t f;
    bool result = t->wanted || count == 0;
    for (f = 0; f < count && !result; f ++) {
        result = box_terrain_query_distance(s, t->level, t->ix, t->iz, q->foci[f][0],
            q->foci[f][1]) <= keep;
    }

    return result;
}

/** Delete the textures of a query tile.
 *
 * @param world The world
 * @param set The tiles of the terrain
 * @param tile The tile
 * @param entities Whether to delete the texture entities, false when the container goes
 */
static void box_terrain_query_tile_drop(
    ecs_world_t *world,
    box_terrain_tileset_t *set,
    void *tile,
    bool entities)
{
    box_terrain_query_t *q = (box_terrain_query_t*)set;
    box_terrain_query_tile_t *t = tile;
    if (entities && t->heights && ecs_is_alive(world, t->heights)) {
        ecs_delete(world, t->heights);
    }

    if (entities && t->masks && ecs_is_alive(world, t->masks)) {
        ecs_delete(world, t->masks);
    }

    box_terrain_query_unchain(world, q->entity, t);
    q->ctx->serial ++;
    q->active = true;
}

/** The callbacks of the query tiles of a terrain */
static const box_terrain_tileset_desc_t box_terrain_query_desc = {
    .make = box_terrain_query_tile_make,
    .want = box_terrain_query_tile_want,
    .keep = box_terrain_query_tile_keep,
    .drop = box_terrain_query_tile_drop
};

/** Get the query tiles of a terrain, made on first use without a container.
 *
 * @param world The world
 * @param ctx The state
 * @param e The terrain
 * @return The tiles, NULL when the terrain has no TerrainQueryTiles
 */
static box_terrain_query_t* box_terrain_query_of(
    ecs_world_t *world,
    box_terrain_query_ctx_t *ctx,
    ecs_entity_t e)
{
    TerrainQueryTiles *c = ecs_get_mut(world, e, TerrainQueryTiles);
    box_terrain_query_t *result = c ? c->query : NULL;
    if (c && !result) {
        result = c->query = ecs_os_calloc_t(box_terrain_query_t);
        box_terrain_tileset_init(&result->set, &box_terrain_query_desc);
        result->ctx = ctx;
        result->entity = e;
        result->focus_count = -1;
        result->active = true;
        result->world = ECS_CONST_CAST(ecs_world_t*, ecs_get_world(world));
        ecs_map_init(&result->requests, NULL);
        ecs_vec_init_t(NULL, &result->waits, box_terrain_wait_t, 0);
        ecs_map_init(&result->watches, NULL);
    }

    return result;
}

/** Get the CPU copy of a window of a query tile.
 *
 * @param world The world
 * @param t The tile
 * @param masks The masks window, else the heights
 * @param out Receives the copy
 * @return Whether a copy of at least 2 x 2 texels is ready
 */
static bool box_terrain_query_copy(
    const ecs_world_t *world,
    const box_terrain_query_tile_t *t,
    bool masks,
    box_texture_copy_t *out)
{
    ecs_entity_t texture = masks ? t->masks : t->heights;
    bool result = texture && box_texture_readback(world, texture, out) &&
        out->width > 1 && out->height > 1;

    return result;
}

/** Check whether a query tile has its heights, and its masks when the terrain has them.
 *
 * @param world The world
 * @param t The tile
 * @return Whether it is resident
 */
static bool box_terrain_query_resident(
    const ecs_world_t *world,
    const box_terrain_query_tile_t *t)
{
    box_texture_copy_t copy;

    return box_terrain_query_copy(world, t, false, &copy) &&
        (!t->masks || box_terrain_query_copy(world, t, true, &copy));
}

/** Sample the heights or masks of a level of a terrain bilinearly at a point, through the tile
 * of the level the sampler answered from last when the point is on it.
 *
 * @param sm The sampler
 * @param level The level
 * @param x X in the frame of the terrain
 * @param z Z in the frame of the terrain
 * @param masks Sample the masks, else the heights
 * @param out Receives the value
 * @return Whether the level is resident at the point
 */
static bool box_terrain_query_sample_level(
    box_terrain_sampler_t *sm,
    int32_t level,
    double x,
    double z,
    bool masks,
    float out[4])
{
    const box_terrain_query_t *q = sm->query;
    double edge = box_terrain_query_edge(&q->settings, level);
    int32_t col = box_terrain_query_index(x, edge), row = box_terrain_query_index(z, edge);
    const box_terrain_query_tile_t *t = sm->tiles[masks][level];
    const box_texture_copy_t *copy = &sm->copies[masks][level];
    float v[4][4];
    int32_t c;
    bool result = t && t->ix == col && t->iz == row;
    if (!result) {
        t = box_terrain_query_find(q, level, col, row);
        result = t && box_terrain_query_copy(sm->world, t, masks, &sm->copies[masks][level]);
        sm->tiles[masks][level] = result ? t : NULL;
    }

    if (!result) {
        goto done;
    }

    double fx = (x - t->window[0]) / t->window[2] * (double)(copy->width - 1);
    double fz = (z - t->window[1]) / t->window[2] * (double)(copy->height - 1);
    double ix = floor(fx), iz = floor(fz);
    ix = ix < 0.0 ? 0.0 : ix > (double)(copy->width - 2) ? (double)(copy->width - 2) : ix;
    iz = iz < 0.0 ? 0.0 : iz > (double)(copy->height - 2) ? (double)(copy->height - 2) : iz;
    float tx = (float)fmin(fmax(fx - ix, 0.0), 1.0), tz = (float)fmin(fmax(fz - iz, 0.0), 1.0);
    box_texture_copy_texel(copy, (int32_t)ix, (int32_t)iz, v[0]);
    box_texture_copy_texel(copy, (int32_t)ix + 1, (int32_t)iz, v[1]);
    box_texture_copy_texel(copy, (int32_t)ix, (int32_t)iz + 1, v[2]);
    box_texture_copy_texel(copy, (int32_t)ix + 1, (int32_t)iz + 1, v[3]);
    for (c = 0; c < 4; c ++) {
        float a = v[0][c] + (v[1][c] - v[0][c]) * tx;
        float b = v[2][c] + (v[3][c] - v[2][c]) * tx;
        out[c] = a + (b - a) * tz;
    }

done:
    return result;
}

/** Check whether a point lies within the extent of a bounded terrain.
 *
 * @param s The settings
 * @param x X in the frame of the terrain
 * @param z Z in the frame of the terrain
 * @return Whether it does, always for an unbounded terrain
 */
static bool box_terrain_query_within(
    const box_terrain_query_settings_t *s,
    double x,
    double z)
{
    double e = s->extent * (1.0 + 1e-9);

    return s->extent <= 0.0 || (fabs(x) <= e && fabs(z) <= e);
}

/** Sample the heights or masks of a terrain at a point from the finest level resident there.
 *
 * @param sm The sampler
 * @param x X in the frame of the terrain
 * @param z Z in the frame of the terrain
 * @param masks Sample the masks, else the heights
 * @param out Receives the value, zero when not known
 * @param level Receives the level that answered, may be NULL
 * @return Whether a level is resident at the point
 */
static bool box_terrain_query_sample(
    box_terrain_sampler_t *sm,
    double x,
    double z,
    bool masks,
    float out[4],
    int32_t *level)
{
    int32_t l;
    bool result = false;
    out[0] = out[1] = out[2] = out[3] = 0.0f;
    if (!isfinite(x) || !isfinite(z) || !box_terrain_query_within(&sm->query->settings, x, z)) {
        goto done;
    }

    for (l = 0; l < BOX_TERRAIN_QUERY_LEVELS && !result; l ++) {
        result = box_terrain_query_sample_level(sm, l, x, z, masks, out);
        if (result && level) {
            *level = l;
        }
    }

    if (!result) {
        out[0] = out[1] = out[2] = out[3] = 0.0f;
    }

done:
    return result;
}

/** Get the normal of a terrain at a point from the differences of its heights.
 *
 * @param sm The sampler
 * @param x X in the frame of the terrain
 * @param z Z in the frame of the terrain
 * @param out Receives the unit normal, up when not known
 * @return Whether the heights around the point are resident
 */
static bool box_terrain_query_normal(
    box_terrain_sampler_t *sm,
    double x,
    double z,
    vec3 out)
{
    float c[4], h[4][4];
    int32_t level = 0;
    bool result = box_terrain_query_sample(sm, x, z, false, c, &level);
    out[0] = 0.0f;
    out[1] = 1.0f;
    out[2] = 0.0f;
    if (result) {
        double d = box_terrain_query_spacing(&sm->query->settings, level);
        double e = sm->query->settings.extent;
        double x0 = x - d, x1 = x + d, z0 = z - d, z1 = z + d;
        if (e > 0.0) {
            x0 = fmax(x0, -e);
            x1 = fmin(x1, e);
            z0 = fmax(z0, -e);
            z1 = fmin(z1, e);
        }

        result = box_terrain_query_sample(sm, x0, z, false, h[0], NULL) &&
            box_terrain_query_sample(sm, x1, z, false, h[1], NULL) &&
            box_terrain_query_sample(sm, x, z0, false, h[2], NULL) &&
            box_terrain_query_sample(sm, x, z1, false, h[3], NULL) &&
            x1 > x0 && z1 > z0;
        if (result) {
            out[0] = -(float)((double)(h[1][0] - h[0][0]) / (x1 - x0));
            out[1] = 1.0f;
            out[2] = -(float)((double)(h[3][0] - h[2][0]) / (z1 - z0));
            glm_vec3_normalize(out);
        }
    }

    return result;
}

/** Start a sampler of the query tiles of a terrain.
 *
 * @param world The world
 * @param q The tiles of the terrain, NULL for none
 * @param out Receives the sampler
 */
static void box_terrain_sampler_start(
    const ecs_world_t *world,
    const box_terrain_query_t *q,
    box_terrain_sampler_t *out)
{
    ecs_os_memset_t(out, 0, box_terrain_sampler_t);
    out->world = world;
    out->query = q;
    if (q) {
        box_terrain_position(world, q->entity, out->origin);
    }
}

bool box_terrain_sampler_init(
    const ecs_world_t *world,
    ecs_entity_t terrain,
    box_terrain_sampler_t *out)
{
    box_terrain_sampler_start(world, box_terrain_query_get(world, terrain), out);

    return out->query != NULL;
}

bool box_terrain_sampler_ground(
    box_terrain_sampler_t *sm,
    double x,
    double z,
    double *y,
    vec3 normal)
{
    float v[4] = { 0, 0, 0, 0 };
    bool result = false;
    if (sm->query) {
        double lx = x - sm->origin[0], lz = z - sm->origin[2];
        result = box_terrain_query_sample(sm, lx, lz, false, v, NULL);
        if (normal) {
            box_terrain_query_normal(sm, lx, lz, normal);
        }
    } else if (normal) {
        normal[0] = 0.0f;
        normal[1] = 1.0f;
        normal[2] = 0.0f;
    }

    if (y) {
        *y = result ? sm->origin[1] + (double)v[0] : 0.0;
    }

    return result;
}

bool box_terrain_height(
    const ecs_world_t *world,
    ecs_entity_t terrain,
    double x,
    double z,
    float *out)
{
    box_terrain_sampler_t sm;
    float v[4] = { 0, 0, 0, 0 };
    box_terrain_sampler_start(world, NULL, &sm);
    sm.query = box_terrain_query_get(world, terrain);
    bool result = sm.query && box_terrain_query_sample(&sm, x, z, false, v, NULL);
    if (out) {
        *out = result ? v[0] : 0.0f;
    }

    return result;
}

bool box_terrain_normal(
    const ecs_world_t *world,
    ecs_entity_t terrain,
    double x,
    double z,
    vec3 out)
{
    box_terrain_sampler_t sm;
    bool result = false;
    box_terrain_sampler_start(world, NULL, &sm);
    sm.query = box_terrain_query_get(world, terrain);
    if (sm.query) {
        result = box_terrain_query_normal(&sm, x, z, out);
    } else {
        out[0] = 0.0f;
        out[1] = 1.0f;
        out[2] = 0.0f;
    }

    return result;
}

bool box_terrain_slope(
    const ecs_world_t *world,
    ecs_entity_t terrain,
    double x,
    double z,
    float *out)
{
    vec3 n;
    bool result = box_terrain_normal(world, terrain, x, z, n);
    if (out) {
        *out = result ? acosf(glm_clamp(n[1], -1.0f, 1.0f)) : 0.0f;
    }

    return result;
}

bool box_terrain_mask(
    const ecs_world_t *world,
    ecs_entity_t terrain,
    double x,
    double z,
    vec4 out)
{
    box_terrain_sampler_t sm;
    float v[4] = { 0, 0, 0, 0 };
    box_terrain_sampler_start(world, NULL, &sm);
    sm.query = box_terrain_query_get(world, terrain);
    bool result = sm.query && sm.query->settings.masks &&
        box_terrain_query_sample(&sm, x, z, true, v, NULL);
    out[0] = v[0];
    out[1] = v[1];
    out[2] = v[2];
    out[3] = v[3];

    return result;
}

/** Clip a rectangle to the extent of a bounded terrain.
 *
 * @param s The settings
 * @param r The rectangle: min x, min z, max x, max z, clipped in place
 * @return Whether anything of it is left
 */
static bool box_terrain_query_clip(
    const box_terrain_query_settings_t *s,
    double r[4])
{
    if (r[2] < r[0]) {
        double v = r[0];
        r[0] = r[2];
        r[2] = v;
    }

    if (r[3] < r[1]) {
        double v = r[1];
        r[1] = r[3];
        r[3] = v;
    }

    if (s->extent > 0.0) {
        r[0] = fmax(r[0], -s->extent);
        r[1] = fmax(r[1], -s->extent);
        r[2] = fmin(r[2], s->extent);
        r[3] = fmin(r[3], s->extent);
    }

    return r[0] <= r[2] && r[1] <= r[3];
}

/** Check whether the heights of a rectangle are resident and optionally fingerprint the CPU
 * copies they are read from.
 *
 * @param world The world
 * @param terrain The terrain entity
 * @param x0 Minimum x in the frame of the terrain
 * @param z0 Minimum z in the frame of the terrain
 * @param x1 Maximum x
 * @param z1 Maximum z
 * @param signature Receives the fingerprint, may be NULL
 * @return Whether every point of the rectangle within the terrain is resident
 */
static bool box_terrain_query_region(
    const ecs_world_t *world,
    ecs_entity_t terrain,
    double x0,
    double z0,
    double x1,
    double z1,
    uint64_t *signature)
{
    const box_terrain_query_t *q = box_terrain_query_get(world, terrain);
    double r[4] = { x0, z0, x1, z1 };
    bool result = q != NULL && isfinite(x0 + z0 + x1 + z1);
    uint64_t hash = 0xcbf29ce484222325ull;
    int32_t ix, iz;
    if (!result || !box_terrain_query_clip(&q->settings, r)) {
        goto done;
    }

    double edge = box_terrain_query_edge(&q->settings, 0);
    int32_t ix0 = box_terrain_query_index(r[0], edge), ix1 = box_terrain_query_index(r[2], edge);
    int32_t iz0 = box_terrain_query_index(r[1], edge), iz1 = box_terrain_query_index(r[3], edge);
    if ((int64_t)(ix1 - ix0 + 1) * (iz1 - iz0 + 1) > BOX_TERRAIN_QUERY_MAX) {
        result = false;
        goto done;
    }

    for (iz = iz0; iz <= iz1 && result; iz ++) {
        for (ix = ix0; ix <= ix1 && result; ix ++) {
            const box_terrain_query_tile_t *t = box_terrain_query_find(q, 0, ix, iz);
            box_texture_copy_t heights, masks = {0};
            result = t && box_terrain_query_copy(world, t, false, &heights) &&
                (!t->masks || box_terrain_query_copy(world, t, true, &masks));
            if (result && signature) {
                uint64_t v[4] = { t->heights, (uint64_t)(uint32_t)heights.revision,
                    t->masks, (uint64_t)(uint32_t)masks.revision };
                int32_t i;
                for (i = 0; i < 4; i ++) {
                    hash = (hash ^ v[i]) * 0x100000001b3ull;
                }
            }
        }
    }

done:
    if (signature) {
        *signature = hash;
    }

    return result;
}

bool box_terrain_resident(
    const ecs_world_t *world,
    ecs_entity_t terrain,
    double x0,
    double z0,
    double x1,
    double z1)
{
    return box_terrain_query_region(world, terrain, x0, z0, x1, z1, NULL);
}

bool box_terrain_signature(
    const ecs_world_t *world,
    ecs_entity_t terrain,
    double x0,
    double z0,
    double x1,
    double z1,
    uint64_t *out)
{
    return box_terrain_query_region(world, terrain, x0, z0, x1, z1, out);
}

/** Ask for the tiles of level 0 of a rectangle in this frame, and optionally watch them for
 * the calls of reactive scripts.
 *
 * @param world The world
 * @param q The tiles of the terrain
 * @param s The settings of the terrain
 * @param r The rectangle clipped to the terrain: min x, min z, max x, max z
 * @param watch Watch the tiles until they are resident
 */
static void box_terrain_query_ask(
    const ecs_world_t *world,
    box_terrain_query_t *q,
    const box_terrain_query_settings_t *s,
    const double r[4],
    bool watch)
{
    double edge = box_terrain_query_edge(s, 0);
    int32_t ix0 = box_terrain_query_index(r[0], edge), ix1 = box_terrain_query_index(r[2], edge);
    int32_t iz0 = box_terrain_query_index(r[1], edge), iz1 = box_terrain_query_index(r[3], edge);
    uint64_t now = box_terrain_query_now();
    int32_t held = ecs_map_count(&q->requests), ix, iz;
    if ((int64_t)(ix1 - ix0 + 1) * (iz1 - iz0 + 1) > BOX_TERRAIN_QUERY_MAX) {
        iz1 = iz0 - 1;
    }

    for (iz = iz0; iz <= iz1; iz ++) {
        for (ix = ix0; ix <= ix1; ix ++) {
            uint64_t key = box_terrain_key(0, ix, iz);
            *ecs_map_ensure(&q->requests, key) = now;
            if (watch) {
                ecs_map_ensure(&q->watches, key);
            }
        }
    }

    q->dirty = q->dirty || ecs_map_count(&q->requests) != held;
}

/** Get the query tiles of a terrain and the settings of its Terrain, made on first use.
 *
 * @param world The world
 * @param terrain The terrain entity
 * @param s Receives the settings
 * @return The tiles, NULL when the entity is no terrain
 */
static box_terrain_query_t* box_terrain_query_ensure(
    ecs_world_t *world,
    ecs_entity_t terrain,
    box_terrain_query_settings_t *s)
{
    box_terrain_query_ctx_t *ctx = box_terrain_query_ctx(world);
    const Terrain *value = ctx && terrain && ecs_is_alive(world, terrain)
        ? ecs_get(world, terrain, Terrain) : NULL;
    box_terrain_query_t *result = NULL;
    if (value) {
        box_terrain_query_settings(value, s);
        result = box_terrain_query_of(world, ctx, terrain);
    }

    return result;
}

/** Watch the point of a call of a reactive script that is not resident: ask for its tile
 * every frame until it is.
 *
 * @param world The world
 * @param terrain The terrain entity
 * @param x X in the frame of the terrain
 * @param z Z in the frame of the terrain
 * @param pad Distance around the point to watch as well
 */
void box_terrain_watch(
    ecs_world_t *world,
    ecs_entity_t terrain,
    double x,
    double z,
    double pad)
{
    box_terrain_query_settings_t s;
    double r[4] = { x - pad, z - pad, x + pad, z + pad };
    box_terrain_query_t *q = isfinite(x + z + pad)
        ? box_terrain_query_ensure(world, terrain, &s) : NULL;
    if (q && s.height && box_terrain_query_clip(&s, r)) {
        box_terrain_query_ask(world, q, &s, r, true);
    }
}

void box_terrain_await(
    ecs_world_t *world,
    ecs_entity_t terrain,
    double x0,
    double z0,
    double x1,
    double z1,
    box_terrain_ready_t callback,
    void *ctx)
{
    box_terrain_query_settings_t s;
    box_terrain_query_t *q = isfinite(x0 + z0 + x1 + z1)
        ? box_terrain_query_ensure(world, terrain, &s) : NULL;
    double r[4] = { x0, z0, x1, z1 };
    if (!q) {
        callback(world, false, ctx);
    } else if (!box_terrain_query_clip(&s, r) ||
        box_terrain_resident(world, terrain, r[0], r[1], r[2], r[3]))
    {
        callback(world, true, ctx);
    } else {
        box_terrain_wait_t *w = ecs_vec_append_t(NULL, &q->waits, box_terrain_wait_t);
        ecs_os_memcpy_n(w->rect, r, double, 4);
        w->callback = callback;
        w->ctx = ctx;
        q->unsettled = true;
        if (s.height) {
            box_terrain_query_ask(world, q, &s, r, false);
        }
    }
}

/** Count a terrain of a scene as done.
 *
 * @param world The world
 * @param resident Whether it is resident
 * @param ctx The box_terrain_join_t
 */
static void box_terrain_join_ready(
    ecs_world_t *world,
    bool resident,
    void *ctx)
{
    box_terrain_join_t *join = ctx;
    join->resident = join->resident && resident;
    if (!-- join->pending) {
        join->callback(world, join->resident, join->ctx);
        ecs_os_free(join);
    }
}

void box_terrain_scene_await(
    ecs_world_t *world,
    ecs_entity_t scene,
    double x0,
    double z0,
    double x1,
    double z1,
    box_terrain_ready_t callback,
    void *ctx)
{
    box_terrain_join_t *join = ecs_os_calloc_t(box_terrain_join_t);
    ecs_vec_t terrains;
    int32_t i;
    join->callback = callback;
    join->ctx = ctx;
    join->pending = 1;
    join->resident = true;
    ecs_vec_init_t(NULL, &terrains, ecs_entity_t, 0);
    if (ecs_id(Terrain)) {
        ecs_iter_t it = ecs_each_id(world, ecs_id(Terrain));
        while (ecs_each_next(&it)) {
            for (i = 0; i < it.count; i ++) {
                if (box_view_scene_of(world, it.entities[i]) == scene) {
                    *ecs_vec_append_t(NULL, &terrains, ecs_entity_t) = it.entities[i];
                }
            }
        }
    }

    join->pending += ecs_vec_count(&terrains);
    for (i = 0; i < ecs_vec_count(&terrains); i ++) {
        ecs_entity_t t = *ecs_vec_get_t(&terrains, ecs_entity_t, i);
        double o[3];
        box_terrain_position(world, t, o);
        box_terrain_await(world, t, x0 - o[0], z0 - o[2], x1 - o[0], z1 - o[2],
            box_terrain_join_ready, join);
    }

    ecs_vec_fini_t(NULL, &terrains, ecs_entity_t);
    box_terrain_join_ready(world, true, join);
}

void box_terrain_request(
    ecs_world_t *world,
    ecs_entity_t terrain,
    double x0,
    double z0,
    double x1,
    double z1)
{
    box_terrain_query_ctx_t *ctx = box_terrain_query_ctx(world);
    const Terrain *value = ctx && terrain ? ecs_get(world, terrain, Terrain) : NULL;
    box_terrain_query_settings_t s;
    double r[4] = { x0, z0, x1, z1 };
    if (!value || !isfinite(x0 + z0 + x1 + z1)) {
        goto done;
    }

    box_terrain_query_settings(value, &s);
    if (!box_terrain_query_clip(&s, r)) {
        goto done;
    }

    box_terrain_query_t *q = box_terrain_query_of(world, ctx, terrain);
    if (q) {
        box_terrain_query_ask(world, q, &s, r, false);
    }

done:
    return;
}

double box_terrain_query_step(
    const ecs_world_t *world,
    ecs_entity_t terrain)
{
    const box_terrain_query_t *q = box_terrain_query_get(world, terrain);

    return q ? box_terrain_query_spacing(&q->settings, 0) : 0.0;
}

ecs_vec_t* box_terrain_query_futures(
    const ecs_world_t *world)
{
    box_terrain_query_ctx_t *ctx = box_terrain_query_ctx(world);

    return ctx ? &ctx->futures : NULL;
}

uint64_t box_terrain_revision(
    const ecs_world_t *world)
{
    const box_terrain_query_ctx_t *ctx = box_terrain_query_ctx(world);
    const box_textures_t *textures = box_textures_get(world);

    return (ctx ? ctx->serial : 0) + (textures ? textures->readback_serial : 0);
}

void box_terrain_query_counters(
    const ecs_world_t *world,
    ecs_entity_t terrain,
    int32_t *updates,
    int32_t *statuses)
{
    const TerrainQueryTiles *c = terrain && ecs_id(TerrainQueryTiles)
        ? ecs_get(world, terrain, TerrainQueryTiles) : NULL;
    const box_terrain_query_t *q = c ? c->query : NULL;
    *updates = q ? q->updates : 0;
    *statuses = q ? q->statuses : 0;
}

void box_terrain_origin(
    const ecs_world_t *world,
    ecs_entity_t terrain,
    double out[3])
{
    box_terrain_position(world, terrain, out);
}

bool box_terrain_ground(
    const ecs_world_t *world,
    ecs_entity_t terrain,
    double x,
    double z,
    double *y,
    vec3 normal)
{
    box_terrain_sampler_t sm;
    box_terrain_sampler_init(world, terrain, &sm);

    return box_terrain_sampler_ground(&sm, x, z, y, normal);
}

/** Clip a ray to a box: the part of the ray inside it.
 *
 * @param p Origin of the ray
 * @param d Unit direction
 * @param min Minimum corner
 * @param max Maximum corner
 * @param t0 Start of the part, written in place
 * @param t1 End of the part, written in place
 * @return Whether a part is left
 */
static bool box_terrain_ray_clip(
    const double p[3],
    const double d[3],
    const double min[3],
    const double max[3],
    double *t0,
    double *t1)
{
    int32_t i;
    bool result = true;
    for (i = 0; i < 3 && result; i ++) {
        if (fabs(d[i]) < 1e-12) {
            result = p[i] >= min[i] && p[i] <= max[i];
        } else {
            double a = (min[i] - p[i]) / d[i], b = (max[i] - p[i]) / d[i];
            if (a > b) {
                double v = a;
                a = b;
                b = v;
            }

            *t0 = fmax(*t0, a);
            *t1 = fmin(*t1, b);
        }
    }

    return result && *t0 <= *t1;
}

/** March a ray through the resident heights of a terrain.
 *
 * The ray is clipped to the box of the resident query tiles between the lowest and highest
 * height, then steps half a spacing of the level below it along the ground until it goes from
 * above the surface to below it, where bisection finds the crossing.
 *
 * @param world The world
 * @param q The tiles of the terrain
 * @param origin Origin in the world
 * @param dir Unit direction
 * @param reach Longest distance that counts
 * @param out Receives the distance of the hit
 * @return Whether the ray hit the terrain
 */
static bool box_terrain_query_ray(
    const ecs_world_t *world,
    const box_terrain_query_t *q,
    const vec3 origin,
    const vec3 dir,
    double reach,
    float *out)
{
    const box_terrain_query_settings_t *s = &q->settings;
    box_terrain_query_tile_t *const *tiles = ecs_vec_first(&q->set.list);
    double o[3], p[3], d[3], min[3], max[3], t0 = 0.0, t1 = reach;
    double flat, t, prev_t = 0.0, prev_diff = 0.0;
    int32_t i, count = ecs_vec_count(&q->set.list);
    bool result = false, any = false, prev = false;
    box_terrain_sampler_t sm;
    box_terrain_sampler_start(world, q, &sm);
    box_dvec3_copy(sm.origin, o);
    for (i = 0; i < 3; i ++) {
        p[i] = (double)origin[i] - o[i];
        d[i] = (double)dir[i];
    }

    min[0] = min[2] = DBL_MAX;
    max[0] = max[2] = -DBL_MAX;
    min[1] = (double)s->min_height;
    max[1] = (double)s->max_height;
    for (i = 0; i < count; i ++) {
        const box_terrain_query_tile_t *tile = tiles[i];
        double edge = box_terrain_query_edge(s, tile->level);
        box_texture_copy_t copy;
        if (!box_terrain_query_copy(world, tile, false, &copy)) {
            continue;
        }

        min[0] = fmin(min[0], (double)tile->ix * edge);
        min[2] = fmin(min[2], (double)tile->iz * edge);
        max[0] = fmax(max[0], (double)(tile->ix + 1) * edge);
        max[2] = fmax(max[2], (double)(tile->iz + 1) * edge);
        any = true;
    }

    if (!any || !box_terrain_ray_clip(p, d, min, max, &t0, &t1)) {
        goto done;
    }

    flat = sqrt(d[0] * d[0] + d[2] * d[2]);
    t = t0;
    for (i = 0; i < BOX_TERRAIN_RAY_STEPS && t <= t1; i ++) {
        float h[4];
        int32_t level = BOX_TERRAIN_QUERY_LEVELS - 1;
        double x = p[0] + d[0] * t, y = p[1] + d[1] * t, z = p[2] + d[2] * t;
        bool known = box_terrain_query_sample(&sm, x, z, false, h, &level);
        double diff = y - (double)h[0];
        if (known && prev && prev_diff > 0.0 && diff <= 0.0) {
            double a = prev_t, b = t;
            int32_t k;
            for (k = 0; k < BOX_TERRAIN_RAY_REFINE; k ++) {
                double m = (a + b) * 0.5, hy;
                float hm[4];
                if (!box_terrain_query_sample(&sm, p[0] + d[0] * m, p[2] + d[2] * m, false, hm,
                    NULL))
                {
                    break;
                }

                hy = p[1] + d[1] * m - (double)hm[0];
                if (hy > 0.0) {
                    a = m;
                } else {
                    b = m;
                }
            }

            *out = (float)b;
            result = true;
            break;
        }

        prev = known;
        prev_diff = diff;
        prev_t = t;
        if (t >= t1) {
            break;
        }

        double step = box_terrain_query_spacing(s, level) * BOX_TERRAIN_RAY_STEP;
        step = flat > 1e-3 ? step / flat : step * 1e3;
        t = fmin(t + fmax(step, 1e-4), t1);
    }

done:
    return result;
}

bool box_terrain_ray(
    const ecs_world_t *world,
    ecs_entity_t scene,
    const vec3 origin,
    const vec3 dir,
    float max_distance,
    ecs_entity_t *terrain,
    float *distance)
{
    box_terrain_query_ctx_t *ctx = box_terrain_query_ctx(world);
    float len = glm_vec3_norm(ECS_CONST_CAST(float*, dir)), best = 0.0f;
    double reach = max_distance > 0.0f ? (double)max_distance : 1e7;
    ecs_entity_t hit = 0;
    vec3 unit;
    int32_t i;
    bool result = false;
    if (!ctx || !(len > 0.0f) || !isfinite(len)) {
        goto done;
    }

    glm_vec3_scale(ECS_CONST_CAST(float*, dir), 1.0f / len, unit);
    ecs_iter_t it = ecs_each_id(world, ecs_id(TerrainQueryTiles));
    while (ecs_each_next(&it)) {
        const TerrainQueryTiles *values = ecs_field(&it, TerrainQueryTiles, 0);
        for (i = 0; i < it.count; i ++) {
            const box_terrain_query_t *q = values[i].query;
            float t = 0.0f;
            if (!q || !q->made || !q->settings.height || q->scene != scene) {
                continue;
            }

            if (box_terrain_query_ray(world, q, origin, unit, reach, &t)) {
                best = t;
                reach = t;
                hit = q->entity;
                result = true;
            }
        }
    }

done:
    if (terrain) {
        *terrain = hit;
    }

    if (distance) {
        *distance = best;
    }

    return result;
}

bool box_terrain_entity_ray(
    const ecs_world_t *world,
    ecs_entity_t terrain,
    const vec3 origin,
    const vec3 dir,
    float *distance)
{
    const box_terrain_query_t *q = box_terrain_query_get(world, terrain);
    float len = glm_vec3_norm(ECS_CONST_CAST(float*, dir)), t = 0.0f;
    vec3 unit;
    bool result = false;
    if (q && len > 0.0f && isfinite(len)) {
        glm_vec3_scale(ECS_CONST_CAST(float*, dir), 1.0f / len, unit);
        result = box_terrain_query_ray(world, q, origin, unit, 1e7, &t);
    }

    *distance = result ? t : 0.0f;

    return result;
}

int32_t box_terrain_scene(
    const ecs_world_t *world,
    ecs_entity_t scene,
    ecs_entity_t *out,
    int32_t max)
{
    int32_t i, result = 0;
    if (!ecs_id(TerrainQueryTiles)) {
        goto done;
    }

    ecs_iter_t it = ecs_each_id(world, ecs_id(TerrainQueryTiles));
    while (ecs_each_next(&it)) {
        const TerrainQueryTiles *values = ecs_field(&it, TerrainQueryTiles, 0);
        for (i = 0; i < it.count && result < max; i ++) {
            const box_terrain_query_t *q = values[i].query;
            if (q && q->made && q->settings.height && q->scene == scene &&
                ecs_vec_count(&q->set.list))
            {
                out[result ++] = q->entity;
            }
        }
    }

done:
    return result;
}

box_terrain_query_tile_t* const* box_terrain_query_tiles(
    const ecs_world_t *world,
    ecs_entity_t terrain,
    int32_t *count)
{
    const TerrainQueryTiles *c = terrain && ecs_id(TerrainQueryTiles)
        ? ecs_get(world, terrain, TerrainQueryTiles) : NULL;
    const box_terrain_query_t *q = c ? c->query : NULL;
    *count = q ? ecs_vec_count(&q->set.list) : 0;

    return q && *count ? ecs_vec_first(&q->set.list) : NULL;
}

/** Add a node a terrain wants, once: a node added again keeps the smaller distance.
 *
 * @param ctx The state
 * @param level The level
 * @param ix The column
 * @param iz The row
 * @param distance Distance to the nearest focus, negative when requested
 */
static void box_terrain_query_want(
    box_terrain_query_ctx_t *ctx,
    int32_t level,
    int32_t ix,
    int32_t iz,
    double distance)
{
    uint64_t key = box_terrain_key(level, ix, iz);
    uint64_t *index = ecs_map_get(&ctx->seen, key);
    if (index) {
        box_terrain_node_t *n = ecs_vec_get_t(&ctx->nodes, box_terrain_node_t,
            (int32_t)(*index - 1));
        n->distance = fmin(n->distance, distance);
    } else if (ecs_vec_count(&ctx->nodes) < BOX_TERRAIN_QUERY_MAX) {
        *ecs_vec_append_t(NULL, &ctx->nodes, box_terrain_node_t) =
            (box_terrain_node_t){ level, ix, iz, distance };
        ecs_map_insert(&ctx->seen, key, (uint64_t)ecs_vec_count(&ctx->nodes));
    }
}

/** Collect the nodes the foci and the requests of a terrain want, forget the requests
 * that no longer hold and find the time from which one of the others no longer does.
 *
 * @param world The world
 * @param ctx The state
 * @param q The tiles of the terrain
 * @param foci The foci in the frame of the terrain
 * @param count Number of foci
 */
static void box_terrain_query_select(
    const ecs_world_t *world,
    box_terrain_query_ctx_t *ctx,
    box_terrain_query_t *q,
    const double foci[][2],
    int32_t count)
{
    const box_terrain_query_settings_t *s = &q->settings;
    uint64_t now = box_terrain_query_now();
    int32_t level, f, ix, iz, i;
    ecs_vec_clear(&ctx->nodes);
    ecs_vec_clear(&ctx->expired);
    ecs_map_clear(&ctx->seen);
    for (level = 0; level < BOX_TERRAIN_QUERY_LEVELS; level ++) {
        double edge = box_terrain_query_edge(s, level);
        double reach = box_terrain_query_reach(s, level);
        for (f = 0; f < count; f ++) {
            int32_t ix0 = box_terrain_query_index(foci[f][0] - reach, edge);
            int32_t ix1 = box_terrain_query_index(foci[f][0] + reach, edge);
            int32_t iz0 = box_terrain_query_index(foci[f][1] - reach, edge);
            int32_t iz1 = box_terrain_query_index(foci[f][1] + reach, edge);
            for (iz = iz0; iz <= iz1; iz ++) {
                for (ix = ix0; ix <= ix1; ix ++) {
                    double dist = box_terrain_query_distance(s, level, ix, iz, foci[f][0],
                        foci[f][1]);
                    if (dist <= reach && box_terrain_overlaps(s->extent, edge, ix, iz)) {
                        box_terrain_query_want(ctx, level, ix, iz, dist);
                    }
                }
            }
        }
    }

    q->expiry = UINT64_MAX;
    ecs_map_iter_t it = ecs_map_iter(&q->requests);
    while (ecs_map_next(&it)) {
        uint64_t key = ecs_map_key(&it), when = ecs_map_value(&it);
        if (now > when + s->hold) {
            *ecs_vec_append_t(NULL, &ctx->expired, uint64_t) = key;
            continue;
        }

        q->expiry = when + s->hold + 1 < q->expiry ? when + s->hold + 1 : q->expiry;

        box_terrain_query_unkey(key, &ix, &iz);
        if (box_terrain_overlaps(s->extent, box_terrain_query_edge(s, 0), ix, iz)) {
            box_terrain_query_want(ctx, 0, ix, iz, -1.0);
        }
    }

    for (i = 0; i < ecs_vec_count(&ctx->expired); i ++) {
        ecs_map_remove(&q->requests, *ecs_vec_get_t(&ctx->expired, uint64_t, i));
    }

    if (ecs_vec_count(&ctx->nodes) > 1) {
        qsort(ecs_vec_first(&ctx->nodes), (size_t)ecs_vec_count(&ctx->nodes),
            sizeof(box_terrain_node_t), box_terrain_node_compare);
    }
}

/** Write the TerrainQueryStatus of a terrain when it changed.
 *
 * @param world The world
 * @param q The tiles of the terrain
 * @param missing Tiles wanted that the budget did not make yet
 */
static void box_terrain_query_status(
    ecs_world_t *world,
    const box_terrain_query_t *q,
    int32_t missing)
{
    TerrainQueryStatus status = {0};
    int32_t i;
    for (i = 0; i < ecs_vec_count(&q->set.list); i ++) {
        const box_terrain_query_tile_t *t =
            *ecs_vec_get_t(&q->set.list, box_terrain_query_tile_t*, i);
        box_texture_copy_t copy;
        bool resident = box_terrain_query_resident(world, t);
        status.resident += resident;
        status.pending += t->wanted && !resident;
        if (box_terrain_query_copy(world, t, false, &copy)) {
            status.cpu_bytes += (int64_t)copy.width * copy.height *
                box_texture_copy_texel_size(copy.format);
        }

        if (t->masks && box_terrain_query_copy(world, t, true, &copy)) {
            status.cpu_bytes += (int64_t)copy.width * copy.height *
                box_texture_copy_texel_size(copy.format);
        }
    }

    status.tiles = ecs_vec_count(&q->set.list);
    status.pending += missing;
    status.requested = ecs_map_count(&q->requests);
    const TerrainQueryStatus *old = ecs_get(world, q->entity, TerrainQueryStatus);
    if (!old || ecs_os_memcmp(old, &status, ECS_SIZEOF(TerrainQueryStatus))) {
        ecs_set_ptr(world, q->entity, TerrainQueryStatus, &status);
    }
}

/** Update the query tiles of a terrain: make the ones the foci and requests want nearest first
 * within the budget and drop the ones no focus is near and no request holds within the budget.
 *
 * The tiles are selected only when the Terrain, the foci or the requests changed, a request no
 * longer holds or the update before made or dropped a tile; the status is computed only when a
 * tile, a request or a CPU copy of a texture changed.
 *
 * @param world The world
 * @param f The terrain in this frame
 */
static void box_terrain_query_refresh(
    ecs_world_t *world,
    const box_terrain_frame_t *f)
{
    box_terrain_query_settings_t s;
    box_terrain_query_ctx_t *ctx = box_terrain_query_ctx(world);
    box_terrain_query_t *q = ctx ? box_terrain_query_of(world, ctx, f->entity) : NULL;
    const box_textures_t *textures = box_textures_get(world);
    double seen[BOX_TERRAIN_FOCI][2];
    int32_t i, count = f->count, made = 0, drops = 0, missing = 0;
    uint64_t now = box_terrain_query_now();
    uint32_t readbacks = textures ? textures->readback_serial : 0;
    if (!q) {
        goto done;
    }

    box_terrain_query_settings(&f->value, &s);
    bool reset = !q->made ||
        ecs_os_memcmp(&q->settings, &s, ECS_SIZEOF(box_terrain_query_settings_t));
    if (q->made && reset) {
        box_terrain_tileset_clear(world, &q->set, true);
        ecs_map_clear(&q->watches);
    }

    if (reset || f->scene != q->scene) {
        ctx->serial ++;
    }

    q->settings = s;
    q->made = true;
    q->scene = f->scene;
    reset |= box_terrain_tileset_contain(world, &q->set, q->scene);
    if (!s.height) {
        if (!reset && !ecs_vec_count(&q->set.list) && !ecs_map_count(&q->requests)) {
            goto done;
        }

        box_terrain_tileset_clear(world, &q->set, true);
        ecs_map_clear(&q->requests);
        q->active = false;
        q->dirty = false;
        goto status;
    }

    if (!q->placed || f->local[0] != q->local[0] || f->local[1] != q->local[1] ||
        f->local[2] != q->local[2])
    {
        ecs_os_memcpy_n(q->local, f->local, double, 3);
        q->placed = true;
        ctx->serial ++;
    }

    ecs_os_memset_n(seen, 0, double, 2 * BOX_TERRAIN_FOCI);
    ecs_os_memcpy_n(seen, f->foci, double, 2 * count);
    bool walked = count != q->focus_count ||
        ecs_os_memcmp(seen, q->foci, ECS_SIZEOF(double) * 2 * BOX_TERRAIN_FOCI);
    bool expire = ecs_map_count(&q->requests) && now >= q->expiry;
    bool news = readbacks != q->readbacks;
    bool run = reset || walked || expire || q->dirty || q->active;
    bool changed = reset || news;
    if (!run && !news) {
        goto done;
    }

    q->readbacks = readbacks;
    if (run) {
        q->updates ++;
        q->dirty = false;
        q->focus_count = count;
        ecs_os_memcpy_n(q->foci, seen, double, 2 * BOX_TERRAIN_FOCI);
        box_terrain_query_select(world, ctx, q, f->foci, count);
        for (i = 0; i < ecs_vec_count(&q->set.list); i ++) {
            box_terrain_query_tile_t *t =
                *ecs_vec_get_t(&q->set.list, box_terrain_query_tile_t*, i);
            t->before = t->wanted;
            t->wanted = false;
        }

        int32_t first = ecs_vec_count(&q->set.list);
        missing = box_terrain_tileset_want(world, &q->set, ecs_vec_first(&ctx->nodes),
            ecs_vec_count(&ctx->nodes), s.budget, &made);
        for (i = 0; i < first; i ++) {
            const box_terrain_query_tile_t *t =
                *ecs_vec_get_t(&q->set.list, box_terrain_query_tile_t*, i);
            changed |= t->wanted != t->before;
        }

        drops = box_terrain_tileset_drop(world, &q->set, s.budget * BOX_TERRAIN_QUERY_DROPS);
        q->active = made || drops;
        changed |= made || drops || missing != q->missing ||
            ecs_map_count(&q->requests) != q->requested;
    }

    if (!changed) {
        goto done;
    }

status:
    q->missing = missing;
    q->requested = ecs_map_count(&q->requests);
    q->statuses ++;
    box_terrain_query_status(world, q, missing);
done:
    return;
}

/** Ask for the tiles the waits and watches of a terrain wait for in this frame.
 *
 * @param world The world
 * @param q The tiles of the terrain
 */
static void box_terrain_query_hold(
    ecs_world_t *world,
    box_terrain_query_t *q)
{
    const box_terrain_query_settings_t *s = &q->settings;
    uint64_t now = box_terrain_query_now();
    int32_t i, held = ecs_map_count(&q->requests);
    if (!q->made || !s->height) {
        goto done;
    }

    for (i = 0; i < ecs_vec_count(&q->waits); i ++) {
        double r[4];
        ecs_os_memcpy_n(r, ecs_vec_get_t(&q->waits, box_terrain_wait_t, i)->rect, double, 4);
        if (box_terrain_query_clip(s, r)) {
            box_terrain_query_ask(world, q, s, r, false);
        }
    }

    ecs_map_iter_t it = ecs_map_iter(&q->watches);
    while (ecs_map_next(&it)) {
        *ecs_map_ensure(&q->requests, ecs_map_key(&it)) = now;
    }

    q->dirty = q->dirty || ecs_map_count(&q->requests) != held;
done:
    return;
}

/** Forget the watches of a terrain that are resident and call the waits that are, once a CPU
 * copy of a texture or a wait was added.
 *
 * @param world The world
 * @param q The tiles of the terrain
 */
static void box_terrain_query_settle(
    ecs_world_t *world,
    box_terrain_query_t *q)
{
    const box_textures_t *textures = box_textures_get(world);
    uint32_t serial = textures ? textures->readback_serial : 0;
    ecs_vec_t ready;
    int32_t i = 0, ix, iz;
    if ((serial == q->settled && !q->unsettled) || !q->made || !q->settings.height) {
        goto done;
    }

    q->settled = serial;
    q->unsettled = false;
    ecs_vec_clear(&q->ctx->expired);
    ecs_map_iter_t it = ecs_map_iter(&q->watches);
    while (ecs_map_next(&it)) {
        box_terrain_query_unkey(ecs_map_key(&it), &ix, &iz);
        const box_terrain_query_tile_t *t = box_terrain_query_find(q, 0, ix, iz);
        if (t && box_terrain_query_resident(world, t)) {
            *ecs_vec_append_t(NULL, &q->ctx->expired, uint64_t) = ecs_map_key(&it);
        }
    }

    for (i = 0; i < ecs_vec_count(&q->ctx->expired); i ++) {
        ecs_map_remove(&q->watches, *ecs_vec_get_t(&q->ctx->expired, uint64_t, i));
    }

    ecs_vec_init_t(NULL, &ready, box_terrain_wait_t, 0);
    i = 0;
    while (i < ecs_vec_count(&q->waits)) {
        box_terrain_wait_t w = *ecs_vec_get_t(&q->waits, box_terrain_wait_t, i);
        if (box_terrain_resident(world, q->entity, w.rect[0], w.rect[1], w.rect[2], w.rect[3])) {
            *ecs_vec_append_t(NULL, &ready, box_terrain_wait_t) = w;
            ecs_vec_remove_ordered_t(&q->waits, box_terrain_wait_t, i);
        } else {
            i ++;
        }
    }

    for (i = 0; i < ecs_vec_count(&ready); i ++) {
        box_terrain_wait_t *w = ecs_vec_get_t(&ready, box_terrain_wait_t, i);
        w->callback(world, true, w->ctx);
    }

    ecs_vec_fini_t(NULL, &ready, box_terrain_wait_t);
done:
    return;
}

void box_terrain_query_update(
    ecs_world_t *world,
    const box_terrain_frame_t *f)
{
    box_terrain_query_ctx_t *ctx = box_terrain_query_ctx(world);
    box_terrain_query_t *q = ctx ? box_terrain_query_of(world, ctx, f->entity) : NULL;
    if (q) {
        box_terrain_query_hold(world, q);
    }

    box_terrain_query_refresh(world, f);
    if (q) {
        box_terrain_query_rechain(world, f->entity, q->settings.height, &q->set);
        box_terrain_query_settle(world, q);
    }
}

/** Free the query tiles of a terrain, without deleting entities.
 *
 * @param q The tiles, NULL for none
 */
static void box_terrain_query_free(
    box_terrain_query_t *q)
{
    if (q) {
        int32_t i;
        for (i = 0; i < ecs_vec_count(&q->waits); i ++) {
            box_terrain_wait_t *w = ecs_vec_get_t(&q->waits, box_terrain_wait_t, i);
            w->callback(q->world, false, w->ctx);
        }

        box_terrain_tileset_fini(&q->set);
        ecs_map_fini(&q->requests);
        ecs_map_fini(&q->watches);
        ecs_vec_fini_t(NULL, &q->waits, box_terrain_wait_t);
        ecs_os_free(q);
    }
}

/** Construct TerrainQueryTiles without tiles.
 *
 * @param ptr The values
 * @param count Number of values
 * @param ti The type info
 */
static void box_terrain_query_ctor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    (void)ti;
    ecs_os_memset_n(ptr, 0, TerrainQueryTiles, count);
}

/** Free the query tiles of TerrainQueryTiles values, without deleting entities.
 *
 * @param ptr The values
 * @param count Number of values
 * @param ti The type info
 */
static void box_terrain_query_dtor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    TerrainQueryTiles *values = ptr;
    int32_t i;
    (void)ti;
    for (i = 0; i < count; i ++) {
        box_terrain_query_free(values[i].query);
        values[i].query = NULL;
    }
}

/** Move the query tiles of TerrainQueryTiles values.
 *
 * @param dst The values moved to
 * @param src The values moved from, left without tiles
 * @param count Number of values
 * @param ti The type info
 */
static void box_terrain_query_move(
    void *dst,
    void *src,
    int32_t count,
    const ecs_type_info_t *ti)
{
    TerrainQueryTiles *to = dst, *from = src;
    int32_t i;
    (void)ti;
    for (i = 0; i < count; i ++) {
        box_terrain_query_free(to[i].query);
        to[i].query = from[i].query;
        from[i].query = NULL;
    }
}

/** Copy TerrainQueryTiles: a copy keeps its own query tiles, made by its first update.
 *
 * @param dst The values copied to
 * @param src The values copied from
 * @param count Number of values
 * @param ti The type info
 */
static void box_terrain_query_copy_hook(
    void *dst,
    const void *src,
    int32_t count,
    const ecs_type_info_t *ti)
{
    (void)dst;
    (void)src;
    (void)count;
    (void)ti;
}

void box_terrain_query_release(
    ecs_world_t *world,
    ecs_entity_t e)
{
    const TerrainQueryTiles *c = ecs_get(world, e, TerrainQueryTiles);
    box_terrain_query_t *q = c ? c->query : NULL;
    if (q) {
        box_terrain_tileset_release(world, &q->set);
        q->ctx->serial ++;
    }
}

/** Free the state of the queries.
 *
 * @param ptr The state
 */
static void box_terrain_query_ctx_free(
    void *ptr)
{
    box_terrain_query_ctx_t *ctx = ptr;
    ecs_map_fini(&ctx->seen);
    ecs_vec_fini_t(NULL, &ctx->nodes, box_terrain_node_t);
    ecs_vec_fini_t(NULL, &ctx->expired, uint64_t);
    for (int32_t i = 0; i < ecs_vec_count(&ctx->futures); i ++) {
        box_terrain_future_t *f = *ecs_vec_get_t(&ctx->futures, box_terrain_future_t*, i);
        if (f->future) {
            ecs_script_future_release(f->future);
        }

        f->future = NULL;
        f->list = NULL;
    }

    ecs_vec_fini_t(NULL, &ctx->futures, box_terrain_future_t*);
    ecs_os_free(ctx);
}

void box_terrain_query_import(
    ecs_world_t *world)
{
    box_terrain_query_ctx_t *ctx = ecs_os_calloc_t(box_terrain_query_ctx_t);
    ecs_entity_t module = ecs_get_scope(world);
    ecs_map_init(&ctx->seen, NULL);
    ecs_vec_init_t(NULL, &ctx->nodes, box_terrain_node_t, 0);
    ecs_vec_init_t(NULL, &ctx->expired, uint64_t, 0);
    ecs_vec_init_t(NULL, &ctx->futures, box_terrain_future_t*, 0);

    ECS_COMPONENT_DEFINE(world, TerrainQueryTiles);
    ecs_add_pair(world, ecs_id(TerrainQueryTiles), EcsOnInstantiate, EcsDontInherit);
    ecs_set_hooks(world, TerrainQueryTiles, {
        .ctor = box_terrain_query_ctor,
        .dtor = box_terrain_query_dtor,
        .move = box_terrain_query_move,
        .copy = box_terrain_query_copy_hook,
        .ctx = ctx,
        .ctx_free = box_terrain_query_ctx_free
    });
    ecs_add_pair(world, ecs_id(Terrain), EcsWith, ecs_id(TerrainQueryTiles));

    box_terrain_query_script_import(world, module);
}
