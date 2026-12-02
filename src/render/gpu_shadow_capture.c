/**
 * @file render/gpu_shadow_capture.c
 * @brief The shadow map of the probe captures of the webgpu backend, one cascade fit to the
 * bounds of the capture.
 */

#include "gpu_shadow.h"
#include "gpu_cull.h"
#include <math.h>

#ifdef BOX_RENDER_WGPU

void box_gpu_shadow_capture_fit(
    const float *min,
    const float *max,
    const float *direction,
    box_render_cascade_t *out)
{
    vec3 center, forward, right, up, pole = {0, 1, 0};
    float res = (float)BOX_GPU_CAPTURE_SHADOW_RESOLUTION;
    int32_t i;
    for (i = 0; i < 3; i ++) {
        center[i] = (min[i] + max[i]) * 0.5f;
        forward[i] = -direction[i];
    }

    float radius = glm_max(glm_vec3_distance(ECS_CONST_CAST(float*, min),
        ECS_CONST_CAST(float*, max)) * 0.5f, 1e-3f);
    float extent = radius * res / (res - 2.0f * (float)BOX_GPU_CAPTURE_SHADOW_MARGIN);
    if (glm_vec3_norm(forward) < 1e-6f) {
        glm_vec3_copy((vec3){0, -1, 0}, forward);
    }

    glm_vec3_normalize(forward);
    if (fabsf(forward[1]) > 0.99f) {
        glm_vec3_copy((vec3){0, 0, 1}, pole);
    }

    glm_vec3_crossn(forward, pole, right);
    glm_vec3_cross(right, forward, up);
    float cx = glm_vec3_dot(right, center);
    float cy = glm_vec3_dot(up, center);
    float cz = glm_vec3_dot(forward, center);
    float d_near = cz - extent;
    float d_far = cz + extent;
    float range = d_far - d_near;
    glm_mat4_zero(out->matrix);
    for (i = 0; i < 3; i ++) {
        out->matrix[i][0] = right[i] / extent;
        out->matrix[i][1] = up[i] / extent;
        out->matrix[i][2] = -forward[i] / range;
    }

    out->matrix[3][0] = -cx / extent;
    out->matrix[3][1] = -cy / extent;
    out->matrix[3][2] = d_far / range;
    out->matrix[3][3] = 1.0f;
    out->texel = 2.0f * extent / res;
    out->depth_range = range;
}

/** Create the shadow map of the probe captures, its uniform buffer and bind group.
 *
 * @param gpu The backend
 */
static void box_gpu_shadow_capture_ensure(
    box_gpu_t *gpu)
{
    if (gpu->capture_shadow.texture) {
        goto done;
    }

    box_gpu_shadow_map_ensure(gpu, &gpu->capture_shadow, BOX_GPU_CAPTURE_SHADOW_RESOLUTION, 1);
    gpu->capture_shadow_buffer = wgpuDeviceCreateBuffer(gpu->device, &(WGPUBufferDescriptor){
        .usage = WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst,
        .size = BOX_GPU_CASCADE_STRIDE
    });
    WGPUBindGroupEntry entry = {
        .binding = 0, .buffer = gpu->capture_shadow_buffer, .size = BOX_GPU_SHADOW_UNIFORM_SIZE
    };
    gpu->capture_shadow_group = wgpuDeviceCreateBindGroup(gpu->device,
        &(WGPUBindGroupDescriptor){
            .layout = gpu->shadow_layout,
            .entryCount = 1,
            .entries = &entry
        });
done:
    return;
}

WGPUTextureView box_gpu_shadow_capture(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    const box_render_packet_t *packet,
    int32_t slot,
    const box_render_cascade_t *cascade)
{
    WGPURenderPipeline pipeline = box_gpu_shadow_pipeline(gpu);
    const box_gpu_cull_view_t *cv = box_gpu_cull_view(gpu, slot, 0);
    WGPUTextureView result = gpu->shadow_empty_view;
    uint32_t offset = 0;
    if (!pipeline) {
        goto done;
    }

    box_gpu_shadow_capture_ensure(gpu);
    uint8_t block[BOX_GPU_SHADOW_UNIFORM_SIZE] = {0};
    ecs_os_memcpy(block, cascade->matrix, sizeof(mat4));
    box_gpu_shadow_origin(packet->origin, block);
    wgpuQueueWriteBuffer(gpu->queue, gpu->capture_shadow_buffer, 0, block, sizeof(block));
    WGPURenderPassDepthStencilAttachment depth = {
        .view = gpu->capture_shadow.layers[0],
        .depthLoadOp = WGPULoadOp_Clear,
        .depthStoreOp = WGPUStoreOp_Store,
        .depthClearValue = 0.0f
    };
    WGPURenderPassDescriptor desc = { .depthStencilAttachment = &depth };
    WGPURenderPassEncoder pass = box_gpu_render_pass(gpu, encoder, &desc,
        "shadow cascades");
    wgpuRenderPassEncoderSetBindGroup(pass, 0, gpu->capture_shadow_group, 1, &offset);
    if (cv) {
        box_gpu_shadow_draw(gpu, pass, packet, cv, gpu->shadow, gpu->shadow_cutout, false,
            false);
    }

    wgpuRenderPassEncoderEnd(pass);
    wgpuRenderPassEncoderRelease(pass);
    result = gpu->capture_shadow.array;
done:
    return result;
}

#endif
