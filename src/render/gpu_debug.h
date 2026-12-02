/**
 * @file render/gpu_debug.h
 * @brief Debug views, wireframes, frusta and cascade overlays of the webgpu backend.
 */

#ifndef BOX_RENDER_GPU_DEBUG_H
#define BOX_RENDER_GPU_DEBUG_H

#include "gpu.h"

#ifdef BOX_RENDER_WGPU

/** Probes of a kind (light or reflection) the debug pass of a view draws at most */
#define BOX_GPU_DEBUG_PROBES_MAX ((uint32_t)BOX_RENDER_DEBUG_PROBES_MAX)

/** Create the layouts of the debug passes, after the view layout.
 *
 * @param gpu The backend
 */
void box_gpu_debug_init(
    box_gpu_t *gpu);

/** Release the pipelines, layouts and buffer of the debug passes.
 *
 * @param gpu The backend
 */
void box_gpu_debug_fini(
    box_gpu_t *gpu);

/** Start the debug passes of a packet, which fill the uniform buffer from its start.
 *
 * @param gpu The backend
 */
void box_gpu_debug_begin(
    box_gpu_t *gpu);

/** Check whether a view has a debug option on (View.debug), so it records a debug pass and
 * keeps its depth for it.
 *
 * @param v The view
 * @return Whether an item of the debug settings of the view is enabled
 */
bool box_gpu_debug_enabled(
    const box_render_view_t *v);

/** Neighbor of an edge on the border of a mesh, in its edge adjacency */
#define BOX_GPU_WIRE_NONE (0xFFFFFFFFu)

/** Upload the edge adjacency of a mesh that can be wired (box_gpu_mesh_t.wireable) for its
 * wire draws (debug_wire.wgsl): for each index, the vertex of the neighbor triangle across the
 * edge opposite that corner which is not on the edge, or BOX_GPU_WIRE_NONE on a border. It
 * follows a copy of the indices in one buffer, so the wire draws read both from one binding.
 *
 * Edges are matched by the positions of their vertices, welded within a tiny distance, so the
 * vertices a face or a uv seam duplicates still join, in linear time.
 *
 * The backend keeps no CPU copy of a mesh, so it is built at the upload; the buffer has two
 * uint32_t per index, twice the size of the indices.
 *
 * @param gpu The backend
 * @param m The mesh, with its index count
 * @param vertices The vertices
 * @param vertex_count Number of vertices
 * @param indices The indices, three per triangle
 */
void box_gpu_debug_mesh_adjacency(
    box_gpu_t *gpu,
    box_gpu_mesh_t *m,
    const box_vertex_t *vertices,
    uint32_t vertex_count,
    const uint32_t *indices);

/** Release the group of the wire draws of a mesh and its edge adjacency, before the mesh.
 *
 * @param m The mesh
 */
void box_gpu_debug_mesh_free(
    box_gpu_mesh_t *m);

/** Create the layouts of the frozen cameras of the debug passes.
 *
 * @param gpu The backend
 */
void box_gpu_frustum_init(
    box_gpu_t *gpu);

/** Release the pipelines, layouts and buffer of the frozen cameras.
 *
 * @param gpu The backend
 */
void box_gpu_frustum_fini(
    box_gpu_t *gpu);

/** Start the frozen cameras of a packet, which fill the uniform buffer from its start.
 *
 * @param gpu The backend
 */
void box_gpu_frustum_begin(
    box_gpu_t *gpu);

/** Check whether a view draws its frozen camera: it is frozen and the camera has a depth range.
 *
 * @param v The view
 * @return Whether the view draws its frozen camera
 */
bool box_gpu_frustum_enabled(
    const box_render_view_t *v);

/** Get the pipeline that draws frozen cameras into a color format, created on first use and
 * again when the shader was recompiled.
 *
 * @param gpu The backend
 * @param format The format of the color target
 * @return The pipeline, NULL until the shader and the pipeline exist
 */
WGPURenderPipeline box_gpu_frustum_pipeline(
    box_gpu_t *gpu,
    WGPUTextureFormat format);

/** Draw the frozen camera of a view in its debug pass, replacing the group 0 of the pass.
 *
 * @param gpu The backend
 * @param pass The debug pass
 * @param t The target
 * @param v The view
 * @param slot Slot of the view in the view buffer
 * @param pipeline The pipeline (box_gpu_frustum_pipeline)
 */
void box_gpu_frustum_draw(
    box_gpu_t *gpu,
    WGPURenderPassEncoder pass,
    const box_gpu_target_t *t,
    const box_render_view_t *v,
    int32_t slot,
    WGPURenderPipeline pipeline);

/** Draw the 12 edges of a box in the debug pass of a view, replacing the group 0 of the pass.
 *
 * @param gpu The backend
 * @param pass The debug pass
 * @param t The target
 * @param clip_from_box Space where the box spans -1 to 1 in x and y and 0 to 1 in z, to clip
 * space of the view
 * @param color Linear color
 * @param pipeline The pipeline (box_gpu_frustum_pipeline)
 */
void box_gpu_frustum_box(
    box_gpu_t *gpu,
    WGPURenderPassEncoder pass,
    const box_gpu_target_t *t,
    mat4 clip_from_box,
    const vec3 color,
    WGPURenderPipeline pipeline);

/** Create the layouts of the shadow cascades of the debug passes.
 *
 * @param gpu The backend
 */
void box_gpu_cascades_init(
    box_gpu_t *gpu);

/** Release the pipelines and layouts of the shadow cascades.
 *
 * @param gpu The backend
 */
void box_gpu_cascades_fini(
    box_gpu_t *gpu);

/** Check whether a view draws its shadow cascades (ViewDebug.cascades): it has cascades and its
 * camera has a depth range.
 *
 * @param v The view
 * @return Whether the view draws its cascades
 */
bool box_gpu_cascades_enabled(
    const box_render_view_t *v);

/** Get the pipeline that tints a color format by cascade, created on first use and again when
 * the shader was recompiled.
 *
 * @param gpu The backend
 * @param format The format of the color target
 * @return The pipeline, NULL until the shader and the pipeline exist
 */
WGPURenderPipeline box_gpu_cascades_pipeline(
    box_gpu_t *gpu,
    WGPUTextureFormat format);

/** Tint what each cascade of a view shadows in its debug pass, replacing the group 1 of the pass.
 *
 * @param gpu The backend
 * @param pass The debug pass, with the group of the view
 * @param t The target, whose depth the tint reads
 * @param pipeline The pipeline (box_gpu_cascades_pipeline)
 */
void box_gpu_cascades_tint(
    box_gpu_t *gpu,
    WGPURenderPassEncoder pass,
    const box_gpu_target_t *t,
    WGPURenderPipeline pipeline);

/** Draw the boxes of the cascades of a view in its debug pass, replacing the group 0 of the pass.
 *
 * @param gpu The backend
 * @param pass The debug pass
 * @param t The target
 * @param slot Slot of the view in the view buffer
 * @param pipeline The pipeline (box_gpu_frustum_pipeline)
 */
void box_gpu_cascades_boxes(
    box_gpu_t *gpu,
    WGPURenderPassEncoder pass,
    const box_gpu_target_t *t,
    int32_t slot,
    WGPURenderPipeline pipeline);

/** Record the debug pass of a view after its effects: a render pass that loads the color of the
 * target and reads the depth of the view, drawing the grid, the wireframe of the mesh draws of
 * its cull view, the probes and their boxes, then its frozen camera, if it has any.
 *
 * A debug item whose shader is not compiled yet draws nothing.
 *
 * @param gpu The backend
 * @param t The target, whose depth the pass reads and whose format it draws in
 * @param encoder The encoder of the frame
 * @param color The texture view of the target, the final color of the view with and without
 * effects
 * @param packet The packet
 * @param v The view
 * @param group The bind group of the view
 * @param slot Slot of the view in the view buffer
 */
void box_gpu_debug_record(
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
