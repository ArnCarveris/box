/**
 * @file Shapes2DBatch.c
 * @brief Tests for what the packet draws of 2D shapes and their box shadows, and the bounds of
 * shapes, on the null backend.
 */

#include <box.h>
#include <bake_test.h>
#include "render.h"
#include <box_render_null.h>
#include "stats.h"
#include "spatial.h"

/** Count the instances the last frame of a null backend drew.
 *
 * @param null The null backend
 * @return The sum of the instances of its draws
 */
static int32_t Shapes2DBatch_drawn(
    const box_render_null_t *null)
{
    int32_t i, result = 0;
    for (i = 0; i < ecs_vec_count(&null->last.batches); i ++) {
        result += (int32_t)ecs_vec_get_t(
            &null->last.batches, box_render_batch_t, i)->instance_count;
    }

    return result;
}

void Shapes2DBatch_one_batch_for_all_kinds(void) {
    // ui/shapes_2d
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
    for (i = 0; i < 30; i ++) {
        ecs_entity_t rect = ecs_new(world);
        ecs_set(world, rect, Position, {(float)i, 0, 0});
        ecs_set(world, rect, Rect, {1, 2});
        ecs_set(world, rect, Border, {.width = 0.1f, .radius = 0.2f});
        ecs_set(world, rect, Rgb, {(uint8_t)i, 0, 0});
        ecs_entity_t circle = ecs_new(world);
        ecs_set(world, circle, Position, {(float)i, 2, 0});
        ecs_set(world, circle, Circle, {0.5f + (float)i});
        ecs_entity_t line = ecs_new(world);
        ecs_set(world, line, Position, {(float)i, 4, 0});
        ecs_set(world, line, Line, {.x1 = 0, .y1 = 0, .x2 = 1, .y2 = (float)i, .width = 1});
    }

    ecs_progress(world, 0);
    box_render_sync(world);
    test_int(Shapes2DBatch_drawn(null), 90);
    int32_t most = 0;
    for (i = 0; i < ecs_vec_count(&null->last.batches); i ++) {
        const box_render_batch_t *b = ecs_vec_get_t(&null->last.batches, box_render_batch_t, i);
        most = (int32_t)b->instance_count > most ? (int32_t)b->instance_count : most;
    }

    test_int(most, 90);

    ecs_entity_t cube = ecs_new(world);
    ecs_set(world, cube, Position, {0, 0, 0});
    ecs_set(world, cube, Box, {1, 1, 1});
    ecs_entity_t tex = ecs_new(world);
    ecs_entity_t image = ecs_new(world);
    ecs_set(world, image, Position, {0, 0, 0});
    ecs_set(world, image, Rect, {1, 1});
    ecs_set(world, image, Image, {.texture = tex, .u1 = 1, .v1 = 1});
    ecs_progress(world, 0);
    box_render_sync(world);
    test_int(Shapes2DBatch_drawn(null), 92);

    ecs_fini(world);
    box_render_null_free(null);
}

void Shapes2DBatch_empty_shapes_not_drawn(void) {
    // ui/shapes_2d
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);

    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera});
    ecs_entity_t rect = ecs_new(world);
    ecs_set(world, rect, Rect, {0, 2});
    ecs_set(world, rect, Position, {0, 0, 0});
    ecs_entity_t circle = ecs_new(world);
    ecs_set(world, circle, Circle, {0});
    ecs_set(world, circle, Position, {0, 0, 0});
    ecs_entity_t line = ecs_new(world);
    ecs_set(world, line, Line, {.x1 = 1, .y1 = 1, .x2 = 1, .y2 = 1, .width = 1});
    ecs_set(world, line, Position, {0, 0, 0});
    ecs_entity_t decorated = ecs_new(world);
    ecs_set(world, decorated, Border, {.width = 2});
    ecs_set(world, decorated, Image, {0});
    ecs_progress(world, 0);
    box_render_sync(world);
    test_int(Shapes2DBatch_drawn(null), 0);

    ecs_set(world, rect, Rect, {1, 2});
    ecs_set(world, decorated, Circle, {3});
    ecs_set(world, decorated, Position, {0, 0, 0});
    ecs_progress(world, 0);
    box_render_sync(world);
    test_int(Shapes2DBatch_drawn(null), 2);

    ecs_fini(world);
    box_render_null_free(null);
}

void Shapes2DBatch_bounds_hold_shape(void) {
    // ui/shapes_2d
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t rect = ecs_new(world);
    ecs_set(world, rect, Position, {10, 0, 0});
    ecs_set(world, rect, Rect, {4, 2});
    ecs_entity_t circle = ecs_new(world);
    ecs_set(world, circle, Position, {0, 10, 0});
    ecs_set(world, circle, Circle, {3});
    ecs_entity_t line = ecs_new(world);
    ecs_set(world, line, Position, {0, 0, 5});
    ecs_set(world, line, Line, {.x1 = 20, .y1 = 4, .x2 = 30, .y2 = -6, .width = 2});
    ecs_progress(world, 0);

    vec3 min, max;
    test_assert(box_spatial_bounds(world, rect, NULL, min, max));
    test_flt(min[0], 8);
    test_flt(max[0], 12);
    test_flt(min[1], -1);
    test_flt(max[1], 1);
    test_assert(box_spatial_bounds(world, circle, NULL, min, max));
    test_flt(min[0], -3);
    test_flt(max[0], 3);
    test_flt(min[1], 7);
    test_flt(max[1], 13);
    test_assert(box_spatial_bounds(world, line, NULL, min, max));
    test_assert(min[0] <= 19 && max[0] >= 31);
    test_assert(min[1] <= -7 && max[1] >= 5);
    test_assert(min[2] <= 5 && max[2] >= 5);

    ecs_set(world, line, Line, {.x1 = -50, .y1 = 0, .x2 = -40, .y2 = 0, .width = 2});
    ecs_progress(world, 0);
    test_assert(box_spatial_bounds(world, line, NULL, min, max));
    test_assert(min[0] <= -51 && max[0] >= -39);
    test_assert(min[1] <= -1 && max[1] >= 1);

    ecs_fini(world);
}

void Shapes2DBatch_box_shadow_needs_rect_or_circle(void) {
    // ui/box_shadow
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);

    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera});
    ecs_entity_t line = ecs_new(world);
    ecs_set(world, line, Position, {0, 0, -10});
    ecs_set(world, line, Line, {.x1 = 0, .y1 = 0, .x2 = 1, .y2 = 1, .width = 1});
    ecs_entity_t label = ecs_new(world);
    ecs_set(world, label, Position, {0, 0, -10});
    ecs_set(world, label, Text, {.value = "HI", .size = 1,
        .font = ecs_lookup(world, "box.text.DefaultFont")});
    ecs_entity_t bare = ecs_new(world);
    ecs_set(world, bare, Position, {0, 0, -10});
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    box_render_sync(world);
    int32_t plain = Shapes2DBatch_drawn(null);
    test_assert(plain >= 3);

    ecs_set(world, line, BoxShadow, {.blur = 2, .spread = 1});
    ecs_set(world, label, BoxShadow, {.blur = 2, .spread = 1});
    ecs_set(world, bare, BoxShadow, {.blur = 2, .spread = 1});
    ecs_progress(world, 0);
    box_render_sync(world);
    test_int(Shapes2DBatch_drawn(null), plain);

    ecs_set(world, line, Circle, {1});
    ecs_progress(world, 0);
    box_render_sync(world);
    test_int(Shapes2DBatch_drawn(null), plain + 1);

    ecs_remove(world, line, Circle);
    ecs_progress(world, 0);
    box_render_sync(world);
    test_int(Shapes2DBatch_drawn(null), plain);

    ecs_fini(world);
    box_render_null_free(null);
}

void Shapes2DBatch_box_shadow_slots_freed(void) {
    // ui/box_shadow
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);

    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera});
    ecs_entity_t a = ecs_new(world);
    ecs_set(world, a, Position, {0, 0, -10});
    ecs_set(world, a, Rect, {1, 1});
    ecs_entity_t b = ecs_new(world);
    ecs_set(world, b, Position, {2, 0, -10});
    ecs_set(world, b, Circle, {1});
    ecs_set(world, b, Opacity, {0.5f});
    ecs_entity_t c = ecs_new(world);
    ecs_set(world, c, Position, {4, 0, -10});
    ecs_set(world, c, Rect, {1, 2});
    ecs_progress(world, 0);
    box_render_sync(world);
    box_render_draws_stats_t stats;
    box_render_draws_stats(world, &stats);
    test_int(stats.instances, 3);

    ecs_set(world, a, BoxShadow, {.blur = 1});
    ecs_set(world, b, BoxShadow, {.blur = 1});
    ecs_set(world, c, BoxShadow, {.blur = 1});
    ecs_progress(world, 0);
    box_render_sync(world);
    box_render_draws_stats(world, &stats);
    test_int(stats.instances, 6);
    test_int(Shapes2DBatch_drawn(null), 6);

    ecs_set(world, a, BoxShadow, {.blur = 2, .spread = 1});
    ecs_set(world, c, BoxShadow, {.spread = -1});
    ecs_progress(world, 0);
    box_render_sync(world);
    box_render_draws_stats(world, &stats);
    test_int(stats.instances, 5);

    ecs_set(world, c, BoxShadow, {.spread = 1});
    ecs_remove(world, a, BoxShadow);
    ecs_progress(world, 0);
    box_render_sync(world);
    box_render_draws_stats(world, &stats);
    test_int(stats.instances, 5);

    ecs_set(world, a, BoxShadow, {.blur = 3});
    ecs_set(world, b, BlendMode, {Additive});
    ecs_progress(world, 0);
    box_render_sync(world);
    box_render_draws_stats(world, &stats);
    test_int(stats.instances, 6);

    ecs_set(world, b, Border, {.width = 0.1f});
    ecs_set(world, c, Rect, {3, 2});
    ecs_remove(world, a, Rect);
    ecs_progress(world, 0);
    box_render_sync(world);
    box_render_draws_stats(world, &stats);
    test_int(stats.instances, 4);
    test_int(Shapes2DBatch_drawn(null), 4);

    ecs_set(world, a, Rect, {1, 1});
    ecs_delete(world, b);
    ecs_progress(world, 0);
    box_render_sync(world);
    box_render_draws_stats(world, &stats);
    test_int(stats.instances, 4);

    ecs_delete(world, a);
    ecs_remove(world, c, BoxShadow);
    ecs_progress(world, 0);
    box_render_sync(world);
    box_render_draws_stats(world, &stats);
    test_int(stats.instances, 1);
    test_int(Shapes2DBatch_drawn(null), 1);

    ecs_fini(world);
    box_render_null_free(null);
}

void Shapes2DBatch_box_shadow_own_batch(void) {
    // ui/box_shadow
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);

    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera});
    ecs_entity_t translucent = ecs_new(world);
    ecs_set(world, translucent, Position, {0, 0, -10});
    ecs_set(world, translucent, Rect, {1, 1});
    ecs_set(world, translucent, Opacity, {0.5f});
    ecs_entity_t opaque = ecs_new(world);
    ecs_set(world, opaque, Position, {2, 0, -10});
    ecs_set(world, opaque, Rect, {1, 1});
    ecs_set(world, opaque, BoxShadow, {.blur = 1});
    ecs_progress(world, 0);
    box_render_sync(world);

    int32_t i, shadows = 0, blended = 0;
    for (i = 0; i < ecs_vec_count(&null->last.batches); i ++) {
        const box_render_batch_t *b = ecs_vec_get_t(&null->last.batches, box_render_batch_t, i);
        if (b->box_shadow) {
            test_int(b->blend, AlphaBlend);
            test_int(b->instance_count, 1);
            shadows ++;
        } else if (b->blend == AlphaBlend) {
            test_int(b->instance_count, 1);
            blended ++;
        }
    }

    test_int(shadows, 1);
    test_int(blended, 1);

    ecs_fini(world);
    box_render_null_free(null);
}
