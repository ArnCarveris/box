/**
 * @file TerrainBiome.c
 * @brief Tests for the palette of a Terrain with a Biome on the GPU backend: each material shows
 * where its layer weighs the most, the material cache shades far as near, and it follows the
 * materials of the palette when they change.
 */

#include <box.h>
#include <bake_test.h>
#include <math.h>
#include <stdlib.h>
#include "render.h"
#include "terrain.h"
#include "texture.h"
#include "gpu.h"

#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#include <stb_image.h>

void TerrainBiome_two_materials(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    ecs_entity_t capture = ecs_entity(world, { .name = "capture" });
    ecs_set(world, capture, Surface, {.width = 128, .height = 96, .resolution_scale = 1});
    char *path = box_app_locate("test/assets/terrain/biome.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    ecs_entity_t terrain = ecs_lookup(world, "terrain_biome.land");
    test_assert(terrain != 0);

    const TerrainStatus *status = NULL;
    int32_t i;
    for (i = 0; i < 300; i ++) {
        ecs_progress(world, 1.0f / 60.0f);
        box_render_sync(world);
        status = ecs_get(world, terrain, TerrainStatus);
        if (status && !status->pending && status->drawn) {
            break;
        }
    }

    test_assert(status != NULL);
    test_int(status->pending, 0);
    test_assert(status->drawn > 0);
    for (i = 0; i < 3; i ++) {
        ecs_progress(world, 1.0f / 60.0f);
        box_render_sync(world);
    }

    ecs_set(world, capture, Surface, {.width = 128, .height = 96, .resolution_scale = 1,
        .write_to_file = "terrain_biome_two.png"});
    ecs_progress(world, 1.0f / 60.0f);
    box_render_sync(world);
    path = flecs_asprintf("%s/%s", ecs_singleton_get(world, AppStatus)->tmp_dir,
        "terrain_biome_two.png");
    int w = 0, h = 0, n = 0;
    unsigned char *px = stbi_load(path, &w, &h, &n, 4);
    ecs_os_free(path);
    test_assert(px != NULL);
    test_int(w, 128);
    test_int(h, 96);

    int32_t rows[3] = { 24, 48, 72 }, j;
    int32_t left = 0, right = 0;
    for (j = 0; j < 3; j ++) {
        const unsigned char *l = &px[(rows[j] * 128 + 32) * 4];
        const unsigned char *r = &px[(rows[j] * 128 + 96) * 4];
        bool l_warm = l[0] > l[2] + 15;
        bool l_cool = l[2] > l[0] + 15;
        bool r_warm = r[0] > r[2] + 15;
        bool r_cool = r[2] > r[0] + 15;
        if (!(l_warm || l_cool) || !(r_warm || r_cool)) {
            printf("row %d: left %d %d %d, right %d %d %d\n", rows[j], l[0], l[1], l[2],
                r[0], r[1], r[2]);
        }

        test_assert(l_warm || l_cool);
        test_assert(r_warm || r_cool);
        left |= l_warm ? 1 : 2;
        right |= r_warm ? 1 : 2;
    }

    test_assert(left == 1 || left == 2);
    test_int(left | right, 3);

    const TerrainPalette *palette = ecs_get(world, terrain, TerrainPalette);
    test_assert(palette != NULL);
    test_int(palette->count, 2);
    test_assert(palette->stack != 0);

    box_render_gpu_stats_t stats;
    test_bool(box_render_gpu_stats(world, &stats), true);
    test_int(stats.count.errors, 0);
    stbi_image_free(px);
    ecs_fini(world);
}

void TerrainBiome_bake_matches_near(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    ecs_entity_t capture = ecs_entity(world, { .name = "capture" });
    ecs_set(world, capture, Surface, {.width = 128, .height = 96, .resolution_scale = 1});
    char *path = box_app_locate("test/assets/terrain/biome.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    ecs_entity_t terrain = ecs_lookup(world, "terrain_biome.land");
    ecs_entity_t camera = ecs_lookup(world, "terrain_biome.camera");
    test_assert(terrain != 0);
    test_assert(camera != 0);

    float places[3][3] = { { -80, 6, 0 }, { 80, 6, 0 }, { 0, 400, 0 } };
    const char *files[3] = { "terrain_biome_near_a.png", "terrain_biome_near_b.png",
        "terrain_biome_far.png" };
    int32_t columns[3][2] = { { 64, 64 }, { 64, 64 }, { 47, 81 } };
    unsigned char colors[3][2][3];
    int32_t k, i, c;
    for (k = 0; k < 3; k ++) {
        ecs_set(world, camera, Position, {places[k][0], places[k][1], places[k][2]});
        const TerrainStatus *status = NULL;
        for (i = 0; i < 300; i ++) {
            ecs_progress(world, 1.0f / 60.0f);
            box_render_sync(world);
            status = ecs_get(world, terrain, TerrainStatus);
            if (i > 3 && status && !status->pending && status->drawn) {
                break;
            }
        }

        test_assert(status != NULL);
        test_int(status->pending, 0);
        for (i = 0; i < 60; i ++) {
            ecs_progress(world, 1.0f / 60.0f);
            box_render_sync(world);
        }

        ecs_set(world, capture, Surface, {.width = 128, .height = 96, .resolution_scale = 1,
            .write_to_file = ECS_CONST_CAST(char*, files[k])});
        ecs_progress(world, 1.0f / 60.0f);
        box_render_sync(world);
        path = flecs_asprintf("%s/%s", ecs_singleton_get(world, AppStatus)->tmp_dir,
            files[k]);
        int w = 0, h = 0, n = 0;
        unsigned char *px = stbi_load(path, &w, &h, &n, 4);
        ecs_os_free(path);
        test_assert(px != NULL);
        test_int(w, 128);
        test_int(h, 96);
        for (i = 0; i < 2; i ++) {
            for (c = 0; c < 3; c ++) {
                colors[k][i][c] = px[(48 * 128 + columns[k][i]) * 4 + c];
            }
        }

        stbi_image_free(px);
    }

    int32_t straight = 0, crossed = 0;
    for (c = 0; c < 3; c ++) {
        int32_t s0 = abs((int32_t)colors[2][0][c] - (int32_t)colors[0][0][c]);
        int32_t s1 = abs((int32_t)colors[2][1][c] - (int32_t)colors[1][0][c]);
        int32_t c0 = abs((int32_t)colors[2][0][c] - (int32_t)colors[1][0][c]);
        int32_t c1 = abs((int32_t)colors[2][1][c] - (int32_t)colors[0][0][c]);
        straight = s0 > straight ? s0 : straight;
        straight = s1 > straight ? s1 : straight;
        crossed = c0 > crossed ? c0 : crossed;
        crossed = c1 > crossed ? c1 : crossed;
    }

    int32_t worst = straight < crossed ? straight : crossed;
    printf("near %d %d %d / %d %d %d, far %d %d %d / %d %d %d\n",
        colors[0][0][0], colors[0][0][1], colors[0][0][2],
        colors[1][0][0], colors[1][0][1], colors[1][0][2],
        colors[2][0][0], colors[2][0][1], colors[2][0][2],
        colors[2][1][0], colors[2][1][1], colors[2][1][2]);
    test_assert(worst <= 12);
    test_assert(abs((int32_t)colors[0][0][0] - (int32_t)colors[1][0][0]) > 30);

    box_render_gpu_stats_t stats;
    test_bool(box_render_gpu_stats(world, &stats), true);
    test_int(stats.count.errors, 0);
    ecs_fini(world);
}

void TerrainBiome_cache_follows_material(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    ecs_entity_t capture = ecs_entity(world, { .name = "capture" });
    ecs_set(world, capture, Surface, {.width = 128, .height = 96, .resolution_scale = 1});
    char *path = box_app_locate("test/assets/terrain/biome.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    ecs_entity_t terrain = ecs_lookup(world, "terrain_biome.land");
    ecs_entity_t warm = ecs_lookup(world, "terrain_biome.warm_color");
    test_assert(terrain != 0);
    test_assert(warm != 0);

    const TerrainStatus *status = NULL;
    int32_t i, k, c;
    for (i = 0; i < 300; i ++) {
        ecs_progress(world, 1.0f / 60.0f);
        box_render_sync(world);
        status = ecs_get(world, terrain, TerrainStatus);
        if (i > 3 && status && !status->pending && status->drawn) {
            break;
        }
    }

    test_assert(status != NULL);
    test_int(status->pending, 0);
    unsigned char colors[2][2][3];
    const char *files[2] = { "terrain_cache_before.png", "terrain_cache_after.png" };
    for (k = 0; k < 2; k ++) {
        if (k) {
            ecs_set(world, warm, TexConstant, {.value = {0.1f, 0.8f, 0.1f, 1}});
        }

        for (i = 0; i < 120; i ++) {
            ecs_progress(world, 1.0f / 60.0f);
            box_render_sync(world);
        }

        ecs_set(world, capture, Surface, {.width = 128, .height = 96, .resolution_scale = 1,
            .write_to_file = ECS_CONST_CAST(char*, files[k])});
        ecs_progress(world, 1.0f / 60.0f);
        box_render_sync(world);
        path = flecs_asprintf("%s/%s", ecs_singleton_get(world, AppStatus)->tmp_dir,
            files[k]);
        int w = 0, h = 0, n = 0;
        unsigned char *px = stbi_load(path, &w, &h, &n, 4);
        ecs_os_free(path);
        test_assert(px != NULL);
        test_int(w, 128);
        test_int(h, 96);
        for (i = 0; i < 2; i ++) {
            for (c = 0; c < 3; c ++) {
                colors[k][i][c] = px[(48 * 128 + 32 + i * 64) * 4 + c];
            }
        }

        stbi_image_free(px);
    }

    int32_t was = colors[0][0][0] > colors[0][0][2] ? 0 : 1, other = 1 - was;
    test_assert(colors[0][was][0] > colors[0][was][2] + 15);
    test_assert(colors[1][was][1] > colors[1][was][0] + 15);
    test_assert(colors[1][was][1] > colors[1][was][2] + 15);
    for (c = 0; c < 3; c ++) {
        test_assert(abs((int32_t)colors[1][other][c] - (int32_t)colors[0][other][c]) <= 3);
    }

    box_render_gpu_stats_t stats;
    test_bool(box_render_gpu_stats(world, &stats), true);
    test_int(stats.count.errors, 0);
    ecs_fini(world);
}

void TerrainBiome_resolve_matches_reference(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    ecs_entity_t capture = ecs_entity(world, { .name = "capture" });
    ecs_set(world, capture, Surface, {.width = 128, .height = 96, .resolution_scale = 1});
    char *path = box_app_locate("test/assets/terrain/biome_resolve.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    ecs_entity_t terrain = ecs_lookup(world, "terrain_resolve.land");
    test_assert(terrain != 0);

    const TerrainStatus *status = NULL;
    int32_t i, k, count = 0;
    for (i = 0; i < 300; i ++) {
        ecs_progress(world, 1.0f / 60.0f);
        box_render_sync(world);
        status = ecs_get(world, terrain, TerrainStatus);
        if (i > 3 && status && !status->pending && status->drawn) {
            break;
        }
    }

    test_assert(status != NULL);
    test_int(status->pending, 0);
    box_terrain_tile_t *const *tiles = box_terrain_tiles(world, terrain, &count);
    ecs_entity_t picked[2] = {0};
    int32_t found = 0;
    for (i = 0; i < count && found < 2; i ++) {
        if (tiles[i]->shape.level == 0 && tiles[i]->shape.palette && tiles[i]->drawn) {
            picked[found ++] = tiles[i]->shape.texture;
        }
    }

    test_int(found, 2);
    for (k = 0; k < 2; k ++) {
        tiles = box_terrain_tiles(world, terrain, &count);
        for (i = 0; i < count && tiles[i]->shape.texture != picked[k]; i ++) { }
        test_assert(i < count);
        int32_t j;
        for (j = 0; j < tiles[i]->shape.rule_count; j ++) {
            ecs_set(world, tiles[i]->shape.rules[j], TextureReadback, {.keep = true});
            ecs_set(world, tiles[i]->shape.coarse_rules[j], TextureReadback, {.keep = true});
        }
    }

    for (i = 0; i < 120; i ++) {
        ecs_progress(world, 1.0f / 60.0f);
        box_render_sync(world);
    }

    const TerrainPalette *palette = ecs_get(world, terrain, TerrainPalette);
    test_assert(palette != NULL);
    test_assert(palette->count >= 5);
    status = ecs_get(world, terrain, TerrainStatus);
    printf("over budget %d of %d drawn\n", status->over_budget, status->drawn);
    test_assert(status->over_budget > 0);
    int32_t ids_same = 0, ids_total = 0, weights_checked = 0, worst = 0;
    for (k = 0; k < 2; k ++) {
        tiles = box_terrain_tiles(world, terrain, &count);
        for (i = 0; i < count && tiles[i]->shape.texture != picked[k]; i ++) { }
        test_assert(i < count);
        const TerrainTile *shape = &tiles[i]->shape;
        int32_t res = 33, cell = box_terrain_cell_intervals(res), j, level;
        test_int(cell, 8);
        ecs_vec_t reads = {0};
        box_render_terrain_control_read_t got = {0};
        test_bool(box_render_gpu_terrain_control_read(world, (uint32_t)shape->slot), true);
        for (j = 0; j < 60 && !got.texels; j ++) {
            ecs_progress(world, 1.0f / 60.0f);
            box_render_sync(world);
            box_render_gpu_terrain_control_reads(world, &reads);
            int32_t r;
            for (r = 0; r < ecs_vec_count(&reads); r ++) {
                box_render_terrain_control_read_t *c = ecs_vec_get_t(&reads,
                    box_render_terrain_control_read_t, r);
                if (c->slot == (uint32_t)shape->slot && !got.texels) {
                    got = *c;
                } else {
                    ecs_os_free(c->texels);
                }
            }
        }

        ecs_vec_fini_t(NULL, &reads, box_render_terrain_control_read_t);
        test_assert(got.texels != NULL);
        test_int(got.cell, cell);
        int32_t n = (res - 1) / cell, side = cell + 1, coarse = n / 2;
        test_int(got.cells, n);
        for (level = 0; level < 2; level ++) {
            int32_t cells = level ? coarse : n;
            int32_t texels = box_terrain_resolve_texels(cells, cell);
            const ecs_entity_t *rules = level ? shape->coarse_rules : shape->rules;
            uint8_t *images = ecs_os_calloc_n(uint8_t, shape->rule_count * texels * texels * 4);
            for (j = 0; j < shape->rule_count; j ++) {
                box_texture_copy_t copy;
                test_bool(box_texture_readback(world, rules[j], &copy), true);
                test_int(copy.width, texels);
                test_int(copy.height, texels);
                test_int(copy.format, ReadbackRGBA8);
                ecs_os_memcpy(&images[j * texels * texels * 4], copy.data, texels * texels * 4);
            }

            uint8_t *raw = ecs_os_calloc_n(uint8_t, texels * texels * BOX_TERRAIN_MATERIALS);
            box_terrain_stack(palette->ops, palette->layers, palette->fallback, images,
                shape->rule_count, texels, raw);
            box_terrain_control_t c = { .cells = cells, .cell = cell };
            box_terrain_control_resolve(raw, palette->fallback, &c);
            int32_t wx = level ? side * n : 0;
            int32_t ix = level ? side * n + n : side * n, iy = side * coarse;
            int32_t kx, kz, t, q;
            for (kz = 0; kz < cells; kz ++) {
                for (kx = 0; kx < cells; kx ++) {
                    const uint8_t *gpu_ids = &got.texels[((iy + kz) * got.width + ix + kx) * 4];
                    const uint8_t *ref_ids = &c.ids[(kz * cells + kx) * 4];
                    bool same = !memcmp(gpu_ids, ref_ids, 4);
                    ids_same += same;
                    ids_total ++;
                    for (t = 0; same && t < side * side; t ++) {
                        const float *w = &c.weights[((size_t)(kz * cells + kx) *
                            (size_t)(side * side) + (size_t)t) * 4];
                        uint8_t bytes[3];
                        box_terrain_control_quantize(w, bytes);
                        int32_t x = wx + kx * side + t % side, y = kz * side + t / side;
                        const uint8_t *px = &got.texels[(y * got.width + x) * 4];
                        for (q = 0; q < 3; q ++) {
                            int32_t d = abs((int32_t)px[q] - (int32_t)bytes[q]);
                            worst = d > worst ? d : worst;
                        }

                        weights_checked ++;
                    }
                }
            }

            box_terrain_control_fini(&c);
            ecs_os_free(raw);
            ecs_os_free(images);
        }

        ecs_os_free(got.texels);
    }

    printf("ids %d / %d, weights %d, worst %d\n", ids_same, ids_total, weights_checked, worst);
    test_assert(ids_same * 100 >= ids_total * 97);
    test_assert(weights_checked > 0);
    test_assert(worst <= 3);

    box_render_gpu_stats_t stats;
    test_bool(box_render_gpu_stats(world, &stats), true);
    test_int(stats.count.errors, 0);
    ecs_fini(world);
}

void TerrainBiome_areas_match_reference(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    ecs_entity_t capture = ecs_entity(world, { .name = "capture" });
    ecs_set(world, capture, Surface, {.width = 128, .height = 96, .resolution_scale = 1});
    char *path = box_app_locate("test/assets/terrain/areas.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    ecs_entity_t terrain = ecs_lookup(world, "terrain_areas.land");
    test_assert(terrain != 0);

    const TerrainStatus *status = NULL;
    int32_t i, k, count = 0;
    for (i = 0; i < 300; i ++) {
        ecs_progress(world, 1.0f / 60.0f);
        box_render_sync(world);
        status = ecs_get(world, terrain, TerrainStatus);
        if (i > 3 && status && !status->pending && status->drawn) {
            break;
        }
    }

    test_assert(status != NULL);
    test_int(status->pending, 0);
    box_terrain_tile_t *const *tiles = box_terrain_tiles(world, terrain, &count);
    ecs_entity_t picked[2] = {0};
    int32_t found = 0;
    for (i = 0; i < count && found < 2; i ++) {
        bool modes = false;
        int32_t a;
        for (a = 0; a < tiles[i]->area_count; a ++) {
            modes |= tiles[i]->areas[a] == ecs_lookup(world, "terrain_areas.land.road") ||
                tiles[i]->areas[a] == ecs_lookup(world, "terrain_areas.land.yard");
        }

        if (tiles[i]->shape.level == 0 && tiles[i]->shape.palette && tiles[i]->drawn &&
            tiles[i]->area_count >= 3 && (found || modes))
        {
            picked[found ++] = tiles[i]->shape.texture;
        }
    }

    test_int(found, 2);
    for (k = 0; k < 2; k ++) {
        tiles = box_terrain_tiles(world, terrain, &count);
        for (i = 0; i < count && tiles[i]->shape.texture != picked[k]; i ++) { }
        test_assert(i < count);
        int32_t j;
        for (j = 0; j < tiles[i]->shape.rule_count; j ++) {
            ecs_set(world, tiles[i]->shape.rules[j], TextureReadback, {.keep = true});
            ecs_set(world, tiles[i]->shape.coarse_rules[j], TextureReadback, {.keep = true});
        }
    }

    for (i = 0; i < 120; i ++) {
        ecs_progress(world, 1.0f / 60.0f);
        box_render_sync(world);
    }

    const TerrainPalette *palette = ecs_get(world, terrain, TerrainPalette);
    test_assert(palette != NULL);
    test_assert(palette->count >= 6);
    int32_t ids_same = 0, ids_total = 0, weights_checked = 0, worst = 0;
    for (k = 0; k < 2; k ++) {
        tiles = box_terrain_tiles(world, terrain, &count);
        for (i = 0; i < count && tiles[i]->shape.texture != picked[k]; i ++) { }
        test_assert(i < count);
        const TerrainTile *shape = &tiles[i]->shape;
        int32_t res = 33, cell = box_terrain_cell_intervals(res), j, level;
        test_int(cell, 8);
        ecs_vec_t reads = {0};
        box_render_terrain_control_read_t got = {0};
        test_bool(box_render_gpu_terrain_control_read(world, (uint32_t)shape->slot), true);
        for (j = 0; j < 60 && !got.texels; j ++) {
            ecs_progress(world, 1.0f / 60.0f);
            box_render_sync(world);
            box_render_gpu_terrain_control_reads(world, &reads);
            int32_t r;
            for (r = 0; r < ecs_vec_count(&reads); r ++) {
                box_render_terrain_control_read_t *c = ecs_vec_get_t(&reads,
                    box_render_terrain_control_read_t, r);
                if (c->slot == (uint32_t)shape->slot && !got.texels) {
                    got = *c;
                } else {
                    ecs_os_free(c->texels);
                }
            }
        }

        ecs_vec_fini_t(NULL, &reads, box_render_terrain_control_read_t);
        test_assert(got.texels != NULL);
        test_int(got.cell, cell);
        int32_t n = (res - 1) / cell, side = cell + 1, coarse = n / 2;
        test_int(got.cells, n);
        for (level = 0; level < 2; level ++) {
            int32_t cells = level ? coarse : n;
            int32_t texels = box_terrain_resolve_texels(cells, cell);
            const ecs_entity_t *rules = level ? shape->coarse_rules : shape->rules;
            uint8_t *images = ecs_os_calloc_n(uint8_t, shape->rule_count * texels * texels * 4);
            for (j = 0; j < shape->rule_count; j ++) {
                box_texture_copy_t copy;
                test_bool(box_texture_readback(world, rules[j], &copy), true);
                test_int(copy.width, texels);
                test_int(copy.height, texels);
                test_int(copy.format, ReadbackRGBA8);
                ecs_os_memcpy(&images[j * texels * texels * 4], copy.data, texels * texels * 4);
            }

            uint8_t *raw = ecs_os_calloc_n(uint8_t, texels * texels * BOX_TERRAIN_MATERIALS);
            const box_terrain_stack_t *stack = box_terrain_tile_stack(world, shape);
            test_assert(stack != NULL);
            test_int(stack->images, shape->rule_count);
            box_terrain_stack_run(stack, images, texels, raw);
            int32_t op, composites = 0;
            for (op = 0; op < stack->count; op ++) {
                composites += (stack->ops[op] >> BOX_TERRAIN_OP_KIND & 3u) == 2u;
            }

            test_assert(composites >= 3);

            box_terrain_control_t c = { .cells = cells, .cell = cell };
            box_terrain_control_resolve(raw, palette->fallback, &c);
            int32_t wx = level ? side * n : 0;
            int32_t ix = level ? side * n + n : side * n, iy = side * coarse;
            int32_t kx, kz, t, q;
            for (kz = 0; kz < cells; kz ++) {
                for (kx = 0; kx < cells; kx ++) {
                    const uint8_t *gpu_ids = &got.texels[((iy + kz) * got.width + ix + kx) * 4];
                    const uint8_t *ref_ids = &c.ids[(kz * cells + kx) * 4];
                    bool same = !memcmp(gpu_ids, ref_ids, 4);
                    ids_same += same;
                    ids_total ++;
                    for (t = 0; same && t < side * side; t ++) {
                        const float *w = &c.weights[((size_t)(kz * cells + kx) *
                            (size_t)(side * side) + (size_t)t) * 4];
                        uint8_t bytes[3];
                        box_terrain_control_quantize(w, bytes);
                        int32_t x = wx + kx * side + t % side, y = kz * side + t / side;
                        const uint8_t *px = &got.texels[(y * got.width + x) * 4];
                        for (q = 0; q < 3; q ++) {
                            int32_t d = abs((int32_t)px[q] - (int32_t)bytes[q]);
                            worst = d > worst ? d : worst;
                        }

                        weights_checked ++;
                    }
                }
            }

            box_terrain_control_fini(&c);
            ecs_os_free(raw);
            ecs_os_free(images);
        }

        ecs_os_free(got.texels);
    }

    printf("ids %d / %d, weights %d, worst %d\n", ids_same, ids_total, weights_checked, worst);
    test_assert(ids_same > 0);
    test_assert(ids_same * 100 >= ids_total * 97);
    test_assert(weights_checked > 0);
    test_assert(worst <= 3);

    box_render_gpu_stats_t stats;
    test_bool(box_render_gpu_stats(world, &stats), true);
    test_int(stats.count.errors, 0);
    ecs_fini(world);
}

void TerrainBiome_cache_codecs_match(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    ecs_entity_t capture = ecs_entity(world, { .name = "capture" });
    ecs_set(world, capture, Surface, {.width = 128, .height = 96, .resolution_scale = 1});
    char *path = box_app_locate("test/assets/terrain/biome.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    ecs_entity_t terrain = ecs_lookup(world, "terrain_biome.land");
    test_assert(terrain != 0);

    const char *files[2] = { "terrain_cache_codec.png", "terrain_cache_plain.png" };
    box_render_texture_codec_t codecs[2] = {0};
    unsigned char *px[2] = {0};
    box_render_gpu_device_t device = {0};
    box_render_gpu_stats_t stats = {0};
    int32_t i, k;
    for (k = 0; k < 2; k ++) {
        if (k) {
            box_render_gpu_options_t options;
            test_bool(box_render_gpu_get_options(world, &options), true);
            options.palette_codec = BOX_RENDER_CODEC_NONE;
            test_bool(box_render_gpu_set_options(world, &options), true);
        }

        const TerrainStatus *status = NULL;
        for (i = 0; i < 300; i ++) {
            ecs_progress(world, 1.0f / 60.0f);
            box_render_sync(world);
            status = ecs_get(world, terrain, TerrainStatus);
            if (i > 60 && status && !status->pending && status->drawn) {
                break;
            }
        }

        ecs_set(world, capture, Surface, {.width = 128, .height = 96, .resolution_scale = 1,
            .write_to_file = ECS_CONST_CAST(char*, files[k])});
        ecs_progress(world, 1.0f / 60.0f);
        box_render_sync(world);
        test_bool(box_render_gpu_stats(world, &stats), true);
        codecs[k] = stats.gauge.terrain_cache_codec;
        test_assert(stats.gauge.terrain_cache_bytes > 0);
        path = flecs_asprintf("%s/%s", ecs_singleton_get(world, AppStatus)->tmp_dir, files[k]);
        int w = 0, h = 0, n = 0;
        px[k] = stbi_load(path, &w, &h, &n, 4);
        ecs_os_free(path);
        test_assert(px[k] != NULL);
        test_int(w, 128);
        test_int(h, 96);
    }

    test_bool(box_render_gpu_device(world, &device), true);
    test_int(codecs[0], box_render_texture_codec_select(BOX_RENDER_CODEC_AUTO,
        device.texture_bc, device.texture_astc));
    test_int(codecs[1], BOX_RENDER_CODEC_NONE);
    int64_t error = 0;
    for (i = 0; i < 128 * 96 * 4; i ++) {
        if ((i & 3) != 3) {
            error += abs((int32_t)px[0][i] - (int32_t)px[1][i]);
        }
    }

    printf("mean error %.3f\n", (double)error / (128.0 * 96.0 * 3.0));
    test_assert(error <= 128 * 96 * 3 * 2);
    stbi_image_free(px[0]);
    stbi_image_free(px[1]);
    test_int(stats.count.errors, 0);
    ecs_fini(world);
}

void TerrainBiome_cache_pool_shrinks(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    ecs_entity_t capture = ecs_entity(world, { .name = "capture" });
    ecs_set(world, capture, Surface, {.width = 2048, .height = 1536, .resolution_scale = 1});
    char *path = box_app_locate("test/assets/terrain/biome.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    ecs_entity_t terrain = ecs_lookup(world, "terrain_biome.land");
    test_assert(terrain != 0);

    box_render_gpu_stats_t stats = {0};
    int32_t i;
    for (i = 0; i < 120; i ++) {
        ecs_progress(world, 1.0f / 60.0f);
        box_render_sync(world);
    }

    test_bool(box_render_gpu_stats(world, &stats), true);
    int64_t large = stats.gauge.terrain_cache_bytes;
    ecs_set(world, capture, Surface, {.width = 64, .height = 48, .resolution_scale = 1});
    for (i = 0; i < 240; i ++) {
        ecs_progress(world, 1.0f / 60.0f);
        box_render_sync(world);
    }

    test_bool(box_render_gpu_stats(world, &stats), true);
    printf("pool bytes %lld then %lld\n", (long long)large,
        (long long)stats.gauge.terrain_cache_bytes);
    test_assert(stats.gauge.terrain_cache_bytes > 0);
    test_assert(stats.gauge.terrain_cache_bytes < large);
    test_int(stats.count.errors, 0);
    ecs_fini(world);
}

void TerrainBiome_cache_budget_respected(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    app->async_loads = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    ecs_entity_t capture = ecs_entity(world, { .name = "capture" });
    ecs_set(world, capture, Surface, {.width = 1024, .height = 768, .resolution_scale = 1});
    char *path = box_app_locate("test/assets/terrain/biome.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);

    box_render_gpu_options_t options;
    test_bool(box_render_gpu_get_options(world, &options), true);
    test_assert(options.terrain_bake_ms > 0.0f);
    options.terrain_bake_ms = 1e-4f;
    test_bool(box_render_gpu_set_options(world, &options), true);

    box_render_gpu_stats_t stats = {0};
    int32_t i, most = 0, baked = 0, frames = 0;
    for (i = 0; i < 400; i ++) {
        ecs_progress(world, 1.0f / 60.0f);
        box_render_sync(world);
        test_bool(box_render_gpu_stats(world, &stats), true);
        const box_render_gpu_gauges_t *g = &stats.gauge;
        if (!g->terrain_cache_baked) {
            continue;
        }

        test_assert(g->terrain_cache_page_ms > 0.0f);
        test_assert(g->terrain_cache_fixed_ms >= 0.0f);
        if (g->terrain_cache_pinned) {
            test_assert(g->terrain_cache_baked <= g->terrain_cache_pinned + 1);
        } else {
            test_int(g->terrain_cache_baked, 1);
            test_int(g->terrain_cache_budget, 1);
            frames ++;
        }

        most = g->terrain_cache_wanted > most ? g->terrain_cache_wanted : most;
        baked += g->terrain_cache_baked;
    }

    printf("wanted %d, baked %d, frames within the budget %d\n", most, baked, frames);
    test_assert(most > 8);
    test_assert(frames > 8);

    options.terrain_bake_ms = 1.0f;
    test_bool(box_render_gpu_set_options(world, &options), true);
    ecs_set(world, capture, Surface, {.width = 2048, .height = 1536, .resolution_scale = 1});
    for (i = 0; i < 120; i ++) {
        ecs_progress(world, 1.0f / 60.0f);
        box_render_sync(world);
        test_bool(box_render_gpu_stats(world, &stats), true);
        const box_render_gpu_gauges_t *g = &stats.gauge;
        if (g->terrain_cache_baked > 1 && !g->terrain_cache_pinned) {
            test_assert(g->terrain_cache_baked <= g->terrain_cache_budget);
            test_assert(g->terrain_cache_fixed_ms +
                g->terrain_cache_page_ms * (float)g->terrain_cache_baked <= 1.0f + 1e-4f);
        }
    }

    test_int(stats.count.errors, 0);
    ecs_fini(world);
}

void TerrainBiome_cache_view_refinement(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    ecs_entity_t capture = ecs_entity(world, { .name = "capture" });
    ecs_set(world, capture, Surface, {.width = 80, .height = 60, .resolution_scale = 1});
    char *path = box_app_locate("test/assets/terrain/biome.flecs");
    test_assert(path != NULL);
    test_int(ecs_script_run_file(world, path), 0);
    ecs_os_free(path);
    for (int i = 0; i < 100; i ++) {
        ecs_progress(world, 1.0f / 60.0f);
        box_render_sync(world);
    }

    box_render_gpu_stats_t stats = {0};
    test_assert(box_render_gpu_stats(world, &stats));
    test_int(stats.gauge.terrain_cache_baked, 0);
    int coarse = stats.gauge.terrain_cache_wanted;
    test_assert(coarse > 0);
    box_render_gpu_options_t options;
    test_assert(box_render_gpu_get_options(world, &options));
    options.terrain_bake_ms = 1e-4f;
    test_assert(box_render_gpu_set_options(world, &options));
    ecs_set(world, capture, Surface, {.width = 640, .height = 480, .resolution_scale = 1});
    int baked = 0;
    for (int i = 0; i < 32; i ++) {
        ecs_progress(world, 1.0f / 60.0f);
        box_render_sync(world);
        test_assert(box_render_gpu_stats(world, &stats));
        test_int(stats.gauge.terrain_cache_pinned, 0);
        test_assert(stats.gauge.terrain_cache_baked <= 1);
        baked += stats.gauge.terrain_cache_baked;
    }

    test_assert(baked > 1);
    test_assert(stats.gauge.terrain_cache_wanted > coarse);
    options.terrain_bake_ms = 1;
    test_assert(box_render_gpu_set_options(world, &options));
    for (int i = 0; i < 120; i ++) {
        ecs_progress(world, 1.0f / 60.0f);
        box_render_sync(world);
    }

    test_assert(box_render_gpu_stats(world, &stats));
    test_int(stats.gauge.terrain_cache_baked, 0);
    test_int(stats.count.errors, 0);
    ecs_fini(world);
}

void TerrainBiome_cache_pinned_first_frame(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    app->async_loads = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    ecs_entity_t capture = ecs_entity(world, { .name = "capture" });
    ecs_set(world, capture, Surface, {.width = 256, .height = 192, .resolution_scale = 1});
    char *path = box_app_locate("test/assets/terrain/biome.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);

    box_render_gpu_options_t options;
    test_bool(box_render_gpu_get_options(world, &options), true);
    options.terrain_bake_ms = 1e-4f;
    test_bool(box_render_gpu_set_options(world, &options), true);

    box_render_gpu_stats_t stats = {0};
    int32_t i, first = -1, pinned = 0;
    for (i = 0; i < 300 && first < 0; i ++) {
        ecs_progress(world, 1.0f / 60.0f);
        box_render_sync(world);
        test_bool(box_render_gpu_stats(world, &stats), true);
        if (stats.gauge.terrain_cache_baked) {
            first = i;
            pinned = stats.gauge.terrain_cache_pinned;
            test_assert(stats.gauge.terrain_cache_baked >= pinned);
            test_int(stats.gauge.terrain_cache_budget, 1);
        }
    }

    test_assert(first >= 0);
    printf("pinned pages %d baked in the first packet\n", pinned);
    test_assert(pinned > 1);
    for (i = 0; i < 60; i ++) {
        ecs_progress(world, 1.0f / 60.0f);
        box_render_sync(world);
        test_bool(box_render_gpu_stats(world, &stats), true);
        if (stats.gauge.terrain_cache_pinned) {
            test_assert(stats.gauge.terrain_cache_baked >= stats.gauge.terrain_cache_pinned);
        } else {
            test_assert(stats.gauge.terrain_cache_baked <= 1);
        }
    }

    test_int(stats.count.errors, 0);
    ecs_fini(world);
}

void TerrainBiome_cache_idle_bakes_nothing(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    app->async_loads = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    ecs_entity_t capture = ecs_entity(world, { .name = "capture" });
    ecs_set(world, capture, Surface, {.width = 256, .height = 192, .resolution_scale = 1});
    char *path = box_app_locate("test/assets/terrain/biome.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);

    box_render_gpu_stats_t stats = {0};
    int32_t i, baked = 0;
    for (i = 0; i < 240; i ++) {
        ecs_progress(world, 1.0f / 60.0f);
        box_render_sync(world);
        test_bool(box_render_gpu_stats(world, &stats), true);
        baked += stats.gauge.terrain_cache_baked;
    }

    test_assert(baked > 0);
    for (i = 0; i < 60; i ++) {
        ecs_progress(world, 1.0f / 60.0f);
        box_render_sync(world);
        test_bool(box_render_gpu_stats(world, &stats), true);
        test_assert(stats.gauge.terrain_cache_wanted > 0);
        test_int(stats.gauge.terrain_cache_baked, 0);
    }

    test_int(stats.count.errors, 0);
    ecs_fini(world);
}

void TerrainBiome_packed_lane_groups(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    ecs_entity_t capture = ecs_entity(world, { .name = "capture" });
    ecs_set(world, capture, Surface, {.width = 128, .height = 96, .resolution_scale = 1});
    char *path = box_app_locate("test/assets/terrain/biome_resolve.flecs");
    test_assert(path != NULL);
    test_int(ecs_script_run_file(world, path), 0);
    ecs_os_free(path);
    ecs_entity_t land = ecs_lookup(world, "terrain_resolve.land");
    ecs_entity_t biome = ecs_get(world, land, Terrain)->biome;
    ecs_entity_t image = ecs_lookup(world, "terrain_resolve.a0");
    ecs_entity_t materials[64];
    for (int i = 0; i < 64; i ++) {
        materials[i] = ecs_new(world);
        ecs_set(world, materials[i], PbrTextures, {.albedo = image});
        ecs_set(world, materials[i], TerrainMaterial, {.size = 2});
    }
    int counts[] = {12, 17, 33, 64, 12, 12};
    for (int k = 0; k < 6; k ++) {
        int expected[] = {0, 1, k == 4 ? 4 : 2, k == 4 ? 5 : 3};
        Biome *b = ecs_get_mut(world, biome, Biome);
        ecs_vec_clear(&b->layers);
        for (int i = 0; i < counts[k]; i ++) {
            *ecs_vec_append_t(NULL, &b->layers, BiomeLayer) = (BiomeLayer){
                .material = materials[i], .blend = BlendAdd,
                .amount = i < 2 || i == expected[2] || i == expected[3] ? 1 :
                    k == 5 && i == 4 ? 0.6f : 0.05f };
        }
        ecs_modified(world, biome, Biome);
        const TerrainStatus *status = NULL;
        for (int i = 0; i < 300; i ++) {
            ecs_progress(world, 1.0f / 60.0f);
            box_render_sync(world);
            status = ecs_get(world, land, TerrainStatus);
            if (i > 8 && status && !status->pending && status->drawn) {
                break;
            }
        }
        test_assert(status && status->drawn && !status->pending);
        test_int(ecs_get(world, land, TerrainPalette)->count, counts[k]);
        int count;
        box_terrain_tile_t *const *tiles = box_terrain_tiles(world, land, &count);
        int i = 0;
        while (i < count && !tiles[i]->drawn) {
            i ++;
        }
        test_assert(i < count);
        uint32_t slot = (uint32_t)tiles[i]->shape.slot;
        test_assert(box_render_gpu_terrain_control_read(world, slot));
        ecs_vec_t reads = {0};
        for (i = 0; i < 60 && !ecs_vec_count(&reads); i ++) {
            ecs_progress(world, 1.0f / 60.0f);
            box_render_sync(world);
            box_render_gpu_terrain_control_reads(world, &reads);
        }
        test_int(ecs_vec_count(&reads), 1);
        box_render_terrain_control_read_t *got = ecs_vec_first(&reads);
        test_uint(got->slot, slot);
        for (int level = 0; level < 2; level ++) {
            int cells = got->cells >> level;
            int x = (got->cell + 1 + level) * got->cells;
            int y = (got->cell + 1) * (got->cells / 2);
            for (int z = 0; z < cells; z ++) {
                for (int j = 0; j < cells; j ++) {
                    const uint8_t *ids = &got->texels[((y + z) * got->width + x + j) * 4];
                    for (int lane = 0; lane < 4; lane ++) {
                        test_int(ids[lane], expected[lane]);
                    }
                }
            }
        }
        ecs_os_free(got->texels);
        ecs_vec_fini_t(NULL, &reads, box_render_terrain_control_read_t);
    }
    ecs_fini(world);
}

void TerrainBiome_noise_parameters(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    ecs_entity_t capture = ecs_entity(world, { .name = "capture" });
    ecs_set(world, capture, Surface, {.width = 128, .height = 96, .resolution_scale = 1});
    char *path = box_app_locate("test/assets/terrain/biome.flecs");
    test_assert(path != NULL);
    test_int(ecs_script_run_file(world, path), 0);
    ecs_os_free(path);
    ecs_entity_t land = ecs_lookup(world, "terrain_biome.land");
    ecs_entity_t biome = ecs_get(world, land, Terrain)->biome;
    box_render_gpu_stats_t initial = {0};
    for (int k = 0; k < 3; k ++) {
        Biome *b = ecs_get_mut(world, biome, Biome);
        BiomeLayer *layer = ecs_vec_get_t(&b->layers, BiomeLayer, 1);
        layer->noise = (BiomeNoise){.scale = k == 1 ? 12 : 0, .threshold = 2, .seed = k};
        layer->amount = k == 1 ? 0.75f : 1.0f;
        ecs_modified(world, biome, Biome);
        for (int i = 0; i < 90; i ++) {
            ecs_progress(world, 1.0f / 60.0f);
            box_render_sync(world);
        }
        ecs_set(world, capture, Surface, {.width = 128, .height = 96, .resolution_scale = 1,
            .write_to_file = "biome_noise.png"});
        ecs_progress(world, 1.0f / 60.0f);
        box_render_sync(world);
        box_render_gpu_stats_t stats;
        test_assert(box_render_gpu_stats(world, &stats));
        test_int(stats.count.errors, 0);
        if (k == 0) {
            initial = stats;
        } else {
            test_int(stats.count.compiles, initial.count.compiles);
            test_int(stats.count.pipelines, initial.count.pipelines);
        }
        path = flecs_asprintf("%s/biome_noise.png", ecs_singleton_get(world, AppStatus)->tmp_dir);
        int w, h, n;
        unsigned char *px = stbi_load(path, &w, &h, &n, 4);
        ecs_os_free(path);
        test_assert(px != NULL);
        test_int(w, 128);
        test_int(h, 96);
        int warm = 0;
        for (int x = 32; x <= 96; x += 64) {
            const unsigned char *color = &px[(48 * w + x) * 4];
            warm += color[0] > color[2] + 15;
        }
        test_int(warm, k == 1 ? 2 : 1);
        stbi_image_free(px);
    }
    ecs_fini(world);
}

void TerrainBiome_first_paint_programs(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    ecs_entity_t surface = ecs_new(world);
    ecs_set(world, surface, Surface, {.width = 128, .height = 96, .resolution_scale = 1});
    char *path = box_app_locate("test/assets/terrain/areas.flecs");
    test_assert(path != NULL);
    test_int(ecs_script_run_file(world, path), 0);
    ecs_os_free(path);
    ecs_entity_t land = ecs_lookup(world, "terrain_areas.land");
    ecs_entity_t biome = ecs_lookup(world, "terrain_areas.land.sprinkle");
    ecs_entity_t paint = ecs_new_w_pair(world, EcsChildOf, land);
    ecs_set(world, paint, TerrainPaint, {0});
    ecs_set(world, paint, TerrainArea, {.biome = biome, .priority = 5, .opacity = 1});
    box_render_gpu_stats_t stats[2];
    for (int k = 0; k < 2; k ++) {
        if (k) {
            test_bool(box_terrain_paint_stroke(world, paint, 0, -8, -8, 4, 1), true);
        }

        for (int i = 0; i < 24; i ++) {
            ecs_progress(world, 1.0f / 60.0f);
            box_render_sync(world);
        }

        const TerrainStatus *status = ecs_get(world, land, TerrainStatus);
        test_assert(status && !status->pending && status->drawn);
        int32_t count = 0;
        box_terrain_tile_t *const *tiles = box_terrain_tiles(world, land, &count);
        bool found = false;
        for (int32_t i = 0; i < count; i ++) {
            for (int32_t j = 0; j < tiles[i]->area_count; j ++) {
                found |= tiles[i]->areas[j] == paint;
            }
        }
        test_bool(found, k != 0);
        test_bool(box_render_gpu_stats(world, &stats[k]), true);
    }
    test_int(stats[1].count.compiles, stats[0].count.compiles);
    test_assert(stats[1].count.texture_graph_evaluations > stats[0].count.texture_graph_evaluations);
    ecs_fini(world);
}

void TerrainBiome_sustained_rule_updates(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    ecs_entity_t surface = ecs_new(world);
    ecs_set(world, surface, Surface, {.width = 128, .height = 96, .resolution_scale = 1});
    char *path = box_app_locate("test/assets/terrain/areas.flecs");
    test_assert(path != NULL);
    test_int(ecs_script_run_file(world, path), 0);
    ecs_os_free(path);
    ecs_entity_t land = ecs_lookup(world, "terrain_areas.land");
    ecs_entity_t biome = ecs_lookup(world, "terrain_areas.land.sprinkle");
    for (int i = 0; i < 60; i ++) {
        ecs_progress(world, 1.0f / 60.0f);
        box_render_sync(world);
    }
    const TerrainStatus *status = ecs_get(world, land, TerrainStatus);
    test_assert(status && !status->pending && status->drawn);
    ecs_entity_t area = ecs_new_w_pair(world, EcsChildOf, land);
    ecs_set(world, area, Rectangle, {.size = {8, 8}});
    ecs_set(world, area, TerrainArea, {.biome = biome, .priority = 5, .opacity = 1});
    int32_t updates = 0;
    ecs_vec_t results = {0};
    for (int i = 0; i < 48; i ++) {
        ecs_set(world, area, Position, {-16 + i * 0.2, 0, -8});
        ecs_progress(world, 1.0f / 60.0f);
        box_render_sync(world);
        test_bool(box_render_gpu_terrain_resolves(world, &results), true);
        if (i >= 24 && ecs_vec_count(&results)) {
            updates ++;
        }
    }
    ecs_vec_fini_t(NULL, &results, box_render_terrain_resolve_t);
    test_assert(updates >= 12);
    ecs_fini(world);
}

void TerrainBiome_rule_texture_levels(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    ecs_set(world, ecs_new(world), Surface, {.width = 64, .height = 64, .resolution_scale = 1});
    char *path = box_app_locate("test/assets/terrain/biome.flecs");
    test_assert(path != NULL);
    test_int(ecs_script_run_file(world, path), 0);
    ecs_os_free(path);
    ecs_entity_t terrain = ecs_lookup(world, "terrain_biome.land");
    ecs_entity_t albedo = ecs_lookup(world, "terrain_biome.warm_albedo");
    const TerrainStatus *status = NULL;
    for (int32_t i = 0; i < 300; i ++) {
        ecs_progress(world, 1.0f / 60.0f);
        box_render_sync(world);
        status = ecs_get(world, terrain, TerrainStatus);
        if (status && !status->pending && status->drawn) {
            break;
        }
    }
    test_assert(status && !status->pending && status->drawn);
    box_gpu_t *gpu = box_gpu_inspect(world, "TerrainBiome_rule_texture_levels");
    test_assert(gpu != NULL);
    int32_t count, checked = 0;
    box_terrain_tile_t *const *tiles = box_terrain_tiles(world, terrain, &count);
    for (int32_t i = 0; i < count; i ++) {
        const TerrainTile *shape = &tiles[i]->shape;
        if (!tiles[i]->drawn) {
            continue;
        }
        for (int32_t k = 0; k < shape->rule_count; k ++) {
            ecs_entity_t rules[] = {shape->rules[k], shape->coarse_rules[k]};
            for (int32_t j = 0; j < 2; j ++) {
                const TextureEntry *entry = ecs_get(world, rules[j], TextureEntry);
                test_assert(entry != NULL);
                const box_gpu_texture_t *tex = ecs_map_get_deref(&gpu->textures,
                    box_gpu_texture_t, entry->texture->handle);
                test_assert(tex != NULL);
                test_int(tex->mips, 1);
                checked ++;
            }
        }
    }
    test_assert(checked > 0);
    const TextureEntry *entry = ecs_get(world, albedo, TextureEntry);
    test_assert(entry != NULL);
    const box_gpu_texture_t *tex = ecs_map_get_deref(&gpu->textures, box_gpu_texture_t,
        entry->texture->handle);
    test_assert(tex != NULL);
    test_int(tex->mips, 3);
    ecs_fini(world);
}
