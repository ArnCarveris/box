/**
 * @file controllers/move_sector.h
 * @brief The sector a body moves in: a body collides only with what its sector owns, what a portal
 * of its sector owns, and what no sector of the portal index owns.
 */

#ifndef BOX_CONTROLLERS_MOVE_SECTOR_H
#define BOX_CONTROLLERS_MOVE_SECTOR_H

#include "controllers.h"
#include "../portal/portal.h"

/** The sector a body moves in */
typedef struct box_move_sector_t {
    const box_portal_index_t *index; /**< The portal index, NULL when the scene has no sectors */
    uint32_t code;                   /**< Owner code of the sector (box_sector_owner_code) */
} box_move_sector_t;

/** Find the sector of a body: the sector it carries (InSector) when it is a PortalActor, which
 * changes only where it passes a portal, else the sector that holds the center of the lower cap
 * of its capsule.
 *
 * @param world The world
 * @param body The body
 * @param feet The feet
 * @param out Receives the sector, without an index when its scene has no sectors
 */
void box_move_sector_find(
    ecs_world_t *world,
    const box_controller_body_t *body,
    const double *feet,
    box_move_sector_t *out);

/** Check whether a body in a sector collides with an entity: the entity belongs to the sector, to
 * a portal of the sector, or to nothing the portal index holds.
 *
 * @param world The world
 * @param sector The sector of the body
 * @param e The entity, a shape or a Terrain
 * @return Whether the body collides with it
 */
bool box_move_sector_admits(
    const ecs_world_t *world,
    const box_move_sector_t *sector,
    ecs_entity_t e);

#endif
