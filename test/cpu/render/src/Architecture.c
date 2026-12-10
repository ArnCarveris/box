/**
 * @file Architecture.c
 * @brief Arch, ArchPanel and Stairs as the renderer and picking see them: drawn with bounds and
 * shadows, picked by their triangles, so a ray through the opening of an Arch passes it and the
 * leaves of a door in the opening take the rays the Arch lets through.
 */

#include <box.h>
#include <bake_test.h>
#include <math.h>
#include "render.h"
#include "draw.h"
#include "draw_batch.h"
#include <box_render_null.h>

void Architecture_draws(void) {
    // renderer/meshes
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 20});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera,
        .culling = {.enabled = true, .bounds = true}});

    ecs_entity_t arch = ecs_new(world);
    ecs_set(world, arch, Position, {-3, 0, 0});
    ecs_set(world, arch, Arch, { .x = 4, .y = 3, .z = 1, .opening = 0.5f, .spring = 0.5f,
        .style = ArchPointed, .segments = 16 });
    ecs_entity_t stairs = ecs_new(world);
    ecs_set(world, stairs, Position, {3, 0, 0});
    ecs_set(world, stairs, Stairs, { .x = 2, .y = 1, .z = 3, .steps = 4, .soffit = true });
    ecs_progress(world, 0);
    box_render_sync(world);

    ecs_entity_t shapes[2] = { arch, stairs };
    float lo[2][3] = { { -5, -1.5f, -0.5f }, { 2, -0.5f, -1.5f } };
    float hi[2][3] = { { -1, 1.5f, 0.5f }, { 4, 0.5f, 1.5f } };
    for (int32_t s = 0; s < 2; s ++) {
        const DrawSlot *slot = ecs_get(world, shapes[s], DrawSlot);
        test_assert(slot != NULL && slot->batch >= 0);
        const box_draw_batch_t *b = box_draws_batch(box_draws_state(world), slot->batch);
        test_uint(b->key.mesh, ecs_get(world, shapes[s], ShapeMesh)->mesh);
        const box_render_batch_t *found = NULL;
        for (int32_t i = 0; i < ecs_vec_count(&null->last.batches); i ++) {
            const box_render_batch_t *draw = ecs_vec_get_t(
                &null->last.batches, box_render_batch_t, i);
            if (draw->mesh == b->key.mesh && draw->view == -1 &&
                draw->first_instance == b->first)
            {
                found = draw;
            }
        }

        test_assert(found != NULL);
        test_int(found->instance_count, 1);
        test_bool(found->shadow, true);
        test_bool(found->bounds, true);
        for (int32_t k = 0; k < 3; k ++) {
            test_assert(found->min[k] <= lo[s][k] && found->min[k] > lo[s][k] - 0.01f);
            test_assert(found->max[k] >= hi[s][k] && found->max[k] < hi[s][k] + 0.01f);
        }
    }

    ecs_fini(world);
    box_render_null_free(null);
}

void Architecture_pick_arch(void) {
    // ui/picking
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    test_assert(ecs_script(world, { .code =
        "using box.transform\n"
        "using box.geometry\n"
        "using box.camera\n"
        "using box.view\n"
        "camera {\n"
        "  Position: {0, 0, 10}\n"
        "  Camera: {}\n"
        "}\n"
        "view {\n"
        "  View: {camera: camera}\n"
        "}\n"
        "gate {\n"
        "  Position: {0, 0, 0}\n"
        "  Arch: {4, 4, 1, opening: 0.5, spring: 0.5}\n"
        "}\n"
        "wall {\n"
        "  Position: {0, 0, -3}\n"
        "  Box: {20, 20, 0.2}\n"
        "}\n" }) != 0);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    ecs_entity_t gate = ecs_lookup(world, "gate");
    ecs_entity_t wall = ecs_lookup(world, "wall");
    test_assert(gate != 0 && wall != 0);

    struct { float x, y; bool on_gate; } points[] = {
        { 0, -1, false }, { 0.5f, 0.5f, false }, { -0.6f, 0.3f, false }, { 0, 0.7f, false },
        { 1.5f, -1, true }, { -1.5f, 1.5f, true }, { 0, 1.2f, true }, { 0.9f, 0.9f, true }
    };
    for (int32_t i = 0; i < (int32_t)(sizeof(points) / sizeof(points[0])); i ++) {
        char *expr = flecs_asprintf("box.picking.project(view, {%f, %f, 0.5})",
            (double)points[i].x, (double)points[i].y);
        ecs_value_t v = {0};
        test_assert(ecs_expr_run(world, expr, &v, NULL) != NULL);
        ecs_os_free(expr);
        const ScreenPoint *sp = v.ptr;
        test_bool(sp->valid, true);
        expr = flecs_asprintf("box.picking.pick(view, %f, %f)", (double)sp->x, (double)sp->y);
        ecs_ptr_free(world, v.type, v.ptr);

        v = (ecs_value_t){0};
        test_assert(ecs_expr_run(world, expr, &v, NULL) != NULL);
        ecs_os_free(expr);
        const PickHit *hit = v.ptr;
        test_bool(hit->valid, true);
        if (points[i].on_gate) {
            test_uint(hit->entity, gate);
            test_assert(fabsf(hit->point[0] - points[i].x) < 0.01f);
            test_assert(fabsf(hit->point[1] - points[i].y) < 0.01f);
            test_assert(fabsf(hit->point[2] - 0.5f) < 0.01f);
        } else {
            test_uint(hit->entity, wall);
        }

        ecs_ptr_free(world, v.type, v.ptr);
    }

    ecs_fini(world);
}

void Architecture_pick_stairs(void) {
    // ui/picking
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    test_assert(ecs_script(world, { .code =
        "using box.transform\n"
        "using box.geometry\n"
        "using box.camera\n"
        "using box.view\n"
        "camera {\n"
        "  Position: {0, 0, 10}\n"
        "  Camera: {}\n"
        "}\n"
        "view {\n"
        "  View: {camera: camera}\n"
        "}\n"
        "steps {\n"
        "  Position: {0, 0, 0}\n"
        "  Stairs: {2, 2, 2, steps: 4}\n"
        "}\n" }) != 0);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    ecs_entity_t steps = ecs_lookup(world, "steps");
    test_assert(steps != 0);

    for (int32_t i = 0; i < 4; i ++) {
        float y = -0.75f + 0.5f * (float)i, z = 1.0f - 0.5f * (float)i;
        char *expr = flecs_asprintf("box.picking.project(view, {0.2, %f, %f})",
            (double)y, (double)z);
        ecs_value_t v = {0};
        test_assert(ecs_expr_run(world, expr, &v, NULL) != NULL);
        ecs_os_free(expr);
        const ScreenPoint *sp = v.ptr;
        test_bool(sp->valid, true);
        expr = flecs_asprintf("box.picking.pick(view, %f, %f)", (double)sp->x, (double)sp->y);
        ecs_ptr_free(world, v.type, v.ptr);

        v = (ecs_value_t){0};
        test_assert(ecs_expr_run(world, expr, &v, NULL) != NULL);
        ecs_os_free(expr);
        const PickHit *hit = v.ptr;
        test_bool(hit->valid, true);
        test_uint(hit->entity, steps);
        test_assert(fabsf(hit->point[1] - y) < 0.01f);
        test_assert(fabsf(hit->point[2] - z) < 0.01f);
        ecs_ptr_free(world, v.type, v.ptr);
    }

    ecs_fini(world);
}

void Architecture_pick_panel(void) {
    // ui/picking
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    test_assert(ecs_script(world, { .code =
        "using box.transform\n"
        "using box.geometry\n"
        "using box.camera\n"
        "using box.view\n"
        "camera {\n"
        "  Position: {0, 0, 10}\n"
        "  Camera: {}\n"
        "}\n"
        "view {\n"
        "  View: {camera: camera}\n"
        "}\n"
        "gate {\n"
        "  Position: {0, 0, 0}\n"
        "  Arch: {4, 4, 1, opening: 0.5, spring: 0.5}\n"
        "  door {\n"
        "    Position: {0, -0.5, 0}\n"
        "    left_hinge {\n"
        "      Position: {-1, 0, 0}\n"
        "      Rotation: {0, 0, 0}\n"
        "      left { Position: {1, 0, 0}; ArchPanel: {2, 3, 0.2, end: 0.5} }\n"
        "    }\n"
        "    right { Position: {0, 0, 0}; ArchPanel: {2, 3, 0.2, start: 0.5} }\n"
        "  }\n"
        "}\n"
        "wall {\n"
        "  Position: {0, 0, -3}\n"
        "  Box: {20, 20, 0.2}\n"
        "}\n" }) != 0);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    ecs_entity_t gate = ecs_lookup(world, "gate");
    ecs_entity_t left = ecs_lookup(world, "gate.door.left_hinge.left");
    ecs_entity_t right = ecs_lookup(world, "gate.door.right");
    ecs_entity_t wall = ecs_lookup(world, "wall");
    test_assert(gate != 0 && left != 0 && right != 0 && wall != 0);

    for (int32_t open = 0; open < 2; open ++) {
        if (open) {
            ecs_set(world, ecs_lookup(world, "gate.door.left_hinge"), Rotation,
                { 0, GLM_PI_2f, 0 });
            ecs_progress(world, 0);
            ecs_progress(world, 0);
        }

        struct { float x, y; ecs_entity_t hit; float z; } points[] = {
            { -0.5f, -1.5f, open ? wall : left, 0.1f },
            { -0.6f, 0.7f, open ? wall : left, 0.1f },
            { 0.5f, -1.5f, right, 0.1f },
            { 0.1f, 0.95f, right, 0.1f },
            { 0.9f, 0.6f, gate, 0.5f },
            { -0.9f, 0.6f, gate, 0.5f },
            { 0, 1.2f, gate, 0.5f },
            { 1.5f, -1, gate, 0.5f }
        };
        for (int32_t i = 0; i < (int32_t)(sizeof(points) / sizeof(points[0])); i ++) {
            char *expr = flecs_asprintf("box.picking.project(view, {%f, %f, %f})",
                (double)points[i].x, (double)points[i].y, (double)points[i].z);
            ecs_value_t v = {0};
            test_assert(ecs_expr_run(world, expr, &v, NULL) != NULL);
            ecs_os_free(expr);
            const ScreenPoint *sp = v.ptr;
            test_bool(sp->valid, true);
            expr = flecs_asprintf("box.picking.pick(view, %f, %f)", (double)sp->x,
                (double)sp->y);
            ecs_ptr_free(world, v.type, v.ptr);

            v = (ecs_value_t){0};
            test_assert(ecs_expr_run(world, expr, &v, NULL) != NULL);
            ecs_os_free(expr);
            const PickHit *hit = v.ptr;
            test_bool(hit->valid, true);
            test_uint(hit->entity, points[i].hit);
            if (points[i].hit != wall) {
                test_assert(fabsf(hit->point[0] - points[i].x) < 0.01f);
                test_assert(fabsf(hit->point[1] - points[i].y) < 0.01f);
                test_assert(fabsf(hit->point[2] - points[i].z) < 0.01f);
            }

            ecs_ptr_free(world, v.type, v.ptr);
        }
    }

    ecs_fini(world);
}
