/**
 * @file Cascades.c
 * @brief Tests for the shadow cascades of the debug pass of a view (ViewDebug.cascades).
 */

#include <box.h>
#include <bake_test.h>
#include <math.h>
#include <stdlib.h>
#include "render.h"

#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#include <stb_image.h>

void Cascades_off_no_pass(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    int32_t i;

    ecs_singleton_set(world, AmbientLight, {.intensity = 1});
    ecs_entity_t sun = ecs_new(world);
    ecs_set(world, sun, Rotation, {GLM_PI_2f - 0.1f, 0, 0});
    ecs_set(world, sun, DirectionalLight, {.intensity = 1});
    ecs_entity_t floor = ecs_new(world);
    ecs_set(world, floor, Position, {0, -0.1f, 0});
    ecs_set(world, floor, Box, {400, 0.2f, 400});
    ecs_set(world, floor, Rgb, {128, 128, 128});
    ecs_set(world, floor, PbrMaterial, {.roughness = 1});
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 2, 0});
    ecs_set(world, camera, Rotation, {0, 0, 0});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 1, .far_ = 1000});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera,
        .lighting = {.enabled = true, .depth_prepass = true},
        .shadows = {.enabled = true, .cascades = 2, .resolution = 512, .max_distance = 40,
            .split_lambda = 1, .filter_size = 3, .interval = {1, 1}},
        .debug = {.cascades = false},
        .clear = {.enabled = true, .color = {0, 0, 0, 255}}});
    ecs_entity_t s = ecs_new(world);
    ecs_set(world, s, Surface, {.width = 128, .height = 128, .write_to_file = "cascades_off.png",
        .resolution_scale = 1});

    for (i = 0; i < 4; i ++) {
        ecs_progress(world, 0);
        box_render_sync(world);
    }

    box_render_gpu_stats_t before, after;
    box_render_gpu_stats(world, &before);
    ecs_progress(world, 0);
    box_render_sync(world);
    box_render_gpu_stats(world, &after);
    test_int(after.debug_passes - before.debug_passes, 0);
    test_int(after.errors, 0);
    test_int(after.shader_errors, 0);
    ecs_fini(world);
}

void Cascades_no_shadows_no_pass(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    int32_t i;

    ecs_singleton_set(world, AmbientLight, {.intensity = 1});
    ecs_entity_t sun = ecs_new(world);
    ecs_set(world, sun, Rotation, {GLM_PI_2f - 0.1f, 0, 0});
    ecs_set(world, sun, DirectionalLight, {.intensity = 1});
    ecs_entity_t floor = ecs_new(world);
    ecs_set(world, floor, Position, {0, -0.1f, 0});
    ecs_set(world, floor, Box, {400, 0.2f, 400});
    ecs_set(world, floor, Rgb, {128, 128, 128});
    ecs_set(world, floor, PbrMaterial, {.roughness = 1});
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 2, 0});
    ecs_set(world, camera, Rotation, {0, 0, 0});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 1, .far_ = 1000});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera,
        .lighting = {.enabled = true, .depth_prepass = true},
        .shadows = {.enabled = false, .cascades = 2, .resolution = 512, .max_distance = 40,
            .split_lambda = 1, .filter_size = 3, .interval = {1, 1}},
        .debug = {.cascades = true},
        .clear = {.enabled = true, .color = {0, 0, 0, 255}}});
    ecs_entity_t s = ecs_new(world);
    ecs_set(world, s, Surface, {.width = 128, .height = 128, .write_to_file = "cascades_no_shadows.png",
        .resolution_scale = 1});

    for (i = 0; i < 4; i ++) {
        ecs_progress(world, 0);
        box_render_sync(world);
    }

    box_render_gpu_stats_t before, after;
    box_render_gpu_stats(world, &before);
    ecs_progress(world, 0);
    box_render_sync(world);
    box_render_gpu_stats(world, &after);
    test_int(after.debug_passes - before.debug_passes, 0);
    test_int(after.errors, 0);
    test_int(after.shader_errors, 0);
    ecs_fini(world);
}

void Cascades_tint_per_cascade(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    int32_t i;

    ecs_singleton_set(world, AmbientLight, {.intensity = 1});
    ecs_entity_t sun = ecs_new(world);
    ecs_set(world, sun, Rotation, {GLM_PI_2f - 0.1f, 0, 0});
    ecs_set(world, sun, DirectionalLight, {.intensity = 1});
    ecs_entity_t floor = ecs_new(world);
    ecs_set(world, floor, Position, {0, -0.1f, 0});
    ecs_set(world, floor, Box, {400, 0.2f, 400});
    ecs_set(world, floor, Rgb, {128, 128, 128});
    ecs_set(world, floor, PbrMaterial, {.roughness = 1});
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 2, 0});
    ecs_set(world, camera, Rotation, {0, 0, 0});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 1, .far_ = 1000});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera,
        .lighting = {.enabled = true, .depth_prepass = true},
        .shadows = {.enabled = true, .cascades = 2, .resolution = 512, .max_distance = 40,
            .split_lambda = 1, .filter_size = 3, .interval = {1, 1}},
        .debug = {.cascades = true},
        .clear = {.enabled = true, .color = {0, 0, 0, 255}}});
    ecs_entity_t s = ecs_new(world);
    ecs_set(world, s, Surface, {.width = 128, .height = 128, .write_to_file = "cascades_tint.png",
        .resolution_scale = 1});

    for (i = 0; i < 4; i ++) {
        ecs_progress(world, 0);
        box_render_sync(world);
    }

    box_render_gpu_stats_t before, after;
    box_render_gpu_stats(world, &before);
    ecs_progress(world, 0);
    box_render_sync(world);
    box_render_gpu_stats(world, &after);
    test_int(after.debug_passes - before.debug_passes, 1);
    test_int(after.errors, 0);
    test_int(after.shader_errors, 0);

    char *path = flecs_asprintf("%s/cascades_tint.png", ecs_singleton_get(world, AppStatus)->tmp_dir);
    int w = 0, h = 0, n = 0;
    unsigned char *px = stbi_load(path, &w, &h, &n, 4);
    test_assert(px != NULL);
    const unsigned char *a = &px[((int32_t)(64 + 64 * 2 / (5 * 0.57735027f)) * 128 + 64) * 4];
    const unsigned char *b = &px[((int32_t)(64 + 64 * 2 / (30 * 0.57735027f)) * 128 + 64) * 4];
    test_assert(a[0] > a[1] + 15 && a[0] > a[2] + 15);
    test_assert(b[1] > b[0] + 15 && b[1] > b[2] + 15);
    stbi_image_free(px);
    ecs_os_free(path);
    ecs_fini(world);
}

void Cascades_tint_beyond_distance(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    int32_t i;

    ecs_singleton_set(world, AmbientLight, {.intensity = 1});
    ecs_entity_t sun = ecs_new(world);
    ecs_set(world, sun, Rotation, {GLM_PI_2f - 0.1f, 0, 0});
    ecs_set(world, sun, DirectionalLight, {.intensity = 1});
    ecs_entity_t floor = ecs_new(world);
    ecs_set(world, floor, Position, {0, -0.1f, 0});
    ecs_set(world, floor, Box, {400, 0.2f, 400});
    ecs_set(world, floor, Rgb, {128, 128, 128});
    ecs_set(world, floor, PbrMaterial, {.roughness = 1});
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 2, 0});
    ecs_set(world, camera, Rotation, {0, 0, 0});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 1, .far_ = 1000});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera,
        .lighting = {.enabled = true, .depth_prepass = true},
        .shadows = {.enabled = true, .cascades = 2, .resolution = 512, .max_distance = 40,
            .split_lambda = 1, .filter_size = 3, .interval = {1, 1}},
        .debug = {.cascades = true},
        .clear = {.enabled = true, .color = {0, 0, 0, 255}}});
    ecs_entity_t s = ecs_new(world);
    ecs_set(world, s, Surface, {.width = 128, .height = 128, .write_to_file = "cascades_beyond.png",
        .resolution_scale = 1});

    for (i = 0; i < 4; i ++) {
        ecs_progress(world, 0);
        box_render_sync(world);
    }

    char *path = flecs_asprintf("%s/cascades_beyond.png", ecs_singleton_get(world, AppStatus)->tmp_dir);
    int w = 0, h = 0, n = 0;
    unsigned char *px = stbi_load(path, &w, &h, &n, 4);
    test_assert(px != NULL);
    const unsigned char *p = &px[((int32_t)(64 + 64 * 2 / (60 * 0.57735027f)) * 128 + 64) * 4];
    test_assert(p[0] > 20);
    test_assert(abs(p[0] - p[1]) < 4 && abs(p[1] - p[2]) < 4);
    stbi_image_free(px);
    ecs_os_free(path);
    ecs_fini(world);
}

void Cascades_tint_removed(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    int32_t i;

    ecs_singleton_set(world, AmbientLight, {.intensity = 1});
    ecs_entity_t sun = ecs_new(world);
    ecs_set(world, sun, Rotation, {GLM_PI_2f - 0.1f, 0, 0});
    ecs_set(world, sun, DirectionalLight, {.intensity = 1});
    ecs_entity_t floor = ecs_new(world);
    ecs_set(world, floor, Position, {0, -0.1f, 0});
    ecs_set(world, floor, Box, {400, 0.2f, 400});
    ecs_set(world, floor, Rgb, {128, 128, 128});
    ecs_set(world, floor, PbrMaterial, {.roughness = 1});
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 2, 0});
    ecs_set(world, camera, Rotation, {0, 0, 0});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 1, .far_ = 1000});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera,
        .lighting = {.enabled = true, .depth_prepass = true},
        .shadows = {.enabled = true, .cascades = 2, .resolution = 512, .max_distance = 40,
            .split_lambda = 1, .filter_size = 3, .interval = {1, 1}},
        .debug = {.cascades = true},
        .clear = {.enabled = true, .color = {0, 0, 0, 255}}});
    ecs_entity_t s = ecs_new(world);
    ecs_set(world, s, Surface, {.width = 128, .height = 128, .write_to_file = "cascades_removed.png",
        .resolution_scale = 1});

    for (i = 0; i < 4; i ++) {
        ecs_progress(world, 0);
        box_render_sync(world);
    }

    ecs_get_mut(world, view, View)->debug.cascades = false;
    ecs_modified(world, view, View);

    for (i = 0; i < 4; i ++) {
        ecs_progress(world, 0);
        box_render_sync(world);
    }

    char *path = flecs_asprintf("%s/cascades_removed.png", ecs_singleton_get(world, AppStatus)->tmp_dir);
    int w = 0, h = 0, n = 0;
    unsigned char *px = stbi_load(path, &w, &h, &n, 4);
    test_assert(px != NULL);
    const unsigned char *p = &px[((int32_t)(64 + 64 * 2 / (5 * 0.57735027f)) * 128 + 64) * 4];
    test_assert(p[0] > 20);
    test_assert(abs(p[0] - p[1]) < 4 && abs(p[1] - p[2]) < 4);
    stbi_image_free(px);
    ecs_os_free(path);
    ecs_fini(world);
}

void Cascades_background_untinted(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    int32_t i;

    ecs_singleton_set(world, AmbientLight, {.intensity = 1});
    ecs_entity_t sun = ecs_new(world);
    ecs_set(world, sun, Rotation, {GLM_PI_2f - 0.1f, 0, 0});
    ecs_set(world, sun, DirectionalLight, {.intensity = 1});
    ecs_entity_t floor = ecs_new(world);
    ecs_set(world, floor, Position, {0, 2, -5});
    ecs_set(world, floor, Box, {1, 0.2f, 1});
    ecs_set(world, floor, Rgb, {128, 128, 128});
    ecs_set(world, floor, PbrMaterial, {.roughness = 1});
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 2, 0});
    ecs_set(world, camera, Rotation, {0, 0, 0});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 1, .far_ = 1000});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera,
        .lighting = {.enabled = true, .depth_prepass = true},
        .shadows = {.enabled = true, .cascades = 2, .resolution = 512, .max_distance = 400,
            .split_lambda = 1, .filter_size = 3, .interval = {1, 1}},
        .debug = {.cascades = true},
        .clear = {.enabled = true, .color = {0, 0, 0, 255}}});
    ecs_entity_t s = ecs_new(world);
    ecs_set(world, s, Surface, {.width = 128, .height = 128, .write_to_file = "cascades_background.png",
        .resolution_scale = 1});

    for (i = 0; i < 4; i ++) {
        ecs_progress(world, 0);
        box_render_sync(world);
    }

    char *path = flecs_asprintf("%s/cascades_background.png", ecs_singleton_get(world, AppStatus)->tmp_dir);
    int w = 0, h = 0, n = 0;
    unsigned char *px = stbi_load(path, &w, &h, &n, 4);
    test_assert(px != NULL);
    const unsigned char *p = &px[(64 * 128 + 64) * 4];
    test_assert(p[0] > p[1] + 15 && p[0] > p[2] + 15);
    int32_t dark = 0;
    for (i = 0; i < 128 * 128; i ++) {
        dark += px[i * 4] < 4 && px[i * 4 + 1] < 4 && px[i * 4 + 2] < 4;
    }

    test_assert(dark > 128 * 128 / 2);
    stbi_image_free(px);
    ecs_os_free(path);
    ecs_fini(world);
}

void Cascades_boxes_frozen(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    int32_t i;

    ecs_singleton_set(world, AmbientLight, {.intensity = 1});
    ecs_entity_t sun = ecs_new(world);
    ecs_set(world, sun, Rotation, {GLM_PI_2f - 0.1f, 0, 0});
    ecs_set(world, sun, DirectionalLight, {.intensity = 1});
    ecs_entity_t floor = ecs_new(world);
    ecs_set(world, floor, Position, {0, -0.1f, 0});
    ecs_set(world, floor, Box, {0.1f, 0.1f, 0.1f});
    ecs_set(world, floor, Rgb, {128, 128, 128});
    ecs_set(world, floor, PbrMaterial, {.roughness = 1});
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 2, 0});
    ecs_set(world, camera, Rotation, {0, 0, 0});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 1, .far_ = 1000});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera,
        .lighting = {.enabled = true, .depth_prepass = true},
        .shadows = {.enabled = true, .cascades = 2, .resolution = 512, .max_distance = 40,
            .split_lambda = 1, .filter_size = 3, .interval = {1, 1}},
        .debug = {.cascades = true},
        .clear = {.enabled = true, .color = {0, 0, 0, 255}}});
    ecs_entity_t s = ecs_new(world);
    ecs_set(world, s, Surface, {.width = 128, .height = 128, .write_to_file = "cascades_boxes.png",
        .resolution_scale = 1});

    for (i = 0; i < 4; i ++) {
        ecs_progress(world, 0);
        box_render_sync(world);
    }

    ecs_add(world, view, ViewFreeze);
    for (i = 0; i < 2; i ++) {
        ecs_progress(world, 0);
        box_render_sync(world);
    }

    ecs_set(world, camera, Position, {0, 2, 300});

    for (i = 0; i < 4; i ++) {
        ecs_progress(world, 0);
        box_render_sync(world);
    }

    box_render_gpu_stats_t before, after;
    box_render_gpu_stats(world, &before);
    ecs_progress(world, 0);
    box_render_sync(world);
    box_render_gpu_stats(world, &after);
    test_int(after.debug_passes - before.debug_passes, 1);
    test_int(after.errors, 0);
    test_int(after.shader_errors, 0);

    char *path = flecs_asprintf("%s/cascades_boxes.png", ecs_singleton_get(world, AppStatus)->tmp_dir);
    int w = 0, h = 0, n = 0;
    unsigned char *px = stbi_load(path, &w, &h, &n, 4);
    test_assert(px != NULL);
    int32_t red = 0, green = 0, blue = 0;
    for (i = 0; i < 128 * 128; i ++) {
        const unsigned char *p = &px[i * 4];
        red += p[0] > 80 && p[1] < p[0] / 2 && p[2] < p[0] / 2;
        green += p[1] > 80 && p[0] < p[1] / 2 && p[2] < p[1] / 2;
        blue += p[2] > 80 && p[0] < p[2] / 2 && p[1] < p[2] * 4 / 5;
    }

    test_assert(red > 10);
    test_assert(green > 10);
    test_int(blue, 0);
    stbi_image_free(px);
    ecs_os_free(path);
    ecs_fini(world);
}
