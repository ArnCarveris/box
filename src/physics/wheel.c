/**
 * @file physics/wheel.c
 * @brief Wheels: the joints between them and the body above, driven, steered and braked by it.
 */

#include "physics.h"
#include <math.h>

/** Oscillations per second at which a wheel takes the angle it is steered to */
#define BOX_PHYSICS_STEER_HERTZ (8.0f)

/** Share of the speed of its gear above which a wheel is only slowed down by the drag of the engine
 */
#define BOX_PHYSICS_OVERSPIN (1.02f)

/** Speed forward from which a wheel turns into a slide by its whole caster */
#define BOX_PHYSICS_CASTER_SPEED (4.0f)

/** Where the slide is taken for the caster, in distances of the wheel ahead of the center: behind
 * it the turning of the body damps the steering, ahead of it the body swings
 */
#define BOX_PHYSICS_CASTER_PLACE (-2.0f)

/** Torque that steers a wheel, more than any contact gives back */
#define BOX_PHYSICS_STEER_TORQUE (1e5f)

ecs_entity_t box_physics_body_above(
    const ecs_world_t *world,
    ecs_entity_t e)
{
    ecs_entity_t result = ecs_get_parent(world, e);
    while (result && !ecs_has(world, result, RigidBody)) {
        result = ecs_get_parent(world, result);
    }

    return result;
}

const PhysicsBody* box_physics_joint_above(
    const ecs_world_t *world,
    ecs_entity_t e,
    PhysicsBody *body)
{
    ecs_entity_t root = box_physics_body_above(world, e);
    const PhysicsBody *above = root ? ecs_get(world, root, PhysicsBody) : NULL;
    bool built = above && b3Body_IsValid(above->id) && b3Body_IsValid(body->id);
    b3WorldTransform pose;
    if (built && above->moved && !body->moved && box_physics_pose(world, e, &pose)) {
        b3Body_SetTransform(body->id, pose.p, pose.q);
    } else if (built && body->moved && !above->moved) {
        body->anchored = false;
        if (b3Joint_IsValid(body->joint)) {
            b3DestroyJoint(body->joint, true);
        }
    }

    if (built && !body->anchored) {
        body->anchor = b3InvMulWorldTransforms(b3Body_GetTransform(above->id),
            b3Body_GetTransform(body->id)).p;
        body->anchored = true;
    }

    return built ? above : NULL;
}

/** Join a wheel to the body above it at its anchor.
 *
 * The joint springs and steers along X and turns about Z of its frames: the Y and X axes of the
 * bodies.
 *
 * @param world The Box3D world
 * @param wheel The settings of the wheel
 * @param body The body of the wheel
 * @param above The body above it
 */
static void box_physics_wheel_join(
    b3WorldId world,
    const Wheel *wheel,
    PhysicsBody *body,
    const PhysicsBody *above)
{
    b3Quat axes = { { 0.5f, 0.5f, 0.5f }, 0.5f };
    b3WheelJointDef def = b3DefaultWheelJointDef();
    def.base.bodyIdA = above->id;
    def.base.bodyIdB = body->id;
    def.base.localFrameA = (b3Transform){ body->anchor, axes };
    def.base.localFrameB = (b3Transform){ b3Vec3_zero, axes };
    def.enableSuspensionSpring = true;
    def.suspensionHertz = wheel->suspension;
    def.suspensionDampingRatio = wheel->damping;
    def.enableSuspensionLimit = true;
    def.lowerSuspensionLimit = -wheel->travel;
    def.upperSuspensionLimit = wheel->travel;
    def.enableSpinMotor = true;
    def.enableSteering = wheel->steer != 0;
    def.steeringHertz = BOX_PHYSICS_STEER_HERTZ;
    def.steeringDampingRatio = 1;
    def.maxSteeringTorque = BOX_PHYSICS_STEER_TORQUE;
    body->joint = b3CreateWheelJoint(world, &def);
}

/** Get the angle a wheel steers by with its caster, which turns it to where the body moves.
 *
 * @param wheel The settings of the wheel
 * @param above The body above it
 * @param ahead Distance of the wheel ahead of the center of that body
 * @param asked The angle its controls ask for
 * @return The angle
 */
static float box_physics_caster_steer(
    const Wheel *wheel,
    b3BodyId above,
    float ahead,
    float asked)
{
    float lock = fabsf(wheel->steer);
    b3Vec3 place = { 0, 0, BOX_PHYSICS_CASTER_PLACE * ahead };
    b3Vec3 v = b3InvRotateVector(b3Body_GetTransform(above).q,
        b3Body_GetLocalPointVelocity(above, place));
    float share = wheel->caster * glm_clamp(v.z / BOX_PHYSICS_CASTER_SPEED, 0, 1);

    return share > 0 ? glm_clamp(asked + share * atan2f(v.x, v.z), -lock, lock) : asked;
}

void box_physics_wheel_update(
    ecs_world_t *world,
    ecs_entity_t e,
    const Wheel *wheel,
    PhysicsBody *body)
{
    ecs_entity_t root = box_physics_body_above(world, e);
    const PhysicsBody *above = box_physics_joint_above(world, e, body);
    const DriveControls *set = root ? ecs_get(world, root, DriveControls) : NULL;
    DriveControls controls = set ? *set : (DriveControls){0};
    if (above) {
        if (!b3Joint_IsValid(body->joint)) {
            box_physics_wheel_join(ecs_singleton_get(world, PhysicsState)->world, wheel, body,
                above);
        }

        const Gearbox *gearbox = ecs_get(world, root, Gearbox);
        const DriveStatus *status = ecs_get(world, root, DriveStatus);
        float move = glm_clamp(controls.move, -1, 1), brake = glm_clamp(controls.brake, 0, 1);
        float torque = fabsf(move) * wheel->torque, stop = brake * wheel->brake;
        float spin = move < 0 ? -wheel->spin : wheel->spin;
        if (gearbox) {
            float ratio = box_physics_gear_ratio(gearbox, status ? status->gear : 0);
            move = box_physics_gear_move(gearbox, &controls);
            spin = move > 0 && ratio != 0 ? wheel->spin / ratio : 0;
            bool over = b3WheelJoint_GetSpinSpeed(body->joint) * spin >
                spin * spin * BOX_PHYSICS_OVERSPIN;
            torque = (move > 0 && !over ? move : gearbox->drag) * wheel->torque * fabsf(ratio);
            stop = fmaxf(brake * wheel->handbrake, -move * wheel->brake);
        }

        if (stop > 0) {
            torque = stop;
            spin = 0;
        }

        b3WheelJoint_SetSpinMotorSpeed(body->joint, spin);
        b3WheelJoint_SetMaxSpinTorque(body->joint, torque);
        float angle = glm_clamp(controls.turn, -1, 1) * wheel->steer;
        angle = box_physics_caster_steer(wheel, above->id, body->anchor.z, angle);
        const Balance *balance = wheel->steer != 0 ? ecs_get(world, root, Balance) : NULL;
        if (balance) {
            angle = box_physics_balance_steer(balance, above->id, angle, body->anchor.z,
                box_physics_gravity(world));
        }

        b3WheelJoint_SetTargetSteeringAngle(body->joint, angle);
        if (move != 0 || controls.turn != 0) {
            b3Body_SetAwake(body->id, true);
        }
    }
}
