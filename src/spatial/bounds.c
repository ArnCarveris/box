/**
 * @file spatial/bounds.c
 * @brief The script functions box.spatial.bounds, the world space box around an entity and
 * everything under it, and box.spatial.flat_bounds, the box around what of it is not a 3D mesh.
 *
 * A reactive call reads the entity, its ancestors and the SpatialSubtree of the entity, which
 * observers set when something under the entity changes, so its reads do not grow with the
 * subtree. The entity is watched from the call until the next change under it.
 */

#include "index.h"
#include "../geometry/mesh_cache.h"
#include "../geometry/shape2d.h"
#include "../transform/transform.h"

/** Grow a box by the world bounds of local bounds.
 *
 * @param t The world transform of the local bounds
 * @param local_min Minimum corner of the local bounds
 * @param local_max Maximum corner of the local bounds
 * @param out The box
 */
static void box_spatial_bounds_grow(
    const WorldTransform *t,
    const vec3 local_min,
    const vec3 local_max,
    WorldBounds *out)
{
    vec3 min, max;
    box_transform_bounds(t, local_min, local_max, min, max);
    if (!out->valid) {
        glm_vec3_copy(min, out->min);
        glm_vec3_copy(max, out->max);
        out->valid = true;
    } else {
        glm_vec3_minv(out->min, min, out->min);
        glm_vec3_maxv(out->max, max, out->max);
    }
}

/** Compute the world pose of an entity from the pose of its parent, as box_transform_world_read
 * composes it: the entity's WorldTransform when it has ManualTransform or no Position.
 *
 * @param world The world
 * @param e The entity
 * @param parent The pose of the parent
 * @param out Receives the pose, the pose of the parent when the entity has none
 * @return Whether the entity has a pose
 */
static bool box_spatial_bounds_pose(
    const ecs_world_t *world,
    ecs_entity_t e,
    const WorldTransform *parent,
    WorldTransform *out)
{
    const Position *p = ecs_get(world, e, Position);
    const WorldTransform *t = NULL;
    bool result = true;
    if (ecs_has_id(world, e, ManualTransform) || !p) {
        t = ecs_get(world, e, WorldTransform);
        *out = t ? *t : *parent;
        result = t != NULL;
    } else {
        WorldTransform local;
        box_transform_local(p, ecs_get(world, e, Rotation), ecs_get(world, e, Scale), &local);
        box_transform_mul(parent, &local, out);
    }

    return result;
}

/** Get the local bounds of an entity that a box of the script functions includes: of a shape,
 * UI element or text, or with flat only of a UI element, text or 2D shape.
 *
 * @param world The world
 * @param cache The mesh cache
 * @param e The entity
 * @param flat Whether only what is not a 3D mesh counts
 * @param min Receives the minimum corner
 * @param max Receives the maximum corner
 * @param ctx The call context of a reactive call, NULL for none
 * @return Whether the entity has bounds that count
 */
static bool box_spatial_bounds_local(
    const ecs_world_t *world,
    const box_mesh_cache_t *cache,
    ecs_entity_t e,
    bool flat,
    vec3 min,
    vec3 max,
    const ecs_function_ctx_t *ctx)
{
    bool ui;
    bool result = box_spatial_local(world, cache, e, min, max, &ui, ctx);
    if (result && flat && !ui) {
        if (ctx) {
            ecs_function_read_has(ctx, e, ecs_id(Shape2D));
        }

        result = ecs_has(world, e, Shape2D);
    }

    return result;
}

/** Include the descendants of an entity in a world space box.
 *
 * @param world The world
 * @param cache The mesh cache
 * @param e The entity
 * @param t The pose of the entity
 * @param flat Whether only what is not a 3D mesh counts
 * @param out Receives the combined bounds
 */
static void box_spatial_bounds_children(
    const ecs_world_t *world,
    const box_mesh_cache_t *cache,
    ecs_entity_t e,
    const WorldTransform *t,
    bool flat,
    WorldBounds *out)
{
    ecs_iter_t it = ecs_children(world, e);
    while (ecs_children_next(&it)) {
        int32_t i;
        for (i = 0; i < it.count; i ++) {
            ecs_entity_t child = it.entities[i];
            vec3 min, max;
            WorldTransform ct;
            if (ecs_has_id(world, child, SpatialIgnore)) {
                continue;
            }

            if (box_spatial_bounds_pose(world, child, t, &ct) &&
                !ecs_has_id(world, child, EcsPrefab) &&
                box_spatial_bounds_local(world, cache, child, flat, min, max, NULL))
            {
                box_spatial_bounds_grow(&ct, min, max, out);
            }

            box_spatial_bounds_children(world, cache, child, &ct, flat, out);
        }
    }
}

/** Forget the watched entities that were deleted.
 *
 * @param world The world
 * @param index The index
 */
static void box_spatial_bounds_prune(
    const ecs_world_t *world,
    box_spatial_t *index)
{
    ecs_vec_t dead;
    int32_t i;
    ecs_vec_init_t(NULL, &dead, ecs_entity_t, 0);
    ecs_map_iter_t it = ecs_map_iter(&index->watched);
    while (ecs_map_next(&it)) {
        ecs_entity_t e = ecs_map_key(&it);
        if (!ecs_is_alive(world, e)) {
            *ecs_vec_append_t(NULL, &dead, ecs_entity_t) = e;
        }
    }

    for (i = 0; i < ecs_vec_count(&dead); i ++) {
        ecs_map_remove(&index->watched, *ecs_vec_get_t(&dead, ecs_entity_t, i));
    }

    ecs_vec_fini_t(NULL, &dead, ecs_entity_t);
}

/** Read the subtree of an entity: watch it, so the next change under it sets its SpatialSubtree,
 * which the call reads.
 *
 * @param ctx The call context
 * @param e The entity
 */
static void box_spatial_bounds_watch(
    const ecs_function_ctx_t *ctx,
    ecs_entity_t e)
{
    box_spatial_t *index = box_types_fini(ctx->world) ? NULL :
        box_state(ctx->world, SpatialIndex);
    if (index) {
        if (!ecs_map_get(&index->watched, e)) {
            box_spatial_bounds_prune(ctx->world, index);
        }

        ecs_map_ensure(&index->watched, e)[0] = 1;
        ecs_function_read(ctx, e, ecs_id(SpatialSubtree));
    }
}

/** Compute the world bounds of an entity and its descendants for a script function, the
 * position of the entity when nothing counts.
 *
 * @param ctx The call context
 * @param e The entity
 * @param flat Whether only what is not a 3D mesh counts
 * @param out Receives the WorldBounds
 */
static void box_spatial_bounds_call(
    const ecs_function_ctx_t *ctx,
    ecs_entity_t e,
    bool flat,
    WorldBounds *out)
{
    const ecs_world_t *world = ctx->world;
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

        WorldTransform t;
        bool posed = box_transform_world_read(ctx, e, &t);
        if (!ignored) {
            const box_mesh_cache_t *cache = box_mesh_cache_of(world);
            vec3 min, max;
            box_spatial_bounds_watch(ctx, e);
            ecs_function_read_has(ctx, e, EcsPrefab);
            if (posed && !ecs_has_id(world, e, EcsPrefab) &&
                box_spatial_bounds_local(world, cache, e, flat, min, max, ctx))
            {
                box_spatial_bounds_grow(&t, min, max, out);
            }

            box_spatial_bounds_children(world, cache, e, &t, flat, out);
        }

        if (!out->valid && posed) {
            int32_t i;
            for (i = 0; i < 3; i ++) {
                out->min[i] = (float)t.position[i];
                out->max[i] = (float)t.position[i];
            }

            out->valid = true;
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
    (void)argc;
    box_spatial_bounds_call(ctx, *(ecs_entity_t*)argv[0].ptr, false, result->ptr);
}

/** The flat_bounds script function: the bounds of the UI elements, texts and 2D shapes of an
 * entity and its descendants, which an outline of a view leaves out (ViewOutline).
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The entity
 * @param result Receives the WorldBounds
 */
static void box_spatial_flat_bounds_function(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    (void)argc;
    box_spatial_bounds_call(ctx, *(ecs_entity_t*)argv[0].ptr, true, result->ptr);
}

/** Set the SpatialSubtree of an entity and its ancestors that are watched, which stop being
 * watched until the calls that read them run again. The set is deferred to the stage, so the
 * calls run once the change that is observed is done.
 *
 * @param stage The stage of the observer
 * @param index The index
 * @param e The entity
 */
static void box_spatial_bounds_touch(
    ecs_world_t *stage,
    box_spatial_t *index,
    ecs_entity_t e)
{
    for (; e; e = ecs_get_parent(stage, e)) {
        if (ecs_map_remove(&index->watched, e)) {
            index->subtree_version ++;
            ecs_set(stage, e, SpatialSubtree, { index->subtree_version });
        }
    }
}

/** Notify the watched ancestors of entities that changed in a way that can change their bounds.
 * A WorldTransform that is set only counts for an entity that is posed by it.
 *
 * @param it The iterator of the observer
 */
static void BoxSpatialOnSubtree(
    ecs_iter_t *it)
{
    box_spatial_t *index = it->ctx;
    bool posed = it->event == EcsOnSet && it->event_id == ecs_id(WorldTransform);
    int32_t i;
    if (ecs_map_count(&index->watched) && !ecs_is_fini(it->world)) {
        for (i = 0; i < it->count; i ++) {
            ecs_entity_t e = it->entities[i];
            if (!posed || ecs_has_id(it->world, e, ManualTransform) ||
                !ecs_has(it->world, e, Position))
            {
                box_spatial_bounds_touch(it->stage, index, ecs_get_parent(it->world, e));
            }
        }
    }
}

/** Register an observer of a change that can change the bounds of a subtree.
 *
 * @param world The world
 * @param name Name of the observer
 * @param id The component or tag
 * @param value Whether the id has a value, which is also observed when it is set
 */
static void box_spatial_bounds_observe(
    ecs_world_t *world,
    const char *name,
    ecs_id_t id,
    bool value)
{
    box_state_observer(world, SpatialIndex, {
        .entity = ecs_entity(world, { .name = name }),
        .query.terms = {{ .id = id }},
        .query.flags = EcsQueryMatchDisabled | EcsQueryMatchPrefab,
        .events = { EcsOnAdd, EcsOnRemove, value ? EcsOnSet : 0 },
        .callback = BoxSpatialOnSubtree
    });
}

/** Register the observers of the changes that can change the bounds of a subtree: of the local
 * transforms, the poses of entities without one, the shapes, the UI elements, the hierarchy and
 * the entities left out.
 *
 * @param world The world
 */
static void box_spatial_bounds_observers(
    ecs_world_t *world)
{
    box_spatial_bounds_observe(world, "SubtreeOnPosition", ecs_id(Position), true);
    box_spatial_bounds_observe(world, "SubtreeOnRotation", ecs_id(Rotation), true);
    box_spatial_bounds_observe(world, "SubtreeOnScale", ecs_id(Scale), true);
    box_spatial_bounds_observe(world, "SubtreeOnWorldTransform", ecs_id(WorldTransform), true);
    box_spatial_bounds_observe(world, "SubtreeOnManual", ManualTransform, false);
    box_spatial_bounds_observe(world, "SubtreeOnShape", ecs_id(ShapeMesh), true);
    box_spatial_bounds_observe(world, "SubtreeOnSurface", ecs_id(ShapeSurface), true);
    box_spatial_bounds_observe(world, "SubtreeOnElement", ecs_id(LayoutBounds), true);
    box_spatial_bounds_observe(world, "SubtreeOnText", ecs_id(TextBounds), true);
    box_spatial_bounds_observe(world, "SubtreeOnPrefab", EcsPrefab, false);
    box_spatial_bounds_observe(world, "SubtreeOnIgnore", SpatialIgnore, false);
    box_spatial_bounds_observe(world, "SubtreeOnChildOf", ecs_pair(EcsChildOf, EcsWildcard),
        false);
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

    ecs_function(world, {
        .name = "flat_bounds",
        .return_type = ecs_id(WorldBounds),
        .params = {{ "entity", ecs_id(ecs_entity_t) }},
        .callback = box_spatial_flat_bounds_function,
        .reactive = true
    });

    box_spatial_bounds_observers(world);
}
