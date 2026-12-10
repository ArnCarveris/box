/**
 * @file render/gpu_shadow_origin.c
 * @brief Render origin of the shadow pass blocks of the webgpu backend: the split origin and the
 * matrices relative to the render origin.
 */

#include "gpu.h"
#include <math.h>

#ifdef BOX_RENDER_WGPU

void box_gpu_origin_split(
    const double origin[3],
    int32_t out[4])
{
    const double units = (double)(1 << BOX_GPU_ORIGIN_REST_BITS);
    uint32_t rests = 0;
    int32_t k;
    for (k = 0; k < 3; k ++) {
        double v = isfinite(origin[k]) ? origin[k] : 0.0;
        v = v < -2147483648.0 ? -2147483648.0 : v > 2147483647.0 ? 2147483647.0 : v;
        double whole = floor(v);
        double rest = round((v - whole) * units);
        if (rest >= units) {
            rest = 0.0;
            whole += whole < 2147483647.0 ? 1.0 : 0.0;
        }

        out[k] = (int32_t)whole;
        rests |= (uint32_t)rest << (k * BOX_GPU_ORIGIN_REST_BITS);
    }

    out[3] = (int32_t)rests;
}

void box_gpu_shadow_origin(
    const double origin[3],
    void *block)
{
    int32_t split[4];
    box_gpu_origin_split(origin, split);
    ecs_os_memcpy((uint8_t*)block + BOX_GPU_SHADOW_ORIGIN, split, ECS_SIZEOF(split));
}

void box_gpu_shadow_cascade_block(
    const box_render_cascade_t *cascade,
    const double delta[3],
    const double origin[3],
    void *block)
{
    mat4 relative;
    box_render_cascade_relative(cascade, delta, relative);
    ecs_os_memcpy(block, cascade->matrix, sizeof(mat4));
    ecs_os_memcpy((uint8_t*)block + BOX_GPU_SHADOW_RELATIVE, relative, sizeof(mat4));
    box_gpu_shadow_origin(origin, block);
}

void box_gpu_shadow_relative(
    const double delta[3],
    void *block)
{
    mat4 matrix, relative;
    int32_t r, k;
    ecs_os_memcpy(matrix, block, sizeof(mat4));
    glm_mat4_copy(matrix, relative);
    if (delta[0] == 0.0 && delta[1] == 0.0 && delta[2] == 0.0) {
        goto done;
    }

    for (r = 0; r < 4; r ++) {
        double t = (double)matrix[3][r];
        for (k = 0; k < 3; k ++) {
            t += (double)matrix[k][r] * delta[k];
        }

        relative[3][r] = (float)t;
    }

done:
    ecs_os_memcpy((uint8_t*)block + BOX_GPU_SHADOW_RELATIVE, relative, sizeof(mat4));
}

#endif
