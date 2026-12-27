/**
 * @file physics/rotor.c
 * @brief Flies bodies like a helicopter: it leans to where the speed it is asked for takes it.
 */

#include "physics.h"
#include <math.h>

/** Share of the way to the speed it is asked for that the body gets per second */
#define BOX_PHYSICS_ROTOR_SPEED_RATE (0.8f)

/** The same for its climb */
#define BOX_PHYSICS_ROTOR_CLIMB_RATE (3.0f)

/** The same for its angular velocity */
#define BOX_PHYSICS_ROTOR_ALIGN (6.0f)

/** Least upward part of its axis the push is made up for, so a body that lies does not get endless
 * push */
#define BOX_PHYSICS_ROTOR_UP (0.5f)

/** Speed up or down below which a body without a driver that is not carried has landed */
#define BOX_PHYSICS_ROTOR_STILL (1.0f)

/** Fly one body. The push comes at the start of the step and gravity during it, so the body is half
 * of what gravity adds too fast up on average, which the climb leaves out.
 *
 * @param rotor The Rotor
 * @param controls Its controls
 * @param id The body
 * @param gravity Acceleration of gravity
 * @param dt Seconds to push it for
 * @return Whether it runs, until the body has landed without a driver
 */
static bool box_physics_hover(
    const Rotor *rotor,
    const DriveControls *controls,
    b3BodyId id,
    float gravity,
    float dt)
{
    bool driven = controls->driven != 0;
    b3Quat q = b3Body_GetTransform(id).q;
    b3Vec3 v = b3Body_GetLinearVelocity(id), up = b3RotateVector(q, b3Vec3_axisY);
    b3Vec3 forward = b3RotateVector(q, b3Vec3_axisZ);
    forward.y = 0;
    float lift = driven ? glm_clamp(controls->lift, -1, 1) : -1;
    float move = driven ? glm_clamp(controls->move, -1, 1) : 0;
    float turn = driven ? glm_clamp(controls->turn, -1, 1) : 0;
    float climb = lift * rotor->climb - gravity * dt * 0.5f;
    float rise = gravity + (climb - v.y) * BOX_PHYSICS_ROTOR_CLIMB_RATE;
    if (rise > 0) {
        b3Vec3 want = b3Sub(b3MulSV(move * rotor->speed, b3Normalize(forward)), v);
        want.y = 0;
        want = b3MulSV(BOX_PHYSICS_ROTOR_SPEED_RATE, want);
        float most = gravity * tanf(rotor->tilt), length = b3Length(want);
        want = length > most ? b3MulSV(most / length, want) : want;
        want.y = gravity;
        b3Body_ApplyLinearImpulseToCenter(id, b3MulSV(b3Body_GetMass(id) * rise * dt /
            fmaxf(up.y, BOX_PHYSICS_ROTOR_UP), up), false);
        box_physics_align(id, want, turn * rotor->turn,
            1 - expf(-BOX_PHYSICS_ROTOR_ALIGN * fminf(rise / gravity, 1) * dt));
    }

    return driven || rise > 0 || fabsf(v.y) > BOX_PHYSICS_ROTOR_STILL;
}

void BoxPhysicsHover(
    ecs_iter_t *it)
{
    Rotor *rotor = ecs_field(it, Rotor, 0);
    const PhysicsBody *body = ecs_field(it, PhysicsBody, 1);
    const DriveControls *controls = ecs_field(it, DriveControls, 2);
    float dt = box_physics_push_delta(it->world), gravity = box_physics_gravity(it->world);
    for (int32_t i = 0; dt > 0 && gravity > 0 && i < it->count; i ++) {
        b3BodyId id = body[i].id;
        bool valid = b3Body_IsValid(id), running = false;
        if (valid && controls[i].driven) {
            b3Body_SetAwake(id, true);
        }

        if (valid && b3Body_IsAwake(id)) {
            running = box_physics_hover(&rotor[i], &controls[i], id, gravity, dt);
        }

        if (running != rotor[i].running) {
            rotor[i].running = running;
            ecs_modified(it->stage, it->entities[i], Rotor);
        }
    }
}
