/**
 * @file render/capture.c
 * @brief Captures of a target: a copy into a readback buffer that a writer thread encodes as PNG.
 */

#include "gpu.h"
#include "../app/load.h"

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_write.h>

#ifdef BOX_RENDER_WGPU

#include <stdio.h>
#include <string.h>
#include "../posix.h"

/** Captures the writer holds, queued or being written, before a map waits for room */
#define BOX_GPU_CAPTURE_WRITES (4)

/** A capture on its way from the GPU to its PNG file */
struct box_gpu_capture_t {
    box_gpu_t *gpu;                 /**< The backend, NULL once the backend abandoned it */
    uint32_t target;                /**< Handle of the target the buffer returns to */
    WGPUBuffer buffer;              /**< Buffer the image is copied into, NULL once read */
    uint64_t size;                  /**< Bytes of the buffer */
    uint32_t width;                 /**< Width of the copied image */
    uint32_t height;                /**< Height of the copied image */
    uint32_t stride;                /**< Bytes per row of the copied image */
    bool bgra;                      /**< The pixels are in BGRA order */
    char *path;                     /**< File the PNG is written to */
    uint8_t *pixels;                /**< The image read from the buffer, for the writer */
    box_gpu_capture_t *next;        /**< Next capture queued for the writer */
};

/** Thread that encodes the images of the captures as PNG files, so the thread that renders
 * does not wait for them. Its fields are guarded by the lock of the backend. */
struct box_gpu_capture_writer_t {
    box_gpu_t *gpu;                 /**< The backend */
    ecs_os_thread_t thread;         /**< The thread */
    ecs_os_cond_t wake;             /**< Signalled when a capture is queued or the thread stops */
    ecs_os_cond_t written;          /**< Signalled when a capture was written */
    box_gpu_capture_t *head;        /**< Oldest queued capture */
    box_gpu_capture_t *tail;        /**< Newest queued capture */
    int32_t writing;                /**< Captures queued or being written */
    bool stop;                      /**< The thread exits once the queue is empty */
};

/** Swap the red and blue channel of every pixel of an image.
 *
 * @param pixels First row
 * @param width Pixels in a row
 * @param height Rows
 * @param stride Bytes per row
 */
static void box_gpu_swizzle(
    uint8_t *pixels,
    uint32_t width,
    uint32_t height,
    uint32_t stride)
{
    uint32_t x, y;
    for (y = 0; y < height; y ++) {
        uint8_t *row = &pixels[(size_t)y * stride];
        for (x = 0; x < width; x ++) {
            uint8_t b = row[x * 4];
            row[x * 4] = row[x * 4 + 2];
            row[x * 4 + 2] = b;
        }
    }
}

/** Check whether a color format stores blue before red.
 *
 * @param format The format
 * @return Whether the channels of a pixel are in BGRA order
 */
static bool box_gpu_is_bgra(
    WGPUTextureFormat format)
{
    return format == WGPUTextureFormat_BGRA8Unorm ||
        format == WGPUTextureFormat_BGRA8UnormSrgb;
}

/** Encode the image of a capture as a PNG file next to its path and rename it over the path.
 *
 * @param capture The capture, with the pixels read from its buffer
 * @return 0 when the file was written
 */
static int box_gpu_capture_png(
    box_gpu_capture_t *capture)
{
    char *part = flecs_asprintf("%s.part", capture->path);
    int result = -1;
    if (capture->bgra) {
        box_gpu_swizzle(capture->pixels, capture->width, capture->height, capture->stride);
    }

    if (!stbi_write_png(part, (int)capture->width, (int)capture->height, 4, capture->pixels,
        (int)capture->stride) || rename(part, capture->path))
    {
        ecs_err("cannot write capture '%s'", capture->path);
        remove(part);
        goto done;
    }

    result = 0;
done:
    ecs_os_free(part);

    return result;
}

/** Free a capture whose buffer was returned or released.
 *
 * @param capture The capture
 */
static void box_gpu_capture_delete(
    box_gpu_capture_t *capture)
{
    ecs_os_free(capture->pixels);
    ecs_os_free(capture->path);
    ecs_os_free(capture);
}

/** Return the buffer of a capture to its target when the target has no idle buffer, else
 * release it.
 *
 * @param capture The capture
 */
static void box_gpu_capture_release(
    box_gpu_capture_t *capture)
{
    box_gpu_target_t *t = ecs_map_get_deref(
        &capture->gpu->targets, box_gpu_target_t, capture->target);
    if (t && !t->readback && !t->capture) {
        t->readback = capture->buffer;
        t->readback_size = capture->size;
    } else {
        wgpuBufferRelease(capture->buffer);
    }

    capture->buffer = NULL;
}

/** Remove a capture from the captures that are mapping, called with the lock held.
 *
 * @param gpu The backend
 * @param capture The capture
 */
static void box_gpu_capture_unlist(
    box_gpu_t *gpu,
    box_gpu_capture_t *capture)
{
    int32_t i, count = ecs_vec_count(&gpu->captures);
    for (i = 0; i < count; i ++) {
        if (ecs_vec_get_t(&gpu->captures, box_gpu_capture_t*, i)[0] == capture) {
            ecs_vec_remove_t(&gpu->captures, box_gpu_capture_t*, i);
            break;
        }
    }
}

/** Count the outcome of writing a capture, called with the lock held.
 *
 * @param gpu The backend
 * @param result What box_gpu_capture_png returned
 */
static void box_gpu_capture_count(
    box_gpu_t *gpu,
    int result)
{
    if (result) {
        gpu->stats.count.errors ++;
    } else {
        gpu->stats.count.captures ++;
    }
}

#ifndef __EMSCRIPTEN__
/** Write the queued captures until the writer stops and its queue is empty.
 *
 * @param arg The box_gpu_capture_writer_t
 * @return NULL
 */
static void* box_gpu_capture_writer_main(
    void *arg)
{
    box_gpu_capture_writer_t *w = arg;
    box_gpu_t *gpu = w->gpu;
    ecs_os_mutex_lock(gpu->lock);
    while (w->head || !w->stop) {
        box_gpu_capture_t *capture = w->head;
        int result;
        if (!capture) {
            ecs_os_cond_wait(w->wake, gpu->lock);
            continue;
        }

        w->head = capture->next;
        if (!w->head) {
            w->tail = NULL;
        }

        ecs_os_mutex_unlock(gpu->lock);
        result = box_gpu_capture_png(capture);
        box_gpu_capture_delete(capture);
        ecs_os_mutex_lock(gpu->lock);
        box_gpu_capture_count(gpu, result);
        w->writing --;
        ecs_os_cond_broadcast(w->written);
    }

    ecs_os_mutex_unlock(gpu->lock);

    return NULL;
}
#endif

/** Get the writer of a backend, started on first use. The browser and builds without threads
 * have none and write on the thread that maps.
 *
 * @param gpu The backend
 * @return The writer, NULL without threads
 */
static box_gpu_capture_writer_t* box_gpu_capture_writer_get(
    box_gpu_t *gpu)
{
    box_gpu_capture_writer_t *result = gpu->capture_writer;
#ifndef __EMSCRIPTEN__
    if (!result && ecs_os_has_threading()) {
        result = ecs_os_calloc_t(box_gpu_capture_writer_t);
        result->gpu = gpu;
        result->wake = ecs_os_cond_new();
        result->written = ecs_os_cond_new();
        gpu->capture_writer = result;
        result->thread = ecs_os_thread_new(box_gpu_capture_writer_main, result);
    }
#endif

    return result;
}

/** Hand a capture whose pixels were read to the writer, waiting while the writer holds
 * BOX_GPU_CAPTURE_WRITES captures, and stop counting it as mapping. Without a writer the
 * capture is written here.
 *
 * @param gpu The backend
 * @param capture The capture, owned by the writer from here on
 */
static void box_gpu_capture_queue(
    box_gpu_t *gpu,
    box_gpu_capture_t *capture)
{
    box_gpu_capture_writer_t *w = box_gpu_capture_writer_get(gpu);
    int result = 0;
    if (!w) {
        result = box_gpu_capture_png(capture);
    }

    ecs_os_mutex_lock(gpu->lock);
    box_gpu_capture_unlist(gpu, capture);
    if (w) {
        int32_t prev = box_load_wait();
        while (w->writing >= BOX_GPU_CAPTURE_WRITES) {
            ecs_os_cond_wait(w->written, gpu->lock);
        }

        box_load_resume(prev);
        if (w->tail) {
            w->tail->next = capture;
        } else {
            w->head = capture;
        }

        w->tail = capture;
        w->writing ++;
        ecs_os_cond_signal(w->wake);
    } else {
        box_gpu_capture_count(gpu, result);
    }

    ecs_os_mutex_unlock(gpu->lock);
    if (!w) {
        box_gpu_capture_delete(capture);
    }
}

/** Read the image of a capture once its buffer is mapped, return the buffer and hand the
 * image to the writer. A capture the backend abandoned only frees itself.
 *
 * @param status Outcome of the map
 * @param message Error text
 * @param userdata1 The box_gpu_capture_t
 * @param userdata2 Unused
 */
static void box_gpu_capture_on_map(
    WGPUMapAsyncStatus status,
    WGPUStringView message,
    void *userdata1,
    void *userdata2)
{
    box_gpu_capture_t *capture = userdata1;
    box_gpu_t *gpu = capture->gpu;
    (void)message;
    (void)userdata2;
    if (!gpu) {
        box_gpu_capture_delete(capture);
        goto done;
    }

    if (status != WGPUMapAsyncStatus_Success) {
        ecs_err("cannot map the capture buffer of '%s'", capture->path);
        gpu->pending.errors ++;
        box_gpu_capture_release(capture);
        ecs_os_mutex_lock(gpu->lock);
        box_gpu_capture_unlist(gpu, capture);
        ecs_os_mutex_unlock(gpu->lock);
        box_gpu_capture_delete(capture);
        goto done;
    }

    capture->pixels = ecs_os_malloc((ecs_size_t)capture->size);
    ecs_os_memcpy(capture->pixels,
        wgpuBufferGetConstMappedRange(capture->buffer, 0, (size_t)capture->size),
        (ecs_size_t)capture->size);
    wgpuBufferUnmap(capture->buffer);
    box_gpu_capture_release(capture);
    box_gpu_capture_queue(gpu, capture);
done:
    return;
}

void box_gpu_capture_encode(
    box_gpu_t *gpu,
    box_gpu_target_t *t,
    WGPUCommandEncoder encoder,
    WGPUTexture texture)
{
    uint32_t width = wgpuTextureGetWidth(texture);
    uint32_t height = wgpuTextureGetHeight(texture);
    uint32_t stride = (width * 4 + BOX_GPU_ROW_ALIGN - 1) & ~(uint32_t)(BOX_GPU_ROW_ALIGN - 1);
    uint64_t size = (uint64_t)stride * height;
    box_gpu_capture_t *capture;
    if (!(t->usage & WGPUTextureUsage_CopySrc)) {
        ecs_err("the image of this target cannot be copied, capture skipped");
        gpu->pending.errors ++;
        goto done;
    }

    if (t->readback && t->readback_size != size) {
        box_gpu_capture_fini(t);
    }

    capture = ecs_os_calloc_t(box_gpu_capture_t);
    capture->gpu = gpu;
    capture->target = t->handle;
    capture->buffer = t->readback;
    capture->size = size;
    capture->width = width;
    capture->height = height;
    capture->stride = stride;
    capture->bgra = box_gpu_is_bgra(t->format);
    t->readback = NULL;
    t->readback_size = 0;
    if (!capture->buffer) {
        WGPUBufferDescriptor desc = {
            .usage = WGPUBufferUsage_MapRead | WGPUBufferUsage_CopyDst,
            .size = size
        };
        capture->buffer = wgpuDeviceCreateBuffer(gpu->device, &desc);
    }

    WGPUTexelCopyTextureInfo src = { .texture = texture, .aspect = WGPUTextureAspect_All };
    WGPUTexelCopyBufferInfo dst = {
        .layout = { .bytesPerRow = stride, .rowsPerImage = height },
        .buffer = capture->buffer
    };
    WGPUExtent3D extent = { width, height, 1 };
    box_gpu_encoder_copy_texture_to_buffer(encoder, &src, &dst, &extent);
    t->capture = capture;
done:
    return;
}

/** Map the buffer of a capture whose copy was submitted, which hands its image to the writer.
 *
 * @param gpu The backend
 * @param capture The capture
 * @param path File the PNG is written to
 */
static void box_gpu_capture_map(
    box_gpu_t *gpu,
    box_gpu_capture_t *capture,
    const char *path)
{
    capture->path = ecs_os_strdup(path);
    ecs_os_mutex_lock(gpu->lock);
    ecs_vec_append_t(NULL, &gpu->captures, box_gpu_capture_t*)[0] = capture;
    ecs_os_mutex_unlock(gpu->lock);
    gpu->pending.maps[BOX_RENDER_MAP_CAPTURE] ++;
    wgpuBufferMapAsync(capture->buffer, WGPUMapMode_Read, 0, (size_t)capture->size,
        (WGPUBufferMapCallbackInfo){
            .mode = WGPUCallbackMode_AllowSpontaneous,
            .callback = box_gpu_capture_on_map,
            .userdata1 = capture
        });
}

void box_gpu_capture_write(
    box_gpu_t *gpu,
    box_gpu_target_t *t,
    const char *path)
{
    box_gpu_capture_t *capture = t->capture;
    if (capture) {
        t->capture = NULL;
        box_gpu_capture_map(gpu, capture, path);
    }
}

box_gpu_capture_t* box_gpu_capture_texture(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    WGPUTexture texture)
{
    uint32_t width = wgpuTextureGetWidth(texture);
    uint32_t height = wgpuTextureGetHeight(texture);
    uint32_t stride = (width * 4 + BOX_GPU_ROW_ALIGN - 1) & ~(uint32_t)(BOX_GPU_ROW_ALIGN - 1);
    box_gpu_capture_t *result = ecs_os_calloc_t(box_gpu_capture_t);
    result->gpu = gpu;
    result->size = (uint64_t)stride * height;
    result->width = width;
    result->height = height;
    result->stride = stride;
    result->bgra = box_gpu_is_bgra(wgpuTextureGetFormat(texture));
    result->buffer = wgpuDeviceCreateBuffer(gpu->device, &(WGPUBufferDescriptor){
        .usage = WGPUBufferUsage_MapRead | WGPUBufferUsage_CopyDst,
        .size = result->size
    });

    WGPUTexelCopyTextureInfo src = { .texture = texture, .aspect = WGPUTextureAspect_All };
    WGPUTexelCopyBufferInfo dst = {
        .layout = { .bytesPerRow = stride, .rowsPerImage = height },
        .buffer = result->buffer
    };
    WGPUExtent3D extent = { width, height, 1 };
    box_gpu_encoder_copy_texture_to_buffer(encoder, &src, &dst, &extent);

    return result;
}

void box_gpu_capture_texture_write(
    box_gpu_t *gpu,
    box_gpu_capture_t *capture,
    const char *path)
{
    box_gpu_capture_map(gpu, capture, path);
}

void box_gpu_capture_fini(
    box_gpu_target_t *t)
{
    BOX_GPU_RELEASE(t->readback, wgpuBufferRelease);

    if (t->capture) {
        wgpuBufferRelease(t->capture->buffer);
        ecs_os_free(t->capture);
    }

    t->readback = NULL;
    t->readback_size = 0;
    t->capture = NULL;
}

/** Abandon the captures that are still mapping: release their buffers and empty the list. The
 * map callback, which wgpu still fires for a released buffer, frees the capture and its path.
 *
 * @param gpu The backend
 */
static void box_gpu_capture_abandon(
    box_gpu_t *gpu)
{
    int32_t i;
    ecs_os_mutex_lock(gpu->lock);
    for (i = 0; i < ecs_vec_count(&gpu->captures); i ++) {
        box_gpu_capture_t *capture = ecs_vec_get_t(&gpu->captures, box_gpu_capture_t*, i)[0];
        WGPUBuffer buffer = capture->buffer;
        capture->buffer = NULL;
        capture->gpu = NULL;
        wgpuBufferRelease(buffer);
    }

    ecs_vec_clear(&gpu->captures);
    ecs_os_mutex_unlock(gpu->lock);
}

/** Wait until the writer wrote every capture it holds.
 *
 * @param gpu The backend
 */
static void box_gpu_capture_writer_wait(
    box_gpu_t *gpu)
{
    box_gpu_capture_writer_t *w = gpu->capture_writer;
    if (w) {
        int32_t prev = box_load_wait();
        ecs_os_mutex_lock(gpu->lock);
        while (w->writing) {
            ecs_os_cond_wait(w->written, gpu->lock);
        }

        ecs_os_mutex_unlock(gpu->lock);
        box_load_resume(prev);
    }
}

void box_gpu_capture_wait(
    box_gpu_t *gpu)
{
    int32_t count = ecs_vec_count(&gpu->captures);
#ifndef __EMSCRIPTEN__
    while (count && gpu->device) {
        int32_t prev = box_load_wait();
        wgpuDevicePoll(gpu->device, true, NULL);
        box_load_resume(prev);
        if (ecs_vec_count(&gpu->captures) == count) {
            ecs_err("%d captures did not complete", count);
            box_gpu_capture_abandon(gpu);
            break;
        }

        count = ecs_vec_count(&gpu->captures);
    }
#endif

    box_gpu_capture_writer_wait(gpu);
    ecs_os_mutex_lock(gpu->lock);
    if (!ecs_vec_count(&gpu->captures)) {
        ecs_vec_fini_t(NULL, &gpu->captures, box_gpu_capture_t*);
    }

    ecs_os_mutex_unlock(gpu->lock);
}

void box_gpu_capture_writer_fini(
    box_gpu_t *gpu)
{
    box_gpu_capture_writer_t *w = gpu->capture_writer;
    if (w) {
        ecs_os_mutex_lock(gpu->lock);
        w->stop = true;
        ecs_os_cond_signal(w->wake);
        ecs_os_mutex_unlock(gpu->lock);
        ecs_os_thread_join(w->thread);
        ecs_os_cond_free(w->wake);
        ecs_os_cond_free(w->written);
        ecs_os_free(w);
        gpu->capture_writer = NULL;
    }
}

#endif
