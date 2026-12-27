/**
 * @file physics/align.c
 * @brief Turns a body upright, or to where it leans, by its angular velocity.
 */

#include "physics.h"
#include <math.h>

/** Share of the way to the direction a body turns per second */
#define BOX_PHYSICS_ALIGN_RATE (3.0f)

void box_physics_align(
    b3BodyId id,
    b3Vec3 up,
    float yaw,
    float amount)
{
    b3Quat q = b3Body_GetTransform(id).q;
    b3Vec3 own = b3RotateVector(q, b3Vec3_axisY), axis = b3Cross(own, b3Normalize(up));
    float across = b3Length(axis), angle = atan2f(across, b3Dot(own, b3Normalize(up)));
    axis = across > 1e-4f ? b3MulSV(1 / across, axis) : b3RotateVector(q, b3Vec3_axisZ);
    b3Vec3 target = b3MulSV(angle * BOX_PHYSICS_ALIGN_RATE, axis);
    target.y += yaw;
    b3Vec3 w = b3Body_GetAngularVelocity(id);
    b3Body_SetAngularVelocity(id, b3Add(w, b3MulSV(amount, b3Sub(target, w))));
}
