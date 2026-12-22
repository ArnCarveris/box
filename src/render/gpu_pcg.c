/**
 * @file render/gpu_pcg.c
 * @brief GPU placement of the pcg.Area entities in the webgpu backend (pcg_place.wgsl): the
 * dispatches of each batch of jobs in one compute pass that samples its terrain, and the copy
 * of the counters and records of its jobs read back without waiting.
 */

#include "gpu.h"
#include "gpu_terrain.h"
#include "gpu_texture.h"
#include "packet_terrain.h"
#include "../pcg/place.h"

#ifdef BOX_RENDER_WGPU

/** Batches in flight at most */
#define BOX_GPU_PCG_SLOTS (3)

/** Bytes between the parameters of two dispatches, the offset alignment of a uniform buffer */
#define BOX_GPU_PCG_STRIDE (256u)

/** Words of the parameters of a dispatch, PcgPass of pcg_place.wgsl */
#define BOX_GPU_PCG_PASS_WORDS (8u)

/** The buffers of a batch in flight */
typedef struct box_gpu_pcg_slot_t {
    WGPUBuffer buffers[6];          /**< Parameters, inputs, entries, heads, records, gates */
    uint64_t sizes[6];              /**< Bytes of the buffers */
    box_gpu_readback_t readback;    /**< Copy of the records */
    uint64_t serial;                /**< Serial of its batch */
    bool busy;                      /**< Its batch is in flight */
} box_gpu_pcg_slot_t;

/** The GPU placement of the backend */
typedef struct box_gpu_pcg_t {
    WGPUBindGroupLayout layout;     /**< Layout of the bindings of a batch */
    WGPUPipelineLayout pipeline_layout; /**< The terrain, then the bindings of a batch */
    box_gpu_compute_set_t pipelines; /**< The pipeline of pcg_place.wgsl */
    box_gpu_pcg_slot_t slots[BOX_GPU_PCG_SLOTS]; /**< Batches in flight */
    ecs_vec_t results;              /**< box_render_pcg_result_t read back, under gpu->lock */
} box_gpu_pcg_t;

/** Create the GPU placement of a backend.
 *
 * @param gpu The backend
 * @return The placement, NULL before the terrain state exists
 */
static box_gpu_pcg_t* box_gpu_pcg_get(
    box_gpu_t *gpu)
{
    box_gpu_pcg_t *s = gpu->pcg;
    if (s || !gpu->terrain || !gpu->terrain->sample_layout) {
        goto done;
    }

    s = gpu->pcg = ecs_os_calloc_t(box_gpu_pcg_t);
    ecs_vec_init_t(NULL, &s->results, box_render_pcg_result_t, 0);
    WGPUBindGroupLayoutEntry entries[6] = {
        box_gpu_entry_dynamic(0, WGPUShaderStage_Compute, BOX_GPU_PCG_PASS_WORDS * 4u),
        box_gpu_entry_readonly(1, WGPUShaderStage_Compute, 0),
        box_gpu_entry_storage(2, WGPUShaderStage_Compute),
        box_gpu_entry_storage(3, WGPUShaderStage_Compute),
        box_gpu_entry_storage(4, WGPUShaderStage_Compute),
        box_gpu_entry_readonly(5, WGPUShaderStage_Compute, 0)
    };
    s->layout = wgpuDeviceCreateBindGroupLayout(gpu->device, &(WGPUBindGroupLayoutDescriptor){
        .label = { .data = "pcg", .length = WGPU_STRLEN },
        .entryCount = 6,
        .entries = entries
    });
    WGPUBindGroupLayout layouts[2] = { gpu->terrain->sample_layout, s->layout };
    s->pipeline_layout = wgpuDeviceCreatePipelineLayout(gpu->device,
        &(WGPUPipelineLayoutDescriptor){
            .bindGroupLayoutCount = 2,
            .bindGroupLayouts = layouts
        });

done:
    return s;
}

/** Make a buffer of a slot hold at least a number of bytes.
 *
 * @param gpu The backend
 * @param slot The slot
 * @param i Index of the buffer
 * @param size Bytes it must hold
 * @param usage Usage of the buffer
 */
static void box_gpu_pcg_reserve(
    box_gpu_t *gpu,
    box_gpu_pcg_slot_t *slot,
    int32_t i,
    uint64_t size,
    WGPUBufferUsage usage)
{
    uint64_t want = size > 256 ? size : 256;
    if (slot->buffers[i] && slot->sizes[i] >= want) {
        goto done;
    }

    uint64_t n = slot->sizes[i] ? slot->sizes[i] : 4096;
    while (n < want) {
        n *= 2;
    }

    BOX_GPU_RELEASE(slot->buffers[i], wgpuBufferRelease);
    slot->buffers[i] = wgpuDeviceCreateBuffer(gpu->device, &(WGPUBufferDescriptor){
        .label = { .data = "pcg", .length = WGPU_STRLEN },
        .usage = usage,
        .size = n
    });
    slot->sizes[i] = n;
done:
    return;
}

/** Add the result of a batch for the main thread.
 *
 * @param gpu The backend
 * @param s The placement
 * @param serial Serial of the batch
 * @param words Counters and records, NULL when it did not run
 * @param count Words
 */
static void box_gpu_pcg_result(
    box_gpu_t *gpu,
    box_gpu_pcg_t *s,
    uint64_t serial,
    const uint32_t *words,
    uint32_t count)
{
    uint32_t *copy = NULL;
    if (words && count) {
        copy = ecs_os_malloc_n(uint32_t, (int32_t)count);
        ecs_os_memcpy_n(copy, words, uint32_t, (int32_t)count);
    }

    ecs_os_mutex_lock(gpu->lock);
    *ecs_vec_append_t(NULL, &s->results, box_render_pcg_result_t) = (box_render_pcg_result_t){
        .serial = serial, .words = copy, .count = copy ? count : 0 };
    ecs_os_mutex_unlock(gpu->lock);
}

/** Take the records of the batches whose copies mapped.
 *
 * @param gpu The backend
 * @param s The placement
 */
static void box_gpu_pcg_poll(
    box_gpu_t *gpu,
    box_gpu_pcg_t *s)
{
    int32_t i;
    for (i = 0; i < BOX_GPU_PCG_SLOTS; i ++) {
        box_gpu_pcg_slot_t *slot = &s->slots[i];
        if (!slot->busy) {
            continue;
        }

        const uint32_t *words = box_gpu_readback_poll(gpu, &slot->readback);
        if (words) {
            box_gpu_pcg_result(gpu, s, slot->serial, words,
                (uint32_t)(slot->readback.used / sizeof(uint32_t)));
            box_gpu_readback_free(&slot->readback);
            gpu->pending.pcg_reads ++;
            slot->busy = false;
        } else if (slot->readback.state == BOX_GPU_READBACK_FREE ||
            slot->readback.state == BOX_GPU_READBACK_FAILED)
        {
            box_gpu_pcg_result(gpu, s, slot->serial, NULL, 0);
            slot->readback.state = BOX_GPU_READBACK_FREE;
            slot->busy = false;
        }
    }
}

/** Copy the gates of the anchors of a batch into its buffer of gates: the center texel of each
 * gate texture, zero for an anchor whose texture the backend does not have.
 *
 * @param gpu The backend
 * @param encoder The encoder of the batch
 * @param buffer The buffer of gates, a vec4 per anchor
 * @param handles Texture handles of the anchors
 * @param count Anchors
 */
static void box_gpu_pcg_anchors(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    WGPUBuffer buffer,
    const uint32_t *handles,
    uint32_t count)
{
    float zero[4] = {0};
    uint32_t i;
    for (i = 0; i < count; i ++) {
        box_gpu_texture_t *t = box_gpu_texture_get(gpu, handles[i]);
        if (!t || t->format != WGPUTextureFormat_RGBA32Float || !t->width || !t->height) {
            box_gpu_queue_write_buffer(gpu->queue, buffer, (uint64_t)i * 16u, zero, 16);
            continue;
        }

        box_gpu_encoder_copy_texture_to_buffer(encoder,
            &(WGPUTexelCopyTextureInfo){
                .texture = t->texture,
                .origin = { (t->width - 1u) / 2u, (t->height - 1u) / 2u, t->layer },
                .aspect = WGPUTextureAspect_All
            },
            &(WGPUTexelCopyBufferInfo){
                .layout = { .offset = (uint64_t)i * 16u, .bytesPerRow = 256u,
                    .rowsPerImage = 1u },
                .buffer = buffer
            },
            &(WGPUExtent3D){ 1, 1, 1 });
    }
}

/** Record the dispatches of a batch, the copy of its records and submit them.
 *
 * @param gpu The backend
 * @param s The placement
 * @param slot A free slot
 * @param packet The packet
 * @param b The batch
 * @param sampled The bind group of its terrain
 */
static void box_gpu_pcg_batch(
    box_gpu_t *gpu,
    box_gpu_pcg_t *s,
    box_gpu_pcg_slot_t *slot,
    const box_render_packet_t *packet,
    const box_render_pcg_batch_t *b,
    WGPUBindGroup sampled)
{
    const uint32_t *passes = box_render_packet_data(packet, b->passes);
    const uint32_t *inputs = box_render_packet_data(packet, b->inputs);
    const uint32_t *anchors = b->anchor_count ? box_render_packet_data(packet, b->anchors) : NULL;
    uint64_t sizes[6] = {
        (uint64_t)b->pass_count * BOX_GPU_PCG_STRIDE,
        (uint64_t)b->input_words * 4u,
        (uint64_t)b->entry_words * 4u,
        (uint64_t)b->jobs * BOX_PCG_HEAD_WORDS * 4u,
        (uint64_t)b->record_words * 4u,
        (uint64_t)(b->anchor_count ? b->anchor_count : 1u) * 16u
    };
    WGPUBufferUsage usages[6] = {
        WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst,
        WGPUBufferUsage_Storage | WGPUBufferUsage_CopyDst,
        WGPUBufferUsage_Storage,
        WGPUBufferUsage_Storage,
        WGPUBufferUsage_Storage | WGPUBufferUsage_CopySrc,
        WGPUBufferUsage_Storage | WGPUBufferUsage_CopyDst
    };
    uint32_t i;
    for (i = 0; i < 6; i ++) {
        box_gpu_pcg_reserve(gpu, slot, (int32_t)i, sizes[i], usages[i]);
    }

    uint8_t *params = ecs_os_calloc((ecs_size_t)sizes[0]);
    for (i = 0; i < b->pass_count; i ++) {
        ecs_os_memcpy(&params[i * BOX_GPU_PCG_STRIDE], &passes[i * BOX_GPU_PCG_PASS_WORDS],
            (ecs_size_t)(BOX_GPU_PCG_PASS_WORDS * sizeof(uint32_t)));
    }

    box_gpu_queue_write_buffer(gpu->queue, slot->buffers[0], 0, params, (size_t)sizes[0]);
    box_gpu_queue_write_buffer(gpu->queue, slot->buffers[1], 0, inputs, (size_t)sizes[1]);
    ecs_os_free(params);
    WGPUBindGroupEntry entries[6];
    for (i = 0; i < 6; i ++) {
        entries[i] = (WGPUBindGroupEntry){ .binding = i, .buffer = slot->buffers[i],
            .size = i ? (sizes[i] > 4 ? sizes[i] : 4) : BOX_GPU_PCG_PASS_WORDS * 4u };
    }

    WGPUBindGroup group = wgpuDeviceCreateBindGroup(gpu->device, &(WGPUBindGroupDescriptor){
        .label = { .data = "pcg", .length = WGPU_STRLEN },
        .layout = s->layout,
        .entryCount = 6,
        .entries = entries
    });
    WGPUCommandEncoder encoder = wgpuDeviceCreateCommandEncoder(gpu->device, NULL);
    box_gpu_pcg_anchors(gpu, encoder, slot->buffers[5], anchors, b->anchor_count);
    box_gpu_profile_sum(gpu, &gpu->pending.pcg_ns, &gpu->pending.pcg_timed);
    WGPUComputePassEncoder pass = box_gpu_compute_pass(gpu, encoder, NULL, "pcg");
    wgpuComputePassEncoderSetBindGroup(pass, 0, sampled, 0, NULL);
    for (i = 0; i < b->pass_count; i ++) {
        const uint32_t *w = &passes[i * BOX_GPU_PCG_PASS_WORDS];
        uint32_t offset = i * BOX_GPU_PCG_STRIDE, groups = (w[4] + 63u) / 64u;
        uint32_t gx = w[5] / 64u, gy = gx ? (groups + gx - 1u) / gx : 0;
        if (!groups || !gx) {
            continue;
        }

        wgpuComputePassEncoderSetPipeline(pass,
            box_gpu_compute_set_pipeline(&s->pipelines, (int32_t)w[0]));
        wgpuComputePassEncoderSetBindGroup(pass, 1, group, 1, &offset);
        box_gpu_compute_dispatch(pass, gx, gy, 1);
        gpu->pending.pcg_dispatches ++;
    }

    box_gpu_compute_pass_end(pass);
    slot->readback.purpose = BOX_RENDER_MAP_PLACEMENT;
    box_gpu_readback_reserve(gpu, &slot->readback, sizes[4]);
    box_gpu_encoder_copy_buffer(encoder, slot->buffers[4], 0, slot->readback.buffer, 0,
        sizes[4]);
    box_gpu_submit(gpu, encoder);
    box_gpu_readback_copied(&slot->readback, sizes[4], packet->frame);
    wgpuBindGroupRelease(group);
    slot->serial = b->serial;
    slot->busy = true;
    gpu->pending.pcg_batches ++;
    gpu->pending.pcg_jobs += b->jobs;
}

void box_gpu_pcg_run(
    box_gpu_t *gpu,
    const box_render_packet_t *packet)
{
    int32_t i, k, count = ecs_vec_count(&packet->pcg_batches);
    box_gpu_pcg_t *s = gpu->pcg ? gpu->pcg : count ? box_gpu_pcg_get(gpu) : NULL;
    if (!s) {
        goto done;
    }

    box_gpu_pcg_poll(gpu, s);
    box_gpu_compute_entry_t entries[] = {
        [BOX_PCG_PASS_PREPARE] = { s->pipeline_layout, "cs_prepare" },
        [BOX_PCG_PASS_IMPORT] = { s->pipeline_layout, "cs_import" },
        [BOX_PCG_PASS_PRE] = { s->pipeline_layout, "cs_pre" },
        [BOX_PCG_PASS_WALK] = { s->pipeline_layout, "cs_walk" },
        [BOX_PCG_PASS_FIXED] = { s->pipeline_layout, "cs_fixed" }
    };
    bool ready = count && box_gpu_compute_set_update(gpu, &s->pipelines,
        BOX_RENDER_SHADER_PCG_PLACE, entries, ECS_SIZEOF(entries) / ECS_SIZEOF(entries[0]));
    const box_render_pcg_batch_t *b = ecs_vec_first_t(&packet->pcg_batches,
        box_render_pcg_batch_t);
    for (i = 0; i < count; i ++) {
        WGPUBindGroup sampled = ready ? box_gpu_terrain_sample_group(gpu, b[i].terrain) : NULL;
        box_gpu_pcg_slot_t *slot = NULL;
        for (k = 0; k < BOX_GPU_PCG_SLOTS && !slot; k ++) {
            slot = !s->slots[k].busy && s->slots[k].readback.state == BOX_GPU_READBACK_FREE ?
                &s->slots[k] : NULL;
        }

        if (!sampled || !slot || !b[i].jobs || !b[i].record_words) {
            box_gpu_pcg_result(gpu, s, b[i].serial, NULL, 0);
            continue;
        }

        box_gpu_pcg_batch(gpu, s, slot, packet, &b[i], sampled);
    }

done:
    return;
}

void box_gpu_pcg_fini(
    box_gpu_t *gpu)
{
    box_gpu_pcg_t *s = gpu->pcg;
    int32_t i, k;
    if (!s) {
        goto done;
    }

    for (i = 0; i < BOX_GPU_PCG_SLOTS; i ++) {
        for (k = 0; k < 6; k ++) {
            BOX_GPU_RELEASE(s->slots[i].buffers[k], wgpuBufferRelease);
        }

        box_gpu_readback_fini(&s->slots[i].readback);
    }

    box_render_pcg_result_t *r = ecs_vec_first_t(&s->results, box_render_pcg_result_t);
    for (i = 0; i < ecs_vec_count(&s->results); i ++) {
        ecs_os_free(r[i].words);
    }

    ecs_vec_fini_t(NULL, &s->results, box_render_pcg_result_t);
    box_gpu_compute_set_release(&s->pipelines);
    BOX_GPU_RELEASE(s->pipeline_layout, wgpuPipelineLayoutRelease);
    BOX_GPU_RELEASE(s->layout, wgpuBindGroupLayoutRelease);
    ecs_os_free(s);
    gpu->pcg = NULL;
done:
    return;
}

bool box_render_gpu_pcg_results(
    ecs_world_t *world,
    ecs_vec_t *out)
{
    box_gpu_t *gpu = box_render_gpu(world);
    bool result = gpu != NULL;
    int32_t count;
    if (!result) {
        goto done;
    }

    ecs_os_mutex_lock(gpu->lock);
    box_gpu_pcg_t *s = gpu->pcg;
    count = s ? ecs_vec_count(&s->results) : 0;
    if (count) {
        ecs_os_memcpy_n(ecs_vec_grow_t(NULL, out, box_render_pcg_result_t, count),
            ecs_vec_first(&s->results), box_render_pcg_result_t, count);
        ecs_vec_clear(&s->results);
    }

    ecs_os_mutex_unlock(gpu->lock);
done:
    return result;
}

#else

bool box_render_gpu_pcg_results(
    ecs_world_t *world,
    ecs_vec_t *out)
{
    (void)world;
    (void)out;

    return false;
}

#endif
