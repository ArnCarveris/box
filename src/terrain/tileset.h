/**
 * @file terrain/tileset.h
 * @brief A set of tiles of a terrain streamed around its foci: the drawn tiles (tiles.c) and the
 * query tiles (query.c) are each one, with callbacks that make, want, keep and drop a tile.
 */

#ifndef BOX_TERRAIN_TILESET_H
#define BOX_TERRAIN_TILESET_H

#include "terrain.h"

/** A node of the grid of a level that a set wants as a tile */
typedef struct box_terrain_node_t {
    int32_t level;          /**< Level */
    int32_t ix;             /**< Column */
    int32_t iz;             /**< Row */
    double distance;        /**< Distance to the nearest focus, negative when requested */
} box_terrain_node_t;

struct box_terrain_tileset_t;

/** The callbacks of a tile set, the set being the first member of the state of its owner */
typedef struct box_terrain_tileset_desc_t {
    void* (*make)(                          /**< Make the tile of a node, which the set holds */
        ecs_world_t *world,                 /**< The world */
        struct box_terrain_tileset_t *set,  /**< The set */
        const box_terrain_node_t *node);    /**< The node */

    void (*want)(                           /**< Mark a tile wanted by a node this update */
        void *tile,                         /**< The tile */
        const box_terrain_node_t *node);    /**< The node */

    bool (*keep)(                           /**< Check whether to keep a tile, else it may be
                                             *   dropped */
        const struct box_terrain_tileset_t *set, /**< The set */
        const void *tile);                  /**< The tile */

    void (*drop)(                           /**< Release what a tile holds before the set frees
                                             *   it */
        ecs_world_t *world,                 /**< The world */
        struct box_terrain_tileset_t *set,  /**< The set */
        void *tile,                         /**< The tile */
        bool entities);                     /**< Also release its texture entities */
} box_terrain_tileset_desc_t;

/** A set of tiles of a terrain keyed by node */
typedef struct box_terrain_tileset_t {
    const box_terrain_tileset_desc_t *desc; /**< The callbacks */
    ecs_map_t map;          /**< Key of a node to its tile */
    ecs_vec_t list;         /**< void*, every tile */
    ecs_vec_t keys;         /**< uint64_t, the key of each tile of list */
    ecs_entity_t container; /**< Parent of the texture entities of the tiles, in the scene of the
                             *   terrain */
} box_terrain_tileset_t;

/** What the updates of the sets of a terrain read in a frame, computed once per terrain */
typedef struct box_terrain_frame_t {
    ecs_entity_t entity;    /**< The terrain */
    Terrain value;          /**< Its Terrain */
    ecs_entity_t scene;     /**< Its scene */
    double local[3];        /**< Its position (box_terrain_position) */
    double foci[BOX_TERRAIN_FOCI][2]; /**< X and z of its foci in its frame (box_terrain_foci) */
    double heights[BOX_TERRAIN_FOCI]; /**< Y of its foci in its frame */
    int32_t count;          /**< Foci */
    int32_t rules;          /**< Rule nodes of the palette of its biome */
    uint32_t stack;         /**< TerrainPalette.stack of its biome */
    bool palette;           /**< It draws the palette of its biome, whose layer weights are
                             *   the rule nodes of its TerrainPalette */
} box_terrain_frame_t;

/** The drawn tiles of a terrain, on the terrain entity, set by the engine */
typedef struct TerrainTiles {
    struct box_terrain_tiles_t *tiles; /**< The tiles, NULL until the first update */
} TerrainTiles;

/** Component id of TerrainTiles */
extern ECS_COMPONENT_DECLARE(TerrainTiles);

/** The query tiles of a terrain, on the terrain entity, set by the engine */
typedef struct TerrainQueryTiles {
    struct box_terrain_query_t *query; /**< The tiles, NULL until the first update or request */
} TerrainQueryTiles;

/** Component id of TerrainQueryTiles */
extern ECS_COMPONENT_DECLARE(TerrainQueryTiles);

/** Get the key of a node.
 *
 * @param level The level
 * @param ix The column
 * @param iz The row
 * @return The key
 */
uint64_t box_terrain_key(
    int32_t level,
    int32_t ix,
    int32_t iz);

/** Order nodes by their distance, nearest first.
 *
 * @param a The first node
 * @param b The second node
 * @return Negative, zero or positive
 */
int box_terrain_node_compare(
    const void *a,
    const void *b);

/** Check whether a tile overlaps the extent of a bounded terrain, always for an unbounded one.
 *
 * @param extent Half size of the terrain, 0 unbounded
 * @param edge Edge of a tile of the level
 * @param ix The column
 * @param iz The row
 * @return Whether the tile has a part of the terrain
 */
bool box_terrain_overlaps(
    double extent,
    double edge,
    int32_t ix,
    int32_t iz);

/** Initialize a tile set.
 *
 * @param set The set
 * @param desc The callbacks, kept by the set
 */
void box_terrain_tileset_init(
    box_terrain_tileset_t *set,
    const box_terrain_tileset_desc_t *desc);

/** Free a tile set and its tiles, without deleting entities.
 *
 * @param set The set
 */
void box_terrain_tileset_fini(
    box_terrain_tileset_t *set);

/** Find the tile of a node.
 *
 * @param set The set
 * @param level The level
 * @param ix The column
 * @param iz The row
 * @return The tile, NULL when the node has none
 */
void* box_terrain_tileset_find(
    const box_terrain_tileset_t *set,
    int32_t level,
    int32_t ix,
    int32_t iz);

/** Get the number of tiles of a set.
 *
 * @param set The set
 * @return The number of tiles
 */
int32_t box_terrain_tileset_count(
    const box_terrain_tileset_t *set);

/** Get a tile of a set.
 *
 * @param set The set
 * @param index Index of the tile
 * @return The tile
 */
void* box_terrain_tileset_get(
    const box_terrain_tileset_t *set,
    int32_t index);

/** Mark the tiles of the nodes wanted, in their order, making the missing ones up to a limit.
 *
 * @param world The world
 * @param set The set
 * @param nodes The nodes
 * @param count Number of nodes
 * @param limit Tiles to make at most
 * @param made Receives the tiles made
 * @return Nodes left without a tile
 */
int32_t box_terrain_tileset_want(
    ecs_world_t *world,
    box_terrain_tileset_t *set,
    const box_terrain_node_t *nodes,
    int32_t count,
    int32_t limit,
    int32_t *made);

/** Drop the tiles the set does not keep, last first, up to a limit.
 *
 * @param world The world
 * @param set The set
 * @param limit Tiles to drop at most
 * @return Tiles dropped
 */
int32_t box_terrain_tileset_drop(
    ecs_world_t *world,
    box_terrain_tileset_t *set,
    int32_t limit);

/** Drop every tile of a set.
 *
 * @param world The world
 * @param set The set
 * @param entities Whether to delete the texture entities, false when the container goes
 */
void box_terrain_tileset_clear(
    ecs_world_t *world,
    box_terrain_tileset_t *set,
    bool entities);

/** Make the container of a set in a scene when it has none or it was deleted, dropping the
 * tiles whose entities went with it.
 *
 * @param world The world
 * @param set The set
 * @param scene The scene of the terrain, 0 for none
 * @return Whether a container was made
 */
bool box_terrain_tileset_contain(
    ecs_world_t *world,
    box_terrain_tileset_t *set,
    ecs_entity_t scene);

/** Drop every tile of a set and delete its container, as its terrain goes.
 *
 * @param world The world or a stage
 * @param set The set
 */
void box_terrain_tileset_release(
    ecs_world_t *world,
    box_terrain_tileset_t *set);

/** Drop the query tiles of a terrain and delete their container, as the terrain loses its
 * Terrain (query.c).
 *
 * @param world The world or a stage
 * @param e The terrain
 */
void box_terrain_query_release(
    ecs_world_t *world,
    ecs_entity_t e);

/** Update the query tiles of a terrain (query.c).
 *
 * @param world The world
 * @param frame The terrain in this frame
 */
void box_terrain_query_update(
    ecs_world_t *world,
    const box_terrain_frame_t *frame);

/** Lower the biome of a terrain into its palette, the rule nodes of its layer weights and the
 * ops of its stack, which the tiles of the terrain resolve in this frame (biome.c).
 *
 * @param world The world
 * @param frame The terrain in this frame, whose value.masks, rules, stack and palette are
 * written
 */
void box_terrain_biome_update(
    ecs_world_t *world,
    box_terrain_frame_t *frame);

/** What the rule images of a tile are made of (box_terrain_rule_graphs) */
typedef struct box_terrain_rule_desc_t {
    ecs_entity_t container; /**< Parent of the texture entities */
    const ecs_entity_t *fine; /**< Rule node of each image at the level of the tile */
    const ecs_entity_t *coarse; /**< Rule node of each image at the next coarser level */
    int32_t count;          /**< Rule images */
    int32_t resolution;     /**< Vertices along an edge of the tile */
    double size;            /**< Edge of the tile in meters */
    int32_t ix;             /**< Column of the tile in the grid of its level */
    int32_t iz;             /**< Row of the tile in the grid of its level */
    float priority;         /**< Priority of the graphs */
} box_terrain_rule_desc_t;

/** Make the TextureGraph of the rule images of a tile and of its coarse level: the rule nodes
 * of its level over its window grown by a cell and a texel, and those of the next coarser level
 * over its cells grown the same, at every second texel (biome.c).
 *
 * @param world The world
 * @param desc The rule images
 * @param shape The tile, whose rule_count, rules and coarse_rules are written
 */
void box_terrain_rule_graphs(
    ecs_world_t *world,
    const box_terrain_rule_desc_t *desc,
    TerrainTile *shape);

/** Delete the nodes of the biome of a terrain, as the terrain loses its Terrain (biome.c).
 *
 * @param world The world or a stage
 * @param e The terrain
 */
void box_terrain_biome_release(
    ecs_world_t *world,
    ecs_entity_t e);

/** An await of box.terrain.ready or box.terrain.scene_ready (query_script.c) */
typedef struct box_terrain_future_t {
    ecs_script_future_t *future;    /**< The future, NULL once the task is cancelled */
    ecs_vec_t *list;                /**< The awaits in flight that list it, NULL once freed */
} box_terrain_future_t;

/** Get the list of the awaits of scripts in flight, box_terrain_future_t* (query.c).
 *
 * @param world The world
 * @return The list, NULL before box.terrain is imported
 */
ecs_vec_t* box_terrain_query_futures(
    const ecs_world_t *world);

/** Get the spacing of the finest query tiles of a terrain (query.c).
 *
 * @param world The world
 * @param terrain The terrain entity
 * @return Meters between their texels, 0 before the terrain has query tiles
 */
double box_terrain_query_step(
    const ecs_world_t *world,
    ecs_entity_t terrain);

/** Watch a point for the calls of reactive scripts while it is not resident: ask for its tile
 * every frame until it is (query.c).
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
    double pad);

/** Register the script functions of the queries (query_script.c).
 *
 * @param world The world
 * @param module The module entity
 */
void box_terrain_query_script_import(
    ecs_world_t *world,
    ecs_entity_t module);

#endif
