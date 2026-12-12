/**
 * @file TerrainVariation.c
 * @brief Tests for the TextureVariation of the materials of a Terrain: the weights of the hex
 * tiling sum to 1 and blend without jumps, the normal a corner samples turns with the texture it
 * moves, the stochastic tiling breaks up the repeats of a material and a material without it
 * repeats, and the macro variation varies a flat material over the world.
 *
 * The probe is test/assets/terrain/hex_probe.wgsl, the scene test/assets/terrain/variation.flecs.
 */

#include <box.h>
#include <bake_test.h>
#include <math.h>
#include <stdlib.h>
#include "render.h"
#include "gpu_probes.h"

#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#include <stb_image.h>

void TerrainVariation_hex_weights_sum_to_one(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    ecs_set(world, ecs_new(world), Surface, {.width = 16, .height = 16, .resolution_scale = 1});
    ecs_progress(world, 0);
    box_render_sync(world);

    static float in[256][4], out[256][8];
    uint32_t seed = 12345u;
    int32_t i;
    for (i = 0; i < 256; i ++) {
        seed = seed * 1664525u + 1013904223u;
        in[i][0] = (float)(seed >> 8) / 16777216.0f * 40.0f - 20.0f;
        seed = seed * 1664525u + 1013904223u;
        in[i][1] = (float)(seed >> 8) / 16777216.0f * 40.0f - 20.0f;
        in[i][2] = i < 128 ? 1.0f : 0.5f;
        in[i][3] = i % 2 ? 1.0f : 0.0f;
    }

    char *path = box_app_locate("test/assets/terrain/hex_probe.wgsl");
    test_assert(path != NULL);
    test_bool(box_render_gpu_compute(world, path, in, sizeof(in), out, sizeof(out), 4), true);
    ecs_os_free(path);

    float worst_sum = 0, worst_jump = 0, least = 1;
    for (i = 0; i < 256; i ++) {
        worst_sum = fmaxf(worst_sum, fabsf(out[i][0] - 1.0f));
        worst_sum = fmaxf(worst_sum, fabsf(out[i][3] - 1.0f));
        least = fminf(least, out[i][1]);
        worst_jump = fmaxf(worst_jump, out[i][2]);
    }

    printf("sum off by %g, least %g, jump %g\n", worst_sum, least, worst_jump);
    test_assert(worst_sum < 1e-4f);
    test_assert(least >= 0.0f);
    test_assert(worst_jump < 0.02f);

    box_render_gpu_stats_t stats;
    test_bool(box_render_gpu_stats(world, &stats), true);
    test_int(stats.count.errors, 0);
    ecs_fini(world);
}

void TerrainVariation_hex_normals_turn_with_texture(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    ecs_set(world, ecs_new(world), Surface, {.width = 16, .height = 16, .resolution_scale = 1});
    ecs_progress(world, 0);
    box_render_sync(world);

    static float in[256][4], out[256][8];
    uint32_t seed = 777u;
    int32_t i;
    for (i = 0; i < 256; i ++) {
        seed = seed * 1664525u + 1013904223u;
        in[i][0] = (float)(seed >> 8) / 16777216.0f * 40.0f - 20.0f;
        seed = seed * 1664525u + 1013904223u;
        in[i][1] = (float)(seed >> 8) / 16777216.0f * 40.0f - 20.0f;
        in[i][2] = 1.0f;
        in[i][3] = i < 192 ? 1.0f : 0.0f;
    }

    char *path = box_app_locate("test/assets/terrain/hex_probe.wgsl");
    test_assert(path != NULL);
    test_bool(box_render_gpu_compute(world, path, in, sizeof(in), out, sizeof(out), 4), true);
    ecs_os_free(path);

    float worst = 0, turned = 0, still = 0;
    for (i = 0; i < 256; i ++) {
        worst = fmaxf(worst, out[i][4]);
        if (i < 192) {
            turned = fmaxf(turned, out[i][5]);
        } else {
            still = fmaxf(still, out[i][5]);
        }
    }

    printf("normal off by %g, turned %g, still %g\n", worst, turned, still);
    test_assert(worst < 0.02f);
    test_assert(turned > 2.0f);
    test_assert(still < 1e-5f);

    box_render_gpu_stats_t stats;
    test_bool(box_render_gpu_stats(world, &stats), true);
    test_int(stats.count.errors, 0);
    ecs_fini(world);
}

void TerrainVariation_breaks_repeats(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    ecs_singleton_set(world, Scene, {.terrain.texture_blend = true});
    ecs_singleton_set(world, AmbientLight, {.intensity = 0.5f});
    ecs_entity_t sun = ecs_new(world);
    ecs_set(world, sun, Rotation, {-(float)GLM_PI_2, 0, 0});
    ecs_set(world, sun, DirectionalLight, {.intensity = 2.0f});
    ecs_entity_t capture = ecs_new(world);
    ecs_set(world, capture, Surface, {.width = 128, .height = 96, .resolution_scale = 1});
    char *path = box_app_locate("test/assets/terrain/variation.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    ecs_entity_t camera = ecs_lookup(world, "terrain_variation.camera");
    ecs_entity_t terrain = ecs_lookup(world, "terrain_variation.ground");
    ecs_entity_t kind = ecs_lookup(world, "terrain_variation.mottle");
    test_assert(camera != 0 && terrain != 0 && kind != 0);
    ecs_set(world, ecs_new(world), View, {.camera = camera,
        .clear = {.enabled = true, .color = {255, 0, 255, 255}}});

    const char *files[3] = {"variation_plain.png", "variation_hex.png", "variation_kind.png"};
    float *lum[3];
    int32_t step, i, x, y, s;
    for (step = 0; step < 3; step ++) {
        if (step == 0) {
            ecs_set(world, kind, TerrainMaterial, {.size = 4,
                .variation = {.tiling = 0, .rotation = 1, .macro = 0}});
        } else if (step == 1) {
            ecs_set(world, kind, TerrainMaterial, {.size = 4,
                .variation = {.tiling = 1, .rotation = 1, .macro = 0}});
        } else {
            ecs_set(world, kind, TerrainMaterial, {.size = 4,
                .variation = {.tiling = 0, .rotation = 1, .macro = 0}});
        }

        const TerrainStatus *status = NULL;
        for (i = 0; i < 300; i ++) {
            ecs_progress(world, 1.0f / 60.0f);
            box_render_sync(world);
            status = ecs_get(world, terrain, TerrainStatus);
            if (i > 10 && status && !status->pending && status->drawn) {
                break;
            }
        }

        test_assert(status != NULL && status->drawn > 0);
        ecs_set(world, capture, Surface, {.width = 128, .height = 96,
            .write_to_file = ECS_CONST_CAST(char*, files[step]), .resolution_scale = 1});
        ecs_progress(world, 1.0f / 60.0f);
        box_render_sync(world);
        char *image = flecs_asprintf("%s/%s", ecs_singleton_get(world, AppStatus)->tmp_dir,
            files[step]);
        int w = 0, h = 0, n = 0;
        unsigned char *px = stbi_load(image, &w, &h, &n, 4);
        ecs_os_free(image);
        test_assert(px != NULL);
        test_int(w, 128);
        test_int(h, 96);
        lum[step] = ecs_os_malloc_n(float, 128 * 96);
        for (i = 0; i < 128 * 96; i ++) {
            test_assert(!(px[i * 4] == 255 && px[i * 4 + 1] == 0 && px[i * 4 + 2] == 255));
            lum[step][i] = 0.299f * px[i * 4] + 0.587f * px[i * 4 + 1] + 0.114f * px[i * 4 + 2];
        }

        stbi_image_free(px);
    }

    float diff[3][65] = {{0}};
    int32_t period = 0;
    for (step = 0; step < 3; step ++) {
        for (s = 8; s <= 64; s ++) {
            double sum = 0;
            for (y = 0; y < 96; y ++) {
                for (x = 0; x + s < 128; x ++) {
                    sum += fabsf(lum[step][y * 128 + x] - lum[step][y * 128 + x + s]);
                }
            }

            diff[step][s] = (float)(sum / (96.0 * (128 - s)));
        }
    }

    float mean = 0;
    for (s = 8; s <= 64; s ++) {
        mean += diff[0][s] / 57.0f;
        if (!period || diff[0][s] < diff[0][period]) {
            period = s;
        }
    }

    printf("period %d: plain %g (mean %g), varied %g, kind %g\n", period, diff[0][period],
        mean, diff[1][period], diff[2][period]);

    test_assert(diff[0][period] * 4.0f < mean);
    test_assert(diff[1][period] > diff[0][period] * 4.0f);
    test_assert(diff[2][period] < diff[1][period] * 0.25f);

    box_render_gpu_stats_t stats;
    test_bool(box_render_gpu_stats(world, &stats), true);
    test_int(stats.count.errors, 0);
    for (step = 0; step < 3; step ++) {
        ecs_os_free(lum[step]);
    }

    ecs_fini(world);
}

void TerrainVariation_macro_varies_flat_kind(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    ecs_singleton_set(world, Scene, {.terrain.texture_blend = true});
    ecs_singleton_set(world, AmbientLight, {.intensity = 0.5f});
    ecs_entity_t sun = ecs_new(world);
    ecs_set(world, sun, Rotation, {-(float)GLM_PI_2, 0, 0});
    ecs_set(world, sun, DirectionalLight, {.intensity = 2.0f});
    ecs_entity_t capture = ecs_new(world);
    ecs_set(world, capture, Surface, {.width = 128, .height = 96, .resolution_scale = 1});
    char *path = box_app_locate("test/assets/terrain/variation.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    ecs_entity_t camera = ecs_lookup(world, "terrain_variation.camera");
    ecs_entity_t terrain = ecs_lookup(world, "terrain_variation.ground");
    ecs_entity_t kind = ecs_lookup(world, "terrain_variation.mottle");
    test_assert(camera != 0 && terrain != 0 && kind != 0);
    ecs_set(world, ecs_new(world), View, {.camera = camera,
        .clear = {.enabled = true, .color = {255, 0, 255, 255}}});

    ecs_entity_t gray = ecs_new(world), tex = ecs_new(world);
    ecs_set(world, gray, TexConstant, {.value = {0.5f, 0.5f, 0.5f, 1}});
    ecs_set(world, tex, TextureGraph, {.output = gray, .width = 16});
    ecs_set(world, kind, PbrTextures, {.albedo = tex});

    const char *files[2] = {"variation_flat.png", "variation_macro.png"};
    double spread[2] = {0}, red[2] = {0};
    int32_t step, i;
    for (step = 0; step < 2; step ++) {
        ecs_set(world, kind, TerrainMaterial, {.size = 4, .variation = {.tiling = 1,
            .rotation = 1, .macro = step ? 1.0f : 0.0f, .macro_scale = 8}});
        const TerrainStatus *status = NULL;
        for (i = 0; i < 300; i ++) {
            ecs_progress(world, 1.0f / 60.0f);
            box_render_sync(world);
            status = ecs_get(world, terrain, TerrainStatus);
            if (i > 10 && status && !status->pending && status->drawn) {
                break;
            }
        }

        test_assert(status != NULL && status->drawn > 0);
        ecs_set(world, capture, Surface, {.width = 128, .height = 96,
            .write_to_file = ECS_CONST_CAST(char*, files[step]), .resolution_scale = 1});
        ecs_progress(world, 1.0f / 60.0f);
        box_render_sync(world);
        char *image = flecs_asprintf("%s/%s", ecs_singleton_get(world, AppStatus)->tmp_dir,
            files[step]);
        int w = 0, h = 0, n = 0;
        unsigned char *px = stbi_load(image, &w, &h, &n, 4);
        ecs_os_free(image);
        test_assert(px != NULL);
        double mean = 0, sq = 0, warm = 0;
        for (i = 0; i < w * h; i ++) {
            double l = 0.299 * px[i * 4] + 0.587 * px[i * 4 + 1] + 0.114 * px[i * 4 + 2];
            mean += l;
            sq += l * l;
            warm += abs((int)px[i * 4] - (int)px[i * 4 + 2]);
        }

        mean /= w * h;
        spread[step] = sqrt(fmax(sq / (w * h) - mean * mean, 0.0));
        red[step] = warm / (w * h);
        stbi_image_free(px);
    }

    printf("spread %g -> %g, red minus blue %g -> %g\n", spread[0], spread[1], red[0], red[1]);

    test_assert(spread[0] < 1.0);
    test_assert(spread[1] > 6.0);
    test_assert(red[1] > red[0] + 2.0);

    box_render_gpu_stats_t stats;
    test_bool(box_render_gpu_stats(world, &stats), true);
    test_int(stats.count.errors, 0);
    ecs_fini(world);
}
