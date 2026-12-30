/**
 * @file controllers/vessel.c
 * @brief The autopilot of a VesselRoute: it steers a body of the physics along a closed route with
 * its DriveControls, as a driver would, and holds it at the stop.
 */

#include "controllers.h"
#include "../physics/physics.h"
#include "../transform/transform.h"
#include <math.h>

/** Distance along the route to the stop at which a vessel is moored to it */
#define BOX_VESSEL_BERTH (3.0f)

/** Rate per second at which its moorings pull a vessel to the stop */
#define BOX_VESSEL_MOOR (0.4f)

/** Turn per radian the vessel is off its course, and per radian per second it turns slower than the
 * route does */
#define BOX_VESSEL_TURN (3.0f)
#define BOX_VESSEL_TURN_DAMP (8.0f)

/** Share of the cruising speed it is too slow by at a full move */
#define BOX_VESSEL_THROTTLE (0.1f)

/** Seconds it is held up before it backs away, and seconds it does */
#define BOX_VESSEL_STUCK (15.0f)
#define BOX_VESSEL_BACKOFF (10.0f)

/** A vessel for one frame */
typedef struct box_vessel_t {
    ecs_entity_t entity;     /**< The vessel */
    const VesselRoute *route; /**< Its route */
    const box_route_t *path; /**< The table of the path */
    DriveControls *controls; /**< What it is asked to do */
    VesselStatus *status;    /**< Its state */
    Position *p;             /**< Its position */
    Rotation *r;             /**< Its rotation */
    b3BodyId body;           /**< Its body, null while it has none */
    float speed;             /**< Its speed forward */
} box_vessel_t;

void box_vessel_route_ctor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    VesselRoute *values = ptr;
    (void)ti;
    for (int32_t i = 0; i < count; i ++) {
        values[i] = (VesselRoute){ .cruise = 5, .accel = 0.3f, .lookahead = 10 };
    }
}

/** Wrap an angle into -pi to pi.
 *
 * @param a The angle
 * @return The same direction within -pi to pi
 */
static float box_vessel_wrap_angle(
    float a)
{
    float w = fmodf(a + GLM_PIf, 2 * GLM_PIf);
    if (w < 0) {
        w += 2 * GLM_PIf;
    }

    return w - GLM_PIf;
}

/** Turn the pivot of a vessel by its rotation.
 *
 * @param v The vessel
 * @param out Receives where the pivot is from the origin of the vessel
 */
static void box_vessel_pivot(
    const box_vessel_t *v,
    vec3 out)
{
    WorldTransform t;
    box_transform_local(&(Position){0}, v->r, NULL, &t);
    glm_mat3_mulv(t.basis, ECS_CONST_CAST(float*, v->route->pivot), out);
}

/** Put a vessel at rest at the stop of its route.
 *
 * @param world The world
 * @param v The vessel
 */
static void box_vessel_place(
    ecs_world_t *world,
    const box_vessel_t *v)
{
    vec3 at, pivot;
    float heading;
    RigidBody *rb = ecs_get_mut(world, v->entity, RigidBody);
    VesselStatus *status = v->status;
    *status = (VesselStatus){
        .mode = VesselStopped, .placed = true, .wait = v->route->wait,
        .distance = box_route_waypoint(v->path, v->route->stop)
    };
    box_route_at(v->path, status->distance, at, &heading);
    *v->r = (Rotation){ 0, heading, 0 };
    box_vessel_pivot(v, pivot);
    *v->p = (Position){ at[0] - pivot[0], at[1], at[2] - pivot[2] };
    ecs_modified(world, v->entity, Position);
    ecs_modified(world, v->entity, Rotation);
    if (rb) {
        glm_vec3_zero(rb->velocity);
        glm_vec3_zero(rb->angular_velocity);
        ecs_modified(world, v->entity, RigidBody);
    }
}

/** Pull a vessel to the stop of its route, as moorings do. One that sleeps there is left alone.
 *
 * @param world The world
 * @param v The vessel
 * @param dt Seconds of the frame
 */
static void box_vessel_moor(
    const ecs_world_t *world,
    const box_vessel_t *v,
    float dt)
{
    if (b3Body_IsValid(v->body) && b3Body_IsAwake(v->body)) {
        WorldTransform buf;
        vec3 at, pull;
        float heading, rate = BOX_VESSEL_MOOR;
        ecs_entity_t parent = ecs_get_parent(world, v->entity);
        const WorldTransform *t = box_transform_world(world, parent, &buf);
        b3Vec3 speed = b3Body_GetLinearVelocity(v->body);
        b3Vec3 turn = b3Body_GetAngularVelocity(v->body);
        b3Matrix3 inertia = b3Body_GetLocalRotationalInertia(v->body);
        float mass = b3Body_GetMass(v->body), most = v->route->accel;
        box_route_at(v->path, box_route_waypoint(v->path, v->route->stop), at, &heading);
        glm_vec3_copy((vec3){ at[0] - v->status->x, 0, at[2] - v->status->z }, pull);
        if (t) {
            glm_mat3_mulv(ECS_CONST_CAST(vec3*, t->basis), pull, pull);
        }

        glm_vec3_scale(pull, rate * rate, pull);
        pull[0] = glm_clamp(pull[0] - 2 * rate * speed.x, -most, most) * mass * dt;
        pull[2] = glm_clamp(pull[2] - 2 * rate * speed.z, -most, most) * mass * dt;
        float error = box_vessel_wrap_angle(heading - v->status->heading);
        float twist = (rate * rate * error - 2 * rate * turn.y) * inertia.cy.y * dt;
        b3Body_ApplyLinearImpulseToCenter(v->body, (b3Vec3){ pull[0], 0, pull[2] }, false);
        b3Body_ApplyAngularImpulse(v->body, (b3Vec3){ 0, twist, 0 }, false);
    }
}

/** Steer a vessel to a point ahead on its route, fast enough to cruise and to come to rest at the
 * stop, and back it away from what holds it up.
 *
 * @param v The vessel, its controls and state are written
 * @param dt Seconds of the frame
 */
static void box_vessel_cruise(
    const box_vessel_t *v,
    float dt)
{
    const VesselRoute *route = v->route;
    VesselStatus *status = v->status;
    vec3 ahead, place = { status->x, (float)v->p->y, status->z };
    float here, there;
    status->distance = box_route_nearest(v->path, place, status->distance, route->lookahead);
    float left = box_route_wrap(v->path,
        box_route_waypoint(v->path, route->stop) - status->distance);
    left = left > 0 ? left : v->path->total;
    box_route_at(v->path, status->distance, ahead, &here);
    box_route_at(v->path, status->distance + route->lookahead, ahead, &there);

    float course = atan2f(ahead[0] - status->x, ahead[2] - status->z);
    float error = box_vessel_wrap_angle(course - status->heading);
    float bend = box_vessel_wrap_angle(there - here) * v->speed /
        fmaxf(route->lookahead, GLM_FLT_EPSILON);
    float rate = b3Body_IsValid(v->body) ? b3Body_GetAngularVelocity(v->body).y : 0;
    float want = fminf(route->cruise, sqrtf(2 * route->accel * left));
    float full = fmaxf(route->cruise * BOX_VESSEL_THROTTLE, GLM_FLT_EPSILON);
    v->controls->move = glm_clamp((want - v->speed) / full, -1, 1);
    v->controls->turn = glm_clamp(error * BOX_VESSEL_TURN +
        (bend - rate) * BOX_VESSEL_TURN_DAMP, -1, 1);

    bool held = v->controls->move == 1 && v->speed < full;
    status->stuck = held ? status->stuck + dt : 0;
    if (status->stuck > BOX_VESSEL_STUCK) {
        status->stuck = 0;
        status->backoff = BOX_VESSEL_BACKOFF;
    }

    if (status->backoff > 0) {
        status->backoff -= dt;
        v->controls->move = -1;
        v->controls->turn = -v->controls->turn;
    } else if (left < BOX_VESSEL_BERTH) {
        status->mode = VesselStopped;
        status->wait = route->wait;
        status->distance = box_route_waypoint(v->path, route->stop);
    }

    status->to_stop = status->mode == VesselStopped ? 0 : left;
}

/** Steer one vessel for a frame.
 *
 * @param world The world
 * @param v The vessel
 * @param dt Seconds of the frame
 */
static void box_vessel_update(
    ecs_world_t *world,
    const box_vessel_t *v,
    float dt)
{
    VesselStatus *status = v->status;
    vec3 pivot;
    if (!status->placed) {
        box_vessel_place(world, v);
    }

    box_vessel_pivot(v, pivot);
    status->x = (float)v->p->x + pivot[0];
    status->z = (float)v->p->z + pivot[2];
    status->heading = box_vessel_wrap_angle(v->r->y);
    if (v->controls->driven) {
        status->mode = VesselSteered;
        status->stuck = status->backoff = 0;
    } else if (status->mode == VesselSteered) {
        vec3 place = { status->x, (float)v->p->y, status->z };
        status->mode = VesselCruising;
        status->distance = box_route_nearest(v->path, place, 0, v->path->total);
    }

    if (status->mode == VesselStopped) {
        status->wait = fmaxf(status->wait - dt, 0);
        status->mode = status->wait > 0 ? VesselStopped : VesselCruising;
        v->controls->move = v->controls->turn = 0;
        box_vessel_moor(world, v, dt);
    } else if (status->mode == VesselCruising) {
        box_vessel_cruise(v, dt);
    }
}

void BoxVesselUpdate(
    ecs_iter_t *it)
{
    const VesselRoute *route = ecs_field(it, VesselRoute, 0);
    VesselStatus *status = ecs_field(it, VesselStatus, 1);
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
            box_vessel_update(it->world, &(box_vessel_t){
                .entity = e, .route = &route[i], .path = &table, .controls = &controls[i],
                .status = &status[i], .p = &p[i], .r = &r[i],
                .body = body ? body->id : b3_nullBodyId, .speed = drive ? drive->speed : 0
            }, dt);
            box_route_fini(&table);
            ecs_modified(it->world, e, DriveControls);
            ecs_modified(it->world, e, VesselStatus);
        }
    }
}
