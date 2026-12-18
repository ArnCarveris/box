/**
 * @file picking/ray.c
 * @brief Rays a module casts into a scene as picking does, such as the look of a player, and
 * the space a ray is in where it hits.
 */

#include "picking.h"
#include "../portal/portal.h"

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
    box_pick_ray_t ray = {
        .scene = scene,
        .max_distance = max_distance,
        .ignore = ignore,
        .from = ignore
    };
    ecs_os_zeromem(out);
    glm_vec3_copy(ECS_CONST_CAST(float*, origin), ray.origin);
    glm_vec3_normalize_to(ECS_CONST_CAST(float*, dir), ray.dir);
    if (ps && ps->state && glm_vec3_norm(ray.dir) > 0) {
        box_pick_hit(world, ps->state, &ray, out);
    }

    return out->entity != 0;
}

void box_pick_space_begin(
    const ecs_world_t *world,
    const box_pick_ray_t *ray,
    box_pick_space_t *out)
{
    const box_portal_index_t *index = box_portal_index(ECS_CONST_CAST(ecs_world_t*, world));
    const WorldTransform *transform = NULL;

    out->index = NULL;
    out->space = -1;
    glm_vec3_copy(ECS_CONST_CAST(float*, ray->origin), out->start);

    if (!index || ray->ortho || !box_space_index_has(index->space, ray->scene)) {
        goto done;
    }

    if (ray->from && ecs_is_alive(world, ray->from)) {
        transform = ecs_get(world, ray->from, WorldTransform);
    }

    if (transform) {
        out->start[0] = (float)transform->position[0];
        out->start[1] = (float)transform->position[1];
        out->start[2] = (float)transform->position[2];
    }

    out->index = index;
    out->space = box_space_carried(world, index->space, ray->from);

    if (out->space < 0) {
        out->space = box_space_index_at(index->space, ray->scene, out->start);
    }

done:
    return;
}

bool box_pick_space_admits(
    const ecs_world_t *world,
    const box_pick_space_t *space,
    const box_pick_ray_t *ray,
    ecs_entity_t e,
    float t)
{
    bool result = true;

    if (space->index) {
        vec3 point;
        int32_t at;
        uint32_t owner = box_space_owner_code(space->index->space, box_space_owner(world, e));

        glm_vec3_scale(ECS_CONST_CAST(float*, ray->dir), t, point);
        glm_vec3_add(point, ECS_CONST_CAST(float*, ray->origin), point);
        at = box_portal_index_space_walk(space->index, ray->scene, space->start, point,
            space->space);
        result = box_space_owner_admits(owner, at);
    }

    return result;
}
