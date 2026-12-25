/**
 * @file controllers/autopilot.c
 * @brief The autopilot of a vessel with a route: it waits at the stop, cruises, brakes to rest on
 * the stop, and steers back onto the route from off it.
 */

#include "controllers.h"
#include <math.h>

/** Distance from the stop within which a braking vessel is at rest on it */
#define BOX_AUTOPILOT_ARRIVE (0.03f)

/** Distance from the route and heading error within which a rejoining vessel is on it */
#define BOX_AUTOPILOT_ON_ROUTE (3.0f)
#define BOX_AUTOPILOT_ON_HEADING (0.15f)

/** Rate per second at which the place off the route left by rejoining it eases away */
#define BOX_AUTOPILOT_SETTLE (0.5f)

/** Move control of the autopilot rejoining the route, and backing away from a bump */
#define BOX_AUTOPILOT_REJOIN (0.6f)
#define BOX_AUTOPILOT_BACKOFF (-0.4f)

void box_vessel_route_ctor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    VesselRoute *values = ptr;
    (void)ti;
    for (int32_t i = 0; i < count; i ++) {
        values[i] = (VesselRoute){ .yaw_response = 2.5f, .lookahead = 10 };
    }
}

void box_autopilot_stop(
    const box_vessel_t *v,
    const box_route_t *route)
{
    VesselStatus *status = v->status;
    status->distance = box_route_waypoint(route, v->route->stop);
    glm_vec3_zero(status->offset);
    status->speed = 0;
    status->mode = VesselStopped;
    status->wait = v->route->wait;
}

/** Ease the tilt a vessel is steered to back to level, or to the slope its route holds it at.
 *
 * @param v The vessel, its tilt written
 * @param slope The slope, nose up
 * @param dt Seconds of the frame
 */
static void box_autopilot_level(
    const box_vessel_t *v,
    float slope,
    float dt)
{
    VesselStatus *status = v->status;
    float ease = fminf(1, v->route->yaw_response * dt);
    status->tilt[0] += (slope - status->tilt[0]) * ease;
    status->tilt[1] -= status->tilt[1] * ease;
    status->spin[0] = 0;
    status->spin[2] = 0;
}

/** Keep the pivot on the route, apart from an offset left by rejoining it that eases away, and
 * turn the heading toward the tangent with the spring.
 *
 * @param v The vessel, its place, heading, tilt and turn rate written
 * @param route The route
 * @param dt Seconds of the frame
 */
static void box_autopilot_follow(
    const box_vessel_t *v,
    const box_route_t *route,
    float dt)
{
    VesselStatus *status = v->status;
    vec3 at;
    float target;
    float slope;
    box_route_at(route, status->distance, at, &target, &slope);

    glm_vec3_scale(status->offset, expf(-BOX_AUTOPILOT_SETTLE * dt), status->offset);
    status->x = at[0] + status->offset[0];
    status->y = at[1] + status->offset[1];
    status->z = at[2] + status->offset[2];
    status->slide = 0;
    status->climb = 0;

    float k = v->route->yaw_response;
    float error = box_vessel_wrap_angle(target - status->heading);
    status->spin[1] += (k * k * error - 2 * k * status->spin[1]) * dt;
    status->heading = box_vessel_wrap_angle(status->heading + status->spin[1] * dt);
    box_autopilot_level(v, v->bound ? slope : 0, dt);
}

/** Drive along the route: speed up to the cruising speed and brake to rest at the stop.
 *
 * @param v The vessel
 * @param route The route
 * @param dt Seconds of the frame
 */
static void box_autopilot_cruise(
    const box_vessel_t *v,
    const box_route_t *route,
    float dt)
{
    const VesselDrive *drive = v->drive;
    VesselStatus *status = v->status;
    float stop = box_route_waypoint(route, v->route->stop);
    float left = box_route_wrap(route, stop - status->distance);
    if (left <= 0) {
        left = route->total;
    }

    float brake = 1.2f * drive->accel;
    float most = 1.5f * drive->accel;
    float want = fminf(drive->cruise, sqrtf(2 * brake * left));
    float speed = fmaxf(0, status->speed);
    if (want >= speed) {
        speed = fminf(want, speed + drive->accel * dt);
    } else {
        speed = fmaxf(want, speed - most * dt);
    }

    float ds = fminf(speed * dt, left);
    status->speed = speed;
    status->distance = box_route_wrap(route, status->distance + ds);
    if (left - ds < BOX_AUTOPILOT_ARRIVE) {
        box_autopilot_stop(v, route);
    }
}

void box_autopilot_ride(
    const box_vessel_t *v,
    const box_route_t *route,
    float dt)
{
    const VesselDrive *drive = v->drive;
    VesselStatus *status = v->status;
    if (status->mode == VesselStopped) {
        status->speed = 0;
        status->wait = fmaxf(0, status->wait - dt);
        status->mode = status->wait > 0 ? VesselStopped : VesselCruising;
    } else if (status->mode == VesselCruising) {
        box_autopilot_cruise(v, route, dt);
    } else {
        float step = 1.5f * drive->accel * dt;
        float forward = glm_clamp(v->controls->move[2], -drive->reverse, 1);
        float want = forward * drive->max_speed[2];
        status->speed += glm_clamp(want - status->speed, -step, step);
        status->distance = box_route_wrap(route, status->distance + status->speed * dt);
    }

    box_autopilot_follow(v, route, dt);
}

void box_autopilot_rejoin(
    ecs_world_t *world,
    const box_vessel_t *v,
    const box_route_t *route,
    float dt)
{
    VesselStatus *status = v->status;
    VesselControls *controls = v->controls;
    bool climbs = v->drive->max_speed[1] > 0;
    vec3 place = { status->x, status->y, status->z };
    vec3 ahead, on;
    float heading;
    float near = box_route_nearest(route, place);
    box_route_at(route, near + v->route->lookahead, ahead, &heading, NULL);

    float want = atan2f(ahead[0] - status->x, ahead[2] - status->z);
    float error = box_vessel_wrap_angle(want - status->heading);
    *controls = (VesselControls){ .move = { 0, 0, BOX_AUTOPILOT_REJOIN } };
    controls->turn[1] = glm_clamp(error * 3, -1, 1);
    controls->move[1] = climbs ? glm_clamp(ahead[1] - status->y, -1, 1) : 0;
    if (status->backoff > 0) {
        status->backoff -= dt;
        controls->move[2] = BOX_AUTOPILOT_BACKOFF;
        controls->turn[1] = -controls->turn[1];
    }

    box_autopilot_level(v, 0, dt);
    box_drive_free(world, v, dt);

    glm_vec3_copy((vec3){ status->x, status->y, status->z }, place);
    near = box_route_nearest(route, place);
    box_route_at(route, near, on, &heading, NULL);

    vec3 off;
    glm_vec3_sub(place, on, off);
    float height = climbs ? off[1] : 0;
    float distance = sqrtf(off[0] * off[0] + off[2] * off[2] + height * height);
    float turn = fabsf(box_vessel_wrap_angle(heading - status->heading));
    if (distance < BOX_AUTOPILOT_ON_ROUTE && turn < BOX_AUTOPILOT_ON_HEADING) {
        status->mode = VesselCruising;
        status->distance = near;
        status->backoff = 0;
        glm_vec3_copy(off, status->offset);
    }
}
