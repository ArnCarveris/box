/**
 * @file render/gpu_lens.c
 * @brief Cameras the views of a target cull with: their own, or the one a frozen view captured.
 */

#include "gpu.h"
#include "gpu_draw.h"

#ifdef BOX_RENDER_WGPU

box_gpu_lens_t* box_gpu_lens_write(
    box_gpu_t *gpu,
    const box_gpu_target_t *t,
    const box_render_view_t *v,
    int32_t slot)
{
    if (ecs_vec_count(&gpu->lenses) <= slot) {
        ecs_vec_set_count_t(NULL, &gpu->lenses, box_gpu_lens_t, slot + 1);
    }

    box_gpu_lens_t *result = ecs_vec_get_t(&gpu->lenses, box_gpu_lens_t, slot);
    box_camera_projection(box_render_view_cull_camera(v),
        (float)t->desc.point_width, (float)t->desc.point_height, result->proj);
    glm_mat4_copy(box_render_view_cull_matrix(v), result->view);
    glm_mat4_mul(result->proj, result->view, result->view_proj);
    glm_vec3_copy(box_render_view_cull_transform(v)[3], result->camera);
    result->camera[3] = 1;

    return result;
}

const box_gpu_lens_t* box_gpu_lens(
    const box_gpu_t *gpu,
    int32_t slot)
{
    return ecs_vec_get_t(&gpu->lenses, box_gpu_lens_t, slot);
}

void box_gpu_lens_shadow_plane(
    mat4 view,
    vec4 out)
{
    int32_t i;
    for (i = 0; i < 4; i ++) {
        out[i] = -view[i][2];
    }
}

#endif
