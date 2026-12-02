/**
 * @file render/gpu_inspect.c
 * @brief Readbacks of the webgpu backend that inspect its state from the main thread: the
 * shared preamble of every box_render_gpu_read_*, the blocking buffer and texture reads they
 * use, the read of a buffer and the stubs of the read API for builds without the webgpu
 * backend.
 */

#include "gpu.h"
#include "../app/load.h"
#include "render_test.h"
#include "environment.h"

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

/** Map a MapRead buffer, waiting for the map.
 *
 * @param gpu The backend
 * @param staging The buffer, its copies submitted
 * @param size Bytes to map from its start
 * @return The mapped bytes, until the buffer is unmapped; NULL when the map failed
 */
static const void* box_gpu_map_wait(
    box_gpu_t *gpu,
    WGPUBuffer staging,
    uint64_t size)
{
    box_gpu_read_t read = {0};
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

bool box_gpu_read_texture(
    box_gpu_t *gpu,
    WGPUTexture texture,
    uint32_t mip,
    WGPUOrigin3D origin,
    uint32_t width,
    uint32_t height,
    WGPUTextureFormat format,
    float *out)
{
    bool half = format == WGPUTextureFormat_RGBA16Float;
    uint32_t channels = format == WGPUTextureFormat_R32Float ? 1 : 4;
    uint32_t row = width * channels * (half ? 2u : 4u), x, y;
    uint32_t stride = (row + BOX_GPU_ROW_ALIGN - 1) / BOX_GPU_ROW_ALIGN * BOX_GPU_ROW_ALIGN;
    ecs_assert(half || format == WGPUTextureFormat_R32Float ||
        format == WGPUTextureFormat_RGBA32Float, ECS_INVALID_PARAMETER,
        "box_gpu_read_texture reads RGBA16Float, R32Float and RGBA32Float");
    WGPUBuffer staging = wgpuDeviceCreateBuffer(gpu->device, &(WGPUBufferDescriptor){
        .usage = WGPUBufferUsage_MapRead | WGPUBufferUsage_CopyDst,
        .size = (uint64_t)stride * height
    });
    WGPUCommandEncoder encoder = wgpuDeviceCreateCommandEncoder(gpu->device, NULL);
    box_gpu_encoder_copy_texture_to_buffer(encoder,
        &(WGPUTexelCopyTextureInfo){
            .texture = texture,
            .mipLevel = mip,
            .origin = origin,
            .aspect = WGPUTextureAspect_All
        },
        &(WGPUTexelCopyBufferInfo){
            .layout = { .bytesPerRow = stride, .rowsPerImage = height },
            .buffer = staging
        },
        &(WGPUExtent3D){ width, height, 1 });
    box_gpu_submit(gpu, encoder);
    const uint8_t *mapped = box_gpu_map_wait(gpu, staging, (uint64_t)stride * height);
    for (y = 0; mapped && y < height; y ++) {
        const void *line = mapped + (size_t)y * stride;
        float *dst = out + (size_t)y * width * channels;
        if (half) {
            for (x = 0; x < width * channels; x ++) {
                dst[x] = box_half_to_float(((const uint16_t*)line)[x]);
            }
        } else {
            ecs_os_memcpy(dst, line, (ecs_size_t)row);
        }
    }

    if (mapped) {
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

bool box_render_gpu_read_ripple_flow(
    ecs_world_t *world,
    ecs_entity_t water,
    box_render_ripples_read_t *info,
    float *out,
    int32_t count)
{
    (void)world;
    (void)water;
    (void)info;
    (void)out;
    (void)count;

    return false;
}

bool box_render_gpu_read_ripples(
    ecs_world_t *world,
    ecs_entity_t water,
    box_render_ripples_read_t *info,
    float *out,
    int32_t count)
{
    (void)world;
    (void)water;
    (void)info;
    (void)out;
    (void)count;

    return false;
}

bool box_render_gpu_read_ripple_foam(
    ecs_world_t *world,
    ecs_entity_t water,
    box_render_ripples_read_t *info,
    float *out,
    int32_t count)
{
    (void)world;
    (void)water;
    (void)info;
    (void)out;
    (void)count;

    return false;
}

bool box_render_gpu_read_planar(
    ecs_world_t *world,
    ecs_entity_t view,
    int32_t slot,
    int32_t *width,
    int32_t *height,
    float *out,
    int32_t count)
{
    (void)world;
    (void)view;
    (void)slot;
    (void)width;
    (void)height;
    (void)out;
    (void)count;

    return false;
}

bool box_render_gpu_read_spectrum(
    ecs_world_t *world,
    ecs_entity_t water,
    int32_t cascade,
    int32_t *resolution,
    float *out,
    int32_t count)
{
    (void)world;
    (void)water;
    (void)cascade;
    (void)resolution;
    (void)out;
    (void)count;

    return false;
}

bool box_render_gpu_spectrum_fft(
    ecs_world_t *world,
    int32_t resolution,
    const float *in,
    float *out)
{
    (void)world;
    (void)resolution;
    (void)in;
    (void)out;

    return false;
}

bool box_render_gpu_environment_state(
    ecs_world_t *world,
    uint32_t handle,
    box_render_environment_state_t *out)
{
    (void)world;
    (void)handle;
    ecs_os_memset_t(out, 0, box_render_environment_state_t);

    return false;
}

bool box_render_gpu_read_environment_sh(
    ecs_world_t *world,
    uint32_t handle,
    float out[BOX_RENDER_SH_COEFFICIENTS][4])
{
    (void)world;
    (void)handle;
    (void)out;

    return false;
}

bool box_render_gpu_read_environment(
    ecs_world_t *world,
    uint32_t handle,
    uint32_t face,
    float *out,
    int32_t count)
{
    (void)world;
    (void)handle;
    (void)face;
    (void)out;
    (void)count;

    return false;
}

bool box_render_gpu_read_reflection(
    ecs_world_t *world,
    uint32_t texture,
    uint32_t slot,
    uint32_t face,
    float *out,
    int32_t count)
{
    (void)world;
    (void)texture;
    (void)slot;
    (void)face;
    (void)out;
    (void)count;

    return false;
}

bool box_render_gpu_read_reflection_sh(
    ecs_world_t *world,
    uint32_t texture,
    uint32_t slot,
    float out[BOX_RENDER_SH_COEFFICIENTS][4])
{
    (void)world;
    (void)texture;
    (void)slot;
    (void)out;

    return false;
}

bool box_render_gpu_read_volume_sh(
    ecs_world_t *world,
    uint32_t volume,
    uint32_t buffer,
    uint32_t probe,
    float out[BOX_RENDER_SH_COEFFICIENTS][4])
{
    (void)world;
    (void)volume;
    (void)buffer;
    (void)probe;
    (void)out;

    return false;
}

#endif
