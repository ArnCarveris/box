/**
 * @file controllers/vessel_seat.c
 * @brief The seat of a vessel: its actions, taking and letting go of it, the controls the pilot
 * moves, and the pilot kept in place.
 */

#include "controllers.h"
#include <math.h>

#define BOX_SEAT_ACTION(name, description, key) \
    { name, { [BoxControllerVessel] = description }, key, KeyNone }

const box_controller_action_t box_vessel_actions[BoxVesselActionCount] = {
    [BoxVesselUse] = BOX_SEAT_ACTION("Use", "Take the seat near it, or let go of it", KeyF),
    [BoxVesselMoveForward] = BOX_SEAT_ACTION("MoveForward", "Move forward", KeyW),
    [BoxVesselMoveBack] = BOX_SEAT_ACTION("MoveBack", "Move back", KeyS),
    [BoxVesselMoveLeft] = BOX_SEAT_ACTION("MoveLeft", "Move to the left", KeyZ),
    [BoxVesselMoveRight] = BOX_SEAT_ACTION("MoveRight", "Move to the right", KeyC),
    [BoxVesselMoveUp] = BOX_SEAT_ACTION("MoveUp", "Move up", KeyE),
    [BoxVesselMoveDown] = BOX_SEAT_ACTION("MoveDown", "Move down", KeyQ),
    [BoxVesselYawLeft] = BOX_SEAT_ACTION("YawLeft", "Turn left", KeyA),
    [BoxVesselYawRight] = BOX_SEAT_ACTION("YawRight", "Turn right", KeyD),
    [BoxVesselPitchUp] = BOX_SEAT_ACTION("PitchUp", "Turn the nose up", KeyK),
    [BoxVesselPitchDown] = BOX_SEAT_ACTION("PitchDown", "Turn the nose down", KeyI),
    [BoxVesselRollLeft] = BOX_SEAT_ACTION("RollLeft", "Roll left", KeyJ),
    [BoxVesselRollRight] = BOX_SEAT_ACTION("RollRight", "Roll right", KeyL),
    [BoxVesselStop] = BOX_SEAT_ACTION("Stop", "Release the move controls", KeyX),
    [BoxVesselCentre] = BOX_SEAT_ACTION("Centre", "Release the turn controls", KeySpace),
    [BoxVesselLook] = BOX_SEAT_ACTION("Look", "Look around with the cursor", KeyMouseRight),
    [BoxVesselTurnLeft] = BOX_SEAT_ACTION("TurnLeft", "Look left", KeyLeft),
    [BoxVesselTurnRight] = BOX_SEAT_ACTION("TurnRight", "Look right", KeyRight),
    [BoxVesselTurnUp] = BOX_SEAT_ACTION("TurnUp", "Look up", KeyUp),
    [BoxVesselTurnDown] = BOX_SEAT_ACTION("TurnDown", "Look down", KeyDown)
};

/** The actions that raise and lower the control of an axis */
typedef struct box_seat_axis_t {
    box_vessel_action_t more; /**< Moves it toward 1 */
    box_vessel_action_t less; /**< Moves it toward -1 */
} box_seat_axis_t;

/** The actions of the move controls, by axis */
static const box_seat_axis_t box_seat_move[3] = {
    { BoxVesselMoveLeft, BoxVesselMoveRight },
    { BoxVesselMoveUp, BoxVesselMoveDown },
    { BoxVesselMoveForward, BoxVesselMoveBack }
};

/** The actions of the turn controls, by axis */
static const box_seat_axis_t box_seat_turn[3] = {
    { BoxVesselPitchDown, BoxVesselPitchUp },
    { BoxVesselYawLeft, BoxVesselYawRight },
    { BoxVesselRollRight, BoxVesselRollLeft }
};

void box_vessel_seat_ctor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    const ecs_entity_t *scope = ti->hooks.ctx;
    VesselSeat *values = ptr;
    for (int32_t i = 0; i < count; i ++) {
        values[i] = (VesselSeat){
            .reach = 1.4f,
            .move_rate = { 1, 1, 1 },
            .move_return = { 1, 1, 1 },
            .turn_rate = { 1, 1, 1 },
            .turn_return = { 1, 1, 1 },
            .actions = *scope
        };
    }
}

/** Move one control as its actions say, or let it return.
 *
 * @param in The actions
 * @param axis The actions of the control
 * @param control The control
 * @param low Its lowest value
 * @param rate Per second a held action moves it
 * @param back Per second it returns to 0
 * @param dt Seconds of the frame
 * @return The new control
 */
static float box_seat_control(
    const box_controller_input_t *in,
    const box_seat_axis_t *axis,
    float control,
    float low,
    float rate,
    float back,
    float dt)
{
    float held = (in->held[axis->more] ? 1.0f : 0.0f) - (in->held[axis->less] ? 1.0f : 0.0f);
    float value;
    if (held != 0) {
        value = glm_clamp(control + held * rate * dt, low, 1);
    } else {
        float step = fminf(fabsf(control), back * dt);
        value = control - (control < 0 ? -step : step);
    }

    return value;
}

/** Move the controls of a vessel as the pilot's actions say, of the axes its drive has.
 *
 * @param v The vessel, with a seat; its controls are written
 * @param in The actions
 * @param dt Seconds of the frame
 */
static void box_seat_steer(
    const box_vessel_t *v,
    const box_controller_input_t *in,
    float dt)
{
    const VesselSeat *seat = v->seat;
    const VesselDrive *drive = v->drive;
    VesselControls *controls = v->controls;
    for (int32_t i = 0; i < 3; i ++) {
        controls->move[i] = drive->max_speed[i] > 0
            ? box_seat_control(in, &box_seat_move[i], controls->move[i],
                i == 2 ? -drive->reverse : -1, seat->move_rate[i], seat->move_return[i], dt)
            : 0;
        controls->turn[i] = drive->max_turn[i] > 0
            ? box_seat_control(in, &box_seat_turn[i], controls->turn[i], -1, seat->turn_rate[i],
                seat->turn_return[i], dt)
            : 0;
    }

    if (in->pressed[BoxVesselStop] || in->held[BoxVesselStop]) {
        glm_vec3_zero(controls->move);
    }

    if (in->pressed[BoxVesselCentre] || in->held[BoxVesselCentre]) {
        glm_vec3_zero(controls->turn);
    }
}

/** Find the place of a local point of a vessel in the world.
 *
 * @param world The world
 * @param e The vessel
 * @param local The point in the local frame of the vessel
 * @param out Receives the point in the world
 */
static void box_seat_to_world(
    const ecs_world_t *world,
    ecs_entity_t e,
    const vec3 local,
    vec3 out)
{
    mat4 m;
    if (box_controller_pose(world, e, m)) {
        glm_mat4_mulv3(m, ECS_CONST_CAST(float*, local), 1.0f, out);
    } else {
        glm_vec3_copy(ECS_CONST_CAST(float*, local), out);
    }
}

/** Find the first person controller whose feet are nearest to a seat, within reach.
 *
 * @param world The world
 * @param place The place of the seat in the world
 * @param reach The reach
 * @return The controller, 0 for none
 */
static ecs_entity_t box_seat_nearest(
    ecs_world_t *world,
    const vec3 place,
    float reach)
{
    ecs_entity_t best = 0;
    float best_distance = reach;
    ecs_iter_t it = ecs_each(world, FirstPersonController);
    while (ecs_each_next(&it)) {
        const FirstPersonController *fp = ecs_field(&it, FirstPersonController, 0);
        for (int32_t i = 0; i < it.count; i ++) {
            ecs_entity_t e = it.entities[i];
            WorldTransform buf;
            const WorldTransform *w = box_transform_world(world, e, &buf);
            if (!w) {
                continue;
            }

            vec3 feet = {
                (float)w->position[0], (float)(w->position[1] - fp[i].height),
                (float)w->position[2]
            };
            float d = glm_vec3_distance(feet, ECS_CONST_CAST(float*, place));
            if (d <= best_distance) {
                best_distance = d;
                best = e;
            }
        }
    }

    return best;
}

/** Give a pilot that let go of a vessel its own actions back.
 *
 * @param world The world
 * @param status The state, leaving cleared
 */
static void box_seat_give_back(
    ecs_world_t *world,
    VesselStatus *status)
{
    ecs_entity_t pilot = status->leaving;
    FirstPersonController *fp = pilot && ecs_is_alive(world, pilot)
        ? ecs_get_mut(world, pilot, FirstPersonController)
        : NULL;
    if (fp) {
        fp->actions = status->pilot_actions;
        ecs_modified(world, pilot, FirstPersonController);
    }

    status->leaving = 0;
    status->pilot_actions = 0;
}

/** Free the pilot of a vessel: the autopilot takes it back to its route, or its controls are
 * released.
 *
 * The pilot gets its own actions back once Use is up (box_vessel_seat_update): its actions are
 * enabled when it does, and one of them bound to the key of Use, held then, would go down there
 * as pressed, as Fly on F takes it off the floor the vessel carries on.
 *
 * @param v The vessel, its pilot, leaving, mode and controls written
 */
static void box_seat_let_go(
    const box_vessel_t *v)
{
    v->status->leaving = v->status->pilot;
    v->status->pilot = 0;
    v->status->mode = VesselRejoining;
    v->status->backoff = 0;
    *v->controls = (VesselControls){ 0 };
}

/** Make the first person controller within reach of the seat of a vessel its pilot.
 *
 * @param world The world
 * @param v The vessel, its pilot, mode and controls written
 */
static void box_seat_take(
    ecs_world_t *world,
    const box_vessel_t *v)
{
    const VesselSeat *seat = v->seat;
    const VesselDrive *drive = v->drive;
    VesselStatus *status = v->status;
    vec3 place;
    box_seat_to_world(world, v->entity, seat->place, place);
    ecs_entity_t pilot = box_seat_nearest(world, place, seat->reach);
    FirstPersonController *fp = pilot ? ecs_get_mut(world, pilot, FirstPersonController) : NULL;
    if (fp) {
        status->pilot = pilot;
        status->pilot_actions = fp->actions;
        fp->actions = seat->actions;
        fp->flying = false;
        glm_vec3_zero(fp->velocity);
        ecs_modified(world, pilot, FirstPersonController);

        float most = drive->max_speed[2];
        status->mode = VesselSteered;
        *v->controls = (VesselControls){
            .move = { 0, 0, most > 0 ? glm_clamp(status->speed / most, -drive->reverse, 1) : 0 }
        };
    }
}

void box_vessel_seat_update(
    ecs_world_t *world,
    const box_vessel_t *v,
    float dt)
{
    const ControllerActionMap *maps = ecs_singleton_get(world, ControllerActionMap);
    VesselStatus *status = v->status;
    ecs_entity_t pilot = status->pilot;
    box_controller_input_t in = { 0 };
    if (v->seat) {
        box_controller_read(world, &maps->maps[BoxControllerVessel], v->seat->actions, &in);
    }

    if (status->leaving && !in.held[BoxVesselUse]) {
        box_seat_give_back(world, status);
    }

    bool gone = pilot && (!v->seat || !ecs_is_alive(world, pilot) ||
        !ecs_has(world, pilot, FirstPersonController));
    if (gone || (pilot && in.pressed[BoxVesselUse])) {
        box_seat_let_go(v);
    } else if (in.pressed[BoxVesselUse]) {
        box_seat_take(world, v);
    }

    if (status->pilot) {
        box_seat_steer(v, &in, dt);
    }
}

void box_vessel_seat_hold(
    ecs_world_t *world,
    ecs_entity_t e,
    const VesselSeat *seat,
    ecs_entity_t pilot)
{
    FirstPersonController *fp = ecs_get_mut(world, pilot, FirstPersonController);
    Position *p = ecs_get_mut(world, pilot, Position);
    Rotation *r = ecs_get_mut(world, pilot, Rotation);
    if (fp && p && r && fp->carrier == e &&
        box_controller_ride(world, false, &fp->carrier, fp->carrier_pose, p, r))
    {
        ecs_modified(world, pilot, Rotation);
    }

    float height = fp && fp->height > 0 ? fp->height : (fp ? fp->eye : 0);
    vec3 eye = { seat->place[0], seat->place[1] + height, seat->place[2] };
    vec3 at;
    box_seat_to_world(world, e, eye, at);

    mat4 now;
    bool placed = box_controller_pose(world, e, now);
    ecs_entity_t parent = ecs_get_parent(world, pilot);
    WorldTransform buf;
    const WorldTransform *w = parent ? box_transform_world(world, parent, &buf) : NULL;
    if (w) {
        mat4 m, inverse;
        box_transform_mat4(w, NULL, m);
        glm_mat4_inv(m, inverse);
        glm_mat4_mulv3(inverse, at, 1.0f, at);
    }

    if (fp && p) {
        p->x = at[0];
        p->y = at[1];
        p->z = at[2];
        glm_vec3_zero(fp->velocity);
        fp->flying = false;
        fp->carrier = placed ? e : 0;
        if (placed) {
            ecs_os_memcpy(fp->carrier_pose, now, ECS_SIZEOF(mat4));
        }

        ecs_modified(world, pilot, Position);
        ecs_modified(world, pilot, FirstPersonController);
    }
}
