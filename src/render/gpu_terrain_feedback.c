/**
 * @file render/gpu_terrain_feedback.c
 * @brief The feedback passes of the material caches of the terrains: the tiles of a terrain drawn
 * over the depth of the view that updated its cache, at a pixel of every few pixels, whose
 * fragments mark the pages of the level of their footprint, read back by the next updates.
 */

#include "gpu.h"
#include "gpu_forward.h"
#include "gpu_material.h"
#include "gpu_terrain.h"
#include "../app/load.h"

#ifdef BOX_RENDER_WGPU

void box_gpu_terrain_feedback_read(
    box_gpu_t *gpu,
    box_gpu_terrain_cache_t *c,
    const box_render_packet_t *packet)
{
    box_gpu_terrain_feedback_t *latest = NULL;
    const uint32_t *bits = NULL;
    int32_t i, w, b;
    for (i = 0; i < BOX_GPU_TERRAIN_FEEDBACKS; i ++) {
        box_gpu_terrain_feedback_t *f = &c->feedbacks[i];
        if (f->copy.state == BOX_GPU_READBACK_FREE || f->copy.frame >= packet->frame) {
            continue;
        }

        const void *mapped = box_gpu_readback_poll(gpu, &f->copy);
#ifndef __EMSCRIPTEN__
        while (!mapped && !packet->spread && (f->copy.state == BOX_GPU_READBACK_COPIED ||
            f->copy.state == BOX_GPU_READBACK_MAPPING))
        {
            int32_t prev = box_load_wait();
            wgpuDevicePoll(gpu->device, true, NULL);
            box_load_resume(prev);
            mapped = box_gpu_readback_poll(gpu, &f->copy);
        }
#endif
        if (!mapped) {
            continue;
        }

        if (f->epoch != c->epoch || (latest && latest->copy.frame > f->copy.frame)) {
            box_gpu_readback_free(&f->copy);
            continue;
        }

        if (latest) {
            box_gpu_readback_free(&latest->copy);
        }

        latest = f;
        bits = mapped;
    }

    if (!latest) {
        goto done;
    }

    c->requested_bias = latest->bias;
    c->requested_count = 0;
    for (w = 0; w < BOX_GPU_TERRAIN_FEEDBACK_WORDS; w ++) {
        for (b = 0; b < 32 && (bits[w] >> b); b ++) {
            if (!((bits[w] >> b) & 1u)) {
                continue;
            }

            int32_t bit = w * 32 + b, per = BOX_GPU_TERRAIN_WINDOW * BOX_GPU_TERRAIN_WINDOW;
            int32_t level = bit / per, at = bit % per;
            if (level >= latest->levels) {
                continue;
            }

            if (c->requested_count == c->requested_size) {
                c->requested_size = c->requested_size ? c->requested_size * 2 : 256;
                c->requested = ecs_os_realloc_n(c->requested, int32_t, c->requested_size * 3);
            }

            int32_t *r = &c->requested[c->requested_count ++ * 3];
            r[0] = level;
            r[1] = latest->origins[level][0] + at % BOX_GPU_TERRAIN_WINDOW;
            r[2] = latest->origins[level][1] + at / BOX_GPU_TERRAIN_WINDOW;
        }
    }

    box_gpu_readback_free(&latest->copy);
done:
    return;
}

/** Make the layouts of the feedback passes and the image they draw into for a view size.
 *
 * @param gpu The backend
 * @param width Width of the image
 * @param height Height of the image
 */
static void box_gpu_terrain_feedback_init(
    box_gpu_t *gpu,
    uint32_t width,
    uint32_t height)
{
    box_gpu_terrain_t *t = gpu->terrain;
    if (!t->feedback_layout) {
        WGPUBindGroupLayoutEntry entries[2] = {
            box_gpu_entry_storage(BOX_GPU_TERRAIN_FEEDBACK_BINDING, WGPUShaderStage_Fragment),
            box_gpu_entry_texture(BOX_GPU_TERRAIN_FEEDBACK_DEPTH_BINDING,
                WGPUShaderStage_Fragment, WGPUTextureSampleType_Depth,
                WGPUTextureViewDimension_2D)
        };
        t->feedback_layout = box_gpu_bind_layout_create(gpu,
            &(WGPUBindGroupLayoutDescriptor){ .entryCount = 2, .entries = entries });
        WGPUBindGroupLayout groups[4] = {
            gpu->view_layout, gpu->blend_layout, gpu->instance_layout, t->feedback_layout
        };
        t->feedback_layouts[0] = box_gpu_layout_get(gpu, groups, 4);
        box_gpu_layer_pipeline_layout(gpu, true);
        groups[1] = gpu->blend_layer_layout;
        t->feedback_layouts[1] = box_gpu_layout_get(gpu, groups, 4);
    }

    if (t->feedback_target && t->feedback_size[0] == width && t->feedback_size[1] == height) {
        goto done;
    }

    BOX_GPU_RELEASE(t->feedback_view, wgpuTextureViewRelease);
    BOX_GPU_RELEASE(t->feedback_target, wgpuTextureRelease);
    t->feedback_target = wgpuDeviceCreateTexture(gpu->device, &(WGPUTextureDescriptor){
        .usage = WGPUTextureUsage_RenderAttachment,
        .dimension = WGPUTextureDimension_2D,
        .size = { width, height, 1 },
        .format = BOX_GPU_TERRAIN_FEEDBACK_FORMAT,
        .mipLevelCount = 1,
        .sampleCount = 1
    });
    t->feedback_view = wgpuTextureCreateView(t->feedback_target, NULL);
    t->feedback_size[0] = width;
    t->feedback_size[1] = height;
done:
    return;
}

/** Record the feedback pass of a cache and copy the pages it marked into a free read back.
 *
 * @param gpu The backend
 * @param encoder The encoder of the frame
 * @param packet The packet
 * @param c The cache
 * @param group The bind group of the view
 * @param slot Slot of the view
 * @param depth Depth of the view
 */
static void box_gpu_terrain_feedback_record(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    const box_render_packet_t *packet,
    box_gpu_terrain_cache_t *c,
    WGPUBindGroup group,
    int32_t slot,
    WGPUTextureView depth)
{
    const uint64_t bytes = BOX_GPU_TERRAIN_FEEDBACK_WORDS * sizeof(uint32_t);
    const box_render_batch_t *b = ecs_vec_get_t(&packet->batches, box_render_batch_t, c->batch);
    box_gpu_mesh_t *m = ecs_map_get_deref(&gpu->meshes, box_gpu_mesh_t, c->mesh);
    box_gpu_terrain_feedback_t *f = NULL;
    uint32_t view_offset = (uint32_t)slot * BOX_GPU_VIEW_STRIDE;
    int32_t i;
    for (i = 0; i < BOX_GPU_TERRAIN_FEEDBACKS && !f; i ++) {
        f = c->feedbacks[i].copy.state == BOX_GPU_READBACK_FREE ? &c->feedbacks[i] : NULL;
    }

    if (!f || !m || !c->slot_count || !c->slots) {
        goto done;
    }

    if (!c->feedback) {
        c->feedback = wgpuDeviceCreateBuffer(gpu->device, &(WGPUBufferDescriptor){
            .usage = WGPUBufferUsage_Storage | WGPUBufferUsage_CopySrc |
                WGPUBufferUsage_CopyDst,
            .size = bytes
        });
    }

    WGPUBindGroup feedback = wgpuDeviceCreateBindGroup(gpu->device, &(WGPUBindGroupDescriptor){
        .layout = gpu->terrain->feedback_layout,
        .entryCount = 2,
        .entries = (WGPUBindGroupEntry[]){
            { .binding = BOX_GPU_TERRAIN_FEEDBACK_BINDING, .buffer = c->feedback,
                .size = bytes },
            { .binding = BOX_GPU_TERRAIN_FEEDBACK_DEPTH_BINDING, .textureView = depth }
        }
    });
    box_gpu_encoder_clear_buffer(encoder, c->feedback, 0, bytes);
    WGPURenderPassEncoder pass = box_gpu_render_pass(gpu, encoder,
        &(WGPURenderPassDescriptor){
            .colorAttachmentCount = 1,
            .colorAttachments = &(WGPURenderPassColorAttachment){
                .view = gpu->terrain->feedback_view,
                .depthSlice = WGPU_DEPTH_SLICE_UNDEFINED,
                .loadOp = WGPULoadOp_Clear,
                .storeOp = WGPUStoreOp_Discard
            }
        }, "terrain feedback");
    bool ready = box_gpu_terrain_cache_bind(gpu, pass, packet, b, m, group, view_offset,
        BoxGpuTerrainPassFeedback);
    if (ready) {
        box_gpu_pass_bind_group(pass, 3, feedback, 0, NULL);
        box_gpu_pass_bind_vertices(pass, 0, m->buffer, m->offset, m->vertex_size);
        box_gpu_pass_bind_vertices(pass, 1, c->slots, 0,
            (uint64_t)c->slot_count * sizeof(box_gpu_visible_t));
        box_gpu_pass_bind_indices(pass, m->buffer, WGPUIndexFormat_Uint32,
            m->index_offset, m->index_size);
        box_gpu_pass_draw_indexed(pass, m->index_count, c->slot_count, 0, 0, 0);
    }

    wgpuRenderPassEncoderEnd(pass);
    wgpuRenderPassEncoderRelease(pass);
    wgpuBindGroupRelease(feedback);
    if (!ready) {
        goto done;
    }

    box_gpu_readback_reserve(gpu, &f->copy, bytes);
    box_gpu_encoder_copy_buffer(encoder, c->feedback, 0, f->copy.buffer, 0, bytes);
    box_gpu_readback_copied(&f->copy, bytes, packet->frame);
    ecs_os_memcpy(f->origins, c->origins, ECS_SIZEOF(c->origins));
    f->levels = c->levels;
    f->bias = c->bias;
    f->epoch = c->epoch;
done:
    return;
}

void box_gpu_terrain_cache_feedback(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    const box_render_packet_t *packet,
    WGPUBindGroup group,
    int32_t slot,
    WGPUTextureView depth,
    uint32_t width,
    uint32_t height)
{
    const uint32_t scale = BOX_GPU_TERRAIN_FEEDBACK_SCALE;
    box_gpu_terrain_t *t = gpu->terrain;
    int32_t i;
    if (!t || t->cache_frame != packet->frame || !depth || !width || !height) {
        goto done;
    }

    for (i = 0; i < t->cache_count; i ++) {
        box_gpu_terrain_cache_t *c = t->caches[i];
        if (c && c->frame == packet->frame && c->view == slot && c->entries) {
            box_gpu_terrain_feedback_init(gpu, (width + scale - 1u) / scale,
                (height + scale - 1u) / scale);
            box_gpu_terrain_feedback_record(gpu, encoder, packet, c, group, slot, depth);
        }
    }

done:
    return;
}

#endif
