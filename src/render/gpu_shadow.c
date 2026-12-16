/**
 * @file render/gpu_shadow.c
 * @brief Shadow maps of the webgpu backend: their layouts, uniforms and textures.
 *
 * Casters render depth only and reversed Z (gpu_shadow_pipeline.c): the cascades of the views
 * through their caches (gpu_shadow_cache.c), spot and point lights into atlases
 * (gpu_shadow_atlas.c), probe captures into a map of their own (gpu_shadow_capture.c).
 */

#include "gpu_shadow.h"
#include "gpu_cull.h"
#include "gpu_texture.h"
#include "shadows.h"
#include <math.h>

#ifdef BOX_RENDER_WGPU

void box_gpu_shadow_init(
    box_gpu_t *gpu)
{
    WGPUBindGroupLayoutEntry entries[2] = {
        box_gpu_entry_dynamic(0, WGPUShaderStage_Vertex | WGPUShaderStage_Fragment,
            BOX_GPU_SHADOW_UNIFORM_SIZE),
        box_gpu_entry_readonly(4, WGPUShaderStage_Fragment, 0)
    };
    WGPUBindGroupLayoutDescriptor layout = { .entryCount = 2, .entries = entries };
    WGPUBindGroupLayoutEntry restore[3] = {
        box_gpu_entry_dynamic(1, WGPUShaderStage_Vertex | WGPUShaderStage_Fragment,
            sizeof(box_gpu_shadow_restore_t)),
        box_gpu_entry_texture(2, WGPUShaderStage_Fragment, WGPUTextureSampleType_Depth,
            WGPUTextureViewDimension_2DArray),
        box_gpu_entry_texture(3, WGPUShaderStage_Vertex, WGPUTextureSampleType_Uint,
            WGPUTextureViewDimension_2D)
    };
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
    gpu->shadows->restore_layout = box_gpu_bind_layout_create(gpu,
        &(WGPUBindGroupLayoutDescriptor){ .entryCount = 3, .entries = restore });
    gpu->shadows->restore_pipeline_layout = box_gpu_pipeline_layout1(gpu,
        gpu->shadows->restore_layout);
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

void box_gpu_shadow_map_free(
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
    BOX_GPU_RELEASE(gpu->shadows->restore_pipeline_layout, wgpuPipelineLayoutRelease);
    BOX_GPU_RELEASE(gpu->shadows->restore_layout, wgpuBindGroupLayoutRelease);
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

    const box_gpu_buffer_t *clips = ecs_map_get_deref(
        &gpu->buffers, box_gpu_buffer_t, BOX_RENDER_BUFFER_CLIPS);
    WGPUBindGroupEntry entries[2] = {
        { .binding = 0, .buffer = blocks->buffer, .size = BOX_GPU_SHADOW_UNIFORM_SIZE },
        { .binding = 4, .buffer = clips ? clips->buffer : gpu->no_materials,
          .size = clips ? clips->size : sizeof(vec4) }
    };

    return box_gpu_group_get(gpu, &blocks->group, gpu->shadows->layout, entries, 2);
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

#endif
