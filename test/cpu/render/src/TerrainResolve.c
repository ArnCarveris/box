/**
 * @file TerrainResolve.c
 * @brief Tests for the reference of the resolve of the biome of a Terrain: the weights of the
 * texels of the cells of a tile sum to one, agree on both sides of every cell edge and of the
 * edge between two tiles, and are exact where no cell is over budget.
 */

#include <box.h>
#include <bake_test.h>
#include <math.h>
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
