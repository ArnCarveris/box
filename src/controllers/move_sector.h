/**
 * @file controllers/move_sector.h
 * @brief The sector a body moves in: a body collides only with what its sector owns, what a portal
 * of its sector owns, and what no sector of the portal index owns.
 */

#ifndef BOX_CONTROLLERS_MOVE_SECTOR_H
#define BOX_CONTROLLERS_MOVE_SECTOR_H

#include "controllers.h"
#include "../portal/portal.h"

/** Find the sector of a body: the sector it carries (InSector) when it is a PortalActor, which
 * changes only where it passes a portal, else the sector that holds the center of the lower cap
 * of its capsule.
 *
 * @param world The world
 * @param body The body
 * @param feet The feet
 * @param out Receives the sector, that of no sector when its scene has none
 */
void box_move_sector_find(
    ecs_world_t *world,
    const box_controller_body_t *body,
    const double *feet,
    box_sector_scope_t *out);

#endif
