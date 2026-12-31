/**
 * @file SpatialElements.c
 * @brief Spatial index: UI elements without a shape, seen only by the ray casts that ask.
 */

#include <box.h>
#include <bake_test.h>
#include "spatial.h"

void SpatialElements_hidden_from_shape_queries(void) {
    // spatial_perf/picking_cost
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t shape = ecs_new(world);
    ecs_set(world, shape, Position, {0, 0, 0});
    ecs_set(world, shape, Box, {1, 1, 1});
    ecs_entity_t panel = ecs_new(world);
    ecs_set(world, panel, Position, {0, 0, 5});
    ecs_set(world, panel, LayoutBounds, {4, 2});
    ecs_progress(world, 0);

    ecs_vec_t out;
    ecs_vec_init_t(NULL, &out, ecs_entity_t, 0);
    test_int(box_spatial_overlap_box(world, 0, (vec3){-3, -3, -3}, (vec3){3, 3, 6}, &out), 1);
    test_uint(*ecs_vec_get_t(&out, ecs_entity_t, 0), shape);
    ecs_vec_clear(&out);
    test_int(box_spatial_overlap_sphere(world, 0, (vec3){0, 0, 5}, 1, &out), 0);

    vec3 min, max;
    test_assert(box_spatial_static_bounds(world, 0, min, max));
    test_flt(max[2], 0.5f);

    box_spatial_hit_t hit = {0};
    box_spatial_ray_t ray = { .origin = {1, 0.5f, 10}, .dir = {0, 0, -1} };
    test_assert(!box_spatial_ray(world, &ray, &hit));
    ray.ui = true;
    test_assert(box_spatial_ray(world, &ray, &hit));
    test_uint(hit.entity, panel);
    test_flt(hit.distance, 5);

    ray.origin[0] = 0;
    ray.ui = false;
    test_assert(box_spatial_ray(world, &ray, &hit));
    test_uint(hit.entity, shape);

    ecs_vec_fini_t(NULL, &out, ecs_entity_t);
    ecs_fini(world);
}

void SpatialElements_follow_bounds_and_moves(void) {
    // spatial_perf/picking_cost
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t label = ecs_new(world);
    ecs_set(world, label, Position, {0, 0, 0});
    ecs_set(world, label, TextBounds, {2, 1});
    ecs_progress(world, 0);

    vec3 min, max;
    test_assert(box_spatial_bounds(world, label, NULL, min, max));
    test_flt(min[0], -1);
    test_flt(max[1], 0.5f);

    ecs_set(world, label, TextBounds, {6, 1});
    ecs_set(world, label, Position, {10, 0, 0});
    ecs_progress(world, 0);
    test_assert(box_spatial_bounds(world, label, NULL, min, max));
    test_flt(min[0], 7);
    test_flt(max[0], 13);

    box_spatial_hit_t hit = {0};
    box_spatial_ray_t ray = { .origin = {12.5f, 0, 10}, .dir = {0, 0, -1}, .ui = true };
    test_assert(box_spatial_ray(world, &ray, &hit));
    test_uint(hit.entity, label);

    ecs_remove(world, label, TextBounds);
    ecs_progress(world, 0);
    test_assert(!box_spatial_bounds(world, label, NULL, min, max));
    test_assert(!box_spatial_ray(world, &ray, &hit));

    ecs_fini(world);
}

void SpatialElements_delete_disabled_element(void) {
    // spatial_perf/picking_cost
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t panel = ecs_new(world);
    ecs_set(world, panel, Position, {0, 0, 0});
    ecs_set(world, panel, LayoutBounds, {4, 2});
    ecs_progress(world, 0);

    box_spatial_hit_t hit = {0};
    box_spatial_ray_t ray = { .origin = {0, 0, 10}, .dir = {0, 0, -1}, .ui = true };
    test_assert(box_spatial_ray(world, &ray, &hit));
    test_uint(hit.entity, panel);

    ecs_enable(world, panel, false);
    ecs_progress(world, 0);
    ecs_delete(world, panel);
    ecs_progress(world, 0);

    test_assert(!box_spatial_ray(world, &ray, &hit));

    ecs_fini(world);
}

void SpatialElements_follow_moving_mover(void) {
    // spatial_perf/picking_cost
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t mover = ecs_new(world);
    ecs_add(world, mover, DynamicTransform);
    ecs_set(world, mover, Position, {0, 0, 0});
    ecs_entity_t panel = ecs_new_w_pair(world, EcsChildOf, mover);
    ecs_set(world, panel, Position, {0, 0, 5});
    ecs_set(world, panel, LayoutBounds, {4, 2});
    ecs_entity_t label = ecs_new_w_pair(world, EcsChildOf, panel);
    ecs_set(world, label, Position, {1, 0, 0});
    ecs_set(world, label, TextBounds, {1, 1});
    ecs_progress(world, 0);
    ecs_progress(world, 0);

    vec3 min, max;
    test_assert(box_spatial_bounds(world, panel, NULL, min, max));
    test_flt(min[0], -2);
    test_flt(max[0], 2);
    test_assert(box_spatial_bounds(world, label, NULL, min, max));
    test_flt(min[0], 0.5f);

    box_spatial_stats_t stats;
    ecs_progress(world, 0);
    box_spatial_stats(world, &stats);
    test_int(stats.rebound, 0);

    ecs_set(world, mover, Position, {10, 0, 0});
    ecs_progress(world, 0);
    test_assert(box_spatial_bounds(world, panel, NULL, min, max));
    box_spatial_stats(world, &stats);
    test_int(stats.rebound, 1);
    test_flt(min[0], 8);
    test_flt(max[0], 12);
    test_assert(box_spatial_bounds(world, label, NULL, min, max));
    test_flt(min[0], 10.5f);

    box_spatial_hit_t hit = {0};
    box_spatial_ray_t ray = { .origin = {9, 0.5f, 10}, .dir = {0, 0, -1}, .ui = true };
    test_assert(box_spatial_ray(world, &ray, &hit));
    test_uint(hit.entity, panel);

    ecs_set(world, label, Position, {-1, 0, 0});
    ecs_progress(world, 0);
    test_assert(box_spatial_bounds(world, label, NULL, min, max));
    test_flt(min[0], 8.5f);
    test_assert(box_spatial_bounds(world, panel, NULL, min, max));
    test_flt(min[0], 8);

    ecs_delete(world, panel);
    ecs_progress(world, 0);
    test_assert(!box_spatial_ray(world, &ray, &hit));
    ecs_set(world, mover, Position, {20, 0, 0});
    ecs_progress(world, 0);
    test_assert(!box_spatial_ray(world, &ray, &hit));
    box_spatial_stats(world, &stats);
    test_int(stats.rebound, 0);

    ecs_fini(world);
}

/** Cast a ray down on a scene at a point of the ground plane, UI elements included.
 *
 * @param world The world
 * @param x X of the ray
 * @param z Z of the ray
 * @return The nearest entity it hits, 0 for none
 */
static ecs_entity_t spatial_elements_under(
    const ecs_world_t *world,
    float x,
    float z)
{
    box_spatial_hit_t hit = {0};
    box_spatial_ray_t ray = { .origin = {x, 10, z}, .dir = {0, -1, 0}, .ui = true };

    return box_spatial_ray(world, &ray, &hit) ? hit.entity : 0;
}

void SpatialElements_many_on_a_turned_mover(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t mover = ecs_new(world);
    ecs_entity_t panels[20];
    box_spatial_stats_t stats;
    int32_t i;
    ecs_add(world, mover, DynamicTransform);
    ecs_set(world, mover, Position, {0, 0, 0});
    for (i = 0; i < 20; i ++) {
        panels[i] = ecs_new_w_pair(world, EcsChildOf, mover);
        ecs_set(world, panels[i], Position, {(float)(2 * i), 0, 0});
        ecs_set(world, panels[i], Rotation, {-GLM_PI_2f, 0, 0});
        ecs_set(world, panels[i], LayoutBounds, {1, 1});
    }

    ecs_progress(world, 0);
    test_uint(spatial_elements_under(world, 14, 0), panels[7]);
    test_uint(spatial_elements_under(world, 15, 0), 0);
    uint64_t revision = box_spatial_static_revision(world, 0);

    // A quarter turn takes the row from +x to -z
    ecs_set(world, mover, Position, {100, 0, 0});
    ecs_set(world, mover, Rotation, {0, GLM_PI_2f, 0});
    ecs_progress(world, 0);
    test_uint(spatial_elements_under(world, 100, -14), panels[7]);
    test_uint(spatial_elements_under(world, 14, 0), 0);
    box_spatial_stats(world, &stats);
    test_int(stats.rebound, 1);
    test_int(stats.entities, 20);
    test_int(stats.movers, 0);
    test_uint(box_spatial_static_revision(world, 0), revision);

    ecs_enable(world, panels[7], false);
    test_uint(spatial_elements_under(world, 100, -14), 0);
    ecs_enable(world, panels[7], true);
    test_uint(spatial_elements_under(world, 100, -14), panels[7]);

    // A shape in place of the element joins the shapes of the mover
    ecs_set(world, panels[7], Box, {1, 1, 1});
    ecs_progress(world, 0);
    box_spatial_stats(world, &stats);
    test_int(stats.entities, 20);
    test_int(stats.movers, 1);
    box_spatial_hit_t hit = {0};
    box_spatial_ray_t ray = {
        .origin = {100, 10, -14}, .dir = {0, -1, 0}, .shapes = true
    };
    test_assert(box_spatial_ray(world, &ray, &hit));
    test_uint(hit.entity, panels[7]);

    ecs_remove(world, panels[7], Box);
    ecs_progress(world, 0);
    test_uint(spatial_elements_under(world, 100, -14), panels[7]);
    test_uint(spatial_elements_under(world, 100, -38), panels[19]);

    ecs_fini(world);
}
