/**
 * @file controllers/move_sector.c
 * @brief The sector a body moves in and the shapes it collides with there (move_sector.h).
 */

#include "move_sector.h"

void box_move_sector_find(
    ecs_world_t *world,
    const box_controller_body_t *body,
    const double *feet,
    box_move_sector_t *out)
{
    const box_portal_index_t *index = box_portal_index(world);
    vec3 center = { (float)feet[0], (float)(feet[1] + body->radius), (float)feet[2] };
    int32_t sector = -1;

    ecs_os_zeromem(out);

    if (!index || !box_sector_index_has(index->sector, body->scene)) {
        goto done;
    }

    out->index = index;

    if (body->entity && ecs_has(world, body->entity, PortalActor)) {
        sector = box_sector_index_of(index->sector,
            ecs_get_target(world, body->entity, InSector, 0));
    }

    if (sector < 0) {
        sector = box_sector_index_at(index->sector, body->scene, center);
    }

    out->code = (uint32_t)sector + 1u;

done:
    return;
}

bool box_move_sector_admits(
    const ecs_world_t *world,
    const box_move_sector_t *sector,
    ecs_entity_t e)
{
    bool result = true;

    if (sector->index) {
        result = box_sector_entity_admits(world, sector->index->sector, e,
            (int32_t)sector->code - 1);
    }

    return result;
}
