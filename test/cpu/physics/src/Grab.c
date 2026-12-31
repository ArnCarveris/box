/**
 * @file Grab.c
 * @brief A first person controller with a Grabber that picks up, carries and throws bodies.
 */

#include <box.h>
#include <bake_test.h>
#include <math.h>

/** Progress a world by frames of a 60th of a second.
 *
 * @param world The world
 * @param frames Number of frames
 */
static void grab_frames(
    ecs_world_t *world,
    int32_t frames)
{
    for (int32_t i = 0; i < frames; i ++) {
        ecs_progress(world, 1.0f / 60.0f);
    }
}

/** Hold a key for a time.
 *
 * @param world The world
 * @param key The key
 * @param frames Number of frames
 */
static void grab_key(
    ecs_world_t *world,
    Key key,
    int32_t frames)
{
    box_input_key(world, key, true);
    grab_frames(world, frames);
    box_input_key(world, key, false);
    grab_frames(world, 2);
}

/** Create a world with a floor at 0 and a controller at the origin that looks to -Z, with G for
 * Grab and T for Throw.
 *
 * @param e Receives the controller
 * @return The world
 */
static ecs_world_t* grab_world(
    ecs_entity_t *e)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t floor = ecs_new(world);
    ecs_set(world, floor, Position, { 0, -0.5, 0 });
    ecs_set(world, floor, Box, { 200, 1, 200 });
    ecs_set(world, floor, RigidBody, { .kind = RigidBodyStatic, .friction = 0.6f });
    *e = ecs_new(world);
    ecs_set(world, *e, Position, { 0, 1.7, 0 });
    ecs_add(world, *e, FirstPersonController);
    ecs_add(world, *e, Grabber);
    FirstPersonController *fp = ecs_get_mut(world, *e, FirstPersonController);
    fp->physics = true;
    ecs_set(world, ecs_lookup_child(world, fp->actions, "Grab"), Binding, { .key = KeyG });
    ecs_set(world, ecs_lookup_child(world, fp->actions, "Throw"), Binding, { .key = KeyT });

    return world;
}

/** Create a box with a RigidBody.
 *
 * @param world The world
 * @param kind How it moves
 * @param at Its center
 * @param size Its size
 * @return The box
 */
static ecs_entity_t grab_box(
    ecs_world_t *world,
    RigidBodyKind kind,
    const vec3 at,
    const vec3 size)
{
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Position, { at[0], at[1], at[2] });
    ecs_set(world, e, Box, { size[0], size[1], size[2] });
    ecs_set(world, e, RigidBody, { .kind = kind, .density = 300, .friction = 0.6f });

    return e;
}

/** Create a crate on a post in front of the controller, at the height of its eye.
 *
 * @param world The world
 * @return The crate
 */
static ecs_entity_t grab_crate(
    ecs_world_t *world)
{
    grab_box(world, RigidBodyStatic, (vec3){ 0, 0.7f, -2 }, (vec3){ 0.2f, 1.4f, 0.2f });

    return grab_box(world, RigidBodyDynamic, (vec3){ 0, 1.65f, -2 }, (vec3){ 0.5f, 0.5f, 0.5f });
}

void Grab_carries_and_puts_down(void) {
    ecs_entity_t e;
    ecs_world_t *world = grab_world(&e);
    ecs_entity_t crate = grab_crate(world);

    grab_frames(world, 10);
    grab_key(world, KeyG, 2);
    test_uint(ecs_get(world, e, Grabber)->held, crate);
    grab_key(world, KeyS, 60);
    const Position *p = ecs_get(world, crate, Position);
    const Position *eye = ecs_get(world, e, Position);
    test_assert(eye->z > 3);
    test_assert(fabs(eye->z - p->z - 1.13) < 0.1);
    test_assert(fabs(p->y - 1.7) < 0.05);

    grab_key(world, KeyG, 2);
    test_uint(ecs_get(world, e, Grabber)->held, 0);
    grab_frames(world, 60);
    test_assert(fabs(ecs_get(world, crate, Position)->y - 0.25) < 0.01);

    ecs_fini(world);
}

/** Two rooms: the gate in the wall of near at z 10 leads into far through its wall at x 1010, so
 * who walks along +z there walks along -x here */
static const char *grab_rooms =
    "using box.transform\n"
    "using box.geometry\n"
    "using box.view\n"
    "using box.portal\n"
    "using box.physics\n"
    "near {\n"
    "  Sector; AreaVolume: {shape: [{0, 0}, {10, 0}, {10, 10}, {0, 10}], height: 3}\n"
    "  floor { Position: {5, -0.5, 5}; Box: {30, 1, 30}; RigidBody: {kind: Static} }\n"
    "}\n"
    "far {\n"
    "  Sector\n"
    "  AreaVolume: {shape: [{1000, 0}, {1010, 0}, {1010, 10}, {1000, 10}], height: 3}\n"
    "  floor { Position: {1005, -0.5, 5}; Box: {30, 1, 30}; RigidBody: {kind: Static} }\n"
    "}\n"
    "exit {\n"
    "  Position: {1010, 1.2, 5}; Portal; PortalSides: {front: far}\n"
    "  AreaRect: {size: {2, 2.4}, normal: {1, 0, 0}}\n"
    "}\n"
    "gate {\n"
    "  Position: {5, 1.2, 10}; Portal; PortalSides: {front: near}\n"
    "  AreaRect: {size: {2, 2.4}, normal: {0, 0, 1}}; PortalLink: {portal: exit}\n"
    "}\n";

/** Walk with a crate held until both have passed the warp, and check on every frame that it is held
 * where it was: ahead of the eye, seen through the opening while only one has passed.
 *
 * @param world The world
 * @param e The controller
 * @param crate The crate
 * @param key The key to walk with
 * @param far The sector they walk into
 * @return Frames that only one of them had passed
 */
static int32_t grab_walk_through(
    ecs_world_t *world,
    ecs_entity_t e,
    ecs_entity_t crate,
    Key key,
    ecs_entity_t far)
{
    int32_t split = 0;
    box_input_key(world, key, true);
    for (int32_t i = 0; i < 120; i ++) {
        ecs_progress(world, 1.0f / 60.0f);
        bool same = ecs_get_target(world, e, InSector, 0) ==
            ecs_get_target(world, crate, InSector, 0);
        const Position *eye = ecs_get(world, e, Position), *p = ecs_get(world, crate, Position);
        test_uint(ecs_get(world, e, Grabber)->held, crate);
        split += !same;
        if (same) {
            double way = hypot(p->x - eye->x, p->z - eye->z);
            test_assert(way > 0.7 && way < 1.4);
        }
    }

    box_input_key(world, key, false);
    grab_frames(world, 30);
    test_uint(ecs_get_target(world, e, InSector, 0), far);
    test_uint(ecs_get_target(world, crate, InSector, 0), far);

    return split;
}

void Grab_carries_through_a_warp(void) {
    ecs_entity_t e;
    ecs_world_t *world = grab_world(&e);
    test_int(ecs_script_run(world, "rooms", grab_rooms, NULL), 0);
    ecs_entity_t near = ecs_lookup(world, "near"), far = ecs_lookup(world, "far");
    ecs_entity_t crate = grab_box(world, RigidBodyDynamic, (vec3){ 5, 0.2f, 5.5f },
        (vec3){ 0.4f, 0.4f, 0.4f });
    ecs_entity_t actors[] = { e, crate };
    for (int32_t i = 0; i < 2; i ++) {
        ecs_add(world, actors[i], PortalActor);
        ecs_add_pair(world, actors[i], InSector, near);
    }

    ecs_set(world, e, Position, { 5, 1.7, 4 });
    ecs_set(world, e, Rotation, { -0.785f, GLM_PIf, 0 });
    grab_frames(world, 20);
    grab_key(world, KeyG, 2);
    test_uint(ecs_get(world, e, Grabber)->held, crate);
    ecs_set(world, e, Rotation, { 0, GLM_PIf, 0 });
    grab_frames(world, 30);

    // The crate goes first, then backwards the carrier does
    test_assert(grab_walk_through(world, e, crate, KeyW, far) > 5);
    test_assert(ecs_get(world, crate, Position)->x < ecs_get(world, e, Position)->x - 0.7);
    test_assert(grab_walk_through(world, e, crate, KeyS, near) > 5);
    test_assert(ecs_get(world, crate, Position)->z > ecs_get(world, e, Position)->z + 0.7);

    // Thrown while only the crate has passed, it flies on into the room
    box_input_key(world, KeyW, true);
    for (int32_t i = 0; i < 90 && ecs_get_target(world, crate, InSector, 0) == near; i ++) {
        ecs_progress(world, 1.0f / 60.0f);
    }

    box_input_key(world, KeyW, false);
    grab_key(world, KeyT, 20);
    test_uint(ecs_get_target(world, e, InSector, 0), near);
    test_uint(ecs_get(world, e, Grabber)->held, 0);
    test_uint(ecs_get_target(world, crate, InSector, 0), far);
    test_assert(ecs_get(world, crate, RigidBody)->velocity[0] < -3);
    ecs_fini(world);
}

/** Throw a crate at the gate that has a wall close behind it.
 *
 * @param open How far the gate is open
 * @param y Height of the crate, which is 0.6 wide
 * @param speed Its speed when it is thrown
 * @param at Receives the name of the room it is in after half a second, and its speed
 */
static void grab_throw_at_gate(
    float open,
    float y,
    float speed,
    const char **at,
    vec3 velocity)
{
    ecs_entity_t e;
    ecs_world_t *world = grab_world(&e);
    test_int(ecs_script_run(world, "rooms", grab_rooms, NULL), 0);
    test_int(ecs_script_run(world, "wall", "using box.transform\nusing box.geometry\n"
        "using box.physics\nnear { wall {\n"
        "  Position: {5, 1.5, 10.6}; Box: {10, 3, 1}; RigidBody: {kind: Static}\n"
        "} }\n", NULL), 0);
    ecs_entity_t near = ecs_lookup(world, "near"), far = ecs_lookup(world, "far");
    ecs_entity_t crate = grab_box(world, RigidBodyDynamic, (vec3){ 5, y, 8 },
        (vec3){ 0.6f, 0.6f, 0.6f });
    ecs_add(world, crate, PortalActor);
    ecs_add_pair(world, crate, InSector, near);
    ecs_set(world, ecs_lookup(world, "gate"), PortalCover, { .open = open });
    grab_frames(world, 2);
    RigidBody *rb = ecs_get_mut(world, crate, RigidBody);
    glm_vec3_copy((vec3){ 0, 1.5f, speed }, rb->velocity);
    ecs_modified(world, crate, RigidBody);
    grab_frames(world, 30);
    *at = ecs_get_target(world, crate, InSector, 0) == far ? "far" : "near";
    glm_vec3_copy(ECS_CONST_CAST(float*, ecs_get(world, crate, RigidBody)->velocity), velocity);
    ecs_fini(world);
}

void Grab_throws_through_a_warp_before_a_wall(void) {
    const char *at;
    vec3 v;
    grab_throw_at_gate(1, 1.2f, 9, &at, v);
    test_str(at, "far");
    test_assert(v[0] < -8.9f);

    grab_throw_at_gate(1, 1.2f, 5, &at, v);
    test_str(at, "far");
    test_assert(v[0] < -4.9f);

    /* The wall is there while the gate is shut */
    grab_throw_at_gate(0, 1.2f, 9, &at, v);
    test_str(at, "near");
}

void Grab_charge_throws_farther(void) {
    double distance[2];
    for (int32_t i = 0; i < 2; i ++) {
        ecs_entity_t e;
        ecs_world_t *world = grab_world(&e);
        ecs_entity_t crate = grab_crate(world);
        grab_frames(world, 10);
        grab_key(world, KeyG, 2);
        grab_key(world, KeyD, 30);
        box_input_key(world, KeyT, true);
        grab_frames(world, i ? 90 : 20);
        test_assert(fabsf(ecs_get(world, e, Grabber)->charge - (i ? 1.0f : 20.0f / 60)) < 0.02f);
        test_uint(ecs_get(world, e, Grabber)->held, crate);
        box_input_key(world, KeyT, false);
        grab_frames(world, 2);
        test_uint(ecs_get(world, e, Grabber)->held, 0);
        test_flt(ecs_get(world, e, Grabber)->charge, 0);
        grab_frames(world, 90);
        distance[i] = ecs_get(world, e, Position)->z - ecs_get(world, crate, Position)->z;
        ecs_fini(world);
    }

    test_assert(distance[0] > 3);
    test_assert(distance[1] > distance[0] * 2);
}

void Grab_throws_joined_bodies(void) {
    ecs_entity_t e;
    ecs_world_t *world = grab_world(&e);
    ecs_entity_t crate = grab_crate(world);
    ecs_entity_t load = ecs_new_w_pair(world, EcsChildOf, crate);
    ecs_set(world, load, Position, { 0, 1, 0 });
    ecs_set(world, load, Box, { 0.5f, 0.5f, 0.5f });
    ecs_set(world, load, BallJoint, { .swing = 1, .twist = 1 });
    ecs_set(world, load, RigidBody, { .density = 10000 });
    grab_frames(world, 10);
    grab_key(world, KeyG, 2);
    test_uint(ecs_get(world, e, Grabber)->held, crate);
    grab_key(world, KeyT, 70);
    grab_frames(world, 20);
    test_assert(ecs_get(world, load, WorldTransform)->position[2] < -5);
    ecs_fini(world);
}

void Grab_shares_key_with_use(void) {
    ecs_entity_t e;
    ecs_world_t *world = grab_world(&e);
    ecs_entity_t crate = grab_crate(world);
    ecs_entity_t actions = ecs_get(world, e, FirstPersonController)->actions;
    ecs_set(world, ecs_lookup_child(world, actions, "Use"), Binding, { .key = KeyG });
    grab_frames(world, 10);
    grab_key(world, KeyG, 2);
    test_uint(ecs_get(world, e, Grabber)->held, crate);

    ecs_entity_t cart = grab_box(world, RigidBodyDynamic, (vec3){ 1.6f, 1, 0 },
        (vec3){ 1, 2, 1 });
    ecs_set(world, cart, DriveSeat, { .exit = { -1.6f, -1, 0 }, .reach = 2.5f });
    grab_frames(world, 10);
    grab_key(world, KeyG, 2);
    test_uint(ecs_get(world, e, Grabber)->held, 0);
    test_uint(ecs_get(world, e, FirstPersonController)->seat, 0);
    grab_key(world, KeyG, 2);
    test_uint(ecs_get(world, e, FirstPersonController)->seat, cart);
    test_uint(ecs_get(world, e, Grabber)->held, 0);

    grab_frames(world, 30);
    ecs_get_mut(world, cart, DriveSeat)->look[1] = -1.5708f;
    grab_key(world, KeyG, 30);
    test_uint(ecs_get(world, e, FirstPersonController)->seat, 0);
    test_uint(ecs_get(world, e, Grabber)->held, 0);
    ecs_fini(world);
}

void Grab_static_and_far_stay(void) {
    ecs_entity_t e;
    ecs_world_t *world = grab_world(&e);
    grab_box(world, RigidBodyDynamic, (vec3){ 0, 1, -5 }, (vec3){ 1, 2, 1 });

    grab_frames(world, 10);
    grab_key(world, KeyG, 2);
    test_uint(ecs_get(world, e, Grabber)->held, 0);
    grab_box(world, RigidBodyStatic, (vec3){ 0, 1, -2 }, (vec3){ 1, 2, 1 });
    grab_frames(world, 2);
    grab_key(world, KeyG, 2);
    test_uint(ecs_get(world, e, Grabber)->held, 0);

    ecs_fini(world);
}

void Grab_wheel_lifts_its_car(void) {
    ecs_entity_t e;
    ecs_world_t *world = grab_world(&e);
    ecs_entity_t car = grab_box(world, RigidBodyDynamic, (vec3){ 0, 0.8f, -5 },
        (vec3){ 1.4f, 0.4f, 3.6f });
    for (int32_t i = 0; i < 4; i ++) {
        ecs_entity_t wheel = ecs_new_w_pair(world, EcsChildOf, car);
        ecs_set(world, wheel, Position, { i % 2 ? 0.9 : -0.9, 0, i < 2 ? 1.6 : -1.6 });
        ecs_set(world, wheel, Sphere, { .segments = 12, .radius = 0.4f });
        ecs_add(world, wheel, Wheel);
    }

    ecs_set(world, e, Position, { 0.9, 1.7, -1 });
    ecs_set(world, e, Rotation, { -0.55f, 0, 0 });
    grab_frames(world, 30);
    grab_key(world, KeyG, 2);
    test_uint(ecs_get(world, e, Grabber)->held, car);
    ecs_set(world, e, Rotation, { 0.3f, 0, 0 });
    grab_frames(world, 90);
    test_assert(ecs_get(world, car, Position)->y > 2);

    ecs_fini(world);
}

void Grab_held_body_does_not_block(void) {
    ecs_entity_t e;
    ecs_world_t *world = grab_world(&e);
    grab_crate(world);

    grab_frames(world, 10);
    grab_key(world, KeyG, 2);
    grab_key(world, KeyS, 30);
    double z = ecs_get(world, e, Position)->z;
    ecs_set(world, e, Rotation, { -1.5f, 0, 0 });
    grab_frames(world, 60);
    test_assert(ecs_get(world, e, Grabber)->held != 0);
    test_assert(fabs(ecs_get(world, e, Position)->y - 1.7) < 0.01);
    test_assert(fabs(ecs_get(world, e, Position)->z - z) < 0.01);
    grab_key(world, KeyS, 60);
    test_assert(ecs_get(world, e, Position)->z - z > 3.8);
    test_assert(fabs(ecs_get(world, e, Position)->y - 1.7) < 0.01);

    ecs_fini(world);
}

void Grab_released_below_feet(void) {
    for (int32_t i = 0; i < 2; i ++) {
        ecs_entity_t e;
        ecs_world_t *world = grab_world(&e);
        grab_crate(world);
        grab_frames(world, 10);
        grab_key(world, KeyG, 2);
        grab_key(world, KeyS, 30);
        ecs_set(world, e, Rotation, { -1.5f, 0, 0 });
        grab_frames(world, 60);
        grab_key(world, i ? KeyT : KeyG, 30);
        test_uint(ecs_get(world, e, Grabber)->held, 0);
        double top = 0, z = ecs_get(world, e, Position)->z;
        box_input_key(world, KeyS, true);
        for (int32_t k = 0; k < 90; k ++) {
            grab_frames(world, 1);
            top = fmax(top, ecs_get(world, e, Position)->y);
        }

        test_assert(ecs_get(world, e, Position)->z - z > 5);
        test_assert(top < 2.3);
        test_assert(fabs(ecs_get(world, e, Position)->y - 1.7) < 0.01);
        ecs_fini(world);
    }
}

void Grab_lets_go(void) {
    ecs_entity_t e;
    ecs_world_t *world = grab_world(&e);
    ecs_entity_t crate = grab_crate(world);

    grab_frames(world, 10);
    grab_key(world, KeyG, 2);
    ecs_delete(world, crate);
    grab_frames(world, 2);
    test_uint(ecs_get(world, e, Grabber)->held, 0);

    crate = grab_box(world, RigidBodyDynamic, (vec3){ 0, 1.65f, -2 }, (vec3){ 0.5f, 0.5f, 0.5f });
    grab_frames(world, 5);
    grab_key(world, KeyG, 2);
    test_uint(ecs_get(world, e, Grabber)->held, crate);
    ecs_entity_t seat = grab_box(world, RigidBodyDynamic, (vec3){ 2, 0.5f, 0 }, (vec3){ 1, 1, 1 });
    ecs_add(world, seat, DriveSeat);
    grab_frames(world, 2);
    grab_key(world, KeyE, 2);
    test_uint(ecs_get(world, e, FirstPersonController)->seat, seat);
    test_uint(ecs_get(world, e, Grabber)->held, 0);

    ecs_fini(world);
}

void Grab_heavy_stays(void) {
    ecs_entity_t e;
    ecs_world_t *world = grab_world(&e);
    ecs_entity_t crate = grab_crate(world);

    /* The crate has 37.5 */
    ecs_get_mut(world, e, Grabber)->mass = 30;
    grab_frames(world, 10);
    grab_key(world, KeyG, 2);
    test_uint(ecs_get(world, e, Grabber)->held, 0);

    ecs_get_mut(world, e, Grabber)->mass = 40;
    grab_key(world, KeyG, 2);
    test_uint(ecs_get(world, e, Grabber)->held, crate);

    ecs_fini(world);
}
