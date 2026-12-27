/**
 * @file physics/wing.c
 * @brief Flies bodies like an airplane: the air carries them and turns their speed to the nose.
 */

#include "physics.h"
#include <math.h>

/** Share of the speed across the nose that the air turns to the nose per second */
#define BOX_PHYSICS_WING_GRIP (5.0f)

/** Share of the energy of the speed across the nose that is left after that */
#define BOX_PHYSICS_WING_KEEP (0.9f)

/** Share of its angular velocity a wing sets per second */
#define BOX_PHYSICS_WING_ALIGN (8.0f)

/** Radians per second the nose falls with to where the body moves, for lack of speed */
#define BOX_PHYSICS_WING_FALL (4.0f)

/** Share of the rudder that works in the wash of the propeller alone */
#define BOX_PHYSICS_WING_WASH (0.6f)

/** Push a body to where its nose points and hold it against gravity across the nose.
 *
 * @param wing The Wing
 * @param id The body
 * @param ahead Share of the speed forward it needs to be carried
 * @param gravity Acceleration of gravity
 * @param dt Seconds to push it for
 */
static void box_physics_carry(
    const Wing *wing,
    b3BodyId id,
    float ahead,
    float gravity,
    float dt)
{
    b3Quat q = b3Body_GetTransform(id).q;
    b3Vec3 v = b3InvRotateVector(q, b3Body_GetLinearVelocity(id));
    b3Vec3 up = b3InvRotateVector(q, b3Vec3_axisY);
    float left = expf(-BOX_PHYSICS_WING_GRIP * ahead * dt), hold = ahead * ahead * gravity * dt;
    float across = (v.x * v.x + v.y * v.y) * (1 - left * left) * BOX_PHYSICS_WING_KEEP;
    float forward = v.z > 0 ? sqrtf(v.z * v.z + across) : v.z;
    b3Vec3 push = {
        v.x * (left - 1) + up.x * hold, v.y * (left - 1) + up.y * hold,
        forward * expf(-wing->drag * dt) - v.z
    };
    b3Body_ApplyLinearImpulseToCenter(id,
        b3MulSV(b3Body_GetMass(id), b3RotateVector(q, push)), false);
}

/** Turn a body by its controls, by its bank, and to where it falls.
 *
 * @param wing The Wing
 * @param controls Its controls
 * @param id The body
 * @param ahead Share of the speed forward it needs to be carried
 * @param gravity Acceleration of gravity
 * @param dt Seconds to turn it for
 */
static void box_physics_turn(
    const Wing *wing,
    const DriveControls *controls,
    b3BodyId id,
    float ahead,
    float gravity,
    float dt)
{
    b3Quat q = b3Body_GetTransform(id).q;
    b3Vec3 v = b3Body_GetLinearVelocity(id), w = b3Body_GetAngularVelocity(id);
    b3Vec3 up = b3RotateVector(q, b3Vec3_axisY), forward = b3RotateVector(q, b3Vec3_axisZ);
    float air = fminf(b3Length(v) / wing->speed, 1);
    b3Vec3 want = b3RotateVector(q, (b3Vec3){
        -glm_clamp(controls->lift, -1, 1) * wing->pitch * ahead, 0,
        -glm_clamp(controls->turn, -1, 1) * wing->roll * ahead
    });
    float bank = b3Dot(up, b3Cross(b3Vec3_axisY, forward));
    want.y += bank * glm_clamp(2 * up.y, 0, 1) * gravity / fmaxf(b3Length(v), wing->speed);
    want = b3Add(want, b3MulSV(BOX_PHYSICS_WING_FALL * (1 - ahead),
        b3Cross(forward, b3Normalize(v))));
    w = b3Add(w, b3MulSV(1 - expf(-BOX_PHYSICS_WING_ALIGN * air * air * dt), b3Sub(want, w)));
    float rudder = glm_clamp(controls->yaw, -1, 1) * wing->yaw;
    if (rudder != 0) {
        float flow = fmaxf(ahead, glm_clamp(controls->move, 0, 1) * BOX_PHYSICS_WING_WASH);
        float share = 1 - expf(-BOX_PHYSICS_WING_ALIGN * flow * dt);
        w = b3Add(w, b3MulSV(share * (rudder * flow - b3Dot(w, up)), up));
    }

    b3Body_SetAngularVelocity(id, w);
}

void BoxPhysicsGlide(
    ecs_iter_t *it)
{
    const Wing *wing = ecs_field(it, Wing, 0);
    const PhysicsBody *body = ecs_field(it, PhysicsBody, 1);
    const DriveControls *controls = ecs_field(it, DriveControls, 2);
    float dt = box_physics_push_delta(it->world), gravity = box_physics_gravity(it->world);
    for (int32_t i = 0; dt > 0 && i < it->count; i ++) {
        if (wing[i].speed > 0 && b3Body_IsValid(body[i].id) && b3Body_IsAwake(body[i].id)) {
            b3BodyId id = body[i].id;
            b3Vec3 v = b3Body_GetLocalVector(id, b3Body_GetLinearVelocity(id));
            float ahead = glm_clamp(v.z / wing[i].speed, 0, 1);
            box_physics_turn(&wing[i], &controls[i], id, ahead, gravity, dt);
            box_physics_carry(&wing[i], id, ahead, gravity, dt);
        }
    }
}
