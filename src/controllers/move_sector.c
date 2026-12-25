/**
 * @file controllers/move_sector.c
 * @brief The sector a body moves in (move_sector.h).
 */

#include "move_sector.h"

void box_move_sector_find(
    ecs_world_t *world,
    const box_controller_body_t *body,
    const double *feet,
    box_sector_scope_t *out)
{
    const box_portal_index_t *portals = box_portal_index(world);
    const box_sector_index_t *index = portals ? portals->sector : NULL;
    vec3 center = { (float)feet[0], (float)(feet[1] + body->radius), (float)feet[2] };
    int32_t sector = -1;

    ecs_os_zeromem(out);

    if (!index || !box_sector_index_has(index, body->scene)) {
        goto done;
    }

    out->index = index;

    if (body->entity && ecs_has(world, body->entity, PortalActor)) {
        sector = box_sector_index_of(index,
            ecs_get_target(world, body->entity, InSector, 0));
    }

    if (sector < 0) {
        sector = box_sector_index_at(index, body->scene, center);
    }

    out->sector = sector;

done:
    return;
}
