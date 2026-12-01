/**
 * @file render/gpu_debug_cascades.c
 * @brief Shadow cascades of a view (ViewDebug.cascades), drawn in its debug pass as a tint over
 * what each cascade shadows (etc/shaders/debug_cascades.wgsl) and the box of each cascade.
 */

#include "gpu.h"
#include "../../etc/shaders/include/cascade_color.h"

#ifdef BOX_RENDER_WGPU

struct box_gpu_cascades_t {
    WGPUBindGroupLayout layout;     /**< Depth of the view */
    WGPUPipelineLayout pipeline_layout; /**< View and depth groups */
    ecs_map_t pipelines;            /**< Color format to the WGPURenderPipeline */
    int32_t revision;               /**< Revision of the shader of the pipelines */
};

void box_gpu_cascades_init(
    box_gpu_t *gpu)
{
    box_gpu_cascades_t *c = ecs_os_calloc_t(box_gpu_cascades_t);
    WGPUBindGroupLayoutEntry entry = {
        .binding = 0,
        .visibility = WGPUShaderStage_Fragment,
        .texture = {
            .sampleType = WGPUTextureSampleType_Depth,
            .viewDimension = WGPUTextureViewDimension_2D
        }
    };
    c->layout = wgpuDeviceCreateBindGroupLayout(gpu->device,
        &(WGPUBindGroupLayoutDescriptor){ .entryCount = 1, .entries = &entry });
    WGPUBindGroupLayout groups[2] = { gpu->view_layout, c->layout };
    c->pipeline_layout = wgpuDeviceCreatePipelineLayout(gpu->device,
        &(WGPUPipelineLayoutDescriptor){
            .bindGroupLayoutCount = 2,
            .bindGroupLayouts = groups
        });
    ecs_map_init(&c->pipelines, NULL);
    gpu->cascades = c;
}

/** Release the pipelines of every format.
 *
 * @param c The cascade state
 */
static void box_gpu_cascades_pipelines_free(
    box_gpu_cascades_t *c)
{
    ecs_map_iter_t it = ecs_map_iter(&c->pipelines);
    while (ecs_map_next(&it)) {
        WGPURenderPipeline pipeline = (WGPURenderPipeline)(uintptr_t)ecs_map_value(&it);
        if (pipeline) {
            wgpuRenderPipelineRelease(pipeline);
        }
    }

    ecs_map_clear(&c->pipelines);
}

void box_gpu_cascades_fini(
    box_gpu_t *gpu)
{
    box_gpu_cascades_t *c = gpu->cascades;
    if (!c) {
        goto done;
    }

    box_gpu_cascades_pipelines_free(c);
    ecs_map_fini(&c->pipelines);
    wgpuPipelineLayoutRelease(c->pipeline_layout);
    wgpuBindGroupLayoutRelease(c->layout);
    ecs_os_free(c);
    gpu->cascades = NULL;
done:
    return;
}

bool box_gpu_cascades_enabled(
    const box_render_view_t *v)
{
    return v->debug.cascades && v->shadows.enabled && box_camera_has_depth(&v->camera_data);
}

/** Create the pipeline that tints a color format. It reads the depth of the view, and the
 * premultiplied color and alpha blend over the target.
 *
 * @param gpu The backend
 * @param module The shader
 * @param format The format of the color target
 * @return The pipeline, NULL while it is created
 */
static WGPURenderPipeline box_gpu_cascades_pipeline_new(
    box_gpu_t *gpu,
    WGPUShaderModule module,
    WGPUTextureFormat format)
{
    WGPUBlendComponent over = {
        .operation = WGPUBlendOperation_Add,
        .srcFactor = WGPUBlendFactor_One,
        .dstFactor = WGPUBlendFactor_OneMinusSrcAlpha
    };
    WGPUBlendState blend = { .color = over, .alpha = over };
    WGPUColorTargetState target = {
        .format = format,
        .blend = &blend,
        .writeMask = WGPUColorWriteMask_All
    };
    WGPUFragmentState fragment = {
        .module = module,
        .entryPoint = { .data = "fs", .length = WGPU_STRLEN },
        .targetCount = 1,
        .targets = &target
    };
    WGPUDepthStencilState depth = {
        .format = BOX_GPU_DEPTH_FORMAT,
        .depthWriteEnabled = WGPUOptionalBool_False,
        .depthCompare = WGPUCompareFunction_Always,
        .stencilFront = { .compare = WGPUCompareFunction_Always },
        .stencilBack = { .compare = WGPUCompareFunction_Always }
    };

    return box_gpu_render_pipeline(gpu, &(WGPURenderPipelineDescriptor){
        .layout = gpu->cascades->pipeline_layout,
        .vertex = {
            .module = module,
            .entryPoint = { .data = "vs", .length = WGPU_STRLEN }
        },
        .primitive = {
            .topology = WGPUPrimitiveTopology_TriangleList,
            .frontFace = WGPUFrontFace_CCW,
            .cullMode = WGPUCullMode_None
        },
        .depthStencil = &depth,
        .multisample = { .count = 1, .mask = 0xFFFFFFFF },
        .fragment = &fragment
    });
}

WGPURenderPipeline box_gpu_cascades_pipeline(
    box_gpu_t *gpu,
    WGPUTextureFormat format)
{
    box_gpu_cascades_t *c = gpu->cascades;
    box_gpu_shader_t *shader = ecs_map_get_deref(
        &gpu->shaders, box_gpu_shader_t, BOX_RENDER_SHADER_DEBUG_CASCADES);
    WGPURenderPipeline result = NULL;
    ecs_map_val_t *cached;
    if (!c || !shader || !shader->module) {
        goto done;
    }

    if (c->revision != shader->revision) {
        box_gpu_cascades_pipelines_free(c);
        c->revision = shader->revision;
    }

    cached = ecs_map_ensure(&c->pipelines, (ecs_map_key_t)(uint32_t)format);
    if (!*cached) {
        *cached = (ecs_map_val_t)(uintptr_t)box_gpu_cascades_pipeline_new(
            gpu, shader->module, format);
    }

    result = (WGPURenderPipeline)(uintptr_t)*cached;
done:
    return result;
}

void box_gpu_cascades_tint(
    box_gpu_t *gpu,
    WGPURenderPassEncoder pass,
    const box_gpu_target_t *t,
    WGPURenderPipeline pipeline)
{
    WGPUBindGroupEntry entry = { .binding = 0, .textureView = t->depth_view };
    WGPUBindGroup group = wgpuDeviceCreateBindGroup(gpu->device, &(WGPUBindGroupDescriptor){
        .layout = gpu->cascades->layout,
        .entryCount = 1,
        .entries = &entry
    });
    wgpuRenderPassEncoderSetPipeline(pass, pipeline);
    wgpuRenderPassEncoderSetBindGroup(pass, 1, group, 0, NULL);
    wgpuRenderPassEncoderDraw(pass, 3, 1, 0, 0);
    wgpuBindGroupRelease(group);
    box_gpu_count(gpu, BOX_GPU_STAT_DRAW);
}

void box_gpu_cascades_boxes(
    box_gpu_t *gpu,
    WGPURenderPassEncoder pass,
    const box_gpu_target_t *t,
    int32_t slot,
    WGPURenderPipeline pipeline)
{
    static const float colors[BOX_RENDER_SHADOW_CASCADES][3] = {
        { BOX_CASCADE_COLOR_0 },
        { BOX_CASCADE_COLOR_1 },
        { BOX_CASCADE_COLOR_2 },
        { BOX_CASCADE_COLOR_3 }
    };
    const box_gpu_view_uniforms_t *u = (const box_gpu_view_uniforms_t*)ecs_vec_get_t(
        &gpu->view_data, uint8_t, slot * BOX_GPU_VIEW_STRIDE);
    int32_t i;
    for (i = 0; i < (int32_t)u->shadow_config[0]; i ++) {
        mat4 clip_from_cascade;
        glm_mat4_inv(ECS_CONST_CAST(vec4*, u->shadow_matrix[i]), clip_from_cascade);
        glm_mat4_mul(ECS_CONST_CAST(vec4*, u->view_proj), clip_from_cascade, clip_from_cascade);
        box_gpu_frustum_box(gpu, pass, t, clip_from_cascade, colors[i], pipeline);
    }
}

#endif
