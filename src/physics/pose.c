/**
 * @file physics/pose.c
 * @brief Conversion between the local pose of an entity and the world pose of its body.
 *
 * A body has no scale and cannot be mirrored. The rotation of a body below a mirrored parent is
 * that of its entity with the X axis flipped, so that it stays a rotation.
 */

#include "space.h"
#include "../transform/transform.h"
#include <float.h>
#include <math.h>

b3WorldTransform box_physics_pose_world(
    const ecs_world_t *world,
    int32_t space,
    bool stepped,
    b3WorldTransform pose)
{
    b3WorldTransform frame;
    bool moving = box_physics_space_frame(world, space, stepped, &frame);

    return moving ? b3MulWorldTransforms(frame,
        b3InvMulWorldTransforms(b3WorldTransform_identity, pose)) : pose;
}

/** Get the dynamic body an entity is or is part of.
 *
 * @param world The world
 * @param e The entity
 * @param all Look above a body that is not dynamic too
 * @return The body, NULL for none
 */
static const PhysicsBody* box_physics_dynamic_of(
    const ecs_world_t *world,
    ecs_entity_t e,
    bool all)
{
    const PhysicsBody *result = NULL;
    ecs_entity_t root = ecs_has(world, e, RigidBody) ? e : box_physics_body_above(world, e);
    while (root && !result) {
        const PhysicsBody *body = ecs_get(world, root, PhysicsBody);
        bool dynamic = body && b3Body_IsValid(body->id) &&
            b3Body_GetType(body->id) == b3_dynamicBody;
        result = dynamic ? body : NULL;
        root = all ? box_physics_body_above(world, root) : 0;
    }

    return result;
}

void box_physics_carry(
    const ecs_world_t *world,
    ecs_entity_t e,
    bool all,
    WorldTransform *transform)
{
    const PhysicsBody *body = box_physics_dynamic_of(world, e, all);
    if (body) {
        int32_t space = body->spaces[0];
        b3WorldTransform now = box_physics_pose_world(world, space, true,
            b3Body_GetTransform(body->id));
        b3WorldTransform before = box_physics_pose_world(world, space, false, body->before);
        b3Quat turn = b3MulQuat(now.q, b3Conjugate(before.q));
        b3Vec3 offset = b3RotateVector(turn, b3SubPos((b3Pos){ transform->position[0],
            transform->position[1], transform->position[2] }, before.p));
        b3Pos p = b3OffsetPos(now.p, offset);
        mat3 m;
        glm_quat_mat3((versor){ turn.v.x, turn.v.y, turn.v.z, turn.s }, m);
        glm_mat3_mul(m, transform->basis, transform->basis);
        transform->position[0] = p.x;
        transform->position[1] = p.y;
        transform->position[2] = p.z;
    }
}

/** Get the frame of the parent of an entity.
 *
 * @param world The world
 * @param e The entity
 * @param transform Receives the world transform of the parent, the identity without a parent
 * @param stepped Get the frame after the step
 * @param axes Receives its axes without scale, perpendicular and of unit length
 * @return The sign of the X axis of a body in the frame, 0 when the parent is scaled to nothing
 */
static float box_physics_parent(
    const ecs_world_t *world,
    ecs_entity_t e,
    bool stepped,
    WorldTransform *transform,
    mat3 axes)
{
    WorldTransform buf;
    ecs_entity_t parent = ecs_get_parent(world, e);
    const WorldTransform *t = parent ?
        transformGetParentWorldTransform(world, parent, &buf) : NULL;
    float det, sign = 0;
    if (t) {
        *transform = *t;
    } else {
        *transform = (WorldTransform){ .basis = GLM_MAT3_IDENTITY_INIT };
    }

    if (stepped && parent) {
        box_physics_carry(world, parent, true, transform);
    }

    det = glm_mat3_det(transform->basis);
    if (isfinite(det) && fabsf(det) > FLT_MIN) {
        sign = det < 0 ? -1.0f : 1.0f;
        glm_vec3_normalize_to(transform->basis[1], axes[1]);
        glm_vec3_crossn(axes[1], transform->basis[2], axes[0]);
        glm_vec3_cross(axes[0], axes[1], axes[2]);
        glm_vec3_scale(axes[0], sign, axes[0]);
    }

    return sign;
}

bool box_physics_pose_in(
    const ecs_world_t *world,
    ecs_entity_t e,
    int32_t space,
    b3WorldTransform *out)
{
    WorldTransform buf, parent, local;
    b3WorldTransform frame;
    mat3 axes, turned;
    versor q;
    const WorldTransform *t = box_transform_world(world, e, &buf);
    float sign = box_physics_parent(world, e, false, &parent, axes);
    bool result = t && sign != 0;
    if (result) {
        box_transform_local(&(Position){0}, ecs_get(world, e, Rotation), NULL, &local);
        glm_mat3_mul(axes, local.basis, turned);
        glm_vec3_scale(turned[0], sign, turned[0]);
        glm_mat3_quat(turned, q);
        glm_quat_normalize(q);
        out->p = (b3Pos){ t->position[0], t->position[1], t->position[2] };
        out->q = (b3Quat){ { q[0], q[1], q[2] }, q[3] };
        if (box_physics_space_frame(world, space, false, &frame)) {
            *out = b3MulWorldTransforms(b3WorldTransform_identity,
                b3InvMulWorldTransforms(frame, *out));
        }
    }

    return result;
}

bool box_physics_pose(
    const ecs_world_t *world,
    ecs_entity_t e,
    b3WorldTransform *out)
{
    int32_t spaces[2];
    box_physics_spaces_of(world, e, spaces);

    return box_physics_pose_in(world, e, spaces[0], out);
}

bool box_physics_local(
    const ecs_world_t *world,
    ecs_entity_t e,
    const b3WorldTransform *pose,
    Position *p,
    Rotation *r)
{
    int32_t spaces[2];
    box_physics_spaces_of(world, e, spaces);
    b3WorldTransform at = box_physics_pose_world(world, spaces[0], true, *pose);
    WorldTransform parent, placed = {
        .position = { at.p.x, at.p.y, at.p.z },
        .basis = GLM_MAT3_IDENTITY_INIT
    };
    mat3 axes, turned;
    versor q = { at.q.v.x, at.q.v.y, at.q.v.z, at.q.s };
    float sign = box_physics_parent(world, e, true, &parent, axes);
    if (sign != 0) {
        box_transform_inverse(&parent, &parent);
        box_transform_mul(&parent, &placed, &placed);
        *p = (Position){ placed.position[0], placed.position[1], placed.position[2] };
        glm_quat_mat3(q, turned);
        glm_vec3_scale(turned[0], sign, turned[0]);
        glm_mat3_transpose(axes);
        glm_mat3_mul(axes, turned, turned);
        box_transform_rotation(turned, r);
    }

    return sign != 0;
}
