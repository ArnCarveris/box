/**
 * @file controllers/mover.c
 * @brief Moves the body of a controller among the rigid bodies, with the character mover of Box3D.
 *
 * The capsule starts at the step height above the feet, so that it passes over ledges, and a probe
 * below it finds the ground that the feet are put on.
 */

#include "controllers.h"
#include "mover_space.h"
#include <float.h>
#include <math.h>

/** Greatest force a body pushes a dynamic body with, enough for a crate but not for a car */
#define BOX_MOVER_FORCE (500.0f)

/** Planes a move keeps at the most, as many as Box3D finds on one shape, such as a whole room */
#define BOX_MOVER_PLANES (64)

/** Times a move is solved against the planes around it at the most */
#define BOX_MOVER_ITERATIONS (5)

/** Distance below which a move is done, and which counts as no motion */
#define BOX_MOVER_EPS (1e-5f)

/** Overlap a body may have and still fit, more than the solver leaves */
#define BOX_MOVER_FIT (0.02f)

/** Radius of the first probe of the ground, thin to find the height right below */
#define BOX_MOVER_PROBE (0.01f)

/** Distance below the feet the ground still holds them at */
#define BOX_MOVER_SKIN (0.01f)

/** Upward component of a normal up to which it is turned into that of a wall. The capsule is above
 * the step height, so what it touches is no floor, unless it is right below */
#define BOX_MOVER_LEDGE (0.95f)

/** Distance below the feet within which a body counts as ground that will catch them */
#define BOX_MOVER_DEPTH (10000.0f)

/** Rise per unit walked of the steepest walkable slope, with a margin: the rest is a step */
#define BOX_MOVER_SLOPE (1.05f)

/** State of one move */
typedef struct box_mover_t {
    b3WorldId world;    /**< The Box3D world */
    box_mover_space_t space; /**< The same with its frame, which the move is in */
    b3BodyId own;       /**< Body of the controlled entity itself, which is ignored */
    b3BodyId held;      /**< Body it carries with a Grabber, which is ignored */
    b3Capsule capsule;  /**< The capsule relative to the feet */
    bool upright;       /**< Surfaces too steep to stand on block like walls */
    b3CollisionPlane planes[BOX_MOVER_PLANES]; /**< What the capsule touches, for the solver */
    b3PlaneResult touched[BOX_MOVER_PLANES];   /**< The same planes as Box3D found them */
    b3BodyId bodies[BOX_MOVER_PLANES];         /**< The bodies of the planes */
    int32_t count;      /**< Number of planes */
} box_mover_t;

/** Ground below a body */
typedef struct box_mover_ground_t {
    const box_mover_t *mover; /**< The move */
    bool hit;                 /**< There is any */
    b3Pos point;              /**< Where it was hit */
    b3BodyId body;            /**< The body that was hit */
    float up;                 /**< Upward component of its normal */
} box_mover_ground_t;

/** Prepare a move.
 *
 * @param world The world
 * @param body The body
 * @param feet The bottom of the body
 * @param m The move, written
 * @return The feet in the frame of the space of the body
 */
static b3Pos box_mover_init(
    ecs_world_t *world,
    const box_controller_body_t *body,
    const Position *feet,
    box_mover_t *m)
{
    Position center = { feet->x, feet->y + (double)body->radius, feet->z };
    const PhysicsBody *own = ecs_get(world, body->entity, PhysicsBody);
    const Grabber *grabber = ecs_get(world, body->entity, Grabber);
    const PhysicsBody *held = grabber && grabber->held && ecs_is_alive(world, grabber->held) ?
        ecs_get(world, grabber->held, PhysicsBody) : NULL;
    float low = body->step + body->radius;
    float high = fmaxf(body->height - body->radius, low);
    *m = (box_mover_t){
        .own = own ? own->id : b3_nullBodyId,
        .held = held ? held->id : b3_nullBodyId,
        .capsule = { { 0, low, 0 }, { 0, high, 0 }, body->radius },
        .upright = body->upright
    };
    box_mover_space_find(world, body->entity, &center, &m->space);
    m->world = m->space.world;

    return box_mover_space_enter(&m->space, feet);
}

/** Accept the shapes that are not of the controlled entity itself or carried by it.
 *
 * @param shape The shape
 * @param ctx The move
 * @return Whether the shape blocks the body
 */
static bool box_mover_filter(
    b3ShapeId shape,
    void *ctx)
{
    const box_mover_t *m = ctx;
    b3BodyId body = b3Shape_GetBody(shape);

    return !B3_ID_EQUALS(body, m->own) && !B3_ID_EQUALS(body, m->held);
}

/** Keep the planes of a shape the capsule touches. One that is too steep to stand on, or is above
 * the step height, becomes a wall, so that walking into it does not lift the body.
 *
 * @param shape The shape
 * @param found The planes
 * @param count The number of planes
 * @param ctx The move
 * @return true to go on
 */
static bool box_mover_touch(
    b3ShapeId shape,
    const b3PlaneResult *found,
    int count,
    void *ctx)
{
    box_mover_t *m = ctx;
    for (int32_t i = 0; box_mover_filter(shape, m) && i < count &&
        m->count < BOX_MOVER_PLANES; i ++)
    {
        b3Plane plane = found[i].plane;
        float flat = hypotf(plane.normal.x, plane.normal.z);
        if (m->upright && plane.normal.y > 0 && plane.normal.y < BOX_MOVER_LEDGE) {
            plane.normal = (b3Vec3){ plane.normal.x / flat, 0, plane.normal.z / flat };
            plane.offset /= flat;
        }

        m->touched[m->count] = found[i];
        m->bodies[m->count] = b3Shape_GetBody(shape);
        m->planes[m->count ++] = (b3CollisionPlane){
            .plane = plane, .pushLimit = FLT_MAX, .clipVelocity = true
        };
    }

    return true;
}

/** Keep the first hit of a cast that looks for the ground.
 *
 * @param shape The shape
 * @param point The point hit
 * @param normal The normal of the shape there
 * @param fraction Share of the cast at which it was hit
 * @param material Unused
 * @param triangle Unused
 * @param child Unused
 * @param ctx The ground, written
 * @return The share of the cast to go on with, negative to ignore the shape
 */
static float box_mover_hit(
    b3ShapeId shape,
    b3Pos point,
    b3Vec3 normal,
    float fraction,
    uint64_t material,
    int triangle,
    int child,
    void *ctx)
{
    (void)material;
    (void)triangle;
    (void)child;
    box_mover_ground_t *ground = ctx;
    bool counts = box_mover_filter(shape, ECS_CONST_CAST(box_mover_t*, ground->mover));
    if (counts) {
        ground->hit = true;
        ground->point = point;
        ground->body = b3Shape_GetBody(shape);
        ground->up = normal.y;
    }

    return counts ? fraction : -1;
}

/** Find ground that is flat enough to stand on below a body: right below its center, else, as over
 * a gap or beyond an edge, below a ball of half its radius.
 *
 * @param m The move
 * @param feet The feet
 * @param reach Distance below the feet to look at
 * @param height Receives the height of the ground above the feet
 * @param body Receives its body
 * @return Whether there is ground
 */
static bool box_mover_ground(
    const box_mover_t *m,
    b3Pos feet,
    float reach,
    float *height,
    b3BodyId *body)
{
    const float radii[2] = { BOX_MOVER_PROBE, m->capsule.radius * 0.5f };
    bool result = false;
    for (int32_t i = 0; i < 2 && !result; i ++) {
        box_mover_ground_t ground = { .mover = m };
        float length = m->capsule.center1.y - radii[i] + reach;
        b3ShapeProxy ball = { &m->capsule.center1, 1, radii[i] };
        b3World_CastShape(m->world, feet, &ball, (b3Vec3){ 0, -length, 0 },
            box_physics_solid_filter(), box_mover_hit, &ground);
        result = ground.hit && ground.up >= BOX_CONTROLLER_WALKABLE;
        *height = result ? b3SubPos(ground.point, feet).y : 0;
        *body = ground.body;
    }

    return result;
}

/** Push the dynamic bodies a body walks into, with no more than BOX_MOVER_FORCE.
 *
 * @param m The move
 * @param feet The feet the planes were found at
 * @param v The velocity of the body
 * @param dt Seconds the frame took
 */
static void box_mover_push(
    const box_mover_t *m,
    b3Pos feet,
    b3Vec3 v,
    float dt)
{
    for (int32_t i = 0; i < m->count; i ++) {
        b3BodyId id = m->bodies[i];
        b3Vec3 n = b3Neg(m->touched[i].plane.normal);
        b3Pos point = b3OffsetPos(feet, m->touched[i].point);
        if (b3Body_GetType(id) == b3_dynamicBody && n.y > -BOX_CONTROLLER_WALKABLE) {
            b3Vec3 arm = b3SubPos(point, b3Body_GetWorldCenter(id));
            b3Vec3 turn = b3Cross(arm, n);
            b3Vec3 speed = b3Add(b3Body_GetLinearVelocity(id),
                b3Cross(b3Body_GetAngularVelocity(id), arm));
            float inverse = b3Body_GetInverseMass(id) +
                b3Dot(turn, b3MulMV(b3Body_GetWorldInverseRotationalInertia(id), turn));
            float approach = b3Dot(b3Sub(v, speed), n);
            float impulse = inverse > 0 ? fminf(approach / inverse, BOX_MOVER_FORCE * dt) : 0;
            if (impulse > 0) {
                b3Body_ApplyLinearImpulse(id, b3MulSV(impulse, n), point, true);
            }
        }
    }
}

/** Get the entity whose body a move stands on.
 *
 * @param world The world
 * @param m The move
 * @param body The body
 * @return The entity, for what stands still in a sector the mover that carries it, 0 for none
 */
static ecs_entity_t box_mover_entity(
    const ecs_world_t *world,
    const box_mover_t *m,
    b3BodyId body)
{
    ecs_entity_t low = (ecs_entity_t)(uintptr_t)b3Body_GetUserData(body);

    return low ? ecs_get_alive(world, low) : m->space.mover;
}

/** Tell what a move touched.
 *
 * @param m The move
 * @param hit The hit, whose steep surface is written
 */
static void box_mover_wall(
    const box_mover_t *m,
    box_controller_hit_t *hit)
{
    hit->blocked = m->count > 0;
    for (int32_t i = 0; i < m->count; i ++) {
        b3Vec3 n = m->touched[i].plane.normal;
        bool steep = n.y >= 0 && n.y < BOX_CONTROLLER_WALKABLE;
        if (steep && (!hit->steep || n.y > hit->wall[1])) {
            b3Vec3 wall = b3RotateVector(m->space.frame.q, n);
            hit->steep = true;
            glm_vec3_copy((vec3){ wall.x, wall.y, wall.z }, hit->wall);
        }
    }
}

bool box_controller_mover_used(
    const ecs_world_t *world,
    const box_controller_body_t *body)
{
    const PhysicsState *state = body->physics && body->radius > 0 ?
        ecs_singleton_get(world, PhysicsState) : NULL;

    return state && state->used;
}

bool box_controller_mover_move(
    ecs_world_t *world,
    const box_controller_body_t *body,
    Position *feet,
    vec3 velocity,
    float dt,
    box_controller_hit_t *hit)
{
    if (ecs_singleton_get(world, PhysicsState)->waiting) {
        glm_vec3_zero(velocity);
    }

    box_mover_t m;
    b3Pos start = box_mover_init(world, body, feet, &m);
    b3Vec3 v = b3InvRotateVector(m.space.frame.q,
        (b3Vec3){ velocity[0], velocity[1], velocity[2] });
    b3Vec3 motion = b3MulSV(dt, v), moved = b3Vec3_zero;
    b3QueryFilter filter = box_physics_solid_filter();
    float rise = v.y;
    bool finite = isfinite(motion.x + motion.y + motion.z);
    bool done = !finite;
    b3Pos at = start;
    ecs_os_zeromem(hit);
    for (int32_t i = 0; i < BOX_MOVER_ITERATIONS && !done; i ++) {
        at = b3OffsetPos(start, moved);
        m.count = 0;
        b3World_CollideMover(m.world, at, &m.capsule, filter, box_mover_touch, &m);
        b3Vec3 step = b3SolvePlanes(b3Sub(motion, moved), m.planes, m.count).delta;
        step = b3MulSV(b3World_CastMover(m.world, at, &m.capsule, step, filter, box_mover_filter,
            &m), step);
        moved = b3Add(moved, step);
        done = b3Length(step) < BOX_MOVER_EPS;
    }

    if (finite) {
        float height = 0;
        b3BodyId ground = m.count ? m.bodies[0] : b3_nullBodyId;
        bool falls = body->upright && velocity[1] <= 0;
        box_mover_push(&m, at, v, dt);
        box_mover_wall(&m, hit);
        v = b3ClipVector(v, m.planes, m.count);
        v.y = fminf(v.y, fmaxf(rise, 0));
        at = b3OffsetPos(start, moved);
        hit->grounded = (falls || body->afloat) &&
            box_mover_ground(&m, at, body->probe + BOX_MOVER_SKIN, &height, &ground) &&
            (falls || height > BOX_MOVER_SKIN);
        if (hit->grounded) {
            b3Vec3 up = { 0, height, 0 };
            float room = b3World_CastMover(m.world, at, &m.capsule, up, filter, box_mover_filter,
                &m);
            float run = hypotf(moved.x, moved.z);
            height = room < 1 && height > 0 ? 0 : height;
            moved = room < 1 && up.y > 0 ? b3Vec3_zero : b3Add(moved, up);
            hit->stepped = fmaxf(height - run * BOX_MOVER_SLOPE, 0);
            hit->dropped = fmaxf(-height, 0);
        } else if (falls && motion.y < 0 && moved.y > motion.y * 0.5f) {
            hit->grounded = true;
        }

        hit->ground = hit->grounded && b3Body_IsValid(ground) ?
            box_mover_entity(world, &m, ground) : 0;
        v.y = hit->grounded ? 0 : v.y;
        v = b3RotateVector(m.space.frame.q, v);
        glm_vec3_copy((vec3){ v.x, hit->grounded ? 0 : v.y, v.z }, velocity);
    }

    bool result = b3Length(moved) >= BOX_MOVER_EPS;
    if (result) {
        *feet = box_mover_space_leave(&m.space, b3OffsetPos(start, moved));
    }

    return result;
}

/** Notice a shape in the way of a body.
 *
 * @param shape The shape
 * @param ctx The move, whose count is written
 * @return Whether to go on
 */
static bool box_mover_overlap(
    b3ShapeId shape,
    void *ctx)
{
    box_mover_t *m = ctx;
    m->count += box_mover_filter(shape, m);

    return m->count == 0;
}

bool box_controller_mover_fits(
    ecs_world_t *world,
    const box_controller_body_t *body,
    const Position *feet)
{
    box_mover_t m;
    b3Pos at = box_mover_init(world, body, feet, &m);
    b3ShapeProxy proxy = { &m.capsule.center1, 2, fmaxf(body->radius - BOX_MOVER_FIT, 0) };
    b3World_OverlapShape(m.world, at, &proxy, box_physics_solid_filter(), box_mover_overlap, &m);

    return m.count == 0;
}

bool box_controller_mover_ground_below(
    ecs_world_t *world,
    const box_controller_body_t *body,
    const Position *feet)
{
    box_mover_t m;
    b3Pos at = box_mover_init(world, body, feet, &m);
    b3Pos from = b3OffsetPos(at, m.capsule.center1);

    return ecs_singleton_get(world, PhysicsState)->waiting ||
        b3World_CastRayClosest(m.world, from, (b3Vec3){ 0, -BOX_MOVER_DEPTH, 0 },
            box_physics_solid_filter()).hit;
}
