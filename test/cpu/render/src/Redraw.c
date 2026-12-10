/**
 * @file Redraw.c
 * @brief Tests for the surfaces that redraw on change (SurfaceRedrawOnChange, redraw.c): an idle
 * surface keeps its image, and a change of what its views show makes it draw.
 */

#include <box.h>
#include <bake_test.h>
#include "render.h"
#include <box_render_null.h>

void Redraw_idle_keeps(void) {
    // renderer/redraw
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 5});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera});
    ecs_entity_t shape = ecs_new(world);
    ecs_set(world, shape, Position, {0, 0, 0});
    ecs_set(world, shape, Box, {1, 1, 1});
    ecs_set(world, shape, Rgb, {255, 0, 0});
    ecs_entity_t surface = ecs_new(world);
    ecs_set(world, surface, Surface, {.width = 64, .height = 64,
        .redraw = SurfaceRedrawOnChange});
    for (int32_t i = 0; i < 5; i ++) {
        ecs_progress(world, 0);
    }

    const SurfaceRedrawStatus *status = ecs_get(world, surface, SurfaceRedrawStatus);
    test_assert(status != NULL);
    test_assert(status->drawn >= 1);
    int64_t drawn = status->drawn, kept = status->kept;
    for (int32_t i = 0; i < 4; i ++) {
        ecs_progress(world, 0);
    }

    box_render_sync(world);
    status = ecs_get(world, surface, SurfaceRedrawStatus);
    test_int(status->drawn, drawn);
    test_int(status->kept, kept + 4);
    test_int(ecs_vec_count(&null->last.targets), 1);
    test_bool(ecs_vec_first_t(&null->last.targets, box_render_target_t)->keep, true);
    test_bool(ecs_vec_first_t(&null->last.targets, box_render_target_t)->on_demand, true);

    ecs_fini(world);
    box_render_null_free(null);
}

void Redraw_always_draws(void) {
    // renderer/redraw
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 5});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera});
    ecs_entity_t shape = ecs_new(world);
    ecs_set(world, shape, Position, {0, 0, 0});
    ecs_set(world, shape, Box, {1, 1, 1});
    ecs_entity_t surface = ecs_new(world);
    ecs_set(world, surface, Surface, {.width = 64, .height = 64});
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    for (int32_t i = 0; i < 8; i ++) {
        ecs_progress(world, 0);
        box_render_sync(world);
        test_int(ecs_vec_count(&null->last.targets), 1);
        test_bool(ecs_vec_first_t(&null->last.targets, box_render_target_t)->keep, false);
    }

    test_assert(!ecs_has(world, surface, SurfaceRedrawStatus));

    ecs_fini(world);
    box_render_null_free(null);
}

void Redraw_camera_move_draws(void) {
    // renderer/redraw
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 5});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera});
    ecs_entity_t shape = ecs_new(world);
    ecs_set(world, shape, Position, {0, 0, 0});
    ecs_set(world, shape, Box, {1, 1, 1});
    ecs_entity_t surface = ecs_new(world);
    ecs_set(world, surface, Surface, {.width = 64, .height = 64,
        .redraw = SurfaceRedrawOnChange});
    for (int32_t i = 0; i < 6; i ++) {
        ecs_progress(world, 0);
    }

    int64_t drawn = ecs_get(world, surface, SurfaceRedrawStatus)->drawn;
    ecs_set(world, camera, Position, {1, 0, 5});
    ecs_progress(world, 0);
    test_int(ecs_get(world, surface, SurfaceRedrawStatus)->drawn, drawn + 1);

    ecs_progress(world, 0);
    test_int(ecs_get(world, surface, SurfaceRedrawStatus)->drawn, drawn + 1);

    ecs_fini(world);
    box_render_null_free(null);
}

void Redraw_shape_edit_draws(void) {
    // renderer/redraw
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 5});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera});
    ecs_entity_t shape = ecs_new(world);
    ecs_set(world, shape, Position, {0, 0, 0});
    ecs_set(world, shape, Box, {1, 1, 1});
    ecs_set(world, shape, Rgb, {255, 0, 0});
    ecs_entity_t surface = ecs_new(world);
    ecs_set(world, surface, Surface, {.width = 64, .height = 64,
        .redraw = SurfaceRedrawOnChange});
    for (int32_t i = 0; i < 6; i ++) {
        ecs_progress(world, 0);
    }

    int64_t drawn = ecs_get(world, surface, SurfaceRedrawStatus)->drawn;
    ecs_set(world, shape, Rgb, {0, 255, 0});
    ecs_progress(world, 0);
    test_int(ecs_get(world, surface, SurfaceRedrawStatus)->drawn, drawn + 1);

    ecs_progress(world, 0);
    test_int(ecs_get(world, surface, SurfaceRedrawStatus)->drawn, drawn + 1);
    ecs_set(world, shape, Position, {0, 1, 0});
    ecs_progress(world, 0);
    test_int(ecs_get(world, surface, SurfaceRedrawStatus)->drawn, drawn + 2);

    ecs_progress(world, 0);
    ecs_entity_t added = ecs_new(world);
    ecs_set(world, added, Position, {0, 0, 0});
    ecs_set(world, added, Box, {1, 1, 1});
    ecs_progress(world, 0);
    test_int(ecs_get(world, surface, SurfaceRedrawStatus)->drawn, drawn + 3);

    ecs_progress(world, 0);
    ecs_delete(world, added);
    ecs_progress(world, 0);
    test_int(ecs_get(world, surface, SurfaceRedrawStatus)->drawn, drawn + 4);

    ecs_fini(world);
    box_render_null_free(null);
}

void Redraw_other_scene_keeps(void) {
    // renderer/redraw
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    ecs_entity_t scene = ecs_new(world);
    ecs_add(world, scene, Scene);
    ecs_entity_t camera_a = ecs_new(world);
    ecs_set(world, camera_a, Position, {0, 0, 5});
    ecs_set(world, camera_a, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t camera_b = ecs_new_w_pair(world, EcsChildOf, scene);
    ecs_set(world, camera_b, Position, {0, 0, 5});
    ecs_set(world, camera_b, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t shape_a = ecs_new(world);
    ecs_set(world, shape_a, Position, {0, 0, 0});
    ecs_set(world, shape_a, Box, {1, 1, 1});
    ecs_entity_t shape_b = ecs_new_w_pair(world, EcsChildOf, scene);
    ecs_set(world, shape_b, Position, {0, 0, 0});
    ecs_set(world, shape_b, Box, {1, 1, 1});
    ecs_entity_t root_a = ecs_new(world);
    ecs_entity_t root_b = ecs_new(world);
    ecs_entity_t view_a = ecs_new_w_pair(world, EcsChildOf, root_a);
    ecs_set(world, view_a, View, {.camera = camera_a});
    ecs_entity_t view_b = ecs_new_w_pair(world, EcsChildOf, root_b);
    ecs_set(world, view_b, View, {.camera = camera_b});
    ecs_entity_t surface_a = ecs_new(world);
    ecs_set(world, surface_a, Surface, {.width = 64, .height = 64, .view_root = root_a,
        .redraw = SurfaceRedrawOnChange});
    ecs_entity_t surface_b = ecs_new(world);
    ecs_set(world, surface_b, Surface, {.width = 64, .height = 64, .view_root = root_b,
        .redraw = SurfaceRedrawOnChange});
    for (int32_t i = 0; i < 6; i ++) {
        ecs_progress(world, 0);
    }

    int64_t drawn_a = ecs_get(world, surface_a, SurfaceRedrawStatus)->drawn;
    int64_t drawn_b = ecs_get(world, surface_b, SurfaceRedrawStatus)->drawn;
    ecs_set(world, shape_b, Position, {0, 1, 0});
    ecs_progress(world, 0);
    test_int(ecs_get(world, surface_a, SurfaceRedrawStatus)->drawn, drawn_a);
    test_int(ecs_get(world, surface_b, SurfaceRedrawStatus)->drawn, drawn_b + 1);

    ecs_progress(world, 0);
    ecs_set(world, camera_a, Position, {1, 0, 5});
    ecs_progress(world, 0);
    test_int(ecs_get(world, surface_a, SurfaceRedrawStatus)->drawn, drawn_a + 1);
    test_int(ecs_get(world, surface_b, SurfaceRedrawStatus)->drawn, drawn_b + 1);

    ecs_fini(world);
    box_render_null_free(null);
}

void Redraw_resize_draws(void) {
    // renderer/redraw
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 5});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera});
    ecs_entity_t surface = ecs_new(world);
    ecs_set(world, surface, Surface, {.width = 64, .height = 64,
        .redraw = SurfaceRedrawOnChange});
    for (int32_t i = 0; i < 6; i ++) {
        ecs_progress(world, 0);
    }

    int64_t drawn = ecs_get(world, surface, SurfaceRedrawStatus)->drawn;
    ecs_set(world, surface, Surface, {.width = 96, .height = 64,
        .redraw = SurfaceRedrawOnChange});
    ecs_progress(world, 0);
    test_int(ecs_get(world, surface, SurfaceRedrawStatus)->drawn, drawn + 1);

    ecs_fini(world);
    box_render_null_free(null);
}

void Redraw_bloom_settles(void) {
    // renderer/redraw
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    test_assert(ecs_script_run(world, "redraw",
        "using box.transform\nusing box.camera\nusing box.view\nusing box.effects\n"
        "using box.geometry\nusing box.surface\n"
        "camera { Position: {0, 0, 5}\n Camera: {fov: 60, near_: 0.1} }\n"
        "glow { Bloom: {temporal: 0.5} }\n"
        "main { View: {camera: camera, effects: [{effect: glow}]} }\n"
        "shape { Position: {0, 0, 0}\n Box: {1, 1, 1} }\n"
        "surface { Surface: {width: 64, height: 64, redraw: OnChange} }\n", NULL) == 0);
    ecs_entity_t camera = ecs_lookup(world, "camera");
    ecs_entity_t surface = ecs_lookup(world, "surface");
    for (int32_t i = 0; i < 20; i ++) {
        ecs_progress(world, 0);
    }

    int64_t drawn = ecs_get(world, surface, SurfaceRedrawStatus)->drawn;
    ecs_progress(world, 0);
    test_int(ecs_get(world, surface, SurfaceRedrawStatus)->drawn, drawn);
    ecs_set(world, camera, Position, {1, 0, 5});
    for (int32_t i = 0; i < 20; i ++) {
        ecs_progress(world, 0);
    }

    test_int(ecs_get(world, surface, SurfaceRedrawStatus)->drawn, drawn + 9);

    ecs_fini(world);
    box_render_null_free(null);
}

void Redraw_capture_draws(void) {
    // renderer/redraw
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 5});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera});
    ecs_entity_t surface = ecs_new(world);
    ecs_set(world, surface, Surface, {.width = 64, .height = 64,
        .redraw = SurfaceRedrawOnChange});
    for (int32_t i = 0; i < 6; i ++) {
        ecs_progress(world, 0);
    }

    int64_t drawn = ecs_get(world, surface, SurfaceRedrawStatus)->drawn;
    ecs_set(world, surface, Surface, {.width = 64, .height = 64,
        .write_to_file = "redraw.png", .redraw = SurfaceRedrawOnChange});
    ecs_progress(world, 0);
    box_render_sync(world);
    test_int(ecs_get(world, surface, SurfaceRedrawStatus)->drawn, drawn + 1);
    const box_render_target_t *t = ecs_vec_first_t(&null->last.targets, box_render_target_t);
    test_assert(t->capture_size != 0);
    test_bool(t->keep, false);

    ecs_fini(world);
    box_render_null_free(null);
}
