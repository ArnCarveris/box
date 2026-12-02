/**
 * @file controllers/controllers.h
 * @brief Private declarations of the box.controllers module: the action table and the move seam.
 */

#ifndef BOX_CONTROLLERS_INTERNAL_H
#define BOX_CONTROLLERS_INTERNAL_H

#include <box.h>
#include "../spatial/spatial.h"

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
    BoxControllerJump,       /**< Leave the ground when pressed */
    BoxControllerCrouch,     /**< Lower the eye and walk slower while held */
    BoxControllerFly,        /**< Toggle free flight when pressed */
    BoxControllerActionCount /**< Number of controller actions */
} box_controller_action_id_t;

/** The kinds of controller that read default actions */
typedef enum box_controller_kind_t {
    BoxControllerCamera,      /**< CameraController */
    BoxControllerFirstPerson, /**< FirstPersonController */
    BoxControllerKindCount    /**< Number of controller kinds */
} box_controller_kind_t;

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
    ecs_entity_t scope;                            /**< box.controllers.camera or first_person */
    int32_t count;                                 /**< Actions the kind reads */
    ecs_entity_t actions[BoxControllerActionCount]; /**< The actions, by action id */
    ecs_entity_t alts[BoxControllerActionCount];   /**< Their child bindings, 0 for none */
    bool active;                                   /**< The actions are enabled */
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

/** The turn settings of a controller over one frame */
typedef struct box_controller_turn_t {
    float speed;        /**< Radians per second the turn actions reach */
    float acceleration; /**< Rate the turn follows held turn actions, per second */
    float deceleration; /**< Rate the turn follows a stop, per second */
    float sensitivity;  /**< Radians per point of cursor movement */
    float yaw_scale;    /**< Multiplier of the yaw rate */
    bool invert_y;      /**< Moving the cursor down looks up */
} box_controller_turn_t;

/** What the actions of one scope ask a controller for this frame */
typedef struct box_controller_input_t {
    ecs_entity_t scope;                     /**< Scope of the actions, 0 for none */
    bool held[BoxControllerActionCount];    /**< Which actions are down */
    bool pressed[BoxControllerActionCount]; /**< Which actions went down this frame */
    vec2 look;                              /**< Cursor movement of the Look action */
    float wheel;                            /**< Vertical wheel offset of the frame */
} box_controller_input_t;

/** Longest frame a controller simulates: a longer frame, such as a stall, counts as this long */
#define BOX_CONTROLLER_DT_MAX (0.5f)

/** Upward component of the normal of an edge the drop of a step rests on */
#define BOX_CONTROLLER_SUPPORT (0.3f)

/** Shape a collider has in its own frame */
typedef enum box_collider_kind_t {
    BoxColliderBox,      /**< Box with the half extents, also the fallback of other meshes */
    BoxColliderSphere,   /**< Ball with the radius half[0] */
    BoxColliderCylinder, /**< Cylinder along the second axis, radius half[0], half height half[1] */
    BoxColliderCapsule   /**< Capsule along the second axis, radius half[0], half height half[1] */
} box_collider_kind_t;

/** A shape of the scene as the narrow phase sees it: an oriented box, ball, cylinder or capsule */
typedef struct box_collider_t {
    ecs_entity_t entity;      /**< The entity of the shape */
    box_collider_kind_t kind; /**< Shape in its own frame */
    vec3 center;              /**< Center relative to the origin it was resolved for */
    vec3 axis[3];             /**< Unit axes of its frame in world space */
    vec3 half;                /**< Half extents along the axes in world units */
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
} box_controller_body_t;

/** What a move of a body ran into */
typedef struct box_controller_hit_t {
    bool grounded; /**< The body ended on a surface flat enough to stand on */
    bool blocked;  /**< A shape pushed the body back */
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
    ecs_vec_t found; /**< box_spatial_shape_t, the shapes a read of the shapes overlaps */
} ControllerScratch;

extern ECS_COMPONENT_DECLARE(ControllerScratch);

/** Resolve the collider of an indexed shape from the local bounds and the solid the spatial
 * index holds for it, placed by its world transform.
 *
 * The tiles a Terrain draws are not indexed: bodies collide with its height field instead.
 * Boxes are exact, Sphere and IcoSphere become balls, Cylinder a cylinder and Capsule a
 * capsule while their scale keeps them round; every other mesh is its oriented bounding box.
 *
 * The collider is placed relative to an origin near the query, so that it keeps its precision
 * anywhere in a large world.
 *
 * @param world The world
 * @param shape The shape, from box_spatial_overlap_shapes or box_spatial_shape_of
 * @param origin World position its center is relative to
 * @param out The collider, written
 */
void box_collider_resolve(
    const ecs_world_t *world,
    const box_spatial_shape_t *shape,
    const dvec3 origin,
    box_collider_t *out);

/** Where a capsule touches a collider */
typedef struct box_collider_contact_t {
    vec3 normal;  /**< Direction from the collider towards the capsule, that moves it out */
    vec3 surface; /**< Normal of the face touched or of the shape below, see box_collider_push */
    float depth;  /**< Overlap of the capsule and the collider along the normal, positive */
    bool round;   /**< The surface is up because the body overhangs a round shape */
} box_collider_contact_t;

/** Find the signed distance between a capsule and a collider.
 *
 * @param c The collider
 * @param a Center of the lower cap of the capsule
 * @param b Center of the upper cap of the capsule
 * @param radius Radius of the capsule
 * @param hint Way out when the segment runs through the core of a ball or capsule, may be NULL
 * @param normal Receives the direction from the collider towards the capsule
 * @return The gap between their surfaces, negative by the depth when they overlap
 */
float box_collider_separation(
    const box_collider_t *c,
    const vec3 a,
    const vec3 b,
    float radius,
    const vec3 hint,
    vec3 normal);

/** Find how far a capsule reaches into a collider.
 *
 * With surface set, a contact that faces up by BOX_CONTROLLER_SUPPORT or more gets the normal
 * of the flat face it lies on, else where a ray down from the lower cap enters the shape.
 *
 * When that ray misses (the body overhangs an edge or a round shape) the surface is up, with
 * round set for a ball, a capsule or the side of a cylinder. Other contacts take the normal.
 *
 * @param c The collider
 * @param a Center of the lower cap of the capsule
 * @param b Center of the upper cap of the capsule
 * @param radius Radius of the capsule
 * @param hint Way out when the segment runs through the core of a ball or capsule, may be NULL
 * @param surface Find the surface of the contact
 * @param out The contact, written when the capsule overlaps the collider
 * @return true when the capsule overlaps the collider
 */
bool box_collider_push(
    const box_collider_t *c,
    const vec3 a,
    const vec3 b,
    float radius,
    const vec3 hint,
    bool surface,
    box_collider_contact_t *out);

/** Intersect a ray with the outside of a collider: its box, ball, cylinder or capsule.
 *
 * @param c The collider
 * @param origin Origin of the ray
 * @param dir Direction of the ray, need not be normalized
 * @param max Longest distance along dir that counts
 * @param t Receives the distance of the hit in lengths of dir, 0 when the origin is inside
 * @param normal Receives the normal of the surface at the hit, zero inside, may be NULL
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
 * @param in The input of the frame
 * @param angular_velocity Pitch (x) and yaw (y) rate in radians per second, written in place
 * @param r The rotation, written in place
 * @param dt Seconds the frame took
 * @return Whether the rotation changed
 */
bool box_controller_turn(
    const box_controller_turn_t *turn,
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
 * @param it Iterator over FirstPersonController, Position and Rotation
 */
void BoxFirstPersonControllerUpdate(
    ecs_iter_t *it);

#endif
