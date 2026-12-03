/**
 * @file texture/graph_gen.c
 * @brief The node kinds of the graphs a TextureGen lowers to that the CPU evaluates only.
 */

#include "texture.h"
#include <math.h>

#if defined(__clang__)
#pragma STDC FP_CONTRACT OFF
#elif defined(__GNUC__)
#pragma GCC optimize("fp-contract=off")
#elif defined(_MSC_VER)
#pragma fp_contract(off)
#endif

/** Most colors of a TexPalette */
#define BOX_TEXTURE_PALETTE_COLORS (BOX_TEXTURE_NODE_ARRAY_MAX)

/** Read a 32 bit word of the parameters of a node.
 *
 * @param node The node
 * @param offset Byte offset of the word in its parameters
 * @return The word
 */
static uint32_t box_texture_gen_word(
    const box_texture_cpu_node_t *node,
    int32_t offset)
{
    uint32_t word;
    ecs_os_memcpy(&word, node->params + offset, ECS_SIZEOF(uint32_t));

    return word;
}

/** Pack the colors of a TexPalette: a word per channel.
 *
 * @param node The TexPalette
 * @param count Number of colors
 * @param out Receives a vec4 per color
 * @return NULL, every palette is valid
 */
static char* box_texture_palette_pack(
    const void *node,
    int32_t count,
    uint32_t *out)
{
    const TexPalette *palette = node;
    const rgb *colors = ecs_vec_first_t(&palette->colors, rgb);
    int32_t i;
    for (i = 0; i < count; i ++) {
        out[i * 4] = colors[i].r;
        out[i * 4 + 1] = colors[i].g;
        out[i * 4 + 2] = colors[i].b;
    }

    return NULL;
}

/** Evaluate a TexPalette node.
 *
 * @param node The node
 * @return NULL
 */
static char* box_texture_palette_cpu(
    const box_texture_cpu_node_t *node)
{
    int32_t count = node->width * node->height, i, c;
    int32_t tones = (int32_t)box_texture_gen_word(node, 0);
    int32_t colors = (int32_t)box_texture_gen_word(node, node->param_size - 12);
    int32_t first = node->param_size + 32;
    for (i = 0; i < count; i ++) {
        double *out = &node->out[i * 4];
        int32_t tone = 0;
        for (c = 0; c < 4; c ++) {
            out[c] = box_texture_cpu_input(node, 0, i, c);
        }

        if (!colors) {
            continue;
        }

        if (tones > 1) {
            tone = (int32_t)floor(box_texture_cpu_input(node, 1, i, 0) * (tones - 1) + 0.5);
            tone = tone < 0 ? 0 : tone;
        }

        int32_t color = first + (tone % colors) * 16;
        for (c = 0; c < 3; c ++) {
            double stored = box_texture_cpu_byte(box_texture_cpu_srgb(out[c]));
            double tint = box_texture_gen_word(node, color + c * 4);
            double v = floor(tint * stored / 255.0 + 0.5);
            out[c] = box_texture_cpu_linear((v > 255 ? 255 : v) / 255.0);
        }
    }

    return NULL;
}

/** Evaluate a TexRescale node.
 *
 * @param node The node
 * @return NULL
 */
static char* box_texture_rescale_cpu(
    const box_texture_cpu_node_t *node)
{
    int32_t count = node->width * node->height, i;
    double lo = box_texture_cpu_input(node, 0, 0, 0), hi = lo;
    for (i = 1; i < count; i ++) {
        double v = box_texture_cpu_input(node, 0, i, 0);
        lo = v < lo ? v : lo;
        hi = v > hi ? v : hi;
    }

    double range = hi - lo;
    for (i = 0; i < count; i ++) {
        node->out[i] = range > 1e-12
            ? (float)((box_texture_cpu_input(node, 0, i, 0) - lo) / range)
            : 0.5f;
    }

    return NULL;
}

void box_texture_gen_kinds_register(
    ecs_world_t *world)
{
    box_texture_node_register_cpu(world, &(box_texture_node_desc_t){
        .component = ecs_id(TexPalette),
        .output = TexVector,
        .inputs = {
            { "color", offsetof(TexPalette, color), TexVector, "color_value",
                offsetof(TexPalette, color_value) },
            { "tone", offsetof(TexPalette, tone), TexScalar, "tone_value",
                offsetof(TexPalette, tone_value) }
        },
        .params = {{ "tones", offsetof(TexPalette, tones), 4, BOX_TEXTURE_PARAM_I32 }},
        .array = { "colors", offsetof(TexPalette, colors), ECS_SIZEOF(rgb),
            BOX_TEXTURE_PALETTE_COLORS, box_texture_palette_pack }
    }, box_texture_palette_cpu);

    box_texture_node_register_cpu(world, &(box_texture_node_desc_t){
        .component = ecs_id(TexRescale),
        .output = TexScalar,
        .inputs = {
            { "input", offsetof(TexRescale, input), TexScalar, "input_value",
                offsetof(TexRescale, input_value) }
        }
    }, box_texture_rescale_cpu);
}
