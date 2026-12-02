/**
 * @file render/gpu_transmission.h
 * @brief Opaque snapshots of transmissive draws of the webgpu backend.
 */

#ifndef BOX_RENDER_GPU_TRANSMISSION_H
#define BOX_RENDER_GPU_TRANSMISSION_H

#include "gpu.h"

#ifdef BOX_RENDER_WGPU

/** Create the bind group layout, sampler and white fallback of the opaque snapshot of
 * transmission.
 *
 * @param gpu The backend
 */
void box_gpu_transmission_init(
    box_gpu_t *gpu);

/** Release the pipelines, layout, sampler and white fallback of the opaque snapshot.
 *
 * @param gpu The backend
 */
void box_gpu_transmission_fini(
    box_gpu_t *gpu);

/** Get the opaque snapshot a view copies its image into, when it has a transmissive draw.
 *
 * It has the render size of the target and the format of the color target of the view. The
 * target keeps one per format (BOX_GPU_SNAPSHOT_FORMATS), each made again only when the render
 * size or its own format changes, so views of both formats do not recreate them every frame.
 *
 * A color target that cannot be copied gets none, logged once.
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

/** Get the view of a snapshot which group 0 of the forward pass binds.
 *
 * Every mip once the downsample pipeline of its format exists, else only mip 0: until
 * etc/shaders/transmission.wgsl compiles a rough shape samples the sharp image, not mips that
 * were never blurred.
 *
 * @param gpu The backend
 * @param s The snapshot, NULL for the white fallback
 * @return The view
 */
WGPUTextureView box_gpu_transmission_view(
    box_gpu_t *gpu,
    const box_gpu_snapshot_t *s);

/** Get the depth copy of a snapshot which group 0 of the forward pass binds
 * (opaque_snapshot_depth of mesh.wgsl).
 *
 * @param gpu The backend
 * @param s The snapshot, NULL for the 1x1 depth placeholder
 * @return The view
 */
WGPUTextureView box_gpu_transmission_depth_view(
    box_gpu_t *gpu,
    const box_gpu_snapshot_t *s);

/** Snapshots of transmission a view takes at most in a frame (box_gpu_draw_batches); each costs
 * a color copy, the blur pyramid and a pass split. 4 covers glass over three layers of glass or
 * blended shapes; beyond it the first one and the largest of the others are taken
 * (box_gpu_transmission_plan), and the glass in between samples an older snapshot. */
#define BOX_GPU_TRANSMISSION_SNAPSHOTS (4)

/** Plan the snapshots of a view before its draws (box_gpu_draw_batches).
 *
 * Transmissive pipelines do not blend: a draw replaces the image under it with the snapshot it
 * samples, which must hold every draw before it that it can overlap, transmissive ones too.
 *
 * The first transmissive draw takes one. A later one takes one when a draw since the last one
 * overlaps it by their bounds in the image plane (box_render_batch_t.screen) or has none, so
 * runs that do not overlap share one. The particles, drawn at the first blended draw that is
 * not a layer around a planet, cover the view.
 *
 * A draw of water takes none for the draws of water before it: the water surfaces of a scene
 * share the snapshot of the first, and water seen through water refracts what is under both.
 *
 * Past BOX_GPU_TRANSMISSION_SNAPSHOTS the first one is taken and the others go to the draws
 * that cover most of the image, the later of equal ones, so a large shape that encloses the
 * others never samples a stale image; the draws in between sample an older snapshot.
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

/** Copy the color attachment of a view into mip 0 of its snapshot and blur every mip above
 * from the one below (a Jimenez 13 tap downsample), and copy its depth attachment into the
 * depth copy of the snapshot. Called between two render passes, once per snapshot of the view.
 *
 * Until the downsample pipeline exists only mip 0 is written, which is all the view of the
 * snapshot shows then (box_gpu_transmission_view).
 *
 * @param gpu The backend
 * @param s The snapshot
 * @param encoder The encoder of the frame
 * @param source Texture of the color attachment, at least as large as the snapshot
 * @param depth Texture of the depth attachment (CopySrc), the size of the snapshot, NULL to
 * keep the depth copy of the previous snapshot of the frame: no blended or transmissive draw
 * writes depth
 */
void box_gpu_transmission_record(
    box_gpu_t *gpu,
    box_gpu_snapshot_t *s,
    WGPUCommandEncoder encoder,
    WGPUTexture source,
    WGPUTexture depth);

/** Copy the depth of a view into the glass depth of its snapshot, created on first use, for
 * the depth only pass of its transmissive draws that splits its fog volumes
 * (box_gpu_fog_volumes_draw). Called between two render passes.
 *
 * @param gpu The backend
 * @param s The snapshot of the view
 * @param encoder The encoder of the frame
 * @param depth Texture of the depth attachment of the view (CopySrc), the size of the snapshot
 * @return The view of the glass depth, which the transmissive draws then write
 */
WGPUTextureView box_gpu_transmission_glass(
    box_gpu_t *gpu,
    box_gpu_snapshot_t *s,
    WGPUCommandEncoder encoder,
    WGPUTexture depth);

/** Release the snapshots of a target, of every format.
 *
 * @param t The target
 */
void box_gpu_transmission_release(
    box_gpu_target_t *t);

#endif

#endif
