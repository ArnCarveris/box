/**
 * @file render/gpu_terrain_pages.c
 * @brief The maps of the pools of the material caches of the terrains: their formats with and
 * without a codec, the scratch images the pages bake into and the encode of the scratch into the
 * blocks of the codec the pools store.
 */

#include "gpu.h"
#include "gpu_terrain.h"
#include "gpu_texture.h"
#include "gpu_texture_blend.h"

#ifdef BOX_RENDER_WGPU

int64_t box_gpu_terrain_texel_bytes(
    uint32_t codec)
{
    return codec == BOX_RENDER_CODEC_NONE ? 10 : 3;
}

int32_t box_gpu_terrain_pool_limit(
    uint32_t codec)
{
    int64_t row = (int64_t)BOX_GPU_TERRAIN_PAGE_TEXELS * BOX_GPU_TERRAIN_PAGE_TEXELS *
        BOX_GPU_TERRAIN_POOL_COLUMNS * box_gpu_terrain_texel_bytes(codec);
    int32_t rows = (int32_t)((int64_t)BOX_GPU_TERRAIN_POOL_BYTES / row);
    rows = rows < BOX_GPU_TERRAIN_POOL_ROWS ? rows : BOX_GPU_TERRAIN_POOL_ROWS;

    return (rows > 1 ? rows : 1) * BOX_GPU_TERRAIN_POOL_COLUMNS;
}

int64_t box_gpu_terrain_pool_bytes(
    const box_gpu_terrain_cache_t *c)
{
    return (int64_t)c->capacity * BOX_GPU_TERRAIN_PAGE_TEXELS * BOX_GPU_TERRAIN_PAGE_TEXELS *
        box_gpu_terrain_texel_bytes(c->codec);
}

WGPUTextureFormat box_gpu_terrain_page_format(
    uint32_t codec,
    uint32_t map)
{
    static const uint32_t maps[BOX_GPU_TERRAIN_PAGE_LAYERS] = {
        BOX_RENDER_BLEND_ALBEDO, BOX_GPU_PALETTE_NORMAL, BOX_GPU_PALETTE_ORMH };
    static const WGPUTextureFormat plain[BOX_GPU_TERRAIN_PAGE_LAYERS] = {
        WGPUTextureFormat_RGBA8UnormSrgb, WGPUTextureFormat_RG8Unorm,
        WGPUTextureFormat_RGBA8Unorm };

    return codec == BOX_RENDER_CODEC_NONE ? plain[map] : box_gpu_palette_format(codec, maps[map]);
}

bool box_gpu_terrain_page_scratch(
    box_gpu_t *gpu,
    uint32_t codec)
{
    static const uint32_t maps[BOX_GPU_TERRAIN_PAGE_LAYERS] = {
        BOX_RENDER_BLEND_ALBEDO, BOX_GPU_PALETTE_NORMAL, BOX_GPU_PALETTE_ORMH };
    const uint32_t width = BOX_GPU_TERRAIN_SCRATCH_COLUMNS * BOX_GPU_TERRAIN_PAGE_TEXELS;
    const uint32_t height = BOX_GPU_TERRAIN_SCRATCH_ROWS * BOX_GPU_TERRAIN_PAGE_TEXELS;
    box_gpu_terrain_t *t = gpu->terrain;
    WGPUTextureFormat raw = WGPUTextureFormat_RGBA8Unorm;
    bool result = true;
    uint32_t i;
    bool made = t->page_scratch[0] != NULL;
    for (i = 0; !made && i < BOX_GPU_TERRAIN_PAGE_LAYERS; i ++) {
        WGPUTextureFormat format = box_gpu_terrain_page_format(BOX_RENDER_CODEC_NONE, i);
        t->page_scratch[i] = wgpuDeviceCreateTexture(gpu->device, &(WGPUTextureDescriptor){
            .usage = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_CopySrc |
                WGPUTextureUsage_TextureBinding,
            .dimension = WGPUTextureDimension_2D,
            .size = { width, height, 1 },
            .format = format,
            .mipLevelCount = 1,
            .sampleCount = 1,
            .viewFormatCount = i ? 0u : 1u,
            .viewFormats = i ? NULL : &raw
        });
        t->page_targets[i] = wgpuTextureCreateView(t->page_scratch[i], NULL);
    }

    for (i = 0; codec != BOX_RENDER_CODEC_NONE && i < BOX_GPU_TERRAIN_PAGE_LAYERS; i ++) {
        result &= box_gpu_palette_encoder(gpu, codec, maps[i]) != NULL;
    }

    if (!result || codec == BOX_RENDER_CODEC_NONE || t->page_blocks) {
        goto done;
    }

    for (i = 0; i < BOX_GPU_TERRAIN_PAGE_LAYERS; i ++) {
        WGPUTextureView view = box_gpu_texture_level_view(t->page_scratch[i],
            i ? box_gpu_terrain_page_format(BOX_RENDER_CODEC_NONE, i) : raw, 0, 1, 0);
        t->page_sources[i] = wgpuDeviceCreateBindGroup(gpu->device, &(WGPUBindGroupDescriptor){
            .layout = gpu->blends->encode_layout,
            .entryCount = 1,
            .entries = &(WGPUBindGroupEntry){ .binding = 0, .textureView = view }
        });
        wgpuTextureViewRelease(view);
    }

    t->page_blocks = wgpuDeviceCreateTexture(gpu->device, &(WGPUTextureDescriptor){
        .usage = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_CopySrc,
        .dimension = WGPUTextureDimension_2D,
        .size = { width / 4u, height / 4u, 1 },
        .format = WGPUTextureFormat_RGBA32Uint,
        .mipLevelCount = 1,
        .sampleCount = 1
    });
    t->page_blocks_view = wgpuTextureCreateView(t->page_blocks, NULL);
    t->page_encoded = wgpuDeviceCreateBuffer(gpu->device, &(WGPUBufferDescriptor){
        .usage = WGPUBufferUsage_CopySrc | WGPUBufferUsage_CopyDst,
        .size = (uint64_t)BOX_GPU_TERRAIN_BLOCK_ROW * (height / 4u) * BOX_GPU_TERRAIN_PAGE_LAYERS
    });

done:
    return result;
}

void box_gpu_terrain_page_encode(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    uint32_t codec,
    uint32_t pages,
    int32_t timing)
{
    static const uint32_t maps[BOX_GPU_TERRAIN_PAGE_LAYERS] = {
        BOX_RENDER_BLEND_ALBEDO, BOX_GPU_PALETTE_NORMAL, BOX_GPU_PALETTE_ORMH };
    const box_gpu_terrain_t *t = gpu->terrain;
    const uint32_t width = BOX_GPU_TERRAIN_SCRATCH_COLUMNS * BOX_GPU_TERRAIN_PAGE_TEXELS / 4u;
    const uint32_t height = BOX_GPU_TERRAIN_SCRATCH_ROWS * BOX_GPU_TERRAIN_PAGE_TEXELS / 4u;
    uint32_t rows = (pages + BOX_GPU_TERRAIN_SCRATCH_COLUMNS - 1u) /
        BOX_GPU_TERRAIN_SCRATCH_COLUMNS * (BOX_GPU_TERRAIN_PAGE_TEXELS / 4u), m;
    for (m = 0; m < BOX_GPU_TERRAIN_PAGE_LAYERS; m ++) {
        WGPUPassTimestampWrites writes;
        WGPURenderPassEncoder pass = box_gpu_render_pass(gpu, encoder,
            &(WGPURenderPassDescriptor){
                .timestampWrites = box_gpu_terrain_timing_writes(timing, false,
                    m + 1u == BOX_GPU_TERRAIN_PAGE_LAYERS, &writes, gpu),
                .colorAttachmentCount = 1,
                .colorAttachments = &(WGPURenderPassColorAttachment){
                    .view = t->page_blocks_view,
                    .depthSlice = WGPU_DEPTH_SLICE_UNDEFINED,
                    .loadOp = WGPULoadOp_Clear,
                    .storeOp = WGPUStoreOp_Store
                }
            }, "terrain cache encode");
        box_gpu_pass_bind_pipeline(pass, box_gpu_palette_encoder(gpu, codec, maps[m]));
        box_gpu_pass_bind_group(pass, 0, t->page_sources[m], 0, NULL);
        wgpuRenderPassEncoderSetScissorRect(pass, 0, 0, width, rows);
        box_gpu_pass_draw(pass, 3, 1, 0, 0);
        wgpuRenderPassEncoderEnd(pass);
        wgpuRenderPassEncoderRelease(pass);
        box_gpu_encoder_copy_texture_to_buffer(encoder,
            &(WGPUTexelCopyTextureInfo){ .texture = t->page_blocks,
                .aspect = WGPUTextureAspect_All },
            &(WGPUTexelCopyBufferInfo){
                .layout = {
                    .offset = (uint64_t)m * BOX_GPU_TERRAIN_BLOCK_ROW * height,
                    .bytesPerRow = BOX_GPU_TERRAIN_BLOCK_ROW,
                    .rowsPerImage = height
                },
                .buffer = t->page_encoded
            }, &(WGPUExtent3D){ width, rows, 1 });
    }
}

void box_gpu_terrain_page_store(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    const box_gpu_terrain_cache_t *c,
    uint32_t x,
    uint32_t y,
    int32_t index)
{
    const box_gpu_terrain_t *t = gpu->terrain;
    const uint32_t texels = BOX_GPU_TERRAIN_PAGE_TEXELS, across = BOX_GPU_TERRAIN_POOL_COLUMNS;
    const uint32_t height = BOX_GPU_TERRAIN_SCRATCH_ROWS * BOX_GPU_TERRAIN_PAGE_TEXELS / 4u;
    WGPUOrigin3D to = { (uint32_t)index % across * texels, (uint32_t)index / across * texels, 0 };
    uint32_t m;
    for (m = 0; m < BOX_GPU_TERRAIN_PAGE_LAYERS; m ++) {
        WGPUTexelCopyTextureInfo dst = {
            .texture = c->maps[m], .origin = to, .aspect = WGPUTextureAspect_All };
        if (c->codec == BOX_RENDER_CODEC_NONE) {
            box_gpu_encoder_copy_texture(encoder,
                &(WGPUTexelCopyTextureInfo){ .texture = t->page_scratch[m],
                    .origin = { x, y, 0 }, .aspect = WGPUTextureAspect_All },
                &dst, &(WGPUExtent3D){ texels, texels, 1 });
        } else {
            box_gpu_encoder_copy_buffer_to_texture(encoder, &(WGPUTexelCopyBufferInfo){
                .layout = {
                    .offset = (uint64_t)m * BOX_GPU_TERRAIN_BLOCK_ROW * height +
                        (uint64_t)(y / 4u) * BOX_GPU_TERRAIN_BLOCK_ROW + (uint64_t)(x / 4u) * 16u,
                    .bytesPerRow = BOX_GPU_TERRAIN_BLOCK_ROW,
                    .rowsPerImage = texels / 4u
                },
                .buffer = t->page_encoded
            }, &dst, &(WGPUExtent3D){ texels, texels, 1 });
        }
    }
}

void box_gpu_terrain_page_copy(
    WGPUCommandEncoder encoder,
    WGPUTexture *from,
    WGPUTexture *to,
    int32_t page,
    int32_t place)
{
    const uint32_t texels = BOX_GPU_TERRAIN_PAGE_TEXELS, across = BOX_GPU_TERRAIN_POOL_COLUMNS;
    int32_t i;
    for (i = 0; i < BOX_GPU_TERRAIN_PAGE_LAYERS; i ++) {
        box_gpu_encoder_copy_texture(encoder,
            &(WGPUTexelCopyTextureInfo){ .texture = from[i],
                .origin = { (uint32_t)page % across * texels, (uint32_t)page / across * texels, 0 },
                .aspect = WGPUTextureAspect_All },
            &(WGPUTexelCopyTextureInfo){ .texture = to[i],
                .origin = { (uint32_t)place % across * texels, (uint32_t)place / across * texels,
                    0 },
                .aspect = WGPUTextureAspect_All },
            &(WGPUExtent3D){ texels, texels, 1 });
    }
}

int32_t box_gpu_terrain_timing_begin(
    box_gpu_t *gpu)
{
    box_gpu_terrain_t *t = gpu->terrain;
    int32_t result = -1, i;
    if (!gpu->timestamps) {
        goto done;
    }

    if (!t->page_queries) {
        t->page_queries = wgpuDeviceCreateQuerySet(gpu->device, &(WGPUQuerySetDescriptor){
            .type = WGPUQueryType_Timestamp,
            .count = 4 * BOX_GPU_TERRAIN_TIMINGS
        });
        t->page_resolve = wgpuDeviceCreateBuffer(gpu->device, &(WGPUBufferDescriptor){
            .usage = WGPUBufferUsage_QueryResolve | WGPUBufferUsage_CopySrc,
            .size = 256u * BOX_GPU_TERRAIN_TIMINGS
        });
    }

    for (i = 0; i < BOX_GPU_TERRAIN_TIMINGS && result < 0; i ++) {
        if (t->page_reads[i].state == BOX_GPU_READBACK_FREE) {
            result = i;
        }
    }

done:
    return result;
}

const WGPUPassTimestampWrites* box_gpu_terrain_timing_writes(
    int32_t timing,
    bool first,
    bool last,
    WGPUPassTimestampWrites *out,
    box_gpu_t *gpu)
{
    const WGPUPassTimestampWrites *result = NULL;
    if (timing >= 0 && (first || last)) {
        *out = (WGPUPassTimestampWrites){
            .querySet = gpu->terrain->page_queries,
            .beginningOfPassWriteIndex = (uint32_t)timing * 4u + (first ? 0u : 2u),
            .endOfPassWriteIndex = (uint32_t)timing * 4u + (last ? 3u : 1u)
        };
        result = out;
    }

    return result;
}

void box_gpu_terrain_timing_end(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    const box_render_packet_t *packet,
    int32_t timing,
    int32_t pages)
{
    box_gpu_terrain_t *t = gpu->terrain;
    box_gpu_readback_t *r = &t->page_reads[timing];
    box_gpu_encoder_resolve_queries(encoder, t->page_queries, (uint32_t)timing * 4u, 4,
        t->page_resolve, (uint64_t)timing * 256u);
    box_gpu_readback_reserve(gpu, r, 4 * sizeof(uint64_t));
    box_gpu_encoder_copy_buffer(encoder, t->page_resolve, (uint64_t)timing * 256u, r->buffer, 0,
        4 * sizeof(uint64_t));
    box_gpu_readback_copied(r, 4 * sizeof(uint64_t), packet->frame);
    t->page_counts[timing] = pages;
}

int32_t box_gpu_terrain_page_budget(
    box_gpu_t *gpu)
{
    box_gpu_terrain_t *t = gpu->terrain;
    int32_t i;
    t->page_ms = t->page_ms > 0.0f ? t->page_ms : BOX_GPU_TERRAIN_PAGE_MS;
    for (i = 0; i < BOX_GPU_TERRAIN_TIMINGS; i ++) {
        box_gpu_readback_t *r = &t->page_reads[i];
        const uint64_t *ticks = r->state != BOX_GPU_READBACK_FREE
            ? box_gpu_readback_poll(gpu, r) : NULL;
        if (!ticks) {
            continue;
        }

        double ms = (double)(ticks[3] - ticks[0]) * box_gpu_timestamp_period(gpu) * 1e-6;
        if (ticks[3] > ticks[0] && ms < 1000.0 && t->page_counts[i] > 0) {
            float page = (float)(ms / t->page_counts[i]);
            t->page_ms = t->page_ms * 0.75f + page * 0.25f;
        }

        box_gpu_readback_free(r);
    }

    int32_t result = (int32_t)(BOX_GPU_TERRAIN_BAKE_MS / t->page_ms);

    return result > 1 ? result : 1;
}

void box_gpu_terrain_pages_fini(
    box_gpu_t *gpu)
{
    box_gpu_terrain_t *t = gpu->terrain;
    int32_t i;
    for (i = 0; i < BOX_GPU_TERRAIN_PAGE_LAYERS; i ++) {
        BOX_GPU_RELEASE(t->page_targets[i], wgpuTextureViewRelease);
        BOX_GPU_RELEASE(t->page_sources[i], wgpuBindGroupRelease);
        BOX_GPU_RELEASE(t->page_scratch[i], wgpuTextureRelease);
    }

    BOX_GPU_RELEASE(t->page_blocks_view, wgpuTextureViewRelease);
    BOX_GPU_RELEASE(t->page_blocks, wgpuTextureRelease);
    BOX_GPU_RELEASE(t->page_encoded, wgpuBufferRelease);
    BOX_GPU_RELEASE(t->page_queries, wgpuQuerySetRelease);
    BOX_GPU_RELEASE(t->page_resolve, wgpuBufferRelease);
    for (i = 0; i < BOX_GPU_TERRAIN_TIMINGS; i ++) {
        box_gpu_readback_fini(&t->page_reads[i]);
    }
}

#endif
