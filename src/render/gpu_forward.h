/**
 * @file render/gpu_forward.h
 * @brief Forward pipeline and depth prepass functions shared by gpu_forward.c, gpu_prepass.c
 * and gpu_draw.c.
 */

#ifndef BOX_RENDER_GPU_FORWARD_H
#define BOX_RENDER_GPU_FORWARD_H

#include "gpu_environment.h"

#ifdef BOX_RENDER_WGPU

/** Check whether a batch draws in the depth prepass of a lit view: an opaque mesh of a mesh
 * shader, plain or alpha tested. Its forward pipeline in such a view tests with Equal.
 *
 * @param b The batch
 * @return Whether the prepass draws it
 */
bool box_gpu_prepass_draws(
    const box_render_batch_t *b);

/** Sweeps a depth only pass draws its batches in (box_gpu_depth_sweep) */
#define BOX_GPU_DEPTH_SWEEPS (3)

/** Get the sweep of a depth only pass that draws a batch: 0 the plain meshes, 1 the alpha
 * tested ones, 2 the impostor cards. A tiled GPU shades every fragment of an alpha tested
 * draw that passes the depth of the draws before it, so the plain ones go first and the cards,
 * the farthest, last.
 *
 * @param b The batch
 * @return The sweep, below BOX_GPU_DEPTH_SWEEPS
 */
int32_t box_gpu_depth_sweep(
    const box_render_batch_t *b);

/** Get the depth prepass pipeline of a batch the prepass draws, created on first use in the
 * forward cache from the mesh shader of the batch, so a recompiled or released mesh shader
 * empties it too.
 *
 * @param gpu The backend
 * @param b The batch, box_gpu_prepass_draws
 * @param count Format of the overdraw count target, Undefined for a depth only prepass
 * @param portal Whether it draws only where the stencil holds the portal region of the
 * reference (box_gpu_portal_stencil_test)
 * @return The pipeline, NULL without a mesh shader
 */
WGPURenderPipeline box_gpu_prepass_pipeline(
    box_gpu_t *gpu,
    const box_render_batch_t *b,
    WGPUTextureFormat count,
    bool portal);

/** Request the pipelines of the extended mesh shader a view of a scene with material features
 * draws with, so they compile before the first shape needs them; other blend modes than
 * AlphaBlend compile on first use.
 *
 * Those are the opaque, alpha tested and TextureBlend ones of both back face modes with the
 * depth states of the view, the alpha blended and the transmissive ones, each when enabled.
 *
 * @param gpu The backend
 * @param format The format of the color target of the view
 * @param v The view
 * @param prepass Whether the view draws a depth prepass, so the opaque draws test Equal
 */
void box_gpu_draw_prewarm(
    box_gpu_t *gpu,
    WGPUTextureFormat format,
    const box_render_view_t *v,
    bool prepass);

/** Check whether a view draws a depth prepass: it is lit with LightSettings.depth_prepass, not
 * WireframeOnly, its camera has a depth range and it draws an opaque or alpha tested mesh with a
 * mesh shader. A batch it skips by its bounds counts, so the bounds never change its passes.
 *
 * @param gpu The backend
 * @param packet The packet
 * @param v The view
 * @param slot Slot of the view in the view buffer
 * @return Whether the view draws its opaque meshes depth only before its forward pass
 */
bool box_gpu_draw_prepasses(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    const box_render_view_t *v,
    int32_t slot);

/** Record a depth prepass of a view: its opaque and alpha tested mesh draws, depth only, and
 * the grass blades it placed before (early) or after (late) its depth pyramid.
 *
 * @param gpu The backend
 * @param t The target
 * @param encoder The encoder of the frame
 * @param packet The packet
 * @param v The view
 * @param group The bind group of the view
 * @param slot Slot of the view in the view buffer
 * @param late Whether it loads the depth of the early prepass and draws the late arguments of
 * a view that culls by occlusion, else it clears the depth and draws the early arguments, the
 * only ones of a view without occlusion
 */
void box_gpu_draw_prepass(
    box_gpu_t *gpu,
    box_gpu_target_t *t,
    WGPUCommandEncoder encoder,
    const box_render_packet_t *packet,
    const box_render_view_t *v,
    WGPUBindGroup group,
    int32_t slot,
    bool late);

#endif

#endif
