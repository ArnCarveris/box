/**
 * @file physics/impact.c
 * @brief Tells the bodies with BodyImpacts how hard they hit something and the water.
 */

#include "physics.h"
#include <math.h>

/** Keep the speed of a hit with one shape, the highest of the frame.
 *
 * @param world The world
 * @param shape The shape
 * @param speed The speed
 */
static void box_physics_keep_hit(
    ecs_world_t *world,
    b3ShapeId shape,
    float speed)
{
    b3BodyId id = b3Shape_IsValid(shape) ? b3Shape_GetBody(shape) : b3_nullBodyId;
    uint32_t low = B3_IS_NON_NULL(id) ? (uint32_t)(uintptr_t)b3Body_GetUserData(id) : 0;
    ecs_entity_t e = low ? ecs_get_alive(world, low) : 0;
    PhysicsBody *body = e && ecs_has(world, e, BodyImpacts) ?
        ecs_get_mut(world, e, PhysicsBody) : NULL;
    if (body) {
        body->hit = fmaxf(body->hit, speed);
    }
}

void box_physics_hits_read(
    ecs_world_t *world,
    b3WorldId space)
{
    b3ContactEvents events = b3World_GetContactEvents(space);
    for (int32_t i = 0; i < events.hitCount; i ++) {
        const b3ContactHitEvent *hit = &events.hitEvents[i];
        box_physics_keep_hit(world, hit->shapeIdA, hit->approachSpeed);
        box_physics_keep_hit(world, hit->shapeIdB, hit->approachSpeed);
    }
}

void BoxPhysicsImpacts(
    ecs_iter_t *it)
{
    BodyImpacts *impacts = ecs_field(it, BodyImpacts, 0);
    PhysicsBody *body = ecs_field(it, PhysicsBody, 1);
    const Buoyancy *water = ecs_field(it, Buoyancy, 2);
    for (int32_t i = 0; i < it->count; i ++) {
        bool valid = b3Body_IsValid(body[i].id), wet = false;
        float hit = body[i].hit, sinks = 0;
        if (valid && water) {
            const float *place = water[i].place;
            b3Vec3 bottom = { place[0], place[1] - water[i].size[1] * 0.5f, place[2] };
            wet = b3Body_GetWorldPoint(body[i].id, bottom).y < (double)water[i].level;
            sinks = -b3Body_GetLinearVelocity(body[i].id).y;
        }

        float fell = fmaxf(sinks, body[i].sinks);

        bool hits = hit >= impacts[i].threshold && hit > 0;
        bool splashes = wet && !body[i].wet && fell >= impacts[i].threshold && fell > 0;
        body[i].hit = 0;
        body[i].sinks = sinks;
        body[i].wet = wet;
        if (hits) {
            impacts[i].hits ++;
            impacts[i].hit_speed = hit;
        }

        if (splashes) {
            impacts[i].splashes ++;
            impacts[i].splash_speed = fell;
        }

        if (hits || splashes) {
            ecs_modified(it->stage, it->entities[i], BodyImpacts);
        }
    }
}
