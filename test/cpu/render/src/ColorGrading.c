/**
 * @file ColorGrading.c
 * @brief Tests for the C twin of the color grading pass: white balance, the parametric steps and
 * the strip LUT.
 */

#include <box.h>
#include <bake_test.h>
#include <math.h>
#include "render.h"
#include "effects.h"

/** Get the default color grading settings.
 *
 * @return The settings a constructed ColorGrading has
 */
static ColorGrading grading_defaults(void) {
    return (ColorGrading){
        .contrast = 1, .saturation = 1, .gamma = {1, 1, 1}, .gain = {1, 1, 1},
        .lut_strength = 1
    };
}

/** Colors the cases grade, linear */
static const float grading_colors[6][3] = {
    {0, 0, 0}, {0.18f, 0.18f, 0.18f}, {0.6f, 0.3f, 0.2f}, {0.8f, 0.02f, 0.02f},
    {1, 1, 1}, {0.05f, 0.4f, 0.9f}
};

/* The cases call no flecs function that would set up the OS API the LUTs allocate with. */
void ColorGrading_setup(void) {
    ecs_os_set_api_defaults();
}

void ColorGrading_balance_identity_at_defaults(void) {
    // lighting/effects
    ColorGrading g = grading_defaults();
    float m[3][3];
    int32_t i, j;
    box_render_grading_balance(&g, m);
    for (i = 0; i < 3; i ++) {
        for (j = 0; j < 3; j ++) {
            test_flt(m[i][j], i == j ? 1.0f : 0.0f);
        }
    }

    g.exposure = 1;
    box_render_grading_balance(&g, m);
    test_flt(m[0][0], 2);
    test_flt(m[1][1], 2);
    test_flt(m[2][2], 2);
    test_flt(m[0][1], 0);
}

void ColorGrading_balance_tiny_shift_close_to_identity(void) {
    // lighting/effects
    ColorGrading g = grading_defaults();
    float m[3][3];
    int32_t i, j;
    g.temperature = 1e-4f;
    box_render_grading_balance(&g, m);
    for (i = 0; i < 3; i ++) {
        for (j = 0; j < 3; j ++) {
            test_assert(fabsf(m[i][j] - (i == j ? 1.0f : 0.0f)) < 2e-3f);
        }
    }
}

