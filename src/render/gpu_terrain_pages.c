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
#include <math.h>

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

/** Make the layout of the encode dispatch of the scratch images and its compute pipelines,
 * BC then ASTC, made on first use and again with the shader.
 *
 * @param gpu The backend
 * @return Whether the pipelines exist
 */
static bool box_gpu_terrain_encoders(
    box_gpu_t *gpu)
{
    const uint32_t rows = BOX_GPU_TERRAIN_SCRATCH_ROWS * BOX_GPU_TERRAIN_PAGE_TEXELS / 4u;
    const WGPUConstantEntry constants[4] = {
        { .key = { "PAGE_BLOCKS", WGPU_STRLEN }, .value = BOX_GPU_TERRAIN_PAGE_TEXELS / 4u },
        { .key = { "PAGE_COLUMNS", WGPU_STRLEN }, .value = BOX_GPU_TERRAIN_SCRATCH_COLUMNS },
        { .key = { "BLOCK_STRIDE", WGPU_STRLEN }, .value = BOX_GPU_TERRAIN_BLOCK_ROW / 16u },
        { .key = { "MAP_BLOCKS", WGPU_STRLEN }, .value = BOX_GPU_TERRAIN_BLOCK_ROW / 16u * rows }
    };
    box_gpu_terrain_t *t = gpu->terrain;
    if (!t->encode_layout) {
        WGPUBindGroupLayoutEntry layout[4] = {
            box_gpu_entry_texture(0, WGPUShaderStage_Compute,
                WGPUTextureSampleType_UnfilterableFloat, WGPUTextureViewDimension_2D),
            box_gpu_entry_storage(1, WGPUShaderStage_Compute),
            box_gpu_entry_texture(2, WGPUShaderStage_Compute,
                WGPUTextureSampleType_UnfilterableFloat, WGPUTextureViewDimension_2D),
            box_gpu_entry_texture(3, WGPUShaderStage_Compute,
                WGPUTextureSampleType_UnfilterableFloat, WGPUTextureViewDimension_2D)
        };
        t->encode_layout = box_gpu_bind_layout_create(gpu,
            &(WGPUBindGroupLayoutDescriptor){ .entryCount = 4, .entries = layout });
        t->encode_pipeline_layout = box_gpu_pipeline_layout1(gpu, t->encode_layout);
    }

    box_gpu_compute_entry_t set[2] = {
        { .layout = t->encode_pipeline_layout, .entry = "cs_bc", .constants = constants,
            .constant_count = 4 },
        { .layout = t->encode_pipeline_layout, .entry = "cs_astc", .constants = constants,
            .constant_count = 4 }
    };

    return box_gpu_compute_set_update(gpu, &t->encoders, BOX_RENDER_SHADER_PALETTE_ENCODE, set,
        2);
}

bool box_gpu_terrain_page_scratch(
    box_gpu_t *gpu,
    uint32_t codec,
    uint32_t rows)
{
    static const uint32_t bindings[BOX_GPU_TERRAIN_PAGE_LAYERS] = { 0, 2, 3 };
    const uint32_t width = BOX_GPU_TERRAIN_SCRATCH_COLUMNS * BOX_GPU_TERRAIN_PAGE_TEXELS;
    const uint32_t height = BOX_GPU_TERRAIN_SCRATCH_ROWS * BOX_GPU_TERRAIN_PAGE_TEXELS;
    box_gpu_terrain_t *t = gpu->terrain;
    WGPUTexture *scratch = t->page_scratch[rows - 1u];
    WGPUTextureFormat raw = WGPUTextureFormat_RGBA8Unorm;
    WGPUBindGroupEntry entries[1 + BOX_GPU_TERRAIN_PAGE_LAYERS];
    bool result = true;
    uint32_t i;
    bool made = scratch[0] != NULL;
    for (i = 0; !made && i < BOX_GPU_TERRAIN_PAGE_LAYERS; i ++) {
        WGPUTextureFormat format = box_gpu_terrain_page_format(BOX_RENDER_CODEC_NONE, i);
        scratch[i] = wgpuDeviceCreateTexture(gpu->device, &(WGPUTextureDescriptor){
            .usage = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_CopySrc |
                WGPUTextureUsage_TextureBinding,
            .dimension = WGPUTextureDimension_2D,
            .size = { width, rows * BOX_GPU_TERRAIN_PAGE_TEXELS, 1 },
            .format = format,
            .mipLevelCount = 1,
            .sampleCount = 1,
            .viewFormatCount = i ? 0u : 1u,
            .viewFormats = i ? NULL : &raw
        });
        t->page_targets[rows - 1u][i] = wgpuTextureCreateView(scratch[i], NULL);
    }

    if (codec == BOX_RENDER_CODEC_NONE) {
        goto done;
    }

    result = box_gpu_terrain_encoders(gpu);
    if (!result || t->page_source[rows - 1u]) {
        goto done;
    }

    if (!t->page_encoded) {
        t->page_encoded = wgpuDeviceCreateBuffer(gpu->device, &(WGPUBufferDescriptor){
            .usage = WGPUBufferUsage_Storage | WGPUBufferUsage_CopySrc,
            .size = (uint64_t)BOX_GPU_TERRAIN_BLOCK_ROW * (height / 4u) *
                BOX_GPU_TERRAIN_PAGE_LAYERS
        });
    }

    entries[0] = (WGPUBindGroupEntry){ .binding = 1, .buffer = t->page_encoded,
        .size = WGPU_WHOLE_SIZE };
    for (i = 0; i < BOX_GPU_TERRAIN_PAGE_LAYERS; i ++) {
        entries[1 + i] = (WGPUBindGroupEntry){ .binding = bindings[i],
            .textureView = box_gpu_texture_level_view(scratch[i],
                i ? box_gpu_terrain_page_format(BOX_RENDER_CODEC_NONE, i) : raw, 0, 1, 0) };
    }

    t->page_source[rows - 1u] = wgpuDeviceCreateBindGroup(gpu->device, &(WGPUBindGroupDescriptor){
        .layout = t->encode_layout,
        .entryCount = 1 + BOX_GPU_TERRAIN_PAGE_LAYERS,
        .entries = entries
    });
    for (i = 0; i < BOX_GPU_TERRAIN_PAGE_LAYERS; i ++) {
        wgpuTextureViewRelease(entries[1 + i].textureView);
    }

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
    const box_gpu_terrain_t *t = gpu->terrain;
    const uint32_t groups = (BOX_GPU_TERRAIN_PAGE_TEXELS / 4u + 7u) / 8u;
    uint32_t rows = (pages + BOX_GPU_TERRAIN_SCRATCH_COLUMNS - 1u) /
        BOX_GPU_TERRAIN_SCRATCH_COLUMNS;
    WGPUPassTimestampWrites writes;
    WGPUComputePassEncoder pass = box_gpu_compute_pass(gpu, encoder,
        box_gpu_terrain_timing_writes(timing, 1, &writes, gpu), "terrain cache encode");
    box_gpu_compute_bind_pipeline(pass, box_gpu_compute_set_pipeline(&t->encoders,
        codec == BOX_RENDER_CODEC_ASTC ? 1 : 0));
    box_gpu_compute_bind_group(pass, 0, t->page_source[rows - 1u], 0, NULL);
    box_gpu_compute_dispatch(pass, groups, groups, pages * BOX_GPU_TERRAIN_PAGE_LAYERS);
    box_gpu_compute_pass_end(pass);
}

void box_gpu_terrain_page_store(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    const box_gpu_terrain_cache_t *c,
    uint32_t rows,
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
                &(WGPUTexelCopyTextureInfo){ .texture = t->page_scratch[rows - 1u][m],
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
            .count = BOX_GPU_TERRAIN_TIMESTAMPS * BOX_GPU_TERRAIN_TIMINGS
        });
        t->page_resolve = wgpuDeviceCreateBuffer(gpu->device, &(WGPUBufferDescriptor){
            .usage = WGPUBufferUsage_QueryResolve | WGPUBufferUsage_CopySrc,
            .size = 256u * BOX_GPU_TERRAIN_TIMINGS
        });
    }

    for (i = 0; i < BOX_GPU_TERRAIN_TIMINGS && result < 0; i ++) {
        if (t->page_reads[i].state == BOX_GPU_READBACK_FREE && !t->page_counts[i]) {
            result = i;
        }
    }

done:
    return result;
}

const WGPUPassTimestampWrites* box_gpu_terrain_timing_writes(
    int32_t timing,
    uint32_t pass,
    WGPUPassTimestampWrites *out,
    box_gpu_t *gpu)
{
    const WGPUPassTimestampWrites *result = NULL;
    if (timing >= 0) {
        uint32_t query = (uint32_t)timing * BOX_GPU_TERRAIN_TIMESTAMPS + pass * 2u;
        *out = (WGPUPassTimestampWrites){
            .querySet = gpu->terrain->page_queries,
            .beginningOfPassWriteIndex = query,
            .endOfPassWriteIndex = query + 1u
        };
        result = out;
    }

    return result;
}

void box_gpu_terrain_timing_end(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    int32_t timing,
    int32_t pages,
    bool encoded)
{
    box_gpu_terrain_t *t = gpu->terrain;
    t->page_frames[timing] = packet->frame;
    t->page_counts[timing] = pages > 0 ? pages : 0;
    t->page_encodes[timing] = encoded;
}

/** Get the milliseconds the passes of the page bakes of a packet took, each from its start to
 * its end.
 *
 * @param gpu The backend
 * @param ticks The timestamps of the passes
 * @param passes Passes timed
 * @return Milliseconds, negative when a pass did not write both or ended before it started
 */
static double box_gpu_terrain_timing_ms(
    box_gpu_t *gpu,
    const uint64_t *ticks,
    uint32_t passes)
{
    double result = -1.0;
    uint64_t sum = 0;
    uint32_t i;
    for (i = 0; i < passes; i ++) {
        uint64_t begin = ticks[2u * i], end = ticks[2u * i + 1u];
        if (!begin || end < begin) {
            goto done;
        }

        sum += end - begin;
    }

    result = (double)sum * box_gpu_timestamp_period(gpu) * 1e-6;
done:
    return result;
}

/** Fit the milliseconds a page bake takes and those the bakes of a packet take besides their
 * pages to a new sample, by least squares over the decayed samples. Where the pages of the
 * samples hardly vary the time a page takes is kept and the time besides it is fitted.
 *
 * A sample counts at most BOX_GPU_TERRAIN_FIT_OUTLIER times the time the fit gives it, so a
 * packet whose passes waited on other work moves the fit only as far as a few samples do. Its
 * deviation from the fit adds to the margin the bakes leave of their budget.
 *
 * @param t The terrain backend
 * @param pages Pages of the sample
 * @param ms Milliseconds of the sample
 */
static void box_gpu_terrain_page_fit(
    box_gpu_terrain_t *t,
    double pages,
    double ms)
{
    double *f = t->page_fit;
    double fit = (double)t->fixed_ms + (double)t->page_ms * pages;
    double most = fit * BOX_GPU_TERRAIN_FIT_OUTLIER;
    ms = ms < most ? ms : most;
    const double sample[6] = { 1.0, pages, pages * pages, ms, pages * ms, fabs(ms - fit) };
    int32_t i;
    for (i = 0; i < 6; i ++) {
        f[i] = f[i] * BOX_GPU_TERRAIN_FIT_DECAY + sample[i];
    }

    double det = f[0] * f[2] - f[1] * f[1];
    double mean_pages = f[1] / f[0], mean_ms = f[3] / f[0];
    double page = t->page_ms;
    if (det > f[0] * f[0] * BOX_GPU_TERRAIN_FIT_SPREAD) {
        page = (f[0] * f[4] - f[1] * f[3]) / det;
    }

    page = page > BOX_GPU_TERRAIN_PAGE_MS_MIN ? page : BOX_GPU_TERRAIN_PAGE_MS_MIN;
    double fixed = mean_ms - page * mean_pages;
    if (fixed < 0.0) {
        fixed = 0.0;
        page = mean_ms / mean_pages;
        page = page > BOX_GPU_TERRAIN_PAGE_MS_MIN ? page : BOX_GPU_TERRAIN_PAGE_MS_MIN;
    }

    t->page_ms = (float)page;
    t->fixed_ms = (float)fixed;
    t->margin_ms = (float)(f[5] / f[0] * BOX_GPU_TERRAIN_FIT_MARGIN);
}

void box_gpu_terrain_timing_read(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    const box_render_packet_t *packet)
{
    const uint64_t bytes = BOX_GPU_TERRAIN_TIMESTAMPS * sizeof(uint64_t);
    box_gpu_terrain_t *t = gpu->terrain;
    int32_t i;
    if (t->page_ms <= 0.0f) {
        t->page_ms = BOX_GPU_TERRAIN_PAGE_MS;
        t->fixed_ms = BOX_GPU_TERRAIN_FIXED_MS;
    }

    for (i = 0; i < BOX_GPU_TERRAIN_TIMINGS; i ++) {
        box_gpu_readback_t *r = &t->page_reads[i];
        if (r->state == BOX_GPU_READBACK_FREE && t->page_counts[i] &&
            packet->frame - t->page_frames[i] >= BOX_GPU_TERRAIN_TIMING_DELAY)
        {
            box_gpu_encoder_resolve_queries(encoder, t->page_queries,
                (uint32_t)i * BOX_GPU_TERRAIN_TIMESTAMPS, BOX_GPU_TERRAIN_TIMESTAMPS,
                t->page_resolve, (uint64_t)i * 256u);
            box_gpu_readback_reserve(gpu, r, bytes);
            box_gpu_encoder_copy_buffer(encoder, t->page_resolve, (uint64_t)i * 256u,
                r->buffer, 0, bytes);
            box_gpu_readback_copied(r, bytes, packet->frame);
            continue;
        }

        const uint64_t *ticks = r->state != BOX_GPU_READBACK_FREE
            ? box_gpu_readback_poll(gpu, r) : NULL;
        if (!ticks) {
            continue;
        }

        double ms = box_gpu_terrain_timing_ms(gpu, ticks, t->page_encodes[i] ? 2u : 1u);
        if (ms > 0.0 && ms < 1000.0) {
            box_gpu_terrain_page_fit(t, (double)t->page_counts[i], ms);
        }

        box_gpu_readback_free(r);
        t->page_counts[i] = 0;
    }
}

void box_gpu_terrain_pages_fini(
    box_gpu_t *gpu)
{
    box_gpu_terrain_t *t = gpu->terrain;
    int32_t i, r;
    for (r = 0; r < (int32_t)BOX_GPU_TERRAIN_SCRATCH_ROWS; r ++) {
        for (i = 0; i < BOX_GPU_TERRAIN_PAGE_LAYERS; i ++) {
            BOX_GPU_RELEASE(t->page_targets[r][i], wgpuTextureViewRelease);
            BOX_GPU_RELEASE(t->page_scratch[r][i], wgpuTextureRelease);
        }

        BOX_GPU_RELEASE(t->page_source[r], wgpuBindGroupRelease);
    }

    BOX_GPU_RELEASE(t->page_encoded, wgpuBufferRelease);
    box_gpu_compute_set_release(&t->encoders);
    BOX_GPU_RELEASE(t->encode_pipeline_layout, wgpuPipelineLayoutRelease);
    BOX_GPU_RELEASE(t->encode_layout, wgpuBindGroupLayoutRelease);
    BOX_GPU_RELEASE(t->page_queries, wgpuQuerySetRelease);
    BOX_GPU_RELEASE(t->page_resolve, wgpuBufferRelease);
    for (i = 0; i < BOX_GPU_TERRAIN_TIMINGS; i ++) {
        box_gpu_readback_fini(&t->page_reads[i]);
    }
}

#endif
