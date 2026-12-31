/**
 * @file controllers/ride.c
 * @brief Carries a controlled body with the mover it stands on: a walker on the deck of a
 * moving ship goes and turns with it.
 */

#include "controllers.h"
#include "mover_space.h"
#include "../spatial/index.h"
#include <math.h>

/** Get the yaw a transform turns about the vertical axis.
 *
 * @param m The transform
 * @return The yaw in radians, as Rotation.y turns
 */
static float box_ride_yaw(
    mat4 m)
{
    return atan2f(-m[0][2], m[0][0]);
}

/** Get where the colliders of a mover are: where it was last drawn, and for a dynamic body where
 * the step took it since. In a room of a body that moves they all went with that body; elsewhere
 * those of a platform on it follow only in the next step.
 *
 * @param world The world
 * @param rider The body that moves among them
 * @param mover The mover
 * @param out Receives the transform
 * @return Whether the mover was drawn yet
 */
static bool box_ride_colliders(
    ecs_world_t *world,
    ecs_entity_t rider,
    ecs_entity_t mover,
    mat4 out)
{
    WorldTransform buf;
    const WorldTransform *t = box_transform_world(world, mover, &buf);
    if (t) {
        WorldTransform now = *t;
        box_mover_space_t space = { 0 };
        box_mover_space_find(world, rider, ecs_get(world, rider, Position), &space);
        box_physics_carry(world, mover, space.mover != 0, &now);
        box_transform_mat4(&now, NULL, out);
    }

    return t != NULL;
}

bool box_controller_ride(
    ecs_world_t *world,
    ecs_entity_t rider,
    ecs_entity_t *carrier,
    float *pose,
    Position *p,
    Rotation *r)
{
    mat4 now, last, rest, delta;
    vec3 at;
    bool result = false;
    bool placed = false;

    if (*carrier && !ecs_is_alive(world, *carrier)) {
        *carrier = 0;
    }

    if (*carrier) {
        placed = rider ? box_ride_colliders(world, rider, *carrier, now) :
            box_controller_pose(world, *carrier, now);
    }

    if (placed) {
        ecs_os_memcpy(last, pose, ECS_SIZEOF(mat4));
        glm_mat4_inv(last, rest);
        glm_mat4_mul(now, rest, delta);
        glm_mat4_mulv3(delta, (vec3){ p->x, p->y, p->z }, 1.0f, at);
        result = at[0] != p->x || at[1] != p->y || at[2] != p->z;
        p->x = at[0];
        p->y = at[1];
        p->z = at[2];

        if (r) {
            float yaw = box_ride_yaw(delta);
            result = result || yaw != 0;
            r->y += yaw;
        }

        ecs_os_memcpy(pose, now, ECS_SIZEOF(mat4));
    }

    return result;
}

void box_controller_board(
    ecs_world_t *world,
    ecs_entity_t rider,
    ecs_entity_t shape,
    ecs_entity_t *carrier,
    float *pose)
{
    ecs_entity_t mover = shape ? box_transform_mover_of(world, shape) : 0;
    mat4 now;

    if (mover != *carrier) {
        bool placed = mover && box_controller_pose(world, mover, now);
        *carrier = placed ? mover : 0;
        if (placed && !box_ride_colliders(world, rider, mover, (vec4*)pose)) {
            ecs_os_memcpy(pose, now, ECS_SIZEOF(mat4));
        }
    }
}
