/**
 * @file physics/rotor_pilot.c
 * @brief Flies bodies by the pitch of the blades of their rotors, as the driver asks.
 */

#include "physics.h"
#include <math.h>

/** Share of the way to the speed it is asked for that the body is to get per second */
#define BOX_PHYSICS_PILOT_SPEED_RATE (0.8f)

/** The same for its climb */
#define BOX_PHYSICS_PILOT_CLIMB_RATE (3.0f)

/** The same for the way it leans */
#define BOX_PHYSICS_PILOT_LEAN_RATE (3.0f)

/** Pitch of the blades per climb that is missing, in radians by units per second */
#define BOX_PHYSICS_PILOT_LIFT (0.015f)

/** The same per turn that is missing, in radians by radians per second */
#define BOX_PHYSICS_PILOT_YAW (0.16f)

/** Radians of cyclic pitch per turn that is missing */
#define BOX_PHYSICS_PILOT_TILT (0.04f)

/** Share of what is missing that the pilot learns to hold per second */
#define BOX_PHYSICS_PILOT_TRIM (1.5f)

/** Greatest pitch it adds to the blades of a rotor, in radians */
#define BOX_PHYSICS_PILOT_PITCH (0.25f)

/** Greatest one it adds on one side and takes from the other */
#define BOX_PHYSICS_PILOT_CYCLIC (0.12f)

/** Greatest slope it leans by against a steady push, such as of a rotor at the tail */
#define BOX_PHYSICS_PILOT_LEAN (0.15f)

/** Speed up or down below which a body without a driver that is not carried has landed */
#define BOX_PHYSICS_PILOT_STILL (1.0f)

/** Get the pitch for what is missing and learn what to hold.
 *
 * @param missing What is missing
 * @param gain Pitch for it
 * @param most Greatest pitch
 * @param dt Seconds to learn for
 * @param trim The pitch that is held, updated
 * @return The pitch
 */
static float box_pilot_pitch(
    float missing,
    float gain,
    float most,
    float dt,
    float *trim)
{
    *trim = glm_clamp(*trim + missing * gain * BOX_PHYSICS_PILOT_TRIM * dt, -most, most);

    return glm_clamp(*trim + missing * gain, -most, most);
}

/** Set the pitch of the blades for one body. It learns nothing while the body is to sink faster
 * than it falls, so not from the ground that holds it up.
 *
 * @param pilot The RotorPilot
 * @param state Its PhysicsPilot
 * @param controls Its controls
 * @param id The body
 * @param gravity Acceleration of gravity
 * @param dt Seconds of the step
 * @return Whether the rotors run, until the body has landed without a driver
 */
static bool box_pilot_steer(
    const RotorPilot *pilot,
    PhysicsPilot *state,
    const DriveControls *controls,
    b3BodyId id,
    float gravity,
    float dt)
{
    bool driven = controls->driven != 0;
    b3Quat q = b3Body_GetTransform(id).q;
    b3Vec3 v = b3Body_GetLinearVelocity(id), forward = b3RotateVector(q, b3Vec3_axisZ);
    forward.y = 0;
    forward = b3Normalize(forward);
    b3Vec3 left = b3Cross(b3Vec3_axisY, forward);
    float climb = (driven ? glm_clamp(controls->lift, -1, 1) : -1) * pilot->climb;
    float move = driven ? glm_clamp(controls->move, -1, 1) : 0;
    float side = driven ? glm_clamp(controls->side, -1, 1) : 0;
    float turn = driven ? glm_clamp(controls->turn, -1, 1) : 0;
    float rise = gravity + (climb - v.y) * BOX_PHYSICS_PILOT_CLIMB_RATE, learn = rise > 0 ? dt : 0;
    float quick = pilot->quick > 0 ? pilot->quick : 1;
    float most = gravity * tanf(pilot->tilt), hold = gravity * BOX_PHYSICS_PILOT_LEAN;
    b3Vec3 want = b3Sub(b3MulSV(move * pilot->speed, forward), v);
    want = b3Add(want, b3MulSV(side * pilot->speed, left));
    want.y = 0;
    want = b3MulSV(quick * BOX_PHYSICS_PILOT_SPEED_RATE, want);
    if (move == 0 && side == 0) {
        state->lean[0] = glm_clamp(state->lean[0] + b3Dot(want, left) * learn, -hold, hold);
        state->lean[1] = glm_clamp(state->lean[1] + b3Dot(want, forward) * learn, -hold, hold);
    }

    want = b3Add(want, b3MulSV(state->lean[0], left));
    want = b3Add(want, b3MulSV(state->lean[1], forward));
    float length = b3Length(want);
    want = length > most ? b3MulSV(most / length, want) : want;
    want.y = gravity;

    b3Vec3 up = b3InvRotateVector(q, b3Normalize(want)), w = b3Body_GetAngularVelocity(id);
    b3Vec3 rate = b3InvRotateVector(q, (b3Vec3){ 0, turn * pilot->turn, 0 });
    float angle = atan2f(hypotf(up.x, up.z), up.y), across = fmaxf(hypotf(up.x, up.z), 1e-4f);
    float lean = angle / across * quick * BOX_PHYSICS_PILOT_LEAN_RATE;
    rate = b3Sub(b3Add(rate, (b3Vec3){ up.z * lean, 0, -up.x * lean }), b3InvRotateVector(q, w));
    state->pitch = box_pilot_pitch(rate.x, BOX_PHYSICS_PILOT_TILT, BOX_PHYSICS_PILOT_CYCLIC, learn,
        &state->trim[0]);
    state->roll = box_pilot_pitch(rate.z, BOX_PHYSICS_PILOT_TILT, BOX_PHYSICS_PILOT_CYCLIC, learn,
        &state->trim[1]);
    state->yaw = box_pilot_pitch(rate.y, BOX_PHYSICS_PILOT_YAW, BOX_PHYSICS_PILOT_PITCH, learn,
        &state->trim[2]);
    state->lift = box_pilot_pitch(climb - v.y, BOX_PHYSICS_PILOT_LIFT, BOX_PHYSICS_PILOT_PITCH,
        learn, &state->trim[3]);

    return driven || rise > 0 || fabsf(v.y) > BOX_PHYSICS_PILOT_STILL;
}

void box_physics_pilots_steer(
    const ecs_world_t *world,
    const ecs_query_t *pilots,
    float dt)
{
    float gravity = box_physics_gravity(world);
    ecs_iter_t it = ecs_query_iter(world, pilots);
    while (ecs_query_next(&it)) {
        RotorPilot *pilot = ecs_field(&it, RotorPilot, 0);
        PhysicsPilot *state = ecs_field(&it, PhysicsPilot, 1);
        const PhysicsBody *body = ecs_field(&it, PhysicsBody, 2);
        const DriveControls *controls = ecs_field(&it, DriveControls, 3);
        for (int32_t i = 0; i < it.count; i ++) {
            b3BodyId id = body[i].id;
            bool valid = b3Body_IsValid(id), running = false;
            if (valid && controls[i].driven) {
                b3Body_SetAwake(id, true);
            }

            if (valid && gravity > 0 && b3Body_IsAwake(id)) {
                running = box_pilot_steer(&pilot[i], &state[i], &controls[i], id, gravity, dt);
            }

            if (!running) {
                state[i] = (PhysicsPilot){0};
            }

            if (running != pilot[i].running) {
                pilot[i].running = running;
                ecs_modified(it.world, it.entities[i], RotorPilot);
            }
        }
    }
}
