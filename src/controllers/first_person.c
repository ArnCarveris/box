/**
 * @file controllers/first_person.c
 * @brief The OnUpdate system that walks, runs, jumps, climbs, crouches and flies a first person
 * controller.
 */

#include "controllers.h"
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

/** Lift of a swimmer all under water as a share of its weight */
#define BOX_FIRST_PERSON_SWIM_LIFT (1.12f)

/** Share of its speed the water takes from a swimmer per second, more by one per unit of speed */
#define BOX_FIRST_PERSON_SWIM_DRAG (4.0f)

/** Share of the depth it floats at from which a controller swims, less as it bobs */
#define BOX_FIRST_PERSON_SWIM_HOLD (0.75f)

/** Distance below the depth it floats at within which a swimmer is at the surface */
#define BOX_FIRST_PERSON_SWIM_TOP (0.3f)

/** Rate per second the eye follows the feet after a step onto a ledge or down off one */
#define BOX_FIRST_PERSON_EYE_EASE (10.0f)

/** Drop per unit walked of the steepest walkable slope, with a margin: the rest is a step */
#define BOX_FIRST_PERSON_SLOPE (1.05f)

/** Smallest step the eye eases after; ground the feet settle onto moves it with them */
#define BOX_FIRST_PERSON_STEP_MIN (0.01f)

/** Distance below the top of a Climbable shape from which Forward steps off it */
#define BOX_FIRST_PERSON_CLIMB_TOP (0.2f)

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
            .turn = BOX_CONTROLLER_TURN_DEFAULT,
            .actions = *scope,
            .ladder_speed = BOX_FIRST_PERSON_LADDER_SPEED,
            .swim_speed = BOX_FIRST_PERSON_SWIM_SPEED,
            .swim_jump = BOX_FIRST_PERSON_SWIM_JUMP,
            .swim_depth = BOX_FIRST_PERSON_SWIM_DEPTH,
            .swim_step = BOX_FIRST_PERSON_SWIM_STEP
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
    return box_controller_turn(&fp->turn, 1.0f, in, fp->angular_velocity, r, dt);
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

    if (!fp->flying && fp->swimming) {
        result *= fp->swim_speed;
    }

    return result;
}

/** Test whether a controller swims at the surface, where it can leap and climb out.
 *
 * @param fp The controller
 * @return Whether it does
 */
static bool box_first_person_surfaced(
    const FirstPersonController *fp)
{
    return fp->swimming && fp->depth < fp->swim_depth + BOX_FIRST_PERSON_SWIM_TOP;
}

/** Get how much of a controller is in the water that lifts and slows it.
 *
 * @param fp The controller
 * @return 0 when dry, on its feet, on a ladder or in flight, 1 where it floats, more below
 */
static float box_first_person_wet(
    const FirstPersonController *fp)
{
    bool free = !fp->flying && !fp->climbing && !fp->grounded;

    return free && fp->swim_depth > 0 ? fp->depth / fp->swim_depth : 0;
}

/** Get where a move forward and to the right points. Sideways is level.
 *
 * @param forward How much forward, negative back
 * @param right How much to the right, negative left
 * @param pitch Pitch that forward follows, 0 for level
 * @param yaw Yaw
 * @param out Receives the direction, longer than 1 for a move both ways
 */
static void box_first_person_heading(
    float forward,
    float right,
    float pitch,
    float yaw,
    vec3 out)
{
    float s = sinf(yaw), c = cosf(yaw), level = forward * cosf(pitch);
    glm_vec3_copy((vec3){
        right * c - level * s, forward * sinf(pitch), -level * c - right * s
    }, out);
}

/** Push the velocity of a controller in water toward that of its strokes against the drag. It
 * swims to where it looks, up while Jump is held and down while Crouch is, but not out of the
 * water; without strokes the drag slows it down, also as it falls in.
 *
 * @param fp The controller, its velocity is written
 * @param in The input of the frame
 * @param r The rotation of the view
 * @param dt Seconds the frame took
 */
static void box_first_person_stroke(
    FirstPersonController *fp,
    const box_controller_input_t *in,
    const Rotation *r,
    float dt)
{
    const bool *held = in->held;
    float forward = (float)(held[BoxControllerForward] - held[BoxControllerBack]);
    float right = (float)(held[BoxControllerRight] - held[BoxControllerLeft]);
    vec3 v;
    box_first_person_heading(forward, right, r->x, r->y, v);
    v[1] += (float)(held[BoxControllerJump] - held[BoxControllerCrouch]);
    v[1] = fp->depth > fp->swim_depth ? v[1] : fminf(v[1], 0);
    glm_vec3_scale_as(v, glm_vec3_norm(v) > 0 ? box_first_person_speed(fp, in) : 0, v);
    float rate = BOX_FIRST_PERSON_SWIM_DRAG + glm_vec3_distance(v, fp->velocity);
    float alpha = 1.0f - expf(-rate * fminf(box_first_person_wet(fp), 1) * dt);
    glm_vec3_lerp(fp->velocity, v, alpha, fp->velocity);
}

/** Move the velocity of a controller towards what the movement actions ask for.
 *
 * Walking eases the XZ velocity only, its Y velocity belongs to the jump and the gravity.
 * Flight eases all three, along the view. Water has its own strokes.
 *
 * Climbing turns Forward and Back into a velocity up the shape climbed, which tilts with a mover
 * that carries it, and only lets Forward walk on at the top, to step off, rising no higher.
 *
 * @param fp The controller, its velocity is written
 * @param in The input of the frame
 * @param r The rotation of the view
 * @param top The feet are at the top of the Climbable shape being climbed
 * @param axis Unit axis the climb goes up along
 * @param below Distance of the feet below the top of the shape along axis
 * @param dt Seconds the frame took
 */
static void box_first_person_accelerate(
    FirstPersonController *fp,
    const box_controller_input_t *in,
    const Rotation *r,
    bool top,
    const vec3 axis,
    float below,
    float dt)
{
    if (box_first_person_wet(fp) > 0) {
        box_first_person_stroke(fp, in, r, dt);
        goto done;
    }

    const bool *held = in->held;
    float forward = (float)(held[BoxControllerForward] - held[BoxControllerBack]);
    float right = (float)(held[BoxControllerRight] - held[BoxControllerLeft]);
    float climb = 0;
    if (fp->climbing) {
        climb = forward * fp->ladder_speed;
        forward = top && forward > 0 ? forward : 0;
        climb = forward > 0 ? fminf(climb, below > BOX_FIRST_PERSON_SNAP ? below / dt : 0) : climb;
        fp->velocity[1] = climb * axis[1];
    }

    vec3 dir;
    box_first_person_heading(forward, right, fp->flying ? r->x : 0, r->y, dir);
    float len = glm_vec3_norm(dir);
    float speed = box_first_person_speed(fp, in);
    float alpha = fp->acceleration > 0 ? 1.0f - expf(-fp->acceleration * dt) : 1.0f;
    int32_t i;
    for (i = 0; i < 3; i ++) {
        float target = (len > 0 ? dir[i] * speed / len : 0) + climb * axis[i];
        if (i != 1 || fp->flying) {
            fp->velocity[i] += (target - fp->velocity[i]) * alpha;
        }
    }

done:
    return;
}

/** Apply the jump, the climb, the gravity and the lift of the water of a frame.
 * The lift is the weight of the water its body takes the place of, all of it once under.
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
    if (fp->flying) {
        fp->grounded = false;
    }

    bool free = !fp->flying && !fp->climbing;
    if (free && (fp->grounded || box_first_person_surfaced(fp)) && in->pressed[BoxControllerJump]) {
        fp->velocity[1] = fp->swimming ? fp->swim_jump : fp->jump;
        fp->grounded = false;
    } else if (free && fp->climbable && fp->climbed < fp->climb && fp->velocity[1] <= 0 &&
        in->pressed[BoxControllerJump])
    {
        fp->velocity[1] = fp->jump;
        fp->climbed ++;
    }

    if (free && !fp->grounded) {
        float lift = fminf(box_first_person_wet(fp), BOX_FIRST_PERSON_SWIM_LIFT);
        fp->velocity[1] -= fp->gravity * (1 - lift) * dt;
    }
}

void box_first_person_body(
    ecs_world_t *world,
    ecs_entity_t e,
    const FirstPersonController *fp,
    float height,
    box_controller_body_t *body)
{
    bool walking = fp->grounded && !fp->flying && !fp->climbing;
    bool swimming = fp->swimming && !fp->flying && !fp->climbing;
    bool leaps = swimming && !fp->physics && box_first_person_surfaced(fp);
    float step = leaps ? fp->swim_step : fp->step;
    *body = (box_controller_body_t){
        .entity = e,
        .scene = box_view_scene_of(world, e),
        .radius = fp->radius,
        .height = height + BOX_FIRST_PERSON_HEAD,
        .step = walking || swimming || (fp->physics && !fp->flying) ? step : 0,
        .probe = walking && fp->velocity[1] <= 0 ? step : 0,
        .upright = !fp->flying,
        .physics = fp->physics,
        .afloat = fp->swimming || (fp->flying && fp->depth > 0)
    };
}

/** Crouch while Crouch is held, and stay down while there is no room to stand up. A swimmer dives
 * with it instead.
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
    bool crouch = !fp->flying && !fp->swimming && in->held[BoxControllerCrouch];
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
    const box_controller_input_t *in,
    const Position *p,
    float yaw,
    vec3 up,
    float *below)
{
    bool held = in->held[BoxControllerForward] || in->held[BoxControllerBack];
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
        fp->climbing = !result || in->held[BoxControllerBack] || (climbed && !fp->grounded);
        fp->grounded = fp->grounded && !fp->climbing;
        glm_vec3_copy(ladder.up, up);
        *below = ladder.below;
        if (fp->climbing) {
            box_controller_board(world, e, ladder.shape, &fp->carrier, fp->carrier_pose);
        }
    } else if (in->held[BoxControllerForward] &&
        (box_first_person_surfaced(fp) || climbed) &&
        box_first_person_climb_out(world, fp, &body, &feet, yaw))
    {
        fp->climbing = true;
        fp->grounded = false;
        result = true;
    }

done:
    return result;
}

/** Notice the water a controller is in after a move, whose lift and drag act in the next one. Where
 * it is deep enough to carry the body, the feet leave the ground. In flight it only gets its depth.
 *
 * @param world The world
 * @param fp The controller, its depth, swimming and grounded are written
 * @param body The body
 * @param feet The feet after the move
 */
static void box_first_person_swim(
    ecs_world_t *world,
    FirstPersonController *fp,
    const box_controller_body_t *body,
    const Position *feet)
{
    float reach = fp->eye + fp->swim_depth + fp->depth;
    float level = 0;
    bool water = fp->swim_depth > 0 &&
        box_controller_water(world, body, feet, reach, 0, &level);
    fp->depth = water ? level - (float)feet->y : 0;
    fp->grounded = fp->grounded && fp->depth <= fp->swim_depth;
    fp->swimming = water && !fp->flying && !fp->grounded &&
        fp->depth > fp->swim_depth * BOX_FIRST_PERSON_SWIM_HOLD;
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
 * The ground plane only holds the feet when no shape is below them. The body rides the mover of
 * the shape it stands on, also on the edge of a hatch, or of the room it flies in, none outdoors.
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
        box_controller_board(world, e, hit.ground, &fp->carrier, fp->carrier_pose);
    } else if (fp->swimming || fp->flying) {
        ecs_entity_t room = fp->flying && InSector ? ecs_get_target(world, e, InSector, 0) : 0;
        box_controller_board(world, e, room, &fp->carrier, fp->carrier_pose);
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

/** Carry a controller with the mover it stands on: to where its colliders are before it moves among
 * them, and then to where the mover is now. The feet are carried, with the eye above them: the body
 * stands upright, so the eye of one that stands still sways as its deck leans, not its feet.
 *
 * @param it The iterator over the controllers
 * @param e The controlled entity
 * @param colliders Carry it to where the colliders are
 * @param fp The controller, its velocity and carrier are written
 * @param p The position of the eye, written
 * @param r The rotation of the view, written
 */
static void box_first_person_ride(
    ecs_iter_t *it,
    ecs_entity_t e,
    bool colliders,
    FirstPersonController *fp,
    Position *p,
    Rotation *r)
{
    float yaw = r->y;
    Position feet = { p->x, p->y - fp->height, p->z };
    if (box_controller_ride(it->world, colliders ? e : 0, &fp->carrier, fp->carrier_pose, &feet,
        r)) {
        *p = (Position){ feet.x, feet.y + fp->height, feet.z };
        box_first_person_turn_velocity(fp, r->y - yaw);
        ecs_modified(it->stage, e, Position);
        ecs_modified(it->stage, e, Rotation);
    }
}

bool box_first_person_eye(
    ecs_world_t *world,
    ecs_entity_t e,
    Position *out)
{
    const FirstPersonController *fp = ecs_get(world, e, FirstPersonController);
    const Position *p = ecs_get(world, e, Position);
    FirstPersonController settled;
    ControllerRest rest = { 0 };
    bool result = fp && p && !fp->seat;
    if (result) {
        settled = *fp;
        *out = *p;
        box_first_person_step(world, e, &settled, &rest, out, false, 0);
    }

    return result;
}

void BoxFirstPersonControllerUpdate(
    ecs_iter_t *it)
{
    FirstPersonController *fp = ecs_field(it, FirstPersonController, 0);
    Position *p = ecs_field(it, Position, 1);
    Rotation *r = ecs_field(it, Rotation, 2);
    ControllerRest *rest = ecs_field(it, ControllerRest, 3);
    ControllerSeat *way = ecs_field(it, ControllerSeat, 4);
    const ControllerActionMap *maps = ecs_singleton_get(it->world, ControllerActionMap);
    const box_controller_map_t *map = &maps->maps[BoxControllerFirstPerson];
    box_controller_input_t in = { 0 };
    float dt = fminf(ecs_field_is_set(it, 5) ? it->delta_time : box_game_delta(it->world),
        BOX_CONTROLLER_DT_MAX);
    bool read = false;
    int32_t i;
    for (i = 0; dt > 0 && i < it->count; i ++) {
        ecs_entity_t e = it->entities[i];
        if (!read || in.scope != fp[i].actions) {
            box_controller_read(it->world, map, fp[i].actions, &in);
            read = true;
        }

        bool seated = fp[i].seat != 0;
        if (box_seat_update(it->stage, e, &fp[i], &way[i], &in, &p[i], &r[i], dt)) {
            ecs_modified(it->stage, e, Position);
            ecs_modified(it->stage, e, Rotation);
            box_grab_update(it->stage, e, &fp[i], &in, &p[i], &r[i], dt);
            continue;
        }

        box_first_person_ride(it, e, true, &fp[i], &p[i], &r[i]);
        if (box_first_person_turn(&fp[i], &in, &r[i], dt)) {
            ecs_modified(it->stage, e, Rotation);
        }

        vec3 up;
        float below = 0;
        bool top = box_first_person_climb(it->world, e, &fp[i], &in, &p[i], r[i].y, up, &below);
        box_first_person_state(&fp[i], &in, dt);
        box_first_person_crouch(it->world, e, &fp[i], &in, &p[i]);
        box_first_person_accelerate(&fp[i], &in, &r[i], top, up, below, dt);
        if (box_first_person_step(it->world, e, &fp[i], &rest[i], &p[i], top, dt)) {
            ecs_modified(it->stage, e, Position);
        }

        box_first_person_ride(it, e, false, &fp[i], &p[i], &r[i]);
        if (!seated) {
            box_grab_update(it->stage, e, &fp[i], &in, &p[i], &r[i], dt);
        }
    }
}
