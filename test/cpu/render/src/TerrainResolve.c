/**
 * @file TerrainResolve.c
 * @brief Tests for the reference of the resolve of the biome of a Terrain: the weights of the
 * texels of the cells of a tile sum to one, agree on both sides of every cell edge and of the
 * edge between two tiles, and are exact where no cell is over budget.
 */

#include <box.h>
#include <bake_test.h>
#include <math.h>
#include <stdlib.h>
#include "terrain.h"

void TerrainResolve_weights_sum_to_one(void) {
    ecs_os_set_api_defaults();
    int32_t n = 4, cell = 8, texels = box_terrain_resolve_texels(n, cell), x, z, m, i;
    int32_t side = cell + 1;
    float centers[6][2] = { {3, 5}, {40, 8}, {22, 25}, {6, 44}, {45, 46}, {25, 2} };
    uint8_t *raw = ecs_os_calloc_n(uint8_t, texels * texels * BOX_TERRAIN_MATERIALS);
    for (z = 0; z < texels; z ++) {
        for (x = 0; x < texels; x ++) {
            float w[6], sum = 0;
            for (m = 0; m < 6; m ++) {
                float dx = (float)x - centers[m][0], dz = (float)z - centers[m][1];
                float d = 1.0f - sqrtf(dx * dx + dz * dz) / 30.0f;
                w[m] = d > 0 ? d * d : 0;
                sum += w[m];
            }

            for (m = 0; m < 6; m ++) {
                raw[(z * texels + x) * BOX_TERRAIN_MATERIALS + m * 3] = (uint8_t)floorf(0.5f +
                    255.0f * (sum > 0 ? w[m] / sum : (m == 0)));
            }
        }
    }

    box_terrain_control_t c = { .cells = n, .cell = cell };
    box_terrain_control_resolve(raw, 0, &c);
    for (i = 0; i < n * n; i ++) {
        int32_t q, filled = 0;
        for (q = 0; q < 4; q ++) {
            filled += c.ids[i * 4 + q] != BOX_TERRAIN_NO_ID;
            test_assert(q == 0 || c.ids[i * 4 + q] == BOX_TERRAIN_NO_ID ||
                c.ids[i * 4 + q] > c.ids[i * 4 + q - 1]);
        }

        test_assert(filled > 0);
        for (z = 0; z < side * side; z ++) {
            const float *w = &c.weights[((size_t)i * (size_t)(side * side) + (size_t)z) * 4];
            test_flt(w[0] + w[1] + w[2] + w[3], 1.0f);
            for (q = 0; q < 4; q ++) {
                test_assert(w[q] > -1e-4f);
                test_assert(c.ids[i * 4 + q] != BOX_TERRAIN_NO_ID || w[q] == 0.0f);
            }
        }
    }

    box_terrain_control_fini(&c);
    ecs_os_free(raw);
}

void TerrainResolve_cell_edges_match(void) {
    ecs_os_set_api_defaults();
    int32_t n = 4, cell = 8, texels = box_terrain_resolve_texels(n, cell), x, z, m, k, t, q;
    int32_t side = cell + 1;
    float centers[7][2] = { {3, 5}, {40, 8}, {22, 25}, {6, 44}, {45, 46}, {25, 2}, {30, 30} };
    uint8_t *raw = ecs_os_calloc_n(uint8_t, texels * texels * BOX_TERRAIN_MATERIALS);
    for (z = 0; z < texels; z ++) {
        for (x = 0; x < texels; x ++) {
            float w[7], sum = 0;
            for (m = 0; m < 7; m ++) {
                float dx = (float)x - centers[m][0], dz = (float)z - centers[m][1];
                float d = 1.0f - sqrtf(dx * dx + dz * dz) / 24.0f;
                w[m] = d > 0 ? d : 0;
                sum += w[m];
            }

            for (m = 0; m < 7; m ++) {
                raw[(z * texels + x) * BOX_TERRAIN_MATERIALS + m * 5 + 1] = (uint8_t)floorf(
                    0.5f + 255.0f * (sum > 0 ? w[m] / sum : (m == 0)));
            }
        }
    }

    box_terrain_control_t c = { .cells = n, .cell = cell };
    box_terrain_control_resolve(raw, 1, &c);
    int32_t over = 0;
    for (k = 0; k < n * n; k ++) {
        over += c.deficits[k] > BOX_TERRAIN_DEFICIT;
    }

    test_assert(over > 0);
    for (k = 0; k < n * n; k ++) {
        int32_t kx = k % n, kz = k / n, dir;
        for (dir = 0; dir < 2; dir ++) {
            int32_t nx = kx + (dir == 0), nz = kz + (dir == 1);
            if (nx >= n || nz >= n) {
                continue;
            }

            int32_t o = nz * n + nx;
            for (t = 0; t < side; t ++) {
                int32_t a = dir == 0 ? t * side + cell : cell * side + t;
                int32_t b = dir == 0 ? t * side : t;
                const float *wa = &c.weights[((size_t)k * (size_t)(side * side) + (size_t)a) * 4];
                const float *wb = &c.weights[((size_t)o * (size_t)(side * side) + (size_t)b) * 4];
                for (m = 0; m < BOX_TERRAIN_MATERIALS; m ++) {
                    float sa = 0, sb = 0;
                    for (q = 0; q < 4; q ++) {
                        sa += c.ids[k * 4 + q] == m ? wa[q] : 0.0f;
                        sb += c.ids[o * 4 + q] == m ? wb[q] : 0.0f;
                    }

                    test_assert(fabsf(sa - sb) < 1e-5f);
                }
            }
        }
    }

    box_terrain_control_fini(&c);
    ecs_os_free(raw);
}

void TerrainResolve_exact_within_budget(void) {
    ecs_os_set_api_defaults();
    int32_t n = 4, cell = 8, texels = box_terrain_resolve_texels(n, cell), x, z, k, t, q;
    int32_t side = cell + 1, origin = cell + 1;
    uint8_t *raw = ecs_os_calloc_n(uint8_t, texels * texels * BOX_TERRAIN_MATERIALS);
    for (z = 0; z < texels; z ++) {
        for (x = 0; x < texels; x ++) {
            uint8_t *r = &raw[(z * texels + x) * BOX_TERRAIN_MATERIALS];
            float a = (float)x / (float)(texels - 1), b = (float)z / (float)(texels - 1);
            r[2] = (uint8_t)floorf(255.0f * a * (1.0f - b));
            r[9] = (uint8_t)floorf(255.0f * b);
            r[40] = (uint8_t)(255 - r[2] - r[9]);
        }
    }

    box_terrain_control_t c = { .cells = n, .cell = cell };
    box_terrain_control_resolve(raw, 2, &c);
    for (k = 0; k < n * n; k ++) {
        int32_t kx = k % n, kz = k / n;
        test_assert(fabsf(c.deficits[k]) < 1e-5f);
        for (t = 0; t < side * side; t ++) {
            const float *w = &c.weights[((size_t)k * (size_t)(side * side) + (size_t)t) * 4];
            const uint8_t *r = &raw[((origin + kz * cell + t / side) * texels +
                origin + kx * cell + t % side) * BOX_TERRAIN_MATERIALS];
            for (q = 0; q < 4; q ++) {
                uint8_t id = c.ids[k * 4 + q];
                test_flt(w[q], id == BOX_TERRAIN_NO_ID ? 0.0f : (float)r[id] / 255.0f);
            }

            uint8_t bytes[3];
            box_terrain_control_quantize(w, bytes);
            test_assert(bytes[0] + bytes[1] + bytes[2] <= 255);
            for (q = 0; q < 3; q ++) {
                test_assert(fabsf((float)bytes[q] - 255.0f * w[q]) <= 1.0f);
            }
        }
    }

    box_terrain_control_fini(&c);
    ecs_os_free(raw);
}

void TerrainResolve_tile_edges_match(void) {
    ecs_os_set_api_defaults();
    int32_t n = 4, cell = 8, texels = box_terrain_resolve_texels(n, cell), x, z, m, k, t, q;
    int32_t side = cell + 1, origin = cell + 1, tile;
    float centers[8][2] = { {3, 5}, {40, 8}, {22, 25}, {6, 44}, {45, 46}, {25, 2}, {60, 30},
        {80, 12} };
    box_terrain_control_t c[2] = { { .cells = n, .cell = cell }, { .cells = n, .cell = cell } };
    uint8_t *raw = ecs_os_calloc_n(uint8_t, texels * texels * BOX_TERRAIN_MATERIALS);
    for (tile = 0; tile < 2; tile ++) {
        ecs_os_memset(raw, 0, texels * texels * BOX_TERRAIN_MATERIALS);
        for (z = 0; z < texels; z ++) {
            for (x = 0; x < texels; x ++) {
                float gx = (float)(tile * n * cell + x - origin), gz = (float)(z - origin);
                float w[8], sum = 0;
                for (m = 0; m < 8; m ++) {
                    float dx = gx - centers[m][0], dz = gz - centers[m][1];
                    float d = 1.0f - sqrtf(dx * dx + dz * dz) / 26.0f;
                    w[m] = d > 0 ? d : 0;
                    sum += w[m];
                }

                for (m = 0; m < 8; m ++) {
                    raw[(z * texels + x) * BOX_TERRAIN_MATERIALS + m * 7] = (uint8_t)floorf(
                        0.5f + 255.0f * (sum > 0 ? w[m] / sum : (m == 0)));
                }
            }
        }

        box_terrain_control_resolve(raw, 0, &c[tile]);
    }

    for (k = 0; k < n; k ++) {
        int32_t a = k * n + n - 1, b = k * n;
        for (t = 0; t < side; t ++) {
            const float *wa = &c[0].weights[((size_t)a * (size_t)(side * side) +
                (size_t)(t * side + cell)) * 4];
            const float *wb = &c[1].weights[((size_t)b * (size_t)(side * side) +
                (size_t)(t * side)) * 4];
            for (m = 0; m < BOX_TERRAIN_MATERIALS; m ++) {
                float sa = 0, sb = 0;
                for (q = 0; q < 4; q ++) {
                    sa += c[0].ids[a * 4 + q] == m ? wa[q] : 0.0f;
                    sb += c[1].ids[b * 4 + q] == m ? wb[q] : 0.0f;
                }

                test_assert(fabsf(sa - sb) < 1e-5f);
            }
        }
    }

    box_terrain_control_fini(&c[0]);
    box_terrain_control_fini(&c[1]);
    ecs_os_free(raw);
}

void TerrainResolve_area_composite(void) {
    struct {
        uint32_t mode;
        uint8_t coverage;
        uint32_t keep;
        uint32_t slice;
        float expect[5];
    } cases[] = {
        { AreaOver, 255, 1u, 3, { 0.12f, 0.5f, 0.0f, 0.38f, 0.0f } },
        { AreaOver, 255, 0u, 3, { 0.0f, 0.5f, 0.0f, 0.5f, 0.0f } },
        { AreaOver, 255, 0xFFFFFFFFu, 3, { 0.12f, 0.5f, 0.08f, 0.3f, 0.0f } },
        { AreaOver, 0, 0u, 3, { 0.6f, 0.0f, 0.4f, 0.0f, 0.0f } },
        { AreaOver, 51, 1u, 3, { 0.504f, 0.1f, 0.32f, 0.076f, 0.0f } },
        { AreaAdd, 255, 0u, 3, { 0.6f / 1.8f, 0.5f / 1.8f, 0.4f / 1.8f, 0.3f / 1.8f, 0 } },
        { AreaMultiply, 255, 0u, 0, { 0.3f / 0.7f, 0.0f, 0.4f / 0.7f, 0.0f, 0.0f } },
        { AreaMultiply, 0, 0u, 0, { 0.6f, 0.0f, 0.4f, 0.0f, 0.0f } }
    };
    int32_t i, m;
    for (i = 0; i < (int32_t)(sizeof(cases) / sizeof(cases[0])); i ++) {
        box_terrain_stack_t stack;
        ecs_os_memset_t(&stack, 0, box_terrain_stack_t);
        uint32_t layer = cases[i].mode == AreaMultiply ? 0u : 3u;
        stack.ops[stack.count ++] = box_terrain_op(0, 0, BlendOver);
        stack.ops[stack.count ++] = box_terrain_op(1, 2, BlendOver);
        stack.ops[stack.count ++] = box_terrain_op_ex(5, layer, BlendOver,
            BOX_TERRAIN_OP_AREA_LAYER, 0);
        stack.ops[stack.count ++] = box_terrain_op_ex(6, cases[i].mode == AreaMultiply ? 0u : 1u,
            BlendOver, BOX_TERRAIN_OP_AREA_LAYER, 0);
        stack.ops[stack.count ++] = box_terrain_op_ex(4, cases[i].slice, cases[i].mode,
            BOX_TERRAIN_OP_COMPOSITE, 0);
        stack.keep[0][0] = cases[i].keep;
        stack.keep[0][1] = cases[i].keep;
        stack.fallback = 0;
        stack.materials = 5;
        box_terrain_stack_plan(&stack, (int32_t[]){ 1, 1 }, 2);
        test_int(stack.passes, 1);
        uint8_t rules[8] = { 255, 102, 0, 0, cases[i].coverage, 153, 128, 0 };
        if (cases[i].mode == AreaMultiply) {
            rules[5] = 0;
            rules[6] = 128;
        }

        uint8_t raw[BOX_TERRAIN_MATERIALS] = {0};
        box_terrain_stack_run(&stack, rules, 1, raw);
        for (m = 0; m < 5; m ++) {
            int32_t want = (int32_t)floorf(0.5f + 255.0f * cases[i].expect[m]);
            if (abs((int32_t)raw[m] - want) > 2) {
                printf("case %d, material %d: %d, expected %d\n", i, m, raw[m], want);
            }

            test_assert(abs((int32_t)raw[m] - want) <= 2);
        }
    }
}

void TerrainResolve_area_passes(void) {
    box_terrain_stack_t stack;
    ecs_os_memset_t(&stack, 0, box_terrain_stack_t);
    int32_t units[] = { 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 3, 2 };
    box_terrain_stack_plan(&stack, units, 14);
    test_int(stack.images, 17);
    test_int(stack.passes, 2);
    test_int(stack.first[0], 0);
    test_int(stack.first[1], 12);
    test_int(stack.first[2], 17);
    uint32_t hash = stack.hash;
    test_assert(hash != 0);
    box_terrain_stack_plan(&stack, units, 14);
    test_uint(stack.hash, hash);
    stack.ops[0] = 1;
    box_terrain_stack_plan(&stack, units, 14);
    test_assert(stack.hash != hash);

    box_terrain_stack_t mixed;
    ecs_os_memset_t(&mixed, 0, box_terrain_stack_t);
    mixed.ops[mixed.count ++] = box_terrain_op(0, 0, BlendOver);
    mixed.ops[mixed.count ++] = box_terrain_op_ex(4 * 13 + 1, 1, BlendOver,
        BOX_TERRAIN_OP_AREA_LAYER, 0);
    mixed.ops[mixed.count ++] = box_terrain_op_ex(4 * 13, 1, AreaOver, BOX_TERRAIN_OP_COMPOSITE,
        0);
    mixed.ops[mixed.count ++] = box_terrain_op_ex(4 * 14 + 1, 2, BlendOver,
        BOX_TERRAIN_OP_AREA_LAYER, 1);
    mixed.ops[mixed.count ++] = box_terrain_op_ex(4 * 14, 2, AreaOver, BOX_TERRAIN_OP_COMPOSITE,
        1);
    int32_t many[15] = { 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1 };
    box_terrain_stack_plan(&mixed, many, 15);
    test_int(mixed.passes, 2);
    test_int(mixed.first[1], 14);
    uint8_t rules[15 * 4] = {0};
    rules[0] = 255;
    rules[13 * 4] = 255;
    rules[13 * 4 + 1] = 255;
    rules[14 * 4] = 128;
    rules[14 * 4 + 1] = 255;
    uint8_t raw[BOX_TERRAIN_MATERIALS] = {0};
    box_terrain_stack_run(&mixed, rules, 1, raw);
    test_int(raw[0], 0);
    test_assert(abs((int32_t)raw[1] - 127) <= 1);
    test_assert(abs((int32_t)raw[2] - 128) <= 1);
}

void TerrainResolve_sparse_palette(void) {
    box_terrain_stack_t st = { .fallback = 23 };
    st.ops[st.count ++] = box_terrain_op(0, 58, BlendAdd);
    st.ops[st.count ++] = box_terrain_op(1, 7, BlendAdd);
    st.ops[st.count ++] = box_terrain_op(2, 0, BlendAdd);
    st.ops[st.count ++] = box_terrain_op(56, 58, BlendAdd);
    int32_t units[15];
    for (int i = 0; i < 15; i ++) {
        units[i] = 1;
    }

    box_terrain_stack_plan(&st, units, 15);
    test_int(st.materials, 4);
    test_int(st.passes, 2);
    test_int(st.ids[0], 0);
    test_int(st.ids[1], 7);
    test_int(st.ids[2], 23);
    test_int(st.ids[3], 58);
    test_int(st.lanes[58], 3);
    test_int(st.lanes[57], BOX_TERRAIN_NO_ID);
    uint8_t rules[60] = {0}, raw[BOX_TERRAIN_MATERIALS];
    box_terrain_stack_run(&st, rules, 1, raw);
    test_int(raw[23], 255);
    rules[0] = rules[1] = rules[2] = rules[56] = 255;
    box_terrain_stack_run(&st, rules, 1, raw);
    test_int(raw[0], 43);
    test_int(raw[7], 43);
    test_int(raw[58], 170);
    test_int(raw[23], 0);
}

void TerrainResolve_compact_windows(void) {
    ecs_os_set_api_defaults();
    const int cell = 4, cells = 3, t = box_terrain_resolve_texels(cells, cell);
    int units[15];
    for (int i = 0; i < 15; i ++) {
        units[i] = 1;
    }
    uint8_t *rules = ecs_os_malloc_n(uint8_t, t * t * 60);
    uint8_t *raw = ecs_os_malloc_n(uint8_t, t * t * BOX_TERRAIN_MATERIALS);
    uint32_t seed = 31;
    for (int run = 0; run < 36; run ++) {
        box_terrain_stack_t st = {.fallback = 58};
        st.ops[st.count ++] = box_terrain_op(0, 23, BlendAdd);
        st.ops[st.count ++] = box_terrain_op(1, 7, BlendOver);
        st.ops[st.count ++] = box_terrain_op(2, 23, run % 4);
        st.ops[st.count ++] = box_terrain_op(3, 52, BlendMax);
        st.ops[st.count ++] = box_terrain_op_ex(57, 0, BlendAdd, BOX_TERRAIN_OP_AREA_LAYER, 0);
        st.ops[st.count ++] = box_terrain_op_ex(58, 58, BlendAdd, BOX_TERRAIN_OP_AREA_LAYER, 0);
        st.ops[st.count ++] = box_terrain_op_ex(56, 0, run % 3, BOX_TERRAIN_OP_COMPOSITE, 0);
        st.keep[0][0] = run % 2 ? 1u << 7 : UINT32_MAX;
        st.keep[0][1] = UINT32_MAX;
        box_terrain_stack_plan(&st, units, 15);
        for (int i = 0; i < t * t * 60; i ++) {
            seed = seed * 1664525u + 1013904223u;
            rules[i] = run ? (uint8_t)(seed >> 24) : 0;
        }
        box_terrain_control_t full = {.cell = cell, .cells = cells}, local = full;
        box_terrain_stack_run(&st, rules, t, raw);
        box_terrain_control_resolve(raw, st.fallback, &full);
        box_terrain_control_compact(&st, rules, &local);
        int n = cells * cells;
        test_int(memcmp(full.ids, local.ids, n * 4), 0);
        test_int(memcmp(full.deficits, local.deficits, n * sizeof(float)), 0);
        test_int(memcmp(full.weights, local.weights,
            n * (cell + 1) * (cell + 1) * 4 * sizeof(float)), 0);
        box_terrain_control_fini(&full);
        box_terrain_control_fini(&local);
    }
    ecs_os_free(raw);
    ecs_os_free(rules);
}
