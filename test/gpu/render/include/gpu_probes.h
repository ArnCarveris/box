/**
 * @file gpu_probes.h
 * @brief Readbacks of the webgpu backend that only the GPU tests use: the size of a buffer, the
 * casters a shadow tile kept, the levels of a depth pyramid, the atmosphere LUTs, a compute shader that
 * samples a terrain and the blades of a Grass. Only call them when the main thread renders,
 * after box_render_sync.
 */

#ifndef GPU_PROBES_H
#define GPU_PROBES_H

#include <box.h>
#include "gpu.h"
#include "gpu_atmosphere.h"
#include "gpu_cull.h"
#include "gpu_draw.h"
#include "gpu_grass.h"
#include "gpu_shadow.h"
#include "gpu_terrain.h"
#include "preprocess.h"
#include "render_test.h"

/** A grass blade the GPU backend placed, read back for tests */
typedef struct box_render_grass_blade_t {
    float position[3];          /**< Local world position of its base in the packet that
                                 *   placed it */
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

/** Shader that writes a depth image into a depth texture, one depth per pixel */
static const char *box_gpu_inspect_depth_wgsl =
    "override width: u32;\n"
    "@group(0) @binding(0) var<storage, read> depths: array<f32>;\n"
    "@vertex fn vs(@builtin(vertex_index) i: u32) -> @builtin(position) vec4f {\n"
    "    let uv = vec2f(f32((i << 1u) & 2u), f32(i & 2u));\n"
    "    return vec4f(uv * 2.0 - 1.0, 0.0, 1.0);\n"
    "}\n"
    "@fragment fn fs(@builtin(position) p: vec4f) -> @builtin(frag_depth) f32 {\n"
    "    let at = vec2u(p.xy);\n"
    "    return depths[at.y * width + at.x];\n"
    "}\n";

/** Draw a depth image into a depth texture.
 *
 * @param gpu The backend
 * @param encoder The encoder
 * @param width Width of the image
 * @param height Height of the image
 * @param depth The depths, row by row
 * @param target View of a Depth32Float texture of the size of the image
 */
static inline void box_gpu_inspect_depth(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    uint32_t width,
    uint32_t height,
    const float *depth,
    WGPUTextureView target)
{
    uint64_t size = (uint64_t)width * height * sizeof(float);
    WGPUBuffer buffer = wgpuDeviceCreateBuffer(gpu->device, &(WGPUBufferDescriptor){
        .usage = WGPUBufferUsage_Storage | WGPUBufferUsage_CopyDst,
        .size = size
    });
    box_gpu_queue_write_buffer(gpu->queue, buffer, 0, depth, (size_t)size);
    WGPUShaderSourceWGSL wgsl = {
        .chain = { .sType = WGPUSType_ShaderSourceWGSL },
        .code = { .data = box_gpu_inspect_depth_wgsl, .length = WGPU_STRLEN }
    };
    WGPUShaderModule module = wgpuDeviceCreateShaderModule(gpu->device,
        &(WGPUShaderModuleDescriptor){ .nextInChain = &wgsl.chain });
    WGPUBindGroupLayoutEntry entry = box_gpu_entry_readonly(0, WGPUShaderStage_Fragment, 0);
    WGPUBindGroupLayout layout = wgpuDeviceCreateBindGroupLayout(gpu->device,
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
    if (!gpu || !gpu->cull || !gpu->cull->hiz_first || !gpu->cull->hiz_reduce) {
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
    box_gpu_inspect_depth(gpu, encoder, (uint32_t)width, (uint32_t)height, depth, view);
    box_gpu_hiz_build(gpu, encoder, hiz, view);
    box_gpu_submit(gpu, encoder);
    at = 0;
    for (l = 0; l < hiz->levels; l ++) {
        uint32_t w = hiz->width >> l, h = hiz->height >> l;
        w = w ? w : 1;
        h = h ? h : 1;
        if (!box_gpu_read_texture(gpu, hiz->texture, l, (WGPUOrigin3D){0}, w, h,
            WGPUTextureFormat_R32Float, &out[at]))
        {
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

/** Read back the blades of a level of a Grass.
 *
 * @param gpu The backend
 * @param e The Grass
 * @param level The level
 * @param count Its blades
 * @param out Receives box_render_grass_blade_t
 * @return Whether they were read
 */
static inline bool box_gpu_grass_read_level(
    box_gpu_t *gpu,
    const box_gpu_grass_entity_t *e,
    uint32_t level,
    uint32_t count,
    ecs_vec_t *out)
{
    bool result = true;
    uint32_t i;
    if (!count) {
        goto done;
    }

    box_gpu_grass_blade_t *blades = ecs_os_malloc_n(box_gpu_grass_blade_t, (int32_t)count);
    result = box_gpu_read(gpu, e->blades,
        level * e->capacity * (uint32_t)sizeof(box_gpu_grass_blade_t),
        count * (uint32_t)sizeof(box_gpu_grass_blade_t), blades);
    for (i = 0; result && i < count; i ++) {
        box_render_grass_blade_t *b = ecs_vec_append_t(NULL, out, box_render_grass_blade_t);
        ecs_os_memcpy_n(b->position, blades[i].position, float, 3);
        b->yaw = blades[i].yaw;
        b->height = blades[i].height;
        b->width = blades[i].width;
        b->tint[0] = 2.0f * (float)(blades[i].tint & 255u) / 255.0f;
        b->tint[1] = 2.0f * (float)((blades[i].tint >> 8) & 255u) / 255.0f;
        b->tint[2] = 2.0f * (float)((blades[i].tint >> 16) & 255u) / 255.0f;
        b->stiffness = (float)((blades[i].tint >> 24) & 15u) / 15.0f;
        b->phase = (float)(blades[i].tint >> 28) / 16.0f;
        b->level = (int32_t)level;
    }

    ecs_os_free(blades);
done:
    return result;
}

/** Read back the blades of a Grass as the last view that placed them left them, waiting for the
 * copy, for tests. Only call this when the main thread renders, after box_render_sync.
 *
 * @param world The world
 * @param grass The Grass entity
 * @param out Receives box_render_grass_blade_t, the blades of level 0 first
 * @return Whether the backend placed blades of the Grass and they were read
 */
static inline bool box_render_gpu_grass_blades(
    ecs_world_t *world,
    ecs_entity_t grass,
    ecs_vec_t *out)
{
    bool result = false;
    uint32_t counters[BOX_GPU_GRASS_COUNTERS / sizeof(uint32_t)], l;
    box_gpu_t *gpu = box_gpu_inspect(world, "box_render_gpu_grass_blades");
    box_gpu_grass_entity_t *e = gpu && gpu->grass ? ecs_map_get_deref(&gpu->grass->entities,
        box_gpu_grass_entity_t, grass) : NULL;
    if (!e || !e->recorded || !e->counters) {
        goto done;
    }

    result = box_gpu_read(gpu, e->counters, 0, BOX_GPU_GRASS_COUNTERS, counters);
    for (l = 0; result && l < BOX_GRASS_LODS; l ++) {
        uint32_t count = counters[l * 4u + 1u];
        count = count > e->capacity ? e->capacity : count;
        result = box_gpu_grass_read_level(gpu, e, l, count, out);
    }

done:
    return result;
}

#endif
