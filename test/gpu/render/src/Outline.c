/**
 * @file Outline.c
 * @brief Tests for the outline of a view (ViewOutline): the line around a selected mesh, no pass
 * without entities or after they are cleared, the active color, the children of a selected
 * entity, the instances of a prefab and the hidden opacity behind other geometry; checked on PNG
 * captures.
 *
 * The cases look straight down from 10 units with a 60 degree field of view into a black 128
 * pixel capture, at boxes of black albedo that show their emission. A box top 9.5 units below
 * the camera has 11.67 pixels a unit, +X right, the origin at the center.
 */

#include <box.h>
#include <bake_test.h>
#include <math.h>
#include "render.h"

#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#include <stb_image.h>

void Outline_selected_box(void)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    ecs_singleton_set(world, AmbientLight, {.sky = {255, 255, 255}, .ground = {255, 255, 255},
        .intensity = 0});
    ecs_entity_t light = ecs_new(world);
    ecs_set(world, light, Position, {1000, 1000, 1000});
    ecs_set(world, light, PointLight, {.intensity = 0, .range = 0.1f});
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 10, 0});
    ecs_set(world, camera, Rotation, {-GLM_PI_2f, 0, 0});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f, .far_ = 2000});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera,
        .clear = {.enabled = true, .color = {0, 0, 0, 255}},
        .lighting = {.enabled = true}});
    ecs_entity_t surface = ecs_new(world);
    ecs_set(world, surface, Surface, {.width = 128, .height = 128,
        .write_to_file = ECS_CONST_CAST(char*, "outline_selected_box.png"),
        .resolution_scale = 1});
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Position, {0, 0, 0});
    ecs_set(world, e, Box, {4, 1, 4});
    ecs_set(world, e, Rgb, {0, 0, 0});
    ecs_set(world, e, PbrMaterial, {.metallic = 1, .roughness = 1});
    ecs_set(world, e, Emissive, {.strength = 1, .color = {255, 0, 0}});
    ViewOutline *outline = ecs_ensure(world, view, ViewOutline);
    ecs_vec_append_t(NULL, &outline->entities, ecs_entity_t)[0] = e;
    outline->color = (rgba){0, 255, 0, 255};
    outline->width = 3;
    ecs_modified(world, view, ViewOutline);
    box_render_gpu_stats_t after;
    for (int32_t i = 0; i < 6; i ++) {
        ecs_progress(world, 1.0f / 60);
        box_render_sync(world);
    }

    test_bool(box_render_gpu_stats(world, &after), true);
    char *path_px = flecs_asprintf("%s/outline_selected_box.png",
        ecs_singleton_get(world, AppStatus)->tmp_dir);
    int w_px = 0, h_px = 0, n_px = 0;
    unsigned char *px = stbi_load(path_px, &w_px, &h_px, &n_px, 4);
    test_assert(px != NULL);
    test_int(w_px, 128);
    test_int(h_px, 128);
    ecs_os_free(path_px);
    test_int(after.count.errors, 0);
    test_int(after.count.shader_errors, 0);
    test_assert(after.count.outline_passes >= 5);
    const unsigned char *inside = px + (64 * 128 + 75) * 4;
    test_assert(inside[0] > 100);
    test_assert(inside[1] < 60);
    for (int32_t i = 87; i <= 89; i ++) {
        const unsigned char *right = px + (64 * 128 + i) * 4;
        const unsigned char *left = px + (64 * 128 + 127 - i) * 4;
        const unsigned char *bottom = px + (i * 128 + 64) * 4;
        test_assert(right[1] > 200);
        test_assert(right[0] < 60);
        test_assert(left[1] > 200);
        test_assert(bottom[1] > 200);
    }

    const unsigned char *outside = px + (64 * 128 + 96) * 4;
    test_assert(outside[0] < 20);
    test_assert(outside[1] < 20);
    stbi_image_free(px);
    ecs_fini(world);
}

void Outline_no_entities(void)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    ecs_singleton_set(world, AmbientLight, {.sky = {255, 255, 255}, .ground = {255, 255, 255},
        .intensity = 0});
    ecs_entity_t light = ecs_new(world);
    ecs_set(world, light, Position, {1000, 1000, 1000});
    ecs_set(world, light, PointLight, {.intensity = 0, .range = 0.1f});
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 10, 0});
    ecs_set(world, camera, Rotation, {-GLM_PI_2f, 0, 0});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f, .far_ = 2000});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera,
        .clear = {.enabled = true, .color = {0, 0, 0, 255}},
        .lighting = {.enabled = true}});
    ecs_entity_t surface = ecs_new(world);
    ecs_set(world, surface, Surface, {.width = 128, .height = 128,
        .write_to_file = ECS_CONST_CAST(char*, "outline_no_entities.png"),
        .resolution_scale = 1});
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Position, {0, 0, 0});
    ecs_set(world, e, Box, {4, 1, 4});
    ecs_set(world, e, Rgb, {0, 0, 0});
    ecs_set(world, e, PbrMaterial, {.metallic = 1, .roughness = 1});
    ecs_set(world, e, Emissive, {.strength = 1, .color = {255, 0, 0}});
    ViewOutline *outline = ecs_ensure(world, view, ViewOutline);
    outline->color = (rgba){0, 255, 0, 255};
    outline->width = 3;
    ecs_modified(world, view, ViewOutline);
    box_render_gpu_stats_t after;
    for (int32_t i = 0; i < 6; i ++) {
        ecs_progress(world, 1.0f / 60);
        box_render_sync(world);
    }

    test_bool(box_render_gpu_stats(world, &after), true);
    char *path_px = flecs_asprintf("%s/outline_no_entities.png",
        ecs_singleton_get(world, AppStatus)->tmp_dir);
    int w_px = 0, h_px = 0, n_px = 0;
    unsigned char *px = stbi_load(path_px, &w_px, &h_px, &n_px, 4);
    test_assert(px != NULL);
    test_int(w_px, 128);
    test_int(h_px, 128);
    ecs_os_free(path_px);
    test_int(after.count.errors, 0);
    test_int(after.count.outline_passes, 0);
    for (int32_t i = 87; i <= 89; i ++) {
        const unsigned char *right = px + (64 * 128 + i) * 4;
        test_assert(right[0] < 20);
        test_assert(right[1] < 20);
    }

    const unsigned char *inside = px + (64 * 128 + 75) * 4;
    test_assert(inside[0] > 100);
    stbi_image_free(px);
    ecs_fini(world);
}

void Outline_cleared(void)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    ecs_singleton_set(world, AmbientLight, {.sky = {255, 255, 255}, .ground = {255, 255, 255},
        .intensity = 0});
    ecs_entity_t light = ecs_new(world);
    ecs_set(world, light, Position, {1000, 1000, 1000});
    ecs_set(world, light, PointLight, {.intensity = 0, .range = 0.1f});
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 10, 0});
    ecs_set(world, camera, Rotation, {-GLM_PI_2f, 0, 0});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f, .far_ = 2000});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera,
        .clear = {.enabled = true, .color = {0, 0, 0, 255}},
        .lighting = {.enabled = true}});
    ecs_entity_t surface = ecs_new(world);
    ecs_set(world, surface, Surface, {.width = 128, .height = 128,
        .write_to_file = ECS_CONST_CAST(char*, "outline_cleared.png"),
        .resolution_scale = 1});
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Position, {0, 0, 0});
    ecs_set(world, e, Box, {4, 1, 4});
    ecs_set(world, e, Rgb, {0, 0, 0});
    ecs_set(world, e, PbrMaterial, {.metallic = 1, .roughness = 1});
    ecs_set(world, e, Emissive, {.strength = 1, .color = {255, 0, 0}});
    ViewOutline *outline = ecs_ensure(world, view, ViewOutline);
    ecs_vec_append_t(NULL, &outline->entities, ecs_entity_t)[0] = e;
    outline->color = (rgba){0, 255, 0, 255};
    outline->width = 3;
    ecs_modified(world, view, ViewOutline);
    box_render_gpu_stats_t shown;
    for (int32_t i = 0; i < 6; i ++) {
        ecs_progress(world, 1.0f / 60);
        box_render_sync(world);
    }

    test_bool(box_render_gpu_stats(world, &shown), true);
    char *path_px = flecs_asprintf("%s/outline_cleared.png",
        ecs_singleton_get(world, AppStatus)->tmp_dir);
    int w_px = 0, h_px = 0, n_px = 0;
    unsigned char *px = stbi_load(path_px, &w_px, &h_px, &n_px, 4);
    test_assert(px != NULL);
    test_int(w_px, 128);
    test_int(h_px, 128);
    ecs_os_free(path_px);
    test_assert((px + (64 * 128 + 88) * 4)[1] > 200);
    stbi_image_free(px);
    ecs_vec_clear(&ecs_get_mut(world, view, ViewOutline)->entities);
    ecs_modified(world, view, ViewOutline);
    box_render_gpu_stats_t before;
    for (int32_t i = 0; i < 1; i ++) {
        ecs_progress(world, 1.0f / 60);
        box_render_sync(world);
    }

    test_bool(box_render_gpu_stats(world, &before), true);
    box_render_gpu_stats_t after;
    for (int32_t i = 0; i < 4; i ++) {
        ecs_progress(world, 1.0f / 60);
        box_render_sync(world);
    }

    test_bool(box_render_gpu_stats(world, &after), true);
    char *path_cleared = flecs_asprintf("%s/outline_cleared.png",
        ecs_singleton_get(world, AppStatus)->tmp_dir);
    int w_cleared = 0, h_cleared = 0, n_cleared = 0;
    unsigned char *cleared = stbi_load(path_cleared, &w_cleared, &h_cleared, &n_cleared, 4);
    test_assert(cleared != NULL);
    test_int(w_cleared, 128);
    test_int(h_cleared, 128);
    ecs_os_free(path_cleared);
    test_int(after.count.outline_passes, before.count.outline_passes);
    const unsigned char *right = cleared + (64 * 128 + 88) * 4;
    test_assert(right[0] < 20);
    test_assert(right[1] < 20);
    test_assert(shown.count.outline_passes > 0);
    stbi_image_free(cleared);
    ecs_fini(world);
}

void Outline_active_color(void)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    ecs_singleton_set(world, AmbientLight, {.sky = {255, 255, 255}, .ground = {255, 255, 255},
        .intensity = 0});
    ecs_entity_t light = ecs_new(world);
    ecs_set(world, light, Position, {1000, 1000, 1000});
    ecs_set(world, light, PointLight, {.intensity = 0, .range = 0.1f});
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 10, 0});
    ecs_set(world, camera, Rotation, {-GLM_PI_2f, 0, 0});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f, .far_ = 2000});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera,
        .clear = {.enabled = true, .color = {0, 0, 0, 255}},
        .lighting = {.enabled = true}});
    ecs_entity_t surface = ecs_new(world);
    ecs_set(world, surface, Surface, {.width = 128, .height = 128,
        .write_to_file = ECS_CONST_CAST(char*, "outline_active_color.png"),
        .resolution_scale = 1});
    ecs_entity_t a = ecs_new(world);
    ecs_set(world, a, Position, {-3, 0, 0});
    ecs_set(world, a, Box, {2, 1, 2});
    ecs_set(world, a, Rgb, {0, 0, 0});
    ecs_set(world, a, PbrMaterial, {.metallic = 1, .roughness = 1});
    ecs_set(world, a, Emissive, {.strength = 1, .color = {255, 0, 0}});
    ecs_entity_t b = ecs_new(world);
    ecs_set(world, b, Position, {3, 0, 0});
    ecs_set(world, b, Box, {2, 1, 2});
    ecs_set(world, b, Rgb, {0, 0, 0});
    ecs_set(world, b, PbrMaterial, {.metallic = 1, .roughness = 1});
    ecs_set(world, b, Emissive, {.strength = 1, .color = {255, 0, 0}});
    ViewOutline *outline = ecs_ensure(world, view, ViewOutline);
    ecs_vec_append_t(NULL, &outline->entities, ecs_entity_t)[0] = a;
    ecs_vec_append_t(NULL, &outline->entities, ecs_entity_t)[0] = b;
    outline->color = (rgba){0, 255, 0, 255};
    outline->width = 3;
    outline->active = b;
    outline->active_color = (rgba){0, 0, 255, 255};
    ecs_modified(world, view, ViewOutline);
    box_render_gpu_stats_t after;
    for (int32_t i = 0; i < 6; i ++) {
        ecs_progress(world, 1.0f / 60);
        box_render_sync(world);
    }

    test_bool(box_render_gpu_stats(world, &after), true);
    char *path_px = flecs_asprintf("%s/outline_active_color.png",
        ecs_singleton_get(world, AppStatus)->tmp_dir);
    int w_px = 0, h_px = 0, n_px = 0;
    unsigned char *px = stbi_load(path_px, &w_px, &h_px, &n_px, 4);
    test_assert(px != NULL);
    test_int(w_px, 128);
    test_int(h_px, 128);
    ecs_os_free(path_px);
    const unsigned char *left = px + (64 * 128 + 15) * 4;
    const unsigned char *right = px + (64 * 128 + 112) * 4;
    const unsigned char *between = px + (64 * 128 + 64) * 4;
    test_int(after.count.errors, 0);
    test_assert(left[1] > 200);
    test_assert(left[2] < 60);
    test_assert(right[2] > 200);
    test_assert(right[1] < 60);
    test_assert(between[0] < 20);
    test_assert(between[1] < 20);
    test_assert(between[2] < 20);
    stbi_image_free(px);
    ecs_fini(world);
}

void Outline_children(void)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    ecs_singleton_set(world, AmbientLight, {.sky = {255, 255, 255}, .ground = {255, 255, 255},
        .intensity = 0});
    ecs_entity_t light = ecs_new(world);
    ecs_set(world, light, Position, {1000, 1000, 1000});
    ecs_set(world, light, PointLight, {.intensity = 0, .range = 0.1f});
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 10, 0});
    ecs_set(world, camera, Rotation, {-GLM_PI_2f, 0, 0});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f, .far_ = 2000});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera,
        .clear = {.enabled = true, .color = {0, 0, 0, 255}},
        .lighting = {.enabled = true}});
    ecs_entity_t surface = ecs_new(world);
    ecs_set(world, surface, Surface, {.width = 128, .height = 128,
        .write_to_file = ECS_CONST_CAST(char*, "outline_children.png"),
        .resolution_scale = 1});
    ecs_entity_t parent = ecs_new(world);
    ecs_set(world, parent, Position, {0, 0, 0});
    ecs_entity_t a = ecs_new(world);
    ecs_add_pair(world, a, EcsChildOf, parent);
    ecs_set(world, a, Position, {-1, 0, 0});
    ecs_set(world, a, Box, {2, 1, 4});
    ecs_set(world, a, Rgb, {0, 0, 0});
    ecs_set(world, a, PbrMaterial, {.metallic = 1, .roughness = 1});
    ecs_set(world, a, Emissive, {.strength = 1, .color = {255, 0, 0}});
    ecs_entity_t b = ecs_new(world);
    ecs_add_pair(world, b, EcsChildOf, parent);
    ecs_set(world, b, Position, {1, 0, 0});
    ecs_set(world, b, Box, {2, 1, 4});
    ecs_set(world, b, Rgb, {0, 0, 0});
    ecs_set(world, b, PbrMaterial, {.metallic = 1, .roughness = 1});
    ecs_set(world, b, Emissive, {.strength = 1, .color = {255, 0, 0}});
    ViewOutline *outline = ecs_ensure(world, view, ViewOutline);
    ecs_vec_append_t(NULL, &outline->entities, ecs_entity_t)[0] = parent;
    outline->color = (rgba){0, 255, 0, 255};
    outline->width = 3;
    ecs_modified(world, view, ViewOutline);
    box_render_gpu_stats_t after;
    for (int32_t i = 0; i < 6; i ++) {
        ecs_progress(world, 1.0f / 60);
        box_render_sync(world);
    }

    test_bool(box_render_gpu_stats(world, &after), true);
    char *path_px = flecs_asprintf("%s/outline_children.png",
        ecs_singleton_get(world, AppStatus)->tmp_dir);
    int w_px = 0, h_px = 0, n_px = 0;
    unsigned char *px = stbi_load(path_px, &w_px, &h_px, &n_px, 4);
    test_assert(px != NULL);
    test_int(w_px, 128);
    test_int(h_px, 128);
    ecs_os_free(path_px);
    test_int(after.count.errors, 0);
    for (int32_t i = 87; i <= 89; i ++) {
        const unsigned char *right = px + (64 * 128 + i) * 4;
        const unsigned char *left = px + (64 * 128 + 127 - i) * 4;
        test_assert(right[1] > 200);
        test_assert(left[1] > 200);
    }

    for (int32_t i = 60; i <= 67; i ++) {
        const unsigned char *seam = px + (64 * 128 + i) * 4;
        test_assert(seam[0] > 100);
        test_assert(seam[1] < 60);
    }

    stbi_image_free(px);
    ecs_fini(world);
}

void Outline_prefab_instance(void)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    ecs_singleton_set(world, AmbientLight, {.sky = {255, 255, 255}, .ground = {255, 255, 255},
        .intensity = 0});
    ecs_entity_t light = ecs_new(world);
    ecs_set(world, light, Position, {1000, 1000, 1000});
    ecs_set(world, light, PointLight, {.intensity = 0, .range = 0.1f});
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 10, 0});
    ecs_set(world, camera, Rotation, {-GLM_PI_2f, 0, 0});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f, .far_ = 2000});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera,
        .clear = {.enabled = true, .color = {0, 0, 0, 255}},
        .lighting = {.enabled = true}});
    ecs_entity_t surface = ecs_new(world);
    ecs_set(world, surface, Surface, {.width = 128, .height = 128,
        .write_to_file = ECS_CONST_CAST(char*, "outline_prefab_instance.png"),
        .resolution_scale = 1});
    ecs_entity_t prefab = ecs_new_w_id(world, EcsPrefab);
    ecs_entity_t part = ecs_new(world);
    ecs_add_pair(world, part, EcsChildOf, prefab);
    ecs_set(world, part, Position, {0, 0, 0});
    ecs_set(world, part, Box, {4, 1, 4});
    ecs_set(world, part, Rgb, {0, 0, 0});
    ecs_set(world, part, PbrMaterial, {.metallic = 1, .roughness = 1});
    ecs_set(world, part, Emissive, {.strength = 1, .color = {255, 0, 0}});
    ecs_entity_t inst = ecs_new_w_pair(world, EcsIsA, prefab);
    ecs_set(world, inst, Position, {0, 0, 0});
    ViewOutline *outline = ecs_ensure(world, view, ViewOutline);
    ecs_vec_append_t(NULL, &outline->entities, ecs_entity_t)[0] = inst;
    outline->color = (rgba){0, 255, 0, 255};
    outline->width = 3;
    ecs_modified(world, view, ViewOutline);
    box_render_gpu_stats_t after;
    for (int32_t i = 0; i < 6; i ++) {
        ecs_progress(world, 1.0f / 60);
        box_render_sync(world);
    }

    test_bool(box_render_gpu_stats(world, &after), true);
    char *path_px = flecs_asprintf("%s/outline_prefab_instance.png",
        ecs_singleton_get(world, AppStatus)->tmp_dir);
    int w_px = 0, h_px = 0, n_px = 0;
    unsigned char *px = stbi_load(path_px, &w_px, &h_px, &n_px, 4);
    test_assert(px != NULL);
    test_int(w_px, 128);
    test_int(h_px, 128);
    ecs_os_free(path_px);
    const unsigned char *right = px + (64 * 128 + 88) * 4;
    const unsigned char *inside = px + (64 * 128 + 75) * 4;
    test_int(after.count.errors, 0);
    test_assert(right[1] > 200);
    test_assert(inside[0] > 100);
    test_assert(inside[1] < 60);
    stbi_image_free(px);
    ecs_fini(world);
}

void Outline_hidden_behind(void)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    ecs_singleton_set(world, AmbientLight, {.sky = {255, 255, 255}, .ground = {255, 255, 255},
        .intensity = 0});
    ecs_entity_t light = ecs_new(world);
    ecs_set(world, light, Position, {1000, 1000, 1000});
    ecs_set(world, light, PointLight, {.intensity = 0, .range = 0.1f});
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 10, 0});
    ecs_set(world, camera, Rotation, {-GLM_PI_2f, 0, 0});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f, .far_ = 2000});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera,
        .clear = {.enabled = true, .color = {0, 0, 0, 255}},
        .lighting = {.enabled = true}});
    ecs_entity_t surface = ecs_new(world);
    ecs_set(world, surface, Surface, {.width = 128, .height = 128,
        .write_to_file = ECS_CONST_CAST(char*, "outline_hidden_behind.png"),
        .resolution_scale = 1});
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Position, {0, 0, 0});
    ecs_set(world, e, Box, {2, 1, 2});
    ecs_set(world, e, Rgb, {0, 0, 0});
    ecs_set(world, e, PbrMaterial, {.metallic = 1, .roughness = 1});
    ecs_set(world, e, Emissive, {.strength = 1, .color = {255, 0, 0}});
    ecs_entity_t cover = ecs_new(world);
    ecs_set(world, cover, Position, {0, 3, 0});
    ecs_set(world, cover, Box, {6, 1, 6});
    ecs_set(world, cover, Rgb, {0, 0, 0});
    ecs_set(world, cover, PbrMaterial, {.metallic = 1, .roughness = 1});
    ecs_set(world, cover, Emissive, {.strength = 1, .color = {60, 60, 60}});
    ViewOutline *outline = ecs_ensure(world, view, ViewOutline);
    ecs_vec_append_t(NULL, &outline->entities, ecs_entity_t)[0] = e;
    outline->color = (rgba){0, 255, 0, 255};
    outline->width = 3;
    outline->hidden = 0.35f;
    ecs_modified(world, view, ViewOutline);
    box_render_gpu_stats_t after;
    for (int32_t i = 0; i < 6; i ++) {
        ecs_progress(world, 1.0f / 60);
        box_render_sync(world);
    }

    test_bool(box_render_gpu_stats(world, &after), true);
    char *path_px = flecs_asprintf("%s/outline_hidden_behind.png",
        ecs_singleton_get(world, AppStatus)->tmp_dir);
    int w_px = 0, h_px = 0, n_px = 0;
    unsigned char *px = stbi_load(path_px, &w_px, &h_px, &n_px, 4);
    test_assert(px != NULL);
    test_int(w_px, 128);
    test_int(h_px, 128);
    ecs_os_free(path_px);
    const unsigned char *covered = px + (64 * 128 + 64) * 4;
    const unsigned char *line = px + (64 * 128 + 77) * 4;
    test_int(after.count.errors, 0);
    test_assert(covered[1] < 120);
    test_assert(line[1] > covered[1] + 40);
    test_assert(line[1] < 230);
    test_assert(line[0] <= covered[0]);
    stbi_image_free(px);
    ecs_fini(world);
}

void Outline_first_selection_reuses_pipelines(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 10});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f, .far_ = 200});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera});
    ecs_set(world, view, ViewOutline, {.width = 2});
    ecs_entity_t surface = ecs_new(world);
    ecs_set(world, surface, Surface, {.width = 129, .height = 97, .resolution_scale = 1});
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Position, {0, 0, 0});
    ecs_set(world, e, Box, {2, 1, 2});
    ecs_set(world, e, Rgb, {255, 255, 255});
    for (int i = 0; i < 6; i ++) {
        ecs_progress(world, 1.0f / 60);
        box_render_sync(world);
    }
    box_render_gpu_stats_t before, after;
    test_assert(box_render_gpu_stats(world, &before));
    test_int(before.count.outline_passes, 0);
    ViewOutline *outline = ecs_get_mut(world, view, ViewOutline);
    *ecs_vec_append_t(NULL, &outline->entities, ecs_entity_t) = e;
    ecs_modified(world, view, ViewOutline);
    ecs_progress(world, 1.0f / 60);
    box_render_sync(world);
    test_assert(box_render_gpu_stats(world, &after));
    test_int(after.count.outline_passes, 1);
    test_int(before.count.pipelines, after.count.pipelines);
    test_int(before.count.compiles, after.count.compiles);
    test_int(after.count.errors, 0);
    ecs_fini(world);
}

void Outline_blend_with_final_effect(void)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 10, 0});
    ecs_set(world, camera, Rotation, {-GLM_PI_2f, 0, 0});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f, .far_ = 2000});
    ecs_entity_t view = ecs_new(world);
    ecs_entity_t aa = ecs_new(world);
    ecs_add(world, aa, Smaa);
    View v = {.camera = camera, .clear = {.enabled = true, .color = {0, 0, 0, 255}}};
    ecs_vec_init_t(NULL, &v.effects, ViewEffect, 1);
    *ecs_vec_append_t(NULL, &v.effects, ViewEffect) = (ViewEffect){.enabled = true, .effect = aa};
    ecs_set_ptr(world, view, View, &v);
    ecs_vec_fini_t(NULL, &v.effects, ViewEffect);
    ecs_entity_t surface = ecs_new(world);
    ecs_set(world, surface, Surface, {.width = 128, .height = 128,
        .write_to_file = ECS_CONST_CAST(char*, "outline_effect.png"),
        .resolution_scale = 1});
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Position, {0, 0, 0});
    ecs_set(world, e, Box, {4, 1, 4});
    ecs_set(world, e, Rgb, {255, 0, 0});
    ecs_set(world, view, ViewOutline, {.color = {0, 255, 0, 255}, .width = 3});
    int64_t passes[2];
    for (int32_t select = 0; select < 2; select ++) {
        if (select) {
            ViewOutline *outline = ecs_get_mut(world, view, ViewOutline);
            *ecs_vec_append_t(NULL, &outline->entities, ecs_entity_t) = e;
            ecs_modified(world, view, ViewOutline);
        }
        for (int32_t i = 0; i < 6; i ++) {
            ecs_progress(world, 1.0f / 60);
            box_render_sync(world);
        }
        box_render_gpu_stats_t before, after;
        test_assert(box_render_gpu_stats(world, &before));
        ecs_progress(world, 1.0f / 60);
        box_render_sync(world);
        test_assert(box_render_gpu_stats(world, &after));
        test_int(after.count.errors, 0);
        test_int(after.count.shader_errors, 0);
        test_int(after.count.outline_passes - before.count.outline_passes, select);
        passes[select] = after.count.api.render_passes - before.count.api.render_passes;
    }
    char *file = flecs_asprintf("%s/outline_effect.png", ecs_singleton_get(world, AppStatus)->tmp_dir);
    int w, h, n;
    unsigned char *px = stbi_load(file, &w, &h, &n, 4);
    test_assert(px != NULL);
    test_int(w, 128);
    test_int(h, 128);
    test_assert(px[(64 * w + 88) * 4 + 1] > 200);
    stbi_image_free(px);
    ecs_os_free(file);
    test_int(passes[1] - passes[0], 2);
    ecs_fini(world);
}
