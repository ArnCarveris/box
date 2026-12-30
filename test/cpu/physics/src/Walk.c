/**
 * @file Walk.c
 * @brief A first person controller that moves among rigid bodies with the mover of Box3D.
 */

#include <box.h>
#include <bake_test.h>
#include <math.h>

/** Progress a world by frames of a 60th of a second.
 *
 * @param world The world
 * @param frames Number of frames
 */
static void walk_frames(
    ecs_world_t *world,
    int32_t frames)
{
    for (int32_t i = 0; i < frames; i ++) {
        ecs_progress(world, 1.0f / 60.0f);
    }
}

/** Create a box with a RigidBody.
 *
 * @param world The world
 * @param kind How it moves
 * @param at Its center
 * @param size Its size
 * @param pitch Its rotation about X
 * @return The box
 */
static ecs_entity_t walk_box(
    ecs_world_t *world,
    RigidBodyKind kind,
    const vec3 at,
    const vec3 size,
    float pitch)
{
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Position, { at[0], at[1], at[2] });
    ecs_set(world, e, Rotation, { pitch, 0, 0 });
    ecs_set(world, e, Box, { size[0], size[1], size[2] });
    ecs_set(world, e, RigidBody, { .kind = kind, .density = 300, .friction = 0.6f });

    return e;
}

/** Create a world with a floor at 0 and a controller on it that looks to -Z.
 *
 * @param e Receives the controller
 * @return The world
 */
static ecs_world_t* walk_world(
    ecs_entity_t *e)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    walk_box(world, RigidBodyStatic, (vec3){ 0, -0.5f, 0 }, (vec3){ 100, 1, 100 }, 0);
    *e = ecs_new(world);
    ecs_set(world, *e, Position, { 0, 1.7, 0 });
    ecs_add(world, *e, FirstPersonController);
    ecs_get_mut(world, *e, FirstPersonController)->physics = true;
    walk_frames(world, 10);

    return world;
}

/** Hold Forward for a time.
 *
 * @param world The world
 * @param frames Number of frames
 */
static void walk_forward(
    ecs_world_t *world,
    int32_t frames)
{
    box_input_key(world, KeyW, true);
    walk_frames(world, frames);
    box_input_key(world, KeyW, false);
    walk_frames(world, 2);
}

/** Get the height of the feet of a controller.
 *
 * @param world The world
 * @param e The controller
 * @return The height
 */
static double walk_feet(
    const ecs_world_t *world,
    ecs_entity_t e)
{
    return ecs_get(world, e, Position)->y -
        (double)ecs_get(world, e, FirstPersonController)->height;
}

void Walk_stands_and_walks(void) {
    ecs_entity_t e;
    ecs_world_t *world = walk_world(&e);

    test_bool(ecs_get(world, e, FirstPersonController)->grounded, true);
    test_assert(fabs(walk_feet(world, e)) < 0.002);
    walk_forward(world, 60);
    test_assert(fabs(ecs_get(world, e, Position)->z + 4) < 0.15);
    test_assert(fabs(walk_feet(world, e)) < 0.002);
    test_bool(ecs_get(world, e, FirstPersonController)->grounded, true);

    ecs_fini(world);
}

void Walk_only_bodies_block(void) {
    ecs_entity_t e;
    ecs_world_t *world = walk_world(&e);
    ecs_entity_t ghost = ecs_new(world);
    ecs_set(world, ghost, Position, { 0, 1, -2 });
    ecs_set(world, ghost, Box, { 6, 2, 0.4f });
    walk_box(world, RigidBodyStatic, (vec3){ 0, 1, -4 }, (vec3){ 6, 2, 0.4f }, 0);

    walk_forward(world, 120);
    test_assert(fabs(ecs_get(world, e, Position)->z + 3.5) < 0.02);
    test_assert(fabs(walk_feet(world, e)) < 0.002);

    ecs_fini(world);
}

void Walk_jumps_and_lands(void) {
    ecs_entity_t e;
    ecs_world_t *world = walk_world(&e);
    double top = 0;

    box_input_key(world, KeySpace, true);
    for (int32_t i = 0; i < 60; i ++) {
        walk_frames(world, 1);
        top = fmax(top, walk_feet(world, e));
    }

    test_assert(top > 0.6 && top < 0.75);
    test_bool(ecs_get(world, e, FirstPersonController)->grounded, true);
    test_assert(fabs(walk_feet(world, e)) < 0.002);

    ecs_fini(world);
}

void Walk_steps_onto_low_ledge(void) {
    ecs_entity_t e;
    ecs_world_t *world = walk_world(&e);
    walk_box(world, RigidBodyStatic, (vec3){ 0, 0.125f, -3 }, (vec3){ 6, 0.25f, 2 }, 0);
    walk_box(world, RigidBodyStatic, (vec3){ 0, 0.375f, -8 }, (vec3){ 6, 0.75f, 2 }, 0);

    walk_forward(world, 45);
    test_assert(fabs(walk_feet(world, e) - 0.25) < 0.002);
    walk_forward(world, 120);
    test_assert(fabs(walk_feet(world, e)) < 0.002);
    test_assert(fabs(ecs_get(world, e, Position)->z + 6.7) < 0.05);

    ecs_fini(world);
}

void Walk_slopes(void) {
    ecs_entity_t e;
    ecs_world_t *world = walk_world(&e);
    ecs_entity_t ramp = walk_box(world, RigidBodyStatic, (vec3){ 0, 0, -5 }, (vec3){ 6, 0.2f, 8 },
        0.4f);

    walk_forward(world, 75);
    double feet = walk_feet(world, e);
    double z = ecs_get(world, e, Position)->z;
    test_assert(feet > 0.1);
    walk_frames(world, 60);
    test_assert(fabs(walk_feet(world, e) - feet) < 0.002);
    test_assert(fabs(ecs_get(world, e, Position)->z - z) < 0.002);
    test_bool(ecs_get(world, e, FirstPersonController)->grounded, true);

    ecs_set(world, ramp, Rotation, { 1.05f, 0, 0 });
    ecs_set(world, e, Position, { 0, 1.7, 0 });
    walk_frames(world, 30);
    walk_forward(world, 180);
    test_assert(walk_feet(world, e) < 0.35);

    ecs_fini(world);
}

void Walk_slides_off_steep_slope(void) {
    ecs_entity_t e;
    ecs_world_t *world = walk_world(&e);
    walk_box(world, RigidBodyStatic, (vec3){ 0, 0, -5 }, (vec3){ 6, 0.2f, 8 }, 1.05f);

    ecs_set(world, e, Position, { 0, 4.5, -4 });
    walk_frames(world, 180);
    test_assert(fabs(walk_feet(world, e)) < 0.002);
    test_bool(ecs_get(world, e, FirstPersonController)->grounded, true);

    ecs_fini(world);
}

void Walk_pushes_crate_not_car(void) {
    ecs_entity_t e;
    ecs_world_t *world = walk_world(&e);
    ecs_entity_t crate = walk_box(world, RigidBodyDynamic, (vec3){ 0, 0.25f, -2 },
        (vec3){ 0.5f, 0.5f, 0.5f }, 0);

    walk_forward(world, 90);
    test_assert(ecs_get(world, crate, Position)->z < -2.5);
    test_assert(ecs_get(world, crate, Position)->z < ecs_get(world, e, Position)->z - 0.4);

    ecs_set(world, e, Position, { 10, 1.7, 0 });
    ecs_entity_t heavy = walk_box(world, RigidBodyDynamic, (vec3){ 10, 0.5f, -2 },
        (vec3){ 2, 1, 2 }, 0);
    walk_forward(world, 120);
    test_assert(fabs(ecs_get(world, heavy, Position)->z + 2) < 0.01);
    test_assert(fabs(ecs_get(world, e, Position)->z + 0.7) < 0.05);

    ecs_fini(world);
}

void Walk_stands_on_crates_with_gap(void) {
    ecs_entity_t e;
    ecs_world_t *world = walk_world(&e);
    walk_box(world, RigidBodyDynamic, (vec3){ -0.26f, 0.25f, 0 }, (vec3){ 0.5f, 0.5f, 0.5f }, 0);
    walk_box(world, RigidBodyDynamic, (vec3){ 0.26f, 0.25f, 0 }, (vec3){ 0.5f, 0.5f, 0.5f }, 0);

    ecs_set(world, e, Position, { 0, 2.4, 0 });
    walk_frames(world, 120);
    test_assert(fabs(walk_feet(world, e) - 0.5) < 0.02);
    test_bool(ecs_get(world, e, FirstPersonController)->grounded, true);

    ecs_fini(world);
}

void Walk_stays_crouched_below_roof(void) {
    ecs_entity_t e;
    ecs_world_t *world = walk_world(&e);
    walk_box(world, RigidBodyStatic, (vec3){ 0, 1.7f, -3 }, (vec3){ 6, 1, 3 }, 0);

    box_input_key(world, KeyCtrlLeft, true);
    walk_forward(world, 90);
    test_assert(ecs_get(world, e, Position)->z < -2.5);
    box_input_key(world, KeyCtrlLeft, false);
    walk_frames(world, 5);
    test_bool(ecs_get(world, e, FirstPersonController)->crouched, true);
    walk_forward(world, 120);
    test_bool(ecs_get(world, e, FirstPersonController)->crouched, false);
    test_assert(fabs(walk_feet(world, e)) < 0.002);

    ecs_fini(world);
}

void Walk_does_not_leave_seat_into_wall(void) {
    ecs_entity_t e;
    ecs_world_t *world = walk_world(&e);
    ecs_entity_t cart = walk_box(world, RigidBodyDynamic, (vec3){ 0, 0.5f, -2 },
        (vec3){ 1, 1, 1 }, 0);
    ecs_add(world, cart, DriveSeat);
    glm_vec3_copy((vec3){ 0, 0.8f, 0 }, ecs_get_mut(world, cart, DriveSeat)->place);
    walk_box(world, RigidBodyStatic, (vec3){ 2, 1, -2 }, (vec3){ 2, 6, 6 }, 0);
    walk_frames(world, 5);

    for (int32_t i = 0; i < 2; i ++) {
        box_input_key(world, KeyE, true);
        walk_frames(world, 1);
        box_input_key(world, KeyE, false);
        walk_frames(world, 60);
        test_uint(ecs_get(world, e, FirstPersonController)->seat, i ? 0 : cart);
    }

    test_assert(fabs(ecs_get(world, e, Position)->x + 2) < 0.05);
    test_assert(fabs(walk_feet(world, e)) < 0.002);
    ecs_fini(world);
}

void Walk_swims_onto_a_rim(void) {
    /* A deck, as thin as a floor of a room and with a low ceiling, 15 cm over the water: from
     * however deep a swimmer comes up to its edge, it gets out onto it, never into the wall */
    for (int32_t i = 0; i < 8; i ++) {
        ecs_entity_t e;
        ecs_world_t *world = walk_world(&e);
        walk_box(world, RigidBodyStatic, (vec3){ 0, 3.1f, -29 }, (vec3){ 10, 0.1f, 50 }, 0);
        walk_box(world, RigidBodyStatic, (vec3){ 0, 5.4f, -29 }, (vec3){ 10, 0.1f, 50 }, 0);
        walk_box(world, RigidBodyStatic, (vec3){ 0, 1.55f, -4.05f }, (vec3){ 10, 3.1f, 0.1f }, 0);
        ecs_insert(world, ecs_value(Position, { 0, 3, 0 }),
            ecs_value(Rotation, { -GLM_PI_2f, 0, 0 }), ecs_value(Quad, { 10, 8 }),
            ecs_value(Water, {0}));
        ecs_set(world, e, Position, { 0, 2 + 0.2f * (float)i, -2 });
        walk_forward(world, 540);
        test_assert(fabs(walk_feet(world, e) - 3.15) < 0.02);
        test_assert(ecs_get(world, e, Position)->z < -4.5);
        ecs_fini(world);
    }
}
