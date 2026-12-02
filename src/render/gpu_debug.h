/**
 * @file render/gpu_debug.h
 * @brief Debug views, wireframes, frusta and cascade overlays of the webgpu backend.
 */

#ifndef BOX_RENDER_GPU_DEBUG_H
#define BOX_RENDER_GPU_DEBUG_H

#include "gpu.h"
#include "packet_probe.h"

#ifdef BOX_RENDER_WGPU

/** Probes of a kind (light or reflection) the debug pass of a view draws at most */
#define BOX_GPU_DEBUG_PROBES_MAX ((uint32_t)BOX_RENDER_DEBUG_PROBES_MAX)

/** The debug overlays, each with the pipelines of its shader */
typedef enum box_gpu_debug_overlay_t {
    BOX_GPU_DEBUG_GRID,             /**< The grid */
    BOX_GPU_DEBUG_WIRE,             /**< WireframeOverlay and WireframeOnly */
    BOX_GPU_DEBUG_OVERDRAW,         /**< Heat map of the overdraw */
    BOX_GPU_DEBUG_BVH,              /**< Boxes of the spatial index trees */
    BOX_GPU_DEBUG_PROBES,           /**< Light and reflection probes and their boxes */
    BOX_GPU_DEBUG_FRUSTUM,          /**< Frozen cameras and the boxes of the shadow cascades */
    BOX_GPU_DEBUG_CASCADES,         /**< Tint of what each shadow cascade shadows */
    BOX_GPU_DEBUG_OVERLAYS          /**< Number of overlays */
} box_gpu_debug_overlay_t;

struct box_gpu_debug_t {
    WGPUBindGroupLayout layout;     /**< Uniform of a grid draw */
    WGPUPipelineLayout pipeline_layout; /**< View group and the group of a draw */
    WGPUBindGroupLayout wire_mesh_layout; /**< Vertices and indices of a mesh, group 1 of a wire
                                     *   draw */
    WGPUBindGroupLayout wire_layout; /**< Uniform of the wire draws of a view, group 3 */
    WGPUPipelineLayout wire_pipeline_layout; /**< View, mesh, depth only instance and wire
                                     *   uniform groups */
    WGPUBindGroupLayout wire_view_layout; /**< View uniform alone, group 0 of wire_wind_layout */
    WGPUPipelineLayout wire_wind_layout; /**< View uniform, mesh, material_instance_layout and
                                     *   wire groups, of the wire draws of WindSway batches */
    WGPUBindGroupLayout wire_data_layout; /**< Vertices, indices and per vertex data of a mesh,
                                     *   group 1 of a wire draw of vs_wind_data */
    WGPUPipelineLayout wire_wind_data_layout; /**< wire_wind_layout with wire_data_layout as
                                     *   group 1, of the wire draws of WindSway batches whose mesh
                                     *   has per vertex data */
    box_gpu_pipeline_set_t pipelines[BOX_GPU_DEBUG_OVERLAYS]; /**< Pipelines of each overlay,
                                     *   per variant and color format */
    WGPUBuffer sequence;            /**< Index buffer 0, 1, 2, ... of the wire draws, NULL until
                                     *   the first one */
    uint32_t sequence_count;        /**< Indices in the sequence */
    box_gpu_ring_t ring;            /**< Uniforms of the draws of the packet */
    box_gpu_group_t grid_group;     /**< Binds the ring to a grid draw at a dynamic offset */
    box_gpu_group_t wire_group;     /**< Binds the ring to the wire draws at a dynamic offset */
    box_gpu_group_t wire_view_group; /**< Binds the view buffer alone to the wire draws of
                                     *   WindSway batches */
    WGPUBindGroupLayout probe_layout; /**< Uniform of the probe draws, at a dynamic offset */
    WGPUPipelineLayout probe_pipeline_layout; /**< View, probe uniform, empty group, volume */
    box_gpu_ring_t probe_ring;      /**< Uniforms of the probe draws of the packet */
    box_gpu_group_t probe_group;    /**< Binds the probe ring at a dynamic offset */
    WGPUBindGroupLayout overdraw_map_layout; /**< Overdraw count texture of the heat map */
    WGPUPipelineLayout overdraw_map_pipeline_layout; /**< View and overdraw count groups */
    WGPUTexture overdraw;           /**< Overdraw count texture, NULL until the first one */
    WGPUTextureView overdraw_view;  /**< View of the overdraw count texture */
    WGPUBindGroup overdraw_group;   /**< Binds the overdraw count texture to the heat map */
    WGPUTexture overdraw_depth;     /**< Depth of the overdraw pass, the size of the count */
    WGPUTextureView overdraw_depth_view; /**< View of the overdraw depth texture */
    uint32_t overdraw_width;        /**< Width of the overdraw count texture */
    uint32_t overdraw_height;       /**< Height of the overdraw count texture */
    WGPUBindGroupLayout bvh_layout; /**< Boxes and poses of the packet and the range of a view
                                     *   at a dynamic offset, group 1 of the BVH draw */
    WGPUPipelineLayout bvh_pipeline_layout; /**< View and box groups */
    box_gpu_ring_t bvh_boxes;       /**< Boxes of the BVH draws of the packet */
    box_gpu_ring_t bvh_poses;       /**< Poses of the BVH draws of the packet */
    int64_t bvh_packet;             /**< Packet whose boxes and poses the BVH buffers hold */
    box_gpu_group_t bvh_group;      /**< Binds the BVH buffers whole and the uniform ring at a
                                     *   dynamic offset */
    WGPUBindGroupLayout frustum_layout; /**< Uniform of a frozen camera draw, at a dynamic
                                     *   offset */
    WGPUPipelineLayout frustum_pipeline_layout; /**< The group of a frozen camera draw */
    box_gpu_ring_t frustum_ring;    /**< Uniforms of the frozen camera draws of the packet */
    box_gpu_group_t frustum_group;  /**< Binds the frustum ring at a dynamic offset */
    WGPUBindGroupLayout cascades_layout; /**< Depth of the view the cascade tint reads */
    ecs_vec_t cascades_groups;      /**< box_gpu_cached_group_t, the tint groups of the depth
                                     *   of the targets of the last packets */
    int64_t packet;                 /**< Packets begun */
    WGPUPipelineLayout cascades_pipeline_layout; /**< View and depth groups of the tint */
};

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

/** Get the pipeline of a variant of a debug overlay that draws into a color format, made again
 * when its shader was recompiled (box_gpu_pipeline_set_get). The shader, and the pipeline layout,
 * depth test, topology, blend and culling desc leaves unset come from the overlay.
 *
 * @param gpu The backend
 * @param overlay The overlay
 * @param variant The variant, which picks the pipeline with the format of desc
 * @param desc The pipeline
 * @return The pipeline, NULL until the shader and the pipeline exist
 */
WGPURenderPipeline box_gpu_debug_pipeline(
    box_gpu_t *gpu,
    box_gpu_debug_overlay_t overlay,
    uint32_t variant,
    const box_gpu_pass_desc_t *desc);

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

/** Upload the edge adjacency of a mesh that can be wired (box_gpu_mesh_t.wireable) for its wire
 * draws (debug_wire.wgsl): per index, the off-edge vertex of the triangle across the edge opposite
 * that corner, or BOX_GPU_WIRE_NONE on a border, after a copy of the indices in the same buffer.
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

/** Create the layouts of the frozen cameras of the debug passes, after gpu->debug.
 *
 * @param gpu The backend
 */
void box_gpu_frustum_init(
    box_gpu_t *gpu);

/** Check whether a view draws its frozen camera: it is frozen and the camera has a depth range.
 *
 * @param v The view
 * @return Whether the view draws its frozen camera
 */
bool box_gpu_frustum_enabled(
    const box_render_view_t *v);

/** Draw the frozen camera of a view in its debug pass, replacing the group 0 of the pass.
 *
 * @param gpu The backend
 * @param pass The debug pass
 * @param t The target
 * @param v The view
 * @param slot Slot of the view in the view buffer
 * @param pipeline The pipeline (BOX_GPU_DEBUG_FRUSTUM)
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
 * @param pipeline The pipeline (BOX_GPU_DEBUG_FRUSTUM)
 */
void box_gpu_frustum_box(
    box_gpu_t *gpu,
    WGPURenderPassEncoder pass,
    const box_gpu_target_t *t,
    mat4 clip_from_box,
    const vec3 color,
    WGPURenderPipeline pipeline);

/** Check whether a view draws its shadow cascades (ViewDebug.cascades): it has cascades and its
 * camera has a depth range.
 *
 * @param v The view
 * @return Whether the view draws its cascades
 */
bool box_gpu_cascades_enabled(
    const box_render_view_t *v);

/** Tint what each cascade of a view shadows in its debug pass, replacing the group 1 of the pass.
 *
 * @param gpu The backend
 * @param pass The debug pass, with the group of the view
 * @param t The target, whose depth the tint reads
 * @param pipeline The pipeline (BOX_GPU_DEBUG_CASCADES)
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
 * @param pipeline The pipeline (BOX_GPU_DEBUG_FRUSTUM)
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
