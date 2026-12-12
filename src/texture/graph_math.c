/**
 * @file texture/graph_math.c
 * @brief The math node kinds of texture graphs, one per operation: TexAdd, TexMultiply, ...
 *
 * The operations of one component layout are rows of a table: the component, the WGSL
 * function, the output type, the names of the inputs and the file of the function.
 *
 * The function reads the types word of its inputs, a bit j for a Scalar node at input j and a
 * bit 4 + j for a Vector node, and broadcasts a Scalar input node to the four channels.
 */

#include "texture.h"

/** Most inputs of a math node kind of a table */
#define BOX_TEXTURE_MATH_INPUTS (3)

/** A math node kind of a table */
typedef struct box_texture_math_t {
    ecs_entity_t *component;    /**< Component of its nodes */
    const char *function;       /**< Name of the WGSL function */
    TextureValueType output;    /**< Type of its value */
    const char *inputs[BOX_TEXTURE_MATH_INPUTS]; /**< Names of its inputs, NULL after the last */
    const char *file;           /**< WGSL file of the function */
} box_texture_math_t;

/** The math node kinds with one input of the layout of TexAbs */
static const box_texture_math_t box_texture_math_unary[] = {
    { &ecs_id(TexAbs), "box_tex_abs", TexAny, { "input" },
        "etc/shaders/texture_nodes/abs.wgsl" },
    { &ecs_id(TexNegate), "box_tex_negate", TexAny, { "input" },
        "etc/shaders/texture_nodes/negate.wgsl" },
    { &ecs_id(TexFloor), "box_tex_floor", TexAny, { "input" },
        "etc/shaders/texture_nodes/floor.wgsl" },
    { &ecs_id(TexFract), "box_tex_fract", TexAny, { "input" },
        "etc/shaders/texture_nodes/fract.wgsl" },
    { &ecs_id(TexSin), "box_tex_sin", TexAny, { "input" },
        "etc/shaders/texture_nodes/sin.wgsl" },
    { &ecs_id(TexCos), "box_tex_cos", TexAny, { "input" },
        "etc/shaders/texture_nodes/cos.wgsl" },
    { &ecs_id(TexLength), "box_tex_length", TexScalar, { "input" },
        "etc/shaders/texture_nodes/length.wgsl" },
    { &ecs_id(TexNormalize), "box_tex_normalize", TexAny, { "input" },
        "etc/shaders/texture_nodes/normalize.wgsl" }
};

/** The math node kinds with two inputs of the layout of TexAdd */
static const box_texture_math_t box_texture_math_binary[] = {
    { &ecs_id(TexAdd), "box_tex_add", TexAny, { "a", "b" },
        "etc/shaders/texture_nodes/add.wgsl" },
    { &ecs_id(TexSubtract), "box_tex_subtract", TexAny, { "a", "b" },
        "etc/shaders/texture_nodes/subtract.wgsl" },
    { &ecs_id(TexMultiply), "box_tex_multiply", TexAny, { "a", "b" },
        "etc/shaders/texture_nodes/multiply.wgsl" },
    { &ecs_id(TexDivide), "box_tex_divide", TexAny, { "a", "b" },
        "etc/shaders/texture_nodes/divide.wgsl" },
    { &ecs_id(TexMin), "box_tex_min", TexAny, { "a", "b" },
        "etc/shaders/texture_nodes/min.wgsl" },
    { &ecs_id(TexMax), "box_tex_max", TexAny, { "a", "b" },
        "etc/shaders/texture_nodes/max.wgsl" },
    { &ecs_id(TexPower), "box_tex_power", TexAny, { "a", "b" },
        "etc/shaders/texture_nodes/power.wgsl" },
    { &ecs_id(TexDot), "box_tex_dot", TexScalar, { "a", "b" },
        "etc/shaders/texture_nodes/dot.wgsl" },
    { &ecs_id(TexCross), "box_tex_cross", TexVector, { "a", "b" },
        "etc/shaders/texture_nodes/cross.wgsl" },
    { &ecs_id(TexStep), "box_tex_step", TexAny, { "input", "edge" },
        "etc/shaders/texture_nodes/step.wgsl" }
};

/** The math node kinds with three inputs of the layout of TexMix */
static const box_texture_math_t box_texture_math_ternary[] = {
    { &ecs_id(TexMix), "box_tex_mix", TexAny, { "a", "b", "factor" },
        "etc/shaders/texture_nodes/mix.wgsl" },
    { &ecs_id(TexClamp), "box_tex_clamp", TexAny, { "input", "min", "max" },
        "etc/shaders/texture_nodes/clamp.wgsl" },
    { &ecs_id(TexSmoothstep), "box_tex_smoothstep", TexAny, { "input", "edge0", "edge1" },
        "etc/shaders/texture_nodes/smoothstep.wgsl" }
};

/** Register the math node kinds of a table, whose components share one layout.
 *
 * @param world The world
 * @param kinds The rows of the table
 * @param count Number of rows
 * @param inputs Number of inputs of the layout
 * @param offsets Offset of the entity of each input in the layout
 * @param value_offsets Offset of the value of each input without a node in the layout
 */
static void box_texture_math_register_table(
    ecs_world_t *world,
    const box_texture_math_t *kinds,
    int32_t count,
    int32_t inputs,
    const ecs_size_t *offsets,
    const ecs_size_t *value_offsets)
{
    int32_t i, j;
    for (i = 0; i < count; i ++) {
        const box_texture_math_t *k = &kinds[i];
        box_texture_node_desc_t desc = {
            .component = *k->component,
            .output = k->output,
            .function = k->function,
            .file = k->file
        };
        char *value_names[BOX_TEXTURE_MATH_INPUTS] = {0};
        for (j = 0; j < inputs; j ++) {
            value_names[j] = flecs_asprintf("%s_value", k->inputs[j]);
            desc.inputs[j] = (box_texture_node_input_t){
                .name = k->inputs[j],
                .offset = offsets[j],
                .type = TexAny,
                .value = value_names[j],
                .value_offset = value_offsets[j]
            };
        }

        box_texture_node_register(world, &desc);
        for (j = 0; j < inputs; j ++) {
            ecs_os_free(value_names[j]);
        }
    }
}

void box_texture_math_register(
    ecs_world_t *world)
{
    box_texture_math_register_table(world, box_texture_math_unary,
        ECS_SIZEOF(box_texture_math_unary) / ECS_SIZEOF(box_texture_math_t), 1,
        (ecs_size_t[]){ offsetof(TexAbs, input) },
        (ecs_size_t[]){ offsetof(TexAbs, input_value) });
    box_texture_math_register_table(world, box_texture_math_binary,
        ECS_SIZEOF(box_texture_math_binary) / ECS_SIZEOF(box_texture_math_t), 2,
        (ecs_size_t[]){ offsetof(TexAdd, a), offsetof(TexAdd, b) },
        (ecs_size_t[]){ offsetof(TexAdd, a_value), offsetof(TexAdd, b_value) });
    box_texture_math_register_table(world, box_texture_math_ternary,
        ECS_SIZEOF(box_texture_math_ternary) / ECS_SIZEOF(box_texture_math_t), 3,
        (ecs_size_t[]){ offsetof(TexMix, a), offsetof(TexMix, b), offsetof(TexMix, factor) },
        (ecs_size_t[]){ offsetof(TexMix, a_value), offsetof(TexMix, b_value),
            offsetof(TexMix, factor_value) });
    box_texture_node_register(world, &(box_texture_node_desc_t){
        .component = ecs_id(TexRemap),
        .output = TexAny,
        .inputs = {
            { "input", offsetof(TexRemap, input), TexAny, "input_value",
                offsetof(TexRemap, input_value) }
        },
        .params = {
            { "from_min", offsetof(TexRemap, from_min), 4, BOX_TEXTURE_PARAM_F32 },
            { "from_max", offsetof(TexRemap, from_max), 4, BOX_TEXTURE_PARAM_F32 },
            { "to_min", offsetof(TexRemap, to_min), 4, BOX_TEXTURE_PARAM_F32 },
            { "to_max", offsetof(TexRemap, to_max), 4, BOX_TEXTURE_PARAM_F32 },
            { "clamp", offsetof(TexRemap, clamp), ECS_SIZEOF(bool), BOX_TEXTURE_PARAM_BOOL }
        },
        .function = "box_tex_remap",
        .file = "etc/shaders/texture_nodes/remap.wgsl"
    });
}
