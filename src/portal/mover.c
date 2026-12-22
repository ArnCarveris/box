/**
 * @file portal/mover.c
 * @brief Portals and occluders that movers of the sector index carry (src/view/sector_mover.c).
 *
 * A mover is an entity with DynamicTransform, such as a ship. What it carries is kept at the rest
 * of the mover, where it stood when the index was built but not turned, in the rest arrays of the
 * index.
 *
 * Point queries bring the point into the rest instead of moving the outlines. The portals, the
 * occluders, the sectors' box and the boxes the cull pass tests are placed where the mover is.
 */

#include "portal.h"
#include <float.h>
#include <math.h>

/** Copy one array of the index into its rest array.
 *
 * @param from The array
 * @param to The rest array
 * @param size Size of an element
 */
static void box_portal_movers_keep(
    const ecs_vec_t *from,
    ecs_vec_t *to,
    ecs_size_t size)
{
    int32_t count = ecs_vec_count(from);

    ecs_vec_set_count(NULL, to, size, count);
    if (count) {
        ecs_os_memcpy(ecs_vec_first(to), ecs_vec_first(from), size * count);
    }
}

/** Bring an occluder along with its mover.
 *
 * @param m The transform to apply
 * @param from The occluder
 * @param o The occluder, receives its center and normal
 */
static void box_portal_mover_occluder(
    mat4 m,
    const box_portal_occluder_t *from,
    box_portal_occluder_t *o)
{
    glm_mat4_mulv3(m, ECS_CONST_CAST(float*, from->center), 1.0f, o->center);
    glm_mat4_mulv3(m, ECS_CONST_CAST(float*, from->normal), 0.0f, o->normal);
    glm_vec3_normalize(o->normal);
}

void box_portal_movers_rest(
    box_portal_index_t *index)
{
    const box_sector_mover_t *movers = ecs_vec_first_t(&index->sector->movers,
        box_sector_mover_t);
    const box_portal_portal_t *portals = ecs_vec_first_t(&index->portals, box_portal_portal_t);
    const box_portal_occluder_t *occluders = ecs_vec_first_t(&index->occluders,
        box_portal_occluder_t);
    int32_t i;

    box_portal_movers_keep(&index->portals, &index->rest_portals,
        ECS_SIZEOF(box_portal_portal_t));
    box_portal_movers_keep(&index->occluders, &index->rest_occluders,
        ECS_SIZEOF(box_portal_occluder_t));

    for (i = 0; i < ecs_vec_count(&index->portals); i ++) {
        if (portals[i].mover >= 0) {
            box_portal_mover_portal(ECS_CONST_CAST(vec4*, movers[portals[i].mover].inverse),
                &portals[i], ecs_vec_get_t(&index->rest_portals, box_portal_portal_t, i));
        }
    }

    for (i = 0; i < ecs_vec_count(&index->occluders); i ++) {
        if (occluders[i].mover >= 0) {
            box_portal_mover_occluder(ECS_CONST_CAST(vec4*, movers[occluders[i].mover].inverse),
                &occluders[i], ecs_vec_get_t(&index->rest_occluders, box_portal_occluder_t, i));
        }
    }
}

void box_portal_mover_portal(
    mat4 m,
    const box_portal_portal_t *r,
    box_portal_portal_t *p)
{
    int32_t k;

    glm_mat4_mulv3(m, ECS_CONST_CAST(float*, r->center), 1.0f, p->center);
    glm_mat4_mulv3(m, ECS_CONST_CAST(float*, r->normal), 0.0f, p->normal);
    glm_mat4_mulv3(m, ECS_CONST_CAST(float*, r->right), 0.0f, p->right);
    glm_mat4_mulv3(m, ECS_CONST_CAST(float*, r->up), 0.0f, p->up);
    glm_vec3_normalize(p->normal);
    glm_vec3_normalize(p->right);
    glm_vec3_normalize(p->up);
    p->d = -glm_vec3_dot(p->normal, p->center);
    glm_vec3_fill(p->min, FLT_MAX);
    glm_vec3_fill(p->max, -FLT_MAX);

    for (k = 0; k < 4; k ++) {
        glm_mat4_mulv3(m, ECS_CONST_CAST(float*, r->verts[k]), 1.0f, p->verts[k]);
        glm_vec3_minv(p->min, p->verts[k], p->min);
        glm_vec3_maxv(p->max, p->verts[k], p->max);
    }
}

void box_portal_movers_place(
    ecs_world_t *world,
    box_portal_index_t *index)
{
    const box_sector_mover_t *movers = ecs_vec_first_t(&index->sector->movers,
        box_sector_mover_t);
    box_portal_portal_t *portals = ecs_vec_first_t(&index->portals, box_portal_portal_t);
    const box_portal_portal_t *rest = ecs_vec_first_t(&index->rest_portals,
        box_portal_portal_t);
    box_portal_occluder_t *occluders = ecs_vec_first_t(&index->occluders,
        box_portal_occluder_t);
    const box_portal_occluder_t *rest_occluders = ecs_vec_first_t(&index->rest_occluders,
        box_portal_occluder_t);
    int32_t i, count = ecs_vec_count(&index->portals);

    for (i = 0; i < count; i ++) {
        int32_t mover = portals[i].mover;

        if (mover >= 0) {
            box_portal_mover_portal(ECS_CONST_CAST(vec4*, movers[mover].delta), &rest[i],
                &portals[i]);
        }
    }

    count = ecs_vec_count(&index->occluders);
    for (i = 0; i < count; i ++) {
        box_portal_occluder_t *o = &occluders[i];
        const box_portal_occluder_t *r = &rest_occluders[i];

        if (o->mover >= 0) {
            box_portal_mover_occluder(ECS_CONST_CAST(vec4*, movers[o->mover].delta), r, o);
        }
    }

    box_portal_index_warps(world, index);
}
