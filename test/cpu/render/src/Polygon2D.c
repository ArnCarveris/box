/**
 * @file Polygon2D.c
 * @brief Tests for how Polygon2D shapes are batched, rendered with the null backend.
 */

#include <box.h>
#include <bake_test.h>
#include "render.h"
#include "draw.h"
#include <box_render_null.h>

/** Polygons of different outlines share a batch, their outlines are in their records. */
void Polygon2D_one_batch(void) {
    // ui/polygon_2d
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);

    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 100});
    ecs_set(world, camera, Camera, {.ortho = true, .ortho_scale = 1, .near_ = 0.1f,
        .far_ = 1000});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera});
    test_assert(ecs_script_run(world, "polygon",
        "using box.geometry\n"
        "l_path {\n"
        "  Path2D: {start: {0, 0}, closed: true, segments: [\n"
        "    {kind: Line, end: {4, 0}},\n"
        "    {kind: Line, end: {4, 2}},\n"
        "    {kind: Line, end: {2, 2}},\n"
        "    {kind: Line, end: {2, 4}},\n"
        "    {kind: Line, end: {0, 4}}\n"
        "  ]}\n"
        "}\n"
        "circle_path {\n"
        "  Path2D: {start: {20, 0}, closed: true, segments: [\n"
        "  {kind: CubicBezier, control1: {20, 11.046}, control2: {11.046, 20}, end: {0, 20}},\n"
        "  {kind: CubicBezier, control1: {-11.046, 20}, control2: {-20, 11.046}, end: {-20, 0}},"
        "\n"
        "  {kind: CubicBezier, control1: {-20, -11.046}, control2: {-11.046, -20}, end: {0, -20}},"
        "\n"
        "  {kind: CubicBezier, control1: {11.046, -20}, control2: {20, -11.046}, end: {20, 0}}\n"
        "  ]}\n"
        "}\n", NULL) == 0);

    ecs_entity_t a = ecs_new(world), b = ecs_new(world);
    ecs_set(world, a, Position, {0, 0, 0});
    ecs_set(world, b, Position, {0, 0, 0});
    ecs_set(world, a, Polygon2D, {.path = ecs_lookup(world, "l_path"), .scale = {1, 1},
        .width = 1});
    ecs_set(world, b, Polygon2D, {.path = ecs_lookup(world, "circle_path"), .scale = {1, 1},
        .width = 1});
    ecs_progress(world, 0);
    const DrawSlot *sa = ecs_get(world, a, DrawSlot);
    const DrawSlot *sb = ecs_get(world, b, DrawSlot);
    test_assert(sa != NULL && sb != NULL);
    test_assert(sa->batch >= 0);
    test_int(sa->batch, sb->batch);
    test_assert(sa->slice != 0);
    test_assert(sb->slice != 0);
    test_assert(sa->slice != sb->slice);

    ecs_fini(world);
    box_render_null_free(null);
}
