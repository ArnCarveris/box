/**
 * @file controllers/grab.c
 * @brief Picks up a rigid body in front of a first person controller, carries it and throws it.
 *
 * The body stays a part of the simulation: every frame it gets the velocity that takes it to where
 * it is carried, so it still stops at walls and pushes what it hits. The carrier and the body go
 * through a warp one after the other: in between, the body is held through the opening.
 */

#include "controllers.h"
#include "mover_space.h"
#include "../portal/portal.h"
#include <math.h>

/** Distance from the eye within which a constructed Grabber picks up */
#define BOX_GRAB_REACH (3.0f)

/** Speed a constructed Grabber throws with after the full charge */
#define BOX_GRAB_SPEED (18.0f)

/** Seconds a constructed Grabber takes to charge */
#define BOX_GRAB_TIME (1.0f)

/** Share of the way to where it is carried that a body moves per second */
#define BOX_GRAB_RATE (15.0f)

/** Greatest speed a body is carried with, on top of that of its carrier */
#define BOX_GRAB_CARRY (12.0f)

/** Gap between a carried body and its carrier */
#define BOX_GRAB_GAP (0.4f)

void box_grabber_ctor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    (void)ti;
    Grabber *values = ptr;
    for (int32_t i = 0; i < count; i ++) {
        values[i] = (Grabber){
            .reach = BOX_GRAB_REACH, .speed = BOX_GRAB_SPEED, .time = BOX_GRAB_TIME
        };
    }
}

/** Get the Box3D body of an entity that can be carried.
 *
 * @param world The world
 * @param e The entity, 0 for none
 * @return The body, null when there is none or it is not dynamic
 */
static b3BodyId box_grab_body(
    const ecs_world_t *world,
    ecs_entity_t e)
{
    const PhysicsBody *body = e && ecs_is_alive(world, e) ? ecs_get(world, e, PhysicsBody) : NULL;
    bool result = body && b3Body_IsValid(body->id) &&
        b3Body_GetType(body->id) == b3_dynamicBody;

    return result ? body->id : b3_nullBodyId;
}

/** Get half the diagonal of the bounds of a body.
 *
 * @param id The body
 * @return The distance
 */
static float box_grab_size(
    b3BodyId id)
{
    b3AABB box = b3Body_ComputeAABB(id);

    return b3Distance(box.upperBound, box.lowerBound) * 0.5f;
}

/** Find the dynamic body in front of an eye. For a wheel it is the body the wheel is on.
 *
 * @param world The world
 * @param e The entity of the eye
 * @param eye The eye
 * @param forward Where it looks
 * @param grabber The Grabber, with its reach and the mass it lifts
 * @return The entity of the body, 0 for none
 */
static ecs_entity_t box_grab_find(
    ecs_world_t *world,
    ecs_entity_t e,
    const Position *eye,
    const vec3 forward,
    const Grabber *grabber)
{
    float reach = grabber->reach;
    box_mover_space_t space;
    b3RayResult ray = {0};
    ecs_entity_t result = 0;
    if (box_mover_space_find(world, e, eye, &space)) {
        b3Vec3 ahead = { forward[0] * reach, forward[1] * reach, forward[2] * reach };
        ray = b3World_CastRayClosest(space.world, box_mover_space_enter(&space, eye),
            b3InvRotateVector(space.frame.q, ahead), box_physics_solid_filter());
    }

    if (ray.hit) {
        b3BodyId id = b3Shape_GetBody(ray.shapeId);
        ecs_iter_t it = ecs_each(world, PhysicsBody);
        while (ecs_each_next(&it)) {
            const PhysicsBody *bodies = ecs_field(&it, PhysicsBody, 0);
            for (int32_t i = 0; i < it.count; i ++) {
                result = B3_ID_EQUALS(bodies[i].id, id) ? it.entities[i] : result;
            }
        }
    }

    if (result && ecs_has(world, result, Wheel)) {
        ecs_entity_t above = box_physics_body_above(world, result);
        result = above ? above : result;
    }

    b3BodyId id = box_grab_body(world, result);
    bool light = B3_IS_NON_NULL(id) &&
        (grabber->mass <= 0 || b3Body_GetMass(id) <= grabber->mass);

    return light ? result : 0;
}

/** Charge a throw while Throw is held and tell when it is let go of.
 *
 * @param grabber The Grabber, its charge is written
 * @param in The input of the frame
 * @param dt Seconds the frame took
 * @return Whether to throw now
 */
static bool box_grab_charge(
    Grabber *grabber,
    const box_controller_input_t *in,
    float dt)
{
    bool held = in->held[BoxControllerThrow];
    bool result = grabber->charge > 0 && !held;
    if (held && (grabber->charge > 0 || in->pressed[BoxControllerThrow])) {
        grabber->charge = grabber->time > dt ?
            fminf(grabber->charge + dt / grabber->time, 1) : 1;
    }

    return result;
}

/** Joints of a thrown body at most */
#define BOX_GRAB_JOINTS (16)

/** Throw a body with all that is joined to it, so that a limb takes the rest along.
 *
 * @param id The body
 * @param from The joined body it was reached from, null for the first
 * @param v The velocity
 */
static void box_grab_throw(
    b3BodyId id,
    b3BodyId from,
    b3Vec3 v)
{
    b3JointId joints[BOX_GRAB_JOINTS];
    int32_t count = b3Body_GetJoints(id, joints, BOX_GRAB_JOINTS);
    b3Body_SetLinearVelocity(id, v);
    for (int32_t i = 0; i < count; i ++) {
        b3BodyId a = b3Joint_GetBodyA(joints[i]), b = b3Joint_GetBodyB(joints[i]);
        b3BodyId next = B3_ID_EQUALS(a, id) ? b : a;
        if (!B3_ID_EQUALS(next, from)) {
            box_grab_throw(next, id, v);
        }
    }
}

/** Take what a carrier holds a body with through the warp between the two, while only one of them
 * has passed it.
 *
 * @param world The world
 * @param e The carrier
 * @param held The body
 * @param eye The eye of the carrier, written
 * @param forward Where it looks, written
 * @param velocity Its velocity, written
 */
static void box_grab_through(
    ecs_world_t *world,
    ecs_entity_t e,
    ecs_entity_t held,
    Position *eye,
    vec3 forward,
    vec3 velocity)
{
    bool actors = ecs_has(world, e, PortalActor) && ecs_has(world, held, PortalActor);
    const box_portal_index_t *index = actors ? box_portal_index(world) : NULL;
    if (index) {
        int32_t from = box_sector_index_of(index->sector, ecs_get_target(world, e, InSector, 0));
        int32_t to = box_sector_index_of(index->sector, ecs_get_target(world, held, InSector, 0));
        const box_portal_portal_t *p = from == to ? NULL : box_portal_index_warp_between(index,
            from, to, (vec3){ (float)eye->x, (float)eye->y, (float)eye->z });
        if (p) {
            double at[3];
            box_portal_warp_point(&p->warp, &eye->x, at);
            *eye = (Position){ at[0], at[1], at[2] };
            box_portal_warp_vector(&p->warp, forward, forward);
            box_portal_warp_vector(&p->warp, velocity, velocity);
        }
    }
}

void box_grab_update(
    ecs_world_t *stage,
    ecs_entity_t e,
    const FirstPersonController *fp,
    const box_controller_input_t *in,
    const Position *eye,
    const Rotation *r,
    float dt)
{
    ecs_world_t *world = ECS_CONST_CAST(ecs_world_t*, ecs_get_world(stage));
    Grabber *grabber = ecs_get_mut(world, e, Grabber);
    if (!grabber) {
        goto done;
    }

    Grabber last = *grabber;
    b3BodyId id = box_grab_body(world, fp->seat ? 0 : grabber->held);
    bool grab = in->pressed[BoxControllerGrab] && !fp->seat;
    WorldTransform view;
    vec3 forward;
    box_transform_local(&(Position){0}, r, NULL, &view);
    glm_vec3_negate_to(view.basis[2], forward);
    if (B3_IS_NULL(id)) {
        grabber->held = grab ? box_grab_find(world, e, eye, forward, grabber) : 0;
        grabber->charge = 0;
        id = box_grab_body(world, grabber->held);
    } else if (grab) {
        id = b3_nullBodyId;
    }

    if (B3_IS_NON_NULL(id)) {
        box_mover_space_t space;
        Position from = *eye;
        vec3 speed;
        glm_vec3_copy(ECS_CONST_CAST(float*, fp->velocity), speed);
        box_grab_through(world, e, grabber->held, &from, forward, speed);
        box_mover_space_get(world, ecs_get(world, grabber->held, PhysicsBody)->spaces[0], &space);
        float size = box_grab_size(id);
        float distance = fp->radius + BOX_GRAB_GAP + size;
        b3Vec3 ahead = b3InvRotateVector(space.frame.q,
            (b3Vec3){ forward[0], forward[1], forward[2] });
        b3Vec3 own = b3InvRotateVector(space.frame.q,
            (b3Vec3){ speed[0], speed[1], speed[2] });
        b3Pos at = b3OffsetPos(box_mover_space_enter(&space, &from), b3MulSV(distance, ahead));
        b3Vec3 way = b3SubPos(at, b3Body_GetWorldCenter(id));
        bool thrown = box_grab_charge(grabber, in, dt);
        float away = b3Length(way);
        b3Vec3 v = thrown ? b3MulSV(grabber->speed * grabber->charge, ahead) :
            b3MulSV(fminf(BOX_GRAB_RATE, BOX_GRAB_CARRY / fmaxf(away, 1e-3f)), way);
        b3Body_SetAwake(id, true);
        if (thrown) {
            box_grab_throw(id, b3_nullBodyId, b3Add(v, own));
        } else {
            b3Body_SetLinearVelocity(id, b3Add(v, own));
        }

        b3Body_SetAngularVelocity(id, b3Vec3_zero);
        id = thrown || away > grabber->reach + distance ? b3_nullBodyId : id;
    }

    if (B3_IS_NULL(id)) {
        grabber->held = 0;
        grabber->charge = 0;
    }

    if (last.held != grabber->held || last.charge != grabber->charge) {
        ecs_modified(stage, e, Grabber);
    }

done:
    return;
}
