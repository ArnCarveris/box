/**
 * @file controllers/vessel.c
 * @brief Moves the vessels: each frame a pilot or the autopilot sets the controls, the vessel
 * follows its route or its controls, then it leans, rocks and takes its pose, and its linkages
 * turn.
 *
 * What a vessel is comes from the components beside its tag; without one, its step is left out.
 */

#include "controllers.h"
#include <math.h>

void box_vessel_drive_ctor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    VesselDrive *values = ptr;
    (void)ti;
    for (int32_t i = 0; i < count; i ++) {
        values[i] = (VesselDrive){ .reverse = 1, .accel = 1, .turn_response = 1 };
    }
}

float box_vessel_wrap_angle(
    float a)
{
    float w = fmodf(a + GLM_PIf, 2 * GLM_PIf);
    if (w < 0) {
        w += 2 * GLM_PIf;
    }

    return w - GLM_PIf;
}

/** Turn the pivot of a vessel by a rotation.
 *
 * @param v The vessel
 * @param angles The rotation, as Rotation has it
 * @param out Receives where the pivot is from the origin of the vessel
 */
static void box_vessel_pivot(
    const box_vessel_t *v,
    vec3 angles,
    vec3 out)
{
    mat4 m;
    glm_euler_yxz(angles, m);
    glm_mat4_mulv3(m, ECS_CONST_CAST(float*, v->drive->pivot), 0.0f, out);
}

/** Put a vessel where it starts: at the stop of its route, or without a route where its Position
 * and Rotation have it, moved by its controls.
 *
 * @param v The vessel, its state written
 * @param route The route, NULL for none
 * @param p Its Position
 * @param r Its Rotation
 */
static void box_vessel_place(
    const box_vessel_t *v,
    const box_route_t *route,
    const Position *p,
    const Rotation *r)
{
    VesselStatus *status = v->status;
    if (route) {
        vec3 at;
        float slope;
        box_autopilot_stop(v, route);
        box_route_at(route, status->distance, at, &status->heading, &slope);
        status->x = at[0];
        status->y = at[1];
        status->z = at[2];
        status->tilt[0] = v->bound ? slope : 0;
        status->tilt[1] = 0;
    } else {
        vec3 turned;
        box_vessel_pivot(v, (vec3){ r->x, r->y, r->z }, turned);
        status->mode = VesselSteered;
        status->heading = box_vessel_wrap_angle(r->y);
        status->tilt[0] = -r->x;
        status->tilt[1] = r->z;
        status->x = (float)p->x + turned[0];
        status->y = (float)p->y + turned[1] - v->drive->pivot[1];
        status->z = (float)p->z + turned[2];
    }

    status->sway = v->sway ? v->sway->stopped : 0;
    status->placed = true;
}

/** Show the motion of a vessel on its controls while the autopilot moves it.
 *
 * @param v The vessel, its controls written
 */
static void box_vessel_show(
    const box_vessel_t *v)
{
    const VesselDrive *drive = v->drive;
    const VesselStatus *status = v->status;
    float most = drive->max_speed[2];
    float turn = drive->max_turn[1];
    float grip = drive->steerage > 0 ? fmaxf(0.3f, fabsf(status->speed) / drive->steerage) : 1;
    *v->controls = (VesselControls){
        .move = { 0, 0, most > 0 ? status->speed / most : 0 },
        .turn = { 0, turn > 0 ? glm_clamp(status->spin[1] / (turn * grip), -1, 1) : 0, 0 }
    };
}

/** Lean in turns and rock, calmer at rest and calmest at the stop of a route.
 *
 * @param v The vessel, its lean, sway, pitch, roll and heave written, still without a sway
 * @param turned Heading change of the frame
 * @param dt Seconds of the frame
 */
static void box_vessel_rock(
    const box_vessel_t *v,
    float turned,
    float dt)
{
    static const VesselSway still = { 0 };
    const VesselSway *sway = v->sway ? v->sway : &still;
    VesselStatus *status = v->status;
    float rate = dt > 0 ? turned / dt : 0;
    float lean = glm_clamp(-rate * status->speed * sway->lean, -1, 1) * sway->max_lean;
    status->lean += (lean - status->lean) * fminf(1, dt * 0.7f);

    float cruise = v->drive->cruise > 0 ? v->drive->cruise : 1;
    float share = status->mode == VesselStopped
        ? sway->stopped
        : 0.35f + 0.65f * fminf(1, fabsf(status->speed) / cruise);
    status->sway += (share - status->sway) * fminf(1, dt * 0.4f);
    status->time += dt;

    float t = status->time;
    float a = status->sway;
    status->pitch = status->tilt[0] +
        a * sway->pitch * (sinf(0.55f * t) + 0.5f * sinf(0.93f * t + 1.3f));
    status->roll = status->tilt[1] + status->lean +
        a * sway->roll * (sinf(0.41f * t + 0.7f) + 0.4f * sinf(1.07f * t));
    status->heave = a * sway->heave * (sinf(0.63f * t) + 0.5f * sinf(1.21f * t + 2));
}

/** Write the pose of a vessel: the pivot at its place, turned, pitched and rolled about it.
 *
 * @param v The vessel
 * @param p The Position, written
 * @param r The Rotation, written
 */
static void box_vessel_pose(
    const box_vessel_t *v,
    Position *p,
    Rotation *r)
{
    const VesselStatus *status = v->status;
    vec3 angles = { -status->pitch, status->heading, status->roll };
    vec3 turned;
    box_vessel_pivot(v, angles, turned);

    p->x = status->x - turned[0];
    p->y = status->y + v->drive->pivot[1] + status->heave - turned[1];
    p->z = status->z - turned[2];
    r->x = angles[0];
    r->y = angles[1];
    r->z = angles[2];
}

/** Move one vessel through a frame.
 *
 * @param world The world
 * @param v The vessel
 * @param route Its route, NULL for none
 * @param p Its Position
 * @param r Its Rotation
 * @param dt Seconds of the frame
 */
static void box_vessel_move(
    ecs_world_t *world,
    const box_vessel_t *v,
    const box_route_t *route,
    Position *p,
    Rotation *r,
    float dt)
{
    VesselStatus *status = v->status;
    if (!status->placed) {
        box_vessel_place(v, route, p, r);
    }

    box_vessel_seat_update(world, v, dt);
    if (!route && status->mode != VesselSteered) {
        status->mode = VesselSteered;
        *v->controls = (VesselControls){ 0 };
    } else if (v->bound && status->mode == VesselRejoining) {
        status->mode = VesselCruising;
    }

    float heading = status->heading;
    if (status->mode == VesselRejoining) {
        box_autopilot_rejoin(world, v, route, dt);
    } else if (status->mode == VesselSteered && !v->bound) {
        box_drive_free(world, v, dt);
    } else {
        box_autopilot_ride(v, route, dt);
    }

    if (status->mode != VesselSteered) {
        box_vessel_show(v);
    }

    status->to_stop = 0;
    if (route && status->mode != VesselStopped) {
        vec3 at = { status->x, status->y, status->z };
        float here = status->mode == VesselCruising || v->bound
            ? status->distance
            : box_route_nearest(route, at);
        status->to_stop = box_route_wrap(route, box_route_waypoint(route, v->route->stop) - here);
    }

    box_vessel_rock(v, box_vessel_wrap_angle(status->heading - heading), dt);
    box_vessel_pose(v, p, r);
}

/** Move one vessel through a frame, unless it has a route without a valid path.
 *
 * @param world The world
 * @param v The vessel
 * @param p Its Position
 * @param r Its Rotation
 * @param dt Seconds of the frame
 * @return Whether it moved
 */
static bool box_vessel_update(
    ecs_world_t *world,
    const box_vessel_t *v,
    Position *p,
    Rotation *r,
    float dt)
{
    ecs_entity_t e = v->route ? v->route->path : 0;
    const Path3D *path = e && ecs_is_alive(world, e) ? ecs_get(world, e, Path3D) : NULL;
    box_route_t route;
    bool valid = box_route_init(path, &route);
    bool moves = valid || !v->route;
    if (moves) {
        box_vessel_move(world, v, valid ? &route : NULL, p, r, dt);
    }

    if (valid) {
        box_route_fini(&route);
    }

    return moves;
}

void BoxVesselUpdate(
    ecs_iter_t *it)
{
    const VesselDrive *drive = ecs_field(it, VesselDrive, 0);
    VesselControls *controls = ecs_field(it, VesselControls, 1);
    VesselStatus *status = ecs_field(it, VesselStatus, 2);
    Position *p = ecs_field(it, Position, 3);
    Rotation *r = ecs_field(it, Rotation, 4);
    const VesselRoute *route = ecs_field(it, VesselRoute, 5);
    const VesselSway *sway = ecs_field(it, VesselSway, 6);
    const VesselHull *hull = ecs_field(it, VesselHull, 7);
    const VesselSeat *seat = ecs_field(it, VesselSeat, 8);
    float dt = fminf(it->delta_time, BOX_CONTROLLER_DT_MAX);
    for (int32_t i = 0; dt > 0 && i < it->count; i ++) {
        box_vessel_t v = {
            .entity = it->entities[i],
            .drive = &drive[i],
            .route = route ? &route[i] : NULL,
            .sway = sway ? &sway[i] : NULL,
            .hull = hull ? &hull[i] : NULL,
            .seat = seat ? &seat[i] : NULL,
            .bound = route && ecs_field_is_set(it, 9),
            .controls = &controls[i],
            .status = &status[i]
        };
        if (box_vessel_update(it->world, &v, &p[i], &r[i], dt)) {
            ecs_modified(it->world, v.entity, Position);
            ecs_modified(it->world, v.entity, Rotation);
            ecs_modified(it->world, v.entity, VesselControls);
            ecs_modified(it->world, v.entity, VesselStatus);
            if (v.seat && v.status->pilot) {
                box_vessel_seat_hold(it->world, v.entity, v.seat, v.status->pilot);
            }
        }
    }
}

void BoxVesselLinkages(
    ecs_iter_t *it)
{
    const VesselLinkage *linkage = ecs_field(it, VesselLinkage, 0);
    Rotation *r = ecs_field(it, Rotation, 1);
    for (int32_t i = 0; i < it->count; i ++) {
        ecs_entity_t e = ecs_get_parent(it->world, it->entities[i]);
        while (e && !ecs_has(it->world, e, VesselControls)) {
            e = ecs_get_parent(it->world, e);
        }

        const VesselControls *controls = e ? ecs_get(it->world, e, VesselControls) : NULL;
        if (!controls) {
            continue;
        }

        int32_t axis = (int32_t)linkage[i].axis;
        float control = axis < 3 ? controls->move[axis] : controls->turn[axis - 3];
        float *angles[3] = { &r[i].x, &r[i].y, &r[i].z };
        bool changed = false;
        for (int32_t k = 0; k < 3; k ++) {
            float angle = control * linkage[i].angle[k];
            if (linkage[i].angle[k] != 0 && fabsf(*angles[k] - angle) >= 1e-6f) {
                *angles[k] = angle;
                changed = true;
            }
        }

        if (changed) {
            ecs_modified(it->world, it->entities[i], Rotation);
        }
    }
}
