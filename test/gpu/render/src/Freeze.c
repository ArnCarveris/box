/**
 * @file Freeze.c
 * @brief Tests for frozen views (ViewFreeze): the camera moves on while what the view culls, its
 * levels of detail and its shadows stay those of the captured camera.
 */

#include <box.h>
#include <bake_test.h>
#include <math.h>
#include "render.h"

#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#include <stb_image.h>

void Freeze_occlusion(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    int32_t i;

    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 0});
    ecs_set(world, camera, Rotation, {0, 0, 0});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f, .far_ = 1000});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera,
        .culling = {.enabled = true, .occlusion = true, .min_dimension_px = 1},
        .clear = {.enabled = true, .color = {0, 0, 0, 255}}});
    ecs_entity_t wall = ecs_new(world);
    ecs_set(world, wall, Position, {0, 0, -10});
    ecs_set(world, wall, Box, {30, 30, 1});
    ecs_set(world, wall, Rgb, {0, 255, 0});
    ecs_entity_t hidden = ecs_new(world);
    ecs_set(world, hidden, Position, {0, 0, -20});
    ecs_set(world, hidden, Box, {2, 2, 2});
    ecs_set(world, hidden, Rgb, {255, 0, 0});
    ecs_entity_t s = ecs_new(world);
    ecs_set(world, s, Surface, {.width = 64, .height = 64, .write_to_file = "frozen.png",
        .resolution_scale = 1});

    for (i = 0; i < 8; i ++) {
        ecs_progress(world, 0);
        box_render_sync(world);
    }

    box_render_cull_stats_t stats;
    test_bool(box_render_gpu_cull_stats(world, view, &stats), true);
    test_int(stats.visible, 1);

    ecs_add(world, view, ViewFreeze);
    for (i = 0; i < 4; i ++) {
        ecs_progress(world, 0);
        box_render_sync(world);
    }

    test_bool(box_render_gpu_cull_stats(world, view, &stats), true);
    test_int(stats.visible, 1);

    ecs_set(world, camera, Position, {0, 0, -40});
    ecs_set(world, camera, Rotation, {0, GLM_PIf, 0});
    for (i = 0; i < 20; i ++) {
        ecs_progress(world, 0);
        box_render_sync(world);
    }

    test_bool(box_render_gpu_cull_stats(world, view, &stats), true);
    test_int(stats.visible, 1);

    char *path = flecs_asprintf("%s/frozen.png", ecs_singleton_get(world, AppStatus)->tmp_dir);
    int w = 0, h = 0, n = 0;
    unsigned char *px = stbi_load(path, &w, &h, &n, 4);
    test_assert(px != NULL);
    test_assert(px[(32 * 64 + 32) * 4] < 50);
    test_assert(px[(32 * 64 + 32) * 4 + 1] > 200);
    stbi_image_free(px);
    ecs_os_free(path);
    ecs_fini(world);
}

void Freeze_occlusion_thaw(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    int32_t i;

    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 0});
    ecs_set(world, camera, Rotation, {0, 0, 0});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f, .far_ = 1000});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera,
        .culling = {.enabled = true, .occlusion = true, .min_dimension_px = 1},
        .clear = {.enabled = true, .color = {0, 0, 0, 255}}});
    ecs_entity_t wall = ecs_new(world);
    ecs_set(world, wall, Position, {0, 0, -10});
    ecs_set(world, wall, Box, {30, 30, 1});
    ecs_set(world, wall, Rgb, {0, 255, 0});
    ecs_entity_t hidden = ecs_new(world);
    ecs_set(world, hidden, Position, {0, 0, -20});
    ecs_set(world, hidden, Box, {2, 2, 2});
    ecs_set(world, hidden, Rgb, {255, 0, 0});
    ecs_entity_t s = ecs_new(world);
    ecs_set(world, s, Surface, {.width = 64, .height = 64, .write_to_file = "thaw.png",
        .resolution_scale = 1});

    for (i = 0; i < 8; i ++) {
        ecs_progress(world, 0);
        box_render_sync(world);
    }

    ecs_add(world, view, ViewFreeze);
    for (i = 0; i < 4; i ++) {
        ecs_progress(world, 0);
        box_render_sync(world);
    }

    ecs_set(world, camera, Position, {0, 0, -40});
    ecs_set(world, camera, Rotation, {0, GLM_PIf, 0});
    for (i = 0; i < 8; i ++) {
        ecs_progress(world, 0);
        box_render_sync(world);
    }

    ecs_remove(world, view, ViewFreeze);
    for (i = 0; i < 4; i ++) {
        ecs_progress(world, 0);
        box_render_sync(world);
    }

    char *path = flecs_asprintf("%s/thaw.png", ecs_singleton_get(world, AppStatus)->tmp_dir);
    int w = 0, h = 0, n = 0;
    unsigned char *px = stbi_load(path, &w, &h, &n, 4);
    test_assert(px != NULL);
    test_assert(px[(32 * 64 + 32) * 4] > 200);
    test_assert(px[(32 * 64 + 32) * 4 + 1] < 50);
    stbi_image_free(px);
    ecs_os_free(path);
    ecs_fini(world);
}

void Freeze_occlusion_refreeze(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    int32_t i;

    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 0});
    ecs_set(world, camera, Rotation, {0, 0, 0});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f, .far_ = 1000});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera,
        .culling = {.enabled = true, .occlusion = true, .min_dimension_px = 1},
        .clear = {.enabled = true, .color = {0, 0, 0, 255}}});
    ecs_entity_t wall = ecs_new(world);
    ecs_set(world, wall, Position, {0, 0, -10});
    ecs_set(world, wall, Box, {30, 30, 1});
    ecs_set(world, wall, Rgb, {0, 255, 0});
    ecs_entity_t hidden = ecs_new(world);
    ecs_set(world, hidden, Position, {0, 0, -20});
    ecs_set(world, hidden, Box, {2, 2, 2});
    ecs_set(world, hidden, Rgb, {255, 0, 0});
    ecs_entity_t s = ecs_new(world);
    ecs_set(world, s, Surface, {.width = 64, .height = 64,
        .resolution_scale = 1});

    for (i = 0; i < 8; i ++) {
        ecs_progress(world, 0);
        box_render_sync(world);
    }

    ecs_add(world, view, ViewFreeze);
    for (i = 0; i < 4; i ++) {
        ecs_progress(world, 0);
        box_render_sync(world);
    }

    box_render_cull_stats_t stats;
    test_bool(box_render_gpu_cull_stats(world, view, &stats), true);
    test_int(stats.visible, 1);

    ecs_remove(world, view, ViewFreeze);
    ecs_set(world, camera, Position, {20, 0, -15});
    ecs_set(world, camera, Rotation, {0, GLM_PI_2f, 0});
    for (i = 0; i < 6; i ++) {
        ecs_progress(world, 0);
        box_render_sync(world);
    }

    test_bool(box_render_gpu_cull_stats(world, view, &stats), true);
    test_int(stats.visible, 2);

    ecs_add(world, view, ViewFreeze);
    for (i = 0; i < 4; i ++) {
        ecs_progress(world, 0);
        box_render_sync(world);
    }

    ecs_set(world, camera, Position, {0, 0, 0});
    ecs_set(world, camera, Rotation, {0, 0, 0});
    for (i = 0; i < 8; i ++) {
        ecs_progress(world, 0);
        box_render_sync(world);
    }

    test_bool(box_render_gpu_cull_stats(world, view, &stats), true);
    test_int(stats.visible, 2);

    ecs_fini(world);
}

void Freeze_occlusion_moving_object(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    int32_t i;

    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 0});
    ecs_set(world, camera, Rotation, {0, 0, 0});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f, .far_ = 1000});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera,
        .culling = {.enabled = true, .occlusion = true, .min_dimension_px = 1},
        .clear = {.enabled = true, .color = {0, 0, 0, 255}}});
    ecs_entity_t wall = ecs_new(world);
    ecs_set(world, wall, Position, {0, 0, -10});
    ecs_set(world, wall, Box, {30, 30, 1});
    ecs_set(world, wall, Rgb, {0, 255, 0});
    ecs_entity_t hidden = ecs_new(world);
    ecs_set(world, hidden, Position, {0, 0, -20});
    ecs_set(world, hidden, Box, {2, 2, 2});
    ecs_set(world, hidden, Rgb, {255, 0, 0});
    ecs_entity_t s = ecs_new(world);
    ecs_set(world, s, Surface, {.width = 64, .height = 64,
        .resolution_scale = 1});

    for (i = 0; i < 8; i ++) {
        ecs_progress(world, 0);
        box_render_sync(world);
    }

    ecs_add(world, view, ViewFreeze);
    for (i = 0; i < 4; i ++) {
        ecs_progress(world, 0);
        box_render_sync(world);
    }

    box_render_cull_stats_t stats;
    test_bool(box_render_gpu_cull_stats(world, view, &stats), true);
    test_int(stats.visible, 1);

    ecs_set(world, camera, Position, {0, 0, -40});
    ecs_set(world, camera, Rotation, {0, GLM_PIf, 0});
    for (i = 0; i < 4; i ++) {
        ecs_progress(world, 0);
        box_render_sync(world);
    }

    ecs_set(world, hidden, Position, {0, 0, -5});
    for (i = 0; i < 4; i ++) {
        ecs_progress(world, 0);
        box_render_sync(world);
    }

    test_bool(box_render_gpu_cull_stats(world, view, &stats), true);
    test_int(stats.visible, 2);

    ecs_set(world, hidden, Position, {0, 0, -20});
    for (i = 0; i < 4; i ++) {
        ecs_progress(world, 0);
        box_render_sync(world);
    }

    test_bool(box_render_gpu_cull_stats(world, view, &stats), true);
    test_int(stats.visible, 1);

    ecs_fini(world);
}

void Freeze_frustum(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    int32_t i;

    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 0});
    ecs_set(world, camera, Rotation, {0, 0, 0});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f, .far_ = 1000});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera,
        .culling = {.enabled = true, .occlusion = false, .min_dimension_px = 1},
        .clear = {.enabled = true, .color = {0, 0, 0, 255}}});
    ecs_entity_t front = ecs_new(world);
    ecs_set(world, front, Position, {0, 0, -10});
    ecs_set(world, front, Box, {1, 1, 1});
    ecs_set(world, front, Rgb, {255, 255, 255});
    ecs_entity_t back = ecs_new(world);
    ecs_set(world, back, Position, {0, 0, 10});
    ecs_set(world, back, Box, {1, 1, 1});
    ecs_set(world, back, Rgb, {255, 255, 255});
    ecs_entity_t s = ecs_new(world);
    ecs_set(world, s, Surface, {.width = 64, .height = 64, .write_to_file = "frustum.png",
        .resolution_scale = 1});

    for (i = 0; i < 4; i ++) {
        ecs_progress(world, 0);
        box_render_sync(world);
    }

    box_render_cull_stats_t stats;
    test_bool(box_render_gpu_cull_stats(world, view, &stats), true);
    test_int(stats.visible, 1);

    ecs_add(world, view, ViewFreeze);
    for (i = 0; i < 2; i ++) {
        ecs_progress(world, 0);
        box_render_sync(world);
    }

    ecs_set(world, camera, Rotation, {0, GLM_PIf, 0});
    for (i = 0; i < 4; i ++) {
        ecs_progress(world, 0);
        box_render_sync(world);
    }

    test_bool(box_render_gpu_cull_stats(world, view, &stats), true);
    test_int(stats.visible, 1);

    char *path = flecs_asprintf("%s/frustum.png", ecs_singleton_get(world, AppStatus)->tmp_dir);
    int w = 0, h = 0, n = 0;
    unsigned char *px = stbi_load(path, &w, &h, &n, 4);
    test_assert(px != NULL);
    test_assert(px[(32 * 64 + 32) * 4] < 50);
    stbi_image_free(px);
    ecs_os_free(path);
    ecs_fini(world);
}

void Freeze_camera_moves_before_capture_frame(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    int32_t i;

    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 0});
    ecs_set(world, camera, Rotation, {0, 0, 0});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f, .far_ = 1000});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera,
        .culling = {.enabled = true, .occlusion = true, .min_dimension_px = 1},
        .clear = {.enabled = true, .color = {0, 0, 0, 255}}});
    ecs_entity_t wall = ecs_new(world);
    ecs_set(world, wall, Position, {0, 0, -10});
    ecs_set(world, wall, Box, {30, 30, 1});
    ecs_set(world, wall, Rgb, {0, 255, 0});
    ecs_entity_t hidden = ecs_new(world);
    ecs_set(world, hidden, Position, {0, 0, -20});
    ecs_set(world, hidden, Box, {2, 2, 2});
    ecs_set(world, hidden, Rgb, {255, 0, 0});
    ecs_entity_t s = ecs_new(world);
    ecs_set(world, s, Surface, {.width = 64, .height = 64,
        .resolution_scale = 1});

    for (i = 0; i < 8; i ++) {
        ecs_progress(world, 0);
        box_render_sync(world);
    }

    ecs_add(world, view, ViewFreeze);
    ecs_set(world, camera, Position, {0, 0, -40});
    ecs_set(world, camera, Rotation, {0, GLM_PIf, 0});
    for (i = 0; i < 4; i ++) {
        ecs_progress(world, 0);
        box_render_sync(world);
    }

    box_render_cull_stats_t stats;
    test_bool(box_render_gpu_cull_stats(world, view, &stats), true);
    test_int(stats.visible, 2);

    test_flt((float)ecs_get(world, view, ViewFreeze)->transform.position[2], -40);

    ecs_fini(world);
}

void Freeze_occlusion_moved_away(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    int32_t i;

    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 0});
    ecs_set(world, camera, Rotation, {0, 0, 0});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f, .far_ = 1000});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera,
        .culling = {.enabled = true, .occlusion = true, .min_dimension_px = 1},
        .clear = {.enabled = true, .color = {0, 0, 0, 255}}});
    ecs_entity_t wall = ecs_new(world);
    ecs_set(world, wall, Position, {0, 0, -10});
    ecs_set(world, wall, Box, {30, 30, 1});
    ecs_set(world, wall, Rgb, {0, 255, 0});
    ecs_entity_t hidden = ecs_new(world);
    ecs_set(world, hidden, Position, {0, 0, -20});
    ecs_set(world, hidden, Box, {2, 2, 2});
    ecs_set(world, hidden, Rgb, {255, 0, 0});
    ecs_entity_t s = ecs_new(world);
    ecs_set(world, s, Surface, {.width = 64, .height = 64,
        .resolution_scale = 1});

    for (i = 0; i < 8; i ++) {
        ecs_progress(world, 0);
        box_render_sync(world);
    }

    ecs_add(world, view, ViewFreeze);
    for (i = 0; i < 2; i ++) {
        ecs_progress(world, 0);
        box_render_sync(world);
    }

    ecs_set(world, camera, Position, {5000, 0, 5000});
    for (i = 0; i < 8; i ++) {
        ecs_progress(world, 0);
        box_render_sync(world);
    }

    box_render_cull_stats_t stats;
    test_bool(box_render_gpu_cull_stats(world, view, &stats), true);
    test_int(stats.visible, 1);

    ecs_fini(world);
}

void Freeze_lod(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    int32_t i;

    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 0});
    ecs_set(world, camera, Rotation, {0, 0, 0});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f, .far_ = 1000});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera,
        .culling = {.enabled = true, .occlusion = false, .min_dimension_px = 1},
        .clear = {.enabled = true, .color = {0, 0, 0, 255}},
        .lod = {.levels = 3, .distances = {0, 10, 30}}});
    ecs_entity_t sphere = ecs_new(world);
    ecs_set(world, sphere, Position, {0, 0, -60});
    ecs_set(world, sphere, Sphere, {.segments = 32, .smooth = true, .radius = 1});
    ecs_set(world, sphere, Rgb, {255, 255, 255});
    ecs_entity_t s = ecs_new(world);
    ecs_set(world, s, Surface, {.width = 64, .height = 64,
        .resolution_scale = 1});

    for (i = 0; i < 4; i ++) {
        ecs_progress(world, 0);
        box_render_sync(world);
    }

    box_render_cull_stats_t stats;
    test_bool(box_render_gpu_cull_stats(world, view, &stats), true);
    test_int(stats.levels[2], 1);

    ecs_add(world, view, ViewFreeze);
    for (i = 0; i < 2; i ++) {
        ecs_progress(world, 0);
        box_render_sync(world);
    }

    ecs_set(world, camera, Position, {0, 0, -56});
    for (i = 0; i < 4; i ++) {
        ecs_progress(world, 0);
        box_render_sync(world);
    }

    test_bool(box_render_gpu_cull_stats(world, view, &stats), true);
    test_int(stats.levels[0], 0);
    test_int(stats.levels[2], 1);

    ecs_remove(world, view, ViewFreeze);
    for (i = 0; i < 4; i ++) {
        ecs_progress(world, 0);
        box_render_sync(world);
    }

    test_bool(box_render_gpu_cull_stats(world, view, &stats), true);
    test_int(stats.levels[0], 1);
    test_int(stats.levels[2], 0);

    ecs_fini(world);
}

void Freeze_shadow(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    int32_t i;

    ecs_singleton_set(world, AmbientLight, {.intensity = 0});
    ecs_entity_t sun = ecs_new(world);
    ecs_set(world, sun, Rotation, {0.9f, 0, 0});
    ecs_set(world, sun, DirectionalLight, {.intensity = GLM_PIf});
    ecs_entity_t floor = ecs_new(world);
    ecs_set(world, floor, Position, {0, -0.1f, 0});
    ecs_set(world, floor, Box, {200, 0.2f, 200});
    ecs_set(world, floor, Rgb, {255, 255, 255});
    ecs_set(world, floor, PbrMaterial, {.roughness = 1});
    ecs_entity_t box = ecs_new(world);
    ecs_set(world, box, Position, {0, 4, 0});
    ecs_set(world, box, Box, {3, 3, 3});
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 14, 0});
    ecs_set(world, camera, Rotation, {-GLM_PI_2f, 0, 0});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f, .far_ = 1000});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera,
        .lighting = {.enabled = true, .depth_prepass = true},
        .shadows = {.enabled = true, .cascades = 1, .resolution = 1024, .max_distance = 30,
            .depth_bias = 2, .normal_offset = 2, .filter_size = 3, .interval = {1}},
        .culling = {.enabled = true},
        .clear = {.enabled = true, .color = {0, 0, 0, 255}}});
    ecs_entity_t s = ecs_new(world);
    ecs_set(world, s, Surface, {.width = 128, .height = 128, .write_to_file = "shadow.png",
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

    ecs_set(world, camera, Position, {0, 60, 0});
    for (i = 0; i < 4; i ++) {
        ecs_progress(world, 0);
        box_render_sync(world);
    }

    char *path = flecs_asprintf("%s/shadow.png", ecs_singleton_get(world, AppStatus)->tmp_dir);
    int w = 0, h = 0, n = 0;
    unsigned char *px = stbi_load(path, &w, &h, &n, 4);
    test_assert(px != NULL);
    int32_t row = 64 + (int32_t)(4.0f / tanf(0.9f) / (60.0f * tanf(glm_rad(30))) * 64.0f);
    test_assert(px[(row * 128 + 64) * 4] < 50);
    test_assert(px[(row * 128 + 54) * 4] > 100);
    stbi_image_free(px);

    ecs_remove(world, view, ViewFreeze);
    for (i = 0; i < 4; i ++) {
        ecs_progress(world, 0);
        box_render_sync(world);
    }

    px = stbi_load(path, &w, &h, &n, 4);
    test_assert(px != NULL);
    test_assert(px[(row * 128 + 64) * 4] > 100);
    stbi_image_free(px);
    ecs_os_free(path);
    ecs_fini(world);
}
