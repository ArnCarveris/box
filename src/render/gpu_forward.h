/**
 * @file render/gpu_forward.h
 * @brief Forward pipeline functions shared by gpu_forward.c and gpu_draw.c.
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
 * @return The pipeline, NULL without a mesh shader
 */
WGPURenderPipeline box_gpu_prepass_pipeline(
    box_gpu_t *gpu,
    const box_render_batch_t *b,
    WGPUTextureFormat count);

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

/** Get the dynamic offset of the DrawKind a batch draws with in the material or blend group.
 *
 * @param b The batch
 * @param equal Whether the draw follows a depth prepass of its view, which a batch the prepass
 * draws does without the alpha test
 * @return The offset in draw_kinds
 */
uint32_t box_gpu_draw_kind(
    const box_render_batch_t *b,
    bool equal);

/** Get the forward pipeline of a color format and the state of a batch, created on first use.
 *
 * The cache grows with the states in use; a recompiled or released shader empties it, and a
 * batch whose shader does not exist draws nothing. A TextureBlend batch gets the texture_blend
 * variant (fs_blend with blend_mesh_layout) in every pass it draws in.
 *
 * After a recompile a batch draws with the pipeline of the previous module until the pipeline of
 * the new module exists, or when it failed.
 *
 * @param gpu The backend
 * @param format The format of the color target
 * @param b The batch
 * @param equal Whether the pipeline draws after a depth prepass: compare Equal without depth
 * writes and, alpha tested, without discarding, for the opaque meshes of a lit view; false for
 * the compare Greater with depth writes of the other draws, unlit views and the captures
 * @return The pipeline, NULL without a shader, for an unknown blend mode or while the first one
 * of its key is created
 */
WGPURenderPipeline box_gpu_forward_pipeline(
    box_gpu_t *gpu,
    WGPUTextureFormat format,
    const box_render_batch_t *b,
    bool equal);

/** Get the pipeline that bakes the tiles of a terrain batch into the bake atlas of their grid
 * mesh, created on first use in the forward cache: vs_terrain_bake and fs_terrain_bake of the
 * module of the forward pipeline of the batch, into the BOX_GPU_TERRAIN_BAKE_LAYERS layers.
 *
 * @param gpu The backend
 * @param b The batch, a TextureBlend batch of the extended mesh shader with surfaces
 * @param layout The pipeline layout: the layout of the forward pipeline of the batch with the
 * bake group in place of the volume group
 * @return The pipeline, NULL for another batch or while it is created
 */
WGPURenderPipeline box_gpu_terrain_bake_pipeline(
    box_gpu_t *gpu,
    const box_render_batch_t *b,
    WGPUPipelineLayout layout);

#endif

#endif
