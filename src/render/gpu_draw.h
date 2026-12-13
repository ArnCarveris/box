/**
 * @file render/gpu_draw.h
 * @brief Meshes, buffers, uploads, copies, view uniforms and the forward pass of the webgpu
 * backend.
 */

#ifndef BOX_RENDER_GPU_DRAW_H
#define BOX_RENDER_GPU_DRAW_H

#include "gpu.h"

#ifdef BOX_RENDER_WGPU

/** Compute the box around the vertex positions of a mesh.
 *
 * @param m The mesh
 * @param vertices The vertices
 * @param count Number of vertices
 */
void box_gpu_mesh_bounds(
    box_gpu_mesh_t *m,
    const box_vertex_t *vertices,
    uint32_t count);

/** Check whether a batch draws with the per vertex data variants of the mesh pipelines: a
 * batch of a mesh shader whose mesh has per vertex data (box_gpu_mesh_t.data_size).
 *
 * Its forward pipelines read the data stream in every vertex stage (the _data entry points),
 * its alpha tested depth prepass and shadow pipelines too; the plain depth prepass and shadow
 * pipelines do not read it. Its draws bind the data stream in vertex buffer slot 2.
 *
 * @param gpu The backend
 * @param b The batch
 * @return Whether its mesh has per vertex data
 */
bool box_gpu_vertex_data(
    const box_gpu_t *gpu,
    const box_render_batch_t *b);

/** Most override constants box_gpu_shadow_vertex_constants writes */
#define BOX_GPU_SHADOW_VERTEX_CONSTANTS (2)

/** The draw_range override constant, set, of the stages of the shadow pipelines of instances
 * with a DrawRange */
extern const WGPUConstantEntry box_gpu_draw_range;

/** Vertex buffer layouts of the mesh draws of the mesh, prepass, bake and shadow pipelines.
 *
 * Slot 0 holds the vertices of the mesh (box_vertex_t), slot 1 the visible entries
 * (box_gpu_visible_t): the slot of the instance at location 3, the surface asset base and
 * baseVertex of the mesh at location 8; slot 2 the per vertex data stream of the _data entry
 * points (VertexData, locations 4 to 7).
 *
 * @param out Receives the three layouts, which point to static attributes
 */
void box_gpu_mesh_vertex_layout(
    WGPUVertexBufferLayout *out);

/** Vertex buffer layout of a pooled draw (pool_vertex.wgsl): the visible entries of the pool
 * (box_gpu_visible_t), the slot of the instance at location 3, the header of its mesh at
 * location 9 and the surface asset base of the mesh at location 10.
 *
 * @param out Receives the layout, which points to static attributes
 */
void box_gpu_pool_vertex_layout(
    WGPUVertexBufferLayout *out);

/** Fill the override constants of the vertex stage of a shadow pipeline.
 *
 * @param wind Whether to add material_wind, set
 * @param range Whether to add draw_range, set
 * @param out Receives the constants, at most BOX_GPU_SHADOW_VERTEX_CONSTANTS
 * @return The number of constants
 */
size_t box_gpu_shadow_vertex_constants(
    bool wind,
    bool range,
    WGPUConstantEntry *out);

/** Create the layouts the forward pass shares.
 *
 * Group 0 binds 12 sampled textures to the fragment stage, with the water spectrum (binding 28) and
 * fog grid (29): with the 5 of the material group mesh pipelines sample 17, over the minimum of 16,
 * so the device takes the adapter limit (box_gpu_fog_volumes_init warns below it).
 *
 * @param gpu The backend
 */
void box_gpu_draw_init(
    box_gpu_t *gpu);

/** Create the maps of the meshes and buffers and the pages of the mesh pool.
 *
 * @param gpu The backend
 */
void box_gpu_resources_init(
    box_gpu_t *gpu);

/** Release the meshes, the buffers and the mesh pool.
 *
 * @param gpu The backend
 */
void box_gpu_resources_fini(
    box_gpu_t *gpu);

/** Release the meshes, buffers, pipelines and layouts of the forward pass.
 *
 * @param gpu The backend
 */
void box_gpu_draw_fini(
    box_gpu_t *gpu);

/** Release the forward pipelines, which are created again with the current mesh shader.
 *
 * @param gpu The backend
 * @param keep Whether a recompile replaced the module: its pipelines are drawn with until the
 * pipelines of the new module exist, else they are released too
 */
void box_gpu_forward_reset(
    box_gpu_t *gpu,
    bool keep);

/** Bytes every range of the mesh pool is a multiple of and aligned to */
#define BOX_GPU_MESH_ALIGN (256)

/** Round a size up to a multiple of BOX_GPU_MESH_ALIGN.
 *
 * @param size Bytes
 * @return The rounded size
 */
static inline uint64_t box_gpu_mesh_align(
    uint64_t size)
{
    return (size + BOX_GPU_MESH_ALIGN - 1) & ~(uint64_t)(BOX_GPU_MESH_ALIGN - 1);
}

/** Allocate a range of the mesh pool, creating a page when no page has a free range that fits.
 *
 * @param gpu The backend
 * @param size Bytes of the range, rounded up to BOX_GPU_MESH_ALIGN
 * @param page Receives the index of the page
 * @param offset Receives the offset of the range in the page
 * @return Whether the range was allocated
 */
bool box_gpu_mesh_pool_alloc(
    box_gpu_t *gpu,
    uint64_t size,
    int32_t *page,
    uint64_t *offset);

/** Return a range to the free ranges of its page, merging it with the ranges next to it.
 *
 * @param gpu The backend
 * @param page Index of the page
 * @param offset Offset of the range in the page
 * @param size Bytes of the range as allocated
 */
void box_gpu_mesh_pool_free(
    box_gpu_t *gpu,
    int32_t page,
    uint64_t offset,
    uint64_t size);

/** Get the buffer of a page of the mesh pool.
 *
 * @param gpu The backend
 * @param page Index of the page
 * @return The buffer
 */
WGPUBuffer box_gpu_mesh_pool_buffer(
    const box_gpu_t *gpu,
    int32_t page);

/** Release the buffers and free ranges of every page of the mesh pool.
 *
 * @param gpu The backend
 */
void box_gpu_mesh_pool_fini(
    box_gpu_t *gpu);

/** Create or release a mesh from a BOX_RENDER_MESH resource.
 *
 * @param gpu The backend
 * @param op What happens to the mesh
 * @param handle Handle of the mesh
 * @param desc Description followed by the vertices and indices, NULL for a release
 */

void box_gpu_mesh_apply(
    box_gpu_t *gpu,
    box_render_resource_op_t op,
    uint32_t handle,
    const box_render_mesh_desc_t *desc);

/** Create or release a buffer from a BOX_RENDER_BUFFER resource.
 *
 * A create with BOX_RENDER_BUFFER_KEEP that replaces a buffer copies the bytes the two have
 * in common from the old buffer on the GPU before releasing it.
 *
 * @param gpu The backend
 * @param op What happens to the buffer
 * @param handle Handle of the buffer
 * @param desc Size and usage, NULL for a release
 */
void box_gpu_buffer_apply(
    box_gpu_t *gpu,
    box_render_resource_op_t op,
    uint32_t handle,
    const box_render_buffer_desc_t *desc);

/** Check whether a buffer can be the source of GPU copies.
 *
 * @param b The buffer
 * @return Whether it was created with CopySrc usage
 */
bool box_gpu_buffer_copyable(
    const box_gpu_buffer_t *b);

/** Create the state of the copies between buffers, without a staging buffer.
 *
 * @param gpu The backend
 */
void box_gpu_copy_init(
    box_gpu_t *gpu);

/** Release the staging buffer of the copies and their state.
 *
 * @param gpu The backend
 */
void box_gpu_copy_fini(
    box_gpu_t *gpu);

/** Get the bytes of the staging buffer of the copies.
 *
 * @param gpu The backend
 * @return The bytes, 0 without a staging buffer
 */
uint64_t box_gpu_copy_staging_size(
    const box_gpu_t *gpu);

/** Run the copies between buffers of a packet, after its resources and before its uploads.
 *
 * A copy between two buffers whose source no copy of the packet writes runs directly. The
 * others, within one buffer or reading a range another copy writes, go through a staging
 * buffer, so every copy reads its source as it was before the copies of the packet.
 *
 * Runs for every packet, which counts it for the release of the staging buffer.
 *
 * @param gpu The backend
 * @param packet The packet
 */
void box_gpu_copy(
    box_gpu_t *gpu,
    const box_render_packet_t *packet);

/** Write the uploads of a packet into their buffers.
 *
 * @param gpu The backend
 * @param packet The packet
 */
void box_gpu_upload(
    box_gpu_t *gpu,
    const box_render_packet_t *packet);

/** Record the overdraw count of a view: its depth prepass again with the early arguments, which
 * hold the late ones too, into a depth buffer of its own cleared to 0 with compare Greater.
 *
 * A fragment that passes the depth and alpha tests adds one to red (plain) or green (cutout).
 *
 * @param gpu The backend
 * @param encoder The encoder of the frame
 * @param packet The packet
 * @param v The view
 * @param group The bind group of the view
 * @param slot Slot of the view in the view buffer
 * @param count The count target, cleared to 0
 * @param format Format of the count target, with at least a red and a green channel
 * @param depth Depth target of the count, of BOX_GPU_DEPTH_FORMAT and the size of the count
 * @param width Width of the view in the count
 * @param height Height of the view in the count
 * @return Whether the pass was recorded, false without a mesh shader
 */
bool box_gpu_draw_overdraw(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    const box_render_packet_t *packet,
    const box_render_view_t *v,
    WGPUBindGroup group,
    int32_t slot,
    WGPUTextureView count,
    WGPUTextureFormat format,
    WGPUTextureView depth,
    uint32_t width,
    uint32_t height);

/** Render the views of a target in order with the forward pass.
 *
 * A lit view with opaque meshes records its depth prepasses before its forward pass. Between
 * the last prepass and the forward pass the depth of every opaque mesh is complete and nothing
 * is shaded yet: the compute passes that read that depth (Gtao) record there.
 *
 * @param gpu The backend
 * @param t The target
 * @param packet The packet with the views and batches
 * @param frame The target of the packet
 * @param encoder The encoder of the frame
 * @param color The texture view the views render into
 * @param texture The texture of that view, which the opaque snapshot of a view without effects
 * copies
 */
void box_gpu_draw_views(
    box_gpu_t *gpu,
    box_gpu_target_t *t,
    const box_render_packet_t *packet,
    const box_render_target_t *frame,
    WGPUCommandEncoder encoder,
    WGPUTextureView color,
    WGPUTexture texture);

/** Write the camera a view culls with in a target.
 *
 * @param gpu The backend
 * @param t The target
 * @param v The view
 * @param slot Slot of the view in the view buffer
 * @return The camera, valid until the next one is written
 */
box_gpu_lens_t* box_gpu_lens_write(
    box_gpu_t *gpu,
    const box_gpu_target_t *t,
    const box_render_view_t *v,
    int32_t slot);

/** Get the camera a view of the target being rendered culls with.
 *
 * @param gpu The backend
 * @param slot Slot of the view in the view buffer
 * @return The camera, valid until the next one is written
 */
const box_gpu_lens_t* box_gpu_lens(
    const box_gpu_t *gpu,
    int32_t slot);

/** Get the plane whose dot with a world position is its depth in a view.
 *
 * @param view The view matrix
 * @param out Receives the plane
 */
void box_gpu_lens_shadow_plane(
    mat4 view,
    vec4 out);

/** Create the layouts of the scatter pass.
 *
 * @param gpu The backend
 */
void box_gpu_scatter_init(
    box_gpu_t *gpu);

/** Release the pipeline and layouts of the scatter pass.
 *
 * @param gpu The backend
 */
void box_gpu_scatter_fini(
    box_gpu_t *gpu);

/** Run the scatters of a packet, after its uploads and before its targets render.
 *
 * @param gpu The backend
 * @param packet The packet
 */
void box_gpu_scatter(
    box_gpu_t *gpu,
    const box_render_packet_t *packet);

/** Create the layouts of the compose pass.
 *
 * @param gpu The backend
 */
void box_gpu_compose_init(
    box_gpu_t *gpu);

/** Release the pipeline, layouts and buffers of the compose pass.
 *
 * @param gpu The backend
 */
void box_gpu_compose_fini(
    box_gpu_t *gpu);

/** Run the composes of a packet, after its scatters and before its targets render: place the
 * slots of every mover page in the world with the mover table.
 *
 * @param gpu The backend
 * @param packet The packet
 */
void box_gpu_compose(
    box_gpu_t *gpu,
    const box_render_packet_t *packet);

/** Release the instance bind groups of a buffer, the transform stream of a page.
 *
 * @param b The buffer
 */
void box_gpu_instance_groups_release(
    box_gpu_buffer_t *b);

/** Release the instance bind groups of every instance page with a buffer of surface assets,
 * before the buffer is released: the own surface assets of a mesh.
 *
 * @param gpu The backend
 * @param assets The buffer of surface assets
 */
void box_gpu_instance_groups_drop(
    box_gpu_t *gpu,
    WGPUBuffer assets);

#endif

#endif
