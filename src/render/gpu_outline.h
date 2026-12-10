/**
 * @file render/gpu_outline.h
 * @brief Outlines of the views of the webgpu backend (ViewOutline): a mask of the outlined
 * meshes and a line around it over the image of the view.
 */

#ifndef BOX_RENDER_GPU_OUTLINE_H
#define BOX_RENDER_GPU_OUTLINE_H

#include "gpu.h"

#ifdef BOX_RENDER_WGPU

/** Create the layouts of the outlines, after the view layout.
 *
 * @param gpu The backend
 */
void box_gpu_outline_init(
    box_gpu_t *gpu);

/** Release the pipelines, mask, buffers and layouts of the outlines.
 *
 * @param gpu The backend
 */
void box_gpu_outline_fini(
    box_gpu_t *gpu);

/** Start the outlines of a packet, which fill their buffers from their start.
 *
 * @param gpu The backend
 */
void box_gpu_outline_begin(
    box_gpu_t *gpu);

/** Check whether a view draws an outline, so it keeps its depth for the mask.
 *
 * @param v The view
 * @return Whether the outline of the view has instances
 */
bool box_gpu_outline_enabled(
    const box_render_view_t *v);

/** Record the outline of a view after its effects and debug pass: its instances into the mask
 * with the depth of the view read only, once over it and once in front of it, then the line
 * around the mask over the color of the target.
 *
 * Nothing is recorded until the pipelines exist; an instance whose batch is not ready is left
 * out of the mask.
 *
 * @param gpu The backend
 * @param t The target
 * @param encoder The encoder of the frame
 * @param color The color the view rendered into
 * @param packet The packet
 * @param v The view
 * @param group The bind group of the view
 * @param slot Slot of the view in the view buffer
 */
void box_gpu_outline_record(
    box_gpu_t *gpu,
    box_gpu_target_t *t,
    WGPUCommandEncoder encoder,
    WGPUTextureView color,
    const box_render_packet_t *packet,
    const box_render_view_t *v,
    WGPUBindGroup group,
    int32_t slot);

#endif

#endif
