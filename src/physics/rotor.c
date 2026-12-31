/**
 * @file physics/rotor.c
 * @brief Pushes bodies by the air or water that flows around the blades of their rotors.
 */

#include "physics.h"
#include <math.h>

/** Directions around a rotor the flow around its blades is taken at */
#define BOX_PHYSICS_ROTOR_WAYS (8)

/** Places along a blade it is taken at */
#define BOX_PHYSICS_ROTOR_PLACES (4)

/** Aspect ratio of the blades, long as the wake has what the air around their tips costs */
#define BOX_PHYSICS_ROTOR_ASPECT (100.0f)

/** Least upward part of its axis for a rotor to lift the body, others turn it */
#define BOX_PHYSICS_ROTOR_UPRIGHT (0.5f)

/** Least distance of a rotor that lifts from the center of mass, in radii, to be one of several */
#define BOX_PHYSICS_ROTOR_APART (1.0f)

/** Share of PhysicsPilot.yaw it gets, which also changes how much it lifts */
#define BOX_PHYSICS_ROTOR_TWIST (0.4f)

/** Seconds the wake takes to follow the thrust */
#define BOX_PHYSICS_ROTOR_LAG (0.1f)

/** Share of its speed at rest the air at least flows through a rotor with: one that sinks into its
 * own wake stirs it */
#define BOX_PHYSICS_ROTOR_STIR (0.5f)

/** A Rotor and what flows around it */
typedef struct box_rotor_flow_t {
    const Rotor *rotor;         /**< The Rotor */
    const Propeller *propeller; /**< Its Propeller, NULL for none */
    PhysicsPilot *pilot;        /**< What a RotorPilot adds to it, NULL for none */
    b3BodyId body;              /**< The body */
    b3Transform place;          /**< Pose of the rotor on the body */
    float density;              /**< Density of what flows around it */
} box_rotor_flow_t;

/** Get the pitch a RotorPilot gives to a blade. A rotor on its side also gets what makes up for the
 * twist of the one that lifts and for its own wake. One of several that lift has the same pitch all
 * around, by the side of the body it is on and, to turn the body by its twist, by its spin.
 *
 * @param pilot The PhysicsPilot
 * @param rotor The Rotor
 * @param wake PhysicsRotor.wake
 * @param place Pose of the rotor on the body
 * @param arm Where it is from the center of mass
 * @param way Direction of the blade in the frame of the rotor
 * @return Radians to add to Rotor.pitch
 */
static float box_rotor_pitch(
    const PhysicsPilot *pilot,
    const Rotor *rotor,
    float wake,
    b3Transform place,
    b3Vec3 arm,
    b3Vec3 way)
{
    b3Vec3 axis = b3RotateVector(place.q, b3Vec3_axisY);
    float lever = b3Cross(arm, axis).y, result = 0;
    if (axis.y > BOX_PHYSICS_ROTOR_UPRIGHT) {
        b3Vec3 tilt = b3InvRotateVector(place.q, (b3Vec3){ pilot->pitch, 0, pilot->roll });
        b3Vec3 side = b3InvRotateVector(place.q, (b3Vec3){ arm.x, 0, arm.z });
        bool apart = b3Length(side) > BOX_PHYSICS_ROTOR_APART * rotor->radius;
        result = pilot->lift + b3Cross(tilt, apart ? b3Normalize(side) : way).y;
        float twist = BOX_PHYSICS_ROTOR_TWIST * pilot->yaw;
        result += !apart ? 0 : rotor->spin < 0 ? twist : -twist;
    } else if (lever != 0 && rotor->spin != 0) {
        float tip = rotor->spin * rotor->radius;
        float push = GLM_PIf * BOX_PHYSICS_AIR / 3 * (float)rotor->blades * rotor->chord *
            rotor->radius * tip * tip;
        result = (lever > 0 ? pilot->yaw : -pilot->yaw) - pilot->twist / (lever * push) +
            wake / (0.75f * fabsf(tip));
    }

    return result;
}

/** Push a body by the flow around the blades of a rotor.
 *
 * shortcut: the blades weigh nothing, do not bend and the ones without a Propeller keep their speed
 * whatever they take; give the rotor an inertia when one is to coast down without power.
 *
 * @param flow The rotor
 * @param state Its PhysicsRotor
 * @param dt Seconds of the step
 */
static void box_rotor_push(
    const box_rotor_flow_t *flow,
    PhysicsRotor *state,
    float dt)
{
    const Rotor *rotor = flow->rotor;
    b3BodyId id = flow->body;
    b3Quat q = b3MulQuat(b3Body_GetTransform(id).q, flow->place.q);
    b3Vec3 v = b3InvRotateVector(q, b3Body_GetLocalPointVelocity(id, flow->place.p));
    b3Vec3 w = b3InvRotateVector(q, b3Body_GetAngularVelocity(id));
    b3Vec3 arm = b3Sub(flow->place.p, b3Body_GetLocalCenter(id)), force = {0}, torque = {0};
    float area = rotor->radius * rotor->chord * (float)rotor->blades /
        (BOX_PHYSICS_ROTOR_WAYS * BOX_PHYSICS_ROTOR_PLACES);
    float hand = rotor->spin < 0 ? -1.0f : 1.0f;
    float advance = flow->propeller ? flow->propeller->advance : 0;
    for (int32_t i = 0; i < BOX_PHYSICS_ROTOR_WAYS; i ++) {
        float angle = 2 * GLM_PIf * (float)i / BOX_PHYSICS_ROTOR_WAYS;
        b3Vec3 way = { cosf(angle), 0, sinf(angle) };
        b3Vec3 ahead = b3MulSV(hand, b3Cross(b3Vec3_axisY, way));
        float pitch = rotor->pitch + (flow->pilot ?
            box_rotor_pitch(flow->pilot, rotor, state->wake, flow->place, arm, way) : 0);
        for (int32_t k = 0; k < BOX_PHYSICS_ROTOR_PLACES; k ++) {
            float out = rotor->radius * ((float)k + 0.5f) / BOX_PHYSICS_ROTOR_PLACES;
            b3Vec3 at = b3MulSV(out, way), wind = b3Add(v, b3Cross(w, at)), push;
            float up = wind.y + state->wake;
            float along = b3Dot(wind, ahead) + state->spin * out;
            box_physics_foil(up, along, pitch + atanf(advance / (2 * GLM_PIf * out)),
                BOX_PHYSICS_ROTOR_ASPECT, rotor->drag, flow->density * area, &push);
            push = b3Add((b3Vec3){ 0, push.y, 0 }, b3MulSV(push.z, ahead));
            force = b3Add(force, push);
            torque = b3Add(torque, b3Cross(at, push));
        }
    }

    float flux = 2 * flow->density * GLM_PIf * rotor->radius * rotor->radius;
    float still = sqrtf(fabsf(force.y) / flux);
    float through = fmaxf(fabsf(v.y + state->wake), BOX_PHYSICS_ROTOR_STIR * still);
    float speed = fmaxf(sqrtf(v.x * v.x + v.z * v.z + through * through), 1);
    state->wake += (force.y / (flux * speed) - state->wake) *
        (1 - expf(-dt / BOX_PHYSICS_ROTOR_LAG));
    state->ahead = v.y;
    state->twist = -hand * torque.y;
    b3Body_ApplyForce(id, b3RotateVector(q, force), b3Body_GetWorldPoint(id, flow->place.p), false);
    b3Body_ApplyTorque(id, b3RotateVector(q, torque), false);
    if (flow->pilot &&
        b3RotateVector(flow->place.q, b3Vec3_axisY).y > BOX_PHYSICS_ROTOR_UPRIGHT)
    {
        flow->pilot->twist = torque.y;
    }
}

/** Push the body above a Rotor, and turn its Propeller.
 *
 * @param world The world
 * @param e The entity of the rotor
 * @param rotor The Rotor
 * @param state Its PhysicsRotor
 * @param dt Seconds of the step
 */
static void box_rotor_fly(
    const ecs_world_t *world,
    ecs_entity_t e,
    const Rotor *rotor,
    PhysicsRotor *state,
    float dt)
{
    box_rotor_flow_t flow = { .rotor = rotor, .propeller = ecs_get(world, e, Propeller) };
    ecs_entity_t root = box_physics_part_of(world, e, &flow.body, &flow.place);
    const DriveControls *controls = root && flow.propeller ?
        ecs_get(world, root, DriveControls) : NULL;
    const RotorPilot *pilot = root && !flow.propeller ? ecs_get(world, root, RotorPilot) : NULL;
    float move = controls ? glm_clamp(controls->move, -1, 1) : 0;
    if (move != 0) {
        b3Body_SetAwake(flow.body, true);
    }

    bool turns = rotor->radius > 0 && (!pilot || pilot->running);
    if (root && b3Body_IsAwake(flow.body) && turns) {
        flow.pilot = pilot ? ecs_get_mut(world, root, PhysicsPilot) : NULL;
        flow.density = box_physics_density(world, root, rotor->wet,
            b3Body_GetWorldPoint(flow.body, flow.place.p).y, 2 * rotor->radius);
        state->spin = !flow.propeller ? fabsf(rotor->spin) :
            box_physics_propeller_spin(flow.propeller, move, state->ahead, fabsf(rotor->spin),
                state->spin, state->twist, dt);
        box_rotor_push(&flow, state, dt);
        if (flow.propeller) {
            ecs_get_mut(world, root, PhysicsBody)->wash = fmaxf(2 * state->wake, 0);
        }
    } else {
        *state = (PhysicsRotor){0};
    }
}

void box_physics_rotors_push(
    const ecs_world_t *world,
    const ecs_query_t *rotors,
    float dt)
{
    ecs_iter_t it = ecs_query_iter(world, rotors);
    while (ecs_query_next(&it)) {
        const Rotor *rotor = ecs_field(&it, Rotor, 0);
        PhysicsRotor *state = ecs_field(&it, PhysicsRotor, 1);
        for (int32_t i = 0; i < it.count; i ++) {
            box_rotor_fly(world, it.entities[i], &rotor[i], &state[i], dt);
        }
    }
}
