/**
 * @file Collision.c
 * @brief Controllers colliding with the shapes of their scene, driven by synthetic input.
 */

#include <box.h>
#include <bake_test.h>
#include <math.h>

void Collision_wall_stops(void) {
    // controllers/collision
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t wall = ecs_new(world);
    ecs_set(world, wall, Position, { 0, 1, -3 });
    ecs_set(world, wall, Box, { 4, 2, 0.4f });
    ecs_entity_t fp = ecs_new(world);
    ecs_add(world, fp, FirstPersonController);
    ecs_progress(world, 0.1f);

    box_input_key(world, KeyW, true);
    for (int32_t i = 0; i < 20; i ++) {
        ecs_progress(world, 0.1f);
    }

    const Position *p = ecs_get(world, fp, Position);
    test_assert(p->z > -2.52f);
    test_assert(p->z < -2.45f);
    test_flt(p->x, 0);
    test_flt(p->y, 1.7f);
    const FirstPersonController *c = ecs_get(world, fp, FirstPersonController);
    test_assert(fabsf(c->velocity[2]) < 0.01f);
    test_bool(c->grounded, true);

    ecs_fini(world);
}

void Collision_wall_under_mover_stops(void) {
    // controllers/collision
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t ship = ecs_new(world);
    ecs_set(world, ship, Position, { 0, 0, 0 });
    ecs_add(world, ship, DynamicTransform);
    ecs_entity_t wall = ecs_new_w_pair(world, EcsChildOf, ship);
    ecs_set(world, wall, Position, { 0, 1, -3 });
    ecs_set(world, wall, Box, { 4, 2, 0.4f });
    ecs_entity_t far = ecs_new_w_pair(world, EcsChildOf, ship);
    ecs_set(world, far, Position, { 0, 1, 30 });
    ecs_set(world, far, Box, { 1, 1, 1 });
    ecs_entity_t fp = ecs_new(world);
    ecs_add(world, fp, FirstPersonController);
    ecs_progress(world, 0.1f);

    box_input_key(world, KeyW, true);
    for (int32_t i = 0; i < 20; i ++) {
        ecs_progress(world, 0.1f);
    }

    const Position *p = ecs_get(world, fp, Position);
    test_assert(p->z > -2.52f);
    test_assert(p->z < -2.45f);
    test_flt(p->x, 0);

    ecs_fini(world);
}

void Collision_slide_along_wall(void) {
    // controllers/collision
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t wall = ecs_new(world);
    ecs_set(world, wall, Position, { 0, 1, -3 });
    ecs_set(world, wall, Box, { 40, 2, 0.4f });
    ecs_entity_t fp = ecs_new(world);
    ecs_add(world, fp, FirstPersonController);
    ecs_progress(world, 0.1f);

    box_input_key(world, KeyW, true);
    box_input_key(world, KeyD, true);
    for (int32_t i = 0; i < 20; i ++) {
        ecs_progress(world, 0.1f);
    }

    const Position *p = ecs_get(world, fp, Position);
    test_assert(p->z > -2.52f);
    test_assert(p->z < -2.45f);
    test_assert(p->x > 5.6f);
    test_assert(p->x < 5.7f);

    ecs_fini(world);
}

void Collision_slide_along_rotated_wall(void) {
    // controllers/collision
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    float angle = 0.6f;
    ecs_entity_t wall = ecs_new(world);
    ecs_set(world, wall, Position, { 0, 1, -3 });
    ecs_set(world, wall, Rotation, { 0, angle, 0 });
    ecs_set(world, wall, Box, { 40, 2, 0.4f });
    ecs_entity_t fp = ecs_new(world);
    ecs_add(world, fp, FirstPersonController);
    ecs_progress(world, 0.1f);

    const WorldTransform *t = ecs_get(world, wall, WorldTransform);
    test_assert(t != NULL);
    float nx = t->basis[2][0], nz = t->basis[2][2];
    test_assert(fabsf(nx) > 0.5f);
    box_input_key(world, KeyW, true);
    for (int32_t i = 0; i < 30; i ++) {
        ecs_progress(world, 0.1f);
        const Position *p = ecs_get(world, fp, Position);
        float d = p->x * nx + (p->z + 3) * nz;
        test_assert(d > 0.49f);
    }

    const Position *p = ecs_get(world, fp, Position);
    test_assert(fabsf(p->x) > 2);
    test_flt(p->y, 1.7f);

    ecs_fini(world);
}

void Collision_land_on_box(void) {
    // controllers/collision
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t box = ecs_new(world);
    ecs_set(world, box, Position, { 0, 0.5f, 0 });
    ecs_set(world, box, Box, { 2, 1, 2 });
    ecs_entity_t fp = ecs_new(world);
    ecs_set(world, fp, Position, { 0, 4, 0 });
    ecs_add(world, fp, FirstPersonController);

    for (int32_t i = 0; i < 20; i ++) {
        ecs_progress(world, 0.1f);
    }

    const Position *p = ecs_get(world, fp, Position);
    test_flt(p->x, 0);
    test_assert(fabs(p->y - 2.7f) < 0.001f);
    test_flt(p->z, 0);
    const FirstPersonController *c = ecs_get(world, fp, FirstPersonController);
    test_bool(c->grounded, true);
    test_flt(c->velocity[1], 0);

    for (int32_t i = 0; i < 20; i ++) {
        ecs_progress(world, 0.1f);
    }

    test_assert(fabs(ecs_get(world, fp, Position)->y - 2.7f) < 0.001f);
    test_bool(ecs_get(world, fp, FirstPersonController)->grounded, true);

    ecs_fini(world);
}

void Collision_walk_off_box(void) {
    // controllers/collision
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t box = ecs_new(world);
    ecs_set(world, box, Position, { 0, 0.5f, 0 });
    ecs_set(world, box, Box, { 2, 1, 2 });
    ecs_entity_t fp = ecs_new(world);
    ecs_set(world, fp, Position, { 0, 2.7f, 0 });
    ecs_add(world, fp, FirstPersonController);
    for (int32_t i = 0; i < 5; i ++) {
        ecs_progress(world, 0.1f);
    }

    test_assert(fabs(ecs_get(world, fp, Position)->y - 2.7f) < 0.001f);

    box_input_key_press(world, KeyW, 10);
    for (int32_t i = 0; i < 20; i ++) {
        ecs_progress(world, 0.1f);
    }

    const Position *p = ecs_get(world, fp, Position);
    test_assert(p->z < -3.9f);
    test_flt(p->y, 1.7f);
    test_bool(ecs_get(world, fp, FirstPersonController)->grounded, true);

    ecs_fini(world);
}

void Collision_step_up(void) {
    // controllers/collision
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t step = ecs_new(world);
    ecs_set(world, step, Position, { 0, 0.1f, -2 });
    ecs_set(world, step, Box, { 2, 0.2f, 2 });
    ecs_entity_t fp = ecs_new(world);
    ecs_add(world, fp, FirstPersonController);
    ecs_progress(world, 0.1f);

    box_input_key_press(world, KeyW, 6);
    for (int32_t i = 0; i < 12; i ++) {
        ecs_progress(world, 0.1f);
    }

    const Position *p = ecs_get(world, fp, Position);
    test_assert(p->z < -2.3f);
    test_assert(fabs(p->y - 1.9f) < 0.001f);
    test_bool(ecs_get(world, fp, FirstPersonController)->grounded, true);

    ecs_fini(world);
}

void Collision_step_too_high(void) {
    // controllers/collision
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t step = ecs_new(world);
    ecs_set(world, step, Position, { 0, 0.3f, -2 });
    ecs_set(world, step, Box, { 2, 0.6f, 2 });
    ecs_entity_t fp = ecs_new(world);
    ecs_add(world, fp, FirstPersonController);
    ecs_progress(world, 0.1f);

    box_input_key_press(world, KeyW, 6);
    for (int32_t i = 0; i < 12; i ++) {
        ecs_progress(world, 0.1f);
    }

    const Position *p = ecs_get(world, fp, Position);
    test_assert(p->z > -0.72f);
    test_assert(p->z < -0.65f);
    test_flt(p->y, 1.7f);

    ecs_fini(world);
}

void Collision_step_setting(void) {
    // controllers/collision
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t step = ecs_new(world);
    ecs_set(world, step, Position, { 0, 0.25f, -2 });
    ecs_set(world, step, Box, { 2, 0.5f, 2 });
    ecs_entity_t fp = ecs_new(world);
    ecs_add(world, fp, FirstPersonController);
    ecs_get_mut(world, fp, FirstPersonController)->step = 0.6f;
    ecs_progress(world, 0.1f);

    box_input_key_press(world, KeyW, 6);
    for (int32_t i = 0; i < 12; i ++) {
        ecs_progress(world, 0.1f);
    }

    const Position *p = ecs_get(world, fp, Position);
    test_assert(p->z < -2.3f);
    test_assert(fabs(p->y - 2.2f) < 0.001f);

    ecs_fini(world);
}

void Collision_crouch_under_ceiling(void) {
    // controllers/collision
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t ceiling = ecs_new(world);
    ecs_set(world, ceiling, Position, { 0, 1.6f, -3 });
    ecs_set(world, ceiling, Box, { 4, 0.4f, 2 });
    ecs_entity_t fp = ecs_new(world);
    ecs_add(world, fp, FirstPersonController);
    ecs_progress(world, 0.1f);

    box_input_key(world, KeyCtrlLeft, true);
    box_input_key(world, KeyW, true);
    for (int32_t i = 0; i < 15; i ++) {
        ecs_progress(world, 0.1f);
    }

    const Position *p = ecs_get(world, fp, Position);
    test_assert(fabs(p->z + 3) < 0.01f);
    test_flt(p->y, 0.9f);

    box_input_key(world, KeyW, false);
    box_input_key(world, KeyCtrlLeft, false);
    for (int32_t i = 0; i < 5; i ++) {
        ecs_progress(world, 0.1f);
    }

    p = ecs_get(world, fp, Position);
    test_assert(fabs(p->z + 3) < 0.01f);
    test_flt(p->y, 0.9f);
    test_bool(ecs_get(world, fp, FirstPersonController)->crouched, true);

    box_input_key(world, KeyW, true);
    for (int32_t i = 0; i < 15; i ++) {
        ecs_progress(world, 0.1f);
    }

    p = ecs_get(world, fp, Position);
    test_assert(p->z < -4.3f);
    test_flt(p->y, 1.7f);
    test_bool(ecs_get(world, fp, FirstPersonController)->crouched, false);

    ecs_fini(world);
}

void Collision_ceiling_blocks_standing(void) {
    // controllers/collision
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t ceiling = ecs_new(world);
    ecs_set(world, ceiling, Position, { 0, 1.6f, -3 });
    ecs_set(world, ceiling, Box, { 4, 0.4f, 2 });
    ecs_entity_t fp = ecs_new(world);
    ecs_add(world, fp, FirstPersonController);
    ecs_progress(world, 0.1f);

    box_input_key(world, KeyW, true);
    for (int32_t i = 0; i < 10; i ++) {
        ecs_progress(world, 0.1f);
    }

    const Position *p = ecs_get(world, fp, Position);
    test_assert(p->z > -1.75f);
    test_assert(p->z < -1.65f);
    test_flt(p->y, 1.7f);

    ecs_fini(world);
}

void Collision_jump_hits_ceiling(void) {
    // controllers/collision
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t ceiling = ecs_new(world);
    ecs_set(world, ceiling, Position, { 0, 2.2f, 0 });
    ecs_set(world, ceiling, Box, { 4, 0.4f, 4 });
    ecs_entity_t fp = ecs_new(world);
    ecs_add(world, fp, FirstPersonController);
    ecs_progress(world, 0.1f);

    box_input_key_press(world, KeySpace, 1);
    float top = 0;
    for (int32_t i = 0; i < 20; i ++) {
        ecs_progress(world, 0.1f);
        const Position *p = ecs_get(world, fp, Position);
        top = p->y > top ? p->y : top;
    }

    test_assert(top > 1.75f);
    test_assert(top < 1.9f);
    test_flt(ecs_get(world, fp, Position)->y, 1.7f);
    test_bool(ecs_get(world, fp, FirstPersonController)->grounded, true);

    ecs_fini(world);
}

void Collision_round_shapes(void) {
    // controllers/collision
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t sphere = ecs_new(world);
    ecs_set(world, sphere, Position, { 0, 1, -4 });
    ecs_set(world, sphere, Sphere, { .segments = 24, .radius = 1 });
    ecs_entity_t cylinder = ecs_new(world);
    ecs_set(world, cylinder, Position, { 10, 1, -4 });
    ecs_set(world, cylinder, Cylinder, { .segments = 24, .radius = 1, .length = 2 });
    ecs_entity_t a = ecs_new(world);
    ecs_add(world, a, FirstPersonController);
    ecs_entity_t b = ecs_new(world);
    ecs_set(world, b, Position, { 10, 0, 0 });
    ecs_add(world, b, FirstPersonController);
    ecs_progress(world, 0.1f);

    box_input_key(world, KeyW, true);
    for (int32_t i = 0; i < 10; i ++) {
        ecs_progress(world, 0.1f);
    }

    const Position *p = ecs_get(world, a, Position);
    test_assert(fabs(p->z + 2.7f) < 0.03f);
    test_assert(fabs(p->x) < 0.01f);
    p = ecs_get(world, b, Position);
    test_assert(fabs(p->z + 2.7f) < 0.03f);
    test_assert(fabs(p->x - 10) < 0.01f);

    ecs_fini(world);
}

void Collision_round_shapes_slide_around(void) {
    // controllers/collision
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t sphere = ecs_new(world);
    ecs_set(world, sphere, Position, { 0, 1, -4 });
    ecs_set(world, sphere, Sphere, { .segments = 24, .radius = 1 });
    ecs_entity_t cylinder = ecs_new(world);
    ecs_set(world, cylinder, Position, { 10, 1, -4 });
    ecs_set(world, cylinder, Cylinder, { .segments = 24, .radius = 1, .length = 2 });
    ecs_entity_t a = ecs_new(world);
    ecs_set(world, a, Position, { 0.9f, 0, 0 });
    ecs_add(world, a, FirstPersonController);
    ecs_entity_t b = ecs_new(world);
    ecs_set(world, b, Position, { 10.9f, 0, 0 });
    ecs_add(world, b, FirstPersonController);
    ecs_progress(world, 0.1f);

    box_input_key(world, KeyW, true);
    for (int32_t i = 0; i < 30; i ++) {
        ecs_progress(world, 0.1f);
    }

    test_assert(ecs_get(world, a, Position)->z < -6);
    test_assert(ecs_get(world, b, Position)->z < -6);

    ecs_fini(world);
}

void Collision_scene_scoping(void) {
    // controllers/collision
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t scene = ecs_new(world);
    ecs_set(world, scene, Scene, {0});
    ecs_entity_t wall = ecs_new_w_pair(world, EcsChildOf, scene);
    ecs_set(world, wall, Position, { 0, 1, -3 });
    ecs_set(world, wall, Box, { 40, 2, 0.4f });
    ecs_entity_t outside = ecs_new(world);
    ecs_add(world, outside, FirstPersonController);
    ecs_entity_t inside = ecs_new_w_pair(world, EcsChildOf, scene);
    ecs_set(world, inside, Position, { 5, 0, 0 });
    ecs_add(world, inside, FirstPersonController);
    ecs_progress(world, 0.1f);

    box_input_key(world, KeyW, true);
    for (int32_t i = 0; i < 20; i ++) {
        ecs_progress(world, 0.1f);
    }

    test_assert(ecs_get(world, outside, Position)->z < -7.9f);
    test_assert(ecs_get(world, inside, Position)->z > -2.52f);

    ecs_fini(world);
}

void Collision_own_shape_ignored(void) {
    // controllers/collision
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t fp = ecs_new(world);
    ecs_set(world, fp, Box, { 0.6f, 1.8f, 0.6f });
    ecs_add(world, fp, FirstPersonController);
    ecs_entity_t hand = ecs_new_w_pair(world, EcsChildOf, fp);
    ecs_set(world, hand, Position, { 0, 0, -0.5f });
    ecs_set(world, hand, Box, { 0.2f, 0.2f, 0.4f });
    ecs_progress(world, 0.1f);

    box_input_key_press(world, KeyW, 5);
    for (int32_t i = 0; i < 8; i ++) {
        ecs_progress(world, 0.1f);
    }

    const Position *p = ecs_get(world, fp, Position);
    test_assert(fabs(p->z + 2) < 0.001f);
    test_flt(p->y, 1.7f);

    ecs_fini(world);
}

void Collision_ground_below_plane(void) {
    // controllers/collision
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t floor = ecs_new(world);
    ecs_set(world, floor, Position, { 0, -3, 0 });
    ecs_set(world, floor, Box, { 4, 2, 4 });
    ecs_entity_t fp = ecs_new(world);
    ecs_add(world, fp, FirstPersonController);
    ecs_entity_t other = ecs_new(world);
    ecs_set(world, other, Position, { 10, 0, 0 });
    ecs_add(world, other, FirstPersonController);

    for (int32_t i = 0; i < 20; i ++) {
        ecs_progress(world, 0.1f);
    }

    test_assert(fabs(ecs_get(world, fp, Position)->y + 0.3f) < 0.001f);
    test_bool(ecs_get(world, fp, FirstPersonController)->grounded, true);
    test_flt(ecs_get(world, other, Position)->y, 1.7f);
    test_bool(ecs_get(world, other, FirstPersonController)->grounded, true);

    ecs_fini(world);
}

void Collision_camera_collide(void) {
    // controllers/collision
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t wall = ecs_new(world);
    ecs_set(world, wall, Position, { 0, 1, -3 });
    ecs_set(world, wall, Box, { 40, 2, 0.4f });
    ecs_entity_t cam = ecs_new(world);
    ecs_set(world, cam, Position, { 0, 1, 0 });
    ecs_add(world, cam, CameraController);
    ecs_get_mut(world, cam, CameraController)->collide = true;
    ecs_entity_t ghost = ecs_new(world);
    ecs_set(world, ghost, Position, { 5, 1, 0 });
    ecs_add(world, ghost, CameraController);
    ecs_progress(world, 0.1f);

    box_input_key(world, KeyW, true);
    for (int32_t i = 0; i < 10; i ++) {
        ecs_progress(world, 0.1f);
    }

    const Position *p = ecs_get(world, cam, Position);
    test_assert(p->z > -2.57f);
    test_assert(p->z < -2.5f);
    test_assert(fabsf(p->y - 1) < 0.001f);
    test_assert(fabsf(ecs_get(world, cam, CameraController)->velocity[2]) < 0.01f);
    float z = 0, v = 0;
    for (int32_t i = 0; i < 10; i ++) {
        v += (40 - v) * (1.0f - expf(-0.6f));
        z -= v * 0.1f;
    }

    test_assert(fabs(ecs_get(world, ghost, Position)->z - z) < 0.001f);

    ecs_fini(world);
}

void Collision_camera_radius(void) {
    // controllers/collision
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t wall = ecs_new(world);
    ecs_set(world, wall, Position, { 0, 1, -3 });
    ecs_set(world, wall, Box, { 40, 2, 0.4f });
    ecs_entity_t cam = ecs_new(world);
    ecs_set(world, cam, Position, { 0, 1, 0 });
    ecs_add(world, cam, CameraController);
    ecs_get_mut(world, cam, CameraController)->collide = true;
    ecs_get_mut(world, cam, CameraController)->radius = 1;
    ecs_progress(world, 0.1f);

    box_input_key(world, KeyW, true);
    for (int32_t i = 0; i < 10; i ++) {
        ecs_progress(world, 0.1f);
    }

    const Position *p = ecs_get(world, cam, Position);
    test_assert(p->z > -1.82f);
    test_assert(p->z < -1.75f);

    ecs_fini(world);
}

void Collision_script_settings(void) {
    // controllers/collision
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t s = ecs_script(world, {
        .code =
            "using box.controllers\n"
            "using box.transform\n"
            "using box.geometry\n"
            "wall {\n"
            "  Position: {0, 1, -3}\n"
            "  Box: {40, 2, 0.4}\n"
            "}\n"
            "player {\n"
            "  FirstPersonController: {radius: 0.5, step: 0.4}\n"
            "}\n"
            "cam {\n"
            "  Position: {5, 1, 0}\n"
            "  CameraController: {collide: true, radius: 0.5}\n"
            "}\n"
    });
    test_assert(s != 0);
    ecs_entity_t fp = ecs_lookup(world, "player");
    ecs_entity_t cam = ecs_lookup(world, "cam");
    const FirstPersonController *c = ecs_get(world, fp, FirstPersonController);
    test_flt(c->radius, 0.5f);
    test_flt(c->step, 0.4f);
    test_bool(ecs_get(world, cam, CameraController)->collide, true);
    ecs_progress(world, 0.1f);

    box_input_key(world, KeyW, true);
    for (int32_t i = 0; i < 20; i ++) {
        ecs_progress(world, 0.1f);
    }

    test_assert(fabs(ecs_get(world, fp, Position)->z + 2.3f) < 0.02f);
    test_assert(fabs(ecs_get(world, cam, Position)->z + 2.3f) < 0.02f);

    ecs_fini(world);
}

void Collision_camera_thin_wall_boost(void) {
    // controller_fixes/tunneling
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t wall = ecs_new(world);
    ecs_set(world, wall, Position, { 0, 1, -20 });
    ecs_set(world, wall, Box, { 40, 40, 0.05f });
    ecs_entity_t cam = ecs_new(world);
    ecs_set(world, cam, Position, { 0, 1, 0 });
    ecs_add(world, cam, CameraController);
    ecs_get_mut(world, cam, CameraController)->collide = true;
    ecs_progress(world, 0.1f);

    box_input_key(world, KeyW, true);
    box_input_key(world, KeyShiftLeft, true);
    for (int32_t i = 0; i < 6; i ++) {
        ecs_progress(world, 0.5f);
        test_assert(ecs_get(world, cam, Position)->z > -19.73f);
    }

    const Position *p = ecs_get(world, cam, Position);
    test_assert(p->z < -19.7f);
    test_assert(fabsf(p->x) < 0.001f);
    test_assert(fabsf(p->y - 1) < 0.001f);
    test_assert(fabsf(ecs_get(world, cam, CameraController)->velocity[2]) < 0.01f);

    ecs_fini(world);
}

void Collision_first_person_thin_wall_boost(void) {
    // controller_fixes/tunneling
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t wall = ecs_new(world);
    ecs_set(world, wall, Position, { 0, 1, -20 });
    ecs_set(world, wall, Box, { 40, 40, 0.05f });
    ecs_entity_t fp = ecs_new(world);
    ecs_add(world, fp, FirstPersonController);
    ecs_get_mut(world, fp, FirstPersonController)->fly_speed = 100;
    ecs_progress(world, 0.1f);

    box_input_key(world, KeyF, true);
    ecs_progress(world, 0.1f);
    test_bool(ecs_get(world, fp, FirstPersonController)->flying, true);
    box_input_key(world, KeyF, false);
    box_input_key(world, KeyW, true);
    box_input_key(world, KeyShiftLeft, true);
    for (int32_t i = 0; i < 6; i ++) {
        ecs_progress(world, 0.5f);
        test_assert(ecs_get(world, fp, Position)->z > -19.68f);
    }

    const Position *p = ecs_get(world, fp, Position);
    test_assert(p->z < -19.65f);
    test_assert(fabs(p->x) < 0.001f);
    test_assert(fabsf(ecs_get(world, fp, FirstPersonController)->velocity[2]) < 0.01f);

    ecs_fini(world);
}

void Collision_first_person_thin_wall_walk(void) {
    // controller_fixes/tunneling
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t wall = ecs_new(world);
    ecs_set(world, wall, Position, { 0, 1, -3 });
    ecs_set(world, wall, Box, { 40, 2, 0.05f });
    ecs_entity_t fp = ecs_new(world);
    ecs_add(world, fp, FirstPersonController);
    ecs_get_mut(world, fp, FirstPersonController)->speed = 100;
    ecs_progress(world, 0.1f);

    box_input_key(world, KeyW, true);
    for (int32_t i = 0; i < 6; i ++) {
        ecs_progress(world, 0.5f);
        test_assert(ecs_get(world, fp, Position)->z > -2.68f);
    }

    const Position *p = ecs_get(world, fp, Position);
    test_assert(p->z < -2.65f);
    test_flt(p->y, 1.7f);
    test_bool(ecs_get(world, fp, FirstPersonController)->grounded, true);

    ecs_fini(world);
}

void Collision_steep_slope_blocks_walk(void) {
    // controller_fixes/steep_slopes
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    float a = 60 * (float)GLM_PI / 180, s = sinf(a), c = cosf(a);
    ecs_entity_t slope = ecs_new(world);
    ecs_set(world, slope, Position, { 0, -0.5f * c + 5 * s, -2 - 0.5f * s - 5 * c });
    ecs_set(world, slope, Rotation, { a, 0, 0 });
    ecs_set(world, slope, Box, { 10, 1, 10 });
    ecs_entity_t fp = ecs_new(world);
    ecs_add(world, fp, FirstPersonController);
    ecs_progress(world, 0.1f);

    const WorldTransform *t = ecs_get(world, slope, WorldTransform);
    test_assert(fabsf(t->basis[1][1] - c) < 0.001f);
    test_assert(fabsf(t->basis[1][2] - s) < 0.001f);
    box_input_key(world, KeyW, true);
    for (int32_t i = 0; i < 180; i ++) {
        ecs_progress(world, 1.0f / 60.0f);
        test_assert(ecs_get(world, fp, Position)->y < 1.75f);
    }

    const Position *p = ecs_get(world, fp, Position);
    test_assert(p->z > -2.1f);
    test_assert(p->z < -1.5f);

    ecs_fini(world);
}

void Collision_steep_slope_blocks_jump(void) {
    // controller_fixes/steep_slopes
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    float a = 60 * (float)GLM_PI / 180, s = sinf(a), c = cosf(a);
    ecs_entity_t slope = ecs_new(world);
    ecs_set(world, slope, Position, { 0, -0.5f * c + 5 * s, -2 - 0.5f * s - 5 * c });
    ecs_set(world, slope, Rotation, { a, 0, 0 });
    ecs_set(world, slope, Box, { 10, 1, 10 });
    ecs_entity_t fp = ecs_new(world);
    ecs_add(world, fp, FirstPersonController);
    ecs_progress(world, 0.1f);

    box_input_key(world, KeyW, true);
    float top = 0;
    for (int32_t i = 0; i < 300; i ++) {
        box_input_key(world, KeySpace, (i % 2) == 0);
        ecs_progress(world, 1.0f / 60.0f);
        float y = ecs_get(world, fp, Position)->y;
        top = y > top ? y : top;
    }

    test_assert(top > 2.0f);
    test_assert(top < 1.7f + 0.75f);
    box_input_key(world, KeyW, false);
    box_input_key(world, KeySpace, false);
    for (int32_t i = 0; i < 120; i ++) {
        ecs_progress(world, 1.0f / 60.0f);
    }

    const Position *p = ecs_get(world, fp, Position);
    test_assert(fabsf(p->y - 1.7f) < 0.001f);
    test_assert(p->z > -2.1f);
    test_bool(ecs_get(world, fp, FirstPersonController)->grounded, true);

    ecs_fini(world);
}

void Collision_steep_slope_climb(void) {
    // controllers/collision
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    float a = 60 * (float)GLM_PI / 180, s = sinf(a), c = cosf(a);
    ecs_entity_t slope = ecs_new(world);
    ecs_set(world, slope, Position, { 0, -0.5f * c + 5 * s, -2 - 0.5f * s - 5 * c });
    ecs_set(world, slope, Rotation, { a, 0, 0 });
    ecs_set(world, slope, Box, { 10, 1, 10 });
    ecs_entity_t fp = ecs_new(world);
    ecs_add(world, fp, FirstPersonController);
    ecs_get_mut(world, fp, FirstPersonController)->climb = 3;
    ecs_progress(world, 0.1f);

    box_input_key(world, KeyW, true);
    float top = 0;
    int32_t climbed = 0;
    for (int32_t i = 0; i < 300; i ++) {
        box_input_key(world, KeySpace, (i % 2) == 0);
        ecs_progress(world, 1.0f / 60.0f);
        float y = ecs_get(world, fp, Position)->y;
        int32_t n = ecs_get(world, fp, FirstPersonController)->climbed;
        top = y > top ? y : top;
        climbed = n > climbed ? n : climbed;
    }

    test_int(climbed, 3);
    test_assert(top > 1.7f + 1.75f);
    test_assert(top < 1.7f + 4 * 0.7f + 0.05f);

    box_input_key(world, KeyW, false);
    box_input_key(world, KeySpace, false);
    for (int32_t i = 0; i < 240; i ++) {
        ecs_progress(world, 1.0f / 60.0f);
    }

    const FirstPersonController *fpc = ecs_get(world, fp, FirstPersonController);
    test_assert(fabsf(ecs_get(world, fp, Position)->y - 1.7f) < 0.001f);
    test_bool(fpc->grounded, true);
    test_int(fpc->climbed, 0);
    test_bool(fpc->climbable, false);

    ecs_fini(world);
}

void Collision_climb_slope_limit(void) {
    // controllers/collision
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    float a = 60 * (float)GLM_PI / 180, s = sinf(a), c = cosf(a);
    ecs_entity_t slope = ecs_new(world);
    ecs_set(world, slope, Position, { 0, -0.5f * c + 5 * s, -2 - 0.5f * s - 5 * c });
    ecs_set(world, slope, Rotation, { a, 0, 0 });
    ecs_set(world, slope, Box, { 10, 1, 10 });
    ecs_entity_t fp = ecs_new(world);
    ecs_add(world, fp, FirstPersonController);
    ecs_get_mut(world, fp, FirstPersonController)->climb = 5;
    ecs_get_mut(world, fp, FirstPersonController)->climb_slope = 50 * (float)GLM_PI / 180;
    ecs_progress(world, 0.1f);

    box_input_key(world, KeyW, true);
    float top = 0;
    for (int32_t i = 0; i < 300; i ++) {
        box_input_key(world, KeySpace, (i % 2) == 0);
        ecs_progress(world, 1.0f / 60.0f);
        float y = ecs_get(world, fp, Position)->y;
        top = y > top ? y : top;
    }

    test_assert(top > 2.0f);
    test_assert(top < 1.7f + 0.75f);
    test_int(ecs_get(world, fp, FirstPersonController)->climbed, 0);

    ecs_fini(world);
}

void Collision_climb_vertical_wall_blocks(void) {
    // controllers/collision
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t wall = ecs_new(world);
    ecs_set(world, wall, Position, { 0, 3, -3 });
    ecs_set(world, wall, Box, { 4, 6, 0.4f });
    ecs_entity_t fp = ecs_new(world);
    ecs_add(world, fp, FirstPersonController);
    ecs_get_mut(world, fp, FirstPersonController)->climb = 5;
    ecs_progress(world, 0.1f);

    box_input_key(world, KeyW, true);
    float top = 0;
    for (int32_t i = 0; i < 300; i ++) {
        box_input_key(world, KeySpace, (i % 2) == 0);
        ecs_progress(world, 1.0f / 60.0f);
        float y = ecs_get(world, fp, Position)->y;
        top = y > top ? y : top;
    }

    test_assert(top > 2.0f);
    test_assert(top < 1.7f + 0.75f);
    test_int(ecs_get(world, fp, FirstPersonController)->climbed, 0);
    test_assert(ecs_get(world, fp, Position)->z > -2.81f);

    ecs_fini(world);
}

void Collision_walkable_slope_climbs(void) {
    // controller_fixes/steep_slopes
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    float a = 40 * (float)GLM_PI / 180, s = sinf(a), c = cosf(a);
    ecs_entity_t slope = ecs_new(world);
    ecs_set(world, slope, Position, { 0, -0.5f * c + 5 * s, -2 - 0.5f * s - 5 * c });
    ecs_set(world, slope, Rotation, { a, 0, 0 });
    ecs_set(world, slope, Box, { 10, 1, 10 });
    ecs_entity_t fp = ecs_new(world);
    ecs_add(world, fp, FirstPersonController);
    ecs_progress(world, 0.1f);

    box_input_key(world, KeyW, true);
    for (int32_t i = 0; i < 120; i ++) {
        ecs_progress(world, 1.0f / 60.0f);
    }

    const Position *p = ecs_get(world, fp, Position);
    float feet = p->y - 1.7f;
    float surface = (-2 - p->z) * s / c;
    test_assert(p->z < -6);
    test_assert(feet > 3);
    test_assert(fabsf(feet - surface) < 0.3f / c);
    test_bool(ecs_get(world, fp, FirstPersonController)->grounded, true);

    ecs_fini(world);
}

void Collision_stairs_climb(void) {
    // controller_fixes/steep_slopes
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    for (int32_t i = 0; i < 4; i ++) {
        float h = 0.25f * (float)(i + 1);
        ecs_entity_t stair = ecs_new(world);
        ecs_set(world, stair, Position, { 0, h * 0.5f, -2 - 0.5f * (float)i - 5 });
        ecs_set(world, stair, Box, { 2, h, 10 });
    }

    ecs_entity_t fp = ecs_new(world);
    ecs_add(world, fp, FirstPersonController);
    ecs_progress(world, 0.1f);

    box_input_key(world, KeyW, true);
    for (int32_t i = 0; i < 90; i ++) {
        ecs_progress(world, 1.0f / 60.0f);
    }

    const Position *p = ecs_get(world, fp, Position);
    test_assert(p->z < -5);
    test_assert(fabs(p->y - 2.7f) < 0.001f);
    test_bool(ecs_get(world, fp, FirstPersonController)->grounded, true);

    ecs_fini(world);
}

void Collision_camera_rotated_thin_wall(void) {
    // controller_fixes/tunneling
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t wall = ecs_new(world);
    ecs_set(world, wall, Position, { 0, 1, -20 });
    ecs_set(world, wall, Rotation, { 0, 0.6f, 0 });
    ecs_set(world, wall, Box, { 2000, 40, 0.05f });
    ecs_entity_t cam = ecs_new(world);
    ecs_set(world, cam, Position, { 0, 1, 0 });
    ecs_add(world, cam, CameraController);
    ecs_get_mut(world, cam, CameraController)->collide = true;
    ecs_progress(world, 0.1f);

    const WorldTransform *t = ecs_get(world, wall, WorldTransform);
    float nx = t->basis[2][0], nz = t->basis[2][2];
    test_assert(fabsf(nx) > 0.5f);
    test_assert(nz > 0);
    box_input_key(world, KeyW, true);
    box_input_key(world, KeyShiftLeft, true);
    for (int32_t i = 0; i < 6; i ++) {
        ecs_progress(world, 0.5f);
        const Position *p = ecs_get(world, cam, Position);
        test_assert(p->x * nx + (p->z + 20) * nz > 0.27f);
    }

    const Position *p = ecs_get(world, cam, Position);
    test_assert(p->x * nx + (p->z + 20) * nz < 0.3f);
    test_assert(fabs(p->x) > 20);
    test_assert(fabsf(p->y - 1) < 0.001f);

    ecs_fini(world);
}

void Collision_first_person_rotated_thin_wall(void) {
    // controller_fixes/tunneling
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t wall = ecs_new(world);
    ecs_set(world, wall, Position, { 0, 1, -10 });
    ecs_set(world, wall, Rotation, { 0, 0.6f, 0 });
    ecs_set(world, wall, Box, { 2000, 2, 0.05f });
    ecs_entity_t fp = ecs_new(world);
    ecs_add(world, fp, FirstPersonController);
    ecs_get_mut(world, fp, FirstPersonController)->speed = 100;
    ecs_progress(world, 0.1f);

    const WorldTransform *t = ecs_get(world, wall, WorldTransform);
    float nx = t->basis[2][0], nz = t->basis[2][2];
    box_input_key(world, KeyW, true);
    for (int32_t i = 0; i < 6; i ++) {
        ecs_progress(world, 0.5f);
        const Position *p = ecs_get(world, fp, Position);
        test_assert(p->x * nx + (p->z + 10) * nz > 0.32f);
    }

    const Position *p = ecs_get(world, fp, Position);
    test_assert(p->x * nx + (p->z + 10) * nz < 0.35f);
    test_assert(fabsf(p->x) > 20);
    test_flt(p->y, 1.7f);
    test_bool(ecs_get(world, fp, FirstPersonController)->grounded, true);

    ecs_fini(world);
}

void Collision_step_up_long_frame(void) {
    // controller_fixes/tunneling
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t step = ecs_new(world);
    ecs_set(world, step, Position, { 0, 0.1f, -13 });
    ecs_set(world, step, Box, { 4, 0.2f, 20 });
    ecs_entity_t fp = ecs_new(world);
    ecs_add(world, fp, FirstPersonController);
    ecs_progress(world, 0.1f);

    box_input_key(world, KeyW, true);
    for (int32_t i = 0; i < 4; i ++) {
        ecs_progress(world, 0.5f);
        test_assert(ecs_get(world, fp, Position)->y > 1.69f);
    }

    const Position *p = ecs_get(world, fp, Position);
    test_assert(p->z < -5);
    test_assert(fabs(p->y - 1.9f) < 0.001f);
    test_bool(ecs_get(world, fp, FirstPersonController)->grounded, true);

    ecs_fini(world);
}

void Collision_camera_huge_speed(void) {
    // controller_fixes/tunneling
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t wall = ecs_new(world);
    ecs_set(world, wall, Position, { 0, 1, -20 });
    ecs_set(world, wall, Box, { 40, 40, 0.05f });
    ecs_entity_t cam = ecs_new(world);
    ecs_set(world, cam, Position, { 0, 1, 0 });
    ecs_add(world, cam, CameraController);
    CameraController *cc = ecs_get_mut(world, cam, CameraController);
    cc->collide = true;
    cc->speed = 1e12f;
    cc->acceleration = 1e9f;
    ecs_progress(world, 0.1f);

    box_input_key(world, KeyW, true);
    ecs_progress(world, 0.5f);
    const Position *p = ecs_get(world, cam, Position);
    test_assert(p->z > -19.73f);
    test_assert(p->z < -19.7f);

    ecs_fini(world);
}

void Collision_camera_infinite_velocity(void) {
    // controller_fixes/tunneling
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t wall = ecs_new(world);
    ecs_set(world, wall, Position, { 0, 1, -20 });
    ecs_set(world, wall, Box, { 40, 40, 0.05f });
    ecs_entity_t cam = ecs_new(world);
    ecs_set(world, cam, Position, { 0, 1, 0 });
    ecs_add(world, cam, CameraController);
    CameraController *cc = ecs_get_mut(world, cam, CameraController);
    cc->collide = true;
    cc->speed = INFINITY;
    cc->acceleration = 1e9f;
    ecs_progress(world, 0.1f);

    box_input_key(world, KeyW, true);
    ecs_progress(world, 0.5f);
    const Position *p = ecs_get(world, cam, Position);
    test_flt(p->x, 0);
    test_flt(p->y, 1);
    test_flt(p->z, 0);

    ecs_fini(world);
}

void Collision_steep_crease_holds(void) {
    // controller_fixes/steep_slopes
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    float a = 60 * (float)GLM_PI / 180, s = sinf(a), c = cosf(a);
    ecs_entity_t left = ecs_new(world);
    ecs_set(world, left, Position, { 0, 3 - 0.5f * c + 5 * s, -2 - 0.5f * s - 5 * c });
    ecs_set(world, left, Rotation, { a, 0, 0 });
    ecs_set(world, left, Box, { 10, 1, 10 });
    ecs_entity_t right = ecs_new(world);
    ecs_set(world, right, Position, { 0, 3 - 0.5f * c + 5 * s, -2 + 0.5f * s + 5 * c });
    ecs_set(world, right, Rotation, { -a, 0, 0 });
    ecs_set(world, right, Box, { 10, 1, 10 });
    ecs_entity_t fp = ecs_new(world);
    ecs_set(world, fp, Position, { 0, 6, -2 });
    ecs_add(world, fp, FirstPersonController);

    for (int32_t i = 0; i < 120; i ++) {
        ecs_progress(world, 1.0f / 60.0f);
        test_assert(ecs_get(world, fp, Position)->y > 4.95f);
    }

    const Position *p = ecs_get(world, fp, Position);
    test_assert(fabs(p->y - (3 + 0.3f / c - 0.3f + 1.7f)) < 0.01f);
    test_assert(fabs(p->z + 2) < 0.01f);
    test_bool(ecs_get(world, fp, FirstPersonController)->grounded, true);
    test_assert(fabsf(ecs_get(world, fp, FirstPersonController)->velocity[1]) < 0.001f);

    ecs_fini(world);
}

void Collision_steep_slope_wall_crease_holds(void) {
    // controller_fixes/steep_slopes
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    float a = 60 * (float)GLM_PI / 180, s = sinf(a), c = cosf(a);
    ecs_entity_t slope = ecs_new(world);
    ecs_set(world, slope, Position, { 0, 3 - 0.5f * c + 5 * s, -2 - 0.5f * s - 5 * c });
    ecs_set(world, slope, Rotation, { a, 0, 0 });
    ecs_set(world, slope, Box, { 10, 1, 10 });
    ecs_entity_t wall = ecs_new(world);
    ecs_set(world, wall, Position, { 0, 4, -1.5f });
    ecs_set(world, wall, Box, { 10, 8, 1 });
    ecs_entity_t fp = ecs_new(world);
    ecs_set(world, fp, Position, { 0, 7, -2.4f });
    ecs_add(world, fp, FirstPersonController);

    for (int32_t i = 0; i < 120; i ++) {
        ecs_progress(world, 1.0f / 60.0f);
        test_assert(ecs_get(world, fp, Position)->y > 5.4f);
    }

    const Position *p = ecs_get(world, fp, Position);
    test_assert(p->y < 5.6f);
    test_assert(fabsf(p->z + 2.3f) < 0.01f);
    test_bool(ecs_get(world, fp, FirstPersonController)->grounded, true);
    test_assert(fabsf(ecs_get(world, fp, FirstPersonController)->velocity[1]) < 0.001f);

    ecs_fini(world);
}

void Collision_steep_slope_tilted_wall_crease_holds(void) {
    // controller_fixes/steep_slopes
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    float a = 60 * (float)GLM_PI / 180, s = sinf(a), c = cosf(a);
    ecs_entity_t slope = ecs_new(world);
    ecs_set(world, slope, Position, { 0, 3 - 0.5f * c + 5 * s, -2 - 0.5f * s - 5 * c });
    ecs_set(world, slope, Rotation, { a, 0, 0 });
    ecs_set(world, slope, Box, { 10, 1, 10 });
    ecs_entity_t wall = ecs_new(world);
    ecs_set(world, wall, Position, { 0, 4, -1.5f });
    ecs_set(world, wall, Rotation, { 1e-6f, 0, 0 });
    ecs_set(world, wall, Box, { 10, 8, 1 });
    ecs_entity_t fp = ecs_new(world);
    ecs_set(world, fp, Position, { 0, 7, -2.4f });
    ecs_add(world, fp, FirstPersonController);

    for (int32_t i = 0; i < 120; i ++) {
        ecs_progress(world, 1.0f / 60.0f);
        test_assert(ecs_get(world, fp, Position)->y > 5.3f);
        test_assert(ecs_get(world, fp, Position)->y < 7.1f);
    }

    const Position *p = ecs_get(world, fp, Position);
    test_assert(p->y < 5.6f);
    test_assert(fabsf(p->z + 2.3f) < 0.01f);
    test_bool(ecs_get(world, fp, FirstPersonController)->grounded, true);

    ecs_fini(world);
}

void Collision_steep_crease_walk_along(void) {
    // controller_fixes/steep_slopes
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    float a = 60 * (float)GLM_PI / 180, s = sinf(a), c = cosf(a);
    ecs_entity_t left = ecs_new(world);
    ecs_set(world, left, Position, { 0, 3 - 0.5f * c + 5 * s, -2 - 0.5f * s - 5 * c });
    ecs_set(world, left, Rotation, { a, 0, 0 });
    ecs_set(world, left, Box, { 20, 1, 10 });
    ecs_entity_t right = ecs_new(world);
    ecs_set(world, right, Position, { 0, 3 - 0.5f * c + 5 * s, -2 + 0.5f * s + 5 * c });
    ecs_set(world, right, Rotation, { -a, 0, 0 });
    ecs_set(world, right, Box, { 20, 1, 10 });
    ecs_entity_t fp = ecs_new(world);
    ecs_set(world, fp, Position, { 0, 6, -2 });
    ecs_add(world, fp, FirstPersonController);
    for (int32_t i = 0; i < 60; i ++) {
        ecs_progress(world, 1.0f / 60.0f);
    }

    box_input_key(world, KeyD, true);
    box_input_key(world, KeyW, true);
    for (int32_t i = 0; i < 60; i ++) {
        ecs_progress(world, 1.0f / 60.0f);
        test_assert(ecs_get(world, fp, Position)->y > 4.95f);
        test_assert(ecs_get(world, fp, Position)->y < 5.3f);
    }

    const Position *p = ecs_get(world, fp, Position);
    test_assert(p->x > 2);
    test_assert(fabs(p->z + 2) < 0.3f);
    test_bool(ecs_get(world, fp, FirstPersonController)->grounded, true);

    ecs_fini(world);
}

void Collision_ball_through_axis(void) {
    // controller_fixes/narrow_phase
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    float dt = 1.0f / 60.0f;
    ecs_entity_t ball = ecs_new(world);
    ecs_set(world, ball, Position, { 0, 50, 0 });
    ecs_set(world, ball, Sphere, { .segments = 24, .radius = 0.4f });
    ecs_entity_t fp = ecs_new(world);
    ecs_add(world, fp, FirstPersonController);
    ecs_progress(world, dt);

    box_input_key(world, KeyW, true);
    for (int32_t i = 0; i < 30; i ++) {
        ecs_progress(world, dt);
    }

    float z = ecs_get(world, fp, Position)->z - 4 * dt - 4 * dt;
    ecs_set(world, ball, Position, { 0, 1, z });
    ecs_progress(world, dt);
    for (int32_t i = 0; i < 30; i ++) {
        ecs_progress(world, dt);
        const Position *p = ecs_get(world, fp, Position);
        test_assert(fabs(p->y - 1.7f) < 0.001f);
        test_assert(p->z > z + 0.69f);
        test_assert(fabs(p->x) < 0.001f);
    }

    test_bool(ecs_get(world, fp, FirstPersonController)->grounded, true);

    ecs_fini(world);
}

void Collision_walk_into_balls(void) {
    // controller_fixes/narrow_phase
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    float radius[] = { 0.4f, 0.6f, 1.0f, 0.4f };
    float y[] = { 0.4f, 0.6f, 1.0f, 1.2f };
    ecs_entity_t fp[4];
    for (int32_t i = 0; i < 4; i ++) {
        ecs_entity_t ball = ecs_new(world);
        ecs_set(world, ball, Position, { 10.0f * (float)i, y[i], -3 });
        ecs_set(world, ball, Sphere, { .segments = 24, .radius = radius[i] });
        fp[i] = ecs_new(world);
        ecs_set(world, fp[i], Position, { 10.0f * (float)i, 1.7f, 0 });
        ecs_add(world, fp[i], FirstPersonController);
    }

    ecs_progress(world, 1.0f / 60.0f);
    box_input_key(world, KeyW, true);
    for (int32_t f = 0; f < 120; f ++) {
        ecs_progress(world, 1.0f / 60.0f);
        for (int32_t i = 0; i < 4; i ++) {
            test_assert(fabs(ecs_get(world, fp[i], Position)->y - 1.7f) < 0.001f);
        }
    }

    for (int32_t i = 0; i < 4; i ++) {
        const Position *p = ecs_get(world, fp[i], Position);
        float dy = y[i] < 0.3f ? 0.3f - y[i] : (y[i] > 1.55f ? y[i] - 1.55f : 0);
        float reach = radius[i] + 0.3f;
        float dz = p->z + 3;
        test_assert(fabsf(sqrtf(dz * dz + dy * dy) - reach) < 0.02f);
        test_assert(fabsf(p->x - 10.0f * (float)i) < 0.001f);
    }

    ecs_fini(world);
}

void Collision_ground_beside_round_shapes(void) {
    // controller_fixes/narrow_phase
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t pillar = ecs_new(world);
    ecs_set(world, pillar, Position, { 0, 2, 0 });
    ecs_set(world, pillar, Cylinder, { .segments = 24, .radius = 2, .length = 4 });
    ecs_entity_t a = ecs_new(world);
    ecs_set(world, a, Position, { 1.75f, 1.7f, 1.75f });
    ecs_add(world, a, FirstPersonController);
    ecs_entity_t log = ecs_new(world);
    ecs_set(world, log, Position, { 20, 2, 0 });
    ecs_set(world, log, Rotation, { 0, 0, (float)GLM_PI_2 });
    ecs_set(world, log, Capsule, { .segments = 24, .radius = 2, .length = 2 });
    ecs_entity_t b = ecs_new(world);
    ecs_set(world, b, Position, { 22.75f, 1.7f, 1.75f });
    ecs_add(world, b, FirstPersonController);

    for (int32_t i = 0; i < 60; i ++) {
        ecs_progress(world, 1.0f / 60.0f);
        test_assert(fabs(ecs_get(world, a, Position)->y - 1.7f) < 0.001f);
        test_assert(fabs(ecs_get(world, b, Position)->y - 1.7f) < 0.001f);
    }

    test_bool(ecs_get(world, a, FirstPersonController)->grounded, true);
    test_bool(ecs_get(world, b, FirstPersonController)->grounded, true);

    ecs_fini(world);
}

void Collision_step_over_log(void) {
    // controller_fixes/narrow_phase
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t log = ecs_new(world);
    ecs_set(world, log, Position, { 0, 0.14f, -2 });
    ecs_set(world, log, Rotation, { 0, 0, (float)GLM_PI_2 });
    ecs_set(world, log, Capsule, { .segments = 24, .radius = 0.14f, .length = 4 });
    ecs_entity_t fp = ecs_new(world);
    ecs_add(world, fp, FirstPersonController);
    ecs_progress(world, 1.0f / 60.0f);

    box_input_key(world, KeyW, true);
    float top = 0;
    for (int32_t i = 0; i < 90; i ++) {
        ecs_progress(world, 1.0f / 60.0f);
        const Position *p = ecs_get(world, fp, Position);
        float dz = (float)fabs(p->z + 2);
        float feet = (float)(p->y - ecs_get(world, fp, FirstPersonController)->height);
        test_assert(feet > -0.001f);
        if (dz < 0.1f) {
            float surface = 0.14f + sqrtf(0.44f * 0.44f - dz * dz) - 0.3f;
            test_assert(fabsf(feet - surface) < 0.01f);
        }

        top = feet > top ? feet : top;
    }

    const Position *p = ecs_get(world, fp, Position);
    test_assert(top > 0.27f);
    test_assert(top < 0.29f);
    test_assert(p->z < -4);
    test_flt(p->y, 1.7f);
    test_bool(ecs_get(world, fp, FirstPersonController)->grounded, true);

    ecs_fini(world);
}

void Collision_sheared_box(void) {
    // controller_fixes/narrow_phase
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t parent = ecs_new(world);
    ecs_set(world, parent, Position, { 0, 0, -3 });
    ecs_set(world, parent, Scale, { 2, 1, 1 });
    ecs_entity_t rhombus = ecs_new_w_pair(world, EcsChildOf, parent);
    ecs_set(world, rhombus, Position, { 0, 1, 0 });
    ecs_set(world, rhombus, Rotation, { 0, (float)GLM_PI_4, 0 });
    ecs_set(world, rhombus, Box, { 1, 2, 1 });
    ecs_entity_t fp = ecs_new(world);
    ecs_set(world, fp, Position, { 0.2f, 1.7f, 0 });
    ecs_add(world, fp, FirstPersonController);
    ecs_progress(world, 1.0f / 60.0f);

    float hx = sqrtf(2), hz = sqrtf(0.5f);
    float corner[4][2] = { { hx, 0 }, { 0, hz }, { -hx, 0 }, { 0, -hz } };
    box_input_key(world, KeyW, true);
    for (int32_t i = 0; i < 150; i ++) {
        ecs_progress(world, 1.0f / 60.0f);
        const Position *p = ecs_get(world, fp, Position);
        float px = p->x, pz = p->z + 3, dist = 1e9f;
        for (int32_t e = 0; e < 4; e ++) {
            float ax = corner[e][0], az = corner[e][1];
            float bx = corner[(e + 1) % 4][0], bz = corner[(e + 1) % 4][1];
            float ex = bx - ax, ez = bz - az;
            float t = ((px - ax) * ex + (pz - az) * ez) / (ex * ex + ez * ez);
            t = t < 0 ? 0 : (t > 1 ? 1 : t);
            float dx = px - ax - ex * t, dz = pz - az - ez * t;
            float d = sqrtf(dx * dx + dz * dz);
            dist = d < dist ? d : dist;
        }

        test_assert(dist > 0.29f);
        test_assert(fabs(p->y - 1.7f) < 0.001f);
    }

    test_assert(ecs_get(world, fp, Position)->z < -5);

    ecs_fini(world);
}

void Collision_fast_move_dense_posts(void) {
    // controller_fixes/substep_colliders
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    for (int32_t i = 0; i < 40; i ++) {
        for (int32_t j = 0; j < 40; j ++) {
            ecs_entity_t post = ecs_new(world);
            ecs_set(world, post, Position, { 1.5f * (float)i - 30, 1, -1.5f * (float)j - 3 });
            ecs_set(world, post, Box, { 0.2f, 40, 0.2f });
        }
    }

    ecs_entity_t cam = ecs_new(world);
    ecs_set(world, cam, Position, { 0.75f, 1, 0 });
    ecs_set(world, cam, Rotation, { 0, 0.3f, 0 });
    ecs_add(world, cam, CameraController);
    ecs_get_mut(world, cam, CameraController)->collide = true;
    ecs_progress(world, 0.1f);

    box_input_key(world, KeyW, true);
    box_input_key(world, KeyShiftLeft, true);
    float travelled = 0;
    for (int32_t f = 0; f < 4; f ++) {
        Position before = *ecs_get(world, cam, Position);
        ecs_progress(world, 0.5f);
        const Position *p = ecs_get(world, cam, Position);
        travelled += fabs(p->x - before.x) + fabs(p->z - before.z);
        for (int32_t i = 0; i < 40; i ++) {
            for (int32_t j = 0; j < 40; j ++) {
                float dx = fabs(p->x - (1.5f * (float)i - 30)) - 0.1f;
                float dz = fabs(p->z + 1.5f * (float)j + 3) - 0.1f;
                dx = dx > 0 ? dx : 0;
                dz = dz > 0 ? dz : 0;
                test_assert(sqrtf(dx * dx + dz * dz) > 0.24f);
            }
        }
    }

    test_assert(travelled > 5);

    ecs_fini(world);
}

void Collision_round_obstacles_block(void) {
    // controller_fixes/narrow_phase
    float radius[] = { 0.19f, 0.22f, 0.25f, 0.28f, 0.31f, 0.34f, 0.4f };
    float fps[] = { 30, 144 };
    for (int32_t f = 0; f < 2; f ++) {
        ecs_world_t *world = ecs_init();
        ECS_IMPORT(world, Box);
        ecs_entity_t fp[14];
        for (int32_t i = 0; i < 14; i ++) {
            float r = radius[i % 7], x = 10.0f * (float)i;
            ecs_entity_t shape = ecs_new(world);
            ecs_set(world, shape, Position, { x, r, -3 });
            if (i < 7) {
                ecs_set(world, shape, Sphere, { .segments = 24, .radius = r });
            } else {
                ecs_set(world, shape, Rotation, { 0, 0, (float)GLM_PI_2 });
                ecs_set(world, shape, Capsule, { .segments = 24, .radius = r, .length = 4 });
            }

            fp[i] = ecs_new(world);
            ecs_set(world, fp[i], Position, { x, 1.7f, 0 });
            ecs_add(world, fp[i], FirstPersonController);
        }

        ecs_progress(world, 1.0f / fps[f]);
        box_input_key(world, KeyW, true);
        for (int32_t n = 0; n < (int32_t)(2 * fps[f]); n ++) {
            ecs_progress(world, 1.0f / fps[f]);
            for (int32_t i = 0; i < 14; i ++) {
                const Position *p = ecs_get(world, fp[i], Position);
                test_assert(p->y < 1.7f + 0.001f);
                test_assert(p->z > -3);
            }
        }

        ecs_fini(world);
    }
}

void Collision_capsule_core_crossing(void) {
    // controller_fixes/narrow_phase
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t fp = ecs_new(world);
    ecs_add(world, fp, FirstPersonController);
    ecs_progress(world, 1.0f / 60.0f);

    ecs_entity_t log = ecs_new(world);
    ecs_set(world, log, Position, { -sinf((float)GLM_PI_4), 1 + cosf((float)GLM_PI_4), 0 });
    ecs_set(world, log, Rotation, { 0, 0, (float)GLM_PI_4 });
    ecs_set(world, log, Capsule, { .segments = 24, .radius = 0.2f, .length = 4 });
    ecs_progress(world, 1.0f / 60.0f);
    for (int32_t i = 0; i < 3; i ++) {
        ecs_progress(world, 1.0f / 60.0f);
        const Position *p = ecs_get(world, fp, Position);
        test_assert(fabs(p->y - 1.7f) < 0.001f);
    }

    const Position *p = ecs_get(world, fp, Position);
    test_assert(fabs(p->z) > 0.49f);
    test_assert(fabs(p->x) < 0.001f);

    ecs_fini(world);
}

void Collision_camera_on_capsule_core(void) {
    // controller_fixes/narrow_phase
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t cam = ecs_new(world);
    ecs_set(world, cam, Position, { 0, 1, 0 });
    ecs_add(world, cam, CameraController);
    CameraController *cc = ecs_get_mut(world, cam, CameraController);
    cc->collide = true;
    cc->speed = 2;
    cc->acceleration = 1e9f;
    ecs_progress(world, 1.0f / 60.0f);

    box_input_key(world, KeyD, true);
    ecs_progress(world, 1.0f / 60.0f);
    ecs_entity_t log = ecs_new(world);
    const Position *p = ecs_get(world, cam, Position);
    ecs_set(world, log, Position, { p->x + 2.0f / 60.0f + 2.0f / 60.0f, 1, 0 });
    ecs_set(world, log, Rotation, { 0, 0, (float)GLM_PI_2 });
    ecs_set(world, log, Capsule, { .segments = 24, .radius = 0.3f, .length = 4 });
    for (int32_t i = 0; i < 3; i ++) {
        ecs_progress(world, 1.0f / 60.0f);
    }

    p = ecs_get(world, cam, Position);
    test_assert(sqrtf((p->y - 1) * (p->y - 1) + p->z * p->z) > 0.54f);

    ecs_fini(world);
}

void Collision_sheared_box_gap(void) {
    // controller_fixes/narrow_phase
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t parent = ecs_new(world);
    ecs_set(world, parent, Position, { 0, 0, -3 });
    ecs_set(world, parent, Scale, { 2, 1, 1 });
    ecs_entity_t rhombus = ecs_new_w_pair(world, EcsChildOf, parent);
    ecs_set(world, rhombus, Position, { 0, 1, 0 });
    ecs_set(world, rhombus, Rotation, { 0, (float)GLM_PI_4, 0 });
    ecs_set(world, rhombus, Box, { 1, 2, 1 });
    float hx = sqrtf(2), hz = sqrtf(0.5f);
    float corner[4][2] = { { hx, 0 }, { 0, hz }, { -hx, 0 }, { 0, -hz } };
    float nx = -hz / sqrtf(2.5f), nz = hx / sqrtf(2.5f);
    ecs_entity_t fp = ecs_new(world);
    ecs_set(world, fp, Position, { -hx * 0.5f + nx * 3, 1.7f, -3 + hz * 0.5f + nz * 3 });
    ecs_set(world, fp, Rotation, { 0, atan2f(nx, nz), 0 });
    ecs_add(world, fp, FirstPersonController);
    ecs_progress(world, 1.0f / 60.0f);

    box_input_key(world, KeyW, true);
    float closest = 1e9f, stop = -1;
    const Position *start = ecs_get(world, fp, Position);
    float along = -(start->x * nx + (start->z + 3) * nz);
    for (int32_t i = 0; i < 120; i ++) {
        ecs_progress(world, 1.0f / 60.0f);
        const Position *p = ecs_get(world, fp, Position);
        float next = -(p->x * nx + (p->z + 3) * nz);
        bool blocked = next - along < 2.0f / 60.0f;
        along = next;
        float px = p->x, pz = p->z + 3, dist = 1e9f;
        for (int32_t e = 0; e < 4; e ++) {
            float ax = corner[e][0], az = corner[e][1];
            float bx = corner[(e + 1) % 4][0], bz = corner[(e + 1) % 4][1];
            float ex = bx - ax, ez = bz - az;
            float t = ((px - ax) * ex + (pz - az) * ez) / (ex * ex + ez * ez);
            t = t < 0 ? 0 : (t > 1 ? 1 : t);
            float dx = px - ax - ex * t, dz = pz - az - ez * t;
            float d = sqrtf(dx * dx + dz * dz);
            dist = d < dist ? d : dist;
        }

        closest = dist < closest ? dist : closest;
        stop = blocked && stop < 0 ? dist : stop;
    }

    test_assert(closest > 0.29f);
    test_assert(stop > 0.29f);
    test_assert(stop < 0.3f + 0.76f);

    ecs_fini(world);
}

void Collision_crowded_stretch_walls(void) {
    // controller_fixes/substep_colliders
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t body[10];
    float wall[10];
    for (int32_t k = 0; k < 10; k ++) {
        bool camera = k < 5;
        float x = 1.5f * (float)k;
        float above = camera ? 1.28f : 2.0f;
        wall[k] = -(5 + 20.0f * (float)(k % 5) / 4.0f + 0.37f * (float)(k / 5));
        for (int32_t i = 0; i < 320; i ++) {
            ecs_entity_t pebble = ecs_new(world);
            ecs_set(world, pebble, Position, { x, above, 1 - 0.1f * (float)i });
            ecs_set(world, pebble, Box, { 0.05f, 0.02f, 0.05f });
        }

        ecs_entity_t w = ecs_new(world);
        ecs_set(world, w, Position, { x, 1, wall[k] });
        ecs_set(world, w, Box, { 1, 4, 0.05f });
        body[k] = ecs_new(world);
        if (camera) {
            ecs_set(world, body[k], Position, { x, 1, 0 });
            ecs_add(world, body[k], CameraController);
            CameraController *cc = ecs_get_mut(world, body[k], CameraController);
            cc->collide = true;
            cc->speed = 60;
            cc->boost = 1;
            cc->acceleration = 1e9f;
        } else {
            ecs_set(world, body[k], Position, { x, 1.7f, 0 });
            ecs_add(world, body[k], FirstPersonController);
            ecs_get_mut(world, body[k], FirstPersonController)->speed = 60;
        }
    }

    ecs_progress(world, 0.1f);
    box_input_key(world, KeyW, true);
    for (int32_t f = 0; f < 2; f ++) {
        ecs_progress(world, 0.5f);
        for (int32_t k = 0; k < 10; k ++) {
            float r = k < 5 ? 0.25f : 0.3f;
            test_assert(ecs_get(world, body[k], Position)->z > wall[k] + 0.025f + r - 0.01f);
        }
    }

    for (int32_t k = 0; k < 10; k ++) {
        float r = k < 5 ? 0.25f : 0.3f;
        test_assert(ecs_get(world, body[k], Position)->z < wall[k] + 0.025f + r + 0.01f);
    }

    ecs_fini(world);
}

void Collision_acute_corner_still(void) {
    // controller_fixes/controller_minor
    float turn[] = { 0, 0.17f, -0.35f };
    float fps[] = { 30, 144 };
    float half = 15 * (float)GLM_PI / 180;
    for (int32_t f = 0; f < 2; f ++) {
        ecs_world_t *world = ecs_init();
        ECS_IMPORT(world, Box);

        float dt = 1.0f / fps[f];
        ecs_entity_t body[3][3];
        for (int32_t c = 0; c < 3; c ++) {
            float t = turn[c], x0 = 20.0f * (float)c;
            for (int32_t side = -1; side <= 1; side += 2) {
                float yaw = (float)side * half + t;
                ecs_entity_t wall = ecs_new(world);
                ecs_set(world, wall, Position, { x0 + 3 * sinf(yaw), 1, -5 + 3 * cosf(yaw) });
                ecs_set(world, wall, Rotation, { 0, yaw, 0 });
                ecs_set(world, wall, Box, { 0.2f, 2, 6 });
            }

            for (int32_t b = 0; b < 3; b ++) {
                ecs_entity_t e = body[c][b] = ecs_new(world);
                ecs_set(world, e, Position, { x0 + 2 * sinf(t), b == 2 ? 1 : 1.7f,
                    -5 + 2 * cosf(t) });
                ecs_set(world, e, Rotation, { 0, -t * 0.5f, 0 });
                if (b < 2) {
                    ecs_add(world, e, FirstPersonController);
                    ecs_get_mut(world, e, FirstPersonController)->acceleration = b ? 8.0f : 0;
                } else {
                    ecs_add(world, e, CameraController);
                    CameraController *cc = ecs_get_mut(world, e, CameraController);
                    cc->collide = true;
                    cc->speed = 4;
                }
            }
        }

        ecs_progress(world, dt);
        box_input_key(world, KeyW, true);
        for (int32_t i = 0; i < (int32_t)(1.5f * fps[f]); i ++) {
            ecs_progress(world, dt);
        }

        Position prev[3][3];
        for (int32_t c = 0; c < 3; c ++) {
            float t = turn[c], x0 = 20.0f * (float)c;
            for (int32_t b = 0; b < 3; b ++) {
                float r = b == 2 ? 0.25f : 0.3f;
                float rest = (r + 0.1f) / sinf(half);
                prev[c][b] = *ecs_get(world, body[c][b], Position);
                float x = prev[c][b].x - x0, z = prev[c][b].z + 5;
                float along = x * sinf(t) + z * cosf(t);
                float side = x * cosf(t) - z * sinf(t);
                test_assert(along > rest - 0.25f);
                test_assert(along < rest + 0.05f);
                test_assert(fabsf(side) < 0.1f);
            }
        }

        for (int32_t i = 0; i < (int32_t)(fps[f] / 2); i ++) {
            ecs_progress(world, dt);
            for (int32_t c = 0; c < 3; c ++) {
                for (int32_t b = 0; b < 3; b ++) {
                    const Position *p = ecs_get(world, body[c][b], Position);
                    test_assert(fabs(p->x - prev[c][b].x) < 0.0005f);
                    test_assert(fabs(p->z - prev[c][b].z) < 0.0005f);
                    test_assert(fabs(p->y - (b == 2 ? 1 : 1.7f)) < 0.001f);
                    prev[c][b] = *p;
                }
            }
        }

        ecs_fini(world);
    }
}

static int32_t position_sets;

static void count_position_sets(
    ecs_iter_t *it)
{
    position_sets += it->count;
}

void Collision_idle_keeps_position(void) {
    // controller_fixes/controller_minor
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    float a = 40 * (float)GLM_PI / 180, s = sinf(a), c = cosf(a);
    ecs_entity_t box = ecs_new(world);
    ecs_set(world, box, Position, { 10, 0.5f, 0 });
    ecs_set(world, box, Box, { 2, 1, 2 });
    ecs_entity_t slope = ecs_new(world);
    ecs_set(world, slope, Position, { 20, -0.5f * c + 5 * s, -2 - 0.5f * s - 5 * c });
    ecs_set(world, slope, Rotation, { a, 0, 0 });
    ecs_set(world, slope, Box, { 10, 1, 10 });
    ecs_entity_t ball = ecs_new(world);
    ecs_set(world, ball, Position, { 30, 1, 0 });
    ecs_set(world, ball, Sphere, { .segments = 24, .radius = 1 });
    float x[] = { 0, 10, 20, 30 };
    float y[] = { 1.7f, 2.7f, 1.7f + 4 * s / c, 3.7f };
    float z[] = { 0, 0, -6, 0 };
    ecs_entity_t fp[4];
    for (int32_t i = 0; i < 4; i ++) {
        fp[i] = ecs_new(world);
        ecs_set(world, fp[i], Position, { x[i], y[i] + 0.5f, z[i] });
        ecs_add(world, fp[i], FirstPersonController);
    }

    for (int32_t i = 0; i < 120; i ++) {
        ecs_progress(world, 1.0f / 60.0f);
    }

    Position rest[4];
    for (int32_t i = 0; i < 4; i ++) {
        rest[i] = *ecs_get(world, fp[i], Position);
        test_bool(ecs_get(world, fp[i], FirstPersonController)->grounded, true);
    }

    ecs_observer(world, {
        .query.terms = {{ ecs_id(Position) }, { ecs_id(FirstPersonController) }},
        .events = { EcsOnSet },
        .callback = count_position_sets
    });
    for (int32_t i = 0; i < 60; i ++) {
        ecs_progress(world, 1.0f / 60.0f);
    }

    test_int(position_sets, 0);
    for (int32_t i = 0; i < 4; i ++) {
        const Position *p = ecs_get(world, fp[i], Position);
        test_flt(p->x, rest[i].x);
        test_flt(p->y, rest[i].y);
        test_flt(p->z, rest[i].z);
    }

    ecs_fini(world);
}

void Collision_walk_past_beveled_prism(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t s = ecs_script(world, {
        .code =
            "using box.transform\n"
            "using box.geometry\n"
            "using box.controllers\n"
            "slope {\n"
            "  Position: {0, 0.6, 0}\n"
            "  BeveledPrism: {footprint: [{-5, -5}, {5, -5}, {5, 5}, {-5, 5}], depth: 1.2, inset: 0.9}\n"
            "}\n"
            "player {\n"
            "  Position: {-10, 1.7, 5.5}\n"
            "  FirstPersonController: {}\n"
            "}\n"
    });
    test_assert(s != 0);
    ecs_entity_t fp = ecs_lookup(world, "player");
    ecs_progress(world, 0.1f);

    box_input_key(world, KeyD, true);
    for (int32_t i = 0; i < 120; i ++) {
        ecs_progress(world, 1.0f / 60.0f);
    }

    const Position *p = ecs_get(world, fp, Position);
    test_assert(p->x > -2.1f);
    test_assert(fabsf(p->z - 5.5f) < 0.001f);
    test_assert(fabsf(p->y - 1.7f) < 0.001f);

    ecs_fini(world);
}

void Collision_arch_walk_through(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t arch = ecs_new(world);
    ecs_set(world, arch, Position, { 0, 2.75f, -5 });
    ecs_set(world, arch, Arch, { 4.5f, 5.5f, 1.4f, .opening = 0.5f, .spring = 0.55f,
        .style = ArchRound, .segments = 16 });
    ecs_entity_t fp = ecs_new(world);
    ecs_add(world, fp, FirstPersonController);
    ecs_progress(world, 0.1f);

    box_input_key(world, KeyW, true);
    for (int32_t i = 0; i < 40; i ++) {
        ecs_progress(world, 0.1f);
        const Position *p = ecs_get(world, fp, Position);
        test_assert(fabs(p->x) < 0.001f);
        test_assert(fabs(p->y - 1.7f) < 0.001f);
    }

    const Position *p = ecs_get(world, fp, Position);
    test_assert(p->z < -12);
    test_bool(ecs_get(world, fp, FirstPersonController)->grounded, true);

    ecs_fini(world);
}

void Collision_arch_pier_blocks(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t arch = ecs_new(world);
    ecs_set(world, arch, Position, { 0, 2.75f, -5 });
    ecs_set(world, arch, Arch, { 4.5f, 5.5f, 1.4f, .opening = 0.5f, .spring = 0.55f,
        .style = ArchRound, .segments = 16 });
    ecs_entity_t fp = ecs_new(world);
    ecs_set(world, fp, Position, { 1.7f, 1.7f, 0 });
    ecs_add(world, fp, FirstPersonController);
    ecs_progress(world, 0.1f);

    box_input_key(world, KeyW, true);
    for (int32_t i = 0; i < 30; i ++) {
        ecs_progress(world, 0.1f);
    }

    const Position *p = ecs_get(world, fp, Position);
    test_assert(p->z > -4.02f);
    test_assert(p->z < -3.98f);
    test_assert(fabs(p->x - 1.7f) < 0.001f);
    test_assert(fabs(p->y - 1.7f) < 0.001f);

    ecs_fini(world);
}

void Collision_arch_lintel_blocks(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t arch = ecs_new(world);
    ecs_set(world, arch, Position, { 0, 2, -5 });
    ecs_set(world, arch, Arch, { 4, 4, 1, .opening = 0.5f, .spring = 0.3f,
        .style = ArchFlat, .segments = 16 });
    ecs_entity_t fp = ecs_new(world);
    ecs_add(world, fp, FirstPersonController);
    ecs_progress(world, 0.1f);

    box_input_key(world, KeyW, true);
    for (int32_t i = 0; i < 30; i ++) {
        ecs_progress(world, 0.1f);
    }

    const Position *p = ecs_get(world, fp, Position);
    test_assert(p->z > -4.22f);
    test_assert(p->z < -4.18f);
    test_assert(fabs(p->y - 1.7f) < 0.001f);

    box_input_key(world, KeyCtrlLeft, true);
    for (int32_t i = 0; i < 30; i ++) {
        ecs_progress(world, 0.1f);
    }

    p = ecs_get(world, fp, Position);
    test_assert(p->z < -6.5f);
    test_flt(p->y, 0.9f);

    ecs_fini(world);
}

void Collision_arch_stand_inside(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t arch = ecs_new(world);
    ecs_set(world, arch, Position, { 0, 2.75f, -5 });
    ecs_set(world, arch, Arch, { 4.5f, 5.5f, 1.4f, .opening = 0.5f, .spring = 0.55f,
        .style = ArchRound, .segments = 16 });
    ecs_entity_t fp = ecs_new(world);
    ecs_set(world, fp, Position, { 0, 1.7f, -5 });
    ecs_add(world, fp, FirstPersonController);
    for (int32_t i = 0; i < 10; i ++) {
        ecs_progress(world, 0.1f);
    }

    const Position *p = ecs_get(world, fp, Position);
    test_flt(p->x, 0);
    test_flt(p->y, 1.7f);
    test_flt(p->z, -5);
    test_bool(ecs_get(world, fp, FirstPersonController)->grounded, true);

    box_input_key(world, KeyD, true);
    for (int32_t i = 0; i < 10; i ++) {
        ecs_progress(world, 0.1f);
    }

    p = ecs_get(world, fp, Position);
    test_assert(p->x > 0.8f);
    test_assert(p->x < 0.826f);
    test_flt(p->z, -5);

    ecs_fini(world);
}

void Collision_arch_door_blocks(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    Arch value = { 4.5f, 5.5f, 1.4f, .opening = 0.5f, .spring = 0.55f, .style = ArchRound,
        .segments = 16 };
    ArchOpening o;
    test_bool(box_arch_opening(&value, &o), true);
    ecs_entity_t arch = ecs_new(world);
    ecs_set(world, arch, Position, { 0, 2.75f, -5 });
    ecs_set_ptr(world, arch, Arch, &value);
    ecs_entity_t door = ecs_new_w_pair(world, EcsChildOf, arch);
    ecs_set(world, door, Position, { 0, o.position[1], -0.7f });
    for (int32_t side = 0; side < 2; side ++) {
        float sx = side ? 1.0f : -1.0f;
        ecs_entity_t hinge = ecs_new_w_pair(world, EcsChildOf, door);
        ecs_set(world, hinge, Position, { sx * 0.5f * o.x, 0, 0 });
        ecs_set(world, hinge, Rotation, { 0, 0, 0 });
        ecs_entity_t leaf = ecs_new_w_pair(world, EcsChildOf, hinge);
        ecs_set(world, leaf, Position, { -sx * 0.5f * o.x, 0, 0.05f });
        ecs_set(world, leaf, ArchPanel, { o.x, o.y, 0.1f, .start = side ? 0.5f : 0.0f,
            .end = side ? 1.0f : 0.5f, .segments = 16 });
    }

    ecs_entity_t fp = ecs_new(world);
    ecs_add(world, fp, FirstPersonController);
    ecs_progress(world, 0.1f);

    box_input_key(world, KeyW, true);
    for (int32_t i = 0; i < 40; i ++) {
        ecs_progress(world, 0.1f);
    }

    const Position *p = ecs_get(world, fp, Position);
    test_assert(p->z > -5.32f);
    test_assert(p->z < -5.28f);
    test_assert(fabs(p->x) < 0.001f);
    test_assert(fabs(p->y - 1.7f) < 0.001f);

    ecs_fini(world);
}

void Collision_arch_door_open(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    Arch value = { 4.5f, 5.5f, 1.4f, .opening = 0.5f, .spring = 0.55f, .style = ArchRound,
        .segments = 16 };
    ArchOpening o;
    test_bool(box_arch_opening(&value, &o), true);
    ecs_entity_t arch = ecs_new(world);
    ecs_set(world, arch, Position, { 0, 2.75f, -5 });
    ecs_set_ptr(world, arch, Arch, &value);
    ecs_entity_t door = ecs_new_w_pair(world, EcsChildOf, arch);
    ecs_set(world, door, Position, { 0, o.position[1], -0.7f });
    ecs_entity_t hinges[2];
    for (int32_t side = 0; side < 2; side ++) {
        float sx = side ? 1.0f : -1.0f;
        hinges[side] = ecs_new_w_pair(world, EcsChildOf, door);
        ecs_set(world, hinges[side], Position, { sx * 0.5f * o.x, 0, 0 });
        ecs_set(world, hinges[side], Rotation, { 0, 0, 0 });
        ecs_entity_t leaf = ecs_new_w_pair(world, EcsChildOf, hinges[side]);
        ecs_set(world, leaf, Position, { -sx * 0.5f * o.x, 0, 0.05f });
        ecs_set(world, leaf, ArchPanel, { o.x, o.y, 0.1f, .start = side ? 0.5f : 0.0f,
            .end = side ? 1.0f : 0.5f, .segments = 16 });
    }

    ecs_entity_t fp = ecs_new(world);
    ecs_add(world, fp, FirstPersonController);
    ecs_progress(world, 0.1f);

    box_input_key(world, KeyW, true);
    for (int32_t i = 0; i < 20; i ++) {
        ecs_progress(world, 0.1f);
    }

    const Position *p = ecs_get(world, fp, Position);
    test_assert(p->z > -5.32f);
    test_assert(p->z < -5.28f);

    ecs_set(world, hinges[0], Rotation, { 0, GLM_PI_2f, 0 });
    ecs_set(world, hinges[1], Rotation, { 0, -GLM_PI_2f, 0 });
    for (int32_t i = 0; i < 40; i ++) {
        ecs_progress(world, 0.1f);
        p = ecs_get(world, fp, Position);
        test_assert(fabs(p->x) < 0.001f);
        test_assert(fabs(p->y - 1.7f) < 0.001f);
    }

    p = ecs_get(world, fp, Position);
    test_assert(p->z < -12);
    test_bool(ecs_get(world, fp, FirstPersonController)->grounded, true);

    ecs_fini(world);
}

void Collision_stairs_walk_up(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t stairs = ecs_new(world);
    ecs_set(world, stairs, Position, { 0, 0.75f, -4 });
    ecs_set(world, stairs, Stairs, { 2, 1.5f, 3, .steps = 6 });
    ecs_entity_t fp = ecs_new(world);
    ecs_add(world, fp, FirstPersonController);
    ecs_progress(world, 1.0f / 60.0f);

    box_input_key(world, KeyW, true);
    for (int32_t i = 0; i < 120; i ++) {
        ecs_progress(world, 1.0f / 60.0f);
        const Position *p = ecs_get(world, fp, Position);
        float feet = (float)p->y - 1.7f, top = 0;
        if (p->z < -5.1f) {
            box_input_key(world, KeyW, false);
        }

        for (int32_t s = 0; s < 6; s ++) {
            float front = -2.5f - 0.5f * (float)s;
            if (p->z - 0.3f < front) {
                top = 0.25f * (float)(s + 1);
            }
        }

        test_assert(feet < top + 0.001f);
        test_assert(fabs(p->x) < 0.001f);
    }

    const Position *p = ecs_get(world, fp, Position);
    test_assert(p->z < -5.1f);
    test_assert(p->z > -5.3f);
    test_assert(fabs(p->y - 3.2f) < 0.001f);
    test_bool(ecs_get(world, fp, FirstPersonController)->grounded, true);

    ecs_fini(world);
}

void Collision_stairs_too_steep(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t stairs = ecs_new(world);
    ecs_set(world, stairs, Position, { 0, 0.6f, -4 });
    ecs_set(world, stairs, Stairs, { 2, 1.2f, 1.2f, .steps = 2 });
    ecs_entity_t fp = ecs_new(world);
    ecs_add(world, fp, FirstPersonController);
    ecs_progress(world, 0.1f);

    box_input_key(world, KeyW, true);
    for (int32_t i = 0; i < 30; i ++) {
        ecs_progress(world, 0.1f);
    }

    const Position *p = ecs_get(world, fp, Position);
    test_assert(p->z > -3.12f);
    test_assert(p->z < -3.08f);
    test_assert(fabs(p->y - 1.7f) < 0.001f);

    ecs_fini(world);
}

void Collision_ramp_prism_walk_up(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t ramp = ecs_new(world);
    ecs_set(world, ramp, Position, { 0, 0.75f, -5 });
    ecs_set(world, ramp, Rotation, { 0, -(float)GLM_PI_2, 0 });
    ecs_set(world, ramp, RightTrianglePrism, { 6, 1.5f, 3 });
    ecs_entity_t fp = ecs_new(world);
    ecs_add(world, fp, FirstPersonController);
    ecs_progress(world, 1.0f / 60.0f);

    box_input_key(world, KeyW, true);
    int32_t on_ramp = 0;
    for (int32_t i = 0; i < 150; i ++) {
        ecs_progress(world, 1.0f / 60.0f);
        const Position *p = ecs_get(world, fp, Position);
        if (p->z < -2.5f && p->z > -7.5f) {
            float ground = 1.5f * (-2.0f - (float)p->z) / 6.0f;
            test_assert(fabs(p->y - 1.7f - ground) < 0.03f);
            on_ramp ++;
        }
    }

    test_assert(on_ramp > 20);
    test_assert(ecs_get(world, fp, Position)->z < -7.5f);

    ecs_fini(world);
}

void Collision_tube_stand_inside(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t well = ecs_new(world);
    ecs_set(world, well, Position, { 0, 0.5f, 0 });
    ecs_set(world, well, Tube, { .segments = 24, .length = 1, .radius = 2, .thickness = 0.2f });
    ecs_entity_t fp = ecs_new(world);
    ecs_add(world, fp, FirstPersonController);
    for (int32_t i = 0; i < 10; i ++) {
        ecs_progress(world, 0.1f);
    }

    const Position *p = ecs_get(world, fp, Position);
    test_flt(p->x, 0);
    test_flt(p->y, 1.7f);
    test_flt(p->z, 0);
    test_bool(ecs_get(world, fp, FirstPersonController)->grounded, true);

    box_input_key(world, KeyW, true);
    for (int32_t i = 0; i < 20; i ++) {
        ecs_progress(world, 0.1f);
    }

    p = ecs_get(world, fp, Position);
    test_assert(p->z < -1.45f);
    test_assert(p->z > -1.51f);
    test_flt(p->y, 1.7f);

    ecs_fini(world);
}

void Collision_tube_walk_through(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t pipe = ecs_new(world);
    ecs_set(world, pipe, Position, { 0, 1.5f, -6 });
    ecs_set(world, pipe, Rotation, { (float)GLM_PI_2, 0, 0 });
    ecs_set(world, pipe, Tube, { .segments = 24, .length = 8, .radius = 1.5f,
        .thickness = 0.15f });
    ecs_entity_t fp = ecs_new(world);
    ecs_add(world, fp, FirstPersonController);
    ecs_progress(world, 1.0f / 60.0f);

    box_input_key(world, KeyW, true);
    int32_t inside = 0;
    for (int32_t i = 0; i < 240; i ++) {
        ecs_progress(world, 1.0f / 60.0f);
        const Position *p = ecs_get(world, fp, Position);
        if (p->z < -2.5f && p->z > -9.5f) {
            test_assert(p->y > 1.7f + 0.13f);
            test_assert(p->y < 1.7f + 0.2f);
            inside ++;
        }
    }

    test_assert(inside > 60);
    test_assert(ecs_get(world, fp, Position)->z < -12);

    ecs_fini(world);
}

void Collision_torus_walk_through(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t hoop = ecs_new(world);
    ecs_set(world, hoop, Position, { 0, 2, -5 });
    ecs_set(world, hoop, Rotation, { (float)GLM_PI_2, 0, 0 });
    ecs_set(world, hoop, Torus, { .segments = 32, .rings = 12, .radius = 2.5f, .tube = 0.25f });
    ecs_entity_t fp = ecs_new(world);
    ecs_add(world, fp, FirstPersonController);
    ecs_entity_t side = ecs_new(world);
    ecs_set(world, side, Position, { 2.5f, 1.7f, 0 });
    ecs_add(world, side, FirstPersonController);
    ecs_progress(world, 0.1f);

    box_input_key(world, KeyW, true);
    for (int32_t i = 0; i < 60; i ++) {
        ecs_progress(world, 1.0f / 20.0f);
        const Position *p = ecs_get(world, side, Position);
        float dist = 1e9f;
        for (int32_t k = 0; k <= 20; k ++) {
            float y = (float)p->y - 1.4f + 1.25f * (float)k / 20.0f;
            for (int32_t j = 0; j < 720; j ++) {
                float t = (float)j / 720.0f * 2.0f * (float)GLM_PI;
                float dx = (float)p->x - 2.5f * cosf(t), dy = y - 2.0f - 2.5f * sinf(t);
                float dz = (float)p->z + 5.0f;
                float d = sqrtf(dx * dx + dy * dy + dz * dz);
                dist = d < dist ? d : dist;
            }
        }

        test_assert(dist > 0.53f);
    }

    const Position *p = ecs_get(world, fp, Position);
    test_assert(p->z < -10);
    test_assert(fabs(p->x) < 0.001f);
    test_assert(fabs(p->y - 1.7f) < 0.001f);
    p = ecs_get(world, side, Position);
    test_assert(p->z < -6);
    test_assert(p->x > 2.75f);

    ecs_fini(world);
}

void Collision_rotated_scaled_arch(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t arch = ecs_new(world);
    ecs_set(world, arch, Position, { -5, 2, 0 });
    ecs_set(world, arch, Rotation, { 0, (float)GLM_PI_2, 0 });
    ecs_set(world, arch, Scale, { 2, 1, 1 });
    ecs_set(world, arch, Arch, { 2, 4, 1, .opening = 0.5f, .spring = 0.6f,
        .style = ArchFlat, .segments = 16 });
    ecs_entity_t fp = ecs_new(world);
    ecs_add(world, fp, FirstPersonController);
    ecs_entity_t pier = ecs_new(world);
    ecs_set(world, pier, Position, { 0, 1.7f, 1.5f });
    ecs_add(world, pier, FirstPersonController);
    ecs_progress(world, 0.1f);

    box_input_key(world, KeyA, true);
    for (int32_t i = 0; i < 30; i ++) {
        ecs_progress(world, 0.1f);
    }

    const Position *p = ecs_get(world, fp, Position);
    test_assert(p->x < -10);
    test_assert(fabs(p->z) < 0.001f);
    test_assert(fabs(p->y - 1.7f) < 0.001f);
    p = ecs_get(world, pier, Position);
    test_assert(p->x > -4.22f);
    test_assert(p->x < -4.18f);
    test_assert(fabs(p->z - 1.5f) < 0.001f);

    ecs_fini(world);
}

void Collision_sheared_box_flush(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t parent = ecs_new(world);
    ecs_set(world, parent, Position, { 0, 0, -3 });
    ecs_set(world, parent, Scale, { 2, 1, 1 });
    ecs_entity_t rhombus = ecs_new_w_pair(world, EcsChildOf, parent);
    ecs_set(world, rhombus, Position, { 0, 1, 0 });
    ecs_set(world, rhombus, Rotation, { 0, (float)GLM_PI_4, 0 });
    ecs_set(world, rhombus, Box, { 1, 2, 1 });
    float hx = sqrtf(2), hz = sqrtf(0.5f);
    float corner[4][2] = { { hx, 0 }, { 0, hz }, { -hx, 0 }, { 0, -hz } };
    float nx = -hz / sqrtf(2.5f), nz = hx / sqrtf(2.5f);
    ecs_entity_t fp = ecs_new(world);
    ecs_set(world, fp, Position, { -hx * 0.5f + nx * 3, 1.7f, -3 + hz * 0.5f + nz * 3 });
    ecs_set(world, fp, Rotation, { 0, atan2f(nx, nz), 0 });
    ecs_add(world, fp, FirstPersonController);
    ecs_progress(world, 1.0f / 60.0f);

    box_input_key(world, KeyW, true);
    for (int32_t i = 0; i < 120; i ++) {
        ecs_progress(world, 1.0f / 60.0f);
    }

    const Position *p = ecs_get(world, fp, Position);
    float px = p->x, pz = p->z + 3, dist = 1e9f;
    for (int32_t e = 0; e < 4; e ++) {
        float ax = corner[e][0], az = corner[e][1];
        float bx = corner[(e + 1) % 4][0], bz = corner[(e + 1) % 4][1];
        float ex = bx - ax, ez = bz - az;
        float t = ((px - ax) * ex + (pz - az) * ez) / (ex * ex + ez * ez);
        t = t < 0 ? 0 : (t > 1 ? 1 : t);
        float dx = px - ax - ex * t, dz = pz - az - ez * t;
        float d = sqrtf(dx * dx + dz * dz);
        dist = d < dist ? d : dist;
    }

    test_assert(dist > 0.299f);
    test_assert(dist < 0.302f);

    ecs_fini(world);
}

void Collision_scaled_sphere_ellipsoid(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t ball = ecs_new(world);
    ecs_set(world, ball, Position, { 0, 1, -4 });
    ecs_set(world, ball, Scale, { 3, 1, 1 });
    ecs_set(world, ball, Sphere, { .segments = 48, .radius = 1 });
    ecs_entity_t fp = ecs_new(world);
    ecs_set(world, fp, Position, { 2.6f, 1.7f, 0 });
    ecs_add(world, fp, FirstPersonController);
    ecs_progress(world, 0.1f);

    box_input_key(world, KeyW, true);
    float closest = 1e9f;
    for (int32_t i = 0; i < 60; i ++) {
        ecs_progress(world, 1.0f / 20.0f);
        const Position *p = ecs_get(world, fp, Position);
        for (int32_t j = 0; j < 3600; j ++) {
            float t = (float)j / 3600.0f * 2.0f * (float)GLM_PI;
            float dx = (float)p->x - 3.0f * cosf(t), dz = (float)p->z + 4.0f - sinf(t);
            float d = sqrtf(dx * dx + dz * dz);
            closest = d < closest ? d : closest;
        }
    }

    const Position *p = ecs_get(world, fp, Position);
    test_assert(closest > 0.29f);
    test_assert(closest < 0.31f);
    test_assert(p->z < -6);
    test_assert(fabs(p->y - 1.7f) < 0.001f);

    ecs_fini(world);
}

void Collision_walk_on_tile_terrain(void) {
    // controllers/collision
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t terrain = ecs_new(world);
    ecs_set(world, terrain, Position, { 0, 2, 0 });
    ecs_set(world, terrain, TileTerrain, {
        .size = 2,
        .kinds = BOX_VEC_VIEW(TileKind, {'.', 0}, {'#', 0}),
        .tiles = "..........\n....##....\n....##....\n....##....\n..........\n.........."});
    ecs_entity_t fp = ecs_new(world);
    ecs_set(world, fp, Position, { 0, 6, 0 });
    ecs_add(world, fp, FirstPersonController);

    for (int32_t i = 0; i < 20; i ++) {
        ecs_progress(world, 0.1f);
    }

    const Position *p = ecs_get(world, fp, Position);
    test_assert(fabs(p->y - 3.7f) < 0.001f);
    test_bool(ecs_get(world, fp, FirstPersonController)->grounded, true);

    box_input_key_press(world, KeyW, 10);
    for (int32_t i = 0; i < 20; i ++) {
        ecs_progress(world, 0.1f);
    }

    p = ecs_get(world, fp, Position);
    test_assert(p->z < -2.0f);
    test_assert(fabs(p->y - 3.7f) < 0.001f);
    test_bool(ecs_get(world, fp, FirstPersonController)->grounded, true);

    ecs_fini(world);
}
