/**
 * @file controllers/move_area.h
 * @brief The area a body moves in: a body collides only with what its area owns, what a portal
 * of its area owns, and what no area of the portal index owns.
 */

#ifndef BOX_CONTROLLERS_MOVE_AREA_H
#define BOX_CONTROLLERS_MOVE_AREA_H

#include "controllers.h"
#include "../portal/portal.h"

/** The area a body moves in */
typedef struct box_move_area_t {
    const box_portal_index_t *index; /**< The portal index, NULL when the scene has no areas */
    uint32_t code;                   /**< Owner code of the area (box_portal_owner_code) */
} box_move_area_t;

/** Find the area of a body: the area that holds the center of the lower cap of its capsule.
 *
 * @param world The world
 * @param body The body
 * @param feet The feet
 * @param out Receives the area, without an index when its scene has no areas
 */
void box_move_area_find(
    ecs_world_t *world,
    const box_controller_body_t *body,
    const double *feet,
    box_move_area_t *out);

/** Check whether a body in an area collides with an entity: the entity belongs to the area, to
 * a portal of the area, or to nothing the portal index holds.
 *
 * @param world The world
 * @param area The area of the body
 * @param e The entity, a shape or a Terrain
 * @return Whether the body collides with it
 */
bool box_move_area_admits(
    const ecs_world_t *world,
    const box_move_area_t *area,
    ecs_entity_t e);

#endif
