/**
 * @file render/gpu_compose.c
 * @brief Compose pass of the webgpu backend.
 *
 * The slots of a mover page hold their transforms relative to their movers. Every frame the
 * engine compute shader etc/shaders/compose.wgsl multiplies them with the mover table into a
 * buffer of world transforms, which every pass binds in place of the transform stream.
 *
 * The frame records of the slots that move with their mover are placed the same way, so a
 * moving mover uploads one transform and not one per slot. A page none of whose inputs changed
 * since its last compose is not composed again.
 */

#include "gpu.h"
#include "gpu_draw.h"

#ifdef BOX_RENDER_WGPU

/** Slots one workgroup of the compose shader places */
#define BOX_GPU_COMPOSE_GROUP (64)

/** Largest workgroup count of one dispatch dimension */
#define BOX_GPU_COMPOSE_GROUPS_MAX (65535)

/** Layouts, pipeline and sink of the compose pass */
typedef struct box_gpu_compose_t {
    WGPUBindGroupLayout layout;     /**< Bind group layout of the compose pass */
    WGPUPipelineLayout pipeline_layout; /**< Pipeline layout of the compose pass */
    box_gpu_compute_set_t set;      /**< Compose pipeline */
    WGPUBuffer sink;                /**< One writable record, the frame output of the compose of
                                     *   a mover page without the frame stream */
} box_gpu_compose_t;

/** Create a storage buffer the compose pass writes.
 *
 * @param gpu The backend
 * @param size Bytes of the buffer
 * @return The buffer
 */
static WGPUBuffer box_gpu_compose_buffer(
    box_gpu_t *gpu,
    uint64_t size)
{
    return wgpuDeviceCreateBuffer(gpu->device, &(WGPUBufferDescriptor){
        .usage = WGPUBufferUsage_Storage,
        .size = size
    });
}

void box_gpu_compose_init(
    box_gpu_t *gpu)
{
    WGPUBufferBindingType types[6] = {
        WGPUBufferBindingType_ReadOnlyStorage, WGPUBufferBindingType_ReadOnlyStorage,
        WGPUBufferBindingType_ReadOnlyStorage, WGPUBufferBindingType_Storage,
        WGPUBufferBindingType_ReadOnlyStorage, WGPUBufferBindingType_Storage
    };
    WGPUBindGroupLayoutEntry entries[6];
    int32_t i;
    for (i = 0; i < 6; i ++) {
        entries[i] = (WGPUBindGroupLayoutEntry){
            .binding = (uint32_t)i,
            .visibility = WGPUShaderStage_Compute,
            .buffer = { .type = types[i] }
        };
    }

    gpu->compose = ecs_os_calloc_t(box_gpu_compose_t);
    gpu->compose->layout = box_gpu_bind_layout_create(gpu,
        &(WGPUBindGroupLayoutDescriptor){ .entryCount = 6, .entries = entries });
    gpu->compose->pipeline_layout = box_gpu_pipeline_layout1(gpu, gpu->compose->layout);
    gpu->compose->sink = box_gpu_compose_buffer(gpu, sizeof(box_render_transform_t));
}

void box_gpu_compose_fini(
    box_gpu_t *gpu)
{
    box_gpu_compose_t *c = gpu->compose;
    if (!c) {
        goto done;
    }

    box_gpu_compute_set_release(&c->set);
    BOX_GPU_RELEASE(c->pipeline_layout, wgpuPipelineLayoutRelease);
    BOX_GPU_RELEASE(c->layout, wgpuBindGroupLayoutRelease);
    BOX_GPU_RELEASE(c->sink, wgpuBufferRelease);
    ecs_os_free(c);
    gpu->compose = NULL;
done:
    return;
}

/** Get the compose pipeline, created again when the compose shader was recompiled; the previous
 * one stays until the new one exists.
 *
 * @param gpu The backend
 * @return The pipeline, NULL while the shader has no module or the first one is created
 */
static WGPUComputePipeline box_gpu_compose_pipeline(
    box_gpu_t *gpu)
{
    box_gpu_compute_set_t *set = &gpu->compose->set;
    box_gpu_compute_entry_t entry = { gpu->compose->pipeline_layout, "main" };

    return box_gpu_compute_set_update(gpu, set, BOX_RENDER_SHADER_COMPOSE, &entry, 1)
        ? box_gpu_compute_set_pipeline(set, 0) : NULL;
}

/** Make the buffer of the world records of a stream of a mover page, the size of the stream.
 *
 * @param gpu The backend
 * @param stream The stream
 * @param page The transform stream of the page, whose bind groups bind the world records
 */
static void box_gpu_compose_target(
    box_gpu_t *gpu,
    box_gpu_buffer_t *stream,
    box_gpu_buffer_t *page)
{
    if (stream->composed) {
        goto done;
    }

    stream->composed = box_gpu_compose_buffer(gpu, stream->size);
    box_gpu_instance_groups_release(page);
done:
    return;
}

/** Hash the versions of what a compose reads and the buffers it writes: a compose whose hash is
 * the one of the last compose of its page writes what the buffers hold.
 *
 * @param movers The mover table
 * @param locals The transform stream of the page
 * @param ids The mover stream of the page
 * @param frames The frame stream of the page, NULL for none
 * @param count Slots placed
 * @return The hash
 */
static uint64_t box_gpu_compose_key(
    const box_gpu_buffer_t *movers,
    const box_gpu_buffer_t *locals,
    const box_gpu_buffer_t *ids,
    const box_gpu_buffer_t *frames,
    uint32_t count)
{
    uint64_t key[7] = {
        movers->version, locals->version, ids->version, frames ? frames->version : 0, count,
        (uint64_t)(uintptr_t)locals->composed, frames ? (uint64_t)(uintptr_t)frames->composed : 0
    };

    return box_hash_bytes(BOX_HASH_SEED, key, ECS_SIZEOF(key));
}

/** Record the dispatch of one compose, unless the buffers it writes hold what it writes. Opens
 * the compose pass for the first dispatch.
 *
 * @param gpu The backend
 * @param pass The compute pass, NULL until it is opened
 * @param movers The mover table
 * @param c The compose
 */
static void box_gpu_compose_one(
    box_gpu_t *gpu,
    WGPUComputePassEncoder *pass,
    const box_gpu_buffer_t *movers,
    const box_render_compose_t *c)
{
    uint32_t kind = box_render_page_kind(c->page);
    box_gpu_buffer_t *locals = ecs_map_get_deref(&gpu->buffers, box_gpu_buffer_t, c->page);
    box_gpu_buffer_t *ids = ecs_map_get_deref(&gpu->buffers, box_gpu_buffer_t,
        c->page + BOX_RENDER_STREAM_MOVER);
    box_gpu_buffer_t *frames = (kind & BOX_RENDER_PAGE_FRAME) ? ecs_map_get_deref(
        &gpu->buffers, box_gpu_buffer_t, c->page + BOX_RENDER_STREAM_FRAME) : NULL;
    uint32_t groups = (c->count + BOX_GPU_COMPOSE_GROUP - 1) / BOX_GPU_COMPOSE_GROUP;
    if (!(kind & BOX_RENDER_PAGE_MOVER) || !locals || !ids || !c->count ||
        ((kind & BOX_RENDER_PAGE_FRAME) && !frames) || groups > BOX_GPU_COMPOSE_GROUPS_MAX)
    {
        ecs_err("compose of %u slots of page %u is invalid", c->count, c->page);
        gpu->pending.errors ++;
        goto done;
    }

    box_gpu_compose_target(gpu, locals, locals);
    if (frames) {
        box_gpu_compose_target(gpu, frames, locals);
    }

    uint64_t key = box_gpu_compose_key(movers, locals, ids, frames, c->count);
    if (key == locals->compose_key) {
        goto done;
    }

    WGPUBindGroupEntry entries[6] = {
        { .binding = 0, .buffer = movers->buffer, .size = movers->size },
        { .binding = 1, .buffer = ids->buffer, .size = ids->size },
        { .binding = 2, .buffer = locals->buffer, .size = locals->size },
        { .binding = 3, .buffer = locals->composed, .size = locals->size },
        {
            .binding = 4,
            .buffer = frames ? frames->buffer : gpu->no_frames,
            .size = frames ? frames->size : sizeof(box_render_transform_t)
        },
        {
            .binding = 5,
            .buffer = frames ? frames->composed : gpu->compose->sink,
            .size = frames ? frames->size : sizeof(box_render_transform_t)
        }
    };
    WGPUBindGroup group = box_gpu_group_get(gpu, &locals->compose_group, gpu->compose->layout,
        entries, 6);
    if (!*pass) {
        *pass = box_gpu_compute_pass(gpu, box_gpu_frame_encoder(gpu), NULL, "compose");
        box_gpu_compute_bind_pipeline(*pass, box_gpu_compose_pipeline(gpu));
    }

    locals->compose_key = key;
    box_gpu_compute_bind_group(*pass, 0, group, 0, NULL);
    box_gpu_compute_dispatch(*pass, groups, 1, 1);
done:
    return;
}

void box_gpu_compose(
    box_gpu_t *gpu,
    const box_render_packet_t *packet)
{
    int32_t i, count = ecs_vec_count(&packet->composes);
    const box_gpu_buffer_t *movers = ecs_map_get_deref(
        &gpu->buffers, box_gpu_buffer_t, BOX_RENDER_BUFFER_MOVERS);
    WGPUComputePassEncoder pass = NULL;
    if (!count || !movers || !box_gpu_compose_pipeline(gpu)) {
        goto done;
    }

    for (i = 0; i < count; i ++) {
        box_gpu_compose_one(gpu, &pass, movers,
            ecs_vec_get_t(&packet->composes, box_render_compose_t, i));
    }

    if (pass) {
        box_gpu_compute_pass_end(pass);
    }

done:
    return;
}

#endif
