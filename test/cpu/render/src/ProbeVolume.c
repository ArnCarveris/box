/**
 * @file ProbeVolume.c
 * @brief Tests for the layout and validity of the irradiance probe volume of scenes with
 * LightBake, rendered with the null backend.
 */

#include <box.h>
#include <bake_test.h>
#include "render.h"
#include "bake.h"
#include <box_render_null.h>
#include "../../../geometry_assets.h"

void ProbeVolume_layout(void) {
    // baked_lighting/probe_volume
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);

    ecs_entity_t scene = ecs_new(world);
    ecs_add(world, scene, Scene);
    ecs_set(world, scene, LightBake, {.probe_spacing = 2, .bounds_padding = 1, .compute = true});
    ecs_entity_t box = ecs_new_w_pair(world, EcsChildOf, scene);
    ecs_set(world, box, Position, {0, 0, 0});
    ecs_set(world, box, Box, {4, 2, 2});

    ecs_singleton_set(world, LightBake, {.probe_spacing = 1, .bounds_padding = 1, .compute = true});
    ecs_entity_t mover = ecs_new(world);
    ecs_add(world, mover, DynamicTransform);
    ecs_set(world, mover, Position, {0, 0, 0});
    ecs_set(world, mover, Box, {2, 2, 2});
    ecs_progress(world, 0);

    const LightBakeStatus *status = ecs_get(world, scene, LightBakeStatus);
    test_assert(status != NULL);
    test_int(status->probes, 4 * 2 * 2);

    box_render_probe_t probe;
    vec3 corner = {-10, -10, -10};
    test_assert(box_render_bake_probe(world, scene, corner, &probe));
    test_flt(probe.position[0], -3);
    test_flt(probe.position[1], -1);
    test_flt(probe.position[2], -1);

    test_int(ecs_get(world, ecs_id(LightBake), LightBakeStatus)->probes, 0);
    test_assert(!box_render_bake_probe(world, 0, (vec3){0, 0, 0}, &probe));

    ecs_set(world, scene, LightBake, {.probe_spacing = 1, .bounds_padding = 0, .compute = true});
    ecs_entity_t floor = ecs_new(world);
    ecs_set(world, floor, Position, {0, 0, 0});
    ecs_set(world, floor, Box, {2, 2, 2});
    ecs_progress(world, 0);
    test_int(ecs_get(world, scene, LightBakeStatus)->probes, 4 * 2 * 2);
    test_assert(box_render_bake_probe(world, scene, corner, &probe));
    test_flt(probe.position[0], -1.5f);
    test_flt(probe.position[1], -0.5f);
    test_flt(probe.position[2], -0.5f);
    test_int(ecs_get(world, ecs_id(LightBake), LightBakeStatus)->probes, 4 * 4 * 4);

    ecs_set(world, mover, Position, {50, 0, 0});
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(ecs_get(world, ecs_id(LightBake), LightBakeStatus)->probes, 4 * 4 * 4);

    ecs_fini(world);
    box_render_null_free(null);
}

void ProbeVolume_validity(void) {
    // baked_lighting/probe_volume
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);

    ecs_entity_t boxes = ecs_new(world);
    ecs_add(world, boxes, Scene);
    ecs_set(world, boxes, LightBake, {.probe_spacing = 1, .bounds_padding = 1, .compute = true});
    ecs_entity_t box = ecs_new_w_pair(world, EcsChildOf, boxes);
    ecs_set(world, box, Position, {0, 0, 0});
    ecs_set(world, box, Box, {3, 3, 3});
    ecs_entity_t hidden = ecs_new_w_pair(world, EcsChildOf, boxes);
    ecs_add(world, hidden, NoBake);
    ecs_set(world, hidden, Position, {5, 0, 0});
    ecs_set(world, hidden, Box, {3, 3, 3});
    ecs_entity_t mover = ecs_new_w_pair(world, EcsChildOf, boxes);
    ecs_add(world, mover, DynamicTransform);
    ecs_set(world, mover, Position, {0, 2, 0});
    ecs_set(world, mover, Box, {3, 3, 3});

    ecs_entity_t rotated = ecs_new(world);
    ecs_add(world, rotated, Scene);
    ecs_set(world, rotated, LightBake, {.probe_spacing = 1, .bounds_padding = 0,
        .compute = true});
    ecs_entity_t wall = ecs_new_w_pair(world, EcsChildOf, rotated);
    ecs_set(world, wall, Position, {0, 0, 0});
    ecs_set(world, wall, Rotation, {0, (float)GLM_PI_4, 0});
    ecs_set(world, wall, Box, {8, 2, 0.5f});

    ecs_entity_t spheres = ecs_new(world);
    ecs_add(world, spheres, Scene);
    ecs_set(world, spheres, LightBake, {.probe_spacing = 1, .bounds_padding = 0,
        .compute = true});
    ecs_entity_t ball = ecs_new_w_pair(world, EcsChildOf, spheres);
    ecs_set(world, ball, Position, {0, 0, 0});
    ecs_set(world, ball, Sphere, {.segments = 24, .radius = 2});

    ecs_entity_t tori = ecs_new(world);
    ecs_add(world, tori, Scene);
    ecs_set(world, tori, LightBake, {.probe_spacing = 0.5f, .bounds_padding = 0,
        .compute = true});
    ecs_entity_t ring = ecs_new_w_pair(world, EcsChildOf, tori);
    ecs_set(world, ring, Position, {0, 0, 0});
    ecs_set(world, ring, Torus, {.segments = 24, .rings = 12, .radius = 2, .tube = 0.5f});

    ecs_entity_t open = ecs_new(world);
    ecs_add(world, open, Scene);
    ecs_set(world, open, LightBake, {.probe_spacing = 2, .bounds_padding = 0, .compute = true});
    ecs_entity_t floor = ecs_new_w_pair(world, EcsChildOf, open);
    ecs_set(world, floor, Position, {0, 0, 0});
    ecs_set(world, floor, Box, {20, 1, 20});
    ecs_entity_t pillar = ecs_new_w_pair(world, EcsChildOf, open);
    ecs_set(world, pillar, Position, {9, 20, 9});
    ecs_set(world, pillar, Box, {1, 40, 1});

    ecs_entity_t hollow = ecs_new(world);
    ecs_add(world, hollow, Scene);
    ecs_set(world, hollow, LightBake, {.probe_spacing = 0.5f, .bounds_padding = 0.5f,
        .compute = true});
    ecs_entity_t tube = ecs_new_w_pair(world, EcsChildOf, hollow);
    ecs_set(world, tube, Position, {0, 0, 0});
    Sweep value = test_sweep(world);
    value.path = test_route(world, (vec3){0,-1,0}, (vec3){0,-0.333333f,0},
        (vec3){0,0.333333f,0}, (vec3){0,1,0});
    value.profile = test_circle(world, 0.5f);
    ecs_set_ptr(world, tube, Sweep, &value);
    ecs_progress(world, 0);

    box_render_probe_t probe;
    test_int(ecs_get(world, boxes, LightBakeStatus)->probes, 11 * 6 * 6);
    test_assert(box_render_bake_probe(world, boxes, (vec3){0.5f, 0.5f, -0.5f}, &probe));
    test_flt(probe.position[0], 0.5f);
    test_flt(probe.position[1], 0.5f);
    test_flt(probe.position[2], -0.5f);
    test_bool(probe.valid, false);
    test_assert(box_render_bake_probe(world, boxes, (vec3){-1.5f, -1.5f, 1.5f}, &probe));
    test_bool(probe.valid, true);
    test_assert(box_render_bake_probe(world, boxes, (vec3){-2.5f, 0.5f, 0.5f}, &probe));
    test_bool(probe.valid, true);
    test_assert(box_render_bake_probe(world, boxes, (vec3){5.5f, 0.5f, 0.5f}, &probe));
    test_flt(probe.position[0], 5.5f);
    test_bool(probe.valid, true);
    test_assert(box_render_bake_probe(world, boxes, (vec3){0.5f, 2.5f, 0.5f}, &probe));
    test_flt(probe.position[1], 2.5f);
    test_bool(probe.valid, true);

    const WorldTransform *t = ecs_get(world, wall, WorldTransform);
    test_assert(t != NULL);
    float along = t->basis[0][0] * t->basis[0][2] < 0 ? -0.5f : 0.5f;
    test_assert(box_render_bake_probe(world, rotated, (vec3){0.5f, 0.5f, along}, &probe));
    test_flt(probe.position[0], 0.5f);
    test_flt(probe.position[1], 0.5f);
    test_flt(probe.position[2], along);
    test_bool(probe.valid, false);
    test_assert(box_render_bake_probe(world, rotated, (vec3){0.5f, 0.5f, -along}, &probe));
    test_flt(probe.position[0], 0.5f);
    test_flt(probe.position[2], -along);
    test_bool(probe.valid, true);

    test_int(ecs_get(world, spheres, LightBakeStatus)->probes, 4 * 4 * 4);
    test_assert(box_render_bake_probe(world, spheres, (vec3){0.5f, 0.5f, 0.5f}, &probe));
    test_flt(probe.position[0], 0.5f);
    test_flt(probe.position[1], 0.5f);
    test_flt(probe.position[2], 0.5f);
    test_bool(probe.valid, false);
    test_assert(box_render_bake_probe(world, spheres, (vec3){1.5f, -0.5f, 0.5f}, &probe));
    test_flt(probe.position[0], 1.5f);
    test_flt(probe.position[1], -0.5f);
    test_bool(probe.valid, false);
    test_assert(box_render_bake_probe(world, spheres, (vec3){1.5f, 1.5f, -1.5f}, &probe));
    test_flt(probe.position[0], 1.5f);
    test_flt(probe.position[1], 1.5f);
    test_flt(probe.position[2], -1.5f);
    test_bool(probe.valid, true);
    test_assert(box_render_bake_probe(world, spheres, (vec3){-1.5f, 1.5f, 0.5f}, &probe));
    test_flt(probe.position[0], -1.5f);
    test_flt(probe.position[2], 0.5f);
    test_bool(probe.valid, true);

    test_int(ecs_get(world, tori, LightBakeStatus)->probes, 10 * 2 * 10);
    test_assert(box_render_bake_probe(world, tori, (vec3){0.25f, 0.25f, -0.25f}, &probe));
    test_flt(probe.position[0], 0.25f);
    test_flt(probe.position[1], 0.25f);
    test_flt(probe.position[2], -0.25f);
    test_bool(probe.valid, true);
    test_assert(box_render_bake_probe(world, tori, (vec3){2.25f, -0.25f, 0.25f}, &probe));
    test_flt(probe.position[0], 2.25f);
    test_flt(probe.position[1], -0.25f);
    test_flt(probe.position[2], 0.25f);
    test_bool(probe.valid, false);
    test_assert(box_render_bake_probe(world, tori, (vec3){2.25f, 0.25f, 2.25f}, &probe));
    test_flt(probe.position[0], 2.25f);
    test_flt(probe.position[2], 2.25f);
    test_bool(probe.valid, true);

    test_assert(box_render_bake_probe(world, open, (vec3){-9, 1, -9}, &probe));
    test_flt(probe.position[1], 1);
    test_bool(probe.valid, true);
    test_assert(box_render_bake_probe(world, open, (vec3){-9, 3, -9}, &probe));
    test_flt(probe.position[1], 3);
    test_bool(probe.valid, false);
    test_assert(box_render_bake_probe(world, open, (vec3){-9, 21, -9}, &probe));
    test_flt(probe.position[1], 21);
    test_bool(probe.valid, false);
    test_assert(box_render_bake_probe(world, open, (vec3){7, 21, 9}, &probe));
    test_flt(probe.position[0], 7);
    test_bool(probe.valid, true);

    test_assert(box_render_bake_probe(world, hollow, (vec3){0.25f, 0.25f, 0.25f}, &probe));
    test_bool(probe.valid, true);
    test_assert(box_render_bake_probe(world, hollow, (vec3){0.75f, 0.25f, 0.25f}, &probe));
    test_bool(probe.valid, false);
    Sweep *sweep = ecs_get_mut(world, tube, Sweep);
    sweep->profile = test_circle(world, 0.9f);
    ecs_modified(world, tube, Sweep);
    ecs_progress(world, 0);
    test_assert(box_render_bake_probe(world, hollow, (vec3){0.75f, 0.25f, 0.25f}, &probe));
    test_bool(probe.valid, true);

    ecs_fini(world);
    box_render_null_free(null);
}

void ProbeVolume_follows_changes(void) {
    // baked_lighting/probe_volume
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);

    ecs_entity_t grid = ecs_new(world);
    ecs_add(world, grid, Scene);
    ecs_set(world, grid, LightBake, {.probe_spacing = 1, .bounds_padding = 0, .compute = true});
    ecs_entity_t a = ecs_new_w_pair(world, EcsChildOf, grid);
    ecs_set(world, a, Position, {0, 0, 0});
    ecs_set(world, a, Box, {2, 2, 2});
    ecs_entity_t b = ecs_new_w_pair(world, EcsChildOf, grid);
    ecs_set(world, b, Position, {0, 0, 0});
    ecs_set(world, b, Box, {2, 2, 2});

    ecs_entity_t scene = ecs_new(world);
    ecs_add(world, scene, Scene);
    ecs_set(world, scene, LightBake, {.probe_spacing = 2, .bounds_padding = 0, .compute = true});
    ecs_entity_t floor = ecs_new_w_pair(world, EcsChildOf, scene);
    ecs_set(world, floor, Position, {0, 0, 0});
    ecs_set(world, floor, Box, {20, 1, 20});
    ecs_entity_t pillar = ecs_new_w_pair(world, EcsChildOf, scene);
    ecs_set(world, pillar, Position, {9, 20, 9});
    ecs_set(world, pillar, Box, {1, 40, 1});
    ecs_progress(world, 0);

    box_render_probe_t probe;
    vec3 before = {-9, 21, -9}, after = {-9, 21, 3};
    test_int(ecs_get(world, grid, LightBakeStatus)->probes, 2 * 2 * 2);
    test_assert(box_render_bake_probe(world, scene, before, &probe));
    test_bool(probe.valid, false);
    test_assert(box_render_bake_probe(world, scene, after, &probe));
    test_bool(probe.valid, false);

    ecs_set(world, b, Position, {4, 0, 0});
    ecs_entity_t block = ecs_new_w_pair(world, EcsChildOf, scene);
    ecs_set(world, block, Position, {-9, 23, -9});
    ecs_set(world, block, Box, {1, 1, 1});
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(ecs_get(world, grid, LightBakeStatus)->probes, 6 * 2 * 2);
    test_assert(box_render_bake_probe(world, grid, (vec3){10, 0, 0}, &probe));
    test_flt(probe.position[0], 4.5f);
    test_assert(box_render_bake_probe(world, scene, before, &probe));
    test_bool(probe.valid, true);
    test_assert(box_render_bake_probe(world, scene, after, &probe));
    test_bool(probe.valid, false);

    ecs_set(world, b, Position, {0, 0, 0});
    ecs_set(world, block, Emissive, {.strength = 2, .color = {255, 200, 100}});
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(ecs_get(world, grid, LightBakeStatus)->probes, 2 * 2 * 2);
    test_assert(box_render_bake_probe(world, scene, before, &probe));
    test_bool(probe.valid, true);

    ecs_delete(world, a);
    ecs_delete(world, b);
    ecs_set(world, block, Position, {-9, 23, 3});
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(ecs_get(world, grid, LightBakeStatus)->probes, 0);
    test_assert(box_render_bake_probe(world, scene, before, &probe));
    test_bool(probe.valid, false);
    test_assert(box_render_bake_probe(world, scene, after, &probe));
    test_bool(probe.valid, true);

    ecs_delete(world, block);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_assert(box_render_bake_probe(world, scene, after, &probe));
    test_bool(probe.valid, false);

    ecs_fini(world);
    box_render_null_free(null);
}
