/**
 * @file render/gpu_inspect.c
 * @brief Readbacks of the webgpu backend that inspect its state from the main thread: the
 * shared preamble of every readback, the blocking buffer read and map they use, the read of a
 * buffer and its stub for builds without the webgpu backend.
 */

#include "gpu.h"
#include "../app/load.h"

#ifdef BOX_RENDER_WGPU

/** Outcome of mapping a readback buffer */
typedef struct box_gpu_read_t {
    bool done;                  /**< The map callback ran */
    WGPUMapAsyncStatus status;  /**< Status the callback reported */
} box_gpu_read_t;

box_gpu_t* box_gpu_inspect(
    ecs_world_t *world,
    const char *fn)
{
    box_render_gpu_device_t device;
    box_gpu_t *result = NULL;
    if (!box_render_gpu_device(world, &device) || !device.ready) {
        goto done;
    }

    result = box_render_gpu(world);
    bool renders = ecs_os_thread_self() == result->thread;
    ecs_assert(renders, ECS_INVALID_OPERATION,
        "%s needs RenderSettings.main_thread and box_render_sync", fn);
    (void)fn;
    result = renders ? result : NULL;
done:
    return result;
}

/** Record the outcome of a map request.
 *
 * @param status Outcome of the request
 * @param message Error text
 * @param userdata1 The box_gpu_read_t to fill
 * @param userdata2 Unused
 */
static void box_gpu_on_read(
    WGPUMapAsyncStatus status,
    WGPUStringView message,
    void *userdata1,
    void *userdata2)
{
    box_gpu_read_t *read = userdata1;
    (void)message;
    (void)userdata2;
    read->status = status;
    read->done = true;
}

const void* box_gpu_map_wait(
    box_gpu_t *gpu,
    WGPUBuffer staging,
    uint64_t size)
{
    box_gpu_read_t read = {0};
    gpu->pending.maps[BOX_RENDER_MAP_INSPECT] ++;
    wgpuBufferMapAsync(staging, WGPUMapMode_Read, 0, (size_t)size, (WGPUBufferMapCallbackInfo){
        .mode = WGPUCallbackMode_AllowSpontaneous,
        .callback = box_gpu_on_read,
        .userdata1 = &read
    });
    int32_t prev = box_load_wait();
    while (!read.done) {
        wgpuDevicePoll(gpu->device, true, NULL);
    }

    box_load_resume(prev);

    return read.status == WGPUMapAsyncStatus_Success
        ? wgpuBufferGetConstMappedRange(staging, 0, (size_t)size) : NULL;
}

bool box_gpu_read(
    box_gpu_t *gpu,
    WGPUBuffer buffer,
    uint32_t offset,
    uint32_t size,
    void *out)
{
    WGPUBuffer staging = wgpuDeviceCreateBuffer(gpu->device, &(WGPUBufferDescriptor){
        .usage = WGPUBufferUsage_MapRead | WGPUBufferUsage_CopyDst,
        .size = size
    });
    WGPUCommandEncoder encoder = wgpuDeviceCreateCommandEncoder(gpu->device, NULL);
    box_gpu_encoder_copy_buffer(encoder, buffer, offset, staging, 0, size);
    box_gpu_submit(gpu, encoder);
    const void *mapped = box_gpu_map_wait(gpu, staging, size);
    if (mapped) {
        ecs_os_memcpy(out, mapped, (ecs_size_t)size);
        wgpuBufferUnmap(staging);
    }

    wgpuBufferRelease(staging);

    return mapped != NULL;
}

bool box_render_gpu_read_buffer(
    ecs_world_t *world,
    uint32_t handle,
    uint32_t offset,
    uint32_t size,
    void *out)
{
    bool result = false;
    box_gpu_t *gpu = box_gpu_inspect(world, "box_render_gpu_read_buffer");
    if (!gpu || !size || (offset | size) & 3) {
        goto done;
    }

    box_gpu_buffer_t *b = ecs_map_get_deref(&gpu->buffers, box_gpu_buffer_t, handle);
    if (!b || (uint64_t)offset + size > b->size) {
        goto done;
    }

    result = box_gpu_read(gpu, b->buffer, offset, size, out);
done:
    return result;
}

#else

bool box_render_gpu_read_buffer(
    ecs_world_t *world,
    uint32_t handle,
    uint32_t offset,
    uint32_t size,
    void *out)
{
    (void)world;
    (void)handle;
    (void)offset;
    (void)size;
    (void)out;

    return false;
}

#endif
