/**
 * @file texture/nodes.c
 * @brief The built in node kinds of texture graphs, whose WGSL functions are in
 * etc/shaders/texture_nodes.
 */

#include "texture.h"
#include <math.h>

/** Pack the keys of a TexRamp: (position, r, g, b) with the display encoded channels in 0..1.
 *
 * @param node The TexRamp
 * @param origin Not used
 * @param area Not used, every key is packed
 * @param max Most keys
 * @param out Receives a vec4 per key
 * @param count Receives the number of keys
 * @return NULL, every ramp is valid
 */
static char* box_texture_ramp_pack(
    const void *node,
    const double *origin,
    const double *area,
    int32_t max,
    uint32_t *out,
    int32_t *count)
{
    const TexRamp *ramp = node;
    const TextureGenKey *keys = ecs_vec_first_t(&ramp->keys, TextureGenKey);
    float *f = (float*)out;
    int32_t i;
    *count = glm_imin(ecs_vec_count(&ramp->keys), max);
    for (i = 0; i < *count; i ++) {
        f[i * 4] = keys[i].position;
        f[i * 4 + 1] = keys[i].color.r / 255.0f;
        f[i * 4 + 2] = keys[i].color.g / 255.0f;
        f[i * 4 + 3] = keys[i].color.b / 255.0f;
    }

    return NULL;
}

/** Pack the keys of the curve of a TexCurve: (time, value, control1, control2) with the
 * controls of the span from the key to the next, box_curve_span_controls, zero for the last.
 *
 * @param node The TexCurve
 * @param origin Not used
 * @param area Not used, every key is packed
 * @param max Most keys
 * @param out Receives a vec4 per key
 * @param count Receives the number of keys
 * @return Why the curve is invalid, NULL when it is valid
 */
static char* box_texture_curve_pack(
    const void *node,
    const double *origin,
    const double *area,
    int32_t max,
    uint32_t *out,
    int32_t *count)
{
    const TexCurve *curve = node;
    const CurveKey *keys = ecs_vec_first_t(&curve->curve.keys, CurveKey);
    float *f = (float*)out;
    char *problem = box_curve_validate(&curve->curve);
    char *result = NULL;
    int32_t i, n = glm_imin(ecs_vec_count(&curve->curve.keys), max);
    *count = n;
    if (problem) {
        result = flecs_asprintf("curve %s", problem);
        ecs_os_free(problem);
        goto done;
    }

    for (i = 0; i < n; i ++) {
        f[i * 4] = keys[i].time;
        f[i * 4 + 1] = keys[i].value;
        if (i + 1 < n) {
            box_curve_span_controls(&curve->curve, i, &f[i * 4 + 2], &f[i * 4 + 3]);
        }
    }

done:
    return result;
}

/** Write the window element of a TexCoords node: the offset (scale - 1) * origin in x and z that
 * makes its scale about the origin of the world rather than of the window.
 *
 * @param node The TexCoords
 * @param origin World x and z of the origin of the window
 * @param out Receives one vec4
 */
static void box_texture_coords_window(
    const void *node,
    const double origin[2],
    uint32_t *out)
{
    const TexCoords *coords = node;
    float o[2] = {
        (float)(((double)coords->scale - 1.0) * origin[0]),
        (float)(((double)coords->scale - 1.0) * origin[1])
    };
    ecs_os_memcpy(out, o, ECS_SIZEOF(o));
}

/** Write the window element of a TexCenter node: the origin of the window less the point of
 * the node in x and z, subtracted in double precision.
 *
 * @param node The TexCenter
 * @param origin World x and z of the origin of the window
 * @param out Receives one vec4
 */
static void box_texture_center_window(
    const void *node,
    const double origin[2],
    uint32_t *out)
{
    const TexCenter *center = node;
    float o[2] = { (float)(origin[0] - center->x), (float)(origin[1] - center->z) };
    ecs_os_memcpy(out, o, ECS_SIZEOF(o));
}

/** Write the window element of a TexTransform node: rotate(origin * scale) - origin in x and z,
 * so its scale and rotation by angle_value are about the origin of the world.
 *
 * @param node The TexTransform
 * @param origin World x and z of the origin of the window
 * @param out Receives one vec4
 */
static void box_texture_transform_window(
    const void *node,
    const double origin[2],
    uint32_t *out)
{
    const TexTransform *transform = node;
    double deg = (double)transform->angle_value, quarter = round(deg / 90.0);
    double c = cos(deg * GLM_PI / 180.0), sn = sin(deg * GLM_PI / 180.0);
    double x = origin[0] * (double)transform->scale[0];
    double z = origin[1] * (double)transform->scale[1];
    float o[2];
    if (fabs(deg / 90.0 - quarter) < 1e-6) {
        int32_t k = (((int32_t)fmod(quarter, 4.0)) + 4) % 4;
        c = k == 0 ? 1 : k == 2 ? -1 : 0;
        sn = k == 1 ? 1 : k == 3 ? -1 : 0;
    }

    o[0] = (float)(c * x - sn * z - origin[0]);
    o[1] = (float)(sn * x + c * z - origin[1]);
    ecs_os_memcpy(out, o, ECS_SIZEOF(o));
}

/** Write the window elements of a TexCells node: the cell of the origin of the window as two
 * i32 and its fraction as two f32, at the inverse of the size of a cell in single precision as
 * the shader takes it, multiplied in double precision; then that inverse.
 *
 * @param node The TexCells
 * @param origin World x and z of the origin of the window
 * @param out Receives two vec4
 */
static void box_texture_cells_window(
    const void *node,
    const double origin[2],
    uint32_t *out)
{
    const TexCells *cells = node;
    float inverse = cells->size > 0 && isfinite(cells->size) ? 1.0f / cells->size : 1.0f;
    box_texture_window_lattice(origin, inverse, 1.0f, 1, out);
    ecs_os_memcpy(&out[4], &inverse, ECS_SIZEOF(float));
}

/** Get the reach of a TexBlur node on DomainWorld: its radius in meters, and a texel the taps
 * read between.
 *
 * @param node The TexBlur
 * @param texel Meters between neighbouring texels
 * @return Texels
 */
static float box_texture_blur_reach(
    const void *node,
    float texel)
{
    const TexBlur *blur = node;

    return blur->radius > 0 ? blur->radius / texel + 1.0f : 0.0f;
}

/** Get the reach of a TexDistance node on DomainWorld: its range in meters, and the texels
 * around a seed the contour is placed between.
 *
 * @param node The TexDistance
 * @param texel Meters between neighbouring texels
 * @return Texels
 */
static float box_texture_distance_reach(
    const void *node,
    float texel)
{
    const TexDistance *distance = node;

    return distance->range > 0 ? distance->range / texel + 2.0f : 1.0f;
}

/** Register the built in node kinds of values and their math: TexConstant, TexCoords, the
 * math kinds such as TexAdd, TexNoise, TexBlur, TexDistance, TexSplit, TexCombine, TexWarp,
 * TexTransform, TexTime and TexSplat.
 *
 * @param world The world
 */
static void box_texture_nodes_register_math(
    ecs_world_t *world)
{
    box_texture_node_register(world, &(box_texture_node_desc_t){
        .component = ecs_id(TexConstant),
        .output = TexVector,
        .params = {{ "value", offsetof(TexConstant, value), 16, BOX_TEXTURE_PARAM_F32 }},
        .function = "box_tex_constant",
        .file = "etc/shaders/texture_nodes/constant.wgsl"
    });

    box_texture_node_register(world, &(box_texture_node_desc_t){
        .component = ecs_id(TexCoords),
        .output = TexVector,
        .params = {{ "scale", offsetof(TexCoords, scale), 4, BOX_TEXTURE_PARAM_F32 }},
        .function = "box_tex_coords",
        .file = "etc/shaders/texture_nodes/coords.wgsl",
        .window = box_texture_coords_window,
        .window_size = 1
    });

    box_texture_node_register(world, &(box_texture_node_desc_t){
        .component = ecs_id(TexCenter),
        .output = TexVector,
        .params = {
            { "x", offsetof(TexCenter, x), 8, BOX_TEXTURE_PARAM_F32 },
            { "z", offsetof(TexCenter, z), 8, BOX_TEXTURE_PARAM_F32 }
        },
        .function = "box_tex_center",
        .file = "etc/shaders/texture_nodes/center.wgsl",
        .window = box_texture_center_window,
        .window_size = 1
    });

    box_texture_math_register(world);
    box_texture_noise_register(world);

    box_texture_node_register(world, &(box_texture_node_desc_t){
        .component = ecs_id(TexBlur),
        .output = TexAny,
        .inputs = {
            { "input", offsetof(TexBlur, input), TexAny, "input_value",
                offsetof(TexBlur, input_value) }
        },
        .params = {{ "radius", offsetof(TexBlur, radius), 4, BOX_TEXTURE_PARAM_F32 }},
        .function = "box_tex_blur",
        .file = "etc/shaders/texture_nodes/blur.wgsl",
        .flags = BOX_TEXTURE_NODE_NEIGHBOURHOOD,
        .passes = 2,
        .reach = box_texture_blur_reach
    });

    box_texture_node_register(world, &(box_texture_node_desc_t){
        .component = ecs_id(TexDistance),
        .output = TexScalar,
        .inputs = {
            { "input", offsetof(TexDistance, input), TexScalar, "input_value",
                offsetof(TexDistance, input_value) }
        },
        .params = {{ "range", offsetof(TexDistance, range), 4, BOX_TEXTURE_PARAM_F32 }},
        .function = "box_tex_distance",
        .file = "etc/shaders/texture_nodes/distance.wgsl",
        .flags = BOX_TEXTURE_NODE_NEIGHBOURHOOD,
        .passes = BOX_TEX_DISTANCE_PASSES,
        .reach = box_texture_distance_reach
    });

    box_texture_node_register(world, &(box_texture_node_desc_t){
        .component = ecs_id(TexSplit),
        .output = TexScalar,
        .inputs = {
            { "input", offsetof(TexSplit, input), TexVector, "value", offsetof(TexSplit, value) }
        },
        .params = {{ "channel", offsetof(TexSplit, channel), 4, BOX_TEXTURE_PARAM_I32 }},
        .function = "box_tex_split",
        .file = "etc/shaders/texture_nodes/split.wgsl"
    });

    box_texture_node_register(world, &(box_texture_node_desc_t){
        .component = ecs_id(TexCombine),
        .output = TexVector,
        .inputs = {
            { "r", offsetof(TexCombine, r), TexScalar, "r_value", offsetof(TexCombine, r_value) },
            { "g", offsetof(TexCombine, g), TexScalar, "g_value", offsetof(TexCombine, g_value) },
            { "b", offsetof(TexCombine, b), TexScalar, "b_value", offsetof(TexCombine, b_value) },
            { "a", offsetof(TexCombine, a), TexScalar, "a_value", offsetof(TexCombine, a_value) }
        },
        .function = "box_tex_combine",
        .file = "etc/shaders/texture_nodes/combine.wgsl"
    });

    box_texture_node_register(world, &(box_texture_node_desc_t){
        .component = ecs_id(TexWarp),
        .output = TexVector,
        .inputs = {
            { "coords", offsetof(TexWarp, coords), TexVector, NULL, 0, true },
            { "offset", offsetof(TexWarp, offset), TexVector, "offset_value",
                offsetof(TexWarp, offset_value) },
            { "amount", offsetof(TexWarp, amount), TexScalar, "amount_value",
                offsetof(TexWarp, amount_value) }
        },
        .function = "box_tex_warp",
        .file = "etc/shaders/texture_nodes/warp.wgsl"
    });

    box_texture_node_register(world, &(box_texture_node_desc_t){
        .component = ecs_id(TexTransform),
        .output = TexVector,
        .inputs = {
            { "coords", offsetof(TexTransform, coords), TexVector, NULL, 0, true },
            { "angle", offsetof(TexTransform, angle), TexScalar, "angle_value",
                offsetof(TexTransform, angle_value) }
        },
        .params = {
            { "axis", offsetof(TexTransform, axis), 12, BOX_TEXTURE_PARAM_F32 },
            { "translate", offsetof(TexTransform, translate), 12, BOX_TEXTURE_PARAM_F32 },
            { "scale", offsetof(TexTransform, scale), 12, BOX_TEXTURE_PARAM_F32 }
        },
        .function = "box_tex_transform",
        .file = "etc/shaders/texture_nodes/transform.wgsl",
        .window = box_texture_transform_window,
        .window_size = 1
    });

    box_texture_node_register(world, &(box_texture_node_desc_t){
        .component = ecs_id(TexTime),
        .output = TexScalar,
        .params = {
            { "scale", offsetof(TexTime, scale), 4, BOX_TEXTURE_PARAM_F32 },
            { "offset", offsetof(TexTime, offset), 4, BOX_TEXTURE_PARAM_F32 }
        },
        .function = "box_tex_time",
        .file = "etc/shaders/texture_nodes/time.wgsl",
        .flags = BOX_TEXTURE_NODE_ANIMATED | BOX_TEXTURE_NODE_TIME_SCALE
    });

    box_texture_node_register(world, &(box_texture_node_desc_t){
        .component = ecs_id(TexSplat),
        .output = TexVector,
        .inputs = {
            { "in", offsetof(TexSplat, in), TexScalar, "in_value", offsetof(TexSplat, in_value) }
        },
        .function = "box_tex_splat",
        .file = "etc/shaders/texture_nodes/splat.wgsl"
    });
}

/** Register the built in node kinds of lookups, patterns and textures: TexRamp, TexCurve,
 * TexBlocks, TexCells, TexRipples, TexImage and TexLut.
 *
 * @param world The world
 */
static void box_texture_nodes_register_lookups(
    ecs_world_t *world)
{
    box_texture_node_register(world, &(box_texture_node_desc_t){
        .component = ecs_id(TexRamp),
        .output = TexVector,
        .inputs = {
            { "input", offsetof(TexRamp, input), TexScalar, "input_value",
                offsetof(TexRamp, input_value) }
        },
        .array = { "keys", offsetof(TexRamp, keys), ECS_SIZEOF(TextureGenKey),
            BOX_TEXTURE_RAMP_KEYS, box_texture_ramp_pack },
        .function = "box_tex_ramp",
        .file = "etc/shaders/texture_nodes/ramp.wgsl"
    });

    box_texture_node_register(world, &(box_texture_node_desc_t){
        .component = ecs_id(TexCurve),
        .output = TexScalar,
        .inputs = {
            { "input", offsetof(TexCurve, input), TexScalar, "input_value",
                offsetof(TexCurve, input_value) }
        },
        .array = { "curve.keys", offsetof(TexCurve, curve.keys), ECS_SIZEOF(CurveKey),
            BOX_TEXTURE_CURVE_KEYS, box_texture_curve_pack },
        .function = "box_tex_curve",
        .file = "etc/shaders/texture_nodes/curve.wgsl"
    });

    box_texture_node_register(world, &(box_texture_node_desc_t){
        .component = ecs_id(TexBlocks),
        .output = TexVector,
        .inputs = {{ "coords", offsetof(TexBlocks, coords), TexVector, NULL, 0, true }},
        .params = {
            { "courses", offsetof(TexBlocks, courses), 4, BOX_TEXTURE_PARAM_I32 },
            { "per_course", offsetof(TexBlocks, per_course), 4, BOX_TEXTURE_PARAM_I32 },
            { "tones", offsetof(TexBlocks, tones), 4, BOX_TEXTURE_PARAM_I32 },
            { "tone_order", offsetof(TexBlocks, tone_order), 4, BOX_TEXTURE_PARAM_I32 },
            { "gap", offsetof(TexBlocks, gap), 4, BOX_TEXTURE_PARAM_F32 },
            { "jitter", offsetof(TexBlocks, jitter), 4, BOX_TEXTURE_PARAM_F32 },
            { "stagger", offsetof(TexBlocks, stagger), 4, BOX_TEXTURE_PARAM_F32 },
            { "softness", offsetof(TexBlocks, softness), 4, BOX_TEXTURE_PARAM_F32 },
            { "seed", offsetof(TexBlocks, seed), 4, BOX_TEXTURE_PARAM_I32 },
            { "layer_seed", offsetof(TexBlocks, layer_seed), 4, BOX_TEXTURE_PARAM_I32 }
        },
        .function = "box_tex_blocks",
        .file = "etc/shaders/texture_nodes/blocks.wgsl",
        .flags = BOX_TEXTURE_NODE_PLANE
    });

    box_texture_node_register(world, &(box_texture_node_desc_t){
        .component = ecs_id(TexCells),
        .output = TexVector,
        .inputs = {
            { "coords", offsetof(TexCells, coords), TexVector, NULL, 0, true },
            { "evolve", offsetof(TexCells, evolve), TexScalar, "evolve_value",
                offsetof(TexCells, evolve_value) }
        },
        .params = {
            { "count", offsetof(TexCells, count), 4, BOX_TEXTURE_PARAM_I32 },
            { "jitter", offsetof(TexCells, jitter), 4, BOX_TEXTURE_PARAM_F32 },
            { "seed", offsetof(TexCells, seed), 4, BOX_TEXTURE_PARAM_I32 },
            { "distance", offsetof(TexCells, distance), 4, BOX_TEXTURE_PARAM_I32 },
            { "edge", offsetof(TexCells, edge), 4, BOX_TEXTURE_PARAM_F32 }
        },
        .function = "box_tex_cells",
        .file = "etc/shaders/texture_nodes/cells.wgsl",
        .window = box_texture_cells_window,
        .window_size = 2
    });

    box_texture_node_register(world, &(box_texture_node_desc_t){
        .component = ecs_id(TexRipples),
        .output = TexScalar,
        .inputs = {
            { "coords", offsetof(TexRipples, coords), TexVector, NULL, 0, true },
            { "time", offsetof(TexRipples, time), TexScalar, "time_value",
                offsetof(TexRipples, time_value) },
            { "density", offsetof(TexRipples, density), TexScalar, "density_value",
                offsetof(TexRipples, density_value) }
        },
        .params = {
            { "count", offsetof(TexRipples, count), 4, BOX_TEXTURE_PARAM_I32 },
            { "speed", offsetof(TexRipples, speed), 4, BOX_TEXTURE_PARAM_F32 },
            { "lifetime", offsetof(TexRipples, lifetime), 4, BOX_TEXTURE_PARAM_F32 },
            { "width", offsetof(TexRipples, width), 4, BOX_TEXTURE_PARAM_F32 },
            { "seed", offsetof(TexRipples, seed), 4, BOX_TEXTURE_PARAM_I32 }
        },
        .function = "box_tex_ripples",
        .file = "etc/shaders/texture_nodes/ripples.wgsl",
        .flags = BOX_TEXTURE_NODE_PLANE
    });

    box_texture_node_register(world, &(box_texture_node_desc_t){
        .component = ecs_id(TexImage),
        .output = TexVector,
        .inputs = {{ "coords", offsetof(TexImage, coords), TexVector, NULL, 0, true }},
        .params = {{ "address", offsetof(TexImage, address), 4, BOX_TEXTURE_PARAM_I32 }},
        .function = "box_tex_image",
        .file = "etc/shaders/texture_nodes/image.wgsl",
        .texture = "texture",
        .texture_offset = offsetof(TexImage, texture),
        .linear = "linear",
        .linear_offset = offsetof(TexImage, linear)
    });

    box_texture_node_register(world, &(box_texture_node_desc_t){
        .component = ecs_id(TexLut),
        .output = TexVector,
        .inputs = {
            { "u", offsetof(TexLut, u), TexScalar, "u_value", offsetof(TexLut, u_value) },
            { "v", offsetof(TexLut, v), TexScalar, "v_value", offsetof(TexLut, v_value) }
        },
        .function = "box_tex_lut",
        .file = "etc/shaders/texture_nodes/lut.wgsl",
        .texture = "texture",
        .texture_offset = offsetof(TexLut, texture),
        .linear = "linear",
        .linear_offset = offsetof(TexLut, linear)
    });
}

/** Register the built in node kinds of the differences of a height: TexNormal, TexSlope and
 * TexGradient, and TexFlow that follows such a field.
 *
 * @param world The world
 */
static void box_texture_nodes_register_relief(
    ecs_world_t *world)
{
    box_texture_node_register(world, &(box_texture_node_desc_t){
        .component = ecs_id(TexNormal),
        .output = TexVector,
        .inputs = {
            { "height", offsetof(TexNormal, height), TexScalar, "height_value",
                offsetof(TexNormal, height_value) }
        },
        .params = {{ "strength", offsetof(TexNormal, strength), 4, BOX_TEXTURE_PARAM_F32 }},
        .function = "box_tex_normal",
        .file = "etc/shaders/texture_nodes/normal.wgsl",
        .flags = BOX_TEXTURE_NODE_NEIGHBOURHOOD
    });

    box_texture_node_register(world, &(box_texture_node_desc_t){
        .component = ecs_id(TexSlope),
        .output = TexScalar,
        .inputs = {
            { "height", offsetof(TexSlope, height), TexScalar, "height_value",
                offsetof(TexSlope, height_value) }
        },
        .params = {{ "strength", offsetof(TexSlope, strength), 4, BOX_TEXTURE_PARAM_F32 }},
        .function = "box_tex_slope",
        .file = "etc/shaders/texture_nodes/slope.wgsl",
        .flags = BOX_TEXTURE_NODE_NEIGHBOURHOOD
    });

    box_texture_node_register(world, &(box_texture_node_desc_t){
        .component = ecs_id(TexGradient),
        .output = TexVector,
        .inputs = {
            { "height", offsetof(TexGradient, height), TexScalar, "height_value",
                offsetof(TexGradient, height_value) }
        },
        .params = {{ "strength", offsetof(TexGradient, strength), 4, BOX_TEXTURE_PARAM_F32 }},
        .function = "box_tex_gradient",
        .file = "etc/shaders/texture_nodes/gradient.wgsl",
        .flags = BOX_TEXTURE_NODE_NEIGHBOURHOOD
    });

    box_texture_flow_register(world);
    box_texture_erosion_register(world);
    box_texture_ground_register(world);
    box_texture_stone_register(world);
}

void box_texture_nodes_register(
    ecs_world_t *world)
{
    box_texture_nodes_register_math(world);
    box_texture_nodes_register_lookups(world);
    box_texture_nodes_register_relief(world);
    box_texture_cpu_register(box_textures_get(world));
    box_texture_gen_kinds_register(world);
}
