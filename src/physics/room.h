/**
 * @file physics/room.h
 * @brief What stands still in a sector, baked into one compound shape.
 *
 * A shape that a sector owns, or an opening of it, and that a RigidBody at or above it makes solid
 * is a part of the sector and not of that body, unless the body is in the sector too and moves. So
 * one static RigidBody for a building, or a dynamic one for a ship, makes all of its rooms solid.
 */

#ifndef BOX_PHYSICS_ROOM_H
#define BOX_PHYSICS_ROOM_H

#include "space.h"

/** Notice that a shape changed, or that its owner did: what stands still in the sectors that hold
 * it is baked again before the next step.
 *
 * @param state The state
 * @param owner Owner of the shape (box_sector_owner), 0 for none
 */
void box_physics_rooms_mark(
    PhysicsState *state,
    ecs_entity_t owner);

/** Notice that a RigidBody that makes sectors solid came, went or moved.
 *
 * @param world The world
 * @param e Its entity
 */
void box_physics_rooms_mark_tree(
    ecs_world_t *world,
    ecs_entity_t e);

/** Notice that the entity of a static RigidBody moved, which may be in a sector that moves with it.
 *
 * @param world The world
 * @param e The entity
 */
void box_physics_rooms_mark_static(
    ecs_world_t *world,
    ecs_entity_t e);

/** Bake what changed.
 *
 * @param world The world
 */
void box_physics_rooms_update(
    ecs_world_t *world);

/** Free what a sector has.
 *
 * @param room The sector
 */
void box_physics_room_clear(
    box_physics_sector_t *room);

/** Test whether a shape is a part of the body above it, and not only of the sectors that hold it.
 *
 * @param world The world
 * @param root The entity with the RigidBody
 * @param rb The RigidBody
 * @param shape The shape
 * @return Whether it is
 */
bool box_physics_room_leaves(
    const ecs_world_t *world,
    ecs_entity_t root,
    const RigidBody *rb,
    ecs_entity_t shape);

#endif
