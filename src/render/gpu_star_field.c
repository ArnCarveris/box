/**
 * @file render/gpu_star_field.c
 * @brief Star fields of the webgpu backend: the stars of the StarFields a view draws, generated
 * in the vertex stage of etc/shaders/star_field.wgsl, one instanced quad per star.
 *
 * A view draws its fields in its forward pass right after its sky, before the blended draws: a
 * star passes the depth test only where the depth is still the clear value, so geometry hides
 * it, and adds its light to the target. Without fields nothing is recorded.
 *
 * Group 1 holds the uniform of a draw (box_gpu_star_uniforms_t); the uniforms of every draw of a
 * packet follow each other in one buffer, which grows when a draw does not fit.
 */

#include "gpu.h"
#include "gpu_atmosphere.h"

#ifdef BOX_RENDER_WGPU

/** Bytes the uniform of a draw takes in the buffer: the offset alignment of webgpu */
#define BOX_GPU_STAR_UNIFORM_STRIDE (256u)

/** Smallest buffer of the draws of a packet in bytes */
#define BOX_GPU_STAR_BUFFER_MIN (4096u)

/** Uniform of a draw, matching StarDraw in star_field.wgsl */
typedef struct box_gpu_star_uniforms_t {
    float rotation[3][4];           /**< Columns of the world space from the local space of the
                                     *   field, applied to directions */
    float params[4];                /**< brightness, falloff, size, saturation */
    float shape[4];                 /**< temperature_min, temperature_max, band, band_width */
    uint32_t seed;                  /**< Seed of the hash */
    uint32_t count;                 /**< Stars */
    uint32_t pad[2];                /**< Padding to the size of StarDraw */
} box_gpu_star_uniforms_t;

struct box_gpu_star_fields_t {
    WGPUBindGroupLayout layout;     /**< Uniform of a draw */
    WGPUPipelineLayout pipeline_layout; /**< View group and the group of a draw */
    box_gpu_pipeline_set_t pipelines; /**< Pipeline per color format */
    WGPUBuffer buffer;              /**< Uniforms of the draws of the packet */
    uint64_t size;                  /**< Bytes of the buffer */
    uint64_t used;                  /**< Bytes of the buffer the draws of the packet took */
};

void box_gpu_star_fields_init(
    box_gpu_t *gpu)
{
    box_gpu_star_fields_t *f = ecs_os_calloc_t(box_gpu_star_fields_t);
    WGPUBindGroupLayoutEntry entry = box_gpu_entry_uniform(0, WGPUShaderStage_Vertex,
        sizeof(box_gpu_star_uniforms_t));
    f->layout = wgpuDeviceCreateBindGroupLayout(gpu->device,
        &(WGPUBindGroupLayoutDescriptor){ .entryCount = 1, .entries = &entry });
    WGPUBindGroupLayout groups[2] = { gpu->view_layout, f->layout };
    f->pipeline_layout = wgpuDeviceCreatePipelineLayout(gpu->device,
        &(WGPUPipelineLayoutDescriptor){
            .bindGroupLayoutCount = 2,
            .bindGroupLayouts = groups
        });
    gpu->star_fields = f;
}

void box_gpu_star_fields_fini(
    box_gpu_t *gpu)
{
    box_gpu_star_fields_t *f = gpu->star_fields;
    if (!f) {
        goto done;
    }

    box_gpu_pipeline_set_fini(&f->pipelines);
    BOX_GPU_RELEASE(f->buffer, wgpuBufferRelease);

    wgpuPipelineLayoutRelease(f->pipeline_layout);
    wgpuBindGroupLayoutRelease(f->layout);
    ecs_os_free(f);
    gpu->star_fields = NULL;
done:
    return;
}

void box_gpu_star_fields_begin(
    box_gpu_t *gpu)
{
    if (gpu->star_fields) {
        gpu->star_fields->used = 0;
    }
}

/** Get the pipeline that draws into a color format, created on first use and again when the
 * shader was recompiled.
 *
 * A fragment passes where its depth, the clear value 0 of reverse Z, is greater or equal to the
 * depth of the pass, only where no geometry was drawn; there is no depth write. The color adds
 * to the target, the alpha of the target is kept.
 *
 * @param gpu The backend
 * @param format The format of the color target
 * @return The pipeline, NULL until the shader exists
 */
static WGPURenderPipeline box_gpu_star_pipeline(
    box_gpu_t *gpu,
    WGPUTextureFormat format)
{
    box_gpu_star_fields_t *f = gpu->star_fields;

    return box_gpu_pipeline_set_get(gpu, &f->pipelines, 0, &(box_gpu_pass_desc_t){
        .shader = BOX_RENDER_SHADER_STAR_FIELD,
        .layout = f->pipeline_layout,
        .format = format,
        .blend = &box_gpu_blend_add,
        .depth = WGPUCompareFunction_GreaterEqual
    });
}

bool box_gpu_star_fields_ready(
    box_gpu_t *gpu,
    const box_render_view_t *v)
{
    return gpu->star_fields && v->star_count > 0 &&
        box_gpu_shader_get(gpu, BOX_RENDER_SHADER_STAR_FIELD) != NULL;
}

/** Make room for the uniforms of the draws of a view in the buffer of the packet, replacing the
 * buffer with a larger one when they do not fit; earlier draws keep the old one through their
 * bind groups.
 *
 * @param gpu The backend
 * @param need Bytes of the draws
 * @return Offset of the first draw in the buffer
 */
static uint64_t box_gpu_star_reserve(
    box_gpu_t *gpu,
    uint64_t need)
{
    box_gpu_star_fields_t *f = gpu->star_fields;
    uint64_t offset = f->used;
    if (!f->buffer || offset + need > f->size) {
        uint64_t size = f->size ? f->size : BOX_GPU_STAR_BUFFER_MIN;
        while (size < need * 2) {
            size *= 2;
        }

        BOX_GPU_RELEASE(f->buffer, wgpuBufferRelease);

        f->buffer = wgpuDeviceCreateBuffer(gpu->device, &(WGPUBufferDescriptor){
            .usage = WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst,
            .size = size
        });
        f->size = size;
        offset = 0;
    }

    f->used = offset + need;

    return offset;
}

/** Write the uniform of a star field.
 *
 * @param s The record of the field
 * @param out Receives the uniform
 */
static void box_gpu_star_uniforms(
    const box_render_star_field_t *s,
    box_gpu_star_uniforms_t *out)
{
    int32_t k;
    ecs_os_memset_t(out, 0, box_gpu_star_uniforms_t);
    for (k = 0; k < 3; k ++) {
        glm_vec3_copy(ECS_CONST_CAST(float*, s->rotation[k]), out->rotation[k]);
    }

    out->params[0] = s->brightness;
    out->params[1] = s->falloff;
    out->params[2] = s->size;
    out->params[3] = s->saturation;
    out->shape[0] = s->temperature_min;
    out->shape[1] = s->temperature_max;
    out->shape[2] = s->band;
    out->shape[3] = s->band_width;
    out->seed = s->seed;
    out->count = (uint32_t)s->count;
}

bool box_gpu_star_fields_draw(
    box_gpu_t *gpu,
    WGPURenderPassEncoder pass,
    WGPUTextureFormat format,
    const box_render_packet_t *packet,
    const box_render_view_t *v)
{
    box_gpu_star_fields_t *f = gpu->star_fields;
    WGPURenderPipeline pipeline = box_gpu_star_fields_ready(gpu, v)
        ? box_gpu_star_pipeline(gpu, format)
        : NULL;
    bool result = false;
    int32_t i;
    if (!pipeline || v->star_first + v->star_count > ecs_vec_count(&packet->star_fields)) {
        goto done;
    }

    const box_render_star_field_t *fields = ecs_vec_get_t(
        &packet->star_fields, box_render_star_field_t, v->star_first);
    uint64_t offset = box_gpu_star_reserve(gpu,
        (uint64_t)v->star_count * BOX_GPU_STAR_UNIFORM_STRIDE);
    WGPUBindGroupEntry entry = {
        .binding = 0,
        .buffer = f->buffer,
        .offset = 0,
        .size = sizeof(box_gpu_star_uniforms_t)
    };
    wgpuRenderPassEncoderSetPipeline(pass, pipeline);
    result = true;
    for (i = 0; i < v->star_count; i ++) {
        box_gpu_star_uniforms_t u;
        if (fields[i].count <= 0) {
            continue;
        }

        uint64_t at = offset + (uint64_t)i * BOX_GPU_STAR_UNIFORM_STRIDE;
        box_gpu_star_uniforms(&fields[i], &u);
        wgpuQueueWriteBuffer(gpu->queue, f->buffer, at, &u, sizeof(u));
        entry.offset = at;
        WGPUBindGroup group = wgpuDeviceCreateBindGroup(gpu->device,
            &(WGPUBindGroupDescriptor){
                .layout = f->layout,
                .entryCount = 1,
                .entries = &entry
            });
        wgpuRenderPassEncoderSetBindGroup(pass, 1, group, 0, NULL);
        wgpuRenderPassEncoderDraw(pass, 6, (uint32_t)fields[i].count, 0, 0);
        wgpuBindGroupRelease(group);
        gpu->pending.draws ++;
        gpu->pending.star_fields ++;
    }

done:
    return result;
}

#endif
