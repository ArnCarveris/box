/**
 * @file Redraw.c
 * @brief Tests for the surfaces that redraw on change (SurfaceRedrawOnChange) on the webgpu
 * backend: an idle surface renders no target frames, a change renders one, a surface that
 * redraws always renders every frame, a capture of an idle surface shows its views, and a paused
 * EffectClock holds the wind and particles so the surface goes idle.
 */

#include <box.h>
#include <bake_test.h>
#include "render.h"

#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#include <stb_image.h>

void Redraw_idle_stops_gpu_work(void) {
    // renderer/redraw
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 5});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera,
        .clear = {.enabled = true, .color = {0, 0, 0, 255}}});
    ecs_entity_t shape = ecs_new(world);
    ecs_set(world, shape, Position, {0, 0, 0});
    ecs_set(world, shape, Box, {1, 1, 1});
    ecs_entity_t surface = ecs_new(world);
    ecs_set(world, surface, Surface, {.width = 64, .height = 64, .resolution_scale = 1,
        .redraw = SurfaceRedrawOnChange});
    for (int32_t i = 0; i < 10; i ++) {
        ecs_progress(world, 0);
    }

    box_render_sync(world);
    box_render_gpu_stats_t before, after;
    test_assert(box_render_gpu_stats(world, &before));
    test_assert(before.count.frames >= 1);
    for (int32_t i = 0; i < 10; i ++) {
        ecs_progress(world, 0);
    }

    box_render_sync(world);
    test_assert(box_render_gpu_stats(world, &after));
    test_int(after.count.frames, before.count.frames);
    test_int(after.count.passes, before.count.passes);
    test_int(after.count.draws, before.count.draws);
    test_int(after.count.errors, 0);

    ecs_fini(world);
}

void Redraw_changes_draw(void) {
    // renderer/redraw
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    ecs_entity_t texture = ecs_new(world);
    ecs_set(world, texture, TexturePath, {.path = "test/assets/textures/checker_red.png"});
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 5});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera,
        .clear = {.enabled = true, .color = {0, 0, 0, 255}}});
    ecs_entity_t shape = ecs_new(world);
    ecs_set(world, shape, Position, {0, 0, 0});
    ecs_set(world, shape, Box, {1, 1, 1});
    ecs_set(world, shape, Rgb, {255, 255, 255});
    ecs_entity_t surface = ecs_new(world);
    ecs_set(world, surface, Surface, {.width = 64, .height = 64, .resolution_scale = 1,
        .redraw = SurfaceRedrawOnChange});
    for (int32_t i = 0; i < 10; i ++) {
        ecs_progress(world, 0);
    }

    box_render_gpu_stats_t stats;
    box_render_sync(world);
    test_assert(box_render_gpu_stats(world, &stats));
    int64_t frames = stats.count.frames;
    for (int32_t change = 0; change < 5; change ++) {
        if (change == 0) {
            ecs_set(world, camera, Position, {0.5f, 0, 5});
        } else if (change == 1) {
            ecs_set(world, shape, Rgb, {0, 255, 0});
        } else if (change == 2) {
            ecs_set(world, shape, Position, {0, 0.5f, 0});
        } else if (change == 3) {
            ecs_entity_t added = ecs_new(world);
            ecs_set(world, added, Position, {1, 0, 0});
            ecs_set(world, added, Box, {0.5f, 0.5f, 0.5f});
        } else {
            ecs_set(world, shape, PbrTextures, {.albedo = texture});
        }

        for (int32_t i = 0; i < 6; i ++) {
            ecs_progress(world, 0);
        }

        box_render_sync(world);
        test_assert(box_render_gpu_stats(world, &stats));
        test_assert(stats.count.frames > frames);
        frames = stats.count.frames;
        for (int32_t i = 0; i < 4; i ++) {
            ecs_progress(world, 0);
        }

        box_render_sync(world);
        test_assert(box_render_gpu_stats(world, &stats));
        test_int(stats.count.frames, frames);
    }

    test_int(stats.count.errors, 0);

    ecs_fini(world);
}

void Redraw_always_renders(void) {
    // renderer/redraw
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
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
    ecs_set(world, surface, Surface, {.width = 64, .height = 64, .resolution_scale = 1});
    for (int32_t i = 0; i < 5; i ++) {
        ecs_progress(world, 0);
    }

    box_render_sync(world);
    box_render_gpu_stats_t before, after;
    test_assert(box_render_gpu_stats(world, &before));
    for (int32_t i = 0; i < 10; i ++) {
        ecs_progress(world, 0);
    }

    box_render_sync(world);
    test_assert(box_render_gpu_stats(world, &after));
    test_int(after.count.frames, before.count.frames + 10);

    ecs_fini(world);
}

void Redraw_capture_idle_view(void) {
    // renderer/redraw
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 5});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera,
        .clear = {.enabled = true, .color = {0, 0, 255, 255}}});
    ecs_entity_t shape = ecs_new(world);
    ecs_set(world, shape, Position, {0, 0, 0});
    ecs_set(world, shape, Box, {2, 2, 2});
    ecs_set(world, shape, Rgb, {255, 255, 255});
    ecs_set(world, shape, Emissive, {.strength = 1, .color = {255, 255, 255}});
    ecs_entity_t surface = ecs_new(world);
    ecs_set(world, surface, Surface, {.width = 64, .height = 64, .resolution_scale = 1,
        .redraw = SurfaceRedrawOnChange});
    for (int32_t i = 0; i < 10; i ++) {
        ecs_progress(world, 0);
    }

    box_render_sync(world);
    box_render_gpu_stats_t before, after;
    test_assert(box_render_gpu_stats(world, &before));
    ecs_set(world, surface, Surface, {.width = 64, .height = 64, .resolution_scale = 1,
        .write_to_file = "redraw.png", .redraw = SurfaceRedrawOnChange});
    ecs_progress(world, 0);
    box_render_sync(world);
    test_assert(box_render_gpu_stats(world, &after));
    test_int(after.count.frames, before.count.frames + 1);
    test_int(after.count.captures, before.count.captures + 1);

    char *path = flecs_asprintf("%s/redraw.png", ecs_singleton_get(world, AppStatus)->tmp_dir);
    int w = 0, h = 0, n = 0;
    unsigned char *px = stbi_load(path, &w, &h, &n, 4);
    test_assert(px != NULL);
    test_int(w, 64);
    test_int(h, 64);
    const unsigned char *corner = px;
    const unsigned char *center = px + (32 * 64 + 32) * 4;
    test_int(corner[0], 0);
    test_int(corner[2], 255);
    test_assert(center[0] > 128);
    test_assert(center[1] > 128);
    stbi_image_free(px);
    ecs_os_free(path);

    ecs_fini(world);
}

void Redraw_paused_effects_stop_gpu_work(void) {
    // renderer/redraw
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    ecs_singleton_set(world, GameClock, {.paused = true, .scale = 1});
    ecs_singleton_set(world, ParticlePreview, {.enabled = true});
    ecs_singleton_set(world, Wind, {.direction = {1, 0}, .speed = 4});
    ecs_set(world, ecs_new(world), MeshShader, {.wind = true});
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 1, 6});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera,
        .clear = {.enabled = true, .color = {0, 0, 0, 255}}});
    ecs_entity_t pole = ecs_new(world);
    ecs_set(world, pole, Position, {1, 0, 0});
    ecs_set(world, pole, Box, {0.2f, 3, 0.2f});
    ecs_set(world, pole, WindSway, {.bend = 0.05f, .height = 3});
    ecs_entity_t chimney = ecs_new(world);
    ecs_set(world, chimney, Position, {-1, 0, 0});
    ecs_set(world, chimney, ParticleEmitter, {.max = 32, .rate = 10, .lifetime = {1, 2}});
    ecs_entity_t surface = ecs_new(world);
    ecs_set(world, surface, Surface, {.width = 64, .height = 64, .resolution_scale = 1,
        .redraw = SurfaceRedrawOnChange});
    for (int32_t i = 0; i < 10; i ++) {
        ecs_progress(world, 1.0f / 60.0f);
    }

    box_render_sync(world);
    box_render_gpu_stats_t before, after;
    test_assert(box_render_gpu_stats(world, &before));
    for (int32_t i = 0; i < 10; i ++) {
        ecs_progress(world, 1.0f / 60.0f);
    }

    box_render_sync(world);
    test_assert(box_render_gpu_stats(world, &after));
    test_int(after.count.frames, before.count.frames + 10);

    ecs_singleton_set(world, EffectClock, {.paused = true});
    for (int32_t i = 0; i < 10; i ++) {
        ecs_progress(world, 1.0f / 60.0f);
    }

    box_render_sync(world);
    test_assert(box_render_gpu_stats(world, &before));
    for (int32_t i = 0; i < 10; i ++) {
        ecs_progress(world, 1.0f / 60.0f);
    }

    box_render_sync(world);
    test_assert(box_render_gpu_stats(world, &after));
    test_int(after.count.frames, before.count.frames);
    test_int(after.count.errors, 0);

    ecs_fini(world);
}
