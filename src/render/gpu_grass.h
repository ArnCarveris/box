/**
 * @file render/gpu_grass.h
 * @brief What the grass passes of the webgpu backend (gpu_grass.c), the caches of the blades
 * (gpu_grass_cache.c) and their shadows (gpu_grass_shadow.c) share: the caches of the Grass
 * entities, the passes, the config and the frames.
 */

#ifndef BOX_RENDER_GPU_GRASS_H
#define BOX_RENDER_GPU_GRASS_H

#include "gpu.h"
#include "packet_light.h"
#include "packet_terrain.h"

#ifdef BOX_RENDER_WGPU

/** Invocations of a workgroup of the generate dispatch, as GROUP in grass_place.wgsl */
#define BOX_GPU_GRASS_GROUP (128u)

/** Invocations of a workgroup of the validate and patch dispatches */
#define BOX_GPU_GRASS_SLOT_GROUP (64u)

/** Vertex indices a level of detail takes, as GRASS_LOD_VERTICES in grass.wgsl */
#define BOX_GPU_GRASS_LOD_VERTICES (64u)

/** Edge of a patch of the cache in whole meters, as GRASS_PATCH in grass.wgsl */
#define BOX_GPU_GRASS_PATCH (8)

/** Most cells along an edge of a patch */
#define BOX_GPU_GRASS_CELLS_MAX (128)

/** Most patches along an edge of the window of a cache */
#define BOX_GPU_GRASS_PATCHES_MAX (128)

/** Blades of a page of a cache, as GRASS_PAGE in grass.wgsl, the invocations of a workgroup of
 * the cull dispatch */
#define BOX_GPU_GRASS_PAGE (64u)

/** Thinning levels, as GRASS_THIN_LEVELS in grass.wgsl */
#define BOX_GPU_GRASS_THIN_LEVELS (6)

/** Bytes between two frames in the ring, the uniform offset alignment */
#define BOX_GPU_GRASS_FRAME_STRIDE (256u)

/** Fewest and most blades a list of a level holds */
#define BOX_GPU_GRASS_CAPACITY_MIN (4096u)
#define BOX_GPU_GRASS_CAPACITY_MAX (1u << 19)

/** Words of the draws of a mode in the state of a cache, as MODE_WORDS in grass_place.wgsl */
#define BOX_GPU_GRASS_MODE_WORDS (16u)

/** Word of the top of the free stack in the state of a cache and word of its first page */
#define BOX_GPU_GRASS_TOP (48u)
#define BOX_GPU_GRASS_STACK (64u)

/** Words of the work of a cache before the slots generate makes, as WORK_QUEUE in
 * grass_place.wgsl, and word of the workgroups of the cull dispatch of mode 0 */
#define BOX_GPU_GRASS_WORK_QUEUE (64u)
#define BOX_GPU_GRASS_WORK_CULL (4u)

/** Bytes of the counts of a packet: blades kept and drawn per level, the patches and the blades
 * culled by occlusion, then the patches made and their blades */
#define BOX_GPU_GRASS_STATS (48u)

/** Readbacks of the counts in flight at most */
#define BOX_GPU_GRASS_READBACKS (4)

/** The passes of a cache (grass_place.wgsl) */
typedef enum box_gpu_grass_pass_t {
    BOX_GPU_GRASS_VALIDATE,         /**< Find the slots whose patch changed and queue them */
    BOX_GPU_GRASS_GENERATE,         /**< Make the blades of the queued slots */
    BOX_GPU_GRASS_PATCHES,          /**< List the pages of the patches a frame culls */
    BOX_GPU_GRASS_CULL,             /**< Cull their blades into the lists of the frame */
    BOX_GPU_GRASS_COUNT_VISIBLE, /**< Count blades in visible patches */
    BOX_GPU_GRASS_PASSES            /**< Passes */
} box_gpu_grass_pass_t;

/** The lists a frame culls the blades of a cache into, a list per level of detail each */
typedef enum box_gpu_grass_mode_t {
    BOX_GPU_GRASS_VIEW,             /**< Those the view draws */
    BOX_GPU_GRASS_CASTERS,          /**< Those that cast into the cascades of the view */
    BOX_GPU_GRASS_LIGHTS,           /**< Those that cast into the light tiles of the atlas */
    BOX_GPU_GRASS_MODES             /**< Modes */
} box_gpu_grass_mode_t;

/** The config of a Grass in a cache (GrassConfig of grass.wgsl) */
typedef struct box_gpu_grass_config_t {
    float blade[4];                 /**< Shortest, tallest, narrowest and widest blade */
    float base[4];                  /**< Linear color at the base */
    float tip[4];                   /**< Linear color at the tip */
    uint32_t config[4];             /**< Mask channel plus one, terrain, seed, cells along an edge
                                     *   of a patch */
    float shape[4];                 /**< Edge of a clump, how strongly blades follow their
                                     *   clump, variation over the world, height below which
                                     *   blades fold */
    float ground[4];                /**< Lowest and highest local ground, plane, 0 */
    float lod[4];                   /**< Distance the thinning of the view starts at, the blades
                                     *   of the view end at, 0, 0 */
    float slope[4];                 /**< Degrees of the slope of full density, the fade beyond
                                     *   them, 1 when set */
    float altitude[4];              /**< Heights of full density in the frame of the terrain,
                                     *   the fade beyond them, 1 when set */
    uint32_t growth[4];             /**< 1 when the density follows the materials, the salt of
                                     *   the keys of the patches, 0, 0 */
    uint32_t cache[4];              /**< Patches along an edge of the window, pages a slot holds
                                     *   at most, pages of the cache, 0 */
    uint32_t lists[4];              /**< First instance of the lists of each mode */
    uint32_t caps[4];               /**< Instances a list of each mode holds */
    float table[BOX_RENDER_GRASS_SLICES / 2][4]; /**< Share of the density and factor of the
                                     *   height on each slice of the palette, two per vec4 */
} box_gpu_grass_config_t;

_Static_assert(sizeof(box_gpu_grass_config_t) == 720, "GrassConfig of grass.wgsl");

/** What a pass culls or draws the blades of a cache with (GrassFrame of grass.wgsl) */
typedef struct box_gpu_grass_frame_t {
    float view_proj[16];            /**< View projection it culls with or draws into */
    float camera[4];                /**< Local camera, the distance the blades end at */
    int32_t window[4];              /**< Absolute patch of the corner of the window, the mode
                                     *   (box_gpu_grass_mode_t), 0 */
    float corner[4];                /**< Local x and z of the corner of the window, 0, 0 */
    float lod[4];                   /**< Ends of levels 0 and 1, start of the thinning and of
                                     *   the fade of the blades */
    float pixel[4];                 /**< Size of a pixel per meter of distance and its size at
                                     *   any distance, one of them 0 */
    float wind_field[4];            /**< Direction the wind blows toward, local offset of its
                                     *   gust field (GrassWind of grass_wind.wgsl) */
    float wind_strength[4];         /**< Speed, gust, 1 over the gust scale, phase of the sway */
    float wind_time[4];             /**< Phase of the swing and flutter of the blades, 0 */
    float light[4];                 /**< Direction toward a directional light or local position
                                     *   of a spot or point light; 0 directional, 1 spot, 2
                                     *   plus the octant of a point light tile */
    float planes[4];                /**< Near and far plane of a point light tile, 0 */
    float caster[4];                /**< Distance the blades cast within, distance their
                                     *   shadows fade from, reach of the shadows that sweeps
                                     *   the frustum, 1 to cull the blades that cast */
    uint32_t hiz[4];                /**< Width, height and levels of the depth pyramid of the
                                     *   view the cull tests against, 0 levels for none */
} box_gpu_grass_frame_t;

_Static_assert(sizeof(box_gpu_grass_frame_t) == BOX_GPU_GRASS_FRAME_STRIDE,
    "GrassFrame of grass.wgsl");

/** A slot of a cache (GrassSlot of grass_place.wgsl) */
typedef struct box_gpu_grass_slot_t {
    int32_t patch[2];               /**< Absolute patch it holds */
    uint32_t key;                   /**< Key of what its blades grew from */
    uint32_t flags;                 /**< 1 when it holds a patch, plus its level times 2 */
    uint32_t count;                 /**< Blades of the patch */
    uint32_t pages;                 /**< Pages they fill */
    int32_t low;                /**< Quantized lower height of the patch */
    int32_t high;               /**< Quantized upper height of the patch */
} box_gpu_grass_slot_t;

/** A blade of a cache (GrassPacked of grass.wgsl) */
typedef struct box_gpu_grass_blade_t {
    float position[3];              /**< Local position of its base */
    uint32_t facing;                /**< Turns of its facing and lean, unorm16 each */
    uint32_t size;                  /**< Height and width before the distance changes them,
                                     *   float16 each */
    uint32_t look;                  /**< Shade, bend and the phase of its flutter in 8, 12
                                     *   and 12 bits */
    uint32_t tint;                  /**< Color variation over the world, half of it in RGB8,
                                     *   the phase of its clump in the high and its stiffness
                                     *   in the low 4 bits of A */
    uint32_t bits;                  /**< Curl, distance to the center of its clump, share of a
                                     *   pixel it stays at and level in 8, 8, 13 and 3 bits */
} box_gpu_grass_blade_t;

_Static_assert(sizeof(box_gpu_grass_blade_t) == 32, "GrassPacked of grass.wgsl");

/** The blades of a Grass around the camera of a view: the patches of a window of the patches
 * around it, made once when they come into range or what they grow from changes, and the lists
 * of the blades its frames culled */
typedef struct box_gpu_grass_cache_t {
    ecs_entity_t view;              /**< The view entity */
    int64_t frame;                  /**< Frame of the last packet that used it */
    uint32_t n;                     /**< Patches along an edge of the window */
    uint32_t cells;                 /**< Cells along an edge of a patch */
    uint32_t pages;                 /**< Pages a slot holds at most */
    uint32_t pool;                  /**< Pages of the cache */
    uint32_t caps[BOX_GPU_GRASS_MODES]; /**< Instances a list of each mode holds */
    uint32_t lists[BOX_GPU_GRASS_MODES]; /**< First instance of the lists of each mode */
    WGPUBuffer config;              /**< Uniform buffer of its config */
    WGPUBuffer slots;               /**< The slots, n by n */
    WGPUBuffer table;               /**< The pages of each slot */
    WGPUBuffer blades;              /**< The pages of blades */
    WGPUBuffer state;               /**< The draws of the modes and the free stack */
    WGPUBuffer work;                /**< The dispatches of generate and cull, the slots generate
                                     *   makes and the pages cull takes */
    WGPUBuffer instances;           /**< The lists of the modes */
    uint64_t sizes[3];              /**< Bytes of the blades, the work and the instances */
    box_gpu_group_t groups[BOX_GPU_GRASS_PASSES]; /**< Bind the cache to each pass */
    box_gpu_group_t draw_group;     /**< Binds the blades and the lists to the draws */
    box_gpu_grass_config_t written; /**< The config its buffer holds */
    uint64_t key;                   /**< What the last validate saw, 0 before the first */
    float camera[3];                /**< Local camera of the last validate */
    int32_t window[2];              /**< Absolute patch of the corner of its window */
    float corner[2];                /**< Local x and z of that corner */
    uint64_t prepared;          /**< Recording that last prepared this cache */
    uint64_t recorded;              /**< Recording of the last view that culled its blades */
    uint32_t offset;                /**< Offset of the frame of that cull in the ring */
    bool late;                      /**< That view culled them after its depth pyramid */
    uint64_t shadow_recorded;       /**< Recording of the last view that culled those that cast
                                     *   into its cascades */
    box_gpu_grass_frame_t shadow_frame; /**< The frame they were culled with */
    uint64_t lights_recorded;       /**< Recording of the last cull of those that cast into the
                                     *   light tiles */
    box_gpu_grass_frame_t lights_frame; /**< The frame they were culled with */
} box_gpu_grass_cache_t;

/** The caches of a Grass entity */
typedef struct box_gpu_grass_entity_t {
    box_render_grass_t grass;       /**< The Grass of the last packet */
    int64_t frame;                  /**< Frame of the last packet that had it */
    ecs_vec_t caches;               /**< box_gpu_grass_cache_t*, one per view that draws it */
    box_gpu_grass_cache_t *last;    /**< Cache of the last view that culled its blades */
} box_gpu_grass_entity_t;

/** The signatures of the slots of the tiles of a sampled terrain the Grass entities grow on */
typedef struct box_gpu_grass_terrain_t {
    WGPUBuffer buffer;              /**< The signatures, a uint32_t per slot */
    uint32_t *written;              /**< The signatures the buffer holds */
    int32_t count;                  /**< Slots in written */
    uint64_t hash;                  /**< Hash of the signatures */
    int64_t frame;                  /**< Frame of the last packet that had it */
} box_gpu_grass_terrain_t;

/** The grass passes */
typedef struct box_gpu_grass_t {
    WGPUBindGroupLayout layouts[BOX_GPU_GRASS_PASSES]; /**< What each pass of a cache binds */
    WGPUBindGroupLayout draw_layout; /**< Config, frame, blades and lists of a cache */
    WGPUBindGroupLayout hiz_layout; /**< Depth pyramid the cull tests against */
    WGPUBindGroupLayout empty_layout; /**< Layout of the empty group 0 of the cull and the shadow
                                     *   draws */
    WGPUBindGroup empty_group;      /**< The empty group 0 */
    WGPUPipelineLayout pipeline_layouts[BOX_GPU_GRASS_PASSES]; /**< Sampled terrain, then the
                                     *   layout of validate or generate; or the empty group, the
                                     *   layout of patch or cull, then hiz_layout */
    const box_gpu_layout_t *draw_pipeline_layout; /**< View group, then draw_layout */
    WGPUPipelineLayout shadow_pipeline_layout; /**< Empty group, then draw_layout */
    box_gpu_compute_set_t passes;   /**< The pipelines of box_gpu_grass_pass_t */
    box_gpu_pipeline_set_t draws;   /**< Draw pipeline per color format */
    box_gpu_pipeline_set_t shadows; /**< Draw the blades that cast into a cascade or a spot light
                                     *   tile, variant 0, or an octant of a point light tile,
                                     *   variant 1 */
    WGPUBuffer frames;              /**< Ring of the frames of the packet */
    uint32_t frames_capacity;       /**< Frames the ring holds */
    uint32_t frames_used;           /**< Frames the packet wrote */
    WGPUBuffer stats;               /**< Counts of the packet */
    WGPUBuffer no_signatures;       /**< Signatures of the Grass entities on a plane */
    WGPUTextureView no_pyramid_view; /**< Pyramid of the culls that do not test occlusion */
    WGPUBindGroup no_hiz;           /**< Binds it */
    WGPUBindGroup hiz;              /**< Binds the pyramid of the view whose blades are being
                                     *   culled after it, NULL for no_hiz */
    ecs_vec_t hiz_groups;           /**< box_gpu_cached_group_t, the groups of the pyramids */
    ecs_map_t entities;             /**< Grass entity to box_gpu_grass_entity_t */
    ecs_map_t terrains;             /**< Terrain entity to box_gpu_grass_terrain_t */
    uint64_t recording;             /**< Views that culled blades so far */
    const box_render_view_t *view;  /**< View whose blades the last recording culled, NULL when
                                     *   the last view culled none */
    bool active;                    /**< The packet has a Grass */
    box_gpu_readback_t readbacks[BOX_GPU_GRASS_READBACKS]; /**< Copies of the counts */
    int32_t current;                /**< Readback of the packet being rendered, -1 for none */
    uint32_t built[2];              /**< Patches and blades the caches made by the last
                                     *   readback, counts the stats buffer keeps adding to */
} box_gpu_grass_t;

/** Create a buffer.
 *
 * @param gpu The backend
 * @param size Bytes
 * @param usage Usage
 * @return The buffer
 */
WGPUBuffer box_gpu_grass_buffer(
    box_gpu_t *gpu,
    uint64_t size,
    WGPUBufferUsage usage);

/** Make the compute pipelines match the place shader, requested until each exists.
 *
 * @param gpu The backend
 * @return Whether they all exist
 */
bool box_gpu_grass_pipelines(
    box_gpu_t *gpu);

/** Begin the compute pass of a view, whose GPU time the profile adds to the grass time.
 *
 * @param gpu The backend
 * @param encoder The encoder
 * @return The pass
 */
WGPUComputePassEncoder box_gpu_grass_pass(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder);

/** Fill the size of a pixel of a frame of a Grass in a view: per meter of distance with a
 * perspective projection, at any distance with an orthographic one.
 *
 * @param v The view
 * @param lens The camera the view culls with
 * @param u The uniforms of the view
 * @param out The pixel of the frame, the other of its first two values left as it is
 */
void box_gpu_grass_pixel(
    const box_render_view_t *v,
    const box_gpu_lens_t *lens,
    const box_gpu_view_uniforms_t *u,
    float out[4]);

/** Get the blades a list of the view of a Grass holds per level: those of the full density
 * within the end of level 0 and those of the thinned field out to the end of each level, the most
 * of them with room.
 *
 * @param g The Grass
 * @return The blades, a multiple of the workgroup size
 */
uint32_t box_gpu_grass_capacity(
    const box_render_grass_t *g);

/** Get the cache of a Grass for a view, made when the view had none, and made again when the
 * Grass needs another size of it.
 *
 * @param gpu The backend
 * @param s The grass passes
 * @param e The Grass
 * @param view The view entity
 * @return The cache, used in the frame of the Grass
 */
box_gpu_grass_cache_t* box_gpu_grass_cache(
    box_gpu_t *gpu,
    box_gpu_grass_t *s,
    box_gpu_grass_entity_t *e,
    ecs_entity_t view);

/** Find the cache of a Grass for a view.
 *
 * @param e The Grass
 * @param view The view entity
 * @return The cache, NULL when the view has none
 */
box_gpu_grass_cache_t* box_gpu_grass_cache_find(
    const box_gpu_grass_entity_t *e,
    ecs_entity_t view);

/** Release the buffers and groups of a cache and the cache.
 *
 * @param c The cache
 */
void box_gpu_grass_cache_free(
    box_gpu_grass_cache_t *c);

/** Release the caches of the views a packet no longer draws a Grass in.
 *
 * @param e The Grass
 * @param frame Frame of the packet
 */
void box_gpu_grass_cache_sweep(
    box_gpu_grass_entity_t *e,
    int64_t frame);

/** Write the signatures of the slots of the tiles of the terrains the Grass entities of a packet
 * grow on, when they changed, and release those of the terrains it no longer has.
 *
 * @param gpu The backend
 * @param s The grass passes
 * @param packet The packet
 */
void box_gpu_grass_signatures(
    box_gpu_t *gpu,
    box_gpu_grass_t *s,
    const box_render_packet_t *packet);

/** Validate the patches of a cache around a camera in a compute pass and make those that came
 * into range or whose inputs changed, unless nothing they depend on changed since the last time.
 *
 * @param gpu The backend
 * @param s The grass passes
 * @param pass The compute pass
 * @param packet The packet
 * @param e The Grass
 * @param c Its cache
 * @param camera Local position of the camera
 * @return Whether the patches are those of the camera, false without the sampled terrain or room
 * in the ring of frames
 */
bool box_gpu_grass_update(
    box_gpu_t *gpu,
    box_gpu_grass_t *s,
    WGPUComputePassEncoder pass,
    const box_render_packet_t *packet,
    box_gpu_grass_entity_t *e,
    box_gpu_grass_cache_t *c,
    const float camera[3]);

/** Fill the frame of a Grass around the camera of its cache, all but the view projection, the
 * pixel and what the shadows add: the window, the levels of detail out to a distance and wind.
 *
 * @param packet The packet
 * @param e The Grass
 * @param c Its cache
 * @param distance Distance from the camera the blades end at
 * @param mode The lists the frame culls into, box_gpu_grass_mode_t
 * @param out Receives the frame
 */
void box_gpu_grass_frame(
    const box_render_packet_t *packet,
    const box_gpu_grass_entity_t *e,
    const box_gpu_grass_cache_t *c,
    float distance,
    int32_t mode,
    box_gpu_grass_frame_t *out);

/** Write a frame into the ring.
 *
 * @param gpu The backend
 * @param s The grass passes
 * @param frame The frame
 * @param offset Receives its offset in the ring
 * @return Whether it was written, false when the ring is full
 */
bool box_gpu_grass_frame_write(
    box_gpu_t *gpu,
    box_gpu_grass_t *s,
    const box_gpu_grass_frame_t *frame,
    uint32_t *offset);

/** Record the cull of the blades of a cache into the lists of the mode of a frame: the patches
 * in its frustum, then their blades, the draws of the mode emptied first.
 *
 * @param gpu The backend
 * @param s The grass passes, hiz binding the pyramid the frame tests against
 * @param pass The compute pass
 * @param c The cache, updated around the camera of the frame
 * @param frame The frame
 * @param offset Receives the offset of the frame in the ring
 * @return Whether the blades were culled, false when the ring is full
 */
bool box_gpu_grass_cull(
    box_gpu_t *gpu,
    box_gpu_grass_t *s,
    WGPUComputePassEncoder pass,
    box_gpu_grass_cache_t *c,
    const box_gpu_grass_frame_t *frame,
    uint32_t *offset);

/** Record the indirect draws of the levels of a mode of a cache, its draw group bound with a
 * frame of the ring.
 *
 * @param pass The render pass
 * @param c The cache
 * @param mode The lists, box_gpu_grass_mode_t
 * @param offset Offset of the frame in the ring
 * @return Draws recorded
 */
int32_t box_gpu_grass_draws(
    WGPURenderPassEncoder pass,
    const box_gpu_grass_cache_t *c,
    int32_t mode,
    uint32_t offset);

/** Get the blades a list of the blades of a Grass that cast shadows holds per level: those within
 * its shadow distance, the full density within where they thin (box_render_grass_shadow_thin) and
 * the thinned field beyond.
 *
 * @param g The Grass
 * @return The blades, a multiple of the workgroup size, 0 for a Grass that casts no shadows
 */
uint32_t box_gpu_grass_shadow_capacity(
    const box_render_grass_t *g);

/** Record the cull of the blades of a Grass that cast shadows into the cascades of a view in its
 * compute pass, when it casts into any: within its shadow distance, at the coarser levels of the
 * shadows, those whose shadows reach into the frustum of the view.
 *
 * @param gpu The backend
 * @param s The grass passes
 * @param pass The compute pass of the view
 * @param packet The packet
 * @param e The Grass
 * @param c Its cache for the view
 * @param v The view
 * @param lens The camera the view culls with
 * @param u The uniforms of the view
 */
void box_gpu_grass_cull_shadows(
    box_gpu_t *gpu,
    box_gpu_grass_t *s,
    WGPUComputePassEncoder pass,
    const box_render_packet_t *packet,
    box_gpu_grass_entity_t *e,
    box_gpu_grass_cache_t *c,
    const box_render_view_t *v,
    const box_gpu_lens_t *lens,
    const box_gpu_view_uniforms_t *u);

/** Create the layouts of the grass passes: validate and generate read a sampled terrain and
 * write the cache of a Grass, patch and cull read it and write its lists, the draws read the
 * lists and the blades in the vertex stage.
 *
 * @param gpu The backend
 */
void box_gpu_grass_init(
    box_gpu_t *gpu);

/** Release the grass passes, their pipelines and the caches of every Grass.
 *
 * @param gpu The backend
 */
void box_gpu_grass_fini(
    box_gpu_t *gpu);

/** Start the grass work of a packet: publish the blade counts read back, release the caches of
 * the Grass entities and views it no longer has, write the signatures of the tiles of their
 * terrains and zero the counts of the packet.
 *
 * @param gpu The backend
 * @param packet The packet
 */
void box_gpu_grass_begin(
    box_gpu_t *gpu,
    const box_render_packet_t *packet);

/** End the grass work of a packet: copy its blade counts into a readback in the encoder of the
 * frame, marked copied by the next packet and mapped by the one after, when the GPU finished the
 * copy, so every packet reads one back.
 *
 * @param gpu The backend
 * @param packet The packet
 */
void box_gpu_grass_end(
    box_gpu_t *gpu,
    const box_render_packet_t *packet);

/** The blades a Grass culled for the view being drawn */
typedef struct box_gpu_grass_placed_t {
    WGPUBuffer blades;              /**< The blades of its cache (box_gpu_grass_blade_t) */
    uint64_t size;                  /**< Bytes of the blades */
    WGPUBuffer state;               /**< The draws of the modes of its cache, those of the view
                                     *   first, with the first instance of its lists and the
                                     *   instances a list holds */
    WGPUBuffer instances;           /**< The lists of the modes */
    uint64_t instances_size;        /**< Bytes of the lists */
    uint32_t capacity;              /**< Instances a list of the view holds */
} box_gpu_grass_placed_t;

/** Get the Grass entities that culled blades for the view being drawn, after its culls were
 * recorded.
 *
 * @param gpu The backend
 * @param out Receives a box_gpu_grass_placed_t per Grass, cleared first
 */
void box_gpu_grass_placed(
    box_gpu_t *gpu,
    ecs_vec_t *out);

/** Check whether a view draws grass: it is lit, has a depth, is not an impostor frame nor
 * WireframeOnly and its scene has a Grass.
 *
 * @param gpu The backend
 * @param packet The packet
 * @param v The view
 * @return Whether box_gpu_grass_record culls blades for it
 */
bool box_gpu_grass_drawn(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    const box_render_view_t *v);

/** Record the compute pass of the Grass entities of the scene of a view: per Grass the update
 * of its cache around the camera of the view, the cull of the blades that cast into its cascades
 * and, for a view that does not cull by occlusion, of those it draws.
 *
 * A view that culls by occlusion culls those after its depth pyramid
 * (box_gpu_grass_record_late).
 *
 * @param gpu The backend
 * @param encoder The encoder of the frame
 * @param packet The packet
 * @param v The view
 * @param slot Slot of the view in the view buffer, whose uniforms are in view_data
 */
void box_gpu_grass_record(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    const box_render_packet_t *packet,
    const box_render_view_t *v,
    int32_t slot);

/** Get the cascades of the directional light of a view the blades of the Grass entities of its
 * scene cast into, which draw them over their cache in every packet.
 *
 * @param gpu The backend
 * @param packet The packet
 * @param v The view
 * @return Mask of the cascades, bit i for cascade i, 0 when the view draws no grass
 */
uint32_t box_gpu_grass_cascades(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    const box_render_view_t *v);

/** Record the draws of the blades the last box_gpu_grass_record culled for a view that cast into
 * a cascade of the view into the pass of its layer, after its casters: one indirect draw per
 * Grass casting into the cascade and level, with the grass pipeline and groups.
 *
 * @param gpu The backend
 * @param pass The pass of the layer of the cascade
 * @param v The view
 * @param cascade Index of the cascade
 * @param matrix Local world to clip space of the cascade
 * @return Whether a Grass cast into the cascade
 */
bool box_gpu_grass_shadow(
    box_gpu_t *gpu,
    WGPURenderPassEncoder pass,
    const box_render_view_t *v,
    int32_t cascade,
    const float *matrix);

/** Check whether a Grass of a scene casts into the spot and point light tiles of its atlas
 * (Grass.shadow_lights), so its tiles render in every packet.
 *
 * @param gpu The backend
 * @param packet The packet
 * @param scene The scene of the atlas
 * @return Whether a Grass casts into them and the scene has a lit view to cull its blades
 * around
 */
bool box_gpu_grass_lights(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    ecs_entity_t scene);

/** Cull the blades of the Grass entities of the scene of an atlas that cast into its light tiles
 * from the caches of the first lit view of the scene, around its camera, and draw them into each
 * rendering tile after its casters, per octant for point lights.
 *
 * Both passes are timed with the grass passes.
 *
 * @param gpu The backend
 * @param encoder The encoder of the atlas
 * @param packet The packet
 * @param a The atlas of the packet
 * @param renders Whether each of its tiles renders
 * @param target View of the atlas, which the pass loads
 * @param resolution Edge of the atlas in texels
 */
void box_gpu_grass_atlas(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    const box_render_packet_t *packet,
    const box_render_shadow_atlas_t *a,
    const bool *renders,
    WGPUTextureView target,
    int32_t resolution);

/** Record the compute pass that culls the blades the Grass entities of the scene of a view that
 * culls by occlusion draw, after the depth pyramid of what it drew first was built
 * (box_gpu_cull_record_late), the patches and blades hidden behind the pyramid culled.
 *
 * Nothing for another view.
 *
 * @param gpu The backend
 * @param encoder The encoder of the frame
 * @param packet The packet
 * @param v The view, the last box_gpu_grass_record recorded
 * @param slot Slot of the view in the view buffer, whose uniforms are in view_data
 */
void box_gpu_grass_record_late(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    const box_render_packet_t *packet,
    const box_render_view_t *v,
    int32_t slot);

/** Which blades of a view a pass draws (box_gpu_grass_draw) */
typedef enum box_gpu_grass_phase_t {
    BOX_GPU_GRASS_EARLY,            /**< Those culled before the depth pyramid of the view, all
                                     *   of a view that does not cull by occlusion */
    BOX_GPU_GRASS_LATE,             /**< Those culled after it (box_gpu_grass_record_late) */
    BOX_GPU_GRASS_ALL               /**< Both */
} box_gpu_grass_phase_t;

/** Record the draws of the blades a view culled (box_gpu_grass_record, box_gpu_grass_record_late)
 * into one of its forward passes, one indirect draw per Grass and level of detail, writing their
 * depth, which its depth prepass does not draw. Replaces the pipeline and the bind group at 1.
 *
 * @param gpu The backend
 * @param pass The pass, with the bind group of the view at 0
 * @param packet The packet
 * @param v The view
 * @param format Format of the color target
 * @param phase Which of the blades it draws, box_gpu_grass_phase_t
 * @param portal Whether the blades draw only where the stencil holds the portal region of the
 * stencil reference the caller set (box_gpu_portal_stencil_test of the outdoors)
 * @return Whether a blade draw was recorded
 */
bool box_gpu_grass_draw(
    box_gpu_t *gpu,
    WGPURenderPassEncoder pass,
    const box_render_packet_t *packet,
    const box_render_view_t *v,
    WGPUTextureFormat format,
    int32_t phase,
    bool portal);

#endif

#endif
