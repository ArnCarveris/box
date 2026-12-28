/**
 * @file physics/rotor.c
 * @brief Pushes bodies by the air that flows around the blades of their rotors.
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

/** Seconds the wake takes to follow the thrust */
#define BOX_PHYSICS_ROTOR_LAG (0.1f)

/** Share of its speed at rest the air at least flows through a rotor with: one that sinks into its
 * own wake stirs it */
#define BOX_PHYSICS_ROTOR_STIR (0.5f)

/** Get the pitch a RotorPilot gives to a blade. A rotor on its side also gets what makes up for the
 * twist of the one that lifts and for its own wake.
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
        result = pilot->lift + b3Cross(tilt, way).y;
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
 * shortcut: the blades weigh nothing, do not bend and keep their speed whatever they take; give the
 * rotor an inertia and an engine when one is to coast down without power.
 *
 * @param rotor The Rotor
 * @param state Its PhysicsRotor
 * @param pilot The PhysicsPilot, NULL for none
 * @param id The body
 * @param place Pose of the rotor on the body
 * @param dt Seconds of the step
 */
static void box_rotor_push(
    const Rotor *rotor,
    PhysicsRotor *state,
    PhysicsPilot *pilot,
    b3BodyId id,
    b3Transform place,
    float dt)
{
    b3Quat q = b3MulQuat(b3Body_GetTransform(id).q, place.q);
    b3Vec3 v = b3InvRotateVector(q, b3Body_GetLocalPointVelocity(id, place.p));
    b3Vec3 w = b3InvRotateVector(q, b3Body_GetAngularVelocity(id));
    b3Vec3 arm = b3Sub(place.p, b3Body_GetLocalCenter(id)), force = {0}, torque = {0};
    float area = rotor->radius * rotor->chord * (float)rotor->blades /
        (BOX_PHYSICS_ROTOR_WAYS * BOX_PHYSICS_ROTOR_PLACES);
    for (int32_t i = 0; i < BOX_PHYSICS_ROTOR_WAYS; i ++) {
        float angle = 2 * GLM_PIf * (float)i / BOX_PHYSICS_ROTOR_WAYS;
        b3Vec3 way = { cosf(angle), 0, sinf(angle) };
        b3Vec3 ahead = b3MulSV(rotor->spin < 0 ? -1.0f : 1.0f, b3Cross(b3Vec3_axisY, way));
        float pitch = rotor->pitch +
            (pilot ? box_rotor_pitch(pilot, rotor, state->wake, place, arm, way) : 0);
        for (int32_t k = 0; k < BOX_PHYSICS_ROTOR_PLACES; k ++) {
            float out = rotor->radius * ((float)k + 0.5f) / BOX_PHYSICS_ROTOR_PLACES;
            b3Vec3 at = b3MulSV(out, way), flow = b3Add(v, b3Cross(w, at)), push;
            float up = flow.y + state->wake;
            float along = b3Dot(flow, ahead) + fabsf(rotor->spin) * out;
            box_physics_foil(up, along, pitch, BOX_PHYSICS_ROTOR_ASPECT, rotor->drag, area, &push);
            push = b3Add((b3Vec3){ 0, push.y, 0 }, b3MulSV(push.z, ahead));
            force = b3Add(force, push);
            torque = b3Add(torque, b3Cross(at, push));
        }
    }

    float flux = 2 * BOX_PHYSICS_AIR * GLM_PIf * rotor->radius * rotor->radius;
    float still = sqrtf(fabsf(force.y) / flux);
    float through = fmaxf(fabsf(v.y + state->wake), BOX_PHYSICS_ROTOR_STIR * still);
    float speed = fmaxf(sqrtf(v.x * v.x + v.z * v.z + through * through), 1);
    state->wake += (force.y / (flux * speed) - state->wake) *
        (1 - expf(-dt / BOX_PHYSICS_ROTOR_LAG));
    b3Body_ApplyForce(id, b3RotateVector(q, force), b3Body_GetWorldPoint(id, place.p), false);
    b3Body_ApplyTorque(id, b3RotateVector(q, torque), false);
    if (pilot && b3RotateVector(place.q, b3Vec3_axisY).y > BOX_PHYSICS_ROTOR_UPRIGHT) {
        pilot->twist = torque.y;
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
            b3BodyId id;
            b3Transform place;
            ecs_entity_t root = box_physics_part_of(world, it.entities[i], &id, &place);
            const RotorPilot *pilot = root ? ecs_get(world, root, RotorPilot) : NULL;
            if (root && (!pilot || pilot->running)) {
                box_rotor_push(&rotor[i], &state[i],
                    pilot ? ecs_get_mut(world, root, PhysicsPilot) : NULL, id, place, dt);
            } else {
                state[i].wake = 0;
            }
        }
    }
}
