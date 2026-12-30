/**
 * @file controllers/controllers.h
 * @brief Private declarations of the box.controllers module: the action table and the move seam.
 */

#ifndef BOX_CONTROLLERS_INTERNAL_H
#define BOX_CONTROLLERS_INTERNAL_H

#include <box.h>
#include "../spatial/spatial.h"
#include "../spatial/bvh.h"

/** The actions of the controllers, the index of their entry in box_controller_actions. A camera
 * controller reads the actions before BoxControllerJump, a first person controller all of them.
 */
typedef enum box_controller_action_id_t {
    BoxControllerForward,    /**< Move along the yaw in the XZ plane */
    BoxControllerBack,       /**< Move against the yaw in the XZ plane */
    BoxControllerLeft,       /**< Strafe left in the XZ plane */
    BoxControllerRight,      /**< Strafe right in the XZ plane */
    BoxControllerUp,         /**< Move up along Y */
    BoxControllerDown,       /**< Move down along Y */
    BoxControllerFast,       /**< Move faster while held */
    BoxControllerLook,       /**< Turn with the cursor while held */
    BoxControllerTurnLeft,   /**< Turn left while held */
    BoxControllerTurnRight,  /**< Turn right while held */
    BoxControllerTurnUp,     /**< Look up while held */
    BoxControllerTurnDown,   /**< Look down while held */
    BoxControllerCapture,    /**< Capture the cursor when pressed, with turn.capture */
    BoxControllerRelease,    /**< Release a captured cursor when pressed */
    BoxControllerJump,       /**< Leave the ground when pressed */
    BoxControllerCrouch,     /**< Lower the eye and walk slower while held */
    BoxControllerFly,        /**< Toggle free flight when pressed */
    BoxControllerUse,        /**< Take a DriveSeat or get out of it when pressed */
    BoxControllerAutomatic,  /**< Switch the Gearbox of a DriveSeat to automatic or back */
    BoxControllerBoost,      /**< Boost from a DriveSeat while held */
    BoxControllerGrab,       /**< Pick up a body or put it down with a Grabber when pressed */
    BoxControllerThrow,      /**< Charge a throw with a Grabber while held */
    BoxControllerYawLeft,    /**< Rudder to the left in a DriveSeat while held */
    BoxControllerYawRight,   /**< Rudder to the right in a DriveSeat while held */
    BoxControllerActionCount /**< Number of controller actions */
} box_controller_action_id_t;

/** The kinds of controller that read default actions */
typedef enum box_controller_kind_t {
    BoxControllerCamera,      /**< CameraController */
    BoxControllerFirstPerson, /**< FirstPersonController */
    BoxControllerVessel,      /**< VesselSeat, the actions of box_vessel_actions */
    BoxControllerKindCount    /**< Number of controller kinds */
} box_controller_kind_t;

/** Most actions a kind of controller reads */
#define BOX_CONTROLLER_ACTIONS_MAX (24)

/** Name, descriptions and default keys of one controller action */
typedef struct box_controller_action_t {
    const char *name;                           /**< Name of the action entity under its scope */
    const char *description[BoxControllerKindCount]; /**< What it does per kind, NULL for none */
    Key key;                                    /**< Key of the default binding on the action */
    Key alt;                                    /**< Key of a child binding named after it */
} box_controller_action_t;

/** The controller actions, indexed by box_controller_action_id_t */
extern const box_controller_action_t box_controller_actions[BoxControllerActionCount];

/** The default actions of one kind of controller */
typedef struct box_controller_map_t {
    ecs_entity_t scope;                            /**< box.controllers.camera, first_person or
                                                    *   vessel */
    const box_controller_action_t *table;          /**< The actions of the kind by action id,
                                                    *   box_controller_actions or
                                                    *   box_vessel_actions */
    int32_t count;                                 /**< Actions the kind reads */
    ecs_entity_t actions[BOX_CONTROLLER_ACTIONS_MAX]; /**< The actions, by action id */
    ecs_entity_t alts[BOX_CONTROLLER_ACTIONS_MAX]; /**< Their child bindings, 0 for none */
    bool active;                                   /**< The actions are enabled */
    bool capturing;                                /**< A controller of the kind with
                                                    *   turn.capture manages Input.capture */
} box_controller_map_t;

/** The default actions of the controllers, a private singleton.
 *
 * The actions of a kind are disabled while no controller of the kind uses them, so they neither
 * bind nor show up as actions in a world without one.
 */
typedef struct ControllerActionMap {
    box_controller_map_t maps[BoxControllerKindCount]; /**< By box_controller_kind_t */
} ControllerActionMap;

extern ECS_COMPONENT_DECLARE(ControllerActionMap);

/** Turn settings of a constructed controller */
#define BOX_CONTROLLER_TURN_DEFAULT \
    ((ControllerTurn){ .speed = 1.5f, .acceleration = 5.0f, .deceleration = 15.0f, \
        .sensitivity = 0.003f })

/** What the actions of one scope ask a controller for this frame */
typedef struct box_controller_input_t {
    ecs_entity_t scope;                     /**< Scope of the actions, 0 for none */
    bool held[BOX_CONTROLLER_ACTIONS_MAX];    /**< Which actions are down */
    bool pressed[BOX_CONTROLLER_ACTIONS_MAX]; /**< Which actions went down this frame */
    vec2 look;                              /**< Cursor movement of the Look action */
    vec2 motion;                            /**< Cursor movement of the frame */
    bool captured;                          /**< The platform holds the cursor */
    float wheel;                            /**< Vertical wheel offset of the frame */
} box_controller_input_t;

/** Longest frame a controller simulates: a longer frame, such as a stall, counts as this long */
#define BOX_CONTROLLER_DT_MAX (0.5f)

/** Upward component of the normal of a surface a body can stand on */
#define BOX_CONTROLLER_WALKABLE (0.7f)

/** Upward component of the normal of an edge the drop of a step rests on */
#define BOX_CONTROLLER_SUPPORT (0.3f)

/** Distance beyond the radius of a body at which it takes hold of a Climbable shape */
#define BOX_CONTROLLER_REACH (0.15f)

/** Shape a collider has in its own frame */
typedef enum box_collider_kind_t {
    BoxColliderBox,      /**< Box with the half extents, also the fallback of a shape without a
                          *   mesh */
    BoxColliderSphere,   /**< Ball with the radius half[0] */
    BoxColliderCylinder, /**< Cylinder along the second axis, radius half[0], half height half[1] */
    BoxColliderCapsule,  /**< Capsule along the second axis, radius half[0], half height half[1] */
    BoxColliderMesh      /**< The faces of the unit mesh of the shape, placed by its pose */
} box_collider_kind_t;

/** Most corners of a face of a mesh */
#define BOX_COLLIDE_CORNERS (32)

/** The faces of a unit mesh that bodies collide with, its coplanar neighbouring triangles merged
 * into convex faces, shared by the shapes that use the mesh and held in the mesh cache */
typedef struct box_collide_mesh_t {
    box_bvh_t tree;   /**< Hierarchy of the faces, the item of a leaf is a face index */
    vec3 *points;     /**< Corners of the faces in order, in the frame of the unit mesh */
    int32_t *starts;  /**< First corner of each face in points, count + 1 entries */
    vec4 *spheres;    /**< Center and radius of a ball around each face */
    vec4 *planes;     /**< Unit normal and offset of the plane of each face */
    int32_t count;    /**< Faces */
    bool closed;      /**< Every edge joins two faces: the mesh bounds a solid, its faces wind
                       *   around their outward normal */
    uint32_t handle;  /**< Mesh handle, held while the faces exist */
    int32_t idle;     /**< Updates in a row the mesh had no users */
} box_collide_mesh_t;

/** Where a capsule reaches into a face of a mesh */
typedef struct box_collide_face_t {
    vec3 normal; /**< Direction from the face towards the capsule, that moves it out */
    vec3 face;   /**< Normal of the face on the side of the capsule */
    vec3 point;  /**< Point of the face nearest to the segment of the capsule */
    vec3 out;    /**< Normal of the face the way the mesh winds it */
    float gap;   /**< Gap between the capsule and the face, negative by the depth */
    float exit;  /**< Distance along out that takes the capsule clear of the plane of the face */
    bool back;   /**< The segment runs through the face or behind it, not beside an edge */
    bool through; /**< The segment of the capsule runs through the face */
} box_collide_face_t;

/** A shape of the scene as the narrow phase sees it: an oriented box, ball, cylinder or capsule
 * where that is the exact shape, else the faces of its mesh */
typedef struct box_collider_t {
    const ecs_world_t *world;   /**< World that owns the cutout table */
    uint32_t cuts;              /**< Offset in the cutout table, 0 for no cuts */
    dvec3 origin;               /**< World origin of the collider frame */
    ecs_entity_t entity;      /**< The entity of the shape */
    box_collider_kind_t kind; /**< Shape in its own frame */
    vec3 center;              /**< Center relative to the origin it was resolved for */
    vec3 axis[3];             /**< Unit axes of its frame in world space */
    vec3 half;                /**< Half extents along the axes in world units */
    vec3 min;                 /**< Minimum corner of its world bounds, relative to the origin */
    vec3 max;                 /**< Maximum corner of its world bounds, relative to the origin */
    const box_collide_mesh_t *mesh; /**< Triangles of a BoxColliderMesh, else NULL */
    WorldTransform pose;      /**< Places the unit mesh of a BoxColliderMesh relative to the
                               *   origin: its world transform times the scale of the shape */
    mat3 local;               /**< Inverse of the basis of the pose, zero when it has none */
    ecs_vec_t *contacts;      /**< Scratch of the contacts of a mesh, box_collide_face_t */
} box_collider_t;

/** The capsule a controller moves as, from its feet up */
typedef struct box_controller_body_t {
    ecs_entity_t entity; /**< The controlled entity, its shapes and its children's are ignored */
    ecs_entity_t scene;  /**< Scene whose shapes block the body, 0 for the default scene */
    float radius;        /**< Radius of the capsule, 0 moves without collision */
    float height;        /**< Height of the capsule, a ball when at most twice the radius */
    float step;          /**< Height of the ledges the body steps onto, 0 for none */
    float probe;         /**< Distance below the feet the ground is searched for, 0 for none */
    bool upright;        /**< Surfaces too steep to stand on block like walls, never lift it */
    bool physics;        /**< Moves among the rigid bodies, box_controller_mover_move */
} box_controller_body_t;

/** What a move of a body ran into */
typedef struct box_controller_hit_t {
    bool grounded; /**< The body ended on a surface flat enough to stand on */
    ecs_entity_t ground; /**< Shape of that surface, 0 for none or a terrain */
    bool blocked;  /**< A shape pushed the body back */
    float stepped; /**< Height the step onto a ledge raised the feet */
    float dropped; /**< Height the ground probe lowered the feet */
    bool steep;    /**< The body touched a surface too steep to stand on that is not a ceiling */
    vec3 wall;     /**< Normal of the steep surface that faces up the most, zero for none */
} box_controller_hit_t;

/** The last move of a body that stood still and stayed where it was: while the body, its feet
 * and what it can collide with stay the same, a move without velocity ends the same way.
 *
 * Added with FirstPersonController.
 */
typedef struct ControllerRest {
    bool valid;                 /**< The fields below describe a move that changed nothing */
    bool below_known;           /**< below holds what the ground search found at the feet */
    bool below;                 /**< Whether ground was found below the feet */
    Position feet;              /**< Where the feet stood */
    box_controller_body_t body; /**< The body that stood there */
    uint64_t spatial;           /**< Revision of the shapes of the scene that do not move */
    uint64_t terrain;           /**< Revision of the terrains */
    box_controller_hit_t hit;   /**< What the move ran into */
} ControllerRest;

extern ECS_COMPONENT_DECLARE(ControllerRest);

/** Scratch of the controller moves of a world, a private singleton */
typedef struct ControllerScratch {
    ecs_vec_t found;    /**< box_spatial_shape_t, the shapes a read of the shapes overlaps */
    ecs_map_t meshes;   /**< Mesh handle to the box_collide_mesh_t of the mesh */
    ecs_vec_t contacts; /**< Contacts of the faces of a mesh a query reaches */
} ControllerScratch;

extern ECS_COMPONENT_DECLARE(ControllerScratch);

/** Resolve the collider of an indexed shape from the local bounds and the solid the spatial
 * index holds for it, placed by its world transform relative to an origin near the query.
 *
 * A Box, Quad, Sphere, IcoSphere, Cylinder or Capsule is that solid while its transform keeps it
 * so, any other shape the faces of its unit mesh placed by its transform and scale, exact
 * under any rotation, scale or shear. Terrain tiles are not indexed: bodies use the height field.
 *
 * @param world The world
 * @param scratch The scratch that keeps the faces of the meshes
 * @param shape The shape, from box_spatial_overlap_shapes or box_spatial_shape_of
 * @param origin World position its center is relative to
 * @param out The collider, written
 */
void box_collider_resolve(
    const ecs_world_t *world,
    ControllerScratch *scratch,
    const box_spatial_shape_t *shape,
    const dvec3 origin,
    box_collider_t *out);

/** Get the faces of a mesh, building them on the first request.
 *
 * The scratch holds the mesh in the cache while it keeps its faces, so that its handle names
 * the same mesh until box_collider_meshes_prune drops them.
 *
 * @param scratch The scratch that keeps the faces of the meshes
 * @param cache The mesh cache
 * @param handle The mesh handle
 * @return The faces, NULL when the handle is not alive
 */
const box_collide_mesh_t* box_collider_mesh(
    ControllerScratch *scratch,
    struct box_mesh_cache_t *cache,
    uint32_t handle);

/** Drop the faces of the meshes no shape has used for a while.
 *
 * @param world The world
 * @param scratch The scratch that keeps the faces of the meshes
 */
void box_collider_meshes_prune(
    const ecs_world_t *world,
    ControllerScratch *scratch);

/** Free the faces of every mesh without releasing the meshes, when the world goes away.
 *
 * @param scratch The scratch that keeps the faces of the meshes
 */
void box_collider_meshes_fini(
    ControllerScratch *scratch);

/** Where a capsule touches a collider */
typedef struct box_collider_contact_t {
    vec3 normal;  /**< Direction from the collider towards the capsule, that moves it out */
    vec3 surface; /**< Normal of the face touched or of the shape below, see box_collider_push */
    float depth;  /**< Overlap of the capsule and the collider along the normal, positive */
    bool round;   /**< The surface is up because the body overhangs a round shape */
} box_collider_contact_t;

/** Receive a contact of a capsule with a collider.
 *
 * @param contact The contact
 * @param ctx Context of the query
 */
typedef void (*box_collider_visit_t)(
    const box_collider_contact_t *contact,
    void *ctx);

/** Find where a capsule reaches into a collider: one contact for a box, ball, cylinder or
 * capsule, of a mesh the deepest per direction, or the way out of a closed mesh it is inside.
 *
 * With surface set, a contact facing up by BOX_CONTROLLER_SUPPORT or more gets the normal of the
 * face it lies on: of a mesh the face through it facing up the most, else where a ray down
 * from the lower cap enters, or up when it misses (round for a ball, capsule or cylinder side).
 *
 * @param c The collider
 * @param a Center of the lower cap of the capsule
 * @param b Center of the upper cap of the capsule
 * @param radius Radius of the capsule
 * @param hint Way out when the segment runs through the core of a ball or capsule, or through a
 * face, along whose normal it is pushed out; NULL for the side most of the segment is on
 * @param surface Find the surface of the contacts
 * @param visit Receives each contact
 * @param ctx Context passed to visit
 * @return The number of contacts
 */
int32_t box_collider_push(
    const box_collider_t *c,
    const vec3 a,
    const vec3 b,
    float radius,
    const vec3 hint,
    bool surface,
    box_collider_visit_t visit,
    void *ctx);

/** Find how far a capsule can move along a direction before it can touch a collider.
 *
 * Conservative advancement: the capsule cannot reach a convex shape, a box, ball, cylinder,
 * capsule or one face of a mesh, before it crosses the plane that separates them, which it
 * approaches at the speed of the direction along the normal of that plane.
 *
 * A shape the capsule already reaches into limits the move only while it moves into it, by as
 * much as a push can undo.
 *
 * @param c The collider
 * @param a Center of the lower cap of the capsule
 * @param b Center of the upper cap of the capsule
 * @param radius Radius of the capsule
 * @param hint Way out when the segment runs through a core or a face, may be NULL
 * @param dir The unit direction of the motion
 * @param limit Depth a push can always undo
 * @param reach Distance along dir beyond which faces of a mesh do not matter
 * @return Distance along dir that reaches into the collider no further than a push undoes,
 * FLT_MAX when the capsule moves away from it, at least reach when it is that far from a mesh
 */
float box_collider_clearance(
    const box_collider_t *c,
    const vec3 a,
    const vec3 b,
    float radius,
    const vec3 hint,
    const vec3 dir,
    float limit,
    float reach);

/** Intersect a ray with the outside of a collider: its box, ball, cylinder or capsule, or either
 * side of a face of its mesh.
 *
 * @param c The collider
 * @param origin Origin of the ray
 * @param dir Direction of the ray, need not be normalized
 * @param max Longest distance along dir that counts
 * @param t Receives the distance of the hit in lengths of dir, 0 when the origin is inside a
 * box, ball, cylinder or capsule
 * @param normal Receives the normal of the surface at the hit facing the origin, zero inside,
 * may be NULL
 * @return true when the ray hits
 */
bool box_collider_ray(
    const box_collider_t *c,
    const vec3 origin,
    const vec3 dir,
    float max,
    float *t,
    vec3 normal);

/** Move a body by its velocity over a frame, sliding along the shapes of its scene and the
 * height fields of its terrains where their heights are resident.
 *
 * Only the shapes the spatial index finds around the swept capsule are tested. A body that
 * walks into a ledge up to its step height steps onto it, and a body with a probe sticks to
 * ground below it. The velocity loses what pushes into what the body touched.
 *
 * The move runs relative to the feet, so it is as precise anywhere in a large world; a body
 * that would move less than 10 micrometers stays where it is.
 *
 * @param world The world
 * @param body The body
 * @param feet The bottom of the capsule, written in place
 * @param velocity Velocity in units per second, written when the move is blocked; a velocity
 * that is not finite does not move the body
 * @param dt Seconds the frame took
 * @param hit Receives what the move ran into, may be NULL
 * @return Whether the position changed
 */
bool box_controller_move(
    ecs_world_t *world,
    const box_controller_body_t *body,
    Position *feet,
    vec3 velocity,
    float dt,
    box_controller_hit_t *hit);

/** Move a body as box_controller_move does, without the collision tests while it rests.
 *
 * A body without velocity whose last move left its feet in place stays there, with the same
 * hit, until its body or feet change, a shape of its scene that does not move or a terrain
 * changes, or a mover comes near: only then is the move computed again.
 *
 * @param world The world
 * @param rest The rest of the body, written
 * @param body The body
 * @param feet The bottom of the capsule, written in place
 * @param velocity Velocity in units per second, written when the move is blocked
 * @param dt Seconds the frame took
 * @param hit Receives what the move ran into, may be NULL
 * @return Whether the position changed
 */
bool box_controller_move_rest(
    ecs_world_t *world,
    ControllerRest *rest,
    const box_controller_body_t *body,
    Position *feet,
    vec3 velocity,
    float dt,
    box_controller_hit_t *hit);

/** Search the ground below the feet of a body as box_controller_ground_below does, once while
 * the body rests.
 *
 * @param world The world
 * @param rest The rest of the body, as box_controller_move_rest left it
 * @param body The body
 * @param feet The bottom of the capsule
 * @return Whether ground was found below the feet
 */
bool box_controller_ground_below_rest(
    ecs_world_t *world,
    ControllerRest *rest,
    const box_controller_body_t *body,
    const Position *feet);

/** Test whether a body fits at a position without overlapping a shape of its scene.
 *
 * @param world The world
 * @param body The body
 * @param feet The bottom of the capsule
 * @return true when the body overlaps no shape
 */
bool box_controller_fits(
    ecs_world_t *world,
    const box_controller_body_t *body,
    const Position *feet);

/** Test whether a shape or a resident terrain of the scene of a body lies anywhere below its
 * feet.
 *
 * @param world The world
 * @param body The body
 * @param feet The bottom of the capsule
 * @return true when a ray down from the lower cap hits a shape or a terrain
 */
bool box_controller_ground_below(
    ecs_world_t *world,
    const box_controller_body_t *body,
    const Position *feet);

/** Find the nearest shape of the scene of a body below its feet.
 *
 * @param world The world
 * @param body The body
 * @param feet The bottom of the capsule
 * @return The shape a ray down from the lower cap hits first, 0 for none
 */
ecs_entity_t box_controller_ground_shape(
    ecs_world_t *world,
    const box_controller_body_t *body,
    const Position *feet);

/** Get the world transform of a mover from its Position, Rotation and Scale as they are now,
 * not as the last WorldTransform update left it, and those of its ancestors (controllers/pose.c).
 *
 * @param world The world
 * @param e The entity
 * @param out Receives the transform
 * @return false when the entity has no place in the world
 */
bool box_controller_pose(
    const ecs_world_t *world,
    ecs_entity_t e,
    mat4 out);

/** Move a point and its yaw with the mover that carries it since the last call
 * (controllers/ride.c).
 *
 * The carrier's world transform now, times the inverse of its pose at the last call, moves the
 * point and adds its turn about the vertical axis to the yaw; the pose becomes the transform
 * now. A carrier that is gone is dropped.
 *
 * @param world The world
 * @param colliders Go to where the colliders of the mover are, which is behind the mover itself
 *   until the end of the frame, to move among them
 * @param carrier The mover, 0 for none, cleared when it is gone
 * @param pose Its world transform at the last call, 16 floats as a mat4, written
 * @param p The point, moved in place
 * @param r The rotation whose yaw (y) turns with the carrier, NULL to leave it
 * @return Whether the point or the yaw changed
 */
bool box_controller_ride(
    const ecs_world_t *world,
    bool colliders,
    ecs_entity_t *carrier,
    float *pose,
    Position *p,
    Rotation *r);

/** Take the mover of the shape a body stands on as its carrier (controllers/ride.c).
 *
 * A carrier that changes starts from its WorldTransform, the pose of its colliders among which
 * the body moved, so the next box_controller_ride carries the body on from there.
 *
 * @param world The world
 * @param shape The shape below the feet, 0 for none
 * @param carrier The carrier, written: the mover of the shape, 0 when it moves with none
 * @param pose Its world transform, 16 floats as a mat4, written when the carrier changes
 */
void box_controller_board(
    const ecs_world_t *world,
    ecs_entity_t shape,
    ecs_entity_t *carrier,
    float *pose);

/** Get whether a body moves with the character mover of Box3D: when it asks for it and there is a
 * Box3D world, which the first RigidBody makes.
 *
 * @param world The world
 * @param body The body
 * @return Whether it does
 */
bool box_controller_mover_used(
    const ecs_world_t *world,
    const box_controller_body_t *body);

/** Move a body as box_controller_move does, along the rigid bodies instead of the shapes of its
 * scene, and push the dynamic ones it walks into.
 *
 * @param world The world
 * @param body The body, for which box_controller_mover_used is true
 * @param feet The bottom of the body, written in place
 * @param velocity Velocity in units per second, written when the move is blocked
 * @param dt Seconds the frame took
 * @param hit Receives what the move ran into
 * @return Whether the position changed
 */
bool box_controller_mover_move(
    ecs_world_t *world,
    const box_controller_body_t *body,
    Position *feet,
    vec3 velocity,
    float dt,
    box_controller_hit_t *hit);

/** Test whether a body fits at a position without overlapping a rigid body.
 *
 * @param world The world
 * @param body The body, for which box_controller_mover_used is true
 * @param feet The bottom of the body
 * @return true when it overlaps none
 */
bool box_controller_mover_fits(
    ecs_world_t *world,
    const box_controller_body_t *body,
    const Position *feet);

/** Test whether a rigid body is below the feet of a body.
 *
 * @param world The world
 * @param body The body, for which box_controller_mover_used is true
 * @param feet The bottom of the body
 * @return true when there is one
 */
bool box_controller_mover_ground_below(
    ecs_world_t *world,
    const box_controller_body_t *body,
    const Position *feet);

/** Create the default actions of a kind of controller under a scope, disabled and bound to
 * their keys.
 *
 * @param world The world
 * @param name Name of the scope
 * @param kind The kind of controller
 * @param count Number of actions the kind reads
 * @param map The map, written
 */
void box_controller_actions_create(
    ecs_world_t *world,
    const char *name,
    box_controller_kind_t kind,
    int32_t count,
    box_controller_map_t *map);

/** Read the state of the actions of a controller and the wheel of the frame.
 *
 * @param world The world
 * @param map The default actions of the kind of the controller
 * @param scope Scope of the actions of the controller, 0 for none
 * @param out The input, written
 */
void box_controller_read(
    ecs_world_t *world,
    const box_controller_map_t *map,
    ecs_entity_t scope,
    box_controller_input_t *out);

/** Turn an entity over one frame like the flecs-engine camera controller.
 *
 * The angular velocity eases towards the turn actions at the acceleration rate while one is
 * held and towards a stop at the deceleration rate when none is.
 *
 * While Look is held the cursor turns the rotation by exactly its movement, never through the
 * angular velocity, so the turn stops when the cursor does. The pitch stops short of vertical,
 * dropping the angular velocity towards it, and the yaw wraps to [-pi, pi].
 *
 * @param turn The turn settings
 * @param yaw_scale Multiplier of the yaw rate and of the yaw the cursor turns
 * @param in The input of the frame
 * @param angular_velocity Pitch (x) and yaw (y) rate in radians per second, written in place
 * @param r The rotation, written in place
 * @param dt Seconds the frame took
 * @return Whether the rotation changed
 */
bool box_controller_turn(
    const ControllerTurn *turn,
    float yaw_scale,
    const box_controller_input_t *in,
    vec2 angular_velocity,
    Rotation *r,
    float dt);

/** Construct CameraController values with the documented defaults and the default actions.
 *
 * @param ptr The components
 * @param count Number of components
 * @param ti Type info, whose context points to the scope of the default camera actions
 */
void box_camera_controller_ctor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti);

/** Move and turn the entities that have a camera controller.
 *
 * @param it Iterator over CameraController, Position and Rotation
 */
void BoxCameraControllerUpdate(
    ecs_iter_t *it);

/** Construct FirstPersonController values with the documented defaults and the default actions.
 *
 * @param ptr The components
 * @param count Number of components
 * @param ti Type info, whose context points to the scope of the default first person actions
 */
void box_first_person_controller_ctor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti);

/** Walk, jump, fly and turn the entities that have a first person controller.
 *
 * A body moves among the colliders of the mover it stands on where they are, at its pose of the
 * last frame, then goes with the mover to its pose now (box_controller_ride).
 *
 * @param it Iterator over FirstPersonController, Position and Rotation
 */
void BoxFirstPersonControllerUpdate(
    ecs_iter_t *it);

/** Test whether a shape blocks controllers: Water shapes are fluid and do not.
 *
 * @param world The world
 * @param e The shape
 * @return false for a Water shape
 */
bool box_collider_solid(
    const ecs_world_t *world,
    ecs_entity_t e);

/** Intersect a ray with a shape: the faces of its mesh or its exact solid (box_collider_ray).
 *
 * @param world The world
 * @param e The shape
 * @param relative_to World position the ray is relative to
 * @param origin Origin of the ray
 * @param dir Direction of the ray, need not be normalized
 * @param max Longest distance along dir that counts, in lengths of dir
 * @param t Receives the distance of the nearest hit in lengths of dir
 * @param normal Receives the normal of the surface at the hit, may be NULL
 * @return true when the ray hits
 */
bool box_collider_cast(
    const ecs_world_t *world,
    ecs_entity_t e,
    const dvec3 relative_to,
    const vec3 origin,
    const vec3 dir,
    float max,
    float *t,
    vec3 normal);

/** Find the shapes of a body's scene whose bounds overlap a box, the shapes under movers
 * included, that the sector of the body owns (box_move_sector_find).
 *
 * @param world The world
 * @param body The body
 * @param feet Its feet
 * @param min Minimum corner of the box
 * @param max Maximum corner of the box
 * @param out Vector of ecs_entity_t the shapes are appended to
 * @return Number of shapes appended
 */
int32_t box_controller_near(
    ecs_world_t *world,
    const box_controller_body_t *body,
    const Position *feet,
    const vec3 min,
    const vec3 max,
    ecs_vec_t *out);

/** A Climbable shape a body touches */
typedef struct box_controller_ladder_t {
    ecs_entity_t shape; /**< The shape */
    float below;        /**< Distance of the feet below its top, along up */
    vec3 up;            /**< Unit axis of the shape nearest the world's up, the way it climbs */
} box_controller_ladder_t;

/** Find a Climbable shape, or one below a Climbable entity, within reach of a body.
 *
 * A body reaches a shape whose box in its own frame, grown across by the radius, by
 * BOX_CONTROLLER_REACH and a little more once it holds it, holds its feet, from a little below its
 * bottom up to a little above its top: the same at any heading or tilt of a mover carrying it.
 *
 * @param world The world
 * @param body The body
 * @param feet The bottom of the capsule
 * @param held true when the body holds a Climbable shape
 * @param out The shape in reach, written when there is one
 * @return true when a Climbable shape is in reach
 */
bool box_controller_ladder(
    ecs_world_t *world,
    const box_controller_body_t *body,
    const Position *feet,
    bool held,
    box_controller_ladder_t *out);

/** Find the surface of the water a body is in.
 *
 * Water is a shape with the Water material. Its surface is where a ray down from above the
 * body enters it, so a flat mesh, a box or any other mesh all work.
 *
 * The water is open, no solid shape above the feet: a room dug below its level stays dry, and
 * so does covered water, a sea plane under an island. Water outside a VesselHull does
 * not reach a body the hull holds either, the sea under an open hatch in the hold.
 *
 * @param world The world
 * @param body The body
 * @param feet The bottom of the capsule
 * @param reach How far above the feet the surface may lie
 * @param below How far below the feet the surface may lie, 0 for feet under the surface
 * @param level Receives the height of the surface
 * @return true when a water surface lies within reach above or below the feet
 */
bool box_controller_water(
    ecs_world_t *world,
    const box_controller_body_t *body,
    const Position *feet,
    float reach,
    float below,
    float *level);

/** The actions at the seat of a vessel, the index of their name in the action table. None has the
 * name of an action of a first person controller but Look and the turns of the view, as the pilot
 * reads its own actions in the same scope.
 */
typedef enum box_vessel_action_t {
    BoxVesselUse,         /**< Take the seat near it, or let go of it */
    BoxVesselMoveForward, /**< Move forward while held */
    BoxVesselMoveBack,    /**< Move back while held */
    BoxVesselMoveLeft,    /**< Move to the left while held */
    BoxVesselMoveRight,   /**< Move to the right while held */
    BoxVesselMoveUp,      /**< Move up while held */
    BoxVesselMoveDown,    /**< Move down while held */
    BoxVesselYawLeft,     /**< Turn the nose left while held */
    BoxVesselYawRight,    /**< Turn the nose right while held */
    BoxVesselPitchUp,     /**< Turn the nose up while held */
    BoxVesselPitchDown,   /**< Turn the nose down while held */
    BoxVesselRollLeft,    /**< Roll left while held */
    BoxVesselRollRight,   /**< Roll right while held */
    BoxVesselStop,        /**< Release the move controls */
    BoxVesselCentre,      /**< Release the turn controls */
    BoxVesselLook,        /**< Turn the pilot's view with the cursor while held */
    BoxVesselTurnLeft,    /**< Turn the pilot's view left while held */
    BoxVesselTurnRight,   /**< Turn the pilot's view right while held */
    BoxVesselTurnUp,      /**< Turn the pilot's view up while held */
    BoxVesselTurnDown,    /**< Turn the pilot's view down while held */
    BoxVesselActionCount  /**< Number of actions at a seat */
} box_vessel_action_t;

/** The actions at the seat of a vessel, indexed by box_vessel_action_t */
extern const box_controller_action_t box_vessel_actions[BoxVesselActionCount];

/** Arc length table of a closed route (controllers/route.c) */
typedef struct box_route_t {
    int32_t count;     /**< Segments, one per waypoint */
    int32_t samples;   /**< Samples, BOX_ROUTE_STEPS per segment */
    vec3 (*cubics)[4]; /**< Cubic Bezier points of every segment */
    float *lengths;    /**< Arc length at every sample, from 0 */
    float *params;     /**< Segment index plus segment parameter at every sample */
    float total;       /**< Length of the route, back to its start */
} box_route_t;

/** Samples of one segment of a route */
#define BOX_ROUTE_STEPS 64

/** Build the arc length table of a closed Path3D.
 *
 * @param path The path, may be NULL
 * @param route The table, written; free it with box_route_fini
 * @return Whether the path is valid, closed and longer than zero
 */
bool box_route_init(
    const Path3D *path,
    box_route_t *route);

/** Free the arrays of a route table.
 *
 * @param route The table
 */
void box_route_fini(
    box_route_t *route);

/** Wrap a distance into a route, 0 up to its length.
 *
 * @param route The table
 * @param distance The distance, any value
 * @return The distance on the route
 */
float box_route_wrap(
    const box_route_t *route,
    float distance);

/** Evaluate the place and the direction of the tangent at a distance along a route.
 *
 * @param route The table
 * @param distance The distance, wrapped into the route
 * @param at Receives the place
 * @param heading Receives the heading of the tangent, 0 along +Z, positive toward +X
 * @param slope Receives the slope of the tangent in radians, positive upward, NULL for none
 */
void box_route_at(
    const box_route_t *route,
    float distance,
    vec3 at,
    float *heading,
    float *slope);

/** Find the sample of a route nearest to a point.
 *
 * @param route The table
 * @param point The point
 * @return The distance along the route of that sample
 */
float box_route_nearest(
    const box_route_t *route,
    const vec3 point);

/** The distance along a route of one of its waypoints.
 *
 * @param route The table
 * @param index The waypoint, wrapped into the route
 * @return Its distance
 */
float box_route_waypoint(
    const box_route_t *route,
    int32_t index);

/** A Vessel and the components it has, for one frame */
typedef struct box_vessel_t {
    ecs_entity_t entity;      /**< The vessel */
    const VesselDrive *drive; /**< How it moves */
    const VesselRoute *route; /**< The route it cruises, NULL for none */
    const VesselSway *sway;   /**< How it rocks and leans, NULL for not */
    const VesselHull *hull;   /**< Its hull, NULL for no collision */
    const VesselSeat *seat;   /**< Its seat, NULL for none */
    bool bound;               /**< It never leaves its route */
    VesselControls *controls; /**< What it is asked to do */
    VesselStatus *status;     /**< Its state */
} box_vessel_t;

/** Wrap an angle into -pi to pi.
 *
 * @param a The angle
 * @return The same direction within -pi to pi
 */
float box_vessel_wrap_angle(
    float a);

/** Count the samples of the hull of a vessel at a place and heading that come down on ground
 * or a shape (controllers/hull.c).
 *
 * @param world The world
 * @param v The vessel, with a hull; its own shapes do not count
 * @param at The pivot in the parent space in x and z, the height of the frame in y
 * @param heading The heading
 * @param clearance How far a shape may reach above the bottom or the level
 * @return Samples of the outline and of the inset one that are blocked, 0 when clear
 */
int32_t box_vessel_blocked(
    ecs_world_t *world,
    const box_vessel_t *v,
    const vec3 at,
    float heading,
    float clearance);

/** Test whether a point lies in a hull: inside its outline and between its bottom and its top, in
 * the frame of the WorldTransform of its entity (controllers/hull.c).
 *
 * @param world The world
 * @param e The entity with the hull
 * @param hull The hull
 * @param point The point in world space
 * @return true when the hull holds the point, false for a hull without an outline
 */
bool box_hull_holds(
    const ecs_world_t *world,
    ecs_entity_t e,
    const VesselHull *hull,
    const vec3 point);

/** Move a vessel freely as its controls say, checking its hull against what is around it
 * (controllers/drive.c).
 *
 * @param world The world
 * @param v The vessel
 * @param dt Seconds of the frame
 */
void box_drive_free(
    ecs_world_t *world,
    const box_vessel_t *v,
    float dt);

/** Put a vessel at rest at the stop of its route, waiting (controllers/autopilot.c).
 *
 * @param v The vessel, with a route; its state is written
 * @param route The route
 */
void box_autopilot_stop(
    const box_vessel_t *v,
    const box_route_t *route);

/** Move a vessel along its route: wait at the stop, cruise, or as the controls of a bound vessel
 * say (controllers/autopilot.c).
 *
 * @param v The vessel, with a route; its state is written
 * @param route The route
 * @param dt Seconds of the frame
 */
void box_autopilot_ride(
    const box_vessel_t *v,
    const box_route_t *route,
    float dt);

/** Steer a vessel back onto its route by pure pursuit, and hand over to the route once on it
 * (controllers/autopilot.c).
 *
 * @param world The world
 * @param v The vessel, with a route; its state and controls are written
 * @param route The route
 * @param dt Seconds of the frame
 */
void box_autopilot_rejoin(
    ecs_world_t *world,
    const box_vessel_t *v,
    const box_route_t *route,
    float dt);

/** Hand the seat of a vessel to the first person controller within its reach, or let it go when
 * its pilot uses it again, and move the controls as the pilot's actions say (controllers/vessel_seat.c).
 *
 * The pilot gets its own actions back once Use is up. A vessel that lost its seat frees its pilot.
 *
 * @param world The world
 * @param v The vessel; its pilot, mode and controls are written
 * @param dt Seconds of the frame
 */
void box_vessel_seat_update(
    ecs_world_t *world,
    const box_vessel_t *v,
    float dt);

/** Keep the pilot at the seat of a vessel at its pose of this frame, and its eye above it
 * (controllers/vessel_seat.c).
 *
 * The pilot first rides the vessel from its pose of the last frame, so the view turns with it
 * as a walker's aboard does; held at the pose of this frame, its own ride would see the vessel
 * still.
 *
 * @param world The world
 * @param e The vessel
 * @param seat Its seat
 * @param pilot The pilot
 */
void box_vessel_seat_hold(
    ecs_world_t *world,
    ecs_entity_t e,
    const VesselSeat *seat,
    ecs_entity_t pilot);

/** Constructor of VesselDrive with its defaults (controllers/vessel.c). */
void box_vessel_drive_ctor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti);

/** Constructor of VesselRoute with its defaults (controllers/autopilot.c). */
void box_vessel_route_ctor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti);

/** Constructor of VesselSeat with its defaults and the default actions (controllers/vessel_seat.c). */
void box_vessel_seat_ctor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti);

/** Move every Vessel along its route or as its controls say (controllers/vessel.c). */
void BoxVesselUpdate(
    ecs_iter_t *it);

/** Turn every VesselLinkage with the control of the vessel it is on (controllers/vessel.c). */
void BoxVesselLinkages(
    ecs_iter_t *it);

/** Get the Position the first person controller of an entity puts its eye at: the feet below
 * the Position settled as a frame of the controller settles them, the eye above them.
 *
 * @param world The world
 * @param e The entity
 * @param out Receives the position of the eye, in the space of the Position
 * @return Whether the entity has a FirstPersonController and a Position
 */
bool box_first_person_eye(
    ecs_world_t *world,
    ecs_entity_t e,
    Position *out);

/** Get the body of a first person controller for an eye height.
 *
 * @param world The world
 * @param e The controlled entity
 * @param fp The controller
 * @param height Height of the eye above the feet
 * @param body The body, written
 */
void box_first_person_body(
    ecs_world_t *world,
    ecs_entity_t e,
    const FirstPersonController *fp,
    float height,
    box_controller_body_t *body);

/** Construct Grabber values with the documented defaults.
 *
 * @param ptr The values
 * @param count Number of values
 * @param ti Type info of Grabber
 */
void box_grabber_ctor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti);

/** Pick up, carry and throw a body with the Grabber of a controller, or put it down in a seat.
 *
 * @param stage The stage of the iterator
 * @param e The controlled entity
 * @param fp The controller
 * @param in The input of the frame
 * @param eye The position of its eye
 * @param r The rotation of its view
 * @param dt Seconds the frame took
 */
void box_grab_update(
    ecs_world_t *stage,
    ecs_entity_t e,
    const FirstPersonController *fp,
    const box_controller_input_t *in,
    const Position *eye,
    const Rotation *r,
    float dt);

/** Construct DriveSeat values with the documented defaults.
 *
 * @param ptr The components
 * @param count Number of components
 * @param ti Type info
 */
void box_drive_seat_ctor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti);

/** Take a seat or leave it when Use is pressed, and drive from the seat of a controller.
 *
 * @param stage The stage of the system
 * @param e The controlled entity
 * @param fp The controller, its seat is written
 * @param in The input of the frame
 * @param p The position of its eye, written in a seat and by leaving it
 * @param r Its rotation, written in a seat and by leaving it
 * @param dt Seconds the frame took
 * @return Whether the controller is in a seat, so that it does not walk
 */
bool box_seat_update(
    ecs_world_t *stage,
    ecs_entity_t e,
    FirstPersonController *fp,
    const box_controller_input_t *in,
    Position *p,
    Rotation *r,
    float dt);

/** Free the seats whose driver is gone and brake what they are on.
 *
 * @param it Iterator over DriveSeat and DriveControls
 */
void BoxDriveSeatRelease(
    ecs_iter_t *it);

#endif
