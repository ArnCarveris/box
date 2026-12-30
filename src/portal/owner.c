/**
 * @file portal/owner.c
 * @brief What portals add to the owners of sector (src/view/sector_owner.c): the pair code of each
 * portal, the side of a portal an owned entity is on and the sector a traversal starts in.
 */

#include "portal.h"

bool box_portal_owner_seen(
    uint32_t owner,
    const bool *seen,
    int32_t count)
{
    int32_t first = (int32_t)(owner % BOX_SECTOR_OWNER_SECOND) - 1;
    int32_t second = (int32_t)(owner / BOX_SECTOR_OWNER_SECOND) - 1;
    bool result = owner == 0;

    if (first >= 0 && first < count) {
        result = result || seen[first];
    }

    if (second >= 0 && second < count) {
        result = result || seen[second];
    }

    return result;
}

void box_portal_camera_sector(
    const ecs_world_t *world,
    const box_portal_index_t *index,
    ecs_entity_t e,
    box_portal_camera_t *camera)
{
    camera->sector = box_sector_carried(world, index->sector, e);
    camera->pinned = camera->sector == 0;
}

int32_t box_portal_sector_owned(
    const ecs_world_t *world,
    const box_portal_index_t *index,
    ecs_entity_t e,
    const float *p)
{
    ecs_entity_t owner = box_sector_owner(world, e);
    int32_t result = owner ? box_sector_index_of(index->sector, owner) : -1;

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

int32_t box_portal_sector_standing(
    const ecs_world_t *world,
    const box_portal_index_t *index,
    ecs_entity_t scene,
    ecs_entity_t e,
    const float *p)
{
    int32_t result = -1;

    if (!box_sector_index_has(index->sector, scene)) {
        goto done;
    }

    result = box_portal_sector_owned(world, index, e, p);

    if (result < 0) {
        result = box_sector_carried(world, index->sector, e);
    }

    if (result < 0) {
        result = box_sector_index_at(index->sector, scene, p);
    }

done:
    return result;
}

void box_portal_owners_index(
    box_portal_index_t *index)
{
    const box_portal_portal_t *portals = ecs_vec_first_t(&index->portals, box_portal_portal_t);
    int32_t i, count = ecs_vec_count(&index->portals);

    box_sector_owners_index(index->sector, false);

    for (i = 0; i < count; i ++) {
        const box_portal_portal_t *p = &portals[i];
        uint32_t code = box_sector_pair_code(p->front, p->back);

        if (code && p->link >= 0) {
            code = (uint32_t)(p->front + 1);
        }

        box_sector_owner_set(index->sector, p->entity, code);
    }

    portals = ecs_vec_first_t(&index->skipped, box_portal_portal_t);
    count = ecs_vec_count(&index->skipped);
    for (i = 0; i < count; i ++) {
        box_sector_owner_set(index->sector, portals[i].entity, (uint32_t)(portals[i].front + 1));
    }
}

box_sector_scope_t box_portal_scope_of(
    ecs_world_t *world,
    ecs_entity_t scene,
    ecs_entity_t e)
{
    const box_portal_index_t *index = box_portal_index(world);
    box_sector_scope_t result = {0};

    if (index && box_sector_index_has(index->sector, scene)) {
        result.index = index->sector;
        result.sector = box_sector_index_of(index->sector, box_sector_owner(world, e));
    }

    return result;
}
