/**
 * @file controllers/water.c
 * @brief The surface of the water a body is in: shapes with the Water material.
 */

#include "controllers.h"
#include "move_sector.h"
#include "../physics/physics.h"
#include "../render/render.h"
#include "../spatial/spatial.h"
#include "../transform/transform.h"
#include <float.h>
#include <math.h>

/** Distance above a floating body and below it within which it notices a surface */
#define BOX_WATER_REACH (4.0f)

/** A ray up from the feet to the sky, or in a room to the surface, which a solid shape blocks */
typedef struct box_water_ray_t {
    const ecs_world_t *world;          /**< The world */
    const box_controller_body_t *body; /**< The body */
    vec3 origin;                       /**< Origin of the ray */
} box_water_ray_t;

/** Test whether a shape is an entity or lies below it.
 *
 * @param world The world
 * @param e The shape
 * @param ancestor The entity
 * @return true when the shape or one of its parents is the entity
 */
static bool box_water_under(
    const ecs_world_t *world,
    ecs_entity_t e,
    ecs_entity_t ancestor)
{
    ecs_entity_t p = e;
    bool result = false;
    while (p && !result) {
        result = p == ancestor;
        p = ecs_get_parent(world, p);
    }

    return result;
}

/** Test whether a Water shape lies outside a DryVolume that holds the feet of a body.
 *
 * Water does not flood a DryVolume whose floor lies below its surface, or is taken there;
 * water below the entity of the volume, as a pool aboard, still reaches the body.
 *
 * @param world The world
 * @param body The body
 * @param e The Water shape
 * @param feet The bottom of the capsule
 * @return true when a DryVolume of the body's scene shuts the water out
 */
static bool box_water_shut_out(
    ecs_world_t *world,
    const box_controller_body_t *body,
    ecs_entity_t e,
    const Position *feet)
{
    vec3 point = { feet->x, feet->y, feet->z };
    bool result = false;
    ecs_iter_t it = ecs_each(world, DryVolume);
    while (ecs_each_next(&it)) {
        const DryVolume *volume = ecs_field(&it, DryVolume, 0);
        for (int32_t i = 0; i < it.count; i ++) {
            ecs_entity_t h = it.entities[i];
            result = result || (!box_water_under(world, e, h) &&
                box_view_scene_of(world, h) == body->scene &&
                box_dry_volume_holds(world, h, &volume[i], point));
        }
    }

    return result;
}

/** Accept a solid shape the ray up to the sky hits.
 *
 * @param ctx The ray
 * @param e The shape
 * @param distance Distance at which the ray enters the bounds, moved to the shape
 * @return true when the ray hits a solid shape that is not the body's
 */
static bool box_water_filter(
    void *ctx,
    ecs_entity_t e,
    float *distance)
{
    const box_water_ray_t *r = ctx;
    vec3 up = { 0, 1, 0 };

    return !box_water_under(r->world, e, r->body->entity) && box_collider_solid(r->world, e) &&
        box_collider_cast(r->world, e, (double[3]){ 0, 0, 0 }, r->origin, up, FLT_MAX,
            distance, NULL);
}

/** Find the highest water surface a ray down onto a body's feet enters, of the Water shapes
 * that no DryVolume shuts out.
 *
 * @param world The world
 * @param body The body
 * @param feet The bottom of the capsule
 * @param reach How far above the feet the surface may lie
 * @param below How far below the feet the surface may lie
 * @param level Receives the height of the surface
 * @return true when a Water shape lies within reach above or below the feet
 */
static bool box_water_surface(
    ecs_world_t *world,
    const box_controller_body_t *body,
    const Position *feet,
    float reach,
    float below,
    float *level)
{
    vec3 min = { feet->x, feet->y - below, feet->z };
    vec3 max = { feet->x, feet->y + reach, feet->z };
    vec3 origin = { feet->x, feet->y + reach, feet->z };
    vec3 down = { 0, -1, 0 };
    ecs_vec_t shapes;
    int32_t i, count;
    bool result = false;
    ecs_vec_init_t(NULL, &shapes, ecs_entity_t, 0);
    count = box_controller_near(world, body, feet, min, max, &shapes);
    for (i = 0; i < count; i ++) {
        ecs_entity_t e = *ecs_vec_get_t(&shapes, ecs_entity_t, i);
        float t = 0;
        if (box_collider_solid(world, e) ||
            !box_collider_cast(world, e, (double[3]){ 0, 0, 0 }, origin, down, reach + below,
                &t, NULL) ||
            box_water_shut_out(world, body, e, feet))
        {
            continue;
        }

        if (!result || origin[1] - t > *level) {
            *level = origin[1] - t;
        }

        result = true;
    }

    ecs_vec_fini_t(NULL, &shapes, ecs_entity_t);

    return result;
}

bool box_controller_water(
    ecs_world_t *world,
    const box_controller_body_t *body,
    const Position *feet,
    float reach,
    float below,
    float *level)
{
    float surface = 0;
    box_water_ray_t ctx = {
        .world = world,
        .body = body,
        .origin = { feet->x, feet->y + body->radius, feet->z }
    };
    box_spatial_ray_t ray = {
        .scene = body->scene,
        .origin = { feet->x, feet->y + body->radius, feet->z },
        .dir = { 0, 1, 0 },
        .filter = box_water_filter,
        .ctx = &ctx,
        .shapes = true
    };
    box_spatial_hit_t hit;
    bool shut = true;
    box_move_sector_find(world, body, &feet->x, &ray.sector);
    bool result = box_water_surface(world, body, feet, reach, below, &surface) &&
        surface > feet->y - below;
    if (result && ray.sector.index && ray.sector.sector > 0) {
        ray.max_distance = surface - ray.origin[1];
        shut = ray.max_distance > 0;
    }

    if (result && shut && !body->afloat) {
        result = !box_spatial_ray(world, &ray, &hit);
    }

    if (result) {
        *level = surface;
    }

    return result;
}

void BoxBuoyancyFind(
    ecs_iter_t *it)
{
    Buoyancy *water = ecs_field(it, Buoyancy, 0);
    const PhysicsBody *body = ecs_field(it, PhysicsBody, 1);
    for (int32_t i = 0; i < it->count; i ++) {
        WorldTransform buf;
        ecs_entity_t e = it->entities[i];
        bool awake = water[i].find && b3Body_IsValid(body[i].id) && b3Body_IsAwake(body[i].id);
        const WorldTransform *t = awake ? box_transform_world(it->world, e, &buf) : NULL;
        if (t) {
            float height = water[i].size[1], level = 0;
            Position feet = {
                t->position[0], t->position[1] + water[i].place[1] - height * 0.5f, t->position[2]
            };
            float depth = fmaxf(water[i].level - (float)feet.y, 0);
            box_controller_body_t in = {
                .entity = e, .scene = box_view_scene_of(it->world, e), .height = height,
                .afloat = depth > 0
            };
            bool wet = box_controller_water(it->world, &in, &feet, depth + BOX_WATER_REACH,
                BOX_WATER_REACH, &level);
            water[i].level = wet ? level : -FLT_MAX;
        }
    }
}
