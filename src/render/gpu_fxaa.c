/**
 * @file render/gpu_fxaa.c
 * @brief The FXAA pass of the effect chains of the webgpu backend.
 */

#include "gpu_effects.h"
#include "packet_effect.h"

#ifdef BOX_RENDER_WGPU

bool box_gpu_fx_fxaa(
    box_gpu_t *gpu,
    const box_gpu_fx_ctx_t *ctx,
    const box_render_effect_t *e)
{
    const Fxaa *a = &e->fxaa;
    box_gpu_fxaa_uniforms_t u;
    box_gpu_fx_state_t *s = box_gpu_fx_state(gpu, ctx, e->entity, (int32_t)e->kind);
    ecs_os_memset_t(&u, 0, box_gpu_fxaa_uniforms_t);
    u.params[0] = a->threshold;
    u.params[1] = a->threshold_min;
    u.params[2] = a->subpixel;
    u.texel[0] = 1.0f / (float)glm_imax(ctx->ft->width, 1);
    u.texel[1] = 1.0f / (float)glm_imax(ctx->ft->height, 1);
    box_gpu_fx_uniforms(gpu, s, &u, sizeof(u));

    return box_gpu_fx_draw(gpu, ctx, &(box_gpu_fx_pass_t){
        .shader = BOX_RENDER_SHADER_FXAA,
        .entry = "fs",
        .input = ctx->input,
        .uniforms = s->uniforms,
        .output = ctx->output,
        .format = ctx->format,
        .blend = ctx->blend
    });
}

#endif
