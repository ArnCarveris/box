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

/** Find the ground of the terrains of a scene at a point: the highest surface of the ones
 * resident there, asking the others for it.
 *
 * @param world The world
 * @param scene The scene
 * @param point The point in world space
 * @param out The ground, raised to a terrain above it
 */
static void box_pick_ground_terrains(
    ecs_world_t *world,
    ecs_entity_t scene,
    const vec3 point,
    GroundHit *out)
{
    int32_t i;
    ecs_iter_t it = ecs_each_id(world, ecs_id(Terrain));
    while (ecs_each_next(&it)) {
        for (i = 0; i < it.count; i ++) {
            ecs_entity_t t = it.entities[i];
            double o[3], y = 0;
            vec3 n;
            if (box_view_scene_of(world, t) != scene) {
                continue;
            }

            box_terrain_origin(world, t, o);
            double lx = (double)point[0] - o[0], lz = (double)point[2] - o[2];
            if (!box_terrain_resident(world, t, lx, lz, lx, lz)) {
                out->known = false;
                box_terrain_request(world, t, lx, lz, lx, lz);
            }

            if (box_terrain_ground(world, t, point[0], point[2], &y, n) &&
                (!out->valid || (float)y > out->point[1]))
            {
                out->valid = true;
                out->entity = t;
                out->point[0] = point[0];
                out->point[1] = (float)y;
                out->point[2] = point[2];
                glm_vec3_copy(n, out->normal);
            }
        }
    }
}

bool box_pick_ground(
    ecs_world_t *world,
    ecs_entity_t scene,
    const vec3 point,
    ecs_entity_t ignore,
    GroundHit *out)
{
    const PickingState *ps = ecs_id(PickingState) ?
        ecs_singleton_get(world, PickingState) : NULL;
    box_pick_ray_t ray = { .scene = scene, .dir = { 0, -1, 0 }, .ignore = ignore };
    PickHit hit = {0};
    ecs_os_zeromem(out);
    out->known = true;
    out->normal[1] = 1.0f;
    glm_vec3_copy(ECS_CONST_CAST(float*, point), ray.origin);
    if (ps && ps->state) {
        box_pick_hit(world, ps->state, &ray, &hit);
    }

    if (hit.entity && !(ecs_id(Terrain) && ecs_has(world, hit.entity, Terrain))) {
        box_pick_mesh_hit_t mh = {0};
        float t = 0;
        vec2 uv;
        out->valid = true;
        out->entity = hit.entity;
        glm_vec3_copy(hit.point, out->point);
        if (box_pick_mesh(world, ps->state, hit.entity, ray.origin, ray.dir, &t, uv, &mh) &&
            glm_vec3_norm(mh.normal) > 0)
        {
            mat4 m, inv;
            box_pick_transform(world, hit.entity, m);
            glm_mat4_inv(m, inv);
            glm_mat4_transpose(inv);
            glm_mat4_mulv3(inv, mh.normal, 0.0f, out->normal);
            glm_vec3_normalize(out->normal);
            if (out->normal[1] < 0) {
                glm_vec3_negate(out->normal);
            }
        }
    }

    if (ecs_id(Terrain)) {
        box_pick_ground_terrains(world, scene, point, out);
    }

    return out->valid;
}
