/**
 * @file Ride.c
 * @brief Bodies that float, fly and keep their balance: Buoyancy, Thruster, Rotor, Wing, Balance.
 */

#include <box.h>
#include <bake_test.h>
#include <math.h>

/** Frames per second the cases run at */
static const int32_t ride_rates[] = { 60, 15 };

/** Number of ride_rates */
#define RIDE_RATES (2)

/** Progress a world.
 *
 * @param world The world
 * @param rate Frames per second
 * @param seconds Seconds to run
 */
static void ride_run(
    ecs_world_t *world,
    int32_t rate,
    float seconds)
{
    for (int32_t i = 0; i < (int32_t)(seconds * (float)rate); i ++) {
        ecs_progress(world, 1.0f / (float)rate);
    }
}

/** Create a world with a wide floor.
 *
 * @param y Height of the floor
 * @return The world
 */
static ecs_world_t* ride_world(
    double y)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t floor = ecs_new(world);
    ecs_set(world, floor, Position, { 0, y - 0.5, 0 });
    ecs_set(world, floor, Box, { 400, 1, 400 });
    ecs_set(world, floor, RigidBody, { .kind = RigidBodyStatic, .friction = 0.8f });

    return world;
}

/** Create a box with a RigidBody at a height.
 *
 * @param world The world
 * @param y The height
 * @param size Its size
 * @param density Its density
 * @return The body
 */
static ecs_entity_t ride_body(
    ecs_world_t *world,
    double y,
    const vec3 size,
    float density)
{
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Position, { 0, y, 0 });
    ecs_set(world, e, Box, { size[0], size[1], size[2] });
    ecs_set(world, e, RigidBody, { .density = density, .friction = 0.3f });

    return e;
}

/** Get an axis of a body in the world.
 *
 * @param world The world
 * @param e The body
 * @param axis The axis
 * @param out Receives it
 */
static void ride_axis(
    const ecs_world_t *world,
    ecs_entity_t e,
    int32_t axis,
    vec3 out)
{
    const WorldTransform *t = ecs_get(world, e, WorldTransform);
    glm_vec3_copy(ECS_CONST_CAST(float*, t->basis[axis]), out);
}

/** Create a boat of a quarter of the density of water with a motor at its back.
 *
 * @param world The world
 * @param y Its height
 * @return The boat
 */
static ecs_entity_t ride_boat(
    ecs_world_t *world,
    double y)
{
    ecs_entity_t e = ride_body(world, y, (vec3){ 1.8f, 0.8f, 4.4f }, 250);
    ecs_set(world, e, Buoyancy, { .size = { 1.8f, 0.8f, 4.4f }, .drag = { 2, 3, 0.3f } });
    ecs_set(world, e, Thruster, {
        .place = { 0, -0.4f, -2.2f }, .force = 8000, .reverse = 0.5f, .steer = 0.5f, .wet = true
    });

    return e;
}

void Ride_boat_floats_and_steers(void) {
    for (int32_t i = 0; i < RIDE_RATES; i ++) {
        int32_t rate = ride_rates[i];
        ecs_world_t *world = ride_world(-20);
        ecs_entity_t boat = ride_boat(world, 1);
        vec3 axis;
        ecs_set(world, boat, Rotation, { 0.2f, 0, 0.6f });
        ride_run(world, rate, 8);
        test_assert(fabs(ecs_get(world, boat, Position)->y - 0.2) < 0.02);
        ride_axis(world, boat, 1, axis);
        test_assert(axis[1] > 0.999f);

        ecs_set(world, boat, DriveControls, { .move = 1 });
        ride_run(world, rate, 5);
        test_assert(ecs_get(world, boat, DriveStatus)->speed > 8);
        ecs_set(world, boat, DriveControls, { .move = 1, .turn = 1 });
        ride_run(world, rate, 1);
        ride_axis(world, boat, 2, axis);
        test_assert(axis[0] > 0.2f);
        ride_run(world, rate, 4);
        ride_axis(world, boat, 1, axis);
        test_assert(axis[1] > 0.8f);
        ecs_fini(world);
    }
}

void Ride_wet_thruster_needs_water(void) {
    ecs_world_t *world = ride_world(5);
    ecs_entity_t boat = ride_boat(world, 5.4);
    ecs_set(world, boat, DriveControls, { .move = 1 });
    ride_run(world, 60, 2);
    test_assert(fabs(ecs_get(world, boat, Position)->z) < 0.01);

    ecs_fini(world);
}

void Ride_rotor_flies_and_lands(void) {
    for (int32_t i = 0; i < RIDE_RATES; i ++) {
        int32_t rate = ride_rates[i];
        ecs_world_t *world = ride_world(0);
        ecs_entity_t e = ride_body(world, 0.75, (vec3){ 1.5f, 1.5f, 4 }, 120);
        vec3 axis;
        ecs_set(world, e, Position, { 0, 0.75, -150 });
        ecs_set(world, e, Rotor, { .speed = 25, .climb = 5, .tilt = 0.35f, .turn = 1 });
        ride_run(world, rate, 2);
        test_assert(!ecs_get(world, e, Rotor)->running);
        test_assert(ecs_get(world, e, Position)->y < 0.8);

        ecs_set(world, e, DriveControls, { .lift = 1, .driven = 1 });
        ride_run(world, rate, 4);
        double y = ecs_get(world, e, Position)->y;
        test_assert(ecs_get(world, e, Rotor)->running);
        test_assert(y > 15 && y < 25);
        ecs_set(world, e, DriveControls, { .lift = -1, .driven = 1 });
        ride_run(world, rate, 0.1f);
        test_assert(ecs_get(world, e, Rotor)->running);
        ecs_set(world, e, DriveControls, { .driven = 1 });
        ride_run(world, rate, 3);
        test_assert(fabs(ecs_get(world, e, Position)->y - y) < 2.5);
        y = ecs_get(world, e, Position)->y;

        ecs_set(world, e, DriveControls, { .move = 1, .driven = 1 });
        ride_run(world, rate, 8);
        test_assert(ecs_get(world, e, DriveStatus)->speed > 15);
        test_assert(fabs(ecs_get(world, e, Position)->y - y) < 2);
        test_assert(ecs_get(world, e, Position)->z > -90);
        ecs_set(world, e, DriveControls, { .turn = 1, .driven = 1 });
        ride_run(world, rate, 1);
        ride_axis(world, e, 2, axis);
        test_assert(axis[0] > 0.5f);

        ecs_set(world, e, DriveControls, { .brake = 1 });
        ride_run(world, rate, 12);
        test_assert(!ecs_get(world, e, Rotor)->running);
        test_assert(fabs(ecs_get(world, e, Position)->y - 0.75) < 0.05);
        ride_axis(world, e, 1, axis);
        test_assert(axis[1] > 0.99f);
        ecs_fini(world);
    }
}

void Ride_wing_flies_and_banks(void) {
    for (int32_t i = 0; i < RIDE_RATES; i ++) {
        int32_t rate = ride_rates[i];
        ecs_world_t *world = ride_world(0);
        ecs_entity_t e = ride_body(world, 100, (vec3){ 8, 0.3f, 5 }, 70);
        vec3 axis;
        ecs_set(world, e, Wing, { .speed = 16, .bank = 0.8f, .pitch = 0.4f, .drag = 0.15f });
        ecs_set(world, e, Thruster, { .force = 5500 });
        ecs_get_mut(world, e, RigidBody)->velocity[2] = 30;
        ecs_modified(world, e, RigidBody);
        ecs_set(world, e, DriveControls, { .move = 1 });
        ride_run(world, rate, 5);
        test_assert(fabs(ecs_get(world, e, Position)->y - 100) < 4);
        double y = ecs_get(world, e, Position)->y;
        ecs_set(world, e, DriveControls, { .move = 1, .lift = 1 });
        ride_run(world, rate, 3);
        test_assert(ecs_get(world, e, Position)->y > y + 15);

        ecs_set(world, e, DriveControls, { .move = 1, .turn = 1 });
        ride_run(world, rate, 3);
        ride_axis(world, e, 2, axis);
        test_assert(axis[0] > 0.3f);
        ride_axis(world, e, 1, axis);
        test_assert(axis[1] < 0.85f && axis[1] > 0.5f);
        ecs_set(world, e, DriveControls, { .move = 1 });
        ride_run(world, rate, 3);
        ride_axis(world, e, 1, axis);
        test_assert(axis[1] > 0.98f);
        ecs_fini(world);
    }
}

void Ride_slow_wing_sinks(void) {
    ecs_world_t *world = ride_world(0);
    ecs_entity_t e = ride_body(world, 60, (vec3){ 8, 0.3f, 5 }, 70);
    ecs_set(world, e, Wing, { .speed = 16, .bank = 0.8f, .pitch = 0.4f, .drag = 0.15f });
    ride_run(world, 60, 3);
    test_assert(ecs_get(world, e, Position)->y < 50);
    test_assert(ecs_get(world, e, DriveStatus)->speed > 3);

    ecs_fini(world);
}

void Ride_balance_stands_up(void) {
    for (int32_t i = 0; i < RIDE_RATES; i ++) {
        ecs_world_t *world = ride_world(0);
        ecs_entity_t still = ride_body(world, 0.5, (vec3){ 0.05f, 1, 1.5f }, 500);
        ecs_entity_t fallen = ride_body(world, 0.1, (vec3){ 0.05f, 1, 1.5f }, 500);
        ecs_entity_t loose = ride_body(world, 0.55, (vec3){ 0.05f, 1, 1.5f }, 500);
        vec3 axis;
        ecs_set(world, still, Balance, { .lean = 0.6f, .rate = 5, .height = 0.5f });
        ecs_set(world, fallen, Balance, { .lean = 0.6f, .rate = 5, .height = 0.5f });
        ecs_set(world, fallen, Position, { 5, 0.1, 0 });
        ecs_set(world, fallen, Rotation, { 0, 0, 1.5f });
        ecs_set(world, loose, Position, { -5, 0.55, 0 });
        ecs_set(world, loose, Rotation, { 0, 0, 0.2f });
        ride_run(world, ride_rates[i], 4);
        ride_axis(world, still, 1, axis);
        test_assert(axis[1] > 0.99f);
        ride_axis(world, fallen, 1, axis);
        test_assert(axis[1] > 0.99f);
        ride_axis(world, loose, 1, axis);
        test_assert(axis[1] < 0.3f);
        ecs_fini(world);
    }
}

/** Create a bicycle with the wheel in front steering and the one at the back driven.
 *
 * @param world The world
 * @return Its frame
 */
static ecs_entity_t ride_bike(
    ecs_world_t *world)
{
    ecs_entity_t e = ride_body(world, 0.75, (vec3){ 0.1f, 0.5f, 0.8f }, 2000);
    ecs_set(world, e, Balance, { .lean = 0.6f, .rate = 5, .height = 0.75f });
    for (int32_t i = 0; i < 2; i ++) {
        ecs_entity_t wheel = ecs_new_w_pair(world, EcsChildOf, e);
        ecs_set(world, wheel, Position, { 0, -0.4, i ? -0.55 : 0.55 });
        ecs_set(world, wheel, RigidBody, { .density = 300, .friction = 1.2f });
        ecs_set(world, wheel, Wheel, {
            .steer = i ? 0 : 0.4f, .spin = 25, .torque = i ? 60.0f : 0, .brake = 60,
            .suspension = 10, .damping = 2, .travel = 0.05f
        });
        ecs_entity_t tire = ecs_new_w_pair(world, EcsChildOf, wheel);
        ecs_set(world, tire, Rotation, { 0, 0, GLM_PI_2f });
        ecs_set(world, tire, Cylinder, {
            .segments = 32, .smooth = true, .length = 0.05f, .radius = 0.35f
        });
    }

    return e;
}

void Ride_bike_leans_into_curve(void) {
    for (int32_t i = 0; i < RIDE_RATES; i ++) {
        int32_t rate = ride_rates[i];
        ecs_world_t *world = ride_world(0);
        ecs_entity_t e = ride_bike(world);
        vec3 axis;
        ride_run(world, rate, 2);
        ride_axis(world, e, 1, axis);
        test_assert(axis[1] > 0.99f);
        ecs_set(world, e, DriveControls, { .move = 1 });
        ride_run(world, rate, 6);
        test_assert(ecs_get(world, e, DriveStatus)->speed > 5);
        ride_axis(world, e, 1, axis);
        test_assert(axis[1] > 0.98f);
        test_assert(fabs(ecs_get(world, e, Position)->x) < 0.5);

        ecs_set(world, e, DriveControls, { .move = 1, .turn = 0.4f });
        ride_run(world, rate, 1);
        ride_axis(world, e, 2, axis);
        test_assert(axis[0] > 0.15f);
        vec3 up, left = { axis[2], 0, -axis[0] };
        ride_axis(world, e, 1, up);
        test_assert(glm_vec3_dot(up, left) > 0.1f);
        ecs_fini(world);
    }
}
