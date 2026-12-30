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
    float swim_depth;      /**< Depth of the feet below the surface of the water, 1.3 by default */
    float swim_step;       /**< Height of the ledges a swimmer climbs out onto, 3.2 by default */
    bool climbing;         /**< Climbing a Climbable shape, written by the controller */
    bool swimming;         /**< Swimming in water, written by the controller */
    ecs_entity_t carrier;  /**< Mover the feet stand on, which carries the body, written */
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
    vec2 look;            /**< Pitch and yaw of the view from straight ahead, written */
    ecs_entity_t driver;  /**< The first person controller in the seat, 0 for none, written */
});

/** Lets a first person controller pick up any dynamic RigidBody, however heavy, and throw it.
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

/** A mesh shape that controllers collide with by its triangles instead of its bounding box.
 *
 * Every shape that is not an exact box, sphere, cylinder or capsule collides by the faces of its
 * mesh now, so the tag changes nothing; it is kept for the scenes that name it.
 */
extern ECS_TAG_DECLARE(TriangleCollider);

/** What moves a Vessel */
ECS_ENUM(VesselMode, {
    VesselStopped,   /**< At rest at the stop of its route, waiting to leave */
    VesselCruising,  /**< The autopilot follows the route and halts at the stop */
    VesselSteered,   /**< Its VesselControls move it, written by a pilot or by a script */
    VesselRejoining  /**< The autopilot steers back onto the route after the pilot let go */
});

/** Anything that carries and moves: on water, rails, a road, in the air, below water or in space.
 *
 * What it is comes from the components beside the tag, each of use without the others:
 *
 * - VesselDrive, always there: along and about which axes it moves, and how fast
 * - VesselControls, always there: what the drive is asked for
 * - VesselRoute: the autopilot cruises a closed route with a stop
 * - VesselRouteBound: it never leaves that route
 * - VesselSeat: a first person controller takes the controls
 * - VesselHull: ground and structures stop it, and water outside stays out of it
 * - VesselSway: it rocks and leans
 * - VesselLinkage, on a part of it: the part turns with a control
 *
 * Its local +Z is forward, +Y up and +X left. Without a VesselRoute it starts where its Position
 * and Rotation put it. Writes its Position and Rotation in the space of its parent. Implies
 * VesselDrive, VesselControls, VesselStatus, Position, Rotation and DynamicTransform.
 */
extern ECS_TAG_DECLARE(Vessel);

/** What a Vessel is asked to do, each from -1 to 1 of what its VesselDrive can: a pilot at its
 * VesselSeat, the autopilot of its VesselRoute or a script writes it. Without a pilot on a route
 * it shows the motion instead, so a VesselLinkage moves on autopilot too.
 */
ECS_STRUCT(VesselControls, {
    vec3 move;            /**< Speed along the local axes: left, up, forward */
    vec3 turn;            /**< Turn rate about the local axes, signed as Rotation: nose down,
                           *   nose left, roll right */
});

/** How a Vessel moves. An axis with a speed or turn rate of 0 is one it cannot move along or turn
 * about, the default for all: a bus has {0, 0, 14} and {0, 0.6, 0}, a helicopter all of them.
 *
 * With steerage the turn rate follows the forward speed and reverses with it, as of wheels, fins
 * or wings. Forward follows its heading and tilt, up is straight up.
 */
ECS_STRUCT(VesselDrive, {
    vec3 pivot;           /**< Point of the local frame it turns about, which follows a route */
    vec3 max_speed;       /**< Units per second along the local axes at a full control */
    vec3 max_turn;        /**< Radians per second about the local axes at a full control */
    float cruise;         /**< Units per second of the autopilot */
    float reverse;        /**< Share of the forward speed it reaches backward, 1 by default */
    float accel;          /**< Units per second squared, 1 by default */
    float turn_response;  /**< Rate per second the turn follows its control at, 1 by default */
    float steerage;       /**< Forward speed from which it turns in full, 0 to turn at rest too */
});

/** Cruises a Vessel along a closed route with a stop.
 *
 * Its pivot follows the closed Path3D of path from above, at the height of the path, in the space
 * of its parent. It speeds up to the cruise of its drive, brakes to rest exactly on waypoint stop,
 * waits and leaves again, its heading turning toward the tangent through a critically damped
 * spring. Let go by a pilot, it steers back onto the route. While path has no valid closed Path3D
 * the vessel stays as it is.
 */
ECS_STRUCT(VesselRoute, {
    ecs_entity_t path;    /**< Entity with the closed Path3D to cruise, its waypoints the anchors */
    int32_t stop;         /**< Waypoint of the route it halts at, 0 by default */
    float wait;           /**< Seconds at the stop before it leaves, 0 by default */
    float yaw_response;   /**< Rate of the heading spring on the route, 2.5 per second */
    float lookahead;      /**< How far ahead along the route it aims to rejoin it, 10 by default */
});

/** Holds a Vessel on its VesselRoute, as rails do: it tilts with the slope of the path, and a
 * pilot only moves it forward and back along it.
 */
extern ECS_TAG_DECLARE(VesselRouteBound);

/** Rocks a Vessel, as waves, rails or turbulence do, and leans it in turns. All 0 by default. */
ECS_STRUCT(VesselSway, {
    float pitch;          /**< Radians it pitches */
    float roll;           /**< Radians it rolls */
    float heave;          /**< Units it rises and falls */
    float stopped;        /**< Share of that at the stop of its route */
    float lean;           /**< Lean per turn rate times speed, into the turn, negative out of it */
    float max_lean;       /**< Greatest lean in radians */
});

/** The hull of a Vessel: the Path2D of outline in local x and z, from bottom up to top.
 *
 * Steered, the vessel does not come down with it on ground or structures: a turn into them goes
 * straight on, running into them stops it with a bump, coming down on them stops the descent, and
 * a hull already on them only moves where no more of it is. Below level, such as the surface of
 * the water, only the outline moved inset toward the middle meets them.
 *
 * Water outside does not reach a body the hull holds, on entities that are no Vessel too, such
 * as a dry basin.
 */
ECS_STRUCT(VesselHull, {
    ecs_entity_t outline; /**< Entity with the Path2D of the hull, 0 for no collision */
    float bottom;         /**< Local height of its bottom */
    float top;            /**< Local height of its top */
    float inset;          /**< How far the hull narrows toward its middle below level */
    float level;          /**< Height in the parent space below which it narrows */
});

/** The seat of a Vessel, where a first person controller steers it.
 *
 * The Use action of actions with a first person controller within reach of place makes that
 * controller its pilot: the controller stays there, reads only Look and the turn actions, and the
 * other actions move the VesselControls. Use again lets go.
 */
ECS_STRUCT(VesselSeat, {
    vec3 place;           /**< Local point the pilot's feet stand on */
    float reach;          /**< Distance from the place within which Use takes the seat, 1.4 */
    vec3 move_rate;       /**< Per second an action moves VesselControls.move, 1 by default */
    vec3 move_return;     /**< Per second it returns to 0 by itself, 1 by default, 0 to stay */
    vec3 turn_rate;       /**< Per second an action moves VesselControls.turn, 1 by default */
    vec3 turn_return;     /**< Per second it returns to 0 by itself, 1 by default, 0 to stay */
    ecs_entity_t actions; /**< Scope of the actions, default box.controllers.vessel */
});

/** A control of a Vessel */
ECS_ENUM(VesselAxis, {
    VesselMoveX, /**< VesselControls.move.x, left */
    VesselMoveY, /**< VesselControls.move.y, up */
    VesselMoveZ, /**< VesselControls.move.z, forward */
    VesselTurnX, /**< VesselControls.turn.x, nose down */
    VesselTurnY, /**< VesselControls.turn.y, nose left */
    VesselTurnZ  /**< VesselControls.turn.z, roll right */
});

/** Turns a part of a Vessel, any entity below it, with one of its controls: a wheel, a stick, a
 * flap. Writes the angles of its Rotation that angle has, and leaves the others. Implies Rotation
 * and DynamicTransform.
 */
ECS_STRUCT(VesselLinkage, {
    VesselAxis axis;      /**< The control */
    vec3 angle;           /**< Rotation in radians at a control of 1 */
});

/** The state of a Vessel, written by its system every frame; set mode or distance to seek. The
 * members of a component the vessel does not have stay at rest. */
ECS_STRUCT(VesselStatus, {
    VesselMode mode;      /**< What moves the vessel */
    float distance;       /**< Distance along the route of the autopilot */
    float speed;          /**< Forward speed in units per second, negative backward */
    float slide;          /**< Speed to its left in units per second */
    float climb;          /**< Speed straight up in units per second, without the forward speed */
    float heading;        /**< Heading in radians, 0 along +Z, positive toward +X */
    vec2 tilt;            /**< Nose up and roll it is steered to in radians, without the sway */
    vec3 spin;            /**< Turn rates about the local axes in radians per second */
    float wait;           /**< Seconds left at the stop, 0 when not stopped */
    float to_stop;        /**< Distance along the route to the stop */
    float lean;           /**< Lean from turning in radians */
    float sway;           /**< Share of the VesselSway it feels, low at the stop */
    float pitch;          /**< Pitch in radians, nose up positive, sway included */
    float roll;           /**< Roll in radians, lean and sway included */
    float heave;          /**< Heave in units */
    float x;              /**< X of the pivot in the parent space */
    float y;              /**< Height of the frame in the parent space, without the heave */
    float z;              /**< Z of the pivot in the parent space */
    vec3 offset;          /**< Place off the route after rejoining it, easing to zero */
    float time;           /**< Seconds the sway has run */
    float backoff;        /**< Seconds the autopilot backs away from a bump */
    int32_t bumps;        /**< Collisions that stopped the vessel so far */
    ecs_entity_t pilot;   /**< First person controller at the seat, 0 for none */
    ecs_entity_t pilot_actions; /**< The pilot's own action scope, given back when it lets go */
    ecs_entity_t leaving; /**< Pilot that let go, given its own actions back once Use is up */
    bool placed;          /**< The vessel was put at its stop, or without a route took its place
                           *   from its Position; false to do so again */
});

/** Register the box.controllers module and the default controller actions.
 *
 * Both box.controllers.camera and box.controllers.first_person bind Forward/Back/Left/Right to
 * WASD, Up/Down to E/Q, Fast to either Shift, Look to MouseRight, TurnLeft/Right/Up/Down to the
 * arrows, Capture to MouseLeft and Release to Escape.
 *
 * The first person scope adds Jump (Space), Crouch (CtrlLeft), Fly (F) and Use (E), and Automatic,
 * Boost, Grab, Throw, YawLeft and YawRight without a key. Under
 * box.controllers.vessel: Use (F), MoveForward, MoveBack (W, S), YawLeft, YawRight (A, D), MoveUp,
 * MoveDown (E, Q), MoveLeft, MoveRight (Z, C), PitchUp, PitchDown (K, I), RollLeft, RollRight (J,
 * L), Stop (X), Centre (Space), Look and the turn actions. The actions of a scope stay disabled
 * while no controller uses them, so they only bind in worlds that do.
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
