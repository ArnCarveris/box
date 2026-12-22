/**
 * @file render/gpu_transmission.c
 * @brief Snapshot of transmission of the webgpu backend.
 *
 * Before transmissive draws a view tests them into an occlusion query and ends its pass; the
 * compute passes of etc/shaders/transmission.wgsl copy its image and depth and blur the mips,
 * dispatched with no workgroups when no fragment passed: hidden glass takes no snapshot.
 *
 * Later glass over draws since then snapshots again into the same texture, at most
 * BOX_GPU_TRANSMISSION_SNAPSHOTS a view and frame, the depth only the first time. One snapshot
 * per target, in BOX_GPU_HDR_FORMAT; white until the compute pipelines exist.
 */

#include "gpu.h"
#include "gpu_cull.h"
#include "gpu_texture.h"
#include "gpu_transmission.h"
#include <math.h>

#ifdef BOX_RENDER_WGPU

/** Mip levels of a snapshot at most, the full chain of a 32768 pixel edge minus one */
#define BOX_GPU_SNAPSHOT_MIPS (16)

#define BOX_GPU_TRANSMISSION_MIN_ROUGHNESS (0.045f)

/** Bytes between the parts of the buffers of a snapshot one of its snapshots in a frame uses,
 * the offset alignment of query resolves and storage bindings */
#define BOX_GPU_TRANSMISSION_STRIDE (256)

/** Bytes of the dispatch arguments of a snapshot: copy, copy_depth and downsample per mip from
 * 1, three words each, then whether the depth was copied (GateArgs of transmission.wgsl) */
#define BOX_GPU_TRANSMISSION_ARGS ((3 * (BOX_GPU_SNAPSHOT_MIPS + 2) + 1) * 4)

/** Pipelines of the compute set of transmission */
typedef enum box_gpu_transmission_stage_t {
    BOX_GPU_TRANSMISSION_GATE,      /**< Dispatch arguments from the occlusion query */
    BOX_GPU_TRANSMISSION_COPY,      /**< The color of the view into mip 0 */
    BOX_GPU_TRANSMISSION_DEPTH,     /**< The depth of the view into the depth copy */
    BOX_GPU_TRANSMISSION_DOWNSAMPLE, /**< A mip from the mip below */
    BOX_GPU_TRANSMISSION_STAGES     /**< Stages */
} box_gpu_transmission_stage_t;

/** Gate of transmission.wgsl, the uniforms of one snapshot of a view in a frame */
typedef struct box_gpu_transmission_gate_t {
    uint32_t size[2];               /**< Width and height of mip 0 */
    uint32_t mips;                  /**< Mips of the snapshot */
    uint32_t first;                 /**< 1 for the first snapshot of a view */
} box_gpu_transmission_gate_t;

struct box_gpu_snapshot_t {
    WGPUTexture texture;            /**< The snapshot and its blur pyramid */
    WGPUTextureView view;           /**< View of every mip, which the forward pass samples */
    WGPUTextureView mips[BOX_GPU_SNAPSHOT_MIPS]; /**< View of each mip */
    WGPUBindGroup groups[BOX_GPU_SNAPSHOT_MIPS]; /**< Group i downsamples mip i - 1 into mip i,
                                     *   from 1 */
    uint32_t width;                 /**< Width of mip 0, the render width of the target */
    uint32_t height;                /**< Height of mip 0, the render height of the target */
    uint32_t mip_count;             /**< Mip levels */
    uint32_t mip_rendered;          /**< Mips the roughness of the transmissive draws samples */
    WGPUTexture depth;              /**< Copy of the depth of the target, which the forward pass
                                     *   cannot bind while it writes it */
    WGPUTextureView depth_view;     /**< View of the depth copy */
    WGPUQuerySet queries;           /**< Occlusion query of each snapshot of a view */
    WGPUBuffer samples;             /**< Sample counts of the queries, a stride apart */
    WGPUBuffer gates;               /**< Gate uniforms of each snapshot, a stride apart */
    WGPUBuffer args;                /**< Dispatch arguments of the snapshot being taken */
    WGPUBindGroup gate_groups[BOX_GPU_TRANSMISSION_SNAPSHOTS]; /**< Gate of each snapshot */
    WGPUTexture source;             /**< Color texture copy_group reads, held so that no other
                                     *   texture gets its handle while it is compared, NULL for
                                     *   none */
    WGPUTextureFormat source_format; /**< Format of the view of the color texture */
    WGPUTextureView source_view;    /**< View of the color texture */
    WGPUBindGroup copy_group;       /**< Copies the color texture into mip 0 */
    WGPUTextureView depth_source;   /**< Depth view depth_group reads, held as source is, NULL
                                     *   for none */
    WGPUBindGroup depth_group;      /**< Copies the depth into the depth copy */
    WGPUTexture glass;              /**< Depth of the nearest transmissive surfaces over the
                                     *   opaque depth, which splits the fog volumes of a view;
                                     *   NULL until a view with fog volumes needs it */
    WGPUTextureView glass_view;     /**< Depth and stencil view of the glass depth, which the
                                     *   transmissive draws write */
    WGPUTextureView glass_sample;   /**< Depth aspect view of the glass depth, which the fog
                                     *   volumes sample */
};

struct box_gpu_transmission_t {
    box_gpu_compute_set_t set;      /**< Pipeline of each box_gpu_transmission_stage_t */
    WGPUBindGroupLayout layouts[BOX_GPU_TRANSMISSION_STAGES]; /**< Group of each stage */
    WGPUPipelineLayout pipeline_layouts[BOX_GPU_TRANSMISSION_STAGES]; /**< Of each stage */
    WGPUTextureView white_view;     /**< One texel white image of the views without a
                                     *   snapshot */
    WGPUTextureView no_depth_view;  /**< One texel depth of the views without a snapshot */
    bool unsampled;                 /**< A color target that cannot be sampled was reported */
};

void box_gpu_transmission_init(
    box_gpu_t *gpu)
{
    box_gpu_transmission_t *tr = ecs_os_calloc_t(box_gpu_transmission_t);
    WGPUShaderStage cs = WGPUShaderStage_Compute;
    WGPUBindGroupLayoutEntry gate[3] = {
        box_gpu_entry_readonly(0, cs, 8),
        box_gpu_entry_storage(1, cs),
        box_gpu_entry_uniform(2, cs, sizeof(box_gpu_transmission_gate_t))
    };
    WGPUBindGroupLayoutEntry copy[2] = {
        box_gpu_entry_texture(3, cs, WGPUTextureSampleType_Float, WGPUTextureViewDimension_2D),
        box_gpu_entry_storage_texture(4, cs, WGPUStorageTextureAccess_WriteOnly,
            BOX_GPU_HDR_FORMAT, WGPUTextureViewDimension_2D)
    };
    WGPUBindGroupLayoutEntry depth[2] = {
        box_gpu_entry_texture(5, cs, WGPUTextureSampleType_Depth, WGPUTextureViewDimension_2D),
        box_gpu_entry_storage_texture(6, cs, WGPUStorageTextureAccess_WriteOnly,
            WGPUTextureFormat_R32Float, WGPUTextureViewDimension_2D)
    };
    WGPUBindGroupLayoutEntry mip[3] = {
        box_gpu_entry_texture(7, cs, WGPUTextureSampleType_Float, WGPUTextureViewDimension_2D),
        box_gpu_entry_sampler(8, cs, WGPUSamplerBindingType_Filtering),
        box_gpu_entry_storage_texture(9, cs, WGPUStorageTextureAccess_WriteOnly,
            BOX_GPU_HDR_FORMAT, WGPUTextureViewDimension_2D)
    };
    const WGPUBindGroupLayoutEntry *entries[BOX_GPU_TRANSMISSION_STAGES] = {
        gate, copy, depth, mip
    };
    const size_t counts[BOX_GPU_TRANSMISSION_STAGES] = { 3, 2, 2, 3 };
    int32_t i;
    for (i = 0; i < BOX_GPU_TRANSMISSION_STAGES; i ++) {
        tr->layouts[i] = box_gpu_bind_layout_create(gpu, &(WGPUBindGroupLayoutDescriptor){
            .entryCount = counts[i],
            .entries = entries[i]
        });
        tr->pipeline_layouts[i] = box_gpu_pipeline_layout1(gpu, tr->layouts[i]);
    }

    tr->white_view = box_gpu_placeholder_view(gpu, &(box_gpu_placeholder_t){
        .format = WGPUTextureFormat_RGBA8Unorm,
        .size = 4,
        .texel.u8 = { 255, 255, 255, 255 }
    });
    tr->no_depth_view = box_gpu_placeholder_view(gpu, &(box_gpu_placeholder_t){
        .format = WGPUTextureFormat_R32Float
    });
    gpu->transmission = tr;
}

void box_gpu_transmission_fini(
    box_gpu_t *gpu)
{
    box_gpu_transmission_t *tr = gpu->transmission;
    int32_t i;
    if (!tr) {
        goto done;
    }

    box_gpu_compute_set_release(&tr->set);
    for (i = 0; i < BOX_GPU_TRANSMISSION_STAGES; i ++) {
        BOX_GPU_RELEASE(tr->pipeline_layouts[i], wgpuPipelineLayoutRelease);
        BOX_GPU_RELEASE(tr->layouts[i], wgpuBindGroupLayoutRelease);
    }

    ecs_os_free(tr);
    gpu->transmission = NULL;
done:
    return;
}

/** Make the pipelines of transmission match etc/shaders/transmission.wgsl.
 *
 * @param gpu The backend
 * @return Whether every pipeline exists
 */
static bool box_gpu_transmission_pipelines(
    box_gpu_t *gpu)
{
    box_gpu_transmission_t *tr = gpu->transmission;
    box_gpu_compute_entry_t entries[BOX_GPU_TRANSMISSION_STAGES] = {
        { tr->pipeline_layouts[BOX_GPU_TRANSMISSION_GATE], "gate", NULL },
        { tr->pipeline_layouts[BOX_GPU_TRANSMISSION_COPY], "copy", NULL },
        { tr->pipeline_layouts[BOX_GPU_TRANSMISSION_DEPTH], "copy_depth", NULL },
        { tr->pipeline_layouts[BOX_GPU_TRANSMISSION_DOWNSAMPLE], "downsample", NULL }
    };

    return box_gpu_compute_set_update(gpu, &tr->set, BOX_RENDER_SHADER_TRANSMISSION, entries,
        BOX_GPU_TRANSMISSION_STAGES);
}

/** Create a 2D texture of a snapshot that the compute passes store and the forward pass samples.
 *
 * @param gpu The backend
 * @param width Width
 * @param height Height
 * @param format Format
 * @param mips Mip levels
 * @return The texture
 */
static WGPUTexture box_gpu_snapshot_texture(
    box_gpu_t *gpu,
    uint32_t width,
    uint32_t height,
    WGPUTextureFormat format,
    uint32_t mips)
{
    return wgpuDeviceCreateTexture(gpu->device, &(WGPUTextureDescriptor){
        .usage = WGPUTextureUsage_TextureBinding | WGPUTextureUsage_StorageBinding,
        .dimension = WGPUTextureDimension_2D,
        .size = { width, height, 1 },
        .format = format,
        .mipLevelCount = mips,
        .sampleCount = 1
    });
}

/** Create the occlusion queries, buffers and gate groups of a snapshot, and write its gate
 * uniforms.
 *
 * @param gpu The backend
 * @param s The snapshot, with its size and mips
 */
static void box_gpu_snapshot_gates(
    box_gpu_t *gpu,
    box_gpu_snapshot_t *s)
{
    box_gpu_transmission_t *tr = gpu->transmission;
    box_gpu_transmission_gate_t gates[BOX_GPU_TRANSMISSION_SNAPSHOTS];
    uint8_t data[BOX_GPU_TRANSMISSION_SNAPSHOTS * BOX_GPU_TRANSMISSION_STRIDE] = {0};
    uint64_t size = BOX_GPU_TRANSMISSION_SNAPSHOTS * BOX_GPU_TRANSMISSION_STRIDE;
    int32_t i;
    s->queries = wgpuDeviceCreateQuerySet(gpu->device, &(WGPUQuerySetDescriptor){
        .type = WGPUQueryType_Occlusion,
        .count = BOX_GPU_TRANSMISSION_SNAPSHOTS
    });
    s->samples = wgpuDeviceCreateBuffer(gpu->device, &(WGPUBufferDescriptor){
        .usage = WGPUBufferUsage_QueryResolve | WGPUBufferUsage_Storage,
        .size = size
    });
    s->gates = wgpuDeviceCreateBuffer(gpu->device, &(WGPUBufferDescriptor){
        .usage = WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst,
        .size = size
    });
    s->args = wgpuDeviceCreateBuffer(gpu->device, &(WGPUBufferDescriptor){
        .usage = WGPUBufferUsage_Storage | WGPUBufferUsage_Indirect,
        .size = BOX_GPU_TRANSMISSION_STRIDE
    });
    for (i = 0; i < BOX_GPU_TRANSMISSION_SNAPSHOTS; i ++) {
        uint64_t offset = (uint64_t)i * BOX_GPU_TRANSMISSION_STRIDE;
        gates[i] = (box_gpu_transmission_gate_t){
            .size = { s->width, s->height },
            .mips = s->mip_count,
            .first = i == 0
        };
        ecs_os_memcpy_t(&data[offset], &gates[i], box_gpu_transmission_gate_t);
        WGPUBindGroupEntry entries[3] = {
            { .binding = 0, .buffer = s->samples, .offset = offset, .size = 8 },
            { .binding = 1, .buffer = s->args, .size = BOX_GPU_TRANSMISSION_ARGS },
            { .binding = 2, .buffer = s->gates, .offset = offset,
                .size = sizeof(box_gpu_transmission_gate_t) }
        };
        s->gate_groups[i] = wgpuDeviceCreateBindGroup(gpu->device, &(WGPUBindGroupDescriptor){
            .layout = tr->layouts[BOX_GPU_TRANSMISSION_GATE],
            .entryCount = 3,
            .entries = entries
        });
    }

    box_gpu_queue_write_buffer(gpu->queue, s->gates, 0, data, (size_t)size);
}

/** Create a snapshot, its depth copy, its gates and the groups of its downsample dispatches.
 *
 * Its mips are the full chain of its size minus one, at least one.
 *
 * @param gpu The backend
 * @param width Width of mip 0
 * @param height Height of mip 0
 * @return The snapshot
 */
static box_gpu_snapshot_t* box_gpu_snapshot_new(
    box_gpu_t *gpu,
    uint32_t width,
    uint32_t height)
{
    box_gpu_transmission_t *tr = gpu->transmission;
    box_gpu_snapshot_t *result = ecs_os_calloc_t(box_gpu_snapshot_t);
    uint32_t edge = width > height ? width : height, max_mips = 1, i;
    while (edge > 1) {
        edge >>= 1;
        max_mips ++;
    }

    result->width = width;
    result->height = height;
    result->mip_count = max_mips > 1 ? max_mips - 1 : 1;
    if (result->mip_count > BOX_GPU_SNAPSHOT_MIPS) {
        result->mip_count = BOX_GPU_SNAPSHOT_MIPS;
    }

    result->texture = box_gpu_snapshot_texture(gpu, width, height, BOX_GPU_HDR_FORMAT,
        result->mip_count);
    result->view = wgpuTextureCreateView(result->texture, NULL);
    result->depth = box_gpu_snapshot_texture(gpu, width, height, WGPUTextureFormat_R32Float, 1);
    result->depth_view = wgpuTextureCreateView(result->depth, NULL);
    gpu->pending.transmission_textures ++;
    for (i = 0; i < result->mip_count; i ++) {
        result->mips[i] = box_gpu_texture_level_view(result->texture, BOX_GPU_HDR_FORMAT, i, 1,
            0);
    }

    for (i = 1; i < result->mip_count; i ++) {
        WGPUBindGroupEntry entries[3] = {
            { .binding = 7, .textureView = result->mips[i - 1] },
            { .binding = 8, .sampler = gpu->sampler },
            { .binding = 9, .textureView = result->mips[i] }
        };
        result->groups[i] = wgpuDeviceCreateBindGroup(gpu->device, &(WGPUBindGroupDescriptor){
            .layout = tr->layouts[BOX_GPU_TRANSMISSION_DOWNSAMPLE],
            .entryCount = 3,
            .entries = entries
        });
    }

    box_gpu_snapshot_gates(gpu, result);

    return result;
}

/** Release the groups a snapshot made for the textures of a view.
 *
 * @param s The snapshot
 */
static void box_gpu_snapshot_sources_free(
    box_gpu_snapshot_t *s)
{
    BOX_GPU_RELEASE(s->copy_group, wgpuBindGroupRelease);
    BOX_GPU_RELEASE(s->source_view, wgpuTextureViewRelease);
    BOX_GPU_RELEASE(s->depth_group, wgpuBindGroupRelease);
    BOX_GPU_RELEASE(s->source, wgpuTextureRelease);
    BOX_GPU_RELEASE(s->depth_source, wgpuTextureViewRelease);
}

/** Release a snapshot.
 *
 * @param s The snapshot, NULL for none
 */
static void box_gpu_snapshot_free(
    box_gpu_snapshot_t *s)
{
    uint32_t i;
    if (!s) {
        goto done;
    }

    box_gpu_snapshot_sources_free(s);
    for (i = 0; i < s->mip_count; i ++) {
        BOX_GPU_RELEASE(s->groups[i], wgpuBindGroupRelease);

        wgpuTextureViewRelease(s->mips[i]);
    }

    for (i = 0; i < BOX_GPU_TRANSMISSION_SNAPSHOTS; i ++) {
        wgpuBindGroupRelease(s->gate_groups[i]);
    }

    wgpuQuerySetRelease(s->queries);
    wgpuBufferRelease(s->samples);
    wgpuBufferRelease(s->gates);
    wgpuBufferRelease(s->args);
    wgpuTextureViewRelease(s->view);
    wgpuTextureRelease(s->texture);
    wgpuTextureViewRelease(s->depth_view);
    wgpuTextureRelease(s->depth);
    if (s->glass) {
        wgpuTextureViewRelease(s->glass_view);
        wgpuTextureViewRelease(s->glass_sample);
        wgpuTextureRelease(s->glass);
    }

    ecs_os_free(s);
done:
    return;
}

void box_gpu_transmission_release(
    box_gpu_target_t *t)
{
    box_gpu_snapshot_free(t->snapshot);
    t->snapshot = NULL;
}

/** Make the groups of a snapshot that copy read the color and depth textures of a view.
 *
 * @param gpu The backend
 * @param s The snapshot
 * @param source Color texture of the view
 * @param format Format the view renders it in
 * @param depth Depth view of the target
 */
static void box_gpu_snapshot_sources(
    box_gpu_t *gpu,
    box_gpu_snapshot_t *s,
    WGPUTexture source,
    WGPUTextureFormat format,
    WGPUTextureView depth)
{
    box_gpu_transmission_t *tr = gpu->transmission;
    if (s->source != source || s->source_format != format) {
        BOX_GPU_RELEASE(s->copy_group, wgpuBindGroupRelease);
        BOX_GPU_RELEASE(s->source_view, wgpuTextureViewRelease);
        BOX_GPU_RELEASE(s->source, wgpuTextureRelease);
        wgpuTextureAddRef(source);
        s->source = source;
        s->source_format = format;
        s->source_view = box_gpu_texture_level_view(source, format, 0, 1, 0);
        WGPUBindGroupEntry entries[2] = {
            { .binding = 3, .textureView = s->source_view },
            { .binding = 4, .textureView = s->mips[0] }
        };
        s->copy_group = wgpuDeviceCreateBindGroup(gpu->device, &(WGPUBindGroupDescriptor){
            .layout = tr->layouts[BOX_GPU_TRANSMISSION_COPY],
            .entryCount = 2,
            .entries = entries
        });
    }

    if (s->depth_source != depth) {
        BOX_GPU_RELEASE(s->depth_group, wgpuBindGroupRelease);
        BOX_GPU_RELEASE(s->depth_source, wgpuTextureViewRelease);
        wgpuTextureViewAddRef(depth);
        s->depth_source = depth;
        WGPUBindGroupEntry entries[2] = {
            { .binding = 5, .textureView = depth },
            { .binding = 6, .textureView = s->depth_view }
        };
        s->depth_group = wgpuDeviceCreateBindGroup(gpu->device, &(WGPUBindGroupDescriptor){
            .layout = tr->layouts[BOX_GPU_TRANSMISSION_DEPTH],
            .entryCount = 2,
            .entries = entries
        });
    }
}

/** Check whether a view draws a transmissive batch: its cull view lists one it does not skip
 * by its bounds.
 *
 * @param gpu The backend
 * @param packet The packet
 * @param slot Slot of the view in the view buffer
 * @return Whether it does
 */
static bool box_gpu_transmission_draws(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    int32_t slot)
{
    const box_gpu_cull_view_t *cv = box_gpu_cull_view(gpu, slot, -1);
    bool result = false;
    int32_t i;
    for (i = 0; cv && i < cv->draw_count && !result; i ++) {
        const box_gpu_cull_draw_t *d = ecs_vec_get_t(
            &gpu->cull->draws, box_gpu_cull_draw_t, cv->first_draw + i);
        result = !d->skip &&
            ecs_vec_get_t(&packet->batches, box_render_batch_t, d->batch)->transmissive;
    }

    return result;
}

/** Count the mips of a snapshot a roughness samples, so only those are rendered.
 *
 * @param s The snapshot
 * @param roughness Largest roughness of the transmissive draws
 * @return Mips from the first, at least 1 and at most the mips of the snapshot
 */
static uint32_t box_gpu_transmission_mips(
    const box_gpu_snapshot_t *s,
    float roughness)
{
    float top = (float)(s->mip_count - 1);
    float lod = ceilf(fmaxf(roughness, BOX_GPU_TRANSMISSION_MIN_ROUGHNESS) * top);
    uint32_t result = lod >= top ? s->mip_count : (uint32_t)lod + 1;

    return result < 1 ? 1 : result;
}

box_gpu_snapshot_t* box_gpu_transmission_begin(
    box_gpu_t *gpu,
    box_gpu_target_t *t,
    const box_render_packet_t *packet,
    int32_t slot,
    WGPUTexture source,
    WGPUTextureFormat format)
{
    box_gpu_transmission_t *tr = gpu->transmission;
    box_gpu_snapshot_t *result = NULL;
    uint32_t width = (uint32_t)(t->desc.render_width > 0 ? t->desc.render_width : 1);
    uint32_t height = (uint32_t)(t->desc.render_height > 0 ? t->desc.render_height : 1);
    if (!tr || !box_gpu_transmission_draws(gpu, packet, slot)) {
        goto done;
    }

    if (!source || !(wgpuTextureGetUsage(source) & WGPUTextureUsage_TextureBinding)) {
        if (!tr->unsampled) {
            ecs_err("the color target of a view with Transmission cannot be sampled, "
                "its transmissive shapes are not drawn");
            tr->unsampled = true;
        }

        goto done;
    }

    if (!box_gpu_transmission_pipelines(gpu)) {
        goto done;
    }

    result = t->snapshot;
    if (!result || result->width != width || result->height != height) {
        box_gpu_snapshot_free(result);
        result = t->snapshot = box_gpu_snapshot_new(gpu, width, height);
    }

    box_gpu_snapshot_sources(gpu, result, source, format, t->depth_view);
    result->mip_rendered = box_gpu_transmission_mips(result, packet->transmission_roughness);
done:
    return result;
}

WGPUTextureView box_gpu_transmission_view(
    box_gpu_t *gpu,
    const box_gpu_snapshot_t *s)
{
    return s ? s->view : gpu->transmission->white_view;
}

WGPUTextureView box_gpu_transmission_depth_view(
    box_gpu_t *gpu,
    const box_gpu_snapshot_t *s)
{
    return s ? s->depth_view : gpu->transmission->no_depth_view;
}

WGPUQuerySet box_gpu_transmission_queries(
    const box_gpu_snapshot_t *s)
{
    return s->queries;
}

WGPUTextureView box_gpu_transmission_glass(
    box_gpu_t *gpu,
    box_gpu_snapshot_t *s,
    WGPUCommandEncoder encoder,
    WGPUTexture depth,
    WGPUTextureView *attachment)
{
    if (!s->glass) {
        s->glass = wgpuDeviceCreateTexture(gpu->device, &(WGPUTextureDescriptor){
            .usage = WGPUTextureUsage_TextureBinding | WGPUTextureUsage_CopyDst |
                WGPUTextureUsage_RenderAttachment,
            .dimension = WGPUTextureDimension_2D,
            .size = { s->width, s->height, 1 },
            .format = BOX_GPU_DEPTH_FORMAT,
            .mipLevelCount = 1,
            .sampleCount = 1
        });
        s->glass_view = wgpuTextureCreateView(s->glass, NULL);
        s->glass_sample = box_gpu_depth_sample_view(s->glass);
    }

    box_gpu_encoder_copy_texture(encoder,
        &(WGPUTexelCopyTextureInfo){ .texture = depth, .aspect = WGPUTextureAspect_All },
        &(WGPUTexelCopyTextureInfo){ .texture = s->glass, .aspect = WGPUTextureAspect_All },
        &(WGPUExtent3D){ s->width, s->height, 1 });

    *attachment = s->glass_view;

    return s->glass_sample;
}

void box_gpu_transmission_record(
    box_gpu_t *gpu,
    box_gpu_snapshot_t *s,
    WGPUCommandEncoder encoder,
    int32_t index)
{
    box_gpu_transmission_t *tr = gpu->transmission;
    uint64_t offset = (uint64_t)index * BOX_GPU_TRANSMISSION_STRIDE;
    uint32_t i;
    box_gpu_encoder_resolve_queries(encoder, s->queries, (uint32_t)index, 1, s->samples,
        offset);
    WGPUComputePassEncoder pass = box_gpu_compute_pass(gpu, encoder, NULL, "transmission");
    box_gpu_compute_bind_pipeline(pass,
        box_gpu_compute_set_pipeline(&tr->set, BOX_GPU_TRANSMISSION_GATE));
    box_gpu_compute_bind_group(pass, 0, s->gate_groups[index], 0, NULL);
    box_gpu_compute_dispatch(pass, 1, 1, 1);
    box_gpu_compute_bind_pipeline(pass,
        box_gpu_compute_set_pipeline(&tr->set, BOX_GPU_TRANSMISSION_COPY));
    box_gpu_compute_bind_group(pass, 0, s->copy_group, 0, NULL);
    box_gpu_compute_dispatch_indirect(pass, s->args, 0);
    box_gpu_compute_bind_pipeline(pass,
        box_gpu_compute_set_pipeline(&tr->set, BOX_GPU_TRANSMISSION_DEPTH));
    box_gpu_compute_bind_group(pass, 0, s->depth_group, 0, NULL);
    box_gpu_compute_dispatch_indirect(pass, s->args, 3 * sizeof(uint32_t));
    if (s->mip_rendered > 1) {
        box_gpu_compute_bind_pipeline(pass,
            box_gpu_compute_set_pipeline(&tr->set, BOX_GPU_TRANSMISSION_DOWNSAMPLE));
    }

    for (i = 1; i < s->mip_rendered; i ++) {
        box_gpu_compute_bind_group(pass, 0, s->groups[i], 0, NULL);
        box_gpu_compute_dispatch_indirect(pass, s->args, 3 * sizeof(uint32_t) * (i + 1));
    }

    box_gpu_compute_pass_end(pass);
    gpu->pending.transmission_snapshots ++;
}

/** Rectangles of the draws since the last snapshot box_gpu_transmission_plan tests a
 * transmissive draw against; the last one grows to hold the draws past them */
#define BOX_GPU_TRANSMISSION_PLAN_RECTS (32)

/** Check whether two bounds in the image plane of a view overlap, touching ones too.
 *
 * @param a Minimum x and y, then maximum x and y
 * @param b Minimum x and y, then maximum x and y
 * @return Whether they overlap
 */
static bool box_gpu_transmission_overlaps(
    const float *a,
    const float *b)
{
    return a[0] <= b[2] && b[0] <= a[2] && a[1] <= b[3] && b[1] <= a[3];
}

/** Get the bounds of the image of a view in its image plane, the coordinates of
 * box_render_batch_t.screen, from the projection of its camera in a target.
 *
 * @param t The target
 * @param v The view
 * @param out Receives minimum x and y, then maximum x and y
 */
static void box_gpu_transmission_visible(
    const box_gpu_target_t *t,
    const box_render_view_t *v,
    float *out)
{
    mat4 proj;
    int32_t c;
    box_camera_projection(&v->camera_data,
        (float)t->desc.point_width, (float)t->desc.point_height, proj);
    for (c = 0; c < 2; c ++) {
        float offset = v->camera_data.ortho ? -proj[3][c] : proj[2][c];
        float a = (-1.0f + offset) / proj[c][c], b = (1.0f + offset) / proj[c][c];
        out[c] = glm_min(a, b);
        out[2 + c] = glm_max(a, b);
    }
}

/** Get the area of the part of a draw that a view shows, in its image plane.
 *
 * @param b The batch of the draw
 * @param visible Bounds of the image of the view (box_gpu_transmission_visible)
 * @return The area, that of the image for a draw without bounds
 */
static float box_gpu_transmission_area(
    const box_render_batch_t *b,
    const float *visible)
{
    const float *r = b->screened ? b->screen : visible;
    float w = glm_min(r[2], visible[2]) - glm_max(r[0], visible[0]);
    float h = glm_min(r[3], visible[3]) - glm_max(r[1], visible[1]);

    return w > 0 && h > 0 ? w * h : 0;
}

int32_t box_gpu_transmission_plan(
    box_gpu_t *gpu,
    const box_gpu_target_t *t,
    const box_render_packet_t *packet,
    const box_render_view_t *v,
    const box_gpu_cull_view_t *cv,
    int32_t *plan)
{
    float rects[BOX_GPU_TRANSMISSION_PLAN_RECTS][4], visible[4];
    float areas[BOX_GPU_TRANSMISSION_SNAPSHOTS];
    bool waters[BOX_GPU_TRANSMISSION_PLAN_RECTS];
    int32_t keep = BOX_GPU_TRANSMISSION_SNAPSHOTS - 1;
    int32_t i, j, rect_count = 0, first = -1, kept = 0, result = 0;
    bool everywhere = false, everywhere_water = false, particles = false;
    box_gpu_transmission_visible(t, v, visible);
    for (i = 0; cv && i < cv->draw_count; i ++) {
        const box_gpu_cull_draw_t *d = ecs_vec_get_t(
            &gpu->cull->draws, box_gpu_cull_draw_t, cv->first_draw + i);
        const box_render_batch_t *b = ecs_vec_get_t(
            &packet->batches, box_render_batch_t, d->batch);
        bool mesh = b->view == -1 && box_render_is_mesh(b->pipeline);
        if (!particles && !mesh && !b->atmosphere) {
            particles = true;
            everywhere = true;
        }

        if (b->transmissive) {
            bool stale = first < 0 || everywhere || (everywhere_water && !b->water);
            for (j = 0; !stale && j < rect_count; j ++) {
                if (b->water && waters[j]) {
                    continue;
                }

                stale = !b->screened || box_gpu_transmission_overlaps(b->screen, rects[j]);
            }

            if (stale && first < 0) {
                first = i;
            } else if (stale) {
                float area = box_gpu_transmission_area(b, visible);
                int32_t smallest = 0;
                for (j = 1; j < kept; j ++) {
                    if (areas[j] < areas[smallest]) {
                        smallest = j;
                    }
                }

                if (kept < keep) {
                    smallest = kept ++;
                } else if (area < areas[smallest]) {
                    smallest = -1;
                }

                if (smallest >= 0) {
                    for (j = smallest; j < kept - 1; j ++) {
                        plan[1 + j] = plan[2 + j];
                        areas[j] = areas[j + 1];
                    }

                    plan[kept] = i;
                    areas[kept - 1] = area;
                }
            }

            if (stale) {
                rect_count = 0;
                everywhere = false;
                everywhere_water = false;
            }
        }

        if (!b->screened) {
            everywhere = everywhere || !b->water;
            everywhere_water = everywhere_water || b->water;
        } else if (rect_count < BOX_GPU_TRANSMISSION_PLAN_RECTS) {
            ecs_os_memcpy_n(rects[rect_count], b->screen, float, 4);
            waters[rect_count] = b->water;
            rect_count ++;
        } else {
            float *r = rects[BOX_GPU_TRANSMISSION_PLAN_RECTS - 1];
            waters[BOX_GPU_TRANSMISSION_PLAN_RECTS - 1] =
                waters[BOX_GPU_TRANSMISSION_PLAN_RECTS - 1] && b->water;
            r[0] = glm_min(r[0], b->screen[0]);
            r[1] = glm_min(r[1], b->screen[1]);
            r[2] = glm_max(r[2], b->screen[2]);
            r[3] = glm_max(r[3], b->screen[3]);
        }
    }

    if (first >= 0) {
        plan[0] = first;
        result = 1 + kept;
    }

    return result;
}

#endif
