/**
 * @file zh3.h
 * @brief Expansion of a ZH3 probe into L2 SH irradiance, which the CPU and GPU render tests
 * compare the probes of a volume with.
 */

#ifndef BOX_TEST_ZH3_H
#define BOX_TEST_ZH3_H

#include "gpu_bake.h"

/** Expand a ZH3 probe into L2 SH irradiance: bands 0 and 1 as stored, band 2 as z y_m along
 * the axis of band 1, with y_m = sqrt(4 pi / 5) Y_2m(axis) in the order of the band 2
 * coefficients of mesh.wgsl.
 *
 * @param zh3 The ZH3 probe
 * @param out Receives the L2 coefficients, w 0
 */
static inline void box_render_zh3_to_sh(
    const float zh3[BOX_RENDER_ZH3_VECTORS][4],
    float out[BOX_RENDER_SH_COEFFICIENTS][4])
{
    float a[3], y[5];
    int32_t k, c;
    box_render_zh3_axis(&zh3[1], a);
    y[0] = 1.7320508076f * a[0] * a[1];
    y[1] = 1.7320508076f * a[1] * a[2];
    y[2] = 0.5f * (3.0f * a[2] * a[2] - 1.0f);
    y[3] = 1.7320508076f * a[0] * a[2];
    y[4] = 0.8660254038f * (a[0] * a[0] - a[1] * a[1]);
    for (k = 0; k < BOX_RENDER_ZH3_VECTORS; k ++) {
        for (c = 0; c < 3; c ++) {
            out[k][c] = zh3[k][c];
        }

        out[k][3] = 0.0f;
    }

    for (k = 0; k < 5; k ++) {
        for (c = 0; c < 3; c ++) {
            out[4 + k][c] = zh3[c][3] * y[k];
        }

        out[4 + k][3] = 0.0f;
    }
}

#endif
