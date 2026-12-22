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

/** Bytes of a block of the palette codecs, 4 by 4 texels */
#define BOX_GPU_PALETTE_BLOCK (16u)

/** Most mip levels of a compressed palette array */
#define BOX_GPU_PALETTE_LEVELS (16u)

void box_gpu_blend_array_release(
    box_gpu_t *gpu,
    box_gpu_blend_array_t *a)
{
    BOX_GPU_RELEASE(a->view, wgpuTextureViewRelease);
    BOX_GPU_RELEASE(a->texture, wgpuTextureRelease);

    gpu->gauge.blend_bytes -= (int64_t)a->bytes;
    gpu->gauge.palette_bytes -= a->key.palette ? (int64_t)a->bytes : 0;
    a->bytes = 0;
}

WGPUTextureFormat box_gpu_palette_format(
    uint32_t codec,
    uint32_t map)
{
    WGPUTextureFormat result = WGPUTextureFormat_Undefined;
    if (codec == BOX_RENDER_CODEC_BC) {
        result = map == BOX_GPU_PALETTE_ORMH ? WGPUTextureFormat_BC3RGBAUnorm
            : map == BOX_GPU_PALETTE_NORMAL ? WGPUTextureFormat_BC5RGUnorm
            : WGPUTextureFormat_BC7RGBAUnormSrgb;
    } else if (codec == BOX_RENDER_CODEC_ASTC) {
        result = map == BOX_RENDER_BLEND_ALBEDO ? WGPUTextureFormat_ASTC4x4UnormSrgb
            : WGPUTextureFormat_ASTC4x4Unorm;
    }

    return result;
}

/** Get the layout of the encode and decode passes of the palette arrays, made on first use.
 *
 * @param gpu The backend
 * @return The pipeline layout
 */
static WGPUPipelineLayout box_gpu_palette_layout(
    box_gpu_t *gpu)
{
    box_gpu_blends_t *b = gpu->blends;
    if (!b->encode_layout) {
        WGPUBindGroupLayoutEntry entry = box_gpu_entry_texture(0, WGPUShaderStage_Fragment,
            WGPUTextureSampleType_UnfilterableFloat, WGPUTextureViewDimension_2D);
        b->encode_layout = box_gpu_bind_layout_create(gpu, &(WGPUBindGroupLayoutDescriptor){
            .entryCount = 1,
            .entries = &entry
        });
        b->encode_pipeline_layout = box_gpu_pipeline_layout1(gpu, b->encode_layout);
    }

    return b->encode_pipeline_layout;
}

WGPURenderPipeline box_gpu_palette_decoder(
    box_gpu_t *gpu)
{
    return box_gpu_pipeline_set_get(gpu, &gpu->blends->encoders, 6, &(box_gpu_pass_desc_t){
        .shader = BOX_RENDER_SHADER_PALETTE_ENCODE,
        .layout = box_gpu_palette_layout(gpu),
        .fragment = "fs_decode",
        .format = WGPUTextureFormat_RGBA32Float
    });
}

WGPURenderPipeline box_gpu_palette_encoder(
    box_gpu_t *gpu,
    uint32_t codec,
    uint32_t map)
{
    static const char *entries[2][3] = {
        { "fs_bc7", "fs_bc3", "fs_bc5" },
        { "fs_astc_rgb", "fs_astc_rgba", "fs_astc_la" }
    };
    uint32_t c = codec == BOX_RENDER_CODEC_ASTC ? 1u : 0u;
    uint32_t m = map == BOX_GPU_PALETTE_ORMH ? 1u : map == BOX_GPU_PALETTE_NORMAL ? 2u : 0u;
    box_gpu_pass_desc_t desc = {
        .shader = BOX_RENDER_SHADER_PALETTE_ENCODE,
        .layout = box_gpu_palette_layout(gpu),
        .fragment = entries[c][m],
        .format = WGPUTextureFormat_RGBA32Uint
    };

    return box_gpu_pipeline_set_get(gpu, &gpu->blends->encoders, c * 3u + m, &desc);
}

/** Get the codec a map of a palette is compressed with: the one the options request and the
 * device has, none while its encode pipeline does not exist yet, which the groups check
 * again.
 *
 * @param gpu The backend
 * @param map BOX_RENDER_BLEND_ALBEDO, BOX_GPU_PALETTE_ORMH or BOX_GPU_PALETTE_NORMAL
 * @return The codec
 */
static uint32_t box_gpu_palette_codec(
    box_gpu_t *gpu,
    uint32_t map)
{
    uint32_t result = box_render_texture_codec_select(gpu->options.palette_codec,
        gpu->texture_bc, gpu->texture_astc);
    if (result != BOX_RENDER_CODEC_NONE && !box_gpu_palette_encoder(gpu, result, map)) {
        result = BOX_RENDER_CODEC_NONE;
        gpu->blends->retry = true;
    }

    return result;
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
 * @param a The texture of the slice
 * @param slice The slice
 * @param tex The height image
 * @return Whether the alpha pipeline exists
 */
static bool box_gpu_blend_array_height(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    WGPUTexture a,
    uint32_t slice,
    box_gpu_texture_t *tex)
{
    WGPURenderPipeline pipeline = box_gpu_blit_alpha_pipeline(gpu, BOX_GPU_TEXTURE_FORMAT);
    if (pipeline) {
        WGPUTextureFormat from = tex->single ? BOX_GPU_TEXTURE_SINGLE : tex->format;
        WGPUTextureView sv = box_gpu_texture_level_view(tex->texture, from, 0,
            tex->mipped ? tex->mips : 1, tex->layer);
        WGPUTextureView dv = box_gpu_texture_level_view(a, BOX_GPU_TEXTURE_FORMAT, 0, 1, slice);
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

/** Get the default image of a slice whose source is missing: white or a flat normal.
 *
 * @param gpu The backend
 * @param a The array
 * @param slice The slice
 * @return The image
 */
static box_gpu_texture_t* box_gpu_blend_array_default(
    box_gpu_t *gpu,
    const box_gpu_blend_array_t *a,
    uint32_t slice)
{
    return (a->key.flat >> slice) & 1u ? gpu->flat : gpu->white;
}

/** Get the format a blit reads a source of a slice through.
 *
 * @param tex The source
 * @param albedo Whether the array is of an albedo, read through its sRGB view
 * @return The format
 */
static WGPUTextureFormat box_gpu_blend_array_from(
    const box_gpu_texture_t *tex,
    bool albedo)
{
    WGPUTextureFormat result = tex->single ? BOX_GPU_TEXTURE_SINGLE
        : albedo ? BOX_GPU_TEXTURE_SRGB : BOX_GPU_TEXTURE_FORMAT;
    if (!tex->single && tex->format != BOX_GPU_TEXTURE_FORMAT) {
        result = tex->format;
    }

    return result;
}

/** Compare palette layers for reuse.
 *
 * @param a First palette
 * @param i Layer index
 * @param b Second palette
 * @param j Layer index
 * @return True for identical layers
 */
static bool box_gpu_palette_same(
    const box_gpu_blend_array_t *a,
    uint32_t i,
    const box_gpu_blend_array_t *b,
    uint32_t j)
{
    return a->key.sources[i] == b->key.sources[j] &&
        a->key.heights[i] == b->key.heights[j] &&
        a->serials[i] == b->serials[j] &&
        a->height_serials[i] == b->height_serials[j] &&
        ((a->key.flat >> i) & 1u) == ((b->key.flat >> j) & 1u);
}

/** Copy unchanged palette layers from previous textures.
 *
 * @param gpu GPU backend
 * @param encoder Command encoder
 * @param a Destination palette
 * @param width Width
 * @param height Height
 * @param mips Number of mip levels
 * @param packed Whether the palette layers are packed
 * @param dirty Bit mask of layers to rebuild
 * @return Mask of layers still to build
 */
static uint64_t box_gpu_palette_reuse(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    const box_gpu_blend_array_t *a,
    uint32_t width,
    uint32_t height,
    uint32_t mips,
    bool packed,
    uint64_t dirty)
{
    box_gpu_blend_array_t *const *arrays = ecs_vec_first(&gpu->blends->arrays);
    if (a->key.count < 64) {
        dirty &= (1ull << a->key.count) - 1u;
    }

    for (int32_t k = ecs_vec_count(&gpu->blends->arrays) - 1; k >= 0 && dirty; k --) {
        const box_gpu_blend_array_t *b = arrays[k];
        if (a == b || !b->texture || !b->key.palette || b->key.map != a->key.map ||
            b->key.codec != a->key.codec || wgpuTextureGetWidth(b->texture) != width ||
            wgpuTextureGetHeight(b->texture) != height)
        {
            continue;
        }

        uint32_t end = a->key.count < b->key.count ? a->key.count : b->key.count;
        for (uint32_t s = 0; s < end;) {
            uint32_t begin = s;
            while (s < end && ((dirty >> s) & 1u) && box_gpu_palette_same(a, s, b, s)) {
                dirty &= ~(1ull << s);
                s ++;
            }

            if (begin == s) {
                s ++;
                continue;
            }

            for (uint32_t level = 0; level < mips; level ++) {
                uint32_t w = width >> level, h = height >> level;
                w = w ? w : 1u;
                h = h ? h : 1u;
                if (packed) {
                    w = (w + 3u) & ~3u;
                    h = (h + 3u) & ~3u;
                }

                WGPUTexelCopyTextureInfo from = { .texture = b->texture, .mipLevel = level,
                    .origin = {0, 0, begin}, .aspect = WGPUTextureAspect_All };
                WGPUTexelCopyTextureInfo to = from;
                to.texture = a->texture;
                box_gpu_encoder_copy_texture(encoder, &from, &to, &(WGPUExtent3D){w, h, s - begin});
            }
        }
    }

    return dirty;
}

/** The images of a build of a compressed palette array */
typedef struct box_gpu_palette_build_t {
    WGPUTexture staging;            /**< One slice as stored, with its mip levels */
    WGPUTexture blocks[BOX_GPU_PALETTE_LEVELS]; /**< The blocks of each level, rgba32uint */
    WGPUBuffer buffer;              /**< The blocks of a level on their way to the array */
    WGPURenderPipeline blit;        /**< Blit pipeline of the format of the slices */
    WGPURenderPipeline encode;      /**< Encode pipeline of the map */
    WGPUTextureFormat format;       /**< Format the blits write the slices in */
    WGPUTextureFormat storage;      /**< Format the slices are stored in before the encode */
    uint32_t width;                 /**< Width of the first level */
    uint32_t height;                /**< Height of the first level */
    uint32_t mips;                  /**< Levels */
} box_gpu_palette_build_t;

/** Record the passes that render a slice of a compressed palette array into the staging image,
 * encode every level into blocks and copy the blocks into the slice of the array.
 *
 * @param gpu The backend
 * @param encoder The encoder
 * @param a The array
 * @param p The images of the build
 * @param slice The slice
 * @param tex The source of the slice
 * @param height The height image of the slice, NULL for none
 * @return Whether the alpha pipeline of the height exists
 */
static bool box_gpu_palette_slice(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    const box_gpu_blend_array_t *a,
    const box_gpu_palette_build_t *p,
    uint64_t slice,
    box_gpu_texture_t *tex,
    box_gpu_texture_t *height)
{
    bool albedo = a->key.map == BOX_RENDER_BLEND_ALBEDO;
    bool result = true;
    uint32_t level;
    WGPUTextureView sv = box_gpu_texture_level_view(tex->texture,
        box_gpu_blend_array_from(tex, albedo), 0, tex->mipped ? tex->mips : 1, tex->layer);
    WGPUTextureView dv = box_gpu_texture_level_view(p->staging, p->format, 0, 1, 0);
    box_gpu_texture_blit(gpu, encoder, p->blit, sv, dv);
    wgpuTextureViewRelease(sv);
    wgpuTextureViewRelease(dv);
    if (height) {
        result = box_gpu_blend_array_height(gpu, encoder, p->staging, 0, height);
    }

    for (level = 1; level < p->mips; level ++) {
        sv = box_gpu_texture_level_view(p->staging, p->format, level - 1, 1, 0);
        dv = box_gpu_texture_level_view(p->staging, p->format, level, 1, 0);
        box_gpu_texture_blit(gpu, encoder, p->blit, sv, dv);
        wgpuTextureViewRelease(sv);
        wgpuTextureViewRelease(dv);
    }

    for (level = 0; level < p->mips; level ++) {
        uint32_t w = p->width >> level, h = p->height >> level;
        uint32_t bw = ((w ? w : 1u) + 3u) / 4u, bh = ((h ? h : 1u) + 3u) / 4u;
        uint32_t stride = (bw * BOX_GPU_PALETTE_BLOCK + BOX_GPU_ROW_ALIGN - 1u) &
            ~(BOX_GPU_ROW_ALIGN - 1u);
        sv = box_gpu_texture_level_view(p->staging, p->storage, level, 1, 0);
        dv = box_gpu_texture_level_view(p->blocks[level], WGPUTextureFormat_RGBA32Uint, 0, 1, 0);
        WGPUBindGroup group = wgpuDeviceCreateBindGroup(gpu->device,
            &(WGPUBindGroupDescriptor){
                .layout = gpu->blends->encode_layout,
                .entryCount = 1,
                .entries = &(WGPUBindGroupEntry){ .binding = 0, .textureView = sv }
            });
        box_gpu_fullscreen_pass(gpu, encoder, &(box_gpu_fullscreen_t){
            .view = dv,
            .load = WGPULoadOp_Clear,
            .pipeline = p->encode,
            .group = group,
            .label = "palette encode"
        });
        wgpuBindGroupRelease(group);
        wgpuTextureViewRelease(sv);
        wgpuTextureViewRelease(dv);
        WGPUTexelCopyBufferInfo buffer = {
            .layout = { .bytesPerRow = stride, .rowsPerImage = bh },
            .buffer = p->buffer
        };
        box_gpu_encoder_copy_texture_to_buffer(encoder,
            &(WGPUTexelCopyTextureInfo){
                .texture = p->blocks[level],
                .aspect = WGPUTextureAspect_All
            }, &buffer, &(WGPUExtent3D){ bw, bh, 1 });
        for (uint32_t i = 0; i < a->key.count; i ++) {
            if ((slice >> i) & 1u) {
                box_gpu_encoder_copy_buffer_to_texture(encoder, &buffer,
                    &(WGPUTexelCopyTextureInfo){
                        .texture = a->texture,
                        .mipLevel = level,
                        .origin = { 0, 0, i },
                        .aspect = WGPUTextureAspect_All
                    }, &(WGPUExtent3D){ bw * 4u, bh * 4u, 1 });
            }
        }
    }

    return result;
}

/** Record the build of the dirty slices of a compressed palette array: each slice renders
 * into a staging image as an uncompressed array renders its slice, then every level of it is
 * encoded into blocks on the GPU and copied into the array.
 *
 * @param gpu The backend
 * @param encoder The encoder
 * @param a The array
 * @param p The pipelines, formats and size of the build
 * @param src The source of each slice, NULL for the default
 * @param heights The height image of each slice, NULL for none
 * @param dirty Slices to build, bit per slice
 */
static void box_gpu_palette_build(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    box_gpu_blend_array_t *a,
    box_gpu_palette_build_t *p,
    box_gpu_texture_t **src,
    box_gpu_texture_t **heights,
    uint64_t dirty)
{
    WGPUTextureFormat srgb = BOX_GPU_TEXTURE_SRGB;
    bool albedo = a->key.map == BOX_RENDER_BLEND_ALBEDO;
    uint32_t s, level;
    p->staging = wgpuDeviceCreateTexture(gpu->device, &(WGPUTextureDescriptor){
        .usage = WGPUTextureUsage_TextureBinding | WGPUTextureUsage_RenderAttachment,
        .dimension = WGPUTextureDimension_2D,
        .size = { p->width, p->height, 1 },
        .format = p->storage,
        .mipLevelCount = p->mips,
        .sampleCount = 1,
        .viewFormatCount = albedo ? 1 : 0,
        .viewFormats = albedo ? &srgb : NULL
    });
    for (level = 0; level < p->mips; level ++) {
        uint32_t w = p->width >> level, h = p->height >> level;
        p->blocks[level] = wgpuDeviceCreateTexture(gpu->device, &(WGPUTextureDescriptor){
            .usage = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_CopySrc,
            .dimension = WGPUTextureDimension_2D,
            .size = { ((w ? w : 1u) + 3u) / 4u, ((h ? h : 1u) + 3u) / 4u, 1 },
            .format = WGPUTextureFormat_RGBA32Uint,
            .mipLevelCount = 1,
            .sampleCount = 1
        });
    }

    uint32_t stride = (p->width / 4u * BOX_GPU_PALETTE_BLOCK + BOX_GPU_ROW_ALIGN - 1u) &
        ~(BOX_GPU_ROW_ALIGN - 1u);
    p->buffer = wgpuDeviceCreateBuffer(gpu->device, &(WGPUBufferDescriptor){
        .usage = WGPUBufferUsage_CopySrc | WGPUBufferUsage_CopyDst,
        .size = (uint64_t)stride * (p->height / 4u)
    });
    for (s = 0; s < a->key.count; s ++) {
        box_gpu_texture_t *tex = src[s] ? src[s] : box_gpu_blend_array_default(gpu, a, s);
        if (!((dirty >> s) & 1u)) {
            continue;
        }

        uint64_t slices = 1ull << s;
        for (uint32_t i = s + 1; i < a->key.count; i ++) {
            if (((dirty >> i) & 1u) && box_gpu_palette_same(a, s, a, i)) {
                slices |= 1ull << i;
            }
        }

        dirty &= ~slices;
        if (!box_gpu_palette_slice(gpu, encoder, a, p, slices, tex, heights[s])) {
            for (uint32_t i = s; i < a->key.count; i ++) {
                if ((slices >> i) & 1u) {
                    a->serials[i] = UINT32_MAX;
                }
            }

            gpu->blends->retry = true;
        }
    }
}

/** Release the images of the build of a compressed palette array.
 *
 * @param p The images
 */
static void box_gpu_palette_build_fini(
    box_gpu_palette_build_t *p)
{
    uint32_t level;
    BOX_GPU_RELEASE(p->staging, wgpuTextureRelease);
    BOX_GPU_RELEASE(p->buffer, wgpuBufferRelease);
    for (level = 0; level < BOX_GPU_PALETTE_LEVELS; level ++) {
        BOX_GPU_RELEASE(p->blocks[level], wgpuTextureRelease);
    }
}

/** Build a blend array from its sources: every slice of the size of the largest source of the
 * map, capped by the texture quality, each source scaled into its slice by the blit pipeline
 * with filtering (through its mip chain when it has one), then the mip chain of every slice.
 *
 * The albedo renders and averages in linear light through the sRGB views, the rest as stored;
 * a missing source fills its slice with white or a flat normal, a single channel one reads as
 * (r, 0, 0, 1). Without a blit pipeline the next check builds it again.
 *
 * The ORMH of a palette takes the red of its height in alpha. A palette with a codec has slices
 * of a multiple of 4 texels, which its codec compresses on the GPU (box_gpu_palette_build).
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
    WGPUTextureFormat packing = box_gpu_palette_format(a->key.codec, a->key.map);
    bool packed = packing != WGPUTextureFormat_Undefined;
    WGPUTextureFormat srgb = BOX_GPU_TEXTURE_SRGB;
    WGPUTextureFormat storage = box_gpu_blend_array_format(a->key.map);
    WGPUTextureFormat format = albedo ? BOX_GPU_TEXTURE_SRGB : storage;
    WGPUTextureFormat stored = packed ? packing : storage;
    box_gpu_palette_build_t build = {0};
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

    if (packed) {
        width = (width + 3u) & ~3u;
        height = (height + 3u) & ~3u;
    }

    mips = box_gpu_mip_count(width, height);
    if (!a->texture || wgpuTextureGetWidth(a->texture) != width ||
        wgpuTextureGetHeight(a->texture) != height)
    {
        dirty = UINT64_MAX;
        box_gpu_blend_array_release(gpu, a);
        WGPUTextureDescriptor desc = {
            .usage = WGPUTextureUsage_TextureBinding | (packed
                ? WGPUTextureUsage_CopyDst : WGPUTextureUsage_RenderAttachment) |
                (a->key.palette ? WGPUTextureUsage_CopySrc | WGPUTextureUsage_CopyDst : 0),
            .dimension = WGPUTextureDimension_2D,
            .size = { width, height, a->key.count },
            .format = stored,
            .mipLevelCount = mips,
            .sampleCount = 1,
            .viewFormatCount = albedo && !packed ? 1 : 0,
            .viewFormats = albedo && !packed ? &srgb : NULL
        };
        a->texture = wgpuDeviceCreateTexture(gpu->device, &desc);
        WGPUTextureViewDescriptor view = WGPU_TEXTURE_VIEW_DESCRIPTOR_INIT;
        view.format = packed ? stored : format;
        view.dimension = WGPUTextureViewDimension_2DArray;
        view.baseMipLevel = 0;
        view.mipLevelCount = mips;
        view.baseArrayLayer = 0;
        view.arrayLayerCount = a->key.count;
        view.aspect = WGPUTextureAspect_All;
        a->view = wgpuTextureCreateView(a->texture, &view);
        for (level = 0; level < mips; level ++) {
            uint64_t w = width >> level, h = height >> level;
            w = w ? w : 1;
            h = h ? h : 1;
            a->bytes += (packed ? (w + 3) / 4 * ((h + 3) / 4) * BOX_GPU_PALETTE_BLOCK
                : w * h * texel) * a->key.count;
        }

        gpu->gauge.blend_bytes += (int64_t)a->bytes;
        gpu->gauge.palette_bytes += a->key.palette ? (int64_t)a->bytes : 0;
        a->version ++;
    }

    if (a->key.palette) {
        gpu->gauge.palette_codec = (box_render_texture_codec_t)a->key.codec;
    }

    gpu->pending.blend_builds ++;
    WGPURenderPipeline pipeline = box_gpu_blit_pipeline(gpu, format);
    WGPURenderPipeline encode = packed
        ? box_gpu_palette_encoder(gpu, a->key.codec, a->key.map) : NULL;
    if (!pipeline || (packed && !encode)) {
        for (s = 0; s < a->key.count; s ++) {
            a->serials[s] = UINT32_MAX;
        }

        gpu->blends->retry = true;
        goto done;
    }

    WGPUCommandEncoder encoder = wgpuDeviceCreateCommandEncoder(gpu->device, NULL);
    if (a->key.palette) {
        dirty = box_gpu_palette_reuse(gpu, encoder, a, width, height, mips, packed, dirty);
        if (!dirty) {
            box_gpu_submit(gpu, encoder);
            goto done;
        }
    }

    if (packed) {
        build = (box_gpu_palette_build_t){ .blit = pipeline, .encode = encode,
            .format = format, .storage = storage, .width = width, .height = height,
            .mips = mips };
        box_gpu_palette_build(gpu, encoder, a, &build, src, heights, dirty);
        box_gpu_submit(gpu, encoder);
        box_gpu_palette_build_fini(&build);
        goto done;
    }

    for (s = 0; s < a->key.count; s ++) {
        box_gpu_texture_t *tex = src[s] ? src[s] : box_gpu_blend_array_default(gpu, a, s);
        if (!((dirty >> s) & 1u)) {
            continue;
        }

        WGPUTextureView sv = box_gpu_texture_level_view(tex->texture,
            box_gpu_blend_array_from(tex, albedo), 0, tex->mipped ? tex->mips : 1, tex->layer);
        WGPUTextureView dv = box_gpu_texture_level_view(a->texture, format, 0, 1, s);
        box_gpu_texture_blit(gpu, encoder, pipeline, sv, dv);
        wgpuTextureViewRelease(sv);
        wgpuTextureViewRelease(dv);
        if (heights[s] && !box_gpu_blend_array_height(gpu, encoder, a->texture, s, heights[s])) {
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
    box_gpu_pipeline_set_fini(&gpu->blends->encoders);
    BOX_GPU_RELEASE(gpu->blends->encode_pipeline_layout, wgpuPipelineLayoutRelease);
    BOX_GPU_RELEASE(gpu->blends->encode_layout, wgpuBindGroupLayoutRelease);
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
    key.palette = 1;
    key.codec = box_gpu_palette_codec(gpu, map);
    for (s = 0; s < count; s ++) {
        uint32_t h = r->layers[s][BOX_RENDER_BLEND_HEIGHT];
        key.sources[s] = r->layers[s][source] & BOX_RENDER_TEXTURE_TARGET
            ? 0 : r->layers[s][source];
        key.heights[s] = map != BOX_GPU_PALETTE_ORMH || (h & BOX_RENDER_TEXTURE_TARGET) ? 0 : h;
    }

    return box_gpu_array_of(gpu, &key);
}

#endif

box_render_texture_codec_t box_render_texture_codec_select(
    box_render_texture_codec_t request,
    bool bc,
    bool astc)
{
    box_render_texture_codec_t result = BOX_RENDER_CODEC_NONE;
    if ((request == BOX_RENDER_CODEC_AUTO || request == BOX_RENDER_CODEC_BC) && bc) {
        result = BOX_RENDER_CODEC_BC;
    } else if ((request == BOX_RENDER_CODEC_AUTO || request == BOX_RENDER_CODEC_ASTC) && astc) {
        result = BOX_RENDER_CODEC_ASTC;
    }

    return result;
}
