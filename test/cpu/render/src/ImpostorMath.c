/**
 * @file ImpostorMath.c
 * @brief Tests for the view directions of the impostor grids: every cell of the hemisphere and
 * sphere layouts maps to a unit direction and back.
 */

#include <box.h>
#include <bake_test.h>
#include <math.h>

void ImpostorMath_direction_round_trip(void) {
    int32_t frames, x, y, hemi;
    for (hemi = 0; hemi < 2; hemi ++) {
        for (frames = 2; frames <= 16; frames ++) {
            for (y = 0; y < frames; y ++) {
                for (x = 0; x < frames; x ++) {
                    vec3 d, back;
                    int32_t fx = -1, fy = -1;
                    box_impostor_frame_direction(frames, hemi != 0, x, y, d);
                    test_assert(fabsf(glm_vec3_norm(d) - 1.0f) < 1e-5f);
                    box_impostor_frame_of(frames, hemi != 0, d, &fx, &fy);
                    box_impostor_frame_direction(frames, hemi != 0, fx, fy, back);
                    test_assert(glm_vec3_distance(d, back) < 1e-4f);
                    if (hemi) {
                        test_int(fx, x);
                        test_int(fy, y);
                    }
                }
            }
        }
    }
}

void ImpostorMath_hemisphere_layout(void) {
    int32_t frames = 5, x, y;
    vec3 d;
    for (y = 0; y < frames; y ++) {
        for (x = 0; x < frames; x ++) {
            box_impostor_frame_direction(frames, true, x, y, d);
            test_assert(d[1] >= -1e-5f);
        }
    }

    box_impostor_frame_direction(frames, true, 2, 2, d);
    test_flt(d[1], 1.0f);
    box_impostor_frame_direction(frames, true, 4, 4, d);
    test_flt(d[0], 1.0f);
    box_impostor_frame_direction(frames, true, 0, 0, d);
    test_flt(d[0], -1.0f);
    box_impostor_frame_direction(frames, true, 4, 0, d);
    test_flt(d[2], 1.0f);
    box_impostor_frame_direction(frames, true, 0, 4, d);
    test_flt(d[2], -1.0f);
    box_impostor_frame_direction(frames, true, 4, 2, d);
    test_assert(fabsf(d[1]) < 1e-5f);
}

void ImpostorMath_sphere_layout(void) {
    vec3 d;
    int32_t frames = 5, x, y, below = 0;
    for (y = 0; y < frames; y ++) {
        for (x = 0; x < frames; x ++) {
            box_impostor_frame_direction(frames, false, x, y, d);
            below += d[1] < -0.5f;
        }
    }

    test_assert(below > 0);
    box_impostor_frame_direction(frames, false, 2, 2, d);
    test_flt(d[1], 1.0f);
    box_impostor_frame_direction(frames, false, 0, 0, d);
    test_flt(d[1], -1.0f);
    box_impostor_frame_direction(frames, false, 4, 4, d);
    test_flt(d[1], -1.0f);
    box_impostor_frame_direction(frames, false, 4, 2, d);
    test_flt(d[0], 1.0f);
    box_impostor_frame_direction(frames, false, 2, 4, d);
    test_flt(d[2], 1.0f);
}
