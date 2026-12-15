/**
 * @file controllers/climb.c
 * @brief Climbable shapes within reach of a body, the ladders a first person controller climbs.
 */

#include "controllers.h"
#include <math.h>

/** How far below the bottom of a Climbable shape the feet may be and still take hold */
#define BOX_CLIMB_BELOW (0.3f)

/** How far above the top of a Climbable shape the feet may be and still hold on */
#define BOX_CLIMB_ABOVE (0.2f)

/** How much farther across a body that holds a Climbable shape reaches it: the feet under an eye
 * a tilting mover carries creep across, and a body that took hold at the edge of its reach keeps
 * hold */
#define BOX_CLIMB_HOLD (0.1f)

/** Test whether a shape is Climbable, by itself or by an ancestor.
 *
 * @param world The world
 * @param e The shape
 * @return true when the shape or an ancestor has Climbable, also through IsA
 */
static bool box_climb_climbable(
    const ecs_world_t *world,
    ecs_entity_t e)
{
    ecs_entity_t p = e;
    bool result = false;
    while (p && !result) {
        result = ecs_has(world, p, Climbable);
        p = ecs_get_parent(world, p);
    }

    return result;
}

/** Get the axis of a collider nearest the world's up, the way the shape is climbed.
 *
 * @param c The collider
 * @param up Receives the axis, pointing up
 * @return Index of the axis
 */
static int32_t box_climb_up(
    const box_collider_t *c,
    vec3 up)
{
    int32_t k, result = 0;
    for (k = 1; k < 3; k ++) {
        if (fabsf(c->axis[k][1]) > fabsf(c->axis[result][1])) {
            result = k;
        }
    }

    glm_vec3_scale(ECS_CONST_CAST(float*, c->axis[result]), c->axis[result][1] < 0 ? -1.0f : 1.0f,
        up);

    return result;
}

/** Test whether feet are within reach of a collider, in its own frame.
 *
 * @param c The collider
 * @param feet The feet
 * @param reach Distance across its sides within which the feet reach it
 * @param out The ladder, its up and below written when they do
 * @return true when the feet reach the collider
 */
static bool box_climb_reach(
    const box_collider_t *c,
    const Position *feet,
    float reach,
    box_controller_ladder_t *out)
{
    vec3 d = { feet->x - c->center[0], feet->y - c->center[1], feet->z - c->center[2] };
    int32_t up = box_climb_up(c, out->up);
    float along = glm_vec3_dot(d, out->up);
    bool result = along >= -c->half[up] - BOX_CLIMB_BELOW && along <= c->half[up] + BOX_CLIMB_ABOVE;
    int32_t k;
    for (k = 0; k < 3; k ++) {
        float side = glm_vec3_dot(d, ECS_CONST_CAST(float*, c->axis[k]));
        result = result && (k == up || fabsf(side) <= c->half[k] + reach);
    }

    out->below = c->half[up] - along;

    return result;
}

bool box_controller_ladder(
    ecs_world_t *world,
    const box_controller_body_t *body,
    const Position *feet,
    bool held,
    box_controller_ladder_t *out)
{
    float reach = body->radius + BOX_CONTROLLER_REACH + (held ? BOX_CLIMB_HOLD : 0);
    float near = reach + BOX_CLIMB_BELOW;
    vec3 min = { feet->x - near, feet->y - near, feet->z - near };
    vec3 max = { feet->x + near, feet->y + near, feet->z + near };
    ecs_vec_t shapes;
    int32_t i, count;
    bool result = false;
    ControllerScratch *scratch = ecs_singleton_get_mut(world, ControllerScratch);
    ecs_vec_init_t(NULL, &shapes, ecs_entity_t, 0);
    count = box_controller_near(world, body->scene, min, max, &shapes);
    for (i = 0; i < count; i ++) {
        ecs_entity_t e = *ecs_vec_get_t(&shapes, ecs_entity_t, i);
        box_spatial_shape_t shape;
        box_collider_t c;
        box_controller_ladder_t at = { .shape = e };
        if (e == body->entity || !box_climb_climbable(world, e) ||
            !box_spatial_shape_of(world, e, &shape))
        {
            continue;
        }

        box_collider_resolve(world, scratch, &shape, (double[3]){ 0, 0, 0 }, &c);
        if (!box_climb_reach(&c, feet, reach, &at)) {
            continue;
        }

        if (!result || at.below > out->below) {
            *out = at;
        }

        result = true;
    }

    ecs_vec_fini_t(NULL, &shapes, ecs_entity_t);

    return result;
}
