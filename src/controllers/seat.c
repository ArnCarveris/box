/**
 * @file controllers/seat.c
 * @brief The seat a first person controller drives from: taking it, driving, and leaving it.
 */

#include "controllers.h"
#include "../transform/transform.h"
#include <math.h>

/** Distance to its place within which a constructed seat can be taken */
#define BOX_SEAT_REACH (2.5f)

/** Full turns of the controls per second toward the held side */
#define BOX_SEAT_TURN_RATE (4.0f)

/** Brake while neither Forward nor Back is held, so that letting go slows down */
#define BOX_SEAT_BRAKE_IDLE (0.1f)

/** Height above the place at which a driver leaves when both sides are blocked */
#define BOX_SEAT_EXIT_ABOVE (1.5f)

void box_drive_seat_ctor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    (void)ti;
    DriveSeat *values = ptr;
    for (int32_t i = 0; i < count; i ++) {
        values[i] = (DriveSeat){ .exit = { 2, 0, 0 }, .reach = BOX_SEAT_REACH };
    }
}

/** Get the world transform of an entity from its local pose now. Its WorldTransform is that of
 * the last frame while the controllers run.
 *
 * @param world The world
 * @param e The entity
 * @param out Receives the transform
 */
static void box_seat_transform(
    const ecs_world_t *world,
    ecs_entity_t e,
    WorldTransform *out)
{
    WorldTransform buf;
    const Position *p = ecs_get(world, e, Position);
    const WorldTransform *parent = box_transform_world(world, ecs_get_parent(world, e), &buf);
    box_transform_local(p ? p : &(Position){0}, ecs_get(world, e, Rotation),
        ecs_get(world, e, Scale), out);
    if (parent) {
        box_transform_mul(parent, out, out);
    }
}

/** Get a point of a transform in the world.
 *
 * @param t The transform
 * @param local The point in its frame
 * @return The point in the world
 */
static Position box_seat_point(
    const WorldTransform *t,
    const vec3 local)
{
    vec3 v;
    glm_mat3_mulv(ECS_CONST_CAST(vec3*, t->basis), ECS_CONST_CAST(float*, local), v);

    return (Position){
        t->position[0] + (double)v[0],
        t->position[1] + (double)v[1],
        t->position[2] + (double)v[2]
    };
}

/** Take the nearest free seat within reach.
 *
 * @param world The world
 * @param e The controlled entity
 * @param fp The controller, its seat is written
 * @param p The position of its eye
 */
static void box_seat_take(
    ecs_world_t *world,
    ecs_entity_t e,
    FirstPersonController *fp,
    const Position *p)
{
    double nearest = INFINITY;
    ecs_entity_t found = 0;
    ecs_iter_t it = ecs_each(world, DriveSeat);
    while (ecs_each_next(&it)) {
        const DriveSeat *seats = ecs_field(&it, DriveSeat, 0);
        bool skip = ecs_table_has_id(world, it.table, EcsPrefab) ||
            ecs_table_has_id(world, it.table, EcsDisabled);
        for (int32_t i = 0; i < it.count && !skip; i ++) {
            WorldTransform t;
            box_seat_transform(world, it.entities[i], &t);
            Position place = box_seat_point(&t, seats[i].place);
            double x = place.x - p->x, y = place.y - p->y, z = place.z - p->z;
            double distance = sqrt(x * x + y * y + z * z);
            if (!seats[i].driver && distance <= (double)seats[i].reach && distance < nearest) {
                nearest = distance;
                found = it.entities[i];
            }
        }
    }

    if (found) {
        DriveSeat *seat = ecs_get_mut(world, found, DriveSeat);
        seat->driver = e;
        glm_vec2_zero(seat->look);
        fp->seat = found;
        fp->carrier = 0;
    }
}

/** Get out of a seat beside it, on the other side or on top, where there is room first. The
 * driver stays when there is none. The feet come out a step higher, as the ground may be uneven,
 * and move on with what was driven until they stand.
 *
 * @param world The world
 * @param e The controlled entity
 * @param fp The controller, its seat and velocity are written
 * @param seat The seat
 * @param p The position of the eye, written
 */
static void box_seat_leave(
    ecs_world_t *world,
    ecs_entity_t e,
    FirstPersonController *fp,
    const DriveSeat *seat,
    Position *p)
{
    WorldTransform t;
    box_controller_body_t body;
    float height = fp->height > 0 ? fp->height : fp->eye;
    const float *out = seat->exit, *place = seat->place;
    box_seat_transform(world, fp->seat, &t);
    Position feet[3] = {
        box_seat_point(&t, out),
        box_seat_point(&t, (vec3){ -out[0], out[1], out[2] }),
        box_seat_point(&t, place)
    };
    feet[2].y += (double)BOX_SEAT_EXIT_ABOVE;
    box_first_person_body(world, e, fp, height, &body);
    bool fits = false;
    for (int32_t i = 0; i < 3 && !fits; i ++) {
        feet[i].y += (double)fp->step;
        fits = box_controller_fits(world, &body, &feet[i]);
        if (fits) {
            *p = (Position){ feet[i].x, feet[i].y + (double)height, feet[i].z };
            glm_vec3_zero(fp->velocity);
            fp->grounded = false;
            box_controller_board(world, fp->seat, &fp->carrier, fp->carrier_pose);
            fp->seat = 0;
        }
    }
}

/** Move the DriveControls of an entity with the movement actions.
 *
 * @param stage The stage to tell of a change on
 * @param e The entity
 * @param lever DriveSeat.lever
 * @param in The input of the frame
 * @param dt Seconds the frame took
 */
static void box_seat_control(
    ecs_world_t *stage,
    ecs_entity_t e,
    float lever,
    const box_controller_input_t *in,
    float dt)
{
    ecs_world_t *world = ECS_CONST_CAST(ecs_world_t*, ecs_get_world(stage));
    const bool *held = in->held;
    DriveControls *controls = ecs_get_mut(world, e, DriveControls);
    if (controls) {
        DriveControls last = *controls;
        float turn = (float)(held[BoxControllerLeft] - held[BoxControllerRight]);
        float step = BOX_SEAT_TURN_RATE * dt;
        Gearbox *gearbox = ecs_get_mut(world, e, Gearbox);
        bool geared = gearbox != NULL;
        bool rolls = geared || held[BoxControllerForward] != held[BoxControllerBack];
        float move = (float)(held[BoxControllerForward] - held[BoxControllerBack]);
        controls->move = lever > 0 ? glm_clamp(controls->move + move * lever * dt, -1, 1) : move;
        controls->turn += glm_clamp(turn - controls->turn, -step, step);
        controls->brake = held[BoxControllerJump] ? 1.0f : (rolls ? 0 : BOX_SEAT_BRAKE_IDLE);
        controls->boost = held[BoxControllerBoost];
        float lift = geared ? 0 : (float)(held[BoxControllerRaise] - held[BoxControllerLower]);
        float yaw = (float)(held[BoxControllerYawLeft] - held[BoxControllerYawRight]);
        controls->lift += glm_clamp(lift - controls->lift, -step, step);
        controls->yaw += glm_clamp(yaw - controls->yaw, -step, step);
        controls->driven = 1;
        if (geared && in->pressed[BoxControllerAutomatic]) {
            gearbox->automatic = !gearbox->automatic;
            ecs_modified(stage, e, Gearbox);
        }

        if (geared && !gearbox->automatic && !in->pressed[BoxControllerUse]) {
            controls->gear += in->pressed[BoxControllerRaise] -
                in->pressed[BoxControllerLower];
        }

        if (memcmp(&last, controls, sizeof(DriveControls))) {
            ecs_modified(stage, e, DriveControls);
        }
    }
}

/** Look around from a seat and keep the eye in place.
 *
 * @param world The world
 * @param fp The controller
 * @param seat The seat, its look is written
 * @param in The input of the frame
 * @param p The position of the eye, written
 * @param r The rotation of the view, written
 * @param dt Seconds the frame took
 */
static void box_seat_look(
    ecs_world_t *world,
    FirstPersonController *fp,
    DriveSeat *seat,
    const box_controller_input_t *in,
    Position *p,
    Rotation *r,
    float dt)
{
    Rotation look = { seat->look[0], seat->look[1] + GLM_PIf, 0 };
    WorldTransform t, view;
    box_controller_turn(&fp->turn, 1.0f, in, fp->angular_velocity, &look, dt);
    seat->look[0] = look.x;
    seat->look[1] = look.y - GLM_PIf;
    box_seat_transform(world, fp->seat, &t);
    *p = box_seat_point(&t, seat->place);
    box_transform_local(&(Position){0}, &look, NULL, &view);
    glm_mat3_mul(t.basis, view.basis, view.basis);
    for (int32_t i = 0; i < 3; i ++) {
        glm_vec3_normalize(view.basis[i]);
    }

    box_transform_rotation(view.basis, r);
}

bool box_seat_update(
    ecs_world_t *stage,
    ecs_entity_t e,
    FirstPersonController *fp,
    const box_controller_input_t *in,
    Position *p,
    Rotation *r,
    float dt)
{
    ecs_world_t *world = ECS_CONST_CAST(ecs_world_t*, ecs_get_world(stage));
    bool use = in->pressed[BoxControllerUse], was = fp->seat != 0;
    DriveSeat *seat = was && ecs_is_alive(world, fp->seat) ?
        ecs_get_mut(world, fp->seat, DriveSeat) : NULL;
    if (!seat || seat->driver != e) {
        fp->seat = 0;
        const Grabber *grabber = ecs_get(world, e, Grabber);
        bool puts = grabber && grabber->held && in->pressed[BoxControllerGrab];
        if (use && !was && !fp->flying && !puts) {
            box_seat_take(world, e, fp, p);
        }

        if (fp->seat) {
            ecs_modified(stage, fp->seat, DriveSeat);
        }
    } else if (use) {
        box_seat_leave(world, e, fp, seat, p);
    }

    if (fp->seat) {
        seat = ecs_get_mut(world, fp->seat, DriveSeat);
        box_seat_control(stage, fp->seat, seat->lever, in, dt);
        box_seat_look(world, fp, seat, in, p, r, dt);
    } else if (was) {
        r->z = 0;
    }

    return fp->seat != 0;
}

void BoxDriveSeatRelease(
    ecs_iter_t *it)
{
    DriveSeat *seat = ecs_field(it, DriveSeat, 0);
    DriveControls *controls = ecs_field(it, DriveControls, 1);
    for (int32_t i = 0; i < it->count; i ++) {
        ecs_entity_t driver = seat[i].driver;
        const FirstPersonController *fp = driver && ecs_is_alive(it->world, driver) ?
            ecs_get(it->world, driver, FirstPersonController) : NULL;
        if (driver && (!fp || fp->seat != it->entities[i])) {
            seat[i].driver = 0;
            controls[i] = (DriveControls){ .brake = 1 };
            ecs_modified(it->stage, it->entities[i], DriveSeat);
            ecs_modified(it->stage, it->entities[i], DriveControls);
        }
    }
}
