/**
 * @file BlendedBatches.c
 * @brief Tests for the blended draw list: blended instances of a batch merge into few draws, and
 * interleaved batches split into one draw per run, on the null backend.
 */

#include <box.h>
#include <bake_test.h>
#include "render.h"
#include <box_render_null.h>

void BlendedBatches_one_batch_is_few_draws(void) {
    // render_fixes/blended_draws
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_singleton_set(world, Scene, {.shader_features.Extended.blend_modes = true});
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);

    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera});
    int32_t i;
    for (i = 0; i < 200; i ++) {
        int32_t at = (i * 7919) % 200;
        ecs_entity_t e = ecs_new(world);
        ecs_set(world, e, Position, {(float)(at % 10), 0, -(float)((at * 7) % 50) - 1});
        ecs_set(world, e, Box, {1, 1, 1});
        ecs_set(world, e, Opacity, {0.5f});
    }

    ecs_progress(world, 0);
    box_render_sync(world);
    int32_t draws = 0, instances = 0;
    for (i = 0; i < ecs_vec_count(&null->last.batches); i ++) {
        const box_render_batch_t *b = ecs_vec_get_t(&null->last.batches, box_render_batch_t, i);
        if (b->view == 0) {
            draws ++;
            instances += (int32_t)b->instance_count;
        }
    }

    test_int(instances, 200);
    test_assert(draws <= 2);

    ecs_fini(world);
    box_render_null_free(null);
}

void BlendedBatches_interleaved_batches_one_draw_per_run(void) {
    // render_fixes/blended_draws
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_singleton_set(world, Scene, {.shader_features.Extended.blend_modes = true});
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);

    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera});
    int32_t i;
    for (i = 0; i < 200; i ++) {
        int32_t at = (i * 7919) % 200;
        ecs_entity_t e = ecs_new(world);
        ecs_set(world, e, Position, {(float)(at % 10), 0, -(float)at - 1});
        if ((at / 50) % 2) {
            ecs_set(world, e, Sphere, {.segments = 8, .radius = 0.5f});
        } else {
            ecs_set(world, e, Box, {1, 1, 1});
        }

        ecs_set(world, e, Opacity, {0.5f});
    }

    ecs_progress(world, 0);
    box_render_sync(world);
    int32_t draws = 0, instances = 0;
    for (i = 0; i < ecs_vec_count(&null->last.batches); i ++) {
        const box_render_batch_t *b = ecs_vec_get_t(&null->last.batches, box_render_batch_t, i);
        if (b->view == 0) {
            draws ++;
            instances += (int32_t)b->instance_count;
        }
    }

    test_int(instances, 200);
    test_int(draws, 4);

    ecs_fini(world);
    box_render_null_free(null);
}
