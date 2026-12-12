/**
 * @file Console.c
 * @brief The in game console checked on rendered pixels: its view draws on top of the scene.
 */

#include <box.h>
#include <bake_test.h>
#include <stdio.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "render.h"

#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#include <stb_image.h>

void Console_view_on_top(void) {
    // ui/console
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_entity_t s = ecs_new(world);
    ecs_set(world, s, Surface, {.width = 320, .height = 180, .write_to_file = "console_top.png",
        .resolution_scale = 1});
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t v1 = ecs_new(world);
    ecs_set(world, v1, View, {.camera = camera});
    Console *c = ecs_singleton_get_mut(world, Console);
    c->background = (rgba){200, 0, 0, 255};
    ecs_singleton_modified(world, Console);
    ecs_progress(world, 0);

    box_input_key_type(world, "`", 1);
    while (box_input_pending(world)) {
        ecs_progress(world, 0);
    }

    ecs_entity_t view = ecs_lookup(world, "console.view");
    test_assert(view != 0);
    test_int(ecs_get(world, view, View)->order, BOX_VIEW_ORDER_CONSOLE);

    ecs_entity_t v2 = ecs_new(world);
    ecs_set(world, v2, View, {.camera = camera});
    ecs_entity_t v3 = ecs_new(world);
    ecs_set(world, v3, View, {.camera = camera, .order = BOX_VIEW_ORDER_EDITOR,
        .clear = {.enabled = true, .color = {0, 0, 255, 255}}});
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    box_render_sync(world);
    test_uint(ecs_lookup(world, "console.view"), view);
    test_assert(v2 > view);
    test_assert(v3 > view);
    test_int(ecs_get(world, view, View)->order, BOX_VIEW_ORDER_CONSOLE);
    test_assert(box_view_compare(ecs_get(world, v2, View)->order, v2,
        BOX_VIEW_ORDER_CONSOLE, view) < 0);
    test_assert(box_view_compare(ecs_get(world, v3, View)->order, v3,
        BOX_VIEW_ORDER_CONSOLE, view) < 0);
    test_assert(ecs_get(world, view, View)->camera ==
        ecs_lookup(world, "console.ui.camera"));

    char *path = flecs_asprintf("%s/console_top.png",
        ecs_singleton_get(world, AppStatus)->tmp_dir);
    int w = 0, h = 0, n = 0;
    unsigned char *px = stbi_load(path, &w, &h, &n, 4);
    test_assert(px != NULL);
    unsigned char *panel = &px[(4 * 320 + 150) * 4];
    test_assert(abs((int)panel[0] - 200) < 3);
    test_assert(panel[2] < 3);
    unsigned char *right = &px[(90 * 320 + 200) * 4];
    test_assert(right[0] < 3);
    test_assert(right[2] > 252);
    stbi_image_free(px);
    ecs_os_free(path);
    ecs_fini(world);
}

void Console_renders_over_scene(void) {
    // ui/console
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
    ecs_set(world, view, View, {.camera = camera, .lighting.enabled = true,
        .clear = {.enabled = true, .color = {0, 0, 255, 255}}});
    ecs_entity_t s = ecs_new(world);
    ecs_set(world, s, Surface, {.width = 320, .height = 180, .write_to_file = "console.png",
        .resolution_scale = 1});
    Console *c = ecs_singleton_get_mut(world, Console);
    c->open = true;
    c->background = (rgba){200, 0, 0, 255};
    ecs_singleton_modified(world, Console);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    box_render_sync(world);

    char *path = flecs_asprintf("%s/console.png", ecs_singleton_get(world, AppStatus)->tmp_dir);
    int w = 0, h = 0, n = 0, x, lit = 0;
    unsigned char *px = stbi_load(path, &w, &h, &n, 4);
    test_assert(px != NULL);
    unsigned char *top = &px[(4 * 320 + 150) * 4];
    test_assert(abs((int)top[0] - 200) < 3);
    test_assert(top[2] < 3);
    unsigned char *bottom = &px[(170 * 320 + 80) * 4];
    test_assert(abs((int)bottom[0] - 200) < 3);
    test_assert(bottom[2] < 3);
    unsigned char *right = &px[(90 * 320 + 200) * 4];
    test_assert(right[0] < 3);
    test_assert(right[2] > 252);
    int y;
    for (y = 140; y < 180; y ++) {
        for (x = 0; x < 40; x ++) {
            unsigned char *p = &px[(y * 320 + x) * 4];
            lit += p[1] > 128;
        }
    }

    test_assert(lit > 0);
    stbi_image_free(px);
    ecs_os_free(path);
    ecs_fini(world);
}
