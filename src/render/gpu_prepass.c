/**
 * @file render/gpu_prepass.c
 * @brief Depth prepass of the webgpu backend, see gpu_forward.h.
 *
 * A lit view first draws its opaque meshes depth only, early and late around the Hi-Z build
 * with occlusion; a view with portal regions draws them level by level with its portal marks.
 */

#include "gpu_bake.h"
#include "gpu_bundle.h"
#include "gpu_draw.h"
#include "gpu_forward.h"
#include "gpu_material.h"
#include "packet_material.h"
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
            &gpu->cull->draws, box_gpu_cull_draw_t, cv->first_draw + i);
        result = box_gpu_prepass_draws(ecs_vec_get_t(
            &packet->batches, box_render_batch_t, d->batch));
    }

done:
    return result;
}

/** Get what an opaque mesh binds in a depth prepass.
 *
 * @param gpu The backend
 * @param packet The packet
 * @param b The batch
 * @param ctx The WGPUTextureFormat of the overdraw count target, Undefined for none
 * @param out Receives what the draw binds
 * @return Whether the prepass draws the batch
 */
static bool box_gpu_draw_prepass_resolve(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    const box_render_batch_t *b,
    void *ctx,
    box_gpu_draw_bind_t *out)
{
    bool result = box_gpu_prepass_draws(b);
    if (result) {
        out->pipeline = box_gpu_prepass_pipeline(gpu, b, *(const WGPUTextureFormat*)ctx,
            BOX_GPU_PREPASS_PLAIN);
        out->material = box_gpu_forward_group(gpu, packet, b);
        out->pooled = out->pools
            ? box_gpu_prepass_pipeline_pooled(gpu, b, *(const WGPUTextureFormat*)ctx,
            BOX_GPU_PREPASS_PLAIN) : NULL;
    }

    return result;
}

/** Record the draws of a depth prepass of a view with portal regions, level by level in its early
 * pass: the marks of a level, then its batches, each tested against the region of its sector. Its
 * late pass finds the marks in the stencil, so it only tests.
 *
 * A view through a warp opens the warp first.
 *
 * No draw capture records them, as a bundle holds no stencil reference.
 *
 * @param gpu The backend
 * @param pass The pass, with the bind groups of the view at 0 and 3
 * @param packet The packet
 * @param v The view, which has portal regions or is seen through a warp
 * @param cv The cull view of the view, NULL for none
 * @param late Whether it draws the late arguments
 * @return The recorded draws
 */
static int64_t box_gpu_draw_prepass_regions(
    box_gpu_t *gpu,
    WGPURenderPassEncoder pass,
    const box_render_packet_t *packet,
    const box_render_view_t *v,
    const box_gpu_cull_view_t *cv,
    bool late)
{
    const WGPUTextureFormat none = WGPUTextureFormat_Undefined;
    box_gpu_portal_test_t *tests = box_gpu_portal_stencil_tests(gpu, packet, v, cv);
    int32_t levels = late ? 1 : box_gpu_portal_stencil_levels(packet, v);
    box_gpu_draw_state_t state = { .material_group = 1, .instance_group = 2, .late = late };
    int64_t result = 0;
    int32_t i, level;
    uint32_t r;
    if (v->outer && !late) {
        box_gpu_portal_stencil_open(gpu, pass, v);
    }

    for (level = 0; level < levels; level ++) {
        if (!late && box_gpu_portal_stencil_draw(gpu, pass, none, packet, v, level)) {
            box_gpu_draw_state_reset(&state);
        }

        state.serial = box_gpu_draw_serial(gpu);
        for (i = 0; tests && i < cv->draw_count; i ++) {
            const box_gpu_cull_draw_t *d = ecs_vec_get_t(
                &gpu->cull->draws, box_gpu_cull_draw_t, cv->first_draw + i);
            const box_render_batch_t *b = ecs_vec_get_t(
                &packet->batches, box_render_batch_t, d->batch);
            const box_gpu_portal_test_t *test = &tests[i];
            bool here = late ? test->levels != 0 : (test->levels & (1u << level)) != 0;
            if (!box_gpu_prepass_draws(b) || !here) {
                continue;
            }

            uint32_t tested = v->outer ? BOX_GPU_PREPASS_CUT
                : test->tested ? BOX_GPU_PREPASS_PORTAL : BOX_GPU_PREPASS_PLAIN;
            WGPURenderPipeline pipeline = box_gpu_prepass_pipeline(gpu, b, none, tested);
            if (!pipeline || d->skip) {
                continue;
            }

            for (r = 0; r < test->regions; r ++) {
                wgpuRenderPassEncoderSetStencilReference(pass, test->ref + r);
                result += box_gpu_draw_bound(gpu, pass, packet, &state, d,
                    &(box_gpu_draw_bind_t){
                        .pipeline = pipeline,
                        .material = box_gpu_forward_group(gpu, packet, b),
                        .pooled = box_gpu_cull_pooled(d)
                            ? box_gpu_prepass_pipeline_pooled(gpu, b, none, tested) : NULL
                    });
            }
        }
    }

    ecs_os_free(tests);

    return result;
}

/** Record the draws of a depth prepass of a view into a pass: its opaque and alpha tested mesh
 * draws from the visible slots and indirect arguments of its cull view that its forward pass
 * draws too.
 *
 * Every mesh binds the groups its forward draw binds: the material group of its batch, the
 * instance group with the shading stream and the volume group of the view, which vs reads.
 *
 * A view with portal regions draws its sectors apart (box_gpu_draw_prepass_regions). The forward
 * pass draws the grass blades.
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
 * @param counter The pending counter each recorded draw adds to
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
    int64_t *counter)
{
    const box_gpu_cull_view_t *cv = box_gpu_cull_view(gpu, slot, -1);
    box_gpu_draw_state_t state = { .material_group = 1, .instance_group = 2, .late = late };
    uint32_t offset = (uint32_t)(slot * BOX_GPU_VIEW_STRIDE);
    box_gpu_pass_bind_group(pass, 0, group, 1, &offset);
    box_gpu_pass_bind_group(pass, 3, box_gpu_volume_group(gpu, v), 0, NULL);
    if ((v->region_count || v->outer) && count == WGPUTextureFormat_Undefined) {
        *counter += box_gpu_draw_prepass_regions(gpu, pass, packet, v, cv, late);
        goto done;
    }

    box_gpu_capture_begin(gpu, pass, &(box_gpu_capture_desc_t){
        .key = BOX_GPU_DRAW_CAPTURE(BOX_GPU_DRAW_CAPTURE_PREPASS, slot, late, count),
        .color = count,
        .depth = BOX_GPU_DEPTH_FORMAT });
    *counter += box_gpu_draw_run(gpu, pass, packet, cv, &state, box_gpu_draw_prepass_resolve,
        &count);
    box_gpu_capture_end(gpu);
done:
    return;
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
        .depthLoadOp = late || v->outer ? WGPULoadOp_Load : WGPULoadOp_Clear,
        .depthStoreOp = WGPUStoreOp_Store,
        .depthClearValue = 0.0f,
        .stencilLoadOp = late || v->outer ? WGPULoadOp_Load : WGPULoadOp_Clear,
        .stencilStoreOp = WGPUStoreOp_Store,
        .stencilClearValue = v->stencil_clear
    };
    WGPURenderPassDescriptor desc = { .depthStencilAttachment = &depth };
    WGPURenderPassEncoder pass = box_gpu_render_pass(gpu, encoder, &desc, "prepass");
    box_gpu_draw_prepass_draws(gpu, pass, packet, v, group, slot, late,
        WGPUTextureFormat_Undefined, &gpu->pending.prepass_draws);

    wgpuRenderPassEncoderEnd(pass);
    wgpuRenderPassEncoderRelease(pass);
    gpu->pending.prepasses ++;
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
    bool result = v->shader_count > 0;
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
    WGPURenderPassEncoder pass = box_gpu_render_pass(gpu, encoder,
        &(WGPURenderPassDescriptor){
            .colorAttachmentCount = 1,
            .colorAttachments = &attachment,
            .depthStencilAttachment = &depth_attachment
        }, "overdraw");
    wgpuRenderPassEncoderSetViewport(pass, 0, 0, (float)width, (float)height, 0, 1);
    box_gpu_draw_prepass_draws(gpu, pass, packet, v, group, slot, false, format,
        &gpu->pending.draws);
    wgpuRenderPassEncoderEnd(pass);
    wgpuRenderPassEncoderRelease(pass);
done:
    return result;
}

#endif
