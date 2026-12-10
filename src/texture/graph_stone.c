/**
 * @file texture/graph_stone.c
 * @brief The TexRubble, TexHash and TexCurvature node kinds of texture graphs and their CPU
 * functions, which give what their WGSL gives in double precision.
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

/** Scramble the bits of a value (lowbias32).
 *
 * @param x The value
 * @return The scrambled value
 */
static uint32_t box_tex_stone_mix(
    uint32_t x)
{
    x ^= x >> 16;
    x *= 0x7feb352dU;
    x ^= x >> 15;
    x *= 0x846ca68bU;
    x ^= x >> 16;

    return x;
}

/** Hash a word into a hash.
 *
 * @param h The hash
 * @param v The word
 * @return The new hash
 */
static uint32_t box_tex_stone_hash(
    uint32_t h,
    uint32_t v)
{
    return box_tex_stone_mix(h ^ box_tex_stone_mix(v + 0x9e3779b9U));
}

/** Get a uniform random number in 0..1 of a hash, exact in f32.
 *
 * @param h The hash
 * @return The number
 */
static double box_tex_stone_unit(
    uint32_t h)
{
    return (double)(h >> 8) / 16777216.0;
}

/** Read a 32 bit word of the parameters of a node.
 *
 * @param node The node
 * @param offset Byte offset of the word
 * @return The word
 */
static uint32_t box_tex_stone_word(
    const box_texture_cpu_node_t *node,
    int32_t offset)
{
    uint32_t word;
    ecs_os_memcpy(&word, node->params + offset, ECS_SIZEOF(uint32_t));

    return word;
}

/** Read an f32 of the parameters of a node.
 *
 * @param node The node
 * @param offset Byte offset of the f32
 * @return The value
 */
static double box_tex_stone_float(
    const box_texture_cpu_node_t *node,
    int32_t offset)
{
    float value;
    ecs_os_memcpy(&value, node->params + offset, ECS_SIZEOF(float));

    return value;
}

/** Clamp a value.
 *
 * @param v The value
 * @param lo Lower bound
 * @param hi Upper bound
 * @return The clamped value
 */
static double box_tex_stone_clamp(
    double v,
    double lo,
    double hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

/** Clamp an integer.
 *
 * @param v The integer
 * @param lo Lower bound
 * @param hi Upper bound
 * @return The clamped integer
 */
static int32_t box_tex_stone_clampi(
    int32_t v,
    int32_t lo,
    int32_t hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

/** Get the relative height of a course of a TexRubble.
 *
 * @param seed Seed of the courses
 * @param c The course
 * @param variation Its course_variation, clamped
 * @return The height before the heights are normalized
 */
static double box_tex_rubble_weight(
    uint32_t seed,
    int32_t c,
    double variation)
{
    uint32_t hc = box_tex_stone_hash(seed, (uint32_t)c);
    double w = 1.0 + variation * (2.0 * box_tex_stone_unit(box_tex_stone_hash(hc, 0)) - 1.0);

    return w > 0.05 ? w : 0.05;
}

/** Wrap the index of a cut into its course.
 *
 * @param j The index
 * @param n Cuts along the course
 * @return The index modulo n, not negative
 */
static uint32_t box_tex_rubble_wrap(
    int32_t j,
    int32_t n)
{
    return (uint32_t)(((j % n) + n) % n);
}

/** Get the position of a cut along a course, in stones from the shift of the course.
 *
 * @param hcut Hash of the cuts of the course
 * @param j The index of the cut, not wrapped
 * @param n Cuts along the course
 * @param variation Its length_variation, clamped
 * @return The position
 */
static double box_tex_rubble_cut(
    uint32_t hcut,
    int32_t j,
    int32_t n,
    double variation)
{
    double r = box_tex_stone_unit(box_tex_stone_hash(hcut, box_tex_rubble_wrap(j, n)));

    return (double)j + 0.45 * variation * (2.0 * r - 1.0);
}

/** Get whether a cut of a course is left out, merging its stones.
 *
 * @param hmerge Hash of the merges of the course
 * @param j The index of the cut, not wrapped
 * @param n Cuts along the course
 * @param merge Its merge, clamped
 * @return Whether the cut is left out
 */
static bool box_tex_rubble_open(
    uint32_t hmerge,
    int32_t j,
    int32_t n,
    double merge)
{
    return box_tex_stone_unit(box_tex_stone_hash(hmerge, box_tex_rubble_wrap(j, n))) < merge;
}

/** Evaluate a TexRubble node as rubble.wgsl does.
 *
 * @param node The node
 * @return NULL
 */
static char* box_texture_rubble_cpu(
    const box_texture_cpu_node_t *node)
{
    int32_t width = node->width, height = node->height, count = width * height, i, c;
    int32_t courses = box_tex_stone_clampi((int32_t)box_tex_stone_word(node, 0), 1,
        BOX_TEX_RUBBLE_MAX);
    int32_t n = box_tex_stone_clampi((int32_t)box_tex_stone_word(node, 4), 1,
        BOX_TEX_RUBBLE_MAX);
    uint32_t seed = box_tex_stone_hash(0x5bd1e995U, box_tex_stone_word(node, 8));
    bool local = (int32_t)box_tex_stone_word(node, 12) == 1;
    double course_variation = box_tex_stone_clamp(box_tex_stone_float(node, 16), 0, 1);
    double length_variation = box_tex_stone_clamp(box_tex_stone_float(node, 20), 0, 1);
    double split = box_tex_stone_clamp(box_tex_stone_float(node, 24), 0, 1);
    double merge = box_tex_stone_clamp(box_tex_stone_float(node, 28), 0, 1);
    double gap = box_tex_stone_float(node, 32);
    double radius = box_tex_stone_float(node, 36);
    double aspect = (double)height / (double)width;
    uint32_t course_seed = box_tex_stone_hash(seed, 1);
    uint32_t id_seed = box_tex_stone_hash(seed, 2);
    uint32_t random_seed = box_tex_stone_hash(seed, 3);
    double total = 0;
    gap = gap > 0 ? gap : 0;
    radius = radius > 0 ? radius : 0;
    for (c = 0; c < courses; c ++) {
        total += box_tex_rubble_weight(course_seed, c, course_variation);
    }

    for (i = 0; i < count; i ++) {
        double u, v;
        if (node->inputs[0]) {
            u = box_texture_cpu_input(node, 0, i, 0);
            v = box_texture_cpu_input(node, 0, i, 1);
        } else {
            u = ((double)(i % width) + 0.5) / width;
            v = ((double)(i / width) + 0.5) / height;
        }

        u -= floor(u);
        v -= floor(v);
        double goal = v * total, acc = 0, w = 0;
        int32_t k = courses - 1;
        for (c = 0; c < courses; c ++) {
            w = box_tex_rubble_weight(course_seed, c, course_variation);
            if (goal < acc + w || c == courses - 1) {
                k = c;
                break;
            }

            acc += w;
        }

        double y0 = acc / total, y1 = (acc + w) / total;
        uint32_t hc = box_tex_stone_hash(course_seed, (uint32_t)k);
        double shift = box_tex_stone_unit(box_tex_stone_hash(hc, 1));
        uint32_t hcut = box_tex_stone_hash(hc, 2);
        uint32_t hmerge = box_tex_stone_hash(hc, 3);
        double s = (u - shift - floor(u - shift)) * n;
        int32_t j = (int32_t)floor(s), a, b, t;
        j = j < n - 1 ? j : n - 1;
        a = j;
        if (s < box_tex_rubble_cut(hcut, j, n, length_variation)) {
            a = j - 1;
        } else if (s >= box_tex_rubble_cut(hcut, j + 1, n, length_variation)) {
            a = j + 1;
        }

        b = a + 1;
        bool ring = true;
        for (t = 0; t < n; t ++) {
            if (!box_tex_rubble_open(hmerge, a, n, merge)) {
                ring = false;
                break;
            }

            a --;
        }

        uint32_t key = (uint32_t)n;
        double x0 = 0, x1 = n;
        if (!ring) {
            for (t = 0; t < n; t ++) {
                if (!box_tex_rubble_open(hmerge, b, n, merge)) {
                    break;
                }

                b ++;
            }

            key = box_tex_rubble_wrap(a, n);
            x0 = box_tex_rubble_cut(hcut, a, n, length_variation);
            x1 = box_tex_rubble_cut(hcut, b, n, length_variation);
        }

        uint32_t hstone = box_tex_stone_hash(box_tex_stone_hash(hc, 4), key);
        uint32_t part = 0;
        if (box_tex_stone_unit(box_tex_stone_hash(hstone, 0)) < split) {
            double at = 0.35 + 0.3 * box_tex_stone_unit(box_tex_stone_hash(hstone, 1));
            double mid = y0 + at * (y1 - y0);
            bool lower = v >= mid;
            part = lower ? 3 : 1;
            if (lower) {
                y0 = mid;
            } else {
                y1 = mid;
            }

            uint32_t hpart = box_tex_stone_hash(hstone, 2 + part);
            if (!ring && box_tex_stone_unit(box_tex_stone_hash(hpart, 0)) < split) {
                double f = 0.3 + 0.4 * box_tex_stone_unit(box_tex_stone_hash(hpart, 1));
                double cut = x0 + f * (x1 - x0);
                if (s >= cut) {
                    x0 = cut;
                    part ++;
                } else {
                    x1 = cut;
                }
            }
        }

        double *out = &node->out[i * 4];
        double left = (x0 - s) / n, right = (x1 - s) / n;
        double top = (y0 - v) * aspect, bottom = (y1 - v) * aspect;
        if (local) {
            double size = right - left - gap;
            double tall = bottom - top - gap;
            out[0] = (s - x0) / (x1 - x0);
            out[1] = (v - y0) / (y1 - y0);
            out[2] = ring ? 1.0 : (size > 0 ? size : 0);
            out[3] = tall > 0 ? tall : 0;
            continue;
        }

        uint32_t hid = box_tex_stone_hash(box_tex_stone_hash(id_seed, (uint32_t)k), key);
        uint32_t hrandom = box_tex_stone_hash(box_tex_stone_hash(random_seed, (uint32_t)k), key);
        double ex = 0.5 * (right - left) - 0.5 * gap;
        double ey = 0.5 * (bottom - top) - 0.5 * gap;
        double qx = -0.5 * (left + right), qy = -0.5 * (top + bottom);
        ex = ex > 0 ? ex : 0;
        ey = ey > 0 ? ey : 0;
        if (ring) {
            ex = 1e6;
            qx = 0;
        }

        double r = radius < ex ? radius : ex;
        r = r < ey ? r : ey;
        double dx = (qx < 0 ? -qx : qx) - (ex - r);
        double dy = (qy < 0 ? -qy : qy) - (ey - r);
        double ox = dx > 0 ? dx : 0, oy = dy > 0 ? dy : 0;
        double inner = dx > dy ? dx : dy;
        double sd = sqrt(ox * ox + oy * oy) + (inner < 0 ? inner : 0) - r;
        out[0] = -sd;
        out[1] = box_tex_stone_unit(box_tex_stone_hash(hid, part));
        out[2] = box_tex_stone_clamp(0.5 - sd * width, 0, 1);
        out[3] = box_tex_stone_unit(box_tex_stone_hash(hrandom, part));
    }

    return NULL;
}

/** Get the bits of a value as an f32, 0 for both zeros.
 *
 * @param value The value
 * @return The bits
 */
static uint32_t box_tex_hash_bits(
    double value)
{
    float f = (float)value;
    uint32_t bits = 0;
    if (f != 0) {
        ecs_os_memcpy(&bits, &f, ECS_SIZEOF(uint32_t));
    }

    return bits;
}

/** Evaluate a TexHash node as hash.wgsl does.
 *
 * @param node The node
 * @return NULL
 */
static char* box_texture_hash_cpu(
    const box_texture_cpu_node_t *node)
{
    int32_t count = node->width * node->height, i, c;
    int32_t channels = node->inputs[0] && node->channels[0] == 1 ? 1 : 4;
    uint32_t seed = box_tex_stone_hash(0x68617368U, box_tex_stone_word(node, 0));
    for (i = 0; i < count; i ++) {
        uint32_t h = seed;
        for (c = 0; c < channels; c ++) {
            h = box_tex_stone_hash(h, box_tex_hash_bits(box_texture_cpu_input(node, 0, i, c)));
        }

        for (c = 0; c < 4; c ++) {
            node->out[i * 4 + c] = box_tex_stone_unit(box_tex_stone_hash(h, (uint32_t)c));
        }
    }

    return NULL;
}

/** Read the height of a TexCurvature bilinearly at an offset from a texel, wrapped.
 *
 * @param node The node
 * @param x Column of the texel
 * @param y Row of the texel
 * @param ox Offset along x in texels
 * @param oy Offset along y in texels
 * @return The height
 */
static double box_tex_curvature_tap(
    const box_texture_cpu_node_t *node,
    int32_t x,
    int32_t y,
    double ox,
    double oy)
{
    int32_t width = node->width, height = node->height;
    double px = (double)x + ox, py = (double)y + oy;
    double bx = floor(px), by = floor(py);
    double fx = px - bx, fy = py - by;
    int32_t x0 = (((int32_t)bx % width) + width) % width;
    int32_t y0 = (((int32_t)by % height) + height) % height;
    int32_t x1 = (x0 + 1) % width, y1 = (y0 + 1) % height;
    double a = box_texture_cpu_input(node, 0, y0 * width + x0, 0);
    double b = box_texture_cpu_input(node, 0, y0 * width + x1, 0);
    double c = box_texture_cpu_input(node, 0, y1 * width + x0, 0);
    double d = box_texture_cpu_input(node, 0, y1 * width + x1, 0);
    double top = a * (1.0 - fx) + b * fx;
    double bottom = c * (1.0 - fx) + d * fx;

    return top * (1.0 - fy) + bottom * fy;
}

/** Evaluate a TexCurvature node on the plane as curvature.wgsl does.
 *
 * @param node The node
 * @return NULL
 */
static char* box_texture_curvature_cpu(
    const box_texture_cpu_node_t *node)
{
    int32_t width = node->width, height = node->height, x, y;
    double strength = box_tex_stone_float(node, 0);
    double unit = (double)width / 512.0;
    double r = box_tex_stone_float(node, 4) * unit;
    r = r > 1.0 ? r : 1.0;
    double e = r * 0.70710678118654752;
    for (y = 0; y < height; y ++) {
        for (x = 0; x < width; x ++) {
            double c = 0;
            if (node->inputs[0]) {
                double h = box_texture_cpu_input(node, 0, y * width + x, 0);
                double sum = box_tex_curvature_tap(node, x, y, r, 0);
                sum += box_tex_curvature_tap(node, x, y, -r, 0);
                sum += box_tex_curvature_tap(node, x, y, 0, r);
                sum += box_tex_curvature_tap(node, x, y, 0, -r);
                sum += box_tex_curvature_tap(node, x, y, e, e);
                sum += box_tex_curvature_tap(node, x, y, -e, e);
                sum += box_tex_curvature_tap(node, x, y, e, -e);
                sum += box_tex_curvature_tap(node, x, y, -e, -e);
                c = 4.0 * (sum / 8.0 - h) * (unit / r) * (unit / r) * strength;
            }

            double *out = &node->out[(y * width + x) * 4];
            out[0] = box_tex_stone_clamp(-c, 0, 1);
            out[1] = box_tex_stone_clamp(c, 0, 1);
            out[2] = 0.5 + 0.5 * box_tex_stone_clamp(c, -1, 1);
            out[3] = 1.0;
        }
    }

    return NULL;
}

/** Get the reach of a TexCurvature node on DomainWorld: its radius in meters, at least a
 * texel, and a texel the taps read between.
 *
 * @param node The TexCurvature
 * @param texel Meters between neighbouring texels
 * @return Texels
 */
static float box_texture_curvature_reach(
    const void *node,
    float texel)
{
    const TexCurvature *curvature = node;
    float r = curvature->radius / texel;

    return (r > 1.0f ? r : 1.0f) + 1.0f;
}

void box_texture_stone_register(
    ecs_world_t *world)
{
    box_texture_node_register(world, &(box_texture_node_desc_t){
        .component = ecs_id(TexRubble),
        .output = TexVector,
        .inputs = {{ "coords", offsetof(TexRubble, coords), TexVector, NULL, 0, true }},
        .params = {
            { "courses", offsetof(TexRubble, courses), 4, BOX_TEXTURE_PARAM_I32 },
            { "per_course", offsetof(TexRubble, per_course), 4, BOX_TEXTURE_PARAM_I32 },
            { "seed", offsetof(TexRubble, seed), 4, BOX_TEXTURE_PARAM_I32 },
            { "output", offsetof(TexRubble, output), 4, BOX_TEXTURE_PARAM_I32 },
            { "course_variation", offsetof(TexRubble, course_variation), 4,
                BOX_TEXTURE_PARAM_F32 },
            { "length_variation", offsetof(TexRubble, length_variation), 4,
                BOX_TEXTURE_PARAM_F32 },
            { "split", offsetof(TexRubble, split), 4, BOX_TEXTURE_PARAM_F32 },
            { "merge", offsetof(TexRubble, merge), 4, BOX_TEXTURE_PARAM_F32 },
            { "gap", offsetof(TexRubble, gap), 4, BOX_TEXTURE_PARAM_F32 },
            { "radius", offsetof(TexRubble, radius), 4, BOX_TEXTURE_PARAM_F32 }
        },
        .function = "box_tex_rubble",
        .file = "etc/shaders/texture_nodes/rubble.wgsl",
        .flags = BOX_TEXTURE_NODE_PLANE
    });

    box_texture_node_register(world, &(box_texture_node_desc_t){
        .component = ecs_id(TexHash),
        .output = TexVector,
        .inputs = {
            { "input", offsetof(TexHash, input), TexAny, "input_value",
                offsetof(TexHash, input_value) }
        },
        .params = {{ "seed", offsetof(TexHash, seed), 4, BOX_TEXTURE_PARAM_I32 }},
        .function = "box_tex_hash",
        .file = "etc/shaders/texture_nodes/hash.wgsl"
    });

    box_texture_node_register(world, &(box_texture_node_desc_t){
        .component = ecs_id(TexCurvature),
        .output = TexVector,
        .inputs = {
            { "height", offsetof(TexCurvature, height), TexScalar, "height_value",
                offsetof(TexCurvature, height_value) }
        },
        .params = {
            { "strength", offsetof(TexCurvature, strength), 4, BOX_TEXTURE_PARAM_F32 },
            { "radius", offsetof(TexCurvature, radius), 4, BOX_TEXTURE_PARAM_F32 }
        },
        .function = "box_tex_curvature",
        .file = "etc/shaders/texture_nodes/curvature.wgsl",
        .flags = BOX_TEXTURE_NODE_NEIGHBOURHOOD,
        .reach = box_texture_curvature_reach
    });

    box_texture_node_kind_t *kind;
    box_textures_t *t = box_textures_get(world);
    if ((kind = box_graph_kind_of(&t->node_kinds, ecs_id(TexRubble)))) {
        kind->cpu = box_texture_rubble_cpu;
    }

    if ((kind = box_graph_kind_of(&t->node_kinds, ecs_id(TexHash)))) {
        kind->cpu = box_texture_hash_cpu;
    }

    if ((kind = box_graph_kind_of(&t->node_kinds, ecs_id(TexCurvature)))) {
        kind->cpu = box_texture_curvature_cpu;
    }
}
