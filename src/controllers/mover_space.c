/**
 * @file controllers/mover_space.c
 * @brief The Box3D world a controller moves in (mover_space.h).
 */

#include "mover_space.h"
#include "move_sector.h"

void box_mover_space_get(
    ecs_world_t *world,
    int32_t space,
    box_mover_space_t *out)
{
    const PhysicsState *state = ecs_singleton_get(world, PhysicsState);
    ecs_entity_t mover = ecs_vec_get_t(&state->spaces, box_physics_space_t, space)->mover;
    mat4 pose;
    out->world = box_physics_space_world(world, space);
    out->frame = b3WorldTransform_identity;
    if (mover && ecs_is_alive(world, mover) && box_controller_pose(world, mover, pose)) {
        versor q;
        glm_mat4_quat(pose, q);
        glm_quat_normalize(q);
        out->frame.p = (b3Pos){ pose[3][0], pose[3][1], pose[3][2] };
        out->frame.q = (b3Quat){ { q[0], q[1], q[2] }, q[3] };
    }
}

bool box_mover_space_find(
    ecs_world_t *world,
    ecs_entity_t e,
    const Position *p,
    box_mover_space_t *out)
{
    const PhysicsState *state = ecs_singleton_get(world, PhysicsState);
    bool result = state && state->used;
    if (result) {
        box_controller_body_t body = { .entity = e, .scene = box_view_scene_of(world, e) };
        box_sector_scope_t scope;
        box_move_sector_find(world, &body, &p->x, &scope);
        box_mover_space_get(world,
            box_physics_space_at(state, scope.index ? scope.sector : 0), out);
    }

    return result;
}

b3Pos box_mover_space_enter(
    const box_mover_space_t *space,
    const Position *p)
{
    return b3OffsetPos(b3Pos_zero,
        b3InvTransformWorldPoint(space->frame, (b3Pos){ p->x, p->y, p->z }));
}

Position box_mover_space_leave(
    const box_mover_space_t *space,
    b3Pos p)
{
    b3Pos out = b3TransformWorldPoint(space->frame, b3SubPos(p, b3Pos_zero));

    return (Position){ out.x, out.y, out.z };
}
