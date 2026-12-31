/**
 * @file box/physics.h
 * @brief Rigid bodies simulated with Box3D.
 *
 * Only entities with a RigidBody take part. A body collides with its own shape and with the shapes
 * of its descendants, except those below another RigidBody. Bodies meet in world space, whatever
 * parent they are in, unless they are in different sectors that overlap: each group of sectors that
 * do not has a simulation of its own.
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
    RigidBodyKinematic, /**< Follows its Position and Rotation and pushes dynamic bodies */
    RigidBodyNone      /**< Does not collide: parts of a body that move without being part of it */
});

/** Body of the physics simulation, with the shapes of the entity and its descendants.
 *
 * A Box, Sphere, IcoSphere and Capsule collide as they are. Of other shapes a dynamic body has the
 * convex hull, or the triangles of a flat shape, and other bodies the triangles, so they can be
 * hollow. The holes of a Cutout are not seen. A body without shapes does nothing.
 *
 * A shape with a TriangleCollider has its triangles on a dynamic body too, such as the deck and
 * the sides of a ship. Triangles there have no mass and don't touch those of other bodies.
 *
 * A kinematic body passes through the bodies above it, as a door through its frame.
 *
 * A static body on a Terrain with an extent is its ground, at its query_spacing, and not the shapes
 * below it. It keeps the query tiles of the whole extent resident, and the simulation waits until
 * they first are. The ground is built again when its heights or materials change.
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

/** Joins a dynamic RigidBody, which it implies, to the one above it so that it only turns about its
 * local X axis at its origin. Without a turn it has the axes of the body above.
 */
ECS_STRUCT(Hinge, {
    float lower;    /**< Least angle in radians */
    float upper;    /**< Greatest angle in radians */
    float friction; /**< Torque that holds it still */
});

/** Joins a dynamic RigidBody, which it implies, to the one above it so that it turns about its
 * origin. Without a turn it has the axes of the body above.
 */
ECS_STRUCT(BallJoint, {
    float swing;    /**< Greatest angle in radians of its local Y axis to that of the body above */
    float twist;    /**< Greatest angle in radians it turns about that axis to either side */
    float friction; /**< Torque that holds it still */
});

/** Switches an instance of a Skin between its animation and a body that falls and is pushed around.
 *
 * The named nodes of the rig of the Skin that have a RigidBody are the parts of the body, joined
 * with Hinge and BallJoint; their shapes and those below them collide. A limp instance is at the
 * first of them, the hips. When it is limp no more, it gets up from the ground below it, facing
 * where the hips face, or stays limp until there is some.
 *
 * With hit set, a dynamic body that runs into it knocks it down, and it gets up by itself once it
 * lay still for a while. Until then nothing collides with it: it has no bodies while it is
 * animated.
 *
 * A Velocity of the instance carries over. It must not be scaled, and its Skin can have 18 bones:
 * the root and the nodes that a clip moves or that have a RigidBody. The Position and Rotation of a
 * limp instance are written.
 */
ECS_STRUCT(Ragdoll, {
    bool limp;  /**< Whether it is a ragdoll instead of animated */
    float rise; /**< Seconds it takes to get up, 0.7 by default */
    float hit;  /**< Speed of a body from which it is knocked down, 0 for never, the default */
    float rest; /**< Seconds it lies still after a hit before it gets up, 2 by default */
});

/** Friction of the ground of a Terrain with a RigidBody where the TerrainMaterial of the entity is
 * the heaviest, instead of the friction of the RigidBody. Read when the ground is built. The
 * friction between two surfaces is the square root of the product of theirs.
 */
ECS_STRUCT(SurfaceFriction, {
    float value; /**< The friction */
});

/** What a body is asked to do, on the entity with the RigidBody above its Wheels, Wings or
 * Propeller, or with a RotorPilot. A driver on a DriveSeat or a script writes it.
 */
ECS_STRUCT(DriveControls, {
    float move;  /**< Drive, from -1 full backward to 1 full forward */
    float turn;  /**< Steering, from -1 full right to 1 full left */
    float brake; /**< Brake, from 0 to 1 */
    int32_t gear; /**< Gear of a Gearbox: -1 for reverse, 0 for neutral, 1 for the first. An
                   *   automatic one writes it */
    float boost; /**< Share of the force of a Booster, from 0 to 1 */
    float lift;  /**< Climb, from -1 full down to 1 full up */
    int32_t driven; /**< 1 while there is a driver, 2 while a RouteFollower flies it. At 0 a
                     *   RotorPilot lands and stops */
    float yaw;   /**< Rudder of a Wing, from -1 full right to 1 full left */
    float side;  /**< What a RotorPilot flies sideways, from -1 full right to 1 full left */
});

/** Pushes a dynamic body forward while the boost of its DriveControls, which it implies, is set */
ECS_STRUCT(Booster, {
    float force; /**< Force of the full boost on its center of mass */
});

/** Makes a dynamic body float with a hull like a box with the axes of the body, in flat water
 * without an end. A wet Wing for each part of the bottom lifts the hull of a fast boat out of it.
 */
ECS_STRUCT(Buoyancy, {
    vec3 size;   /**< Width, height and length of the hull */
    vec3 place;  /**< Local middle of the hull, below the body for one on floats */
    float level; /**< World height of the water */
    vec3 drag;   /**< Share of its speed along each local axis that the water takes per second when
                  *   all of it is under water */
    bool find;   /**< Floats in the Water shape it is in, whose height is written to level */
});

/** Tells how hard a dynamic body hits what it collides with and, with a Buoyancy, the water it falls
 * into. Each hit or splash counts one up and sets the component, for a sound or a script to follow.
 * What rests, rolls or slides on something does not hit it.
 */
ECS_STRUCT(BodyImpacts, {
    float threshold;    /**< Least speed that counts, 1 by default, and no hit counts below 1 */
    int32_t hits;       /**< Hits so far, at most one a frame, written */
    float hit_speed;    /**< Speed at which it met what it last hit, written */
    int32_t splashes;   /**< Times it fell into water so far, written */
    float splash_speed; /**< Speed it last fell into water with, written */
});

/** Blades that spin about the local Y axis of the entity, a part of the dynamic RigidBody above it.
 * The air pushes them by how it flows around each, with their spin, how the body moves and the wake
 * they pull through themselves. Lengths are in meters and masses in kilograms.
 *
 * It pushes to +Y at a positive pitch, and the drag of the blades twists the body against the spin.
 * Without a RotorPilot on the body it keeps its pitch. It has no shape and turns nothing you see.
 */
ECS_STRUCT(Rotor, {
    float radius;   /**< Length of a blade */
    float chord;    /**< Width of a blade */
    int32_t blades; /**< Number of blades */
    float spin;     /**< Radians per second about its Y axis */
    float pitch;    /**< Radians the blades are pitched by before the RotorPilot */
    float drag;     /**< Drag coefficient of the blades without lift, such as 0.01 */
    bool wet;       /**< Runs in the water of the Buoyancy of the body, where it is under it */
});

/** Makes the Rotor of the entity a propeller, which the move of the DriveControls of the body
 * turns, backward for a negative one. It turns up to the spin of the Rotor as far as the power of
 * its engine lasts, and freely without a move.
 *
 * Turn the entity so that its local Y axis is to the front. Its blades are twisted.
 */
ECS_STRUCT(Propeller, {
    float advance; /**< Distance it screws itself ahead by per turn without a slip */
    float power;   /**< Power of its engine at a full move, in watts */
    float reverse; /**< Share of the power at a full move backward */
});

/** Flies a dynamic body like a helicopter with its DriveControls, which it implies, only by the
 * pitch of the blades of its Rotors: one that lifts, and one on its side that turns it. Several
 * that lift around its middle, neighbors with opposite spins, lean and turn it as on a drone, by
 * how much each lifts and by the drag of its blades.
 *
 * It keeps its height and place by itself: move leans it forward or back, side to a side, lift
 * climbs and turn yaws, as far as the blades carry it.
 */
ECS_STRUCT(RotorPilot, {
    float speed;  /**< World units per second forward it aims for at a full move */
    float climb;  /**< World units per second up at a full lift */
    float tilt;   /**< Greatest angle in radians it leans by */
    float turn;   /**< Radians per second it yaws with at a full turn */
    float quick;  /**< Times faster than a helicopter it gets to its speed, 0 for 1. Small craft */
    bool running; /**< Whether the rotors run: there is a driver or it has not landed, written */
});

/** A wing, tail or fin of the dynamic RigidBody above it, which the air pushes by how it flows
 * around it there, with how the body turns. Lengths are in meters and masses in kilograms.
 *
 * It is flat, its span along its local X axis and its front to +Z. It lifts to its local Y axis by
 * its angle to the flow and stalls at a lift coefficient of 1.3, by halves. Turn it to give it an
 * incidence, or upright for a fin. It does not need a shape.
 *
 * The DriveControls of the body move its flaps, which add to its angle. A body flies steadily when
 * the lift of all of its wings together acts behind its center of mass.
 */
ECS_STRUCT(Wing, {
    float span;  /**< Size along its X axis */
    float chord; /**< Size along its Z axis */
    float drag;  /**< Drag coefficient without lift, such as 0.02 */
    float turn;  /**< Radians its ailerons add at a full turn to the half that rises */
    float lift;  /**< Radians its flap adds at a full lift, negative at the tail */
    float yaw;   /**< Radians its flap adds at a full yaw */
    float wash;  /**< Share of the wash of the Propeller of the body that flows around it */
    bool wet;    /**< Runs in the water of the Buoyancy of the body, where it is under it */
});

/** Keeps a dynamic body from falling over to a side, such as one with two wheels in a line. Does
 * not hold it along its length.
 *
 * When it is slow the turn of its DriveControls steers its wheels and it leans into the curve. From
 * half of its speed on the turn more and more leans it instead, and from its speed on only that:
 * the wheels follow, by the angle of the curve that the lean holds.
 */
ECS_STRUCT(Balance, {
    float lean; /**< Angle in radians it leans by at a full turn, and at the most */
    float speed; /**< Speed forward from which it steers by its lean alone, 0 for always */
    float rate; /**< Share of the way to its lean that it moves per second, 0 for none */
    float height; /**< Height of its center of mass above what it stands on, which it turns about */
});

/** What a body with DriveControls does, written by the step. Setting it has no effect. */
ECS_STRUCT(DriveStatus, {
    float speed;  /**< World units per second forward */
    float slip;   /**< Greatest speed at which one of its wheels slides over what it touches */
    float rpm;    /**< Revolutions per minute of the engine, 0 without a Gearbox */
    int32_t gear; /**< Gear that drives the wheels, 0 in neutral and while it shifts */
});

/** Gears between an engine and the driven wheels of a body with DriveControls, which implies it.
 *
 * The torque and spin of a Wheel are those of a gear of ratio 1, at the limit of the engine. A
 * gear multiplies the torque by its ratio and divides the spin by it. With a Gearbox a move
 * backward brakes, as reverse is a gear. The clutch works by itself, and without a move the engine
 * slows the wheels down.
 *
 * An automatic one shifts by itself, by the speed of the body. A move backward brakes and
 * then drives in reverse, where a move forward brakes.
 */
ECS_STRUCT(Gearbox, {
    float ratios[6]; /**< Ratios of the gears from the first, up to the first that is 0 */
    float reverse;   /**< Ratio of the reverse gear, 0 for none, 3 by default */
    float idle;      /**< Lowest rpm of the engine, 900 by default */
    float redline;   /**< Highest rpm of the engine, 6500 by default */
    float shift;     /**< Seconds without drive while it shifts, 0.25 by default */
    float drag;      /**< Share of the torque the engine slows down with, 0.15 by default */
    bool automatic;  /**< Whether it chooses the gear itself */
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
    float caster;     /**< Share of the angle the body slides at that it turns into by itself, up to
                       *   its steer angle, 0 by default. Over 1 it holds a drift, turn sets its
                       *   angle */
    float spin;       /**< Radians per second it is driven to at a full move, 40 by default */
    float torque;     /**< Greatest torque that drives it, 0 for a wheel that is not driven */
    float brake;      /**< Torque of the full brake, 1500 by default */
    float handbrake;  /**< Torque of the full DriveControls.brake with a Gearbox, where a move
                       *   backward is the other brake, 1500 by default, 0 for a wheel without */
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
