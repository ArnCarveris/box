/**
 * @file space/owner.c
 * @brief The spaces that own entities: the owner of an entity and the code the cull pass tests
 * it with.
 *
 * A code is the slot of a space plus one (space.h), which a space keeps while others come and
 * go, so codes stay when a space is added or removed. An opening between two spaces has the pair
 * code of both (box_space_pair_code).
 */

#include "space.h"

ecs_entity_t box_space_owner(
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

        if (!result && ecs_has_id(world, e, SpaceOwner)) {
            result = e;
        }

        found = result != 0;
    }

done:
    return result;
}

uint32_t box_space_owner_code(
    const box_space_index_t *index,
    ecs_entity_t owner)
{
    const uint64_t *code = NULL;
    uint32_t result = BOX_SPACE_OWNER_OUTDOORS;

    if (owner) {
        code = ecs_map_get(&index->owners, owner);
        result = code ? (uint32_t)*code : 0;
    }

    return result;
}

bool box_space_owner_admits(
    uint32_t owner,
    int32_t space)
{
    uint32_t code = (uint32_t)space + 1u;

    return owner == 0 || owner % BOX_SPACE_OWNER_SECOND == code ||
        owner / BOX_SPACE_OWNER_SECOND == code;
}

bool box_space_entity_admits(
    const ecs_world_t *world,
    const box_space_index_t *index,
    ecs_entity_t e,
    int32_t space)
{
    uint32_t owner = box_space_owner_code(index, box_space_owner(world, e));

    return box_space_owner_admits(owner, space);
}

bool box_space_admits(
    ecs_world_t *world,
    ecs_entity_t space,
    ecs_entity_t e)
{
    const box_space_index_t *index = box_space_index(world);
    bool result = true;

    if (index) {
        result = box_space_entity_admits(world, index, e, box_space_index_of(index, space));
    }

    return result;
}

ecs_entity_t box_space_of(
    ecs_world_t *world,
    ecs_entity_t e)
{
    const box_space_index_t *index = box_space_index(world);
    ecs_entity_t owner = 0;
    ecs_entity_t result = 0;
    int32_t front = -1;

    if (!index || !e || !ecs_is_alive(world, e)) {
        goto done;
    }

    owner = box_space_owner(world, e);

    if (!owner || ecs_has(world, owner, VisSpace)) {
        result = owner;
        goto done;
    }

    front = (int32_t)(box_space_owner_code(index, owner) % BOX_SPACE_OWNER_SECOND) - 1;

    if (front > 0 && front < ecs_vec_count(&index->spaces)) {
        result = ecs_vec_get_t(&index->spaces, box_space_t, front)->entity;
    }

done:
    return result;
}

int32_t box_space_carried(
    const ecs_world_t *world,
    const box_space_index_t *index,
    ecs_entity_t e)
{
    ecs_entity_t space = 0;
    int32_t result = -1;

    if (InSpace && e && ecs_is_alive(world, e)) {
        space = ecs_get_target(world, e, InSpace, 0);
    }

    if (space || (e && ecs_is_alive(world, e) && ecs_has(world, e, PortalActor))) {
        result = box_space_index_of(index, space);
    }

    return result;
}


uint32_t box_space_pair_code(
    int32_t front,
    int32_t back)
{
    uint32_t result = 0;

    if (front + 1 < (int32_t)BOX_SPACE_OWNER_SECOND &&
        back + 1 < (int32_t)BOX_SPACE_OWNER_SECOND)
    {
        result = (uint32_t)(front + 1) + (uint32_t)(back + 1) * BOX_SPACE_OWNER_SECOND;
    }

    return result;
}

void box_space_owners_index(
    box_space_index_t *index,
    bool keep_others)
{
    const box_space_t *spaces = ecs_vec_first_t(&index->spaces, box_space_t);
    int32_t i, count = ecs_vec_count(&index->spaces);

    if (!keep_others) {
        ecs_map_clear(&index->owners);
    }

    for (i = 1; i < count && i + 1 < (int32_t)BOX_SPACE_OWNER_SECOND; i ++) {
        if (spaces[i].entity) {
            ecs_map_ensure(&index->owners, spaces[i].entity)[0] = (uint64_t)(i + 1);
        }
    }
}

void box_space_owner_set(
    box_space_index_t *index,
    ecs_entity_t owner,
    uint32_t code)
{
    if (code && !ecs_map_get(&index->owners, owner)) {
        ecs_map_insert(&index->owners, owner, (uint64_t)code);
    }
}
