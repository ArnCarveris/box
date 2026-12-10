/**
 * @file render/gpu_material.h
 * @brief Material bind groups and draw kinds of the webgpu backend.
 */

#ifndef BOX_RENDER_GPU_MATERIAL_H
#define BOX_RENDER_GPU_MATERIAL_H

#include "gpu.h"

#ifdef BOX_RENDER_WGPU

/** Release the bindings and their bind groups.
 *
 * @param gpu The backend
 */
void box_gpu_materials_clear(
    box_gpu_t *gpu);

/** Create, replace or destroy a binding (BOX_RENDER_BINDING).
 *
 * @param gpu The backend
 * @param op What happens to it
 * @param handle Its handle
 * @param desc Its description, NULL for a destroy
 */
void box_gpu_binding_apply(
    box_gpu_t *gpu,
    box_render_resource_op_t op,
    uint32_t handle,
    const box_render_binding_t *desc);

/** Get a binding.
 *
 * @param gpu The backend
 * @param handle Its handle, 0 for the binding of the batches that bind no textures
 * @return The binding, that of the batches that bind no textures for an unknown handle
 */
box_gpu_binding_t* box_gpu_binding_get(
    box_gpu_t *gpu,
    uint32_t handle);

/** Release the bind groups of the bindings that bind a texture handle, after the texture of the
 * handle was created, replaced or destroyed.
 *
 * @param gpu The backend
 * @param handle The texture handle, with BOX_RENDER_TEXTURE_TARGET for the image of a target
 */
void box_gpu_materials_forget(
    box_gpu_t *gpu,
    uint32_t handle);

/** Get the bind group of the texture layers and sampler of a batch, created on first use.
 *
 * A layer whose handle has BOX_RENDER_TEXTURE_TARGET samples the image of that target, or the
 * default of the layer while the target itself renders or does not exist.
 *
 * A batch that draws with the texture_blend variant (box_gpu_texture_blends) gets the group of
 * its TextureBlend instead (blend_layout): the texture arrays of its layers, its mask, its
 * emissive layer, the sampler and the uniforms of its layers.
 *
 * @param gpu The backend
 * @param packet The packet of the batch, whose data holds its TextureBlend and which sets the
 * anisotropic samples of the sampler
 * @param b The batch
 * @return The bind group
 */
WGPUBindGroup box_gpu_material_group(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    const box_render_batch_t *b);

/** Binding of the DrawKind of mesh.wgsl in the material and blend groups, a uniform with a
 * dynamic offset */
#define BOX_GPU_DRAW_KIND_BINDING (11)

/** Binding of the foam texture of a water batch in the material group (foam_map of
 * mesh.wgsl), white for a batch without one */
#define BOX_GPU_MATERIAL_FOAM_BINDING (12)

/** Binding of the height map of a parallax batch in the material group (height_map of
 * mesh_surface.wgsl), white for a batch without one */
#define BOX_GPU_MATERIAL_HEIGHT_BINDING (18)

/** Bytes between two DrawKinds in draw_kinds, the largest uniform offset alignment */
#define BOX_GPU_DRAW_KIND_STRIDE (256)

/** DrawKinds in draw_kinds: the BlendMode in the low 4 bits, then transmissive, then the alpha
 * test */
#define BOX_GPU_DRAW_KINDS (64)

/** Check whether a batch draws with the layers variants of the mesh pipelines: an opaque,
 * alpha tested or blended batch of a mesh shader with TextureLayers, not transmissive, or a
 * water batch with TextureLayers (fs_water_layers).
 *
 * Its forward and depth prepass pipelines have the layers layouts and bind the group of
 * box_gpu_forward_group; its shadows bind the group without layers.
 *
 * @param b The batch
 * @return Whether it applies texture layers
 */
bool box_gpu_layered(
    const box_render_batch_t *b);

/** Get the bind group the forward and depth prepass pipelines of a batch bind in group 1: the
 * layers group of a batch with box_gpu_layered, else box_gpu_material_group.
 *
 * The layers group binds the entries of the material or blend group of the batch, the texture
 * array of the layer maps and the uniform buffer of each layer entity, which it writes when the
 * values of the layer changed, shared by every batch with the layer.
 *
 * @param gpu The backend
 * @param packet The packet of the batch
 * @param b The batch
 * @return The bind group
 */
WGPUBindGroup box_gpu_forward_group(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    const box_render_batch_t *b);

/** Get a hash of what the material group of a TextureBlend batch shades with: its blend, array
 * versions, emissive layer and sampler, and with TextureLayers its layers, their array version and
 * values. Unlike the group it does not change when a terrain blend atlas is made again.
 *
 * @param gpu The backend
 * @param packet The packet of the batch
 * @param b The batch
 * @return The hash
 */
uint64_t box_gpu_forward_content(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    const box_render_batch_t *b);

/** Get the layouts of the layers variants of the mesh pipelines, made on first use.
 *
 * @param gpu The backend
 * @param blend Whether the variant blends the layers of a TextureBlend
 * @return The layout
 */
const box_gpu_layout_t* box_gpu_layer_pipeline_layout(
    box_gpu_t *gpu,
    bool blend);

/** Release the layouts of the layers variants.
 *
 * @param gpu The backend
 */
void box_gpu_layer_layouts_fini(
    box_gpu_t *gpu);

/** Check whether a batch draws with the texture_blend variant of the mesh pipeline: a batch of
 * the mesh shader with a TextureBlend, of any blend mode, alpha tested or transmissive.
 *
 * Its alpha tested depth prepass and shadow pipelines bind the blend group too.
 *
 * @param b The batch
 * @return Whether it blends texture layers
 */
bool box_gpu_texture_blends(
    const box_render_batch_t *b);

#endif

#endif
