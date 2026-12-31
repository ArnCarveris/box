/**
 * @file render/view_sight.c
 * @brief What the views of a frame see of an entity, and which texture surface renders a view.
 */

#include "view_sight.h"
#include "../portal/portal.h"

/* Widest aspect ratio a view is checked at: the sight test stays generous, never too narrow */
#define BOX_RENDER_VIEW_SIGHT_ASPECT (2.0f)

/** Check whether a view sees a sphere: in the frustum of its camera, within range of its eye,
 * and in a sector its portal traversal saw when it culls by portals.
 *
 * @param p The packet of the frame
 * @param v The view
 * @param center Center of the sphere in world space
 * @param radius Radius of the sphere
 * @param range Farthest distance of the eye from the center, 0 for any
 * @param owner Owner code of the sphere (box_sector_owner_code)
 * @return Whether the view sees the sphere
 */
static bool box_render_view_sight_sees(
    const box_render_packet_t *p,
    const box_render_view_t *v,
    const vec3 center,
    float radius,
    float range,
    uint32_t owner)
{
    const Camera *c = &v->camera_data;
    vec3 eye, bounds[2];
    vec4 planes[6];
    mat4 proj, view_proj;
    bool result = false;

    glm_vec3_copy(ECS_CONST_CAST(float*, v->camera_transform[3]), eye);
    if (range > 0 && glm_vec3_distance(eye, ECS_CONST_CAST(float*, center)) > range + radius) {
        goto done;
    }

    box_camera_projection(c, glm_max(c->aspect_ratio, BOX_RENDER_VIEW_SIGHT_ASPECT), 1.0f, proj);
    glm_mat4_mul(proj, ECS_CONST_CAST(vec4*, v->view_matrix), view_proj);
    glm_frustum_planes(view_proj, planes);

    glm_vec3_subs(ECS_CONST_CAST(float*, center), radius, bounds[0]);
    glm_vec3_adds(ECS_CONST_CAST(float*, center), radius, bounds[1]);
    if (!glm_aabb_frustum(bounds, planes)) {
        goto done;
    }

    if (v->portal_count > 0) {
        const vec4 *block = ecs_vec_get_t(&p->portals, vec4, v->portal_first);

        result = box_portal_block_sees(block, owner, bounds[0], bounds[1]);
    } else {
        result = true;
    }

done:
    return result;
}

ecs_entity_t box_render_view_texture_surface(
    const ecs_world_t *world,
    const box_render_view_t *v)
{
    ecs_entity_t result = 0;

    if (!ecs_id(Surface) || !v->parent) {
        goto done;
    }

    ecs_iter_t it = ecs_each(ECS_CONST_CAST(ecs_world_t*, ecs_get_world(world)), Surface);

    while (ecs_each_next(&it)) {
        const Surface *s = ecs_field(&it, Surface, 0);
        int32_t i;

        for (i = 0; i < it.count && !result; i ++) {
            if (s[i].texture && s[i].view_root && v->parent == s[i].view_root) {
                result = it.entities[i];
            }
        }
    }

done:
    return result;
}

bool box_render_window_views_see(
    const ecs_world_t *world,
    const box_render_packet_t *p,
    ecs_entity_t e,
    float radius,
    float range)
{
    WorldTransform buf;
    const WorldTransform *transform = ecs_is_alive(world, e)
        ? box_transform_world(world, e, &buf)
        : NULL;
    const box_portal_index_t *index = box_portal_index(ECS_CONST_CAST(ecs_world_t*, world));
    int32_t i, count = ecs_vec_count(&p->views);
    uint32_t owner = 0;
    bool result = false;
    vec3 center;

    if (!transform) {
        goto done;
    }

    box_dvec3_rel(transform->position, p->origin, center);
    if (index) {
        owner = box_sector_owner_code(index->sector, box_sector_owner(world, e));
    }

    for (i = 0; i < count && !result; i ++) {
        const box_render_view_t *v = ecs_vec_get_t(&p->views, box_render_view_t, i);

        if (v->target || v->camera_data.ortho || box_render_view_texture_surface(world, v)) {
            continue;
        }

        result = box_render_view_sight_sees(p, v, center, radius, range, owner);
    }

done:
    return result;
}

bool box_render_view_sees_owner(
    const box_render_packet_t *p,
    const box_render_view_t *v,
    uint32_t owner)
{
    const float min[3] = { -1e30f, -1e30f, -1e30f }, max[3] = { 1e30f, 1e30f, 1e30f };

    return v->portal_count <= 0 || box_portal_block_sees(
        ecs_vec_get_t(&p->portals, vec4, v->portal_first), owner, min, max);
}
