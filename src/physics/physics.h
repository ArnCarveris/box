/**
 * @file physics/physics.h
 * @brief Private declarations of the box.physics module: the Box3D state of a body and its shapes.
 */

#ifndef BOX_PHYSICS_INTERNAL_H
#define BOX_PHYSICS_INTERNAL_H

#include <box.h>
#include <box3d/box3d.h>

/** Simulation of a world, a private singleton */
typedef struct PhysicsState {
    b3WorldId world; /**< The Box3D world, null until the first body */
    vec3 gravity;    /**< Gravity the Box3D world has */
} PhysicsState;

/** Box3D body of an entity, added with RigidBody */
typedef struct PhysicsBody {
    b3BodyId id;           /**< The body, null when it has no shapes or is not built */
    ecs_vec_t meshes;      /**< b3MeshData*, the triangles its shapes refer to */
    bool stale;            /**< Build the body again before the next step */
    bool awake;            /**< The body was awake after the last step */
    Position position;     /**< Local position the body was last given or written with */
    Rotation rotation;     /**< Local rotation the body was last given or written with */
    vec3 velocity;         /**< RigidBody.velocity as last exchanged with the body */
    vec3 angular_velocity; /**< RigidBody.angular_velocity as last exchanged with the body */
    WorldTransform world;  /**< World transform a static body was built with */
} PhysicsBody;

/** Destroy the body and free its triangles, which must outlive its shapes.
 *
 * @param body The body
 */
void box_physics_body_clear(
    PhysicsBody *body);

/** Get the pose of an entity as Box3D keeps it, from its world position, its Rotation and the
 * rotation of its parent, without scale.
 *
 * @param world The world
 * @param e The entity
 * @param out Receives the pose
 * @return false when the entity has no world transform or its parent is scaled to nothing
 */
bool box_physics_pose(
    const ecs_world_t *world,
    ecs_entity_t e,
    b3WorldTransform *out);

/** Get the local Position and Rotation that put an entity at a pose, the inverse of
 * box_physics_pose.
 *
 * @param world The world
 * @param e The entity
 * @param pose The pose
 * @param p Receives the position
 * @param r Receives the rotation
 * @return false when the parent of the entity is scaled to nothing
 */
bool box_physics_local(
    const ecs_world_t *world,
    ecs_entity_t e,
    const b3WorldTransform *pose,
    Position *p,
    Rotation *r);

/** Add the shapes of an entity and its descendants to its body.
 *
 * @param world The world
 * @param e The entity
 * @param rb The RigidBody of the entity
 * @param body The body, which keeps the triangles
 */
void box_physics_shapes_add(
    const ecs_world_t *world,
    ecs_entity_t e,
    const RigidBody *rb,
    PhysicsBody *body);

#endif
