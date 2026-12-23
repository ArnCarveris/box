/**
 * @file render/gpu_shadow.h
 * @brief Internals of the shadow maps and atlases of the webgpu backend, shared by gpu_shadow.c,
 * gpu_shadow_pipeline.c, gpu_shadow_atlas.c and gpu_shadow_capture.c.
 */

#ifndef BOX_RENDER_GPU_SHADOW_H
#define BOX_RENDER_GPU_SHADOW_H

#include "gpu.h"
#include "shadows.h"
#include "packet_light.h"
#include "gpu_forward.h"
#include "gpu_cull.h"

#ifdef BOX_RENDER_WGPU

/** Bytes between the matrices of two cascades, the dynamic offset alignment of webgpu */
#define BOX_GPU_CASCADE_STRIDE (256)

/** Bytes of the uniforms of one cascade, tile or octant of the shadow pass, Cascade of
 * etc/shaders/shadow.wgsl: the matrix, the light of a point light tile and its octant, its near
 * and far plane, then the render origin (BOX_GPU_SHADOW_ORIGIN) */
#define BOX_GPU_SHADOW_UNIFORM_SIZE (sizeof(mat4) + 3 * sizeof(vec4))

/** Byte offset of the render origin in the uniforms of a cascade, tile
 * or octant, as box_gpu_origin_split packs it */
#define BOX_GPU_SHADOW_ORIGIN (sizeof(mat4) + 2 * sizeof(vec4))

/** Depth format of the shadow maps, cleared to 0 and compared with greater for reversed Z */
#define BOX_GPU_SHADOW_FORMAT (WGPUTextureFormat_Depth32Float)

/** Bits of the key of a shadow pipeline (box_gpu_shadow_key): an alpha tested caster */
#define BOX_GPU_SHADOW_CUTOUT (1u << 0)

/** An alpha tested caster that blends the layers of a TextureBlend */
#define BOX_GPU_SHADOW_BLEND (1u << 1)

/** A parametric surface */
#define BOX_GPU_SHADOW_SURFACE (1u << 2)

/** A caster whose vertex stage moves the vertices by the WindSway of their material (the
 * material_wind constant), as the mesh shaders do */
#define BOX_GPU_SHADOW_WIND (1u << 3)

/** An alpha tested or swaying caster that reads the per vertex data of its mesh for its
 * VertexReveal or the pivots of its WindSway (the _data entry points, a third vertex buffer) */
#define BOX_GPU_SHADOW_DATA (1u << 4)

/** A caster with a DrawRange: both stages have the draw_range constant and a plain caster
 * discards with fs_range. Not of the point light octants */
#define BOX_GPU_SHADOW_RANGE (1u << 5)

/** An impostor card, drawn with vs_impostor and fs_impostor from the frame of its atlases
 * nearest the light. Not of the point light octants */
#define BOX_GPU_SHADOW_IMPOSTOR (1u << 6)

/** A caster of the octants of a point light tile */
#define BOX_GPU_SHADOW_POINT (1u << 7)

/** Shadow key bit of the pooled draws of casters, which pull their vertices (vs_pool and its
 * surface, data and alpha tested variants) */
#define BOX_GPU_SHADOW_POOLED (1u << 8)

#define BOX_GPU_SHADOW_BASE_COUNT (6)

/** Shadow pipeline keys */
#define BOX_GPU_SHADOW_KEYS (512)

/** Edge in texels of the shadow map of the probe captures */
#define BOX_GPU_CAPTURE_SHADOW_RESOLUTION (2048)

/** Texels the capture cascade reaches beyond the bounding sphere of the static bounds, at least
 * the filter footprint and normal offset of the capture lookup (box_gpu_shadow_margin) */
#define BOX_GPU_CAPTURE_SHADOW_MARGIN (8)

/** The shadow atlas of a scene: the depth texture its spot and point light tiles render into */
typedef struct box_gpu_atlas_t {
    WGPUTexture texture;            /**< BOX_GPU_SHADOW_FORMAT, resolution squared */
    WGPUTextureView view;           /**< 2D view, sampled by the forward pass and rendered into */
    int32_t resolution;             /**< Edge of the atlas in texels */
    bool valid;                     /**< Every tile of the last pass rendered, so the tiles that
                                     *   did not change may be kept; false once created */
    int32_t revision;               /**< Revision of the shadow shader its tiles rendered with */
    uint32_t point_shader;          /**< Shadow shader variant its point light tiles rendered
                                     *   with, 0 for none */
    int32_t point_revision;         /**< Revision of that variant */
} box_gpu_atlas_t;

/** Packets a cascade store outlives the last packet that rendered its view */
#define BOX_GPU_CASCADE_STORE_FRAMES (16)

/** A shadow map: a BOX_GPU_SHADOW_FORMAT texture with a layer per cascade */
typedef struct box_gpu_shadow_map_t {
    WGPUTexture texture;            /**< The texture, NULL before it exists */
    WGPUTextureView array;          /**< Array view, which the shadow lookups sample */
    WGPUTextureView layers[BOX_RENDER_SHADOW_CASCADES]; /**< View of each layer, which the
                                     *   casters render into */
    int32_t resolution;             /**< Edge of a layer in texels, 0 before it exists */
    int32_t cascades;               /**< Layers */
} box_gpu_shadow_map_t;

/** Uniform blocks of BOX_GPU_CASCADE_STRIDE bytes the shadow passes bind one of through
 * box_gpu_shadows_t.layout at a dynamic offset (box_gpu_shadow_blocks_upload) */
typedef struct box_gpu_shadow_blocks_t {
    WGPUBuffer buffer;              /**< The blocks, NULL before the first upload */
    box_gpu_group_t group;          /**< Binds a block of the buffer */
    ecs_vec_t data;                 /**< uint8_t, the bytes of the blocks of the packet */
    int32_t capacity;               /**< Blocks the buffer holds */
    box_gpu_written_t written;      /**< Bytes last written to the buffer */
} box_gpu_shadow_blocks_t;

/** Rectangles of texels a cascade renders its static casters again in per packet at most: more,
 * or more than half its texels, render them whole */
#define BOX_GPU_CASCADE_RECTS (4)

/** Pieces of a rectangle at most, which the wrap of the cache splits it into on each axis */
#define BOX_GPU_CASCADE_PIECES (4 * BOX_GPU_CASCADE_RECTS)

/** Texels of a cascade its wind may move a static caster by at most: its calm reach is this many
 * texels (box_gpu_shadow_dynamic) */
#define BOX_GPU_CASCADE_CALM (0.25f)

/** Index of the cull view of the static casters of a rectangle of a cascade
 * (BOX_GPU_CULL_VIEW_KEY), past those of the cascades and of the copies of the first one */
#define BOX_GPU_CASCADE_STATIC(cascade, rect) (64 + (cascade) * BOX_GPU_CASCADE_RECTS + (rect))

/** Regions of changed casters a cascade store holds until its view renders; more render its
 * cascades whole */
#define BOX_GPU_CASCADE_REGIONS (65536)

/** Uniforms of the pass that restores the static casters of a cascade from its cache into its
 * layer of the shadow map, Restore of etc/shaders/shadow.wgsl */
typedef struct box_gpu_shadow_restore_t {
    uint32_t offset[2];             /**< Texel of the cache that holds texel 0, 0 of the layer */
    uint32_t layer;                 /**< Layer of the cache */
    uint32_t resolution;            /**< Edge of a layer in texels */
    float scale;                    /**< Depth of the layer per depth of the cache */
    float bias;                     /**< Depth of the layer at depth 0 of the cache */
    uint32_t mask;                  /**< First word of the receiver mask of the cascade in the
                                     *   receivers texture plus one, 0 for none */
    uint32_t pad;                   /**< Zero */
} box_gpu_shadow_restore_t;

/** Tiles of a layer of the shadow map along each axis that a restore by the receiver mask of its
 * cascade draws, an instance each, as RESTORE_TILES of etc/shaders/shadow.wgsl */
#define BOX_GPU_SHADOW_RESTORE_TILES (32)

/** A rectangle of texels of a cascade, x0 and y0 included, x1 and y1 excluded; y grows down */
typedef struct box_gpu_cascade_rect_t {
    int32_t x0;                     /**< First column */
    int32_t y0;                     /**< First row */
    int32_t x1;                     /**< Column past the last */
    int32_t y1;                     /**< Row past the last */
} box_gpu_cascade_rect_t;

/** A piece of a rectangle of a cascade in the texels of its cache: the part on one side of the
 * wrap of the cache on each axis */
typedef struct box_gpu_cascade_piece_t {
    int32_t rect;                   /**< Index of its rectangle */
    int32_t block;                  /**< Uniform block of its matrix, which moves the rectangle
                                     *   onto the piece */
    box_gpu_cascade_rect_t texels;  /**< Its texels in the cache */
} box_gpu_cascade_piece_t;

/** What a cascade of a view renders in a packet, which box_gpu_shadow_uniforms plans */
typedef struct box_gpu_cascade_plan_t {
    bool whole;                     /**< The static casters render whole into the cache */
    int32_t rects;                  /**< Rectangles the static casters render in, 0 for none */
    box_gpu_cascade_rect_t rect[BOX_GPU_CASCADE_RECTS]; /**< Those rectangles in the texels of
                                     *   the cascade */
    mat4 frustum[BOX_GPU_CASCADE_RECTS]; /**< World to a clip space of each rectangle, with the
                                     *   depth of the cache, whose planes cull its casters */
    int32_t pieces;                 /**< Pieces of the rectangles */
    box_gpu_cascade_piece_t piece[BOX_GPU_CASCADE_PIECES]; /**< The pieces */
    float lod;                      /**< Distance the static casters pick their levels at */
    float pixels;                   /**< Texels per world unit of the cascade */
    float ortho_height;         /**< Vertical span of the cascade projection */
    float calm;                     /**< Largest wind reach of a static caster, a caster its cache
                                     *   keeps at rest (box_gpu_shadow_dynamic) */
    bool compose;                   /**< Its layer of the shadow map is drawn again: the cache,
                                     *   then the dynamic casters and the grass over it */
    bool dynamic;                   /**< Its dynamic casters draw over the cache */
    int32_t window;                 /**< Uniform block of the matrix of the cascade */
    int32_t restore;                /**< Uniform block of its restore uniforms */
    uint32_t mask;                  /**< First word of the receiver mask that culls its dynamic
                                     *   casters plus one, 0 for none (box_gpu_shadow_mask) */
} box_gpu_cascade_plan_t;

/** What the cache of a cascade holds: the static casters of the light space window of the
 * cascade with the direction it rendered with.
 *
 * A camera that moves scrolls the window over the cache: its texels wrap around the edges of the
 * cache, so the texels that stay in the window keep their place and only the new ones render.
 *
 * The depth of the cache spans twice that of the window it rendered whole with, so the window
 * moves along the light without the cache rendering again until it leaves that span. */
typedef struct box_gpu_cascade_cache_t {
    bool valid;                     /**< The cache holds the static casters of its window */
    float direction[3];             /**< Direction toward the light it rendered with */
    float texel;                    /**< World size of a texel */
    int32_t anchor[2];              /**< Center of the window it last rendered whole with, in
                                     *   texels of light space x and y, which sits at texel 0, 0
                                     *   of the cache */
    int32_t center[2];              /**< Center of the window of the packet in those texels */
    float far_;                     /**< Light space depth of the far plane of the cache */
    float range;                    /**< Depth the cache spans */
    float window_far;               /**< Far plane of the window the shadow map layer holds */
    bool composed;                  /**< The shadow map layer holds the cache of its window */
    bool dynamic;                   /**< That layer holds dynamic casters or grass too */
    bool partial;                   /**< That layer holds the cache only where the receiver mask
                                     *   of its packet marked a texel */
    int64_t refreshed;              /**< Packet that last rendered the cache whole */
} box_gpu_cascade_cache_t;

/** The cascades of a view: the shadow map the forward pass samples and the cache of the static
 * casters of each cascade, which its layer of the shadow map is drawn from with the dynamic
 * casters over it */
typedef struct box_gpu_cascade_store_t {
    int32_t groups;             /**< Number of projection groups */
    int32_t first[BOX_RENDER_SHADOW_CASCADES + 1]; /**< First cascade of each group and final end
                                 *   index */
    ecs_entity_t view;              /**< The view entity */
    ecs_entity_t scene;             /**< Scene of the view, whose regions it takes */
    box_gpu_shadow_map_t map;       /**< The shadow map, sampled by the forward pass */
    box_gpu_shadow_map_t cache;     /**< The cache of the static casters of each cascade */
    box_gpu_cascade_cache_t layers[BOX_RENDER_SHADOW_CASCADES]; /**< What each layer of the
                                     *   cache holds */
    uint64_t key;                   /**< Hash of what the static casters of the cache depend on
                                     *   other than their window: levels of detail and culling */
    int32_t revision;               /**< Revision of the shadow shader the cache rendered with */
    int64_t frame;                  /**< Frame of the last packet that rendered the view */
    ecs_vec_t regions;              /**< box_render_shadow_region_t, the regions of the casters
                                     *   of its scene that changed since its view last rendered */
    bool overflow;                  /**< More regions changed than it holds */
    box_gpu_group_t restore;        /**< Binds a restore block and the cache */
} box_gpu_cascade_store_t;

/** The cascades of a view of the target being drawn */
typedef struct box_gpu_cascade_slot_t {
    int32_t store;                  /**< Index of its cascade store, -1 for none */
    int32_t cascades;               /**< Its cascades */
    box_gpu_cascade_plan_t plans[BOX_RENDER_SHADOW_CASCADES]; /**< What each one renders */
} box_gpu_cascade_slot_t;

#define BOX_GPU_ATLAS_FRUSTUM(tile, octant) ((tile) * BOX_RENDER_SHADOW_OCTANTS + (octant))

/** A draw of the casters of a tile of the last packet, read by box_render_gpu_cull_tile */
typedef struct box_gpu_atlas_read_t {
    int32_t tile;                   /**< Index of the tile in the shadow tiles of the packet */
    uint32_t args;                  /**< Index of its draw arguments */
    uint32_t count;                 /**< Instances it tested */
} box_gpu_atlas_read_t;

/** Bytes of the tile records of a shadow atlas, the uniform array the forward pass binds */
#define BOX_GPU_ATLAS_TILES_SIZE \
    ((uint64_t)BOX_RENDER_SHADOW_TILES * sizeof(box_render_shadow_record_t))

/** The shadow pass, the shadow maps of the views and the probe captures and the shadow atlases
 * of the scenes */
typedef struct box_gpu_shadows_t {
    WGPUBindGroupLayout layout;     /**< Bind group layout of the shadow pass */
    const box_gpu_layout_t *pipeline_layout; /**< Layouts of the shadow pass: the cascade,
                                     *   the instance and the material group */
    box_gpu_pipeline_t *pipelines[BOX_GPU_SHADOW_KEYS]; /**< Retained cascade and point shadow
                                 *   pipelines by key, created on demand by
                                 *   box_gpu_shadow_variant */
    box_gpu_pipeline_t *next[BOX_GPU_SHADOW_BASE_COUNT]; /**< Next available slot per shadow base */
    box_gpu_pipeline_t *point_next[2]; /**< Held entries of the plain and alpha tested point
                                     *   light pipelines of the requested variant while they are
                                     *   created, else NULL */
    int32_t revision;               /**< Revision of the shader the pipelines were made with */
    int32_t requested;              /**< Revision of the shader of the last request */
    const box_gpu_layout_t *blend_layout; /**< Layouts of the alpha tested casters with a
                                     *   TextureBlend: the shadow pass groups and the blend
                                     *   group, NULL until the first one draws */
    uint32_t point_shader;          /**< Handle of the shadow shader variant they were made
                                     *   with, BOX_RENDER_SHADER_SHADOW_CLIP or _SHADOW */
    int32_t point_revision;         /**< Revision of that shader */
    uint32_t point_requested_shader; /**< Handle of the variant of the last request */
    int32_t point_requested;        /**< Revision of that variant */
    WGPUSampler sampler;            /**< Comparison sampler of the shadow lookups */
    WGPUTextureView empty_view;     /**< Shadow map bound by views without shadows */
    ecs_vec_t cascade_stores;       /**< box_gpu_cascade_store_t, the cascades of the views */
    ecs_vec_t cascade_slots;        /**< box_gpu_cascade_slot_t of each view slot of a target */
    box_gpu_shadow_blocks_t cascade_blocks; /**< Matrices and restore uniforms of the cascades
                                     *   of the views of a target, as their plans number them */
    int32_t cascade_block_count;    /**< Blocks the plans of the target use */
    WGPUBindGroupLayout restore_layout; /**< Bind group layout of the restore pass: a restore
                                     *   block and the cache */
    WGPUPipelineLayout restore_pipeline_layout; /**< Pipeline layout of the restore pass */
    box_gpu_pipeline_t *restore;    /**< Held entry of the restore pipeline */
    box_gpu_shadow_map_t capture_map; /**< Shadow map of the probe captures, one cascade */
    box_gpu_shadow_blocks_t capture_blocks; /**< Matrix of the cascade of the captures */
    ecs_map_t atlases;              /**< Handle to box_gpu_atlas_t, the shadow atlases */
    WGPUTextureView no_atlas_view;  /**< Atlas bound by views without spot shadows */
    WGPUBuffer no_tiles;            /**< Zero tile records bound by views without spot shadows */
    box_gpu_shadow_blocks_t tile_blocks; /**< Tile matrices of the atlases of a packet, one
                                     *   block per spot light tile and one per octant of a point
                                     *   light tile */
    ecs_vec_t atlas_blocks;         /**< int32_t, the first block of each tile of a packet */
    ecs_vec_t atlas_renders;        /**< bool, whether each tile of a packet renders: its render
                                     *   flag, or every tile of an atlas that cannot keep them */
    WGPUPipelineLayout clear_layout; /**< Pipeline layout without bind groups */
    box_gpu_pipeline_t *clear;      /**< Held entry of the pipeline that writes depth 0 over the
                                     *   viewport with compare always, which clears a tile of an
                                     *   atlas the pass loads */
    WGPUBuffer atlas_counts;        /**< Copy of the draw arguments the cull of the tiles of the
                                     *   last packet wrote, for box_render_gpu_cull_tile */
    uint64_t atlas_counts_size;     /**< Bytes of that copy */
    ecs_vec_t atlas_reads;          /**< box_gpu_atlas_read_t, the draws of those tiles */
} box_gpu_shadows_t;

/** Write the render origin into the uniforms of a cascade, tile or
 * octant of the shadow pass at BOX_GPU_SHADOW_ORIGIN (box_gpu_origin_split).
 *
 * @param origin Render origin
 * @param block The uniforms of the cascade
 */
void box_gpu_shadow_origin(
    const double origin[3],
    void *block);

/** Get a block of a set of shadow uniform blocks, which grows the bytes of the set to hold it
 * and zeroes the blocks it adds.
 *
 * @param blocks The set
 * @param index Index of the block
 * @return The BOX_GPU_CASCADE_STRIDE bytes of the block
 */
uint8_t* box_gpu_shadow_block(
    box_gpu_shadow_blocks_t *blocks,
    int32_t index);

/** Write the first blocks of a set to its buffer, unless they are the bytes written last. The
 * buffer grows by doubling from a number of blocks, which writes them again.
 *
 * @param gpu The backend
 * @param blocks The set
 * @param count Blocks to write, at most the blocks of the set
 * @param min Blocks of the first buffer
 * @return The bind group of the buffer
 */
WGPUBindGroup box_gpu_shadow_blocks_upload(
    box_gpu_t *gpu,
    box_gpu_shadow_blocks_t *blocks,
    int32_t count,
    int32_t min);

/** Release the buffer, group and bytes of a set of shadow uniform blocks.
 *
 * @param blocks The set
 */
void box_gpu_shadow_blocks_fini(
    box_gpu_shadow_blocks_t *blocks);

/** Release a shadow map and its views.
 *
 * @param map The shadow map
 */
void box_gpu_shadow_map_free(
    box_gpu_shadow_map_t *map);

/** Release the shadow map, cache, regions and restore group of a cascade store.
 *
 * @param store The store
 */
void box_gpu_cascade_store_free(
    box_gpu_cascade_store_t *store);

/** Make a shadow map hold a resolution and a number of cascades: created again with its array
 * view and the view of each layer when either differs, which drops what its layers held.
 *
 * @param gpu The backend
 * @param map The shadow map
 * @param resolution Edge of a layer in texels
 * @param cascades Layers
 * @return Whether the map was created again
 */
bool box_gpu_shadow_map_ensure(
    box_gpu_t *gpu,
    box_gpu_shadow_map_t *map,
    int32_t resolution,
    int32_t cascades);

/** Release a shadow atlas and its view.
 *
 * @param a The atlas
 */
void box_gpu_atlas_free(
    box_gpu_atlas_t *a);

/** Release the shadow pipelines.
 *
 * @param gpu The backend
 */
void box_gpu_shadow_pipelines_fini(
    box_gpu_t *gpu);

/** Get the key of the shadow pipeline of a caster, which applies the rules of the variants: a
 * TextureBlend only for alpha tested casters, per vertex data only for alpha tested or swaying
 * ones, and a DrawRange and impostor cards not for the point light octants.
 *
 * @param gpu The backend
 * @param b The batch of the caster
 * @param point Whether the caster draws into the octants of a point light tile
 * @param alpha Whether its alpha tested casters draw alpha tested
 * @param rest Whether the caster draws at rest, without its wind: into the cache of a cascade
 * @return The key, an index of gpu->shadows->pipelines
 */
uint32_t box_gpu_shadow_key(
    box_gpu_t *gpu,
    const box_render_batch_t *b,
    bool point,
    bool alpha,
    bool rest);

/** Get the shadow pipelines, created again when the shadow shader was recompiled; the previous
 * ones stay until all four new ones exist.
 *
 * @param gpu The backend
 * @return The plain pipeline, NULL while the shader has no module or the first ones are being
 * created; the alpha tested one has key BOX_GPU_SHADOW_CUTOUT, the one that clears a tile is
 * gpu->shadows->clear, the one that restores a cascade from its cache gpu->shadows->restore
 */
WGPURenderPipeline box_gpu_shadow_pipeline(
    box_gpu_t *gpu);

/** Get the pipelines of the octants of the point light tiles, created again when the variant
 * they need changed or its shader was recompiled.
 *
 * They come from the clip distances variant when the device has the feature, it is not forced
 * off and that variant compiled, else from the core variant, which discards.
 *
 * @param gpu The backend
 * @return The plain pipeline, NULL while no variant has a module or the first ones are being
 * created; the alpha tested one has key BOX_GPU_SHADOW_POINT | BOX_GPU_SHADOW_CUTOUT
 */
WGPURenderPipeline box_gpu_shadow_point_pipeline(
    box_gpu_t *gpu);

/** Check whether a caster may draw in a pooled draw of a cascade, whose vertex stage pulls the
 * vertices of its mesh (vs_pool of shadow.wgsl): an opaque mesh caster that is not an impostor or
 * a terrain tile.
 *
 * @param b The batch
 * @return Whether its shadow pipelines have pooled variants
 */
bool box_gpu_shadow_poolable(
    const box_render_batch_t *b);

/** Record the indirect draws of the shadow casters the cull pass kept in a cascade or a tile.
 *
 * Every caster binds the shading stream of its page and draws with the pipeline of its
 * box_gpu_shadow_key, the static casters of a cascade (BOX_GPU_CULL_STATIC) at rest. Plain
 * casters bind the material group of a batch without textures.
 *
 * Alpha tested ones bind the material group of their batch, whose albedo texture they sample, and
 * with a TextureBlend the blend group of their batch, whose layers they blend. Parametric
 * surfaces and casters with a WindSway wait for their pipelines.
 *
 * @param gpu The backend
 * @param pass The shadow pass of the cascade or the atlas
 * @param packet The packet
 * @param cv The cull view of the cascade or the tile
 * @param point Whether the pass draws the octants of a point light tile
 * @param counted Whether the draws count in the shadow draws of the stats, false for the
 * probe captures
 * @return Whether every caster drew with its own pipeline, false when an alpha tested caster
 * drew with the plain one or a parametric surface did not draw while its pipeline is being
 * created
 */
bool box_gpu_shadow_draw(
    box_gpu_t *gpu,
    WGPURenderPassEncoder pass,
    const box_render_packet_t *packet,
    const box_gpu_cull_view_t *cv,
    bool point,
    bool counted);

/** Create the layouts, sampler and empty shadow map of the shadow pass.
 *
 * @param gpu The backend
 */
void box_gpu_shadow_init(
    box_gpu_t *gpu);

/** Release the pipeline, layouts, textures and buffers of the shadow pass.
 *
 * @param gpu The backend
 */
void box_gpu_shadow_fini(
    box_gpu_t *gpu);

/** Start the cascades of the views of a target: forget the plans of the views of the last
 * target and release the cascade stores of the views no packet rendered for
 * BOX_GPU_CASCADE_STORE_FRAMES frames.
 *
 * @param gpu The backend
 * @param frame Frame of the packet
 */
void box_gpu_shadow_begin(
    box_gpu_t *gpu,
    int64_t frame);

/** Hand the regions of the casters that changed in a packet to the cascade stores of their scene,
 * once per packet, whether or not their views render in it; a packet without them recorded
 * empties every cache (box_gpu_shadow_invalidate).
 *
 * @param gpu The backend
 * @param packet The packet
 */
void box_gpu_shadow_regions(
    box_gpu_t *gpu,
    const box_render_packet_t *packet);

/** Make every cascade store render its caches whole: after the render origin moved, or for a
 * packet whose changed casters were not recorded.
 *
 * @param gpu The backend
 */
void box_gpu_shadow_invalidate(
    box_gpu_t *gpu);

/** Check whether a cascade draws a caster in every frame instead of keeping it in its cache: it
 * follows a skin, moves, a DrawRange fades it with the distance to the camera
 * (box_draws_dynamic_caster), or its wind moves it farther than the calm reach of the cascade.
 *
 * Within the calm reach the wind moves the caster less than BOX_GPU_CASCADE_CALM texels of the
 * cascade from its rest pose, the pose its cache holds it in.
 *
 * @param b The batch of the caster
 * @param calm Calm reach of the cascade
 * @param height Orthographic height of the cascade
 * @return Whether it is a dynamic caster of the cascade
 */
bool box_gpu_shadow_dynamic(
    const box_render_batch_t *b,
    float calm,
    float height);

/** Fit the cascades of a view to its projection, plan what each renders in the packet and write
 * the shadow members of its uniforms.
 *
 * A cascade fits a window of light space around its slice of the view frustum. Its cache renders
 * the static casters of the window whole when it is empty, its texel size, casters or shader
 * changed, the window left its depth or the refresh budget picks it for a new light direction.
 *
 * Else the cache renders the strips the window moved onto and the regions of changed casters
 * (box_gpu_shadow_regions); its layer is drawn again when it changed or has dynamic casters.
 *
 * @param gpu The backend
 * @param packet The packet
 * @param v The view
 * @param proj Projection of the camera the view culls with (box_gpu_lens_t)
 * @param slot Slot of the view in the view buffer
 * @param u The uniforms
 */
void box_gpu_shadow_uniforms(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    const box_render_view_t *v,
    mat4 proj,
    int32_t slot,
    box_gpu_view_uniforms_t *u);

/** Get what a cascade of a view renders in the packet, after box_gpu_shadow_uniforms.
 *
 * @param gpu The backend
 * @param slot Slot of the view in the view buffer
 * @param cascade The cascade
 * @return The plan, NULL for a cascade the view does not have
 */
const box_gpu_cascade_plan_t* box_gpu_shadow_plan(
    box_gpu_t *gpu,
    int32_t slot,
    int32_t cascade);

/** Write the cascade matrices of the views of a target into the cascade buffer.
 *
 * @param gpu The backend
 */
void box_gpu_shadow_upload(
    box_gpu_t *gpu);

/** Give a cascade of a view the receiver mask that culls its dynamic casters, after its plan.
 *
 * @param gpu The backend
 * @param slot Slot of the view in the view buffer
 * @param cascade The cascade
 * @param mask First word of the mask in the receivers texture plus one
 */
void box_gpu_shadow_mask(
    box_gpu_t *gpu,
    int32_t slot,
    int32_t cascade,
    uint32_t mask);

/** Record the shadow passes of a view: the static casters of the rectangles each cascade renders
 * into its cache, then the layers of its shadow map that are drawn again, from the cache with the
 * dynamic casters and the grass over it.
 *
 * A cascade whose static casters did not all draw renders them whole in the next packet. A layer
 * drawn again with dynamic casters after the receiver masks of the view were marked restores
 * only the tiles its mask marks, since no lookup of the view reads the others.
 *
 * @param gpu The backend
 * @param encoder The encoder of the frame
 * @param packet The packet with the batches
 * @param index Index of the view in the packet
 * @param slot Slot of the view in the view buffer
 * @param masked Whether the receiver masks of the view were marked before
 */
void box_gpu_shadow_render(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    const box_render_packet_t *packet,
    int32_t index,
    int32_t slot,
    bool masked);

/** Write the uniforms of one cascade of a shadow lookup.
 *
 * @param u The view uniforms
 * @param index The cascade
 * @param cascade The fitted cascade
 * @param depth_bias Depth offset of the comparison in texels
 * @param normal_offset Offset along the geometric normal in texels at grazing light
 * @param resolution Edge of the cascade in texels
 */
void box_gpu_shadow_cascade_uniforms(
    box_gpu_view_uniforms_t *u,
    int32_t index,
    const box_render_cascade_t *cascade,
    float depth_bias,
    float normal_offset,
    int32_t resolution);

/** Write the uniforms of the filter and the cascade choice of a shadow lookup.
 *
 * @param u The view uniforms
 * @param cascades The cascades, 0 without shadows
 * @param filter_size Width of the tent filter in texels, odd
 * @param normal_offset Offset along the geometric normal in texels at grazing light
 * @param blend Blend band at the edge of a cascade in half extents
 * @param resolution Edge of a cascade in texels
 */
void box_gpu_shadow_filter_uniforms(
    box_gpu_view_uniforms_t *u,
    int32_t cascades,
    int32_t filter_size,
    float normal_offset,
    float blend,
    int32_t resolution);

/** Get the texels a position stays away from the edge of the cascade it is looked up in: the
 * reach of the tent filter beyond the position, plus the normal offset.
 *
 * @param filter_size Width of the tent filter in texels, odd
 * @param normal_offset Offset along the geometric normal in texels at grazing light
 * @return The margin in texels
 */
float box_gpu_shadow_margin(
    int32_t filter_size,
    float normal_offset);

/** Fit the cascade of the probe captures around the bounding sphere of static bounds.
 *
 * @param min Minimum corner of the bounds
 * @param max Maximum corner of the bounds
 * @param direction Direction toward the light
 * @param out Receives the cascade
 */
void box_gpu_shadow_capture_fit(
    const float *min,
    const float *max,
    const float *direction,
    box_render_cascade_t *out);

/** Render the casters of the cull view of the capture cascade into the capture shadow map.
 *
 * @param gpu The backend
 * @param encoder The encoder
 * @param packet The packet
 * @param slot Slot of the cull view, whose cascade 0 holds the casters
 * @param cascade The cascade
 * @return The array view the captures sample, the empty map without a shadow pipeline
 */
WGPUTextureView box_gpu_shadow_capture(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    const box_render_packet_t *packet,
    int32_t slot,
    const box_render_cascade_t *cascade);

/** Request the shadow pipelines of the cascades, created on first use, so that a capture that
 * renders the casters can wait for them (box_gpu_pipelines_building), with those the casters of
 * the packet with a TextureBlend or a parametric surface draw with.
 *
 * @param gpu The backend
 * @param packet The packet
 */
void box_gpu_shadow_request(
    box_gpu_t *gpu,
    const box_render_packet_t *packet);

/** Get the shadow map a view samples.
 *
 * @param gpu The backend
 * @param v The view
 * @return The array view of the shadow map of its cascade store, the empty one for a view
 * without shadows or before its store exists
 */
WGPUTextureView box_gpu_shadow_binding(
    box_gpu_t *gpu,
    const box_render_view_t *v);

/** Create, recreate or release the shadow atlas of a scene from a BOX_RENDER_SHADOW_ATLAS
 * resource.
 *
 * @param gpu The backend
 * @param op What happens to the atlas
 * @param handle Handle of the atlas
 * @param desc Its resolution, NULL for a release
 */
void box_gpu_atlas_apply(
    box_gpu_t *gpu,
    box_render_resource_op_t op,
    uint32_t handle,
    const box_render_shadow_atlas_desc_t *desc);

/** Render the tiles of the shadow atlases of a packet, after its probe captures and before its
 * targets, so every forward pass of the packet samples them.
 *
 * The tiles that render (flagged, or all of an atlas that cannot keep them) are culled in one cull
 * pass, then draw in one render pass per atlas with a viewport per tile, which clears all or each
 * rendering tile. A point light tile draws each caster once per octant (8 draws), clipped to it.
 *
 * While the cull pipelines are still compiling the casters draw nothing: the tiles that render stay
 * empty and the atlas does not keep them, so they render again once the pipelines exist.
 *
 * @param gpu The backend
 * @param packet The packet
 */
void box_gpu_atlas_render(
    box_gpu_t *gpu,
    const box_render_packet_t *packet);

/** Narrow the viewport of a pass over an atlas to the part of the depth of a tile that holds the
 * casters of one side of a warp.
 *
 * @param pass The pass
 * @param tile The tile, its side not BOX_RENDER_SHADOW_WHOLE
 */
void box_gpu_atlas_side(
    WGPURenderPassEncoder pass,
    const box_render_shadow_tile_t *tile);

/** Get the shadow atlas and the tile records a view samples.
 *
 * @param gpu The backend
 * @param v The view
 * @param tiles Receives the tile buffer, NULL when the view samples none
 * @return The atlas, NULL when the view has no spot shadows or the backend lacks the atlas or
 *         its tile buffer
 */
const box_gpu_atlas_t* box_gpu_atlas_of(
    box_gpu_t *gpu,
    const box_render_view_t *v,
    WGPUBuffer *tiles);

/** Write the spot shadow members of the uniforms of a view: its tile records and filter, zero
 * when it samples no atlas.
 *
 * @param gpu The backend
 * @param v The view
 * @param u The uniforms
 */
void box_gpu_atlas_uniforms(
    box_gpu_t *gpu,
    const box_render_view_t *v,
    box_gpu_view_uniforms_t *u);

#endif

#endif
