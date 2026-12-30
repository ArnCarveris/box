/**
 * @file controllers/cast.c
 * @brief Rays against one shape and the shapes that block controllers, for the queries that are
 * not a move: the ground below a body and the volumes that stay dry.
 */

#include "controllers.h"
#include "../spatial/spatial.h"

bool box_collider_solid(
    const ecs_world_t *world,
    ecs_entity_t e)
{
    return !ecs_id(Water) || !ecs_has(world, e, Water);
}

bool box_collider_cast(
    const ecs_world_t *world,
    ecs_entity_t e,
    const dvec3 relative_to,
    const vec3 origin,
    const vec3 dir,
    float max,
    float *t,
    vec3 normal)
{
    ControllerScratch *scratch = ECS_CONST_CAST(ControllerScratch*,
        ecs_singleton_get(world, ControllerScratch));
    box_spatial_shape_t shape;
    box_collider_t c;
    bool result = false;
    if (scratch && box_spatial_shape_of(world, e, &shape)) {
        box_collider_resolve(world, scratch, &shape, relative_to, &c);
        result = box_collider_ray(&c, origin, dir, max, t, normal);
    }

    return result;
}
