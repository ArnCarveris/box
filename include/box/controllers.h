/**
 * @file box/controllers.h
 * @brief Controllers that move and turn entities with the actions of the input system.
 *
 * A controller reads the ActionState of the actions in its action scope, never a device, so a
 * scene remaps it by editing the Binding of those actions or by pointing it at its own scope.
 */

#ifndef BOX_CONTROLLERS_H
#define BOX_CONTROLLERS_H

#include "types.h"

#ifdef BOX_CONTROLLERS_IMPL
#define ECS_META_IMPL IMPL
#else
#define ECS_META_IMPL EXTERN
#endif

#ifdef __cplusplus
extern "C" {
#endif

/** How a controller turns: the turn actions ease the turn rate to speed, at acceleration while
 * one is held, else at deceleration, and Look adds the cursor movement times sensitivity. The
 * constructors of the controllers set the defaults.
 */
ECS_STRUCT(ControllerTurn, {
    float speed;        /**< Radians per second of the turn actions, 1.5 by default */
    float acceleration; /**< Rate the turn follows a held turn action, 5 per second */
    float deceleration; /**< Rate the turn follows a stop, 15 per second */
    float sensitivity;  /**< Radians turned per point of cursor movement, 0.003 by default */
    bool invert_y;      /**< Moving the cursor down looks up */
    bool capture;       /**< Capture captures the cursor and Release lets go of it, and every
                         *   movement of a captured cursor turns, Look held or not */
});

/** Fly controller of a camera that moves and turns like the flecs-engine camera controller.
 *
 * Forward, Back, Left and Right move along the yaw, Up and Down along Y, Fast boosts and the
 * wheel pushes along the view. Velocity and turn rate ease to their target at e^-(rate * t),
 * at the acceleration rates while an action is held, else at the deceleration rates.
 *
 * Turn actions ease to turn.speed, Look adds the cursor and stops on release. The yaw (Rotation.y)
 * turns left and stays in [-pi, pi]: one set outside is rewritten next frame, with an OnSet. The
 * pitch looks up, 0.05 short of vertical. Members apply as specified, a rate of 0 never changes.
 */
ECS_STRUCT(CameraController, {
    float speed;             /**< Units per second, 40 by default */
    float boost;             /**< Speed multiplier while Fast is held, 5 by default */
    float acceleration;      /**< Rate the velocity follows a held movement, 6 per second */
    float deceleration;      /**< Rate the velocity follows a stop, 18 per second */
    ControllerTurn turn;     /**< How the turn actions and Look turn the camera */
    float boost_yaw;         /**< Yaw rate multiplier while Fast is held, 0.33 by default */
    float zoom;              /**< Units per second one wheel notch adds along the view, 3 */
    ecs_entity_t actions;    /**< Scope of the actions, default box.controllers.camera */
    vec3 velocity;           /**< Velocity in units per second, written by the controller */
    vec2 angular_velocity;   /**< Pitch (x) and yaw (y) rate in radians per second, written */
    bool collide;            /**< Slide along the shapes of the scene instead of flying through */
    float radius;            /**< Radius of the sphere that collides, 0.25 by default */
});

/** First person controller that walks its entity and writes its Position (the eye, above the
 * feet) and Rotation. WASD walk along the yaw, Fast runs, Look and the turn actions turn like a
 * camera controller, Jump leaves the ground, Crouch lowers the eye and Fly toggles free flight.
 *
 * Gravity pulls the feet down. With climb set, Jump pressed while falling against a surface too
 * steep to stand on, but no steeper than climb_slope, jumps again, up to climb times before the
 * feet land. The constructor sets the defaults.
 *
 * The body is a capsule from the feet to just above the eye that slides along the shapes of
 * its scene, stands on them (and goes and turns with their mover, its carrier), steps onto
 * ledges and only stands up when there is room; the ground plane holds it where none is below.
 *
 * With physics it moves with the character mover of Box3D instead: every RigidBody blocks it,
 * whatever scene it is in, other shapes and terrains without one do not, and it pushes dynamic
 * bodies.
 */
ECS_STRUCT(FirstPersonController, {
    float speed;           /**< Walking units per second, 4 by default */
    float run_speed;       /**< Walking units per second while Fast is held, 0 walks */
    float crouch_speed;    /**< Units per second while crouching, 2 by default */
    float fly_speed;       /**< Units per second in free flight, 10 by default */
    float boost;           /**< Flight speed multiplier while Fast is held, 4 by default */
    float jump;            /**< Upward speed of a jump, 5 by default */
    int32_t climb;         /**< Jumps off steep surfaces before standing again, 0 by default */
    float climb_slope;     /**< Steepest surface a climb jumps off, radians from level, 1.4 */
    float gravity;         /**< Downward acceleration in units per second squared, 18 by default */
    float eye;             /**< Height of the eye above the feet, 1.7 by default */
    float crouch_eye;      /**< Height of the eye above the feet while crouching, 0.9 by default */
    float ground;          /**< Height of the ground plane where no shape is below, default 0 */
    float radius;          /**< Radius of the body, 0.3 by default */
    float step;            /**< Height of the ledges the feet step onto, 0.3 by default */
    float acceleration;    /**< How fast the walk or flight follows the input per second, 0 snaps */
    bool physics;          /**< Collide with rigid bodies instead of shapes, and push them */
    ControllerTurn turn;   /**< How the turn actions and Look turn the entity */
    ecs_entity_t actions;  /**< Scope of the actions, default box.controllers.first_person */
    vec3 velocity;         /**< Velocity in units per second, written by the controller */
    vec2 angular_velocity; /**< Pitch (x) and yaw (y) turn rate in radians per second, written */
    float height;          /**< Height of the eye above the feet, written by the controller */
    bool grounded;         /**< The feet stand on the ground, written by the controller */
    bool crouched;         /**< Crouch is held or there is no room to stand, written */
    bool flying;           /**< Free flight, toggled by the Fly action */
    bool climbable;        /**< The body touches a surface it can climb, written */
    int32_t climbed;       /**< Climbing jumps since the feet last stood, written */
    float ladder_speed;    /**< Units per second Forward and Back climb a Climbable shape, 2 */
    float swim_speed;      /**< Walking speed multiplier in water, 0.45 by default */
    float swim_jump;       /**< Upward speed of a jump in water, 3.5 by default */
    float swim_depth;      /**< Depth of the feet at which water carries it, 1.3 by default */
    float swim_step;       /**< Height of the ledges a swimmer climbs out onto, 3.2 by default */
    bool climbing;         /**< Climbing a Climbable shape, written by the controller */
    bool swimming;         /**< Swimming in water, written by the controller */
    float depth;           /**< Depth of the feet in water, 0 when dry, written */
    ecs_entity_t carrier;  /**< Mover the feet stand on or whose room it flies in, written */
    float carrier_pose[16]; /**< World transform of the carrier at the last update, written */
    float eye_lag;         /**< Eye below, if negative, or above its height after a step, written */
    ecs_entity_t seat;     /**< The DriveSeat it drives from, 0 on foot, written */
});

/** A seat a first person controller drives from, on an entity with DriveControls.
 *
 * Use takes the nearest free seat within reach. Then Forward, Back, Left and Right write the
 * DriveControls, Jump brakes, the view turns with the entity, whose forward is +Z, and Use gets
 * out: at exit, on the opposite side or on top, wherever there is room. With a Gearbox, Up and
 * Down shift by a gear, Back brakes and Jump is the handbrake; the default actions have E on both
 * Up and Use, which gets out, so such a seat needs actions of its own. Automatic switches it
 * between shifting by itself and by hand, and Boost fires a Booster. Without a Gearbox, Up and
 * Down are the lift of a RotorPilot or a Wing. YawLeft and YawRight are the rudder of a Wing. An entity
 * that was left brakes. The controller must not have a parent. Implies DriveControls.
 */
ECS_STRUCT(DriveSeat, {
    vec3 place;           /**< Local point of the eye of the driver */
    vec3 exit;            /**< Local point the feet get out at, {2, 0, 0} by default */
    float reach;          /**< Distance from the eye to place within which Use takes the seat,
                           *   2.5 by default */
    float lever;          /**< Per second Forward and Back move DriveControls.move, which then
                           *   stays, 0 for as long as they are held */
    vec2 look;            /**< Pitch and yaw of the view from straight ahead, written */
    ecs_entity_t driver;  /**< The first person controller in the seat, 0 for none, written */
});

/** Lets a first person controller pick up a dynamic RigidBody and throw it.
 *
 * Grab picks up the body that the view is on, or puts down the one it carries. Throw charges while
 * it is held and throws when it is let go of. The carried body keeps its rotation, does not block
 * its carrier, and is put down when the way to it is blocked or the controller takes a seat. Grab
 * and Use can share a key: it puts down what is carried, else takes a seat in reach, else picks up.
 */
ECS_STRUCT(Grabber, {
    float reach;         /**< Distance from the eye within which it picks up, 3 by default */
    float speed;         /**< Speed of a throw with the full charge, 18 by default */
    float time;          /**< Seconds to the full charge, 1 by default */
    float mass;          /**< Mass of the heaviest body it picks up, 0 for any, the default */
    float charge;        /**< Charge of the throw from 0 to 1, written */
    ecs_entity_t held;   /**< The body it carries, 0 for none, written */
});

/** A shape, or the shapes below an entity, that a first person controller climbs like a ladder.
 *
 * While its body touches one, Forward climbs up and Back down at its ladder_speed, without
 * gravity; at the top Forward steps off. Inherited through IsA, so a ladder prefab marks all
 * of its instances. The shapes still block like any other.
 */
extern ECS_TAG_DECLARE(Climbable);

/** A mesh shape that a moving RigidBody collides with by its triangles instead of its convex hull,
 * such as the deck of a ship. Anything else collides by the triangles of a mesh without it.
 */
extern ECS_TAG_DECLARE(TriangleCollider);

/** What steers an entity with a VesselRoute */
ECS_ENUM(VesselMode, {
    VesselStopped,   /**< At rest at the stop of its route, waiting to leave */
    VesselCruising,  /**< The autopilot follows the route and halts at the stop */
    VesselSteered    /**< A driver has its DriveControls */
});

/** Drives a body of the physics along a closed route with a stop.
 *
 * It starts at rest with its pivot on waypoint stop of the closed Path3D of path, in the space of
 * its parent. It waits, steers with its DriveControls to a point ahead on the route, brakes to rest
 * at the stop, where it is moored, waits and leaves again. While DriveControls.driven is set the
 * driver has the controls; let go, it steers back onto the route.
 *
 * What the controls do comes from the parts of the body, such as a Rotor with a Propeller and a
 * Wing as the rudder of one with Buoyancy. While path has no valid closed Path3D it stays as it is.
 * Implies DriveControls, VesselStatus, Position, Rotation and DynamicTransform.
 */
ECS_STRUCT(VesselRoute, {
    ecs_entity_t path;    /**< Entity with the closed Path3D to cruise, its waypoints the anchors */
    int32_t stop;         /**< Waypoint of the route it halts at, 0 by default */
    float wait;           /**< Seconds at the stop before it leaves, 0 by default */
    vec3 pivot;           /**< Local point that follows the route */
    float cruise;         /**< Units per second it cruises at, 5 by default */
    float accel;          /**< Units per second squared it can brake with, 0.3 by default */
    float lookahead;      /**< How far ahead along the route it steers to, 10 by default */
});

/** The hull of a vessel: the Path2D of outline in local x and z, from bottom up to top. Water
 * outside does not reach a body the hull holds, such as one in the open hold of a ship or in a dry
 * basin.
 */
ECS_STRUCT(VesselHull, {
    ecs_entity_t outline; /**< Entity with the Path2D of the hull */
    float bottom;         /**< Local height of its bottom */
    float top;            /**< Local height of its top */
});

/** The state of an entity with a VesselRoute, written every frame. */
ECS_STRUCT(VesselStatus, {
    VesselMode mode;      /**< What steers it */
    float distance;       /**< Distance along the route */
    float wait;           /**< Seconds left at the stop, 0 when not stopped */
    float to_stop;        /**< Distance along the route to the stop */
    float heading;        /**< Heading in radians, 0 along +Z, positive toward +X */
    float x;              /**< X of the pivot in the parent space */
    float z;              /**< Z of the pivot in the parent space */
    float stuck;          /**< Seconds something has held it up */
    float backoff;        /**< Seconds it still backs away from that */
    bool placed;          /**< It was put at its stop; false to do so again */
});

/** Register the box.controllers module and the default controller actions.
 *
 * Both box.controllers.camera and box.controllers.first_person bind Forward/Back/Left/Right to
 * WASD, Up/Down to E/Q, Fast to either Shift, Look to MouseRight, TurnLeft/Right/Up/Down to the
 * arrows, Capture to MouseLeft and Release to Escape.
 *
 * The first person scope adds Jump (Space), Crouch (CtrlLeft), Fly (F) and Use (E), and Automatic,
 * Boost, Grab, Throw, YawLeft and YawRight without a key. The actions of a scope stay disabled while
 * no controller uses them, so they only bind in worlds that do.
 *
 * @param world The world
 */
void BoxControllersImport(
    ecs_world_t *world);

#ifdef __cplusplus
}
#endif

#undef ECS_META_IMPL

#endif
