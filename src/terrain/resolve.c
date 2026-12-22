/**
 * @file terrain/resolve.c
 * @brief The resolve of the biome of a Terrain on the CPU, the reference of the passes the GPU
 * runs per tile (etc/shaders/terrain_resolve.wgsl): the stack of the rule images, the vertex
 * pins, the four ids of each cell and the weights that are continuous across every cell edge.
 */

#include "terrain.h"
#include <math.h>

/** The geometry of the window of a resolve and the palettes of its cells */
typedef struct box_terrain_window_geo_t {
    int32_t cells, materials; /**< Cells along an edge of the tile */
    int32_t cell;           /**< Intervals along an edge of a cell */
    int32_t texels;         /**< Texels along an edge of the window */
    int32_t origin;         /**< Texel of the first corner of the tile */
    const uint8_t *raw;     /**< BOX_TERRAIN_MATERIALS bytes per texel */
    uint8_t *pins;          /**< Pin of each corner from -1 to cells + 1, cells + 3 a row */
    uint8_t *ids;           /**< Ids of each cell from -1 to cells, cells + 2 a row */
} box_terrain_window_geo_t;

int32_t box_terrain_cell_intervals(
    int32_t resolution)
{
    int32_t half = (resolution - 1) / 2, result = 8;
    while (result > 1 && (half <= 0 || half % result)) {
        result /= 2;
    }

    return result;
}

int32_t box_terrain_resolve_texels(
    int32_t cells,
    int32_t cell)
{
    return cells * cell + 2 * (cell + 1) + 1;
}

/** Apply one operation to a terrain material weight vector.
 *
 * @param w Material weights to update
 * @param op Encoded stack operation
 * @param value Component value
 * @param materials Number of material lanes
 */
static void box_terrain_stack_op(
    float *w,
    uint32_t op,
    float value,
    int32_t materials)
{
    uint32_t slice = (op >> BOX_TERRAIN_OP_SLICE) & 0xFFu;
    uint32_t blend = (op >> BOX_TERRAIN_OP_BLEND) & 0xFu;
    int32_t m;
    if (slice >= (uint32_t)materials) {
        goto done;
    }

    if (blend == BlendAdd) {
        w[slice] += value;
    } else if (blend == BlendMultiply) {
        w[slice] *= value;
    } else if (blend == BlendMax) {
        w[slice] = w[slice] > value ? w[slice] : value;
    } else {
        for (m = 0; m < materials; m ++) {
            w[m] *= 1.0f - value;
        }

        w[slice] += value;
    }

done:
    return;
}

/** Normalize material weights or assign the fallback material.
 *
 * @param w Material weights to update
 * @param fallback Default material index
 * @param materials Number of material lanes
 */
static void box_terrain_stack_normalize(
    float *w,
    uint32_t fallback,
    int32_t materials)
{
    float sum = 0.0f;
    int32_t m;
    for (m = 0; m < materials; m ++) {
        sum += w[m];
    }

    for (m = 0; m < materials; m ++) {
        w[m] = sum > 1e-6f ? w[m] / sum : (uint32_t)m == fallback ? 1.0f : 0.0f;
    }
}

/** Blend the current material weights with a masked layer.
 *
 * @param w Material weights to update
 * @param a Material weights of the incoming layer
 * @param op Encoded stack operation
 * @param c Coverage of the incoming layer
 * @param keep Mask of materials to retain
 * @param fallback Default material index
 * @param materials Number of material lanes
 */
static void box_terrain_stack_composite(
    float *w,
    float *a,
    uint32_t op,
    float c,
    const uint32_t *keep,
    uint32_t fallback,
    int32_t materials)
{
    uint32_t first = (op >> BOX_TERRAIN_OP_SLICE) & 0xFFu;
    uint32_t mode = (op >> BOX_TERRAIN_OP_BLEND) & 0xFu;
    float sum = 0.0f, rest = 0.0f;
    int32_t m;
    box_terrain_stack_normalize(w, fallback, materials);
    for (m = 0; m < materials; m ++) {
        sum += a[m];
    }

    for (m = 0; sum > 1.0f && m < materials; m ++) {
        a[m] /= sum;
    }

    sum = sum > 1.0f ? 1.0f : sum;
    if (mode == AreaAdd) {
        for (m = 0; m < materials; m ++) {
            w[m] += c * a[m];
        }
    } else if (mode == AreaMultiply) {
        for (m = 0; m < materials; m ++) {
            w[m] *= 1.0f - c * a[m];
        }
    } else {
        for (m = 0; m < materials; m ++) {
            bool kept = (keep[m / 32] >> (m % 32)) & 1u;
            rest += kept ? 0.0f : w[m];
            w[m] = (1.0f - c) * w[m] + c * (a[m] + (kept ? (1.0f - sum) * w[m] : 0.0f));
        }

        w[first < (uint32_t)materials ? first : 0] += c * (1.0f - sum) * rest;
    }

    box_terrain_stack_normalize(w, fallback, materials);
    for (m = 0; m < materials; m ++) {
        a[m] = 0.0f;
    }
}

/** Store the final weights of a terrain material stack.
 *
 * @param w Material weights to update
 * @param last Whether this is the final pass
 * @param fallback Default material index
 * @param out Destination
 * @param materials Number of material lanes
 */
static void box_terrain_stack_store(
    float *w,
    bool last,
    uint32_t fallback,
    uint8_t *out,
    int32_t materials)
{
    float sum = 0.0f;
    int32_t m;
    for (m = 0; m < materials; m ++) {
        sum += w[m];
    }

    for (m = 0; m < materials; m ++) {
        float v = sum > 1e-6f ? w[m] / sum : last && (uint32_t)m == fallback ? 1.0f :
            last ? 0.0f : w[m];
        v = v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v;
        out[m] = (uint8_t)floorf(0.5f + 255.0f * v);
    }
}

/** Evaluate the terrain material stack over a window of texels.
 *
 * @param stack Material stack to evaluate
 * @param rules Sampled rule values
 * @param texels Number of texels
 * @param raw Unpacked material weights
 * @param materials Number of material lanes
 */
static void box_terrain_stack_evaluate(
    const box_terrain_stack_t *stack,
    const uint8_t *rules,
    int32_t texels,
    uint8_t *raw,
    int32_t materials)
{
    int32_t t, p, k, m, n = texels * texels;
    for (t = 0; t < n; t ++) {
        float w[BOX_TERRAIN_MATERIALS], a[BOX_TERRAIN_MATERIALS];
        ecs_os_memset_n(w, 0, float, materials);
        ecs_os_memset_n(a, 0, float, materials);
        uint8_t *out = &raw[(size_t)t * (size_t)materials];
        for (p = 0; p < stack->passes; p ++) {
            for (m = 0; p && m < materials; m ++) {
                w[m] = (float)out[m] / 255.0f;
                a[m] = 0.0f;
            }

            for (k = 0; k < stack->count; k ++) {
                uint32_t op = stack->ops[k], input = op & BOX_TERRAIN_OP_INPUT;
                uint32_t kind = (op >> BOX_TERRAIN_OP_KIND) & 0x3u;
                int32_t image = (int32_t)(input / 4u);
                if (image < stack->first[p] || image >= stack->first[p + 1]) {
                    continue;
                }

                uint8_t byte = rules[((size_t)image * (size_t)n + (size_t)t) * 4u + input % 4u];
                float value = (float)byte / 255.0f;
                if (kind == BOX_TERRAIN_OP_COMPOSITE) {
                    box_terrain_stack_composite(w, a, op, value,
                        stack->keep[(op >> BOX_TERRAIN_OP_AREA) & 0xFu], stack->fallback,
                        materials);
                } else {
                    box_terrain_stack_op(kind == BOX_TERRAIN_OP_AREA_LAYER ? a : w, op, value,
                        materials);
                }
            }

            box_terrain_stack_store(w, p == stack->passes - 1, stack->fallback, out, materials);
        }
    }
}

void box_terrain_stack_plan(
    box_terrain_stack_t *stack,
    const int32_t *units,
    int32_t count)
{
    int32_t i, pass = 0, used = 0, image = 0;
    ecs_os_memset_n(stack->first, 0, uint8_t, BOX_TERRAIN_STACK_PASSES + 1);
    for (i = 0; i < count; i ++) {
        if (used && used + units[i] > BOX_TERRAIN_STACK_IMAGES &&
            pass + 1 < BOX_TERRAIN_STACK_PASSES)
        {
            stack->first[++ pass] = (uint8_t)image;
            used = 0;
        }

        used += units[i];
        image += units[i];
    }

    stack->materials = 0;
    stack->candidates[0] = stack->candidates[1] = 0;
    ecs_os_memset(stack->lanes, 0xff, ECS_SIZEOF(stack->lanes));
    ecs_os_memset(stack->ids, 0xff, ECS_SIZEOF(stack->ids));
    for (i = -1; i < stack->count; i ++) {
        uint32_t id = i < 0 ? stack->fallback : (stack->ops[i] >> BOX_TERRAIN_OP_SLICE) & 255u;
        if (id < BOX_TERRAIN_MATERIALS) {
            stack->candidates[id / 32u] |= 1u << (id % 32u);
        }
    }

    for (i = 0; i < BOX_TERRAIN_MATERIALS; i ++) {
        if (stack->candidates[i / 32] & (1u << (i % 32))) {
            stack->lanes[i] = (uint8_t)stack->materials;
            stack->ids[stack->materials ++] = (uint8_t)i;
        }
    }

    stack->images = image;
    stack->passes = pass + 1;
    stack->first[stack->passes] = (uint8_t)image;
    stack->hash = 0;
    uint64_t h = box_hash_bytes(BOX_HASH_SEED, stack, ECS_SIZEOF(box_terrain_stack_t));
    stack->hash = (uint32_t)(h ^ (h >> 32)) | 1u;
}

void box_terrain_stack_translate(
    const box_terrain_stack_t *stack,
    uint32_t *ops,
    uint32_t keep[][2])
{
    for (int32_t i = 0; i < stack->count; i ++) {
        uint32_t op = stack->ops[i], id = (op >> BOX_TERRAIN_OP_SLICE) & 255u;
        ops[i] = (op & ~(255u << BOX_TERRAIN_OP_SLICE)) |
            ((uint32_t)stack->lanes[id] << BOX_TERRAIN_OP_SLICE);
    }

    ecs_os_memset(keep, 0, ECS_SIZEOF(stack->keep));
    for (uint32_t lane = 0; lane < stack->materials; lane ++) {
        uint32_t id = stack->ids[lane];
        for (int32_t a = 0; a < BOX_TERRAIN_TILE_AREAS; a ++) {
            uint32_t bit = (stack->keep[a][id / 32u] >> (id % 32u)) & 1u;
            keep[a][lane / 32u] |= bit << (lane % 32u);
        }
    }
}

void box_terrain_stack_run(
    const box_terrain_stack_t *stack,
    const uint8_t *rules,
    int32_t texels,
    uint8_t *raw)
{
    box_terrain_stack_evaluate(stack, rules, texels, raw, BOX_TERRAIN_MATERIALS);
}

void box_terrain_stack(
    const uint32_t *ops,
    int32_t count,
    uint32_t fallback,
    const uint8_t *rules,
    int32_t images,
    int32_t texels,
    uint8_t *raw)
{
    box_terrain_stack_t stack;
    int32_t units[BOX_TERRAIN_TILE_RULES], i;
    ecs_os_memset_t(&stack, 0, box_terrain_stack_t);
    stack.fallback = fallback;
    stack.count = count < BOX_TERRAIN_STACK_OPS ? count : BOX_TERRAIN_STACK_OPS;
    ecs_os_memcpy_n(stack.ops, ops, uint32_t, stack.count);
    images = images < BOX_TERRAIN_TILE_RULES ? images : BOX_TERRAIN_TILE_RULES;
    for (i = 0; i < images; i ++) {
        units[i] = 1;
    }

    box_terrain_stack_plan(&stack, units, images);
    box_terrain_stack_run(&stack, rules, texels, raw);
}

/** Get the bytes of the weights of a texel of a window.
 *
 * @param g The window
 * @param x Column of the texel
 * @param z Row of the texel
 * @return BOX_TERRAIN_MATERIALS bytes
 */
static const uint8_t* box_terrain_raw_at(
    const box_terrain_window_geo_t *g,
    int32_t x,
    int32_t z)
{
    return &g->raw[((size_t)z * (size_t)g->texels + (size_t)x) * (size_t)g->materials];
}

/** Find the pin of every corner of a window: the slice of the largest sum of its bytes over the
 * 3 by 3 texels around the corner, the lowest slice among equal sums.
 *
 * @param g The window, whose pins are written
 * @param fallback Slice of a corner where nothing weighs
 */
static void box_terrain_resolve_pins(
    box_terrain_window_geo_t *g,
    uint32_t fallback)
{
    int32_t corners = g->cells + 3, cx, cz, dx, dz, m;
    for (cz = 0; cz < corners; cz ++) {
        for (cx = 0; cx < corners; cx ++) {
            uint32_t sums[BOX_TERRAIN_MATERIALS] = {0}, best = 0;
            int32_t x = g->origin + (cx - 1) * g->cell, z = g->origin + (cz - 1) * g->cell;
            uint8_t pin = (uint8_t)fallback;
            for (dz = -1; dz <= 1; dz ++) {
                for (dx = -1; dx <= 1; dx ++) {
                    const uint8_t *r = box_terrain_raw_at(g, x + dx, z + dz);
                    for (m = 0; m < g->materials; m ++) {
                        sums[m] += r[m];
                    }
                }
            }

            for (m = 0; m < g->materials; m ++) {
                if (sums[m] > best) {
                    best = sums[m];
                    pin = (uint8_t)m;
                }
            }

            g->pins[cz * corners + cx] = pin;
        }
    }
}

/** Choose the four ids of a cell: the deduplicated pins of its corners, then the slices of the
 * largest sums of bytes over its texels, rising, BOX_TERRAIN_NO_ID for the slots left.
 *
 * @param g The window, with its pins
 * @param kx Column of the cell, -1 to cells
 * @param kz Row of the cell, -1 to cells
 * @param out Receives the four ids
 */
static void box_terrain_resolve_cell(
    const box_terrain_window_geo_t *g,
    int32_t kx,
    int32_t kz,
    uint8_t *out)
{
    uint32_t sums[BOX_TERRAIN_MATERIALS] = {0};
    int32_t corners = g->cells + 3, used = 0, i, j, m, x, z;
    uint8_t ids[4] = { BOX_TERRAIN_NO_ID, BOX_TERRAIN_NO_ID, BOX_TERRAIN_NO_ID,
        BOX_TERRAIN_NO_ID };
    for (i = 0; i < 4; i ++) {
        uint8_t pin = g->pins[(kz + 1 + i / 2) * corners + kx + 1 + i % 2];
        bool seen = false;
        for (j = 0; j < used; j ++) {
            seen |= ids[j] == pin;
        }

        if (!seen) {
            ids[used ++] = pin;
        }
    }

    for (z = 0; z <= g->cell; z ++) {
        for (x = 0; x <= g->cell; x ++) {
            const uint8_t *r = box_terrain_raw_at(g, g->origin + kx * g->cell + x,
                g->origin + kz * g->cell + z);
            for (m = 0; m < g->materials; m ++) {
                sums[m] += r[m];
            }
        }
    }

    for (i = 0; i < used; i ++) {
        sums[ids[i]] = 0;
    }

    while (used < 4) {
        uint32_t best = 0;
        int32_t pick = -1;
        for (m = 0; m < g->materials; m ++) {
            if (sums[m] > best) {
                best = sums[m];
                pick = m;
            }
        }

        if (pick < 0) {
            break;
        }

        sums[pick] = 0;
        ids[used ++] = (uint8_t)pick;
    }

    for (i = 1; i < 4; i ++) {
        for (j = i; j > 0 && ids[j - 1] > ids[j]; j --) {
            uint8_t swap = ids[j];
            ids[j] = ids[j - 1];
            ids[j - 1] = swap;
        }
    }

    ecs_os_memcpy_n(out, ids, uint8_t, 4);
}

/** Check whether a slice is alive at a corner: in the ids of the four cells around it.
 *
 * @param g The window, with the ids of its cells
 * @param cx Column of the corner, -1 to cells + 1, not on the outer ring
 * @param cz Row of the corner
 * @param slice The slice
 * @return Whether it is alive
 */
static bool box_terrain_resolve_alive(
    const box_terrain_window_geo_t *g,
    int32_t cx,
    int32_t cz,
    uint8_t slice)
{
    int32_t row = g->cells + 2, i, j, found = 0;
    for (i = 0; i < 4; i ++) {
        const uint8_t *ids = &g->ids[((cz + i / 2) * row + cx + i % 2) * 4];
        bool in = false;
        for (j = 0; j < 4; j ++) {
            in |= ids[j] == slice;
        }

        found += in;
    }

    return found == 4;
}

/** Compute the weights of a texel of an interior cell of a window.
 *
 * @param g The window, with its pins and the ids of its cells
 * @param kx Column of the cell, 0 to cells - 1
 * @param kz Row of the cell
 * @param x Column of the texel in the cell, 0 to cell
 * @param z Row of the texel in the cell
 * @param out Receives four weights in the order of the ids of the cell
 * @return The deficit of the texel
 */
static float box_terrain_resolve_texel(
    const box_terrain_window_geo_t *g,
    int32_t kx,
    int32_t kz,
    int32_t x,
    int32_t z,
    float *out)
{
    const uint8_t *ids = &g->ids[((kz + 1) * (g->cells + 2) + kx + 1) * 4];
    const uint8_t *raw = box_terrain_raw_at(g, g->origin + kx * g->cell + x,
        g->origin + kz * g->cell + z);
    float u = (float)x / (float)g->cell, v = (float)z / (float)g->cell;
    float b[4] = { (1.0f - u) * (1.0f - v), u * (1.0f - v), (1.0f - u) * v, u * v };
    float kept[4] = {0}, share[4] = {0}, deficit = 1.0f;
    int32_t corners = g->cells + 3, q, c;
    for (q = 0; q < 4; q ++) {
        float support = 0.0f;
        for (c = 0; ids[q] != BOX_TERRAIN_NO_ID && c < 4; c ++) {
            int32_t cx = kx + c % 2, cz = kz + c / 2;
            support += box_terrain_resolve_alive(g, cx, cz, ids[q]) ? b[c] : 0.0f;
            share[q] += g->pins[(cz + 1) * corners + cx + 1] == ids[q] ? b[c] : 0.0f;
        }

        kept[q] = ids[q] != BOX_TERRAIN_NO_ID ? (float)raw[ids[q]] / 255.0f * support : 0.0f;
        deficit -= kept[q];
    }

    for (q = 0; q < 4; q ++) {
        out[q] = kept[q] + deficit * share[q];
    }

    return deficit;
}

/** Compact raw material weights into the terrain control representation.
 *
 * @param raw Unpacked material weights
 * @param fallback Default material index
 * @param materials Number of material lanes
 * @param out Destination
 */
static void box_terrain_control_evaluate(
    const uint8_t *raw,
    uint32_t fallback,
    int32_t materials,
    box_terrain_control_t *out)
{
    int32_t n = out->cells, side = out->cell + 1, kx, kz, x, z, row = n + 2;
    box_terrain_window_geo_t g = {
        .cells = n,
        .materials = materials,
        .cell = out->cell,
        .texels = box_terrain_resolve_texels(n, out->cell),
        .origin = out->cell + 1,
        .raw = raw,
        .pins = ecs_os_calloc_n(uint8_t, (n + 3) * (n + 3)),
        .ids = ecs_os_calloc_n(uint8_t, row * row * 4)
    };
    box_terrain_resolve_pins(&g, fallback);
    for (kz = -1; kz <= n; kz ++) {
        for (kx = -1; kx <= n; kx ++) {
            box_terrain_resolve_cell(&g, kx, kz, &g.ids[((kz + 1) * row + kx + 1) * 4]);
        }
    }

    out->ids = ecs_os_malloc_n(uint8_t, n * n * 4);
    out->weights = ecs_os_malloc_n(float, n * n * side * side * 4);
    out->deficits = ecs_os_malloc_n(float, n * n);
    for (kz = 0; kz < n; kz ++) {
        for (kx = 0; kx < n; kx ++) {
            int32_t index = kz * n + kx;
            float worst = -1.0f;
            ecs_os_memcpy_n(&out->ids[index * 4], &g.ids[((kz + 1) * row + kx + 1) * 4],
                uint8_t, 4);
            for (z = 0; z < side; z ++) {
                for (x = 0; x < side; x ++) {
                    float *w = &out->weights[((size_t)index * (size_t)(side * side) +
                        (size_t)(z * side + x)) * 4];
                    float d = box_terrain_resolve_texel(&g, kx, kz, x, z, w);
                    worst = d > worst ? d : worst;
                }
            }

            out->deficits[index] = worst;
        }
    }

    ecs_os_free(g.pins);
    ecs_os_free(g.ids);
}

void box_terrain_control_resolve(
    const uint8_t *raw,
    uint32_t fallback,
    box_terrain_control_t *out)
{
    box_terrain_control_evaluate(raw, fallback, BOX_TERRAIN_MATERIALS, out);
}

void box_terrain_control_compact(
    const box_terrain_stack_t *stack,
    const uint8_t *rules,
    box_terrain_control_t *out)
{
    int32_t texels = box_terrain_resolve_texels(out->cells, out->cell);
    int32_t count = (int32_t)stack->materials;
    uint8_t *raw = ecs_os_malloc_n(uint8_t, (int64_t)texels * texels * count);
    box_terrain_stack_t local = *stack;
    box_terrain_stack_translate(stack, local.ops, local.keep);
    local.fallback = stack->lanes[stack->fallback];
    box_terrain_stack_evaluate(&local, rules, texels, raw, count);
    box_terrain_control_evaluate(raw, local.fallback, count, out);
    for (int32_t i = 0; i < out->cells * out->cells * 4; i ++) {
        uint8_t lane = out->ids[i];
        if (lane != BOX_TERRAIN_NO_ID) {
            out->ids[i] = stack->ids[lane];
        }
    }

    ecs_os_free(raw);
}

void box_terrain_control_fini(
    box_terrain_control_t *control)
{
    ecs_os_free(control->ids);
    ecs_os_free(control->weights);
    ecs_os_free(control->deficits);
    control->ids = NULL;
    control->weights = NULL;
    control->deficits = NULL;
}

void box_terrain_control_quantize(
    const float *w,
    uint8_t *out)
{
    int32_t q[3], i, total = 0, largest = 0;
    for (i = 0; i < 3; i ++) {
        float v = w[i] < 0.0f ? 0.0f : w[i] > 1.0f ? 1.0f : w[i];
        q[i] = (int32_t)floorf(0.5f + 255.0f * v);
        total += q[i];
        largest = q[i] > q[largest] ? i : largest;
    }

    if (total > 255) {
        q[largest] -= total - 255;
    }

    for (i = 0; i < 3; i ++) {
        out[i] = (uint8_t)q[i];
    }
}
