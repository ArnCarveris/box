/**
 * @file controllers/mover_space.h
 * @brief The Box3D world that a controller moves and looks in, and the frame it is in
 * (physics/space.h) where the last step left it, as the controllers run before the next one.
 */

#ifndef BOX_CONTROLLERS_MOVER_SPACE_H
#define BOX_CONTROLLERS_MOVER_SPACE_H

#include "controllers.h"
#include "../physics/space.h"

/** A Box3D world and the pose of its frame */
typedef struct box_mover_space_t {
    b3WorldId world;        /**< The Box3D world */
    ecs_entity_t mover;     /**< Mover whose frame it is in, 0 for a world in world space */
    b3WorldTransform frame; /**< The frame in world space, the identity without a mover */
} box_mover_space_t;

/** Get a space, whose Box3D world is created when it has none.
 *
 * @param world The world
 * @param space Its index
 * @param out Receives the space
 */
void box_mover_space_get(
    ecs_world_t *world,
    int32_t space,
    box_mover_space_t *out);

/** Get the space of the sector that an entity is in (box_move_sector_find).
 *
 * @param world The world
 * @param e The entity
 * @param p Where it is
 * @param out Receives the space, created when it has no body yet
 * @return false while no entity had a RigidBody
 */
bool box_mover_space_find(
    ecs_world_t *world,
    ecs_entity_t e,
    const Position *p,
    box_mover_space_t *out);

/** Get a position in the frame of a space.
 *
 * @param space The space
 * @param p The position in world space
 * @return The position in the frame
 */
b3Pos box_mover_space_enter(
    const box_mover_space_t *space,
    const Position *p);

/** Get a position of the frame of a space in world space.
 *
 * @param space The space
 * @param p The position in the frame
 * @return The position in world space
 */
Position box_mover_space_leave(
    const box_mover_space_t *space,
    b3Pos p);

#endif
