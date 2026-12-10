/**
 * @file controllers/first_person.c
 * @brief The OnUpdate system that walks, runs, jumps, climbs, crouches and flies a first person
 * controller.
 */

#include "controllers.h"
#include "../render/render.h"
#include <math.h>
#include <float.h>

/** Walking units per second of a constructed controller */
#define BOX_FIRST_PERSON_SPEED (4.0f)

/** Steepest surface a climb jumps off of a constructed controller, radians from level */
#define BOX_FIRST_PERSON_CLIMB_SLOPE (1.4f)

/** Units per second while crouching of a constructed controller */
#define BOX_FIRST_PERSON_CROUCH_SPEED (2.0f)

/** Units per second in free flight of a constructed controller */
#define BOX_FIRST_PERSON_FLY_SPEED (10.0f)

/** Flight speed multiplier while Fast is held of a constructed controller */
#define BOX_FIRST_PERSON_BOOST (4.0f)

/** Upward speed of a jump of a constructed controller */
#define BOX_FIRST_PERSON_JUMP (5.0f)

/** Downward acceleration of a constructed controller */
#define BOX_FIRST_PERSON_GRAVITY (18.0f)

/** Height of the eye above the feet of a constructed controller */
#define BOX_FIRST_PERSON_EYE (1.7f)

/** Height of the eye while crouching of a constructed controller */
#define BOX_FIRST_PERSON_CROUCH_EYE (0.9f)

/** Radians per point of cursor movement of a constructed controller */
#define BOX_FIRST_PERSON_SENSITIVITY (0.003f)

/** Radians per second of the turn actions of a constructed controller */
#define BOX_FIRST_PERSON_TURN_SPEED (1.5f)

/** Rate the turn follows a held turn action of a constructed controller */
#define BOX_FIRST_PERSON_TURN_ACCELERATION (5.0f)

/** Rate the turn follows a stop of a constructed controller */
#define BOX_FIRST_PERSON_TURN_DECELERATION (15.0f)

/** Radius of the body of a constructed controller */
#define BOX_FIRST_PERSON_RADIUS (0.3f)

/** Height of the ledges the feet step onto of a constructed controller */
#define BOX_FIRST_PERSON_STEP (0.3f)

/** Height of the top of the body above the eye */
#define BOX_FIRST_PERSON_HEAD (0.15f)

/** Distance above the ground within which falling feet snap onto it */
#define BOX_FIRST_PERSON_SNAP (0.001f)

/** Default units per second a controller climbs a Climbable shape */
#define BOX_FIRST_PERSON_LADDER_SPEED (2.0f)

/** Default walking speed multiplier in water */
#define BOX_FIRST_PERSON_SWIM_SPEED (0.45f)

/** Default upward speed of a jump in water */
#define BOX_FIRST_PERSON_SWIM_JUMP (3.5f)

/** Default depth of the feet below the surface of the water */
#define BOX_FIRST_PERSON_SWIM_DEPTH (1.3f)

/** Default height of the ledges a swimmer climbs out onto */
#define BOX_FIRST_PERSON_SWIM_STEP (3.2f)

/** Rate per second the eye follows the feet after a step onto a ledge or down off one */
#define BOX_FIRST_PERSON_EYE_EASE (10.0f)

/** Drop per unit walked of the steepest walkable slope, with a margin: the rest is a step */
#define BOX_FIRST_PERSON_SLOPE (1.05f)

/** Smallest step the eye eases after; ground the feet settle onto moves it with them */
#define BOX_FIRST_PERSON_STEP_MIN (0.01f)

/** Distance below the top of a Climbable shape from which Forward steps off it */
#define BOX_FIRST_PERSON_CLIMB_TOP (0.2f)

const box_controller_action_t box_first_person_actions[BoxFirstPersonActionCount] = {
    [BoxFirstPersonForward] = { "Forward", "Walk forward", KeyW, KeyNone },
    [BoxFirstPersonBack] = { "Back", "Walk back", KeyS, KeyNone },
    [BoxFirstPersonLeft] = { "Left", "Walk left", KeyA, KeyNone },
    [BoxFirstPersonRight] = { "Right", "Walk right", KeyD, KeyNone },
    [BoxFirstPersonUp] = { "Up", "Move up in free flight", KeyE, KeyNone },
    [BoxFirstPersonDown] = { "Down", "Move down in free flight", KeyQ, KeyNone },
    [BoxFirstPersonFast] = { "Fast", "Run, or fly faster, while held", KeyShiftLeft,
        KeyShiftRight },
    [BoxFirstPersonLook] = { "Look", "Turn with the cursor while held", KeyMouseRight, KeyNone },
    [BoxFirstPersonJump] = { "Jump", "Jump from the ground", KeySpace, KeyNone },
    [BoxFirstPersonCrouch] = { "Crouch", "Lower the eye and walk slower while held", KeyCtrlLeft,
        KeyNone },
    [BoxFirstPersonFly] = { "Fly", "Toggle free flight", KeyF, KeyNone },
    [BoxFirstPersonTurnLeft] = { "TurnLeft", "Turn left while held", KeyLeft, KeyNone },
    [BoxFirstPersonTurnRight] = { "TurnRight", "Turn right while held", KeyRight, KeyNone },
    [BoxFirstPersonTurnUp] = { "TurnUp", "Look up while held", KeyUp, KeyNone },
    [BoxFirstPersonTurnDown] = { "TurnDown", "Look down while held", KeyDown, KeyNone }
};

/** What the actions of one scope ask a first person controller for this frame */
typedef struct box_first_person_input_t {
    ecs_entity_t scope;                       /**< Scope of the actions, 0 for none */
    bool held[BoxFirstPersonActionCount];     /**< Which actions are down */
    bool pressed[BoxFirstPersonActionCount];  /**< Which actions went down this frame */
    vec2 look;                                /**< Cursor movement of the Look action */
} box_first_person_input_t;

void box_first_person_controller_ctor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    const ecs_entity_t *scope = ti->hooks.ctx;
    FirstPersonController *values = ptr;
    int32_t i;
    for (i = 0; i < count; i ++) {
        values[i] = (FirstPersonController){
            .speed = BOX_FIRST_PERSON_SPEED,
            .crouch_speed = BOX_FIRST_PERSON_CROUCH_SPEED,
            .fly_speed = BOX_FIRST_PERSON_FLY_SPEED,
            .boost = BOX_FIRST_PERSON_BOOST,
            .jump = BOX_FIRST_PERSON_JUMP,
            .climb_slope = BOX_FIRST_PERSON_CLIMB_SLOPE,
            .gravity = BOX_FIRST_PERSON_GRAVITY,
            .eye = BOX_FIRST_PERSON_EYE,
            .crouch_eye = BOX_FIRST_PERSON_CROUCH_EYE,
            .radius = BOX_FIRST_PERSON_RADIUS,
            .step = BOX_FIRST_PERSON_STEP,
            .sensitivity = BOX_FIRST_PERSON_SENSITIVITY,
            .turn_speed = BOX_FIRST_PERSON_TURN_SPEED,
            .turn_acceleration = BOX_FIRST_PERSON_TURN_ACCELERATION,
            .turn_deceleration = BOX_FIRST_PERSON_TURN_DECELERATION,
            .actions = *scope,
            .ladder_speed = BOX_FIRST_PERSON_LADDER_SPEED,
            .swim_speed = BOX_FIRST_PERSON_SWIM_SPEED,
            .swim_jump = BOX_FIRST_PERSON_SWIM_JUMP,
            .swim_depth = BOX_FIRST_PERSON_SWIM_DEPTH,
            .swim_step = BOX_FIRST_PERSON_SWIM_STEP
        };
    }
}

/** Read the state of the first person actions of a controller.
 *
 * @param world The world
 * @param map The default action map
 * @param scope Scope of the actions, 0 for none
 * @param out The input, written
 */
static void box_first_person_read(
    ecs_world_t *world,
    const FirstPersonActionMap *map,
    ecs_entity_t scope,
    box_first_person_input_t *out)
{
    int32_t i;
    ecs_os_zeromem(out);
    out->scope = scope;
    for (i = 0; i < BoxFirstPersonActionCount; i ++) {
        ecs_entity_t action = scope == map->scope
            ? map->actions[i]
            : (scope ? ecs_lookup_child(world, scope, box_first_person_actions[i].name) : 0);
        const ActionState *state = action && ecs_is_alive(world, action)
            ? ecs_get(world, action, ActionState)
            : NULL;
        if (!state) {
            continue;
        }

        out->held[i] = state->down;
        out->pressed[i] = state->pressed;
        if (i == BoxFirstPersonLook) {
            out->look[0] = state->delta[0];
            out->look[1] = state->delta[1];
        }
    }
}

/** Turn a controlled entity with the turn actions and the cursor movement of the Look action.
 *
 * @param fp The controller, its angular velocity is written
 * @param in The input of the frame
 * @param r The rotation, written in place
 * @param dt Seconds the frame took
 * @return Whether the rotation changed
 */
static bool box_first_person_turn(
    FirstPersonController *fp,
    const box_first_person_input_t *in,
    Rotation *r,
    float dt)
{
    const bool *held = in->held;
    box_controller_turn_t turn = {
        .speed = fp->turn_speed,
        .acceleration = fp->turn_acceleration,
        .deceleration = fp->turn_deceleration,
        .sensitivity = fp->sensitivity,
        .yaw_scale = 1.0f,
        .invert_y = fp->invert_y,
        .yaw = (float)(held[BoxFirstPersonTurnLeft] - held[BoxFirstPersonTurnRight]),
        .pitch = (float)(held[BoxFirstPersonTurnUp] - held[BoxFirstPersonTurnDown]),
        .look = held[BoxFirstPersonLook],
        .delta = { in->look[0], in->look[1] }
    };

    return box_controller_turn(&turn, fp->angular_velocity, r, dt);
}

/** Speed the controller walks or flies at this frame.
 *
 * @param fp The controller
 * @param in The input of the frame
 * @return Units per second
 */
static float box_first_person_speed(
    const FirstPersonController *fp,
    const box_first_person_input_t *in)
{
    float result = fp->speed;
    if (fp->flying) {
        result = fp->fly_speed;
        if (in->held[BoxFirstPersonFast]) {
            result *= fp->boost;
        }
    } else if (fp->crouched) {
        result = fp->crouch_speed;
    } else if (in->held[BoxFirstPersonFast] && fp->run_speed > 0) {
        result = fp->run_speed;
    }

    if (!fp->flying && fp->swimming) {
        result *= fp->swim_speed;
    }

    return result;
}

/** Move the velocity of a controller towards what the movement actions ask for.
 *
 * Walking eases the XZ velocity only, its Y velocity belongs to the jump and the gravity.
 * Flight eases all three, with Up and Down along the Y axis.
 *
 * Climbing turns Forward and Back into a velocity up the shape climbed, which tilts with a mover
 * that carries it, and only lets Forward walk on at the top, to step off, rising no higher.
 *
 * @param fp The controller, its velocity is written
 * @param in The input of the frame
 * @param yaw The yaw of the entity
 * @param top The feet are at the top of the Climbable shape being climbed
 * @param axis Unit axis the climb goes up along
 * @param below Distance of the feet below the top of the shape along axis
 * @param dt Seconds the frame took
 */
static void box_first_person_accelerate(
    FirstPersonController *fp,
    const box_first_person_input_t *in,
    float yaw,
    bool top,
    const vec3 axis,
    float below,
    float dt)
{
    const bool *held = in->held;
    float forward = (float)(held[BoxFirstPersonForward] - held[BoxFirstPersonBack]);
    float right = (float)(held[BoxFirstPersonRight] - held[BoxFirstPersonLeft]);
    float climb = 0;
    if (fp->climbing) {
        climb = forward * fp->ladder_speed;
        forward = top && forward > 0 ? forward : 0;
        climb = forward > 0 ? fminf(climb, below > BOX_FIRST_PERSON_SNAP ? below / dt : 0) : climb;
        fp->velocity[1] = climb * axis[1];
    }

    float up = fp->flying ? (float)(held[BoxFirstPersonUp] - held[BoxFirstPersonDown]) : 0;
    float s = sinf(yaw), c = cosf(yaw);
    vec3 dir = { right * c - forward * s, up, -forward * c - right * s };
    float len = sqrtf(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
    float speed = box_first_person_speed(fp, in);
    float alpha = fp->acceleration > 0 ? 1.0f - expf(-fp->acceleration * dt) : 1.0f;
    int32_t i;
    for (i = 0; i < 3; i ++) {
        float target = (len > 0 ? dir[i] * speed / len : 0) + climb * axis[i];
        if (i != 1 || fp->flying) {
            fp->velocity[i] += (target - fp->velocity[i]) * alpha;
        }
    }
}

/** Apply the flight toggle, the jump, the climb and the gravity of a frame.
 *
 * A climb jumps off the steep surface the body touched in the last frame, only once the body
 * stopped rising, so pressing Jump over and over climbs in whole jumps.
 *
 * @param fp The controller, its velocity and state are written
 * @param in The input of the frame
 * @param dt Seconds the frame took
 */
static void box_first_person_state(
    FirstPersonController *fp,
    const box_first_person_input_t *in,
    float dt)
{
    if (in->pressed[BoxFirstPersonFly]) {
        fp->flying = !fp->flying;
        fp->velocity[1] = 0;
    }

    if (fp->flying) {
        fp->grounded = false;
    }

    bool free = !fp->flying && !fp->climbing;
    if (free && (fp->grounded || fp->swimming) && in->pressed[BoxFirstPersonJump]) {
        fp->velocity[1] = fp->swimming ? fp->swim_jump : fp->jump;
        fp->grounded = false;
    } else if (free && fp->climbable && fp->climbed < fp->climb && fp->velocity[1] <= 0 &&
        in->pressed[BoxFirstPersonJump])
    {
        fp->velocity[1] = fp->jump;
        fp->climbed ++;
    }

    if (free && !fp->grounded) {
        fp->velocity[1] -= fp->gravity * dt;
    }
}

/** Get the body of a controller for an eye height.
 *
 * @param world The world
 * @param e The controlled entity
 * @param fp The controller
 * @param height Height of the eye above the feet
 * @param body The body, written
 */
static void box_first_person_body(
    ecs_world_t *world,
    ecs_entity_t e,
    const FirstPersonController *fp,
    float height,
    box_controller_body_t *body)
{
    bool walking = fp->grounded && !fp->flying && !fp->climbing;
    bool swimming = fp->swimming && !fp->flying && !fp->climbing;
    float step = fp->step;
    *body = (box_controller_body_t){
        .entity = e,
        .scene = box_render_scene_of(world, e),
        .radius = fp->radius,
        .height = height + BOX_FIRST_PERSON_HEAD,
        .step = walking ? step : (swimming ? fp->swim_step : 0),
        .probe = walking && fp->velocity[1] <= 0 ? step : 0,
        .upright = !fp->flying
    };
}

/** Crouch while Crouch is held, and stay down while there is no room to stand up.
 *
 * @param world The world
 * @param e The controlled entity
 * @param fp The controller, its crouched flag is written
 * @param in The input of the frame
 * @param p The position of the eye
 */
static void box_first_person_crouch(
    ecs_world_t *world,
    ecs_entity_t e,
    FirstPersonController *fp,
    const box_first_person_input_t *in,
    const Position *p)
{
    bool crouch = !fp->flying && in->held[BoxFirstPersonCrouch];
    float eye = fp->eye;
    if (fp->crouched && !crouch && fp->height > 0 && fp->height < eye) {
        box_controller_body_t body;
        Position feet = { p->x, p->y - fp->height, p->z };
        box_first_person_body(world, e, fp, eye, &body);
        crouch = !box_controller_fits(world, &body, &feet);
    }

    fp->crouched = crouch;
}

/** Test whether a body in the water can climb out up the wall in front of it.
 *
 * The feet are no higher than swim_step above where they float, and a shape stands within
 * BOX_CONTROLLER_REACH in front of the body, step below the feet, as the quay in front of a
 * swimmer. The climb so carries the feet over the edge before the body walks on.
 *
 * The caller starts the climb only from swimming: ground also stands there in front of a
 * walker on it, and water may lie under the ground, as the sea under an island.
 *
 * @param world The world
 * @param fp The controller
 * @param body The body
 * @param feet The bottom of the capsule
 * @param yaw The yaw of the entity
 * @return true when Forward climbs the wall in front
 */
static bool box_first_person_climb_out(
    ecs_world_t *world,
    const FirstPersonController *fp,
    const box_controller_body_t *body,
    const Position *feet,
    float yaw)
{
    float reach = fp->eye + fp->swim_depth;
    float below = fp->swim_step - fp->swim_depth;
    float level = 0;
    Position ahead = {
        feet->x - sinf(yaw) * BOX_CONTROLLER_REACH,
        feet->y - fp->step,
        feet->z - cosf(yaw) * BOX_CONTROLLER_REACH
    };
    bool result = fp->swim_depth > 0 && below > 0 &&
        box_controller_water(world, body, feet, reach, below, &level);

    return result && !box_controller_fits(world, body, &ahead);
}

/** Take hold of a Climbable shape while Forward or Back is held and the body touches one.
 *
 * At its top only Back takes hold, as on the floor beside the ladder of a hatch or stepping
 * down off its frame, and a body that climbs up holds on until it stands there. A body that
 * holds a shape rides its mover.
 *
 * Swimming, Forward also climbs the wall in front of the body, to climb out, and the climb goes
 * on while the body climbs.
 *
 * @param world The world
 * @param e The controlled entity
 * @param fp The controller, its climbing flag and carrier are written
 * @param in The input of the frame
 * @param p The position of the eye
 * @param yaw The yaw of the entity
 * @param up Receives the unit axis the climb goes up along
 * @param below Receives the distance of the feet below the top of the shape along up
 * @return true when the feet are at the top of the shape being climbed, or climb out
 */
static bool box_first_person_climb(
    ecs_world_t *world,
    ecs_entity_t e,
    FirstPersonController *fp,
    const box_first_person_input_t *in,
    const Position *p,
    float yaw,
    vec3 up,
    float *below)
{
    bool held = in->held[BoxFirstPersonForward] || in->held[BoxFirstPersonBack];
    float height = fp->height > 0 ? fp->height : fp->eye;
    Position feet = { p->x, p->y - height, p->z };
    box_controller_body_t body;
    box_controller_ladder_t ladder;
    bool result = false;
    bool climbed = fp->climbing;
    glm_vec3_copy((vec3){ 0, 1, 0 }, up);
    *below = FLT_MAX;
    if (fp->climbing && fp->velocity[1] > 0) {
        fp->velocity[1] = 0;
    }

    fp->climbing = false;
    if (fp->flying || !held || fp->ladder_speed <= 0) {
        goto done;
    }

    box_first_person_body(world, e, fp, height, &body);
    if (box_controller_ladder(world, &body, &feet, climbed, &ladder)) {
        result = ladder.below <= BOX_FIRST_PERSON_CLIMB_TOP;
        fp->climbing = !result || in->held[BoxFirstPersonBack] || (climbed && !fp->grounded);
        fp->grounded = fp->grounded && !fp->climbing;
        glm_vec3_copy(ladder.up, up);
        *below = ladder.below;
        if (fp->climbing) {
            box_controller_board(world, ladder.shape, &fp->carrier, fp->carrier_pose);
        }
    } else if (in->held[BoxFirstPersonForward] && (fp->swimming || climbed) &&
        box_first_person_climb_out(world, fp, &body, &feet, yaw))
    {
        fp->climbing = true;
        fp->grounded = false;
        result = true;
    }

done:
    return result;
}

/** Float the feet of a controller in water: no deeper than swim_depth below the surface.
 *
 * @param world The world
 * @param fp The controller, its swimming flag and velocity are written
 * @param body The body
 * @param feet The feet after the move, written in place
 */
static void box_first_person_swim(
    ecs_world_t *world,
    FirstPersonController *fp,
    const box_controller_body_t *body,
    Position *feet)
{
    float reach = fp->eye + fp->swim_depth;
    float level = 0;
    float floor = 0;
    bool water = !fp->flying && fp->swim_depth > 0 &&
        box_controller_water(world, body, feet, reach, 0, &level);
    floor = level - fp->swim_depth;
    fp->swimming = water && feet->y < floor + BOX_FIRST_PERSON_SNAP && !fp->grounded;
    if (water && feet->y < floor) {
        feet->y = floor;
        fp->velocity[1] = fp->velocity[1] < 0 ? 0 : fp->velocity[1];
        fp->swimming = true;
        fp->grounded = false;
    }
}

/** Get how far the eye is off its height above the feet after a frame, easing it after a step.
 *
 * A step onto a ledge, or a drop off one, moves the feet at once; the eye keeps its height and
 * follows them at BOX_FIRST_PERSON_EYE_EASE, at most step below or above where it belongs.
 * What the probe lowers the feet down a walkable slope moves the eye with them.
 *
 * Above the top of the body the eye stays only while the body, so tall, fits where it stands.
 *
 * @param world The world
 * @param e The controlled entity
 * @param fp The controller
 * @param walked The feet stood on the ground before and after the frame
 * @param hit What the move of the frame ran into
 * @param run Distance the feet went along the ground
 * @param feet The feet after the frame
 * @param height Height of the eye above the feet it eases to
 * @param dt Seconds the frame took
 * @return The eye below (negative) or above its height
 */
static float box_first_person_ease(
    ecs_world_t *world,
    ecs_entity_t e,
    const FirstPersonController *fp,
    bool walked,
    const box_controller_hit_t *hit,
    float run,
    const Position *feet,
    float height,
    float dt)
{
    float drop = fmaxf(hit->dropped - run * BOX_FIRST_PERSON_SLOPE, 0);
    float stepped = walked ? hit->stepped - drop : 0;
    box_controller_body_t tall;
    stepped = fabsf(stepped) < BOX_FIRST_PERSON_STEP_MIN ? 0 : stepped;
    float lag = (fp->eye_lag - stepped) * expf(-BOX_FIRST_PERSON_EYE_EASE * dt);
    lag = fabsf(lag) < BOX_FIRST_PERSON_SNAP ? 0 : glm_clamp(lag, -fp->step, fp->step);
    if (lag > BOX_FIRST_PERSON_HEAD) {
        box_first_person_body(world, e, fp, height + lag, &tall);
        lag = box_controller_fits(world, &tall, feet) ? lag : BOX_FIRST_PERSON_HEAD;
    }

    return lag;
}

/** Move the feet of a controller over the frame and put its eye above them.
 *
 * The ground plane only holds the feet when no shape is below them. The body rides the mover
 * of the shape it stands on, even on an edge over a hole, as at an open hatch of a ship.
 * Standing on the ground, a ladder or in water gives the climbs back.
 *
 * At the top of a Climbable shape the body steps onto the floor ahead, or settles onto one just
 * below, as a walking one does, its eye easing after the feet, instead of dropping onto it.
 *
 * @param world The world
 * @param e The controlled entity
 * @param fp The controller, its velocity, height, grounded and climb state are written
 * @param rest The rest of the body, written
 * @param p The position of the eye, written in place
 * @param top The feet are at the top of the Climbable shape being climbed
 * @param dt Seconds the frame took
 * @return Whether the position changed
 */
static bool box_first_person_step(
    ecs_world_t *world,
    ecs_entity_t e,
    FirstPersonController *fp,
    ControllerRest *rest,
    Position *p,
    bool top,
    float dt)
{
    float eye = fp->eye;
    float height = fp->crouched ? fp->crouch_eye : eye;
    float previous = fp->height > 0 ? fp->height : height;
    bool off = fp->climbing && top;
    bool stood = (fp->grounded && !fp->climbing) || off;
    Position feet = { p->x, p->y - previous, p->z };
    Position start = feet;
    Position eye_pos = { 0 };
    box_controller_body_t body;
    box_controller_hit_t hit;
    bool landed = false;
    bool result = false;
    box_first_person_body(world, e, fp, height, &body);
    body.step = off ? fp->step : body.step;
    body.probe = off && fp->velocity[1] <= 0 ? fp->step : body.probe;
    box_controller_move_rest(world, rest, &body, &feet, fp->velocity, dt, &hit);
    landed = !hit.grounded && (feet.y < fp->ground ||
        (feet.y <= fp->ground + BOX_FIRST_PERSON_SNAP && fp->velocity[1] <= 0));
    landed = landed && !box_controller_ground_below_rest(world, rest, &body, &feet);
    if (landed) {
        feet.y = fp->ground;
        fp->velocity[1] = fp->velocity[1] < 0 ? 0 : fp->velocity[1];
    }

    fp->grounded = (landed || hit.grounded) && !fp->flying;
    box_first_person_swim(world, fp, &body, &feet);
    if (fp->grounded) {
        box_controller_board(world, hit.ground, &fp->carrier, fp->carrier_pose);
    } else if (fp->swimming || fp->flying) {
        box_controller_board(world, 0, &fp->carrier, fp->carrier_pose);
    }

    bool held = fp->grounded || fp->flying || fp->climbing || fp->swimming;
    fp->climbable = !held && hit.steep && hit.wall[1] >= cosf(fp->climb_slope);
    fp->climbed = held ? 0 : fp->climbed;
    float run = sqrtf((feet.x - start.x) * (feet.x - start.x) +
        (feet.z - start.z) * (feet.z - start.z));
    fp->eye_lag = box_first_person_ease(world, e, fp, stood && fp->grounded, &hit, run, &feet,
        height, dt);
    fp->height = height + fp->eye_lag;
    eye_pos.x = feet.x;
    eye_pos.y = feet.y + fp->height;
    eye_pos.z = feet.z;
    result = eye_pos.x != p->x || eye_pos.y != p->y || eye_pos.z != p->z;
    *p = eye_pos;

    return result;
}

/** Turn the walking velocity of a controller about the vertical axis with its carrier, so it
 * keeps its way in the frame of the carrier.
 *
 * @param fp The controller, its velocity is written
 * @param yaw Radians the carrier turned the entity
 */
static void box_first_person_turn_velocity(
    FirstPersonController *fp,
    float yaw)
{
    float s = sinf(yaw), c = cosf(yaw);
    float x = fp->velocity[0], z = fp->velocity[2];
    fp->velocity[0] = x * c + z * s;
    fp->velocity[2] = z * c - x * s;
}

void BoxFirstPersonActionsActivate(
    ecs_iter_t *it)
{
    ecs_world_t *world = it->world;
    FirstPersonActionMap *map = ecs_singleton_get_mut(world, FirstPersonActionMap);
    bool used = false;
    int32_t i;
    while (ecs_iter_next(it)) {
        const FirstPersonController *fp = ecs_field(it, FirstPersonController, 0);
        for (i = 0; i < it->count; i ++) {
            used = used || fp[i].actions == map->scope;
        }
    }

    if (used != map->active) {
        box_controller_actions_enable(world, map->actions, map->alts, BoxFirstPersonActionCount,
            used);
    }

    map->active = used;
}

void BoxFirstPersonControllerUpdate(
    ecs_iter_t *it)
{
    FirstPersonController *fp = ecs_field(it, FirstPersonController, 0);
    Position *p = ecs_field(it, Position, 1);
    Rotation *r = ecs_field(it, Rotation, 2);
    ControllerRest *rest = ecs_field(it, ControllerRest, 3);
    const FirstPersonActionMap *map = ecs_singleton_get(it->world, FirstPersonActionMap);
    box_first_person_input_t in = { 0 };
    float dt = fminf(it->delta_time, BOX_CONTROLLER_DT_MAX);
    bool read = false;
    int32_t i;
    for (i = 0; dt > 0 && i < it->count; i ++) {
        ecs_entity_t e = it->entities[i];
        if (!read || in.scope != fp[i].actions) {
            box_first_person_read(it->world, map, fp[i].actions, &in);
            read = true;
        }

        if (box_first_person_turn(&fp[i], &in, &r[i], dt)) {
            ecs_modified(it->world, e, Rotation);
        }

        vec3 up;
        float below = 0;
        bool top = box_first_person_climb(it->world, e, &fp[i], &in, &p[i], r[i].y, up, &below);
        box_first_person_state(&fp[i], &in, dt);
        box_first_person_crouch(it->world, e, &fp[i], &in, &p[i]);
        box_first_person_accelerate(&fp[i], &in, r[i].y, top, up, below, dt);
        if (box_first_person_step(it->world, e, &fp[i], &rest[i], &p[i], top, dt)) {
            ecs_modified(it->world, e, Position);
        }

        float yaw = r[i].y;
        if (box_controller_ride(it->world, &fp[i].carrier, fp[i].carrier_pose, &p[i], &r[i])) {
            box_first_person_turn_velocity(&fp[i], r[i].y - yaw);
            ecs_modified(it->world, e, Position);
            ecs_modified(it->world, e, Rotation);
        }
    }
}
