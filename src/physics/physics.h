/**
 * @file physics/physics.h
 * @brief Private declarations of the box.physics module: the Box3D state of a body and its shapes.
 */

#ifndef BOX_PHYSICS_INTERNAL_H
#define BOX_PHYSICS_INTERNAL_H

#include <box.h>
#include <box3d/box3d.h>
#include "../view/sector.h"

/** Density of the air at the sea, in kilograms per cubic meter */
#define BOX_PHYSICS_AIR (1.225f)

/** The same of water */
#define BOX_PHYSICS_WATER (1000.0f)

/** Simulation of a world, a private singleton */
typedef struct PhysicsState {
    ecs_vec_t spaces;    /**< box_physics_space_t, the Box3D worlds, the first for the outdoors */
    ecs_vec_t sectors;   /**< box_physics_sector_t, by the slots of the sector index */
    const box_sector_index_t *index; /**< The sector index of this frame, NULL without one */
    ecs_map_t marks;     /**< Owners of shapes that changed (box_physics_rooms_mark), a set */
    ecs_query_t *shapes; /**< Every ShapeMesh */
    int32_t builds;      /**< Builds of the index the sectors were given spaces for */
    bool used;           /**< There was a body, so that changes are noticed */
    bool senses;         /**< There was a trigger or visitor (trigger.h) */
    vec3 gravity;        /**< Gravity the Box3D worlds have */
    ecs_query_t *wings;  /**< Every Wing */
    ecs_query_t *rotors; /**< Every Rotor */
    ecs_query_t *pilots; /**< Every RotorPilot */
    ecs_query_t *floats; /**< Every Buoyancy */
    bool missing;    /**< The ground of a Terrain was not there yet in this frame */
    bool waiting;    /**< The last step waited for the ground of a Terrain. shortcut: every space
                      *   waits for one in any of them; let each wait for its own when one is loaded
                      *   while bodies move in the others */
} PhysicsState;

extern ECS_COMPONENT_DECLARE(PhysicsState);

/** Air or water around a Rotor, added with it */
typedef struct PhysicsRotor {
    float wake;  /**< Speed it pulls the air through itself with, against its thrust */
    float spin;  /**< Radians per second the blades turn with, negative backward */
    float ahead; /**< Speed along its axis in the last step */
    float twist; /**< Torque that held the blades back in the last step */
} PhysicsRotor;

extern ECS_COMPONENT_DECLARE(PhysicsRotor);

/** Pitch in radians a RotorPilot gives to the blades of its rotors, added with it */
typedef struct PhysicsPilot {
    float lift;    /**< Of all blades of a rotor that lifts */
    float pitch;   /**< Of its blades by where they are, to turn the body about its X axis */
    float roll;    /**< The same about its Z axis */
    float yaw;     /**< Of all blades of one that turns the body */
    float twist;   /**< Torque of the rotor that lifts about its axis in the last step */
    float trim[4]; /**< The part of pitch, roll, yaw and lift that it learned to hold */
    float lean[2]; /**< Acceleration to its left and front it learned to hold against a push */
} PhysicsPilot;

extern ECS_COMPONENT_DECLARE(PhysicsPilot);

/** Box3D body of an entity, added with RigidBody */
typedef struct PhysicsBody {
    b3BodyId id;           /**< The body, null when it has no shapes or is not built */
    b3BodyId twin;         /**< The same on the other side of the opening that owns it, null when
                            *   both sides are in one space */
    int32_t spaces[2];     /**< Spaces of the body and its twin, the second -1 without one */
    ecs_vec_t meshes;      /**< b3MeshData*, the triangles its shapes refer to */
    b3HeightFieldData *field; /**< Ground of a Terrain its shape refers to, NULL for none */
    uint64_t version;      /**< box_physics_terrain_version of the ground */
    bool stale;            /**< Build the body again before the next step */
    bool awake;            /**< The body was awake after the last step */
    bool moved;            /**< Its entity was moved since the last step */
    bool anchored;         /**< The anchor is set */
    b3Vec3 anchor;         /**< Where its joint is in the frame of the body above it */
    b3JointId joint;       /**< Joint to the body above, null until it has one */
    b3WorldTransform before; /**< Pose of a dynamic body before the step */
    float wash;            /**< Speed the Propeller adds to the air behind it */
    float revs;            /**< Sum of the speeds of its driven wheels as shares of Wheel.spin */
    int32_t driven;        /**< Number of wheels in revs */
    float slip;            /**< Greatest speed at which one of its wheels slides */
    float limit;           /**< Speed at which its driven wheels roll at their Wheel.spin, 0 when
                            *   none is on the ground */
    float shift;           /**< Seconds since its Gearbox began to shift */
    Position position;     /**< Local position the body was last given or written with */
    Rotation rotation;     /**< Local rotation the body was last given or written with */
    float hit;             /**< Hardest hit of the frame, with BodyImpacts */
    bool wet;              /**< It was in the water after the last step, with BodyImpacts */
    float sinks;             /**< Speed it sank at in the last frame, for BodyImpacts */
    vec3 velocity;         /**< RigidBody.velocity as last exchanged with the body */
    vec3 angular_velocity; /**< RigidBody.angular_velocity as last exchanged with the body */
    WorldTransform world;  /**< World transform a static body was built with */
} PhysicsBody;

extern ECS_COMPONENT_DECLARE(PhysicsBody);

/** Keep the hits of a step for the bodies with BodyImpacts, before the next step drops them
 * (physics/impact.c).
 *
 * @param world The world
 * @param space The Box3D world that was stepped
 */
void box_physics_hits_read(
    ecs_world_t *world,
    b3WorldId space);

/** Write the hits and splashes of the frame to BodyImpacts (physics/impact.c).
 *
 * @param it Iterator over BodyImpacts, PhysicsBody and an optional Buoyancy
 */
void BoxPhysicsImpacts(
    ecs_iter_t *it);

/** Destroy the body and free its triangles and ground, which must outlive its shapes. The anchor of
 * a wheel is kept.
 *
 * @param body The body
 */
void box_physics_body_clear(
    PhysicsBody *body);

/** Move the world transform of an entity by what the step moved the dynamic body it is part of.
 *
 * @param world The world
 * @param e The entity
 * @param all Look above a body that is not dynamic too, for the one that carries it, such as a
 *   platform that moves in a ship
 * @param transform Its world transform before the step, written in place
 */
void box_physics_carry(
    const ecs_world_t *world,
    ecs_entity_t e,
    bool all,
    WorldTransform *transform);

/** Get the pose of an entity in the frame of a space, from its world position, its Rotation and
 * the rotation of its parent, without scale.
 *
 * @param world The world
 * @param e The entity
 * @param space The space
 * @param out Receives the pose
 * @return false when the entity has no world transform or its parent is scaled to nothing
 */
bool box_physics_pose_in(
    const ecs_world_t *world,
    ecs_entity_t e,
    int32_t space,
    b3WorldTransform *out);

/** Get the pose of an entity as Box3D keeps it, in the frame of its first space.
 *
 * @param world The world
 * @param e The entity
 * @param out Receives the pose
 * @return As box_physics_pose_in
 */
bool box_physics_pose(
    const ecs_world_t *world,
    ecs_entity_t e,
    b3WorldTransform *out);

/** Get the local Position and Rotation that put an entity at a pose after the step, the inverse
 * of box_physics_pose, with a parent that is part of a dynamic body where the step moved it.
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

/** Add the shapes of an entity and its descendants to its body, without those that are only a part
 * of a sector (room.h).
 *
 * @param world The world
 * @param e The entity
 * @param rb The RigidBody of the entity
 * @param space The space of the Box3D body
 * @param id The Box3D body
 * @param body The body, which keeps the triangles
 */
void box_physics_shapes_add(
    const ecs_world_t *world,
    ecs_entity_t e,
    const RigidBody *rb,
    int32_t space,
    b3BodyId id,
    PhysicsBody *body);

/** Get the filter of a query for what is solid, which passes the sensors of trigger.h.
 *
 * @return The filter
 */
b3QueryFilter box_physics_solid_filter(void);

/** Pieces of a compound shape (compound.h) */
struct box_physics_compound_t;

/** Add the shape of an entity to a compound for a static body.
 *
 * @param world The world
 * @param e The shape
 * @param rb The RigidBody that gives it its surface
 * @param pose World pose of the frame of the compound
 * @param compound The compound
 */
void box_physics_shape_collect(
    const ecs_world_t *world,
    ecs_entity_t e,
    const RigidBody *rb,
    b3WorldTransform pose,
    struct box_physics_compound_t *compound);

/** Query tiles along an edge of the extent of a Terrain whose ground collides at the most */
#define BOX_PHYSICS_TERRAIN_TILES (62)

/** Get whether a body is the ground of a Terrain.
 *
 * shortcut: the ground of the whole extent is one height field, so a Terrain without an extent has
 * none; keep one per query tile around the bodies when an endless terrain has to collide.
 *
 * @param world The world
 * @param e The entity
 * @param rb Its RigidBody
 * @return Whether it is
 */
bool box_physics_terrain_is(
    const ecs_world_t *world,
    ecs_entity_t e,
    const RigidBody *rb);

/** Ask for the heights and materials of a whole terrain, every frame so that they are kept.
 *
 * @param world The world
 * @param e The terrain, box_physics_terrain_is
 * @return A number that changes with them, 0 while some are not known or change
 */
uint64_t box_physics_terrain_version(
    ecs_world_t *world,
    ecs_entity_t e);

/** Get the corner of a terrain where the body of its ground is, the lowest x and z.
 *
 * @param world The world
 * @param e The terrain, with a version
 * @return The corner in the world
 */
b3Pos box_physics_terrain_corner(
    const ecs_world_t *world,
    ecs_entity_t e);

/** Add the ground of a terrain to its body.
 *
 * @param world The world
 * @param e The terrain, with a version
 * @param def The surface where a material has no SurfaceFriction
 * @param id The Box3D body, without a shape when a height is not known
 * @param body The body, which keeps the ground
 */
void box_physics_terrain_add(
    const ecs_world_t *world,
    ecs_entity_t e,
    const b3ShapeDef *def,
    b3BodyId id,
    PhysicsBody *body);

/** Find the nearest ancestor of an entity with a RigidBody.
 *
 * @param world The world
 * @param e The entity
 * @return The ancestor, 0 for none
 */
ecs_entity_t box_physics_body_above(
    const ecs_world_t *world,
    ecs_entity_t e);

/** Get the body above one that a joint holds to it, and keep both where they belong together.
 *
 * A body that was moved alone gets a new anchor and loses its joint; one below a moved body follows
 * it. The first anchor is where the body is.
 *
 * @param world The world
 * @param e The entity of the body
 * @param body The body, whose anchor is set
 * @return The body above, NULL until both are built
 */
const PhysicsBody* box_physics_joint_above(
    const ecs_world_t *world,
    ecs_entity_t e,
    PhysicsBody *body);

/** Join the bodies with a Hinge or BallJoint to those above them, once all bodies are built.
 *
 * @param it Iterator over PhysicsBody, with Hinge or BallJoint
 */
void BoxPhysicsJoints(
    ecs_iter_t *it);

/** Get whether a dynamic body will run into one of some boxes before the end of a frame.
 *
 * @param world The Box3D world
 * @param origin What the corners are relative to
 * @param corners Eight corners per box
 * @param count Number of boxes, more than 0
 * @param speed Least speed of the body
 * @param dt Seconds of the frame
 * @return Whether one will
 */
bool box_physics_hit(
    b3WorldId world,
    b3Pos origin,
    const b3Vec3 *corners,
    int32_t count,
    float speed,
    float dt);

/** Register Ragdoll and its system.
 *
 * @param world The world
 */
void box_ragdoll_import(
    ecs_world_t *world);

/** Join a wheel to the body above it and make it do what the DriveControls of that body ask.
 *
 * @param world The world
 * @param e The wheel
 * @param wheel Its settings
 * @param body Its body
 */
void box_physics_wheel_update(
    ecs_world_t *world,
    ecs_entity_t e,
    const Wheel *wheel,
    PhysicsBody *body);

/** Get the seconds that what pushes the bodies does so for in this frame.
 *
 * @param world The world
 * @return The seconds, 0 while the step does not run, paused or without the ground of a Terrain
 */
float box_physics_push_delta(
    const ecs_world_t *world);

/** Get the acceleration of gravity.
 *
 * @param world The world
 * @return Units per second squared down
 */
float box_physics_gravity(
    const ecs_world_t *world);

/** Get the spin of a propeller after a step. Its engine turns it as fast as its power allows, and
 * without a move it turns with what flows through it.
 *
 * @param propeller The Propeller
 * @param move Share of the power, negative to turn it backward
 * @param ahead Speed along its axis
 * @param top Highest spin of the engine
 * @param spin Its spin
 * @param twist Torque that holds the blades back
 * @param dt Seconds of the step
 * @return Radians per second, negative backward
 */
float box_physics_propeller_spin(
    const Propeller *propeller,
    float move,
    float ahead,
    float top,
    float spin,
    float twist,
    float dt);

/** Get the density of what flows around a part of a body: air, or for a wet part the water of the
 * Buoyancy of the body where it is under it.
 *
 * @param world The world
 * @param root The body
 * @param wet Whether the part is wet
 * @param y World height of the middle of the part
 * @param height Height of the part, which gets into the water bit by bit
 * @return Kilograms per cubic meter
 */
float box_physics_density(
    const ecs_world_t *world,
    ecs_entity_t root,
    bool wet,
    double y,
    float height);

/** Lift the bodies with Buoyancy out of the water and slow them down in it, for the next step.
 *
 * @param world The world
 * @param floats Query for Buoyancy and PhysicsBody
 * @param dt Seconds of the step
 */
void box_physics_bodies_float(
    const ecs_world_t *world,
    const ecs_query_t *floats,
    float dt);

/** Get the push of the air or water on a part of a wing or a blade.
 *
 * @param up Speed of the part through the air along its normal
 * @param ahead The same along its chord, to its front
 * @param pitch Radians a flap or the pitch of a blade adds to its angle
 * @param aspect Span of the whole wing by its chord
 * @param still Drag coefficient without lift
 * @param mass Area of the part times the density of what flows around it
 * @param out Receives the force, X along its span, Y along its normal and Z to its front
 * @return How far it is stalled, from 0 to 1
 */
float box_physics_foil(
    float up,
    float ahead,
    float pitch,
    float aspect,
    float still,
    float mass,
    b3Vec3 *out);

/** Find the body an entity is a part of and where it is on it.
 *
 * @param world The world
 * @param e The entity
 * @param id Receives the body
 * @param out Receives the pose of the entity on it
 * @return The entity of the body, 0 when there is none
 */
ecs_entity_t box_physics_part_of(
    const ecs_world_t *world,
    ecs_entity_t e,
    b3BodyId *id,
    b3Transform *out);

/** Push the bodies by the air around the blades of their rotors, for the next step.
 *
 * @param world The world
 * @param rotors Query for Rotor and PhysicsRotor
 * @param dt Seconds of the step
 */
void box_physics_rotors_push(
    const ecs_world_t *world,
    const ecs_query_t *rotors,
    float dt);

/** Set the pitch of the blades of the bodies with a RotorPilot, for the next step.
 *
 * @param world The world
 * @param pilots Query for RotorPilot, PhysicsPilot, PhysicsBody and DriveControls
 * @param dt Seconds of the step
 */
void box_physics_pilots_steer(
    const ecs_world_t *world,
    const ecs_query_t *pilots,
    float dt);

/** Push the bodies by the air or water around their wings, for the next step.
 *
 * @param world The world
 * @param wings Query for Wing
 * @param dt Seconds of the step
 */
void box_physics_wings_push(
    const ecs_world_t *world,
    const ecs_query_t *wings,
    float dt);

/** Get the angle a wheel of a body with Balance steers by.
 *
 * @param balance The Balance
 * @param id The body
 * @param asked Angle the driver turns the wheel by
 * @param ahead Distance of the wheel in front of the origin of the body
 * @param gravity Acceleration of gravity
 * @return The angle in radians
 */
float box_physics_balance_steer(
    const Balance *balance,
    b3BodyId id,
    float asked,
    float ahead,
    float gravity);

/** Keep the bodies with Balance upright.
 *
 * @param it Iterator over Balance and PhysicsBody
 */
void BoxPhysicsBalance(
    ecs_iter_t *it);

/** Most contacts of a wheel that are looked at for its slip */
#define BOX_PHYSICS_WHEEL_CONTACTS (8)

/** Get the ratio of a gear.
 *
 * @param gearbox The gearbox
 * @param gear The gear, as in DriveControls
 * @return The ratio, negative for reverse, 0 for neutral and a gear it does not have
 */
float box_physics_gear_ratio(
    const Gearbox *gearbox,
    int32_t gear);

/** Get how the driver moves a body in the direction of its gear.
 *
 * @param gearbox The gearbox
 * @param controls The controls
 * @return The throttle from 0 to 1, or the brake from 0 to -1
 */
float box_physics_gear_move(
    const Gearbox *gearbox,
    const DriveControls *controls);

/** Add the speed and slip of a wheel after the step to those of the body above it.
 *
 * @param wheel The settings of the wheel
 * @param body Its body
 * @param above The body above it, written
 */
void box_physics_wheel_measure(
    const Wheel *wheel,
    const PhysicsBody *body,
    PhysicsBody *above);

/** Write the DriveStatus of a body from what its wheels were measured at, and shift its gears.
 *
 * @param gearbox Its gearbox, NULL for none
 * @param controls Its controls, whose gear is kept to those of the gearbox
 * @param body The body, whose measures start over
 * @param dt Seconds since the last step
 * @param status The status, written
 */
void box_physics_drive_update(
    const Gearbox *gearbox,
    DriveControls *controls,
    PhysicsBody *body,
    float dt,
    DriveStatus *status);

#endif
