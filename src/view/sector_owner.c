/**
 * @file view/sector_owner.c
 * @brief The sectors that own entities: the owner of an entity and the code the cull pass tests
 * it with.
 *
 * A code is the slot of a sector plus one (sector.h), which a sector keeps while others come and
 * go, so codes stay when a sector is added or removed. An opening between two sectors has the pair
 * code of both (box_sector_pair_code).
 */

#include "sector.h"

ecs_entity_t box_sector_owner(
    const ecs_world_t *world,
    ecs_entity_t e)
{
    ecs_entity_t result = 0;
    bool found = false;

    if (!InSector) {
        goto done;
    }

    for (; e && !found; e = ecs_get_parent(world, e)) {
        result = ecs_get_target(world, e, InSector, 0);

        if (!result && ecs_has_id(world, e, SectorOwner)) {
            result = e;
        }

        found = result != 0;
    }

done:
    return result;
}

ecs_entity_t box_sector_place(
    const ecs_world_t *world,
    ecs_entity_t e,
    ecs_entity_t scene)
{
    ecs_entity_t owner = box_sector_owner(world, e);

    return owner && ecs_has_id(world, owner, SectorApart) ? owner : scene;
}

uint32_t box_sector_owner_code(
    const box_sector_index_t *index,
    ecs_entity_t owner)
{
    const uint64_t *code = NULL;
    uint32_t result = BOX_SECTOR_OWNER_OUTDOORS;

    if (owner) {
        code = ecs_map_get(&index->owners, owner);
        result = code ? (uint32_t)*code : 0;
    }

    return result;
}

bool box_sector_owner_admits(
    uint32_t owner,
    int32_t sector)
{
    uint32_t code = (uint32_t)sector + 1u;

    return owner == 0 || owner % BOX_SECTOR_OWNER_SECOND == code ||
        owner / BOX_SECTOR_OWNER_SECOND == code;
}

bool box_sector_entity_admits(
    const ecs_world_t *world,
    const box_sector_index_t *index,
    ecs_entity_t e,
    int32_t sector)
{
    uint32_t owner = box_sector_owner_code(index, box_sector_owner(world, e));

    return box_sector_owner_admits(owner, sector);
}

bool box_sector_scope_admits(
    const ecs_world_t *world,
    const box_sector_scope_t *scope,
    ecs_entity_t e)
{
    return !scope->index || box_sector_entity_admits(world, scope->index, e, scope->sector);
}

bool box_view_sector_admits(
    ecs_world_t *world,
    ecs_entity_t sector,
    ecs_entity_t e)
{
    const box_sector_index_t *index = box_sector_index(world);
    bool result = true;

    if (index) {
        result = box_sector_entity_admits(world, index, e, box_sector_index_of(index, sector));
    }

    return result;
}

ecs_entity_t box_view_sector_of(
    ecs_world_t *world,
    ecs_entity_t e)
{
    const box_sector_index_t *index = box_sector_index(world);
    ecs_entity_t owner = 0;
    ecs_entity_t result = 0;
    int32_t front = -1;

    if (!index || !e || !ecs_is_alive(world, e)) {
        goto done;
    }

    owner = box_sector_owner(world, e);

    if (!owner || ecs_has_id(world, owner, Sector)) {
        result = owner;
        goto done;
    }

    front = (int32_t)(box_sector_owner_code(index, owner) % BOX_SECTOR_OWNER_SECOND) - 1;

    if (front > 0 && front < ecs_vec_count(&index->sectors)) {
        result = ecs_vec_get_t(&index->sectors, box_sector_t, front)->entity;
    }

done:
    return result;
}

int32_t box_sector_carried(
    const ecs_world_t *world,
    const box_sector_index_t *index,
    ecs_entity_t e)
{
    ecs_entity_t sector = 0;
    int32_t result = -1;

    if (InSector && e && ecs_is_alive(world, e)) {
        sector = ecs_get_target(world, e, InSector, 0);
    }

    if (sector || (e && ecs_is_alive(world, e) && ecs_has(world, e, PortalActor))) {
        result = box_sector_index_of(index, sector);
    }

    return result;
}


uint32_t box_sector_pair_code(
    int32_t front,
    int32_t back)
{
    uint32_t result = 0;

    if (front + 1 < (int32_t)BOX_SECTOR_OWNER_SECOND &&
        back + 1 < (int32_t)BOX_SECTOR_OWNER_SECOND)
    {
        result = (uint32_t)(front + 1) + (uint32_t)(back + 1) * BOX_SECTOR_OWNER_SECOND;
    }

    return result;
}

void box_sector_owners_index(
    box_sector_index_t *index,
    bool keep_others)
{
    const box_sector_t *sectors = ecs_vec_first_t(&index->sectors, box_sector_t);
    int32_t i, count = ecs_vec_count(&index->sectors);

    if (!keep_others) {
        ecs_map_clear(&index->owners);
    }

    for (i = 1; i < count && i + 1 < (int32_t)BOX_SECTOR_OWNER_SECOND; i ++) {
        if (sectors[i].entity) {
            ecs_map_ensure(&index->owners, sectors[i].entity)[0] = (uint64_t)(i + 1);
        }
    }
}

void box_sector_owner_set(
    box_sector_index_t *index,
    ecs_entity_t owner,
    uint32_t code)
{
    if (code && !ecs_map_get(&index->owners, owner)) {
        ecs_map_insert(&index->owners, owner, (uint64_t)code);
    }
}
