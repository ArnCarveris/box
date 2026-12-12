/**
 * @file TerrainBiome.c
 * @brief Tests for the palette of a Terrain with a Biome on the GPU backend: each material shows
 * where its layer weighs the most, and the bake of a tile shades as the tile shades near.
 */

#include <box.h>
#include <bake_test.h>
#include <math.h>
#include <stdlib.h>
#include "render.h"
#include "terrain.h"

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
    test_uint(palette->ids, 0x00000100u);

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
