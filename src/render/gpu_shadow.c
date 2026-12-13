/**
 * @file render/gpu_shadow.c
 * @brief Cascaded shadow maps of the webgpu backend: their uniforms, stores and passes.
 *
 * The casters the cull pass kept render with etc/shaders/shadow.wgsl, depth only and reversed Z,
 * into each cascade before its view draws (gpu_shadow_pipeline.c). Spot and point lights render
 * into atlases (gpu_shadow_atlas.c), probe captures into a map of their own (gpu_shadow_capture.c).
 */

#include "gpu_shadow.h"
#include "gpu_cull.h"
#include "gpu_grass.h"
#include "gpu_texture.h"
#include "shadows.h"
#include <math.h>

#ifdef BOX_RENDER_WGPU

void box_gpu_shadow_init(
    box_gpu_t *gpu)
{
    WGPUBindGroupLayoutEntry entry = box_gpu_entry_dynamic(0,
        WGPUShaderStage_Vertex | WGPUShaderStage_Fragment, BOX_GPU_SHADOW_UNIFORM_SIZE);
    WGPUBindGroupLayoutDescriptor layout = { .entryCount = 1, .entries = &entry };
    WGPUSamplerDescriptor sampler = {
        .addressModeU = WGPUAddressMode_ClampToEdge,
        .addressModeV = WGPUAddressMode_ClampToEdge,
        .addressModeW = WGPUAddressMode_ClampToEdge,
        .magFilter = WGPUFilterMode_Linear,
        .minFilter = WGPUFilterMode_Linear,
        .mipmapFilter = WGPUMipmapFilterMode_Nearest,
        .lodMinClamp = 0.0f,
        .lodMaxClamp = 1.0f,
        .compare = WGPUCompareFunction_GreaterEqual,
        .maxAnisotropy = 1
    };
    gpu->shadows = ecs_os_calloc_t(box_gpu_shadows_t);
    gpu->shadows->layout = box_gpu_bind_layout_create(gpu, &layout);
    WGPUBindGroupLayout groups[3] = {
        gpu->shadows->layout, gpu->instance_layout, gpu->material_layout
    };
    gpu->shadows->pipeline_layout = box_gpu_layout_get(gpu, groups, 3);
    gpu->shadows->clear_layout = box_gpu_pipeline_layout_create(gpu,
        &(WGPUPipelineLayoutDescriptor){ .bindGroupLayoutCount = 0 });
    gpu->shadows->sampler = box_gpu_sampler(gpu, &sampler);
    gpu->shadows->empty_view = box_gpu_placeholder_view(gpu, &(box_gpu_placeholder_t){
        .format = BOX_GPU_SHADOW_FORMAT,
        .dimension = WGPUTextureViewDimension_2DArray
    });
    gpu->shadows->no_atlas_view = box_gpu_placeholder_view(gpu, &(box_gpu_placeholder_t){
        .format = BOX_GPU_SHADOW_FORMAT
    });
    gpu->shadows->no_tiles = wgpuDeviceCreateBuffer(gpu->device, &(WGPUBufferDescriptor){
        .usage = WGPUBufferUsage_Uniform,
        .size = BOX_GPU_ATLAS_TILES_SIZE
    });
    ecs_vec_init_t(NULL, &gpu->shadows->cascade_stores, box_gpu_cascade_store_t, 0);
    ecs_vec_init_t(NULL, &gpu->shadows->cascade_slots, box_gpu_cascade_slot_t, 0);
    ecs_vec_init_t(NULL, &gpu->shadows->atlas_blocks, int32_t, 0);
    ecs_vec_init_t(NULL, &gpu->shadows->atlas_renders, bool, 0);
    ecs_vec_init_t(NULL, &gpu->shadows->atlas_reads, box_gpu_atlas_read_t, 0);
    ecs_vec_init_t(NULL, &gpu->shadows->capture_blocks.data, uint8_t, 0);
    ecs_vec_init_t(NULL, &gpu->shadows->tile_blocks.data, uint8_t, 0);
    ecs_vec_init_t(NULL, &gpu->shadows->cascade_blocks.data, uint8_t, 0);
    ecs_map_init(&gpu->shadows->atlases, NULL);
}

/** Release a shadow map and its views.
 *
 * @param map The shadow map
 */
static void box_gpu_shadow_map_free(
    box_gpu_shadow_map_t *map)
{
    int32_t i;
    for (i = 0; i < BOX_RENDER_SHADOW_CASCADES; i ++) {
        BOX_GPU_RELEASE(map->layers[i], wgpuTextureViewRelease);
    }

    BOX_GPU_RELEASE(map->array, wgpuTextureViewRelease);
    BOX_GPU_RELEASE(map->texture, wgpuTextureRelease);
    map->resolution = 0;
    map->cascades = 0;
}

/** Release the shadow map of a cascade store and the views of its cascades.
 *
 * @param store The store
 */
static void box_gpu_cascade_store_free(
    box_gpu_cascade_store_t *store)
{
    box_gpu_shadow_map_free(&store->map);
    BOX_GPU_RELEASE(store->casters, wgpuTextureRelease);
    BOX_GPU_RELEASE(store->received, wgpuBufferRelease);
    store->valid = 0;
    store->casters_valid = 0;
}

/** Release the shadow map of the probe captures and its uniform buffer.
 *
 * @param gpu The backend
 */
static void box_gpu_shadow_capture_free(
    box_gpu_t *gpu)
{
    box_gpu_shadow_blocks_fini(&gpu->shadows->capture_blocks);
    box_gpu_shadow_map_free(&gpu->shadows->capture_map);
}

void box_gpu_shadow_fini(
    box_gpu_t *gpu)
{
    int32_t i;
    if (!gpu->shadows) {
        goto done;
    }

    ecs_map_iter_t it = ecs_map_iter(&gpu->shadows->atlases);
    while (ecs_map_next(&it)) {
        box_gpu_atlas_free(ecs_map_ptr(&it));
    }

    ecs_map_fini(&gpu->shadows->atlases);
    box_gpu_shadow_map_free(&gpu->shadows->map);
    for (i = 0; i < ecs_vec_count(&gpu->shadows->cascade_stores); i ++) {
        box_gpu_cascade_store_free(ecs_vec_get_t(
            &gpu->shadows->cascade_stores, box_gpu_cascade_store_t, i));
    }

    ecs_vec_fini_t(NULL, &gpu->shadows->cascade_stores, box_gpu_cascade_store_t);
    ecs_vec_fini_t(NULL, &gpu->shadows->cascade_slots, box_gpu_cascade_slot_t);
    box_gpu_shadow_capture_free(gpu);
    ecs_vec_fini_t(NULL, &gpu->shadows->atlas_blocks, int32_t);
    ecs_vec_fini_t(NULL, &gpu->shadows->atlas_renders, bool);
    ecs_vec_fini_t(NULL, &gpu->shadows->atlas_reads, box_gpu_atlas_read_t);
    if (gpu->shadows->atlas_counts) {
        wgpuBufferRelease(gpu->shadows->atlas_counts);
        gpu->shadows->atlas_counts = NULL;
        gpu->shadows->atlas_counts_size = 0;
    }

    box_gpu_shadow_blocks_fini(&gpu->shadows->tile_blocks);

    BOX_GPU_RELEASE(gpu->shadows->no_tiles, wgpuBufferRelease);
    box_gpu_shadow_pipelines_fini(gpu);

    box_gpu_shadow_blocks_fini(&gpu->shadows->cascade_blocks);

    BOX_GPU_RELEASE(gpu->shadows->clear_layout, wgpuPipelineLayoutRelease);
    BOX_GPU_RELEASE(gpu->shadows->layout, wgpuBindGroupLayoutRelease);
    ecs_os_free(gpu->shadows);
    gpu->shadows = NULL;
done:
    return;
}

float box_gpu_shadow_margin(
    int32_t filter_size,
    float normal_offset)
{
    return 0.5f * (float)filter_size + 1.0f + glm_max(normal_offset, 0.0f);
}

void box_gpu_shadow_cascade_uniforms(
    box_gpu_view_uniforms_t *u,
    int32_t index,
    const box_render_cascade_t *cascade,
    float depth_bias,
    float normal_offset,
    int32_t resolution)
{
    float extent = 0.5f * cascade->texel * (float)resolution;
    glm_mat4_copy(ECS_CONST_CAST(vec4*, cascade->matrix), u->shadow_matrix[index]);
    u->shadow_depth[index] = cascade->depth_range / glm_max(extent, 1e-6f);
    u->shadow_bias[index] = depth_bias * cascade->texel / cascade->depth_range;
    u->shadow_offset[index] = normal_offset * cascade->texel;
}

void box_gpu_shadow_origin(
    const double origin[3],
    void *block)
{
    int32_t split[4];
    box_gpu_origin_split(origin, split);
    ecs_os_memcpy((uint8_t*)block + BOX_GPU_SHADOW_ORIGIN, split, ECS_SIZEOF(split));
}

void box_gpu_shadow_filter_uniforms(
    box_gpu_view_uniforms_t *u,
    int32_t cascades,
    int32_t filter_size,
    float normal_offset,
    float blend,
    int32_t resolution)
{
    float texels = box_gpu_shadow_margin(filter_size, normal_offset);
    u->shadow_params[2] = 1.0f / (float)resolution;
    u->shadow_edge[0] = glm_min(2.0f * texels / (float)resolution, 0.5f);
    u->shadow_edge[1] = blend;
    u->shadow_config[0] = (uint32_t)cascades;
    u->shadow_config[1] = (uint32_t)filter_size;
}

uint8_t* box_gpu_shadow_block(
    box_gpu_shadow_blocks_t *blocks,
    int32_t index)
{
    int32_t count = ecs_vec_count(&blocks->data);
    int32_t size = (index + 1) * BOX_GPU_CASCADE_STRIDE;
    if (count < size) {
        ecs_vec_set_count_t(NULL, &blocks->data, uint8_t, size);
        ecs_os_memset(ecs_vec_get_t(&blocks->data, uint8_t, count), 0, size - count);
    }

    return ecs_vec_get_t(&blocks->data, uint8_t, index * BOX_GPU_CASCADE_STRIDE);
}

WGPUBindGroup box_gpu_shadow_blocks_upload(
    box_gpu_t *gpu,
    box_gpu_shadow_blocks_t *blocks,
    int32_t count,
    int32_t min)
{
    int32_t capacity = blocks->capacity ? blocks->capacity : min;
    int32_t size = ecs_vec_count(&blocks->data);
    int32_t used = count * BOX_GPU_CASCADE_STRIDE;
    bool fresh = !blocks->buffer || count > blocks->capacity;
    if (fresh) {
        while (capacity < count) {
            capacity *= 2;
        }

        BOX_GPU_RELEASE(blocks->buffer, wgpuBufferRelease);
        blocks->capacity = capacity;
        blocks->buffer = wgpuDeviceCreateBuffer(gpu->device, &(WGPUBufferDescriptor){
            .usage = WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst,
            .size = (uint64_t)capacity * BOX_GPU_CASCADE_STRIDE
        });
    }

    if (size) {
        box_gpu_write_changed(gpu, &blocks->written, fresh, blocks->buffer, 0,
            ecs_vec_first(&blocks->data), (size_t)(used < size ? used : size));
    }

    WGPUBindGroupEntry entry = {
        .binding = 0, .buffer = blocks->buffer, .size = BOX_GPU_SHADOW_UNIFORM_SIZE
    };

    return box_gpu_group_get(gpu, &blocks->group, gpu->shadows->layout, &entry, 1);
}

void box_gpu_shadow_blocks_fini(
    box_gpu_shadow_blocks_t *blocks)
{
    box_gpu_group_release(&blocks->group);
    BOX_GPU_RELEASE(blocks->buffer, wgpuBufferRelease);
    box_gpu_written_free(&blocks->written);
    ecs_vec_fini_t(NULL, &blocks->data, uint8_t);
    blocks->capacity = 0;
}

bool box_gpu_shadow_map_ensure(
    box_gpu_t *gpu,
    box_gpu_shadow_map_t *map,
    int32_t resolution,
    int32_t cascades)
{
    bool result = !map->texture || map->resolution != resolution || map->cascades != cascades;
    int32_t i;
    if (!result) {
        goto done;
    }

    box_gpu_shadow_map_free(map);
    WGPUTextureDescriptor desc = {
        .usage = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_TextureBinding |
            WGPUTextureUsage_CopySrc | WGPUTextureUsage_CopyDst,
        .dimension = WGPUTextureDimension_2D,
        .size = { (uint32_t)resolution, (uint32_t)resolution, (uint32_t)cascades },
        .format = BOX_GPU_SHADOW_FORMAT,
        .mipLevelCount = 1,
        .sampleCount = 1
    };
    map->texture = wgpuDeviceCreateTexture(gpu->device, &desc);
    map->array = wgpuTextureCreateView(map->texture, &(WGPUTextureViewDescriptor){
        .format = BOX_GPU_SHADOW_FORMAT,
        .dimension = WGPUTextureViewDimension_2DArray,
        .mipLevelCount = 1,
        .arrayLayerCount = (uint32_t)cascades,
        .aspect = WGPUTextureAspect_DepthOnly
    });
    for (i = 0; i < cascades; i ++) {
        map->layers[i] = wgpuTextureCreateView(map->texture,
            &(WGPUTextureViewDescriptor){
                .format = BOX_GPU_SHADOW_FORMAT,
                .dimension = WGPUTextureViewDimension_2D,
                .mipLevelCount = 1,
                .baseArrayLayer = (uint32_t)i,
                .arrayLayerCount = 1,
                .aspect = WGPUTextureAspect_DepthOnly
            });
    }

    map->resolution = resolution;
    map->cascades = cascades;
done:
    return result;
}

/** Get the cascade store of a view, created on first use, with a shadow map at the resolution
 * and cascades of the view: a store recreates its map when they change, which drops its layers.
 *
 * @param gpu The backend
 * @param v The view
 * @param frame Frame of the packet
 * @return Index of the store in gpu->shadows->cascade_stores
 */
static int32_t box_gpu_cascade_store(
    box_gpu_t *gpu,
    const box_render_view_t *v,
    int64_t frame)
{
    const box_render_view_shadows_t *s = &v->shadows;
    box_gpu_cascade_store_t *store = NULL;
    int32_t i, count = ecs_vec_count(&gpu->shadows->cascade_stores), result = count;
    for (i = 0; i < count; i ++) {
        store = ecs_vec_get_t(&gpu->shadows->cascade_stores, box_gpu_cascade_store_t, i);
        if (store->view == v->view) {
            result = i;
            break;
        }
    }

    if (result == count) {
        store = ecs_vec_append_t(NULL, &gpu->shadows->cascade_stores, box_gpu_cascade_store_t);
        ecs_os_memset_t(store, 0, box_gpu_cascade_store_t);
        store->view = v->view;
    }

    if (box_gpu_shadow_map_ensure(gpu, &store->map, s->resolution, s->cascades)) {
        BOX_GPU_RELEASE(store->casters, wgpuTextureRelease);
        store->valid = 0;
        store->casters_valid = 0;
        store->casters = wgpuDeviceCreateTexture(gpu->device, &(WGPUTextureDescriptor){
            .usage = WGPUTextureUsage_CopySrc | WGPUTextureUsage_CopyDst,
            .dimension = WGPUTextureDimension_2D,
            .size = { (uint32_t)s->resolution, (uint32_t)s->resolution, (uint32_t)s->cascades },
            .format = BOX_GPU_SHADOW_FORMAT,
            .mipLevelCount = 1,
            .sampleCount = 1
        });
    }

    store->frame = frame;

    return result;
}

void box_gpu_shadow_begin(
    box_gpu_t *gpu,
    int64_t frame)
{
    int32_t i;
    ecs_vec_clear(&gpu->shadows->cascade_slots);
    for (i = ecs_vec_count(&gpu->shadows->cascade_stores) - 1; i >= 0; i --) {
        box_gpu_cascade_store_t *store = ecs_vec_get_t(
            &gpu->shadows->cascade_stores, box_gpu_cascade_store_t, i);
        if (frame - store->frame > BOX_GPU_CASCADE_STORE_FRAMES ||
            frame < store->frame)
        {
            box_gpu_cascade_store_free(store);
            ecs_vec_remove_t(&gpu->shadows->cascade_stores, box_gpu_cascade_store_t, i);
        }
    }
}

/** Get the cascades of a view slot of the target being drawn.
 *
 * @param gpu The backend
 * @param slot Slot of the view in the view buffer
 * @return The cascades, NULL for a slot box_gpu_shadow_uniforms did not write
 */
static const box_gpu_cascade_slot_t* box_gpu_cascade_slot(
    box_gpu_t *gpu,
    int32_t slot)
{
    return slot >= 0 && slot < ecs_vec_count(&gpu->shadows->cascade_slots)
        ? ecs_vec_get_t(&gpu->shadows->cascade_slots, box_gpu_cascade_slot_t, slot)
        : NULL;
}

uint32_t box_gpu_shadow_delta(
    box_gpu_t *gpu,
    int32_t slot)
{
    box_gpu_cascade_slot_t *cs = ECS_CONST_CAST(box_gpu_cascade_slot_t*,
        box_gpu_cascade_slot(gpu, slot));
    box_gpu_cascade_store_t *store = cs && cs->store >= 0
        ? ecs_vec_get_t(&gpu->shadows->cascade_stores, box_gpu_cascade_store_t, cs->store)
        : NULL;
    uint32_t result = 0;
    if (!store) {
        goto done;
    }

    if (!store->received) {
        store->received = wgpuDeviceCreateBuffer(gpu->device, &(WGPUBufferDescriptor){
            .usage = WGPUBufferUsage_Storage,
            .size = (uint64_t)BOX_GPU_RECEIVER_VIEW_WORDS * sizeof(uint32_t)
        });
    }

    result = store->valid & ~cs->renders & ((1u << store->map.cascades) - 1u);
    cs->delta = result;
done:
    return result;
}

WGPUBuffer box_gpu_shadow_received(
    box_gpu_t *gpu,
    int32_t slot)
{
    const box_gpu_cascade_slot_t *cs = box_gpu_cascade_slot(gpu, slot);
    const box_gpu_cascade_store_t *store = cs && cs->store >= 0
        ? ecs_vec_get_t(&gpu->shadows->cascade_stores, box_gpu_cascade_store_t, cs->store)
        : NULL;

    return store ? store->received : NULL;
}

uint32_t box_gpu_shadow_renders(
    box_gpu_t *gpu,
    int32_t slot)
{
    const box_gpu_cascade_slot_t *cs = box_gpu_cascade_slot(gpu, slot);

    return cs ? cs->renders : ~0u;
}

void box_gpu_shadow_uniforms(
    box_gpu_t *gpu,
    const box_render_view_t *v,
    mat4 proj,
    int32_t slot,
    int64_t frame,
    uint32_t live,
    box_gpu_view_uniforms_t *u)
{
    const box_render_view_shadows_t *s = &v->shadows;
    box_gpu_cascade_store_t *store = NULL;
    box_render_cascade_t cascade;
    int32_t i, n = s->cascades;
    ecs_os_memset_t(&cascade, 0, box_render_cascade_t);
    if (ecs_vec_count(&gpu->shadows->cascade_slots) <= slot) {
        ecs_vec_set_count_t(NULL, &gpu->shadows->cascade_slots, box_gpu_cascade_slot_t, slot + 1);
    }

    box_gpu_cascade_slot_t *cs = ecs_vec_get_t(
        &gpu->shadows->cascade_slots, box_gpu_cascade_slot_t, slot);
    cs->store = -1;
    cs->renders = 0;
    cs->live = 0;
    cs->grass = 0;
    cs->delta = 0;
    if (!s->enabled || n < 1 || n > BOX_RENDER_SHADOW_CASCADES) {
        goto done;
    }

    cs->renders = (1u << n) - 1u;
    if (s->reuse && v->view) {
        cs->store = box_gpu_cascade_store(gpu, v, frame);
        store = ecs_vec_get_t(&gpu->shadows->cascade_stores, box_gpu_cascade_store_t, cs->store);
        if (store->revision != gpu->shadows->revision ||
            ecs_os_memcmp(store->proj, proj, sizeof(mat4)))
        {
            store->valid = 0;
            store->casters_valid = 0;
        }

        glm_mat4_copy(proj, store->proj);
        cs->live = live & cs->renders;
        cs->renders &= s->render | ~store->valid | (live & ~store->casters_valid);
        cs->grass = cs->live & ~cs->renders;
    }

    float distance = s->splits[n - 1];
    float last = n > 1 ? s->splits[n - 2] : s->near_;
    for (i = 0; i < n; i ++) {
        if (cs->renders & (1u << i)) {
            box_render_shadow_cascade(box_render_view_cull_transform(v), proj,
                i ? s->splits[i - 1] : s->near_, s->splits[i], s->direction, s->resolution,
                distance, &cascade);
        }

        if (store && (cs->renders & (1u << i))) {
            store->fits[i] = cascade;
            store->valid &= ~(1u << i);
        } else if (store) {
            cascade = store->fits[i];
        }

        uint8_t *block = box_gpu_shadow_block(&gpu->shadows->cascade_blocks,
            slot * BOX_RENDER_SHADOW_CASCADES + i);
        ecs_os_memcpy(block, cascade.matrix, sizeof(mat4));
        box_gpu_shadow_origin(gpu->origin, block);
        box_gpu_shadow_cascade_uniforms(u, i, &cascade, s->depth_bias, s->normal_offset,
            s->resolution);
    }

    u->shadow_params[0] = distance - s->fade * (distance - last);
    u->shadow_params[1] = distance;
    box_gpu_shadow_filter_uniforms(u, n, s->filter_size, s->normal_offset, s->blend,
        s->resolution);
done:
    return;
}

void box_gpu_shadow_upload(
    box_gpu_t *gpu,
    int32_t count)
{
    if (ecs_vec_count(&gpu->shadows->cascade_blocks.data)) {
        box_gpu_shadow_blocks_upload(gpu, &gpu->shadows->cascade_blocks,
            count * BOX_RENDER_SHADOW_CASCADES, 4 * BOX_RENDER_SHADOW_CASCADES);
    }
}

void box_gpu_shadow_render(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    const box_render_packet_t *packet,
    int32_t index,
    int32_t slot)
{
    const box_render_view_t *v = ecs_vec_get_t(&packet->views, box_render_view_t, index);
    const box_gpu_cascade_slot_t *cs = box_gpu_cascade_slot(gpu, slot);
    box_gpu_cascade_store_t *store = cs && cs->store >= 0
        ? ecs_vec_get_t(&gpu->shadows->cascade_stores, box_gpu_cascade_store_t, cs->store)
        : NULL;
    WGPUTextureView *layers = store ? store->map.layers : gpu->shadows->map.layers;
    WGPURenderPipeline pipeline = NULL;
    int32_t i;
    if (!v->shadows.enabled || !cs) {
        goto done;
    }

    if (!store && box_gpu_shadow_binding(gpu, v) != gpu->shadows->map.array) {
        goto done;
    }

    pipeline = box_gpu_shadow_pipeline(gpu);
    if (!pipeline || !gpu->shadows->cascade_blocks.buffer) {
        goto done;
    }

    if (store && store->revision != gpu->shadows->revision) {
        store->valid = 0;
        store->casters_valid = 0;
        store->revision = gpu->shadows->revision;
    }

    WGPUBindGroup group = gpu->shadows->cascade_blocks.group.group;
    for (i = 0; i < v->shadows.cascades; i ++) {
        uint32_t offset = (uint32_t)((slot * BOX_RENDER_SHADOW_CASCADES + i) *
            BOX_GPU_CASCADE_STRIDE);
        WGPUTexelCopyTextureInfo layer = {
            .texture = store ? store->map.texture : NULL,
            .origin = { 0, 0, (uint32_t)i },
            .aspect = WGPUTextureAspect_All
        };
        WGPUTexelCopyTextureInfo copy = {
            .texture = store ? store->casters : NULL,
            .origin = { 0, 0, (uint32_t)i },
            .aspect = WGPUTextureAspect_All
        };
        WGPUExtent3D extent = store
            ? (WGPUExtent3D){ (uint32_t)store->map.resolution,
                (uint32_t)store->map.resolution, 1 }
            : (WGPUExtent3D){ 0 };
        bool delta = (cs->delta & (1u << i)) != 0;
        if (cs->grass & (1u << i)) {
            box_gpu_encoder_copy_texture(encoder, &copy, &layer, &extent);
        }

        if ((cs->grass & (1u << i)) && !delta) {
            box_gpu_grass_shadow(gpu, encoder, v, i, layers[i], (const float*)ecs_vec_get_t(
                &gpu->shadows->cascade_blocks.data, uint8_t, offset), false);
            gpu->pending.shadow_cascades_kept ++;
            continue;
        }

        if (!(cs->renders & (1u << i)) && !delta) {
            gpu->pending.shadow_cascades_kept ++;
            continue;
        }

        const box_gpu_cull_view_t *cv = box_gpu_cull_view(gpu, slot, i);
        bool complete = false;
        WGPURenderPassDepthStencilAttachment depth = {
            .view = layers[i],
            .depthLoadOp = delta ? WGPULoadOp_Load : WGPULoadOp_Clear,
            .depthStoreOp = WGPUStoreOp_Store,
            .depthClearValue = 0.0f
        };
        WGPURenderPassDescriptor desc = { .depthStencilAttachment = &depth };
        WGPURenderPassEncoder pass = box_gpu_render_pass(gpu, encoder, &desc,
            "shadow atlas");
        box_gpu_pass_bind_group(pass, 0, group, 1, &offset);
        if (cv) {
            complete = box_gpu_shadow_draw(gpu, pass, packet, cv, false, true);
        }

        wgpuRenderPassEncoderEnd(pass);
        wgpuRenderPassEncoderRelease(pass);
        if (store && (cs->live & (1u << i))) {
            box_gpu_encoder_copy_texture(encoder, &layer, &copy, &extent);
        }

        if (!delta || (cs->grass & (1u << i))) {
            box_gpu_grass_shadow(gpu, encoder, v, i, layers[i], (const float*)ecs_vec_get_t(
                &gpu->shadows->cascade_blocks.data, uint8_t, offset), false);
        }

        if (delta) {
            gpu->pending.shadow_cascades_kept ++;
            store->valid &= complete ? ~0u : ~(1u << i);
            continue;
        }

        gpu->pending.shadow_cascades ++;
        if (store && complete) {
            store->valid |= 1u << i;
            store->casters_valid |= cs->live & (1u << i);
        } else if (store) {
            store->casters_valid &= ~(1u << i);
        }
    }

done:
    return;
}

void box_gpu_shadow_grass_late(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    const box_render_packet_t *packet,
    int32_t index,
    int32_t slot)
{
    const box_render_view_t *v = ecs_vec_get_t(&packet->views, box_render_view_t, index);
    const box_gpu_cascade_slot_t *cs = box_gpu_cascade_slot(gpu, slot);
    const box_gpu_cascade_store_t *store = cs && cs->store >= 0
        ? ecs_vec_get_t(&gpu->shadows->cascade_stores, box_gpu_cascade_store_t, cs->store)
        : NULL;
    WGPUTextureView const *layers = store ? store->map.layers : gpu->shadows->map.layers;
    int32_t i;
    if (!v->shadows.enabled || !cs || !gpu->shadows->cascade_blocks.buffer) {
        goto done;
    }

    if (!store && box_gpu_shadow_binding(gpu, v) != gpu->shadows->map.array) {
        goto done;
    }

    for (i = 0; i < v->shadows.cascades; i ++) {
        uint32_t offset = (uint32_t)((slot * BOX_RENDER_SHADOW_CASCADES + i) *
            BOX_GPU_CASCADE_STRIDE);
        if ((cs->renders | cs->grass) & (1u << i)) {
            box_gpu_grass_shadow(gpu, encoder, v, i, layers[i], (const float*)ecs_vec_get_t(
                &gpu->shadows->cascade_blocks.data, uint8_t, offset), true);
        }
    }

done:
    return;
}

WGPUTextureView box_gpu_shadow_binding(
    box_gpu_t *gpu,
    const box_render_view_t *v)
{
    WGPUTextureView result = gpu->shadows->empty_view;
    int32_t i;
    if (!v->shadows.enabled || v->shadows.cascades < 1 ||
        v->shadows.cascades > BOX_RENDER_SHADOW_CASCADES)
    {
        goto done;
    }

    if (v->shadows.reuse) {
        for (i = 0; i < ecs_vec_count(&gpu->shadows->cascade_stores); i ++) {
            const box_gpu_cascade_store_t *store = ecs_vec_get_t(
                &gpu->shadows->cascade_stores, box_gpu_cascade_store_t, i);
            if (store->view == v->view && store->map.array) {
                result = store->map.array;
                goto done;
            }
        }
    }

    box_gpu_shadow_map_ensure(gpu, &gpu->shadows->map, v->shadows.resolution,
        v->shadows.cascades);
    result = gpu->shadows->map.array;
done:
    return result;
}

#endif
