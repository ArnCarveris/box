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

/** Shares of the limit of the engine at which an automatic gearbox shifts up, and below which the
 * next lower gear has to be for it to shift down */
#define BOX_PHYSICS_SHIFT_UP (0.8f)
#define BOX_PHYSICS_SHIFT_DOWN (0.55f)

/** Speed below which an automatic gearbox changes between forward and reverse */
#define BOX_PHYSICS_SHIFT_STAND (0.5f)

float box_physics_gear_ratio(
    const Gearbox *gearbox,
    int32_t gear)
{
    int32_t count = (int32_t)(sizeof(gearbox->ratios) / sizeof(float));

    return gear < 0 ? -gearbox->reverse :
        (gear > 0 && gear <= count ? gearbox->ratios[gear - 1] : 0);
}

float box_physics_gear_move(
    const Gearbox *gearbox,
    const DriveControls *controls)
{
    float move = glm_clamp(controls->move, -1, 1);

    return gearbox->automatic && controls->gear < 0 ? -move : move;
}

/** Choose the gear of an automatic gearbox.
 *
 * @param gearbox The gearbox
 * @param controls The controls
 * @param status What the body does
 * @param limit Speed at which the driven wheels roll at their Wheel.spin, 0 when none is on the
 *              ground. They may spin faster than the body moves, so they do not tell when to shift
 * @return The gear, which may be one the gearbox does not have
 */
static int32_t box_physics_gear_choose(
    const Gearbox *gearbox,
    const DriveControls *controls,
    const DriveStatus *status,
    float limit)
{
    int32_t gear = controls->gear;
    if (controls->move > 0 && gear < 1) {
        gear = status->speed > -BOX_PHYSICS_SHIFT_STAND ? 1 : gear;
    } else if (controls->move < 0 && gear > -1) {
        gear = status->speed < BOX_PHYSICS_SHIFT_STAND ? -1 : gear;
    }

    if (gear > 0 && status->gear == gear && limit > 0) {
        float revs = status->speed / limit;
        bool higher = box_physics_gear_ratio(gearbox, gear + 1) > 0;
        if (higher && revs * box_physics_gear_ratio(gearbox, gear) > BOX_PHYSICS_SHIFT_UP) {
            gear ++;
        } else if (gear > 1 &&
            revs * box_physics_gear_ratio(gearbox, gear - 1) < BOX_PHYSICS_SHIFT_DOWN)
        {
            gear --;
        }
    }

    return gear;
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
                    b3Vec3 arm = B3_ID_EQUALS(a, body->id) ? point->anchorA : point->anchorB;
                    float radius = fabsf(b3Dot(arm, manifold->normal));
                    above->slip = fmaxf(above->slip, b3Length(v));
                    above->limit = fmaxf(above->limit,
                        wheel->torque > 0 ? radius * wheel->spin : 0);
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

    if (gearbox->automatic) {
        controls->gear = box_physics_gear_choose(gearbox, controls, status, body->limit);
    }

    controls->gear = controls->gear < low ? low : (controls->gear > high ? high : controls->gear);
    body->shift = status->gear == controls->gear ? 0 : body->shift + dt;
    if (!controls->gear || body->shift >= gearbox->shift) {
        status->gear = controls->gear;
    } else if (body->shift > 0) {
        status->gear = 0;
    }

    float throttle = fmaxf(box_physics_gear_move(gearbox, controls), 0);
    float range = gearbox->redline - gearbox->idle;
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

    body->revs = body->slip = body->limit = 0;
    body->driven = 0;
}
