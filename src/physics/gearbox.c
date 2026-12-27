/**
 * @file physics/gearbox.c
 * @brief Gearboxes: shifting, the speed of the engine, and the DriveStatus of a body with wheels.
 */

#include "physics.h"
#include <math.h>

/** Share of the way from idle to the limit the engine revs up to while the clutch slips to get
 * the wheels going */
#define BOX_PHYSICS_CLUTCH_REVS (0.3f)

/** How fast the engine takes a new speed, per second */
#define BOX_PHYSICS_ENGINE_RATE (10.0f)

float box_physics_gear_ratio(
    const Gearbox *gearbox,
    int32_t gear)
{
    int32_t count = (int32_t)(sizeof(gearbox->ratios) / sizeof(float));

    return gear < 0 ? -gearbox->reverse :
        (gear > 0 && gear <= count ? gearbox->ratios[gear - 1] : 0);
}

void box_physics_wheel_measure(
    const Wheel *wheel,
    const PhysicsBody *body,
    PhysicsBody *above)
{
    b3ContactData contacts[BOX_PHYSICS_WHEEL_CONTACTS];
    bool awake = b3Body_IsValid(body->id) && b3Body_IsAwake(body->id);
    int32_t count = awake ?
        b3Body_GetContactData(body->id, contacts, BOX_PHYSICS_WHEEL_CONTACTS) : 0;
    if (b3Joint_IsValid(body->joint) && wheel->torque > 0 && wheel->spin > 0) {
        above->revs += awake ? b3WheelJoint_GetSpinSpeed(body->joint) / wheel->spin : 0;
        above->driven ++;
    }

    for (int32_t i = 0; i < count; i ++) {
        b3BodyId a = b3Shape_GetBody(contacts[i].shapeIdA);
        b3BodyId b = b3Shape_GetBody(contacts[i].shapeIdB);
        b3Vec3 va = b3Body_GetLinearVelocity(a), wa = b3Body_GetAngularVelocity(a);
        b3Vec3 vb = b3Body_GetLinearVelocity(b), wb = b3Body_GetAngularVelocity(b);
        for (int32_t m = 0; m < contacts[i].manifoldCount; m ++) {
            const b3Manifold *manifold = &contacts[i].manifolds[m];
            for (int32_t k = 0; k < manifold->pointCount; k ++) {
                const b3ManifoldPoint *point = &manifold->points[k];
                b3Vec3 v = b3Sub(b3Add(vb, b3Cross(wb, point->anchorB)),
                    b3Add(va, b3Cross(wa, point->anchorA)));
                v = b3Sub(v, b3MulSV(b3Dot(v, manifold->normal), manifold->normal));
                if (point->totalNormalImpulse > 0) {
                    above->slip = fmaxf(above->slip, b3Length(v));
                }
            }
        }
    }
}

/** Shift to the gear that is asked for and let the engine follow the wheels or the throttle.
 *
 * @param gearbox The gearbox
 * @param controls The controls, whose gear is kept to those of the gearbox
 * @param body The body
 * @param revs Speed of the driven wheels as a share of that of their Wheel.spin
 * @param dt Seconds since the last step
 * @param status The status, whose gear and rpm are written
 */
static void box_physics_gearbox_shift(
    const Gearbox *gearbox,
    DriveControls *controls,
    PhysicsBody *body,
    float revs,
    float dt,
    DriveStatus *status)
{
    int32_t low = gearbox->reverse > 0 ? -1 : 0, high = 0;
    while (box_physics_gear_ratio(gearbox, high + 1) > 0) {
        high ++;
    }

    controls->gear = controls->gear < low ? low : (controls->gear > high ? high : controls->gear);
    body->shift = status->gear == controls->gear ? 0 : body->shift + dt;
    if (!controls->gear || body->shift >= gearbox->shift) {
        status->gear = controls->gear;
    } else if (body->shift > 0) {
        status->gear = 0;
    }

    float throttle = glm_clamp(controls->move, 0, 1), range = gearbox->redline - gearbox->idle;
    float target = gearbox->idle + throttle * range;
    if (controls->gear) {
        target = fmaxf(gearbox->idle + throttle * range * BOX_PHYSICS_CLUTCH_REVS,
            fminf(revs * box_physics_gear_ratio(gearbox, controls->gear), 1) * gearbox->redline);
    }

    status->rpm = fmaxf(status->rpm, gearbox->idle);
    status->rpm += (target - status->rpm) * (1 - expf(-BOX_PHYSICS_ENGINE_RATE * dt));
}

void box_physics_drive_update(
    const Gearbox *gearbox,
    DriveControls *controls,
    PhysicsBody *body,
    float dt,
    DriveStatus *status)
{
    float revs = body->driven ? body->revs / (float)body->driven : 0;
    status->speed = 0;
    status->slip = body->slip;
    if (b3Body_IsValid(body->id)) {
        status->speed = b3InvRotateVector(b3Body_GetTransform(body->id).q,
            b3Body_GetLinearVelocity(body->id)).z;
    }

    if (gearbox) {
        box_physics_gearbox_shift(gearbox, controls, body, revs, dt, status);
    }

    body->revs = body->slip = 0;
    body->driven = 0;
}
