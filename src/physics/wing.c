/**
 * @file physics/wing.c
 * @brief Flies bodies like an airplane: the air carries them and turns their speed to the nose.
 */

#include "physics.h"
#include <math.h>

/** Share of the speed across the nose that the air takes per second */
#define BOX_PHYSICS_WING_GRIP (3.0f)

/** Share of its angular velocity a wing sets per second */
#define BOX_PHYSICS_WING_ALIGN (5.0f)

/** Angle the nose drops by when the body sinks for lack of speed, to gain it */
#define BOX_PHYSICS_WING_STALL (0.7f)

/** Speed down at which the nose drops by all of it */
#define BOX_PHYSICS_WING_SINK (5.0f)

/** Fly one body.
 *
 * @param wing The Wing
 * @param controls Its controls
 * @param id The body
 * @param gravity Acceleration of gravity
 * @param dt Seconds to push it for
 */
static void box_physics_glide(
    const Wing *wing,
    const DriveControls *controls,
    b3BodyId id,
    float gravity,
    float dt)
{
    b3Quat q = b3Body_GetTransform(id).q;
    b3Vec3 v = b3Body_GetLinearVelocity(id), local = b3InvRotateVector(q, v);
    b3Vec3 up = b3RotateVector(q, b3Vec3_axisY), forward = b3RotateVector(q, b3Vec3_axisZ);
    float ahead = glm_clamp(local.z / wing->speed, 0, 1);
    float air = fminf(b3Length(v) / wing->speed, 1);
    float grip = expf(-BOX_PHYSICS_WING_GRIP * ahead * dt) - 1;
    b3Vec3 push = { local.x * grip, local.y * grip, local.z * (expf(-wing->drag * dt) - 1) };
    push.y += ahead * ahead * gravity / fmaxf(up.y, 0.5f) * dt;
    b3Body_ApplyLinearImpulseToCenter(id,
        b3MulSV(b3Body_GetMass(id), b3RotateVector(q, push)), false);

    b3Vec3 heading = b3Normalize((b3Vec3){ forward.x, 0, forward.z });
    b3Vec3 left = b3Cross(b3Vec3_axisY, heading);
    float bank = glm_clamp(controls->turn, -1, 1) * wing->bank;
    float pitch = glm_clamp(controls->lift, -1, 1) * wing->pitch - BOX_PHYSICS_WING_STALL *
        (1 - ahead) * glm_clamp(-v.y / BOX_PHYSICS_WING_SINK, 0, 1);
    b3Vec3 flat = b3Sub(b3MulSV(cosf(pitch), b3Vec3_axisY), b3MulSV(sinf(pitch), heading));
    b3Vec3 want = b3Add(b3MulSV(cosf(bank), flat), b3MulSV(sinf(bank), left));
    float yaw = gravity * b3Dot(up, left) / fmaxf(up.y, 0.3f) / fmaxf(local.z, wing->speed);
    box_physics_align(id, want, yaw, 1 - expf(-BOX_PHYSICS_WING_ALIGN * air * air * dt));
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
            box_physics_glide(&wing[i], &controls[i], body[i].id, gravity, dt);
        }
    }
}
