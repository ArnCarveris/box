/**
 * @file physics/space.h
 * @brief The Box3D worlds of a world: one for the outdoors and one for each group of sectors that
 * do not overlap, so that rooms at the same place do not collide with each other.
 *
 * A space for sectors that a mover carries is in the frame of the mover. What stands still in a
 * room of a ship then stands still for Box3D too, however the ship moves, and what the ship does is
 * felt through the gravity of the space: it leans against the mover, and a hit that changes the
 * velocity of the mover pulls the other way, so loose bodies slide when a ship leans or hits
 * something, and rest while it only gains speed.
 *
 * shortcut: the pull is that at the center of mass of a dynamic mover, the same in all its rooms;
 * give each body its own when far ends of a ship that turns fast have to differ.
 */

#ifndef BOX_PHYSICS_SPACE_H
#define BOX_PHYSICS_SPACE_H

#include "physics.h"
#include "../view/sector.h"

/** Most spaces of a world, half of what Box3D has for all of a process */
#define BOX_PHYSICS_SPACES (64)

/** Space of the outdoors, which no sector shares: rooms may lie under the ground */
#define BOX_PHYSICS_OUTDOORS (0)

/** Category of what stands still in the sectors, which does not stop a body that goes through a
 * warp (pass.c) */
#define BOX_PHYSICS_ROOM_BIT (1ull << 61)

/** A Box3D world */
typedef struct box_physics_space_t {
    b3WorldId world;         /**< The Box3D world, null until the first body */
    ecs_entity_t mover;      /**< Mover whose frame it is in, 0 for world space */
    ecs_entity_t carrier;    /**< Mover that speed is of, 0 before the first step */
    b3Vec3 speed;            /**< Velocity the mover had after the last step */
    b3Vec3 jolt;             /**< Change of velocity its bodies still have to feel */
    b3Vec3 felt;             /**< Gravity its bodies were last woken for */
} box_physics_space_t;

/** What the simulation keeps for a sector, by the slot of the sector index */
typedef struct box_physics_sector_t {
    ecs_entity_t entity;     /**< The Sector, 0 for a slot without one */
    int32_t space;           /**< Its space */
    b3BodyId body;           /**< Body of what stands still in it, null for none (room.h) */
    b3CompoundData *compound; /**< What its shape refers to, NULL for none */
    bool stale;              /**< Bake what stands still in it before the next step */
    uint64_t owners;         /**< Sum over the owners in the index that it holds */
} box_physics_sector_t;

/** Create the space of the outdoors.
 *
 * @param state The state
 */
void box_physics_spaces_init(
    PhysicsState *state);

/** Destroy the spaces.
 *
 * @param state The state
 */
void box_physics_spaces_fini(
    PhysicsState *state);

/** Give every sector a space once the sector index changed, and bake what changed in them. A sector
 * keeps the space it has while nothing else in it overlaps the sector.
 *
 * @param it The iterator
 */
void BoxPhysicsSpaces(
    ecs_iter_t *it);

/** Register the system that lets bodies through open warps before a step (pass.c).
 *
 * @param world The world
 */
void box_physics_pass_import(
    ecs_world_t *world);

/** Get the space of a sector.
 *
 * @param state The state
 * @param sector Slot of the sector, 0 for the outdoors
 * @return The space, that of the outdoors for a slot without a sector
 */
int32_t box_physics_space_at(
    const PhysicsState *state,
    int32_t sector);

/** Get the spaces an entity is in. What an opening owns, such as a door, is on both of its sides.
 *
 * @param world The world
 * @param e The entity
 * @param out Receives the spaces, the second -1 when it is only in one
 */
void box_physics_spaces_of(
    const ecs_world_t *world,
    ecs_entity_t e,
    int32_t out[2]);

/** Take in what was set since the last step: other gravity, which wakes every body, and movers that
 * were put somewhere, which is no motion to feel.
 *
 * @param world The world
 */
void box_physics_spaces_prepare(
    ecs_world_t *world);

/** Turn the gravity of a space as its mover leans, and pull its bodies against what the last step
 * of the outdoors changed in the velocity of the mover. Bodies at rest wake once it changed by
 * enough to move them.
 *
 * @param world The world
 * @param space The space, without a mover its gravity stays
 * @param dt Seconds of the step to come
 */
void box_physics_space_lean(
    ecs_world_t *world,
    int32_t space,
    float dt);

/** Get the Box3D world of a space, created when it has none.
 *
 * @param world The world
 * @param space The space
 * @return The Box3D world
 */
b3WorldId box_physics_space_world(
    ecs_world_t *world,
    int32_t space);

/** Get the Box3D world an entity is in, of its first space.
 *
 * @param world The world
 * @param e The entity
 * @return The Box3D world, null when it has none yet
 */
b3WorldId box_physics_world_of(
    const ecs_world_t *world,
    ecs_entity_t e);

/** Get the pose of the mover whose frame a space is in.
 *
 * @param world The world
 * @param space The space
 * @param stepped Get the pose after the step
 * @param out Receives the pose, the identity for a space in world space
 * @return Whether the space is in the frame of a mover
 */
bool box_physics_space_frame(
    const ecs_world_t *world,
    int32_t space,
    bool stepped,
    b3WorldTransform *out);

/** Velocities of a body */
typedef struct box_physics_motion_t {
    b3Vec3 linear;  /**< Of its center */
    b3Vec3 angular; /**< Radians per second about each axis */
} box_physics_motion_t;

/** Take the velocities a body has in the frame of a space from or to world space. They differ in a
 * room that a mover carries, by how the mover is turned and by its own velocities.
 *
 * @param world The world
 * @param body The body
 * @param space The space it is in
 * @param enter Take them from world space to the space, else from the space to world space
 * @param motion The velocities
 * @return The velocities in the other frame
 */
box_physics_motion_t box_physics_space_motion(
    const ecs_world_t *world,
    b3BodyId body,
    int32_t space,
    bool enter,
    box_physics_motion_t motion);

/** Get a pose of a space in world space.
 *
 * @param world The world
 * @param space The space
 * @param stepped Use the frame of the space after the step
 * @param pose The pose in the frame of the space
 * @return The pose in world space
 */
b3WorldTransform box_physics_pose_world(
    const ecs_world_t *world,
    int32_t space,
    bool stepped,
    b3WorldTransform pose);

#endif
