/**
 * @file MaterialUploads.c
 * @brief Tests for what a material change uploads and what blended shapes allocate, rendered
 * with the null backend.
 */

#include <box.h>
#include <bake_test.h>
#include "render.h"
#include <box_render_null.h>

void MaterialUploads_change_uploads_only_changed(void) {
    // materials/pbr
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);

    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera});
    /* A plain mesh uploads 64 bytes, no surface, and the change a scatter segment of at least
     * 256 bytes and a material record, so the full upload needs enough shapes to be 5 times
     * larger */
    ecs_entity_t shapes[100];
    int32_t i;
    for (i = 0; i < 100; i ++) {
        shapes[i] = ecs_new(world);
        ecs_set(world, shapes[i], Position, {0, 0, 0});
        ecs_set(world, shapes[i], Box, {1, 1, 1});
    }

    ecs_progress(world, 0);
    int64_t full = ecs_singleton_get(world, RenderStatus)->upload_bytes;
    test_assert(full > 0);
    ecs_progress(world, 0);
    test_int(ecs_singleton_get(world, RenderStatus)->upload_bytes, 0);

    ecs_set(world, shapes[7], PbrMaterial, {.metallic = 0.75f, .roughness = 0.1f});
    ecs_progress(world, 0);
    int64_t changed = ecs_singleton_get(world, RenderStatus)->upload_bytes;
    test_assert(changed > 0);
    test_assert(changed < full / 5);

    ecs_progress(world, 0);
    test_int(ecs_singleton_get(world, RenderStatus)->upload_bytes, 0);

    ecs_fini(world);
    box_render_null_free(null);
}

void MaterialUploads_blended_no_alloc_steady_state(void) {
    // materials/pbr
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);

    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera});
    int32_t i;
    for (i = 0; i < 200; i ++) {
        ecs_entity_t e = ecs_new(world);
        ecs_set(world, e, Position, {(float)(i % 10), 0, -(float)((i * 7) % 50)});
        ecs_set(world, e, Box, {1, 1, 1});
        ecs_set(world, e, Opacity, {0.5f});
    }

    for (i = 0; i < 10; i ++) {
        ecs_set(world, camera, Position, {0, 0, (float)i});
        ecs_progress(world, 0);
    }

    box_render_sync(world);
    int64_t before = ecs_os_api_malloc_count + ecs_os_api_calloc_count +
        ecs_os_api_realloc_count;
    for (i = 0; i < 50; i ++) {
        ecs_set(world, camera, Position, {0, 0, (float)(i % 10)});
        ecs_progress(world, 0);
    }

    box_render_sync(world);
    int64_t after = ecs_os_api_malloc_count + ecs_os_api_calloc_count +
        ecs_os_api_realloc_count;
    test_int(after - before, 0);

    ecs_fini(world);
    box_render_null_free(null);
}
