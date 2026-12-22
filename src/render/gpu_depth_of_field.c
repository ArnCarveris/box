/**
 * @file render/gpu_depth_of_field.c
 * @brief Depth of field passes of the webgpu backend: a gather bokeh at half resolution.
 *
 * Four half resolution images of the target: 0 the half image with its circle of confusion,
 * then the far field after the median; 1 the dilation along x, then the far gather; 2 the
 * dilated near CoC, then the near field after the median; 3 the near gather.
 */

#include "gpu_effects.h"
#include "effects.h"
#include "packet_effect.h"
#include <math.h>

#ifdef BOX_RENDER_WGPU

#define BOX_GPU_DOF_BLOCK (4)
#define BOX_GPU_DOF_TILE (16)

enum {
    DofMark = 0,
    DofExpand,
    DofPrefilter,
    DofDilateX,
    DofDilateY,
    DofNear,
    DofFar,
    DofPostNear,
    DofPostFar
};

void box_gpu_fx_dof_release(
    box_gpu_fx_target_t *ft)
{
    int32_t i;
    for (i = 0; i < BOX_GPU_DOF_IMAGES; i ++) {
        box_gpu_texture_release(&ft->dof[i], &ft->dof_views[i]);
    }

    for (i = 0; i < 2; i ++) {
        box_gpu_texture_release(&ft->dof_mask[i], &ft->dof_mask_views[i]);
    }
}

/** Create the half resolution images of the depth of field of a target on first use.
 *
 * @param gpu The backend
 * @param ft The images of the target
 */
static void box_gpu_fx_dof_images(
    box_gpu_t *gpu,
    box_gpu_fx_target_t *ft)
{
    uint32_t w = (uint32_t)(ft->width + 1) / 2, h = (uint32_t)(ft->height + 1) / 2;
    int32_t i;
    for (i = 0; i < BOX_GPU_DOF_IMAGES; i ++) {
        if (!ft->dof[i]) {
            ft->dof[i] = box_gpu_fx_texture(gpu, w, h, BOX_GPU_HDR_FORMAT, 1);
            ft->dof_views[i] = wgpuTextureCreateView(ft->dof[i], NULL);
        }
    }

    for (i = 0; i < 2; i ++) {
        if (!ft->dof_mask[i]) {
            uint32_t edge = i ? BOX_GPU_DOF_TILE : BOX_GPU_DOF_BLOCK;
            uint32_t x = (w + edge - 1) / edge;
            uint32_t y = (h + edge - 1) / edge;
            ft->dof_mask[i] = box_gpu_fx_texture(gpu, x, y, WGPUTextureFormat_RG8Unorm, 1);
            ft->dof_mask_views[i] = wgpuTextureCreateView(ft->dof_mask[i], NULL);
            if (i == 1) {
                ft->dof_tiles = x * y;
            }
        }
    }
}

/** Record a half resolution pass of a depth of field.
 *
 * @param gpu The backend
 * @param ctx The chain
 * @param s The state with the uniforms
 * @param entry The fragment entry point
 * @param input The image at binding 0
 * @param aux The image at binding 4, NULL for none
 * @param output The image the pass writes
 * @return Whether the pass was recorded
 */
static bool box_gpu_fx_dof_pass(
    box_gpu_t *gpu,
    const box_gpu_fx_ctx_t *ctx,
    const box_gpu_fx_state_t *s,
    int32_t entry,
    WGPUTextureView input,
    WGPUTextureView aux,
    WGPUTextureView output)
{
    static const char *const stages[][2] = {
        [DofMark] = { "fs_mark", NULL },
        [DofExpand] = { "fs_expand", NULL },
        [DofPrefilter] = { "fs_prefilter", "vs_blur" },
        [DofDilateX] = { "fs_dilate_x", "vs_near" },
        [DofDilateY] = { "fs_dilate_y", "vs_near" },
        [DofNear] = { "fs_gather_near", "vs_near" },
        [DofFar] = { "fs_gather_far", "vs_far" },
        [DofPostNear] = { "fs_post", "vs_near" },
        [DofPostFar] = { "fs_post", "vs_far" }
    };
    bool tiled = stages[entry][1] != NULL;
    WGPUBindGroupEntry bindings[2] = {
        { .binding = 8, .textureView = input },
        { .binding = 9, .textureView = tiled ? ctx->ft->dof_mask_views[1] : input }
    };

    return box_gpu_fx_draw(gpu, ctx, &(box_gpu_fx_pass_t){
        .shader = BOX_RENDER_SHADER_DEPTH_OF_FIELD,
        .entry = stages[entry][0],
        .vertex = stages[entry][1],
        .quads = tiled ? ctx->ft->dof_tiles : 0,
        .input = input,
        .aux = aux,
        .entries = bindings,
        .entry_count = 2,
        .uniforms = s->uniforms,
        .output = output,
        .format = tiled ? BOX_GPU_HDR_FORMAT : WGPUTextureFormat_RG8Unorm,
        .blend = BOX_GPU_FX_REPLACE
    });
}

bool box_gpu_fx_depth_of_field(
    box_gpu_t *gpu,
    const box_gpu_fx_ctx_t *ctx,
    const box_render_effect_t *e)
{
    const DepthOfField *d = &e->depth_of_field;
    box_gpu_fx_target_t *ft = ctx->ft;
    box_gpu_dof_uniforms_t u;
    WGPUTextureView *img = ft->dof_views;
    bool result = false;
    if (d->max_radius <= 0 || ft->width <= 0 || ft->height <= 0) {
        goto done;
    }

    box_gpu_fx_state_t *s = box_gpu_fx_state(gpu, ctx, e->entity, (int32_t)e->kind);
    ecs_os_memset_t(&u, 0, box_gpu_dof_uniforms_t);
    u.grid[0] = (float)((ft->width + 1) / 2);
    u.grid[1] = (float)((ft->height + 1) / 2);
    u.grid[2] = BOX_GPU_DOF_TILE;
    u.grid[3] = BOX_GPU_DOF_BLOCK;
    box_render_depth_of_field_linearize(&ctx->v->camera_data, u.depth);
    u.focus[0] = d->focus_distance;
    u.focus[1] = d->focus_range;
    u.focus[2] = d->near_transition;
    u.focus[3] = d->far_transition;
    u.params[0] = d->max_radius * (float)ft->height * 0.5f;
    u.params[1] = d->near_blur ? 1.0f : 0.0f;
    u.params[2] = box_render_depth_of_field_coc(d, INFINITY);
    if (d->mode == DofTiltShift) {
        u.tilt[0] = d->tilt_center;
        u.tilt[1] = d->tilt_band;
        u.tilt[2] = d->tilt_transition;
        u.tilt[3] = 1.0f;
    }

    u.tilt_normal[0] = sinf(d->tilt_angle);
    u.tilt_normal[1] = cosf(d->tilt_angle);
    u.tilt_normal[2] = (float)ft->width / (float)ft->height;
    box_gpu_fx_uniforms(gpu, s, &u, sizeof(u));
    box_gpu_fx_dof_images(gpu, ft);
    WGPUTextureView *mask = ft->dof_mask_views;
    if (!box_gpu_fx_dof_pass(gpu, ctx, s, DofMark, ctx->input, NULL, mask[0]) ||
        !box_gpu_fx_dof_pass(gpu, ctx, s, DofExpand, mask[0], NULL, mask[1]) ||
        !box_gpu_fx_dof_pass(gpu, ctx, s, DofPrefilter, ctx->input, NULL, img[0]))
    {
        goto done;
    }

    if (d->near_blur &&
        (!box_gpu_fx_dof_pass(gpu, ctx, s, DofDilateX, img[0], NULL, img[1]) ||
         !box_gpu_fx_dof_pass(gpu, ctx, s, DofDilateY, img[1], NULL, img[2]) ||
         !box_gpu_fx_dof_pass(gpu, ctx, s, DofNear, img[0], img[2], img[3])))
    {
        goto done;
    }

    if (!box_gpu_fx_dof_pass(gpu, ctx, s, DofFar, img[0], NULL, img[1]) ||
        !box_gpu_fx_dof_pass(gpu, ctx, s, DofPostFar, img[1], NULL, img[0]) ||
        (d->near_blur && !box_gpu_fx_dof_pass(gpu, ctx, s, DofPostNear, img[3], NULL, img[2])))
    {
        goto done;
    }

    bool inplace = ctx->input == ctx->output;
    box_gpu_fx_pass_t near = {
        .shader = BOX_RENDER_SHADER_DEPTH_OF_FIELD,
        .vertex = "vs_near",
        .entry = "fs_near_layer",
        .format = ctx->format,
        .blend = BOX_GPU_FX_OVER
    };
    result = box_gpu_fx_draw(gpu, ctx, &(box_gpu_fx_pass_t){
        .shader = BOX_RENDER_SHADER_DEPTH_OF_FIELD,
        .vertex = inplace ? "vs_far" : NULL,
        .entry = inplace ? "fs_far_layer" : "fs_composite",
        .quads = inplace ? ft->dof_tiles : 0,
        .overlay = inplace && d->near_blur ? &near : NULL,
        .input = inplace ? img[0] : ctx->input,
        .aux = img[0],
        .entries = (WGPUBindGroupEntry[]){
            { .binding = 8, .textureView = d->near_blur ? img[2] : img[0] },
            { .binding = 9, .textureView = mask[1] }
        },
        .entry_count = 2,
        .uniforms = s->uniforms,
        .output = ctx->output,
        .format = ctx->format,
        .blend = inplace ? BOX_GPU_FX_OVER_RGB : ctx->blend
    });

done:
    return result;
}

#endif
