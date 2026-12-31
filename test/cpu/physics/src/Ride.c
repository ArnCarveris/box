/**
 * @file Ride.c
 * @brief Bodies that float, fly and keep their balance: Buoyancy, Propeller, Rotor, Wing, Balance.
 */

#include <box.h>
#include <bake_test.h>
#include "../../../../src/physics/physics.h"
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

/** Add a wing to a body.
 *
 * @param world The world
 * @param body The body
 * @param place Where it is on the body
 * @param rotation Its rotation on the body
 * @param wing The Wing
 */
static void ride_wing(
    ecs_world_t *world,
    ecs_entity_t body,
    const vec3 place,
    const vec3 rotation,
    const Wing *wing)
{
    ecs_entity_t e = ecs_new_w_pair(world, EcsChildOf, body);
    ecs_set(world, e, Position, { place[0], place[1], place[2] });
    ecs_set(world, e, Rotation, { rotation[0], rotation[1], rotation[2] });
    ecs_set_ptr(world, e, Wing, wing);
}

/** Add a propeller that pushes to the front to a body.
 *
 * @param world The world
 * @param body The body
 * @param place Where it is on the body
 * @param rotor The Rotor
 * @param advance Distance it screws itself ahead by per turn
 * @param power Power of its engine
 * @return Its entity
 */
static ecs_entity_t ride_propeller(
    ecs_world_t *world,
    ecs_entity_t body,
    const vec3 place,
    const Rotor *rotor,
    float advance,
    float power)
{
    ecs_entity_t e = ecs_new_w_pair(world, EcsChildOf, body);
    ecs_set(world, e, Position, { place[0], place[1], place[2] });
    ecs_set(world, e, Rotation, { GLM_PI_2f, 0, 0 });
    ecs_set_ptr(world, e, Rotor, rotor);
    ecs_set(world, e, Propeller, { .advance = advance, .power = power, .reverse = 0.5f });

    return e;
}

/** Create a boat of a quarter of the density of water with a V for a bottom and a motor at its
 * back.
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
    ecs_set(world, e, Buoyancy, { .size = { 1.8f, 0.8f, 4 }, .drag = { 0.3f, 4, 0.1f } });
    for (int32_t i = 0; i < 8; i ++) {
        float row = (float)(i / 2), side = i % 2 ? -1.0f : 1.0f, rise = 0.013f * row * row;
        ride_wing(world, e, (vec3){ 0.45f * side, rise - 0.3f, 1.15f * row - 1.4f },
            (vec3){ 0.02f - 0.03f * row - 0.005f * row * row, 0, 0.45f * side },
            &(Wing){ .span = 0.95f, .chord = 1.15f, .drag = 0.007f, .wet = true });
    }

    ecs_entity_t motor = ecs_entity(world, { .name = "motor", .parent = e });
    ecs_set(world, motor, Position, { 0, -0.6, -2.4 });
    ecs_set(world, motor, RigidBody, { .kind = RigidBodyNone });
    ride_wing(world, motor, (vec3){0}, (vec3){ 0, 0, GLM_PI_2f },
        &(Wing){ .span = 0.5f, .chord = 0.35f, .drag = 0.02f, .wet = true });
    ride_propeller(world, motor, (vec3){ 0, -0.15f, -0.2f }, &(Rotor){
        .radius = 0.2f, .chord = 0.15f, .blades = 3, .spin = 330, .drag = 0.02f, .wet = true
    }, 0.55f, 190000);

    return e;
}

/** Drive a boat.
 *
 * @param world The world
 * @param boat The boat
 * @param move Share of its power
 * @param turn Angle its motor is turned by, positive to steer to the left
 */
static void ride_boat_drive(
    ecs_world_t *world,
    ecs_entity_t boat,
    float move,
    float turn)
{
    ecs_set(world, boat, DriveControls, { .move = move });
    ecs_set(world, ecs_lookup_child(world, boat, "motor"), Rotation, { 0, -turn, 0 });
}

void Ride_boat_floats_and_steers(void) {
    for (int32_t i = 0; i < RIDE_RATES; i ++) {
        int32_t rate = ride_rates[i];
        ecs_world_t *world = ride_world(-20);
        ecs_entity_t boat = ride_boat(world, 1);
        vec3 axis;
        ecs_set(world, boat, Rotation, { 0.2f, 0, 0.6f });
        ride_run(world, rate, 8);
        test_assert(fabs(ecs_get(world, boat, Position)->y - 0.18) < 0.03);
        ride_axis(world, boat, 1, axis);
        test_assert(axis[1] > 0.999f);

        ride_boat_drive(world, boat, 1, 0);
        ride_run(world, rate, 5);
        test_assert(ecs_get(world, boat, DriveStatus)->speed > 8);
        ride_boat_drive(world, boat, 1, 0.35f);
        ride_run(world, rate, 1);
        ride_axis(world, boat, 2, axis);
        test_assert(axis[0] > 0.2f);
        ride_run(world, rate, 4);
        ride_axis(world, boat, 1, axis);
        test_assert(axis[1] > 0.8f);
        ecs_fini(world);
    }
}

void Ride_boat_stays_at_rest(void) {
    for (int32_t i = 0; i < RIDE_RATES; i ++) {
        ecs_world_t *world = ride_world(-20);
        ecs_entity_t boat = ride_boat(world, 0.18);
        ride_run(world, ride_rates[i], 5);
        Position moored = *ecs_get(world, boat, Position);
        ride_run(world, ride_rates[i], 20);
        const Position *now = ecs_get(world, boat, Position);
        test_assert(hypot(now->x - moored.x, now->z - moored.z) < 0.05);
        test_assert(glm_vec3_norm((float*)ecs_get(world, boat, RigidBody)->velocity) < 0.01f);
        ecs_fini(world);
    }
}

void Ride_dry_body_sleeps(void) {
    ecs_world_t *world = ride_world(5);
    ecs_entity_t e = ride_body(world, 5.5, (vec3){ 1, 1, 1 }, 200);
    ecs_set(world, e, Buoyancy, { .size = { 1, 1, 1 } });
    ride_run(world, 60, 5);
    test_bool(b3Body_IsAwake(ecs_get(world, e, PhysicsBody)->id), false);
    ecs_fini(world);
}

void Ride_body_on_floats(void) {
    ecs_world_t *world = ride_world(-20);
    double height[2];
    ecs_entity_t e = 0;
    for (int32_t i = 0; i < 2; i ++) {
        e = ecs_new(world);
        ecs_set(world, e, Position, { 10.0 * i, 0.5 + i, 0 });
        ecs_set(world, e, Rotation, { 0.2f, 0, 0.2f });
        ecs_set(world, e, Box, { 2, 0.4f, 3 });
        ecs_set(world, e, RigidBody, { .density = 200 });
        ecs_set(world, e, Buoyancy, {
            .size = { 2, 0.6f, 3 }, .drag = { 4, 40, 2 }, .place = { 0, i ? -1.0f : 0, 0 }
        });
        ride_run(world, 60, 8);
        vec3 up;
        ride_axis(world, e, 1, up);
        test_assert(up[1] > 0.999f);
        height[i] = ecs_get(world, e, Position)->y;
    }

    test_assert(fabs(height[1] - height[0] - 1) < 0.02);
    ecs_get_mut(world, e, Buoyancy)->level = 1;
    ecs_modified(world, e, Buoyancy);
    ride_run(world, 60, 5);
    test_assert(fabs(ecs_get(world, e, Position)->y - height[1] - 1) < 0.02);
    ecs_fini(world);
}

void Ride_boat_leans_and_rises(void) {
    for (int32_t i = 0; i < RIDE_RATES; i ++) {
        int32_t rate = ride_rates[i];
        ecs_world_t *world = ride_world(-20);
        ecs_entity_t boat = ride_boat(world, 0.2);
        vec3 up, ahead, left;
        float bow = 0;
        ride_run(world, rate, 2);
        double still = ecs_get(world, boat, Position)->y;
        ride_boat_drive(world, boat, 1, 0);
        for (int32_t k = 0; k < 3 * rate; k ++) {
            ride_run(world, rate, 1.01f / (float)rate);
            ride_axis(world, boat, 2, ahead);
            bow = fmaxf(bow, ahead[1]);
        }

        test_assert(bow > 0.08f);
        ride_run(world, rate, 20);
        ride_axis(world, boat, 2, ahead);
        test_assert(ahead[1] < bow * 0.5f);
        test_assert(ecs_get(world, boat, Position)->y > still + 0.1);

        ride_boat_drive(world, boat, 1, 0.3f);
        ride_run(world, rate, 1);
        ride_axis(world, boat, 0, left);
        test_assert(left[1] < -0.15f);
        float least = 1;
        for (int32_t k = 0; k < 3 * rate; k ++) {
            ride_run(world, rate, 1.01f / (float)rate);
            ride_axis(world, boat, 0, left);
            least = fminf(least, -left[1]);
        }

        test_assert(least > 0.2f);
        ride_axis(world, boat, 1, up);
        test_assert(up[1] > 0.8f);
        ride_boat_drive(world, boat, 0, 0);
        ride_run(world, rate, 12);
        ride_axis(world, boat, 1, up);
        test_assert(up[1] > 0.995f);
        ecs_fini(world);
    }
}

void Ride_boat_falls_into_the_water(void) {
    for (int32_t i = 0; i < RIDE_RATES; i ++) {
        ecs_world_t *world = ride_world(-20);
        ecs_entity_t boat = ride_boat(world, 20);
        vec3 axis;
        double high = 0;
        ecs_set(world, boat, Rotation, { 0.2f, 0, 0.3f });
        ride_run(world, ride_rates[i], 2.5f);
        for (int32_t k = 0; k < 6 * ride_rates[i]; k ++) {
            ride_run(world, ride_rates[i], 1.01f / (float)ride_rates[i]);
            high = fmax(high, ecs_get(world, boat, Position)->y);
        }

        test_assert(high < 2);
        test_assert(fabs(ecs_get(world, boat, Position)->y - 0.18) < 0.05);
        test_assert(glm_vec3_norm(ecs_get_mut(world, boat, RigidBody)->angular_velocity) < 0.1f);
        ride_axis(world, boat, 1, axis);
        test_assert(axis[1] > 0.99f);
        ecs_fini(world);
    }
}

void Ride_impacts_and_splashes(void) {
    for (int32_t i = 0; i < RIDE_RATES; i ++) {
        /* Onto the floor, where it then lies still */
        ecs_world_t *world = ride_world(0);
        ecs_entity_t e = ride_body(world, 3.25, (vec3){ 0.5f, 0.5f, 0.5f }, 250);
        ecs_add(world, e, BodyImpacts);
        ride_run(world, ride_rates[i], 5);
        const BodyImpacts *hits = ecs_get(world, e, BodyImpacts);
        test_int(hits->hits, 1);
        test_int(hits->splashes, 0);
        test_assert(fabsf(hits->hit_speed - sqrtf(2 * 9.81f * 3)) < 0.5f);
        ecs_fini(world);

        /* Into the water: it may leap out and fall back, but floating it makes no splash */
        world = ride_world(-20);
        e = ride_body(world, 5.25, (vec3){ 0.5f, 0.5f, 0.5f }, 250);
        ecs_set(world, e, Buoyancy, { .size = { 0.5f, 0.5f, 0.5f }, .drag = { 2, 4, 2 } });
        ecs_add(world, e, BodyImpacts);
        ride_run(world, ride_rates[i], 1.2f);
        hits = ecs_get(world, e, BodyImpacts);
        test_int(hits->hits, 0);
        test_int(hits->splashes, 1);
        test_assert(fabsf(hits->splash_speed - sqrtf(2 * 9.81f * 5)) < 1);
        ride_run(world, ride_rates[i], 10);
        int32_t splashes = ecs_get(world, e, BodyImpacts)->splashes;
        test_assert(splashes < 6);
        ride_run(world, ride_rates[i], 5);
        test_int(ecs_get(world, e, BodyImpacts)->splashes, splashes);
        test_int(ecs_get(world, e, BodyImpacts)->hits, 0);
        ecs_fini(world);
    }
}

void Ride_wet_propeller_needs_water(void) {
    ecs_world_t *world = ride_world(5);
    ecs_entity_t boat = ride_boat(world, 5.4);
    ride_boat_drive(world, boat, 1, 0);
    ride_run(world, 60, 2);
    test_assert(fabs(ecs_get(world, boat, Position)->z) < 0.01);

    ecs_fini(world);
}

void Ride_propeller_without_size(void) {
    ecs_world_t *world = ride_world(-20);
    ecs_entity_t e = ride_body(world, 0, (vec3){ 1, 1, 1 }, 100);
    ride_propeller(world, e, (vec3){0}, &(Rotor){0}, 0, 0);
    ecs_set(world, e, DriveControls, { .move = 1 });
    ride_run(world, 60, 1);
    test_assert(fabs(ecs_get(world, e, Position)->y + 4.9) < 0.2);

    ecs_fini(world);
}

/** Get the thrust of a propeller with a radius of 0.8 and an engine of 45 kW, once it has its spin.
 *
 * @param rate Frames per second
 * @param speed Speed of the body forward
 * @param move Share of the power
 * @return The force forward
 */
static float ride_thrust(
    int32_t rate,
    float speed,
    float move)
{
    ecs_world_t *world = ride_world(-20);
    ecs_singleton_set(world, PhysicsWorld, { .gravity = {0} });
    ecs_entity_t e = ride_body(world, 0, (vec3){ 2, 2, 2 }, 300);
    ride_propeller(world, e, (vec3){0}, &(Rotor){
        .radius = 0.8f, .chord = 0.14f, .blades = 2, .spin = 280, .drag = 0.012f
    }, 1.5f, 45000);
    ecs_set(world, e, DriveControls, { .move = move });
    ecs_get_mut(world, e, RigidBody)->velocity[2] = speed;
    ecs_modified(world, e, RigidBody);
    ride_run(world, rate, 3);
    float before = ecs_get(world, e, RigidBody)->velocity[2];
    ride_run(world, rate, 2);
    float result = (ecs_get(world, e, RigidBody)->velocity[2] - before) * 2400 / 2;
    ecs_fini(world);

    return result;
}

void Ride_propeller_pushes_by_its_power(void) {
    float ideal = cbrtf(2 * 1.225f * GLM_PIf * 0.64f * 45000 * 45000);
    for (int32_t i = 0; i < RIDE_RATES; i ++) {
        float still = ride_thrust(ride_rates[i], 0, 1), fast = ride_thrust(ride_rates[i], 40, 1);
        test_assert(still > 0.5f * ideal && still < ideal);
        test_assert(fast < 0.7f * still);
        test_assert(fast * 40 > 0.6f * 45000 && fast * 40 < 45000);
        test_assert(fabsf(ride_thrust(ride_rates[i], 0, 0.5f) / still - 0.63f) < 0.08f);
        float back = ride_thrust(ride_rates[i], 0, -1);
        test_assert(back < -0.1f * still && back > -still);
        test_assert(fabsf(ride_thrust(ride_rates[i], 40, 0)) < 0.1f * fast);
    }
}

/** Add a rotor to a body.
 *
 * @param world The world
 * @param body The body
 * @param place Where it is on the body
 * @param roll Its rotation about the Z axis of the body
 * @param rotor The Rotor
 */
static void ride_rotor(
    ecs_world_t *world,
    ecs_entity_t body,
    const vec3 place,
    float roll,
    const Rotor *rotor)
{
    ecs_entity_t e = ecs_new_w_pair(world, EcsChildOf, body);
    ecs_set(world, e, Position, { place[0], place[1], place[2] });
    ecs_set(world, e, Rotation, { 0, 0, roll });
    ecs_set_ptr(world, e, Rotor, rotor);
}

/** Create a helicopter with a rotor that lifts and one at its tail.
 *
 * @param world The world
 * @param y Its height
 * @return The helicopter
 */
static ecs_entity_t ride_helicopter(
    ecs_world_t *world,
    double y)
{
    ecs_entity_t e = ride_body(world, y, (vec3){ 1.5f, 1.5f, 4 }, 80);
    ride_rotor(world, e, (vec3){ 0, 1.7f, 0 }, 0, &(Rotor){
        .radius = 4, .chord = 0.26f, .blades = 4, .spin = 45, .pitch = 0.08f, .drag = 0.01f });
    ride_rotor(world, e, (vec3){ 0, 0.8f, -4.7f }, GLM_PI_2f, &(Rotor){
        .radius = 0.65f, .chord = 0.12f, .blades = 4, .spin = 300, .drag = 0.01f });
    ecs_set(world, e, RotorPilot, { .speed = 25, .climb = 5, .tilt = 0.35f, .turn = 1 });

    return e;
}

void Ride_rotor_lifts_by_its_pitch(void) {
    float slope = 0.5f * 1.225f * 2 * GLM_PIf * 100 / 102 * 4 * 0.26f * 45 * 45 * 64;
    float flux = 2 * 1.225f * GLM_PIf * 16;
    for (int32_t i = 0; i < RIDE_RATES; i ++) {
        for (int32_t way = 1; way >= -1; way -= 2) {
            ecs_world_t *world = ride_world(-20);
            ecs_singleton_set(world, PhysicsWorld, { .gravity = {0} });
            ecs_entity_t e = ride_body(world, 0, (vec3){ 10, 10, 10 }, 50);
            ride_rotor(world, e, (vec3){0}, 0, &(Rotor){ .radius = 4, .chord = 0.26f,
                .blades = 4, .spin = 45 * (float)way, .pitch = 0.1f, .drag = 0.01f });
            ride_run(world, ride_rates[i], 1);
            float before = ecs_get(world, e, RigidBody)->velocity[1];
            ride_run(world, ride_rates[i], 0.41f);
            const RigidBody *body = ecs_get(world, e, RigidBody);
            float climb = (body->velocity[1] + before) / 2, expected = 5000;
            float force = (body->velocity[1] - before) * 5e4f / 0.4f;
            for (int32_t k = 0; k < 50; k ++) {
                float wake = sqrtf(expected / flux);
                expected = (expected + slope * (0.1f / 3 - (wake + climb) / (45 * 4) / 2)) / 2;
            }

            test_assert(fabsf(force / expected - 1) < 0.06f);
            test_assert((float)way * body->angular_velocity[1] < 0);
            ecs_fini(world);
        }
    }
}

void Ride_rotor_descends_through_its_wake(void) {
    for (int32_t i = 0; i < RIDE_RATES; i ++) {
        int32_t rate = ride_rates[i];
        ecs_world_t *world = ride_world(0);
        ecs_entity_t e = ride_helicopter(world, 150);
        vec3 axis;
        ecs_set(world, e, RotorPilot, { .speed = 25, .climb = 8, .tilt = 0.35f, .turn = 1 });
        ecs_set(world, e, DriveControls, { .lift = -1, .driven = 1 });
        ride_run(world, rate, 4);
        for (int32_t k = 0; k < 6 * rate; k ++) {
            ride_run(world, rate, 1.01f / (float)rate);
            test_assert(fabsf(ecs_get(world, e, RigidBody)->velocity[1] + 8) < 1.5f);
        }

        ride_axis(world, e, 1, axis);
        test_assert(axis[1] > 0.95f);
        ecs_set(world, e, DriveControls, { .driven = 1 });
        ride_run(world, rate, 4);
        test_assert(fabsf(ecs_get(world, e, RigidBody)->velocity[1]) < 0.5f);
        ecs_fini(world);
    }
}

void Ride_rotor_flies_and_lands(void) {
    for (int32_t i = 0; i < RIDE_RATES; i ++) {
        int32_t rate = ride_rates[i];
        ecs_world_t *world = ride_world(0);
        ecs_entity_t e = ride_helicopter(world, 0.75);
        vec3 axis;
        ecs_set(world, e, Position, { 0, 0.75, -150 });
        ride_run(world, rate, 2);
        test_assert(!ecs_get(world, e, RotorPilot)->running);
        test_assert(ecs_get(world, e, Position)->y < 0.8);

        ecs_set(world, e, DriveControls, { .lift = 1, .driven = 1 });
        ride_run(world, rate, 4);
        double y = ecs_get(world, e, Position)->y;
        test_assert(ecs_get(world, e, RotorPilot)->running);
        test_assert(y > 15 && y < 25);
        ride_axis(world, e, 2, axis);
        test_assert(axis[2] > 0.9f);
        ecs_set(world, e, DriveControls, { .lift = -1, .driven = 1 });
        ride_run(world, rate, 0.1f);
        test_assert(ecs_get(world, e, RotorPilot)->running);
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
        test_assert(!ecs_get(world, e, RotorPilot)->running);
        test_assert(fabs(ecs_get(world, e, Position)->y - 0.75) < 0.05);
        ride_axis(world, e, 1, axis);
        test_assert(axis[1] > 0.99f);
        ecs_fini(world);
    }
}

void Ride_rotor_takes_off_after_held_down(void) {
    for (int32_t i = 0; i < RIDE_RATES; i ++) {
        int32_t rate = ride_rates[i];
        ecs_world_t *world = ride_world(0);
        ecs_entity_t e = ride_helicopter(world, 4);
        vec3 axis;
        ecs_set(world, e, DriveControls, { .lift = -1, .driven = 1 });
        ride_run(world, rate, 6);
        test_assert(ecs_get(world, e, Position)->y < 0.9);
        ecs_set(world, e, DriveControls, { .lift = 1, .driven = 1 });
        ride_run(world, rate, 2);
        test_assert(ecs_get(world, e, Position)->y > 6);
        ride_axis(world, e, 1, axis);
        test_assert(axis[1] > 0.95f);
        ecs_fini(world);
    }
}

/** Create a world with an airplane that flies forward, high up.
 *
 * @param e Receives the airplane
 * @param power Power of its engine, 14000 holds its speed
 * @param speed Its speed
 * @return The world
 */
static ecs_world_t* ride_plane(
    ecs_entity_t *e,
    float power,
    float speed)
{
    ecs_world_t *world = ride_world(0);
    *e = ride_body(world, 300, (vec3){ 6, 0.3f, 4 }, 22);
    ride_wing(world, *e, (vec3){ 0, 0, 0.1f }, (vec3){ -0.035f, 0, 0 },
        &(Wing){ .span = 9, .chord = 1.3f, .drag = 0.02f, .turn = 0.24f });
    ride_wing(world, *e, (vec3){ 0, 0, -3.4f }, (vec3){ -0.022f, 0, 0 },
        &(Wing){ .span = 3.2f, .chord = 0.8f, .drag = 0.015f, .lift = -0.25f, .wash = 0.3f });
    ride_wing(world, *e, (vec3){ 0, 0, -3.4f }, (vec3){ 0, 0, GLM_PI_2f },
        &(Wing){ .span = 1.1f, .chord = 0.8f, .drag = 0.015f, .yaw = 0.3f, .wash = 0.6f });
    ride_propeller(world, *e, (vec3){ 0, 0, 2 }, &(Rotor){
        .radius = 0.8f, .chord = 0.14f, .blades = 2, .spin = 280, .drag = 0.012f
    }, 1.5f, power);
    ecs_set(world, *e, DriveControls, { .move = 1 });
    ecs_get_mut(world, *e, RigidBody)->velocity[2] = speed;
    ecs_modified(world, *e, RigidBody);

    return world;
}

/** Get the force on a wing of 6 by 1 at an angle to the flow, without gravity.
 *
 * @param rate Frames per second
 * @param speed Speed of the flow
 * @param angle The angle
 * @param out Receives the force
 */
static void ride_wing_force(
    int32_t rate,
    float speed,
    float angle,
    vec3 out)
{
    ecs_world_t *world = ride_world(-20);
    ecs_singleton_set(world, PhysicsWorld, { .gravity = {0} });
    ecs_entity_t e = ride_body(world, 0, (vec3){ 2, 2, 2 }, 100);
    ride_wing(world, e, (vec3){0}, (vec3){ -angle, 0, 0 }, &(Wing){ .span = 6, .chord = 1 });
    ecs_get_mut(world, e, RigidBody)->velocity[2] = speed;
    ecs_modified(world, e, RigidBody);
    ecs_progress(world, 1.0f / (float)rate);
    glm_vec3_sub(ecs_get_mut(world, e, RigidBody)->velocity, (vec3){ 0, 0, speed }, out);
    glm_vec3_scale(out, 800 * (float)rate, out);
    ecs_fini(world);
}

void Ride_wing_lifts_by_its_angle(void) {
    float slope = 2 * GLM_PIf * 6 / 8;
    for (int32_t i = 0; i < RIDE_RATES; i ++) {
        vec3 slow, fast, down, best, stalled, flat;
        ride_wing_force(ride_rates[i], 20, 0.1f, slow);
        ride_wing_force(ride_rates[i], 40, 0.1f, fast);
        ride_wing_force(ride_rates[i], 20, -0.1f, down);
        ride_wing_force(ride_rates[i], 20, 0.27f, best);
        ride_wing_force(ride_rates[i], 20, 0.5f, stalled);
        ride_wing_force(ride_rates[i], 20, GLM_PI_2f, flat);
        float push = 0.6125f * 400 * 6;
        test_assert(fabsf(slow[1] / (push * slope * 0.1f) - 1) < 0.05f);
        test_assert(fabsf(fast[1] / slow[1] - 4) < 0.2f);
        test_assert(fabsf(down[1] + slow[1]) < 0.05f * slow[1]);
        test_assert(slow[2] < 0 && slow[2] > -0.1f * slow[1]);
        test_assert(fabsf(best[1] / (push * 1.27f) - 1) < 0.06f);
        test_assert(stalled[1] < 0.75f * best[1]);
        test_assert(stalled[2] < 3 * best[2]);
        test_assert(fabsf(flat[2] / (push * 2) + 1) < 0.1f);
        test_assert(fabsf(flat[1]) < 0.05f * push);
    }
}

void Ride_wings_fly_steadily(void) {
    for (int32_t i = 0; i < RIDE_RATES; i ++) {
        ecs_entity_t e;
        ecs_world_t *world = ride_plane(&e, 11000, 34);
        vec3 axis;
        glm_vec3_copy((vec3){ -0.5f, 0.3f, 0 }, ecs_get_mut(world, e, RigidBody)->angular_velocity);
        ecs_modified(world, e, RigidBody);
        ride_run(world, ride_rates[i], 5);
        RigidBody *body = ecs_get_mut(world, e, RigidBody);
        test_assert(glm_vec3_norm(body->angular_velocity) < 0.1f);
        ride_axis(world, e, 2, axis);
        test_assert(glm_vec3_dot(axis, body->velocity) > 0.998f * glm_vec3_norm(body->velocity));
        ride_run(world, ride_rates[i], 10);
        ride_axis(world, e, 1, axis);
        test_assert(axis[1] > 0.95f);
        test_assert(fabsf(glm_vec3_norm(ecs_get_mut(world, e, RigidBody)->velocity) - 34) < 4);
        test_assert(fabs(ecs_get(world, e, Position)->y - 300) < 40);
        ecs_fini(world);
    }
}

void Ride_wings_roll_around(void) {
    for (int32_t i = 0; i < RIDE_RATES; i ++) {
        int32_t rate = ride_rates[i];
        for (int32_t way = 1; way >= -1; way -= 2) {
            ecs_entity_t e;
            ecs_world_t *world = ride_plane(&e, 14000, 38);
            vec3 axis;
            float least = 1, most = -1;
            ecs_set(world, e, DriveControls, { .move = 1, .turn = (float)way });
            ride_run(world, rate, 0.2f);
            ride_axis(world, e, 0, axis);
            test_assert((float)way * axis[1] < -0.1f);
            for (int32_t k = 0; k < 3 * rate; k ++) {
                ride_run(world, rate, 1.01f / (float)rate);
                ride_axis(world, e, 1, axis);
                least = fminf(least, axis[1]);
                most = least < -0.9f ? fmaxf(most, axis[1]) : most;
            }

            test_assert(least < -0.9f);
            test_assert(most > 0.8f);
            test_assert(glm_vec3_norm(ecs_get_mut(world, e, RigidBody)->angular_velocity) < 5);
            ecs_set(world, e, DriveControls, { .move = 1 });
            ride_run(world, rate, 1);
            test_assert(glm_vec3_norm(ecs_get_mut(world, e, RigidBody)->angular_velocity) < 0.5f);
            ecs_fini(world);
        }
    }
}

void Ride_wings_loop(void) {
    for (int32_t i = 0; i < RIDE_RATES; i ++) {
        int32_t rate = ride_rates[i];
        for (int32_t way = 1; way >= -1; way -= 2) {
            ecs_entity_t e;
            ecs_world_t *world = ride_plane(&e, 75000, 38);
            vec3 axis;
            float least = 1, most = -1;
            double high = 0;
            ecs_set(world, e, DriveControls, { .move = 1, .lift = (float)way });
            for (int32_t k = 0; k < 6 * rate; k ++) {
                ride_run(world, rate, 1.01f / (float)rate);
                ride_axis(world, e, 1, axis);
                least = fminf(least, axis[1]);
                most = least < -0.95f ? fmaxf(most, axis[1]) : most;
                high = fmax(high, (double)way * (ecs_get(world, e, Position)->y - 300));
            }

            test_assert(least < -0.95f);
            test_assert(most > 0.95f);
            test_assert(high > 15);
            ecs_fini(world);
        }
    }
}

void Ride_fin_turns_with_rudder(void) {
    for (int32_t i = 0; i < RIDE_RATES; i ++) {
        ecs_entity_t e;
        ecs_world_t *world = ride_plane(&e, 14000, 38);
        vec3 axis;
        ecs_set(world, e, DriveControls, { .move = 1, .yaw = 1 });
        ride_run(world, ride_rates[i], 1);
        ride_axis(world, e, 2, axis);
        test_assert(axis[0] > 0.15f);
        ecs_fini(world);
    }
}

void Ride_wash_reaches_the_fin(void) {
    for (int32_t i = 0; i < RIDE_RATES; i ++) {
        ecs_entity_t e;
        ecs_world_t *world = ride_plane(&e, 75000, 0);
        ecs_singleton_set(world, PhysicsWorld, { .gravity = {0} });
        ecs_set(world, e, DriveControls, { .move = 1, .yaw = 1 });
        ride_run(world, ride_rates[i], 0.5f);
        float turn = ecs_get(world, e, RigidBody)->angular_velocity[1];
        ecs_fini(world);

        world = ride_plane(&e, 0, 0);
        ecs_singleton_set(world, PhysicsWorld, { .gravity = {0} });
        ecs_set(world, e, DriveControls, { .move = 1, .yaw = 1 });
        ride_run(world, ride_rates[i], 0.5f);
        test_assert(turn > 0.05f);
        test_assert(turn > 10 * fabsf(ecs_get(world, e, RigidBody)->angular_velocity[1]));
        ecs_fini(world);
    }
}

void Ride_slow_wings_sink(void) {
    for (int32_t i = 0; i < RIDE_RATES; i ++) {
        ecs_entity_t e;
        ecs_world_t *world = ride_plane(&e, 0, 8);
        ride_run(world, ride_rates[i], 1);
        test_assert(ecs_get(world, e, RigidBody)->velocity[1] < -4);
        ride_run(world, ride_rates[i], 6);
        test_assert(glm_vec3_norm(ecs_get_mut(world, e, RigidBody)->velocity) > 15);
        test_assert(ecs_get(world, e, RigidBody)->velocity[1] > -25);
        ecs_fini(world);
    }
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

/** Get the angle the front wheel of a bicycle is turned by.
 *
 * @param world The world
 * @param e Its frame
 * @return The angle in radians, positive to the left
 */
static float ride_steered(
    const ecs_world_t *world,
    ecs_entity_t e)
{
    vec3 left, ahead;
    ride_axis(world, ecs_lookup_child(world, e, "front"), 0, left);
    ride_axis(world, e, 2, ahead);

    return asinf(-glm_vec3_dot(left, ahead));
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
    ecs_set(world, e, Balance, { .lean = 0.6f, .speed = 6, .rate = 5, .height = 0.75f });
    for (int32_t i = 0; i < 2; i ++) {
        ecs_entity_t wheel = ecs_entity(world, { .name = i ? "back" : "front", .parent = e });
        ecs_set(world, wheel, Position, { 0, -0.4, i ? -0.55 : 0.55 });
        ecs_set(world, wheel, RigidBody, { .density = 300, .friction = 1.2f });
        ecs_set(world, wheel, Wheel, {
            .steer = i ? 0 : 0.4f, .spin = 25, .torque = i ? 110.0f : 0, .brake = 60,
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

/** Get how far a bicycle leans.
 *
 * @param world The world
 * @param e Its frame
 * @return The angle in radians, positive to the left
 */
static float ride_lean(
    const ecs_world_t *world,
    ecs_entity_t e)
{
    vec3 left;
    ride_axis(world, e, 0, left);

    return asinf(-left[1]);
}

void Ride_slow_bike_steers_its_wheel(void) {
    for (int32_t i = 0; i < RIDE_RATES; i ++) {
        ecs_world_t *world = ride_world(0);
        ecs_entity_t e = ride_bike(world);
        vec3 axis;
        ride_run(world, ride_rates[i], 2);
        test_assert(fabsf(ride_lean(world, e)) < 0.02f);
        ecs_set(world, e, DriveControls, { .move = 0.3f, .turn = 1 });
        ride_run(world, ride_rates[i], 2);
        test_assert(ecs_get(world, e, DriveStatus)->speed < 3);
        test_assert(ride_steered(world, e) > 0.3f);
        ride_axis(world, e, 2, axis);
        test_assert(axis[0] > 0.2f);
        ecs_fini(world);
    }
}

void Ride_fast_bike_steers_by_lean(void) {
    for (int32_t i = 0; i < RIDE_RATES; i ++) {
        int32_t rate = ride_rates[i];
        ecs_world_t *world = ride_world(0);
        ecs_entity_t e = ride_bike(world);
        vec3 axis;
        ecs_set(world, e, Position, { 0, 0.75, -100 });
        ecs_set(world, e, DriveControls, { .move = 1 });
        ride_run(world, rate, 7);
        test_assert(ecs_get(world, e, DriveStatus)->speed > 7);
        test_assert(fabsf(ride_lean(world, e)) < 0.05f);
        test_assert(fabs(ecs_get(world, e, Position)->x) < 0.5);

        ecs_set(world, e, DriveControls, { .move = 1, .turn = 1 });
        for (int32_t k = 0; k < 6; k ++) {
            ride_run(world, rate, 0.25f);
            test_assert(fabsf(ride_steered(world, e)) < 0.2f);
            test_assert(ecs_get(world, e, DriveStatus)->speed > 6);
        }

        test_assert(fabsf(ride_lean(world, e) - 0.6f) < 0.12f);
        ride_axis(world, e, 2, axis);
        float heading = atan2f(axis[0], axis[2]);
        test_assert(heading > 0.6f && heading < 2.4f);

        ecs_set(world, e, DriveControls, { .move = 1 });
        ride_run(world, rate, 1.5f);
        test_assert(fabsf(ride_lean(world, e)) < 0.05f);
        test_assert(fabsf(ride_steered(world, e)) < 0.03f);
        ecs_fini(world);
    }
}

void Ride_four_rotors_fly_and_turn(void) {
    for (int32_t i = 0; i < RIDE_RATES; i ++) {
        int32_t rate = ride_rates[i];
        ecs_world_t *world = ride_world(0);
        ecs_entity_t e = ride_body(world, 5, (vec3){ 0.7f, 0.2f, 0.7f }, 31);
        vec3 axis;
        for (int32_t k = 0; k < 4; k ++) {
            float x = k & 1 ? 0.42f : -0.42f, z = k & 2 ? 0.42f : -0.42f;
            ride_rotor(world, e, (vec3){ x, 0.115f, z }, 0, &(Rotor){ .radius = 0.2f,
                .chord = 0.04f, .blades = 2, .spin = x * z > 0 ? 500.0f : -500.0f,
                .pitch = 0.105f, .drag = 0.02f });
        }

        ecs_set(world, e, RotorPilot, {
            .speed = 3.2f, .climb = 2, .tilt = 0.4f, .turn = 3, .quick = 3 });

        /* It hovers, gets to its speed within a second and a half and stops as fast */
        ecs_set(world, e, DriveControls, { .driven = 1 });
        ride_run(world, rate, 3);
        test_assert(fabs(ecs_get(world, e, Position)->y - 5) < 0.8);
        ecs_set(world, e, DriveControls, { .move = 1, .driven = 1 });
        ride_run(world, rate, 1.51f);
        test_assert(ecs_get(world, e, RigidBody)->velocity[2] > 2.8f);
        ecs_set(world, e, DriveControls, { .driven = 1 });
        ride_run(world, rate, 1.51f);
        test_assert(fabsf(ecs_get(world, e, RigidBody)->velocity[2]) < 0.8f);

        /* It turns to either side by the drag of its blades and keeps its height and place */
        const Position at = *ecs_get(world, e, Position);
        for (int32_t way = 1; way >= -1; way -= 2) {
            ecs_set(world, e, DriveControls, { .turn = (float)way, .driven = 1 });
            ride_run(world, rate, 1.01f);
            test_assert((float)way * ecs_get(world, e, RigidBody)->angular_velocity[1] > 1);
            ecs_set(world, e, DriveControls, { .driven = 1 });
            ride_run(world, rate, 3);
            test_assert(fabsf(ecs_get(world, e, RigidBody)->angular_velocity[1]) < 0.5f);
        }

        const Position *p = ecs_get(world, e, Position);
        test_assert(fabs(p->y - at.y) < 1.2);
        test_assert(hypot(p->x - at.x, p->z - at.z) < 1.5);
        ride_axis(world, e, 1, axis);
        test_assert(axis[1] > 0.99f);

        ecs_set(world, e, DriveControls, { .lift = 1, .driven = 1 });
        ride_run(world, rate, 2.01f);
        test_assert(ecs_get(world, e, RigidBody)->velocity[1] > 1.5f);
        ecs_fini(world);
    }
}
