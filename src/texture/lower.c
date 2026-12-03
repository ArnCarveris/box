/**
 * @file texture/lower.c
 * @brief Lowers a TextureGen to a compiled texture graph that the CPU evaluates on a worker.
 *
 * A layer without a weight is left out rather than multiplied by 0, and a weight of 1 is not
 * multiplied by, which keeps every sum the same in double precision: x + 0 and 1 * x are x.
 */

#include "texture.h"

/** Most tones of a layer */
#define BOX_TEXTURE_LOWER_TONES (4096)

/** Clamp a number of tones as the patterns do.
 *
 * @param tones The tones
 * @return The tones in 0..BOX_TEXTURE_LOWER_TONES
 */
static int32_t box_texture_lower_tones(
    int32_t tones)
{
    return tones < 0 ? 0 : (tones > BOX_TEXTURE_LOWER_TONES ? BOX_TEXTURE_LOWER_TONES : tones);
}

/** Append a node of one input.
 *
 * @param b The build
 * @param component The node component
 * @param value The node value
 * @param input Index of the node of its first input
 * @return Index of the node
 */
static int32_t box_texture_lower_node(
    box_texture_graph_build_t *b,
    ecs_entity_t component,
    const void *value,
    int32_t input)
{
    int32_t inputs[BOX_TEXTURE_NODE_INPUTS] = { input, -1, -1, -1 };

    return box_texture_graph_make_node(b, component, value, inputs);
}

/** Append a node of one channel of a Vector node.
 *
 * @param b The build
 * @param input The Vector node
 * @param channel The channel
 * @return Index of the Scalar node
 */
static int32_t box_texture_lower_split(
    box_texture_graph_build_t *b,
    int32_t input,
    TextureChannel channel)
{
    return box_texture_lower_node(b, ecs_id(TexSplit), &(TexSplit){ .channel = channel }, input);
}

/** Append a node of a Scalar node times a factor.
 *
 * @param b The build
 * @param input The Scalar node
 * @param factor The factor
 * @return Index of the node, input itself for a factor of 1
 */
static int32_t box_texture_lower_scale(
    box_texture_graph_build_t *b,
    int32_t input,
    float factor)
{
    return factor == 1 ? input : box_texture_lower_node(b, ecs_id(TexMultiply),
        &(TexMultiply){ .b_value = { factor, factor, factor, factor } }, input);
}

/** Append a node of a binary math kind.
 *
 * @param b The build
 * @param component The math kind, of the layout of TexAdd
 * @param x Node of input a, -1 for 0
 * @param y Node of input b, -1 for 0
 * @return Index of the node
 */
static int32_t box_texture_lower_binary(
    box_texture_graph_build_t *b,
    ecs_entity_t component,
    int32_t x,
    int32_t y)
{
    int32_t inputs[BOX_TEXTURE_NODE_INPUTS] = { x, y, -1, -1 };

    return box_texture_graph_make_node(b, component, &(TexAdd){0}, inputs);
}

/** Add two terms of which either may be 0.
 *
 * @param b The build
 * @param x Node of the first term, -1 for 0
 * @param y Node of the second term, -1 for 0
 * @return Node of the sum, -1 for 0
 */
static int32_t box_texture_lower_add(
    box_texture_graph_build_t *b,
    int32_t x,
    int32_t y)
{
    return x < 0 ? y : (y < 0 ? x : box_texture_lower_binary(b, ecs_id(TexAdd), x, y));
}

/** Append the pattern node of a layer.
 *
 * @param b The build
 * @param layer The layer
 * @param seed Seed of the generator
 * @param tones Tones of the pattern
 * @return Index of the node: a Scalar for GenNoise, else (value, id, tone level, random)
 */
static int32_t box_texture_lower_pattern(
    box_texture_graph_build_t *b,
    const TextureGenLayer *layer,
    int32_t seed,
    int32_t tones)
{
    int32_t result;
    if (layer->kind == GenBlocks) {
        result = box_texture_graph_make_node(b, ecs_id(TexBlocks), &(TexBlocks){
            .courses = layer->courses, .per_course = layer->per_course, .gap = layer->gap,
            .jitter = layer->jitter, .stagger = layer->stagger,
            .softness = layer->softness > 0 ? layer->softness : -1, .tones = tones,
            .tone_order = layer->tone_order, .seed = seed, .layer_seed = layer->seed
        }, NULL);
    } else if (layer->kind == GenCells) {
        result = box_texture_graph_make_node(b, ecs_id(TexTiledCells), &(TexTiledCells){
            .count = layer->count, .squash = layer->squash, .edge = layer->edge,
            .distance = layer->distance, .tones = tones, .seed = seed, .layer_seed = layer->seed
        }, NULL);
    } else {
        result = box_texture_graph_make_node(b, ecs_id(TexTiledNoise), &(TexTiledNoise){
            .frequency = layer->frequency, .octaves = layer->octaves,
            .lacunarity = layer->lacunarity, .gain = layer->gain, .seed = seed,
            .layer_seed = layer->seed
        }, NULL);
    }

    return result;
}

/** Append the term of the tone of a layer: tone_amount / (tones - 1) times the tone.
 *
 * @param b The build
 * @param pattern The pattern node, with the tone level in z
 * @param tones Tones of the layer, at least 2
 * @param tone_amount Weight of the tone level
 * @return Index of the node
 */
static int32_t box_texture_lower_tone(
    box_texture_graph_build_t *b,
    int32_t pattern,
    int32_t tones,
    float tone_amount)
{
    float steps = (float)(tones - 1);
    int32_t level = box_texture_lower_split(b, pattern, ChannelB);
    int32_t tone = box_texture_lower_node(b, ecs_id(TexFloor), &(TexFloor){0},
        box_texture_lower_node(b, ecs_id(TexAdd), &(TexAdd){ .b_value = {0.5f, 0.5f, 0.5f, 0.5f} },
            box_texture_lower_scale(b, level, steps)));
    int32_t factor = box_texture_lower_split(b, box_texture_graph_make_node(b,
        ecs_id(TexDivide), &(TexDivide){
            .a_value = { tone_amount, tone_amount, tone_amount, tone_amount },
            .b_value = { steps, steps, steps, steps }
        }, NULL), ChannelR);

    return box_texture_lower_binary(b, ecs_id(TexMultiply), factor, tone);
}

/** Append the nodes of a layer: its pattern and its weighted value, id and tone.
 *
 * @param b The build
 * @param layer The layer
 * @param seed Seed of the generator
 * @param tones Tones of its pattern, of the palette for the palette layer without tones
 * @param pattern Receives the index of the pattern node
 * @return Index of the node of the weighted layer, -1 for 0
 */
static int32_t box_texture_lower_layer(
    box_texture_graph_build_t *b,
    const TextureGenLayer *layer,
    int32_t seed,
    int32_t tones,
    int32_t *pattern)
{
    float amount = layer->amount, id_amount = layer->id_amount;
    float tone_amount = layer->tone_amount;
    int32_t own = box_texture_lower_tones(layer->tones), result = -1;
    bool noise = layer->kind != GenBlocks && layer->kind != GenCells;
    if (amount == 0 && id_amount == 0 && tone_amount == 0) {
        amount = 1;
    }

    *pattern = box_texture_lower_pattern(b, layer, seed, tones);
    if (amount != 0) {
        result = box_texture_lower_scale(b, noise ? *pattern
            : box_texture_lower_split(b, *pattern, ChannelR), amount);
    }

    if (id_amount != 0 && !noise) {
        result = box_texture_lower_add(b, result, box_texture_lower_scale(b,
            box_texture_lower_split(b, *pattern, ChannelG), id_amount));
    }

    if (tone_amount != 0 && own > 1 && !noise) {
        result = box_texture_lower_add(b, result,
            box_texture_lower_tone(b, *pattern, own, tone_amount));
    }

    return result;
}

/** Combine a layer with the sum of the layers before it.
 *
 * @param b The build
 * @param op How the layer combines
 * @param sum Node of the sum, -1 for 0
 * @param value Node of the layer, -1 for 0
 * @return Node of the new sum, -1 for 0
 */
static int32_t box_texture_lower_combine(
    box_texture_graph_build_t *b,
    TextureGenOp op,
    int32_t sum,
    int32_t value)
{
    int32_t result;
    if (op == GenMultiply) {
        result = sum < 0 || value < 0 ? -1
            : box_texture_lower_binary(b, ecs_id(TexMultiply), sum, value);
    } else if (op == GenMax) {
        result = sum < 0 && value < 0 ? -1
            : box_texture_lower_binary(b, ecs_id(TexMax), sum, value);
    } else {
        result = box_texture_lower_add(b, sum, value);
    }

    return result;
}

/** Check the palette of a GenAlbedo TextureGen against the layers of its field.
 *
 * @param gen The TextureGen
 * @param field The TextureGen with the layers
 * @return Why the palette is invalid, freed with ecs_os_free, NULL when it is valid
 */
static char* box_texture_lower_check(
    const TextureGen *gen,
    const TextureGen *field)
{
    int32_t index = gen->palette_layer, layers = ecs_vec_count(&field->layers);
    char *result = NULL;
    if (ecs_vec_count(&gen->colors) > BOX_TEXTURE_RAMP_KEYS) {
        result = flecs_asprintf("has %d colors, more than %d", ecs_vec_count(&gen->colors),
            BOX_TEXTURE_RAMP_KEYS);
    } else if (gen->output != GenAlbedo || !ecs_vec_count(&gen->palette)) {
        goto done;
    } else if (index < 0 || index >= layers) {
        result = flecs_asprintf("palette_layer %d does not exist", index);
    } else if (ecs_vec_get_t(&field->layers, TextureGenLayer, index)->kind == GenNoise) {
        result = flecs_asprintf("palette_layer %d is a GenNoise layer, which has no tones",
            index);
    } else if (ecs_vec_count(&gen->palette) > BOX_TEXTURE_NODE_ARRAY_MAX) {
        result = flecs_asprintf("has %d palette colors, more than %d",
            ecs_vec_count(&gen->palette), BOX_TEXTURE_NODE_ARRAY_MAX);
    }

done:
    return result;
}

box_texture_graph_t* box_texture_gen_lower(
    ecs_world_t *world,
    box_textures_t *t,
    const TextureGen *gen,
    const TextureGen *field,
    char **error)
{
    const TextureGenLayer *layers = ecs_vec_first_t(&field->layers, TextureGenLayer);
    int32_t count = ecs_vec_count(&field->layers), l, sum = -1, palette_pattern = -1;
    int32_t palette_count = gen->output == GenAlbedo ? ecs_vec_count(&gen->palette) : 0;
    int32_t palette_tones = 0;
    TextureGraph graph = { .width = field->width, .height = field->height };
    box_texture_graph_t *result = NULL;
    box_texture_graph_build_t *b;
    *error = box_texture_lower_check(gen, field);
    if (*error) {
        goto done;
    }

    b = box_texture_graph_make(world, t);
    for (l = 0; l < count; l ++) {
        int32_t tones = box_texture_lower_tones(layers[l].tones), pattern;
        if (palette_count && l == gen->palette_layer && !tones) {
            tones = box_texture_lower_tones(palette_count);
        }

        int32_t value = box_texture_lower_layer(b, &layers[l], field->seed, tones, &pattern);
        if (palette_count && l == gen->palette_layer) {
            palette_pattern = pattern;
            palette_tones = tones;
        }

        sum = box_texture_lower_combine(b, layers[l].op, sum, value);
    }

    int32_t height = box_texture_lower_node(b, ecs_id(TexRescale), &(TexRescale){0}, sum);
    if (gen->output == GenAlbedo) {
        int32_t color = -1;
        graph.format = GraphColor;
        if (ecs_vec_count(&gen->colors) || !palette_count) {
            color = box_texture_lower_node(b, ecs_id(TexRamp), &(TexRamp){
                .keys = gen->colors }, height);
        }

        if (palette_count) {
            int32_t inputs[BOX_TEXTURE_NODE_INPUTS] = {
                color, box_texture_lower_split(b, palette_pattern, ChannelB), -1, -1
            };
            box_texture_graph_make_node(b, ecs_id(TexPalette), &(TexPalette){
                .color_value = { 1, 1, 1, 1 }, .tones = palette_tones,
                .colors = gen->palette }, inputs);
        }
    } else if (gen->output == GenNormal) {
        graph.format = GraphLinear;
        box_texture_lower_node(b, ecs_id(TexNormal), &(TexNormal){ .strength = gen->strength },
            height);
    } else {
        graph.format = GraphSingle;
    }

    result = box_texture_graph_make_end(b, &graph, error);
done:
    return result;
}

void box_texture_generate(
    box_texture_job_t *job)
{
    const box_texture_graph_t *graph = job->graph;
    box_texture_cpu_output_t output = {
        .node = graph->node_count - 1,
        .format = graph->format
    };
    job->error = box_texture_graph_cpu_eval(graph, job->steps, &output, 1);
    job->pixels = output.pixels;
    job->width = graph->width;
    job->height = graph->height;
    job->single_channel = graph->format == GraphSingle;
}
