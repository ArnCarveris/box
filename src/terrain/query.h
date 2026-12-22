/**
 * @file terrain/query.h
 * @brief The state of the query tiles of the terrains, shared by query.c, query_ray.c and
 * query_control.c.
 */

#ifndef BOX_TERRAIN_QUERY_H
#define BOX_TERRAIN_QUERY_H

#include "modifier.h"

/** Seconds a request holds the tiles it asked for by default (Terrain.query_hold) */
#define BOX_TERRAIN_QUERY_HOLD (0.25)

/** Updates of a terrain a request holds the tiles it asked for at least, however long they
 * take: a request asked again every frame holds whatever the frame rate, and one asked once
 * holds for about as many frames as its tiles take to resolve */
#define BOX_TERRAIN_QUERY_HOLD_FRAMES (8)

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
    double extent_z;            /**< Half extent of the terrain along Z */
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
    ecs_map_t asked;        /**< Key of a requested tile of level 0 to the update of the terrain
                             *   it was last asked in (frames) */
    int64_t frames;         /**< Updates of the terrain */
    box_terrain_query_settings_t settings; /**< Settings the tiles were made with */
    int32_t edit_cursor, control_cursor; /**< Resume indices for edits and control requests */
    bool edit_pending;          /**< Whether any query tile still needs an edit */
    bool made;              /**< settings holds the settings of the tiles */
    double local[3];        /**< Position of the terrain of the last frame */
    bool placed;            /**< local holds a position */
    double foci[BOX_TERRAIN_FOCI][2]; /**< Foci the tiles were last selected for */
    int32_t focus_count;    /**< Foci in foci, -1 before the first selection */
    uint64_t expiry;        /**< Time from which a request may no longer hold */
    uint32_t readbacks;     /**< Serial of the CPU copies the status was computed with */
    uint64_t height_hash;   /**< Identity and revision of each resident height texture */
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
    bool control;           /**< Its tiles carry their materials, since a query of the materials
                             *   of the terrain asked for them */
    uint32_t control_stack; /**< TerrainPalette.stack the stacks of the tiles were composed with,
                             *   0 before */
    uint32_t control_serial; /**< Serial of the CPU copies the controls were last resolved with */
    bool control_pending;   /**< A tile waits for its control to be resolved */
    bool controlled;        /**< The materials are wanted and the terrain has a biome, so a tile
                             *   is resident only with its control */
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

/** Get the state of the queries of a world.
 *
 * @param world The world
 * @return The state, NULL before box.terrain is imported
 */
box_terrain_query_ctx_t* box_terrain_query_ctx(
    const ecs_world_t *world);

/** Get the meters between the texels of a level.
 *
 * @param s The settings
 * @param level The level
 * @return Meters
 */
double box_terrain_query_spacing(
    const box_terrain_query_settings_t *s,
    int32_t level);

/** Get the edge of a tile of a level.
 *
 * @param s The settings
 * @param level The level
 * @return Meters
 */
double box_terrain_query_edge(
    const box_terrain_query_settings_t *s,
    int32_t level);

/** Get the column or row of the tile of a level a coordinate lies in.
 *
 * @param v The coordinate
 * @param edge Edge of a tile
 * @return The index
 */
int32_t box_terrain_query_index(
    double v,
    double edge);

/** Get the query tiles of a terrain that has settings.
 *
 * @param world The world
 * @param e The terrain
 * @return The tiles, NULL when the terrain has none
 */
const box_terrain_query_t* box_terrain_query_get(
    const ecs_world_t *world,
    ecs_entity_t e);

/** Find the query tile of a node.
 *
 * @param q The tiles of the terrain
 * @param level The level
 * @param ix The column
 * @param iz The row
 * @return The tile, NULL when the node has none
 */
box_terrain_query_tile_t* box_terrain_query_find(
    const box_terrain_query_t *q,
    int32_t level,
    int32_t ix,
    int32_t iz);

/** Get the CPU copy of a window of a query tile.
 *
 * @param world The world
 * @param t The tile
 * @param masks The masks window, else the heights
 * @param out Receives the copy
 * @return Whether a copy of at least 2 x 2 texels is ready
 */
bool box_terrain_query_copy(
    const ecs_world_t *world,
    const box_terrain_query_tile_t *t,
    bool masks,
    box_texture_copy_t *out);

/** Check whether a point lies within the extent of a bounded terrain.
 *
 * @param s The settings
 * @param x X in the frame of the terrain
 * @param z Z in the frame of the terrain
 * @return Whether it does, always for an unbounded terrain
 */
bool box_terrain_query_within(
    const box_terrain_query_settings_t *s,
    double x,
    double z);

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
bool box_terrain_query_sample(
    box_terrain_sampler_t *sm,
    double x,
    double z,
    bool masks,
    float out[4],
    int32_t *level);

/** Start a sampler of the query tiles of a terrain.
 *
 * @param world The world
 * @param q The tiles of the terrain, NULL for none
 * @param out Receives the sampler
 */
void box_terrain_sampler_start(
    const ecs_world_t *world,
    const box_terrain_query_t *q,
    box_terrain_sampler_t *out);

/** Check whether a query tile has its materials when they are wanted (query_control.c).
 *
 * @param q The tiles of the terrain
 * @param t The tile
 * @return Whether its materials are not wanted or its control is resolved
 */
bool box_terrain_query_controlled(
    const box_terrain_query_t *q,
    const box_terrain_query_tile_t *t);

/** Delete the rule images of the materials of a query tile and free them (query_control.c).
 *
 * @param world The world or a stage
 * @param t The tile
 * @param entities Whether to delete the texture entities, false when the container goes
 */
void box_terrain_query_control_drop(
    ecs_world_t *world,
    box_terrain_query_tile_t *t,
    bool entities);

/** Update the materials of the query tiles of a terrain when they are wanted: compose the stack
 * of each tile from the palette and the areas, make its rule images, and resolve its control
 * from their copies once they changed, within the budget of the tiles (query_control.c).
 *
 * @param world The world
 * @param q The tiles of the terrain
 * @param f The terrain in this frame
 * @return Whether the control of a tile changed or was dropped
 */
bool box_terrain_query_control_update(
    ecs_world_t *world,
    box_terrain_query_t *q,
    const box_terrain_frame_t *f);

#endif
