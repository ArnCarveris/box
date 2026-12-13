/**
 * @file render/gpu_texture_graph_read.c
 * @brief Intermediates, readbacks and timestamps of the texture graphs of the webgpu backend.
 *
 * Intermediates come from a pool shared by every graph. Readbacks copy an image or a
 * materialized node after an evaluation and map without waiting, as the cull counters do.
 */

#include "gpu_texture_graph.h"
#include "gpu_texture.h"
#include "../app/load.h"
#include <math.h>

#ifdef BOX_RENDER_WGPU

/** Deliver a readback to the main thread, with its texels or failed.
 *
 * @param gpu The backend
 * @param read The readback, its texels are taken
 */
static void box_gpu_tg_deliver(
    box_gpu_t *gpu,
    box_render_texture_read_t *read)
{
    ecs_os_mutex_lock(gpu->lock);
    *ecs_vec_append_t(NULL, &gpu->graph_reads, box_render_texture_read_t) = *read;
    ecs_os_mutex_unlock(gpu->lock);
    read->texels = NULL;
    gpu->pending.texture_graph_reads ++;
}

/** Record the outcome of the map of a readback.
 *
 * @param status Outcome of the request
 * @param message Error text
 * @param userdata1 The box_gpu_tg_read_t
 * @param userdata2 Unused
 */
static void box_gpu_tg_on_read(
    WGPUMapAsyncStatus status,
    WGPUStringView message,
    void *userdata1,
    void *userdata2)
{
    box_gpu_tg_read_t *r = userdata1;
    (void)message;
    (void)userdata2;
    if (status != WGPUMapAsyncStatus_CallbackCancelled) {
        r->state = status == WGPUMapAsyncStatus_Success
            ? BOX_GPU_TG_READ_MAPPED : BOX_GPU_TG_READ_FAILED;
    }
}

/** Get the layout of the texels of a format of a readback.
 *
 * @param format The format of the texture copied
 * @return The layout
 */
static TextureReadbackFormat box_gpu_tg_read_format(
    WGPUTextureFormat format)
{
    return format == BOX_GPU_TEXTURE_SINGLE ? ReadbackR8
        : format == WGPUTextureFormat_R32Float ? ReadbackR32Float
        : format == WGPUTextureFormat_RGBA16Float ? ReadbackRGBA16Float
        : format == WGPUTextureFormat_RGBA32Float ? ReadbackRGBA32Float : ReadbackRGBA8;
}

/** Copy the rows of the mapped copy of a readback into tightly packed texels.
 *
 * @param r The readback, mapped
 * @return The texels, freed by the caller
 */
static void* box_gpu_tg_texels(
    box_gpu_tg_read_t *r)
{
    size_t h = (size_t)r->read.height, y;
    size_t row = (size_t)r->read.width * (size_t)box_texture_copy_texel_size(r->read.format);
    const uint8_t *data = wgpuBufferGetConstMappedRange(r->buffer, 0, (size_t)r->stride * h);
    uint8_t *result = data ? ecs_os_malloc((ecs_size_t)(row * h)) : NULL;
    for (y = 0; result && y < h; y ++) {
        ecs_os_memcpy(result + y * row, data + y * r->stride, (ecs_size_t)row);
    }

    return result;
}

/** Record the copy of a readback from a texture into a buffer it maps after the submit.
 *
 * @param gpu The backend
 * @param encoder The encoder
 * @param r The readback
 * @param texture The texture, level 0 is copied
 * @param layer Array layer copied
 * @param format Its format
 * @param offset First column and row copied
 * @param width Width copied
 * @param height Height copied
 */
static void box_gpu_tg_copy(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    box_gpu_tg_read_t *r,
    WGPUTexture texture,
    uint32_t layer,
    WGPUTextureFormat format,
    uint32_t offset,
    uint32_t width,
    uint32_t height)
{
    uint32_t row = width * box_gpu_tg_texel_size(format);
    r->stride = (row + BOX_GPU_ROW_ALIGN - 1) / BOX_GPU_ROW_ALIGN * BOX_GPU_ROW_ALIGN;
    r->read.format = box_gpu_tg_read_format(format);
    r->read.width = (int32_t)width;
    r->read.height = (int32_t)height;
    r->buffer = wgpuDeviceCreateBuffer(gpu->device, &(WGPUBufferDescriptor){
        .usage = WGPUBufferUsage_MapRead | WGPUBufferUsage_CopyDst,
        .size = (uint64_t)r->stride * height
    });
    box_gpu_encoder_copy_texture_to_buffer(encoder,
        &(WGPUTexelCopyTextureInfo){
            .texture = texture,
            .origin = { offset, offset, layer },
            .aspect = WGPUTextureAspect_All
        },
        &(WGPUTexelCopyBufferInfo){
            .layout = { .bytesPerRow = r->stride, .rowsPerImage = height },
            .buffer = r->buffer
        },
        &(WGPUExtent3D){ width, height, 1 });
    r->state = BOX_GPU_TG_READ_COPIED;
}

void box_gpu_tg_read_fail(
    box_gpu_t *gpu,
    box_gpu_texgraphs_t *tg,
    int32_t index)
{
    box_gpu_tg_read_t *r = *ecs_vec_get_t(&tg->reads, box_gpu_tg_read_t*, index);
    r->read.texels = NULL;
    box_gpu_tg_deliver(gpu, &r->read);
    BOX_GPU_RELEASE(r->buffer, wgpuBufferRelease);

    ecs_os_free(r);
    ecs_vec_remove_ordered_t(&tg->reads, box_gpu_tg_read_t*, index);
}

/** Map the copied timestamp readbacks and add the mapped ones to the counters.
 *
 * @param gpu The backend
 * @param tg The graph state
 */
static void box_gpu_tg_stamps_poll(
    box_gpu_t *gpu,
    box_gpu_texgraphs_t *tg)
{
    int32_t i;
    for (i = 0; i < BOX_GPU_TG_STAMPS; i ++) {
        const uint64_t *t = box_gpu_readback_poll(gpu, &tg->stamps[i]);
        double ns = t && t[1] > t[0]
            ? (double)(t[1] - t[0]) * box_gpu_timestamp_period(gpu) : 0;
        if (ns > 0 && ns < BOX_GPU_TG_MEASURE_MAX) {
            gpu->pending.texture_graph_ns += (int64_t)ns;
            gpu->pending.texture_graph_timed ++;
        }

        if (t) {
            box_gpu_readback_free(&tg->stamps[i]);
        }
    }
}

/** Check whether a timestamp readback is resolved but not read yet.
 *
 * @param tg The graph state
 * @return Whether one is copied, mapping or mapped
 */
static bool box_gpu_tg_stamps_unread(
    const box_gpu_texgraphs_t *tg)
{
    bool result = false;
    int32_t i;
    for (i = 0; i < BOX_GPU_TG_STAMPS; i ++) {
        result = result || tg->stamps[i].state == BOX_GPU_READBACK_COPIED ||
            tg->stamps[i].state == BOX_GPU_READBACK_MAPPING ||
            tg->stamps[i].state == BOX_GPU_READBACK_MAPPED;
    }

    return result;
}

void box_gpu_tg_poll(
    box_gpu_t *gpu,
    box_gpu_texgraphs_t *tg)
{
    box_render_readback_delivery_t delivery;
    int32_t i;
    bool mapping = false;
    for (i = 0; i < ecs_vec_count(&tg->reads); i ++) {
        mapping = mapping || (*ecs_vec_get_t(&tg->reads, box_gpu_tg_read_t*, i))->state ==
            BOX_GPU_TG_READ_MAPPING;
    }

#ifndef __EMSCRIPTEN__
    if (mapping) {
        box_gpu_poll(gpu);
    }
#else
    (void)mapping;
#endif

    delivery = gpu->options.readback_delivery;
    for (i = 0; i < ecs_vec_count(&tg->reads); i ++) {
        box_gpu_tg_read_t *r = *ecs_vec_get_t(&tg->reads, box_gpu_tg_read_t*, i);
        if (r->state == BOX_GPU_TG_READ_FAILED) {
            box_gpu_tg_read_fail(gpu, tg, i --);
        } else if (r->state == BOX_GPU_TG_READ_MAPPED &&
            delivery != BOX_RENDER_READBACK_HOLD)
        {
            r->read.texels = box_gpu_tg_texels(r);
            wgpuBufferUnmap(r->buffer);
            wgpuBufferRelease(r->buffer);
            r->buffer = NULL;
            box_gpu_tg_deliver(gpu, &r->read);
            ecs_os_free(r);
            ecs_vec_remove_ordered_t(&tg->reads, box_gpu_tg_read_t*, i --);
        }
    }

    box_gpu_tg_stamps_poll(gpu, tg);
}

void box_gpu_tg_requests(
    box_gpu_t *gpu,
    box_gpu_texgraphs_t *tg)
{
    ecs_vec_t requests;
    int32_t i, j;
    ecs_os_mutex_lock(gpu->lock);
    requests = gpu->graph_requests;
    ecs_vec_init_t(NULL, &gpu->graph_requests, box_render_texture_read_t, 0);
    ecs_os_mutex_unlock(gpu->lock);
    for (i = 0; i < ecs_vec_count(&requests); i ++) {
        box_render_texture_read_t *req = ecs_vec_get_t(&requests, box_render_texture_read_t, i);
        box_gpu_tg_graph_t *graph = ecs_map_get_deref(&tg->graphs, box_gpu_tg_graph_t,
            req->handle);
        box_gpu_tg_read_t *r;
        if (!graph || req->index >= (int32_t)graph->desc.node_count) {
            req->texels = NULL;
            box_gpu_tg_deliver(gpu, req);
            continue;
        }

        if (req->index == (int32_t)graph->desc.node_count - 1) {
            req->index = -1;
        }

        box_gpu_tg_activate(tg, graph);
        r = ecs_os_calloc_t(box_gpu_tg_read_t);
        r->read = *req;
        r->read.texels = NULL;
        r->state = BOX_GPU_TG_READ_WAITING;
        *ecs_vec_append_t(NULL, &tg->reads, box_gpu_tg_read_t*) = r;
        if (req->index >= 0) {
            bool found = false;
            int32_t *forced = ecs_vec_first(&graph->forced);
            int32_t count = ecs_vec_count(&graph->forced);
            for (j = 0; j < count; j ++) {
                found = found || forced[j] == req->index;
            }

            if (!found) {
                *ecs_vec_append_t(NULL, &graph->forced, int32_t) = req->index;
                forced = ecs_vec_first(&graph->forced);
                for (j = count; j > 0 && forced[j - 1] > forced[j]; j --) {
                    int32_t swap = forced[j];
                    forced[j] = forced[j - 1];
                    forced[j - 1] = swap;
                }

                graph->key = 0;
            }
        }
    }

    ecs_vec_fini_t(NULL, &requests, box_render_texture_read_t);
}

bool box_gpu_tg_node_reads(
    box_gpu_texgraphs_t *tg,
    const box_gpu_tg_graph_t *graph)
{
    bool result = false;
    int32_t i;
    for (i = 0; i < ecs_vec_count(&tg->reads) && !result; i ++) {
        const box_gpu_tg_read_t *r = *ecs_vec_get_t(&tg->reads, box_gpu_tg_read_t*, i);
        result = r->read.handle == graph->handle && r->read.index >= 0 &&
            r->state == BOX_GPU_TG_READ_WAITING;
    }

    return result;
}

void box_gpu_tg_node_reads_fail(
    box_gpu_t *gpu,
    box_gpu_texgraphs_t *tg,
    const box_gpu_tg_graph_t *graph)
{
    int32_t i;
    for (i = ecs_vec_count(&tg->reads) - 1; i >= 0; i --) {
        const box_gpu_tg_read_t *r = *ecs_vec_get_t(&tg->reads, box_gpu_tg_read_t*, i);
        if (r->read.handle == graph->handle && r->read.index >= 0 &&
            r->state == BOX_GPU_TG_READ_WAITING)
        {
            box_gpu_tg_read_fail(gpu, tg, i);
        }
    }
}

void box_gpu_tg_copies(
    box_gpu_t *gpu,
    box_gpu_texgraphs_t *tg,
    WGPUCommandEncoder encoder,
    const box_gpu_tg_eval_t *evals,
    int32_t eval_count)
{
    int32_t i, e;
    for (i = 0; i < ecs_vec_count(&tg->reads); i ++) {
        box_gpu_tg_read_t *r = *ecs_vec_get_t(&tg->reads, box_gpu_tg_read_t*, i);
        box_gpu_tg_graph_t *graph = ecs_map_get_deref(&tg->graphs, box_gpu_tg_graph_t,
            r->read.handle);
        const box_gpu_tg_eval_t *ev = NULL;
        box_gpu_texture_t *tex;
        if (r->state != BOX_GPU_TG_READ_WAITING || !graph) {
            continue;
        }

        for (e = 0; e < eval_count && !ev; e ++) {
            ev = evals[e].graph == graph && (evals[e].stored || evals[e].key >= 0) &&
                evals[e].key != BOX_GPU_TG_BLEND ? &evals[e] : NULL;
        }

        if (r->read.index >= 0) {
            box_gpu_tg_pooled_t *p = ev && r->read.index < graph->current->node_count
                ? ev->textures[r->read.index] : NULL;
            if (p) {
                uint32_t apron = graph->desc.apron;
                box_gpu_tg_copy(gpu, encoder, r, p->texture, p->layer, p->format, apron,
                    p->width - 2 * apron, p->height - 2 * apron);
            }

            continue;
        }

        tex = ev || graph->written ? box_gpu_texture_get(gpu, graph->handle) : NULL;
        if (tex) {
            box_gpu_tg_copy(gpu, encoder, r, tex->texture, tex->layer,
                box_gpu_tg_image_format(graph->desc.format), 0, tex->width, tex->height);
        }
    }
}

void box_gpu_tg_stamps_init(
    box_gpu_t *gpu,
    box_gpu_texgraphs_t *tg)
{
    int32_t i;
    if (!gpu->timestamps || tg->queries) {
        goto done;
    }

    tg->queries = wgpuDeviceCreateQuerySet(gpu->device, &(WGPUQuerySetDescriptor){
        .type = WGPUQueryType_Timestamp,
        .count = 2 * BOX_GPU_TG_STAMPS
    });
    tg->resolve = wgpuDeviceCreateBuffer(gpu->device, &(WGPUBufferDescriptor){
        .usage = WGPUBufferUsage_QueryResolve | WGPUBufferUsage_CopySrc,
        .size = BOX_GPU_TG_STAMP_STRIDE * BOX_GPU_TG_STAMPS
    });
    for (i = 0; i < BOX_GPU_TG_STAMPS; i ++) {
        box_gpu_readback_reserve(gpu, &tg->stamps[i], 2 * sizeof(uint64_t));
    }

done:
    return;
}

void box_gpu_tg_stamps_resolve(
    box_gpu_texgraphs_t *tg,
    WGPUCommandEncoder encoder)
{
    int32_t i;
    for (i = 0; tg->queries && i < BOX_GPU_TG_STAMPS; i ++) {
        uint64_t offset = (uint64_t)i * BOX_GPU_TG_STAMP_STRIDE;
        if (tg->stamps[i].state == BOX_GPU_READBACK_WRITTEN) {
            box_gpu_encoder_resolve_queries(encoder, tg->queries, (uint32_t)i * 2, 2,
                tg->resolve, offset);
            box_gpu_encoder_copy_buffer(encoder, tg->resolve, offset,
                tg->stamps[i].buffer, 0, 2 * sizeof(uint64_t));
            box_gpu_readback_copied(&tg->stamps[i], 2 * sizeof(uint64_t), 0);
        }
    }
}

void box_gpu_tg_stamps_flush(
    box_gpu_t *gpu,
    box_gpu_texgraphs_t *tg)
{
#ifndef __EMSCRIPTEN__
    WGPUCommandEncoder encoder;
    int32_t i, prev;
    bool written = false;
    if (!gpu->device || !tg->queries) {
        goto done;
    }

    for (i = 0; i < BOX_GPU_TG_STAMPS; i ++) {
        written = written || tg->stamps[i].state == BOX_GPU_READBACK_WRITTEN;
    }

    if (!written && !box_gpu_tg_stamps_unread(tg)) {
        goto done;
    }

    prev = box_load_wait();
    wgpuDevicePoll(gpu->device, true, NULL);
    if (written) {
        encoder = wgpuDeviceCreateCommandEncoder(gpu->device, NULL);
        box_gpu_tg_stamps_resolve(tg, encoder);
        box_gpu_submit(gpu, encoder);
    }

    box_gpu_tg_stamps_poll(gpu, tg);
    if (box_gpu_tg_stamps_unread(tg)) {
        wgpuDevicePoll(gpu->device, true, NULL);
        box_gpu_tg_stamps_poll(gpu, tg);
    }

    box_load_resume(prev);
done:
    return;
#else
    (void)gpu;
    (void)tg;
#endif
}

void box_gpu_tg_map(
    box_gpu_t *gpu,
    box_gpu_texgraphs_t *tg)
{
    int32_t i;
    for (i = 0; i < ecs_vec_count(&tg->reads); i ++) {
        box_gpu_tg_read_t *r = *ecs_vec_get_t(&tg->reads, box_gpu_tg_read_t*, i);
        if (r->state == BOX_GPU_TG_READ_COPIED) {
            r->state = BOX_GPU_TG_READ_MAPPING;
            gpu->pending.maps[BOX_RENDER_MAP_TEXTURE] ++;
            wgpuBufferMapAsync(r->buffer, WGPUMapMode_Read, 0,
                (size_t)r->stride * (size_t)r->read.height, (WGPUBufferMapCallbackInfo){
                    .mode = WGPUCallbackMode_AllowSpontaneous,
                    .callback = box_gpu_tg_on_read,
                    .userdata1 = r
                });
        }
    }
}

bool box_gpu_tg_busy(
    const box_gpu_texgraphs_t *tg)
{
    bool result = false;
    int32_t i;
    for (i = 0; i < BOX_GPU_TG_STAMPS; i ++) {
        result = result || tg->stamps[i].state == BOX_GPU_READBACK_WRITTEN;
    }

    for (i = 0; i < ecs_vec_count(&tg->reads); i ++) {
        result = result || (*ecs_vec_get_t(&tg->reads, box_gpu_tg_read_t*, i))->state ==
            BOX_GPU_TG_READ_WAITING;
    }

    return result;
}

bool box_render_gpu_texture_graph_results(
    ecs_world_t *world,
    ecs_vec_t *out)
{
    box_gpu_t *gpu = box_render_gpu(world);
    int32_t i;
    if (gpu) {
        ecs_os_mutex_lock(gpu->lock);
        for (i = 0; i < ecs_vec_count(&gpu->graph_results); i ++) {
            *ecs_vec_append_t(NULL, out, box_render_texture_graph_result_t) =
                *ecs_vec_get_t(&gpu->graph_results, box_render_texture_graph_result_t, i);
        }

        ecs_vec_clear(&gpu->graph_results);
        ecs_os_mutex_unlock(gpu->lock);
    }

    return gpu != NULL;
}

bool box_render_gpu_texture_graph_read(
    ecs_world_t *world,
    uint32_t handle,
    int32_t node,
    uint32_t ticket)
{
    box_gpu_t *gpu = box_render_gpu(world);
    if (gpu) {
        ecs_os_mutex_lock(gpu->lock);
        *ecs_vec_append_t(NULL, &gpu->graph_requests, box_render_texture_read_t) =
            (box_render_texture_read_t){
                .handle = handle,
                .index = node < 0 ? -1 : node,
                .ticket = ticket
            };
        ecs_os_mutex_unlock(gpu->lock);
    }

    return gpu != NULL;
}

bool box_render_gpu_texture_graph_reads(
    ecs_world_t *world,
    ecs_vec_t *out)
{
    box_gpu_t *gpu = box_render_gpu(world);
    int32_t i;
    if (gpu) {
        ecs_os_mutex_lock(gpu->lock);
        for (i = 0; i < ecs_vec_count(&gpu->graph_reads); i ++) {
            *ecs_vec_append_t(NULL, out, box_render_texture_read_t) =
                *ecs_vec_get_t(&gpu->graph_reads, box_render_texture_read_t, i);
        }

        ecs_vec_clear(&gpu->graph_reads);
        ecs_os_mutex_unlock(gpu->lock);
    }

    return gpu != NULL;
}

#else


bool box_render_gpu_texture_graph_results(
    ecs_world_t *world,
    ecs_vec_t *out)
{
    (void)world;
    (void)out;

    return false;
}

bool box_render_gpu_texture_graph_read(
    ecs_world_t *world,
    uint32_t handle,
    int32_t node,
    uint32_t ticket)
{
    (void)world;
    (void)handle;
    (void)node;
    (void)ticket;

    return false;
}

bool box_render_gpu_texture_graph_reads(
    ecs_world_t *world,
    ecs_vec_t *out)
{
    (void)world;
    (void)out;

    return false;
}


#endif
