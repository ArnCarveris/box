/**
 * @file texture_read.h
 * @brief The texels of a texture graph readback as four floats per texel, for the texture
 * suites that compare them with expected values.
 */

#ifndef TEXTURE_READ_H
#define TEXTURE_READ_H

#include <box.h>
#include "render.h"

/** Convert the texels of a texture graph readback to four floats per texel, read as
 * box_texture_copy_texel reads a copy of their layout.
 *
 * @param r The readback, with texels
 * @return Four floats per texel from the top row, freed with ecs_os_free
 */
static inline float* texture_read_floats(
    const box_render_texture_read_t *r)
{
    box_texture_copy_t copy = {
        .data = r->texels, .width = r->width, .height = r->height, .format = r->format
    };
    float *result = ecs_os_malloc_n(float, r->width * r->height * 4);
    int32_t x, y;
    for (y = 0; y < r->height; y ++) {
        for (x = 0; x < r->width; x ++) {
            box_texture_copy_texel(&copy, x, y, &result[(y * r->width + x) * 4]);
        }
    }

    return result;
}

#endif
