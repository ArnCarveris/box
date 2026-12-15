/**
 * @file Forward.c
 * @brief Tests for the forward pass of the webgpu backend, checked on PNG captures.
 */

#include <box.h>
#include <bake_test.h>
#include "render.h"

#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#include <stb_image.h>

void Forward_simple_scene(void) {
    // renderer/views
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 6});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {
        .camera = camera, .clear = {.enabled = true, .color = {10, 10, 10, 255}}});
    ecs_entity_t box = ecs_new(world);
    ecs_set(world, box, Position, {-1.5f, 0, 0});
    ecs_set(world, box, Box, {1.5f, 1.5f, 1.5f});
    ecs_set(world, box, Rgb, {255, 0, 0});
    ecs_entity_t ball = ecs_new(world);
    ecs_set(world, ball, Position, {1.5f, 0, 0});
    ecs_set(world, ball, Sphere, {.segments = 24, .smooth = true, .radius = 0.8f});
    ecs_set(world, ball, Rgb, {0, 0, 255});
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Surface, {.width = 64, .height = 32, .write_to_file = "scene.png",
        .resolution_scale = 1});
    ecs_progress(world, 0);
    box_render_sync(world);

    char *path = flecs_asprintf("%s/scene.png", ecs_singleton_get(world, AppStatus)->tmp_dir);
    int w = 0, h = 0, n = 0;
    unsigned char *px = stbi_load(path, &w, &h, &n, 4);
    test_assert(px != NULL);
    test_int(w, 64);
    test_int(h, 32);
    unsigned char *corner = &px[0];
    unsigned char *red = &px[(16 * 64 + 25) * 4];
    unsigned char *blue = &px[(16 * 64 + 39) * 4];
    test_int(corner[0], 10);
    test_int(corner[1], 10);
    test_int(corner[2], 10);
    test_assert(red[0] > 100);
    test_assert(red[1] < 40);
    test_assert(red[2] < 40);
    test_assert(blue[2] > 100);
    test_assert(blue[0] < 40);
    test_assert(blue[1] < 40);

    stbi_image_free(px);
    ecs_os_free(path);
    ecs_fini(world);
}

void Forward_depth_nearer_wins(void) {
    // renderer/views
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 6});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.5f, .far_ = 50});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {
        .camera = camera, .clear = {.enabled = true, .color = {0, 0, 0, 255}}});
    ecs_entity_t near = ecs_new(world);
    ecs_set(world, near, Position, {0, 0, 2});
    ecs_set(world, near, Box, {1, 1, 1});
    ecs_set(world, near, Rgb, {0, 255, 0});
    ecs_entity_t far = ecs_new(world);
    ecs_set(world, far, Position, {0, 0, 0});
    ecs_set(world, far, Box, {2, 2, 2});
    ecs_set(world, far, Rgb, {255, 0, 0});
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Surface, {.width = 64, .height = 64, .write_to_file = "depth.png",
        .resolution_scale = 1});
    ecs_progress(world, 0);
    box_render_sync(world);

    char *path = flecs_asprintf("%s/depth.png", ecs_singleton_get(world, AppStatus)->tmp_dir);
    int w = 0, h = 0, n = 0;
    unsigned char *px = stbi_load(path, &w, &h, &n, 4);
    test_assert(px != NULL);
    unsigned char *center = &px[(32 * 64 + 32) * 4];
    unsigned char *edge = &px[(32 * 64 + 41) * 4];
    unsigned char *corner = &px[(2 * 64 + 2) * 4];
    test_assert(center[1] > 100);
    test_assert(center[0] < 40);
    test_assert(edge[0] > 100);
    test_assert(edge[1] < 40);
    test_int(corner[0], 0);
    test_int(corner[1], 0);

    stbi_image_free(px);
    ecs_os_free(path);
    ecs_fini(world);
}

void Forward_view_order(void) {
    // renderer/views
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    ecs_entity_t c1 = ecs_new(world);
    ecs_set(world, c1, Position, {0, 0, 5});
    ecs_set(world, c1, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t c2 = ecs_new(world);
    ecs_set(world, c2, Position, {0, 0, 5});
    ecs_set(world, c2, Rotation, {0, GLM_PIf, 0});
    ecs_set(world, c2, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t v1 = ecs_new(world);
    ecs_set(world, v1, View, {
        .camera = c1, .clear = {.enabled = true, .color = {255, 0, 0, 255}}});
    ecs_entity_t v2 = ecs_new(world);
    ecs_set(world, v2, View, {.camera = c2, .clear = {.color = {0, 0, 255, 255}}});
    ecs_entity_t box = ecs_new(world);
    ecs_set(world, box, Position, {0, 0, 0});
    ecs_set(world, box, Box, {2, 2, 2});
    ecs_set(world, box, Rgb, {0, 255, 0});
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Surface, {.width = 32, .height = 32, .write_to_file = "order.png",
        .resolution_scale = 1});
    ecs_progress(world, 0);
    box_render_sync(world);

    char *path = flecs_asprintf("%s/order.png", ecs_singleton_get(world, AppStatus)->tmp_dir);
    int w = 0, h = 0, n = 0, i, wrong = 0;
    unsigned char *px = stbi_load(path, &w, &h, &n, 4);
    test_assert(px != NULL);
    unsigned char *center = &px[(16 * 32 + 16) * 4];
    test_assert(center[1] > 100);
    test_assert(center[0] < 40);
    test_int(px[0], 255);
    test_int(px[1], 0);
    test_int(px[2], 0);
    stbi_image_free(px);

    View *v = ecs_get_mut(world, v2, View);
    v->clear.enabled = true;
    ecs_modified(world, v2, View);
    ecs_progress(world, 0);
    box_render_sync(world);

    px = stbi_load(path, &w, &h, &n, 4);
    test_assert(px != NULL);
    for (i = 0; i < w * h; i ++) {
        wrong += px[i * 4] || px[i * 4 + 1] || px[i * 4 + 2] != 255;
    }

    test_int(wrong, 0);
    test_assert(v1 != 0);

    stbi_image_free(px);
    ecs_os_free(path);
    ecs_fini(world);
}

void Forward_scene_filter(void) {
    // renderer/views
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    ecs_entity_t root = ecs_new(world);
    ecs_set(world, root, Scene, {0});
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 5});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {
        .camera = camera, .clear = {.enabled = true, .color = {0, 0, 0, 255}}});
    ecs_entity_t box = ecs_new_w_pair(world, EcsChildOf, root);
    ecs_set(world, box, Position, {0, 0, 0});
    ecs_set(world, box, Box, {2, 2, 2});
    ecs_set(world, box, Rgb, {255, 255, 255});
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Surface, {.width = 32, .height = 32, .write_to_file = "scene.png",
        .resolution_scale = 1});
    ecs_progress(world, 0);
    box_render_sync(world);

    char *path = flecs_asprintf("%s/scene.png", ecs_singleton_get(world, AppStatus)->tmp_dir);
    int w = 0, h = 0, n = 0, i, lit = 0;
    unsigned char *px = stbi_load(path, &w, &h, &n, 4);
    test_assert(px != NULL);
    for (i = 0; i < w * h; i ++) {
        lit += px[i * 4] || px[i * 4 + 1] || px[i * 4 + 2];
    }

    test_int(lit, 0);
    stbi_image_free(px);

    ecs_entity_t inner = ecs_new_w_pair(world, EcsChildOf, root);
    ecs_set(world, inner, Position, {0, 0, 5});
    ecs_set(world, inner, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t overlay = ecs_new(world);
    ecs_set(world, overlay, View, {.camera = inner});
    ecs_progress(world, 0);
    box_render_sync(world);

    px = stbi_load(path, &w, &h, &n, 4);
    test_assert(px != NULL);
    unsigned char *center = &px[(16 * 32 + 16) * 4];
    test_assert(center[0] > 100);
    test_int(px[0], 0);

    stbi_image_free(px);
    ecs_os_free(path);
    ecs_fini(world);
}

void Forward_ortho_camera(void) {
    // renderer/views
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 10});
    ecs_set(world, camera, Camera, {.ortho = true, .ortho_height = 4, .near_ = 0.1f,
        .far_ = 1000});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {
        .camera = camera, .clear = {.enabled = true, .color = {0, 0, 0, 255}}});
    ecs_entity_t box = ecs_new(world);
    ecs_set(world, box, Position, {0, 0, 0});
    ecs_set(world, box, Box, {2, 2, 2});
    ecs_set(world, box, Rgb, {255, 255, 255});
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Surface, {.width = 32, .height = 32, .write_to_file = "ortho.png",
        .resolution_scale = 1});
    ecs_progress(world, 0);
    box_render_sync(world);

    char *path = flecs_asprintf("%s/ortho.png", ecs_singleton_get(world, AppStatus)->tmp_dir);
    int w = 0, h = 0, n = 0, x, y, lit = 0, wrong = 0;
    unsigned char *px = stbi_load(path, &w, &h, &n, 4);
    test_assert(px != NULL);
    for (y = 0; y < h; y ++) {
        for (x = 0; x < w; x ++) {
            bool on = px[(y * w + x) * 4] > 0;
            bool inside = x >= 8 && x < 24 && y >= 8 && y < 24;
            lit += on;
            wrong += on != inside;
        }
    }

    test_int(lit, 256);
    test_int(wrong, 0);

    stbi_image_free(px);
    ecs_os_free(path);
    ecs_fini(world);
}

void Forward_shape_added_and_removed(void) {
    // renderer/views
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
    ecs_set(world, view, View, {
        .camera = camera, .clear = {.enabled = true, .color = {0, 0, 0, 255}}});
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Surface, {.width = 16, .height = 16, .write_to_file = "added.png",
        .resolution_scale = 1});
    ecs_progress(world, 0);
    box_render_sync(world);

    char *path = flecs_asprintf("%s/added.png", ecs_singleton_get(world, AppStatus)->tmp_dir);
    int w = 0, h = 0, n = 0;
    unsigned char *px = stbi_load(path, &w, &h, &n, 4);
    test_assert(px != NULL);
    test_int(px[(8 * 16 + 8) * 4], 0);
    stbi_image_free(px);

    ecs_entity_t box = ecs_new(world);
    ecs_set(world, box, Box, {2, 2, 2});
    ecs_set(world, box, Position, {0, 0, 0});
    ecs_set(world, box, Rgb, {255, 255, 255});
    ecs_progress(world, 0);
    box_render_sync(world);
    px = stbi_load(path, &w, &h, &n, 4);
    test_assert(px != NULL);
    test_assert(px[(8 * 16 + 8) * 4] > 40);
    stbi_image_free(px);
    ecs_entity_t mesh = 0;
    ecs_iter_t builtin = ecs_children(world, ecs_lookup(world, "box.shader.builtin"));
    while (ecs_children_next(&builtin)) {
        int32_t child;
        for (child = 0; child < builtin.count; child ++) {
            const Shader *shader = ecs_get(world, builtin.entities[child], Shader);
            if (shader && shader->path && !ecs_os_strcmp(shader->path, "etc/shaders/mesh.wgsl") &&
                (!shader->defines || !strstr(shader->defines, "BOX_DEPTH_ONLY")))
            {
                mesh = builtin.entities[child];
            }
        }
    }

    test_bool(ecs_get(world, mesh, ShaderStatus)->ok, true);

    ecs_delete(world, box);
    ecs_progress(world, 0);
    box_render_sync(world);
    px = stbi_load(path, &w, &h, &n, 4);
    test_assert(px != NULL);
    test_int(px[(8 * 16 + 8) * 4], 0);

    stbi_image_free(px);
    ecs_os_free(path);
    ecs_fini(world);
}
