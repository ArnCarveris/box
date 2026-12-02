/**
 * @file controllers/first_person.c
 * @brief The OnUpdate system that walks, runs, jumps, climbs, crouches and flies a first person
 * controller.
 */

#include "controllers.h"
#include "../render/render.h"
#include <math.h>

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
            .actions = *scope
        };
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
    const box_controller_input_t *in,
    Rotation *r,
    float dt)
{
    box_controller_turn_t turn = {
        .speed = fp->turn_speed,
        .acceleration = fp->turn_acceleration,
        .deceleration = fp->turn_deceleration,
        .sensitivity = fp->sensitivity,
        .yaw_scale = 1.0f,
        .invert_y = fp->invert_y
    };

    return box_controller_turn(&turn, in, fp->angular_velocity, r, dt);
}

/** Speed the controller walks or flies at this frame.
 *
 * @param fp The controller
 * @param in The input of the frame
 * @return Units per second
 */
static float box_first_person_speed(
    const FirstPersonController *fp,
    const box_controller_input_t *in)
{
    float result = fp->speed;
    if (fp->flying) {
        result = fp->fly_speed;
        if (in->held[BoxControllerFast]) {
            result *= fp->boost;
        }
    } else if (fp->crouched) {
        result = fp->crouch_speed;
    } else if (in->held[BoxControllerFast] && fp->run_speed > 0) {
        result = fp->run_speed;
    }

    return result;
}

/** Move the velocity of a controller towards what the movement actions ask for.
 *
 * Walking eases the XZ velocity only, its Y velocity belongs to the jump and the gravity.
 * Flight eases all three, with Up and Down along the Y axis.
 *
 * @param fp The controller, its velocity is written
 * @param in The input of the frame
 * @param yaw The yaw of the entity
 * @param dt Seconds the frame took
 */
static void box_first_person_accelerate(
    FirstPersonController *fp,
    const box_controller_input_t *in,
    float yaw,
    float dt)
{
    const bool *held = in->held;
    float forward = (float)(held[BoxControllerForward] - held[BoxControllerBack]);
    float right = (float)(held[BoxControllerRight] - held[BoxControllerLeft]);
    float up = fp->flying ? (float)(held[BoxControllerUp] - held[BoxControllerDown]) : 0;
    float s = sinf(yaw), c = cosf(yaw);
    vec3 dir = { right * c - forward * s, up, -forward * c - right * s };
    float len = sqrtf(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
    float speed = box_first_person_speed(fp, in);
    float alpha = fp->acceleration > 0 ? 1.0f - expf(-fp->acceleration * dt) : 1.0f;
    int32_t i;
    for (i = 0; i < 3; i ++) {
        float target = len > 0 ? dir[i] * speed / len : 0;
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
    const box_controller_input_t *in,
    float dt)
{
    if (in->pressed[BoxControllerFly]) {
        fp->flying = !fp->flying;
        fp->velocity[1] = 0;
    }

    if (fp->flying) {
        fp->grounded = false;
    }

    if (!fp->flying && fp->grounded && in->pressed[BoxControllerJump]) {
        fp->velocity[1] = fp->jump;
        fp->grounded = false;
    } else if (!fp->flying && !fp->grounded && fp->climbable && fp->climbed < fp->climb &&
        fp->velocity[1] <= 0 && in->pressed[BoxControllerJump])
    {
        fp->velocity[1] = fp->jump;
        fp->climbed ++;
    }

    if (!fp->flying && !fp->grounded) {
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
    bool walking = fp->grounded && !fp->flying;
    float step = fp->step;
    *body = (box_controller_body_t){
        .entity = e,
        .scene = box_view_scene_of(world, e),
        .radius = fp->radius,
        .height = height + BOX_FIRST_PERSON_HEAD,
        .step = walking ? step : 0,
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
    const box_controller_input_t *in,
    const Position *p)
{
    bool crouch = !fp->flying && in->held[BoxControllerCrouch];
    float eye = fp->eye;
    if (fp->crouched && !crouch && fp->height > 0 && fp->height < eye) {
        box_controller_body_t body;
        Position feet = { p->x, p->y - fp->height, p->z };
        box_first_person_body(world, e, fp, eye, &body);
        crouch = !box_controller_fits(world, &body, &feet);
    }

    fp->crouched = crouch;
}

/** Move the feet of a controller over the frame and put its eye above them.
 *
 * The ground plane only holds the feet when no shape is below them. Standing on the ground
 * gives the climbs back.
 *
 * @param world The world
 * @param e The controlled entity
 * @param fp The controller, its velocity, height, grounded and climb state are written
 * @param rest The rest of the body, written
 * @param p The position of the eye, written in place
 * @param dt Seconds the frame took
 * @return Whether the position changed
 */
static bool box_first_person_step(
    ecs_world_t *world,
    ecs_entity_t e,
    FirstPersonController *fp,
    ControllerRest *rest,
    Position *p,
    float dt)
{
    float eye = fp->eye;
    float height = fp->crouched ? fp->crouch_eye : eye;
    float previous = fp->height > 0 ? fp->height : height;
    Position feet = { p->x, p->y - previous, p->z };
    Position eye_pos = { 0 };
    box_controller_body_t body;
    box_controller_hit_t hit;
    bool landed = false;
    bool result = false;
    box_first_person_body(world, e, fp, height, &body);
    box_controller_move_rest(world, rest, &body, &feet, fp->velocity, dt, &hit);
    landed = !hit.grounded && (feet.y < fp->ground ||
        (feet.y <= fp->ground + BOX_FIRST_PERSON_SNAP && fp->velocity[1] <= 0));
    landed = landed && !box_controller_ground_below_rest(world, rest, &body, &feet);
    if (landed) {
        feet.y = fp->ground;
        fp->velocity[1] = fp->velocity[1] < 0 ? 0 : fp->velocity[1];
    }

    fp->grounded = (landed || hit.grounded) && !fp->flying;
    fp->climbable = !fp->grounded && !fp->flying && hit.steep &&
        hit.wall[1] >= cosf(fp->climb_slope);
    fp->climbed = fp->grounded || fp->flying ? 0 : fp->climbed;
    fp->height = height;
    eye_pos.x = feet.x;
    eye_pos.y = feet.y + height;
    eye_pos.z = feet.z;
    result = eye_pos.x != p->x || eye_pos.y != p->y || eye_pos.z != p->z;
    *p = eye_pos;

    return result;
}

void BoxFirstPersonControllerUpdate(
    ecs_iter_t *it)
{
    FirstPersonController *fp = ecs_field(it, FirstPersonController, 0);
    Position *p = ecs_field(it, Position, 1);
    Rotation *r = ecs_field(it, Rotation, 2);
    ControllerRest *rest = ecs_field(it, ControllerRest, 3);
    const ControllerActionMap *maps = ecs_singleton_get(it->world, ControllerActionMap);
    const box_controller_map_t *map = &maps->maps[BoxControllerFirstPerson];
    box_controller_input_t in = { 0 };
    float dt = fminf(it->delta_time, BOX_CONTROLLER_DT_MAX);
    bool read = false;
    int32_t i;
    for (i = 0; dt > 0 && i < it->count; i ++) {
        ecs_entity_t e = it->entities[i];
        if (!read || in.scope != fp[i].actions) {
            box_controller_read(it->world, map, fp[i].actions, &in);
            read = true;
        }

        if (box_first_person_turn(&fp[i], &in, &r[i], dt)) {
            ecs_modified(it->world, e, Rotation);
        }

        box_first_person_state(&fp[i], &in, dt);
        box_first_person_crouch(it->world, e, &fp[i], &in, &p[i]);
        box_first_person_accelerate(&fp[i], &in, r[i].y, dt);
        if (box_first_person_step(it->world, e, &fp[i], &rest[i], &p[i], dt)) {
            ecs_modified(it->world, e, Position);
        }
    }
}
