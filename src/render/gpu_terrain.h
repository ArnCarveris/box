/**
 * @file render/gpu_terrain.h
 * @brief Terrain masks, bakes and sampled terrains of the webgpu backend.
 */

#ifndef BOX_RENDER_GPU_TERRAIN_H
#define BOX_RENDER_GPU_TERRAIN_H

#define BOX_GPU_TERRAIN_MESH_KEY (1ull << 32)

#include "gpu.h"
#include "packet_texture_graph.h"

#ifdef BOX_RENDER_WGPU

/** Bytes of the grid of a sampled terrain without cells */
#define BOX_GPU_TERRAIN_SAMPLE_EMPTY (16u)

/** Layers of the field atlas of a terrain grid mesh: the sun and the ambient occlusion of the
 * heights, the shares of the far fields of the Grasses on the terrain and the patches of their
 * variation */
#define BOX_GPU_TERRAIN_BAKE_LAYERS (3)

/** Format of the layers of the field atlas of a terrain grid mesh */
#define BOX_GPU_TERRAIN_BAKE_FORMAT (WGPUTextureFormat_RGBA8Unorm)

/** Texels along the edge of a page of a material cache without its border (TERRAIN_PAGE of
 * terrain.wgsl) */
#define BOX_GPU_TERRAIN_PAGE (128u)

/** Texels of the border around a page, which the anisotropic filter reads beyond its edge */
#define BOX_GPU_TERRAIN_PAGE_BORDER (4u)

/** Pages along the edge of the window of a level of a material cache (TERRAIN_WINDOW) */
#define BOX_GPU_TERRAIN_WINDOW (128)

/** Levels of a material cache at most, two per vector of the origins of its uniforms */
#define BOX_GPU_TERRAIN_CACHE_LEVELS (16)

/** Maps of the pages of a material cache, a target of a page bake and an image of the pool each:
 * the albedo at half its value, the normal and the occlusion, roughness, metallic and height of
 * the TextureLayers, the maps of a palette (box_gpu_terrain_page_format) */
#define BOX_GPU_TERRAIN_PAGE_LAYERS (3)

/** Texels along the edge of a page with its border */
#define BOX_GPU_TERRAIN_PAGE_TEXELS (BOX_GPU_TERRAIN_PAGE + 2u * BOX_GPU_TERRAIN_PAGE_BORDER)

/** Pages across the pool of a cache */
#define BOX_GPU_TERRAIN_POOL_COLUMNS (60)

/** Rows of pages of a pool at most, so its textures stay within 8192 texels */
#define BOX_GPU_TERRAIN_POOL_ROWS (60)

/** Bytes the maps of a pool hold at most, which bound its rows below BOX_GPU_TERRAIN_POOL_ROWS */
#define BOX_GPU_TERRAIN_POOL_BYTES (128u << 20)

/** Pages across and down the scratch images of a page bake pass */
#define BOX_GPU_TERRAIN_SCRATCH_COLUMNS (8u)
#define BOX_GPU_TERRAIN_SCRATCH_ROWS (4u)

/** Bytes of a row of the blocks of the scratch images, BOX_GPU_ROW_ALIGN aligned */
#define BOX_GPU_TERRAIN_BLOCK_ROW \
    ((BOX_GPU_TERRAIN_SCRATCH_COLUMNS * BOX_GPU_TERRAIN_PAGE_TEXELS / 4u * 16u + 255u) & ~255u)

/** Pages a page bake pass bakes at most */
#define BOX_GPU_TERRAIN_SCRATCH_PAGES \
    (BOX_GPU_TERRAIN_SCRATCH_COLUMNS * BOX_GPU_TERRAIN_SCRATCH_ROWS)

/** Read backs of the GPU time of the page bakes in flight at most */
#define BOX_GPU_TERRAIN_TIMINGS (8)

/** Timestamps of a read back of the page bakes of a packet: the start and end of its bake pass
 * and of its encode pass */
#define BOX_GPU_TERRAIN_TIMESTAMPS (4u)

/** Packets after the one that wrote the timestamps of the page bakes before they are resolved:
 * Metal writes the timestamps of a pass when the pass completed, which a resolve in the same or
 * the next command buffer does not wait for */
#define BOX_GPU_TERRAIN_TIMING_DELAY (2)

/** Milliseconds of the GPU the page bakes of the material caches take in a packet that spreads
 * its work at most by default (box_render_gpu_options_t.terrain_bake_ms) */
#define BOX_GPU_TERRAIN_BAKE_MS (1.0f)

/** Milliseconds of the GPU a page bake takes, and those the page bakes of a packet take besides
 * their pages, until the timestamps of the device measured them, or without timestamps */
#define BOX_GPU_TERRAIN_PAGE_MS (0.06f)
#define BOX_GPU_TERRAIN_FIXED_MS (0.08f)

/** Weight the samples of the GPU time of the page bakes keep with every new one */
#define BOX_GPU_TERRAIN_FIT_DECAY (0.95)

/** Times the time the fit gives a sample of the GPU time of the page bakes it counts at most */
#define BOX_GPU_TERRAIN_FIT_OUTLIER (2.0)

/** Times the mean deviation of the samples from the fit the page bakes of a packet leave of
 * their budget, so the packets whose bakes take longer than the fit stay within it too */
#define BOX_GPU_TERRAIN_FIT_MARGIN (2.5)

/** Variance of the pages of the samples, in pages squared, from which the time a page takes is
 * fitted; below it the fit keeps that time and fits only the time besides the pages */
#define BOX_GPU_TERRAIN_FIT_SPREAD (16.0)

/** Milliseconds a page bake takes at least by the fit */
#define BOX_GPU_TERRAIN_PAGE_MS_MIN (0.001)

/** Format of the gust bands of the wind of a material cache */
#define BOX_GPU_TERRAIN_WIND_FORMAT (WGPUTextureFormat_R8Unorm)

/** Texels along the edge of the gust bands, TERRAIN_WIND_TEXELS times TERRAIN_WIND_PERIOD */
#define BOX_GPU_TERRAIN_WIND_SIZE (512u)

/** Pixels of a view along each edge of a pixel of the feedback pass of a material cache
 * (TERRAIN_FEEDBACK_SCALE of terrain.wgsl) */
#define BOX_GPU_TERRAIN_FEEDBACK_SCALE (4u)

/** Format of the image a feedback pass draws into, which nothing reads */
#define BOX_GPU_TERRAIN_FEEDBACK_FORMAT (WGPUTextureFormat_R16Float)

/** Read backs of the wanted pages of a material cache, those in flight and one to map */
#define BOX_GPU_TERRAIN_FEEDBACKS (4)

/** Material caches a packet updates at most */
#define BOX_GPU_TERRAIN_FEEDBACK_CACHES (8)

/** Words of the wanted pages of a material cache, a bit per page of the window of each level */
#define BOX_GPU_TERRAIN_FEEDBACK_WORDS \
    (BOX_GPU_TERRAIN_WINDOW * BOX_GPU_TERRAIN_WINDOW * BOX_GPU_TERRAIN_CACHE_LEVELS / 32)

/** Bindings of the feedback group (group 3 of fs_terrain_feedback): the wanted pages and the
 * depth of the view */
#define BOX_GPU_TERRAIN_FEEDBACK_BINDING (33)
#define BOX_GPU_TERRAIN_FEEDBACK_DEPTH_BINDING (34)

/** What a pipeline of the material cache of a terrain draws (box_gpu_terrain_page_pipeline) */
typedef enum box_gpu_terrain_pass_t {
    BoxGpuTerrainPassPage,      /**< Pages, fs_terrain_page */
    BoxGpuTerrainPassWind,      /**< Gust bands, fs_terrain_wind */
    BoxGpuTerrainPassFeedback   /**< Wanted pages, fs_terrain_feedback */
} box_gpu_terrain_pass_t;

/** Bindings of a material cache in the blend group (terrain.wgsl): the albedo of the pages, their
 * normal, the page table, the gust bands and the occlusion, roughness, metallic and height of the
 * pages; its uniforms are in BlendUniforms */
#define BOX_GPU_BLEND_PAGES (19)
#define BOX_GPU_BLEND_PAGE_NORMAL (20)
#define BOX_GPU_BLEND_PAGE_TABLE (21)
#define BOX_GPU_BLEND_WIND (22)
#define BOX_GPU_BLEND_PAGE_ORMH (23)

/** Parameters of one bake draw, TerrainBakeParams of terrain_bake.wgsl. A page of a material
 * cache and the gust bands give them their own meaning (box_gpu_terrain_cache_bake). */
typedef struct box_gpu_terrain_bake_params_t {
    float cell[4];          /**< Pixel of the first texel of the cell in the scratch, texels along
                             *   its edge, morph: 0 for the tile, 1 for the next coarser level */
    float tile[4];              /**< Horizontal origin, scale and page border */
    float sun[4];           /**< Direction toward the sun, w 1 when there is one */
    float grid[4];          /**< Slot of the tile, floats per row of the heights of a slot,
                             *   texels per row and vertices along an edge */
    uint32_t info[4];           /**< Base offset, instance index and layer mask */
} box_gpu_terrain_bake_params_t;

/** Bytes between the parameters of two bakes, the alignment of a dynamic offset */
#define BOX_GPU_TERRAIN_BAKE_STRIDE (256u)

/** The uniforms of the material cache of a terrain with a biome (TerrainCache of blend.wgsl),
 * 176 bytes */
typedef struct box_gpu_terrain_cache_uniforms_t {
    int32_t origins[BOX_GPU_TERRAIN_CACHE_LEVELS / 2][4]; /**< First page of the window of each
                             *   level, two levels per vector */
    float params[4];        /**< Edge of a texel of level 0 in meters, bias of the level of the
                             *   footprint, anisotropy, levels */
    uint32_t layout[4];     /**< Border of a page, pages across the pages, 1 with pages, 1
                             *   when the normals are ASTC luminance and alpha */
    float wind[4];          /**< Direction of the wind of the gust bands, 1 when made, seconds
                             *   since the cache started that pages fade in from */
} box_gpu_terrain_cache_uniforms_t;

/** A page of the pool of a material cache */
typedef struct box_gpu_terrain_page_t {
    int32_t x;              /**< Column of the page in the grid of pages of its level */
    int32_t z;              /**< Row of the page in that grid */
    int32_t level;          /**< Level, -1 for a free page */
    int64_t used;           /**< Frame of the last packet that wanted it */
    float born;             /**< Seconds since the cache started it was first baked at */
    bool fading;            /**< Its entries in the table have BOX_GPU_TERRAIN_PAGE_FADING */
    bool baked;             /**< It holds its bake */
    bool stale;             /**< What it was baked from changed, it bakes again */
} box_gpu_terrain_page_t;

/** A read back of the pages the fragments of a view wanted of a material cache, with the
 * windows the bits of its pages were relative to */
typedef struct box_gpu_terrain_feedback_t {
    float bias;                 /**< Detail bias used when requesting pages */
    box_gpu_readback_t copy;        /**< The copy of the wanted pages */
    int32_t origins[BOX_GPU_TERRAIN_CACHE_LEVELS][2]; /**< Window of each level */
    int32_t levels;                 /**< Levels */
    uint32_t epoch;                 /**< Start of the cache it was copied in */
} box_gpu_terrain_feedback_t;

/** A tile that draws as the wants of a cache see it */
typedef struct box_gpu_terrain_cache_tile_t {
    float min[2];           /**< Corner of the tile in the frame of the terrain, x and z */
    float max[2];           /**< Opposite corner */
    float low;              /**< Lowest height */
    float high;             /**< Highest height */
    float slope;            /**< Steepest slope it can have */
    uint64_t key;           /**< Level, column and row of the tile */
    uint64_t hash;          /**< Hash of its slot, of the heights and control in it and of its
                             *   morph where it changes the control */
    bool direct;                /**< Whether to shade this tile directly */
} box_gpu_terrain_cache_tile_t;

/** The material cache of a terrain with a biome (gpu_terrain_cache.c): the layers of its palette
 * in pages at levels of texels doubling in size from half a texel of its finest material.
 *
 * A pool holds the pages, and a page table with a window of pages around the camera per level
 * the finest resident level at or above each page. */
typedef struct box_gpu_terrain_cache_t {
    WGPUTexture maps[BOX_GPU_TERRAIN_PAGE_LAYERS]; /**< Maps of the pool */
    WGPUTextureView views[BOX_GPU_TERRAIN_PAGE_LAYERS]; /**< Views of maps */
    uint32_t codec;         /**< Codec the maps are compressed with */
    WGPUTexture table;      /**< Page table, R32Uint, with the seconds each page of the pool was
                             *   born at in the rows after the windows */
    WGPUTextureView table_view; /**< View of the table */
    WGPUTexture wind;       /**< Gust bands, NULL until a far field of a Grass needs them */
    WGPUTextureView wind_view; /**< View of wind */
    float wind_dir[2];      /**< Direction of the wind the gust bands were made for */
    WGPUBuffer staging;     /**< Uniforms and table rows a packet copies from */
    uint64_t staging_size;  /**< Bytes of staging */
    box_gpu_terrain_cache_uniforms_t written; /**< Uniforms the cache holds */
    box_gpu_terrain_page_t *pool; /**< The pages of the pool */
    int32_t capacity;       /**< Pages of the pool */
    int32_t surplus;        /**< Updates in a row the pool held many more pages than wanted */
    int32_t *free;          /**< Free pages of the pool */
    int32_t free_count;     /**< Pages in free */
    ecs_map_t lookup;       /**< Page key (box_gpu_terrain_page_key) to its page plus one */
    box_gpu_terrain_cache_tile_t *drawn; /**< The tiles that drew at the last update,
                                     *   by key */
    int32_t drawn_count;    /**< Tiles in drawn */
    WGPUBuffer params;      /**< Parameters of the page bakes of a packet */
    uint64_t params_size;   /**< Bytes of params */
    WGPUBuffer wind_params; /**< Parameters of the bake of the gust bands */
    WGPUBuffer feedback;    /**< Pages the fragments of the view want, a bit each */
    box_gpu_terrain_feedback_t feedbacks[BOX_GPU_TERRAIN_FEEDBACKS]; /**< Read backs of it */
    int32_t *requested;     /**< Level, column and row of each page the last read back wanted */
    int32_t requested_count; /**< Pages in requested */
    int64_t requested_frame;    /**< Frame of the latest page requests */
    float requested_bias;       /**< Bias used to produce those requests */
    int32_t requested_size; /**< Pages requested holds */
    uint32_t epoch;         /**< Starts of the cache, a read back of another start is dropped */
    WGPUBuffer slots;       /**< Instance slots of the tiles the feedback pass draws */
    uint64_t slots_size;    /**< Bytes of slots */
    uint32_t slot_count;    /**< Tiles in slots */
    int32_t batch;          /**< Batch of the tiles in the packet of the update */
    uint32_t mesh;          /**< Grid mesh of the tiles */
    int32_t view;           /**< Slot of the view that updated it */
    uint32_t *entries;      /**< The page table on the CPU, levels windows */
    uint32_t dirty;         /**< Levels whose rows of the table changed, a bit each */
    int32_t origins[BOX_GPU_TERRAIN_CACHE_LEVELS][2]; /**< Window of each level */
    int32_t levels;         /**< Levels */
    float texel;            /**< Edge of a texel of level 0 in meters */
    float bias;             /**< Bias of the level of the footprint while the pool is full */
    uint64_t content;       /**< Hash of the palette the pages were baked from */
    uint32_t version;       /**< Made again with every texture of the cache, so the blend group
                             *   binds the new ones */
    int64_t frame;          /**< Frame of the last packet that updated it */
    int32_t wanted;         /**< Pages the last update wanted */
    int32_t baked;          /**< Pages the last update baked */
    double start;           /**< Time of the packet the cache started at */
    float now;              /**< Seconds since the cache started of the last update */
    bool fades;             /**< Pages baked by the updates fade in, not the first ones */
    bool direct;                /**< Bypass the page cache for direct shading */
    bool ready;             /**< Every page of the pinned levels under the tiles is resident, so
                             *   the tiles draw (box_gpu_terrain_unshaded) */
} box_gpu_terrain_cache_t;

/** An atlas of the cells of the slots of a terrain grid mesh, made again with more rows when a
 * slot does not fit */
typedef struct box_gpu_terrain_atlas_t {
    WGPUTexture texture;            /**< The atlas, NULL until a tile needs a cell */
    WGPUTextureView view;           /**< View of the atlas */
    uint32_t texels;                /**< Texels along an edge of a tile, the height of a cell */
    uint32_t columns;               /**< Cells across the atlas */
    uint32_t rows;                  /**< Cells down the atlas */
    uint32_t version;               /**< Texture generation taken when the atlas is made again,
                                     *   so the blend groups that bound it bind the new one */
} box_gpu_terrain_atlas_t;

/** What a cell of the bake atlas of a terrain grid mesh was baked from */
typedef struct box_gpu_terrain_bake_key_t {
    uint32_t serials[4];            /**< Serials of the heights, the rough heights, the masks
                                     *   and the coarse masks copied into the slot */
    uint64_t shares;            /**< Hash of material shares */
    uint32_t sun;                   /**< Quantized direction of the sun, 0 for none */
    uint32_t baked;             /**< Mask of layers already baked */
} box_gpu_terrain_bake_key_t;

/** Terrain layers to bake in one draw */
typedef struct box_gpu_terrain_bake_draw_t {
    const box_render_terrain_bake_t *bake; /**< Tile and material parameters */
    box_gpu_mesh_t *mesh;       /**< Grid mesh used by the bake */
    box_gpu_terrain_bake_key_t key; /**< Cache key for the destination */
    uint32_t layers;            /**< Mask of layers to update */
} box_gpu_terrain_bake_draw_t;

/** The slots and atlases of a grid mesh of terrain tiles */
typedef struct box_gpu_terrain_mesh_t {
    uint32_t *serials;              /**< Serials of the heights and of the rough heights copied
                                     *   into each slot of its surface assets, two per slot, 0
                                     *   for none */
    int32_t slots;                  /**< Slots its surface assets hold */
    uint64_t slot_size;             /**< Bytes of a slot */
    box_gpu_terrain_atlas_t masks;  /**< Masks of the tiles, a cell twice as wide as high per
                                     *   slot (box_render_terrain_height_t) */
    uint32_t *mask_serials;         /**< Serials of the masks and the coarse masks copied into
                                     *   each cell, two per slot, 0 for none */
    WGPUTextureFormat mask_format;  /**< Format of the mask atlas, that of the masks */
    box_gpu_terrain_atlas_t control; /**< Control of the tiles with a biome, a cell per slot
                                     *   (box_gpu_terrain_control_layout), RGBA8 */
    uint32_t control_cells;         /**< Cells along an edge of a tile of the control atlas */
    uint32_t control_cell;          /**< Intervals along an edge of a cell of the control atlas */
    uint64_t *control_keys;         /**< Hash of what each cell of the control atlas was resolved
                                     *   from, 0 for none, one per slot */
    uint64_t *control_reported;     /**< Tile and control revision of each cell last handed to
                                     *   the main thread, 0 for none */
    uint32_t *control_serials;      /**< Serial of the resolve of each cell, 0 for none */
    uint32_t texels;                /**< Texels along an edge of the heights of a tile, 0 before
                                     *   its first heights */
    box_gpu_terrain_atlas_t bake;   /**< Bakes of the tiles, BOX_GPU_TERRAIN_BAKE_LAYERS layers,
                                     *   a cell per slot (box_render_terrain_bake_t); the coarse
                                     *   bake right of a bake has half as many intervals */
    box_gpu_terrain_bake_key_t *bake_keys; /**< What each cell was baked from, one per slot */
} box_gpu_terrain_mesh_t;

/** A level of the uniforms of a sampled terrain (TerrainSampleLevel of terrain_sample.wgsl),
 * 32 bytes */
typedef struct box_gpu_terrain_sample_level_t {
    int32_t whole[2];               /**< Absolute x and z of the corner of the window of the
                                     *   level, whole meters */
    float rest[2];                  /**< The rest of the corner below a meter */
    float size;                     /**< Edge of a tile of the level in meters */
    float morph[2];                 /**< Distances of the focus from the center of a tile where
                                     *   its morph starts and ends */
    uint32_t first;                 /**< Index of the first cell of the level in the grid */
} box_gpu_terrain_sample_level_t;

/** The uniforms of a sampled terrain (TerrainSampleParams of terrain_sample.wgsl), 640 bytes */
typedef struct box_gpu_terrain_sample_params_t {
    uint32_t counts[4];             /**< Levels, cells along an edge of a window, vertices along
                                     *   an edge of a tile, foci */
    uint32_t layout[4];             /**< Floats of a row of the heights of a slot, floats of a
                                     *   slot, texels along an edge of the masks of a tile (0
                                     *   without masks), cells across the mask atlas */
    int32_t origin_whole[2];    /**< Integral part of the horizontal origin */
    float extent_z;             /**< Half extent along Z */
    uint32_t controls;          /**< Packed control grid settings */
    float origin[4];                /**< The rest of x and z, the extent of a bounded terrain and
                                     *   the y of the frame of the terrain relative to the render
                                     *   origin */
    float foci[4][4];               /**< Two foci per vec4, x and z relative to the corner of the
                                     *   window of level 0 */
    box_gpu_terrain_sample_level_t levels[BOX_RENDER_TERRAIN_LEVELS]; /**< The levels */
} box_gpu_terrain_sample_params_t;

/** The bindings of a terrain with TerrainSampled (box_gpu_terrain_samples) */
typedef struct box_gpu_terrain_sample_t {
    WGPUBuffer params;              /**< Uniform buffer of the params */
    WGPUBuffer grid;                /**< Storage buffer of the cells */
    uint64_t grid_size;             /**< Bytes of grid */
    box_gpu_terrain_sample_params_t written; /**< The params params holds */
    uint32_t *cells;                /**< The cells grid holds */
    int32_t cell_count;             /**< Cells in cells */
    box_gpu_group_t group;          /**< The bind group of terrain_sample_layout */
    int64_t frame;                  /**< Frame of the last packet that sampled the terrain */
} box_gpu_terrain_sample_t;

/** Backend state of the terrains: their sampling, the walk of the tiles of the last packet
 * and the bakes of a packet */
typedef struct box_gpu_terrain_t {
    box_terrain_plan_t plan;    /**< Frame budget and estimates for terrain work */
    box_terrain_work_t history[BOX_GPU_PROFILE_SLOTS]; /**< Work counters for profiled frames */
    WGPUBindGroupLayout sample_layout; /**< Bind group layout of a sampled terrain
                                     *   (terrain_sample.wgsl), compute, vertex and fragment */
    ecs_map_t samples;              /**< Terrain entity to its box_gpu_terrain_sample_t, the
                                     *   terrains the last packet sampled */
    WGPUBuffer none_params;         /**< Zero params of the sampled terrain of no terrain */
    WGPUBuffer none_grid;           /**< Empty grid of the sampled terrain of no terrain */
    WGPUBindGroup none;             /**< Binds them, the sampled terrain of terrain 0 */
    box_render_terrain_height_t *tiles; /**< The terrain tiles of the last packet whose
                                     *   heights and masks were walked (box_gpu_terrain_heights) */
    int32_t tile_count;             /**< Tiles in tiles, -1 before the first walk */
    ecs_map_t tile_inputs;      /**< Inputs that invalidate tile stacks */
    bool tiles_dirty;           /**< Whether tile inputs need another update */
    uint64_t tile_stacks;           /**< Hash of the stacks of the packet of that walk */
    WGPUBindGroupLayout bake_layout; /**< Group 3 of the terrain bake pipelines: the
                                     *   terrain indices and the parameters of a bake, made on
                                     *   first use */
    const box_gpu_layout_t *bake_layouts[2]; /**< Layouts of the terrain bakes of the blend
                                     *   and the blend layers variants */
    WGPUBuffer bake_params;         /**< Parameters of the bakes of a packet, one per draw at
                                     *   a dynamic offset */
    uint64_t bake_params_size;      /**< Bytes of bake_params */
    WGPUBuffer bake_index;          /**< Terrain indices of the bakes of a packet */
    uint64_t bake_index_size;       /**< Bytes of bake_index */
    WGPUTexture scratch;            /**< Image the bakes of a packet render into before
                                     *   they are copied into the bake atlases, which the
                                     *   material groups of the bakes sample */
    WGPUTextureView scratch_layers[3]; /**< View of each layer of the scratch */
    uint32_t scratch_texels;        /**< Texels of the bakes of a cell of the scratch */
    uint32_t scratch_columns;       /**< Cells across the scratch */
    WGPUTexture page_scratch[BOX_GPU_TERRAIN_SCRATCH_ROWS][BOX_GPU_TERRAIN_PAGE_LAYERS]; /**<
                                 *   Temporary map images for each row of pages before copying or
                                 *   encoding into the pools */
    WGPUTextureView page_targets[BOX_GPU_TERRAIN_SCRATCH_ROWS][BOX_GPU_TERRAIN_PAGE_LAYERS]; /**<
                                     *   Targets of the page bakes */
    WGPUBindGroup page_source[BOX_GPU_TERRAIN_SCRATCH_ROWS]; /**< Group of the encode dispatch
                                     *   of each scratch: its images and page_encoded */
    WGPUBindGroupLayout encode_layout; /**< Layout of page_source */
    WGPUPipelineLayout encode_pipeline_layout; /**< Pipeline layout of the encode dispatch */
    box_gpu_compute_set_t encoders; /**< Encode dispatch of the maps with BC, then with ASTC
                                     *   (box_gpu_terrain_page_encode) */
    WGPUBuffer page_encoded;        /**< The blocks of every map of the scratch */
    WGPUQuerySet page_queries;      /**< BOX_GPU_TERRAIN_TIMESTAMPS timestamps per read back,
                                     *   NULL without the feature */
    WGPUBuffer page_resolve;        /**< The resolved timestamps */
    box_gpu_readback_t page_reads[BOX_GPU_TERRAIN_TIMINGS]; /**< Read backs of the timestamps */
    int64_t page_frames[BOX_GPU_TERRAIN_TIMINGS]; /**< Packet whose bakes wrote the timestamps of
                                     *   each read back */
    int32_t page_counts[BOX_GPU_TERRAIN_TIMINGS]; /**< Pages each read back timed, 0 for a free
                                     *   one; a free read back with pages waits for its resolve */
    bool page_encodes[BOX_GPU_TERRAIN_TIMINGS]; /**< Each read back timed an encode pass */
    double page_fit[6];             /**< Decayed sums of the samples of the GPU time of the page
                                     *   bakes: weight, pages, pages squared, milliseconds, pages
                                     *   times milliseconds and deviation from the fit */
    float page_ms;                  /**< Milliseconds of the GPU a page bake takes, fitted to the
                                     *   samples, else BOX_GPU_TERRAIN_PAGE_MS */
    float fixed_ms;                 /**< Milliseconds of the GPU the page bakes of a packet take
                                     *   besides their pages, fitted, else
                                     *   BOX_GPU_TERRAIN_FIXED_MS */
    float margin_ms;                /**< Milliseconds of the budget the page bakes of a packet
                                     *   leave, BOX_GPU_TERRAIN_FIT_MARGIN times the mean
                                     *   deviation of the samples from the fit, 0 without them */
    float budget_ms;                /**< Milliseconds of the budget of the page bakes the caches
                                     *   updated in the packet of cache_frame left */
    WGPUBindGroupLayout feedback_layout; /**< Group 3 of the feedback passes of the material
                                     *   caches: the wanted pages and the depth of the view */
    const box_gpu_layout_t *feedback_layouts[2]; /**< Layouts of the feedback passes of the
                                     *   blend and the blend layers variants */
    WGPUTexture feedback_target;    /**< Image the feedback passes draw into, unread */
    WGPUTextureView feedback_view;  /**< View of feedback_target */
    uint32_t feedback_size[2];      /**< Width and height of feedback_target */
    struct box_gpu_terrain_cache_t *caches[BOX_GPU_TERRAIN_FEEDBACK_CACHES]; /**< The caches
                                     *   the views of the last packet updated */
    int32_t cache_count;            /**< Caches in caches */
    int64_t cache_frame;            /**< Frame of the packet of caches */
    WGPUTextureView bake_empty_view; /**< One texel array the terrain blends without a
                                     *   bake atlas bind */
    struct box_gpu_terrain_resolve_t *resolve; /**< The resolve of the tiles with a biome, made
                                     *   on first use */
} box_gpu_terrain_t;

/** Invalidate terrain work that uses a changed input.
 *
 * @param gpu GPU backend
 * @param key Cache key
 */
static inline void box_gpu_terrain_input_changed(
    box_gpu_t *gpu,
    uint64_t key)
{
    box_gpu_terrain_t *t = gpu->terrain;
    if (t && !t->tiles_dirty && ecs_map_get(&t->tile_inputs, key)) {
        t->tiles_dirty = true;
    }
}

/** Where a cell of the control atlas of a terrain grid mesh keeps the control of a tile, in
 * texels from the corner of the cell: the weights of its cells and of the cells of the next
 * coarser level, cell + 1 texels a cell, and the ids of both. */
typedef struct box_gpu_terrain_control_layout_t {
    uint32_t width;                 /**< Texels across the cell */
    uint32_t height;                /**< Texels down the cell */
    uint32_t coarse[2];             /**< Corner of the weights of the coarse cells */
    uint32_t ids[2];                /**< Corner of the ids of the cells of the tile */
    uint32_t coarse_ids[2];         /**< Corner of the ids of the coarse cells */
} box_gpu_terrain_control_layout_t;

/** Get the layout of a cell of a control atlas, which terrain.wgsl follows.
 *
 * @param cells Cells along an edge of a tile
 * @param cell Intervals along an edge of a cell
 * @param out Receives the layout
 */
void box_gpu_terrain_control_layout(
    uint32_t cells,
    uint32_t cell,
    box_gpu_terrain_control_layout_t *out);

/** Resolve the rule images of a tile with a biome into its cell of the control atlas of its
 * grid mesh when they or its stack changed, or grow the atlas to hold the cell.
 *
 * @param gpu The backend
 * @param packet The packet, with the stacks
 * @param m The grid mesh of the tile
 * @param h The tile, with a stack
 * @param grow Make the atlas hold the cell instead of resolving
 * @return Whether the tile is resolved, false while a pipeline or an image is missing
 */
bool box_gpu_terrain_resolve_tile(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    box_gpu_mesh_t *m,
    const box_render_terrain_height_t *h,
    bool grow);

/** Create the resolve state of the backend, without its device objects.
 *
 * @param gpu The backend, with its terrain state
 */
void box_gpu_terrain_resolve_init(
    box_gpu_t *gpu);

/** Get the size of an atlas of cells, a cell per slot, grown to hold the cell of a slot: as
 * many columns as the device fits, up to a most, and twice the rows, at least the row of the
 * slot.
 *
 * @param gpu The backend
 * @param slot The slot
 * @param width Texels across a cell
 * @param height Texels down a cell
 * @param most_columns Most columns
 * @param what What the cells hold, for the error of an atlas the device does not fit
 * @param columns Receives the columns
 * @param rows Rows of the atlas, 0 for none, receives the rows of the grown atlas
 * @return Whether the device fits the grown atlas
 */
bool box_gpu_terrain_atlas_grow(
    box_gpu_t *gpu,
    uint32_t slot,
    uint32_t width,
    uint32_t height,
    uint32_t most_columns,
    const char *what,
    uint32_t *columns,
    uint32_t *rows);

/** Most cells across the mask and control atlases of a grid mesh */
#define BOX_GPU_TERRAIN_MASK_COLUMNS (16u)

/** Start the resolves of a packet: deliver the readbacks of the resolves before and copy the
 * controls the tests requested.
 *
 * @param gpu The backend
 */
void box_gpu_terrain_resolve_begin(
    box_gpu_t *gpu);

/** End the resolves of a packet: submit them and copy the deficits of the tiles resolved.
 *
 * @param gpu The backend
 */
void box_gpu_terrain_resolve_end(
    box_gpu_t *gpu);

/** Release the resolve state of the backend.
 *
 * @param gpu The backend
 */
void box_gpu_terrain_resolve_fini(
    box_gpu_t *gpu);

/** Copy the heights of the terrain tiles of a packet into the surface assets of their grid
 * meshes (box_render_terrain_height_t): the assets of a mesh grow to hold its highest slot, and
 * a slot is copied when the image of its texture changed since it was copied there.
 *
 * @param gpu The backend
 * @param packet The packet
 */
void box_gpu_terrain_heights(
    box_gpu_t *gpu,
    const box_render_packet_t *packet);

/** Bake the field of the terrain tiles of a packet that changed into the field atlases of their
 * grid meshes (box_render_terrain_bake_t), once per packet, with the view group of the first
 * view that draws their scene, and update their material caches (box_gpu_terrain_cache_update).
 *
 * @param gpu The backend
 * @param encoder The encoder of the frame
 * @param packet The packet
 * @param v The view
 * @param group The bind group of the view
 * @param slot Slot of the view in the view buffer
 * @param width Width the view renders at
 * @param height Height the view renders at
 */
void box_gpu_terrain_bake(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    const box_render_packet_t *packet,
    const box_render_view_t *v,
    WGPUBindGroup group,
    int32_t slot,
    uint32_t width,
    uint32_t height);

/** Make the bind group layout of the bakes and the pipeline layouts of both variants, once.
 *
 * @param gpu The backend
 */
void box_gpu_terrain_bake_layouts(
    box_gpu_t *gpu);

/** Make the bind group of the bakes of a grid mesh: the parameters of the bakes, the terrain
 * indices of the packet and the surface assets of the mesh.
 *
 * @param gpu The backend
 * @param m The mesh
 * @param params Uniform buffer of the parameters, BOX_GPU_TERRAIN_BAKE_STRIDE apart
 * @return The group, released by the caller
 */
WGPUBindGroup box_gpu_terrain_bake_group(
    box_gpu_t *gpu,
    const box_gpu_mesh_t *m,
    WGPUBuffer params);

/** Get the texels along an edge of the heights of a tile of a grid mesh with a mask or control
 * atlas, those of its masks or of its heights.
 *
 * @param m The mesh
 * @return Texels, 0 without an atlas
 */
uint32_t box_gpu_terrain_tile_texels(
    const box_gpu_mesh_t *m);

/** Update the material caches of the terrains of a packet in the scene of a view, once per
 * packet with the first view that draws them, after box_gpu_terrain_bake wrote the indices.
 *
 * It bakes the pages the view wants and those that changed within a budget per packet that
 * spreads its work, then copies the page table and uniforms in the order of the encoder.
 *
 * @param gpu The backend
 * @param encoder The encoder of the frame
 * @param packet The packet
 * @param v The view
 * @param group The bind group of the view
 * @param slot Slot of the view in the view buffer
 * @param bases Word offset of each terrain index in the index buffer
 * @param width Width the view renders at
 * @param height Height the view renders at
 */
void box_gpu_terrain_cache_update(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    const box_render_packet_t *packet,
    const box_render_view_t *v,
    WGPUBindGroup group,
    int32_t slot,
    const uint32_t *bases,
    uint32_t width,
    uint32_t height);

/** Get the format a map of the pages of a material cache is stored in: that of the map of a
 * palette compressed with the codec, uncompressed without one.
 *
 * @param codec The codec
 * @param map Map of the pages, below BOX_GPU_TERRAIN_PAGE_LAYERS
 * @return The format
 */
WGPUTextureFormat box_gpu_terrain_page_format(
    uint32_t codec,
    uint32_t map);

/** Get the bytes a texel of the maps of a pool takes with a codec.
 *
 * @param codec The codec of the maps
 * @return Bytes
 */
int64_t box_gpu_terrain_texel_bytes(
    uint32_t codec);
/** Get the pages the pool of a cache holds at most with a codec: the whole rows whose maps fit in
 * BOX_GPU_TERRAIN_POOL_BYTES.
 *
 * @param codec The codec of the maps
 * @return Pages
 */
int32_t box_gpu_terrain_pool_limit(
    uint32_t codec);
/** Get the bytes of the maps of a pool.
 *
 * @param c The cache
 * @return Bytes
 */
int64_t box_gpu_terrain_pool_bytes(
    const box_gpu_terrain_cache_t *c);
/** Make the scratch images of the page bakes of a bake pass with rows of pages and their
 * targets, once, and with a codec the buffer its encode dispatch writes the blocks into and the
 * group it reads the scratch images with. A pass clears and stores only the rows it bakes.
 *
 * @param gpu The backend
 * @param codec The codec of the pool the pages bake for
 * @param rows Rows of pages of the scratch, 1 to BOX_GPU_TERRAIN_SCRATCH_ROWS
 * @return Whether the encode pipelines of the codec exist
 */
bool box_gpu_terrain_page_scratch(
    box_gpu_t *gpu,
    uint32_t codec,
    uint32_t rows);
/** Encode the maps of the first pages of the scratch images into blocks with a codec, written
 * into the buffer of the blocks where the pages are in the scratch, by one dispatch that encodes
 * only the blocks of those pages, from the scratch of as many rows as they take.
 *
 * @param gpu The backend
 * @param encoder The encoder of the frame
 * @param codec The codec
 * @param pages Pages of the scratch to encode
 * @param timing Read back of the timestamps of the pass, -1 for none
 */
void box_gpu_terrain_page_encode(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    uint32_t codec,
    uint32_t pages,
    int32_t timing);
/** Store a page of the scratch images into its page of the pool of a cache, copied from the
 * scratch or, with a codec, from the buffer of its blocks.
 *
 * @param gpu The backend
 * @param encoder The encoder of the frame
 * @param c The cache
 * @param rows Rows of pages of the scratch the page baked into
 * @param x Column of the corner of the page in the scratch in texels
 * @param y Row of the corner of the page in the scratch in texels
 * @param index The page of the pool
 */
void box_gpu_terrain_page_store(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    const box_gpu_terrain_cache_t *c,
    uint32_t rows,
    uint32_t x,
    uint32_t y,
    int32_t index);
/** Copy a page of the maps of a pool into a place of the maps of another.
 *
 * @param encoder The encoder of the frame
 * @param from Maps of the page
 * @param to Maps of the place
 * @param page The page
 * @param place The place
 */
void box_gpu_terrain_page_copy(
    WGPUCommandEncoder encoder,
    WGPUTexture *from,
    WGPUTexture *to,
    int32_t page,
    int32_t place);

/** Take a free read back of the timestamps of the page bakes of a packet when the device has
 * the feature.
 *
 * @param gpu The backend
 * @return The read back, -1 for none
 */
int32_t box_gpu_terrain_timing_begin(
    box_gpu_t *gpu);

/** Get the timestamp writes of the start and end of a pass of the page bakes of a packet.
 *
 * @param timing The read back, -1 for none
 * @param pass The pass: 0 for the bake pass, 1 for the encode pass
 * @param out Receives the writes
 * @param gpu The backend
 * @return out, NULL without a read back
 */
const WGPUPassTimestampWrites* box_gpu_terrain_timing_writes(
    int32_t timing,
    uint32_t pass,
    WGPUPassTimestampWrites *out,
    box_gpu_t *gpu);

/** Mark the timestamps of the page bakes of a packet written, resolved into their read back
 * BOX_GPU_TERRAIN_TIMING_DELAY packets later (box_gpu_terrain_timing_read).
 *
 * @param gpu The backend
 * @param packet The packet
 * @param timing The read back of box_gpu_terrain_timing_begin
 * @param pages Pages the bakes baked
 * @param encoded The bakes had an encode pass
 */
void box_gpu_terrain_timing_end(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    int32_t timing,
    int32_t pages,
    bool encoded);

/** Read bake timestamps at least BOX_GPU_TERRAIN_TIMING_DELAY packets old. Use completed
 * measurements of the bake and encode passes and the number of pages to estimate the fixed and
 * per-page times.
 *
 * @param gpu The backend
 * @param encoder The encoder of the frame
 * @param packet The packet
 */
void box_gpu_terrain_timing_read(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    const box_render_packet_t *packet);

/** Release the scratch images of the page bakes and the blocks of their encode.
 *
 * @param gpu The backend
 */
void box_gpu_terrain_pages_fini(
    box_gpu_t *gpu);

/** Check whether a batch is a terrain whose material cache does not hold every page of its
 * pinned levels yet, which does not draw in the forward passes until it does.
 *
 * @param gpu The backend
 * @param b The batch
 * @return Whether it waits for its cache
 */
bool box_gpu_terrain_unshaded(
    box_gpu_t *gpu,
    const box_render_batch_t *b);

/** Write the entries of a material cache into the entries of a blend group, the placeholders
 * of no cache for the blends without one.
 *
 * @param gpu The backend
 * @param cache The cache, NULL for none
 * @param out Receives 5 entries
 * @return The number of entries
 */
int32_t box_gpu_terrain_cache_entries(
    box_gpu_t *gpu,
    const box_gpu_terrain_cache_t *cache,
    WGPUBindGroupEntry *out);

/** Release a material cache.
 *
 * @param gpu The backend
 * @param cache The cache, NULL for none
 */
void box_gpu_terrain_cache_free(
    box_gpu_t *gpu,
    box_gpu_terrain_cache_t *cache);

/** Draw the tiles of the material caches a view updated in a packet over the depth of the view,
 * at a pixel of every BOX_GPU_TERRAIN_FEEDBACK_SCALE pixels along each edge, so their fragments
 * mark the pages they want, and copy the marks into a read back the next updates take.
 *
 * @param gpu The backend
 * @param encoder The encoder of the frame
 * @param packet The packet
 * @param group The bind group of the view
 * @param slot Slot of the view in the view buffer
 * @param depth Depth of the view, after the passes that draw into it
 * @param width Width the view renders at
 * @param height Height the view renders at
 */
void box_gpu_terrain_cache_feedback(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    const box_render_packet_t *packet,
    WGPUBindGroup group,
    int32_t slot,
    WGPUTextureView depth,
    uint32_t width,
    uint32_t height);

/** Bind the groups of a pass of a material cache over a batch of its tiles and its pipeline
 * (box_gpu_terrain_page_pipeline).
 *
 * @param gpu The backend
 * @param pass The pass
 * @param packet The packet
 * @param b The batch
 * @param m The grid mesh of its tiles
 * @param group The bind group of the view
 * @param view_offset Dynamic offset of the view in it
 * @param kind What the pass draws, a box_gpu_terrain_pass_t
 * @return Whether the pipeline and the groups exist
 */
bool box_gpu_terrain_cache_bind(
    box_gpu_t *gpu,
    WGPURenderPassEncoder pass,
    const box_render_packet_t *packet,
    const box_render_batch_t *b,
    box_gpu_mesh_t *m,
    WGPUBindGroup group,
    uint32_t view_offset,
    int32_t kind);

/** Take the pages the fragments of the view wanted from the newest read back of a material
 * cache that mapped, waiting for those copied in earlier packets when the packet waits for its
 * loads (gpu_terrain_feedback.c).
 *
 * @param gpu The backend
 * @param c The cache
 * @param packet The packet
 */
void box_gpu_terrain_feedback_read(
    box_gpu_t *gpu,
    box_gpu_terrain_cache_t *c,
    const box_render_packet_t *packet);

/** Release the placeholders of no material cache and the target of the feedback passes.
 *
 * @param gpu The backend
 */
void box_gpu_terrain_cache_fini(
    box_gpu_t *gpu);

/** Release the slots and atlases of a terrain grid mesh, when it has them.
 *
 * @param m The mesh
 */
void box_gpu_terrain_mesh_free(
    box_gpu_mesh_t *m);

/** Create the terrain state of the backend (gpu->terrain, published under the lock) with the
 * bind group layout of the sampled terrains (terrain_sample.wgsl).
 *
 * @param gpu The backend
 */
void box_gpu_terrain_init(
    box_gpu_t *gpu);

/** Release the bindings of the sampled terrains and their layout, the layouts, buffers and
 * placeholder of the terrain bakes, and the terrain state of the backend.
 *
 * @param gpu The backend
 */
void box_gpu_terrain_fini(
    box_gpu_t *gpu);

/** Get the field atlas a terrain blend binds and its layout in the BlendUniforms: the view of
 * the field atlas of the grid mesh of the blend, else an empty one.
 *
 * @param gpu The backend
 * @param blend The blend record
 * @param layout Receives texels of a bake | cells across << 16, 0 without an atlas
 * @param version Receives the version of the atlas, 0 without one
 * @return The view
 */
WGPUTextureView box_gpu_terrain_bake_view(
    box_gpu_t *gpu,
    const box_render_texture_blend_t *blend,
    uint32_t *layout,
    uint32_t *version);
/** Write the bindings of the TerrainSampled terrains of a packet (box_render_terrain_sample_t)
 * after box_gpu_terrain_heights copied their heights: params and cells on change (a cell without
 * heights as no tile), the bind group when the grid mesh assets or mask atlas were made again.
 *
 * The bindings of the terrains the packet does not sample are released.
 *
 * @param gpu The backend
 * @param packet The packet
 */
void box_gpu_terrain_samples(
    box_gpu_t *gpu,
    const box_render_packet_t *packet);

/** Run the batches of GPU placement of a packet (gpu_pcg.c) after box_gpu_terrain_samples bound
 * their terrains, and take the records of the batches read back.
 *
 * @param gpu The backend
 * @param packet The packet
 */
void box_gpu_pcg_run(
    box_gpu_t *gpu,
    const box_render_packet_t *packet);

/** Free the GPU placement of the backend.
 *
 * @param gpu The backend
 */
void box_gpu_pcg_fini(
    box_gpu_t *gpu);

/** Get the bind group of a sampled terrain, for the passes whose compute or vertex stages read it
 * with terrain_sample.wgsl at the group of terrain_sample_layout.
 *
 * @param gpu The backend
 * @param terrain The terrain entity, 0 for no terrain: zero params and an empty grid
 * @return The group, valid until the next packet, NULL when the last packet did not sample it
 * or before the terrain state of the backend exists
 */
WGPUBindGroup box_gpu_terrain_sample_group(
    box_gpu_t *gpu,
    ecs_entity_t terrain);

/** Create the state of the ground maps of the scenes (gpu_ground.c).
 *
 * @param gpu The backend
 */
void box_gpu_ground_init(
    box_gpu_t *gpu);

/** Free the state of the ground maps.
 *
 * @param gpu The backend
 */
void box_gpu_ground_fini(
    box_gpu_t *gpu);

/** Count the layer entities whose altitude is above the ground: the ground maps are sampled only
 * while one exists.
 *
 * @param gpu The backend
 * @param was Values the layer had, NULL for a new layer
 * @param values Values it has now, NULL for a released layer
 */
void box_gpu_ground_layers(
    box_gpu_t *gpu,
    const box_render_texture_layer_t *was,
    const box_render_texture_layer_t *values);

/** Sample the ground of the scenes of the packet into their ground maps: the first terrain
 * with TerrainSampled of a scene, in a window around the render origin, when a layer measures
 * its altitude above the ground. After box_gpu_terrain_samples.
 *
 * @param gpu The backend
 * @param packet The packet
 */
void box_gpu_ground_render(
    box_gpu_t *gpu,
    const box_render_packet_t *packet);

/** Write the ground map of a scene into the uniforms of a view (ground, ground_plane).
 *
 * @param gpu The backend
 * @param scene The scene of the view
 * @param origin The render origin
 * @param u The uniforms
 */
void box_gpu_ground_uniforms(
    const box_gpu_t *gpu,
    ecs_entity_t scene,
    const double *origin,
    box_gpu_view_uniforms_t *u);

/** Get the ground map of a scene the view group binds, a 1x1 map without one.
 *
 * @param gpu The backend
 * @param scene The scene of the view
 * @return The view
 */
WGPUTextureView box_gpu_ground_view(
    const box_gpu_t *gpu,
    ecs_entity_t scene);

#endif

#endif
