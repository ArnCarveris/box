/**
 * @file render/gpu_transmission.h
 * @brief Opaque snapshots of transmissive draws of the webgpu backend.
 */

#ifndef BOX_RENDER_GPU_TRANSMISSION_H
#define BOX_RENDER_GPU_TRANSMISSION_H

#include "gpu.h"
#include "gpu_cull.h"

#ifdef BOX_RENDER_WGPU

/** Create the bind group layouts and the white fallbacks of the opaque snapshot of
 * transmission.
 *
 * @param gpu The backend
 */
void box_gpu_transmission_init(
    box_gpu_t *gpu);

/** Release the pipelines and layouts of the opaque snapshot.
 *
 * @param gpu The backend
 */
void box_gpu_transmission_fini(
    box_gpu_t *gpu);

/** Get the opaque snapshot a view copies its image into, when it has a transmissive draw that
 * its cull view does not skip by bounds. The GPU takes it only when the occlusion query its
 * transmissive draws are drawn into right before passes (box_gpu_transmission_record).
 *
 * It has the render size of the target and is shared by the views of the target. A color target
 * that cannot be sampled gets none, logged once, and so does a view before the pipelines of
 * etc/shaders/transmission.wgsl exist: its transmissive draws are not drawn.
 *
 * @param gpu The backend
 * @param t The target
 * @param packet The packet
 * @param slot Slot of the view in the view buffer, whose cull view lists its draws
 * @param source Texture of the color attachment of the view
 * @param format Format of the color attachment of the view
 * @return The snapshot, NULL for none
 */
box_gpu_snapshot_t* box_gpu_transmission_begin(
    box_gpu_t *gpu,
    box_gpu_target_t *t,
    const box_render_packet_t *packet,
    int32_t slot,
    WGPUTexture source,
    WGPUTextureFormat format);

/** Get the view of a snapshot which group 0 of the forward pass binds, every mip.
 *
 * @param gpu The backend
 * @param s The snapshot, NULL for the white fallback
 * @return The view
 */
WGPUTextureView box_gpu_transmission_view(
    box_gpu_t *gpu,
    const box_gpu_snapshot_t *s);

/** Get the depth copy of a snapshot which group 0 of the forward pass binds
 * (opaque_snapshot_depth of mesh.wgsl), R32Float.
 *
 * @param gpu The backend
 * @param s The snapshot, NULL for the 1x1 depth placeholder
 * @return The view
 */
WGPUTextureView box_gpu_transmission_depth_view(
    box_gpu_t *gpu,
    const box_gpu_snapshot_t *s);

/** Get the occlusion queries of a snapshot, one per snapshot of a view in a frame, which the
 * passes of a view that takes it begin and end around the transmissive draws of each snapshot
 * (box_gpu_transmission_probe_pipeline of gpu_forward.h).
 *
 * @param s The snapshot
 * @return The query set
 */
WGPUQuerySet box_gpu_transmission_queries(
    const box_gpu_snapshot_t *s);

/** Snapshots of transmission a view takes at most in a frame (box_gpu_draw_batches), each a color
 * copy, blur pyramid and pass split. 4 covers glass over three layers of glass or blended shapes;
 * beyond it the first and largest others are taken (box_gpu_transmission_plan). */
#define BOX_GPU_TRANSMISSION_SNAPSHOTS (4)

/** Plan the snapshots of a view before its draws (box_gpu_draw_batches).
 *
 * Transmissive pipelines do not blend: a draw replaces the image under it with its snapshot. The
 * first transmissive draw takes one, a later one when a draw since the last overlaps it by screen
 * bounds (box_render_batch_t.screen) or has none; the particles count as covering the view.
 *
 * Water takes none for earlier water: the water of a scene shares the snapshot of the first. Past
 * BOX_GPU_TRANSMISSION_SNAPSHOTS the first is taken and the rest go to the draws covering most of
 * the image, the later of equal ones; the draws in between sample an older snapshot.
 *
 * @param gpu The backend
 * @param t The target, whose size gives the image of the view
 * @param packet The packet
 * @param v The view
 * @param cv The cull view of the view, NULL for none
 * @param plan Receives the draws the snapshots are taken before, ascending, at most
 * BOX_GPU_TRANSMISSION_SNAPSHOTS
 * @return The snapshots planned
 */
int32_t box_gpu_transmission_plan(
    box_gpu_t *gpu,
    const box_gpu_target_t *t,
    const box_render_packet_t *packet,
    const box_render_view_t *v,
    const box_gpu_cull_view_t *cv,
    int32_t *plan);

/** Take a snapshot of a view when a fragment of the transmissive draws of its occlusion query
 * passed, between the render pass that ended the query and the next. The gate dispatch of
 * etc/shaders/transmission.wgsl reads the resolved query and sizes the indirect dispatches.
 *
 * They copy the color of the view into mip 0, the depth with the first snapshot of the view
 * taken in the frame, and blur every mip the roughness of the transmissive draws samples from
 * the one below (a Jimenez 13 tap downsample), with no workgroups when no fragment passed.
 *
 * @param gpu The backend
 * @param s The snapshot
 * @param encoder The encoder of the frame
 * @param index The snapshot of the view in the frame, the index of its query
 */
void box_gpu_transmission_record(
    box_gpu_t *gpu,
    box_gpu_snapshot_t *s,
    WGPUCommandEncoder encoder,
    int32_t index);

/** Copy the depth of a view into the glass depth of its snapshot, created on first use, for
 * the depth only pass of its transmissive draws that splits its fog volumes
 * (box_gpu_fog_volumes_draw). Called between two render passes.
 *
 * @param gpu The backend
 * @param s The snapshot of the view
 * @param encoder The encoder of the frame
 * @param depth Texture of the depth attachment of the view (CopySrc), the size of the snapshot
 * @param attachment Receives the depth and stencil view of the glass depth, which the
 * transmissive draws then write
 * @return The depth aspect view of the glass depth, which the fog volumes sample
 */
WGPUTextureView box_gpu_transmission_glass(
    box_gpu_t *gpu,
    box_gpu_snapshot_t *s,
    WGPUCommandEncoder encoder,
    WGPUTexture depth,
    WGPUTextureView *attachment);

/** Release the snapshot of a target.
 *
 * @param t The target
 */
void box_gpu_transmission_release(
    box_gpu_target_t *t);

#endif

#endif
