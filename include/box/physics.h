/**
 * @file box/physics.h
 * @brief Rigid bodies simulated with Box3D.
 *
 * Only entities with a RigidBody take part. A body collides with its own shape and with the shapes
 * of its descendants, except those below another RigidBody. All bodies of a world share one
 * simulation, in world space, whatever scene or parent they are in.
 *
 * The step runs in EcsPreStore, after the transforms of the frame, and writes the Position and
 * Rotation that the next frame draws. It follows GameClock.
 */

#ifndef BOX_PHYSICS_H
#define BOX_PHYSICS_H

#include "types.h"

#ifdef BOX_PHYSICS_IMPL
#define ECS_META_IMPL IMPL
#else
#define ECS_META_IMPL EXTERN
#endif

#ifdef __cplusplus
extern "C" {
#endif

/** How a RigidBody moves */
ECS_ENUM(RigidBodyKind, {
    RigidBodyDynamic,  /**< Moved by gravity and contacts */
    RigidBodyStatic,   /**< Stands still, such as a floor */
    RigidBodyKinematic /**< Follows its Position and Rotation and pushes dynamic bodies */
});

/** Body of the physics simulation, with the shapes of the entity and its descendants.
 *
 * A Box, Sphere, IcoSphere and Capsule collide as they are. Of other shapes a static body has the
 * triangles, so it can be hollow, and other bodies the convex hull. A flat shape has no hull. The
 * height of a Terrain and the holes of a Cutout are not seen. A body without shapes does nothing.
 *
 * Setting the Position or Rotation of a dynamic body moves it there. Don't give it a Velocity or
 * AngularVelocity, which would do so every frame: use the members below. Implies Position and
 * Rotation; a dynamic body gets DynamicTransform.
 */
ECS_STRUCT(RigidBody, {
    RigidBodyKind kind;    /**< How the body moves, dynamic by default */
    float density;         /**< Mass per cubic unit of a dynamic body, 1000 by default */
    float friction;        /**< Friction of its surface, 0.6 by default */
    float restitution;     /**< Bounce from 0 to 1, 0 by default */
    vec3 velocity;         /**< World units per second of a dynamic body, written by the step, set
                            *   it to throw the body */
    vec3 angular_velocity; /**< Radians per second about the world axes, like velocity */
});

/** What a body with wheels is asked to do, on the entity with the RigidBody above its Wheels. A
 * driver on a DriveSeat or a script writes it.
 */
ECS_STRUCT(DriveControls, {
    float move;  /**< Drive, from -1 full backward to 1 full forward */
    float turn;  /**< Steering, from -1 full right to 1 full left */
    float brake; /**< Brake, from 0 to 1 */
});

/** Joins a dynamic RigidBody to the one above it as a wheel, where it is when it is first
 * simulated.
 *
 * The wheel turns about its local X axis and springs along the local Y axis of the body above,
 * which has the same axes at rest and +Z as forward and +X as left. The two do not collide.
 * Implies RigidBody, whose friction is the grip of the wheel.
 */
ECS_STRUCT(Wheel, {
    float steer;      /**< Angle in radians at a full turn, negative for a wheel at the back, 0 for
                       *   one that does not steer */
    float spin;       /**< Radians per second it is driven to at a full move, 40 by default */
    float torque;     /**< Greatest torque that drives it, 0 for a wheel that is not driven */
    float brake;      /**< Torque of the full brake, 1500 by default */
    float suspension; /**< Oscillations per second of the wheel alone on its spring, 10 by
                       *   default: a heavier body above it sinks deeper and swings slower */
    float damping;    /**< Damping ratio of the wheel alone on its spring, 2 by default */
    float travel;     /**< Distance it springs up and down, 0.15 by default */
});

/** Settings of the simulation, a singleton */
ECS_STRUCT(PhysicsWorld, {
    vec3 gravity; /**< Acceleration in units per second squared, {0, -9.81, 0} by default */
});

/** Register the box.physics module.
 *
 * @param world The world
 */
void BoxPhysicsImport(
    ecs_world_t *world);

#ifdef __cplusplus
}
#endif

#undef ECS_META_IMPL

#endif
