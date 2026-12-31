/**
 * @file controllers/route_follower.c
 * @brief Steers what has a RouteFollower along its route with its DriveControls, as a driver would,
 * and does what its RouteStop, Mooring and RouteBackoff ask for.
 */

#include "controllers.h"
#include "../physics/physics.h"
#include "../transform/transform.h"
#include <math.h>

/** Seconds a follower that flies looks ahead at its own climb, so that it does not swing past */
#define BOX_FOLLOWER_CLIMB_AHEAD (0.5f)

/** Closest it is to a point across the ground, in shares of its lookahead, to still turn to it */
#define BOX_FOLLOWER_TURN_SHARE (0.1f)

/** Turn of the route from which a follower that flies brakes before it, in radians */
#define BOX_FOLLOWER_BEND (0.35f)

/** Speed it goes round that at, in shares of cruise */
#define BOX_FOLLOWER_BEND_SHARE (0.3f)

/** Steps in which it looks for one as far as it takes to brake */
#define BOX_FOLLOWER_BEND_STEPS (16)

/** Speed below which a follower that flies has come to rest at its stop, in shares of cruise */
#define BOX_FOLLOWER_REST_SHARE (0.1f)

/** Seconds the speed of a follower that flies is behind what it asks for */
#define BOX_FOLLOWER_LAG (0.4f)

/** Speed toward its stop per unit from it while it hovers there */
#define BOX_FOLLOWER_HOVER_RATE (0.8f)

/** driven of the DriveControls that a follower flies with */
#define BOX_FOLLOWER_FLIES (2)

/** A follower for one frame */
typedef struct box_follower_t {
    ecs_entity_t entity;     /**< The follower */
    const RouteFollower *route; /**< How it follows its route */
    const RouteStop *stop;   /**< Where it halts, NULL for nowhere */
    const Mooring *mooring;  /**< What holds it there, NULL for nothing */
    const RouteBackoff *backoff; /**< When it backs away, NULL for never */
    const RotorPilot *pilot; /**< What flies it, NULL when nothing does */
    const box_route_t *path; /**< The table of the path */
    DriveControls *controls; /**< What it is asked to do */
    RouteStatus *status;    /**< Its state */
    Position *p;             /**< Its position */
    Rotation *r;             /**< Its rotation */
    b3BodyId body;           /**< Its body, null while it has none */
    float speed;             /**< Its speed forward */
} box_follower_t;

void box_route_follower_ctor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    RouteFollower *values = ptr;
    (void)ti;
    for (int32_t i = 0; i < count; i ++) {
        values[i] = (RouteFollower){
            .cruise = 5, .accel = 0.3f, .lookahead = 10, .turn = 3, .damping = 8, .throttle = 0.1f
        };
    }
}

void box_route_stop_ctor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    RouteStop *values = ptr;
    (void)ti;
    for (int32_t i = 0; i < count; i ++) {
        values[i] = (RouteStop){ .reach = 3 };
    }
}

void box_mooring_ctor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    Mooring *values = ptr;
    (void)ti;
    for (int32_t i = 0; i < count; i ++) {
        values[i] = (Mooring){ .rate = 0.4f };
    }
}

void box_route_backoff_ctor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    RouteBackoff *values = ptr;
    (void)ti;
    for (int32_t i = 0; i < count; i ++) {
        values[i] = (RouteBackoff){ .after = 15, .time = 10 };
    }
}

/** Wrap an angle into -pi to pi.
 *
 * @param a The angle
 * @return The same direction within -pi to pi
 */
static float box_follower_wrap_angle(
    float a)
{
    float w = fmodf(a + GLM_PIf, 2 * GLM_PIf);
    if (w < 0) {
        w += 2 * GLM_PIf;
    }

    return w - GLM_PIf;
}

/** Turn the pivot of a follower by its rotation.
 *
 * @param v The follower
 * @param out Receives where the pivot is from the origin of the follower
 */
static void box_follower_pivot(
    const box_follower_t *v,
    vec3 out)
{
    WorldTransform t;
    box_transform_local(&(Position){0}, v->r, NULL, &t);
    glm_mat3_mulv(t.basis, ECS_CONST_CAST(float*, v->route->pivot), out);
}

/** Start a follower on its route: at rest at its stop, or from where it is without one.
 *
 * @param world The world
 * @param v The follower
 */
static void box_follower_place(
    ecs_world_t *world,
    const box_follower_t *v)
{
    vec3 at, pivot;
    float heading;
    RigidBody *rb = ecs_get_mut(world, v->entity, RigidBody);
    RouteStatus *status = v->status;
    *status = (RouteStatus){ .mode = RouteCruising, .placed = true };
    if (!v->stop) {
        vec3 place = { (float)v->p->x, (float)v->p->y, (float)v->p->z };
        status->distance = box_route_nearest(v->path, place, 0, v->path->total);
        goto done;
    }

    status->mode = RouteStopped;
    status->wait = v->stop->wait;
    status->distance = box_route_waypoint(v->path, v->stop->waypoint);
    box_route_at(v->path, status->distance, at, &heading);
    *v->r = (Rotation){ 0, heading, 0 };
    box_follower_pivot(v, pivot);
    *v->p = (Position){ at[0] - pivot[0], at[1], at[2] - pivot[2] };
    ecs_modified(world, v->entity, Position);
    ecs_modified(world, v->entity, Rotation);
    if (rb) {
        glm_vec3_zero(rb->velocity);
        glm_vec3_zero(rb->angular_velocity);
        ecs_modified(world, v->entity, RigidBody);
    }

done:
    return;
}

/** Pull a follower to its stop. One that sleeps there is left alone.
 *
 * @param world The world
 * @param v The follower
 * @param dt Seconds of the frame
 */
static void box_follower_moor(
    const ecs_world_t *world,
    const box_follower_t *v,
    float dt)
{
    if (b3Body_IsValid(v->body) && b3Body_IsAwake(v->body)) {
        WorldTransform buf;
        vec3 at, pull;
        float heading, rate = v->mooring->rate;
        ecs_entity_t parent = ecs_get_parent(world, v->entity);
        const WorldTransform *t = box_transform_world(world, parent, &buf);
        b3Vec3 speed = b3Body_GetLinearVelocity(v->body);
        b3Vec3 turn = b3Body_GetAngularVelocity(v->body);
        b3Matrix3 inertia = b3Body_GetLocalRotationalInertia(v->body);
        float mass = b3Body_GetMass(v->body), most = v->route->accel;
        box_route_at(v->path, box_route_waypoint(v->path, v->stop->waypoint), at, &heading);
        glm_vec3_copy((vec3){ at[0] - v->status->x, 0, at[2] - v->status->z }, pull);
        if (t) {
            glm_mat3_mulv(ECS_CONST_CAST(vec3*, t->basis), pull, pull);
        }

        glm_vec3_scale(pull, rate * rate, pull);
        pull[0] = glm_clamp(pull[0] - 2 * rate * speed.x, -most, most) * mass * dt;
        pull[2] = glm_clamp(pull[2] - 2 * rate * speed.z, -most, most) * mass * dt;
        float error = box_follower_wrap_angle(heading - v->status->heading);
        float twist = (rate * rate * error - 2 * rate * turn.y) * inertia.cy.y * dt;
        b3Body_ApplyLinearImpulseToCenter(v->body, (b3Vec3){ pull[0], 0, pull[2] }, false);
        b3Body_ApplyAngularImpulse(v->body, (b3Vec3){ 0, twist, 0 }, false);
    }
}

/** Ask the pilot of a follower for a speed on a course, whichever way it faces. What it asks for is
 * at most the throttle's share of cruise from how it moves, as the craft leans by the difference.
 *
 * @param v The follower, its move and side are written
 * @param error How far round from its heading the course is
 * @param want The speed
 */
static void box_follower_fly(
    const box_follower_t *v,
    float error,
    float want)
{
    float most = v->pilot && v->pilot->speed > 0 ? v->pilot->speed : v->route->cruise;
    float full = v->route->cruise * v->route->throttle, left = 0;
    if (b3Body_IsValid(v->body)) {
        b3Vec3 side = b3RotateVector(b3Body_GetRotation(v->body), b3Vec3_axisX);
        left = b3Dot(b3Body_GetLinearVelocity(v->body), side);
    }

    vec2 speed = { v->speed, left }, more = { want * cosf(error), want * sinf(error) };
    glm_vec2_sub(more, speed, more);
    glm_vec2_scale(more, fminf(1, full / fmaxf(glm_vec2_norm(more), GLM_FLT_EPSILON)), more);
    v->controls->move = glm_clamp((speed[0] + more[0]) / most, -1, 1);
    v->controls->side = glm_clamp((speed[1] + more[1]) / most, -1, 1);
}

/** Back a follower away from what holds it up.
 *
 * @param v The follower, its controls and state are written
 * @param error How far round from its heading its course is
 * @param want The speed it is to have
 * @param full How much too slow it is at a full move
 * @param dt Seconds of the frame
 * @return Whether it backs away
 */
static bool box_follower_back(
    const box_follower_t *v,
    float error,
    float want,
    float full,
    float dt)
{
    RouteStatus *status = v->status;
    bool flies = v->route->climb > 0, slow = flies ? want > full : v->controls->move == 1;
    bool held = slow && v->speed < full && status->backoff <= 0;
    if (flies && held) {
        b3Vec3 speed = b3Body_IsValid(v->body) ? b3Body_GetLinearVelocity(v->body) : b3Vec3_zero;
        held = hypotf(speed.x, speed.z) < full;
    }

    status->stuck = held ? status->stuck + dt : 0;
    if (v->backoff && status->stuck > v->backoff->after) {
        status->stuck = 0;
        status->backoff = v->backoff->time;
    }

    bool result = status->backoff > 0;
    if (result) {
        status->backoff -= dt;
        if (flies) {
            box_follower_fly(v, error, -full);
        } else {
            v->controls->move = -1;
            v->controls->turn = -v->controls->turn;
        }
    }

    return result;
}

/** Lift a follower that flies to a height.
 *
 * @param v The follower, its controls are written
 * @param y The height
 */
static void box_follower_lift(
    const box_follower_t *v,
    float y)
{
    float rise = b3Body_IsValid(v->body) ? b3Body_GetLinearVelocity(v->body).y : 0;
    float missing = y - (float)v->p->y - rise * BOX_FOLLOWER_CLIMB_AHEAD;
    v->controls->lift = glm_clamp(missing * v->route->climb, -1, 1);
    v->controls->driven = BOX_FOLLOWER_FLIES;
}

/** Get the speed from which a follower that flies comes down to another one in time.
 *
 * @param v The follower
 * @param slow The other speed
 * @param left Distance to where it is to have that
 * @return The speed, at most its cruise
 */
static float box_follower_brake(
    const box_follower_t *v,
    float slow,
    float left)
{
    float room = fmaxf(left - fmaxf(v->speed, 0) * BOX_FOLLOWER_LAG, 0);

    return fminf(v->route->cruise, sqrtf(slow * slow + 2 * v->route->accel * room));
}

/** Get the speed at which a follower that flies can still brake for the next bend of its route.
 *
 * @param v The follower
 * @param heading Heading of the route where it is
 * @return The speed, its cruise when there is no bend that near
 */
static float box_follower_bend_speed(
    const box_follower_t *v,
    float heading)
{
    float cruise = v->route->cruise, slow = cruise * BOX_FOLLOWER_BEND_SHARE;
    float far = cruise * cruise / (2 * v->route->accel) + cruise * BOX_FOLLOWER_LAG;
    float result = cruise, there;
    vec3 at;

    for (int32_t i = 0; i <= BOX_FOLLOWER_BEND_STEPS && result == cruise; i ++) {
        float ahead = far * (float)i / BOX_FOLLOWER_BEND_STEPS;
        box_route_at(v->path, v->status->distance + ahead, at, &there);
        if (fabsf(box_follower_wrap_angle(there - heading)) > BOX_FOLLOWER_BEND) {
            result = box_follower_brake(v, slow, ahead);
        }
    }

    return result;
}

/** Steer a follower to a point ahead on its route, fast enough to cruise and to come to rest at
 * its stop.
 *
 * @param v The follower, its controls and state are written
 * @param dt Seconds of the frame
 */
static void box_follower_cruise(
    const box_follower_t *v,
    float dt)
{
    const RouteFollower *route = v->route;
    const RouteStop *stop = v->stop;
    RouteStatus *status = v->status;
    vec3 ahead, place = { status->x, (float)v->p->y, status->z };
    float here, there, at = stop ? box_route_waypoint(v->path, stop->waypoint) : 0;
    bool flies = route->climb > 0;
    float left = box_route_wrap(v->path, at - status->distance);
    bool arriving = flies && stop && left > 0;
    status->distance = box_route_nearest(v->path, place, status->distance,
        arriving ? fminf(route->lookahead, left) : route->lookahead);
    left = box_route_wrap(v->path, at - status->distance);
    left = left > 0 || arriving ? left : v->path->total;
    box_route_at(v->path, status->distance, ahead, &here);
    float reach = flies && stop ? fminf(route->lookahead, left) : route->lookahead;
    box_route_at(v->path, status->distance + reach, ahead, &there);

    float course = atan2f(ahead[0] - status->x, ahead[2] - status->z);
    float error = box_follower_wrap_angle(course - status->heading);
    float share = hypotf(ahead[0] - status->x, ahead[2] - status->z) /
        fmaxf(route->lookahead, GLM_FLT_EPSILON);
    if (flies && share < BOX_FOLLOWER_TURN_SHARE) {
        error = 0;
    }

    float bend = flies ? 0 : box_follower_wrap_angle(there - here) * v->speed /
        fmaxf(route->lookahead, GLM_FLT_EPSILON);
    float rate = b3Body_IsValid(v->body) ? b3Body_GetAngularVelocity(v->body).y : 0;
    float want = stop ? fminf(route->cruise, sqrtf(2 * route->accel * left)) : route->cruise;
    float full = fmaxf(route->cruise * route->throttle, GLM_FLT_EPSILON);
    if (flies) {
        want = stop ? box_follower_brake(v, 0, left) : want;
        want = fminf(want, box_follower_bend_speed(v, here));
        want *= fminf(share, 1);
        box_follower_lift(v, ahead[1]);
        box_follower_fly(v, course - status->heading, want);
    } else {
        v->controls->move = glm_clamp((want - v->speed) / full, -1, 1);
    }

    v->controls->turn = glm_clamp(error * route->turn + (bend - rate) * route->damping, -1, 1);
    bool rests = !flies || !stop || left < stop->reach * BOX_FOLLOWER_REST_SHARE ||
        fabsf(v->speed) < route->cruise * BOX_FOLLOWER_REST_SHARE;
    bool backs = box_follower_back(v, course - status->heading, want, full, dt);
    if (!backs && stop && left < stop->reach && rests) {
        status->mode = RouteStopped;
        status->wait = stop->wait;
        status->distance = at;
    }

    status->to_stop = !stop || status->mode == RouteStopped ? 0 : left;
}

/** Steer one follower for a frame.
 *
 * @param world The world
 * @param v The follower
 * @param dt Seconds of the frame
 */
static void box_follower_update(
    ecs_world_t *world,
    const box_follower_t *v,
    float dt)
{
    RouteStatus *status = v->status;
    vec3 pivot;
    if (!status->placed) {
        box_follower_place(world, v);
    }

    box_follower_pivot(v, pivot);
    status->x = (float)v->p->x + pivot[0];
    status->z = (float)v->p->z + pivot[2];
    status->heading = box_follower_wrap_angle(v->r->y);
    if (v->controls->driven == 1) {
        status->mode = RouteDriven;
        status->stuck = status->backoff = 0;
    } else if (status->mode == RouteDriven) {
        vec3 place = { status->x, (float)v->p->y, status->z };
        status->mode = RouteCruising;
        status->distance = box_route_nearest(v->path, place, 0, v->path->total);
        float at = v->stop ? box_route_waypoint(v->path, v->stop->waypoint) : 0;
        if (v->route->climb > 0 && v->stop && fminf(box_route_wrap(v->path, at - status->distance),
            box_route_wrap(v->path, status->distance - at)) < v->stop->reach)
        {
            status->mode = RouteStopped;
            status->wait = v->stop->wait;
            status->distance = at;
        }
    }

    if (status->mode == RouteStopped) {
        status->wait = fmaxf(status->wait - dt, 0);
        status->mode = v->stop && status->wait > 0 ? RouteStopped : RouteCruising;
        v->controls->turn = 0;
        if (v->route->climb <= 0) {
            v->controls->move = 0;
        } else {
            vec3 at;
            float heading;
            box_route_at(v->path, status->distance, at, &heading);
            at[0] -= status->x;
            at[2] -= status->z;
            box_follower_fly(v, atan2f(at[0], at[2]) - status->heading,
                fminf(hypotf(at[0], at[2]) * BOX_FOLLOWER_HOVER_RATE, v->route->cruise));
            box_follower_lift(v, at[1]);
        }

        if (v->stop && v->mooring) {
            box_follower_moor(world, v, dt);
        }
    } else if (status->mode == RouteCruising) {
        box_follower_cruise(v, dt);
    }
}

void BoxRouteFollow(
    ecs_iter_t *it)
{
    const RouteFollower *route = ecs_field(it, RouteFollower, 0);
    RouteStatus *status = ecs_field(it, RouteStatus, 1);
    DriveControls *controls = ecs_field(it, DriveControls, 2);
    Position *p = ecs_field(it, Position, 3);
    Rotation *r = ecs_field(it, Rotation, 4);
    float dt = fminf(it->delta_time, BOX_CONTROLLER_DT_MAX);
    for (int32_t i = 0; dt > 0 && i < it->count; i ++) {
        ecs_entity_t e = it->entities[i];
        const Path3D *path = route[i].path && ecs_is_alive(it->world, route[i].path) ?
            ecs_get(it->world, route[i].path, Path3D) : NULL;
        const PhysicsBody *body = ecs_get(it->world, e, PhysicsBody);
        const DriveStatus *drive = ecs_get(it->world, e, DriveStatus);
        box_route_t table;
        if (box_route_init(path, &table)) {
            box_follower_update(it->world, &(box_follower_t){
                .entity = e, .route = &route[i], .path = &table, .controls = &controls[i],
                .stop = ecs_get(it->world, e, RouteStop),
                .mooring = ecs_get(it->world, e, Mooring),
                .backoff = ecs_get(it->world, e, RouteBackoff),
                .pilot = ecs_get(it->world, e, RotorPilot),
                .status = &status[i], .p = &p[i], .r = &r[i],
                .body = body ? body->id : b3_nullBodyId, .speed = drive ? drive->speed : 0
            }, dt);
            box_route_fini(&table);
            ecs_modified(it->world, e, DriveControls);
            ecs_modified(it->world, e, RouteStatus);
        }
    }
}
