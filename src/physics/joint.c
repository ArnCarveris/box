/**
 * @file physics/joint.c
 * @brief Hinges and ball joints between a body and the one above it.
 */

#include "physics.h"
#include <math.h>

/** Join a body to the one above it with a Hinge, whose joint turns about Z of its frames.
 *
 * @param world The Box3D world
 * @param hinge The settings
 * @param body The body
 * @param above The body above it
 */
static void box_physics_hinge_join(
    b3WorldId world,
    const Hinge *hinge,
    PhysicsBody *body,
    const PhysicsBody *above)
{
    b3Quat axes = { { 0, GLM_SQRT1_2f, 0 }, GLM_SQRT1_2f };
    b3RevoluteJointDef def = b3DefaultRevoluteJointDef();
    def.base.bodyIdA = above->id;
    def.base.bodyIdB = body->id;
    def.base.localFrameA = (b3Transform){ body->anchor, axes };
    def.base.localFrameB = (b3Transform){ b3Vec3_zero, axes };
    def.enableLimit = true;
    def.lowerAngle = hinge->lower;
    def.upperAngle = hinge->upper;
    def.enableMotor = hinge->friction > 0;
    def.maxMotorTorque = hinge->friction;
    body->joint = b3CreateRevoluteJoint(world, &def);
}

/** Join a body to the one above it with a BallJoint, whose joint has Z of its frames as the axis
 * of its cone and twist.
 *
 * @param world The Box3D world
 * @param ball The settings
 * @param body The body
 * @param above The body above it
 */
static void box_physics_ball_join(
    b3WorldId world,
    const BallJoint *ball,
    PhysicsBody *body,
    const PhysicsBody *above)
{
    b3Quat axes = { { -GLM_SQRT1_2f, 0, 0 }, GLM_SQRT1_2f };
    b3SphericalJointDef def = b3DefaultSphericalJointDef();
    def.base.bodyIdA = above->id;
    def.base.bodyIdB = body->id;
    def.base.localFrameA = (b3Transform){ body->anchor, axes };
    def.base.localFrameB = (b3Transform){ b3Vec3_zero, axes };
    def.enableConeLimit = true;
    def.coneAngle = ball->swing;
    def.enableTwistLimit = true;
    def.lowerTwistAngle = -ball->twist;
    def.upperTwistAngle = ball->twist;
    def.enableMotor = ball->friction > 0;
    def.maxMotorTorque = ball->friction;
    body->joint = b3CreateSphericalJoint(world, &def);
}

void BoxPhysicsJoints(
    ecs_iter_t *it)
{
    PhysicsBody *body = ecs_field(it, PhysicsBody, 0);
    bool hinges = ecs_field_id(it, 1) == ecs_id(Hinge);
    const Hinge *hinge = hinges ? ecs_field(it, Hinge, 1) : NULL;
    const BallJoint *ball = hinges ? NULL : ecs_field(it, BallJoint, 1);
    for (int32_t i = 0; i < it->count; i ++) {
        const PhysicsBody *above = box_physics_joint_above(it->world, it->entities[i], &body[i]);
        if (above && !b3Joint_IsValid(body[i].joint)) {
            b3WorldId world = ecs_singleton_get(it->world, PhysicsState)->world;
            if (hinge) {
                box_physics_hinge_join(world, &hinge[i], &body[i], above);
            } else {
                box_physics_ball_join(world, &ball[i], &body[i], above);
            }
        }
    }
}
