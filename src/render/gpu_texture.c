/**
 * @file render/gpu_texture.c
 * @brief Textures, their mip chains, samplers and placeholders of the webgpu backend.
 *
 * A texture is uploaded into its first mip level; the blit pipeline renders every further
 * level from the one above it, in linear light for the color layers. The levels of an RGBA8Unorm
 * texture with storage usage that average their stored values are mip dispatches instead.
 *
 * A single channel texture is R8Unorm, sampled and averaged as stored by every layer.
 */

#include "gpu.h"
#include "packet_texture_graph.h"
#include "gpu_texture_blend.h"
#include "gpu_batch.h"
#include "gpu_material.h"
#include "gpu_texture.h"
#include "gpu_texture_graph.h"
#include "gpu_terrain.h"
#include <stddef.h>

#ifdef BOX_RENDER_WGPU

#define BOX_GPU_MIP_PASSES (256)

/** Layers of the first page of a size, format and mip count; each next page has twice the layers
 * of the last, up to the device limit and BOX_GPU_TEXTURE_PAGE_BYTES */
#define BOX_GPU_TEXTURE_PAGE_LAYERS (16)

/** Bytes of the levels of the layers of a page at most */
#define BOX_GPU_TEXTURE_PAGE_BYTES (32 * 1024 * 1024)

/** Pixel of the default albedo, emissive and ORM layers: no occlusion, the material roughness
 * and metallic */
static const uint8_t box_gpu_white[4] = { 255, 255, 255, 255 };

/** Pixel of the default normal layer, a normal along the surface normal */
static const uint8_t box_gpu_flat[4] = { 128, 128, 255, 255 };

uint32_t box_gpu_mip_count(
    uint32_t width,
    uint32_t height)
{
    uint32_t result = 1, size = width > height ? width : height;
    while (size > 1) {
        size >>= 1;
        result ++;
    }

    return result;
}

WGPUTextureView box_gpu_texture_level_view(
    WGPUTexture texture,
    WGPUTextureFormat format,
    uint32_t level,
    uint32_t count,
    uint32_t layer)
{
    WGPUTextureViewDescriptor desc = WGPU_TEXTURE_VIEW_DESCRIPTOR_INIT;
    desc.format = format;
    desc.dimension = WGPUTextureViewDimension_2D;
    desc.baseMipLevel = level;
    desc.mipLevelCount = count;
    desc.baseArrayLayer = layer;
    desc.arrayLayerCount = 1;
    desc.aspect = WGPUTextureAspect_All;
    if (format == BOX_GPU_TEXTURE_SRGB) {
        desc.usage = wgpuTextureGetUsage(texture) & ~WGPUTextureUsage_StorageBinding;
    }

    return wgpuTextureCreateView(texture, &desc);
}

/** Create a texture object, with the sRGB view format of an RGBA8Unorm texture.
 *
 * @param gpu The backend
 * @param width Width in pixels
 * @param height Height in pixels
 * @param layers Array layers
 * @param format Format of the texture
 * @param mips Mip levels
 * @param usage Usage of the texture
 * @return The texture object
 */
static WGPUTexture box_gpu_texture_object(
    box_gpu_t *gpu,
    uint32_t width,
    uint32_t height,
    uint32_t layers,
    WGPUTextureFormat format,
    uint32_t mips,
    WGPUTextureUsage usage)
{
    bool rgba8 = format == BOX_GPU_TEXTURE_FORMAT;
    WGPUTextureFormat srgb = BOX_GPU_TEXTURE_SRGB;

    return wgpuDeviceCreateTexture(gpu->device, &(WGPUTextureDescriptor){
        .usage = usage,
        .dimension = WGPUTextureDimension_2D,
        .size = { width, height, layers },
        .format = format,
        .mipLevelCount = mips,
        .sampleCount = 1,
        .viewFormatCount = rgba8 ? 1 : 0,
        .viewFormats = rgba8 ? &srgb : NULL
    });
}

/** Make the texture of a layer of a texture object: its views of every mip level of the layer.
 *
 * @param gpu The backend
 * @param texture The texture object
 * @param layer The layer
 * @param width Width of the first level
 * @param height Height of the first level
 * @param format Format of the texture
 * @param mips Mip levels
 * @return The texture
 */
static box_gpu_texture_t* box_gpu_texture_of(
    box_gpu_t *gpu,
    WGPUTexture texture,
    uint32_t layer,
    uint32_t width,
    uint32_t height,
    WGPUTextureFormat format,
    uint32_t mips)
{
    box_gpu_texture_t *result = ecs_os_calloc_t(box_gpu_texture_t);
    WGPUTextureFormat srgb = format == BOX_GPU_TEXTURE_FORMAT ? BOX_GPU_TEXTURE_SRGB : format;
    result->texture = texture;
    result->layer = layer;
    result->linear = box_gpu_texture_level_view(texture, format, 0, mips, layer);
    result->srgb = box_gpu_texture_level_view(texture, srgb, 0, mips, layer);
    result->format = format;
    result->width = width;
    result->height = height;
    result->mips = mips;
    result->serial = ++ gpu->texture_serial;
    result->generation = ++ gpu->texture_generation;
    result->single = format == BOX_GPU_TEXTURE_SINGLE;
    result->space = result->single ? BOX_GPU_MIP_LINEAR : BOX_GPU_MIP_UNKNOWN;
    result->mipped = mips == 1;

    return result;
}

box_gpu_texture_t* box_gpu_texture_create(
    box_gpu_t *gpu,
    uint32_t width,
    uint32_t height,
    WGPUTextureFormat format,
    uint32_t mips,
    WGPUTextureUsage usage)
{
    WGPUTexture texture = box_gpu_texture_object(gpu, width, height, 1, format, mips, usage);

    return box_gpu_texture_of(gpu, texture, 0, width, height, format, mips);
}

/** Get the bytes of the levels of a layer of a page.
 *
 * @param format Format of the layer
 * @param width Width of the first level
 * @param height Height of the first level
 * @param mips Mip levels
 * @return The bytes
 */
static uint64_t box_gpu_texture_layer_bytes(
    WGPUTextureFormat format,
    uint32_t width,
    uint32_t height,
    uint32_t mips)
{
    uint64_t result = 0;
    uint32_t level;
    for (level = 0; level < mips; level ++) {
        uint64_t w = width >> level, h = height >> level;
        result += (w ? w : 1) * (h ? h : 1) * box_gpu_tg_texel_size(format);
    }

    return result;
}

box_gpu_texture_page_t* box_gpu_texture_page_take(
    box_gpu_t *gpu,
    uint32_t width,
    uint32_t height,
    WGPUTextureFormat format,
    uint32_t mips,
    WGPUTextureUsage usage,
    uint32_t *layer)
{
    box_gpu_texture_page_t *result = NULL;
    uint32_t layers = BOX_GPU_TEXTURE_PAGE_LAYERS / 2, most = gpu->limits.maxTextureArrayLayers;
    uint64_t bytes = box_gpu_texture_layer_bytes(format, width, height, mips);
    int32_t i;
    for (i = 0; i < ecs_vec_count(&gpu->texture_pages) && !result; i ++) {
        box_gpu_texture_page_t *p = *ecs_vec_get_t(&gpu->texture_pages,
            box_gpu_texture_page_t*, i);
        if (p->format != format || p->width != width || p->height != height ||
            p->mips != mips || p->usage != usage)
        {
            continue;
        }

        if (p->used < p->layers) {
            result = p;
        } else if (p->layers > layers) {
            layers = p->layers;
        }
    }

    if (!result) {
        layers *= 2;
        if (bytes * layers > BOX_GPU_TEXTURE_PAGE_BYTES) {
            layers = (uint32_t)(BOX_GPU_TEXTURE_PAGE_BYTES / bytes);
        }

        if (most && layers > most) {
            layers = most;
        }

        if (!layers) {
            layers = 1;
        }

        result = ecs_os_calloc_t(box_gpu_texture_page_t);
        result->texture = box_gpu_texture_object(gpu, width, height, layers, format, mips, usage);
        result->usage = usage;
        result->format = format;
        result->width = width;
        result->height = height;
        result->mips = mips;
        result->layers = layers;
        result->taken = ecs_os_calloc_n(bool, (int32_t)layers);
        *ecs_vec_append_t(NULL, &gpu->texture_pages, box_gpu_texture_page_t*) = result;
    }

    for (*layer = 0; result->taken[*layer]; (*layer) ++) { }
    result->taken[*layer] = true;
    result->used ++;

    return result;
}

void box_gpu_texture_page_give(
    box_gpu_t *gpu,
    box_gpu_texture_page_t *page,
    uint32_t layer)
{
    int32_t i;
    page->taken[layer] = false;
    page->used --;
    if (page->used) {
        goto done;
    }

    for (i = 0; i < ecs_vec_count(&gpu->texture_pages); i ++) {
        if (*ecs_vec_get_t(&gpu->texture_pages, box_gpu_texture_page_t*, i) == page) {
            ecs_vec_remove_t(&gpu->texture_pages, box_gpu_texture_page_t*, i);
            break;
        }
    }

    wgpuTextureRelease(page->texture);
    ecs_os_free(page->taken);
    ecs_os_free(page);
done:
    return;
}

box_gpu_texture_t* box_gpu_texture_get(
    const box_gpu_t *gpu,
    uint32_t handle)
{
    return handle && !(handle & BOX_RENDER_TEXTURE_TARGET)
        ? ecs_map_get_deref(&gpu->textures, box_gpu_texture_t, handle)
        : NULL;
}

/** Create a texture and upload its first mip level.
 *
 * @param gpu The backend
 * @param width Width in pixels
 * @param height Height in pixels
 * @param pixels RGBA8 rows, or R8 rows of a single channel texture, the first row is the top
 * of the image
 * @param single Whether the texture has a single channel, BOX_GPU_TEXTURE_SINGLE
 * @return The texture
 */
static box_gpu_texture_t* box_gpu_texture_new(
    box_gpu_t *gpu,
    uint32_t width,
    uint32_t height,
    const uint8_t *pixels,
    bool single)
{
    uint32_t texel = single ? 1 : 4;
    box_gpu_texture_t *result = box_gpu_texture_create(gpu, width, height,
        single ? BOX_GPU_TEXTURE_SINGLE : BOX_GPU_TEXTURE_FORMAT, box_gpu_mip_count(width, height),
        WGPUTextureUsage_TextureBinding | WGPUTextureUsage_CopyDst |
            WGPUTextureUsage_RenderAttachment);
    WGPUTexelCopyTextureInfo dst = {
        .texture = result->texture,
        .aspect = WGPUTextureAspect_All
    };
    WGPUTexelCopyBufferLayout layout = {
        .bytesPerRow = width * texel,
        .rowsPerImage = height
    };
    WGPUExtent3D extent = { width, height, 1 };
    box_gpu_queue_write_texture(gpu->queue, &dst, pixels, (size_t)width * height * texel, &layout,
        &extent);

    return result;
}

/** Release the views and groups of the mip chain of a texture.
 *
 * @param tex The texture
 */
static void box_gpu_texture_chain_free(
    box_gpu_texture_t *tex)
{
    box_gpu_mip_chain_t *c = tex->chain;
    uint32_t level;
    if (!c) {
        goto done;
    }

    for (level = 0; level < c->levels; level ++) {
        wgpuTextureViewRelease(c->views[level]);
        if (level + 1 < c->levels) {
            wgpuBindGroupRelease(c->groups[level]);
        }
    }

    ecs_os_free(c->views);
    ecs_os_free(c->groups);
    ecs_os_free(c);
    tex->chain = NULL;
done:
    return;
}

/** Check whether the levels of a texture in a format are stored by the mip dispatches of
 * blit.wgsl: an RGBA8Unorm texture with storage usage whose levels average its stored values.
 *
 * @param tex The texture
 * @param format Format of the levels
 * @return Whether its levels are stored
 */
static bool box_gpu_texture_stored(
    const box_gpu_texture_t *tex,
    WGPUTextureFormat format)
{
    return format == BOX_GPU_TEXTURE_FORMAT && tex->format == BOX_GPU_TEXTURE_FORMAT &&
        (wgpuTextureGetUsage(tex->texture) & WGPUTextureUsage_StorageBinding);
}

/** Get the mip chain of a texture in a format, made again when it has another format.
 *
 * @param gpu The backend
 * @param tex The texture
 * @param format Format of the views
 * @return The chain
 */
static box_gpu_mip_chain_t* box_gpu_texture_chain(
    box_gpu_t *gpu,
    box_gpu_texture_t *tex,
    WGPUTextureFormat format)
{
    box_gpu_mip_chain_t *c = tex->chain;
    uint32_t level;
    if (c && c->format == format) {
        goto done;
    }

    box_gpu_texture_chain_free(tex);
    c = tex->chain = ecs_os_calloc_t(box_gpu_mip_chain_t);
    c->format = format;
    c->levels = tex->mips;
    c->stored = box_gpu_texture_stored(tex, format);
    c->views = ecs_os_calloc_n(WGPUTextureView, (int32_t)tex->mips);
    c->groups = ecs_os_calloc_n(WGPUBindGroup, (int32_t)tex->mips);
    for (level = 0; level < tex->mips; level ++) {
        c->views[level] = box_gpu_texture_level_view(tex->texture, format, level, 1,
            tex->layer);
        if (level && c->stored) {
            WGPUBindGroupEntry entries[3] = {
                { .binding = 0, .textureView = c->views[level - 1] },
                { .binding = 1, .sampler = gpu->sampler },
                { .binding = 2, .textureView = c->views[level] }
            };
            c->groups[level - 1] = wgpuDeviceCreateBindGroup(gpu->device,
                &(WGPUBindGroupDescriptor){
                    .layout = gpu->mip_layout,
                    .entryCount = 3,
                    .entries = entries
                });
        } else if (level) {
            c->groups[level - 1] = box_gpu_texture_blit_group(gpu, c->views[level - 1]);
        }
    }

done:
    return c;
}

/** Release a texture, its views and its mip chain, and its layer of a page.
 *
 * @param gpu The backend
 * @param tex The texture
 */
static void box_gpu_texture_free(
    box_gpu_t *gpu,
    box_gpu_texture_t *tex)
{
    box_gpu_texture_chain_free(tex);
    wgpuTextureViewRelease(tex->linear);
    wgpuTextureViewRelease(tex->srgb);
    BOX_GPU_RELEASE(tex->layered, wgpuTextureViewRelease);
    if (tex->page) {
        box_gpu_texture_page_give(gpu, tex->page, tex->layer);
    } else {
        wgpuTextureRelease(tex->texture);
    }

    ecs_os_free(tex);
}

void box_gpu_texture_init(
    box_gpu_t *gpu)
{
    WGPUBindGroupLayoutEntry entries[BOX_GPU_BLEND_ENTRIES > BOX_GPU_MATERIAL_ENTRIES
        ? BOX_GPU_BLEND_ENTRIES : BOX_GPU_MATERIAL_ENTRIES];
    uint32_t kinds[BOX_GPU_DRAW_KINDS * BOX_GPU_DRAW_KIND_STRIDE / sizeof(uint32_t)] = {0};
    int32_t i;
    gpu->material_layout = box_gpu_bind_layout_reducible(gpu,
        &(WGPUBindGroupLayoutDescriptor){
            .entryCount = (size_t)box_gpu_material_layout_entries(entries),
            .entries = entries
        });
    gpu->blend_layout = box_gpu_bind_layout_reducible(gpu,
        &(WGPUBindGroupLayoutDescriptor){
            .entryCount = (size_t)box_gpu_blend_layout_entries(entries),
            .entries = entries
        });
    for (i = 0; i < BOX_GPU_DRAW_KINDS; i ++) {
        uint32_t *k = &kinds[i * BOX_GPU_DRAW_KIND_STRIDE / sizeof(uint32_t)];
        k[0] = (uint32_t)i & 15u;
        k[1] = ((uint32_t)i >> 4) & 1u;
        k[2] = ((uint32_t)i >> 5) & 1u;
    }

    gpu->draw_kinds = wgpuDeviceCreateBuffer(gpu->device, &(WGPUBufferDescriptor){
        .usage = WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst,
        .size = sizeof(kinds)
    });
    box_gpu_queue_write_buffer(gpu->queue, gpu->draw_kinds, 0, kinds, sizeof(kinds));
    gpu->white = box_gpu_texture_new(gpu, 1, 1, box_gpu_white, false);
    WGPUTextureViewDescriptor heights = WGPU_TEXTURE_VIEW_DESCRIPTOR_INIT;
    heights.format = BOX_GPU_TEXTURE_FORMAT;
    heights.dimension = WGPUTextureViewDimension_2DArray;
    heights.baseMipLevel = 0;
    heights.mipLevelCount = 1;
    heights.baseArrayLayer = 0;
    heights.arrayLayerCount = 1;
    heights.aspect = WGPUTextureAspect_All;
    gpu->blend_flat_heights = wgpuTextureCreateView(gpu->white->texture, &heights);
    gpu->flat = box_gpu_texture_new(gpu, 1, 1, box_gpu_flat, false);
    gpu->no_cookie = box_gpu_texture_new(gpu, 1, 1, box_gpu_white, true);
    ecs_map_init(&gpu->textures, NULL);
    ecs_vec_init_t(NULL, &gpu->texture_pages, box_gpu_texture_page_t*, 0);
    ecs_map_init(&gpu->bindings, NULL);
    ecs_vec_init_t(NULL, &gpu->mips, uint32_t, 0);
    box_gpu_blends_init(gpu);
}

void box_gpu_texture_fini(
    box_gpu_t *gpu)
{
    int32_t i;
    box_gpu_materials_clear(gpu);
    box_gpu_blends_fini(gpu);
    box_gpu_layer_layouts_fini(gpu);
    ecs_map_fini(&gpu->bindings);
    ecs_map_iter_t it = ecs_map_iter(&gpu->textures);
    while (ecs_map_next(&it)) {
        box_gpu_texture_free(gpu, ecs_map_ptr(&it));
    }

    ecs_map_fini(&gpu->textures);
    ecs_vec_fini_t(NULL, &gpu->texture_pages, box_gpu_texture_page_t*);
    ecs_vec_fini_t(NULL, &gpu->mips, uint32_t);
    for (i = 0; i < ecs_vec_count(&gpu->samplers); i ++) {
        wgpuSamplerRelease(ecs_vec_get_t(&gpu->samplers, box_gpu_sampler_t, i)->sampler);
    }

    ecs_vec_fini_t(NULL, &gpu->samplers, box_gpu_sampler_t);
    for (i = 0; i < ecs_vec_count(&gpu->placeholders); i ++) {
        box_gpu_placeholder_entry_t *p = ecs_vec_get_t(&gpu->placeholders,
            box_gpu_placeholder_entry_t, i);
        box_gpu_texture_release(&p->texture, &p->view);
    }

    ecs_vec_fini_t(NULL, &gpu->placeholders, box_gpu_placeholder_entry_t);

    BOX_GPU_RELEASE(gpu->blend_flat_heights, wgpuTextureViewRelease);

    if (gpu->white) {
        box_gpu_texture_free(gpu, gpu->white);
        gpu->white = NULL;
    }

    if (gpu->flat) {
        box_gpu_texture_free(gpu, gpu->flat);
        gpu->flat = NULL;
    }

    if (gpu->no_cookie) {
        box_gpu_texture_free(gpu, gpu->no_cookie);
        gpu->no_cookie = NULL;
    }

    BOX_GPU_RELEASE(gpu->material_layout, wgpuBindGroupLayoutRelease);
    BOX_GPU_RELEASE(gpu->draw_kinds, wgpuBufferRelease);
    BOX_GPU_RELEASE(gpu->blend_layout, wgpuBindGroupLayoutRelease);
}

/** Create a texture with one mip level and no pixels, which the backend clears to zero.
 *
 * @param gpu The backend
 * @param width Width in pixels
 * @param height Height in pixels
 * @return The texture
 */
static box_gpu_texture_t* box_gpu_texture_single(
    box_gpu_t *gpu,
    uint32_t width,
    uint32_t height)
{
    box_gpu_texture_t *result = box_gpu_texture_create(gpu, width, height,
        BOX_GPU_TEXTURE_FORMAT, 1, WGPUTextureUsage_TextureBinding | WGPUTextureUsage_CopyDst);
    result->space = BOX_GPU_MIP_LINEAR;

    return result;
}

/** Write a region of a texture with one mip level, creating the texture when the handle has none
 * of the size of the update.
 *
 * @param gpu The backend
 * @param handle Handle of the texture
 * @param region The region, followed by its pixels
 */
static void box_gpu_texture_update(
    box_gpu_t *gpu,
    uint32_t handle,
    const box_render_texture_region_t *region)
{
    box_gpu_texture_t *tex = ecs_map_get_deref(&gpu->textures, box_gpu_texture_t, handle);
    uint32_t width = region->texture.width, height = region->texture.height;
    if (!width || !height || !region->width || !region->height ||
        region->x + region->width > width || region->y + region->height > height)
    {
        goto done;
    }

    if (tex && (tex->mips != 1 || tex->width != width || tex->height != height))
    {
        box_gpu_materials_forget(gpu, handle);
        ecs_map_remove(&gpu->textures, handle);
        box_gpu_texture_free(gpu, tex);
        tex = NULL;
    }

    if (!tex) {
        box_gpu_materials_forget(gpu, handle);
        tex = box_gpu_texture_single(gpu, width, height);
        ecs_map_insert_ptr(&gpu->textures, handle, tex);
    }

    WGPUTexelCopyTextureInfo dst = {
        .texture = tex->texture,
        .origin = { region->x, region->y, 0 },
        .aspect = WGPUTextureAspect_All
    };
    WGPUTexelCopyBufferLayout layout = {
        .bytesPerRow = region->width * 4,
        .rowsPerImage = region->height
    };
    WGPUExtent3D extent = { region->width, region->height, 1 };
    box_gpu_queue_write_texture(gpu->queue, &dst, region + 1,
        (size_t)region->width * region->height * 4, &layout, &extent);
    tex->serial = ++ gpu->texture_serial;
done:
    return;
}

/** Store the image of a texture graph read from its file as the evaluation of the graph stores
 * it: in the output texture of the graph, in the format of the graph, then its mip levels.
 *
 * @param gpu The backend
 * @param handle Handle of the texture
 * @param desc The image, followed by its texels
 */
static void box_gpu_texture_graph_image(
    box_gpu_t *gpu,
    uint32_t handle,
    const box_render_texture_desc_t *desc)
{
    WGPUTextureFormat format = box_gpu_tg_image_format(desc->format);
    uint32_t texel = box_gpu_tg_texel_size(format);
    box_gpu_texture_t *tex = box_gpu_texture_output(gpu, handle, desc->width, desc->height,
        format, desc->format == GraphColor,
        desc->base_only ? BOX_GPU_TEXTURE_BASE_LAYER : BOX_GPU_TEXTURE_LAYER);
    WGPUTexelCopyTextureInfo dst = {
        .texture = tex->texture,
        .origin = { 0, 0, tex->layer },
        .aspect = WGPUTextureAspect_All
    };
    WGPUTexelCopyBufferLayout layout = {
        .bytesPerRow = desc->width * texel,
        .rowsPerImage = desc->height
    };
    WGPUExtent3D extent = { desc->width, desc->height, 1 };
    box_gpu_queue_write_texture(gpu->queue, &dst, desc + 1,
        (size_t)desc->width * desc->height * texel, &layout, &extent);
    box_gpu_texture_output_written(gpu, handle);
}

void box_gpu_texture_apply(
    box_gpu_t *gpu,
    box_render_resource_op_t op,
    uint32_t handle,
    const box_render_texture_desc_t *desc)
{
    box_gpu_terrain_input_changed(gpu, handle);
    if (op == BOX_RENDER_UPDATE && desc) {
        box_gpu_texture_update(gpu, handle, (const box_render_texture_region_t*)desc);
        goto done;
    }

    if (op != BOX_RENDER_DESTROY && desc && desc->graph && desc->width && desc->height) {
        box_gpu_texture_graph_image(gpu, handle, desc);
        goto done;
    }

    box_gpu_texture_t *tex = ecs_map_get_deref(&gpu->textures, box_gpu_texture_t, handle);
    box_gpu_mip_space_t space = BOX_GPU_MIP_UNKNOWN;
    box_gpu_materials_forget(gpu, handle);
    if (tex) {
        space = tex->space;
        ecs_map_remove(&gpu->textures, handle);
        box_gpu_texture_free(gpu, tex);
        gpu->texture_serial ++;
        gpu->texture_generation ++;
    }

    if (op == BOX_RENDER_DESTROY || !desc || !desc->width || !desc->height) {
        goto done;
    }

    tex = box_gpu_texture_new(gpu, desc->width, desc->height, (const uint8_t*)(desc + 1),
        desc->single_channel);
    if (!desc->single_channel) {
        tex->space = space;
    }

    ecs_map_insert_ptr(&gpu->textures, handle, tex);
    if (!tex->mipped) {
        *ecs_vec_append_t(NULL, &gpu->mips, uint32_t) = handle;
    }

done:
    return;
}

box_gpu_texture_t* box_gpu_texture_output(
    box_gpu_t *gpu,
    uint32_t handle,
    uint32_t width,
    uint32_t height,
    WGPUTextureFormat format,
    bool color,
    box_gpu_texture_layout_t layout)
{
    box_gpu_texture_t *result = ecs_map_get_deref(&gpu->textures, box_gpu_texture_t, handle);
    box_gpu_mip_space_t space = BOX_GPU_MIP_UNKNOWN;
    bool rgba8 = format == BOX_GPU_TEXTURE_FORMAT;
    uint32_t mips = layout == BOX_GPU_TEXTURE_BASE_LAYER || format == WGPUTextureFormat_R32Float ||
        format == WGPUTextureFormat_RGBA32Float ? 1 : box_gpu_mip_count(width, height);
    WGPUTextureUsage usage = WGPUTextureUsage_TextureBinding | WGPUTextureUsage_CopyDst |
        WGPUTextureUsage_CopySrc | WGPUTextureUsage_RenderAttachment |
        (format != BOX_GPU_TEXTURE_SINGLE ? WGPUTextureUsage_StorageBinding : 0);
    if (result && result->output && result->format == format && result->width == width &&
        result->height == height && result->mips == mips)
    {
        goto done;
    }

    box_gpu_terrain_input_changed(gpu, handle);
    box_gpu_materials_forget(gpu, handle);
    if (result) {
        space = result->space;
        ecs_map_remove(&gpu->textures, handle);
        box_gpu_texture_free(gpu, result);
    }

    if (layout != BOX_GPU_TEXTURE_STANDALONE && width <= BOX_GPU_TEXTURE_PAGE_SIZE &&
        height <= BOX_GPU_TEXTURE_PAGE_SIZE)
    {
        uint32_t layer;
        box_gpu_texture_page_t *page = box_gpu_texture_page_take(gpu, width, height, format,
            mips, usage, &layer);
        result = box_gpu_texture_of(gpu, page->texture, layer, width, height, format, mips);
        result->page = page;
    } else {
        result = box_gpu_texture_create(gpu, width, height, format, mips, usage);
    }

    result->output = true;
    result->space = result->single || !rgba8 ? BOX_GPU_MIP_LINEAR
        : color ? BOX_GPU_MIP_SRGB : space;
    result->mipped = true;
    ecs_map_insert_ptr(&gpu->textures, handle, result);
done:
    return result;
}

void box_gpu_texture_output_written(
    box_gpu_t *gpu,
    uint32_t handle)
{
    box_gpu_texture_t *tex = ecs_map_get_deref(&gpu->textures, box_gpu_texture_t, handle);
    int32_t i;
    if (!tex) {
        goto done;
    }

    box_gpu_terrain_input_changed(gpu, handle);
    tex->serial = ++ gpu->texture_serial;
    if (tex->mips == 1 || !tex->mipped) {
        goto done;
    }

    tex->mipped = false;
    for (i = 0; i < ecs_vec_count(&gpu->mips); i ++) {
        if (*ecs_vec_get_t(&gpu->mips, uint32_t, i) == handle) {
            goto done;
        }
    }

    *ecs_vec_append_t(NULL, &gpu->mips, uint32_t) = handle;
done:
    return;
}

bool box_gpu_texture_filterable(
    const box_gpu_texture_t *tex)
{
    WGPUTextureFormat format = tex->format;

    return format != WGPUTextureFormat_R32Float && format != WGPUTextureFormat_RGBA32Float;
}

uint32_t box_gpu_texture_serial(
    box_gpu_t *gpu,
    uint32_t handle)
{
    box_gpu_texture_t *tex = box_gpu_texture_get(gpu, handle);

    return tex ? tex->serial : 0;
}

WGPUTextureView box_gpu_texture_sampled_view(
    box_gpu_t *gpu,
    uint32_t handle,
    bool linear)
{
    box_gpu_texture_t *tex = box_gpu_texture_get(gpu, handle);
    box_gpu_target_t *target = handle & BOX_RENDER_TEXTURE_TARGET
        ? ecs_map_get_deref(&gpu->targets, box_gpu_target_t, handle & ~BOX_RENDER_TEXTURE_TARGET)
        : NULL;
    WGPUTextureView result = NULL;
    if (target) {
        result = target->output_view;
    } else if (tex) {
        result = linear ? tex->linear : tex->srgb;
    }

    return result;
}

WGPUBindGroup box_gpu_texture_blit_group(
    box_gpu_t *gpu,
    WGPUTextureView src)
{
    WGPUBindGroupEntry entries[2] = {
        { .binding = 0, .textureView = src },
        { .binding = 1, .sampler = gpu->sampler }
    };

    return wgpuDeviceCreateBindGroup(gpu->device, &(WGPUBindGroupDescriptor){
        .layout = gpu->blit_layout,
        .entryCount = 2,
        .entries = entries
    });
}

/** Record a pass that renders into a view through the blit pipeline with a group.
 *
 * @param gpu The backend
 * @param encoder The encoder the pass is recorded in
 * @param pipeline The blit pipeline of the format of the destination
 * @param group The blit group of the view sampled
 * @param dst The view rendered into
 */
static void box_gpu_texture_blit_with(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    WGPURenderPipeline pipeline,
    WGPUBindGroup group,
    WGPUTextureView dst)
{
    box_gpu_fullscreen_pass(gpu, encoder, &(box_gpu_fullscreen_t){
        .view = dst,
        .load = WGPULoadOp_Clear,
        .pipeline = pipeline,
        .group = group,
        .label = "texture mips"
    });
}

void box_gpu_texture_blit(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    WGPURenderPipeline pipeline,
    WGPUTextureView src,
    WGPUTextureView dst)
{
    WGPUBindGroup group = box_gpu_texture_blit_group(gpu, src);
    box_gpu_texture_blit_with(gpu, encoder, pipeline, group, dst);
    wgpuBindGroupRelease(group);
}

bool box_gpu_texture_output_blit(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    uint32_t handle,
    WGPUBindGroup group)
{
    box_gpu_texture_t *tex = ecs_map_get_deref(&gpu->textures, box_gpu_texture_t, handle);
    WGPURenderPipeline pipeline = tex && tex->output
        ? box_gpu_blit_pipeline(gpu, tex->format) : NULL;
    if (pipeline) {
        box_gpu_texture_blit_with(gpu, encoder, pipeline, group,
            box_gpu_texture_chain(gpu, tex, tex->format)->views[0]);
    }

    return pipeline != NULL;
}

/** Render the mip levels of a texture, each from the level above it, through its mip chain,
 * which only an output keeps.
 *
 * The sRGB space samples and writes the levels through the sRGB view, so the filter averages
 * linear light and the result is encoded again; the linear space averages the stored values.
 * A single channel texture always averages its stored values, in its R8 format.
 *
 * @param gpu The backend
 * @param tex The texture
 * @param space BOX_GPU_MIP_SRGB or BOX_GPU_MIP_LINEAR
 * @param encoder The encoder the passes are recorded in
 * @param pass The compute pass of the stored levels, begun on use and ended before a render pass
 */
static void box_gpu_texture_mip_chain(
    box_gpu_t *gpu,
    box_gpu_texture_t *tex,
    box_gpu_mip_space_t space,
    WGPUCommandEncoder encoder,
    WGPUComputePassEncoder *pass)
{
    if (tex->single) {
        space = BOX_GPU_MIP_LINEAR;
    }

    WGPUTextureFormat format = tex->single
        ? BOX_GPU_TEXTURE_SINGLE
        : tex->format != BOX_GPU_TEXTURE_FORMAT ? tex->format
        : space == BOX_GPU_MIP_SRGB ? BOX_GPU_TEXTURE_SRGB : BOX_GPU_TEXTURE_FORMAT;
    bool stored = box_gpu_texture_stored(tex, format);
    WGPUComputePipeline compute = stored
        ? box_gpu_compute_set_pipeline(&gpu->mips_stored, 0) : NULL;
    WGPURenderPipeline pipeline = stored ? NULL : box_gpu_blit_pipeline(gpu, format);
    uint32_t level;
    if (!pipeline && !compute) {
        goto done;
    }

    if (!stored && *pass) {
        box_gpu_compute_pass_end(*pass);
        *pass = NULL;
    }

    if (stored && !*pass) {
        *pass = box_gpu_compute_pass(gpu, encoder, NULL, "texture mips");
        box_gpu_compute_bind_pipeline(*pass, compute);
    }

    box_gpu_mip_chain_t *c = box_gpu_texture_chain(gpu, tex, format);
    for (level = 1; level < tex->mips; level ++) {
        uint32_t width = tex->width >> level, height = tex->height >> level;
        if (stored) {
            box_gpu_compute_bind_group(*pass, 0, c->groups[level - 1], 0, NULL);
            box_gpu_compute_dispatch(*pass, ((width ? width : 1) + 7) / 8,
                ((height ? height : 1) + 7) / 8, 1);
        } else {
            box_gpu_texture_blit_with(gpu, encoder, pipeline, c->groups[level - 1],
                c->views[level]);
        }
    }

    if (!tex->output) {
        box_gpu_texture_chain_free(tex);
    }

    tex->mipped = true;
    tex->space = space;
done:
    return;
}

/** Mark the queued textures that a batch of the packet binds in a color layer.
 *
 * @param gpu The backend
 * @param packet The packet whose batches the frame draws
 */
static void box_gpu_texture_mips_usage(
    box_gpu_t *gpu,
    const box_render_packet_t *packet)
{
    int32_t i, slot, count = ecs_vec_count(&packet->batches);
    for (i = 0; i < count; i ++) {
        const box_render_batch_t *b = ecs_vec_get_t(&packet->batches, box_render_batch_t, i);
        for (slot = 0; slot < BOX_GPU_COLOR_LAYERS; slot ++) {
            uint32_t handle = b->textures[slot];
            box_gpu_texture_t *tex = box_gpu_texture_get(gpu, handle);
            if (tex && !tex->mipped && !tex->single) {
                tex->space = BOX_GPU_MIP_SRGB;
            }
        }

        const box_render_texture_blend_t *r = box_gpu_texture_blends(b)
            ? &box_gpu_batch_binding(gpu, b)->desc.blend : NULL;
        for (slot = 0; r && slot < (int32_t)r->count && slot < BOX_RENDER_BLEND_SLICES; slot ++) {
            uint32_t handle = r->layers[slot][BOX_RENDER_BLEND_ALBEDO];
            box_gpu_texture_t *tex = box_gpu_texture_get(gpu, handle);
            if (tex && !tex->mipped && !tex->single) {
                tex->space = BOX_GPU_MIP_SRGB;
            }
        }
    }
}

void box_gpu_texture_mips(
    box_gpu_t *gpu,
    const box_render_packet_t *packet)
{
    int32_t i, kept = 0, count = ecs_vec_count(&gpu->mips);
    if (!count) {
        goto blends;
    }

    box_gpu_texture_mips_usage(gpu, packet);
    box_gpu_compute_set_update(gpu, &gpu->mips_stored, BOX_RENDER_SHADER_BLIT,
        &(box_gpu_compute_entry_t){ gpu->mip_pipeline_layout, "mip", NULL }, 1);
    WGPUCommandEncoder encoder = wgpuDeviceCreateCommandEncoder(gpu->device, NULL);
    WGPUComputePassEncoder pass = NULL;
    uint32_t passes = 0;
    for (i = 0; i < count; i ++) {
        uint32_t handle = *ecs_vec_get_t(&gpu->mips, uint32_t, i);
        box_gpu_texture_t *tex = ecs_map_get_deref(&gpu->textures, box_gpu_texture_t, handle);
        if (!tex || tex->mipped) {
            continue;
        }

        if (tex->space == BOX_GPU_MIP_UNKNOWN) {
            tex->space = BOX_GPU_MIP_LINEAR;
        }

        if (passes && passes + tex->mips > BOX_GPU_MIP_PASSES) {
            if (pass) {
                box_gpu_compute_pass_end(pass);
                pass = NULL;
            }

            box_gpu_submit(gpu, encoder);
            encoder = wgpuDeviceCreateCommandEncoder(gpu->device, NULL);
            passes = 0;
        }

        passes += tex->space != BOX_GPU_MIP_SRGB && box_gpu_texture_stored(tex, tex->format)
            ? 0 : tex->mips;
        box_gpu_texture_mip_chain(gpu, tex, tex->space, encoder, &pass);
        if (!tex->mipped) {
            *ecs_vec_get_t(&gpu->mips, uint32_t, kept ++) = handle;
        }
    }

    if (pass) {
        box_gpu_compute_pass_end(pass);
    }

    box_gpu_submit(gpu, encoder);
    ecs_vec_set_count_t(NULL, &gpu->mips, uint32_t, kept);
blends:
    box_gpu_blends_prepare(gpu, packet);
}

WGPUSampler box_gpu_sampler(
    box_gpu_t *gpu,
    const WGPUSamplerDescriptor *desc)
{
    box_gpu_sampler_t key = {
        .address = { desc->addressModeU, desc->addressModeV, desc->addressModeW },
        .mag = desc->magFilter,
        .min = desc->minFilter,
        .mip = desc->mipmapFilter,
        .lod_min = desc->lodMinClamp,
        .lod_max = desc->lodMaxClamp,
        .compare = desc->compare,
        .anisotropy = desc->maxAnisotropy
    };
    int32_t i, count = ecs_vec_count(&gpu->samplers);
    box_gpu_sampler_t *cached = ecs_vec_first_t(&gpu->samplers, box_gpu_sampler_t);
    for (i = 0; i < count; i ++) {
        key.sampler = cached[i].sampler;
        if (!ecs_os_memcmp_t(&key, &cached[i], box_gpu_sampler_t)) {
            goto done;
        }
    }

    key.sampler = wgpuDeviceCreateSampler(gpu->device, &(WGPUSamplerDescriptor){
        .addressModeU = desc->addressModeU,
        .addressModeV = desc->addressModeV,
        .addressModeW = desc->addressModeW,
        .magFilter = desc->magFilter,
        .minFilter = desc->minFilter,
        .mipmapFilter = desc->mipmapFilter,
        .lodMinClamp = desc->lodMinClamp,
        .lodMaxClamp = desc->lodMaxClamp,
        .compare = desc->compare,
        .maxAnisotropy = desc->maxAnisotropy
    });
    ecs_vec_append_t(NULL, &gpu->samplers, box_gpu_sampler_t)[0] = key;
done:
    return key.sampler;
}

/** Get whether a format has a depth aspect.
 *
 * @param format The format
 * @return true for a depth or depth stencil format, whose views take the depth aspect (format
 *     Undefined, as BOX_GPU_DEPTH_FORMAT has stencil)
 */
static bool box_gpu_format_depth(
    WGPUTextureFormat format)
{
    return format == WGPUTextureFormat_Depth16Unorm ||
        format == WGPUTextureFormat_Depth24Plus ||
        format == WGPUTextureFormat_Depth24PlusStencil8 ||
        format == WGPUTextureFormat_Depth32Float ||
        format == WGPUTextureFormat_Depth32FloatStencil8;
}

WGPUTextureView box_gpu_placeholder_view(
    box_gpu_t *gpu,
    const box_gpu_placeholder_t *desc)
{
    box_gpu_placeholder_entry_t key;
    ecs_os_memset_t(&key, 0, box_gpu_placeholder_entry_t);
    key.desc.format = desc->format;
    key.desc.dimension = desc->dimension ? desc->dimension : WGPUTextureViewDimension_2D;
    key.desc.usage = desc->usage;
    key.desc.layers = desc->layers ? desc->layers : 1;
    key.desc.size = desc->size;
    ecs_os_memcpy(key.desc.texel.u8, desc->texel.u8, desc->size);
    int32_t i, count = ecs_vec_count(&gpu->placeholders);
    box_gpu_placeholder_entry_t *cached = ecs_vec_first_t(&gpu->placeholders,
        box_gpu_placeholder_entry_t);
    for (i = 0; i < count; i ++) {
        if (!ecs_os_memcmp_t(&key.desc, &cached[i].desc, box_gpu_placeholder_t)) {
            key = cached[i];
            goto done;
        }
    }

    bool volume = key.desc.dimension == WGPUTextureViewDimension_3D;
    uint32_t layers = key.desc.layers;
    key.texture = wgpuDeviceCreateTexture(gpu->device, &(WGPUTextureDescriptor){
        .usage = WGPUTextureUsage_TextureBinding | key.desc.usage |
            (key.desc.size ? WGPUTextureUsage_CopyDst : WGPUTextureUsage_None),
        .dimension = volume ? WGPUTextureDimension_3D : WGPUTextureDimension_2D,
        .size = { 1, 1, volume ? 1 : layers },
        .format = key.desc.format,
        .mipLevelCount = 1,
        .sampleCount = 1
    });
    for (i = 0; key.desc.size && i < (int32_t)layers; i ++) {
        WGPUTexelCopyTextureInfo dst = {
            .texture = key.texture,
            .origin = { 0, 0, (uint32_t)i },
            .aspect = WGPUTextureAspect_All
        };
        WGPUTexelCopyBufferLayout layout = { .bytesPerRow = key.desc.size, .rowsPerImage = 1 };
        WGPUExtent3D extent = { 1, 1, 1 };
        box_gpu_queue_write_texture(gpu->queue, &dst, key.desc.texel.u8, key.desc.size, &layout,
            &extent);
    }

    bool depth = box_gpu_format_depth(key.desc.format);
    key.view = wgpuTextureCreateView(key.texture, &(WGPUTextureViewDescriptor){
        .format = depth ? WGPUTextureFormat_Undefined : key.desc.format,
        .dimension = key.desc.dimension,
        .mipLevelCount = 1,
        .arrayLayerCount = volume ? 1 : layers,
        .aspect = depth
            ? WGPUTextureAspect_DepthOnly : WGPUTextureAspect_All
    });
    ecs_vec_append_t(NULL, &gpu->placeholders, box_gpu_placeholder_entry_t)[0] = key;
done:
    return key.view;
}

WGPUSampler box_gpu_texture_sampler(
    box_gpu_t *gpu,
    uint32_t wrap,
    uint32_t anisotropy)
{
    static const WGPUAddressMode modes[BOX_GPU_WRAPS] = {
        WGPUAddressMode_Repeat, WGPUAddressMode_ClampToEdge, WGPUAddressMode_MirrorRepeat
    };
    uint32_t level = 0;
    if (wrap >= BOX_GPU_WRAPS) {
        wrap = WrapRepeat;
    }

    while (level + 1 < BOX_GPU_ANISOTROPY_LEVELS && (2u << level) <= anisotropy) {
        level ++;
    }

    return box_gpu_sampler(gpu, &(WGPUSamplerDescriptor){
        .addressModeU = modes[wrap],
        .addressModeV = modes[wrap],
        .addressModeW = modes[wrap],
        .magFilter = WGPUFilterMode_Linear,
        .minFilter = WGPUFilterMode_Linear,
        .mipmapFilter = WGPUMipmapFilterMode_Linear,
        .lodMinClamp = 0,
        .lodMaxClamp = 32,
        .maxAnisotropy = (uint16_t)(1u << level)
    });
}

WGPUTextureView box_gpu_texture_color(
    box_gpu_t *gpu,
    uint32_t handle)
{
    uint32_t textures[BOX_RENDER_TEXTURE_SLOTS] = {0};
    textures[0] = handle & BOX_RENDER_TEXTURE_TARGET ? 0 : handle;
    box_gpu_texture_graph_sampled(gpu, textures[0]);
    box_gpu_material_mips(gpu, textures);

    return box_gpu_material_view(gpu, textures[0], 0);
}

WGPUTextureView box_gpu_texture_cookie(
    box_gpu_t *gpu,
    uint32_t handle)
{
    box_gpu_texture_t *tex = box_gpu_texture_get(gpu, handle);
    box_gpu_texture_graph_sampled(gpu, handle);

    return tex && box_gpu_texture_filterable(tex) ? tex->linear : NULL;
}

WGPUTextureView box_gpu_texture_layered(
    box_gpu_texture_t *tex)
{
    if (!tex->layered) {
        WGPUTextureViewDescriptor desc = WGPU_TEXTURE_VIEW_DESCRIPTOR_INIT;
        desc.format = tex->format;
        desc.dimension = WGPUTextureViewDimension_2DArray;
        desc.baseMipLevel = 0;
        desc.mipLevelCount = tex->mips;
        desc.baseArrayLayer = tex->layer;
        desc.arrayLayerCount = 1;
        desc.aspect = WGPUTextureAspect_All;
        tex->layered = wgpuTextureCreateView(tex->texture, &desc);
    }

    return tex->layered;
}

#endif
