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

/** Mass of a cubic unit of water */
#define BOX_PHYSICS_WATER (1000.0f)

/** Distance of a column from the middle of the hull as a share of its size, 1 / sqrt(12) */
#define BOX_PHYSICS_COLUMN (0.288675f)

/** Greatest angle a hull leans by into a curve */
#define BOX_PHYSICS_HULL_LEAN (0.5f)

/** Greatest angle the bow of a hull rises by */
#define BOX_PHYSICS_HULL_RISE (0.3f)

/** Get the slope of the water a hull rests on, which leans it into its curve and lifts its bow.
 *
 * @param b The Buoyancy
 * @param id The body
 * @param push Force forward of its Thruster
 * @param gravity Acceleration of gravity
 * @param out Receives how much deeper the water is per unit along its X and Z axes
 */
static void box_physics_hull_slope(
    const Buoyancy *b,
    b3BodyId id,
    float push,
    float gravity,
    float out[2])
{
    float speed = b3Body_GetLocalVector(id, b3Body_GetLinearVelocity(id)).z;
    float curve = speed * b3Body_GetAngularVelocity(id).y;
    float depth = (float)((double)b->level - b3Body_GetPosition(id).y) + b->size[1] * 0.5f;
    float wet = b->size[1] > 0 ? glm_clamp(depth / b->size[1], 0, 1) : 0;
    float gain = push / b3Body_GetMass(id) - b->drag[2] * wet * speed;
    gain = push > 0 ? fmaxf(gain, 0) : 0;
    out[0] = -tanf(glm_clamp(b->lean * curve / gravity,
        -BOX_PHYSICS_HULL_LEAN, BOX_PHYSICS_HULL_LEAN));
    out[1] = tanf(fminf(b->rise * gain / gravity, BOX_PHYSICS_HULL_RISE));
}

/** Float one body.
 *
 * @param b The Buoyancy
 * @param id The body
 * @param slope How much deeper the water is per unit along its X and Z axes
 * @param gravity Acceleration of gravity
 * @param dt Seconds to push it for
 */
static void box_physics_float(
    const Buoyancy *b,
    b3BodyId id,
    const float slope[2],
    float gravity,
    float dt)
{
    float mass = b3Body_GetMass(id) * 0.25f, area = b->size[0] * b->size[2] * 0.25f;
    b3Vec3 local[4], impulse[4];
    for (int32_t i = 0; i < 4; i ++) {
        local[i] = (b3Vec3){
            (i & 1 ? 1.0f : -1.0f) * b->size[0] * BOX_PHYSICS_COLUMN, 0,
            (i & 2 ? 1.0f : -1.0f) * b->size[2] * BOX_PHYSICS_COLUMN
        };
        b3Pos at = b3Body_GetWorldPoint(id, local[i]);
        float depth = (float)((double)b->level - at.y) + b->size[1] * 0.5f;
        depth += depth > 0 ? local[i].x * slope[0] + local[i].z * slope[1] : 0;
        depth = glm_clamp(depth, 0, b->size[1]);
        float wet = b->size[1] > 0 ? depth / b->size[1] : 0;
        b3Vec3 v = b3Body_GetLocalVector(id, b3Body_GetLocalPointVelocity(id, local[i]));
        b3Vec3 drag = {
            v.x * (expf(-b->drag[0] * wet * dt) - 1), v.y * (expf(-b->drag[1] * wet * dt) - 1),
            v.z * (expf(-b->drag[2] * wet * dt) - 1)
        };
        impulse[i] = b3MulSV(mass, b3Body_GetWorldVector(id, drag));
        impulse[i].y += BOX_PHYSICS_WATER * area * depth * gravity * dt;
    }

    for (int32_t i = 0; i < 4; i ++) {
        b3Body_ApplyLinearImpulse(id, impulse[i], b3Body_GetWorldPoint(id, local[i]), false);
    }
}

void BoxPhysicsFloat(
    ecs_iter_t *it)
{
    const Buoyancy *buoyancy = ecs_field(it, Buoyancy, 0);
    const PhysicsBody *body = ecs_field(it, PhysicsBody, 1);
    float dt = box_physics_push_delta(it->world), gravity = box_physics_gravity(it->world);
    for (int32_t i = 0; dt > 0 && i < it->count; i ++) {
        if (b3Body_IsValid(body[i].id)) {
            const Thruster *thruster = ecs_get(it->world, it->entities[i], Thruster);
            const DriveControls *controls = ecs_get(it->world, it->entities[i], DriveControls);
            float push = thruster && controls ? box_physics_thrust(thruster, controls) : 0;
            float slope[2] = {0};
            if (gravity > 0) {
                box_physics_hull_slope(&buoyancy[i], body[i].id, push, gravity, slope);
            }

            box_physics_float(&buoyancy[i], body[i].id, slope, gravity, dt);
        }
    }
}
