/**
 * @file render/gpu_chromatic_aberration.c
 * @brief The chromatic aberration pass of the effect chains of the webgpu backend.
 */

#include "gpu_effects.h"
#include "effects.h"
#include "packet_effect.h"
#include <math.h>

#ifdef BOX_RENDER_WGPU

/** Get the distance from the center to its farthest image corner in pixels, the distance at
 * which the offset of a chromatic aberration reaches its intensity.
 *
 * @param ca The resolved settings
 * @param width Width of the image in pixels
 * @param height Height of the image in pixels
 * @return The distance, at least 1
 */
static float box_gpu_chromatic_aberration_corner(
    const ChromaticAberration *ca,
    float width,
    float height)
{
    float dx = glm_max(ca->center[0], 1.0f - ca->center[0]) * width;
    float dy = glm_max(ca->center[1], 1.0f - ca->center[1]) * height;

    return glm_max(sqrtf(dx * dx + dy * dy), 1.0f);
}

bool box_gpu_fx_chromatic_aberration(
    box_gpu_t *gpu,
    const box_gpu_fx_ctx_t *ctx,
    const box_render_effect_t *e)
{
    const ChromaticAberration *ca = &e->chromatic_aberration;
    box_gpu_chromatic_aberration_uniforms_t u;
    box_gpu_fx_state_t *s = box_gpu_fx_state(gpu, ctx, e->entity, (int32_t)e->kind);
    float w = (float)glm_imax(ctx->ft->width, 1), h = (float)glm_imax(ctx->ft->height, 1);
    ecs_os_memset_t(&u, 0, box_gpu_chromatic_aberration_uniforms_t);
    u.params[0] = ca->intensity * w;
    u.params[1] = (float)ca->samples;
    u.params[2] = ca->falloff;
    u.params[3] = 1.0f / box_gpu_chromatic_aberration_corner(ca, w, h);
    u.shape[0] = ca->center[0] * w;
    u.shape[1] = ca->center[1] * h;
    u.shape[2] = 1.0f / w;
    u.shape[3] = 1.0f / h;
    box_gpu_fx_uniforms(gpu, s, &u, sizeof(u));

    return box_gpu_fx_draw(gpu, ctx, &(box_gpu_fx_pass_t){
        .shader = BOX_RENDER_SHADER_CHROMATIC_ABERRATION,
        .entry = "fs",
        .input = ctx->input,
        .uniforms = s->uniforms,
        .output = ctx->output,
        .format = ctx->format,
        .blend = ctx->blend
    });
}

#endif
