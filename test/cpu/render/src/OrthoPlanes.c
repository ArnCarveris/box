/**
 * @file OrthoPlanes.c
 * @brief Tests that the projection of a camera whose planes leave no depth range stays finite.
 */

#include <box.h>
#include <bake_test.h>
#include <math.h>

void OrthoPlanes_equal_planes_projection_is_finite(void) {
    // render_fixes/render_minor
    Camera camera = {.ortho = true, .ortho_height = 10, .near_ = 5, .far_ = 5};
    mat4 proj;
    vec4 point = {0, 0, -5, 1}, out;
    int32_t i, j;
    box_camera_projection(&camera, 100, 100, proj);
    for (i = 0; i < 4; i ++) {
        for (j = 0; j < 4; j ++) {
            test_assert(isfinite(proj[i][j]));
        }
    }

    glm_mat4_mulv(proj, point, out);
    test_assert(out[2] < 0 || out[2] > out[3]);
}
