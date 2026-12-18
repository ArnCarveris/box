/**
 * @file render/packet_terrain.h
 * @brief Packet records of the terrains and their grass.
 */

#ifndef BOX_RENDER_PACKET_TERRAIN_H
#define BOX_RENDER_PACKET_TERRAIN_H

#include "render_packet.h"

/** Rule images of a tile of a Terrain with a biome the backend resolves at most, at the level of
 * the tile and at the next coarser one (BOX_TERRAIN_TILE_RULES) */
#define BOX_RENDER_TERRAIN_RULES (32)

/** Ops of the stack of a resolve at most (BOX_TERRAIN_STACK_OPS) */
#define BOX_RENDER_TERRAIN_OPS (128)

/** Passes of the stack of a resolve at most (BOX_TERRAIN_STACK_PASSES) */
#define BOX_RENDER_TERRAIN_PASSES (8)

/** Areas of the stack of a resolve at most (BOX_TERRAIN_TILE_AREAS) */
#define BOX_RENDER_TERRAIN_AREAS (16)

/** The stack the backend composites the rule images of a tile of a Terrain with a biome by
 * (box_terrain_stack_t): an op per layer of the biome and of each area that touches the tile and a
 * composite per area (box_terrain_op_ex), over the slices of its palette. */
typedef struct box_render_terrain_stack_t {
    uint32_t ops[BOX_RENDER_TERRAIN_OPS]; /**< The ops, images in rising order */
    uint32_t keep[BOX_RENDER_TERRAIN_AREAS][2]; /**< Slices kept below each area, a bit each */
    uint32_t first[BOX_RENDER_TERRAIN_PASSES + 1]; /**< First image of each pass, then images */
    uint32_t passes;        /**< Passes */
    uint32_t count;         /**< Ops */
    uint32_t materials;         /**< Number of compact material lanes */
    uint32_t ids[16];           /**< Packed palette ids of the material lanes */
    uint32_t fallback;      /**< Slice of the whole weight where no op weighs anything */
    uint32_t hash;          /**< Hash of the stack, never 0 */
} box_render_terrain_stack_t;

/** Copy of the heights of a tile of a Terrain into its slot of the surface assets of its grid
 * mesh, which the vertex stages of the tile read (terrain.wgsl), and of its masks into the mask
 * atlas of the grid mesh, which the fragment stages of a terrain TextureBlend read.
 *
 * The backend copies the R32Float image into the slot when it changed, between the texture graphs
 * and the views. A slot holds the image rows, each aligned to 256 bytes (box_terrain_row_bytes),
 * then the rough height rows; the assets grow to the highest slot, recopying all slots.
 *
 * The RGBA8 masks of slot s go to cell s of the atlas, s % columns across, s / columns down,
 * twice as wide as the masks: masks left, coarse masks top left of the right half. A tile with a
 * stack resolves its rules into the control atlas instead (gpu_terrain_resolve.c). */
typedef struct box_render_terrain_height_t {
    uint32_t mesh;          /**< Handle of the grid mesh of the tile */
    uint32_t slot;          /**< Slot of the tile */
    uint32_t texture;       /**< Handle of the texture with the heights of the tile */
    uint32_t rough;         /**< Handle of the texture with the heights of the next coarser
                             *   level at every second texel, 0 for a tile that never draws as
                             *   itself */
    uint32_t masks;         /**< Handle of the texture with the masks of the tile, 0 for none */
    uint32_t coarse;        /**< Handle of the texture with the masks of the next coarser level
                             *   at every second texel, 0 for none */
    uint32_t stack;         /**< Index plus one of the stack of the tile in terrain_stacks, 0
                             *   without a biome */
    uint32_t rule_count;    /**< Rule images of the tile and of its coarse level */
    ecs_entity_t tile;      /**< Texture entity of the heights of the tile, which the cells over
                             *   budget and the control are reported for (box_terrain_tile_budget,
                             *   box_terrain_tile_resolved) */
    uint32_t control;       /**< Revision of the control of the tile (TerrainTile.control) */
    uint32_t waits;         /**< 1 for a tile that does not draw yet and waits for its control:
                             *   it is only resolved */
    uint32_t rules[BOX_RENDER_TERRAIN_RULES]; /**< Handle of each rule image of the tile */
    uint32_t coarse_rules[BOX_RENDER_TERRAIN_RULES]; /**< Handle of each rule image of the next
                             *   coarser level, 0 for a tile that never draws as itself, whose
                             *   control resolves only its own level */
} box_render_terrain_height_t;

/** A tile of a Terrain with a biome that draws, whose field the backend bakes into the field atlas
 * of its grid mesh and whose place the material cache of its terrain covers (gpu_terrain_cache.c).
 *
 * The field holds the sunlight and ambient occlusion of the heights, the shares of the far fields
 * of the Grasses on the terrain and their variation, for the tile and its next coarser level.
 *
 * It bakes again when the heights or control of the tile, its material or the sun changed, before
 * the views render, with the bake entry points of the forward pipeline of its batch.
 */
typedef struct box_render_terrain_bake_t {
    uint32_t mesh;          /**< Handle of the grid mesh of the tile */
    uint32_t slot;          /**< Slot of the tile: its heights, masks and bake cell */
    int32_t batch;          /**< Index of the batch record of the tile in the packet */
    uint32_t instance;      /**< Slot of the tile in the instance page of the batch */
    int32_t index;          /**< Index of the terrain index of its terrain in terrain_indices */
    int32_t level;          /**< Level of detail of the tile */
    int32_t ix;             /**< Column of the tile in the grid of its level */
    int32_t iz;             /**< Row of the tile in the grid of its level */
    float low;              /**< Lowest height of the tile in the frame of its terrain */
    float high;             /**< Highest height of the tile in the frame of its terrain */
    float focus[2];         /**< TerrainTile.focus over the size of the tile */
    float morph[2];         /**< TerrainTile.morph over the size of the tile */
    bool base_only;             /**< Whether to bake only the base level */
} box_render_terrain_bake_t;

/** The tiles of a Terrain that draw, which a bake reads the heights of beyond its own tile.
 *
 * The records are uint32_t in the packet data: the levels, the edge of a tile of level 0 in meters
 * (f32 bits), the cells of every level and a zero word; then per level the first column and row
 * (i32), its columns | rows << 16 and the word offset of its cells from the first record.
 *
 * Then the cells, the slot of the tile plus one, 0 where no tile of the level draws, and after
 * them per cell the focus and morph of its tile (TerrainTile) over its size, as f32 bits. */
typedef struct box_render_terrain_index_t {
    ecs_entity_t terrain;   /**< The terrain entity */
    uint32_t data;          /**< Offset of the records in the packet data */
    uint32_t count;         /**< uint32_t of the records */
    float frame[3];         /**< Origin of the frame of the terrain relative to the render
                             *   origin, where the grid of its tiles starts */
} box_render_terrain_index_t;

/** Levels of detail a sampled terrain indexes at most (BOX_TERRAIN_LEVELS) */
#define BOX_RENDER_TERRAIN_LEVELS (16)

/** Foci of a sampled terrain at most (BOX_TERRAIN_FOCI) */
#define BOX_RENDER_TERRAIN_FOCI (8)

/** Bit of a cell of the windows of a sampled terrain whose tile stays resident without drawing,
 * which only terrain_sample_level reads */
#define BOX_RENDER_TERRAIN_SAMPLE_RESIDENT (0x80000000u)

/** A batch of jobs of GPU placement of pcg.Area entities on a terrain (src/pcg/place.c), run by
 * gpu_pcg.c after the terrain is bound */
typedef struct box_render_pcg_batch_t {
    uint64_t serial;        /**< Serial of the batch */
    ecs_entity_t terrain;   /**< The terrain the jobs sample */
    uint32_t inputs;        /**< Data offset of the inputs, input_words uint32_t */
    uint32_t input_words;   /**< Words of the inputs: programs, jobs, work ranges, imports */
    uint32_t passes;        /**< Data offset of the dispatches, pass_count * 8 uint32_t */
    uint32_t pass_count;    /**< Dispatches */
    int32_t jobs;           /**< Jobs */
    uint32_t entry_words;   /**< Words of the entries of the jobs */
    uint32_t record_words;  /**< Words of the counters and records of the jobs */
    uint32_t anchors;       /**< Data offset of the texture handles of the anchors whose gates
                             *   the jobs read, anchor_count uint32_t */
    uint32_t anchor_count;  /**< Anchors */
} box_render_pcg_batch_t;

/** A Terrain with TerrainSampled, whose tiles that draw the compute and vertex stages read by
 * world position (terrain_sample.wgsl).
 *
 * The grid holds a window of cells by cells per level, the finest first, rows from -z, a cell per
 * tile of the level from the tile first; each cell the slot of the tile of its node that draws plus
 * one, 0 where none does.
 *
 * The backend binds the cells, the surface assets and the mask atlas of the grid mesh of the tiles,
 * filled by the terrain_heights of the same packet. */
typedef struct box_render_terrain_sample_t {
    ecs_entity_t terrain;   /**< The terrain entity, the key of its bindings in the backend */
    ecs_entity_t scene;     /**< Scene of the terrain, 0 for the default scene */
    uint32_t mesh;          /**< Handle of the grid mesh of the tiles, 0 before one draws */
    uint32_t grid;          /**< Data offset of the cells, levels * cells * cells uint32_t */
    int32_t levels;         /**< Levels of detail, 0 when nothing is indexed yet */
    int32_t cells;          /**< Cells along an edge of the window of a level */
    int32_t resolution;     /**< Vertices along an edge of a tile */
    int32_t focus_count;    /**< Foci in foci */
    bool masks;             /**< The tiles have masks in the mask atlas of the mesh */
    double origin[3];       /**< Absolute position of the frame of the terrain */
    double tile_size;       /**< Edge of a tile of level 0 in meters */
    double extent;              /**< Horizontal half extent along X */
    double extent_z;            /**< Horizontal half extent along Z */
    double foci[BOX_RENDER_TERRAIN_FOCI][2]; /**< Foci the tiles morph around in the frame of
                             *   the terrain, x and z */
    int32_t first[BOX_RENDER_TERRAIN_LEVELS][2]; /**< Column and row of the tile of the first
                             *   cell of each level */
    float morph[BOX_RENDER_TERRAIN_LEVELS][2]; /**< Distances of the nearest focus from the
                             *   center of a tile of each level where its morph starts and ends */
} box_render_terrain_sample_t;

/** Slices of the palette of a Terrain the table of a Grass holds (BOX_TERRAIN_MATERIALS) */
#define BOX_RENDER_GRASS_SLICES (64)

/** A Grass whose blades the GPU backend places around the camera of each lit view of its scene
 * and draws (gpu_grass.c), with its defaults resolved (box_grass_resolve) and its colors
 * linear. Positions and heights are relative to the render origin of the packet. */
typedef struct box_render_grass_t {
    ecs_entity_t grass;     /**< The Grass entity, the key of its buffers in the backend */
    ecs_entity_t terrain;   /**< Terrain with TerrainSampled it grows on, 0 for the plane */
    ecs_entity_t scene;     /**< Scene of the Grass entity, 0 for the default scene */
    float plane;            /**< Y of the plane of a Grass without a terrain */
    float ground[2];        /**< Lowest and highest y of the ground the blades stand on */
    int32_t field;          /**< Mask channel that weighs the density, -1 for none */
    bool materials;         /**< The terrain has a biome and the Grass lists materials */
    float table[BOX_RENDER_GRASS_SLICES][2]; /**< With materials, the share of the density and
                             *   the factor of the height of the blades on each slice of the
                             *   palette of the terrain, 0 and 0 for a slice without an entry */
    float slope[4];         /**< Degrees of the slope the blades grow on: lowest and highest of
                             *   full density, fade beyond them, 1 when set */
    float altitude[4];      /**< Heights in the frame of the terrain the blades grow on, as
                             *   slope */
    float density;          /**< Blades per square meter */
    float height[2];        /**< Shortest and tallest blade */
    uint32_t field_pixels;      /**< Size of the grass field in pixels */
    float fold;             /**< Height below which blades fold into a V, 0 for none */
    float width[2];         /**< Narrowest and widest blade */
    float base[3];          /**< Linear color at the base */
    float tip[3];           /**< Linear color at the tip */
    float clump[2];         /**< Distance between the clumps and how strongly blades follow
                             *   their clump */
    float roughness;            /**< Surface roughness of a blade */
    float variation;        /**< How much color and height vary over the world */
    float lod[3];           /**< Distances where levels 0 and 1 end and the blades end */
    uint32_t seed;          /**< Seed of the hash of the cells */
    float shadow;           /**< Distance from the camera within which the blades cast shadows,
                             *   0 for none */
    bool shadow_lights;     /**< The blades cast into the spot and point light tiles too */
} box_render_grass_t;

/** Grasses of a Terrain whose far fields the fragments of its tiles shade, the first ones in
 * the packet */
#define BOX_RENDER_GRASS_FAR_MAX (4)

/** The far field of a Grass as the fragments of the tiles of its Terrain shade it (an entry of
 * the grass of BlendUniforms in blend.wgsl, terrain_grass of terrain.wgsl), 112 bytes.
 *
 * Beyond its blades the terrain takes the colors, the variation and the waves of the wind of the
 * grass where its mask channel has density. All zero for no Grass. */
typedef struct box_render_grass_far_t {
    float base[4];          /**< Linear color at the base of the blades, then the variation over
                             *   the world */
    float tip[4];           /**< Linear color at the tip of the blades, then the share of the
                             *   ground the blades cover seen from straight above, 0 to 1 */
    float range[4];         /**< Distances from the camera where the far field starts to fade
                             *   in and where it is full, where the blades end, then the tallest
                             *   blade */
    float wind_field[4];    /**< Normalized world X and Z the Wind blows toward, wrapped local X
                             *   and Z offset of its gust field (GrassWind.field) */
    float wind_strength[4]; /**< Speed, gust, 1 over the gust scale and phase of the sway of the
                             *   Wind (GrassWind.strength) */
    float wind_time[4];     /**< Phase of the swing of the blades, then 0 (GrassWind.time) */
    uint32_t config[4];     /**< Mask channel plus one, 0 for none; 1 for a Grass; 1 when its
                             *   density follows the materials, whose shares are in the material
                             *   records of the blend (BlendMaterial.grass); then 0 */
} box_render_grass_far_t;

/** Share of the distance where the blades of a Grass end at which its far field is full, where
 * the blades start to shrink away (GrassParams.lod.w of grass.wgsl) */
#define BOX_RENDER_GRASS_FAR_FULL (0.85f)

/** Area of the ground a blade covers seen from above, in units of its width times its height,
 * which with the density gives the share of the ground a field covers from above */
#define BOX_RENDER_GRASS_FAR_AREA (1.5f)

/** Least and most share of the ground a far field covers from above */
#define BOX_RENDER_GRASS_FAR_COVER_MIN (0.2f)

/** Share of the shadow distance of a Grass at which the blades that cast start to shrink away,
 * while the darkening of the roots of the blades in the view grows back */
#define BOX_RENDER_GRASS_SHADOW_FADE (0.4f)

/** Share of the shadow distance of a Grass within which the blades cast with 3 segments, beyond
 * it as a single triangle */
#define BOX_RENDER_GRASS_SHADOW_LOD (0.5f)

/** Factor of the length along the light at which the shadow of the tallest blade of a Grass
 * reaches the ground, for the ground that falls away from the blades */
#define BOX_RENDER_GRASS_SHADOW_SLACK (2.0f)

/** Least height of the light over the horizon, the sine of its angle, the reach of the shadows
 * of the blades is measured with */
#define BOX_RENDER_GRASS_SHADOW_LOW (0.05f)

/** Turns per second of the wind clock (WindStatus.clock) of the phase of the swing of the clumps
 * of a Grass, whose blades flutter at whole multiples of it (GrassWind.time of grass_wind.wgsl) */
#define BOX_RENDER_GRASS_WIND_RATE (0.5)

#endif
