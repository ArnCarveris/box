/**
 * @file physics/pose.c
 * @brief Conversion between the local pose of an entity and the world pose of its body.
 *
 * A body has no scale and cannot be mirrored. The rotation of a body below a mirrored parent is
 * that of its entity with the X axis flipped, so that it stays a rotation.
 */

#include "physics.h"
#include "../transform/transform.h"
#include <float.h>
#include <math.h>

/** Get the frame of the parent of an entity.
 *
 * @param world The world
 * @param e The entity
 * @param transform Receives the world transform of the parent, the identity without a parent
 * @param axes Receives its axes without scale, perpendicular and of unit length
 * @return The sign of the X axis of a body in the frame, 0 when the parent is scaled to nothing
 */
static float box_physics_parent(
    const ecs_world_t *world,
    ecs_entity_t e,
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

bool box_physics_pose(
    const ecs_world_t *world,
    ecs_entity_t e,
    b3WorldTransform *out)
{
    WorldTransform buf, parent, local;
    mat3 axes, turned;
    versor q;
    const WorldTransform *t = box_transform_world(world, e, &buf);
    float sign = box_physics_parent(world, e, &parent, axes);
    bool result = t && sign != 0;
    if (result) {
        box_transform_local(&(Position){0}, ecs_get(world, e, Rotation), NULL, &local);
        glm_mat3_mul(axes, local.basis, turned);
        glm_vec3_scale(turned[0], sign, turned[0]);
        glm_mat3_quat(turned, q);
        glm_quat_normalize(q);
        out->p = (b3Pos){ t->position[0], t->position[1], t->position[2] };
        out->q = (b3Quat){ { q[0], q[1], q[2] }, q[3] };
    }

    return result;
}

bool box_physics_local(
    const ecs_world_t *world,
    ecs_entity_t e,
    const b3WorldTransform *pose,
    Position *p,
    Rotation *r)
{
    WorldTransform parent, placed = {
        .position = { pose->p.x, pose->p.y, pose->p.z },
        .basis = GLM_MAT3_IDENTITY_INIT
    };
    mat3 axes, turned;
    versor q = { pose->q.v.x, pose->q.v.y, pose->q.v.z, pose->q.s };
    float sign = box_physics_parent(world, e, &parent, axes);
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
