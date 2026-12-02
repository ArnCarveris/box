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
    app->unpaced = true;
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
    app->unpaced = true;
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
    app->unpaced = true;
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
    app->unpaced = true;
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
    app->unpaced = true;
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
    app->unpaced = true;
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
    app->unpaced = true;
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
    app->unpaced = true;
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
    app->unpaced = true;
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

void Freeze_camera_drawn(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    int32_t i;

    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 0});
    ecs_set(world, camera, Rotation, {0, 0, 0});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 1, .far_ = 10});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera,
        .culling = {.enabled = true, .min_dimension_px = 1},
        .clear = {.enabled = true, .color = {0, 0, 0, 255}}});
    ecs_entity_t s = ecs_new(world);
    ecs_set(world, s, Surface, {.width = 128, .height = 128, .write_to_file = "camera_drawn.png",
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

    ecs_set(world, camera, Position, {0, 20, -5});
    ecs_set(world, camera, Rotation, {-GLM_PI_2f, 0, 0});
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

    char *path = flecs_asprintf("%s/camera_drawn.png",
        ecs_singleton_get(world, AppStatus)->tmp_dir);
    int w = 0, h = 0, n = 0;
    unsigned char *px = stbi_load(path, &w, &h, &n, 4);
    test_assert(px != NULL);
    int32_t red = 0, blue = 0, left = 0, right = 0;
    for (i = 0; i < 128 * 128; i ++) {
        const unsigned char *p = &px[i * 4];
        bool orange = p[0] > 100 && p[1] > 60 && p[2] < 80 && p[0] > p[1] + 30;
        red += p[0] > 200 && p[1] < 60 && p[2] < 60;
        blue += p[2] > 100 && p[0] < 60;
        left += orange && i % 128 < 64;
        right += orange && i % 128 >= 64;
    }

    test_assert(red > 10);
    test_assert(blue > 10);
    test_assert(left > 10);
    test_assert(right > 10);
    int32_t row = (int32_t)(64 + 5 * 64 / (20 * 0.57735027f));
    test_assert(px[(row * 128 + 64) * 4] > 200);
    test_assert(px[(row * 128 + 64) * 4 + 1] < 60);
    stbi_image_free(px);
    ecs_os_free(path);
    ecs_fini(world);
}

void Freeze_camera_hidden(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    int32_t i;

    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 0});
    ecs_set(world, camera, Rotation, {0, 0, 0});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 1, .far_ = 10});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera,
        .culling = {.enabled = false},
        .clear = {.enabled = true, .color = {0, 0, 0, 255}}});
    ecs_entity_t wall = ecs_new(world);
    ecs_set(world, wall, Position, {0, 10, -5});
    ecs_set(world, wall, Box, {100, 1, 100});
    ecs_set(world, wall, Rgb, {0, 0, 0});
    ecs_entity_t s = ecs_new(world);
    ecs_set(world, s, Surface, {.width = 128, .height = 128, .write_to_file = "camera_hidden.png",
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

    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 1, .far_ = 1000});
    ecs_set(world, camera, Position, {0, 20, -5});
    ecs_set(world, camera, Rotation, {-GLM_PI_2f, 0, 0});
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

    char *path = flecs_asprintf("%s/camera_hidden.png",
        ecs_singleton_get(world, AppStatus)->tmp_dir);
    int w = 0, h = 0, n = 0;
    unsigned char *px = stbi_load(path, &w, &h, &n, 4);
    test_assert(px != NULL);
    for (i = 0; i < 128 * 128; i ++) {
        test_assert(px[i * 4] < 5 && px[i * 4 + 1] < 5 && px[i * 4 + 2] < 5);
    }

    stbi_image_free(px);
    ecs_os_free(path);
    ecs_fini(world);
}

void Freeze_camera_drawn_orthographic(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    int32_t i;

    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 0});
    ecs_set(world, camera, Rotation, {0, 0, 0});
    ecs_set(world, camera, Camera, {.ortho = true, .ortho_height = 8, .near_ = 1,
        .far_ = 100});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera,
        .culling = {.enabled = true, .min_dimension_px = 1},
        .clear = {.enabled = true, .color = {0, 0, 0, 255}}});
    ecs_entity_t s = ecs_new(world);
    ecs_set(world, s, Surface, {.width = 128, .height = 128,
        .write_to_file = "camera_drawn_orthographic.png", .resolution_scale = 1});

    for (i = 0; i < 4; i ++) {
        ecs_progress(world, 0);
        box_render_sync(world);
    }

    ecs_add(world, view, ViewFreeze);
    for (i = 0; i < 2; i ++) {
        ecs_progress(world, 0);
        box_render_sync(world);
    }

    ecs_set(world, camera, Camera, {.ortho = true, .ortho_height = 24, .near_ = 1,
        .far_ = 100});
    ecs_set(world, camera, Position, {0, 20, -5});
    ecs_set(world, camera, Rotation, {-GLM_PI_2f, 0, 0});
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

    char *path = flecs_asprintf("%s/camera_drawn_orthographic.png",
        ecs_singleton_get(world, AppStatus)->tmp_dir);
    int w = 0, h = 0, n = 0;
    unsigned char *px = stbi_load(path, &w, &h, &n, 4);
    test_assert(px != NULL);
    int32_t red = 0, blue = 0, left = 0, right = 0;
    for (i = 0; i < 128 * 128; i ++) {
        const unsigned char *p = &px[i * 4];
        bool orange = p[0] > 100 && p[1] > 60 && p[2] < 80 && p[0] > p[1] + 30;
        red += p[0] > 200 && p[1] < 60 && p[2] < 60;
        blue += p[2] > 100 && p[0] < 60;
        left += orange && i % 128 < 64;
        right += orange && i % 128 >= 64;
    }

    test_assert(red > 10);
    test_assert(blue > 10);
    test_assert(left > 10);
    test_assert(right > 10);
    stbi_image_free(px);
    ecs_os_free(path);
    ecs_fini(world);
}

void Freeze_camera_drawn_no_far_plane(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    int32_t i;

    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 0});
    ecs_set(world, camera, Rotation, {0, 0, 0});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 1, .far_ = 0});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera,
        .culling = {.enabled = true, .min_dimension_px = 1},
        .clear = {.enabled = true, .color = {0, 0, 0, 255}}});
    ecs_entity_t s = ecs_new(world);
    ecs_set(world, s, Surface, {.width = 128, .height = 128,
        .write_to_file = "camera_drawn_no_far_plane.png", .resolution_scale = 1});

    for (i = 0; i < 4; i ++) {
        ecs_progress(world, 0);
        box_render_sync(world);
    }

    ecs_add(world, view, ViewFreeze);
    for (i = 0; i < 2; i ++) {
        ecs_progress(world, 0);
        box_render_sync(world);
    }

    ecs_set(world, camera, Position, {0, 20, -5});
    ecs_set(world, camera, Rotation, {-GLM_PI_2f, 0, 0});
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

    char *path = flecs_asprintf("%s/camera_drawn_no_far_plane.png",
        ecs_singleton_get(world, AppStatus)->tmp_dir);
    int w = 0, h = 0, n = 0;
    unsigned char *px = stbi_load(path, &w, &h, &n, 4);
    test_assert(px != NULL);
    int32_t red = 0, blue = 0, left = 0, right = 0;
    for (i = 0; i < 128 * 128; i ++) {
        const unsigned char *p = &px[i * 4];
        bool orange = p[0] > 100 && p[1] > 60 && p[2] < 80 && p[0] > p[1] + 30;
        red += p[0] > 200 && p[1] < 60 && p[2] < 60;
        blue += p[2] > 100 && p[0] < 60;
        left += orange && i % 128 < 64;
        right += orange && i % 128 >= 64;
    }

    test_assert(red > 10);
    test_assert(blue > 10);
    test_assert(left > 10);
    test_assert(right > 10);
    int32_t row = (int32_t)(64 + 5 * 64 / (20 * 0.57735027f));
    test_assert(px[(row * 128 + 64) * 4] > 200);
    test_assert(px[(row * 128 + 64) * 4 + 1] < 60);
    stbi_image_free(px);
    ecs_os_free(path);
    ecs_fini(world);
}

void Freeze_camera_unmoved(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    int32_t i;

    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 0});
    ecs_set(world, camera, Rotation, {0, 0, 0});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 1, .far_ = 10});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera,
        .culling = {.enabled = true, .min_dimension_px = 1},
        .clear = {.enabled = true, .color = {0, 0, 0, 255}}});
    ecs_entity_t s = ecs_new(world);
    ecs_set(world, s, Surface, {.width = 128, .height = 128, .write_to_file = "camera_unmoved.png",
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

    char *path = flecs_asprintf("%s/camera_unmoved.png",
        ecs_singleton_get(world, AppStatus)->tmp_dir);
    int w = 0, h = 0, n = 0;
    unsigned char *px = stbi_load(path, &w, &h, &n, 4);
    test_assert(px != NULL);
    int32_t left = 0, right = 0, top = 0, bottom = 0;
    for (i = 0; i < 128; i ++) {
        left += px[(i * 128) * 4] > 60;
        right += px[(i * 128 + 127) * 4] > 60;
        top += px[i * 4] > 60;
        bottom += px[(127 * 128 + i) * 4] > 60;
    }

    test_assert(left > 100);
    test_assert(right > 100);
    test_assert(top > 100);
    test_assert(bottom > 100);
    stbi_image_free(px);
    ecs_os_free(path);
    ecs_fini(world);
}

void Freeze_camera_thaw(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    int32_t i;

    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 0});
    ecs_set(world, camera, Rotation, {0, 0, 0});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 1, .far_ = 10});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera,
        .culling = {.enabled = true, .min_dimension_px = 1},
        .clear = {.enabled = true, .color = {0, 0, 0, 255}}});
    ecs_entity_t s = ecs_new(world);
    ecs_set(world, s, Surface, {.width = 128, .height = 128, .write_to_file = "camera_thaw.png",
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

    ecs_set(world, camera, Position, {0, 20, -5});
    ecs_set(world, camera, Rotation, {-GLM_PI_2f, 0, 0});
    ecs_remove(world, view, ViewFreeze);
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

    char *path = flecs_asprintf("%s/camera_thaw.png",
        ecs_singleton_get(world, AppStatus)->tmp_dir);
    int w = 0, h = 0, n = 0;
    unsigned char *px = stbi_load(path, &w, &h, &n, 4);
    test_assert(px != NULL);
    for (i = 0; i < 128 * 128; i ++) {
        test_assert(px[i * 4] < 5 && px[i * 4 + 1] < 5 && px[i * 4 + 2] < 5);
    }

    stbi_image_free(px);
    ecs_os_free(path);
    ecs_fini(world);
}

void Freeze_particles_frustum(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    int32_t i;

    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 0});
    ecs_set(world, camera, Rotation, {0, 0, 0});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f, .far_ = 1000});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera,
        .culling = {.enabled = true},
        .clear = {.enabled = true, .color = {0, 0, 0, 255}},
        .lighting.enabled = false});
    ecs_entity_t s = ecs_new(world);
    ecs_set(world, s, Surface, {.width = 64, .height = 64, .write_to_file = "particles_frustum.png",
        .resolution_scale = 1});

    const float positions[2][3] = {{0, 0, -10}, {0, 0, 10}};
    for (i = 0; i < 2; i ++) {
        ecs_entity_t e = ecs_new(world);
        ecs_set(world, e, Position, {positions[i][0], positions[i][1], positions[i][2]});
        ecs_add(world, e, ParticleEmitter);
        ParticleEmitter *p = ecs_get_mut(world, e, ParticleEmitter);
        p->rate = 60;
        p->max = 1;
        p->direction[1] = 0;
        p->lifetime = (ParticleRange){100, 100};
        p->size = (ParticleRange){6, 6};
        ecs_modified(world, e, ParticleEmitter);
    }

    for (i = 0; i < 8; i ++) {
        ecs_progress(world, 1.0f / 60.0f);
        box_render_sync(world);
    }

    ecs_add(world, view, ViewFreeze);
    for (i = 0; i < 4; i ++) {
        ecs_progress(world, 1.0f / 60.0f);
        box_render_sync(world);
    }

    ecs_set(world, camera, Position, {40, 0, 0});
    ecs_set(world, camera, Rotation, {0, GLM_PI_2f, 0});
    for (i = 0; i < 8; i ++) {
        ecs_progress(world, 1.0f / 60.0f);
        box_render_sync(world);
    }

    char *path = flecs_asprintf("%s/particles_frustum.png", ecs_singleton_get(world, AppStatus)->tmp_dir);
    int w = 0, h = 0, n = 0;
    unsigned char *px = stbi_load(path, &w, &h, &n, 4);
    test_assert(px != NULL);
    test_assert(px[(32 * 64 + 46) * 4 + 1] > 200);
    test_assert(px[(32 * 64 + 18) * 4 + 1] < 8);
    stbi_image_free(px);
    ecs_os_free(path);
    ecs_fini(world);
}

void Freeze_particles_straddle(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    int32_t i;

    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 0});
    ecs_set(world, camera, Rotation, {0, 0, 0});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f, .far_ = 1000});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera,
        .culling = {.enabled = true},
        .clear = {.enabled = true, .color = {0, 0, 0, 255}},
        .lighting.enabled = false});
    ecs_entity_t s = ecs_new(world);
    ecs_set(world, s, Surface, {.width = 64, .height = 64, .write_to_file = "particles_straddle.png",
        .resolution_scale = 1});

    const float positions[2][3] = {{0, 8, -10}, {0, 16, -10}};
    for (i = 0; i < 2; i ++) {
        ecs_entity_t e = ecs_new(world);
        ecs_set(world, e, Position, {positions[i][0], positions[i][1], positions[i][2]});
        ecs_add(world, e, ParticleEmitter);
        ParticleEmitter *p = ecs_get_mut(world, e, ParticleEmitter);
        p->rate = 60;
        p->max = 1;
        p->direction[1] = 0;
        p->lifetime = (ParticleRange){100, 100};
        p->size = (ParticleRange){6, 6};
        ecs_modified(world, e, ParticleEmitter);
    }

    for (i = 0; i < 8; i ++) {
        ecs_progress(world, 1.0f / 60.0f);
        box_render_sync(world);
    }

    ecs_add(world, view, ViewFreeze);
    for (i = 0; i < 4; i ++) {
        ecs_progress(world, 1.0f / 60.0f);
        box_render_sync(world);
    }

    ecs_set(world, camera, Position, {40, 0, 0});
    ecs_set(world, camera, Rotation, {0, GLM_PI_2f, 0});
    for (i = 0; i < 8; i ++) {
        ecs_progress(world, 1.0f / 60.0f);
        box_render_sync(world);
    }

    char *path = flecs_asprintf("%s/particles_straddle.png", ecs_singleton_get(world, AppStatus)->tmp_dir);
    int w = 0, h = 0, n = 0;
    unsigned char *px = stbi_load(path, &w, &h, &n, 4);
    test_assert(px != NULL);
    test_assert(px[(20 * 64 + 46) * 4 + 1] > 128);
    test_assert(px[(10 * 64 + 46) * 4 + 1] < 8);
    stbi_image_free(px);
    ecs_os_free(path);
    ecs_fini(world);
}

void Freeze_particles_culling_disabled(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    int32_t i;

    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 0});
    ecs_set(world, camera, Rotation, {0, 0, 0});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f, .far_ = 1000});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera,
        .culling = {.enabled = false},
        .clear = {.enabled = true, .color = {0, 0, 0, 255}},
        .lighting.enabled = false});
    ecs_entity_t s = ecs_new(world);
    ecs_set(world, s, Surface, {.width = 64, .height = 64, .write_to_file = "particles_unculled.png",
        .resolution_scale = 1});

    const float positions[2][3] = {{0, 0, -10}, {0, 0, 10}};
    for (i = 0; i < 2; i ++) {
        ecs_entity_t e = ecs_new(world);
        ecs_set(world, e, Position, {positions[i][0], positions[i][1], positions[i][2]});
        ecs_add(world, e, ParticleEmitter);
        ParticleEmitter *p = ecs_get_mut(world, e, ParticleEmitter);
        p->rate = 60;
        p->max = 1;
        p->direction[1] = 0;
        p->lifetime = (ParticleRange){100, 100};
        p->size = (ParticleRange){6, 6};
        ecs_modified(world, e, ParticleEmitter);
    }

    for (i = 0; i < 8; i ++) {
        ecs_progress(world, 1.0f / 60.0f);
        box_render_sync(world);
    }

    ecs_add(world, view, ViewFreeze);
    for (i = 0; i < 4; i ++) {
        ecs_progress(world, 1.0f / 60.0f);
        box_render_sync(world);
    }

    ecs_set(world, camera, Position, {40, 0, 0});
    ecs_set(world, camera, Rotation, {0, GLM_PI_2f, 0});
    for (i = 0; i < 8; i ++) {
        ecs_progress(world, 1.0f / 60.0f);
        box_render_sync(world);
    }

    char *path = flecs_asprintf("%s/particles_unculled.png", ecs_singleton_get(world, AppStatus)->tmp_dir);
    int w = 0, h = 0, n = 0;
    unsigned char *px = stbi_load(path, &w, &h, &n, 4);
    test_assert(px != NULL);
    test_assert(px[(32 * 64 + 46) * 4 + 1] > 200);
    test_assert(px[(32 * 64 + 18) * 4 + 1] > 200);
    stbi_image_free(px);
    ecs_os_free(path);
    ecs_fini(world);
}

void Freeze_particles_thaw(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    int32_t i;

    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 0});
    ecs_set(world, camera, Rotation, {0, 0, 0});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f, .far_ = 1000});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera,
        .culling = {.enabled = true},
        .clear = {.enabled = true, .color = {0, 0, 0, 255}},
        .lighting.enabled = false});
    ecs_entity_t s = ecs_new(world);
    ecs_set(world, s, Surface, {.width = 64, .height = 64, .write_to_file = "particles_thaw.png",
        .resolution_scale = 1});

    const float positions[2][3] = {{0, 0, -10}, {0, 0, 10}};
    for (i = 0; i < 2; i ++) {
        ecs_entity_t e = ecs_new(world);
        ecs_set(world, e, Position, {positions[i][0], positions[i][1], positions[i][2]});
        ecs_add(world, e, ParticleEmitter);
        ParticleEmitter *p = ecs_get_mut(world, e, ParticleEmitter);
        p->rate = 60;
        p->max = 1;
        p->direction[1] = 0;
        p->lifetime = (ParticleRange){100, 100};
        p->size = (ParticleRange){6, 6};
        ecs_modified(world, e, ParticleEmitter);
    }

    for (i = 0; i < 8; i ++) {
        ecs_progress(world, 1.0f / 60.0f);
        box_render_sync(world);
    }

    ecs_add(world, view, ViewFreeze);
    for (i = 0; i < 4; i ++) {
        ecs_progress(world, 1.0f / 60.0f);
        box_render_sync(world);
    }

    ecs_set(world, camera, Position, {40, 0, 0});
    ecs_set(world, camera, Rotation, {0, GLM_PI_2f, 0});
    for (i = 0; i < 8; i ++) {
        ecs_progress(world, 1.0f / 60.0f);
        box_render_sync(world);
    }

    ecs_remove(world, view, ViewFreeze);
    for (i = 0; i < 4; i ++) {
        ecs_progress(world, 1.0f / 60.0f);
        box_render_sync(world);
    }

    char *path = flecs_asprintf("%s/particles_thaw.png", ecs_singleton_get(world, AppStatus)->tmp_dir);
    int w = 0, h = 0, n = 0;
    unsigned char *px = stbi_load(path, &w, &h, &n, 4);
    test_assert(px != NULL);
    test_assert(px[(32 * 64 + 46) * 4 + 1] > 200);
    test_assert(px[(32 * 64 + 18) * 4 + 1] > 200);
    stbi_image_free(px);
    ecs_os_free(path);
    ecs_fini(world);
}
