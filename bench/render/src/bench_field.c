/**
 * @file bench_field.c
 * @brief The field of 100k static boxes the Cull and Shadow suites render.
 */

#include "bench_field.h"
#include "../../bench.h"

/** Spot lights of a field with spots, on a 4 by 4 grid */
#define BENCH_FIELD_SPOTS (16)

/** Point lights of a field with points, on a 4 by 2 grid */
#define BENCH_FIELD_POINTS (8)

ecs_world_t* bench_field(
    const bench_field_desc_t *desc)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    bench_world_gpu(world);

    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 60, 160});
    ecs_set(world, camera, Rotation, {-0.4f, 0, 0});
    ecs_set(world, camera, Camera, {.fov = desc->fov, .near_ = 0.1f});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera, .clear = {.enabled = true,
        .color = {24, 28, 36, 255}}, .lighting.enabled = true,
        .culling = {.enabled = !desc->unculled, .occlusion = !desc->unculled,
            .min_dimension_px = 1},
        .shadows = {.enabled = desc->shadows, .cascades = 4, .resolution = 2048,
            .max_distance = 200, .split_lambda = 0.7f, .depth_bias = 2,
            .normal_offset = 2, .filter_size = 3, .fade = 0.2f, .blend = 0.1f}});
    ecs_entity_t sun = ecs_new(world);
    ecs_set(world, sun, Rotation, {0.5423041f, 2.3679806f, -0.4669112f});
    ecs_set(world, sun, DirectionalLight, {.intensity = 1.5f * GLM_PIf});
    ecs_entity_t floor = ecs_new(world);
    ecs_set(world, floor, Position, {0, -0.1f, 0});
    ecs_set(world, floor, Box, {204, 0.2f, 129});
    ecs_set(world, floor, Rgb, {90, 96, 104});
    int32_t x, z;
    for (x = 0; desc->spots && x < BENCH_FIELD_SPOTS; x ++) {
        ecs_entity_t spot = ecs_new(world);
        ecs_set(world, spot, Position, {(float)(x % 4) * 40.0f - 60.0f, 12,
            (float)(x / 4) * 30.0f - 45.0f});
        ecs_set(world, spot, Rotation, {1.3f, 0, 0});
        ecs_set(world, spot, SpotLight, {.intensity = 200 * GLM_PIf, .range = 30,
            .inner_angle = 30, .outer_angle = 40, .shadows = true,
            .shadow_resolution = 512});
    }

    for (x = 0; desc->points && x < BENCH_FIELD_POINTS; x ++) {
        ecs_entity_t point = ecs_new(world);
        ecs_set(world, point, Position, {(float)(x % 4) * 40.0f - 60.0f, 4,
            (float)(x / 4) * 60.0f - 30.0f});
        ecs_set(world, point, PointLight, {.intensity = 60 * GLM_PIf, .range = 20,
            .shadows = true, .shadow_resolution = 512});
    }

    if (desc->far > 0) {
        ecs_set(world, ecs_new(world), MeshShader, {.draw_range = true});
    }

    for (x = 0; x < BENCH_FIELD_X; x ++) {
        for (z = 0; z < BENCH_FIELD_Z; z ++) {
            ecs_entity_t e = ecs_new(world);
            ecs_set(world, e, Position, {(float)x * 0.5f - 99.75f,
                0.3f + (float)(x % 5) * 0.1f, (float)z * 0.5f - 62.25f});
            ecs_set(world, e, Box, {0.35f, 0.6f + (float)(x % 5) * 0.2f, 0.35f});
            ecs_set(world, e, Rgb, {200, 120, 80});
            if (desc->far > 0) {
                ecs_set(world, e, DrawRange, {.far_ = desc->far, .fade = desc->far * 0.1f});
            }
        }
    }

    ecs_entity_t surface = ecs_new(world);
    ecs_set(world, surface, Surface, {.width = 1280, .height = 720, .resolution_scale = 1});
    int32_t i;
    for (i = 0; i < 3; i ++) {
        ecs_progress(world, 0);
        box_render_sync(world);
    }

    return world;
}
