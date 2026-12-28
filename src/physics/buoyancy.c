/**
 * @file physics/buoyancy.c
 * @brief Makes bodies float.
 *
 * The hull is four columns that float by themselves, so a body that leans is pushed back. They
 * stand where they give the box the stiffness of its whole area.
 *
 * shortcut: the water is a plane at a height kept with the body; look up what is below the body if
 * a scene has waters of several heights or waves to ride.
 */

#include "physics.h"
#include <math.h>

/** Distance of a column from the middle of the hull as a share of its size, 1 / sqrt(12) */
#define BOX_PHYSICS_COLUMN (0.288675f)

/** Share of its weight the lift of a body may be off before it wakes, as when its water rises */
#define BOX_PHYSICS_AFLOAT (0.05f)

float box_physics_density(
    const ecs_world_t *world,
    ecs_entity_t root,
    bool wet,
    double y,
    float height)
{
    const Buoyancy *water = wet ? ecs_get(world, root, Buoyancy) : NULL;
    float share = water ? (float)((double)water->level - y) / height + 0.5f : 0;

    return BOX_PHYSICS_AIR + (BOX_PHYSICS_WATER - BOX_PHYSICS_AIR) * glm_clamp(share, 0, 1);
}

/** Float one body. Its lift is a force, which acts together with gravity: as an impulse it would
 * leave a body at rest with a speed, and the drag of a tilted one would drive it away. It is taken
 * for the end of the step, or a light body would never stop bobbing.
 *
 * @param b The Buoyancy
 * @param id The body
 * @param gravity Acceleration of gravity
 * @param dt Seconds to push it for
 */
static void box_physics_float(
    const Buoyancy *b,
    b3BodyId id,
    float gravity,
    float dt)
{
    float mass = b3Body_GetMass(id) * 0.25f, area = b->size[0] * b->size[2] * 0.25f;
    float lift[4], total = 0, weight = mass * 4 * gravity;
    b3Vec3 local[4], impulse[4];
    for (int32_t i = 0; i < 4; i ++) {
        local[i] = (b3Vec3){
            (i & 1 ? 1.0f : -1.0f) * b->size[0] * BOX_PHYSICS_COLUMN + b->place[0], b->place[1],
            (i & 2 ? 1.0f : -1.0f) * b->size[2] * BOX_PHYSICS_COLUMN + b->place[2]
        };
        b3Pos at = b3Body_GetWorldPoint(id, local[i]);
        b3Vec3 flow = b3Body_GetLocalPointVelocity(id, local[i]);
        float depth = (float)((double)b->level - at.y) - flow.y * dt + b->size[1] * 0.5f;
        depth = glm_clamp(depth, 0, b->size[1]);
        float wet = b->size[1] > 0 ? depth / b->size[1] : 0;
        b3Vec3 v = b3Body_GetLocalVector(id, flow);
        b3Vec3 drag = {
            v.x * (expf(-b->drag[0] * wet * dt) - 1), v.y * (expf(-b->drag[1] * wet * dt) - 1),
            v.z * (expf(-b->drag[2] * wet * dt) - 1)
        };
        impulse[i] = b3MulSV(mass, b3Body_GetWorldVector(id, drag));
        lift[i] = BOX_PHYSICS_WATER * area * depth * gravity;
        total += lift[i];
    }

    bool wake = fabsf(total - weight) > weight * BOX_PHYSICS_AFLOAT;

    for (int32_t i = 0; i < 4; i ++) {
        b3Pos at = b3Body_GetWorldPoint(id, local[i]);
        b3Body_ApplyLinearImpulse(id, impulse[i], at, false);
        b3Body_ApplyForce(id, (b3Vec3){ 0, lift[i], 0 }, at, wake);
    }
}

void box_physics_bodies_float(
    const ecs_world_t *world,
    const ecs_query_t *floats,
    float dt)
{
    float gravity = box_physics_gravity(world);
    ecs_iter_t it = ecs_query_iter(world, floats);
    while (ecs_query_next(&it)) {
        const Buoyancy *buoyancy = ecs_field(&it, Buoyancy, 0);
        const PhysicsBody *body = ecs_field(&it, PhysicsBody, 1);
        for (int32_t i = 0; i < it.count; i ++) {
            if (b3Body_IsValid(body[i].id)) {
                box_physics_float(&buoyancy[i], body[i].id, gravity, dt);
            }
        }
    }
}
