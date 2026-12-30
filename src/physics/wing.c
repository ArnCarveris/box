/**
 * @file physics/wing.c
 * @brief Pushes bodies by the air or water that flows around each of their wings, tails and fins.
 */

#include "physics.h"
#include <math.h>

/** Places along the span the flow is taken at: a wing resists a roll and stalls by halves */
#define BOX_PHYSICS_WING_PLACES (4)

/** Lift coefficient a wing stalls at */
#define BOX_PHYSICS_WING_LIFT (1.3f)

/** Greatest angle in radians to the flow a wing stalls at, for short ones */
#define BOX_PHYSICS_WING_STALL (0.6f)

/** Radians past the stall over which a wing becomes a flat plate */
#define BOX_PHYSICS_WING_BREAK (0.15f)

/** Share of the lift of a wing of the same size with the best shape that has the same drag */
#define BOX_PHYSICS_WING_SHAPE (0.8f)

/** Height over which a wet wing gets from the air into the water */
#define BOX_PHYSICS_WING_DIP (0.35f)

/** A Wing and what flows around it */
typedef struct box_wing_flow_t {
    const Wing *wing;               /**< The Wing */
    const DriveControls *controls;  /**< The controls of the body, NULL for none */
    const ecs_world_t *world;       /**< The world */
    ecs_entity_t root;              /**< The entity of the body */
    b3BodyId body;                  /**< The body */
    b3Transform place;              /**< Pose of the wing on the body */
    b3Vec3 wash;                    /**< Flow the propeller adds, in the frame of the wing */
} box_wing_flow_t;

/** Get the coefficients of the lift and drag of a wing: of a thin airfoil of a finite span up to
 * the stall, of a flat plate past it.
 *
 * @param angle Angle of attack, all the way around
 * @param aspect Span of the wing by its chord
 * @param lift Receives the coefficient of the lift
 * @param drag Receives the one of the drag that comes with it
 * @return How far it is stalled, from 0 to 1
 */
static float box_wing_coefficients(
    float angle,
    float aspect,
    float *lift,
    float *drag)
{
    float slope = 2 * GLM_PIf * aspect / (aspect + 2), smooth = slope * angle;
    float stall = fminf(BOX_PHYSICS_WING_LIFT / slope, BOX_PHYSICS_WING_STALL);
    float result = glm_smoothstep(stall, stall + BOX_PHYSICS_WING_BREAK, fabsf(angle));
    float induced = smooth * smooth / (GLM_PIf * BOX_PHYSICS_WING_SHAPE * aspect);
    float plate = sinf(angle);
    *lift = smooth + (sinf(2 * angle) - smooth) * result;
    *drag = induced + (2 * plate * plate - induced) * result;

    return result;
}

float box_physics_foil(
    float up,
    float ahead,
    float pitch,
    float aspect,
    float still,
    float mass,
    b3Vec3 *out)
{
    float lift, drag, push = mass / 2 * hypotf(up, ahead);
    float stalled = box_wing_coefficients(atan2f(-up, ahead) + pitch, aspect, &lift, &drag);
    drag += still;
    *out = (b3Vec3){ 0, push * (lift * ahead - drag * up), -push * (lift * up + drag * ahead) };

    return stalled;
}

ecs_entity_t box_physics_part_of(
    const ecs_world_t *world,
    ecs_entity_t e,
    b3BodyId *id,
    b3Transform *out)
{
    ecs_entity_t root = box_physics_body_above(world, e);
    const RigidBody *kind = root ? ecs_get(world, root, RigidBody) : NULL;
    while (kind && kind->kind == RigidBodyNone) {
        root = box_physics_body_above(world, root);
        kind = root ? ecs_get(world, root, RigidBody) : NULL;
    }

    const PhysicsBody *body = root ? ecs_get(world, root, PhysicsBody) : NULL;
    b3WorldTransform from, to;
    bool found = body && b3Body_IsValid(body->id) && box_physics_pose(world, root, &from) &&
        box_physics_pose(world, e, &to);
    if (found) {
        *id = body->id;
        *out = b3InvMulWorldTransforms(from, to);
    }

    return found ? root : 0;
}

/** Get how much of a push a body takes over a step, as the push gets weaker while the body gives
 * way to it.
 *
 * @param id The body
 * @param at Point of the push on the body
 * @param way Direction of the push in the world
 * @param give Loss of force by the speed of the body along it, times the seconds of the step
 * @return The share, from 0 to 1
 */
static float box_wing_give(
    b3BodyId id,
    b3Vec3 at,
    b3Vec3 way,
    float give)
{
    b3Vec3 arm = b3Body_GetWorldVector(id, b3Sub(at, b3Body_GetLocalCenter(id)));
    b3Vec3 turn = b3Cross(arm, way);
    float light = b3Body_GetInverseMass(id) +
        b3Dot(turn, b3MulMV(b3Body_GetWorldInverseRotationalInertia(id), turn));

    return 1 / (1 + give * light);
}

/** Push a body by the flow around a part of a wing. The next part sees what this one did.
 *
 * @param flow The wing
 * @param x Middle of the part along the span
 * @param dt Seconds of the step
 */
static void box_wing_push(
    const box_wing_flow_t *flow,
    float x,
    float dt)
{
    const Wing *wing = flow->wing;
    b3Vec3 at = b3TransformPoint(flow->place, (b3Vec3){ x, 0, 0 }), force;
    b3Quat q = b3MulQuat(b3Body_GetTransform(flow->body).q, flow->place.q);
    b3Vec3 v = b3Add(flow->wash,
        b3InvRotateVector(q, b3Body_GetLocalPointVelocity(flow->body, at)));
    float mass = wing->span * wing->chord / BOX_PHYSICS_WING_PLACES *
        box_physics_density(flow->world, flow->root, wing->wet,
            b3Body_GetWorldPoint(flow->body, at).y, BOX_PHYSICS_WING_DIP);
    float flap = 0, aspect = wing->span / wing->chord;
    if (flow->controls) {
        flap = glm_clamp(flow->controls->turn, -1, 1) * (x > 0 ? -wing->turn : wing->turn) +
            glm_clamp(flow->controls->lift, -1, 1) * wing->lift +
            glm_clamp(flow->controls->yaw, -1, 1) * wing->yaw;
    }

    float stalled = box_physics_foil(v.y, v.z, flap, aspect, wing->drag, mass, &force);
    at = b3TransformPoint(flow->place, (b3Vec3){ x, 0, wing->chord * (1 - stalled) / 4 });
    float give = GLM_PIf * aspect / (aspect + 2) * mass * hypotf(v.y, v.z) * dt;
    float share = box_wing_give(flow->body, at, b3RotateVector(q, b3Vec3_axisY), give);
    b3Body_ApplyLinearImpulse(flow->body, b3RotateVector(q, b3MulSV(share * dt, force)),
        b3Body_GetWorldPoint(flow->body, at), false);
}

/** Push the body above a Wing by the flow around it.
 *
 * @param world The world
 * @param e The entity of the wing
 * @param wing The Wing
 * @param dt Seconds of the step
 */
static void box_wing_fly(
    const ecs_world_t *world,
    ecs_entity_t e,
    const Wing *wing,
    float dt)
{
    box_wing_flow_t flow = { .wing = wing, .world = world };
    flow.root = box_physics_part_of(world, e, &flow.body, &flow.place);
    if (flow.root && b3Body_IsAwake(flow.body) && wing->span > 0 && wing->chord > 0) {
        float wash = wing->wash * ecs_get(world, flow.root, PhysicsBody)->wash;
        flow.controls = ecs_get(world, flow.root, DriveControls);
        flow.wash = b3InvRotateVector(flow.place.q, (b3Vec3){ 0, 0, wash });
        for (int32_t i = 0; i < BOX_PHYSICS_WING_PLACES; i ++) {
            float x = ((float)i + 0.5f) / BOX_PHYSICS_WING_PLACES - 0.5f;
            box_wing_push(&flow, wing->span * x, dt);
        }
    }
}

void box_physics_wings_push(
    const ecs_world_t *world,
    const ecs_query_t *wings,
    float dt)
{
    ecs_iter_t it = ecs_query_iter(world, wings);
    while (ecs_query_next(&it)) {
        const Wing *wing = ecs_field(&it, Wing, 0);
        for (int32_t i = 0; i < it.count; i ++) {
            box_wing_fly(world, it.entities[i], &wing[i], dt);
        }
    }
}
