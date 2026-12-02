/**
 * @file render/gpu_blend_array.c
 * @brief Texture arrays of the TextureBlend and TextureLayers batches of the webgpu backend.
 *
 * A blend array holds one slice per source image at a shared size, with a full mip chain, and
 * is shared by every blend and layers group with the same sources. It is built again only when
 * an image of a source changes.
 */

#include "gpu.h"
#include "packet_texture_graph.h"
#include "gpu_texture_blend.h"
#include "gpu_texture.h"

#ifdef BOX_RENDER_WGPU

void box_gpu_blend_array_release(
    box_gpu_t *gpu,
    box_gpu_blend_array_t *a)
{
    BOX_GPU_RELEASE(a->view, wgpuTextureViewRelease);
    BOX_GPU_RELEASE(a->texture, wgpuTextureRelease);

    gpu->gauge.blend_bytes -= (int64_t)a->bytes;
    a->bytes = 0;
}

/** Build a blend array from its sources: every slice of the size of the largest source of the
 * map, capped by the texture quality, each source scaled into its slice by the blit pipeline
 * with filtering (through its mip chain when it has one), then the mip chain of every slice.
 *
 * The albedo renders and averages in linear light through the sRGB views, the rest as stored;
 * a missing source fills its slice with white or a flat normal, a single channel one reads as
 * (r, 0, 0, 1). Without a blit pipeline the next check builds it again.
 *
 * @param gpu The backend
 * @param a The array, with its map, count, quality and sources
 * @param dirty Slices whose source changed, bit per slice
 */
static void box_gpu_blend_array_build(
    box_gpu_t *gpu,
    box_gpu_blend_array_t *a,
    uint32_t dirty)
{
    box_gpu_texture_t *src[BOX_GPU_ARRAY_SLICES] = {0};
    bool albedo = a->map == BOX_RENDER_BLEND_ALBEDO;
    WGPUTextureFormat srgb = BOX_GPU_TEXTURE_SRGB;
    WGPUTextureFormat format = albedo ? BOX_GPU_TEXTURE_SRGB : BOX_GPU_TEXTURE_FORMAT;
    uint32_t width = 1, height = 1, largest, mips, s, level;
    for (s = 0; s < a->count; s ++) {
        src[s] = box_gpu_blend_source(gpu, a->sources[s]);
        a->serials[s] = src[s] ? src[s]->serial : 0;
        if (src[s]) {
            uint32_t w = src[s]->width;
            uint32_t h = src[s]->height;
            width = w > width ? w : width;
            height = h > height ? h : height;
        }
    }

    largest = width > height ? width : height;
    if (a->quality && largest > a->quality) {
        width = (uint32_t)(((uint64_t)width * a->quality + largest - 1) / largest);
        height = (uint32_t)(((uint64_t)height * a->quality + largest - 1) / largest);
        width = width ? width : 1;
        height = height ? height : 1;
    }

    mips = box_gpu_mip_count(width, height);
    if (!a->texture || wgpuTextureGetWidth(a->texture) != width ||
        wgpuTextureGetHeight(a->texture) != height)
    {
        dirty = UINT32_MAX;
        box_gpu_blend_array_release(gpu, a);
        WGPUTextureDescriptor desc = {
            .usage = WGPUTextureUsage_TextureBinding | WGPUTextureUsage_RenderAttachment,
            .dimension = WGPUTextureDimension_2D,
            .size = { width, height, a->count },
            .format = BOX_GPU_TEXTURE_FORMAT,
            .mipLevelCount = mips,
            .sampleCount = 1,
            .viewFormatCount = albedo ? 1 : 0,
            .viewFormats = albedo ? &srgb : NULL
        };
        a->texture = wgpuDeviceCreateTexture(gpu->device, &desc);
        WGPUTextureViewDescriptor view = WGPU_TEXTURE_VIEW_DESCRIPTOR_INIT;
        view.format = format;
        view.dimension = WGPUTextureViewDimension_2DArray;
        view.baseMipLevel = 0;
        view.mipLevelCount = mips;
        view.baseArrayLayer = 0;
        view.arrayLayerCount = a->count;
        view.aspect = WGPUTextureAspect_All;
        a->view = wgpuTextureCreateView(a->texture, &view);
        for (level = 0; level < mips; level ++) {
            uint64_t w = width >> level, h = height >> level;
            a->bytes += (w ? w : 1) * (h ? h : 1) * 4 * a->count;
        }

        gpu->gauge.blend_bytes += (int64_t)a->bytes;
        a->version ++;
    }

    gpu->pending.blend_builds ++;
    WGPURenderPipeline pipeline = box_gpu_blit_pipeline(gpu, format);
    if (!pipeline) {
        for (s = 0; s < a->count; s ++) {
            a->serials[s] = UINT32_MAX;
        }

        gpu->blends->retry = true;
        goto done;
    }

    WGPUCommandEncoder encoder = wgpuDeviceCreateCommandEncoder(gpu->device, NULL);
    for (s = 0; s < a->count; s ++) {
        box_gpu_texture_t *tex = src[s];
        if (!((dirty >> s) & 1u)) {
            continue;
        }

        if (!tex) {
            tex = (a->flat >> s) & 1u ? gpu->flat : gpu->white;
        }

        WGPUTextureFormat from = tex->single ? BOX_GPU_TEXTURE_SINGLE : format;
        if (!tex->single && tex->format != BOX_GPU_TEXTURE_FORMAT) {
            from = tex->format;
        }

        WGPUTextureView sv = box_gpu_texture_level_view(tex->texture, from, 0,
            tex->mipped ? tex->mips : 1, 0);
        WGPUTextureView dv = box_gpu_texture_level_view(a->texture, format, 0, 1, s);
        box_gpu_texture_blit(gpu, encoder, pipeline, sv, dv);
        wgpuTextureViewRelease(sv);
        wgpuTextureViewRelease(dv);
    }

    for (level = 1; level < mips; level ++) {
        for (s = 0; s < a->count; s ++) {
            if (!((dirty >> s) & 1u)) {
                continue;
            }

            WGPUTextureView sv = box_gpu_texture_level_view(a->texture, format, level - 1, 1, s);
            WGPUTextureView dv = box_gpu_texture_level_view(a->texture, format, level, 1, s);
            box_gpu_texture_blit(gpu, encoder, pipeline, sv, dv);
            wgpuTextureViewRelease(sv);
            wgpuTextureViewRelease(dv);
        }
    }

    box_gpu_submit(gpu, encoder);
done:
    return;
}

/** Get a texture array of the blends and layers, created on first use and built again when an
 * image of one of its sources changed.
 *
 * @param gpu The backend
 * @param map BOX_RENDER_BLEND_ALBEDO, _ORM, _NORMAL, _HEIGHT or BOX_GPU_LAYER_MAP
 * @param in Texture handle of each slice, 0 for the default; a target is the default
 * @param count Slices, 1 to BOX_GPU_ARRAY_SLICES
 * @param quality Largest dimension of a slice
 * @param flat Slices whose default is a flat normal, bit per slice
 * @return The array
 */
box_gpu_blend_array_t* box_gpu_array_get(
    box_gpu_t *gpu,
    uint32_t map,
    const uint32_t *in,
    uint32_t count,
    uint32_t quality,
    uint32_t flat)
{
    uint32_t sources[BOX_GPU_ARRAY_SLICES] = {0};
    box_gpu_blend_array_t *a;
    uint32_t s, dirty = 0;
    bool stale = false;
    for (s = 0; s < count; s ++) {
        sources[s] = in[s] & BOX_RENDER_TEXTURE_TARGET ? 0 : in[s];
    }

    for (a = gpu->blends->arrays; a; a = a->next) {
        if (a->map == map && a->count == count && a->quality == quality && a->flat == flat &&
            !ecs_os_memcmp(a->sources, sources, ECS_SIZEOF(sources)))
        {
            break;
        }
    }

    if (!a) {
        a = ecs_os_calloc_t(box_gpu_blend_array_t);
        a->map = map;
        a->count = count;
        a->quality = quality;
        a->flat = flat;
        ecs_os_memcpy(a->sources, sources, ECS_SIZEOF(sources));
        a->next = gpu->blends->arrays;
        gpu->blends->arrays = a;
        gpu->pending.blend_arrays ++;
        stale = true;
    }

    for (s = 0; s < count; s ++) {
        if (stale || box_gpu_blend_serial(gpu, sources[s]) != a->serials[s]) {
            dirty |= 1u << s;
        }
    }

    if (dirty) {
        box_gpu_blend_array_build(gpu, a, dirty);
    }

    a->used = gpu->blends->frame;

    return a;
}

void box_gpu_blend_arrays_refresh(
    box_gpu_t *gpu)
{
    box_gpu_blend_array_t *a;
    uint32_t s;
    for (a = gpu->blends->arrays; a; a = a->next) {
        uint32_t dirty = 0, version = a->version;
        for (s = 0; a->refs > 0 && s < a->count; s ++) {
            if (box_gpu_blend_serial(gpu, a->sources[s]) != a->serials[s]) {
                dirty |= 1u << s;
            }
        }

        if (dirty) {
            box_gpu_blend_array_build(gpu, a, dirty);
        }

        if (a->version != version) {
            gpu->texture_generation ++;
        }
    }
}

box_gpu_blend_array_t* box_gpu_blend_array(
    box_gpu_t *gpu,
    const box_render_texture_blend_t *r,
    uint32_t map)
{
    uint32_t sources[BOX_RENDER_BLEND_SLICES] = {0};
    uint32_t count = r->count < 1 ? 1 : r->count > BOX_RENDER_BLEND_SLICES
        ? BOX_RENDER_BLEND_SLICES : r->count;
    uint32_t s;
    for (s = 0; s < count; s ++) {
        sources[s] = r->layers[s][map];
    }

    return box_gpu_array_get(gpu, map, sources, count, r->quality,
        map == BOX_RENDER_BLEND_NORMAL ? UINT32_MAX : 0u);
}

#endif
