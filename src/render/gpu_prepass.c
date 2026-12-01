/**
 * @file render/gpu_prepass.c
 * @brief Depth prepass of the webgpu backend, see gpu_forward.h.
 *
 * A lit view first draws its opaque meshes depth only, early and late around the Hi-Z build
 * with occlusion; a view with portal regions draws them level by level with its portal marks.
 */

#include "gpu_forward.h"
#include "gpu_portal_stencil.h"
#include "../portal/portal.h"

#ifdef BOX_RENDER_WGPU

bool box_gpu_draw_prepasses(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    const box_render_view_t *v,
    int32_t slot)
{
    const box_gpu_cull_view_t *cv = NULL;
    bool result = false;
    int32_t i;
    if (!v->lights.enabled || !(v->features & BOX_RENDER_FEATURE_DEPTH_PREPASS) ||
        !box_camera_has_depth(&v->camera_data) || v->debug.wireframe == WireframeOnly)
    {
        goto done;
    }

    cv = box_gpu_cull_view(gpu, slot, -1);
    for (i = 0; cv && i < cv->draw_count && !result; i ++) {
        const box_gpu_cull_draw_t *d = ecs_vec_get_t(
            &gpu->cull.draws, box_gpu_cull_draw_t, cv->first_draw + i);
        result = box_gpu_prepass_draws(ecs_vec_get_t(
            &packet->batches, box_render_batch_t, d->batch));
    }

done:
    return result;
}

/** Record the draws of a depth prepass of a view into a pass: its opaque and alpha tested mesh
 * draws from the visible slots and indirect arguments of its cull view that its forward pass
 * draws too.
 *
 * Every mesh binds the groups its forward draw binds: the material group of its batch, the
 * instance group with the shading stream and the volume group of the view, which vs reads.
 *
 * A view with portal regions draws its areas level by level in its early pass: the marks of a
 * level, then its batches, each tested against the region of its area, and in each level of the
 * outdoors the grass blades. Its late pass finds the marks in the stencil, so it only tests.
 *
 * @param gpu The backend
 * @param pass The pass
 * @param packet The packet
 * @param v The view
 * @param group The bind group of the view
 * @param slot Slot of the view in the view buffer
 * @param late Whether it draws the late arguments of a view that culls by occlusion, else the
 * early arguments, the only ones of a view without occlusion
 * @param count Format of the overdraw count target of the pass, Undefined for a depth only pass;
 * an overdraw count tests no portal regions
 * @param stat Statistic each recorded draw counts
 * @param grass Which of the grass blades it draws, box_gpu_grass_phase_t, -1 for none
 */
static void box_gpu_draw_prepass_draws(
    box_gpu_t *gpu,
    WGPURenderPassEncoder pass,
    const box_render_packet_t *packet,
    const box_render_view_t *v,
    WGPUBindGroup group,
    int32_t slot,
    bool late,
    WGPUTextureFormat count,
    box_gpu_stat_t stat,
    int32_t grass)
{
    const box_gpu_cull_view_t *cv = box_gpu_cull_view(gpu, slot, -1);
    bool depth = count == WGPUTextureFormat_Undefined;
    box_gpu_portal_test_t *tests = depth ? box_gpu_portal_stencil_tests(gpu, packet, v, cv) : NULL;
    box_gpu_portal_test_t outdoors = box_gpu_portal_stencil_test(packet, v,
        BOX_PORTAL_OWNER_OUTDOORS);
    bool ordered = depth && v->region_count && !late;
    int32_t levels = ordered ? box_gpu_portal_stencil_levels(packet, v) : 1;
    WGPURenderPipeline bound = NULL;
    WGPUBindGroup material = NULL, instances = NULL;
    uint32_t offset = (uint32_t)(slot * BOX_GPU_VIEW_STRIDE);
    int32_t i, sweep, level;
    wgpuRenderPassEncoderSetBindGroup(pass, 0, group, 1, &offset);
    wgpuRenderPassEncoderSetBindGroup(pass, 3, box_gpu_volume_group(gpu, v), 0, NULL);
    for (level = 0; level < levels; level ++) {
        if (ordered && box_gpu_portal_stencil_draw(gpu, pass, count, packet, v, level)) {
            bound = NULL;
            material = NULL;
            instances = NULL;
        }

        for (sweep = 0; cv && sweep < BOX_GPU_DEPTH_SWEEPS; sweep ++) {
            for (i = 0; i < cv->draw_count; i ++) {
                const box_gpu_cull_draw_t *d = ecs_vec_get_t(
                    &gpu->cull.draws, box_gpu_cull_draw_t, cv->first_draw + i);
                const box_render_batch_t *b = ecs_vec_get_t(
                    &packet->batches, box_render_batch_t, d->batch);
                box_gpu_portal_test_t test = box_gpu_portal_stencil_of(tests, i);
                if (!box_gpu_prepass_draws(b) || box_gpu_depth_sweep(b) != sweep) {
                    continue;
                }

                bool here = test.levels & (1u << level);
                if (!test.levels || (ordered && !here)) {
                    continue;
                }

                WGPURenderPipeline pipeline = box_gpu_prepass_pipeline(gpu, b, count,
                    test.tested);
                if (!pipeline || d->skip) {
                    continue;
                }

                if (pipeline != bound) {
                    wgpuRenderPassEncoderSetPipeline(pass, pipeline);
                    bound = pipeline;
                }

                if (tests) {
                    wgpuRenderPassEncoderSetStencilReference(pass, test.ref);
                }

                WGPUBindGroup layers = box_gpu_forward_group(gpu, packet, b);
                if (layers != material) {
                    wgpuRenderPassEncoderSetBindGroup(pass, 1, layers, 1, &(uint32_t){0});
                    material = layers;
                }

                if (box_gpu_cull_draw(gpu, pass, packet, d, 2, late, true, &instances)) {
                    box_gpu_count(gpu, stat);
                }
            }
        }

        bool blades = grass >= 0 && (!ordered || (outdoors.levels & (1u << level)));
        if (blades && box_gpu_portal_stencil_grass(gpu, pass, packet, v, count, false, grass)) {
            bound = NULL;
            material = NULL;
        }
    }

    ecs_os_free(tests);
}

void box_gpu_draw_prepass(
    box_gpu_t *gpu,
    box_gpu_target_t *t,
    WGPUCommandEncoder encoder,
    const box_render_packet_t *packet,
    const box_render_view_t *v,
    WGPUBindGroup group,
    int32_t slot,
    bool late)
{
    WGPURenderPassDepthStencilAttachment depth = {
        .view = t->depth_attachment,
        .depthLoadOp = late ? WGPULoadOp_Load : WGPULoadOp_Clear,
        .depthStoreOp = WGPUStoreOp_Store,
        .depthClearValue = 0.0f,
        .stencilLoadOp = late ? WGPULoadOp_Load : WGPULoadOp_Clear,
        .stencilStoreOp = WGPUStoreOp_Store,
        .stencilClearValue = v->stencil_clear
    };
    WGPURenderPassDescriptor desc = { .depthStencilAttachment = &depth };
    WGPURenderPassEncoder pass = box_gpu_profile_render_pass(gpu, encoder, &desc, "prepass");
    box_gpu_draw_prepass_draws(gpu, pass, packet, v, group, slot, late,
        WGPUTextureFormat_Undefined, BOX_GPU_STAT_PREPASS_DRAW,
        late ? BOX_GPU_GRASS_LATE : BOX_GPU_GRASS_EARLY);

    wgpuRenderPassEncoderEnd(pass);
    wgpuRenderPassEncoderRelease(pass);
    box_gpu_count(gpu, BOX_GPU_STAT_PREPASS);
}

bool box_gpu_draw_overdraw(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    const box_render_packet_t *packet,
    const box_render_view_t *v,
    WGPUBindGroup group,
    int32_t slot,
    WGPUTextureView count,
    WGPUTextureFormat format,
    WGPUTextureView depth,
    uint32_t width,
    uint32_t height)
{
    bool result = box_gpu_shader_get(gpu, BOX_RENDER_SHADER_MESH) != NULL ||
        box_gpu_shader_get(gpu, BOX_RENDER_SHADER_MESH_EXTENDED) != NULL;
    if (!result) {
        goto done;
    }

    WGPURenderPassColorAttachment attachment = {
        .view = count,
        .depthSlice = WGPU_DEPTH_SLICE_UNDEFINED,
        .loadOp = WGPULoadOp_Clear,
        .storeOp = WGPUStoreOp_Store,
        .clearValue = { 0, 0, 0, 0 }
    };
    WGPURenderPassDepthStencilAttachment depth_attachment = {
        .view = depth,
        .depthLoadOp = WGPULoadOp_Clear,
        .depthStoreOp = WGPUStoreOp_Discard,
        .depthClearValue = 0.0f,
        .stencilLoadOp = WGPULoadOp_Clear,
        .stencilStoreOp = WGPUStoreOp_Discard
    };
    WGPURenderPassEncoder pass = box_gpu_profile_render_pass(gpu, encoder,
        &(WGPURenderPassDescriptor){
            .colorAttachmentCount = 1,
            .colorAttachments = &attachment,
            .depthStencilAttachment = &depth_attachment
        }, "overdraw");
    wgpuRenderPassEncoderSetViewport(pass, 0, 0, (float)width, (float)height, 0, 1);
    box_gpu_draw_prepass_draws(gpu, pass, packet, v, group, slot, false, format,
        BOX_GPU_STAT_DRAW, -1);
    wgpuRenderPassEncoderEnd(pass);
    wgpuRenderPassEncoderRelease(pass);
done:
    return result;
}

#endif
