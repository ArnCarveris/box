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

/** Get the format a blend array stores its slices in.
 *
 * @param map The map of the array
 * @return The format
 */
static WGPUTextureFormat box_gpu_blend_array_format(
    uint32_t map)
{
    return map == BOX_GPU_PALETTE_NORMAL ? WGPUTextureFormat_RG8Unorm : BOX_GPU_TEXTURE_FORMAT;
}

/** Record the passes that write a height into the alpha of a slice of a palette ORMH array.
 *
 * @param gpu The backend
 * @param encoder The encoder
 * @param a The array
 * @param slice The slice
 * @param tex The height image
 * @return Whether the alpha pipeline exists
 */
static bool box_gpu_blend_array_height(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    box_gpu_blend_array_t *a,
    uint32_t slice,
    box_gpu_texture_t *tex)
{
    WGPURenderPipeline pipeline = box_gpu_blit_alpha_pipeline(gpu, BOX_GPU_TEXTURE_FORMAT);
    if (pipeline) {
        WGPUTextureFormat from = tex->single ? BOX_GPU_TEXTURE_SINGLE : tex->format;
        WGPUTextureView sv = box_gpu_texture_level_view(tex->texture, from, 0,
            tex->mipped ? tex->mips : 1, tex->layer);
        WGPUTextureView dv = box_gpu_texture_level_view(a->texture, BOX_GPU_TEXTURE_FORMAT, 0,
            1, slice);
        WGPUBindGroup group = box_gpu_texture_blit_group(gpu, sv);
        box_gpu_fullscreen_pass(gpu, encoder, &(box_gpu_fullscreen_t){
            .view = dv,
            .load = WGPULoadOp_Load,
            .pipeline = pipeline,
            .group = group,
            .label = "palette heights"
        });
        wgpuBindGroupRelease(group);
        wgpuTextureViewRelease(sv);
        wgpuTextureViewRelease(dv);
    }

    return pipeline != NULL;
}

/** Build a blend array from its sources: every slice of the size of the largest source of the
 * map, capped by the texture quality, each source scaled into its slice by the blit pipeline
 * with filtering (through its mip chain when it has one), then the mip chain of every slice.
 *
 * The albedo renders and averages in linear light through the sRGB views, the rest as stored;
 * a missing source fills its slice with white or a flat normal, a single channel one reads as
 * (r, 0, 0, 1). Without a blit pipeline the next check builds it again.
 *
 * The ORMH of a palette takes the red of its height in alpha.
 *
 * @param gpu The backend
 * @param a The array, with its map, count, quality and sources
 * @param dirty Slices whose source changed, bit per slice
 */
static void box_gpu_blend_array_build(
    box_gpu_t *gpu,
    box_gpu_blend_array_t *a,
    uint64_t dirty)
{
    box_gpu_texture_t *src[BOX_GPU_ARRAY_SLICES] = {0};
    box_gpu_texture_t *heights[BOX_GPU_ARRAY_SLICES] = {0};
    bool albedo = a->key.map == BOX_RENDER_BLEND_ALBEDO;
    WGPUTextureFormat srgb = BOX_GPU_TEXTURE_SRGB;
    WGPUTextureFormat storage = box_gpu_blend_array_format(a->key.map);
    WGPUTextureFormat format = albedo ? BOX_GPU_TEXTURE_SRGB : storage;
    uint32_t width = 1, height = 1, largest, mips, s, level;
    uint64_t texel = storage == WGPUTextureFormat_RG8Unorm ? 2u : 4u;
    for (s = 0; s < a->key.count; s ++) {
        src[s] = box_gpu_blend_source(gpu, a->key.sources[s]);
        heights[s] = box_gpu_blend_source(gpu, a->key.heights[s]);
        a->serials[s] = src[s] ? src[s]->serial : 0;
        a->height_serials[s] = heights[s] ? heights[s]->serial : 0;
        if (src[s]) {
            uint32_t w = src[s]->width;
            uint32_t h = src[s]->height;
            width = w > width ? w : width;
            height = h > height ? h : height;
        }
    }

    largest = width > height ? width : height;
    if (a->key.quality && largest > a->key.quality) {
        width = (uint32_t)(((uint64_t)width * a->key.quality + largest - 1) / largest);
        height = (uint32_t)(((uint64_t)height * a->key.quality + largest - 1) / largest);
        width = width ? width : 1;
        height = height ? height : 1;
    }

    mips = box_gpu_mip_count(width, height);
    if (!a->texture || wgpuTextureGetWidth(a->texture) != width ||
        wgpuTextureGetHeight(a->texture) != height)
    {
        dirty = UINT64_MAX;
        box_gpu_blend_array_release(gpu, a);
        WGPUTextureDescriptor desc = {
            .usage = WGPUTextureUsage_TextureBinding | WGPUTextureUsage_RenderAttachment,
            .dimension = WGPUTextureDimension_2D,
            .size = { width, height, a->key.count },
            .format = storage,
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
        view.arrayLayerCount = a->key.count;
        view.aspect = WGPUTextureAspect_All;
        a->view = wgpuTextureCreateView(a->texture, &view);
        for (level = 0; level < mips; level ++) {
            uint64_t w = width >> level, h = height >> level;
            a->bytes += (w ? w : 1) * (h ? h : 1) * texel * a->key.count;
        }

        gpu->gauge.blend_bytes += (int64_t)a->bytes;
        a->version ++;
    }

    gpu->pending.blend_builds ++;
    WGPURenderPipeline pipeline = box_gpu_blit_pipeline(gpu, format);
    if (!pipeline) {
        for (s = 0; s < a->key.count; s ++) {
            a->serials[s] = UINT32_MAX;
        }

        gpu->blends->retry = true;
        goto done;
    }

    WGPUCommandEncoder encoder = wgpuDeviceCreateCommandEncoder(gpu->device, NULL);
    for (s = 0; s < a->key.count; s ++) {
        box_gpu_texture_t *tex = src[s];
        if (!((dirty >> s) & 1u)) {
            continue;
        }

        if (!tex) {
            tex = (a->key.flat >> s) & 1u ? gpu->flat : gpu->white;
        }

        WGPUTextureFormat from = tex->single ? BOX_GPU_TEXTURE_SINGLE
            : albedo ? format : BOX_GPU_TEXTURE_FORMAT;
        if (!tex->single && tex->format != BOX_GPU_TEXTURE_FORMAT) {
            from = tex->format;
        }

        WGPUTextureView sv = box_gpu_texture_level_view(tex->texture, from, 0,
            tex->mipped ? tex->mips : 1, tex->layer);
        WGPUTextureView dv = box_gpu_texture_level_view(a->texture, format, 0, 1, s);
        box_gpu_texture_blit(gpu, encoder, pipeline, sv, dv);
        wgpuTextureViewRelease(sv);
        wgpuTextureViewRelease(dv);
        if (heights[s] && !box_gpu_blend_array_height(gpu, encoder, a, s, heights[s])) {
            a->serials[s] = UINT32_MAX;
            gpu->blends->retry = true;
        }
    }

    for (level = 1; level < mips; level ++) {
        for (s = 0; s < a->key.count; s ++) {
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

/** Find the slices of a blend array whose source or height image changed since it was built.
 *
 * @param gpu The backend
 * @param a The array
 * @return Bit per slice
 */
static uint64_t box_gpu_blend_array_dirty(
    box_gpu_t *gpu,
    const box_gpu_blend_array_t *a)
{
    uint64_t result = 0;
    uint32_t s;
    for (s = 0; s < a->key.count; s ++) {
        if (box_gpu_blend_serial(gpu, a->key.sources[s]) != a->serials[s] ||
            box_gpu_blend_serial(gpu, a->key.heights[s]) != a->height_serials[s])
        {
            result |= (uint64_t)1 << s;
        }
    }

    return result;
}

/** Get the texture array of a key, created on first use and built again when an image of one
 * of its sources changed.
 *
 * @param gpu The backend
 * @param key The key, zeroed before it was filled
 * @return The array
 */
static box_gpu_blend_array_t* box_gpu_array_of(
    box_gpu_t *gpu,
    const box_gpu_blend_array_key_t *key)
{
    box_gpu_blend_array_t *a;
    uint64_t dirty = UINT64_MAX;
    uint64_t hash = box_hash_bytes(BOX_HASH_SEED, key, ECS_SIZEOF(box_gpu_blend_array_key_t));
    uint64_t *head = ecs_map_get(&gpu->blends->array_lookup, hash);
    for (a = head ? (box_gpu_blend_array_t*)(uintptr_t)*head : NULL; a; a = a->next) {
        if (!ecs_os_memcmp_t(&a->key, key, box_gpu_blend_array_key_t)) {
            break;
        }
    }

    if (!a) {
        a = ecs_os_calloc_t(box_gpu_blend_array_t);
        a->key = *key;
        a->hash = hash;
        head = ecs_map_ensure(&gpu->blends->array_lookup, hash);
        a->next = (box_gpu_blend_array_t*)(uintptr_t)*head;
        *head = (uint64_t)(uintptr_t)a;
        *ecs_vec_append_t(NULL, &gpu->blends->arrays, box_gpu_blend_array_t*) = a;
        gpu->pending.blend_arrays ++;
    } else {
        dirty = box_gpu_blend_array_dirty(gpu, a);
    }

    if (dirty) {
        box_gpu_blend_array_build(gpu, a, dirty);
    }

    a->used = gpu->blends->frame;

    return a;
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
    uint64_t flat)
{
    box_gpu_blend_array_key_t key;
    uint32_t s;
    ecs_os_memset_t(&key, 0, box_gpu_blend_array_key_t);
    key.map = map;
    key.count = count;
    key.quality = quality;
    key.flat = flat;
    for (s = 0; s < count; s ++) {
        key.sources[s] = in[s] & BOX_RENDER_TEXTURE_TARGET ? 0 : in[s];
    }

    return box_gpu_array_of(gpu, &key);
}

void box_gpu_blend_arrays_refresh(
    box_gpu_t *gpu)
{
    box_gpu_blend_array_t **arrays = ecs_vec_first(&gpu->blends->arrays);
    int32_t i, count = ecs_vec_count(&gpu->blends->arrays);
    for (i = 0; i < count; i ++) {
        box_gpu_blend_array_t *a = arrays[i];
        uint32_t version = a->version;
        uint64_t dirty = a->refs > 0 ? box_gpu_blend_array_dirty(gpu, a) : 0;
        if (dirty) {
            box_gpu_blend_array_build(gpu, a, dirty);
        }

        if (a->version != version) {
            gpu->texture_generation ++;
        }
    }
}

void box_gpu_blend_arrays_sweep(
    box_gpu_t *gpu)
{
    box_gpu_blend_array_t **arrays = ecs_vec_first(&gpu->blends->arrays);
    int32_t i = ecs_vec_count(&gpu->blends->arrays);
    while (i --) {
        box_gpu_blend_array_t *a = arrays[i], *prev = NULL;
        if (a->refs > 0 || a->used == gpu->blends->frame) {
            continue;
        }

        uint64_t *head = ecs_map_get(&gpu->blends->array_lookup, a->hash);
        box_gpu_blend_array_t *cur = (box_gpu_blend_array_t*)(uintptr_t)*head;
        while (cur != a) {
            prev = cur;
            cur = cur->next;
        }

        if (prev) {
            prev->next = a->next;
        } else if (a->next) {
            *head = (uint64_t)(uintptr_t)a->next;
        } else {
            ecs_map_remove(&gpu->blends->array_lookup, a->hash);
        }

        ecs_vec_remove_t(&gpu->blends->arrays, box_gpu_blend_array_t*, i);
        box_gpu_blend_array_release(gpu, a);
        gpu->pending.blend_arrays --;
        ecs_os_free(a);
    }
}

void box_gpu_blend_arrays_fini(
    box_gpu_t *gpu)
{
    box_gpu_blend_array_t **arrays = ecs_vec_first(&gpu->blends->arrays);
    int32_t i, count = ecs_vec_count(&gpu->blends->arrays);
    for (i = 0; i < count; i ++) {
        box_gpu_blend_array_release(gpu, arrays[i]);
        gpu->pending.blend_arrays --;
        ecs_os_free(arrays[i]);
    }

    ecs_vec_fini_t(NULL, &gpu->blends->arrays, box_gpu_blend_array_t*);
    ecs_map_fini(&gpu->blends->array_lookup);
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
        map == BOX_RENDER_BLEND_NORMAL ? UINT64_MAX : 0u);
}

box_gpu_blend_array_t* box_gpu_palette_array(
    box_gpu_t *gpu,
    const box_render_texture_blend_t *r,
    uint32_t map)
{
    box_gpu_blend_array_key_t key;
    uint32_t count = r->count < 1 ? 1 : r->count > BOX_RENDER_BLEND_SLICES
        ? BOX_RENDER_BLEND_SLICES : r->count;
    uint32_t source = map == BOX_GPU_PALETTE_ORMH ? BOX_RENDER_BLEND_ORM
        : map == BOX_GPU_PALETTE_NORMAL ? BOX_RENDER_BLEND_NORMAL : BOX_RENDER_BLEND_ALBEDO;
    uint32_t s;
    ecs_os_memset_t(&key, 0, box_gpu_blend_array_key_t);
    key.map = map;
    key.count = count;
    key.quality = r->quality;
    key.flat = map == BOX_GPU_PALETTE_NORMAL ? UINT64_MAX : 0u;
    for (s = 0; s < count; s ++) {
        uint32_t h = r->layers[s][BOX_RENDER_BLEND_HEIGHT];
        key.sources[s] = r->layers[s][source] & BOX_RENDER_TEXTURE_TARGET
            ? 0 : r->layers[s][source];
        key.heights[s] = map != BOX_GPU_PALETTE_ORMH || (h & BOX_RENDER_TEXTURE_TARGET) ? 0 : h;
    }

    return box_gpu_array_of(gpu, &key);
}

#endif
