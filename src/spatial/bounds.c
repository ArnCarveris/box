/**
 * @file spatial/bounds.c
 * @brief The script function box.spatial.bounds: the world space box around an entity and
 * everything under it.
 */

#include "spatial.h"
#include "../geometry/mesh_cache.h"
#include "../transform/transform.h"

/** Include an entity and its descendants in a world space box.
 *
 * @param ctx The call context
 * @param cache The mesh cache
 * @param e The entity
 * @param out Receives the combined bounds
 */
static void box_spatial_bounds_add(
    const ecs_function_ctx_t *ctx,
    const box_mesh_cache_t *cache,
    ecs_entity_t e,
    WorldBounds *out)
{
    const ecs_world_t *world = ctx->world;
    ecs_function_read_has(ctx, e, EcsPrefab);
    ecs_function_read_has(ctx, e, SpatialIgnore);
    if (ecs_has_id(world, e, SpatialIgnore)) {
        goto done;
    }

    vec3 local_min, local_max, min, max;
    bool ui;
    WorldTransform t;
    if (!ecs_has_id(world, e, EcsPrefab) &&
        box_spatial_local(world, cache, e, local_min, local_max, &ui, ctx) &&
        box_transform_world_read(ctx, e, &t))
    {
        box_transform_bounds(&t, local_min, local_max, min, max);
        if (!out->valid) {
            glm_vec3_copy(min, out->min);
            glm_vec3_copy(max, out->max);
            out->valid = true;
        } else {
            glm_vec3_minv(out->min, min, out->min);
            glm_vec3_maxv(out->max, max, out->max);
        }
    }

    ecs_function_read_has(ctx, 0, ecs_childof(e));
    ecs_iter_t it = ecs_children(world, e);
    while (ecs_children_next(&it)) {
        for (int32_t i = 0; i < it.count; i ++) {
            box_spatial_bounds_add(ctx, cache, it.entities[i], out);
        }
    }
done:
    return;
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
        bool ignored = false;
        for (ecs_entity_t p = e; p && !ignored; p = ecs_get_parent(world, p)) {
            ecs_function_read_has(ctx, p, SpatialIgnore);
            ecs_function_read_has(ctx, p, ecs_childof(EcsWildcard));
            ecs_function_read(ctx, p, ecs_id(EcsParent));
            ecs_function_read_has(ctx, p, ecs_id(EcsParent));
            ignored = ecs_has_id(world, p, SpatialIgnore);
        }

        if (!ignored) {
            box_spatial_bounds_add(ctx, box_mesh_cache_of(world), e, out);
        }

        WorldTransform t;
        if (!out->valid && box_transform_world_read(ctx, e, &t)) {
            int32_t i;
            for (i = 0; i < 3; i ++) {
                out->min[i] = (float)t.position[i];
                out->max[i] = (float)t.position[i];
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
        .callback = box_spatial_bounds_function,
        .reactive = true
    });
}
