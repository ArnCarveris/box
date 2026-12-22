/**
 * @file render/gpu_light.h
 * @brief Lights, light clusters, cookies and the view bind group of the webgpu backend.
 */

#ifndef BOX_RENDER_GPU_LIGHT_H
#define BOX_RENDER_GPU_LIGHT_H

#include "gpu.h"

#ifdef BOX_RENDER_WGPU

/** The cluster pass and the light bindings of the views without lights */
typedef struct box_gpu_lights_t {
    WGPUBindGroupLayout cluster_layout; /**< Bind group layout of the cluster pass */
    WGPUPipelineLayout cluster_pipeline_layout; /**< Pipeline layout of the cluster pass */
    box_gpu_compute_set_t cluster;  /**< Cluster pipeline */
    WGPUBuffer none;                /**< Light buffer of a view whose light buffer is missing */
    WGPUBuffer no_probes;           /**< Reflection probe buffer of a cluster pass without probes */
    WGPUBuffer no_clips;            /**< Clip buffer of the views while no element clips */
    WGPUBuffer sector_buffer;       /**< Shading blocks of the sectors of the views of a target,
                                     *   BOX_GPU_SECTORS_SIZE per slot of the view buffer */
    int32_t sector_capacity;        /**< Views the sector buffer holds */
    WGPUBuffer no_sectors;          /**< Zero shading block, bound by views without sectors */
    ecs_vec_t sector_views;         /**< const box_render_view_t*, the view of each slot of the
                                     *   sector buffer in this target */
} box_gpu_lights_t;

/** Mip levels of a window of the baked cookie of clouds, down to one texel */
#define BOX_GPU_COOKIE_MIPS (12)

/** Sets of windows of the baked cookie of clouds the backend keeps at most */
#define BOX_GPU_COOKIE_SETS (16)

/** Views that shade with the baked cookie of clouds the backend places windows for at most */
#define BOX_GPU_COOKIE_READERS (64)

/** A window of the baked cookie of clouds: the optical depth of the clouds of a CloudLayer over
 * a square of the layer, with its mips, in a layer of the texture of its set */
typedef struct box_gpu_cookie_window_t {
    int32_t rate;                   /**< Texels per repeat of the shape, 0 before its bake */
    int64_t start[2];               /**< Texel of the layer the window starts at, wrapped to
                                     *   the repeat of the clouds */
} box_gpu_cookie_window_t;

/** The windows of the baked cookie of clouds the views that read a set read, finest first:
 * one that holds what they see at the resolution of the shape, or windows that hold what they
 * see up to a depth at halved resolutions, down to one that holds all of the clouds */
typedef struct box_gpu_cookie_set_t {
    WGPUTexture texture;            /**< The windows, a layer each, NULL for a free set */
    WGPUTextureView view;           /**< View of every layer and level */
    int32_t layers;                 /**< Layers of the texture */
    WGPUTextureView levels[BOX_GPU_COOKIE_LEVELS][BOX_GPU_COOKIE_MIPS]; /**< View of each
                                     *   level of each layer */
    box_gpu_group_t bake_groups[BOX_GPU_COOKIE_LEVELS]; /**< Group of the bake of each layer */
    box_gpu_group_t mip_groups[BOX_GPU_COOKIE_LEVELS][BOX_GPU_COOKIE_MIPS]; /**< Group of
                                     *   each level of each layer, which reads the one below */
    box_gpu_cookie_window_t windows[BOX_GPU_COOKIE_LEVELS]; /**< The window of each layer */
    int32_t count;                  /**< Windows its views read */
    uint32_t shape;                 /**< Handle of the shape of the clouds */
    uint32_t serial;                /**< Serial of the image of the shape it was baked from */
    float threshold;                /**< Threshold of the clouds it was baked with */
    float softness;                 /**< Softness of the clouds it was baked with */
    int64_t used;                   /**< Packet a view last read it in */
    uint64_t owner;                 /**< View it was last placed for */
} box_gpu_cookie_set_t;

/** The set of windows a view reads the cookie of clouds from */
typedef struct box_gpu_cookie_reader_t {
    uint64_t view;                  /**< The view, 0 for a free reader */
    int64_t seen;                   /**< Packet its set was placed for */
    int32_t set;                    /**< Index of its set, -1 for none */
} box_gpu_cookie_reader_t;

/** The baked cookie of the clouds of a CloudLayer (gpu_cookie.c): the sets of windows the views
 * that shade with it read */
typedef struct box_gpu_cookies_t {
    WGPUBindGroupLayout bake_layout; /**< Bind group layout of the bake */
    WGPUBindGroupLayout mip_layout; /**< Bind group layout of the mips */
    WGPUPipelineLayout bake_pipeline_layout; /**< Pipeline layout of the bake */
    WGPUPipelineLayout mip_pipeline_layout; /**< Pipeline layout of the mips */
    box_gpu_render_stage_t bake_stage; /**< Pipeline of the bake */
    box_gpu_render_stage_t mip_stage; /**< Pipeline of the mips */
    WGPUBuffer uniforms;            /**< Uniforms of the bake of each window of each set */
    box_gpu_cookie_set_t sets[BOX_GPU_COOKIE_SETS]; /**< The sets */
    box_gpu_cookie_reader_t readers[BOX_GPU_COOKIE_READERS]; /**< The views that read them */
    int64_t packet;                 /**< Packet the sets were last placed for */
} box_gpu_cookies_t;

/** Create the view group layout of the forward pass and fog grid compute (no storage textures):
 * view uniforms, lights, clusters, shadows, reflections, aerial perspective, environment, ambient
 * occlusion, cookie, opaque snapshot, planar images, planet lights, water and fog grid.
 *
 * @param gpu The backend
 * @return The layout
 */
WGPUBindGroupLayout box_gpu_light_layout(
    box_gpu_t *gpu);

/** Create the light state of the backend: the layouts of the cluster pass and the empty light
 * buffer.
 *
 * @param gpu The backend
 */
void box_gpu_light_init(
    box_gpu_t *gpu);

/** Release the pipeline, layouts and buffers of the cluster pass and the light state.
 *
 * @param gpu The backend
 */
void box_gpu_light_fini(
    box_gpu_t *gpu);

/** Write the light members of the uniforms of a view.
 *
 * @param gpu The backend
 * @param v The view
 * @param proj Projection of the view for its target
 * @param u The uniforms
 */
void box_gpu_light_uniforms(
    box_gpu_t *gpu,
    const box_render_view_t *v,
    mat4 proj,
    box_gpu_view_uniforms_t *u);

/** Record the cluster pass of a view when it has point or spot lights or reflection probes.
 *
 * @param gpu The backend
 * @param t The target that renders the view
 * @param encoder The encoder of the frame
 * @param v The view
 * @param slot Slot of the view in the view buffer
 * @param group Slot that keeps the bind group of the pass
 */
void box_gpu_light_cluster(
    box_gpu_t *gpu,
    box_gpu_target_t *t,
    WGPUCommandEncoder encoder,
    const box_render_view_t *v,
    int32_t slot,
    box_gpu_group_t *group);

/** Release the cluster state of a view when it went unused for a while.
 *
 * @param gpu The backend
 * @param s The state of the view
 * @param all Release it whether or not it was used
 */
void box_gpu_cluster_purge(
    box_gpu_t *gpu,
    box_gpu_view_state_t *s,
    bool all);

/** Get the cluster buffer of a view in a target, holding at least the budget of the view's
 * lights and probes.
 *
 * A list larger than the view's lights need is kept: it shrinks only in box_gpu_cluster_fit,
 * after it stayed too large for a while, so a light that comes and goes doesn't recreate it.
 *
 * @param gpu The backend
 * @param t The target that renders the view
 * @param v The view
 * @return The buffer
 */
WGPUBuffer box_gpu_cluster_buffer(
    box_gpu_t *gpu,
    box_gpu_target_t *t,
    const box_render_view_t *v);

/** Get the light buffer a view binds.
 *
 * @param gpu The backend
 * @param v The view
 * @param size Receives the bytes of the buffer
 * @return The light buffer of the view, or the empty buffer when the backend lacks it
 */
WGPUBuffer box_gpu_light_binding(
    box_gpu_t *gpu,
    const box_render_view_t *v,
    uint64_t *size);

/** Create the layouts of the baked cookie of clouds.
 *
 * @param gpu The backend
 */
void box_gpu_cookie_init(
    box_gpu_t *gpu);

/** Release the baked cookie of clouds.
 *
 * @param gpu The backend
 */
void box_gpu_cookie_fini(
    box_gpu_t *gpu);

/** Place the windows of the baked cookie of clouds for every view of a target that shades with
 * it, which hold what the view sees, and record the bake of the texels they enter, all of them
 * for a window placed anew. Views whose windows coincide share them.
 *
 * @param gpu The backend
 * @param t The target
 * @param packet The packet
 * @param frame The target of the frame
 * @param encoder The encoder
 */
void box_gpu_cookie_update(
    box_gpu_t *gpu,
    const box_gpu_target_t *t,
    const box_render_packet_t *packet,
    const box_render_target_t *frame,
    WGPUCommandEncoder encoder);

/** Get the set of windows of the baked cookie of clouds a view reads in the packet being drawn.
 *
 * @param gpu The backend
 * @param v The view
 * @return The set, NULL for none
 */
const box_gpu_cookie_set_t* box_gpu_cookie_set(
    const box_gpu_t *gpu,
    const box_render_view_t *v);

/** Write the windows of the baked cookie of clouds a view reads into its uniforms, with the
 * texture coordinate of the finest window the cookie members give.
 *
 * @param s The set the view reads
 * @param v The view
 * @param u The uniforms
 */
void box_gpu_cookie_levels(
    const box_gpu_cookie_set_t *s,
    const box_render_view_t *v,
    box_gpu_view_uniforms_t *u);

/** Write the light cookie members of the uniforms of a view: the LightCookie of its first
 * directional light, applied when the view is lit and the backend has the image of its texture.
 * The probe and reflection captures leave them zero, so they never apply a cookie.
 *
 * @param gpu The backend
 * @param v The view
 * @param u The uniforms
 */
void box_gpu_cookie_uniforms(
    box_gpu_t *gpu,
    const box_render_view_t *v,
    box_gpu_view_uniforms_t *u);

/** Create the bind group of the forward pass of a view with explicit buffers.
 *
 * @param gpu The backend
 * @param t The target whose aerial perspective volume of the view it binds, NULL for the
 * placeholder volume, the black environment, the zero environment SH, the empty shadow atlas,
 * the zero tile records and the white light cookie of the probe and reflection captures
 * @param v The view
 * @param uniforms Buffer with the uniforms, bound with a dynamic offset
 * @param clusters Cluster buffer of the view
 * @param shadow Array view of the shadow map the view samples
 * @param ao Ambient occlusion image of the view (box_gpu_gtao_begin), NULL for the white image
 * @param snapshot Opaque snapshot of the view (box_gpu_transmission_view), NULL for the white
 * image, as the probe and reflection captures bind
 * @param snapshot_depth Depth copy of the opaque snapshot (box_gpu_transmission_depth_view),
 * NULL for the 1x1 depth placeholder, as the probe and reflection captures bind
 * @return The bind group, released by the caller
 */
WGPUBindGroup box_gpu_light_group_with(
    box_gpu_t *gpu,
    box_gpu_target_t *t,
    const box_render_view_t *v,
    WGPUBuffer uniforms,
    WGPUBuffer clusters,
    WGPUTextureView shadow,
    WGPUTextureView ao,
    WGPUTextureView snapshot,
    WGPUTextureView snapshot_depth);

/** Get the bind group of the forward pass of a view: its uniforms, lights, clusters, shadow
 * map, aerial perspective volume, environment, ambient occlusion, shadow atlas, tile records,
 * light cookie and opaque snapshot with its depth copy.
 *
 * @param gpu The backend
 * @param t The target
 * @param v The view
 * @param slot Slot that keeps the group, made again when a bound object changes
 * @param ao Ambient occlusion image of the view (box_gpu_gtao_begin), NULL for the white image
 * @param snapshot Opaque snapshot of the view (box_gpu_transmission_begin), NULL for the white
 * image and the depth placeholder
 * @return The bind group, owned by the slot
 */
WGPUBindGroup box_gpu_light_group(
    box_gpu_t *gpu,
    box_gpu_target_t *t,
    const box_render_view_t *v,
    box_gpu_group_t *slot,
    WGPUTextureView ao,
    const box_gpu_snapshot_t *snapshot);

/** Write the shading blocks of the sectors of the views of a target (box_render_view_t
 * sector_first) into the sector buffer, a slot per view in the order the views were written into
 * the view buffer, and a zero header for a view without one.
 *
 * @param gpu The backend
 * @param packet The packet
 */
void box_gpu_light_sectors(
    box_gpu_t *gpu,
    const box_render_packet_t *packet);

#endif

#endif
