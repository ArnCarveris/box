/**
 * @file render/grading.c
 * @brief White balance matrix of a ColorGrading.
 */

#include "render.h"
#include "effects.h"
#include <math.h>

/** Linear Rec.709 to LMS, the rows of the matrix of Unity and Bevy */
static const float box_grading_lin_to_lms[3][3] = {
    {3.90405e-1f, 5.49941e-1f, 8.92632e-3f},
    {7.08416e-2f, 9.63172e-1f, 1.35775e-3f},
    {2.31082e-2f, 1.28021e-1f, 9.36245e-1f}
};

/** LMS to linear Rec.709, the inverse of box_grading_lin_to_lms */
static const float box_grading_lms_to_lin[3][3] = {
    {2.85847e+0f, -1.62879e+0f, -2.48910e-2f},
    {-2.10182e-1f, 1.15820e+0f, 3.24281e-4f},
    {-4.18120e-2f, -1.18169e-1f, 1.06867e+0f}
};

/** Get the scale of each LMS channel that adapts the white of a temperature and tint to D65.
 *
 * @param temperature The temperature, -1 blue to 1 warm
 * @param tint The tint, -1 green to 1 magenta
 * @param out Receives the scale of L, M and S
 */
static void box_grading_lms_balance(
    float temperature,
    float tint,
    float *out)
{
    const float white[3] = {0.949237f, 1.03542f, 1.08728f};
    float t1 = temperature * 10.0f / 6.0f;
    float t2 = tint * 10.0f / 6.0f;
    float x = 0.31271f - t1 * (t1 < 0 ? 0.1f : 0.05f);
    float y = 2.87f * x - 3.0f * x * x - 0.27509507f + t2 * 0.05f;
    float X = x / y;
    float Z = (1.0f - x - y) / y;
    float lms[3] = {
        0.7328f * X + 0.4296f - 0.1624f * Z,
        -0.7036f * X + 1.6975f + 0.0061f * Z,
        0.0030f * X + 0.0136f + 0.9834f * Z
    };
    int32_t i;
    for (i = 0; i < 3; i ++) {
        out[i] = white[i] / lms[i];
    }
}

void box_render_grading_balance(
    const ColorGrading *g,
    float out[3][3])
{
    float scale = exp2f(g->exposure);
    float lms[3] = {1.0f, 1.0f, 1.0f};
    bool balance = g->temperature != 0 || g->tint != 0;
    int32_t i, j, k;
    if (balance) {
        box_grading_lms_balance(g->temperature, g->tint, lms);
    }

    for (i = 0; i < 3; i ++) {
        for (j = 0; j < 3; j ++) {
            float sum = 0;
            for (k = 0; k < 3 && balance; k ++) {
                sum += box_grading_lms_to_lin[i][k] * lms[k] * box_grading_lin_to_lms[k][j];
            }

            out[i][j] = (balance ? sum : (i == j ? 1.0f : 0.0f)) * scale;
        }
    }
}

