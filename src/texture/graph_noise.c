/**
 * @file texture/graph_noise.c
 * @brief The TexNoise node kind of texture graphs: fbm, ridged and billow gradient noise.
 */

#include "texture.h"
#include <math.h>

/** Get the type of the value of a TexNoise node: a Scalar with one channel, else a Vector.
 *
 * @param node The TexNoise
 * @param inputs Type of the node of each input, TexAny for none
 * @return The type
 */
static TextureValueType box_texture_noise_type(
    const void *node,
    const TextureValueType *inputs)
{
    const TexNoise *noise = node;
    (void)inputs;

    return noise->channels > 1 ? TexVector : TexScalar;
}

/** Write the window elements of a TexNoise node: per octave the lattice cell of the origin of
 * the window as two i32 and its fraction as two f32, (x, z) at the frequency the shader steps
 * through in single precision, multiplied in double precision.
 *
 * @param node The TexNoise
 * @param origin World x and z of the origin of the window
 * @param out Receives BOX_TEXTURE_NODE_WINDOW_MAX vec4
 */
static void box_texture_noise_window(
    const void *node,
    const double origin[2],
    uint32_t *out)
{
    const TexNoise *noise = node;
    int32_t octaves = noise->octaves < 1 ? 1 : noise->octaves > BOX_TEXTURE_NODE_WINDOW_MAX
        ? BOX_TEXTURE_NODE_WINDOW_MAX : noise->octaves, o, k;
    float f = noise->frequency;
    for (o = 0; o < octaves; o ++) {
        for (k = 0; k < 2; k ++) {
            double at = origin[k] * (double)f;
            double cell = floor(at);
            float frac = (float)(at - cell);
            if (!(frac < 1.0f)) {
                frac = 0;
                cell += 1;
            }

            if (!isfinite(cell) || f <= 0) {
                cell = 0;
                frac = 0;
            }

            out[o * 4 + k] = (uint32_t)(int64_t)fmod(cell, 4294967296.0);
            ecs_os_memcpy(&out[o * 4 + 2 + k], &frac, ECS_SIZEOF(float));
        }

        f *= noise->lacunarity;
    }
}

void box_texture_noise_register(
    ecs_world_t *world)
{
    box_texture_node_register(world, &(box_texture_node_desc_t){
        .component = ecs_id(TexNoise),
        .output = TexAny,
        .output_type = box_texture_noise_type,
        .inputs = {
            { "coords", offsetof(TexNoise, coords), TexVector, NULL, 0, true },
            { "evolve", offsetof(TexNoise, evolve), TexScalar }
        },
        .params = {
            { "frequency", offsetof(TexNoise, frequency), 4, BOX_TEXTURE_PARAM_F32 },
            { "octaves", offsetof(TexNoise, octaves), 4, BOX_TEXTURE_PARAM_I32 },
            { "lacunarity", offsetof(TexNoise, lacunarity), 4, BOX_TEXTURE_PARAM_F32 },
            { "gain", offsetof(TexNoise, gain), 4, BOX_TEXTURE_PARAM_F32 },
            { "seed", offsetof(TexNoise, seed), 4, BOX_TEXTURE_PARAM_I32 },
            { "fractal", offsetof(TexNoise, fractal), 4, BOX_TEXTURE_PARAM_I32 },
            { "offset", offsetof(TexNoise, offset), 4, BOX_TEXTURE_PARAM_F32 },
            { "channels", offsetof(TexNoise, channels), 4, BOX_TEXTURE_PARAM_I32 }
        },
        .function = "box_tex_noise",
        .file = "etc/shaders/texture_nodes/noise.wgsl",
        .window = box_texture_noise_window,
        .window_size = BOX_TEXTURE_NODE_WINDOW_MAX
    });
}
