/**
 * @file Tonemap.c
 * @brief Tests for the Tony McMapface LUT and the C twins of the tone map operators.
 *
 * The LUT is etc/luts/tony_mc_mapface.dds; flecs-engine packs the same texels as a uint32_t
 * RGB9E5 array of 110592 entries, row by row with x fastest.
 */

#include <box.h>
#include <bake_test.h>
#include <math.h>
#include "render.h"
#include "effects.h"

/** Get the saturation of a color: (max - min) / max.
 *
 * @param c The color
 * @return The saturation, 0 for black
 */
static float saturation(
    const float *c)
{
    float hi = glm_max(c[0], glm_max(c[1], c[2]));
    float lo = glm_min(c[0], glm_min(c[1], c[2]));

    return hi > 0 ? (hi - lo) / hi : 0.0f;
}

/* The cases call no flecs function that would set up the OS API the loader allocates with. */
void Tonemap_setup(void) {
    ecs_os_set_api_defaults();
}

void Tonemap_lut_missing_file_fails(void) {
    // lighting/effects
    char *error = NULL;
    uint32_t *lut = box_render_tony_load("test/assets/luts/missing.dds", &error);
    test_assert(lut == NULL);
    test_assert(error != NULL);
    ecs_os_free(error);

    error = NULL;
    lut = box_render_tony_load("test/assets/luts/invalid.dds", &error);
    test_assert(lut == NULL);
    test_assert(error != NULL);
    ecs_os_free(error);
}

/* Exponent 15 is a scale of 2^-9, so a mantissa of 256 is 0.5; the first texel of the LUT has
 * mantissas 0x11f and exponent 3. */

/* A bright orange and a bright grass green keep their hue and the order of their channels. */
