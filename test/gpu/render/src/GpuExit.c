/**
 * @file GpuExit.c
 * @brief The wait for the GPU at exit (box_gpu_exit_wait): it waits for the device of a world
 * that rendered without a sync, ends within its bound, and a second wait finds nothing.
 */

#include <box.h>
#include <bake_test.h>
#include "render.h"
#include "gpu.h"

void GpuExit_waits_for_queued_work(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});

    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera});
    ecs_entity_t cube = ecs_new(world);
    ecs_set(world, cube, Position, {0, 0, -5});
    ecs_set(world, cube, Box, {1, 1, 1});
    ecs_entity_t s = ecs_new(world);
    ecs_set(world, s, Surface, {.width = 64, .height = 64, .resolution_scale = 1});

    for (int32_t i = 0; i < 3; i ++) {
        ecs_progress(world, 1.0f / 60);
    }

    ecs_time_t start = {0};
    ecs_time_measure(&start);
    test_int(box_gpu_exit_wait(), 1);
    test_assert(ecs_time_measure(&start) < BOX_GPU_EXIT_WAIT_SECONDS + 1.0);
    test_int(box_gpu_exit_wait(), 0);

    ecs_fini(world);
}
