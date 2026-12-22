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
    bool retained;          /**< Kept resident under its finer nodes, not drawn as itself */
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
    uint64_t deadline;          /**< Deadline for submitting work in nanoseconds, 0 for none */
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
 * @param frame The terrain in this frame, whose rules, stack and palette are written
 */
void box_terrain_biome_update(
    ecs_world_t *world,
    box_terrain_frame_t *frame);

/** The nodes a lowering shares between the layers of a biome */
typedef struct box_terrain_lowering_t {
    ecs_world_t *world;     /**< The world */
    ecs_entity_t parent;    /**< Parent of the nodes made */
    ecs_entity_t height;    /**< Height node of the terrain */
    ecs_entity_t slope;     /**< TexSlope of the height, 0 until a layer needs it */
    ecs_entity_t ridges;    /**< Curvature of the height positive on ridges, 0 until needed */
    ecs_entity_t edge;      /**< Meters inside the edge of the area of the biome, 0 for none */
} box_terrain_lowering_t;

/** Make a node of a lowering (biome.c).
 *
 * @param l The lowering
 * @return The node entity
 */
ecs_entity_t box_terrain_lower_node(
    box_terrain_lowering_t *l);

/** Multiply two optional scalar nodes of a lowering (biome.c).
 *
 * @param l The lowering
 * @param a A node, 0 for 1
 * @param b A node, 0 for 1
 * @return Their product, 0 for 1
 */
ecs_entity_t box_terrain_lower_product(
    box_terrain_lowering_t *l,
    ecs_entity_t a,
    ecs_entity_t b);

/** Check whether a range of a layer is set (biome.c).
 *
 * @param r The range
 * @return Whether one of its values is not 0
 */
bool box_terrain_range_set(
    const BiomeRange *r);

/** Lower the weight of a layer: the product of its weight node, its ranges, its noise and its
 * amount (biome.c).
 *
 * @param l The lowering
 * @param layer The layer
 * @return Output node of the layer weight
 */
ecs_entity_t box_terrain_lower_layer(
    box_terrain_lowering_t *l,
    const BiomeLayer *layer);

/** Register the terrain weight texture node.
 *
 * @param world The world
 */
void box_terrain_weight_node_kind(
    ecs_world_t *world);

/** Hash what the nodes of a biome are lowered from: the height node and every field of the
 * layers drawn (biome.c).
 *
 * @param height Height node of the terrain
 * @param layers The layers
 * @param count Layers
 * @return The hash
 */
uint64_t box_terrain_biome_hash(
    ecs_entity_t height,
    const BiomeLayer *layers,
    int32_t count);

/** An area of a terrain as its palette keeps it (area.c) */
typedef struct box_terrain_area_t {
    ecs_entity_t opacity;       /**< Opacity of the area layer */
    uint64_t layout;            /**< Hash of the area layout */
    ecs_vec_t segments;         /**< Segments of the path used to find local edits */
    ecs_entity_t entity;    /**< The TerrainArea entity */
    ecs_entity_t container; /**< Parent of its nodes, a child of the palette container */
    ecs_entity_t lowered;   /**< Parent of the nodes of its coverage and layers, made again when
                             *   they change */
    ecs_entity_t distance;  /**< The TexAreaDistance of its shape, kept while it exists */
    ecs_entity_t outputs[BOX_TERRAIN_STACK_IMAGES]; /**< Vector node of its coverage and the
                             *   weights of its layers, four each, kept while it exists */
    ecs_entity_t filters[BOX_TERRAIN_LEVELS + 1][BOX_TERRAIN_STACK_IMAGES]; /**< TexBlur node of
                             *   each output of each level above 0, 0 until made */
    int32_t images;         /**< Outputs in use */
    uint32_t ops[BOX_TERRAIN_AREA_LAYERS + 1]; /**< Ops of its layers then its composite, inputs
                             *   from its first image */
    int32_t count;          /**< Ops */
    uint32_t keep[2];       /**< Slices that show through its gaps, a bit each */
    uint32_t top;           /**< Highest slice its ops name */
    double bounds[4];       /**< Least x and z and greatest x and z it covers in the frame of the
                             *   terrain */
    bool drawn;             /**< It has a shape and a biome with a layer, so it draws */
    uint64_t inputs;        /**< Hash of what it was measured from */
    uint64_t lowering;      /**< Hash of what its nodes were lowered from */
    uint64_t state;         /**< Hash of its ops, bounds and place in the stack */
    bool seen;              /**< The update that runs found it */
} box_terrain_area_t;

/** The areas of a terrain, in its palette (area.c) */
typedef struct box_terrain_areas_t {
    bool prepare;               /**< Whether to prepare changed material rules */
    bool removed;               /**< Whether an area was removed in this update */
    ecs_vec_t list;         /**< box_terrain_area_t*, bottom of the stack first */
    ecs_vec_t dirty;        /**< double[4] per rectangle the last update dirtied */
    ecs_vec_t sources;      /**< The areas found in this frame with their keys, in stack order
                             *   (box_terrain_area_src_t of area.c) */
    uint64_t reported;      /**< Hash of the problems last reported */
} box_terrain_areas_t;

/** Find the areas of a terrain in stack order and get the materials of their biomes, to give them
 * slices of its palette with those of its biome (area.c).
 *
 * @param world The world
 * @param p The palette, whose areas are made when the world has a TerrainArea
 * @param terrain The terrain
 * @param out Receives the materials not in it yet
 * @param count Materials in out, updated
 * @param max Materials out holds
 */
void box_terrain_areas_materials(
    const ecs_world_t *world,
    TerrainPalette *p,
    ecs_entity_t terrain,
    ecs_entity_t *out,
    int32_t *count,
    int32_t max);

/** Update the areas of a terrain after its palette: their stack order, the nodes of their
 * coverage and layers, their ops, and the rectangles their changes dirty (area.c).
 *
 * @param world The world
 * @param frame The terrain in this frame
 * @param p The palette, with its slices and container
 */
void box_terrain_areas_update(
    ecs_world_t *world,
    const box_terrain_frame_t *frame,
    TerrainPalette *p);

/** Compose the stack of a tile: the ops of the biome of the terrain, then those of the areas whose
 * bounds touch its window (area.c).
 *
 * @param p The palette
 * @param window Least x and z and greatest x and z of the window of the rules of the tile
 * @param stack Receives the stack
 * @param areas Receives the areas, bottom first
 * @return Areas in areas
 */
int32_t box_terrain_tile_compose(
    const TerrainPalette *p,
    const double window[4],
    box_terrain_stack_t *stack,
    box_terrain_area_t **areas);

/** Check whether a rectangle touches one the last update of the areas dirtied (area.c).
 *
 * @param p The palette
 * @param window Least x and z and greatest x and z
 * @return Whether it does
 */
bool box_terrain_areas_touch(
    const TerrainPalette *p,
    const double window[4]);

/** The tiles of the masks of a TerrainPaint and the image of them (paint.c) */
typedef struct box_terrain_paint_t box_terrain_paint_t;

/** Get the tiles of the paint of an entity (paint.c).
 *
 * @param world The world
 * @param e The entity, 0 for none
 * @return The tiles, NULL when it has no TerrainPaint or no tiles yet
 */
box_terrain_paint_t* box_terrain_paint_get(
    const ecs_world_t *world,
    ecs_entity_t e);

/** Get the bounds of the tiles of a paint (paint.c).
 *
 * @param paint The paint, NULL for none
 * @param out Receives the least x and z and greatest x and z in the frame of the terrain
 * @return Whether it has a tile
 */
bool box_terrain_paint_bounds(
    const box_terrain_paint_t *paint,
    double out[4]);

/** Write the image of a paint when its tiles changed, made on first use, and take the rectangles
 * the strokes changed since the last call (paint.c).
 *
 * @param world The world
 * @param paint The paint
 * @param scene Scene of the terrain, the parent of the image
 * @param dirty Receives double[4] per rectangle, may be NULL
 * @return The node that reads the image (TexVector, a mask per channel)
 */
ecs_entity_t box_terrain_paint_flush(
    ecs_world_t *world,
    box_terrain_paint_t *paint,
    ecs_entity_t scene,
    ecs_vec_t *dirty);

/** Register TerrainPaint, the hooks of its tiles and its script functions (paint.c).
 *
 * @param world The world
 */
void box_terrain_paint_import(
    ecs_world_t *world);

/** Register the node kind of the image of a paint, once the texture registry exists (paint.c).
 *
 * @param world The world
 */
void box_terrain_paint_node_kind(
    ecs_world_t *world);

/** Free areas without deleting their nodes (area.c).
 *
 * @param areas The areas, NULL for none
 */
void box_terrain_areas_free(
    box_terrain_areas_t *areas);

/** Delete the nodes of the areas of a palette and free them (area.c).
 *
 * @param world The world or a stage
 * @param p The palette
 */
void box_terrain_areas_release(
    ecs_world_t *world,
    TerrainPalette *p);

/** Measure the shape of an entity as a TexAreaDistance in the frame of a terrain: a Path2D (x and
 * y on x and z), a Path3D (y ignored), an Ellipse or a Rectangle, placed by its transform (area.c).
 *
 * @param world The world
 * @param shape The entity with the shape
 * @param origin The position of the frame of the terrain
 * @param width Meters across the band along its outline, 0 for the shape itself
 * @param section How to apply widths from the path points
 * @param out Receives the shape, its points in a vector of its own
 * @param bounds Receives the least x and z and greatest x and z of the shape and its band
 * @return Whether the entity has a shape
 */
bool box_terrain_shape_distance(
    const ecs_world_t *world,
    ecs_entity_t shape,
    const double origin[3],
    float width,
    PathSection section,
    TexAreaDistance *out,
    double bounds[4]);

/** Get the transform of an entity as its Position, Rotation and Scale and those of its ancestors
 * compose it, without waiting for its WorldTransform (area.c).
 *
 * @param world The world
 * @param e The entity
 * @param out Receives the transform
 */
void box_terrain_transform(
    const ecs_world_t *world,
    ecs_entity_t e,
    WorldTransform *out);

/** Measure the line of a Path2D or Path3D of an entity as at most max points in the frame of a
 * terrain, x, z and the world y less that of the frame each, the first point again at the end of
 * a closed path (area.c).
 *
 * @param world The world
 * @param shape The entity with the path
 * @param origin The position of the frame of the terrain
 * @param max Most points
 * @param out Receives three doubles per point, cleared first
 * @return Points, 0 without a path
 */
int32_t box_terrain_shape_profile(
    const ecs_world_t *world,
    ecs_entity_t shape,
    const double origin[3],
    int32_t max,
    ecs_vec_t *out);

/** Hash the components the shape of an entity is measured from: its path or outline and the
 * transforms of the entity and its ancestors (area.c).
 *
 * @param world The world
 * @param shape The entity with the shape
 * @param h The running hash
 * @return The hash
 */
uint64_t box_terrain_shape_hash(
    const ecs_world_t *world,
    ecs_entity_t shape,
    uint64_t h);

/** Hash a TexAreaDistance (area.c).
 *
 * @param d The node
 * @param h The running hash
 * @return The hash
 */
uint64_t box_terrain_distance_hash(
    const TexAreaDistance *d,
    uint64_t h);

/** Match new terrain rules with reusable nodes from the previous stack.
 *
 * @param world The world
 * @param textures Map of textures to owning tiles
 * @param graphs Graph entities to reorder or release
 * @param previous Previous number of rules
 * @param nodes New rule output nodes
 * @param count Number of new rule nodes
 */
void box_terrain_match_rules(
    ecs_world_t *world,
    ecs_map_t *textures,
    ecs_entity_t *graphs,
    int32_t previous,
    const ecs_entity_t *nodes,
    int32_t count);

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
    bool lean;              /**< Make only the images at the level of the tile */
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

/** Append the expanded bounds of one edited path segment.
 *
 * @param dirty Affected regions
 * @param p Start of the edited segment
 * @param q End of the edited segment
 * @param x Origin of the path on this axis
 * @param z Origin of the path on this axis
 * @param reach Maximum distance to consider
 */
void box_terrain_segment_edit(
    ecs_vec_t *dirty,
    const float *p,
    const float *q,
    double x,
    double z,
    double reach);

/** Mark the changed segments of both the old and new paths for reevaluation.
 *
 * @param dirty Affected regions
 * @param a Previous path
 * @param b Updated path
 * @param reach Maximum distance to consider
 */
void box_terrain_path_edits(
    ecs_vec_t *dirty,
    const TexAreaDistance *a,
    const TexAreaDistance *b,
    double reach);

#endif
