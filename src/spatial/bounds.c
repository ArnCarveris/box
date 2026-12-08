/**
 * @file spatial/bounds.c
 * @brief The script function box.spatial.bounds: the world space box around an entity and
 * everything under it.
 */

#include "spatial.h"

/** Grow a box by the shapes of an entity and of its descendants.
 *
 * @param world The world
 * @param e The entity
 * @param out The box, grown by what the entity holds
 * @param depth Depth of the entity under the entity the box is of
 */
static void box_spatial_bounds_add(
    const ecs_world_t *world,
    ecs_entity_t e,
    WorldBounds *out,
    int32_t depth)
{
    vec3 min, max;
    ecs_iter_t it;
    if (box_spatial_bounds(world, e, NULL, min, max)) {
        if (!out->valid) {
            glm_vec3_copy(min, out->min);
            glm_vec3_copy(max, out->max);
            out->valid = true;
        } else {
            glm_vec3_minv(out->min, min, out->min);
            glm_vec3_maxv(out->max, max, out->max);
        }
    }

    it = ecs_children(world, e);
    while (depth < 64 && ecs_children_next(&it)) {
        int32_t i;
        for (i = 0; i < it.count; i ++) {
            box_spatial_bounds_add(world, it.entities[i], out, depth + 1);
        }
    }
}

/** The bounds script function.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The entity
 * @param result Receives the WorldBounds
 */
static void box_spatial_bounds_function(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    const ecs_world_t *world = ctx->world;
    ecs_entity_t e = *(ecs_entity_t*)argv[0].ptr;
    WorldBounds *out = result->ptr;
    (void)argc;
    ecs_os_zeromem(out);
    if (e && ecs_is_alive(world, e)) {
        const WorldTransform *t = ecs_get(world, e, WorldTransform);
        box_spatial_bounds_add(world, e, out, 0);
        if (!out->valid && t) {
            int32_t i;
            for (i = 0; i < 3; i ++) {
                out->min[i] = (float)t->position[i];
                out->max[i] = (float)t->position[i];
            }

            out->valid = true;
        }
    }
}

void box_spatial_bounds_init(
    ecs_world_t *world)
{
    ecs_function(world, {
        .name = "bounds",
        .return_type = ecs_id(WorldBounds),
        .params = {{ "entity", ecs_id(ecs_entity_t) }},
        .callback = box_spatial_bounds_function
    });
}
