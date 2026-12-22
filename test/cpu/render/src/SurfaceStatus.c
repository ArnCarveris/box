/**
 * @file SurfaceStatus.c
 * @brief Tests for the size and status of surfaces on the null backend.
 */

#include <box.h>
#include <bake_test.h>
#include "render.h"
#include <box_render_null.h>

void SurfaceStatus_default_size(void) {
    // renderer/device
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    ecs_entity_t e = ecs_new(world);
    ecs_add(world, e, Surface);
    ecs_modified(world, e, Surface);
    ecs_progress(world, 0);

    const SurfaceStatus *status = ecs_get(world, e, SurfaceStatus);
    test_assert(status != NULL);
    test_int(status->width, BOX_SURFACE_WIDTH);
    test_int(status->height, BOX_SURFACE_HEIGHT);
    test_int(status->render_width, BOX_SURFACE_WIDTH);
    test_int(status->render_height, BOX_SURFACE_HEIGHT);
    test_bool(status->window, false);

    ecs_fini(world);
    box_render_null_free(null);
}

void SurfaceStatus_status_written(void) {
    // renderer/device
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Surface, {.width = 64, .height = 32, .resolution_scale = 2});
    test_assert(!ecs_has(world, e, SurfaceStatus));
    ecs_progress(world, 0);

    const SurfaceStatus *status = ecs_get(world, e, SurfaceStatus);
    test_assert(status != NULL);
    test_int(status->width, 64);
    test_int(status->height, 32);
    test_int(status->render_width, 32);
    test_int(status->render_height, 16);
    test_bool(status->window, false);

    ecs_fini(world);
    box_render_null_free(null);
}

void SurfaceStatus_module_child_fini(void) {
    // renderer/surface_fini_crash
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    ecs_entity_t m = ecs_entity(world, { .name = "game" });
    ecs_add_id(world, m, EcsModule);
    ecs_entity_t e = ecs_entity(world, { .name = "screen", .parent = m });
    ecs_set(world, e, Surface, {.width = 64, .height = 32, .resolution_scale = 1});
    ecs_progress(world, 0);
    ecs_progress(world, 0);

    const SurfaceStatus *status = ecs_get(world, e, SurfaceStatus);
    test_assert(status != NULL);
    test_int(status->width, 64);
    test_int(status->height, 32);

    test_int(ecs_fini(world), 0);
    box_render_null_free(null);
}

void SurfaceStatus_script_update_keeps_target(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    ecs_entity_t script = ecs_script(world, {
        .code =
            "window {\n"
            "  box.surface.Surface: {width: 64, height: 32}\n"
            "}\n"
    });
    test_assert(script != 0);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    box_render_sync(world);

    test_int(0, ecs_script_update(world, script, 0,
        "window {\n"
        "  box.surface.Surface: {width: 64, height: 32}\n"
        "}\n"
        "light {}\n"));
    test_assert(ecs_lookup(world, "light") != 0);
    ecs_progress(world, 0);
    box_render_sync(world);

    int32_t i, targets = 0;
    for (i = 0; i < ecs_vec_count(&null->last.resources); i ++) {
        const box_render_resource_t *r = ecs_vec_get_t(
            &null->last.resources, box_render_resource_t, i);
        targets += r->kind == BOX_RENDER_TARGET && r->op != BOX_RENDER_UPDATE;
    }

    test_int(targets, 0);

    ecs_entity_t window = ecs_lookup(world, "window");
    test_assert(window != 0);
    const SurfaceStatus *status = ecs_get(world, window, SurfaceStatus);
    test_assert(status != NULL);
    test_int(status->width, 64);
    test_int(status->height, 32);

    ecs_fini(world);
    box_render_null_free(null);
}

void SurfaceStatus_script_reset_keeps_target(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    const char *code =
        "window {\n"
        "  box.surface.Surface: {width: 64, height: 32}\n"
        "}\n"
        "level {\n"
        "  a {}\n"
        "}\n";

    ecs_entity_t script = ecs_script(world, { .code = code });
    test_assert(script != 0);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    box_render_sync(world);

    ecs_entity_t window = ecs_lookup(world, "window");
    ecs_entity_t level = ecs_lookup(world, "level");
    test_assert(window != 0);
    test_assert(level != 0);
    ecs_entity_t spawned = ecs_new_w_pair(world, EcsChildOf, level);

    test_int(0, ecs_script_reset(world, script, code));
    ecs_progress(world, 0);
    box_render_sync(world);

    int32_t i, targets = 0;
    for (i = 0; i < ecs_vec_count(&null->last.resources); i ++) {
        const box_render_resource_t *r = ecs_vec_get_t(
            &null->last.resources, box_render_resource_t, i);
        targets += r->kind == BOX_RENDER_TARGET && r->op != BOX_RENDER_UPDATE;
    }

    test_int(targets, 0);
    test_assert(ecs_lookup(world, "window") == window);
    test_assert(!ecs_is_alive(world, spawned));
    test_assert(ecs_lookup(world, "level.a") != 0);

    const SurfaceStatus *status = ecs_get(world, window, SurfaceStatus);
    test_assert(status != NULL);
    test_int(status->width, 64);
    test_int(status->height, 32);

    ecs_fini(world);
    box_render_null_free(null);
}

void SurfaceStatus_headless_input_size(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_backend_t backend = box_render_null_backend(box_render_null_new());
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    ecs_entity_t surface = ecs_new(world);
    for (int i = 1; i <= 2; i ++) {
        ecs_set(world, surface, Surface, {
            .width = 640 * i, .height = 360 * i, .resolution_scale = 2
        });
        box_input_mouse_move(world, .25f, .75f, true);
        ecs_progress(world, 1.0f / 60.0f);
        const Input *input = ecs_singleton_get(world, Input);
        test_int(input->size[0], 640 * i);
        test_int(input->size[1], 360 * i);
        test_int(input->mouse.position[0], 160 * i);
        test_int(input->mouse.position[1], 270 * i);
        test_bool(ecs_get(world, surface, SurfaceStatus)->window, false);
    }
    ecs_fini(world);
}
