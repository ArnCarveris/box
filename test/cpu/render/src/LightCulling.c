/**
 * @file LightCulling.c
 * @brief Tests for the culling of point and spot lights no view of their scene sees: a range
 * sphere outside every frustum or too small on screen is not collected.
 *
 * The cases render into the null backend with a camera at the origin looking down -Z.
 */

#include <box.h>
#include <bake_test.h>
#include "render.h"
#include "lights.h"
#include <box_render_null.h>

void LightCulling_lights_outside_views_culled(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 0});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t view = ecs_new(world);
    ecs_add(world, view, View);
    ecs_get_mut(world, view, View)->camera = camera;
    ecs_modified(world, view, View);
    struct {
        vec3 position;
        float range;
        bool spot;
        bool surface;
        bool kept;
    } lights[] = {
        { {0, 0, 50}, 2, false, false, false },
        { {0, 0, 50}, 2, true, false, false },
        { {0, 0, -10}, 2, false, false, true },
        { {0, 0, 3}, 5, false, false, true },
        { {0, 0, -10000}, 1, false, false, true },
        { {0, 0, -10000}, 1, false, true, false },
        { {0, 0, -100}, 1, false, true, true }
    };
    int32_t i;
    for (i = 0; i < (int32_t)(sizeof(lights) / sizeof(lights[0])); i ++) {
        if (lights[i].surface && !lights[i - 1].surface) {
            ecs_entity_t surface = ecs_new(world);
            ecs_set(world, surface, SurfaceStatus, {.render_width = 1280, .render_height = 720});
        }

        ecs_entity_t e = ecs_new(world);
        ecs_set(world, e, Position, {
            lights[i].position[0], lights[i].position[1], lights[i].position[2]});
        if (lights[i].spot) {
            ecs_set(world, e, SpotLight, {
                .intensity = 1, .range = lights[i].range, .outer_angle = 30});
        } else {
            ecs_set(world, e, PointLight, {.intensity = 1, .range = lights[i].range});
        }

        ecs_progress(world, 0);
        box_render_sync(world);
        box_render_lights_stats_t stats;
        box_render_lights_stats(world, &stats);
        test_int(stats.lights, lights[i].kept);
        test_int(stats.culled, !lights[i].kept);
        ecs_delete(world, e);
    }

    ecs_fini(world);
    box_render_null_free(null);
}

void LightCulling_reflection_probe_keeps_lights(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 0});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t view = ecs_new(world);
    ecs_add(world, view, View);
    ecs_get_mut(world, view, View)->camera = camera;
    ecs_modified(world, view, View);
    ecs_entity_t probe = ecs_new(world);
    ecs_set(world, probe, Position, {0, 0, 50});
    ecs_set(world, probe, ReflectionProbe, {0});
    ecs_entity_t light = ecs_new(world);
    ecs_set(world, light, Position, {0, 0, 50});
    ecs_set(world, light, PointLight, {.intensity = 1, .range = 2});

    ecs_progress(world, 0);
    box_render_sync(world);
    box_render_lights_stats_t stats;
    box_render_lights_stats(world, &stats);
    test_int(stats.culled, 0);
    test_int(stats.lights, 1);

    ecs_fini(world);
    box_render_null_free(null);
}

void LightCulling_child_of_moving_parent_culled(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 0});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t view = ecs_new(world);
    ecs_add(world, view, View);
    ecs_get_mut(world, view, View)->camera = camera;
    ecs_modified(world, view, View);
    ecs_entity_t ship = ecs_new(world);
    ecs_set(world, ship, Position, {0, 0, -10});
    ecs_add(world, ship, DynamicTransform);
    ecs_entity_t light = ecs_new_w_pair(world, EcsChildOf, ship);
    ecs_set(world, light, Position, {0, 1, 0});
    ecs_set(world, light, PointLight, {.intensity = 1, .range = 2});

    ecs_progress(world, 0);
    box_render_sync(world);
    box_render_lights_stats_t stats;
    box_render_lights_stats(world, &stats);
    test_int(stats.culled, 0);
    test_int(stats.lights, 1);

    ecs_set(world, ship, Position, {0, 0, 50});
    ecs_progress(world, 0);
    box_render_sync(world);
    box_render_lights_stats(world, &stats);
    test_int(stats.culled, 1);
    test_int(stats.lights, 0);

    ecs_fini(world);
    box_render_null_free(null);
}
