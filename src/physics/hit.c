/**
 * @file physics/hit.c
 * @brief Finds bodies that are about to run into boxes that are not simulated.
 */

#include "physics.h"

/** Fast bodies near the boxes that are looked at, at the most */
#define BOX_PHYSICS_HIT_BODIES (32)

/** Greatest speed of a body that is found in time */
#define BOX_PHYSICS_HIT_SPEED (60.0f)

/** Bodies found near the boxes */
typedef struct box_physics_near_t {
    b3BodyId bodies[BOX_PHYSICS_HIT_BODIES]; /**< The bodies */
    int32_t count; /**< Number of bodies */
    float speed;   /**< Least speed of a body */
} box_physics_near_t;

/** A body that is looked for */
typedef struct box_physics_touch_t {
    b3BodyId body; /**< The body */
    bool found;    /**< Whether it was found */
} box_physics_touch_t;

/** Collect the fast dynamic body of a shape.
 *
 * @param shape The shape
 * @param context box_physics_near_t
 * @return Whether to go on
 */
static bool box_physics_hit_near(
    b3ShapeId shape,
    void *context)
{
    box_physics_near_t *near_ = context;
    b3BodyId body = b3Shape_GetBody(shape);
    bool known = b3Body_GetType(body) != b3_dynamicBody ||
        b3Length(b3Body_GetLinearVelocity(body)) < near_->speed;
    for (int32_t i = 0; i < near_->count && !known; i ++) {
        known = B3_ID_EQUALS(near_->bodies[i], body);
    }

    if (!known) {
        near_->bodies[near_->count ++] = body;
    }

    return near_->count < BOX_PHYSICS_HIT_BODIES;
}

/** Notice a shape of the body that is looked for.
 *
 * @param shape The shape
 * @param context box_physics_touch_t
 * @return Whether to go on
 */
static bool box_physics_hit_touch(
    b3ShapeId shape,
    void *context)
{
    box_physics_touch_t *touch = context;
    touch->found |= B3_ID_EQUALS(b3Shape_GetBody(shape), touch->body);

    return !touch->found;
}

bool box_physics_hit(
    b3WorldId world,
    b3Pos origin,
    const b3Vec3 *corners,
    int32_t count,
    float speed,
    float dt)
{
    box_physics_near_t found = { .speed = speed };
    box_physics_touch_t touch = {0};
    b3Vec3 lower = corners[0], upper = corners[0];
    float reach = BOX_PHYSICS_HIT_SPEED * dt;
    for (int32_t i = 1; i < count * 8; i ++) {
        lower = b3Min(lower, corners[i]);
        upper = b3Max(upper, corners[i]);
    }

    b3Vec3 margin = { reach, reach, reach };
    b3Vec3 at = { (float)origin.x, (float)origin.y, (float)origin.z };
    b3World_OverlapAABB(world, (b3AABB){
        b3Sub(b3Add(at, lower), margin), b3Add(b3Add(at, upper), margin)
    }, box_physics_solid_filter(), box_physics_hit_near, &found);
    for (int32_t k = 0; k < found.count && !touch.found; k ++) {
        b3Vec3 back = b3MulSV(-dt, b3Body_GetLinearVelocity(found.bodies[k]));
        touch.body = found.bodies[k];
        for (int32_t i = 0; i < count && !touch.found; i ++) {
            b3Vec3 swept[16];
            for (int32_t c = 0; c < 8; c ++) {
                swept[c] = corners[i * 8 + c];
                swept[c + 8] = b3Add(swept[c], back);
            }

            b3World_OverlapShape(world, origin, &(b3ShapeProxy){ swept, 16, 0 },
                box_physics_solid_filter(), box_physics_hit_touch, &touch);
        }
    }

    return touch.found;
}
