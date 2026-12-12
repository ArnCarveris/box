/**
 * @file TerrainMaterial.c
 * @brief Tests for the materials of the query tiles of a Terrain with a biome: the materials and
 * weights box_terrain_material reads equal those of the CPU reference of the resolve over the
 * window of the cell of each sample point, and the script functions read them.
 *
 * The null backend computes no image, so the tests store the copy of each rule image of a query
 * tile themselves, the values of a function of x and z per image and channel at its texels.
 */

#include <box.h>
#include <bake_test.h>
#include <math.h>
#include <box_render_null.h>
#include "render.h"
#include "texture.h"
#include "terrain.h"

/** The scene of the tests: six materials, a biome of five layers, a terrain with it and an area
 * of another biome over a corner of the terrain */
static const char *tm_scene =
    "using box.transform\n"
    "using box.texture\n"
    "using box.terrain\n"
    "grass { TerrainMaterial: {} }\n"
    "rock { TerrainMaterial: {} }\n"
    "dirt { TerrainMaterial: {} }\n"
    "sand { TerrainMaterial: {} }\n"
    "moss { TerrainMaterial: {} }\n"
    "cobble { TerrainMaterial: {} }\n"
    "wn { nodes.Noise: {frequency: 0.1} }\n"
    "zero { nodes.Constant: {value: {0, 0, 0, 0}} }\n"
    "flat { nodes.Split: {input: zero, channel: ChannelR} }\n"
    "meadow { Biome: {layers: [{material: grass}, {material: rock, weight: wn},\n"
    "  {material: dirt, weight: wn}, {material: sand, weight: wn},\n"
    "  {material: moss, weight: wn}]} }\n"
    "paved { Biome: {layers: [{material: cobble}]} }\n"
    "land {\n"
    "  Terrain: {height: flat, biome: meadow, tile_size: 16, resolution: 17, levels: 2,\n"
    "    lod_distance: 48, budget: 1000, query_spacing: 0.5, query_radius: 20}\n"
    "  square {\n"
    "    Position: {6, 0, 6}\n"
    "    Rectangle: {size: {10, 10}}\n"
    "    TerrainArea: {biome: paved, falloff: 2}\n"
    "  }\n"
    "}\n";

void TerrainMaterial_query_equals_reference(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 20, 0});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_add_id(world, camera, WorldFocus);
    test_assert(ecs_script_run(world, "terrain_material", tm_scene, NULL) == 0);
    ecs_entity_t terrain = ecs_lookup(world, "land");
    test_assert(terrain != 0);
    ecs_progress(world, 0);
    ecs_progress(world, 0);

    /* The first query asks for the materials, which are not resident yet */
    ecs_entity_t m[4];
    float w[4];
    test_bool(box_terrain_material(world, terrain, 1, 1, m, w), false);
    test_assert(m[0] == 0);
    ecs_progress(world, 0);

    box_textures_t *textures = box_textures_get(world);
    int32_t count = 0, i, r, x, z, c, stored = 0;
    box_terrain_query_tile_t *const *tiles = box_terrain_query_tiles(world, terrain, &count);
    test_assert(count > 0);
    for (i = 0; i < count; i ++) {
        box_terrain_query_control_t *ctl = tiles[i]->control;
        test_assert(ctl != NULL);
        test_assert(ctl->rule_count >= 2);
        for (r = 0; r < ctl->rule_count; r ++) {
            int32_t n = ctl->texels;
            uint8_t *data = ecs_os_malloc_n(uint8_t, n * n * 4);
            for (z = 0; z < n; z ++) {
                for (x = 0; x < n; x ++) {
                    double wx = ctl->window[0] + (double)x * ctl->window[2] / (double)(n - 1);
                    double wz = ctl->window[1] + (double)z * ctl->window[2] / (double)(n - 1);
                    for (c = 0; c < 4; c ++) {
                        double v = 0.5 + 0.5 * sin(0.21 * wx * (double)(c + 1) +
                            0.17 * wz * (double)(4 - c) + 1.3 * (double)(r * 4 + c));
                        data[(z * n + x) * 4 + c] = (uint8_t)floor(v * 255.0 + 0.5);
                    }
                }
            }

            box_texture_copy_t previous = {0};
            box_texture_readback_t *rb = box_texture_readback_get(textures, ctl->rules[r]);
            test_assert(rb != NULL);
            box_texture_readback(world, ctl->rules[r], &previous);
            box_texture_readback_store(textures, rb, data, n, n, ReadbackRGBA8,
                (uint32_t)previous.revision + 1, 0);
            stored ++;
        }
    }

    test_assert(stored > 0);
    for (i = 0; i < 8; i ++) {
        ecs_progress(world, 0);
    }

    const TerrainQueryStatus *status = ecs_get(world, terrain, TerrainQueryStatus);
    test_assert(status != NULL);
    test_int(status->materials, count);
    const TerrainPalette *palette = ecs_get(world, terrain, TerrainPalette);
    test_assert(palette != NULL);

    /* Points inside cells, on cell edges and corners, and inside and around the area */
    double points[][2] = {
        {1, 1}, {0, 0}, {4, 1.3}, {3.99, 7.2}, {-5.5, 2.25}, {-12, -12}, {6, 6},
        {9.75, 3.5}, {11, 11.1}, {2.25, -7.75}, {-0.5, 15.9}, {13.3, -2.6}, {8, 8},
        {-16, 0.4}, {0.1, -16}, {7.3, 10.9}
    };
    int32_t p, checked = 0, over = 0;
    tiles = box_terrain_query_tiles(world, terrain, &count);
    for (p = 0; p < (int32_t)(sizeof(points) / sizeof(points[0])); p ++) {
        double px = points[p][0], pz = points[p][1];
        test_bool(box_terrain_material(world, terrain, px, pz, m, w), true);

        /* The reference: the cell of the point resolved over a window of its own */
        const box_terrain_query_tile_t *tile = NULL;
        for (i = 0; i < count && !tile; i ++) {
            double x0 = (double)tiles[i]->ix * 32.0, z0 = (double)tiles[i]->iz * 32.0;
            if (tiles[i]->level == 0 && px >= x0 && px < x0 + 32.0 && pz >= z0 &&
                pz < z0 + 32.0)
            {
                tile = tiles[i];
            }
        }

        test_assert(tile != NULL);
        const box_terrain_query_control_t *ctl = tile->control;
        int32_t n = box_terrain_resolve_texels(1, 8), images = ctl->rule_count;
        double cx = floor(px / 4.0) * 4.0, cz = floor(pz / 4.0) * 4.0;
        uint8_t *rules = ecs_os_malloc_n(uint8_t, images * n * n * 4);
        uint8_t *raw = ecs_os_malloc_n(uint8_t, n * n * BOX_TERRAIN_MATERIALS);
        for (r = 0; r < images; r ++) {
            for (z = 0; z < n; z ++) {
                for (x = 0; x < n; x ++) {
                    double wx = cx - 4.5 + (double)x * 0.5, wz = cz - 4.5 + (double)z * 0.5;
                    for (c = 0; c < 4; c ++) {
                        double v = 0.5 + 0.5 * sin(0.21 * wx * (double)(c + 1) +
                            0.17 * wz * (double)(4 - c) + 1.3 * (double)(r * 4 + c));
                        rules[((r * n + z) * n + x) * 4 + c] = (uint8_t)floor(v * 255.0 + 0.5);
                    }
                }
            }
        }

        box_terrain_stack_run(&ctl->stack, rules, n, raw);
        box_terrain_control_t ref = { .cells = 1, .cell = 8 };
        box_terrain_control_resolve(raw, ctl->stack.fallback, &ref);
        over += ref.deficits[0] > BOX_TERRAIN_DEFICIT;
        float deficit = -1;
        test_bool(box_terrain_deficit(world, terrain, px, pz, &deficit), true);
        test_assert(fabs((double)deficit - (double)ref.deficits[0]) < 1e-5);
        double fx = (px - cx) / 4.0 * 8.0, fz = (pz - cz) / 4.0 * 8.0;
        int32_t tx = (int32_t)floor(fx), tz = (int32_t)floor(fz);
        tx = tx > 7 ? 7 : tx;
        tz = tz > 7 ? 7 : tz;
        double ax = fx - tx, az = fz - tz;
        ecs_entity_t em[4] = {0};
        double ew[4] = {0};
        int32_t k, j, found = 0;
        for (k = 0; k < 4; k ++) {
            const float *t00 = &ref.weights[((tz * 9) + tx) * 4];
            const float *t10 = &ref.weights[((tz * 9) + tx + 1) * 4];
            const float *t01 = &ref.weights[(((tz + 1) * 9) + tx) * 4];
            const float *t11 = &ref.weights[(((tz + 1) * 9) + tx + 1) * 4];
            double top = t00[k] + (t10[k] - t00[k]) * ax;
            double bottom = t01[k] + (t11[k] - t01[k]) * ax;
            if (ref.ids[k] == BOX_TERRAIN_NO_ID) {
                continue;
            }

            em[k] = palette->materials[ref.ids[k]];
            ew[k] = top + (bottom - top) * az;
        }

        for (k = 0; k < 4; k ++) {
            double expect = 0;
            for (j = 0; j < 4; j ++) {
                expect += em[j] && em[j] == m[k] ? ew[j] : 0.0;
            }

            if (m[k]) {
                test_assert(fabs(expect - (double)w[k]) < 1e-4);
                found ++;
            } else {
                test_flt(w[k], 0);
            }
        }

        for (j = 0; j < 4; j ++) {
            bool listed = false;
            for (k = 0; k < 4; k ++) {
                listed |= m[k] && m[k] == em[j];
            }

            test_assert(listed || !(ew[j] > 1e-4));
        }

        test_assert(found > 0);
        for (k = 1; k < found; k ++) {
            test_assert(w[k - 1] >= w[k]);
        }

        box_terrain_control_fini(&ref);
        ecs_os_free(rules);
        ecs_os_free(raw);
        checked ++;
    }

    test_assert(checked > 10);
    test_assert(over > 0);
    float cobble = 0;
    test_bool(box_terrain_material_weight(world, terrain, 6, 6,
        ecs_lookup(world, "cobble"), &cobble), true);
    test_assert(cobble > 0);
    ecs_fini(world);
    box_render_null_free(null);
}

void TerrainMaterial_script_functions(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 20, 0});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_add_id(world, camera, WorldFocus);
    test_assert(ecs_script_run(world, "terrain_material", tm_scene, NULL) == 0);
    ecs_entity_t terrain = ecs_lookup(world, "land");
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    ecs_entity_t s = ecs_script(world, {
        .code =
            "using box.transform\n"
            "probe {\n"
            "  Position: {\n"
            "    x: box.terrain.material_weight(land, 6, 6, cobble),\n"
            "    y: box.terrain.material_weight(land, 6, 6, rock),\n"
            "    z: box.terrain.material_weight(land, 0, 0, cobble)\n"
            "  }\n"
            "}\n"
    });
    test_assert(s != 0);
    test_flt(ecs_get(world, ecs_lookup(world, "probe"), Position)->x, 0);
    ecs_progress(world, 0);

    /* Every rule image of every query tile is 1 in its first channel and 0 in the others */
    box_textures_t *textures = box_textures_get(world);
    int32_t count = 0, i, r, k;
    box_terrain_query_tile_t *const *tiles = box_terrain_query_tiles(world, terrain, &count);
    test_assert(count > 0);
    for (i = 0; i < count; i ++) {
        box_terrain_query_control_t *ctl = tiles[i]->control;
        test_assert(ctl != NULL);
        for (r = 0; r < ctl->rule_count; r ++) {
            int32_t n = ctl->texels;
            uint8_t *data = ecs_os_calloc_n(uint8_t, n * n * 4);
            for (k = 0; k < n * n; k ++) {
                data[k * 4] = 255;
            }

            box_texture_copy_t previous = {0};
            box_texture_readback_t *rb = box_texture_readback_get(textures, ctl->rules[r]);
            box_texture_readback(world, ctl->rules[r], &previous);
            box_texture_readback_store(textures, rb, data, n, n, ReadbackRGBA8,
                (uint32_t)previous.revision + 1, 0);
        }
    }

    for (i = 0; i < 8; i ++) {
        ecs_progress(world, 0);
    }

    ecs_entity_t m[4];
    float w[4], cobble = 0, rock = 0, far = 0;
    ecs_entity_t cobble_e = ecs_lookup(world, "cobble"), rock_e = ecs_lookup(world, "rock");
    test_bool(box_terrain_material(world, terrain, 6, 6, m, w), true);
    test_bool(box_terrain_material_weight(world, terrain, 6, 6, cobble_e, &cobble), true);
    test_bool(box_terrain_material_weight(world, terrain, 6, 6, rock_e, &rock), true);
    test_bool(box_terrain_material_weight(world, terrain, 0, 0, cobble_e, &far), true);
    test_assert(m[0] == cobble_e);
    test_assert(cobble > 0.99f);

    const Position *p = ecs_get(world, ecs_lookup(world, "probe"), Position);
    test_assert(p != NULL);
    test_assert(fabs(p->x - (double)cobble) < 1e-5);
    test_assert(fabs(p->y - (double)rock) < 1e-5);
    test_assert(fabs(p->z - (double)far) < 1e-5);

    test_assert(ecs_script_run(world, "terrain_material_top",
        "using box.terrain\n"
        "top {\n"
        "  TerrainArea: {biome: box.terrain.material(land, 6, 6)}\n"
        "}\n", NULL) == 0);
    const TerrainArea *a = ecs_get(world, ecs_lookup(world, "top"), TerrainArea);
    test_assert(a != NULL);
    test_assert(a->biome == cobble_e);

    test_assert(ecs_script_run(world, "terrain_material_palette",
        "const materials = box.terrain.palette(land)\n"
        "palette_probe { box.transform.Position: {materials.count(), "
        "materials.contains(cobble) ? 1 : 0, materials.contains(grass) ? 1 : 0} }\n",
        NULL) == 0);
    const Position *pp = ecs_get(world, ecs_lookup(world, "palette_probe"), Position);
    test_assert(pp != NULL);
    test_flt(pp->x, 6);
    test_flt(pp->y, 1);
    test_flt(pp->z, 1);
    ecs_fini(world);
    box_render_null_free(null);
}
