/**
 * @file terrain/terrain.h
 * @brief Internals of box.terrain shared by its parts and the render extract.
 */

#ifndef BOX_TERRAIN_INTERNAL_H
#define BOX_TERRAIN_INTERNAL_H

#include <box.h>
#include "frame_budget.h"

/** Find where a ray first hits the surface of one Terrain, marching through its resident
 * heights as box_terrain_ray does.
 *
 * @param world The world
 * @param terrain The terrain entity
 * @param origin Origin of the ray in the world
 * @param dir Direction of the ray, need not be normalized
 * @param distance Receives the distance of the hit along the unit direction, 0 without one
 * @return Whether the ray hit the terrain
 */
bool box_terrain_entity_ray(
    const ecs_world_t *world,
    ecs_entity_t terrain,
    const vec3 origin,
    const vec3 dir,
    float *distance);

/** Images of the layer weights of a biome a tile evaluates at most, four weights an image */
#define BOX_TERRAIN_RULES (BOX_TERRAIN_BIOME_LAYERS / 4)

/** Rule images of a tile at most: those of the biome of the terrain and of its areas */
#define BOX_TERRAIN_TILE_RULES (32)

/** Ops of the stack of a tile at most */
#define BOX_TERRAIN_STACK_OPS (128)

/** Passes of the stack of a resolve at most */
#define BOX_TERRAIN_STACK_PASSES (8)

/** Bits of the weight index of an op of the stack of a terrain (box_terrain_op) */
#define BOX_TERRAIN_OP_INPUT (0xFFu)

/** Shift of the palette slice of an op of the stack of a terrain */
#define BOX_TERRAIN_OP_SLICE (8u)

/** Shift of the BiomeBlend of an op of the stack of a terrain, the AreaMode of a composite */
#define BOX_TERRAIN_OP_BLEND (16u)

/** Shift of the kind of an op of the stack of a terrain (box_terrain_op_kind_t) */
#define BOX_TERRAIN_OP_KIND (20u)

/** Shift of the index of the area of a composite op in the keep masks of its stack */
#define BOX_TERRAIN_OP_AREA (24u)

/** Rule images a pass of the stack of a resolve reads at most, besides the weights it continues */
#define BOX_TERRAIN_STACK_IMAGES (14)

/** Layers of the biome of an area at most, so its coverage and weights fit one stack pass */
#define BOX_TERRAIN_AREA_LAYERS (4 * BOX_TERRAIN_STACK_IMAGES - 1)

/** What an op of the stack of a terrain does */
typedef enum box_terrain_op_kind_t {
    BOX_TERRAIN_OP_LAYER = 0,       /**< Composites a weight onto the materials of the stack */
    BOX_TERRAIN_OP_AREA_LAYER = 1,  /**< Composites a weight onto the materials of the biome of
                                     *   the area that follows */
    BOX_TERRAIN_OP_COMPOSITE = 2    /**< Composites the materials of the biome of an area onto
                                     *   those of the stack by its coverage, the weight */
} box_terrain_op_kind_t;

/** Pack an op of the stack of a terrain: composite the weight of index input (image input / 4,
 * channel input % 4) onto the material of a palette slice by a BiomeBlend.
 *
 * @param input Index of the weight
 * @param slice Palette slice of the material
 * @param blend The BiomeBlend
 * @return The op
 */
static inline uint32_t box_terrain_op(
    uint32_t input,
    uint32_t slice,
    uint32_t blend)
{
    return (input & BOX_TERRAIN_OP_INPUT) | ((slice & 0xFFu) << BOX_TERRAIN_OP_SLICE) |
        ((blend & 0xFu) << BOX_TERRAIN_OP_BLEND);
}

/** Pack an op of the stack of a terrain of any kind. A composite op takes the coverage of its
 * area as input, the slice of the first layer of its biome, which gets the share of the materials
 * below that are not kept, its AreaMode as blend and its keep mask by area.
 *
 * @param input Index of the weight
 * @param slice Palette slice
 * @param blend The BiomeBlend, or the AreaMode of a composite
 * @param kind The box_terrain_op_kind_t
 * @param area Index of the keep mask of a composite
 * @return The op
 */
static inline uint32_t box_terrain_op_ex(
    uint32_t input,
    uint32_t slice,
    uint32_t blend,
    uint32_t kind,
    uint32_t area)
{
    return box_terrain_op(input, slice, blend) | ((kind & 0x3u) << BOX_TERRAIN_OP_KIND) |
        ((area & 0xFu) << BOX_TERRAIN_OP_AREA);
}

/** The stack a tile of a Terrain composites its rule images by: the ops of the biome of the
 * terrain, then per area that touches the tile the ops of its layers and its composite. Each pass
 * reads the images from its first to the first of the next, the images of an area in one pass. */
typedef struct box_terrain_stack_t {
    uint32_t ops[BOX_TERRAIN_STACK_OPS]; /**< The ops, images in rising order */
    int32_t count;          /**< Ops */
    int32_t images;         /**< Rule images */
    int32_t passes;         /**< Passes, at least 1 */
    uint8_t first[BOX_TERRAIN_STACK_PASSES + 1]; /**< First image of each pass, then images */
    uint32_t keep[BOX_TERRAIN_TILE_AREAS][2]; /**< Slices kept below each area, a bit each */
    uint32_t fallback;      /**< Slice of the whole weight where no op weighs anything */
    uint32_t materials;         /**< Number of distinct material lanes */
    uint32_t candidates[2];     /**< Bit set of possible palette entries */
    uint8_t ids[BOX_TERRAIN_MATERIALS]; /**< Palette id of each lane */
    uint8_t lanes[BOX_TERRAIN_MATERIALS]; /**< Lane of each palette entry */
    uint32_t hash;          /**< Hash of the other members, never 0 */
} box_terrain_stack_t;

/** Split the images of a stack into passes and hash it: the images of the biome of the terrain
 * are split every BOX_TERRAIN_STACK_IMAGES, an area starts a new pass when its images do not fit.
 *
 * @param stack The stack, with its ops, images, keep and fallback set
 * @param units Images of each unit that stays in one pass, the images of the biome one each
 * @param count Units
 */
void box_terrain_stack_plan(
    box_terrain_stack_t *stack,
    const int32_t *units,
    int32_t count);

/** Composite rule images by a stack into the weights of the palette slices at each texel,
 * normalized and stored as bytes, as Resolve A of the GPU computes them.
 *
 * @param stack The stack
 * @param rules RGBA8 texels of each image, texels * texels each, rows first
 * @param texels Texels along an edge of each image
 * @param raw Receives BOX_TERRAIN_MATERIALS bytes per texel
 */
void box_terrain_stack_run(
    const box_terrain_stack_t *stack,
    const uint8_t *rules,
    int32_t texels,
    uint8_t *raw);

/** The palette of a Terrain with a biome and the nodes its layers are lowered to, on the
 * terrain entity, set by the engine.
 *
 * Every material of the biome has a slice of the palette arrays, kept while it stays in the
 * biome; a new material takes the lowest free slice. The weights of four layers are the
 * channels of a rule node, which each tile evaluates as an image and the stack ops composite. */
typedef struct TerrainPalette {
    ecs_entity_t biome;     /**< The biome lowered, 0 for none */
    ecs_entity_t materials[BOX_TERRAIN_MATERIALS]; /**< Material of each slice, 0 for free */
    int32_t count;          /**< Slices up to the last one with a material */
    int32_t layers;         /**< Layers drawn */
    int32_t rules;          /**< Rule nodes in use, a fourth of the layers rounded up */
    ecs_entity_t container; /**< Parent of the nodes, in the scene of the terrain */
    ecs_entity_t lowered;   /**< Parent of the nodes of the layers, made again when they
                             *   change */
    uint64_t rule_hashes[BOX_TERRAIN_RULES]; /**< Input hash of each weight rule */
    ecs_entity_t groups[BOX_TERRAIN_RULES]; /**< Group entity holding the nodes of each rule */
    ecs_entity_t outputs[BOX_TERRAIN_RULES]; /**< Vector node of the weights of four layers
                             *   each, kept while the palette exists */
    uint32_t ops[BOX_TERRAIN_BIOME_LAYERS]; /**< The stack: an op per layer (box_terrain_op) */
    uint32_t fallback;      /**< Slice of the first layer, where no layer weighs anything */
    uint64_t hash;          /**< Hash of what the nodes and ops were lowered from */
    uint32_t stack;         /**< Hash of the ops, the slices and the count, never 0 with
                             *   layers */
    uint64_t reported;      /**< Hash of the problems last reported */
    struct box_terrain_areas_t *areas; /**< The areas of the terrain, NULL before it has one */
} TerrainPalette;

/** Component id of TerrainPalette */
extern ECS_COMPONENT_DECLARE(TerrainPalette);

/** Give the materials of a biome their slices of a palette: those already in it keep their
 * slice, the slices of materials no longer listed are freed, a new one takes the lowest free.
 *
 * @param palette The palette
 * @param materials The materials, without 0 and without repeats
 * @param count Number of materials, at most BOX_TERRAIN_MATERIALS
 * @param slices Receives the slice of each material
 */
void box_terrain_palette_assign(
    TerrainPalette *palette,
    const ecs_entity_t *materials,
    int32_t count,
    uint8_t *slices);

/** Install the defaults of TerrainMaterial, the hooks of Biome and TerrainPalette (biome.c).
 *
 * @param world The world
 */
void box_terrain_biome_import(
    ecs_world_t *world);

/** Surface kind of a tile of a Terrain in box_surface_data_t.p[0][0], which the vertex stages
 * place with terrain_vertex (terrain.wgsl) */
#define BOX_TERRAIN_SURFACE (16)

/** Texels of the heights of a tile beyond each of its edges, for the normals and the morph */
#define BOX_TERRAIN_BORDER (2)

/** A tile of a Terrain as the renderer draws it, written by the engine.
 *
 * Tiles are not entities but instances of the grid mesh the mesh cache makes for the TerrainTile
 * shape: resolution vertices per edge over the unit XZ square, with skirts (vertices at y -1)
 * below its edges, scaled to size.
 *
 * The surface of an instance tells the vertex stage where the heights of the tile are and how it
 * morphs (box_terrain_tile_surface).
 */
typedef struct TerrainTile {
    ecs_entity_t terrain;   /**< The terrain entity */
    ecs_entity_t texture;   /**< Entity with the TextureGraph of the heights */
    ecs_entity_t masks;     /**< Entity with the TextureGraph of the masks over the window of the
                             *   heights, 0 without Terrain.masks */
    ecs_entity_t coarse;    /**< Entity with the TextureGraph of the masks of the next coarser
                             *   level at every second texel of the window, 0 without
                             *   Terrain.masks */
    ecs_entity_t rough;     /**< Entity with the TextureGraph of the heights at every second
                             *   texel of the window, as the next coarser level has them */
    int32_t level;          /**< Level of detail, 0 the finest */
    int32_t ix;             /**< Column of the tile in the grid of its level */
    int32_t iz;             /**< Row of the tile in the grid of its level */
    int32_t resolution;     /**< Vertices along an edge */
    bool flat;                  /**< Whether the tile has a constant height */
    int32_t slot;           /**< Slot of its heights in the surface assets of the grid mesh */
    float size;             /**< Edge in meters */
    float focus[2];         /**< Nearest focus relative to the center of the tile, x and z */
    float morph[2];         /**< Distances of the focus where the morph into the coarser grid
                             *   starts and ends */
    float skirt;            /**< Depth of the skirts in meters */
    float min_height;       /**< Bottom of the culling bounds */
    float max_height;       /**< Top of the culling bounds */
    bool bounded;           /**< The terrain is bounded: clip is the extent */
    bool palette;           /**< The tile draws the palette of the biome of the terrain, the
                             *   materials and weights its rules resolve to per cell */
    int32_t rule_count;     /**< Rule images of the tile and of its coarse level */
    uint32_t stack;         /**< Hash of the stack the rules are composited by
                             *   (box_terrain_tile_stack) */
    uint32_t control;       /**< Revision of the control the renderer resolves from the stack
                             *   and the images of the rules, 0 without the palette */
    ecs_entity_t rules[BOX_TERRAIN_TILE_RULES]; /**< Entities with the TextureGraph of the rule
                             *   images over the window of the tile grown by a cell and a
                             *   texel (box_terrain_cells), 0 past rule_count */
    ecs_entity_t coarse_rules[BOX_TERRAIN_TILE_RULES]; /**< The rule images of the next coarser
                             *   level over its cells around the tile */
    float clip[4];          /**< Extent of a bounded terrain relative to the center of the tile:
                             *   min x, min z, max x, max z */
} TerrainTile;

/** Component id of TerrainTile */
extern ECS_COMPONENT_DECLARE(TerrainTile);

/** A tile of a Terrain as the engine keeps it */
typedef struct box_terrain_tile_t {
    struct box_terrain_tiles_t *owner; /**< Set of tiles that owns this tile */
    TerrainTile shape;      /**< What the renderer draws */
    double position[3];     /**< World position of the center of the tile */
    double distance;        /**< Distance to the nearest focus when it was last wanted */
    float low;              /**< Lowest of its heights and rough heights once measured */
    float high;             /**< Highest of its heights and rough heights once measured */
    int32_t revisions[2];   /**< Revisions of the heights and rough heights measured */
    bool measured;          /**< low and high hold the heights read back */
    bool computed;          /**< Its heights, masks and rule images are computed */
    bool ready;             /**< It is computed and, where a renderer resolves the control of
                             *   the palette, its control was resolved */
    bool waiting;           /**< It is wanted and computed, and waits for its control */
    uint32_t resolved;      /**< TerrainTile.control the renderer last resolved, 0 for none */
    bool wanted;            /**< The focus needs it this frame */
    bool drawn;             /**< It draws this frame */
    bool keep;              /**< It stands in for a wanted tile that is not ready */
    bool fresh;             /**< It was made in the update that runs */
    bool enabled;           /**< The renderer draws it */
    bool retained;          /**< Wanted to stay resident under finer tiles, not drawn as itself */
    bool resident;          /**< Retained and ready without drawing: its heights are copied */
    bool lean;              /**< Made for a retained level without what only drawing reads: its
                             *   rough heights, coarse masks, coarse rule images and coarse
                             *   chain, which it makes once it is to draw */
    int32_t over_budget;    /**< Cells of its control over budget, as the GPU resolved it */
    uint8_t before;         /**< Its wanted, drawn and keep before the update that runs */
    box_terrain_stack_t stack; /**< The stack its rules are composited by */
    ecs_entity_t areas[BOX_TERRAIN_TILE_AREAS]; /**< Areas that draw on it, bottom first */
    int32_t area_count;     /**< Areas in areas */
    int32_t queued_at, requested_at; /**< Frames of the queued edit and the request */
    bool graph_pending, graph_changed; /**< Pending graph work and changes to graph inputs */
    bool restack_pending;       /**< Whether the material stack needs rebuilding */
    int32_t restacks;       /**< Times an edit of an area made it compose its stack again */
    struct box_terrain_chain_t *chains[2]; /**< Chains of the modifiers its heights and rough
                             *   heights read, NULL for the height node */
    bool reshape_pending;       /**< Whether the modifier chain needs rebuilding */
    int32_t reshapes;       /**< Times an edit of a modifier made it make its chains again */
} box_terrain_tile_t;

/** Get the stack of a tile of a terrain as the engine keeps it.
 *
 * @param world The world
 * @param tile The tile, as the renderer has it
 * @return The stack, NULL when the tile is gone or its stack changed since
 */
const box_terrain_stack_t* box_terrain_tile_stack(
    const ecs_world_t *world,
    const TerrainTile *tile);

/** Get the rectangles the last update of the areas of a terrain dirtied: the bounds before and
 * after of each area that changed, was added or removed, x0, z0, x1, z1 in the frame of the
 * terrain. The tiles whose rule windows touch one compose their stacks again.
 *
 * @param world The world
 * @param terrain The terrain entity
 * @param count Receives the number of rectangles
 * @return The rectangles, NULL without any
 */
const double* box_terrain_area_dirty(
    const ecs_world_t *world,
    ecs_entity_t terrain,
    int32_t *count);

/** Get the distance from a focus within which the tiles of a level of a terrain exist: the
 * range of the level, as its parents split nearer than that, unbounded for the coarsest level.
 *
 * @param world The world
 * @param terrain The terrain entity
 * @param level The level
 * @return Meters, 0 without tiles
 */
double box_terrain_level_range(
    const ecs_world_t *world,
    ecs_entity_t terrain,
    int32_t level);

/** Get the nodes the foci of a terrain want as tiles, made or not, nearest first.
 *
 * @param world The world
 * @param terrain The terrain entity
 * @param count Receives the number of nodes
 * @return The nodes, NULL without any
 */
const struct box_terrain_node_t* box_terrain_nodes(
    const ecs_world_t *world,
    ecs_entity_t terrain,
    int32_t *count);

/** Get the tiles of a terrain.
 *
 * @param world The world
 * @param terrain The terrain entity
 * @param count Receives the number of tiles
 * @return The tiles, NULL without any
 */
box_terrain_tile_t* const* box_terrain_tiles(
    const ecs_world_t *world,
    ecs_entity_t terrain,
    int32_t *count);

/** Get the version of the tiles of a terrain, which changes when the record, the position or
 * the drawing of a tile changed or a tile was dropped, so the renderer writes its instances
 * again.
 *
 * @param world The world
 * @param terrain The terrain entity
 * @return The version, 0 without tiles
 */
int32_t box_terrain_tiles_version(
    const ecs_world_t *world,
    ecs_entity_t terrain);

/** Get how often the tiles of a terrain were updated and selected, for tests: an update that
 * found nothing changed and a selection for the same foci and settings do not count.
 *
 * @param world The world
 * @param terrain The terrain entity
 * @param updates Receives the updates that went over the tiles
 * @param selects Receives the selections of the nodes the foci want
 */
void box_terrain_counters(
    const ecs_world_t *world,
    ecs_entity_t terrain,
    int32_t *updates,
    int32_t *selects);

/** Get a counter of the world that changes whenever an answer of box_terrain_scene,
 * box_terrain_ground or of a height, normal, mask or ray query of any terrain could differ from
 * before, and not while none can.
 *
 * It changes when a terrain got or lost query tiles, when its settings, scene or position
 * changed (seen by the system of the query tiles in EcsPostUpdate), when a CPU copy of a
 * texture arrived, changed or was freed.
 *
 * @param world The world
 * @return The counter
 */
uint64_t box_terrain_revision(
    const ecs_world_t *world);

/** Get the hash of the height tiles available for CPU sampling.
 *
 * @param world The world
 * @param terrain The terrain entity
 * @return Hash of the resident height textures and their revisions, or zero without any
 */
uint64_t box_terrain_height_hash(
    const ecs_world_t *world,
    ecs_entity_t terrain);

/** Check whether the heights of a rectangle of a terrain are resident and settled: the CPU copy
 * of every texture of its query tiles, heights, masks and wanted rule images, is of the last image.
 *
 * It is false between an edit of a modifier or area and the arrival of the copies it changed.
 *
 * @param world The world
 * @param terrain The terrain entity
 * @param x0 Minimum x in the frame of the terrain
 * @param z0 Minimum z in the frame of the terrain
 * @param x1 Maximum x
 * @param z1 Maximum z
 * @return Whether the rectangle is settled
 */
bool box_terrain_settled(
    const ecs_world_t *world,
    ecs_entity_t terrain,
    double x0,
    double z0,
    double x1,
    double z1);

/** Get how often the query tiles of a terrain were updated and their status was computed, for
 * tests: a frame in which nothing they depend on changed does not count.
 *
 * @param world The world
 * @param terrain The terrain entity
 * @param updates Receives the updates that selected the query tiles
 * @param statuses Receives the computations of the TerrainQueryStatus
 */
void box_terrain_query_counters(
    const ecs_world_t *world,
    ecs_entity_t terrain,
    int32_t *updates,
    int32_t *statuses);

/** Get the vertices per edge of a tile from a resolution: odd, 5 to 257, 65 for 0 or less.
 *
 * @param resolution The resolution
 * @return Vertices per edge
 */
int32_t box_terrain_vertices(
    int32_t resolution);

/** Register the TerrainTile shape, after TerrainTile.
 *
 * @param world The world
 */
void box_terrain_tile_shape(
    ecs_world_t *world);

/** Register the TerrainTile shape and the system that keeps the tiles of every terrain, part of
 * BoxTerrainImport after Terrain and TerrainStatus.
 *
 * @param world The world
 */
void box_terrain_tiles_import(
    ecs_world_t *world);

/** Texels along an edge of the image of the masks of the next coarser level of a tile, every
 * second texel of its heights.
 *
 * @param resolution Vertices along an edge of the tile
 * @return Texels
 */
int32_t box_terrain_coarse_texels(
    int32_t resolution);

/** Height intervals along the edge of a cell of the control of the tiles of a resolution: 8,
 * or the largest power of two under it that divides half the intervals of a tile, so the cells
 * of the next coarser level cover whole cells of a tile.
 *
 * @param resolution Vertices along an edge of a tile
 * @return Intervals of a cell
 */
int32_t box_terrain_cell_intervals(
    int32_t resolution);

/** Texels along an edge of the window a resolve reads: the cells of a tile grown by a cell and a
 * texel on each side, so the cells along its edges know the palettes of their neighbors.
 *
 * @param cells Cells along an edge of the tile
 * @param cell Intervals along an edge of a cell
 * @return Texels
 */
int32_t box_terrain_resolve_texels(
    int32_t cells,
    int32_t cell);

/** Empty slot of the ids of a cell of the control of a terrain */
#define BOX_TERRAIN_NO_ID (255u)

/** Deficit of a texel above which its cell counts in TerrainStatus.over_budget */
#define BOX_TERRAIN_DEFICIT (1.0f / 16.0f)

/** Composite rule images by the ops of a stack into the weights of the palette slices at each
 * texel, normalized and stored as bytes, as Resolve A of the GPU computes them: a pass per
 * BOX_TERRAIN_STACK_IMAGES images, each normalizing what it stores.
 *
 * @param ops The ops (box_terrain_op), images in rising order
 * @param count Ops
 * @param fallback Slice of the whole weight where no op weighs anything
 * @param rules RGBA8 texels of each image, texels * texels each, rows first
 * @param images Images in rules
 * @param texels Texels along an edge of each image
 * @param raw Receives BOX_TERRAIN_MATERIALS bytes per texel
 */
void box_terrain_stack(
    const uint32_t *ops,
    int32_t count,
    uint32_t fallback,
    const uint8_t *rules,
    int32_t images,
    int32_t texels,
    uint8_t *raw);

/** The control of the cells of a tile as the GPU resolves it, the reference of the resolve.
 *
 * ids, weights and deficits hold cells * cells cells, rows first. The weights of a cell are
 * (cell + 1)^2 texels, its edges shared with its neighbors, four floats each that sum to 1, in the
 * order of the ids of the cell; the deficit of a cell is the largest of its texels. */
typedef struct box_terrain_control_t {
    int32_t cells;          /**< Cells along an edge of the tile */
    int32_t cell;           /**< Intervals along an edge of a cell */
    uint8_t *ids;           /**< Four palette slices per cell, rising, BOX_TERRAIN_NO_ID for an
                             *   empty slot */
    float *weights;         /**< Weights of the texels of each cell */
    float *deficits;        /**< Largest deficit of each cell */
} box_terrain_control_t;

/** Resolve the weights of the palette slices over the window of a tile into the control of its
 * cells: vertex pins, four ids per cell, then weights continuous across every cell edge.
 *
 * @param raw BOX_TERRAIN_MATERIALS bytes per texel over the window (box_terrain_resolve_texels)
 * @param fallback Slice of a corner where no slice weighs anything
 * @param out The control, with cells and cell set; its arrays are allocated, freed with
 * box_terrain_control_fini
 */
void box_terrain_control_resolve(
    const uint8_t *raw,
    uint32_t fallback,
    box_terrain_control_t *out);

/** Translate a terrain stack to shader operations and masks.
 *
 * @param stack Material stack to evaluate
 * @param ops Receives the encoded stack operations
 * @param keep Receives retained layer masks
 */
void box_terrain_stack_translate(
    const box_terrain_stack_t *stack,
    uint32_t *ops,
    uint32_t keep[][2]);

/** Build a compact representation of terrain control rules.
 *
 * @param stack Material stack to evaluate
 * @param rules Sampled rule values
 * @param out Destination
 */
void box_terrain_control_compact(
    const box_terrain_stack_t *stack,
    const uint8_t *rules,
    box_terrain_control_t *out);

/** Free the arrays of a control.
 *
 * @param control The control
 */
void box_terrain_control_fini(
    box_terrain_control_t *control);

/** Quantize the weights of a texel of a control as the control atlas stores them: the first
 * three in bytes whose sum is at most 255, the fourth one minus their sum.
 *
 * @param w The four weights
 * @param out Receives the three bytes
 */
void box_terrain_control_quantize(
    const float *w,
    uint8_t *out);

/** Record the cells over budget of a tile of a terrain, as the GPU resolved them.
 *
 * @param world The world
 * @param texture The texture entity of the heights of the tile (TerrainTile.texture)
 * @param cells Cells of the tile whose deficit is above BOX_TERRAIN_DEFICIT
 * @param control Control handle associated with the measurement
 */
void box_terrain_tile_budget(
    ecs_world_t *world,
    ecs_entity_t texture,
    int32_t cells,
    uint32_t control);

/** Record that the renderer resolved the control of a tile of a terrain.
 *
 * @param world The world
 * @param texture The texture entity of the heights of the tile (TerrainTile.texture)
 * @param control The TerrainTile.control it was resolved for
 */
void box_terrain_tile_resolved(
    ecs_world_t *world,
    ecs_entity_t texture,
    uint32_t control);

/** Set whether the renderer resolves the control of the tiles of a terrain, so a tile with the
 * palette is ready only once its control was resolved and the renderer resolves the tiles that
 * wait for it (box_terrain_tile_t.waiting) before they draw.
 *
 * @param world The world
 * @param terrain The terrain entity
 * @param resolver Whether the renderer resolves the control
 */
void box_terrain_resolver(
    ecs_world_t *world,
    ecs_entity_t terrain,
    bool resolver);

/** Get the texture graph node the tiles of a level of a terrain read their masks from: the
 * masks node at level 0, a TexBlur of it of about a texel of the level above, made on first use.
 *
 * @param world The world
 * @param terrain The terrain entity
 * @param level The level, up to the number of levels for the coarse masks of the coarsest
 * @return The node, 0 without masks
 */
ecs_entity_t box_terrain_mask_node(
    ecs_world_t *world,
    ecs_entity_t terrain,
    int32_t level);

/** Fill the surface of a tile of a Terrain.
 *
 * p[1] is the slot (height rows, then rough height rows), floats per height row in the surface
 * assets, texels per row and resolution; p[2] the focus relative to the tile center and morph
 * distances; p[3].x 1 with masks; p[4] size, skirt depth, level, 1 if bounded; p[5] clip rect.
 *
 * @param value The TerrainTile
 * @param data The surface to fill
 * @param min The minimum corner of the local bounds
 * @param max The maximum corner of the local bounds
 */
void box_terrain_tile_surface(
    const void *value,
    box_surface_data_t *data,
    vec3 min,
    vec3 max);

/** Bytes of a row of the heights of a tile of a resolution in the surface assets of its grid
 * mesh: the texels of a row of its height image, 4 bytes each, aligned to 256 bytes as a copy
 * from a texture into a buffer requires. The rows of the rough heights are as long.
 *
 * @param resolution Vertices along an edge of the tile
 * @return Bytes of a row
 */
uint32_t box_terrain_row_bytes(
    int32_t resolution);

/** Foci a terrain follows at most */
#define BOX_TERRAIN_FOCI (8)

/** Get the world position of a terrain: the Position of a root, else the translation of its
 * world transform, the origin of the world without a transform.
 *
 * @param world The world
 * @param e The terrain
 * @param out Receives the position
 */
void box_terrain_position(
    const ecs_world_t *world,
    ecs_entity_t e,
    double out[3]);

/** Get the foci of a terrain in its frame: those of its scene, else every focus.
 *
 * @param world The world
 * @param scene The scene of the terrain
 * @param local The local position of the terrain
 * @param out Receives x and z of each focus
 * @param heights Receives y of each focus, may be NULL
 * @return Number of foci
 */
int32_t box_terrain_foci(
    const ecs_world_t *world,
    ecs_entity_t scene,
    const double local[3],
    double out[BOX_TERRAIN_FOCI][2],
    double *heights);

/** Most cells along an edge of the window of a level of a sampled Terrain */
#define BOX_TERRAIN_WINDOW_CELLS (64)

/** Cells beyond the range of a level on each side of the window of the level of a sampled
 * Terrain, for the tiles that stand in for wanted ones and for the foci moving between frames */
#define BOX_TERRAIN_WINDOW_MARGIN (4)

/** The windows of the levels of a Terrain with TerrainSampled, in which the renderer indexes
 * the tiles that draw (terrain_sample.wgsl): per level a square of cells cells, a cell per tile of
 * the level, from the tile first, centered on the first focus. */
typedef struct box_terrain_window_t {
    int32_t levels;         /**< Levels of detail */
    int32_t cells;          /**< Cells along an edge of the window of every level */
    int32_t resolution;     /**< Vertices along an edge of a tile */
    int32_t focus_count;    /**< Foci in foci */
    double tile_size;       /**< Edge of a tile of level 0 in meters */
    double extent;              /**< Half extent along X */
    double extent_z;            /**< Half extent along Z */
    double foci[BOX_TERRAIN_FOCI][2]; /**< Foci the tiles morph around, x and z in the frame of
                             *   the terrain */
    int32_t first[BOX_TERRAIN_LEVELS][2]; /**< Column and row of the first tile of the window of
                             *   each level */
    float morph[BOX_TERRAIN_LEVELS][2]; /**< Distances of a focus from the center of a tile of each
                             *   level where its morph into the coarser grid starts and ends */
} box_terrain_window_t;

/** Keep the tiles of levels of a terrain resident under their finer tiles, wanted across the
 * whole window of the level without drawing, for GPU placement to read each level everywhere.
 *
 * @param world The world
 * @param terrain The terrain entity
 * @param levels The levels, a bit each, 0 for none
 */
void box_terrain_retain(
    ecs_world_t *world,
    ecs_entity_t terrain,
    uint32_t levels);

/** Get the levels whose tiles a terrain keeps resident under finer tiles.
 *
 * @param world The world
 * @param terrain The terrain entity
 * @return The levels, a bit each
 */
uint32_t box_terrain_retained(
    const ecs_world_t *world,
    ecs_entity_t terrain);

/** Keep the tiles of a retained level of a terrain resident within a distance of each focus
 * along the ground, also where coarser tiles draw or a focus is high above the ground, so GPU
 * placement reads the level wherever its rings reach whatever the terrain draws.
 *
 * @param world The world
 * @param terrain The terrain entity
 * @param level The level, retained with box_terrain_retain
 * @param reach Meters from a focus, 0 for only under finer tiles
 */
void box_terrain_retain_reach(
    ecs_world_t *world,
    ecs_entity_t terrain,
    int32_t level,
    double reach);

/** Get the distance within which a terrain keeps the tiles of a retained level resident.
 *
 * @param world The world
 * @param terrain The terrain entity
 * @param level The level
 * @return Meters from a focus, 0 for only under finer tiles
 */
double box_terrain_retained_reach(
    const ecs_world_t *world,
    ecs_entity_t terrain,
    int32_t level);

/** Get the windows of the levels of a terrain, around the foci its tiles morph around.
 *
 * @param world The world
 * @param terrain The terrain entity
 * @param out Receives the windows
 * @return Whether the terrain has tiles to index: its settings are applied and it has a focus
 */
bool box_terrain_window(
    const ecs_world_t *world,
    ecs_entity_t terrain,
    box_terrain_window_t *out);

/** Cells along the edge of a query tile of a Terrain */
#define BOX_TERRAIN_QUERY_CELLS (64)

/** Texels of the heights of a query tile beyond each of its edges */
#define BOX_TERRAIN_QUERY_BORDER (1)

/** Intervals of the query tiles along the edge of a cell of their control */
#define BOX_TERRAIN_QUERY_CELL (8)

/** Cells of the control of a query tile along an edge */
#define BOX_TERRAIN_QUERY_CONTROL_CELLS (BOX_TERRAIN_QUERY_CELLS / BOX_TERRAIN_QUERY_CELL)

/** The materials of a query tile of a Terrain with a biome: the rule images of its stack over
 * its window grown by a cell and a texel, read back, and the control of its cells the CPU
 * resolves from them (box_terrain_control_resolve), the reference the GPU resolve follows. */
typedef struct box_terrain_query_control_t {
    ecs_entity_t rules[BOX_TERRAIN_TILE_RULES]; /**< Texture entities of the GraphLinear rule
                             *   images with a TextureReadback each, 0 past rule_count */
    int32_t rule_count;     /**< Rule images */
    int32_t texels;         /**< Texels along an edge of each rule image */
    double window[3];       /**< X and z of the first texel of the rule images in the frame of
                             *   the terrain and the meters from the first texel of a row to the
                             *   last */
    box_terrain_stack_t stack; /**< The stack the rule images composite by */
    box_terrain_control_t cells; /**< Control of its cells, ids NULL before it is resolved */
    ecs_entity_t materials[BOX_TERRAIN_MATERIALS]; /**< Material of each palette slice when the
                             *   control was resolved */
    uint64_t key;           /**< Hash of the stack and the copies the control was resolved
                             *   from, 0 to resolve again */
} box_terrain_query_control_t;

/** A query tile of a Terrain: square windows of its height node, and of its masks node when it
 * has one, with a TextureReadback each, set by the engine */
typedef struct box_terrain_query_tile_t {
    ecs_entity_t heights;   /**< Texture entity of the GraphFloat heights */
    ecs_entity_t masks;     /**< Texture entity of the GraphFloat4 masks, 0 without */
    int32_t level;          /**< Level, 0 at query_spacing */
    int32_t ix;             /**< Column of the tile in the grid of its level */
    int32_t iz;             /**< Row of the tile in the grid of its level */
    int32_t texels;         /**< Texels along an edge of its windows */
    double window[3];       /**< X and z of the first texel in the frame of the terrain and the
                             *   meters from the first texel of a row to the last */
    double distance;        /**< Distance to the nearest focus when it was last wanted */
    bool wanted;            /**< The foci or a request want it this frame */
    bool before;            /**< Its wanted before the update that runs */
    struct box_terrain_chain_t *chain; /**< Chain of the modifiers its heights read, NULL for the
                             *   height node */
    bool reshape_pending;       /**< Whether the modifier chain needs rebuilding */
    int32_t reshapes;       /**< Times an edit of a modifier made it make its chain again */
    box_terrain_query_control_t *control; /**< Its materials, NULL until a query of the materials
                             *   of a terrain with a biome wants them */
} box_terrain_query_tile_t;

/** Samples the ground of one terrain many times, as a move or a ray does: the terrain and its
 * position are resolved once, and the tile of each level that answered last is kept with its
 * CPU copy. Valid while the tiles and their copies do not change, within a system. */
typedef struct box_terrain_sampler_t {
    const ecs_world_t *world;   /**< The world */
    const struct box_terrain_query_t *query; /**< Query tiles of the terrain, NULL for none */
    double origin[3];           /**< Position of the terrain */
    const box_terrain_query_tile_t *tiles[2][BOX_TERRAIN_QUERY_LEVELS]; /**< Tile of each level
                                 *   that answered last, of the heights and of the masks */
    box_texture_copy_t copies[2][BOX_TERRAIN_QUERY_LEVELS]; /**< CPU copies of those tiles */
} box_terrain_sampler_t;

/** Start sampling the ground of a terrain.
 *
 * @param world The world
 * @param terrain The terrain entity
 * @param out Receives the sampler
 * @return Whether the terrain has query tiles
 */
bool box_terrain_sampler_init(
    const ecs_world_t *world,
    ecs_entity_t terrain,
    box_terrain_sampler_t *out);

/** Get the ground of the terrain of a sampler below a world point, as box_terrain_ground does.
 *
 * @param sm The sampler
 * @param x World x
 * @param z World z
 * @param y Receives the world y of the surface, 0 when not known; may be NULL
 * @param normal Receives the unit normal, up when not known; may be NULL
 * @return Whether the terrain is resident there
 */
bool box_terrain_sampler_ground(
    box_terrain_sampler_t *sm,
    double x,
    double z,
    double *y,
    vec3 normal);

/** Get the query tiles of a terrain, for tests.
 *
 * @param world The world
 * @param terrain The terrain entity
 * @param count Receives the number of tiles
 * @return The tiles, NULL without any
 */
box_terrain_query_tile_t* const* box_terrain_query_tiles(
    const ecs_world_t *world,
    ecs_entity_t terrain,
    int32_t *count);

/** Get the terrains of a scene whose heights can be queried.
 *
 * @param world The world
 * @param scene The scene, 0 for the default scene
 * @param out Receives the terrain entities
 * @param max Entities out holds
 * @return Number of terrains written
 */
int32_t box_terrain_scene(
    const ecs_world_t *world,
    ecs_entity_t scene,
    ecs_entity_t *out,
    int32_t max);

/** The entities a structure derived from the world reads, and a revision raised when one of them
 * or a component of a watched kind changes, so the structure is derived again only then.
 *
 * A watched entity also has its ancestors watched, whose transforms, names and hierarchy a
 * derivation reads through it. A watched entity with DynamicTransform changes every frame.
 */
typedef struct box_terrain_watch_t {
    ecs_map_t entities;     /**< Watched entity to 1 */
    ecs_vec_t kinds;        /**< ecs_id_t, components any change of which raises the revision */
    uint64_t revision;      /**< Raised by a change of a watched entity or kind */
    uint64_t seen;          /**< Revision the structure was last derived at */
    bool dynamic;           /**< A watched entity moves every frame */
    bool any;               /**< Every change of a watched entity raises the revision */
} box_terrain_watch_t;

/** Start a watch of a world, which the observers of box.terrain raise until it is finished.
 *
 * @param world The world
 * @param w The watch
 */
void box_terrain_watch_init(
    ecs_world_t *world,
    box_terrain_watch_t *w);

/** Finish a watch.
 *
 * @param world The world, NULL when it is deleted
 * @param w The watch
 */
void box_terrain_watch_fini(
    ecs_world_t *world,
    box_terrain_watch_t *w);

/** Raise the revision of a watch on any change of a component.
 *
 * @param world The world
 * @param w The watch
 * @param id The component
 */
void box_terrain_watch_kind(
    ecs_world_t *world,
    box_terrain_watch_t *w,
    ecs_id_t id);

/** Raise the watches that watch an entity on a change of a component of the entity: a set or a
 * removal of a component, an add or a removal of a tag or a pair.
 *
 * @param world The world
 * @param id The component, tag or pair
 */
void box_terrain_watch_value(
    ecs_world_t *world,
    ecs_id_t id);

/** Raise the revision of a watch on every change of a watched entity: a component, tag or pair
 * added, set or removed, or a child added or removed. Such a watch reads no transform that moves
 * every frame, as the prefabs it is meant for have none.
 *
 * @param world The world
 * @param w The watch
 */
void box_terrain_watch_any(
    ecs_world_t *world,
    box_terrain_watch_t *w);

/** Forget the entities of a watch before a derivation adds those it reads.
 *
 * @param w The watch
 */
void box_terrain_watch_clear(
    box_terrain_watch_t *w);

/** Watch an entity and its ancestors.
 *
 * @param world The world
 * @param w The watch
 * @param e The entity, 0 for none
 */
void box_terrain_watch_add(
    const ecs_world_t *world,
    box_terrain_watch_t *w,
    ecs_entity_t e);

/** Check whether a watch changed since its structure was last derived, and take the change.
 * The first call of a world makes the observers of the components of watched entities.
 *
 * @param world The world
 * @param w The watch
 * @return Whether the structure is derived again
 */
bool box_terrain_watch_take(
    ecs_world_t *world,
    box_terrain_watch_t *w);

/** Raise every watch of a world: an edit through a function changed what they derive.
 *
 * @param world The world
 */
void box_terrain_watch_touch(
    const ecs_world_t *world);

/** Get the watch of what the modifiers and the biomes of the terrains read, which the updates
 * that gather them fill.
 *
 * @param world The world
 * @return The watch, NULL without box.terrain
 */
box_terrain_watch_t* box_terrain_derived_watch(
    const ecs_world_t *world);

/** Get the updates of the modifiers and the biomes of the terrains since the start, which only
 * run in frames in which something they read changed.
 *
 * @param world The world
 * @return The updates
 */
int32_t box_terrain_derived(
    const ecs_world_t *world);

/** Read the terrain work scheduled on the main thread.
 *
 * @param world The world
 * @return Current work counters
 */
box_terrain_work_t box_terrain_main_work(
    const ecs_world_t *world);

/** Register the observers of the watches, part of BoxTerrainImport.
 *
 * @param world The world
 */
void box_terrain_watch_import(
    ecs_world_t *world);

/** Register TerrainQueryStatus, the system that keeps the query tiles of every terrain and the
 * script functions of the queries, part of BoxTerrainImport after Terrain.
 *
 * @param world The world
 */
void box_terrain_query_import(
    ecs_world_t *world);

#endif
