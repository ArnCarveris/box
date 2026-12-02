/**
 * @file render/gpu_debug_cascades.c
 * @brief Shadow cascades of a view (ViewDebug.cascades), drawn in its debug pass as a tint over
 * what each cascade shadows (etc/shaders/debug_cascades.wgsl) and the box of each cascade.
 */

#include "gpu.h"
#include "../../etc/shaders/include/cascade_color.h"
#include "gpu_debug.h"

#ifdef BOX_RENDER_WGPU

bool box_gpu_cascades_enabled(
    const box_render_view_t *v)
{
    return v->debug.cascades && v->shadows.enabled && box_camera_has_depth(&v->camera_data);
}

void box_gpu_cascades_tint(
    box_gpu_t *gpu,
    WGPURenderPassEncoder pass,
    const box_gpu_target_t *t,
    WGPURenderPipeline pipeline)
{
    WGPUBindGroupEntry entry = { .binding = 0, .textureView = t->depth_view };
    WGPUBindGroup group = wgpuDeviceCreateBindGroup(gpu->device, &(WGPUBindGroupDescriptor){
        .layout = gpu->debug->cascades_layout,
        .entryCount = 1,
        .entries = &entry
    });
    box_gpu_pass_bind_pipeline(pass, pipeline);
    box_gpu_pass_bind_group(pass, 1, group, 0, NULL);
    box_gpu_pass_draw(pass, 3, 1, 0, 0);
    wgpuBindGroupRelease(group);
    gpu->pending.draws ++;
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
