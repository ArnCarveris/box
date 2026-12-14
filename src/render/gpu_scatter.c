/**
 * @file render/gpu_scatter.c
 * @brief Scatter pass of the webgpu backend.
 *
 * A scatter copies the changed instances of a segment of the change buffer into their slots
 * of an instance page with the engine compute shader etc/shaders/scatter.wgsl, so a frame
 * only uploads the instances that changed.
 *
 * The extract sends one scatter per page with static changes, so a frame records one bind
 * group and one dispatch per such page. Until the module of the shader arrives, which in the
 * browser is after the frame that first sends it, the changes are written with the queue.
 */

#include "gpu.h"
#include "gpu_draw.h"
#include "render_test.h"

#ifdef BOX_RENDER_WGPU

/** Instances one workgroup of the scatter shader copies */
#define BOX_GPU_SCATTER_GROUP (64)

/** Largest workgroup count of one dispatch dimension */
#define BOX_GPU_SCATTER_GROUPS_MAX (65535)

/** Layouts and pipeline of the scatter pass */
typedef struct box_gpu_scatter_t {
    WGPUBindGroupLayout layout;     /**< Bind group layout of the scatter pass */
    WGPUPipelineLayout pipeline_layout; /**< Pipeline layout of the scatter pass */
    box_gpu_compute_set_t set;      /**< Scatter pipeline */
} box_gpu_scatter_t;

void box_gpu_scatter_init(
    box_gpu_t *gpu)
{
    WGPUBindGroupLayoutEntry entries[2] = {
        box_gpu_entry_readonly(0, WGPUShaderStage_Compute, 0),
        box_gpu_entry_storage(1, WGPUShaderStage_Compute)
    };
    WGPUBindGroupLayoutDescriptor layout = { .entryCount = 2, .entries = entries };
    gpu->scatter = ecs_os_calloc_t(box_gpu_scatter_t);
    gpu->scatter->layout = wgpuDeviceCreateBindGroupLayout(gpu->device, &layout);
    gpu->scatter->pipeline_layout = box_gpu_pipeline_layout1(gpu, gpu->scatter->layout);
}

void box_gpu_scatter_fini(
    box_gpu_t *gpu)
{
    box_gpu_scatter_t *s = gpu->scatter;
    if (!s) {
        goto done;
    }

    box_gpu_compute_set_release(&s->set);
    BOX_GPU_RELEASE(s->pipeline_layout, wgpuPipelineLayoutRelease);
    BOX_GPU_RELEASE(s->layout, wgpuBindGroupLayoutRelease);
    ecs_os_free(s);
    gpu->scatter = NULL;
done:
    return;
}

/** Get the scatter pipeline, created again when the scatter shader was recompiled; the
 * previous one stays until the new one exists.
 *
 * @param gpu The backend
 * @return The pipeline, NULL while the shader has no module or the first one is created
 */
static WGPUComputePipeline box_gpu_scatter_pipeline(
    box_gpu_t *gpu)
{
    box_gpu_compute_set_t *set = &gpu->scatter->set;
    box_gpu_compute_entry_t entry = { gpu->scatter->pipeline_layout, "main" };

    return box_gpu_compute_set_update(gpu, set, BOX_RENDER_SHADER_SCATTER, &entry, 1)
        ? box_gpu_compute_set_pipeline(set, 0) : NULL;
}

/** Record the dispatch of one scatter.
 *
 * @param gpu The backend
 * @param pass The compute pass
 * @param sc The scatter
 * @return Instances the dispatch copies, 0 when the scatter was skipped
 */
static uint32_t box_gpu_scatter_one(
    box_gpu_t *gpu,
    WGPUComputePassEncoder pass,
    const box_render_scatter_t *sc)
{
    uint32_t result = 0;
    box_gpu_buffer_t *src = ecs_map_get_deref(&gpu->buffers, box_gpu_buffer_t, sc->changes);
    box_gpu_buffer_t *dst = ecs_map_get_deref(&gpu->buffers, box_gpu_buffer_t, sc->buffer);
    uint32_t groups = (sc->count + BOX_GPU_SCATTER_GROUP - 1) / BOX_GPU_SCATTER_GROUP;
    if (!src || !dst || !sc->count || (uint64_t)sc->offset + sc->size > src->size ||
        groups > BOX_GPU_SCATTER_GROUPS_MAX)
    {
        ecs_err("scatter of %u instances into buffer %u is invalid", sc->count, sc->buffer);
        gpu->pending.errors ++;
        goto done;
    }

    WGPUBindGroupEntry entries[2] = {
        { .binding = 0, .buffer = src->buffer, .offset = sc->offset, .size = sc->size },
        { .binding = 1, .buffer = dst->buffer, .offset = 0, .size = dst->size }
    };
    WGPUBindGroupDescriptor desc = {
        .layout = gpu->scatter->layout,
        .entryCount = 2,
        .entries = entries
    };
    WGPUBindGroup group = wgpuDeviceCreateBindGroup(gpu->device, &desc);
    box_gpu_compute_bind_group(pass, 0, group, 0, NULL);
    box_gpu_compute_dispatch(pass, groups, 1, 1);
    wgpuBindGroupRelease(group);
    dst->version = ++ gpu->buffer_writes;
    gpu->pending.scatters ++;
    result = sc->count;
done:
    return result;
}

/** Write the changed instances of a scatter into their slots with the queue, for the frames
 * before the module of the scatter shader arrives.
 *
 * @param gpu The backend
 * @param packet The packet, whose upload of the change buffer holds the segment
 * @param sc The scatter
 * @return Instances written, 0 when the scatter was skipped
 */
static uint32_t box_gpu_scatter_write(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    const box_render_scatter_t *sc)
{
    uint32_t result = 0;
    const uint8_t *segment = NULL;
    box_gpu_buffer_t *dst = ecs_map_get_deref(&gpu->buffers, box_gpu_buffer_t, sc->buffer);
    int32_t i;
    for (i = ecs_vec_count(&packet->uploads) - 1; i >= 0 && !segment; i --) {
        const box_render_upload_t *u = ecs_vec_get_t(&packet->uploads, box_render_upload_t, i);
        if (u->buffer == sc->changes && sc->offset >= u->offset &&
            (uint64_t)sc->offset + sc->size <= (uint64_t)u->offset + u->size)
        {
            segment = (const uint8_t*)box_render_packet_data(packet, u->data) +
                (sc->offset - u->offset);
        }
    }

    uint32_t header[BOX_RENDER_SCATTER_HEADER] = {0};
    if (segment && sc->size >= sizeof(header)) {
        ecs_os_memcpy(header, segment, ECS_SIZEOF(header));
    }

    uint64_t bytes = (uint64_t)header[1] * sizeof(uint32_t);
    if (!dst || !segment || !header[1] || header[0] != sc->count ||
        sizeof(header) + (uint64_t)sc->count * (bytes + sizeof(uint32_t)) > sc->size)
    {
        ecs_err("scatter of %u instances into buffer %u is invalid", sc->count, sc->buffer);
        gpu->pending.errors ++;
        goto done;
    }

    const uint8_t *entry = segment + sizeof(header);
    uint32_t n;
    for (n = 0; n < sc->count; n ++, entry += sizeof(uint32_t) + bytes) {
        uint32_t slot;
        ecs_os_memcpy(&slot, entry, ECS_SIZEOF(uint32_t));
        if (((uint64_t)slot + 1) * bytes > dst->size) {
            ecs_err("scatter slot %u is outside buffer %u", slot, sc->buffer);
            gpu->pending.errors ++;
            continue;
        }

        box_gpu_queue_write_buffer(gpu->queue, dst->buffer, (uint64_t)slot * bytes,
            entry + sizeof(uint32_t), (size_t)bytes);
        result ++;
    }

    dst->version = ++ gpu->buffer_writes;
done:
    return result;
}

void box_gpu_scatter(
    box_gpu_t *gpu,
    const box_render_packet_t *packet)
{
    int32_t i, count = ecs_vec_count(&packet->scatters);
    uint32_t copied = 0;
    WGPUComputePipeline pipeline;
    if (!count) {
        goto done;
    }

    pipeline = box_gpu_scatter_pipeline(gpu);
    if (!pipeline) {
        for (i = 0; i < count; i ++) {
            copied += box_gpu_scatter_write(gpu, packet,
                ecs_vec_get_t(&packet->scatters, box_render_scatter_t, i));
        }

        goto done;
    }

    WGPUCommandEncoder encoder = box_gpu_frame_encoder(gpu);
    WGPUComputePassEncoder pass = box_gpu_compute_pass(gpu, encoder, NULL, "scatter");
    box_gpu_compute_bind_pipeline(pass, pipeline);
    for (i = 0; i < count; i ++) {
        copied += box_gpu_scatter_one(gpu, pass,
            ecs_vec_get_t(&packet->scatters, box_render_scatter_t, i));
    }

    box_gpu_compute_pass_end(pass);
done:
    gpu->pending.scattered += (int32_t)copied;

    return;
}

#endif
