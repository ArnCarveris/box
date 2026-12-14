/**
 * @file gpu_probes.h
 * @brief Readbacks of the webgpu backend that only the GPU tests use, such as the size of a
 * buffer, the levels of a depth pyramid, the environment and reflection cubemaps, the planar
 * reflections, the water fields, the history pairs and the blades of a Grass, and the device
 * loss the recovery tests ask for. Only call the readbacks when the main thread renders, after
 * box_render_sync.
 */

#ifndef GPU_PROBES_H
#define GPU_PROBES_H

#include <box.h>
#include "gpu.h"
#include "gpu_atmosphere.h"
#include "gpu_bake.h"
#include "gpu_cull.h"
#include "gpu_draw.h"
#include "gpu_environment.h"
#include "gpu_grass.h"
#include "gpu_history.h"
#include "gpu_planar.h"
#include "gpu_shadow.h"
#include "gpu_terrain.h"
#include "gpu_texture.h"
#include "gpu_texture_blend.h"
#include "gpu_water.h"
#include "preprocess.h"
#include "render_test.h"
#include <box-render_null/zh3.h>
#include <math.h>

/** A grass blade the GPU backend drew, read back for tests */
typedef struct box_render_grass_blade_t {
    float position[3];          /**< Local world position of its base in the packet that
                                 *   made it */
    float yaw;                  /**< Angle of its facing around the vertical in radians */
    float height;               /**< Height in meters, shrunk where it fades out */
    float width;                /**< Width at its base in meters, widened with distance and
                                 *   to about a pixel */
    float tint[3];              /**< Factor of its color from the variation over the world */
    float stiffness;            /**< How stiffly it resists the wind, 0 to 1, in sixteenths */
    float phase;                /**< Phase of the swing of its clump in the wind, 0 to 1, in
                                 *   sixteenths */
    int32_t level;              /**< Level of detail it is drawn with */
} box_render_grass_blade_t;

/** Copy a region of one layer of a mip of a texture into floats, waiting for the copy: straight
 * into a mappable buffer, converted from the format of the texels row by row.
 *
 * @param gpu The backend
 * @param texture The texture, with CopySrc usage
 * @param mip The mip
 * @param origin Texel and layer of the region
 * @param width Width of the region
 * @param height Height of the region
 * @param format Format of the texture: RGBA16Float, R32Float, RG32Float or RGBA32Float
 * @param out Receives width * height floats per channel, texel by texel, row by row
 * @return Whether the texels were copied
 */
static inline bool box_gpu_read_texture(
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
    uint32_t channels = format == WGPUTextureFormat_R32Float ? 1
        : format == WGPUTextureFormat_RG32Float ? 2 : 4;
    uint32_t row = width * channels * (half ? 2u : 4u), x, y;
    uint32_t stride = (row + BOX_GPU_ROW_ALIGN - 1) / BOX_GPU_ROW_ALIGN * BOX_GPU_ROW_ALIGN;
    ecs_assert(half || format == WGPUTextureFormat_R32Float ||
        format == WGPUTextureFormat_RG32Float || format == WGPUTextureFormat_RGBA32Float,
        ECS_INVALID_PARAMETER,
        "box_gpu_read_texture reads RGBA16Float, R32Float, RG32Float and RGBA32Float");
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

/** Decode a level of a slice of a palette array into floats as the shaders sample it, through
 * box_gpu_palette_decoder into an RGBA32Float image, waiting for the copy.
 *
 * @param gpu The backend
 * @param a The array
 * @param slice The slice
 * @param level The level
 * @param out Receives 4 floats per texel of the level, row by row
 * @return Whether the level was decoded, false while the decode pipeline does not exist
 */
static inline bool box_gpu_read_palette(
    box_gpu_t *gpu,
    box_gpu_blend_array_t *a,
    uint32_t slice,
    uint32_t level,
    float *out)
{
    WGPURenderPipeline pipeline = box_gpu_palette_decoder(gpu);
    uint32_t width = wgpuTextureGetWidth(a->texture) >> level;
    uint32_t height = wgpuTextureGetHeight(a->texture) >> level;
    bool result = false;
    width = width ? width : 1;
    height = height ? height : 1;
    if (!pipeline) {
        goto done;
    }

    WGPUTextureViewDescriptor desc = WGPU_TEXTURE_VIEW_DESCRIPTOR_INIT;
    desc.format = wgpuTextureGetFormat(a->texture);
    desc.dimension = WGPUTextureViewDimension_2D;
    desc.baseMipLevel = level;
    desc.mipLevelCount = 1;
    desc.baseArrayLayer = slice;
    desc.arrayLayerCount = 1;
    if (desc.format == BOX_GPU_TEXTURE_FORMAT && a->key.map == BOX_RENDER_BLEND_ALBEDO) {
        desc.format = BOX_GPU_TEXTURE_SRGB;
    }

    WGPUTextureView source = wgpuTextureCreateView(a->texture, &desc);
    WGPUTexture target = wgpuDeviceCreateTexture(gpu->device, &(WGPUTextureDescriptor){
        .usage = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_CopySrc,
        .dimension = WGPUTextureDimension_2D,
        .size = { width, height, 1 },
        .format = WGPUTextureFormat_RGBA32Float,
        .mipLevelCount = 1,
        .sampleCount = 1
    });
    WGPUTextureView view = wgpuTextureCreateView(target, NULL);
    WGPUBindGroup group = wgpuDeviceCreateBindGroup(gpu->device, &(WGPUBindGroupDescriptor){
        .layout = gpu->blends->encode_layout,
        .entryCount = 1,
        .entries = &(WGPUBindGroupEntry){ .binding = 0, .textureView = source }
    });
    WGPUCommandEncoder encoder = wgpuDeviceCreateCommandEncoder(gpu->device, NULL);
    box_gpu_fullscreen_pass(gpu, encoder, &(box_gpu_fullscreen_t){
        .view = view,
        .load = WGPULoadOp_Clear,
        .pipeline = pipeline,
        .group = group,
        .label = "palette decode"
    });
    box_gpu_submit(gpu, encoder);
    result = box_gpu_read_texture(gpu, target, 0, (WGPUOrigin3D){0}, width, height,
        WGPUTextureFormat_RGBA32Float, out);
    wgpuBindGroupRelease(group);
    wgpuTextureViewRelease(view);
    wgpuTextureViewRelease(source);
    wgpuTextureRelease(target);
done:
    return result;
}

/** Get the bytes of a buffer the GPU backend of a world created for a handle.
 *
 * Only call this when the main thread renders (RenderSettings.main_thread), after
 * box_render_sync, as box_render_gpu_read_buffer.
 *
 * @param world The world
 * @param handle Handle of the buffer
 * @return The bytes, 0 when the backend has no buffer for the handle or is not the GPU backend
 */
static inline uint64_t box_render_gpu_buffer_size(
    ecs_world_t *world,
    uint32_t handle)
{
    uint64_t result = 0;
    box_gpu_t *gpu = box_gpu_inspect(world, "box_render_gpu_buffer_size");
    if (!gpu) {
        goto done;
    }

    const box_gpu_buffer_t *b = ecs_map_get_deref(&gpu->buffers, box_gpu_buffer_t, handle);
    result = b ? b->size : 0;
done:
    return result;
}

/** Read back what the cull pass kept of the shadow casters of one tile of the shadow atlases of
 * the last packet the GPU backend rendered.
 *
 * Only call this when the main thread renders, after box_render_sync, as
 * box_render_gpu_cull_stats. The backend copies the counts of the tiles only while the detail
 * stats are on (box_render_gpu_options_t.stats_detail).
 *
 * @param world The world
 * @param tile Index of the tile in the shadow tiles of the packet
 * @param out Receives the casters tested and drawn in tested and visible, summed over the
 * octants of a point light tile
 * @return Whether the last packet culled the tile, false for a tile it kept instead of rendering
 */
static inline bool box_render_gpu_cull_tile(
    ecs_world_t *world,
    int32_t tile,
    box_render_cull_stats_t *out)
{
    bool result = false;
    ecs_vec_t args;
    uint32_t words = 0;
    int32_t i;
    ecs_vec_init_t(NULL, &args, uint32_t, 0);
    ecs_os_memset_t(out, 0, box_render_cull_stats_t);
    box_gpu_t *gpu = box_gpu_inspect(world, "box_render_gpu_cull_tile");
    const box_gpu_shadows_t *s = gpu ? gpu->shadows : NULL;
    if (!s || !s->atlas_counts) {
        goto done;
    }

    for (i = 0; i < ecs_vec_count(&s->atlas_reads); i ++) {
        const box_gpu_atlas_read_t *r = ecs_vec_get_t(&s->atlas_reads, box_gpu_atlas_read_t, i);
        if (r->tile == tile && (r->args + 1) * BOX_GPU_DRAW_ARGS > words) {
            words = (r->args + 1) * BOX_GPU_DRAW_ARGS;
        }
    }

    if (!words || words * sizeof(uint32_t) > s->atlas_counts_size) {
        goto done;
    }

    ecs_vec_set_count_t(NULL, &args, uint32_t, (int32_t)words);
    uint32_t *counts = ecs_vec_first(&args);
    if (!box_gpu_read(gpu, s->atlas_counts, 0, words * (uint32_t)sizeof(uint32_t), counts)) {
        goto done;
    }

    for (i = 0; i < ecs_vec_count(&s->atlas_reads); i ++) {
        const box_gpu_atlas_read_t *r = ecs_vec_get_t(&s->atlas_reads, box_gpu_atlas_read_t, i);
        if (r->tile == tile) {
            out->tested += (int32_t)r->count;
            out->visible += (int32_t)counts[r->args * BOX_GPU_DRAW_ARGS + 1];
            result = true;
        }
    }

done:
    ecs_vec_fini_t(NULL, &args, uint32_t);

    return result;
}

/** File of the shader that writes a depth image into a depth texture, one depth per pixel */
#define BOX_GPU_INSPECT_DEPTH_WGSL "test/assets/hiz/depth_image.wgsl"

/** Draw a depth image into a depth texture.
 *
 * @param gpu The backend
 * @param encoder The encoder
 * @param width Width of the image
 * @param height Height of the image
 * @param depth The depths, row by row
 * @param target View of a Depth32Float texture of the size of the image
 * @return Whether the shader preprocessed and the draw was encoded
 */
static inline bool box_gpu_inspect_depth(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    uint32_t width,
    uint32_t height,
    const float *depth,
    WGPUTextureView target)
{
    box_shader_output_t code = {0};
    box_shader_desc_t desc = { .path = BOX_GPU_INSPECT_DEPTH_WGSL };
    if (box_shader_preprocess(&desc, &code)) {
        ecs_err("%s", code.error ? code.error : BOX_GPU_INSPECT_DEPTH_WGSL);
        box_shader_output_fini(&code);
        return false;
    }

    uint64_t size = (uint64_t)width * height * sizeof(float);
    WGPUBuffer buffer = wgpuDeviceCreateBuffer(gpu->device, &(WGPUBufferDescriptor){
        .usage = WGPUBufferUsage_Storage | WGPUBufferUsage_CopyDst,
        .size = size
    });
    box_gpu_queue_write_buffer(gpu->queue, buffer, 0, depth, (size_t)size);
    WGPUShaderSourceWGSL wgsl = {
        .chain = { .sType = WGPUSType_ShaderSourceWGSL },
        .code = { .data = code.code, .length = WGPU_STRLEN }
    };
    WGPUShaderModule module = wgpuDeviceCreateShaderModule(gpu->device,
        &(WGPUShaderModuleDescriptor){ .nextInChain = &wgsl.chain });
    box_shader_output_fini(&code);
    WGPUBindGroupLayoutEntry entry = box_gpu_entry_readonly(0, WGPUShaderStage_Fragment, 0);
    WGPUBindGroupLayout layout = box_gpu_bind_layout_create(gpu,
        &(WGPUBindGroupLayoutDescriptor){ .entryCount = 1, .entries = &entry });
    WGPUPipelineLayout pipeline_layout = box_gpu_pipeline_layout1(gpu, layout);
    WGPUConstantEntry constant = {
        .key = { .data = "width", .length = WGPU_STRLEN },
        .value = (double)width
    };
    WGPURenderPipeline pipeline = wgpuDeviceCreateRenderPipeline(gpu->device,
        &(WGPURenderPipelineDescriptor){
            .layout = pipeline_layout,
            .vertex = {
                .module = module,
                .entryPoint = { .data = "vs", .length = WGPU_STRLEN }
            },
            .primitive = { .topology = WGPUPrimitiveTopology_TriangleList },
            .depthStencil = &(WGPUDepthStencilState){
                .format = WGPUTextureFormat_Depth32Float,
                .depthWriteEnabled = WGPUOptionalBool_True,
                .depthCompare = WGPUCompareFunction_Always
            },
            .multisample = { .count = 1, .mask = 0xffffffff },
            .fragment = &(WGPUFragmentState){
                .module = module,
                .entryPoint = { .data = "fs", .length = WGPU_STRLEN },
                .constantCount = 1,
                .constants = &constant
            }
        });
    WGPUBindGroup group = wgpuDeviceCreateBindGroup(gpu->device, &(WGPUBindGroupDescriptor){
        .layout = layout,
        .entryCount = 1,
        .entries = &(WGPUBindGroupEntry){ .binding = 0, .buffer = buffer, .size = size }
    });
    WGPURenderPassEncoder pass = box_gpu_render_pass_begin(encoder,
        &(WGPURenderPassDescriptor){
            .depthStencilAttachment = &(WGPURenderPassDepthStencilAttachment){
                .view = target,
                .depthLoadOp = WGPULoadOp_Clear,
                .depthStoreOp = WGPUStoreOp_Store,
                .depthClearValue = 0.0f
            }
        });
    box_gpu_pass_bind_pipeline(pass, pipeline);
    box_gpu_pass_bind_group(pass, 0, group, 0, NULL);
    box_gpu_pass_draw(pass, 3, 1, 0, 0);
    wgpuRenderPassEncoderEnd(pass);
    wgpuRenderPassEncoderRelease(pass);
    wgpuBindGroupRelease(group);
    wgpuRenderPipelineRelease(pipeline);
    wgpuPipelineLayoutRelease(pipeline_layout);
    wgpuBindGroupLayoutRelease(layout);
    wgpuShaderModuleRelease(module);
    wgpuBufferRelease(buffer);

    return true;
}

/** Build the depth pyramid of the GPU backend from a depth image and read back its levels,
 * for tests. Only call this when the main thread renders (RenderSettings.main_thread), after
 * box_render_sync and a cull pass with occlusion, which makes the pyramid shaders.
 *
 * The first level is the largest powers of two not larger than the image, each next level
 * half the one before down to one texel, as the pyramid of a view of that render size.
 *
 * @param world The world
 * @param width Width of the image
 * @param height Height of the image
 * @param depth The width * height depths, row by row
 * @param out Receives the levels one after the other, each row by row
 * @param capacity Texels out holds
 * @return The levels, 0 without the GPU backend or the pyramid shaders
 */
static inline int32_t box_render_gpu_hiz_levels(
    ecs_world_t *world,
    int32_t width,
    int32_t height,
    const float *depth,
    float *out,
    int32_t capacity)
{
    int32_t result = 0;
    WGPUTexture texture = NULL;
    WGPUTextureView view = NULL;
    uint32_t l, at = 0;
    box_gpu_t *gpu = width < 1 || height < 1
        ? NULL : box_gpu_inspect(world, "box_render_gpu_hiz_levels");
    if (!gpu || !gpu->cull || !box_gpu_compute_set_pipeline(&gpu->cull->pipelines, 0)) {
        goto done;
    }

    box_gpu_hiz_t *hiz = box_gpu_hiz_get(gpu, width, height);
    for (l = 0; l < hiz->levels; l ++) {
        uint32_t w = hiz->width >> l, h = hiz->height >> l;
        w = w ? w : 1;
        h = h ? h : 1;
        at += w * h;
    }

    if ((int32_t)at > capacity) {
        goto done;
    }

    texture = wgpuDeviceCreateTexture(gpu->device, &(WGPUTextureDescriptor){
        .usage = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_TextureBinding,
        .dimension = WGPUTextureDimension_2D,
        .size = { (uint32_t)width, (uint32_t)height, 1 },
        .format = WGPUTextureFormat_Depth32Float,
        .mipLevelCount = 1,
        .sampleCount = 1
    });
    view = wgpuTextureCreateView(texture, NULL);
    WGPUCommandEncoder encoder = wgpuDeviceCreateCommandEncoder(gpu->device, NULL);
    if (!box_gpu_inspect_depth(gpu, encoder, (uint32_t)width, (uint32_t)height, depth, view)) {
        wgpuCommandEncoderRelease(encoder);
        goto done;
    }

    box_gpu_hiz_build(gpu, encoder, hiz, view);
    box_gpu_submit(gpu, encoder);
    at = 0;
    for (l = 0; l < hiz->levels; l ++) {
        uint32_t w = hiz->width >> l, h = hiz->height >> l, i;
        w = w ? w : 1;
        h = h ? h : 1;
        float *texels = ecs_os_malloc_n(float, w * h * 2);
        bool read = box_gpu_read_texture(gpu, hiz->texture, l, (WGPUOrigin3D){0}, w, h,
            WGPUTextureFormat_RG32Float, texels);
        for (i = 0; read && i < w * h; i ++) {
            out[at + i] = texels[i * 2];
        }

        ecs_os_free(texels);
        if (!read) {
            goto done;
        }

        at += w * h;
    }

    result = (int32_t)hiz->levels;
done:
    BOX_GPU_RELEASE(view, wgpuTextureViewRelease);
    BOX_GPU_RELEASE(texture, wgpuTextureRelease);

    return result;
}

/** Copy the transmittance or the multi scattering LUT of an atmosphere into memory, waiting for
 * the copy.
 *
 * Only call this when the main thread renders, after box_render_sync, as
 * box_render_gpu_read_buffer.
 *
 * @param world The world
 * @param handle Handle of the BOX_RENDER_ATMOSPHERE
 * @param lut BOX_RENDER_ATMOS_TRANSMITTANCE or BOX_RENDER_ATMOS_MULTI
 * @param out Receives the linear RGBA texels row by row, four floats each
 * @param count Floats out holds
 * @return Whether the LUTs exist, were built and the texels were copied
 */
static inline bool box_render_gpu_read_atmosphere(
    ecs_world_t *world,
    uint32_t handle,
    box_render_atmos_pass_t lut,
    float *out,
    int32_t count)
{
    bool result = false;
    bool transmittance = lut == BOX_RENDER_ATMOS_TRANSMITTANCE;
    uint32_t width = transmittance
        ? BOX_RENDER_ATMOS_TRANSMITTANCE_WIDTH
        : BOX_RENDER_ATMOS_MULTI_WIDTH;
    uint32_t height = transmittance
        ? BOX_RENDER_ATMOS_TRANSMITTANCE_HEIGHT
        : BOX_RENDER_ATMOS_MULTI_HEIGHT;
    if (lut != BOX_RENDER_ATMOS_TRANSMITTANCE && lut != BOX_RENDER_ATMOS_MULTI) {
        goto done;
    }

    box_gpu_t *gpu = box_gpu_inspect(world, "box_render_gpu_read_atmosphere");
    WGPUTexture texture = gpu ? box_gpu_atmosphere_lut(gpu, handle, lut) : NULL;
    if (!texture || (int64_t)width * height * 4 > count) {
        goto done;
    }

    result = box_gpu_read_texture(gpu, texture, 0, (WGPUOrigin3D){0}, width, height,
        WGPUTextureFormat_RGBA16Float, out);
done:
    return result;
}

/** Run a compute shader that reads a terrain with TerrainSampled (terrain_sample.wgsl) and copy
 * what it wrote into memory, waiting for the copy, for tests. Only call this when the main thread
 * renders, after box_render_sync, as box_render_gpu_read_buffer.
 *
 * The shader file is preprocessed like the engine shaders; its entry point main gets the terrain
 * bindings of the last packet at group 0, its input as read only storage at group 1 binding 0
 * and its output as read write storage at group 1 binding 1.
 *
 * @param world The world
 * @param terrain The terrain entity, with TerrainSampled
 * @param path The WGSL file
 * @param in The input, NULL when in_size is 0
 * @param in_size Bytes of the input, a multiple of 4, 0 for an empty buffer
 * @param out Receives the output
 * @param out_size Bytes of the output, a multiple of 4
 * @param groups Workgroups dispatched along x
 * @return Whether the last packet sampled the terrain and the output was copied
 */
static inline bool box_render_gpu_terrain_compute(
    ecs_world_t *world,
    ecs_entity_t terrain,
    const char *path,
    const void *in,
    uint32_t in_size,
    void *out,
    uint32_t out_size,
    uint32_t groups)
{
    bool result = false;
    box_shader_output_t code = {0};
    WGPUShaderModule module = NULL;
    WGPUBindGroupLayout layout = NULL;
    WGPUPipelineLayout pipeline_layout = NULL;
    WGPUComputePipeline pipeline = NULL;
    WGPUBuffer input = NULL, output = NULL;
    WGPUBindGroup group = NULL;
    box_gpu_t *gpu = !out_size || (out_size & 3) || (in_size & 3) || !groups
        ? NULL : box_gpu_inspect(world, "box_render_gpu_terrain_compute");
    WGPUBindGroup sampled = gpu ? box_gpu_terrain_sample_group(gpu, terrain) : NULL;
    if (!sampled) {
        goto done;
    }

    if (box_shader_preprocess(&(box_shader_desc_t){ .path = path }, &code)) {
        ecs_err("%s", code.error ? code.error : path);
        goto done;
    }

    WGPUShaderSourceWGSL wgsl = {
        .chain = { .sType = WGPUSType_ShaderSourceWGSL },
        .code = { .data = code.code, .length = WGPU_STRLEN }
    };
    module = wgpuDeviceCreateShaderModule(gpu->device, &(WGPUShaderModuleDescriptor){
        .nextInChain = &wgsl.chain,
        .label = { .data = path, .length = WGPU_STRLEN }
    });
    WGPUBindGroupLayoutEntry entries[2] = {
        box_gpu_entry_readonly(0, WGPUShaderStage_Compute, 0),
        box_gpu_entry_storage(1, WGPUShaderStage_Compute)
    };
    layout = wgpuDeviceCreateBindGroupLayout(gpu->device, &(WGPUBindGroupLayoutDescriptor){
        .entryCount = 2,
        .entries = entries
    });
    WGPUBindGroupLayout layouts[2] = { gpu->terrain->sample_layout, layout };
    pipeline_layout = wgpuDeviceCreatePipelineLayout(gpu->device,
        &(WGPUPipelineLayoutDescriptor){
            .bindGroupLayoutCount = 2,
            .bindGroupLayouts = layouts
        });
    pipeline = wgpuDeviceCreateComputePipeline(gpu->device, &(WGPUComputePipelineDescriptor){
        .layout = pipeline_layout,
        .compute = {
            .module = module,
            .entryPoint = { .data = "main", .length = WGPU_STRLEN }
        }
    });
    uint64_t in_bytes = in_size ? in_size : BOX_GPU_TERRAIN_SAMPLE_EMPTY;
    input = wgpuDeviceCreateBuffer(gpu->device, &(WGPUBufferDescriptor){
        .usage = WGPUBufferUsage_Storage | WGPUBufferUsage_CopyDst,
        .size = in_bytes
    });
    if (in_size) {
        box_gpu_queue_write_buffer(gpu->queue, input, 0, in, in_size);
    }

    output = wgpuDeviceCreateBuffer(gpu->device, &(WGPUBufferDescriptor){
        .usage = WGPUBufferUsage_Storage | WGPUBufferUsage_CopySrc,
        .size = out_size
    });
    WGPUBindGroupEntry bindings[2] = {
        { .binding = 0, .buffer = input, .size = in_bytes },
        { .binding = 1, .buffer = output, .size = out_size }
    };
    group = wgpuDeviceCreateBindGroup(gpu->device, &(WGPUBindGroupDescriptor){
        .layout = layout,
        .entryCount = 2,
        .entries = bindings
    });
    WGPUCommandEncoder encoder = wgpuDeviceCreateCommandEncoder(gpu->device, NULL);
    WGPUComputePassEncoder pass = box_gpu_compute_pass(gpu, encoder, NULL,
        "terrain");
    box_gpu_compute_bind_pipeline(pass, pipeline);
    box_gpu_compute_bind_group(pass, 0, sampled, 0, NULL);
    box_gpu_compute_bind_group(pass, 1, group, 0, NULL);
    box_gpu_compute_dispatch(pass, groups, 1, 1);
    box_gpu_compute_pass_end(pass);
    box_gpu_submit(gpu, encoder);
    result = box_gpu_read(gpu, output, 0, out_size, out);
done:
    BOX_GPU_RELEASE(group, wgpuBindGroupRelease);
    BOX_GPU_RELEASE(output, wgpuBufferRelease);
    BOX_GPU_RELEASE(input, wgpuBufferRelease);
    BOX_GPU_RELEASE(pipeline, wgpuComputePipelineRelease);
    BOX_GPU_RELEASE(pipeline_layout, wgpuPipelineLayoutRelease);
    BOX_GPU_RELEASE(layout, wgpuBindGroupLayoutRelease);
    BOX_GPU_RELEASE(module, wgpuShaderModuleRelease);

    box_shader_output_fini(&code);

    return result;
}

/** Run a compute shader of a WGSL file over an input buffer and read back its output: group 0
 * binds the input read only at binding 0 and the output at binding 1, entry point main.
 *
 * Only call this when the main thread renders, after box_render_sync.
 *
 * @param world The world
 * @param path The WGSL file
 * @param in The input
 * @param in_size Bytes of the input, a multiple of 4, not 0
 * @param out Receives the output
 * @param out_size Bytes of the output, a multiple of 4
 * @param groups Workgroups dispatched along x
 * @return Whether the output was copied
 */
static inline bool box_render_gpu_compute(
    ecs_world_t *world,
    const char *path,
    const void *in,
    uint32_t in_size,
    void *out,
    uint32_t out_size,
    uint32_t groups)
{
    bool result = false;
    box_shader_output_t code = {0};
    WGPUShaderModule module = NULL;
    WGPUBindGroupLayout layout = NULL;
    WGPUPipelineLayout pipeline_layout = NULL;
    WGPUComputePipeline pipeline = NULL;
    WGPUBuffer input = NULL, output = NULL;
    WGPUBindGroup group = NULL;
    box_gpu_t *gpu = !in_size || !out_size || (out_size & 3) || (in_size & 3) || !groups
        ? NULL : box_gpu_inspect(world, "box_render_gpu_compute");
    if (!gpu) {
        goto done;
    }

    if (box_shader_preprocess(&(box_shader_desc_t){ .path = path }, &code)) {
        ecs_err("%s", code.error ? code.error : path);
        goto done;
    }

    WGPUShaderSourceWGSL wgsl = {
        .chain = { .sType = WGPUSType_ShaderSourceWGSL },
        .code = { .data = code.code, .length = WGPU_STRLEN }
    };
    module = wgpuDeviceCreateShaderModule(gpu->device, &(WGPUShaderModuleDescriptor){
        .nextInChain = &wgsl.chain,
        .label = { .data = path, .length = WGPU_STRLEN }
    });
    WGPUBindGroupLayoutEntry entries[2] = {
        box_gpu_entry_readonly(0, WGPUShaderStage_Compute, 0),
        box_gpu_entry_storage(1, WGPUShaderStage_Compute)
    };
    layout = box_gpu_bind_layout_create(gpu, &(WGPUBindGroupLayoutDescriptor){
        .entryCount = 2,
        .entries = entries
    });
    pipeline_layout = box_gpu_pipeline_layout1(gpu, layout);
    pipeline = wgpuDeviceCreateComputePipeline(gpu->device, &(WGPUComputePipelineDescriptor){
        .layout = pipeline_layout,
        .compute = {
            .module = module,
            .entryPoint = { .data = "main", .length = WGPU_STRLEN }
        }
    });
    input = wgpuDeviceCreateBuffer(gpu->device, &(WGPUBufferDescriptor){
        .usage = WGPUBufferUsage_Storage | WGPUBufferUsage_CopyDst,
        .size = in_size
    });
    box_gpu_queue_write_buffer(gpu->queue, input, 0, in, in_size);
    output = wgpuDeviceCreateBuffer(gpu->device, &(WGPUBufferDescriptor){
        .usage = WGPUBufferUsage_Storage | WGPUBufferUsage_CopySrc,
        .size = out_size
    });
    WGPUBindGroupEntry bindings[2] = {
        { .binding = 0, .buffer = input, .size = in_size },
        { .binding = 1, .buffer = output, .size = out_size }
    };
    group = wgpuDeviceCreateBindGroup(gpu->device, &(WGPUBindGroupDescriptor){
        .layout = layout,
        .entryCount = 2,
        .entries = bindings
    });
    WGPUCommandEncoder encoder = wgpuDeviceCreateCommandEncoder(gpu->device, NULL);
    WGPUComputePassEncoder pass = box_gpu_compute_pass(gpu, encoder, NULL, "probe");
    box_gpu_compute_bind_pipeline(pass, pipeline);
    box_gpu_compute_bind_group(pass, 0, group, 0, NULL);
    box_gpu_compute_dispatch(pass, groups, 1, 1);
    box_gpu_compute_pass_end(pass);
    box_gpu_submit(gpu, encoder);
    result = box_gpu_read(gpu, output, 0, out_size, out);
done:
    BOX_GPU_RELEASE(group, wgpuBindGroupRelease);
    BOX_GPU_RELEASE(output, wgpuBufferRelease);
    BOX_GPU_RELEASE(input, wgpuBufferRelease);
    BOX_GPU_RELEASE(pipeline, wgpuComputePipelineRelease);
    BOX_GPU_RELEASE(pipeline_layout, wgpuPipelineLayoutRelease);
    BOX_GPU_RELEASE(layout, wgpuBindGroupLayoutRelease);
    BOX_GPU_RELEASE(module, wgpuShaderModuleRelease);
    box_shader_output_fini(&code);

    return result;
}

/** Convert a half float to a float.
 *
 * @param h The bits of the half float
 * @return The float
 */
static inline float box_gpu_grass_half(
    uint32_t h)
{
    uint32_t sign = (h >> 15) & 1u, exponent = (h >> 10) & 31u, mantissa = h & 1023u;
    float result;
    if (exponent == 0) {
        result = ldexpf((float)mantissa, -24);
    } else if (exponent == 31) {
        result = mantissa ? NAN : INFINITY;
    } else {
        result = ldexpf((float)(mantissa | 1024u), (int)exponent - 25);
    }

    return sign ? -result : result;
}

/** Read back the blades of a level of the list of the view of a cache of a Grass.
 *
 * @param gpu The backend
 * @param c The cache
 * @param blades The blades of the cache
 * @param level The level
 * @param count Its blades
 * @param out Receives box_render_grass_blade_t
 * @return Whether they were read
 */
static inline bool box_gpu_grass_read_level(
    box_gpu_t *gpu,
    const box_gpu_grass_cache_t *c,
    const box_gpu_grass_blade_t *blades,
    uint32_t level,
    uint32_t count,
    ecs_vec_t *out)
{
    bool result = true;
    uint32_t i;
    if (!count) {
        goto done;
    }

    uint32_t cap = c->caps[BOX_GPU_GRASS_VIEW];
    uint32_t *instances = ecs_os_malloc_n(uint32_t, (int32_t)count * 4);
    result = box_gpu_read(gpu, c->instances,
        ((uint64_t)c->lists[BOX_GPU_GRASS_VIEW] + (uint64_t)level * cap) * 16u,
        count * 16u, instances);
    for (i = 0; result && i < count; i ++) {
        const box_gpu_grass_blade_t *blade = &blades[instances[i * 4u]];
        box_render_grass_blade_t *b = ecs_vec_append_t(NULL, out, box_render_grass_blade_t);
        ecs_os_memcpy_n(b->position, blade->position, float, 3);
        b->yaw = (float)(blade->facing & 65535u) / 65535.0f * 6.28318530718f;
        b->height = box_gpu_grass_half(instances[i * 4u + 1u] & 65535u);
        b->width = box_gpu_grass_half(instances[i * 4u + 1u] >> 16);
        b->tint[0] = 2.0f * (float)(blade->tint & 255u) / 255.0f;
        b->tint[1] = 2.0f * (float)((blade->tint >> 8) & 255u) / 255.0f;
        b->tint[2] = 2.0f * (float)((blade->tint >> 16) & 255u) / 255.0f;
        b->stiffness = (float)((blade->tint >> 24) & 15u) / 15.0f;
        b->phase = (float)(blade->tint >> 28) / 16.0f;
        b->level = (int32_t)level;
    }

    ecs_os_free(instances);
done:
    return result;
}

/** Read back the blades of a Grass the last view that culled them drew, waiting for the copy,
 * for tests. Only call this when the main thread renders, after box_render_sync.
 *
 * @param world The world
 * @param grass The Grass entity
 * @param out Receives box_render_grass_blade_t, the blades of level 0 first
 * @return Whether the backend culled blades of the Grass and they were read
 */
static inline bool box_render_gpu_grass_blades(
    ecs_world_t *world,
    ecs_entity_t grass,
    ecs_vec_t *out)
{
    bool result = false;
    uint32_t draws[BOX_GPU_GRASS_MODE_WORDS], l;
    box_gpu_t *gpu = box_gpu_inspect(world, "box_render_gpu_grass_blades");
    box_gpu_grass_entity_t *e = gpu && gpu->grass ? ecs_map_get_deref(&gpu->grass->entities,
        box_gpu_grass_entity_t, grass) : NULL;
    const box_gpu_grass_cache_t *c = e ? e->last : NULL;
    if (!c || !c->recorded || !c->state) {
        goto done;
    }

    box_gpu_grass_blade_t *blades = ecs_os_malloc((ecs_size_t)c->sizes[0]);
    result = box_gpu_read(gpu, c->state, 0, sizeof(draws), draws) &&
        box_gpu_read(gpu, c->blades, 0, (uint32_t)c->sizes[0], blades);
    for (l = 0; result && l < BOX_GRASS_LODS; l ++) {
        uint32_t count = draws[l * 4u + 1u];
        count = count > c->caps[BOX_GPU_GRASS_VIEW] ? c->caps[BOX_GPU_GRASS_VIEW] : count;
        result = box_gpu_grass_read_level(gpu, c, blades, l, count, out);
    }

    ecs_os_free(blades);
done:
    return result;
}

/** Copy a face of mip 0 of the cubemap of an environment into memory, waiting for the copy.
 *
 * Only call this when the main thread renders, after box_render_sync, as
 * box_render_gpu_read_buffer.
 *
 * @param world The world
 * @param handle Handle of the BOX_RENDER_ENVIRONMENT
 * @param face Face in WebGPU cube order: +X, -X, +Y, -Y, +Z, -Z
 * @param out Receives the linear RGBA texels row by row, four floats each
 * @param count Floats out holds
 * @return Whether the cubemap exists, was written and the texels were copied
 */
static inline bool box_render_gpu_read_environment(
    ecs_world_t *world,
    uint32_t handle,
    uint32_t face,
    float *out,
    int32_t count)
{
    bool result = false;
    box_gpu_t *gpu = face < BOX_GPU_REFLECT_FACES
        ? box_gpu_inspect(world, "box_render_gpu_read_environment") : NULL;
    const box_gpu_environment_t *e = gpu ? box_gpu_environment_get(gpu, handle) : NULL;
    if (!e || !e->written || (int64_t)e->chain.resolution * e->chain.resolution * 4 > count) {
        goto done;
    }

    result = box_gpu_read_texture(gpu, e->chain.texture, 0, (WGPUOrigin3D){ 0, 0, face },
        e->chain.resolution, e->chain.resolution, WGPUTextureFormat_RGBA16Float, out);
done:
    return result;
}

/** What the GPU backend did with the cubemap of an environment source */
typedef struct box_render_environment_state_t {
    int32_t written;        /**< Version the source last wrote, 0 while empty */
    int32_t processed;      /**< Version the mips and the SH were last processed for, 0 for
                             *   none */
    uint32_t filter;        /**< EnvironmentFilter the mips were last processed with */
    int32_t runs;           /**< Times the cubemap was processed since it was created */
} box_render_environment_state_t;

/** Get what the GPU backend did with the cubemap of an environment.
 *
 * Only call this when the main thread renders, after box_render_sync, as
 * box_render_gpu_read_environment.
 *
 * @param world The world
 * @param handle Handle of the BOX_RENDER_ENVIRONMENT
 * @param out Receives the state
 * @return Whether the cubemap exists
 */
static inline bool box_render_gpu_environment_state(
    ecs_world_t *world,
    uint32_t handle,
    box_render_environment_state_t *out)
{
    box_gpu_t *gpu = box_gpu_inspect(world, "box_render_gpu_environment_state");
    const box_gpu_environment_t *e = gpu ? box_gpu_environment_get(gpu, handle) : NULL;
    ecs_os_memset_t(out, 0, box_render_environment_state_t);
    if (e) {
        out->written = e->written;
        out->processed = e->processed;
        out->filter = e->processed_filter;
        out->runs = e->runs;
    }

    return e != NULL;
}

/** Copy the L2 SH irradiance of an environment into memory, waiting for the copy.
 *
 * The coefficients are in the basis and order of mesh.wgsl, convolved with the clamped cosine
 * as the probe SH: irradiance, which the forward pass divides by pi. Only call this when the
 * main thread renders, after box_render_sync, as box_render_gpu_read_environment.
 *
 * @param world The world
 * @param handle Handle of the BOX_RENDER_ENVIRONMENT
 * @param out Receives the linear rgb coefficients, w unused
 * @return Whether the cubemap exists, was processed and the SH was copied
 */
static inline bool box_render_gpu_read_environment_sh(
    ecs_world_t *world,
    uint32_t handle,
    float out[BOX_RENDER_SH_COEFFICIENTS][4])
{
    box_gpu_t *gpu = box_gpu_inspect(world, "box_render_gpu_read_environment_sh");
    const box_gpu_environment_t *e = gpu ? box_gpu_environment_get(gpu, handle) : NULL;

    return e && e->processed &&
        box_gpu_read(gpu, e->chain.sh, 0, (uint32_t)BOX_GPU_PROBE_SIZE, out);
}

/** Get a reflection cube array of the GPU backend for a read of the main thread.
 *
 * @param world The world
 * @param texture Handle of the BOX_RENDER_REFLECTION
 * @param fn Name of the read, for the assert
 * @param gpu Receives the backend
 * @return The cube array, NULL when the backend is not ready or has none
 */
static inline const box_gpu_reflect_t* box_gpu_reflection_inspect(
    ecs_world_t *world,
    uint32_t texture,
    const char *fn,
    box_gpu_t **gpu)
{
    *gpu = box_gpu_inspect(world, fn);

    return *gpu && (*gpu)->reflections ? ecs_map_get_deref(&(*gpu)->reflections->map,
        box_gpu_reflect_t, texture) : NULL;
}

/** Copy a face of mip 0 of a slot of a reflection cube array into memory, waiting for the copy.
 *
 * Only call this when the main thread renders, after box_render_sync, as
 * box_render_gpu_read_buffer.
 *
 * @param world The world
 * @param texture Handle of the BOX_RENDER_REFLECTION
 * @param slot Cubemap slot
 * @param face Face in WebGPU cube order: +X, -X, +Y, -Y, +Z, -Z
 * @param out Receives the linear RGBA texels row by row, four floats each
 * @param count Floats out holds
 * @return Whether the slot exists and its texels were copied
 */
static inline bool box_render_gpu_read_reflection(
    ecs_world_t *world,
    uint32_t texture,
    uint32_t slot,
    uint32_t face,
    float *out,
    int32_t count)
{
    bool result = false;
    box_gpu_t *gpu = NULL;
    const box_gpu_reflect_t *c = face < BOX_GPU_REFLECT_FACES ? box_gpu_reflection_inspect(
        world, texture, "box_render_gpu_read_reflection", &gpu) : NULL;
    if (!c || slot >= c->cubes || (int64_t)c->resolution * c->resolution * 4 > count) {
        goto done;
    }

    result = box_gpu_read_texture(gpu, c->texture, 0,
        (WGPUOrigin3D){ 0, 0, slot * BOX_GPU_REFLECT_FACES + face }, c->resolution,
        c->resolution, WGPUTextureFormat_RGBA16Float, out);
done:
    return result;
}

/** Copy the L2 SH irradiance of a slot of a reflection cube array into memory, waiting for the
 * copy. The coefficients are in the basis and order of mesh.wgsl, convolved with the clamped
 * cosine as the probe SH. Only call this when the main thread renders, after box_render_sync.
 *
 * @param world The world
 * @param texture Handle of the BOX_RENDER_REFLECTION
 * @param slot Cubemap slot
 * @param out Receives the linear rgb coefficients, w unused
 * @return Whether the slot exists and its SH was copied
 */
static inline bool box_render_gpu_read_reflection_sh(
    ecs_world_t *world,
    uint32_t texture,
    uint32_t slot,
    float out[BOX_RENDER_SH_COEFFICIENTS][4])
{
    box_gpu_t *gpu = NULL;
    const box_gpu_reflect_t *c = box_gpu_reflection_inspect(world, texture,
        "box_render_gpu_read_reflection_sh", &gpu);

    return c && slot < c->cubes && box_gpu_read(gpu, c->sh,
        slot * (uint32_t)BOX_GPU_PROBE_SIZE, (uint32_t)BOX_GPU_PROBE_SIZE, out);
}

/** Copy the irradiance of a probe of a BOX_RENDER_VOLUME into memory as L2 SH, waiting for the
 * copy. Only call this when the main thread renders, after box_render_sync.
 *
 * @param world The world
 * @param volume Handle of the BOX_RENDER_VOLUME
 * @param buffer Probe buffer, 0 or 1
 * @param probe Index of the probe
 * @param out Receives the linear rgb coefficients, w unused
 * @return Whether the probe exists and was copied
 */
static inline bool box_render_gpu_read_volume_sh(
    ecs_world_t *world,
    uint32_t volume,
    uint32_t buffer,
    uint32_t probe,
    float out[BOX_RENDER_SH_COEFFICIENTS][4])
{
    bool result = false;
    float zh3[BOX_RENDER_ZH3_VECTORS][4];
    box_gpu_t *gpu = box_gpu_inspect(world, "box_render_gpu_read_volume_sh");
    const box_gpu_volume_t *v = gpu && gpu->probe_volumes && buffer <= 1
        ? ecs_map_get_deref(&gpu->probe_volumes->map, box_gpu_volume_t, volume) : NULL;
    if (!v || probe >= v->count) {
        goto done;
    }

    result = box_gpu_read(gpu, v->probes[buffer], probe * (uint32_t)BOX_GPU_VOLUME_PROBE_SIZE,
        (uint32_t)BOX_GPU_VOLUME_PROBE_SIZE, zh3);
    if (result) {
        box_render_zh3_to_sh(zh3, out);
    }

done:
    return result;
}

/** Read back what one frustum of the cull pass of a view kept in the last target the GPU
 * backend rendered: the view itself or one of its cascades.
 *
 * Only call this when the main thread renders, after box_render_sync, as
 * box_render_gpu_cull_stats.
 *
 * @param world The world
 * @param view Entity with the View
 * @param cascade Cascade, -1 for the view itself
 * @param out Receives the counts in tested and visible
 * @return Whether the last rendered target culled the frustum
 */
static inline bool box_render_gpu_cull_frustum(
    ecs_world_t *world,
    ecs_entity_t view,
    int32_t cascade,
    box_render_cull_stats_t *out)
{
    return box_gpu_cull_stats_read(box_gpu_inspect(world, "box_render_gpu_cull_frustum"),
        view, cascade, false, out);
}

/** A history texture pair of the GPU backend, for tests */
typedef struct box_render_gpu_history_pair_t {
    uint32_t target;            /**< Handle of the target */
    ecs_entity_t view;          /**< View entity */
    uint32_t consumer;          /**< Consumer kind, BOX_GPU_HISTORY_* */
    ecs_entity_t entity;        /**< Entity of the consumer, such as the Bloom effect */
    uint32_t width;             /**< Width of the textures */
    uint32_t height;            /**< Height of the textures */
    uint32_t depth;             /**< Depth of 3D textures, 1 for 2D */
    uint32_t format;            /**< WGPUTextureFormat of the textures */
    const void *read;           /**< Texture view read in the last frame it was used */
    const void *write;          /**< Texture view written in that frame */
    bool valid;                 /**< The read view held the frame before */
    int64_t frame;              /**< Packet frame it was last used in */
} box_render_gpu_history_pair_t;

/** Get the history texture pairs of the GPU backend, for tests. Only call this after
 * box_render_sync, while the render thread is idle.
 *
 * @param world The world
 * @param out Receives the pairs, NULL to only count them
 * @param capacity Pairs out holds
 * @return The pairs of the backend, 0 without the GPU backend
 */
static inline int32_t box_render_gpu_history_pairs(
    ecs_world_t *world,
    box_render_gpu_history_pair_t *out,
    int32_t capacity)
{
    box_render_gpu_device_t device;
    int32_t i, result = 0;
    const box_gpu_histories_t *h = NULL;
    if (box_render_gpu_device(world, &device) && device.ready) {
        h = box_render_gpu(world)->histories;
        result = h ? ecs_vec_count(&h->pairs) : 0;
    }

    for (i = 0; out && i < result && i < capacity; i ++) {
        const box_gpu_history_pair_t *p = *ecs_vec_get_t(&h->pairs, box_gpu_history_pair_t*, i);
        out[i] = (box_render_gpu_history_pair_t){
            .target = p->desc.target,
            .view = p->desc.view,
            .consumer = p->desc.consumer,
            .entity = p->desc.entity,
            .width = p->desc.width,
            .height = p->desc.height,
            .depth = p->desc.depth,
            .format = (uint32_t)p->desc.format,
            .read = p->views[p->write ^ 1],
            .write = p->views[p->write],
            .valid = p->valid,
            .frame = p->frame
        };
    }

    return result;
}

/** Destroy the device of the GPU backend of a world before its next packet, which loses it the
 * way a driver reset or a removed GPU does, to test the recovery.
 *
 * @param world The world
 */
static inline void box_render_gpu_lose_device(
    ecs_world_t *world)
{
    box_gpu_t *gpu = box_render_gpu(world);
    if (gpu) {
        ecs_os_mutex_lock(gpu->lock);
        gpu->lose = true;
        ecs_os_mutex_unlock(gpu->lock);
    }
}

/** Copy the image of a planar reflection of a view into memory, waiting for the copy, for
 * tests. Texel (x, y), y down, lines up with the screen of the view.
 *
 * Only call this when the main thread renders, after box_render_sync, as
 * box_render_gpu_read_buffer. A view rendered by several targets has one image per target;
 * the first one found is read.
 *
 * @param world The world
 * @param view The view entity
 * @param slot Slot of the plane in the view, 0 for the nearest
 * @param width Receives the width of the image, NULL for none
 * @param height Receives the height of the image, NULL for none
 * @param out Receives width times height linear RGBA texels, four floats each, NULL to only
 * check the image exists and get its size
 * @param count Floats out holds
 * @return Whether the image exists and, with out, its texels were copied
 */
static inline bool box_render_gpu_read_planar(
    ecs_world_t *world,
    ecs_entity_t view,
    int32_t slot,
    int32_t *width,
    int32_t *height,
    float *out,
    int32_t count)
{
    bool result = false;
    const box_gpu_planar_image_t *img = NULL;
    int32_t i;
    box_gpu_t *gpu = box_gpu_inspect(world, "box_render_gpu_read_planar");
    for (i = 0; gpu && gpu->planar && i < ecs_vec_count(&gpu->planar->images) && !img; i ++) {
        const box_gpu_planar_image_t *candidate = *ecs_vec_get_t(
            &gpu->planar->images, box_gpu_planar_image_t*, i);
        if (candidate->view == view && candidate->slot == slot) {
            img = candidate;
        }
    }

    if (!img) {
        goto done;
    }

    if (width) {
        *width = (int32_t)img->width;
    }

    if (height) {
        *height = (int32_t)img->height;
    }

    if (!out) {
        result = true;
        goto done;
    }

    if ((int64_t)img->width * img->height * 4 > count) {
        goto done;
    }

    result = box_gpu_read_texture(gpu, img->color, 0, (WGPUOrigin3D){0}, img->width,
        img->height, WGPUTextureFormat_RGBA16Float, out);
done:
    return result;
}

/** The window of a field of WaterRipples the backend last stepped */
typedef struct box_render_ripples_read_t {
    int32_t resolution;     /**< Cells per side */
    float cell;             /**< World units of a cell */
    float corner[2];        /**< World XZ of the corner of the window: cell x, z covers
                             *   corner + (x, z) * cell .. corner + (x + 1, z + 1) * cell */
    float height;           /**< World Y of the Water */
} box_render_ripples_read_t;

/** What box_gpu_ripples_read copies */
typedef enum box_gpu_ripple_read_t {
    BoxGpuRipplesReadHeights,       /**< The heights */
    BoxGpuRipplesReadFoam,          /**< The foam */
    BoxGpuRipplesReadFlow           /**< The world velocity X and Z */
} box_gpu_ripple_read_t;

/** Copy the heights, the foam or the velocity of the field of a Water into memory, see
 * box_render_gpu_read_ripples.
 *
 * @param world The world
 * @param water The Water entity
 * @param what What to copy
 * @param info Receives the window, NULL for none
 * @param out Receives the values, NULL for the window only
 * @param count Floats out holds
 * @return Whether the field exists and was copied
 */
static inline bool box_gpu_ripples_read(
    ecs_world_t *world,
    ecs_entity_t water,
    box_gpu_ripple_read_t what,
    box_render_ripples_read_t *info,
    float *out,
    int32_t count)
{
    bool result = false;
    float *texels = NULL;
    box_gpu_t *gpu = box_gpu_inspect(world, "reading ripples");
    const box_gpu_ripple_field_t *f = gpu && gpu->ripples
        ? (const box_gpu_ripple_field_t*)box_gpu_water_find(&gpu->ripples->fields, water, 0, true)
        : NULL;
    if (!f || !f->textures[0]) {
        goto done;
    }

    if (info) {
        info->resolution = (int32_t)f->resolution;
        info->cell = f->cell;
        info->corner[0] = f->corner[0];
        info->corner[1] = f->corner[1];
        info->height = f->height;
    }

    if (!out) {
        result = true;
        goto done;
    }

    uint32_t texel = what == BoxGpuRipplesReadFlow ? 4 : 1;
    uint32_t values = what == BoxGpuRipplesReadFlow ? 2 : 1, c;
    uint32_t x, z, res = f->resolution;
    if ((int64_t)res * res * values > count) {
        goto done;
    }

    texels = ecs_os_malloc_n(float, (int32_t)(res * res * texel));
    result = box_gpu_read_texture(gpu, what == BoxGpuRipplesReadFlow ? f->velocity
            : what == BoxGpuRipplesReadFoam ? f->foam[f->current] : f->textures[f->current],
        0, (WGPUOrigin3D){0}, res, res,
        texel == 4 ? WGPUTextureFormat_RGBA32Float : WGPUTextureFormat_R32Float, texels);
    for (z = 0; result && z < res; z ++) {
        const float *line = texels + (size_t)((z + (uint32_t)f->origin[1]) % res) * res * texel;
        for (x = 0; x < res; x ++) {
            for (c = 0; c < values; c ++) {
                out[((size_t)z * res + x) * values + c] =
                    line[((x + (uint32_t)f->origin[0]) % res) * texel + c];
            }
        }
    }

done:
    ecs_os_free(texels);
    return result;
}

/** Copy the heights of the field of WaterRipples of a Water into memory, waiting for the copy,
 * in the order of its window: cell x, z of the window at out[z * resolution + x]. Only call this
 * when the main thread renders, after box_render_sync, as box_render_gpu_read_buffer.
 *
 * @param world The world
 * @param water The Water entity
 * @param info Receives the window, NULL for none
 * @param out Receives resolution squared heights in world units, NULL to only get the window
 * @param count Floats out holds
 * @return Whether the field exists and, with out, its heights were copied
 */
static inline bool box_render_gpu_read_ripples(
    ecs_world_t *world,
    ecs_entity_t water,
    box_render_ripples_read_t *info,
    float *out,
    int32_t count)
{
    return box_gpu_ripples_read(world, water, BoxGpuRipplesReadHeights, info, out, count);
}

/** Copy the foam of the field of WaterRipples of a Water into memory like
 * box_render_gpu_read_ripples copies its heights: cell x, z of the window at
 * out[z * resolution + x], 0..1.
 *
 * @param world The world
 * @param water The Water entity
 * @param info Receives the window, NULL for none
 * @param out Receives resolution squared foam values, NULL to only get the window
 * @param count Floats out holds
 * @return Whether the field exists and, with out, its foam was copied
 */
static inline bool box_render_gpu_read_ripple_foam(
    ecs_world_t *world,
    ecs_entity_t water,
    box_render_ripples_read_t *info,
    float *out,
    int32_t count)
{
    return box_gpu_ripples_read(world, water, BoxGpuRipplesReadFoam, info, out, count);
}

/** Copy the water velocity of the WaterRipples field of a Water into memory as the flow pass
 * last wrote it, like box_render_gpu_read_ripples copies its heights: two floats per cell, the
 * world velocity X and Z of cell x, z at out[(z * resolution + x) * 2] in units per second.
 *
 * @param world The world
 * @param water The Water entity
 * @param info Receives the window, NULL for none
 * @param out Receives twice resolution squared floats, NULL to only get the window
 * @param count Floats out holds
 * @return Whether the field exists and, with out, its velocity was copied
 */
static inline bool box_render_gpu_read_ripple_flow(
    ecs_world_t *world,
    ecs_entity_t water,
    box_render_ripples_read_t *info,
    float *out,
    int32_t count)
{
    return box_gpu_ripples_read(world, water, BoxGpuRipplesReadFlow, info, out, count);
}

/** Copy a cascade of the spectrum of the WaterSpectrum owned by an entity into memory, waiting
 * for the copy, as the backend last evolved it. Only call this when the main thread renders,
 * after box_render_sync, as box_render_gpu_read_buffer.
 *
 * Four floats per texel of its largest mip: the slope along X and Z, the height and the slope
 * squared of texel x, z at out[(z * resolution + x) * 4]. Texel x, z covers the world XZ
 * (x, z) * size / resolution - offset of the tile of the cascade.
 *
 * @param world The world
 * @param water The entity that owns the WaterSpectrum
 * @param cascade The cascade
 * @param resolution Receives the texels per side, NULL for none
 * @param out Receives four times resolution squared floats, NULL to only get the resolution
 * @param count Floats out holds
 * @return Whether the spectrum and the cascade exist and, with out, it was copied
 */
static inline bool box_render_gpu_read_spectrum(
    ecs_world_t *world,
    ecs_entity_t water,
    int32_t cascade,
    int32_t *resolution,
    float *out,
    int32_t count)
{
    bool result = false;
    box_gpu_t *gpu = box_gpu_inspect(world, "box_render_gpu_read_spectrum");
    const box_gpu_spectrum_t *f = gpu && gpu->spectra
        ? (const box_gpu_spectrum_t*)box_gpu_water_find(&gpu->spectra->spectra, water, 0, true)
        : NULL;
    if (!f || !f->texture || !f->evolved || cascade < 0 || cascade >= (int32_t)f->cascades) {
        goto done;
    }

    if (resolution) {
        *resolution = (int32_t)f->resolution;
    }

    if (!out) {
        result = true;
        goto done;
    }

    if ((int64_t)f->resolution * f->resolution * 4 > count) {
        goto done;
    }

    result = box_gpu_read_texture(gpu, f->texture, 0, (WGPUOrigin3D){ 0, 0, (uint32_t)cascade },
        f->resolution, f->resolution, WGPUTextureFormat_RGBA16Float, out);
done:
    return result;
}

/** Run the inverse FFT of the spectrum shader on a square grid of complex values and copy the
 * result into memory, waiting for it, for tests. Needs the spectrum shader, which exists once a
 * packet has a WaterSpectrum. Only call this when the main thread renders, after box_render_sync.
 *
 * in has two complex values per texel, (real, imaginary) at in[(z * resolution + x) * 4] and
 * in[... + 2]. out[(z * resolution + x) * 4] receives the real and imaginary transform of the
 * first, the real transform of the second and the sum of squares of the first two.
 *
 * The transform is the sum over (u, v) of in(u, v) e^(2 pi i (u x + v z) / resolution), without
 * normalization, rounded to half floats as the slopes of a spectrum are.
 *
 * @param world The world
 * @param resolution Texels per side, a power of two from
 * BOX_MATERIAL_SPECTRUM_RESOLUTION_MIN to BOX_MATERIAL_SPECTRUM_RESOLUTION_MAX
 * @param in Four times resolution squared floats
 * @param out Receives four times resolution squared floats
 * @return Whether the shader was ready and the result copied
 */
static inline bool box_render_gpu_spectrum_fft(
    ecs_world_t *world,
    int32_t resolution,
    const float *in,
    float *out)
{
    bool result = false;
    box_gpu_t *gpu = box_gpu_inspect(world, "box_render_gpu_spectrum_fft");
    box_gpu_spectrum_t f = {0};
    if (!gpu || !gpu->spectra || resolution < BOX_MATERIAL_SPECTRUM_RESOLUTION_MIN ||
        resolution > BOX_MATERIAL_SPECTRUM_RESOLUTION_MAX ||
        (resolution & (resolution - 1)) || !box_gpu_spectra_pipelines(gpu))
    {
        goto done;
    }

    box_render_water_spectrum_t rec = {
        .resolution = (uint32_t)resolution,
        .cascades = 1,
        .sizes = { 1.0f },
        .cuts = { 0.0f, BOX_RENDER_SPECTRUM_K_MAX }
    };
    box_gpu_spectrum_params_t params;
    box_gpu_spectrum_create(gpu, &f, (uint32_t)resolution, 1);
    box_gpu_spectrum_params(&rec, true, &params);
    box_gpu_queue_write_buffer(gpu->queue, f.params, 0, &params, sizeof(params));
    box_gpu_queue_write_buffer(gpu->queue, f.initial, 0, in,
        (size_t)resolution * (size_t)resolution * 4 * sizeof(float));
    WGPUCommandEncoder encoder = wgpuDeviceCreateCommandEncoder(gpu->device, NULL);
    WGPUComputePassEncoder pass = box_gpu_compute_pass_begin(encoder, NULL);
    box_gpu_spectrum_dispatch(gpu->spectra, pass, &f, false);
    box_gpu_compute_pass_end(pass);
    box_gpu_submit(gpu, encoder);
    result = box_gpu_read_texture(gpu, f.texture, 0, (WGPUOrigin3D){0}, (uint32_t)resolution,
        (uint32_t)resolution, WGPUTextureFormat_RGBA16Float, out);
    box_gpu_spectrum_release(&f);
done:
    return result;
}

#endif
