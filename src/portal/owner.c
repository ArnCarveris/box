/**
 * @file portal/owner.c
 * @brief The spaces that own entities: InSpace, the owner of an entity and the code the cull pass
 * tests it with.
 *
 * A code is the slot of a space plus one (portal.h), which a space keeps while others come and
 * go, so codes stay when a space is added or removed.
 */

#include "portal.h"

ECS_TAG_DECLARE(InSpace);

void box_portal_owners_import(
    ecs_world_t *world)
{
    ECS_TAG_DEFINE(world, InSpace);
    ecs_add_id(world, InSpace, EcsRelationship);
    ecs_add_id(world, InSpace, EcsExclusive);
}

ecs_entity_t box_portal_owner(
    const ecs_world_t *world,
    ecs_entity_t e)
{
    ecs_entity_t result = 0;
    bool found = false;

    if (!InSpace) {
        goto done;
    }

    for (; e && !found; e = ecs_get_parent(world, e)) {
        result = ecs_get_target(world, e, InSpace, 0);

        if (!result && (ecs_has(world, e, VisSpace) || ecs_has(world, e, VisPortal))) {
            result = e;
        }

        found = result != 0;
    }

done:
    return result;
}

uint32_t box_portal_owner_code(
    const box_portal_index_t *index,
    ecs_entity_t owner)
{
    const uint64_t *code = NULL;
    uint32_t result = BOX_PORTAL_OWNER_OUTDOORS;

    if (owner) {
        code = ecs_map_get(&index->owners, owner);
        result = code ? (uint32_t)*code : 0;
    }

    return result;
}

bool box_portal_owner_seen(
    uint32_t owner,
    const bool *seen,
    int32_t count)
{
    int32_t first = (int32_t)(owner % BOX_PORTAL_OWNER_SECOND) - 1;
    int32_t second = (int32_t)(owner / BOX_PORTAL_OWNER_SECOND) - 1;
    bool result = owner == 0;

    if (first >= 0 && first < count) {
        result = result || seen[first];
    }

    if (second >= 0 && second < count) {
        result = result || seen[second];
    }

    return result;
}

void box_portal_owners_index(
    box_portal_index_t *index)
{
    const box_portal_space_t *spaces = ecs_vec_first_t(&index->spaces, box_portal_space_t);
    const box_portal_portal_t *portals = ecs_vec_first_t(&index->portals, box_portal_portal_t);
    int32_t i, space_count = ecs_vec_count(&index->spaces);
    int32_t portal_count = ecs_vec_count(&index->portals);

    ecs_map_clear(&index->owners);

    for (i = 1; i < space_count && i + 1 < (int32_t)BOX_PORTAL_OWNER_SECOND; i ++) {
        if (spaces[i].entity) {
            ecs_map_insert(&index->owners, spaces[i].entity, (uint64_t)(i + 1));
        }
    }

    for (i = 0; i < portal_count; i ++) {
        const box_portal_portal_t *p = &portals[i];
        uint64_t code = 0;

        if (p->front + 1 < (int32_t)BOX_PORTAL_OWNER_SECOND &&
            p->back + 1 < (int32_t)BOX_PORTAL_OWNER_SECOND)
        {
            code = (uint64_t)(p->front + 1) +
                (uint64_t)(p->back + 1) * BOX_PORTAL_OWNER_SECOND;
        }

        if (code && !ecs_map_get(&index->owners, p->entity)) {
            ecs_map_insert(&index->owners, p->entity, code);
        }
    }
}
