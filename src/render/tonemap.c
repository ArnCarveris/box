/**
 * @file render/tonemap.c
 * @brief The Tony McMapface LUT and the C twin of its tone map operator in include/post.wgsl.
 *
 * The LUT is read from its DDS file: a DX10 header that declares a 48^3 RGB9E5 volume, then the
 * texels. The twin maps one color as the shader does, for the tests.
 */

#include "render.h"
#include "effects.h"
#include "../app/watch.h"
#include <math.h>
#include <string.h>

/** Bytes of the DDS header, its DX10 extension included */
#define BOX_TONY_HEADER (148)

/** DXGI_FORMAT_R9G9B9E5_SHAREDEXP */
#define BOX_TONY_DXGI_RGB9E5 (67)

/** D3D10_RESOURCE_DIMENSION_TEXTURE3D */
#define BOX_TONY_DIMENSION_3D (4)

/** Read a little endian 32 bit value.
 *
 * @param p The bytes
 * @return The value
 */
static uint32_t box_tony_u32(
    const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
        ((uint32_t)p[3] << 24);
}

/** Check that a DDS header declares the volume of the LUT.
 *
 * @param h The header, BOX_TONY_HEADER bytes
 * @return Whether it is a DX10 header of a 48^3 RGB9E5 3D texture with one mip
 */
static bool box_tony_header_valid(
    const uint8_t *h)
{
    uint32_t mips = box_tony_u32(h + 28);
    bool result = !memcmp(h, "DDS ", 4) && box_tony_u32(h + 4) == 124 &&
        box_tony_u32(h + 12) == BOX_RENDER_TONY_SIZE &&
        box_tony_u32(h + 16) == BOX_RENDER_TONY_SIZE &&
        box_tony_u32(h + 24) == BOX_RENDER_TONY_SIZE && mips <= 1 &&
        !memcmp(h + 84, "DX10", 4) && box_tony_u32(h + 128) == BOX_TONY_DXGI_RGB9E5 &&
        box_tony_u32(h + 132) == BOX_TONY_DIMENSION_3D;

    return result;
}

uint32_t* box_render_tony_load(
    const char *path,
    char **error)
{
    uint32_t *result = NULL;
    uint8_t header[BOX_TONY_HEADER];
    uint8_t *bytes = NULL;
    size_t size = (size_t)BOX_RENDER_TONY_TEXELS * sizeof(uint32_t);
    char *file = path ? box_file_locate(path) : NULL;
    FILE *f = file ? fopen(file, "rb") : NULL;
    int32_t i;
    *error = NULL;
    if (!f) {
        *error = flecs_asprintf("cannot read LUT '%s'", path ? path : "");
        goto done;
    }

    if (fread(header, 1, sizeof(header), f) != sizeof(header) ||
        !box_tony_header_valid(header))
    {
        *error = flecs_asprintf("'%s' is not a 48^3 RGB9E5 DDS volume", path);
        goto done;
    }

    bytes = ecs_os_malloc((ecs_size_t)size);
    if (fread(bytes, 1, size, f) != size) {
        *error = flecs_asprintf("'%s' ends before its texels do", path);
        goto done;
    }

    result = ecs_os_malloc((ecs_size_t)size);
    for (i = 0; i < BOX_RENDER_TONY_TEXELS; i ++) {
        result[i] = box_tony_u32(bytes + (size_t)i * 4);
    }

done:
    if (f) {
        fclose(f);
    }

    ecs_os_free(bytes);
    ecs_os_free(file);

    return result;
}

