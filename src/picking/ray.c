/**
 * @file picking/ray.c
 * @brief Rays a module casts into a scene as picking does, such as the look of a player.
 */

#include "picking.h"

bool box_pick_under(
    const ecs_world_t *world,
    ecs_entity_t e,
    ecs_entity_t root)
{
    int32_t depth = 0;
    bool result = false;
    for (; e && !result && depth < BOX_PICK_CHAIN_MAX; depth ++) {
        result = e == root;
        e = ecs_get_parent(world, e);
    }

    return result;
}

bool box_pick_ray(
    const ecs_world_t *world,
    ecs_entity_t scene,
    const vec3 origin,
    const vec3 dir,
    float max_distance,
    ecs_entity_t ignore,
    PickHit *out)
{
    const PickingState *ps = ecs_id(PickingState) ?
        ecs_singleton_get(world, PickingState) : NULL;
    box_pick_ray_t ray = { .scene = scene, .max_distance = max_distance, .ignore = ignore };
    ecs_os_zeromem(out);
    glm_vec3_copy(ECS_CONST_CAST(float*, origin), ray.origin);
    glm_vec3_normalize_to(ECS_CONST_CAST(float*, dir), ray.dir);
    if (ps && ps->state && glm_vec3_norm(ray.dir) > 0) {
        box_pick_hit(world, ps->state, &ray, out);
    }

    return out->entity != 0;
}
