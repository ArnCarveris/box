/**
 * @file controllers/move_space.h
 * @brief The space a body moves in: a body collides only with what its space owns, what a portal
 * of its space owns, and what no space of the portal index owns.
 */

#ifndef BOX_CONTROLLERS_MOVE_SPACE_H
#define BOX_CONTROLLERS_MOVE_SPACE_H

#include "controllers.h"
#include "../portal/portal.h"

/** The space a body moves in */
typedef struct box_move_space_t {
    const box_portal_index_t *index; /**< The portal index, NULL when the scene has no spaces */
    uint32_t code;                   /**< Owner code of the space (box_portal_owner_code) */
} box_move_space_t;

/** Find the space of a body: the space it carries (InSpace) when it is a PortalActor, which
 * changes only where it passes a portal, else the space that holds the center of the lower cap
 * of its capsule.
 *
 * @param world The world
 * @param body The body
 * @param feet The feet
 * @param out Receives the space, without an index when its scene has no spaces
 */
void box_move_space_find(
    ecs_world_t *world,
    const box_controller_body_t *body,
    const double *feet,
    box_move_space_t *out);

/** Check whether a body in a space collides with an entity: the entity belongs to the space, to
 * a portal of the space, or to nothing the portal index holds.
 *
 * @param world The world
 * @param space The space of the body
 * @param e The entity, a shape or a Terrain
 * @return Whether the body collides with it
 */
bool box_move_space_admits(
    const ecs_world_t *world,
    const box_move_space_t *space,
    ecs_entity_t e);

#endif
