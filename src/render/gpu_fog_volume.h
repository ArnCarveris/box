/**
 * @file render/gpu_fog_volume.h
 * @brief Froxel fog volumes and height fog of the webgpu backend.
 */

#ifndef BOX_RENDER_GPU_FOG_VOLUME_H
#define BOX_RENDER_GPU_FOG_VOLUME_H

#include "gpu.h"

#ifdef BOX_RENDER_WGPU

/** Create the layouts of the fog volume draws, after the view layout.
 *
 * @param gpu The backend
 */
void box_gpu_fog_volumes_init(
    box_gpu_t *gpu);

/** Release the pipelines, layouts and buffer of the fog volume draws.
 *
 * @param gpu The backend
 */
void box_gpu_fog_volumes_fini(
    box_gpu_t *gpu);

/** Release the froxel grid of a view when it drew no fog volumes for a while.
 *
 * @param gpu The backend
 * @param s The state of the view
 * @param all Release it whether or not it was used
 */
void box_gpu_froxels_purge(
    box_gpu_t *gpu,
    box_gpu_view_state_t *s,
    bool all);

/** Start the fog volume passes of a packet, which fill the buffer of the passes from its start,
 * and write the fog volume records of the packet once.
 *
 * @param gpu The backend
 * @param packet The packet
 */
void box_gpu_fog_volumes_begin(
    box_gpu_t *gpu,
    const box_render_packet_t *packet);

/** Check whether a view draws fog volumes: it has records and the shader and its compute
 * pipelines exist, so it injects its grid and its forward pass splits around the apply draw.
 *
 * @param gpu The backend
 * @param v The view
 * @return Whether the view draws its fog volumes in this frame
 */
bool box_gpu_fog_volumes_ready(
    box_gpu_t *gpu,
    const box_render_view_t *v);

/** Light and integrate the froxel grid of a view with fog volumes in a target in one compute pass
 * before its forward pass, after its clusters and shadows (inject and integrate, fog_volume.wgsl).
 * Records nothing without volumes or pipelines; the apply draws of the view then draw nothing.
 *
 * @param gpu The backend
 * @param t The target, whose render size the grid follows
 * @param encoder The encoder of the frame
 * @param packet The packet, which holds the records
 * @param v The view
 * @param group The bind group of the view
 * @param slot Slot of the view in the view buffer
 */
void box_gpu_fog_volumes_inject(
    box_gpu_t *gpu,
    box_gpu_target_t *t,
    WGPUCommandEncoder encoder,
    const box_render_packet_t *packet,
    const box_render_view_t *v,
    WGPUBindGroup group,
    int32_t slot);

/** Fill the froxel grid members of the uniforms of a view in a target (fog_grid and fog_range of
 * the View uniform), with which its blended draws fog themselves (fog_blend.wgsl): the grid slicing
 * of a lit view that draws fog volumes, zero for any other view.
 *
 * @param gpu The backend
 * @param t The target, whose render size the grid follows
 * @param v The view
 * @param u The uniforms of the view
 */
void box_gpu_fog_volumes_uniforms(
    box_gpu_t *gpu,
    box_gpu_target_t *t,
    const box_render_view_t *v,
    box_gpu_view_uniforms_t *u);

/** Get the integrated froxel grid of a view in a target that its view group binds
 * (BOX_GPU_FOG_GRID_BINDING), sized to the grid of this frame for its inject pass to write; a texel
 * of no light and full transmittance for a view that draws no fog volumes or without a target.
 *
 * @param gpu The backend
 * @param t The target, NULL for the captures
 * @param v The view
 * @return The view of the texture
 */
WGPUTextureView box_gpu_fog_volumes_grid_view(
    box_gpu_t *gpu,
    box_gpu_target_t *t,
    const box_render_view_t *v);

/** Append a copy of the uniforms of each view whose blended draws fog themselves, without its
 * fog grid, after the slots of the view buffer written so far (box_gpu_t.view_unfogged). A view
 * with glass binds it for the draws before the fog in front of its glass, which fogs them.
 *
 * @param gpu The backend
 * @param views Views of the target, the first slots of view_data
 * @param count Slots of view_data written so far
 * @return The copies appended
 */
int32_t box_gpu_fog_volumes_unfogged_write(
    box_gpu_t *gpu,
    int32_t views,
    int32_t count);

/** Offset in the view buffer of the uniforms of a view whose blended draws are not fogged.
 *
 * @param gpu The backend
 * @param slot Slot of the view
 * @return The offset of its copy (box_gpu_fog_volumes_unfogged_write), its own without one
 */
uint32_t box_gpu_fog_volumes_unfogged(
    const box_gpu_t *gpu,
    int32_t slot);

/** Segment of the rays of a view a fog volume apply draw takes (Froxel.segment of
 * froxel.wgsl) */
typedef enum box_gpu_fog_segment_t {
    BOX_GPU_FOG_SEGMENT_FULL,       /**< From the camera to the opaque depth */
    BOX_GPU_FOG_SEGMENT_BEHIND,     /**< From the nearest transmissive surface of a pixel to the
                                     *   opaque depth, the full segment where it has none; drawn
                                     *   before the snapshot of transmission */
    BOX_GPU_FOG_SEGMENT_FRONT       /**< From the camera to the nearest transmissive surface of
                                     *   a pixel, nothing where it has none; drawn after the last
                                     *   transmissive draw */
} box_gpu_fog_segment_t;

/** Uniforms of the height fog, matching HeightFog in etc/shaders/include/height_fog.wgsl */
typedef struct box_gpu_height_fog_t {
    float color[4];                 /**< Linear fog color, density */
    float params[4];                /**< Falloff, base height, max opacity, 1 when lit */
    float sun[4];                   /**< Direction toward the sun, 1 when there is one */
    float sun_color[4];             /**< Sun radiance times its inscatter */
    float ambient[4];               /**< Ambient light times its inscatter */
    float atmos[4];                 /**< 1 for the color of the atmosphere, phase g, sun and
                                     *   ambient inscatter */
} box_gpu_height_fog_t;

/** Apply the froxel grid the view injected in this packet (box_gpu_fog_volumes_inject), one
 * fullscreen draw that looks the grid up at the depth of each pixel.
 *
 * Replaces the pipeline and the bind group at 1. A draw of the full segment also applies the height
 * fog of a view whose first effect is one (box_gpu_effects_height_fog), which then skips its pass.
 *
 * @param gpu The backend
 * @param pass The render pass of the view, which reads its depth, with the bind group of the
 * view at 0
 * @param t The target
 * @param format The format of the color target
 * @param packet The packet, which holds the records
 * @param v The view
 * @param depth The depth of the view, read only in the pass
 * @param glass The depth of the nearest transmissive surfaces over the opaque depth
 * (box_gpu_transmission_glass), NULL to apply the full segment
 * @param segment The segment of the rays to apply, FULL without glass
 * @return Whether the volumes were drawn
 */
bool box_gpu_fog_volumes_draw(
    box_gpu_t *gpu,
    WGPURenderPassEncoder pass,
    box_gpu_target_t *t,
    WGPUTextureFormat format,
    const box_render_packet_t *packet,
    const box_render_view_t *v,
    WGPUTextureView depth,
    WGPUTextureView glass,
    box_gpu_fog_segment_t segment);

/** Check whether the apply draw of the fog volumes of a view applied its height fog in this
 * packet, so its fog pass is skipped.
 *
 * @param gpu The backend
 * @param t The target
 * @param v The view
 * @return Whether the height fog was applied
 */
bool box_gpu_fog_volumes_height_fog(
    box_gpu_t *gpu,
    box_gpu_target_t *t,
    const box_render_view_t *v);

#endif

#endif
