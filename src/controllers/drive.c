/**
 * @file controllers/drive.c
 * @brief The free motion of a vessel along and about its axes, as its controls ask and its drive
 * can, with its hull kept off what is around it.
 */

#include "controllers.h"
#include <math.h>

/** How far a shape may reach above the bottom of a hull that moves over it */
#define BOX_DRIVE_CLEARANCE (0.3f)

/** Share of its speed a vessel keeps, the other way, when it runs into something */
#define BOX_DRIVE_BUMP (-0.2f)

/** Seconds the autopilot backs away after a bump */
#define BOX_DRIVE_BACKOFF (3.0f)

/** Steepest tilt up or down in radians.
 * shortcut: Euler angles, so no loops and a banked vessel turns level; integrate a quaternion for
 * aerobatics */
#define BOX_DRIVE_TILT_MAX (1.5f)

/** Ease a speed toward what a control asks for.
 *
 * @param speed The speed
 * @param target The speed asked for
 * @param step Most change of the frame
 * @return The new speed
 */
static float box_drive_ease(
    float speed,
    float target,
    float step)
{
    return speed + glm_clamp(target - speed, -step, step);
}

/** Follow the controls with the speeds, the turn rates and the tilt.
 *
 * @param v The vessel, its state written but its place and heading
 * @param dt Seconds of the frame
 */
static void box_drive_respond(
    const box_vessel_t *v,
    float dt)
{
    const VesselDrive *drive = v->drive;
    const VesselControls *controls = v->controls;
    VesselStatus *status = v->status;
    float step = drive->accel * 1.5f * dt;
    status->slide = box_drive_ease(status->slide, controls->move[0] * drive->max_speed[0], step);
    status->climb = box_drive_ease(status->climb, controls->move[1] * drive->max_speed[1], step);
    float forward = glm_clamp(controls->move[2], -drive->reverse, 1);
    status->speed = box_drive_ease(status->speed, forward * drive->max_speed[2], step);

    float grip = drive->steerage > 0 ? glm_clamp(status->speed / drive->steerage, -1, 1) : 1;
    float ease = fminf(1, dt * drive->turn_response);
    for (int32_t i = 0; i < 3; i ++) {
        float target = controls->turn[i] * drive->max_turn[i] * grip;
        status->spin[i] += (target - status->spin[i]) * ease;
    }

    status->tilt[0] = glm_clamp(status->tilt[0] - status->spin[0] * dt, -BOX_DRIVE_TILT_MAX,
        BOX_DRIVE_TILT_MAX);
    status->tilt[1] = box_vessel_wrap_angle(status->tilt[1] + status->spin[2] * dt);
}

/** Find where the speeds take a vessel in a frame, level.
 *
 * @param status The state
 * @param heading The heading it moves at
 * @param y Height of its frame, with the heave
 * @param dt Seconds of the frame
 * @param out Receives the place
 */
static void box_drive_ahead(
    const VesselStatus *status,
    float heading,
    float y,
    float dt,
    vec3 out)
{
    float forward = cosf(status->tilt[0]) * status->speed;
    float s = sinf(heading);
    float c = cosf(heading);
    out[0] = status->x + (s * forward + c * status->slide) * dt;
    out[1] = y;
    out[2] = status->z + (c * forward - s * status->slide) * dt;
}

/** Move level, and turn. A turn into something goes straight on, and running into it stops the
 * vessel with a bump. Pressed against it, the hull still swings in place, so it can steer off.
 *
 * @param world The world
 * @param v The vessel, its place in x and z, heading and speeds written
 * @param dt Seconds of the frame
 */
static void box_drive_level(
    ecs_world_t *world,
    const box_vessel_t *v,
    float dt)
{
    VesselStatus *status = v->status;
    float y = status->y + status->heave;
    float h = status->heading + status->spin[1] * dt;
    vec3 here = { status->x, y, status->z };
    vec3 next, along;
    box_drive_ahead(status, h, y, dt, next);
    box_drive_ahead(status, status->heading, y, dt, along);

    bool moves = next[0] != here[0] || next[2] != here[2] || h != status->heading;
    bool check = moves && v->hull && v->hull->outline;
    float gap = BOX_DRIVE_CLEARANCE;
    int32_t now = check ? box_vessel_blocked(world, v, here, status->heading, gap) : 0;
    int32_t turned = check ? box_vessel_blocked(world, v, next, h, gap) : 0;
    bool turn = !check || turned == 0 || (now > 0 && turned <= now);
    int32_t ahead = turn ? 0 : box_vessel_blocked(world, v, along, status->heading, gap);
    bool straight = !turn && (ahead == 0 || (now > 0 && ahead <= now));
    int32_t spun = turn || straight ? 0 : box_vessel_blocked(world, v, here, h, gap);
    bool spin = !turn && !straight && (spun == 0 || (now > 0 && spun <= now));

    if (turn || spin) {
        status->heading = box_vessel_wrap_angle(h);
    } else {
        status->spin[1] = 0;
    }

    if (turn || straight) {
        status->x = turn ? next[0] : along[0];
        status->z = turn ? next[2] : along[2];
    } else {
        status->speed *= BOX_DRIVE_BUMP;
        status->slide *= BOX_DRIVE_BUMP;
        status->bumps ++;
        if (!status->pilot) {
            status->backoff = BOX_DRIVE_BACKOFF;
        }
    }
}

/** Rise or fall, up to what is above the hull and down to what it comes to rest on.
 *
 * @param world The world
 * @param v The vessel, its height and climb written
 * @param dt Seconds of the frame
 */
static void box_drive_rise(
    ecs_world_t *world,
    const box_vessel_t *v,
    float dt)
{
    VesselStatus *status = v->status;
    float rise = (status->climb + sinf(status->tilt[0]) * status->speed) * dt;
    float y = status->y + status->heave;
    vec3 here = { status->x, y, status->z };
    vec3 next = { status->x, y + rise, status->z };
    bool check = rise != 0 && v->hull && v->hull->outline;
    int32_t ahead = check ? box_vessel_blocked(world, v, next, status->heading, 0) : 0;
    bool out = ahead > 0 && rise > 0 &&
        ahead <= box_vessel_blocked(world, v, here, status->heading, 0);
    if (ahead > 0 && !out) {
        status->climb = 0;
    } else {
        status->y += rise;
    }
}

void box_drive_free(
    ecs_world_t *world,
    const box_vessel_t *v,
    float dt)
{
    box_drive_respond(v, dt);
    box_drive_level(world, v, dt);
    box_drive_rise(world, v, dt);
}
