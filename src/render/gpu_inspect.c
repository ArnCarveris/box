/**
 * @file render/gpu_inspect.c
 * @brief Readbacks of the webgpu backend that inspect its state from the main thread: the
 * shared preamble of every box_render_gpu_read_*, the blocking buffer and texture reads they
 * use, the readbacks only tests call (buffers, the casters a shadow tile kept, the levels of a
 * depth pyramid, the atmosphere LUTs, a compute shader that samples a terrain and the blades of a
 * Grass) and the stubs of the read API for builds without the webgpu backend.
 */

#include "gpu.h"
#include "../app/load.h"
#include "gpu_cull.h"
#include "gpu_grass.h"
#include "preprocess.h"
#include "gpu_atmosphere.h"
#include "gpu_draw.h"
#include "packet_atmosphere.h"
#include "render_test.h"
#include "environment.h"
#include "gpu_terrain.h"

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
                dst[x] = box_gpu_half_to_float(((const uint16_t*)line)[x]);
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

uint64_t box_render_gpu_buffer_size(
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

bool box_render_gpu_cull_tile(
    ecs_world_t *world,
    int32_t tile,
    box_render_cull_stats_t *out)
{
    bool result = false;
    ecs_vec_t args = {0};
    uint32_t words = 0;
    int32_t i;
    ecs_os_memset_t(out, 0, box_render_cull_stats_t);
    box_gpu_t *gpu = box_gpu_inspect(world, "box_render_gpu_cull_tile");
    if (!gpu || !gpu->atlas_counts) {
        goto done;
    }

    for (i = 0; i < ecs_vec_count(&gpu->atlas_reads); i ++) {
        const box_gpu_atlas_read_t *r = ecs_vec_get_t(&gpu->atlas_reads, box_gpu_atlas_read_t, i);
        if (r->tile == tile && (r->args + 1) * BOX_GPU_DRAW_ARGS > words) {
            words = (r->args + 1) * BOX_GPU_DRAW_ARGS;
        }
    }

    if (!words || words * sizeof(uint32_t) > gpu->atlas_counts_size) {
        goto done;
    }

    ecs_vec_init_t(NULL, &args, uint32_t, (int32_t)words);
    ecs_vec_set_count_t(NULL, &args, uint32_t, (int32_t)words);
    uint32_t *counts = ecs_vec_first(&args);
    if (!box_gpu_read(gpu, gpu->atlas_counts, 0, words * (uint32_t)sizeof(uint32_t), counts)) {
        goto done;
    }

    for (i = 0; i < ecs_vec_count(&gpu->atlas_reads); i ++) {
        const box_gpu_atlas_read_t *r = ecs_vec_get_t(&gpu->atlas_reads, box_gpu_atlas_read_t, i);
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
static void box_gpu_inspect_depth(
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

int32_t box_render_gpu_hiz_levels(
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
    if (!gpu || !gpu->cull.hiz_first || !gpu->cull.hiz_reduce) {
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

bool box_render_gpu_read_atmosphere(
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

bool box_render_gpu_terrain_compute(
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
    WGPUBindGroupLayout layouts[2] = { gpu->terrain.sample_layout, layout };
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
static bool box_gpu_grass_read_level(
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

bool box_render_gpu_grass_blades(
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

#else

bool box_render_gpu_cull_tile(
    ecs_world_t *world,
    int32_t tile,
    box_render_cull_stats_t *out)
{
    (void)world;
    (void)tile;
    ecs_os_memset_t(out, 0, box_render_cull_stats_t);

    return false;
}

int32_t box_render_gpu_hiz_levels(
    ecs_world_t *world,
    int32_t width,
    int32_t height,
    const float *depth,
    float *out,
    int32_t capacity)
{
    (void)world;
    (void)width;
    (void)height;
    (void)depth;
    (void)out;
    (void)capacity;

    return 0;
}

bool box_render_gpu_read_atmosphere(
    ecs_world_t *world,
    uint32_t handle,
    box_render_atmos_pass_t lut,
    float *out,
    int32_t count)
{
    (void)world;
    (void)handle;
    (void)lut;
    (void)out;
    (void)count;

    return false;
}

bool box_render_gpu_terrain_compute(
    ecs_world_t *world,
    ecs_entity_t terrain,
    const char *path,
    const void *in,
    uint32_t in_size,
    void *out,
    uint32_t out_size,
    uint32_t groups)
{
    (void)world;
    (void)terrain;
    (void)path;
    (void)in;
    (void)in_size;
    (void)out;
    (void)out_size;
    (void)groups;

    return false;
}

bool box_render_gpu_grass_blades(
    ecs_world_t *world,
    ecs_entity_t grass,
    ecs_vec_t *out)
{
    (void)world;
    (void)grass;
    (void)out;

    return false;
}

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

uint64_t box_render_gpu_buffer_size(
    ecs_world_t *world,
    uint32_t handle)
{
    (void)world;
    (void)handle;

    return 0;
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

bool box_render_gpu_volume_bytes(
    ecs_world_t *world,
    uint32_t volume,
    uint64_t *out)
{
    (void)world;
    (void)volume;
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
