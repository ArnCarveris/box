/**
 * @file controllers/pose.c
 * @brief The world transform of a mover as its Position, Rotation and Scale are now.
 *
 * The WorldTransform of a mover, and of a mover on it (a hatch of a Vessel), is written after the
 * controllers have run, so a mover moved earlier in the frame would carry its riders a frame late.
 * Its colliders keep that last pose until then, so a rider moves among them before it rides.
 *
 * An ancestor without a Position, as a room of a ship that only groups its parts, places nothing:
 * the pose goes on through it to its parent. One with ManualTransform is placed by its
 * WorldTransform.
 */

#include "controllers.h"

/** Get the local transform of an entity from its Position, Rotation and Scale.
 *
 * @param p The position
 * @param r The rotation, NULL for none
 * @param s The scale, NULL for none
 * @param out Receives the transform
 */
static void box_pose_local(
    const Position *p,
    const Rotation *r,
    const Scale *s,
    mat4 out)
{
    glm_translate_make(out, (vec3){ p->x, p->y, p->z });
    if (r) {
        mat4 turn;
        glm_euler_yxz((vec3){ r->x, r->y, r->z }, turn);
        glm_mat4_mul(out, turn, out);
    }

    if (s) {
        glm_scale(out, (vec3){ s->x, s->y, s->z });
    }
}

bool box_controller_pose(
    const ecs_world_t *world,
    ecs_entity_t e,
    mat4 out)
{
    const Position *p = ecs_get(world, e, Position);
    bool manual = !p && ecs_has_id(world, e, ManualTransform);
    ecs_entity_t parent = manual ? 0 : ecs_get_parent(world, e);
    WorldTransform buf;
    mat4 up;
    bool placed = parent && box_controller_pose(world, parent, up);
    const WorldTransform *own = NULL;
    bool result = true;

    if (p) {
        mat4 local;
        box_pose_local(p, ecs_get(world, e, Rotation), ecs_get(world, e, Scale), local);
        if (placed) {
            glm_mat4_mul(up, local, out);
        } else {
            glm_mat4_copy(local, out);
        }
    } else if (placed) {
        glm_mat4_copy(up, out);
    } else {
        own = box_transform_world(world, e, &buf);
        result = own != NULL;
        if (own) {
            glm_mat4_copy(ECS_CONST_CAST(vec4*, own->m), out);
        }
    }

    return result;
}
