/**
 * @file render/gpu_forward.h
 * @brief Forward pipeline and depth prepass functions shared by gpu_forward.c, gpu_prepass.c
 * and gpu_draw.c.
 */

#ifndef BOX_RENDER_GPU_FORWARD_H
#define BOX_RENDER_GPU_FORWARD_H

#include "gpu_environment.h"

#ifdef BOX_RENDER_WGPU

/** Depth state of a pipeline of the forward cache */
typedef enum box_gpu_depth_mode_t {
    BOX_GPU_DEPTH_GREATER,          /**< Forward, compare Greater, opaque draws write depth */
    BOX_GPU_DEPTH_EQUAL,            /**< Forward after a depth prepass, compare Equal */
    BOX_GPU_DEPTH_PREPASS,          /**< Depth prepass, no color target */
    BOX_GPU_DEPTH_CLIP,         /**< Depth test with clipping of fragments */
    BOX_GPU_DEPTH_COUNT,            /**< Depth prepass counting the overdraw of a view */
    BOX_GPU_DEPTH_MASK,             /**< Outline mask, compare Always without depth writes */
    BOX_GPU_DEPTH_MASK_FRONT,       /**< Outline mask of what is in front, compare GreaterEqual
                                     *   biased toward the camera, without depth writes */
    BOX_GPU_DEPTH_PROBE             /**< Probe of transmissive draws in the forward pass,
                                     *   compare Greater without depth or color writes */
} box_gpu_depth_mode_t;

/** Check whether a batch draws in the depth prepass of a lit view: an opaque mesh of a mesh
 * shader, plain or alpha tested. Its forward pipeline in such a view tests with Equal.
 *
 * @param b The batch
 * @return Whether the prepass draws it
 */
bool box_gpu_prepass_draws(
    const box_render_batch_t *b);

/** What a depth prepass pipeline tests: nothing but the depth */
#define BOX_GPU_PREPASS_PLAIN (0u)

/** It also draws only where the stencil holds the portal region of the reference
 * (box_gpu_portal_stencil_test) */
#define BOX_GPU_PREPASS_PORTAL (1u)

/** It tests that region and cuts the fragments behind the near clip of a view through a warp */
#define BOX_GPU_PREPASS_CUT (2u)

/** Get the depth prepass pipeline of a batch the prepass draws, created on first use in the
 * forward cache from the mesh shader of the batch, so a recompiled or released mesh shader
 * empties it too.
 *
 * @param gpu The backend
 * @param b The batch, box_gpu_prepass_draws
 * @param count Format of the overdraw count target, Undefined for a depth only prepass
 * @param test BOX_GPU_PREPASS_* value
 * @return The pipeline, NULL without a mesh shader
 */
WGPURenderPipeline box_gpu_prepass_pipeline(
    box_gpu_t *gpu,
    const box_render_batch_t *b,
    WGPUTextureFormat count,
    uint32_t test);

/** Get the probe pipeline of a transmissive batch, created on first use: the vertex stage of its
 * depth module, tested Greater against the forward depth without writing it or its color target,
 * so an occlusion query around its draws counts the fragments of the batch the view shows.
 *
 * @param gpu The backend
 * @param format The format of the color target of the forward pass
 * @param b The batch, transmissive
 * @return The pipeline, NULL without a mesh shader or until it exists
 */
WGPURenderPipeline box_gpu_probe_pipeline(
    box_gpu_t *gpu,
    WGPUTextureFormat format,
    const box_render_batch_t *b);

/** Check whether the forward pipelines of a batch write the depth, which a pass with a read only
 * depth cannot draw.
 *
 * @param gpu The backend
 * @param b The batch
 * @param equal Whether the view draws a depth prepass
 * @return Whether they write it
 */
bool box_gpu_forward_writes_depth(
    box_gpu_t *gpu,
    const box_render_batch_t *b,
    bool equal);

/** Check whether the instances of a batch may draw in a pooled draw: an opaque mesh batch, of
 * plain meshes or parametric surfaces, whose vertex stage pulls its vertices (pool_vertex.wgsl).
 *
 * @param gpu The backend
 * @param b The batch
 * @return Whether its pipelines have pooled variants
 */
bool box_gpu_poolable(
    box_gpu_t *gpu,
    const box_render_batch_t *b);

/** Get the pooled variant of the forward pipeline of a batch (vs_pool), created on first use.
 *
 * @param gpu The backend
 * @param format The format of the color target
 * @param b The batch, box_gpu_poolable
 * @param equal Whether the view draws a depth prepass
 * @param portal Whether it tests the portal region of the stencil
 * @return The pipeline, NULL for a batch that does not pool or until it exists
 */
WGPURenderPipeline box_gpu_forward_pipeline_pooled(
    box_gpu_t *gpu,
    WGPUTextureFormat format,
    const box_render_batch_t *b,
    bool equal,
    bool portal);

/** Get the pooled variant of the depth prepass pipeline of a batch (vs_depth_pool).
 *
 * @param gpu The backend
 * @param b The batch, box_gpu_poolable
 * @param count Format of the overdraw count target, Undefined for a depth only prepass
 * @param test BOX_GPU_PREPASS_* value
 * @return The pipeline, NULL for a batch that does not pool or until it exists
 */
WGPURenderPipeline box_gpu_prepass_pipeline_pooled(
    box_gpu_t *gpu,
    const box_render_batch_t *b,
    WGPUTextureFormat count,
    uint32_t test);

/** Format of the outline mask of a view (gpu_outline.c): red where an outlined mesh covers,
 * green where an active one does, blue where one is in front of the depth of the view */
#define BOX_GPU_OUTLINE_FORMAT (WGPUTextureFormat_RGBA8Unorm)

/** Constant depth bias toward the camera of the mask of what is in front, in depth steps */
#define BOX_GPU_OUTLINE_BIAS (4)

/** Slope scaled depth bias toward the camera of the mask of what is in front */
#define BOX_GPU_OUTLINE_SLOPE_BIAS (1.0f)

/** Get the outline mask pipeline of a mesh batch, created on first use in the forward cache
 * from its depth module: the vertex stage of its depth prepass and fs_mask, which adds the blend
 * constant of the draw to the mask (BOX_GPU_OUTLINE_FORMAT) without writing the depth.
 *
 * @param gpu The backend
 * @param b The batch
 * @param front Whether it draws only what is not behind the depth of the view, else everything
 * @return The pipeline, NULL without a depth module or while the first one is created
 */
WGPURenderPipeline box_gpu_outline_pipeline(
    box_gpu_t *gpu,
    const box_render_batch_t *b,
    bool front);

/** Request the pipelines of the mesh shaders of the scene of a view, so they compile when the
 * view first renders and not when a shape first draws with them: the forward pipeline of each,
 * and for the opaque ones of a view with a depth prepass the Equal one and the prepass one.
 *
 * A shader, format and prepass flag requests them once until box_gpu_forward_reset.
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

/** Record a depth prepass of a view: its opaque and alpha tested mesh draws, depth only. The
 * grass blades are left to its forward pass (box_gpu_grass_draw).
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

/** Get the pipeline that bakes the tiles of a terrain batch into the field atlas of their grid
 * mesh, created on first use in the forward cache: vs_terrain_bake and fs_terrain_bake of the
 * module of the forward pipeline of the batch, into the BOX_GPU_TERRAIN_BAKE_LAYERS layers.
 *
 * @param gpu The backend
 * @param b The batch, a TextureBlend batch of the terrain shader with surfaces
 * @param layout The layouts: the layouts of the forward pipeline of the batch with the bake
 * group in place of the volume group
 * @return The pipeline, NULL for another batch or while it is created
 */
WGPURenderPipeline box_gpu_terrain_bake_pipeline(
    box_gpu_t *gpu,
    const box_render_batch_t *b,
    const box_gpu_layout_t *layout);

/** Get the forward pipeline of a color format and the state of a batch, as
 * box_gpu_forward_pipeline, that may test the portal region of the stencil of its view.
 *
 * @param gpu The backend
 * @param format The format of the color target
 * @param b The batch
 * @param equal Whether the pipeline draws after a depth prepass (box_gpu_forward_pipeline)
 * @param mirrored Whether the view is mirrored, so the front faces of the image wind clockwise
 * @param portal Whether it draws only where the stencil holds the portal region of the
 * reference (box_gpu_portal_stencil_test); water of the outdoors also only where it is not dry
 * @return The pipeline, NULL as box_gpu_forward_pipeline
 */
WGPURenderPipeline box_gpu_forward_pipeline_tested(
    box_gpu_t *gpu,
    WGPUTextureFormat format,
    const box_render_batch_t *b,
    bool equal,
    bool mirrored,
    bool portal);

/** Get a pipeline of the material cache of a terrain batch, created on first use in the forward
 * cache, of the module of the forward pipeline of the batch.
 *
 * The pages are fs_terrain_page with vs_terrain_page into the albedo and the data layers, the
 * gust bands fs_terrain_wind with vs_terrain_fill, the wanted pages fs_terrain_feedback with
 * vs_terrain over the tiles, each into one target of its own format.
 *
 * @param gpu The backend
 * @param b The batch, a TextureBlend batch of the terrain shader with surfaces
 * @param layout The layouts of the bakes (box_gpu_terrain_bake_pipeline), or of the feedback
 * @param kind What it draws, a box_gpu_terrain_pass_t
 * @return The pipeline, NULL for another batch or while it is created
 */
WGPURenderPipeline box_gpu_terrain_page_pipeline(
    box_gpu_t *gpu,
    const box_render_batch_t *b,
    const box_gpu_layout_t *layout,
    int32_t kind);

#endif

#endif
