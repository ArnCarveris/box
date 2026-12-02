/**
 * @file render/gpu_shadow_atlas.c
 * @brief The spot and point light shadow atlases of the webgpu backend.
 *
 * The casters the cull pass kept render into each atlas tile once per packet, a point light tile
 * once per octant, which the cull keeps per octant.
 */

#include "gpu_shadow.h"

#ifdef BOX_RENDER_WGPU

void box_gpu_atlas_free(
    box_gpu_atlas_t *a)
{
    BOX_GPU_RELEASE(a->view, wgpuTextureViewRelease);
    BOX_GPU_RELEASE(a->texture, wgpuTextureRelease);

    ecs_os_free(a);
}

void box_gpu_atlas_apply(
    box_gpu_t *gpu,
    box_render_resource_op_t op,
    uint32_t handle,
    const box_render_shadow_atlas_desc_t *desc)
{
    box_gpu_atlas_t *a = ecs_map_get_deref(&gpu->atlases, box_gpu_atlas_t, handle);
    if (a) {
        ecs_map_remove(&gpu->atlases, handle);
        box_gpu_atlas_free(a);
    }

    if (op == BOX_RENDER_DESTROY || !desc || desc->resolution < 1) {
        goto done;
    }

    uint32_t res = (uint32_t)desc->resolution;
    a = ecs_os_calloc_t(box_gpu_atlas_t);
    a->resolution = desc->resolution;
    a->texture = wgpuDeviceCreateTexture(gpu->device, &(WGPUTextureDescriptor){
        .usage = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_TextureBinding,
        .dimension = WGPUTextureDimension_2D,
        .size = { res, res, 1 },
        .format = BOX_GPU_SHADOW_FORMAT,
        .mipLevelCount = 1,
        .sampleCount = 1
    });
    a->view = wgpuTextureCreateView(a->texture, &(WGPUTextureViewDescriptor){
        .format = BOX_GPU_SHADOW_FORMAT,
        .dimension = WGPUTextureViewDimension_2D,
        .mipLevelCount = 1,
        .arrayLayerCount = 1,
        .aspect = WGPUTextureAspect_DepthOnly
    });
    ecs_map_insert_ptr(&gpu->atlases, handle, a);
done:
    return;
}

const box_gpu_atlas_t* box_gpu_atlas_of(
    box_gpu_t *gpu,
    const box_render_view_t *v,
    WGPUBuffer *tiles)
{
    const box_gpu_atlas_t *result = NULL;
    box_gpu_buffer_t *b = NULL;
    *tiles = NULL;
    if (!v->shadows.spots || !v->shadows.atlas) {
        goto done;
    }

    result = ecs_map_get_deref(&gpu->atlases, box_gpu_atlas_t, v->shadows.atlas);
    b = ecs_map_get_deref(&gpu->buffers, box_gpu_buffer_t, v->shadows.atlas);
    if (!result || !b || b->size < BOX_GPU_ATLAS_TILES_SIZE ||
        !(b->usage & BOX_RENDER_BUFFER_UNIFORM))
    {
        result = NULL;
        goto done;
    }

    *tiles = b->buffer;
done:
    return result;
}

void box_gpu_atlas_uniforms(
    box_gpu_t *gpu,
    const box_render_view_t *v,
    box_gpu_view_uniforms_t *u)
{
    const box_render_view_shadows_t *s = &v->shadows;
    WGPUBuffer tiles;
    if (!box_gpu_atlas_of(gpu, v, &tiles)) {
        goto done;
    }

    u->spot_config[0] = s->tiles < BOX_RENDER_SHADOW_TILES ? s->tiles : BOX_RENDER_SHADOW_TILES;
    u->spot_config[1] = (uint32_t)(s->filter_size > 0 ? s->filter_size : 1);
    u->spot_bias[0] = s->depth_bias;
    u->spot_bias[1] = s->normal_offset;
done:
    return;
}

/** Make the matrix buffer of the atlas tiles hold the uniforms of a packet and write them: a
 * block with the matrix of each spot light tile, a block with the light, the octant and the
 * planes of each octant of a point light tile.
 *
 * @param gpu The backend
 * @param packet The packet
 */
static void box_gpu_atlas_matrices(
    box_gpu_t *gpu,
    const box_render_packet_t *packet)
{
    int32_t i, o, count = ecs_vec_count(&packet->shadow_tiles), blocks = 0;
    int32_t capacity = gpu->atlas_capacity ? gpu->atlas_capacity : BOX_RENDER_SHADOW_TILES;
    ecs_vec_set_count_t(NULL, &gpu->atlas_blocks, int32_t, count);
    for (i = 0; i < count; i ++) {
        const box_render_shadow_tile_t *tile = ecs_vec_get_t(
            &packet->shadow_tiles, box_render_shadow_tile_t, i);
        *ecs_vec_get_t(&gpu->atlas_blocks, int32_t, i) = blocks;
        blocks += tile->projection == BOX_RENDER_SHADOW_OCTAHEDRAL
            ? BOX_RENDER_SHADOW_OCTANTS
            : 1;
    }

    ecs_vec_set_count_t(NULL, &gpu->atlas_data, uint8_t, blocks * BOX_GPU_CASCADE_STRIDE);
    ecs_os_memset(ecs_vec_first(&gpu->atlas_data), 0, blocks * BOX_GPU_CASCADE_STRIDE);
    for (i = 0; i < count; i ++) {
        const box_render_shadow_tile_t *tile = ecs_vec_get_t(
            &packet->shadow_tiles, box_render_shadow_tile_t, i);
        int32_t first = *ecs_vec_get_t(&gpu->atlas_blocks, int32_t, i);
        if (tile->projection != BOX_RENDER_SHADOW_OCTAHEDRAL) {
            uint8_t *block = ecs_vec_get_t(&gpu->atlas_data, uint8_t,
                first * BOX_GPU_CASCADE_STRIDE);
            ecs_os_memcpy(block, tile->matrix, sizeof(mat4));
            box_gpu_shadow_origin(packet->origin, block);
            continue;
        }

        for (o = 0; o < BOX_RENDER_SHADOW_OCTANTS; o ++) {
            float *u = (float*)ecs_vec_get_t(&gpu->atlas_data, uint8_t,
                (first + o) * BOX_GPU_CASCADE_STRIDE);
            u[16] = tile->position[0];
            u[17] = tile->position[1];
            u[18] = tile->position[2];
            u[19] = (float)o;
            u[20] = tile->near_;
            u[21] = tile->far_;
            box_gpu_shadow_origin(packet->origin, u);
        }
    }

    if (!gpu->atlas_buffer || blocks > gpu->atlas_capacity) {
        while (capacity < blocks) {
            capacity *= 2;
        }

        BOX_GPU_RELEASE(gpu->atlas_buffer, wgpuBufferRelease);

        gpu->atlas_capacity = capacity;
        gpu->atlas_buffer = wgpuDeviceCreateBuffer(gpu->device, &(WGPUBufferDescriptor){
            .usage = WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst,
            .size = (uint64_t)capacity * BOX_GPU_CASCADE_STRIDE
        });
    }

    wgpuQueueWriteBuffer(gpu->queue, gpu->atlas_buffer, 0, ecs_vec_first(&gpu->atlas_data),
        (size_t)blocks * BOX_GPU_CASCADE_STRIDE);
}

/** Get the backend atlas a packet atlas renders into.
 *
 * @param gpu The backend
 * @param a The atlas of the packet
 * @return The atlas, NULL when the backend lacks it at the resolution of the packet
 */
static box_gpu_atlas_t* box_gpu_atlas_target(
    box_gpu_t *gpu,
    const box_render_shadow_atlas_t *a)
{
    box_gpu_atlas_t *result = ecs_map_get_deref(&gpu->atlases, box_gpu_atlas_t, a->handle);

    return result && result->resolution == a->resolution ? result : NULL;
}

/** Decide which tiles of a packet render: those the packet flags, or every tile of an atlas
 * that cannot keep its tiles. The kept tiles of the atlases count as reused.
 *
 * An atlas cannot keep them when it was created since its last pass or a tile of that pass did
 * not render, when the shadow shader or the point light variant its tiles rendered with changed,
 * or when the backend lacks the pipeline that clears a tile.
 *
 * @param gpu The backend, after the shadow pipelines were brought up to date
 * @param packet The packet
 * @return Whether a tile renders
 */
static bool box_gpu_atlas_renders(
    box_gpu_t *gpu,
    const box_render_packet_t *packet)
{
    int32_t i, j, count = ecs_vec_count(&packet->shadow_tiles);
    bool result = false;
    ecs_vec_set_count_t(NULL, &gpu->atlas_renders, bool, count);
    bool *renders = ecs_vec_first(&gpu->atlas_renders);
    for (i = 0; i < count; i ++) {
        renders[i] = false;
    }

    for (i = 0; i < ecs_vec_count(&packet->shadow_atlases); i ++) {
        const box_render_shadow_atlas_t *a = ecs_vec_get_t(
            &packet->shadow_atlases, box_render_shadow_atlas_t, i);
        const box_gpu_atlas_t *atlas = box_gpu_atlas_target(gpu, a);
        const box_render_shadow_tile_t *tiles = ecs_vec_get_t(
            &packet->shadow_tiles, box_render_shadow_tile_t, a->first);
        bool point = false, all;
        if (!atlas) {
            continue;
        }

        for (j = 0; j < a->count; j ++) {
            point = point || tiles[j].projection == BOX_RENDER_SHADOW_OCTAHEDRAL;
        }

        all = !atlas->valid || !gpu->shadow_clear || atlas->revision != gpu->shadow_revision ||
            (point && (atlas->point_shader != gpu->shadow_point_shader ||
            atlas->point_revision != gpu->shadow_point_revision));
        all = all || box_gpu_grass_lights(gpu, packet, a->scene);
        for (j = 0; j < a->count; j ++) {
            renders[a->first + j] = all || tiles[j].render;
            result = result || renders[a->first + j];
            if (!renders[a->first + j]) {
                box_gpu_count(gpu, BOX_GPU_STAT_SHADOW_REUSED);
            }
        }
    }

    return result;
}

/** Record the render pass that draws the casters of each tile of an atlas that renders, within
 * the viewport of the tile; a point light tile draws the casters of each octant, skipping an
 * octant without any. No pass when no tile renders.
 *
 * When every tile renders the pass clears the atlas, else it loads it and clears each tile it
 * renders with gpu->shadow_clear, so the other tiles stay. The atlas then remembers the shadow
 * pipelines its tiles rendered with, and whether every tile that was to render did.
 *
 * @param gpu The backend
 * @param encoder The encoder
 * @param packet The packet
 * @param index Index of the atlas in the packet, the slot of the cull views of its tiles
 * @param group Binds the matrix buffer of the tiles
 * @param culled Whether the cull pass ran, false while the cull pipelines don't exist yet: the
 * tiles then get no casters and the atlas can't keep them
 */
static void box_gpu_atlas_pass(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    const box_render_packet_t *packet,
    int32_t index,
    WGPUBindGroup group,
    bool culled)
{
    const box_render_shadow_atlas_t *a = ecs_vec_get_t(
        &packet->shadow_atlases, box_render_shadow_atlas_t, index);
    box_gpu_atlas_t *atlas = box_gpu_atlas_target(gpu, a);
    WGPURenderPipeline point = box_gpu_shadow_point_pipeline(gpu);
    const bool *renders = ecs_vec_get_t(&gpu->atlas_renders, bool, a->first);
    int32_t i, o, rendered = 0;
    bool every = true, kept = true;
    if (!atlas) {
        goto done;
    }

    for (i = 0; i < a->count; i ++) {
        rendered += renders[i];
        every = every && renders[i];
    }

    if (!rendered) {
        goto done;
    }

    WGPURenderPassDepthStencilAttachment depth = {
        .view = atlas->view,
        .depthLoadOp = every ? WGPULoadOp_Clear : WGPULoadOp_Load,
        .depthStoreOp = WGPUStoreOp_Store,
        .depthClearValue = 0.0f
    };
    WGPURenderPassDescriptor desc = { .depthStencilAttachment = &depth };
    WGPURenderPassEncoder pass = box_gpu_render_pass(gpu, encoder, &desc, "shadow other");
    box_gpu_count(gpu, BOX_GPU_STAT_SHADOW_PASS);
    for (i = 0; i < a->count; i ++) {
        const box_render_shadow_tile_t *tile = ecs_vec_get_t(
            &packet->shadow_tiles, box_render_shadow_tile_t, a->first + i);
        int32_t block = *ecs_vec_get_t(&gpu->atlas_blocks, int32_t, a->first + i);
        bool octahedral = tile->projection == BOX_RENDER_SHADOW_OCTAHEDRAL;
        if (!renders[i]) {
            continue;
        }

        if (tile->size < 1 || tile->x < 0 || tile->y < 0 ||
            tile->x + tile->size > atlas->resolution || tile->y + tile->size > atlas->resolution)
        {
            continue;
        }

        if (octahedral && !point) {
            kept = false;
            continue;
        }

        wgpuRenderPassEncoderSetViewport(pass, (float)tile->x, (float)tile->y,
            (float)tile->size, (float)tile->size, 0.0f, 1.0f);
        wgpuRenderPassEncoderSetScissorRect(pass, (uint32_t)tile->x, (uint32_t)tile->y,
            (uint32_t)tile->size, (uint32_t)tile->size);
        if (!every) {
            wgpuRenderPassEncoderSetPipeline(pass, gpu->shadow_clear);
            wgpuRenderPassEncoderDraw(pass, 3, 1, 0, 0);
        }

        for (o = 0; o < (octahedral ? BOX_RENDER_SHADOW_OCTANTS : 1); o ++) {
            const box_gpu_cull_view_t *cv = box_gpu_cull_view(gpu, index,
                BOX_GPU_ATLAS_FRUSTUM(i, o));
            uint32_t offset = (uint32_t)((block + o) * BOX_GPU_CASCADE_STRIDE);
            if (!cv && !culled) {
                kept = false;
                continue;
            }

            if (cv && !cv->draw_count) {
                continue;
            }

            wgpuRenderPassEncoderSetBindGroup(pass, 0, group, 1, &offset);
            if (cv && octahedral) {
                kept = box_gpu_shadow_draw(gpu, pass, packet, cv, point,
                    gpu->shadow_point_cutout, true, true) && kept;
            } else if (cv) {
                kept = box_gpu_shadow_draw(gpu, pass, packet, cv, gpu->shadow,
                    gpu->shadow_cutout, false, true) && kept;
            }
        }

        box_gpu_count(gpu, BOX_GPU_STAT_SHADOW_TILE);
    }

    wgpuRenderPassEncoderEnd(pass);
    wgpuRenderPassEncoderRelease(pass);
    box_gpu_grass_atlas(gpu, encoder, packet, a, renders, atlas->view, atlas->resolution);
    atlas->valid = kept;
    atlas->revision = gpu->shadow_revision;
    atlas->point_shader = point ? gpu->shadow_point_shader : 0;
    atlas->point_revision = point ? gpu->shadow_point_revision : 0;
done:
    return;
}

/** Copy the draw arguments the cull of the tiles wrote and remember the draws of each tile, so
 * box_render_gpu_cull_tile can read what each tile kept. Runs only while the detail stats are
 * on (box_render_gpu_stats_detail).
 *
 * @param gpu The backend
 * @param encoder The encoder, after the cull dispatches
 * @param packet The packet
 */
static void box_gpu_atlas_counts(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    const box_render_packet_t *packet)
{
    box_gpu_cull_t *c = &gpu->cull;
    uint64_t size = (uint64_t)ecs_vec_count(&c->arg_data) * sizeof(uint32_t);
    int32_t i, j, o, d;
    ecs_vec_clear(&gpu->atlas_reads);
    if (!size || !c->args) {
        goto done;
    }

    for (i = 0; i < ecs_vec_count(&packet->shadow_atlases); i ++) {
        const box_render_shadow_atlas_t *a = ecs_vec_get_t(
            &packet->shadow_atlases, box_render_shadow_atlas_t, i);
        for (j = 0; j < a->count; j ++) {
            for (o = 0; o < BOX_RENDER_SHADOW_OCTANTS; o ++) {
                const box_gpu_cull_view_t *cv = box_gpu_cull_view(gpu, i,
                    BOX_GPU_ATLAS_FRUSTUM(j, o));
                for (d = 0; cv && d < cv->draw_count; d ++) {
                    const box_gpu_cull_draw_t *draw = ecs_vec_get_t(
                        &c->draws, box_gpu_cull_draw_t, cv->first_draw + d);
                    if (draw->skip) {
                        continue;
                    }

                    *ecs_vec_append_t(NULL, &gpu->atlas_reads, box_gpu_atlas_read_t) =
                        (box_gpu_atlas_read_t){ a->first + j, draw->args, draw->count };
                }
            }
        }
    }

    if (!gpu->atlas_counts || gpu->atlas_counts_size < size) {
        BOX_GPU_RELEASE(gpu->atlas_counts, wgpuBufferRelease);

        gpu->atlas_counts = wgpuDeviceCreateBuffer(gpu->device, &(WGPUBufferDescriptor){
            .usage = WGPUBufferUsage_CopyDst | WGPUBufferUsage_CopySrc,
            .size = size
        });
        gpu->atlas_counts_size = size;
    }

    wgpuCommandEncoderCopyBufferToBuffer(encoder, c->args, 0, gpu->atlas_counts, 0, size);
done:
    return;
}

void box_gpu_atlas_render(
    box_gpu_t *gpu,
    const box_render_packet_t *packet)
{
    int32_t i, count = ecs_vec_count(&packet->shadow_atlases);
    WGPURenderPipeline pipeline = NULL;
    bool detail;
    ecs_vec_clear(&gpu->atlas_reads);
    if (!count || !ecs_vec_count(&packet->shadow_tiles)) {
        goto done;
    }

    ecs_os_mutex_lock(gpu->lock);
    gpu->shadow_core = gpu->shadow_core_request;
    detail = gpu->stats_detail;
    ecs_os_mutex_unlock(gpu->lock);
    pipeline = box_gpu_shadow_pipeline(gpu);
    if (!pipeline) {
        goto done;
    }

    box_gpu_shadow_point_pipeline(gpu);
    if (!box_gpu_atlas_renders(gpu, packet)) {
        goto done;
    }

    box_gpu_atlas_matrices(gpu, packet);
    box_gpu_cull_reset(gpu);
    for (i = 0; i < count; i ++) {
        const box_render_shadow_atlas_t *a = ecs_vec_get_t(
            &packet->shadow_atlases, box_render_shadow_atlas_t, i);
        if (box_gpu_atlas_target(gpu, a)) {
            box_gpu_cull_casters_add(gpu, packet, a->scene, i, ecs_vec_get_t(
                &packet->shadow_tiles, box_render_shadow_tile_t, a->first),
                ecs_vec_get_t(&gpu->atlas_renders, bool, a->first), a->count);
        }
    }

    box_gpu_cull_upload(gpu);
    WGPUBindGroupEntry entry = {
        .binding = 0, .buffer = gpu->atlas_buffer, .size = BOX_GPU_SHADOW_UNIFORM_SIZE
    };
    WGPUBindGroup group = wgpuDeviceCreateBindGroup(gpu->device, &(WGPUBindGroupDescriptor){
        .layout = gpu->shadow_layout,
        .entryCount = 1,
        .entries = &entry
    });
    WGPUCommandEncoder encoder = wgpuDeviceCreateCommandEncoder(gpu->device, NULL);
    box_gpu_cull_record_all(gpu, encoder, NULL);
    bool culled = !ecs_vec_count(&gpu->cull.views) || (gpu->cull.bound && gpu->cull.parallel);
    if (detail) {
        box_gpu_atlas_counts(gpu, encoder, packet);
    }

    for (i = 0; i < count; i ++) {
        box_gpu_atlas_pass(gpu, encoder, packet, i, group, culled);
    }

    box_gpu_submit(gpu, encoder);
    wgpuBindGroupRelease(group);
done:
    return;
}

#endif
