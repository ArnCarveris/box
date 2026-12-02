/**
 * @file texture/graph_math.c
 * @brief The math node kinds of texture graphs, one per operation: TexAdd, TexMultiply, ...
 *
 * The operations of one component layout are rows of a table: the component, the WGSL
 * function, the output type, the names of the inputs and the body of the function.
 *
 * The function reads the types word of its inputs, a bit j for a Scalar node at input j and a
 * bit 4 + j for a Vector node, and broadcasts a Scalar input node to the four channels as a, b
 * and c before the body.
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
    const char *body;           /**< WGSL of the function after the broadcast of the inputs */
} box_texture_math_t;

/** The math node kinds with one input of the layout of TexAbs */
static const box_texture_math_t box_texture_math_unary[] = {
    { &ecs_id(TexAbs), "box_tex_abs", TexAny, { "input" }, "    return abs(a);\n" },
    { &ecs_id(TexNegate), "box_tex_negate", TexAny, { "input" }, "    return -a;\n" },
    { &ecs_id(TexFloor), "box_tex_floor", TexAny, { "input" }, "    return floor(a);\n" },
    { &ecs_id(TexFract), "box_tex_fract", TexAny, { "input" }, "    return a - floor(a);\n" },
    { &ecs_id(TexSin), "box_tex_sin", TexAny, { "input" }, "    return sin(a);\n" },
    { &ecs_id(TexCos), "box_tex_cos", TexAny, { "input" }, "    return cos(a);\n" },
    { &ecs_id(TexLength), "box_tex_length", TexScalar, { "input" },
        "    if ((types & (1u << 4u)) == 0u && (types & 1u) != 0u) {\n"
        "        return vec4f(abs(a.x), 0.0, 0.0, 0.0);\n"
        "    }\n"
        "\n"
        "    return vec4f(length(a.xyz), 0.0, 0.0, 0.0);\n" },
    { &ecs_id(TexNormalize), "box_tex_normalize", TexAny, { "input" },
        "    if ((types & (1u << 4u)) == 0u && (types & 1u) != 0u) {\n"
        "        return sign(a);\n"
        "    }\n"
        "\n"
        "    let l = length(a.xyz);\n"
        "    return vec4f(select(a.xyz / l, vec3f(0.0), l == 0.0), a.w);\n" }
};

/** The math node kinds with two inputs of the layout of TexAdd */
static const box_texture_math_t box_texture_math_binary[] = {
    { &ecs_id(TexAdd), "box_tex_add", TexAny, { "a", "b" }, "    return a + b;\n" },
    { &ecs_id(TexSubtract), "box_tex_subtract", TexAny, { "a", "b" }, "    return a - b;\n" },
    { &ecs_id(TexMultiply), "box_tex_multiply", TexAny, { "a", "b" }, "    return a * b;\n" },
    { &ecs_id(TexDivide), "box_tex_divide", TexAny, { "a", "b" },
        "    let zero = b == vec4f(0.0);\n"
        "    return select(a / select(b, vec4f(1.0), zero), vec4f(0.0), zero);\n" },
    { &ecs_id(TexMin), "box_tex_min", TexAny, { "a", "b" }, "    return min(a, b);\n" },
    { &ecs_id(TexMax), "box_tex_max", TexAny, { "a", "b" }, "    return max(a, b);\n" },
    { &ecs_id(TexPower), "box_tex_power", TexAny, { "a", "b" },
        "    let r = pow(max(abs(a), vec4f(1e-30)), b);\n"
        "    let whole = fract(b) == vec4f(0.0);\n"
        "    let odd = whole & (fract(b * 0.5) != vec4f(0.0));\n"
        "    let negative = a < vec4f(0.0);\n"
        "    var v = select(r, -r, negative & odd);\n"
        "    v = select(v, vec4f(0.0), (negative & !whole) | (a == vec4f(0.0)));\n"
        "    return select(v, vec4f(1.0), b == vec4f(0.0));\n" },
    { &ecs_id(TexDot), "box_tex_dot", TexScalar, { "a", "b" },
        "    if ((types & (3u << 4u)) == 0u && (types & 3u) != 0u) {\n"
        "        return vec4f(a.x * b.x, 0.0, 0.0, 0.0);\n"
        "    }\n"
        "\n"
        "    return vec4f(dot(a.xyz, b.xyz), 0.0, 0.0, 0.0);\n" },
    { &ecs_id(TexCross), "box_tex_cross", TexVector, { "a", "b" },
        "    return vec4f(cross(a.xyz, b.xyz), 0.0);\n" },
    { &ecs_id(TexStep), "box_tex_step", TexAny, { "input", "edge" },
        "    return select(vec4f(0.0), vec4f(1.0), a >= b);\n" }
};

/** The math node kinds with three inputs of the layout of TexMix */
static const box_texture_math_t box_texture_math_ternary[] = {
    { &ecs_id(TexMix), "box_tex_mix", TexAny, { "a", "b", "factor" },
        "    return mix(a, b, c);\n" },
    { &ecs_id(TexClamp), "box_tex_clamp", TexAny, { "input", "min", "max" },
        "    return min(max(a, b), c);\n" },
    { &ecs_id(TexSmoothstep), "box_tex_smoothstep", TexAny, { "input", "edge0", "edge1" },
        "    let d = c - b;\n"
        "    let same = d == vec4f(0.0);\n"
        "    let t = clamp((a - b) / select(d, vec4f(1.0), same), vec4f(0.0), vec4f(1.0));\n"
        "    let s = t * t * (3.0 - 2.0 * t);\n"
        "    return select(s, select(vec4f(0.0), vec4f(1.0), a >= b), same);\n" }
};

/** WGSL of the TexRemap node: its input mapped from the from range to the to range, limited to
 * it with clamp */
static const char *box_texture_remap_wgsl =
    "fn box_tex_remap(p: array<vec4u, 4>, i: array<vec4f, 4>, coords: vec4f) -> vec4f {\n"
    "    let types = p[1].y;\n"
    "    let a = select(i[0], i[0].xxxx, (types & (1u << 0u)) != 0u);\n"
    "    let range = bitcast<vec4f>(p[0]);\n"
    "    let d = range.y - range.x;\n"
    "    var t = select((a - range.x) / d, vec4f(0.0), d == 0.0);\n"
    "    if (p[1].x != 0u) {\n"
    "        t = clamp(t, vec4f(0.0), vec4f(1.0));\n"
    "    }\n"
    "\n"
    "    return range.z + t * (range.w - range.z);\n"
    "}\n";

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
            .function = k->function
        };
        char *value_names[BOX_TEXTURE_MATH_INPUTS] = {0};
        ecs_strbuf_t source = ECS_STRBUF_INIT;
        ecs_strbuf_append(&source, "fn %s(p: array<vec4u, 4>, i: array<vec4f, 4>, coords: vec4f) "
            "-> vec4f {\n    let types = p[0].x;\n", k->function);
        for (j = 0; j < inputs; j ++) {
            value_names[j] = flecs_asprintf("%s_value", k->inputs[j]);
            desc.inputs[j] = (box_texture_node_input_t){
                .name = k->inputs[j],
                .offset = offsets[j],
                .type = TexAny,
                .value = value_names[j],
                .value_offset = value_offsets[j]
            };
            ecs_strbuf_append(&source, "    let %c = select(i[%d], i[%d].xxxx, "
                "(types & (1u << %du)) != 0u);\n", 'a' + j, j, j, j);
        }

        ecs_strbuf_appendstr(&source, k->body);
        ecs_strbuf_appendstr(&source, "}\n");
        desc.source = ecs_strbuf_get(&source);
        box_texture_node_register(world, &desc);
        ecs_os_free(ECS_CONST_CAST(char*, desc.source));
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
        .source = box_texture_remap_wgsl
    });
}
