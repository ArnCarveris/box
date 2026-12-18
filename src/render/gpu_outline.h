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

/** Prepare the fullscreen selection outline pass.
 *
 * @param gpu GPU backend
 * @param t Render target
 * @param encoder Command encoder
 * @param color Face color
 * @param packet Render packet
 * @param v View to render
 * @param group Bindings of the outline pass
 * @param slot Slot index
 * @return Fullscreen draw parameters
 */
box_gpu_fullscreen_t box_gpu_outline_prepare(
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
