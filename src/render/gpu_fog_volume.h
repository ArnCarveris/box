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

/** Apply the froxel grid the view injected in this packet (box_gpu_fog_volumes_inject), one
 * fullscreen draw that looks the grid up at the depth of each pixel.
 *
 * Replaces the pipeline and the bind group at 1. A draw of the full segment or of the part behind
 * the glass also applies the height fog of the view after the volumes, so the fragments of the
 * opaque image do not fog themselves (BOX_GPU_HEIGHT_FOG_BLENDED).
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

/** Create the layout of the background draws of the height fogs, after the view layout.
 *
 * @param gpu The backend
 */
void box_gpu_height_fog_init(
    box_gpu_t *gpu);

/** Release the pipelines of the background draws of the height fogs.
 *
 * @param gpu The backend
 */
void box_gpu_height_fog_fini(
    box_gpu_t *gpu);

/** Write the height fog of the uniforms of a view, after its fog volumes: none without a
 * HeightFog, else lit by the sun and ambient light of its scene, or colored by the sky of a view
 * that renders the atmosphere the fog refers to, which box_gpu_height_fog_record copies in.
 *
 * In a view with fog volumes the apply draw fogs the opaque image after the volumes and only the
 * fragments drawn after it fog themselves; in any other every fragment does.
 *
 * @param gpu The backend
 * @param v The view
 * @param u The uniforms of the view, its fog volumes written
 */
void box_gpu_height_fog_uniforms(
    box_gpu_t *gpu,
    const box_render_view_t *v,
    box_gpu_view_uniforms_t *u);

/** Record the copy of the fog in scatter color of the atmosphere into the uniforms of a view
 * and of its copy whose blended draws are not fogged by the volumes, after
 * box_gpu_atmosphere_view wrote it, before the passes of the view.
 *
 * @param gpu The backend
 * @param t The target
 * @param encoder The encoder of the frame
 * @param packet The packet
 * @param v The view
 * @param slot Slot of the view in the view buffer
 */
void box_gpu_height_fog_record(
    box_gpu_t *gpu,
    const box_gpu_target_t *t,
    WGPUCommandEncoder encoder,
    const box_render_packet_t *packet,
    const box_render_view_t *v,
    int32_t slot);

/** Fog the background of a view whose fragments all fog themselves (BOX_GPU_HEIGHT_FOG_ALL):
 * one fullscreen triangle at the clear depth, after the sky and the stars, before the blended
 * draws, so the sky takes the fog of a ray that never ends.
 *
 * Replaces the pipeline, keeps the bind group of the view at 0.
 *
 * @param gpu The backend
 * @param pass The render pass of the view, with the bind group of the view at 0
 * @param format The format of the color target
 * @param v The view, which draws in the region of the stencil reference when seen through a warp
 * @param slot Slot of the view in the view buffer, its uniforms written
 * @return Whether the background was fogged
 */
bool box_gpu_height_fog_draw(
    box_gpu_t *gpu,
    WGPURenderPassEncoder pass,
    WGPUTextureFormat format,
    const box_render_view_t *v,
    int32_t slot);

/** Fog the background of a view with the air of the sectors its sky is seen through, as the
 * surfaces outdoors take it: one fullscreen triangle per region that sees a sky, after the sky and
 * the stars, before the height fog.
 *
 * Replaces the pipeline and the stencil reference, keeps the bind group of the view at 0.
 *
 * @param gpu The backend
 * @param pass The render pass of the view, with the bind group of the view at 0
 * @param format The format of the color target
 * @param packet The packet
 * @param v The view
 * @return Whether the background was fogged
 */
bool box_gpu_sector_fog_draw(
    box_gpu_t *gpu,
    WGPURenderPassEncoder pass,
    WGPUTextureFormat format,
    const box_render_packet_t *packet,
    const box_render_view_t *v);

#endif

#endif
