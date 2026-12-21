/**
 * @file portal/owner.c
 * @brief What portals add to the owners of space (src/space/owner.c): the pair code of each
 * portal, the side of a portal an owned entity is on and the space a traversal starts in.
 */

#include "portal.h"

bool box_portal_owner_seen(
    uint32_t owner,
    const bool *seen,
    int32_t count)
{
    int32_t first = (int32_t)(owner % BOX_SPACE_OWNER_SECOND) - 1;
    int32_t second = (int32_t)(owner / BOX_SPACE_OWNER_SECOND) - 1;
    bool result = owner == 0;

    if (first >= 0 && first < count) {
        result = result || seen[first];
    }

    if (second >= 0 && second < count) {
        result = result || seen[second];
    }

    return result;
}

void box_portal_camera_space(
    const ecs_world_t *world,
    const box_portal_index_t *index,
    ecs_entity_t e,
    box_portal_camera_t *camera)
{
    camera->space = box_space_carried(world, index->space, e);
    camera->pinned = PortalFeedEye && e && ecs_is_alive(world, e) &&
        ecs_has_id(world, e, PortalFeedEye);
}

int32_t box_portal_space_owned(
    const ecs_world_t *world,
    const box_portal_index_t *index,
    ecs_entity_t e,
    const float *p)
{
    ecs_entity_t owner = box_space_owner(world, e);
    int32_t result = owner ? box_space_index_of(index->space, owner) : -1;

    if (owner && result < 0) {
        int32_t portal = box_portal_index_portal(index, owner);

        if (portal >= 0) {
            const box_portal_portal_t *a = ecs_vec_get_t(&index->portals, box_portal_portal_t,
                portal);
            float side = glm_vec3_dot(ECS_CONST_CAST(float*, a->normal),
                ECS_CONST_CAST(float*, p)) + a->d;

            result = side < 0 ? a->front : a->back;
        }
    }

    return result;
}

void box_portal_owners_index(
    box_portal_index_t *index)
{
    const box_portal_portal_t *portals = ecs_vec_first_t(&index->portals, box_portal_portal_t);
    int32_t i, count = ecs_vec_count(&index->portals);

    box_space_owners_index(index->space, false);

    for (i = 0; i < count; i ++) {
        const box_portal_portal_t *p = &portals[i];
        uint32_t code = box_space_pair_code(p->front, p->back);

        if (code && p->link >= 0) {
            code = (uint32_t)(p->front + 1);
        }

        box_space_owner_set(index->space, p->entity, code);
    }

    portals = ecs_vec_first_t(&index->dormant, box_portal_portal_t);
    count = ecs_vec_count(&index->dormant);
    for (i = 0; i < count; i ++) {
        box_space_owner_set(index->space, portals[i].entity, (uint32_t)(portals[i].front + 1));
    }
}
