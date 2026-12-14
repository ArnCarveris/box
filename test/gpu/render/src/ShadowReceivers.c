/**
 * @file ShadowReceivers.c
 * @brief Tests that a cascade leaves out the dynamic casters whose shadow falls on no surface the
 * view draws (CullSettings.receivers), that it keeps every static caster in its cache, restores
 * it where the view reads the cascade, keeps the casters of surfaces it sees at a grazing angle,
 * and that what the view draws does not change, with the GPU backend.
 *
 * The camera stands 2 units above a white floor and looks down -z into a 64x64 image, lit by a
 * sun that shines straight down. A wall 10 units in front of it hides the floor behind it. A
 * slab 1.5 units above the floor 5 units in front of the camera shadows the visible floor, a
 * slab 3 units above the floor 20 units in front of it shadows only the floor behind the wall.
 * The slabs have a DynamicTransform when the test is about dynamic casters.
 */

#include <box.h>
#include <bake_test.h>
#include "render.h"
#include "render_test.h"
#include "gpu_probes.h"

#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#include <stb_image.h>

void ShadowReceivers_occluded_casters_culled(void) {
    int32_t visible[2] = {0};
    unsigned char *px[2] = {NULL};
    int32_t pass;
    for (pass = 0; pass < 2; pass ++) {
        ecs_world_t *world = ecs_init();
        ECS_IMPORT(world, Box);
        App *app = ecs_singleton_get_mut(world, App);
        app->headless = true;
        app->unpaced = true;
        ecs_singleton_modified(world, App);
        ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
        ecs_singleton_set(world, AmbientLight, {.intensity = 0});
        ecs_entity_t floor = ecs_new(world);
        ecs_set(world, floor, Position, {0, -0.1f, 0});
        ecs_set(world, floor, Box, {80, 0.2f, 80});
        ecs_set(world, floor, Rgb, {255, 255, 255});
        ecs_set(world, floor, PbrMaterial, {.roughness = 1});
        ecs_entity_t wall = ecs_new(world);
        ecs_set(world, wall, Position, {0, 5, -10});
        ecs_set(world, wall, Box, {40, 10, 0.5f});
        ecs_set(world, wall, Rgb, {255, 255, 255});
        ecs_entity_t near = ecs_new(world);
        ecs_set(world, near, Position, {0, 1.5f, -5});
        ecs_set(world, near, Box, {1, 0.2f, 1});
        ecs_add(world, near, DynamicTransform);
        ecs_entity_t hidden = ecs_new(world);
        ecs_set(world, hidden, Position, {0, 3, -20});
        ecs_set(world, hidden, Box, {4, 0.5f, 6});
        ecs_add(world, hidden, DynamicTransform);
        ecs_entity_t sun = ecs_new(world);
        ecs_set(world, sun, Rotation, {(float)GLM_PI_2, 0, 0});
        ecs_set(world, sun, DirectionalLight, {.intensity = GLM_PIf});
        ecs_entity_t camera = ecs_new(world);
        ecs_set(world, camera, Position, {0, 2, 0});
        ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
        ecs_entity_t view = ecs_new(world);
        ecs_add(world, view, View);
        View *v = ecs_get_mut(world, view, View);
        v->camera = camera;
        v->clear = (ClearSettings){.enabled = true, .color = {0, 0, 0, 255}};
        v->shadows.enabled = true;
        v->shadows.cascades = 1;
        v->shadows.resolution = 1024;
        v->shadows.max_distance = 40;
        v->culling.receivers = pass == 0;
        ecs_modified(world, view, View);
        ecs_entity_t e = ecs_entity(world, { .name = "capture" });
        ecs_set(world, e, Surface, {.width = 64, .height = 64,
            .write_to_file = "receivers.png", .resolution_scale = 1});
        int32_t i;
        for (i = 0; i < 4; i ++) {
            ecs_progress(world, 0);
            box_render_sync(world);
        }

        box_render_gpu_stats_t stats;
        test_assert(box_render_gpu_stats(world, &stats));
        test_int(stats.count.errors, 0);
        box_render_cull_stats_t cull;
        test_bool(box_render_gpu_cull_frustum(world, view, 0, &cull), true);
        visible[pass] = cull.visible;
        char *path = flecs_asprintf("%s/receivers.png",
            ecs_singleton_get(world, AppStatus)->tmp_dir);
        int w = 0, h = 0, n = 0;
        px[pass] = stbi_load(path, &w, &h, &n, 4);
        test_assert(px[pass] != NULL);
        test_int(w, 64);
        test_int(h, 64);
        ecs_os_free(path);
        ecs_fini(world);
    }

    test_int(visible[1], 2);
    test_int(visible[0], 1);
    test_assert(px[1][(54 * 64 + 32) * 4] + 40 < px[1][(54 * 64 + 10) * 4]);
    int32_t i;
    for (i = 0; i < 64 * 64 * 4; i ++) {
        test_int(px[0][i], px[1][i]);
    }

    stbi_image_free(px[0]);
    stbi_image_free(px[1]);
}

void ShadowReceivers_static_casters_kept_for_hidden_receivers(void) {
    int64_t kept[2] = {0}, draws[2] = {0};
    unsigned char *px[2] = {NULL};
    int32_t pass;
    for (pass = 0; pass < 2; pass ++) {
        ecs_world_t *world = ecs_init();
        ECS_IMPORT(world, Box);
        App *app = ecs_singleton_get_mut(world, App);
        app->headless = true;
        app->unpaced = true;
        ecs_singleton_modified(world, App);
        ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
        ecs_singleton_set(world, AmbientLight, {.intensity = 0});
        ecs_entity_t floor = ecs_new(world);
        ecs_set(world, floor, Position, {0, -0.1f, 0});
        ecs_set(world, floor, Box, {80, 0.2f, 80});
        ecs_set(world, floor, Rgb, {255, 255, 255});
        ecs_set(world, floor, PbrMaterial, {.roughness = 1});
        ecs_entity_t wall = ecs_new(world);
        ecs_set(world, wall, Position, {0, 5, -10});
        ecs_set(world, wall, Box, {40, 10, 0.5f});
        ecs_set(world, wall, Rgb, {255, 255, 255});
        ecs_entity_t near = ecs_new(world);
        ecs_set(world, near, Position, {0, 1.5f, -5});
        ecs_set(world, near, Box, {1, 0.2f, 1});
        ecs_entity_t hidden = ecs_new(world);
        ecs_set(world, hidden, Position, {0, 3, -20});
        ecs_set(world, hidden, Box, {4, 0.5f, 6});
        ecs_entity_t sun = ecs_new(world);
        ecs_set(world, sun, Rotation, {(float)GLM_PI_2, 0, 0});
        ecs_set(world, sun, DirectionalLight, {.intensity = GLM_PIf});
        ecs_entity_t camera = ecs_new(world);
        ecs_set(world, camera, Position, {0, 2, 0});
        ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
        ecs_entity_t view = ecs_new(world);
        ecs_add(world, view, View);
        View *v = ecs_get_mut(world, view, View);
        v->camera = camera;
        v->clear = (ClearSettings){.enabled = true, .color = {0, 0, 0, 255}};
        v->shadows.enabled = true;
        v->shadows.cascades = 1;
        v->shadows.resolution = 1024;
        v->shadows.max_distance = 40;
        v->culling.receivers = pass == 0;
        ecs_modified(world, view, View);
        ecs_entity_t e = ecs_entity(world, { .name = "capture" });
        ecs_set(world, e, Surface, {.width = 64, .height = 64,
            .write_to_file = "revealed.png", .resolution_scale = 1});
        ecs_progress(world, 0);
        box_render_sync(world);
        ecs_delete(world, wall);
        box_render_gpu_stats_t before, after;
        test_assert(box_render_gpu_stats(world, &before));
        int32_t i;
        for (i = 0; i < 3; i ++) {
            ecs_progress(world, 0);
            box_render_sync(world);
        }

        test_assert(box_render_gpu_stats(world, &after));
        test_int(after.count.errors, 0);
        test_int(after.count.shadow_cascades, before.count.shadow_cascades);
        kept[pass] = after.count.shadow_cascades_kept - before.count.shadow_cascades_kept;
        draws[pass] = after.count.shadow_draws - before.count.shadow_draws;
        char *path = flecs_asprintf("%s/revealed.png",
            ecs_singleton_get(world, AppStatus)->tmp_dir);
        int w = 0, h = 0, n = 0;
        px[pass] = stbi_load(path, &w, &h, &n, 4);
        test_assert(px[pass] != NULL);
        test_int(w, 64);
        test_int(h, 64);
        ecs_os_free(path);
        ecs_fini(world);
    }

    test_int(kept[0], 3);
    test_int(kept[1], 3);
    test_int(draws[0], draws[1]);
    test_assert(px[1][(37 * 64 + 32) * 4] + 40 < px[1][(37 * 64 + 10) * 4]);
    int32_t i;
    for (i = 0; i < 64 * 64 * 4; i ++) {
        test_int(px[0][i], px[1][i]);
    }

    stbi_image_free(px[0]);
    stbi_image_free(px[1]);
}

void ShadowReceivers_thin_occluders_keep_casters_behind_them(void) {
    int32_t visible[2] = {0};
    unsigned char *px[2] = {NULL};
    int32_t pass;
    for (pass = 0; pass < 2; pass ++) {
        ecs_world_t *world = ecs_init();
        ECS_IMPORT(world, Box);
        App *app = ecs_singleton_get_mut(world, App);
        app->headless = true;
        app->unpaced = true;
        ecs_singleton_modified(world, App);
        ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
        ecs_singleton_set(world, AmbientLight, {.intensity = 0});
        ecs_entity_t floor = ecs_new(world);
        ecs_set(world, floor, Position, {0, -0.1f, 0});
        ecs_set(world, floor, Box, {80, 0.2f, 80});
        ecs_set(world, floor, Rgb, {255, 255, 255});
        ecs_set(world, floor, PbrMaterial, {.roughness = 1});
        ecs_entity_t wall = ecs_new(world);
        ecs_set(world, wall, Position, {0, 5, -10});
        ecs_set(world, wall, Box, {40, 10, 0.5f});
        ecs_set(world, wall, Rgb, {255, 255, 255});
        int32_t i;
        for (i = 0; i < 21; i ++) {
            ecs_entity_t pole = ecs_new(world);
            ecs_set(world, pole, Position, {-3.0f + 0.3f * (float)i, 2, -3});
            ecs_set(world, pole, Box, {0.05f, 4, 0.05f});
            ecs_set(world, pole, Rgb, {255, 255, 255});
            ecs_add(world, pole, DynamicTransform);
        }

        ecs_entity_t between = ecs_new(world);
        ecs_set(world, between, Position, {0, 1, -6});
        ecs_set(world, between, Box, {2, 0.2f, 2});
        ecs_add(world, between, DynamicTransform);
        ecs_entity_t hidden = ecs_new(world);
        ecs_set(world, hidden, Position, {0, 3, -20});
        ecs_set(world, hidden, Box, {4, 0.5f, 6});
        ecs_add(world, hidden, DynamicTransform);
        ecs_entity_t sun = ecs_new(world);
        ecs_set(world, sun, Rotation, {(float)GLM_PI_2, 0, 0});
        ecs_set(world, sun, DirectionalLight, {.intensity = GLM_PIf});
        ecs_entity_t camera = ecs_new(world);
        ecs_set(world, camera, Position, {0, 2, 0});
        ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
        ecs_entity_t view = ecs_new(world);
        ecs_add(world, view, View);
        View *v = ecs_get_mut(world, view, View);
        v->camera = camera;
        v->clear = (ClearSettings){.enabled = true, .color = {0, 0, 0, 255}};
        v->shadows.enabled = true;
        v->shadows.cascades = 1;
        v->shadows.resolution = 1024;
        v->shadows.max_distance = 40;
        v->culling.receivers = pass == 0;
        ecs_modified(world, view, View);
        ecs_entity_t e = ecs_entity(world, { .name = "capture" });
        ecs_set(world, e, Surface, {.width = 64, .height = 64,
            .write_to_file = "thin.png", .resolution_scale = 1});
        for (i = 0; i < 4; i ++) {
            ecs_progress(world, 0);
            box_render_sync(world);
        }

        box_render_gpu_stats_t stats;
        test_assert(box_render_gpu_stats(world, &stats));
        test_int(stats.count.errors, 0);
        box_render_cull_stats_t cull;
        test_bool(box_render_gpu_cull_frustum(world, view, 0, &cull), true);
        visible[pass] = cull.visible;
        char *path = flecs_asprintf("%s/thin.png",
            ecs_singleton_get(world, AppStatus)->tmp_dir);
        int w = 0, h = 0, n = 0;
        px[pass] = stbi_load(path, &w, &h, &n, 4);
        test_assert(px[pass] != NULL);
        test_int(w, 64);
        test_int(h, 64);
        ecs_os_free(path);
        ecs_fini(world);
    }

    test_int(visible[1], visible[0] + 1);
    int32_t i, shaded = 0;
    for (i = 0; i < 64 * 64 * 4; i ++) {
        test_int(px[0][i], px[1][i]);
    }

    for (i = 0; i < 64; i ++) {
        shaded += px[1][(40 * 64 + i) * 4] < 40;
    }

    test_assert(shaded > 4);
    stbi_image_free(px[0]);
    stbi_image_free(px[1]);
}

void ShadowReceivers_region_refresh_pools_casters(void) {
    int64_t draws[2] = {0}, pooled[2] = {0}, runs[2] = {0};
    unsigned char *px[2] = {NULL};
    int32_t pass;
    for (pass = 0; pass < 2; pass ++) {
        ecs_world_t *world = ecs_init();
        ECS_IMPORT(world, Box);
        App *app = ecs_singleton_get_mut(world, App);
        app->headless = true;
        app->unpaced = true;
        ecs_singleton_modified(world, App);
        ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
        ecs_singleton_set(world, AmbientLight, {.intensity = 0});
        ecs_entity_t floor = ecs_new(world);
        ecs_set(world, floor, Position, {0, -0.1f, 0});
        ecs_set(world, floor, Box, {80, 0.2f, 80});
        ecs_set(world, floor, Rgb, {255, 255, 255});
        ecs_set(world, floor, PbrMaterial, {.roughness = 1});
        ecs_entity_t wall = ecs_new(world);
        ecs_set(world, wall, Position, {0, 5, -10});
        ecs_set(world, wall, Box, {40, 10, 0.5f});
        ecs_set(world, wall, Rgb, {255, 255, 255});
        int32_t i;
        for (i = 0; i < 12; i ++) {
            ecs_entity_t caster = ecs_new(world);
            ecs_set(world, caster, Position, {-3.3f + 0.6f * (float)i, 3, -20});
            ecs_set(world, caster, Sphere, {.segments = 8 + i, .radius = 0.5f});
        }

        ecs_entity_t sun = ecs_new(world);
        ecs_set(world, sun, Rotation, {(float)GLM_PI_2, 0, 0});
        ecs_set(world, sun, DirectionalLight, {.intensity = GLM_PIf});
        ecs_entity_t camera = ecs_new(world);
        ecs_set(world, camera, Position, {0, 2, 0});
        ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
        ecs_entity_t view = ecs_new(world);
        ecs_add(world, view, View);
        View *v = ecs_get_mut(world, view, View);
        v->camera = camera;
        v->clear = (ClearSettings){.enabled = true, .color = {0, 0, 0, 255}};
        v->shadows.enabled = true;
        v->shadows.cascades = 1;
        v->shadows.resolution = 1024;
        v->shadows.max_distance = 40;
        v->culling.receivers = pass == 0;
        ecs_modified(world, view, View);
        ecs_entity_t e = ecs_entity(world, { .name = "capture" });
        ecs_set(world, e, Surface, {.width = 64, .height = 64,
            .write_to_file = "pooled.png", .resolution_scale = 1});
        ecs_progress(world, 0);
        box_render_sync(world);
        ecs_delete(world, wall);
        ecs_entity_t bar = ecs_new(world);
        ecs_set(world, bar, Position, {0, 4.5f, -20.45f});
        ecs_set(world, bar, Box, {7.5f, 0.1f, 0.1f});
        box_render_gpu_stats_t before, after;
        test_assert(box_render_gpu_stats(world, &before));
        for (i = 0; i < 3; i ++) {
            ecs_progress(world, 0);
            box_render_sync(world);
        }

        test_assert(box_render_gpu_stats(world, &after));
        test_int(after.count.errors, 0);
        test_int(after.count.shadow_cascades, before.count.shadow_cascades);
        draws[pass] = after.count.shadow_draws - before.count.shadow_draws;
        pooled[pass] = after.count.pooled_draws - before.count.pooled_draws;
        runs[pass] = after.count.pooled_runs - before.count.pooled_runs;
        char *path = flecs_asprintf("%s/pooled.png",
            ecs_singleton_get(world, AppStatus)->tmp_dir);
        int w = 0, h = 0, n = 0;
        px[pass] = stbi_load(path, &w, &h, &n, 4);
        test_assert(px[pass] != NULL);
        test_int(w, 64);
        test_int(h, 64);
        ecs_os_free(path);
        ecs_fini(world);
    }

    test_int(draws[0], draws[1]);
    test_int(pooled[0], pooled[1]);
    test_assert(pooled[0] > 0);
    test_assert(runs[0] >= 2 * pooled[0]);
    test_assert(draws[0] < 12);
    int32_t i, lo = 255, hi = 0;
    for (i = 0; i < 64 * 64 * 4; i ++) {
        test_int(px[0][i], px[1][i]);
    }

    for (i = 30 * 64; i < 46 * 64; i ++) {
        lo = px[1][i * 4] < lo ? px[1][i * 4] : lo;
        hi = px[1][i * 4] > hi ? px[1][i * 4] : hi;
    }

    test_assert(lo + 40 < hi);

    stbi_image_free(px[0]);
    stbi_image_free(px[1]);
}

void ShadowReceivers_masked_restore_keeps_static_shadows(void) {
    unsigned char *px[2] = {NULL};
    int32_t pass, i;
    for (pass = 0; pass < 2; pass ++) {
        ecs_world_t *world = ecs_init();
        ECS_IMPORT(world, Box);
        App *app = ecs_singleton_get_mut(world, App);
        app->headless = true;
        app->unpaced = true;
        ecs_singleton_modified(world, App);
        ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
        ecs_singleton_set(world, AmbientLight, {.intensity = 0});
        ecs_entity_t floor = ecs_new(world);
        ecs_set(world, floor, Position, {0, -0.1f, 0});
        ecs_set(world, floor, Box, {80, 0.2f, 80});
        ecs_set(world, floor, Rgb, {255, 255, 255});
        ecs_set(world, floor, PbrMaterial, {.roughness = 1});
        ecs_entity_t wall = ecs_new(world);
        ecs_set(world, wall, Position, {0, 5, -10});
        ecs_set(world, wall, Box, {40, 10, 0.5f});
        ecs_set(world, wall, Rgb, {255, 255, 255});

        ecs_entity_t near = ecs_new(world);
        ecs_set(world, near, Position, {0, 1.5f, -5});
        ecs_set(world, near, Box, {1, 0.2f, 1});
        ecs_add(world, near, DynamicTransform);
        ecs_entity_t still = ecs_new(world);
        ecs_set(world, still, Position, {2, 1.5f, -5});
        ecs_set(world, still, Box, {1, 0.2f, 1});
        ecs_entity_t hidden = ecs_new(world);
        ecs_set(world, hidden, Position, {0, 3, -20});
        ecs_set(world, hidden, Box, {4, 0.5f, 6});
        ecs_entity_t sun = ecs_new(world);
        ecs_set(world, sun, Rotation, {(float)GLM_PI_2, 0, 0});
        ecs_set(world, sun, DirectionalLight, {.intensity = GLM_PIf});
        ecs_entity_t camera = ecs_new(world);
        ecs_set(world, camera, Position, {0, 2, 0});
        ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
        ecs_entity_t view = ecs_new(world);
        ecs_add(world, view, View);
        View *v = ecs_get_mut(world, view, View);
        v->camera = camera;
        v->clear = (ClearSettings){.enabled = true, .color = {0, 0, 0, 255}};
        v->shadows.enabled = true;
        v->shadows.cascades = 2;
        v->shadows.resolution = 1024;
        v->shadows.max_distance = 40;
        v->culling.receivers = pass == 0;
        ecs_modified(world, view, View);
        ecs_entity_t e = ecs_entity(world, { .name = "capture" });
        ecs_set(world, e, Surface, {.width = 64, .height = 64,
            .write_to_file = "receivers_restore.png", .resolution_scale = 1});
        for (i = 0; i < 6; i ++) {
            ecs_set(world, near, Position, {0, 1.5f, -5.0f + 0.05f * (float)i});
            ecs_progress(world, 0);
            box_render_sync(world);
        }

        box_render_gpu_stats_t stats;
        test_assert(box_render_gpu_stats(world, &stats));
        test_int(stats.count.errors, 0);
        char *path = flecs_asprintf("%s/receivers_restore.png",
            ecs_singleton_get(world, AppStatus)->tmp_dir);
        int w = 0, h = 0, n = 0;
        px[pass] = stbi_load(path, &w, &h, &n, 4);
        test_assert(px[pass] != NULL);
        test_int(w, 64);
        test_int(h, 64);
        ecs_os_free(path);
        ecs_fini(world);
    }

    test_assert(px[1][(54 * 64 + 32) * 4] + 40 < px[1][(54 * 64 + 10) * 4]);
    test_assert(px[1][(54 * 64 + 54) * 4] + 40 < px[1][(54 * 64 + 10) * 4]);
    for (i = 0; i < 64 * 64 * 4; i ++) {
        test_int(px[0][i], px[1][i]);
    }

    stbi_image_free(px[0]);
    stbi_image_free(px[1]);
}

void ShadowReceivers_small_casters_over_grazing_receivers_kept(void) {
    unsigned char *px[2] = {NULL};
    int32_t pass, i;
    for (pass = 0; pass < 2; pass ++) {
        ecs_world_t *world = ecs_init();
        ECS_IMPORT(world, Box);
        App *app = ecs_singleton_get_mut(world, App);
        app->headless = true;
        app->unpaced = true;
        ecs_singleton_modified(world, App);
        ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
        ecs_singleton_set(world, AmbientLight, {.intensity = 0});
        ecs_entity_t floor = ecs_new(world);
        ecs_set(world, floor, Position, {0, -0.1f, 0});
        ecs_set(world, floor, Box, {80, 0.2f, 80});
        ecs_set(world, floor, Rgb, {255, 255, 255});
        ecs_set(world, floor, PbrMaterial, {.roughness = 1});
        ecs_entity_t wall = ecs_new(world);
        ecs_set(world, wall, Position, {0, 5, -10});
        ecs_set(world, wall, Box, {40, 10, 0.5f});
        ecs_set(world, wall, Rgb, {255, 255, 255});

        ecs_entity_t small = ecs_new(world);
        ecs_set(world, small, Position, {2, 1.5f, -5});
        ecs_set(world, small, Box, {0.3f, 0.2f, 0.3f});
        ecs_add(world, small, DynamicTransform);
        ecs_entity_t hidden = ecs_new(world);
        ecs_set(world, hidden, Position, {0, 3, -20});
        ecs_set(world, hidden, Box, {4, 0.5f, 6});
        ecs_entity_t sun = ecs_new(world);
        ecs_set(world, sun, Rotation, {(float)GLM_PI_2, 0, 0});
        ecs_set(world, sun, DirectionalLight, {.intensity = GLM_PIf});
        ecs_entity_t camera = ecs_new(world);
        ecs_set(world, camera, Position, {0, 2, 0});
        ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
        ecs_entity_t view = ecs_new(world);
        ecs_add(world, view, View);
        View *v = ecs_get_mut(world, view, View);
        v->camera = camera;
        v->clear = (ClearSettings){.enabled = true, .color = {0, 0, 0, 255}};
        v->shadows.enabled = true;
        v->shadows.cascades = 2;
        v->shadows.resolution = 1024;
        v->shadows.max_distance = 40;
        v->culling.receivers = pass == 0;
        ecs_modified(world, view, View);
        ecs_entity_t e = ecs_entity(world, { .name = "capture" });
        ecs_set(world, e, Surface, {.width = 64, .height = 64,
            .write_to_file = "receivers_small.png", .resolution_scale = 1});
        for (i = 0; i < 6; i ++) {
            ecs_progress(world, 0);
            box_render_sync(world);
        }

        box_render_gpu_stats_t stats;
        test_assert(box_render_gpu_stats(world, &stats));
        test_int(stats.count.errors, 0);
        char *path = flecs_asprintf("%s/receivers_small.png",
            ecs_singleton_get(world, AppStatus)->tmp_dir);
        int w = 0, h = 0, n = 0;
        px[pass] = stbi_load(path, &w, &h, &n, 4);
        test_assert(px[pass] != NULL);
        test_int(w, 64);
        test_int(h, 64);
        ecs_os_free(path);
        ecs_fini(world);
    }

    test_assert(px[1][(54 * 64 + 54) * 4] + 40 < px[1][(54 * 64 + 10) * 4]);
    for (i = 0; i < 64 * 64 * 4; i ++) {
        test_int(px[0][i], px[1][i]);
    }

    stbi_image_free(px[0]);
    stbi_image_free(px[1]);
}
