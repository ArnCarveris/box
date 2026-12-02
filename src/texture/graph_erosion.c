/**
 * @file texture/graph_erosion.c
 * @brief The TexErosion node kind of texture graphs: gullies and ridges that run down the
 * slope of a height, the look of terrain worn by water, as a function of the point.
 */

#include "texture.h"

/** Most octaves of a TexErosion node, the vec4 elements its window function writes */
#define BOX_TEX_EROSION_OCTAVES (8)

/** Write the window elements of a TexErosion node: per octave the lattice cell of the origin
 * of the window as two i32 and its fraction as two f32, as TexNoise does.
 *
 * @param node The TexErosion
 * @param origin World x and z of the origin of the window
 * @param out Receives BOX_TEX_EROSION_OCTAVES vec4
 */
static void box_texture_erosion_window(
    const void *node,
    const double origin[2],
    uint32_t *out)
{
    const TexErosion *erosion = node;
    int32_t octaves = erosion->octaves < 1 ? 1 : erosion->octaves > BOX_TEX_EROSION_OCTAVES
        ? BOX_TEX_EROSION_OCTAVES : erosion->octaves;
    box_texture_window_lattice(origin, erosion->frequency, erosion->lacunarity, octaves, out);
}

void box_texture_erosion_register(
    ecs_world_t *world)
{
    box_texture_node_register(world, &(box_texture_node_desc_t){
        .component = ecs_id(TexErosion),
        .output = TexScalar,
        .inputs = {
            { "coords", offsetof(TexErosion, coords), TexVector, NULL, 0, true },
            { "slope", offsetof(TexErosion, slope), TexVector, "slope_value",
                offsetof(TexErosion, slope_value) }
        },
        .params = {
            { "frequency", offsetof(TexErosion, frequency), 4, BOX_TEXTURE_PARAM_F32 },
            { "octaves", offsetof(TexErosion, octaves), 4, BOX_TEXTURE_PARAM_I32 },
            { "lacunarity", offsetof(TexErosion, lacunarity), 4, BOX_TEXTURE_PARAM_F32 },
            { "gain", offsetof(TexErosion, gain), 4, BOX_TEXTURE_PARAM_F32 },
            { "seed", offsetof(TexErosion, seed), 4, BOX_TEXTURE_PARAM_I32 },
            { "scale", offsetof(TexErosion, scale), 4, BOX_TEXTURE_PARAM_F32 },
            { "branch", offsetof(TexErosion, branch), 4, BOX_TEXTURE_PARAM_F32 }
        },
        .function = "box_tex_erosion",
        .file = "etc/shaders/texture_nodes/erosion.wgsl",
        .window = box_texture_erosion_window,
        .window_size = BOX_TEX_EROSION_OCTAVES
    });
}
