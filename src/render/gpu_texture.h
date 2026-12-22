/**
 * @file render/gpu_texture.h
 * @brief Textures, samplers, placeholders and texture uploads of the webgpu backend.
 */

#ifndef BOX_RENDER_GPU_TEXTURE_H
#define BOX_RENDER_GPU_TEXTURE_H

#include "gpu.h"

#ifdef BOX_RENDER_WGPU

/** Create the bind group layout of the texture layers and the default textures.
 *
 * @param gpu The backend
 */
void box_gpu_texture_init(
    box_gpu_t *gpu);

/** Release the textures, samplers and bind groups of the texture layers.
 *
 * @param gpu The backend
 */
void box_gpu_texture_fini(
    box_gpu_t *gpu);

/** Create, replace or release a texture from a BOX_RENDER_TEXTURE resource.
 *
 * @param gpu The backend
 * @param op What happens to the texture
 * @param handle Handle of the texture
 * @param desc Size followed by the pixels, a box_render_texture_region_t for an update, NULL
 * for a release
 */
void box_gpu_texture_apply(
    box_gpu_t *gpu,
    box_render_resource_op_t op,
    uint32_t handle,
    const box_render_texture_desc_t *desc);

/** Generate the mip levels of the queued textures, after the resources of a packet applied.
 *
 * A texture a batch binds in a color layer averages linear light, others the stored values;
 * every chain of the frame is submitted at once, and one that cannot be made stays queued.
 *
 * @param gpu The backend
 * @param packet The packet whose batches tell the layers that bind the textures
 */
void box_gpu_texture_mips(
    box_gpu_t *gpu,
    const box_render_packet_t *packet);

/** Create a 2D view of a range of mip levels of one layer of a texture. An sRGB view leaves out
 * the storage usage of the texture, which sRGB formats do not have.
 *
 * @param texture The texture
 * @param format Format of the view
 * @param level First mip level
 * @param count Mip levels of the view
 * @param layer Array layer of the view
 * @return The view
 */
WGPUTextureView box_gpu_texture_level_view(
    WGPUTexture texture,
    WGPUTextureFormat format,
    uint32_t level,
    uint32_t count,
    uint32_t layer);

/** Create a 2D texture with its linear and sRGB views and a new serial. An RGBA8Unorm texture
 * has an sRGB view; the sRGB view of another format is a second view as stored.
 *
 * @param gpu The backend
 * @param width Width of the first level
 * @param height Height of the first level
 * @param format Format of the texture
 * @param mips Mip levels
 * @param usage Usage of the texture
 * @return The texture, not in the map of the handles
 */
box_gpu_texture_t* box_gpu_texture_create(
    box_gpu_t *gpu,
    uint32_t width,
    uint32_t height,
    WGPUTextureFormat format,
    uint32_t mips,
    WGPUTextureUsage usage);

/** Get the texture of a handle.
 *
 * @param gpu The backend
 * @param handle Texture handle
 * @return The texture, NULL for 0, a target handle or a handle without one
 */
box_gpu_texture_t* box_gpu_texture_get(
    const box_gpu_t *gpu,
    uint32_t handle);

/** Width and height a texture has at most to be a layer of a page */
#define BOX_GPU_TEXTURE_PAGE_SIZE (128)

/** Take a free layer of a page of a size, format, mip count and usage, creating a page with
 * twice the layers of the largest of the kind when every page of the kind is full.
 *
 * @param gpu The backend
 * @param width Width of the first level
 * @param height Height of the first level
 * @param format Format of the layers
 * @param mips Mip levels
 * @param usage Usage of the array texture
 * @param layer Receives the layer
 * @return The page
 */
box_gpu_texture_page_t* box_gpu_texture_page_take(
    box_gpu_t *gpu,
    uint32_t width,
    uint32_t height,
    WGPUTextureFormat format,
    uint32_t mips,
    WGPUTextureUsage usage,
    uint32_t *layer);

/** Return a layer to its page, releasing the page once no layer of it is in use.
 *
 * @param gpu The backend
 * @param page The page
 * @param layer The layer
 */
void box_gpu_texture_page_give(
    box_gpu_t *gpu,
    box_gpu_texture_page_t *page,
    uint32_t layer);

/** Subresource of a texture to use as output */
typedef enum box_gpu_texture_layout_t {
    BOX_GPU_TEXTURE_STANDALONE, /**< Independent texture */
    BOX_GPU_TEXTURE_LAYER,      /**< One layer of an array */
    BOX_GPU_TEXTURE_BASE_LAYER  /**< Base mip of an array layer */
} box_gpu_texture_layout_t;

/** Get the texture of a handle that a texture graph writes, creating it with storage binding
 *
 * An RGBA8Unorm texture has an sRGB view, which the color layers sample. Its levels below the
 * first are generated once box_gpu_texture_output_written queued them.
 *
 * A layered output no larger than BOX_GPU_TEXTURE_PAGE_SIZE is a layer of a page of its size,
 * format, mip count and usage (box_gpu_texture_page_t): its views and copies address its layer
 * of the array texture of the page.
 *
 * @param gpu The backend
 * @param handle Handle of the texture
 * @param width Width of the first level
 * @param height Height of the first level
 * @param format RGBA8Unorm, RGBA16Float, R8Unorm, R32Float or RGBA32Float
 * @param color The texture holds display encoded color, whose levels average linear light
 * @param layout Subresource layout of the output texture
 * @return The texture
 */
box_gpu_texture_t* box_gpu_texture_output(
    box_gpu_t *gpu,
    uint32_t handle,
    uint32_t width,
    uint32_t height,
    WGPUTextureFormat format,
    bool color,
    box_gpu_texture_layout_t layout);

/** Record a render pass that writes the first level of the texture of a handle from a view of
 * the same size through the blit pipeline, for a format that cannot be a storage texture.
 *
 * @param gpu The backend
 * @param encoder The encoder
 * @param handle Handle of the texture, made by box_gpu_texture_output
 * @param group Blit group that samples a filterable view, made by box_gpu_texture_blit_group
 * @return Whether the pass was recorded, false while the blit pipeline does not exist
 */
bool box_gpu_texture_output_blit(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    uint32_t handle,
    WGPUBindGroup group);

/** Queue the levels below the first of the texture of a handle whose first level was written,
 * so box_gpu_texture_mips generates them before the passes of the packet sample it.
 *
 * @param gpu The backend
 * @param handle Handle of the texture
 */
void box_gpu_texture_output_written(
    box_gpu_t *gpu,
    uint32_t handle);

/** Get the serial of the image of a texture handle, which changes with every image written to
 * it and is unique across textures.
 *
 * @param gpu The backend
 * @param handle Handle of the texture, without BOX_RENDER_TEXTURE_TARGET
 * @return The serial, 0 when the handle has no texture
 */
uint32_t box_gpu_texture_serial(
    box_gpu_t *gpu,
    uint32_t handle);

/** Get the view a texture graph samples the image of a handle with: the output of a target,
 * or the texture of the handle decoded from display encoding or as stored.
 *
 * @param gpu The backend
 * @param handle Handle of the texture, with BOX_RENDER_TEXTURE_TARGET for a target
 * @param linear Read the color channels as stored
 * @return The view of every level, NULL when the handle has no image
 */
WGPUTextureView box_gpu_texture_sampled_view(
    box_gpu_t *gpu,
    uint32_t handle,
    bool linear);

/** Get the view a light cookie samples a texture through: every level as stored, so a texture
 * that is not single channel reads its stored red channel, not decoded from sRGB.
 *
 * @param gpu The backend
 * @param handle Texture handle
 * @return The view, NULL when the backend has no image of the handle or it is float32
 */
WGPUTextureView box_gpu_texture_cookie(
    box_gpu_t *gpu,
    uint32_t handle);

/** Get the view of every level of a texture as stored, as an array of its one layer, which a
 * light cookie binds.
 *
 * @param tex The texture
 * @return The view, made the first time
 */
WGPUTextureView box_gpu_texture_layered(
    box_gpu_texture_t *tex);

/** Get the view a particle sprite samples a texture through, decoded from sRGB, and queue its
 * levels for generation in linear light.
 *
 * @param gpu The backend
 * @param handle Texture handle, 0 or one the backend lacks for white
 * @return The view
 */
WGPUTextureView box_gpu_texture_color(
    box_gpu_t *gpu,
    uint32_t handle);

/** Get the sampler of a descriptor, created on first use. Every sampler of the backend comes
 * from here: callers share samplers of equal state and never release them.
 *
 * @param gpu The backend
 * @param desc The descriptor of the sampler, its label and chain are ignored
 * @return The sampler
 */
WGPUSampler box_gpu_sampler(
    box_gpu_t *gpu,
    const WGPUSamplerDescriptor *desc);

/** Get the view of a placeholder texture, created on first use. Callers share the placeholders
 * of equal descriptions and never release them.
 *
 * @param gpu The backend
 * @param desc The description of the placeholder
 * @return The view
 */
WGPUTextureView box_gpu_placeholder_view(
    box_gpu_t *gpu,
    const box_gpu_placeholder_t *desc);

/** Get the sampler of a wrap mode and an anisotropy, created on first use.
 *
 * @param gpu The backend
 * @param wrap The TextureWrap
 * @param anisotropy Anisotropic samples, rounded down to a power of two up to 16
 * @return The sampler
 */
WGPUSampler box_gpu_texture_sampler(
    box_gpu_t *gpu,
    uint32_t wrap,
    uint32_t anisotropy);

#endif

#endif
