/**
 * @file Reconfigure.c
 * @brief Tests that a changed Surface size or resolution scale updates its SurfaceStatus,
 * rendered with the null backend.
 */

#include <box.h>
#include <bake_test.h>
#include "render.h"
#include <box_render_null.h>

void Reconfigure_surface_status(void) {
    // renderer/device
    const struct {
        Surface first;
        Surface second;
        int32_t width, height, render_width, render_height;
    } cases[] = {
        {{.width = 64, .height = 32, .resolution_scale = 1},
            {.width = 128, .height = 96, .resolution_scale = 1}, 128, 96, 128, 96},
        {{.width = 64, .height = 32, .resolution_scale = 1},
            {.width = 64, .height = 32, .resolution_scale = 4}, 64, 32, 16, 8},
        {{.width = 64, .height = 32, .resolution_scale = 0.5f},
            {.width = 64, .height = 32, .resolution_scale = 0.5f}, 64, 32, 128, 64}
    };
    int32_t i, count = (int32_t)(sizeof(cases) / sizeof(cases[0]));
    ecs_entity_t surfaces[3];

    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    for (i = 0; i < count; i ++) {
        surfaces[i] = ecs_new(world);
        ecs_set_ptr(world, surfaces[i], Surface, &cases[i].first);
    }

    ecs_progress(world, 0);
    for (i = 0; i < count; i ++) {
        ecs_set_ptr(world, surfaces[i], Surface, &cases[i].second);
    }

    ecs_progress(world, 0);
    for (i = 0; i < count; i ++) {
        const SurfaceStatus *status = ecs_get(world, surfaces[i], SurfaceStatus);
        test_assert(status != NULL);
        test_int(status->width, cases[i].width);
        test_int(status->height, cases[i].height);
        test_int(status->render_width, cases[i].render_width);
        test_int(status->render_height, cases[i].render_height);
    }

    ecs_fini(world);
    box_render_null_free(null);
}
