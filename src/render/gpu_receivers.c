/**
 * @file render/gpu_receivers.c
 * @brief Receiver masks that cull the casters of a cascade whose shadow falls on nothing drawn.
 *
 * A cascade projects along the light, so a caster shadows only the texels its x and y cover:
 * receivers.wgsl marks the texels the surfaces of the depth prepass fall in, by blocks of pixels,
 * and the cull keeps the casters over a marked texel (Bittner et al. 2011, Shadow Caster Culling).
 */

#include "gpu.h"
#include "gpu_cull.h"
#include "gpu_grass.h"
#include "gpu_particle.h"
#include "gpu_shadow.h"

#ifdef BOX_RENDER_WGPU

/** Smallest size of a receiver buffer in bytes */
#define BOX_GPU_RECEIVERS_MIN_SIZE (4096)

/** Pixels along each axis a workgroup of receivers_reduce covers */
#define BOX_GPU_RECEIVERS_TILE (32)

/** Pixels along each axis of a block, as RECEIVER_BLOCK of receivers.wgsl */
#define BOX_GPU_RECEIVERS_BLOCK (8)

/** Words a workgroup of receivers_store and receivers_fill copies */
#define BOX_GPU_RECEIVERS_GROUP (64)

/** Frames a bind group of the mask passes stays unused before it is released */
#define BOX_GPU_RECEIVERS_IDLE (4)

/** Create the receivers texture with rows for a number of views.
 *
 * @param gpu The backend
 * @param views The views
 */
static void box_gpu_receivers_texture(
    box_gpu_t *gpu,
    int32_t views)
{
    box_gpu_receivers_t *r = &gpu->cull->receivers;
    uint32_t rows = (uint32_t)(views > 0 ? views : 1) *
        (BOX_GPU_RECEIVER_VIEW_WORDS / BOX_GPU_RECEIVER_STRIDE);
    if (r->texture && rows <= r->rows) {
        goto done;
    }

    BOX_GPU_RELEASE(r->view, wgpuTextureViewRelease);
    BOX_GPU_RELEASE(r->texture, wgpuTextureRelease);
    r->rows = rows;
    r->texture = wgpuDeviceCreateTexture(gpu->device, &(WGPUTextureDescriptor){
        .usage = WGPUTextureUsage_TextureBinding | WGPUTextureUsage_StorageBinding,
        .dimension = WGPUTextureDimension_2D,
        .size = { BOX_GPU_RECEIVER_STRIDE, rows, 1 },
        .format = WGPUTextureFormat_R32Uint,
        .mipLevelCount = 1,
        .sampleCount = 1
    });
    r->view = wgpuTextureCreateView(r->texture, NULL);
done:
    return;
}

void box_gpu_receivers_init(
    box_gpu_t *gpu)
{
    box_gpu_receivers_t *r = &gpu->cull->receivers;
    WGPUBindGroupLayoutEntry entries[9] = {
        box_gpu_entry_dynamic(15, WGPUShaderStage_Compute,
            sizeof(box_gpu_receivers_uniforms_t)),
        box_gpu_entry_texture(16, WGPUShaderStage_Compute, WGPUTextureSampleType_Depth,
            WGPUTextureViewDimension_2D),
        box_gpu_entry_storage(17, WGPUShaderStage_Compute),
        box_gpu_entry_storage_texture(18, WGPUShaderStage_Compute,
            WGPUStorageTextureAccess_WriteOnly, WGPUTextureFormat_R32Uint,
            WGPUTextureViewDimension_2D),
        box_gpu_entry_texture(20, WGPUShaderStage_Compute, WGPUTextureSampleType_Depth,
            WGPUTextureViewDimension_2D),
        box_gpu_entry_storage(23, WGPUShaderStage_Compute),
        box_gpu_entry_storage(24, WGPUShaderStage_Compute),
        box_gpu_entry_storage(25, WGPUShaderStage_Compute),
        box_gpu_entry_texture(26, WGPUShaderStage_Compute,
            WGPUTextureSampleType_UnfilterableFloat, WGPUTextureViewDimension_2D)
    };
    r->layout = box_gpu_bind_layout_create(gpu,
        &(WGPUBindGroupLayoutDescriptor){ .entryCount = 9, .entries = entries });
    r->wide_args = wgpuDeviceCreateBuffer(gpu->device, &(WGPUBufferDescriptor){
        .usage = WGPUBufferUsage_Storage | WGPUBufferUsage_Indirect | WGPUBufferUsage_CopyDst,
        .size = 4 * sizeof(uint32_t)
    });
    r->no_args = wgpuDeviceCreateBuffer(gpu->device, &(WGPUBufferDescriptor){
        .usage = WGPUBufferUsage_Storage,
        .size = 4 * sizeof(uint32_t)
    });
    r->pipeline_layout = box_gpu_pipeline_layout1(gpu, r->layout);
    WGPUBindGroupLayoutEntry grass[5] = {
        entries[0], entries[2],
        box_gpu_entry_readonly(21, WGPUShaderStage_Compute, 0),
        box_gpu_entry_readonly(22, WGPUShaderStage_Compute, 64),
        box_gpu_entry_readonly(27, WGPUShaderStage_Compute, 0)
    };
    r->grass_layout = box_gpu_bind_layout_create(gpu,
        &(WGPUBindGroupLayoutDescriptor){ .entryCount = 5, .entries = grass });
    r->grass_pipeline_layout = box_gpu_pipeline_layout1(gpu, r->grass_layout);
    r->no_depth = wgpuDeviceCreateTexture(gpu->device, &(WGPUTextureDescriptor){
        .usage = WGPUTextureUsage_TextureBinding,
        .dimension = WGPUTextureDimension_2D,
        .size = { 1, 1, 1 },
        .format = WGPUTextureFormat_Depth32Float,
        .mipLevelCount = 1,
        .sampleCount = 1
    });
    r->no_depth_view = wgpuTextureCreateView(r->no_depth, NULL);
    ecs_vec_init_t(NULL, &r->views, box_gpu_receivers_view_t, 0);
    ecs_vec_init_t(NULL, &r->uniform_data, uint8_t, 0);
    ecs_vec_init_t(NULL, &r->groups, box_gpu_cached_group_t, 0);
    ecs_vec_init_t(NULL, &r->grass_groups, box_gpu_cached_group_t, 0);
    ecs_vec_init_t(NULL, &r->placed, box_gpu_grass_placed_t, 0);
    box_gpu_receivers_texture(gpu, 1);
}

void box_gpu_receivers_fini(
    box_gpu_t *gpu)
{
    box_gpu_receivers_t *r = &gpu->cull->receivers;
    box_gpu_groups_fini(&r->groups);
    box_gpu_groups_fini(&r->grass_groups);
    box_gpu_compute_set_release(&r->pipelines);
    ecs_vec_fini_t(NULL, &r->placed, box_gpu_grass_placed_t);
    ecs_vec_fini_t(NULL, &r->views, box_gpu_receivers_view_t);
    ecs_vec_fini_t(NULL, &r->uniform_data, uint8_t);
    BOX_GPU_RELEASE(r->view, wgpuTextureViewRelease);
    BOX_GPU_RELEASE(r->texture, wgpuTextureRelease);
    BOX_GPU_RELEASE(r->depth_view, wgpuTextureViewRelease);
    BOX_GPU_RELEASE(r->depth, wgpuTextureRelease);
    BOX_GPU_RELEASE(r->no_depth_view, wgpuTextureViewRelease);
    BOX_GPU_RELEASE(r->no_depth, wgpuTextureRelease);
    BOX_GPU_RELEASE(r->masks, wgpuBufferRelease);
    BOX_GPU_RELEASE(r->blocks, wgpuBufferRelease);
    BOX_GPU_RELEASE(r->wide, wgpuBufferRelease);
    BOX_GPU_RELEASE(r->wide_args, wgpuBufferRelease);
    BOX_GPU_RELEASE(r->no_args, wgpuBufferRelease);
    BOX_GPU_RELEASE(r->uniforms, wgpuBufferRelease);
    BOX_GPU_RELEASE(r->grass_pipeline_layout, wgpuPipelineLayoutRelease);
    BOX_GPU_RELEASE(r->grass_layout, wgpuBindGroupLayoutRelease);
    BOX_GPU_RELEASE(r->pipeline_layout, wgpuPipelineLayoutRelease);
    BOX_GPU_RELEASE(r->layout, wgpuBindGroupLayoutRelease);
}

/** Get the texels of the level of the depth pyramid of a view that receivers_hiz marks the masks
 * from, an invocation each: the finest level of the first four whose texels hold at least a block
 * of BOX_GPU_RECEIVERS_BLOCK pixels on each axis, as the shader picks it.
 *
 * @param hiz The pyramid
 * @param width Width of the depth of the view
 * @param height Height of the depth of the view
 * @return The texels
 */
static uint32_t box_gpu_receivers_hiz_texels(
    const box_gpu_hiz_t *hiz,
    uint32_t width,
    uint32_t height)
{
    uint32_t level = 0, levels = hiz->levels < 4 ? hiz->levels : 4;
    while (level + 1 < levels &&
        (width << (level + 1)) <= hiz->width * BOX_GPU_RECEIVERS_BLOCK &&
        (height << (level + 1)) <= hiz->height * BOX_GPU_RECEIVERS_BLOCK)
    {
        level ++;
    }

    uint32_t w = hiz->width >> level, h = hiz->height >> level;

    return (w ? w : 1) * (h ? h : 1);
}

void box_gpu_receivers_begin(
    box_gpu_t *gpu)
{
    box_gpu_receivers_t *r = &gpu->cull->receivers;
    ecs_vec_clear(&r->views);
    ecs_vec_clear(&r->uniform_data);
    box_gpu_groups_sweep(&r->groups, gpu->cull->frame - BOX_GPU_RECEIVERS_IDLE);
    box_gpu_groups_sweep(&r->grass_groups, gpu->cull->frame - BOX_GPU_RECEIVERS_IDLE);
    box_gpu_compute_entry_t entries[BOX_GPU_RECEIVERS_PIPELINES] = {
        [BOX_GPU_RECEIVERS_REDUCE] = { r->pipeline_layout, "receivers_reduce" },
        [BOX_GPU_RECEIVERS_BLOCKS] = { r->pipeline_layout, "receivers_blocks" },
        [BOX_GPU_RECEIVERS_WIDE] = { r->pipeline_layout, "receivers_wide" },
        [BOX_GPU_RECEIVERS_STORE] = { r->pipeline_layout, "receivers_store" },
        [BOX_GPU_RECEIVERS_FILL] = { r->pipeline_layout, "receivers_fill" },
        [BOX_GPU_RECEIVERS_GRASS] = { r->grass_pipeline_layout, "receivers_grass" },
        [BOX_GPU_RECEIVERS_BLENDED] = { r->pipeline_layout, "receivers_blended" },
        [BOX_GPU_RECEIVERS_HIZ] = { r->pipeline_layout, "receivers_hiz" }
    };
    box_gpu_compute_set_update(gpu, &r->pipelines, BOX_RENDER_SHADER_RECEIVERS, entries,
        BOX_GPU_RECEIVERS_PIPELINES);
}

int32_t box_gpu_receivers_add(
    box_gpu_t *gpu,
    const box_render_view_t *v,
    int32_t slot,
    mat4 inv_view_proj,
    const box_gpu_view_uniforms_t *u,
    float reach)
{
    box_gpu_receivers_t *r = &gpu->cull->receivers;
    const box_render_view_shadows_t *s = &v->shadows;
    int32_t result = ecs_vec_count(&r->views), i;
    box_gpu_receivers_view_t *rv = ecs_vec_append_t(NULL, &r->views, box_gpu_receivers_view_t);
    rv->slot = slot;
    rv->cascades = s->cascades;
    box_gpu_receivers_uniforms_t *ru = (box_gpu_receivers_uniforms_t*)ecs_vec_grow_t(
        NULL, &r->uniform_data, uint8_t, (int32_t)BOX_GPU_RECEIVERS_STRIDE);
    ecs_os_memset(ru, 0, (ecs_size_t)BOX_GPU_RECEIVERS_STRIDE);
    float margin = box_gpu_shadow_margin(s->filter_size, s->normal_offset);
    uint32_t grow = (uint32_t)ceilf(margin * (float)BOX_GPU_RECEIVER_TEXELS /
        (float)(s->resolution > 0 ? s->resolution : 1)) + 1;
    for (i = 0; i < s->cascades; i ++) {
        glm_mat4_copy(ECS_CONST_CAST(vec4*, u->shadow_matrix[i]), ru->cascades[i]);
        glm_mat4_mul(ru->cascades[i], inv_view_proj, ru->clip[i]);
        vec4 *m = ru->cascades[i];
        float scale = glm_max(glm_max(
            sqrtf(m[0][0] * m[0][0] + m[1][0] * m[1][0] + m[2][0] * m[2][0]),
            sqrtf(m[0][1] * m[0][1] + m[1][1] * m[1][1] + m[2][1] * m[2][1])),
            u->shadow_depth[i] *
            sqrtf(m[0][2] * m[0][2] + m[1][2] * m[1][2] + m[2][2] * m[2][2]));
        float behind = glm_max(reach, 0.0f) * scale;
        ru->grow[i] = grow + (uint32_t)ceilf(behind * 0.5f * (float)BOX_GPU_RECEIVER_TEXELS);
        ru->slack[i] = 2.0f / (float)BOX_GPU_RECEIVER_TEXELS + behind;
        ru->scale[i] = scale;
        ru->depth[i] = u->shadow_depth[i];
    }

    ru->edge[0] = u->shadow_edge[0];
    ru->edge[1] = u->shadow_edge[1];

    float distance = u->shadow_params[1];
    glm_vec4_copy(ECS_CONST_CAST(float*, u->shadow_plane), ru->plane);
    for (i = 0; i < 4; i ++) {
        ru->plane_clip[i] = glm_vec4_dot(ru->plane, inv_view_proj[i]);
        ru->world_w[i] = inv_view_proj[i][3];
    }

    ru->info[0] = (uint32_t)s->cascades;
    ru->info[1] = (uint32_t)result * BOX_GPU_RECEIVER_VIEW_WORDS;
    ru->info[2] = (uint32_t)result * (BOX_GPU_RECEIVER_VIEW_WORDS / BOX_GPU_RECEIVER_STRIDE);
    ecs_os_memcpy(&ru->info[3], &distance, ECS_SIZEOF(float));

    return result;
}

void box_gpu_receivers_upload(
    box_gpu_t *gpu)
{
    box_gpu_receivers_t *r = &gpu->cull->receivers;
    int32_t views = ecs_vec_count(&r->views);
    box_gpu_receivers_texture(gpu, views);
    if (!views) {
        goto done;
    }

    box_gpu_buffer_reserve(gpu, &r->masks, &r->masks_size,
        (uint64_t)views * BOX_GPU_RECEIVER_VIEW_WORDS * sizeof(uint32_t),
        WGPUBufferUsage_Storage | WGPUBufferUsage_CopyDst, BOX_GPU_RECEIVERS_MIN_SIZE);
    box_gpu_buffer_reserve(gpu, &r->uniforms, &r->uniforms_size,
        (uint64_t)ecs_vec_count(&r->uniform_data),
        WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst, BOX_GPU_RECEIVERS_MIN_SIZE);
    box_gpu_queue_write_buffer(gpu->queue, r->uniforms, 0, ecs_vec_first(&r->uniform_data),
        (size_t)ecs_vec_count(&r->uniform_data));
done:
    return;
}

WGPUTextureView box_gpu_receivers_depth(
    box_gpu_t *gpu,
    uint32_t width,
    uint32_t height)
{
    box_gpu_receivers_t *r = &gpu->cull->receivers;
    if (!r->depth || r->depth_width != width || r->depth_height != height) {
        BOX_GPU_RELEASE(r->depth_view, wgpuTextureViewRelease);
        BOX_GPU_RELEASE(r->depth, wgpuTextureRelease);
        r->depth = wgpuDeviceCreateTexture(gpu->device, &(WGPUTextureDescriptor){
            .usage = WGPUTextureUsage_TextureBinding | WGPUTextureUsage_RenderAttachment,
            .dimension = WGPUTextureDimension_2D,
            .size = { width, height, 1 },
            .format = BOX_GPU_DEPTH_FORMAT,
            .mipLevelCount = 1,
            .sampleCount = 1
        });
        r->depth_view = wgpuTextureCreateView(r->depth, NULL);
        r->depth_width = width;
        r->depth_height = height;
    }

    return r->depth_view;
}

void box_gpu_receivers_record(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    WGPUTextureView depth,
    WGPUTextureView blended,
    uint32_t width,
    uint32_t height,
    int32_t slot)
{
    box_gpu_cull_t *c = gpu->cull;
    box_gpu_receivers_t *r = &c->receivers;
    const box_gpu_receivers_view_t *rv = NULL;
    int32_t i;
    for (i = 0; i < ecs_vec_count(&r->views); i ++) {
        rv = ecs_vec_get_t(&r->views, box_gpu_receivers_view_t, i);
        if (rv->slot == slot) {
            break;
        }

        rv = NULL;
    }

    WGPUComputePipeline reduce = box_gpu_compute_set_pipeline(&r->pipelines,
        BOX_GPU_RECEIVERS_REDUCE);
    WGPUComputePipeline blocks = box_gpu_compute_set_pipeline(&r->pipelines,
        BOX_GPU_RECEIVERS_BLOCKS);
    WGPUComputePipeline wide = box_gpu_compute_set_pipeline(&r->pipelines,
        BOX_GPU_RECEIVERS_WIDE);
    WGPUComputePipeline store = box_gpu_compute_set_pipeline(&r->pipelines,
        depth ? BOX_GPU_RECEIVERS_STORE : BOX_GPU_RECEIVERS_FILL);
    WGPUComputePipeline grass = box_gpu_compute_set_pipeline(&r->pipelines,
        BOX_GPU_RECEIVERS_GRASS);
    WGPUComputePipeline from_blended = box_gpu_compute_set_pipeline(&r->pipelines,
        BOX_GPU_RECEIVERS_BLENDED);
    WGPUComputePipeline from_hiz = box_gpu_compute_set_pipeline(&r->pipelines,
        BOX_GPU_RECEIVERS_HIZ);
    const box_gpu_cull_view_t *cv = box_gpu_cull_view(gpu, slot, -1);
    const box_gpu_hiz_t *hiz = cv && cv->hiz && cv->hiz->built && !cv->hiz->freeze
        ? cv->hiz : NULL;
    if (!rv || !reduce || !blocks || !wide || !store || !grass || !from_blended ||
        !from_hiz || !r->masks)
    {
        goto done;
    }

    uint32_t offset = (uint32_t)i * BOX_GPU_RECEIVERS_STRIDE;
    uint32_t words = (uint32_t)rv->cascades * BOX_GPU_RECEIVER_WORDS;
    uint64_t first = (uint64_t)i * BOX_GPU_RECEIVER_VIEW_WORDS * sizeof(uint32_t);
    uint32_t count = ((width + BOX_GPU_RECEIVERS_BLOCK - 1) / BOX_GPU_RECEIVERS_BLOCK) *
        ((height + BOX_GPU_RECEIVERS_BLOCK - 1) / BOX_GPU_RECEIVERS_BLOCK);
    box_gpu_buffer_reserve(gpu, &r->blocks, &r->blocks_size,
        (uint64_t)(count ? count : 1) * 2 * sizeof(uint32_t), WGPUBufferUsage_Storage,
        BOX_GPU_RECEIVERS_MIN_SIZE);
    box_gpu_buffer_reserve(gpu, &r->wide, &r->wide_size,
        (uint64_t)(count + 1) * sizeof(uint32_t),
        WGPUBufferUsage_Storage | WGPUBufferUsage_CopyDst, BOX_GPU_RECEIVERS_MIN_SIZE);
    WGPUBindGroupEntry entries[9] = {
        { .binding = 15, .buffer = r->uniforms, .size = sizeof(box_gpu_receivers_uniforms_t) },
        { .binding = 16, .textureView = depth ? depth : r->no_depth_view },
        { .binding = 17, .buffer = r->masks, .size = r->masks_size },
        { .binding = 18, .textureView = r->view },
        { .binding = 20, .textureView = blended ? blended : (depth ? depth : r->no_depth_view) },
        { .binding = 23, .buffer = r->blocks, .size = r->blocks_size },
        { .binding = 24, .buffer = r->wide, .size = r->wide_size },
        { .binding = 25, .buffer = r->wide_args, .size = 4 * sizeof(uint32_t) },
        { .binding = 26, .textureView = hiz ? hiz->view : c->empty_hiz_view }
    };
    wgpuCommandEncoderClearBuffer(encoder, r->masks, first,
        (uint64_t)words * sizeof(uint32_t));
    wgpuCommandEncoderClearBuffer(encoder, r->wide, 0, sizeof(uint32_t));
    wgpuCommandEncoderClearBuffer(encoder, r->wide_args, 0, 4 * sizeof(uint32_t));
    WGPUComputePassEncoder pass = box_gpu_compute_pass(gpu, encoder, NULL, "receivers");
    if (depth && hiz) {
        box_gpu_compute_bind_group(pass, 0, box_gpu_group_find(gpu, &r->groups, c->frame,
            r->layout, entries, 9), 1, &offset);
        if (blended) {
            box_gpu_compute_bind_pipeline(pass, from_blended);
            box_gpu_compute_dispatch(pass,
                (width + BOX_GPU_RECEIVERS_TILE - 1) / BOX_GPU_RECEIVERS_TILE,
                (height + BOX_GPU_RECEIVERS_TILE - 1) / BOX_GPU_RECEIVERS_TILE, 1);
            box_gpu_compute_bind_pipeline(pass, blocks);
            box_gpu_compute_dispatch(pass,
                (count + BOX_GPU_RECEIVERS_GROUP - 1) / BOX_GPU_RECEIVERS_GROUP, 1, 1);
        }

        uint32_t texels = box_gpu_receivers_hiz_texels(hiz, width, height);
        box_gpu_compute_bind_pipeline(pass, from_hiz);
        box_gpu_compute_dispatch(pass,
            (texels + BOX_GPU_RECEIVERS_GROUP - 1) / BOX_GPU_RECEIVERS_GROUP, 1, 1);
        if (blended) {
            entries[7].buffer = r->no_args;
            box_gpu_compute_bind_group(pass, 0, box_gpu_group_find(gpu, &r->groups, c->frame,
                r->layout, entries, 9), 1, &offset);
            box_gpu_compute_bind_pipeline(pass, wide);
            box_gpu_compute_dispatch_indirect(pass, r->wide_args, 0);
        }
    } else if (depth) {
        box_gpu_compute_bind_group(pass, 0, box_gpu_group_find(gpu, &r->groups, c->frame,
            r->layout, entries, 9), 1, &offset);
        box_gpu_compute_bind_pipeline(pass, reduce);
        box_gpu_compute_dispatch(pass,
            (width + BOX_GPU_RECEIVERS_TILE - 1) / BOX_GPU_RECEIVERS_TILE,
            (height + BOX_GPU_RECEIVERS_TILE - 1) / BOX_GPU_RECEIVERS_TILE, 1);
        box_gpu_compute_bind_pipeline(pass, blocks);
        box_gpu_compute_dispatch(pass,
            (count + BOX_GPU_RECEIVERS_GROUP - 1) / BOX_GPU_RECEIVERS_GROUP, 1, 1);
        entries[7].buffer = r->no_args;
        box_gpu_compute_bind_group(pass, 0, box_gpu_group_find(gpu, &r->groups, c->frame,
            r->layout, entries, 9), 1, &offset);
        box_gpu_compute_bind_pipeline(pass, wide);
        box_gpu_compute_dispatch_indirect(pass, r->wide_args, 0);
    }

    entries[7].buffer = r->no_args;

    box_gpu_grass_placed(gpu, &r->placed);
    for (i = 0; depth && i < ecs_vec_count(&r->placed); i ++) {
        const box_gpu_grass_placed_t *g = ecs_vec_get_t(&r->placed, box_gpu_grass_placed_t, i);
        WGPUBindGroupEntry blades[5] = {
            entries[0], entries[2],
            { .binding = 21, .buffer = g->blades, .size = g->size },
            { .binding = 22, .buffer = g->state, .size = 64 },
            { .binding = 27, .buffer = g->instances, .size = g->instances_size }
        };
        box_gpu_compute_bind_group(pass, 0, box_gpu_group_find(gpu, &r->grass_groups, c->frame,
            r->grass_layout, blades, 5), 1, &offset);
        box_gpu_compute_bind_pipeline(pass, grass);
        box_gpu_compute_dispatch(pass, (g->capacity + BOX_GPU_RECEIVERS_GROUP - 1) /
            BOX_GPU_RECEIVERS_GROUP, BOX_GRASS_LODS, 1);
    }

    box_gpu_particles_receivers(gpu, pass, slot, r->uniforms, offset, r->masks, r->masks_size);
    entries[1].textureView = r->no_depth_view;
    entries[4].textureView = r->no_depth_view;
    WGPUBindGroup group = box_gpu_group_find(gpu, &r->groups, c->frame, r->layout, entries, 9);
    box_gpu_compute_bind_group(pass, 0, group, 1, &offset);
    box_gpu_compute_bind_pipeline(pass, store);
    box_gpu_compute_dispatch(pass,
        (words + BOX_GPU_RECEIVERS_GROUP - 1) / BOX_GPU_RECEIVERS_GROUP, 1, 1);
    box_gpu_compute_pass_end(pass);
done:
    return;
}

#endif
