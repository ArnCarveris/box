/**
 * @file render/gpu_impostor.c
 * @brief Impostor atlases of the webgpu backend: the frames the targets of a packet rendered
 * are copied into their cells, then the atlases the packet reads are written to PNG files.
 *
 * A frame is the sRGB image of the target of one view (render/impostor.c). The copy reads it
 * decoded and writes the albedo through the sRGB view of the atlas, the normal and the depth
 * through its linear view, so those two hold the values the views computed.
 */

#include "gpu.h"
#include "packet_probe.h"
#include "gpu_impostor.h"
#include "gpu_texture.h"

#ifdef BOX_RENDER_WGPU

/** Bytes between the parameters of two copies in the uniform buffer, the uniform offset
 * alignment webgpu guarantees */
#define BOX_GPU_IMPOSTOR_STRIDE (256u)

/** Copies recorded per submit at most: each is a render pass with command buffers of its own, of
 * which Metal has 4096 */
#define BOX_GPU_IMPOSTOR_BATCH (256)

/** Parameters of a copy, the Params of impostor.wgsl */
typedef struct box_gpu_impostor_params_t {
    int32_t cell[4];                /**< Corner of the cell, dilation */
} box_gpu_impostor_params_t;

/** Impostor state of the backend */
typedef struct box_gpu_impostor_t {
    WGPUBindGroupLayout layout;     /**< Binds a frame and the parameters of its copy */
    WGPUPipelineLayout pipeline_layout; /**< Pipeline layout of the copies */
    box_gpu_pipeline_set_t pipelines; /**< Copy into the sRGB or the linear view of an atlas,
                                     *   per color format */
    WGPUBuffer params;              /**< Parameters of the copies, BOX_GPU_IMPOSTOR_STRIDE apart */
    uint64_t params_size;           /**< Bytes of params */
} box_gpu_impostor_t;

/** Get the impostor state of the backend, creating it.
 *
 * @param gpu The backend
 * @return The state
 */
static box_gpu_impostor_t* box_gpu_impostor_get(
    box_gpu_t *gpu)
{
    box_gpu_impostor_t *result = gpu->impostor;
    if (result) {
        goto done;
    }

    result = gpu->impostor = ecs_os_calloc_t(box_gpu_impostor_t);
    WGPUBindGroupLayoutEntry entries[2] = {
        box_gpu_entry_texture(0, WGPUShaderStage_Fragment, WGPUTextureSampleType_Float,
            WGPUTextureViewDimension_2D),
        box_gpu_entry_uniform(1, WGPUShaderStage_Fragment, sizeof(box_gpu_impostor_params_t))
    };
    result->layout = box_gpu_bind_layout_create(gpu,
        &(WGPUBindGroupLayoutDescriptor){ .entryCount = 2, .entries = entries });
    result->pipeline_layout = box_gpu_pipeline_layout1(gpu, result->layout);
done:
    return result;
}

/** Get the copy pipeline of a format of an atlas view.
 *
 * @param gpu The backend
 * @param s The impostor state
 * @param format BOX_GPU_TEXTURE_SRGB for the albedo, else BOX_GPU_TEXTURE_FORMAT
 * @return The pipeline, NULL while the shader or the pipeline does not exist
 */
static WGPURenderPipeline box_gpu_impostor_pipeline(
    box_gpu_t *gpu,
    box_gpu_impostor_t *s,
    WGPUTextureFormat format)
{
    return box_gpu_pipeline_set_get(gpu, &s->pipelines, 0, &(box_gpu_pass_desc_t){
        .shader = BOX_RENDER_SHADER_IMPOSTOR,
        .layout = s->pipeline_layout,
        .format = format
    });
}

/** Make the uniform buffer hold the parameters of a number of copies.
 *
 * @param gpu The backend
 * @param s The impostor state
 * @param count Copies
 */
static void box_gpu_impostor_reserve(
    box_gpu_t *gpu,
    box_gpu_impostor_t *s,
    int32_t count)
{
    uint64_t size = (uint64_t)count * BOX_GPU_IMPOSTOR_STRIDE;
    if (s->params && s->params_size >= size) {
        goto done;
    }

    BOX_GPU_RELEASE(s->params, wgpuBufferRelease);

    s->params_size = size;
    s->params = wgpuDeviceCreateBuffer(gpu->device, &(WGPUBufferDescriptor){
        .usage = WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst,
        .size = size
    });
done:
    return;
}

/** Record the copy of a frame into its cell of its atlas.
 *
 * @param gpu The backend
 * @param s The impostor state
 * @param encoder The encoder
 * @param frame The frame
 * @param index Slot of its parameters in the uniform buffer
 * @param pipeline The pipeline of the view of its atlas
 */
static void box_gpu_impostor_copy(
    box_gpu_t *gpu,
    box_gpu_impostor_t *s,
    WGPUCommandEncoder encoder,
    const box_render_impostor_blit_t *frame,
    int32_t index,
    WGPURenderPipeline pipeline)
{
    const box_render_impostor_blit_t *b = frame;
    box_gpu_target_t *t = ecs_map_get_deref(&gpu->targets, box_gpu_target_t, b->target);
    if (!t || !t->output) {
        gpu->gauge.impostor_retry = gpu->gauge.impostor_frame;
        goto done;
    }

    bool albedo = b->channel == BOX_RENDER_IMPOSTOR_ALBEDO;
    uint32_t size = wgpuTextureGetWidth(t->output);
    box_gpu_texture_t *atlas = box_gpu_texture_output(gpu, b->atlas, b->atlas_size,
        b->atlas_size, BOX_GPU_TEXTURE_FORMAT, albedo, BOX_GPU_TEXTURE_STANDALONE);
    box_gpu_impostor_params_t params = {
        .cell = { (int32_t)b->x, (int32_t)b->y, (int32_t)b->dilate, 0 }
    };
    uint64_t offset = (uint64_t)index * BOX_GPU_IMPOSTOR_STRIDE;
    if (!atlas || b->x + size > b->atlas_size || b->y + size > b->atlas_size) {
        gpu->gauge.impostor_retry = gpu->gauge.impostor_frame;
        goto done;
    }

    box_gpu_queue_write_buffer(gpu->queue, s->params, offset, &params, sizeof(params));
    WGPUTextureViewDescriptor dst_desc = WGPU_TEXTURE_VIEW_DESCRIPTOR_INIT;
    dst_desc.format = albedo ? BOX_GPU_TEXTURE_SRGB : BOX_GPU_TEXTURE_FORMAT;
    dst_desc.dimension = WGPUTextureViewDimension_2D;
    dst_desc.baseMipLevel = 0;
    dst_desc.mipLevelCount = 1;
    dst_desc.baseArrayLayer = 0;
    dst_desc.arrayLayerCount = 1;
    dst_desc.aspect = WGPUTextureAspect_All;
    dst_desc.usage = WGPUTextureUsage_RenderAttachment;
    WGPUTextureView dst = wgpuTextureCreateView(atlas->texture, &dst_desc);
    WGPUTextureView src = wgpuTextureCreateView(t->output, NULL);
    WGPUBindGroupEntry entries[2] = {
        { .binding = 0, .textureView = src },
        {
            .binding = 1,
            .buffer = s->params,
            .offset = offset,
            .size = sizeof(box_gpu_impostor_params_t)
        }
    };
    WGPUBindGroup group = wgpuDeviceCreateBindGroup(gpu->device, &(WGPUBindGroupDescriptor){
        .layout = s->layout,
        .entryCount = 2,
        .entries = entries
    });
    WGPURenderPassColorAttachment attachment = {
        .view = dst,
        .depthSlice = WGPU_DEPTH_SLICE_UNDEFINED,
        .loadOp = WGPULoadOp_Load,
        .storeOp = WGPUStoreOp_Store
    };
    WGPURenderPassEncoder pass = box_gpu_render_pass(gpu, encoder,
        &(WGPURenderPassDescriptor){
            .colorAttachmentCount = 1,
            .colorAttachments = &attachment
        }, "impostors");
    box_gpu_pass_bind_pipeline(pass, pipeline);
    box_gpu_pass_bind_group(pass, 0, group, 0, NULL);
    wgpuRenderPassEncoderSetViewport(pass, (float)b->x, (float)b->y, (float)size, (float)size,
        0.0f, 1.0f);
    wgpuRenderPassEncoderSetScissorRect(pass, b->x, b->y, size, size);
    box_gpu_pass_draw(pass, 3, 1, 0, 0);
    wgpuRenderPassEncoderEnd(pass);
    wgpuRenderPassEncoderRelease(pass);
    wgpuBindGroupRelease(group);
    wgpuTextureViewRelease(src);
    wgpuTextureViewRelease(dst);
    if (b->last) {
        box_gpu_texture_output_written(gpu, b->atlas);
    }

done:
    return;
}

void box_gpu_impostor_render(
    box_gpu_t *gpu,
    const box_render_packet_t *packet)
{
    int32_t i, frames = ecs_vec_count(&packet->impostor_blits);
    int32_t reads = ecs_vec_count(&packet->impostor_reads);
    if (!frames && !reads) {
        goto done;
    }

    box_gpu_impostor_t *s = box_gpu_impostor_get(gpu);
    WGPUCommandEncoder encoder = wgpuDeviceCreateCommandEncoder(gpu->device, NULL);
    if (frames) {
        WGPURenderPipeline color = box_gpu_impostor_pipeline(gpu, s, BOX_GPU_TEXTURE_SRGB);
        WGPURenderPipeline linear = box_gpu_impostor_pipeline(gpu, s, BOX_GPU_TEXTURE_FORMAT);
        gpu->gauge.impostor_frame = packet->frame;
        if (!color || !linear || box_gpu_pipelines_building(gpu)) {
            gpu->gauge.impostor_retry = packet->frame;
        } else {
            box_gpu_impostor_reserve(gpu, s, frames);
            for (i = 0; i < frames; i ++) {
                const box_render_impostor_blit_t *frame = ecs_vec_get_t(
                    &packet->impostor_blits, box_render_impostor_blit_t, i);
                if (i && !(i % BOX_GPU_IMPOSTOR_BATCH)) {
                    box_gpu_submit(gpu, encoder);
                    encoder = wgpuDeviceCreateCommandEncoder(gpu->device, NULL);
                }

                box_gpu_impostor_copy(gpu, s, encoder, frame, i,
                    frame->channel == BOX_RENDER_IMPOSTOR_ALBEDO ? color : linear);
            }
        }
    }

    box_gpu_capture_t **captures = reads ? ecs_os_calloc_n(box_gpu_capture_t*, reads) : NULL;
    for (i = 0; i < reads; i ++) {
        const box_render_impostor_read_t *r = ecs_vec_get_t(
            &packet->impostor_reads, box_render_impostor_read_t, i);
        box_gpu_texture_t *tex = box_gpu_texture_get(gpu, r->atlas);
        if (tex) {
            captures[i] = box_gpu_capture_texture(gpu, encoder, tex->texture);
        } else {
            ecs_err("impostor atlas %u has no image to write", r->atlas);
            gpu->pending.errors ++;
        }
    }

    box_gpu_submit(gpu, encoder);

    for (i = 0; i < reads; i ++) {
        const box_render_impostor_read_t *r = ecs_vec_get_t(
            &packet->impostor_reads, box_render_impostor_read_t, i);
        if (captures[i]) {
            box_gpu_capture_texture_write(gpu, captures[i],
                box_render_packet_data(packet, r->path));
        }
    }

    ecs_os_free(captures);
done:
    return;
}

void box_gpu_impostor_fini(
    box_gpu_t *gpu)
{
    box_gpu_impostor_t *s = gpu->impostor;
    if (!s) {
        goto done;
    }

    box_gpu_pipeline_set_fini(&s->pipelines);
    BOX_GPU_RELEASE(s->params, wgpuBufferRelease);

    wgpuPipelineLayoutRelease(s->pipeline_layout);
    wgpuBindGroupLayoutRelease(s->layout);
    ecs_os_free(s);
    gpu->impostor = NULL;
done:
    return;
}

#endif
