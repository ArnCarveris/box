/**
 * @file terrain/modifier.h
 * @brief The height modifiers of the terrains: their stack, the final heights a window of the
 * heights reads, the sculpt tiles of the brushes and the windows an edit dirties.
 */

#ifndef BOX_TERRAIN_MODIFIER_H
#define BOX_TERRAIN_MODIFIER_H

#include "tiles.h"
#include "../texture/texture.h"

/** Height deltas of a tile of a sculpt */
#define BOX_TERRAIN_SCULPT_DELTAS (BOX_TERRAIN_SCULPT_TEXELS * BOX_TERRAIN_SCULPT_TEXELS)

/** Meters between the height deltas of a sculpt */
#define BOX_TERRAIN_SCULPT_SPACING \
    ((double)BOX_TERRAIN_SCULPT_SIZE / (double)BOX_TERRAIN_SCULPT_TEXELS)

/** Levels of the images of a sculpt, each with twice the spacing of the one before */
#define BOX_TERRAIN_SCULPT_LEVELS (BOX_TERRAIN_LEVELS + 4)

/** Images of a sculpt one window of the heights reads at most */
#define BOX_TERRAIN_SCULPT_NODES (16)

/** Samples of the ground below a path target at most */
#define BOX_TERRAIN_MODIFIER_PROBES (32)

/** A tile of the height deltas of a sculpt */
typedef struct box_terrain_sculpt_tile_t {
    int32_t x;              /**< Column of the tile */
    int32_t z;              /**< Row of the tile */
    float deltas[BOX_TERRAIN_SCULPT_DELTAS]; /**< Meters, rows from -z, columns from -x */
    bool dirty;             /**< Changed since its images were written */
    bool unsaved;           /**< Changed since it was loaded or saved */
} box_terrain_sculpt_tile_t;

/** An image of the deltas of a sculpt at a level: a tile of BOX_TERRAIN_SCULPT_SIZE * 2^level
 * meters with every 2^level-th delta, and the node that reads it */
typedef struct box_terrain_sculpt_image_t {
    ecs_entity_t texture;   /**< Texture entity with the TexturePixels of the deltas */
    ecs_entity_t node;      /**< The node that reads them (TerrainSculptNode) */
    bool dirty;             /**< A delta under it changed since its pixels were written */
} box_terrain_sculpt_image_t;

/** The tiles of the deltas of a sculpt and their images */
typedef struct box_terrain_sculpt_t {
    ecs_map_t tiles;        /**< Key of a tile to its box_terrain_sculpt_tile_t */
    ecs_map_t images[BOX_TERRAIN_SCULPT_LEVELS]; /**< Key of an image of each level to its
                             *   box_terrain_sculpt_image_t, made on first use */
    ecs_entity_t container; /**< Parent of the textures and nodes of the images */
    ecs_vec_t added;        /**< int32_t x and z of each tile added since the last update */
    bool dirty;             /**< A delta changed since the last update */
    int32_t serial;         /**< Bumped when a tile is added */
    char *folder;           /**< Folder the tiles were read from, NULL before they were */
} box_terrain_sculpt_t;

/** The tiles of a TerrainSculpt, on its entity, set by the engine */
typedef struct TerrainSculptTiles {
    box_terrain_sculpt_t *sculpt; /**< The tiles, NULL until the first one */
} TerrainSculptTiles;

/** Component id of TerrainSculptTiles */
extern ECS_COMPONENT_DECLARE(TerrainSculptTiles);

/** The node of a texture graph that reads an image of a sculpt: on DomainWorld the deltas of its
 * tile at the texel, bilinear between them, 0 outside the tile */
typedef struct TerrainSculptNode {
    ecs_entity_t texture;   /**< Texture entity of the image */
    float spacing;          /**< Meters between the deltas of the image */
    float range;            /**< Meters of the largest delta (BOX_TERRAIN_SCULPT_RANGE) */
    int32_t x;              /**< Column of the image in the grid of its level */
    int32_t z;              /**< Row of the image in the grid of its level */
    int32_t serial;         /**< Bumped when the pixels are written, so the graphs that read
                             *   them evaluate again and their copies follow */
    bool linear;            /**< Read the pixels as stored, always true */
} TerrainSculptNode;

/** Component id of TerrainSculptNode */
extern ECS_COMPONENT_DECLARE(TerrainSculptNode);

/** The node of a texture graph that reads the red of a texture spanning a rectangle on the
 * ground: on DomainWorld bilinear at the texel, the edge texels beyond the rectangle */
typedef struct TerrainStampNode {
    ecs_entity_t texture;   /**< Texture entity of the image */
    vec4 axes;              /**< u per meter along x and along z, then v per meter along x and z */
    double x;               /**< X of the middle of the rectangle in the frame of the terrain */
    double z;               /**< Z of the middle of the rectangle */
    bool linear;            /**< Read the pixels as stored, always true */
} TerrainStampNode;

/** Component id of TerrainStampNode */
extern ECS_COMPONENT_DECLARE(TerrainStampNode);

/** A step of the list of a TerrainModifiersNode: one vec4 of 32 bit words */
typedef struct box_terrain_step_word_t {
    uint32_t v[4];          /**< The words */
} box_terrain_step_word_t;

/** Steps a TerrainModifiersNode holds at most, in vec4 words */
#define BOX_TERRAIN_STEP_WORDS (BOX_TEXTURE_NODE_ARRAY_MAX)

/** The TerrainGateNode in the layout entity's TextureGraph tests ground slope and height at the
 * entity position. ModifierFlatten and ModifierAdd read the gate and have zero strength where it
 * fails. Ground targets sample height there. */
typedef struct TerrainAnchor {
    vec4 height;            /**< Least and greatest height, fade, and 1 when the range is used */
    vec4 slope;             /**< Least and greatest slope in degrees, fade, and 1 when used */
    float factor;           /**< Weight of what the layout knew of the condition */
    float random;           /**< Random value of the element in [0, 1), kept below the weight */
} TerrainAnchor;

/** Component id of TerrainAnchor */
extern ECS_COMPONENT_DECLARE(TerrainAnchor);

/** The node of a texture graph that reads the gate of an anchor: the center texel of its
 * texture, the height below the modifiers, 1 where the gate keeps, else 0, and the slope */
typedef struct TerrainAnchorNode {
    ecs_entity_t texture;   /**< Texture entity of the anchor */
    bool linear;            /**< Read the pixels as stored, always true */
} TerrainAnchorNode;

/** Component id of TerrainAnchorNode */
extern ECS_COMPONENT_DECLARE(TerrainAnchorNode);

/** The node of a texture graph that evaluates the gate of an anchor from the authored heights
 * around its point: the height of the center texel, whether the gate keeps and the slope */
typedef struct TerrainGateNode {
    ecs_entity_t texture;   /**< Texture entity of the 3 by 3 heights around the point */
    vec4 height;            /**< TerrainAnchor.height */
    vec4 slope;             /**< TerrainAnchor.slope */
    vec4 gate;              /**< Factor, random, meters between the texels, unused */
    bool linear;            /**< Read the pixels as stored, always true */
} TerrainGateNode;

/** Component id of TerrainGateNode */
extern ECS_COMPONENT_DECLARE(TerrainGateNode);

/** The node of a texture graph that changes the heights below it by a list of height modifiers
 * in order: one fixed node however many modifiers it applies, whose list is in its parameters */
typedef struct TerrainModifiersNode {
    ecs_entity_t height;    /**< Node of the heights below */
    ecs_entity_t source;    /**< Node the smooth, image or sculpt step of the list reads: the
                             *   blurred heights below, the image or the deltas; 0 for none */
    double x;               /**< X in the frame of the terrain the positions of the steps are
                             *   relative to */
    double z;               /**< Z the positions of the steps are relative to */
    ecs_vec_t steps;        /**< box_terrain_step_word_t, the words of each step */
} TerrainModifiersNode;

/** Component id of TerrainModifiersNode */
extern ECS_COMPONENT_DECLARE(TerrainModifiersNode);

/** The node of a texture graph that reads the final heights of a terrain from the texture they
 * were evaluated into: on DomainWorld bilinear at the texel, the edge texels beyond it */
typedef struct TerrainHeightsNode {
    ecs_entity_t texture;   /**< Texture entity of the heights, a GraphFloat TextureGraph */
    double x;               /**< X of the first texel of the texture */
    double z;               /**< Z of the first texel of the texture */
    vec2 extent;            /**< Meters from its first to its last texel along x and z */
    uint32_t serial[2];     /**< Key of the chain of the heights, so the graphs that read them
                             *   make a new image, and a new revision, whenever it changes */
    bool linear;            /**< Read the pixels as stored, always true */
} TerrainHeightsNode;

/** Component id of TerrainHeightsNode */
extern ECS_COMPONENT_DECLARE(TerrainHeightsNode);

/** Register the components of the nodes of the sculpt and stamp images, of the modifier lists
 * and of the final heights (modifier_nodes.c).
 *
 * @param world The world
 */
void box_terrain_nodes_import(
    ecs_world_t *world);

/** Register the node kinds of the sculpt and stamp images, of the modifier lists and of the final
 * heights, once the texture registry exists: the texture module imports box.terrain before it
 * makes the registry (modifier_nodes.c).
 *
 * @param world The world
 */
void box_terrain_node_kinds(
    ecs_world_t *world);

/** A sample of the ground below a modifier: a texture graph of its stack below the modifier
 * around a point, read back */
typedef struct box_terrain_probe_t {
    double x;               /**< X of the point in the frame of the terrain */
    double z;               /**< Z of the point */
    ecs_entity_t texture;   /**< Texture entity of the graph, 0 before it is made */
    struct box_terrain_chain_t *chain; /**< Chain it reads, NULL for the height node */
    uint64_t key;           /**< Key of that chain, 0 for the height node */
    int32_t revision;           /**< Revision of the sampled terrain */
    float value;            /**< Ground at the point, once read */
    bool known;             /**< value holds the ground of the current graph */
} box_terrain_probe_t;

/** The gate texture of an anchor: the authored heights around its point and the gate on them */
typedef struct box_terrain_anchor_t {
    ecs_entity_t entity;    /**< The TerrainAnchor entity, whose TextureGraph is the gate */
    double x;               /**< X of the point in the frame of the terrain */
    double z;               /**< Z of the point */
    struct box_terrain_chain_t *chain; /**< Chain of the authored stack it reads, NULL for none */
    uint64_t key;           /**< Key of that chain when its graphs were pointed at it */
    uint64_t gate;          /**< Hash of the TerrainAnchor its node was made with */
    ecs_entity_t heights;   /**< Texture entity of the heights around the point */
    ecs_entity_t node;      /**< The TerrainGateNode */
    bool seen;              /**< Found in this update */
} box_terrain_anchor_t;

/** A modifier of a terrain as its state keeps it */
typedef struct box_terrain_modifier_t {
    ecs_entity_t below;         /**< State of the modifiers beneath this one */
    bool local_edit;            /**< Whether the change is confined to path windows */
    bool level_profile;         /**< Whether all points have the same elevation */
    ecs_entity_t entity;    /**< The TerrainModifier entity */
    TerrainModifier value;  /**< Its TerrainModifier as last measured, without owned members */
    TexAreaDistance distance; /**< Its shape in the frame of the terrain, points owned */
    double core[4];         /**< Least x and z and greatest x and z of its shape and band */
    double bounds[4];       /**< Rectangle its effect reaches at the coarsest spacing */
    float falloff;          /**< Falloff, at least BOX_TERRAIN_MODIFIER_FALLOFF */
    float grow;             /**< Meters beyond core and falloff its effect reaches: edge noise and
                             *   bank */
    float reach;            /**< Meters it reads the heights below beyond its window: the radius
                             *   of a ModifierSmooth */
    float target;           /**< Target of TargetFixed and TargetGround without height */
    ecs_vec_t line;         /**< vec3 x, z and world y less that of the terrain of each point
                             *   of the line of a path target */
    ecs_vec_t profile;      /**< vec3 x, z and target with height of each point of the line of a
                             *   path target */
    ecs_vec_t probes;       /**< box_terrain_probe_t, the samples of a target of the ground */
    ecs_vec_t samples;      /**< float, the target at each probe without height */
    bool texture;           /**< The source of a ModifierImage is a texture entity */
    bool source;            /**< The source of a ModifierImage is alive */
    bool shaped;            /**< It has a shape, or tiles of a sculpt */
    bool resolved;          /**< Its target is known */
    bool drawn;             /**< It changes heights: shaped, resolved, with an effect */
    bool emitted;           /**< Emitted by a layout above the authored stack */
    ecs_entity_t anchor;    /**< TerrainAnchor entity its step reads, 0 for none */
    struct box_terrain_sculpt_t *sculpt; /**< The tiles of a ModifierSculpt, NULL for none */
    int32_t sculpt_serial;  /**< box_terrain_sculpt_t.serial its bounds are of */
    uint64_t inputs;        /**< Hash of what it was measured from */
    uint64_t version;       /**< Hash of what the nodes of its steps are made from */
    uint64_t state;         /**< Hash of its version, bounds and drawing */
    double last[4];         /**< Bounds when its state was last taken */
    bool last_drawn;        /**< It drew when its state was last taken */
    uint64_t status;        /**< Hash of the TerrainModifierStatus last written */
} box_terrain_modifier_t;

/** The final heights of a window: the modifiers of the stack that reach it evaluated over the
 * height node into a texture once, and the node every graph of the window reads them through,
 * so no graph but that of the texture holds a step of a modifier */
typedef struct box_terrain_chain_t {
    bool direct;                /**< Whether to evaluate directly in the output graph */
    double reach;               /**< Extra sampling radius of the chain */
    uint64_t key;           /**< Hash of the modifiers, what their steps are made from and the
                             *   window */
    ecs_entity_t container; /**< Parent of its texture, its heights node and its nodes */
    ecs_vec_t nodes;            /**< Reusable texture nodes */
    int32_t used;               /**< Number of nodes in use */
    ecs_entity_t texture;   /**< Texture of the final heights over its window, GraphFloat */
    ecs_entity_t output;    /**< Node that reads them (TerrainHeightsNode) */
    int32_t count;          /**< Modifiers of its steps */
    ecs_entity_t modifiers[BOX_TERRAIN_TILE_MODIFIERS]; /**< The modifiers, bottom first */
} box_terrain_chain_t;

/** The window of a chain: where its modifiers are found and the texture of its final heights */
typedef struct box_terrain_chain_desc_t {
    bool tile, single_use;      /**< Tile output and single consumer flags */
    double rect[4];         /**< Least x and z and greatest x and z the modifiers are found for */
    double spacing;         /**< Meters between the texels that read the heights */
    int32_t below;          /**< Modifiers of the stack to take from the bottom, -1 for all */
    double origin[2];       /**< X and z of the first texel of the texture */
    int32_t width;          /**< Texels of the texture along x */
    int32_t height;         /**< Texels of the texture along z */
    double step[2];         /**< Meters between its texels along x and z */
    float priority;         /**< Priority of its graph (TextureGraph.priority) */
} box_terrain_chain_desc_t;

/** Range of an edited path and its area of influence */
typedef struct box_terrain_path_region_t {
    int32_t first;              /**< First segment */
    int32_t end;                /**< Exclusive end of the range */
    double margin;              /**< Additional width around the path */
    double falloff;             /**< Width of the falloff region */
} box_terrain_path_region_t;

/** The modifiers of a terrain */
typedef struct box_terrain_modifiers_t {
    ecs_entity_t terrain;   /**< The terrain */
    ecs_entity_t height;    /**< Height node the chains start from */
    ecs_entity_t container; /**< Parent of the containers of the chains and of the probes */
    double local[3];        /**< Position of the terrain */
    double spacing;         /**< Coarsest spacing of a window of the heights */
    ecs_vec_t list;         /**< box_terrain_modifier_t*, bottom of the stack first */
    ecs_vec_t sources;      /**< The modifiers found in this frame with their keys */
    ecs_vec_t path_regions;     /**< Regions affected by local path edits */
    ecs_vec_t dirty;        /**< double[4] per rectangle the last update dirtied */
    ecs_vec_t emitted;      /**< ecs_entity_t, modifiers a layout emitted, in their order */
    ecs_map_t chains;       /**< Address of a chain to its box_terrain_chain_t */
    ecs_map_t anchors;      /**< TerrainAnchor entity to its box_terrain_anchor_t */
    int32_t updates;        /**< Updates that went over the modifiers */
    int32_t probing;        /**< Shaped modifiers whose samples of the ground are not all read
                             *   since the stack below them last changed */
} box_terrain_modifiers_t;

/** The modifiers of a terrain, on the terrain entity, set by the engine */
typedef struct TerrainModifiers {
    box_terrain_modifiers_t *mods; /**< The modifiers, NULL before the terrain has one */
} TerrainModifiers;

/** Component id of TerrainModifiers */
extern ECS_COMPONENT_DECLARE(TerrainModifiers);

/** Get the modifiers of a terrain (modifier.c).
 *
 * @param world The world
 * @param terrain The terrain entity
 * @return The modifiers, NULL without any
 */
box_terrain_modifiers_t* box_terrain_modifiers_get(
    const ecs_world_t *world,
    ecs_entity_t terrain);

/** Get how many modifiers of a terrain are authored: those below the ones a layout emitted
 * (modifier.c).
 *
 * @param mods The modifiers, NULL for none
 * @return The authored modifiers, the bottom of the stack
 */
int32_t box_terrain_modifiers_authored(
    const box_terrain_modifiers_t *mods);

/** Update the modifiers of a terrain: their stack, shapes, targets and bounds, the rectangles
 * their changes dirty and the images of their sculpts (modifier.c).
 *
 * @param world The world
 * @param frame The terrain in this frame
 */
void box_terrain_modifiers_update(
    ecs_world_t *world,
    const box_terrain_frame_t *frame);

/** Check whether a rectangle touches one the last update of the modifiers of a terrain dirtied
 * (modifier.c).
 *
 * @param mods The modifiers, NULL for none
 * @param window Least x and z and greatest x and z
 * @return Whether it does
 */
bool box_terrain_modifiers_touch(
    const box_terrain_modifiers_t *mods,
    const double window[4]);

/** Test whether a modifier can influence the sampled window.
 *
 * @param mods Terrain modifiers
 * @param window Bounds of the sampling window
 * @param spacing Distance between terrain samples
 * @return Whether an edit overlaps
 */
bool box_terrain_modifiers_touch_at(
    const box_terrain_modifiers_t *mods,
    const double window[4],
    double spacing);

/** Bring a chain up to date with the modifiers that reach its window: made when one does,
 * its nodes made again when they changed, given back when none does (modifier_chain.c).
 *
 * @param world The world
 * @param mods The modifiers
 * @param chain The chain, NULL for none, receives the chain or NULL
 * @param desc The window
 * @return Whether the chain was made or given back, so its readers point at it again
 */
bool box_terrain_chain_update(
    ecs_world_t *world,
    box_terrain_modifiers_t *mods,
    box_terrain_chain_t **chain,
    const box_terrain_chain_desc_t *desc);

/** Give back a chain, deleting its texture and nodes (modifier_chain.c).
 *
 * @param world The world or a stage
 * @param mods The modifiers, NULL when they are gone
 * @param chain The chain, NULL for none
 */
void box_terrain_chain_release(
    ecs_world_t *world,
    box_terrain_modifiers_t *mods,
    box_terrain_chain_t *chain);

/** Get the node a chain reads its final heights through (modifier_chain.c).
 *
 * @param mods The modifiers
 * @param chain The chain, NULL for the height node of the terrain
 * @return The node
 */
ecs_entity_t box_terrain_chain_output(
    const box_terrain_modifiers_t *mods,
    const box_terrain_chain_t *chain);

/** Point a texture graph at the heights of a chain: its output when it is the height node, else
 * the height node read as the chain (modifier_chain.c).
 *
 * @param world The world
 * @param texture The texture entity, 0 for none
 * @param height Height node of the terrain
 * @param chain Output of the chain, 0 for the height node
 */
void box_terrain_graph_heights(
    ecs_world_t *world,
    ecs_entity_t texture,
    ecs_entity_t height,
    ecs_entity_t chain);

/** Make the chains of a drawn tile and point its graphs at them (modifier_chain.c).
 *
 * @param world The world
 * @param tiles The tiles of the terrain
 * @param t The tile, with its graphs
 */
void box_terrain_tile_chain(
    ecs_world_t *world,
    box_terrain_tiles_t *tiles,
    box_terrain_tile_t *t);

/** Make the chains of a drawn tile again when its window touches a rectangle an edit of a
 * modifier dirtied (modifier_chain.c).
 *
 * @param world The world
 * @param tiles The tiles of the terrain
 * @param t The tile
 * @param submit Whether to submit pending changes in this pass
 * @return Whether its chains changed
 */
bool box_terrain_tile_rechain(
    ecs_world_t *world,
    box_terrain_tiles_t *tiles,
    box_terrain_tile_t *t,
    bool submit);

/** Point the graphs of a drawn tile at the chains it has, after its rule images were made
 * again (modifier_chain.c).
 *
 * @param world The world
 * @param tiles The tiles of the terrain
 * @param t The tile
 */
void box_terrain_tile_repoint(
    ecs_world_t *world,
    box_terrain_tiles_t *tiles,
    box_terrain_tile_t *t);

/** Give back the chains of a drawn tile (modifier_chain.c).
 *
 * @param world The world or a stage
 * @param tiles The tiles of the terrain
 * @param t The tile
 */
void box_terrain_tile_unchain(
    ecs_world_t *world,
    box_terrain_tiles_t *tiles,
    box_terrain_tile_t *t);

/** Make the chain of a query tile and point its graphs at it (modifier_chain.c).
 *
 * @param world The world
 * @param terrain The terrain entity
 * @param height Height node of the terrain
 * @param t The query tile, with its graphs
 */
void box_terrain_query_chain(
    ecs_world_t *world,
    ecs_entity_t terrain,
    ecs_entity_t height,
    box_terrain_query_tile_t *t);

/** Make the chains of the query tiles of a terrain again whose windows touch a rectangle an edit
 * of a modifier dirtied (modifier_chain.c).
 *
 * @param world The world
 * @param terrain The terrain entity
 * @param height Height node of the terrain
 * @param set The query tiles
 * @param budget Maximum number of tiles to update
 * @param deadline Time limit in nanoseconds, 0 for no deadline
 * @param cursor Index at which to resume the scan
 * @param pending Receives whether any edits remain
 */
void box_terrain_query_rechain(
    ecs_world_t *world,
    ecs_entity_t terrain,
    ecs_entity_t height,
    box_terrain_tileset_t *set,
    int32_t budget,
    uint64_t deadline,
    int32_t *cursor,
    bool *pending);

/** Give back the chain of a query tile (modifier_chain.c).
 *
 * @param world The world or a stage
 * @param terrain The terrain entity
 * @param t The query tile
 */
void box_terrain_query_unchain(
    ecs_world_t *world,
    ecs_entity_t terrain,
    box_terrain_query_tile_t *t);

/** Get the level of the images of a sculpt that a window of a spacing reads (sculpt.c).
 *
 * @param spacing Meters between the texels of the window
 * @return The level
 */
int32_t box_terrain_sculpt_level(
    double spacing);

/** Get the nodes of the images of a sculpt at a level that a rectangle touches, made on first
 * use (sculpt.c).
 *
 * @param world The world
 * @param sculpt The sculpt
 * @param level The level
 * @param rect Least x and z and greatest x and z in the frame of the terrain
 * @param out Receives the nodes
 * @param keys Receives the key of the image of each node
 * @return Nodes, at most BOX_TERRAIN_SCULPT_NODES
 */
int32_t box_terrain_sculpt_nodes(
    ecs_world_t *world,
    box_terrain_sculpt_t *sculpt,
    int32_t level,
    const double rect[4],
    ecs_entity_t *out,
    uint64_t *keys);

/** Get the bounds of the tiles of a sculpt (sculpt.c).
 *
 * @param sculpt The sculpt, NULL for none
 * @param out Receives the least x and z and greatest x and z in the frame of the terrain
 * @return Whether it has a tile
 */
bool box_terrain_sculpt_bounds(
    const box_terrain_sculpt_t *sculpt,
    double out[4]);

/** Write the images of the tiles of a sculpt that changed, and take the rectangles of the tiles
 * added since the last call (sculpt.c).
 *
 * @param world The world
 * @param sculpt The sculpt
 * @param scene Scene of the terrain, the parent of the images
 * @param dirty Receives double[4] per tile added
 */
void box_terrain_sculpt_flush(
    ecs_world_t *world,
    box_terrain_sculpt_t *sculpt,
    ecs_entity_t scene,
    ecs_vec_t *dirty);

/** Get the tiles of the sculpt of an entity (sculpt.c).
 *
 * @param world The world
 * @param e The entity with TerrainSculpt
 * @return The tiles, NULL without any
 */
box_terrain_sculpt_t* box_terrain_sculpt_get(
    const ecs_world_t *world,
    ecs_entity_t e);

/** Register TerrainSculpt, the sculpt node kind, the hooks of the tiles and the script functions
 * of the brushes (sculpt.c).
 *
 * @param world The world
 */
void box_terrain_sculpt_import(
    ecs_world_t *world);

/** Register TerrainModifier, its status and the state of the modifiers (modifier.c).
 *
 * @param world The world
 */
void box_terrain_modifier_import(
    ecs_world_t *world);

/** Delete the nodes of the modifiers of a terrain, as the terrain loses its Terrain
 * (modifier.c).
 *
 * @param world The world or a stage
 * @param e The terrain
 */
void box_terrain_modifiers_release(
    ecs_world_t *world,
    ecs_entity_t e);

/** Put modifiers a layout emitted on top of the authored stack of a terrain, in their order; a
 * target of the ground of each reads the authored stack below them (modifier.c).
 *
 * @param world The world
 * @param terrain The terrain entity
 * @param modifiers The TerrainModifier entities
 * @param count Entities
 */
void box_terrain_modifiers_emit(
    ecs_world_t *world,
    ecs_entity_t terrain,
    const ecs_entity_t *modifiers,
    int32_t count);

/** Get the rectangles the last update of the modifiers of a terrain dirtied, the bounds before
 * and after of each modifier that changed, was added or removed, and of each sculpt tile added
 * (modifier.c).
 *
 * @param world The world
 * @param terrain The terrain entity
 * @param count Receives the number of rectangles
 * @return The rectangles, NULL without any
 */
const double* box_terrain_modifier_dirty(
    const ecs_world_t *world,
    ecs_entity_t terrain,
    int32_t *count);

/** Get the rectangle that the chains of a drawn tile read the heights over: its rule window grown
 * by the reach of the nodes that read them (modifier_chain.c).
 *
 * @param s The settings of the tiles
 * @param level Level of the tile
 * @param ix Column of the tile
 * @param iz Row of the tile
 * @param out Receives the least x and z and greatest x and z
 */
void box_terrain_tile_reach(
    const box_terrain_settings_t *s,
    int32_t level,
    int32_t ix,
    int32_t iz,
    double out[4]);

#endif
