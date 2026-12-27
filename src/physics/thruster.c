/**
 * @file physics/thruster.c
 * @brief Pushes bodies at a point, such as the propeller of a boat or an airplane.
 */

#include "physics.h"
#include <math.h>

void BoxPhysicsThrust(
    ecs_iter_t *it)
{
    const Thruster *thruster = ecs_field(it, Thruster, 0);
    const PhysicsBody *body = ecs_field(it, PhysicsBody, 1);
    const DriveControls *controls = ecs_field(it, DriveControls, 2);
    float dt = box_physics_push_delta(it->world);
    for (int32_t i = 0; i < it->count; i ++) {
        const Thruster *t = &thruster[i];
        float move = glm_clamp(controls[i].move, -1, 1);
        float push = (move < 0 ? move * t->reverse : move) * t->force * dt;
        if (push != 0 && b3Body_IsValid(body[i].id)) {
            const Buoyancy *water = ecs_get(it->world, it->entities[i], Buoyancy);
            b3Pos at = b3Body_GetWorldPoint(body[i].id,
                (b3Vec3){ t->place[0], t->place[1], t->place[2] });
            float angle = glm_clamp(controls[i].turn, -1, 1) * t->steer;
            b3Vec3 way = b3Body_GetWorldVector(body[i].id,
                (b3Vec3){ -sinf(angle), 0, cosf(angle) });
            if (!t->wet || (water && at.y < (double)water->level)) {
                b3Body_ApplyLinearImpulse(body[i].id, b3MulSV(push, way), at, true);
            }
        }
    }
}
