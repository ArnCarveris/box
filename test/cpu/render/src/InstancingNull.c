/**
 * @file InstancingNull.c
 * @brief Tests for the instance uploads of the extract on the null backend: unchanged shapes
 * upload nothing, and DynamicTransform makes a shape upload every frame while it has it.
 */

#include <box.h>
#include <bake_test.h>
#include "render.h"
#include <box_render_null.h>

void InstancingNull_uploads_follow_changes(void) {
    // renderer/instancing
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);

    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera});
    ecs_entity_t shapes[100];
    int32_t i;
    for (i = 0; i < 100; i ++) {
        shapes[i] = ecs_new(world);
        ecs_set(world, shapes[i], Position, {(float)i, 0, 0});
        ecs_set(world, shapes[i], Box, {1, 1, 1});
        ecs_set(world, shapes[i], Rgb, {255, 0, 0});
    }

    ecs_progress(world, 0);
    test_assert(ecs_singleton_get(world, RenderStatus)->upload_bytes > 0);

    ecs_progress(world, 0);
    test_int(ecs_singleton_get(world, RenderStatus)->upload_bytes, 0);
    ecs_progress(world, 0);
    test_int(ecs_singleton_get(world, RenderStatus)->upload_bytes, 0);

    ecs_add(world, shapes[0], DynamicTransform);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_assert(ecs_singleton_get(world, RenderStatus)->upload_bytes > 0);
    ecs_progress(world, 0);
    test_assert(ecs_singleton_get(world, RenderStatus)->upload_bytes > 0);

    ecs_remove(world, shapes[0], DynamicTransform);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(ecs_singleton_get(world, RenderStatus)->upload_bytes, 0);

    ecs_fini(world);
    box_render_null_free(null);
}
