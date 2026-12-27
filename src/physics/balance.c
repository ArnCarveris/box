/**
 * @file physics/balance.c
 * @brief Keeps bodies upright that would fall over to a side, such as a bicycle.
 */

#include "physics.h"
#include <math.h>

/** Share of its angular velocity along its length a balanced body sets per second */
#define BOX_PHYSICS_BALANCE_ALIGN (30.0f)

/** Least length of the upward part across a body, below which it stands on an end */
#define BOX_PHYSICS_BALANCE_UP (0.2f)

/** Get how much of the steering is done by the lean.
 *
 * @param balance The Balance
 * @param speed Speed of the body forward
 * @return The share from 0 to 1
 */
static float box_physics_balance_share(
    const Balance *balance,
    float speed)
{
    return balance->speed > 0 ? glm_clamp(2 * speed / balance->speed - 1, 0, 1) : speed > 0;
}

float box_physics_balance_steer(
    const Balance *balance,
    b3BodyId id,
    float asked,
    float ahead,
    float gravity)
{
    b3Quat q = b3Body_GetTransform(id).q;
    float speed = b3InvRotateVector(q, b3Body_GetLinearVelocity(id)).z;
    float share = box_physics_balance_share(balance, speed), angle = 0;
    if (share > 0) {
        float lean = asinf(glm_clamp(b3RotateVector(q, b3Vec3_axisX).y, -1, 1));
        lean = glm_clamp(-lean, -balance->lean, balance->lean);
        angle = atanf(2 * ahead * gravity * tanf(lean) / fmaxf(speed * speed, 1));
    }

    return asked + (angle - asked) * share;
}

void BoxPhysicsBalance(
    ecs_iter_t *it)
{
    const Balance *balance = ecs_field(it, Balance, 0);
    const PhysicsBody *body = ecs_field(it, PhysicsBody, 1);
    float dt = box_physics_push_delta(it->world), gravity = box_physics_gravity(it->world);
    for (int32_t i = 0; dt > 0 && gravity > 0 && i < it->count; i ++) {
        b3BodyId id = body[i].id;
        bool awake = b3Body_IsValid(id) && b3Body_IsAwake(id);
        b3Quat q = awake ? b3Body_GetTransform(id).q : b3Quat_identity;
        b3Vec3 up = b3RotateVector(q, b3Vec3_axisY), forward = b3RotateVector(q, b3Vec3_axisZ);
        b3Vec3 flat = b3Sub(b3Vec3_axisY, b3MulSV(forward.y, forward));
        if (awake && b3Length(flat) > BOX_PHYSICS_BALANCE_UP) {
            b3Vec3 v = b3Body_GetLinearVelocity(id), w = b3Body_GetAngularVelocity(id);
            const DriveControls *controls = ecs_get(it->world, it->entities[i], DriveControls);
            float turn = controls ? glm_clamp(controls->turn, -1, 1) : 0;
            float speed = b3Dot(v, forward), most = balance[i].lean;
            float share = box_physics_balance_share(&balance[i], speed);
            float curve = turn != 0 ? atanf(speed * w.y / gravity) : 0;
            float lean = glm_clamp(curve + (turn * most - curve) * share, -most, most);
            flat = b3Normalize(flat);
            b3Vec3 want = b3Add(b3MulSV(cosf(lean), flat),
                b3MulSV(sinf(lean), b3Cross(flat, forward)));
            float angle = atan2f(b3Dot(b3Cross(up, want), forward), b3Dot(up, want));
            float change = (angle * balance[i].rate - b3Dot(w, forward)) *
                (1 - expf(-BOX_PHYSICS_BALANCE_ALIGN * dt));
            b3Vec3 roll = b3MulSV(change, forward);
            b3Body_SetAngularVelocity(id, b3Add(w, roll));
            b3Body_SetLinearVelocity(id, b3Add(v, b3Cross(roll, b3MulSV(balance[i].height, up))));
        }
    }
}
