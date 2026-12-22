/**
 * @file terrain/tiles.h
 * @brief The state of the drawn tiles of the terrains, shared by tiles.c and tile_rules.c.
 */

#ifndef BOX_TERRAIN_TILES_H
#define BOX_TERRAIN_TILES_H

#include "tileset.h"

/** Reach of the TexBlur of the masks of a level above 0 in cells of the level: three standard
 * deviations, so a standard deviation of half a cell */
#define BOX_TERRAIN_MASK_BLUR (1.5)

/** The values of a Terrain with its defaults and limits applied */
typedef struct box_terrain_settings_t {
    ecs_entity_t height;    /**< Height node */
    ecs_entity_t masks;     /**< Masks node, 0 for none */
    double tile_size;       /**< Edge of a tile of level 0 */
    double lod_distance;    /**< Range of level 0 */
    double extent_z;            /**< Half extent of the terrain along Z */
    double extent;          /**< Half size, 0 unbounded */
    float min_height;       /**< Bottom of the bounds */
    float max_height;       /**< Top of the bounds */
    int32_t resolution;     /**< Vertices per edge, odd */
    int32_t levels;         /**< Levels of detail */
    int32_t budget;         /**< Tiles made per frame */
    int32_t rule_count;     /**< Rule nodes of the palette of the biome, 0 without a palette */
    ecs_entity_t rules[BOX_TERRAIN_RULES]; /**< The rule nodes, 0 past rule_count */
} box_terrain_settings_t;

/** The heights of the grid around a focus that give its clearance (box_terrain_clearance) */
typedef struct box_terrain_grid_t {
    int32_t x0;             /**< Column of the first sample */
    int32_t z0;             /**< Row of the first sample */
    double step;            /**< Meters between the samples */
    double lo;              /**< Lowest height known, above hi when none is */
    double hi;              /**< Highest height known */
    uint64_t revision;      /**< box_terrain_revision the heights were read at */
    bool valid;             /**< The other members are set */
} box_terrain_grid_t;

struct box_terrain_ctx_t;

/** The tiles of a terrain */
typedef struct box_terrain_tiles_t {
    box_terrain_tileset_t set; /**< The tiles, box_terrain_tile_t; its container is the parent of
                             *   their texture entities and of the filters */
    ecs_entity_t entity;    /**< The terrain */
    struct box_terrain_ctx_t *ctx; /**< The state of box.terrain */
    ecs_entity_t filters[BOX_TERRAIN_LEVELS + 1]; /**< TexBlur node of the masks of each level
                             *   above 0, children of the container, 0 until made */
    ecs_entity_t rule_filters[BOX_TERRAIN_LEVELS + 1][BOX_TERRAIN_RULES]; /**< TexBlur node of
                             *   each rule node of each level above 0, 0 until made */
    box_terrain_settings_t settings; /**< Settings the tiles were made with */
    int32_t edit_cursor;        /**< Resume index for pending edits */
    bool edit_pending;          /**< Whether tiles still need edits */
    bool made;              /**< settings holds the settings of the tiles */
    double foci[BOX_TERRAIN_FOCI][3]; /**< Foci the tiles are selected for and morph around, x
                             *   and z in the frame of the terrain and the clearance of the
                             *   focus above or below the terrain around it */
    int32_t focus_count;    /**< Foci in foci */
    double placed[3];       /**< Position of the terrain the tiles were placed for */
    bool positioned;        /**< placed holds a position */
    bool palette;           /**< The tiles were written with the palette of a biome */
    bool resolver;          /**< The renderer resolves the control of the tiles */
    uint32_t stack;         /**< TerrainPalette.stack the tiles were written with */
    int32_t created;        /**< Tiles made */
    int32_t dropped;        /**< Tiles deleted */
    ecs_vec_t nodes;        /**< box_terrain_node_t, the nodes the foci want, nearest first */
    ecs_map_t roots;        /**< Keys of the root nodes the foci select */
    bool selected;          /**< nodes and roots are those of the settings and foci */
    double seen[BOX_TERRAIN_FOCI][3]; /**< Foci of the last frame as they are, x, z and y in the
                             *   frame of the terrain */
    int32_t seen_count;     /**< Foci in seen, -1 before the first frame */
    box_terrain_grid_t grids[BOX_TERRAIN_FOCI]; /**< Heights around each focus */
    double radius;          /**< Terrain.query_radius the clearances were measured with */
    bool query_only;        /**< Terrain.query_only of the last frame */
    uint64_t revision;      /**< box_terrain_revision of the last frame */
    bool dirty;             /**< The status of a texture of a tile was set since the last update */
    bool stale;             /**< The tiles were dropped or moved to another container since
                             *   the last update, which goes over them however little changed */
    bool active;            /**< The last update changed a tile, so the next one may too */
    int32_t updates;        /**< Updates that went over the tiles */
    int32_t selects;        /**< Selections of the nodes the foci want */
    int32_t version;        /**< Bumped when the record, the position or the drawing of a tile
                             *   changed, or a tile was dropped */
    uint32_t retain;        /**< Levels whose tiles stay resident under finer ones, a bit each */
    double reach[BOX_TERRAIN_LEVELS]; /**< Meters along the ground from a focus within which the
                             *   tiles of a retained level are resident wherever finer or coarser
                             *   tiles draw, 0 for the window of the level */
} box_terrain_tiles_t;

/** State of box.terrain in a world */
typedef struct box_terrain_ctx_t {
    uint64_t start;             /**< Start of the update in nanoseconds */
    double main_left;           /**< Remaining main thread budget in milliseconds */
    bool spread;                /**< Whether to spread work across frames */
    int32_t first;              /**< First terrain to visit on this update */
    struct box_textures_t *registry; /**< Registry of texture graphs */
    box_terrain_work_t work;    /**< Counters and times for this frame */
    ecs_vec_t free_slots;   /**< int32_t, slots of the heights given back */
    int32_t next_slot;      /**< Slot after the highest one taken */
    ecs_map_t textures;         /**< Map of texture entities to their tiles */
    ecs_vec_t frames;       /**< box_terrain_frame_t, the terrains to update this frame */
    ecs_entity_t module;    /**< The box.terrain module */
    ecs_entity_t texture_observer; /**< The TextureStatus observer, made with the first terrain */
    bool kinds;             /**< The node kinds of the modifiers are registered */
    box_terrain_watch_t watch; /**< What the modifiers and the biomes of the terrains read */
    bool busy;              /**< Their last update changed something, so the next one runs */
    int32_t derived;        /**< Updates of the modifiers and biomes since the start */
} box_terrain_ctx_t;

/** Prepare the material rules used by terrain tiles.
 *
 * @param world The world
 * @param tiles Terrain tile set
 * @param areas Painted areas
 */
void box_terrain_prepare_rules(
    ecs_world_t *world,
    box_terrain_tiles_t *tiles,
    box_terrain_areas_t *areas);

/** Track the first frame a tile waits for an edit.
 *
 * @param tiles Terrain tile set
 * @param t Terrain tile
 */
static inline void box_terrain_track_edit(
    box_terrain_tiles_t *tiles,
    box_terrain_tile_t *t)
{
    box_terrain_work_t *w = &tiles->ctx->work;
    if (t->requested_at != w->generation) {
        w->requests ++;
        w->superseded += t->queued_at != 0;
        t->requested_at = w->generation;
        if (!t->queued_at) {
            t->queued_at = w->generation;
        }
    }
}

/** Get the edge of a tile of a level.
 *
 * @param s The settings
 * @param level The level
 * @return Meters
 */
double box_terrain_size(
    const box_terrain_settings_t *s,
    int32_t level);

/** Get the range of a level: a tile of the level splits into finer tiles while a focus is closer
 * than the range of the finer level.
 *
 * @param s The settings
 * @param level The level
 * @return Meters
 */
double box_terrain_range(
    const box_terrain_settings_t *s,
    int32_t level);

/** Get the distance of a focus from the center of a tile of a level where its morph into the
 * grid of the next coarser level starts; it ends at the range of the level.
 *
 * @param s The settings
 * @param level The level
 * @return Meters
 */
double box_terrain_morph(
    const box_terrain_settings_t *s,
    int32_t level);

/** Get the node the tiles of a level read a node of the terrain from: the node at level 0, else
 * a TexBlur of it of about a texel of the level, made under the container on first use.
 *
 * @param world The world
 * @param tiles The tiles of the terrain, with their settings
 * @param level The level
 * @param input The node, 0 for none
 * @param filter The TexBlur of the level, 0 until made
 * @param parent Parent of the TexBlur when it is made, 0 for none
 * @return The node, 0 without an input
 */
ecs_entity_t box_terrain_blur(
    ecs_world_t *world,
    box_terrain_tiles_t *tiles,
    int32_t level,
    ecs_entity_t input,
    ecs_entity_t *filter,
    ecs_entity_t parent);

/** Make the TextureGraph of the rough heights and of the coarse masks of a tile over the window
 * of its heights at every second texel, as the next coarser level has them (tile_rules.c).
 *
 * @param world The world
 * @param tiles The tiles of the terrain
 * @param t The tile, with the graph of its heights
 * @param priority Priority of the graphs
 */
void box_terrain_tile_coarse(
    ecs_world_t *world,
    box_terrain_tiles_t *tiles,
    box_terrain_tile_t *t,
    float priority);

/** Give the lean tiles the foci want to draw as themselves what drawing reads, after which they
 * wait until it is computed (tile_rules.c).
 *
 * @param world The world
 * @param tiles The tiles of the terrain, wanted by the foci of this update
 */
void box_terrain_tiles_fatten(
    ecs_world_t *world,
    box_terrain_tiles_t *tiles);

/** Register the textures of a tile with the tiles of its terrain (tiles.c).
 *
 * @param tiles The tiles of the terrain
 * @param t The tile
 */
void box_terrain_tile_own(
    box_terrain_tiles_t *tiles,
    box_terrain_tile_t *t);

/** Compose the stack of a tile (box_terrain_tile_compose) and make the TextureGraph of the rule
 * images of it and of its coarse level, keeping the graphs it has when they read the same nodes.
 *
 * @param world The world
 * @param tiles The tiles of the terrain
 * @param t The tile, with its level and place
 * @param priority Priority of the graphs
 * @return Whether its stack or rule images changed
 */
bool box_terrain_tile_rules(
    ecs_world_t *world,
    box_terrain_tiles_t *tiles,
    box_terrain_tile_t *t,
    float priority);

/** Compose the stack of a tile again when its palette changed or its rule window touches a
 * rectangle an edit of an area dirtied.
 *
 * @param world The world
 * @param tiles The tiles of the terrain
 * @param t The tile
 * @param palette The palette of the terrain, NULL for none
 * @param repalette The palette or the ops of the biome changed
 * @param edited An edit of an area dirtied rectangles
 * @param submit Whether to submit pending changes in this pass
 * @return Whether the stack or the rule images of the tile changed
 */
bool box_terrain_tile_restack(
    ecs_world_t *world,
    box_terrain_tiles_t *tiles,
    box_terrain_tile_t *t,
    const TerrainPalette *palette,
    bool repalette,
    bool edited,
    bool submit);

/** Get the tiles of a terrain (tiles.c).
 *
 * @param world The world
 * @param terrain The terrain entity
 * @return The tiles, NULL before its first update
 */
box_terrain_tiles_t* box_terrain_tiles_get(
    const ecs_world_t *world,
    ecs_entity_t terrain);

/** Check whether the modifiers or the areas of a terrain changed something in their update, so
 * that the next update runs too (watch.c).
 *
 * @param world The world
 * @param e The terrain
 * @return Whether they did
 */
bool box_terrain_derived_busy(
    const ecs_world_t *world,
    ecs_entity_t e);

/** Take the palette of a terrain whose biome did not change into its frame, as
 * box_terrain_biome_update writes it (watch.c).
 *
 * @param world The world
 * @param f The terrain in this frame
 */
void box_terrain_biome_kept(
    const ecs_world_t *world,
    box_terrain_frame_t *f);

/** Select quadtree nodes around the current terrain foci.
 *
 * @param tiles Terrain tile set
 * @param s Terrain settings
 * @param foci Positions of the terrain foci
 * @param count Number of terrain foci
 */
void box_terrain_select(
    box_terrain_tiles_t *tiles,
    const box_terrain_settings_t *s,
    const double foci[][3],
    int32_t count);

#endif
