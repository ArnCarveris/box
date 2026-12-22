/**
 * @file spatial/spatial.c
 * @brief Registers box.spatial and keeps the index of every scene up to date.
 *
 * Observers collect changed shapes and subtrees, so an update only bounds what changed. Moved
 * leaves and movers (mover.c) with the dynamic UI elements that follow them are placed by the
 * first query of a frame, or by box.spatial.Update when the last frame queried.
 *
 * A shape with DynamicTransform is indexed under its mover and a dynamic UI element follows it.
 * SpatialIgnore subtrees are not indexed; adding or removing the tag or DynamicTransform walks
 * the subtree.
 */

#include "index.h"
#include "layout.h"
#include "../geometry/mesh_cache.h"

ECS_COMPONENT_DECLARE(SpatialProxy);
ECS_COMPONENT_DECLARE(SpatialSubtree);
ECS_COMPONENT_DECLARE(SpatialIndex);
ECS_TAG_DECLARE(SpatialIgnore);

/** Construct SpatialProxy values that are not indexed.
 *
 * @param ptr The components
 * @param count Number of components
 * @param ti Type info
 */
static void box_spatial_proxy_ctor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    SpatialProxy *proxies = ptr;
    int32_t i;
    (void)ti;
    for (i = 0; i < count; i ++) {
        proxies[i] = (SpatialProxy){
            .item = -1, .mover = -1, .member = -1, .follow = -1, .follower = -1
        };
    }
}

/** Copy SpatialProxy values: a copy is a new entity that is not indexed yet.
 *
 * @param dst The destination components
 * @param src The source components
 * @param count Number of components
 * @param ti Type info
 */
static void box_spatial_proxy_copy(
    void *dst,
    const void *src,
    int32_t count,
    const ecs_type_info_t *ti)
{
    (void)src;
    box_spatial_proxy_ctor(dst, count, ti);
}

/** Move SpatialProxy values with the entity they belong to.
 *
 * @param dst The destination components
 * @param src The source components
 * @param count Number of components
 * @param ti Type info
 */
static void box_spatial_proxy_move(
    void *dst,
    void *src,
    int32_t count,
    const ecs_type_info_t *ti)
{
    ecs_os_memcpy(dst, src, ti->size * count);
}

/** Get the index of a world without placing the dynamic entities. While ecs_fini deletes the
 * entities the index keeps the deleted ones until it is freed whole, so the world has none.
 *
 * @param world The world
 * @return The index, NULL when box.spatial was not imported or the world is deleted
 */
static box_spatial_t* box_spatial_get(
    const ecs_world_t *world)
{
    return box_types_fini(world) ? NULL : box_state(world, SpatialIndex);
}

/** Free the index.
 *
 * @param ctx The index
 */
static void box_spatial_release(
    void *ctx)
{
    box_spatial_free(ctx);
}

/** Add an entity with a proxy to the changed entities unless it is in the list.
 *
 * @param world The world
 * @param index The index
 * @param e The entity
 * @param rescope The scene of the entity may have changed
 */
static void box_spatial_mark(
    ecs_world_t *world,
    box_spatial_t *index,
    ecs_entity_t e,
    bool rescope)
{
    SpatialProxy *p = ecs_get_mut(world, e, SpatialProxy);
    if (p) {
        p->rescope |= rescope;
    }

    if (p && !p->dirty) {
        p->dirty = true;
        *ecs_vec_append_t(NULL, &index->dirty, ecs_entity_t) = e;
    }
}

/** Take an entity out of the index.
 *
 * @param index The index
 * @param p The proxy of the entity
 */
static void box_spatial_unindex(
    box_spatial_t *index,
    SpatialProxy *p)
{
    box_spatial_scene_t *s = p->item >= 0 ? box_spatial_scene(index, p->scene) : NULL;
    if (s) {
        box_spatial_item_remove(index, s, p->item);
    }

    p->item = -1;
    p->scene = 0;
}

/** Take an entity out of the index and out of its mover.
 *
 * @param world The world
 * @param index The index
 * @param p The proxy of the entity
 * @param e The entity
 */
static void box_spatial_forget(
    ecs_world_t *world,
    box_spatial_t *index,
    SpatialProxy *p,
    ecs_entity_t e)
{
    box_spatial_unindex(index, p);
    if (p->mover >= 0) {
        box_spatial_mover_leave(index, p);
    }

    if (p->follow >= 0) {
        box_spatial_mover_unfollow(world, index, p, e);
    }
}

/** Mark the entities of an observer event as changed.
 *
 * @param it The iterator of the observer
 */
static void BoxSpatialOnChange(
    ecs_iter_t *it)
{
    int32_t i;
    if (!ecs_is_fini(it->world)) {
        for (i = 0; i < it->count; i ++) {
            box_spatial_mark(it->world, it->ctx, it->entities[i], false);
        }
    }
}

/** Mark the entities whose static transform was computed.
 *
 * @param world The world
 * @param entities The entities
 * @param count Number of entities
 * @param ctx The index
 */
static void box_spatial_on_moved(
    ecs_world_t *world,
    const ecs_entity_t *entities,
    int32_t count,
    void *ctx)
{
    int32_t i;
    for (i = 0; i < count; i ++) {
        box_spatial_mark(world, ctx, entities[i], false);
    }
}

/** Remember the entities of an observer event as roots of subtrees that may change scene.
 *
 * @param it The iterator of the observer
 */
static void BoxSpatialOnRescope(
    ecs_iter_t *it)
{
    box_spatial_t *index = it->ctx;
    int32_t i;
    if (!ecs_is_fini(it->world)) {
        for (i = 0; i < it->count; i ++) {
            *ecs_vec_append_t(NULL, &index->rescoped, ecs_entity_t) = it->entities[i];
        }
    }
}

/** Bound the shapes of a mover again and place its followers when a local transform under it
 * changed: the place of the entity in the frame of its mover moved. A mover that moves itself
 * only places its leaf and its followers.
 *
 * @param it The iterator of the observer
 */
static void BoxSpatialOnLocal(
    ecs_iter_t *it)
{
    box_spatial_t *index = it->ctx;
    int32_t i;
    if (!ecs_is_fini(it->world) && index->live_movers &&
        box_transform_dynamic(it->world, it->table))
    {
        for (i = 0; i < it->count; i ++) {
            if (!ecs_owns_id(it->world, it->entities[i], DynamicTransform)) {
                box_spatial_mover_touch(it->world, index, it->entities[i]);
            }
        }
    }
}

/** Mark the static entities whose WorldTransform was set; the descendants of a ManualTransform
 * entity arrive through box_transform_on_moved once their static transform is computed. A
 * dynamic ManualTransform entity moves its subtree in the frame of its mover.
 *
 * @param it The iterator of the observer
 */
static void BoxSpatialOnWorld(
    ecs_iter_t *it)
{
    if (!box_transform_dynamic(it->world, it->table)) {
        BoxSpatialOnChange(it);
    } else if (ecs_table_has_id(it->world, it->table, ManualTransform)) {
        BoxSpatialOnLocal(it);
    }
}

/** Take entities that lose their shape out of the index.
 *
 * @param it The iterator of the observer
 */
static void BoxSpatialOnRemove(
    ecs_iter_t *it)
{
    int32_t i;
    if (!ecs_is_fini(it->world)) {
        for (i = 0; i < it->count; i ++) {
            SpatialProxy *p = ecs_get_mut(it->world, it->entities[i], SpatialProxy);
            if (p) {
                box_spatial_forget(it->world, it->ctx, p, it->entities[i]);
            }
        }
    }
}

/** Take entities that lose their shape out of the index, and mark the ones that stay so the
 * next update indexes them as a UI element.
 *
 * @param it The iterator of the observer
 */
static void BoxSpatialOnShapeRemove(
    ecs_iter_t *it)
{
    int32_t i;
    BoxSpatialOnRemove(it);
    bool stays = it->other_table && ecs_table_get_type(it->other_table)->count;
    if (!ecs_is_fini(it->world) && stays) {
        for (i = 0; i < it->count; i ++) {
            box_spatial_mark(it->world, it->ctx, it->entities[i], false);
        }
    }
}

/** Flag the items of entities that are disabled or enabled, so queries skip them or see them
 * again right away, without waiting for the next update.
 *
 * @param it The iterator of the observer
 */
static void BoxSpatialOnDisabled(
    ecs_iter_t *it)
{
    box_spatial_t *index = it->ctx;
    bool disabled = it->event == EcsOnAdd;
    int32_t i;
    if (!ecs_is_fini(it->world)) {
        for (i = 0; i < it->count; i ++) {
            const SpatialProxy *p = ecs_get(it->world, it->entities[i], SpatialProxy);
            box_spatial_scene_t *s = p && p->item >= 0 ?
                box_spatial_scene(index, p->scene) : NULL;
            if (s) {
                box_spatial_item_t *item = box_spatial_item(s, p->item);
                s->revision += item->tree != BOX_SPATIAL_DYNAMIC && item->disabled != disabled;
                item->disabled = disabled;
            }

            if (p && p->mover >= 0) {
                box_spatial_mover_disable(index, p, disabled);
            }
        }
    }
}

/** Get the unit mesh of a shape.
 *
 * @param cache The mesh cache
 * @param shape The shape
 * @return The mesh, NULL when the shape has no mesh with vertices
 */
static const box_mesh_t* box_spatial_mesh(
    const box_mesh_cache_t *cache,
    const ShapeMesh *shape)
{
    const box_mesh_t *result = cache && shape->mesh ?
        box_mesh_cache_get(cache, shape->mesh) : NULL;

    return result && result->vertex_count ? result : NULL;
}

bool box_spatial_shape_local(
    const box_mesh_t *mesh,
    const ShapeSurface *surface,
    const vec3 scale,
    vec3 min,
    vec3 max)
{
    bool bounded = surface && surface->surface.p[0][0] != 0;
    const float *lo = bounded ? surface->min : mesh ? mesh->min : NULL;
    const float *hi = bounded ? surface->max : mesh ? mesh->max : NULL;
    int32_t i;
    for (i = 0; mesh && i < 3; i ++) {
        float a = lo[i] * scale[i];
        float b = hi[i] * scale[i];
        min[i] = a < b ? a : b;
        max[i] = a < b ? b : a;
    }

    return mesh != NULL;
}

/** Get the local bounds of an entity: the unit mesh bounds of its shape times the instance
 * scale, else the area of a UI element without a shape (LayoutBounds, else TextBounds) in the
 * XY plane around its origin, which picks it only with a WorldTransform.
 *
 * @param world The world
 * @param cache The mesh cache
 * @param e The entity
 * @param min Receives the minimum corner
 * @param max Receives the maximum corner
 * @param ui Receives whether the entity is a UI element
 * @param ctx Script context, when recording dependencies
 * @return false when the entity has nothing to index
 */
bool box_spatial_local(
    const ecs_world_t *world,
    const box_mesh_cache_t *cache,
    ecs_entity_t e,
    vec3 min,
    vec3 max,
    bool *ui,
    const ecs_function_ctx_t *ctx)
{
    bool terrain = ecs_id(Terrain) && ecs_has(world, e, Terrain);
    const ShapeMesh *shape = terrain ? NULL : ecs_get(world, e, ShapeMesh);
    const LayoutBounds *lb = shape || terrain ? NULL : ecs_get(world, e, LayoutBounds);
    const TextBounds *tb = shape || lb ? NULL : ecs_get(world, e, TextBounds);
    bool result = false;
    *ui = false;
    if (ctx) {
        ecs_function_read(ctx, e, ecs_id(ShapeMesh));
        ecs_function_read_has(ctx, e, ecs_id(ShapeMesh));
        if (shape) {
            ecs_function_read(ctx, e, ecs_id(ShapeSurface));
            ecs_function_read_has(ctx, e, ecs_id(ShapeSurface));
        } else {
            ecs_function_read_has(ctx, e, ecs_id(WorldTransform));
            ecs_function_read(ctx, e, ecs_id(LayoutBounds));
            ecs_function_read_has(ctx, e, ecs_id(LayoutBounds));
            if (!lb) {
                ecs_function_read(ctx, e, ecs_id(TextBounds));
                ecs_function_read_has(ctx, e, ecs_id(TextBounds));
            }
        }
    }

    if (shape) {
        result = box_spatial_shape_local(box_spatial_mesh(cache, shape),
            ecs_get(world, e, ShapeSurface), shape->scale, min, max);
    } else if ((lb || tb) && ecs_has(world, e, WorldTransform)) {
        float w = lb ? lb->width : tb->width, h = lb ? lb->height : tb->height;
        glm_vec3_copy((vec3){ -w * 0.5f, -h * 0.5f, 0 }, min);
        glm_vec3_copy((vec3){ w * 0.5f, h * 0.5f, 0 }, max);
        *ui = true;
        result = true;
    }

    return result;
}

/** Classify the solid of a shape from the shape component its mesh was generated for, so that
 * a shape a Bevel rounds is not the plain solid of its host.
 *
 * @param world The world
 * @param cache The mesh cache
 * @param e The shape
 * @return The solid
 */
static box_spatial_solid_t box_spatial_solid(
    const ecs_world_t *world,
    const box_mesh_cache_t *cache,
    ecs_entity_t e)
{
    const ShapeMesh *shape = ecs_get(world, e, ShapeMesh);
    ecs_entity_t component = shape && cache ? box_mesh_cache_component(cache, shape->mesh) : 0;
    box_spatial_solid_t result = BoxSpatialSolidMesh;
    if (component == ecs_id(Box) || component == ecs_id(Quad)) {
        result = BoxSpatialSolidBox;
    } else if (component == ecs_id(Sphere) || component == ecs_id(IcoSphere)) {
        result = BoxSpatialSolidSphere;
    } else if (component == ecs_id(Cylinder)) {
        result = BoxSpatialSolidCylinder;
    } else if (component == ecs_id(Capsule)) {
        result = BoxSpatialSolidCapsule;
    }

    return result;
}

/** Hash the world transform and the local bounds of an entity, which tell whether a static or
 * UI item changed where its world bounds did not.
 *
 * @param t The world transform
 * @param l_min Minimum corner of the local bounds
 * @param l_max Maximum corner of the local bounds
 * @return The hash, never 0
 */
static uint32_t box_spatial_signature(
    const WorldTransform *t,
    const vec3 l_min,
    const vec3 l_max)
{
    float values[22];
    uint64_t h = 0x9E3779B97F4A7C15ull;
    int32_t i;
    ecs_os_memcpy(values, t->position, sizeof(dvec3));
    ecs_os_memcpy(&values[6], t->basis, sizeof(mat3));
    glm_vec3_copy(ECS_CONST_CAST(float*, l_min), &values[15]);
    glm_vec3_copy(ECS_CONST_CAST(float*, l_max), &values[18]);
    values[21] = 0.0f;
    for (i = 0; i < 22; i += 2) {
        uint64_t w;
        ecs_os_memcpy(&w, &values[i], sizeof(uint64_t));
        h = (h ^ w) * 0xBF58476D1CE4E5B9ull;
        h ^= h >> 29;
    }

    uint32_t result = (uint32_t)(h ^ (h >> 32));

    return result ? result : 1;
}

/** Check whether an entity or one of its ancestors has SpatialIgnore, and find its owner: the
 * body of a CameraController or FirstPersonController it belongs to.
 *
 * @param world The world
 * @param e The entity
 * @param owner Receives the nearest of it and its ancestors with a controller, 0 for none
 * @return Whether the entity stays out of the index
 */
static bool box_spatial_ignored(
    const ecs_world_t *world,
    ecs_entity_t e,
    ecs_entity_t *owner)
{
    bool result = false;
    *owner = 0;
    for (; e && !result; e = ecs_get_parent(world, e)) {
        result = ecs_has_id(world, e, SpatialIgnore);
        if (!*owner && (ecs_has(world, e, CameraController) ||
            ecs_has(world, e, FirstPersonController)))
        {
            *owner = e;
        }
    }

    return result;
}

/** Place a changed entity in the index of its scene, or take it out.
 *
 * A prefab or an entity under SpatialIgnore is checked first, so the shapes of a streamed
 * subtree that stays out of the index cost neither a world transform nor bounds.
 *
 * @param world The world
 * @param index The index
 * @param cache The mesh cache
 * @param e The entity
 */
static void box_spatial_refresh(
    ecs_world_t *world,
    box_spatial_t *index,
    const box_mesh_cache_t *cache,
    ecs_entity_t e)
{
    vec3 min, max;
    ecs_entity_t scene = 0;
    bool dynamic = false;
    SpatialProxy *p = ecs_is_alive(world, e) ? ecs_get_mut(world, e, SpatialProxy) : NULL;
    if (!p) {
        goto done;
    }

    bool rescope = p->rescope || p->item < 0;
    p->dirty = false;
    p->rescope = false;
    WorldTransform t_buf;
    vec3 l_min, l_max;
    bool ui = false;
    ecs_entity_t owner = 0;
    bool candidate = !ecs_has_id(world, e, EcsPrefab) && !box_spatial_ignored(world, e, &owner);
    const WorldTransform *t = candidate ? box_transform_world(world, e, &t_buf) : NULL;
    bool indexed = t && box_spatial_local(world, cache, e, l_min, l_max, &ui, NULL);
    if (indexed) {
        box_transform_bounds(t, l_min, l_max, min, max);
        scene = rescope ? box_view_scene_of(world, e) : p->scene;
        dynamic = ecs_has_id(world, e, DynamicTransform);
    }

    box_spatial_solid_t solid = indexed && !ui ? box_spatial_solid(world, cache, e) :
        BoxSpatialSolidBox;
    ecs_entity_t mover = indexed && dynamic ? box_transform_mover_of(world, e) : 0;
    ecs_entity_t member_of = ui ? 0 : mover;
    ecs_entity_t follow = ui ? mover : 0;
    if (p->mover >= 0 && box_spatial_mover(index, p->mover)->entity != member_of) {
        box_spatial_mover_leave(index, p);
    }

    if (p->follow >= 0 && box_spatial_mover(index, p->follow)->entity != follow) {
        box_spatial_mover_unfollow(world, index, p, e);
    }

    if (p->item >= 0 && (!indexed || scene != p->scene || member_of)) {
        box_spatial_unindex(index, p);
    }

    if (member_of) {
        box_spatial_mover_join(world, index, p, e, member_of, l_min, l_max, solid, owner,
            ecs_has_id(world, e, EcsDisabled));
        index->stats.updated ++;
        goto done;
    }

    int32_t tree = ui ? BOX_SPATIAL_UI : dynamic ? BOX_SPATIAL_DYNAMIC : BOX_SPATIAL_STATIC;
    box_spatial_scene_t *s = NULL;
    if (indexed && p->item < 0) {
        s = box_spatial_scene_ensure(index, scene);
        p->scene = scene;
        p->item = box_spatial_item_add(s, e, tree, min, max, index->frame);
        box_spatial_item(s, p->item)->disabled = ecs_has_id(world, e, EcsDisabled);
    } else if (indexed) {
        s = box_spatial_scene(index, scene);
        box_spatial_item_set(s, p->item, tree, min, max, index->frame);
    }

    box_spatial_item_t *item = indexed ? box_spatial_item(s, p->item) : NULL;
    if (item) {
        glm_vec3_copy(l_min, item->shape_min);
        glm_vec3_copy(l_max, item->shape_max);
        item->solid = solid;
        item->owner = owner;
    }

    if (item && tree != BOX_SPATIAL_DYNAMIC) {
        uint32_t sig = box_spatial_signature(t, l_min, l_max);
        s->revision += item->sig != sig && item->sig != 0;
        item->sig = sig;
    }

    index->stats.updated += indexed;
    if (follow && p->follow < 0) {
        box_spatial_mover_follow(world, index, p, e, follow);
    }
done:
    return;
}

/** Mark every entity of changed subtrees, the roots included.
 *
 * @param world The world
 * @param index The index
 * @param roots The roots of the subtrees
 * @param rescope The scene of the subtrees may have changed
 */
static void box_spatial_walk(
    ecs_world_t *world,
    box_spatial_t *index,
    ecs_vec_t *roots,
    bool rescope)
{
    int32_t i;
    for (i = 0; i < ecs_vec_count(roots); i ++) {
        ecs_entity_t root = *ecs_vec_get_t(roots, ecs_entity_t, i);
        if (!ecs_is_alive(world, root)) {
            continue;
        }

        *ecs_vec_append_t(NULL, &index->walk, ecs_entity_t) = root;
        while (ecs_vec_count(&index->walk)) {
            ecs_entity_t e = *ecs_vec_last_t(&index->walk, ecs_entity_t);
            ecs_vec_remove_last(&index->walk);
            box_spatial_mark(world, index, e, rescope);
            ecs_iter_t it = ecs_children(world, e);
            while (ecs_children_next(&it)) {
                int32_t c;
                for (c = 0; c < it.count; c ++) {
                    *ecs_vec_append_t(NULL, &index->walk, ecs_entity_t) = it.entities[c];
                }
            }
        }
    }

    ecs_vec_clear(roots);
}

/** Place the movers with their followers and move the static and UI leaves of the last update,
 * once per update.
 *
 * @param world The world
 * @param index The index
 */
static void box_spatial_sync(
    const ecs_world_t *world,
    box_spatial_t *index)
{
    if (index->stale) {
        index->stale = false;
        index->stats.rebound += box_spatial_movers_place(world, index);
        box_spatial_move(index);
        index->stats.moved += box_spatial_settle(index);
    }
}

box_spatial_t* box_spatial_of(
    const ecs_world_t *world)
{
    box_spatial_t *index = box_spatial_get(world);
    if (index) {
        index->queried = true;
        box_spatial_sync(world, index);
    }

    return index;
}

/** Compute the bounds of the changed entities, commit the new static ones and mark the
 * leaves stale.
 *
 * When the index was queried since the last update the leaves are placed at once, as the
 * next frame most likely queries again: its first query then finds them in place.
 *
 * An update without changed entities, subtrees, movers or emptied scenes visits nothing.
 *
 * @param world The world
 * @param index The index
 */
static void box_spatial_process(
    ecs_world_t *world,
    box_spatial_t *index)
{
    bool queried = index->queried;
    int32_t i;
    index->queried = false;
    index->stats.updated = 0;
    index->stats.rebound = 0;
    index->stats.moved = 0;
    index->stats.visited = 0;
    index->frame ++;
    index->stale = true;
    box_spatial_movers_drain(index);
    if (ecs_vec_count(&index->rescoped) || ecs_vec_count(&index->dirty) ||
        ecs_vec_count(&index->changed) || ecs_vec_count(&index->empty))
    {
        const box_mesh_cache_t *cache = box_mesh_cache_of(world);
        box_spatial_walk(world, index, &index->rescoped, true);
        for (i = 0; i < ecs_vec_count(&index->dirty); i ++) {
            box_spatial_refresh(world, index, cache,
                *ecs_vec_get_t(&index->dirty, ecs_entity_t, i));
        }

        index->stats.visited = ecs_vec_count(&index->dirty) + ecs_vec_count(&index->changed);
        ecs_vec_clear(&index->dirty);
        box_spatial_movers_refit(world, index);
        box_spatial_commit(index);
    }

    if (queried) {
        box_spatial_sync(world, index);
    }
}

/** Update the index once the transforms of the frame are known.
 *
 * @param it The iterator of the system
 */
static void BoxSpatialUpdate(
    ecs_iter_t *it)
{
    box_spatial_process(it->stage, it->ctx);
}

void box_spatial_update(
    ecs_world_t *world)
{
    box_spatial_t *index = box_spatial_get(world);
    if (index) {
        box_spatial_process(world, index);
        box_spatial_sync(world, index);
    }
}

void box_spatial_rebuild(
    ecs_world_t *world)
{
    box_spatial_t *index = box_spatial_get(world);
    if (!index) {
        goto done;
    }

    box_spatial_process(world, index);
    box_spatial_sync(world, index);
    box_spatial_scenes_t it = box_spatial_scenes(index);
    box_spatial_scene_t *s;
    while ((s = box_spatial_scenes_next(&it))) {
        box_spatial_scene_rebuild(index, s);
    }

done:
    return;
}

uint64_t box_spatial_static_revision(
    const ecs_world_t *world,
    ecs_entity_t scene)
{
    const box_spatial_t *index = box_spatial_get(world);
    const box_spatial_scene_t *s = index ? box_spatial_scene(index, scene) : NULL;
    uint64_t result = 0;
    if (s) {
        result = s->revision;
    } else if (index) {
        result = index->revision;
    }

    return result;
}

void box_spatial_stats(
    const ecs_world_t *world,
    box_spatial_stats_t *stats)
{
    const box_spatial_t *index = box_spatial_get(world);
    ecs_os_memset_t(stats, 0, box_spatial_stats_t);
    if (!index) {
        goto done;
    }

    *stats = index->stats;
    box_spatial_scenes_t it = box_spatial_scenes(index);
    const box_spatial_scene_t *s;
    while ((s = box_spatial_scenes_next(&it))) {
        stats->scenes += s->count ? 1 : 0;
        stats->entities += s->count;
    }

    int32_t i;
    for (i = 0; i < ecs_vec_count(&index->movers); i ++) {
        const box_spatial_mover_t *m = box_spatial_mover(index, i);
        if (m->entity && m->item >= 0) {
            stats->movers ++;
            stats->entities += m->live - 1;
        }
    }

done:
    return;
}

/** Register an observer of the index, which also matches disabled entities and runs with the
 * index as it->ctx while the world has it.
 *
 * @param world The world
 * @param name Name of the observer
 * @param desc Terms and events of the observer
 * @param callback What the observer does
 */
static void box_spatial_observer(
    ecs_world_t *world,
    const char *name,
    ecs_observer_desc_t desc,
    ecs_iter_action_t callback)
{
    desc.entity = ecs_entity(world, { .name = name });
    desc.callback = callback;
    desc.query.flags |= EcsQueryMatchDisabled;
    box_types_state_observer(world, ecs_id(SpatialIndex), &desc);
}

/** Mark the entities that gain or lose DynamicTransform as changed while the world has the
 * index.
 *
 * @param it The iterator of the box.transform observer
 */
static void BoxSpatialOnDynamic(
    ecs_iter_t *it)
{
    it->ctx = box_spatial_get(it->world);
    if (it->ctx) {
        BoxSpatialOnChange(it);
    }
}

/** Follow static transforms: the entities whose WorldTransform was set, added or removed, and
 * the entities whose static transform was computed through box_transform_on_moved. An entity
 * without a WorldTransform has no place in the world and is not indexed, as it is not drawn.
 *
 * @param world The world
 * @param index The index
 */
static void box_spatial_transform_observers(
    ecs_world_t *world,
    box_spatial_t *index)
{
    box_spatial_observer(world, "SpatialOnWorldTransform", (ecs_observer_desc_t){
        .query.terms = {{ .id = ecs_id(WorldTransform) }},
        .events = { EcsOnSet } }, BoxSpatialOnWorld);
    box_spatial_observer(world, "SpatialOnWorldTransformAdd", (ecs_observer_desc_t){
        .query.terms = {{ .id = ecs_id(WorldTransform) }},
        .events = { EcsOnAdd, EcsOnRemove } }, BoxSpatialOnChange);
    box_transform_on_moved(world, box_spatial_on_moved, index, NULL);
}

/** Follow the local transforms under movers, which move shapes in the frame of their mover.
 *
 * @param world The world
 */
static void box_spatial_local_observers(
    ecs_world_t *world)
{
    ecs_id_t ids[] = { ecs_id(Position), ecs_id(Rotation), ecs_id(Scale) };
    const char *names[] = { "SpatialOnPosition", "SpatialOnRotation", "SpatialOnScale" };
    int32_t i;
    for (i = 0; i < 3; i ++) {
        box_spatial_observer(world, names[i], (ecs_observer_desc_t){
            .query.terms = {{ .id = ids[i] }},
            .events = { EcsOnSet } }, BoxSpatialOnLocal);
    }
}

/** Register the observers that collect changed entities and changed subtrees.
 *
 * A disabled entity stays in the index, with its item flagged so no query or ray sees it until
 * it is enabled again. The observers match disabled entities, so deleting one, removing its
 * shape or changing its bounds or scene still updates the index.
 *
 * @param world The world
 * @param index The index
 */
static void box_spatial_observers(
    ecs_world_t *world,
    box_spatial_t *index)
{
    box_spatial_observer(world, "SpatialOnPrefab", (ecs_observer_desc_t){
        .query.terms = {{ .id = EcsPrefab }},
        .query.flags = EcsQueryMatchPrefab,
        .events = { EcsOnAdd, EcsOnRemove } }, BoxSpatialOnChange);
    box_spatial_observer(world, "SpatialOnDisabled", (ecs_observer_desc_t){
        .query.terms = {{ .id = EcsDisabled }},
        .events = { EcsOnAdd, EcsOnRemove } }, BoxSpatialOnDisabled);
    box_spatial_observer(world, "SpatialOnShape", (ecs_observer_desc_t){
        .query.terms = {{ .id = ecs_id(ShapeMesh) }},
        .events = { EcsOnSet } }, BoxSpatialOnChange);
    box_spatial_observer(world, "SpatialOnShapeRemove", (ecs_observer_desc_t){
        .query.terms = {{ .id = ecs_id(ShapeMesh) }},
        .events = { EcsOnRemove } }, BoxSpatialOnShapeRemove);
    box_spatial_observer(world, "SpatialOnElement", (ecs_observer_desc_t){
        .query.terms = {{ .id = ecs_id(LayoutBounds) }},
        .events = { EcsOnSet, EcsOnRemove } }, BoxSpatialOnChange);
    box_spatial_observer(world, "SpatialOnText", (ecs_observer_desc_t){
        .query.terms = {{ .id = ecs_id(TextBounds) }},
        .events = { EcsOnSet, EcsOnRemove } }, BoxSpatialOnChange);
    box_spatial_observer(world, "SpatialOnProxyRemove", (ecs_observer_desc_t){
        .query.terms = {{ .id = ecs_id(SpatialProxy) }},
        .events = { EcsOnRemove } }, BoxSpatialOnRemove);
    box_transform_on_dynamic(world, BoxSpatialOnDynamic, NULL, NULL);
    box_spatial_observer(world, "SpatialOnScene", (ecs_observer_desc_t){
        .query.terms = {{ .id = ecs_id(Scene) }},
        .events = { EcsOnAdd, EcsOnRemove } }, BoxSpatialOnRescope);
    box_spatial_observer(world, "SpatialOnChildOf", (ecs_observer_desc_t){
        .query.terms = {{ .id = ecs_pair(EcsChildOf, EcsWildcard) }},
        .events = { EcsOnAdd, EcsOnRemove } }, BoxSpatialOnRescope);
    box_spatial_observer(world, "SpatialOnParent", (ecs_observer_desc_t){
        .query.terms = {{ .id = ecs_id(EcsParent) }},
        .events = { EcsOnSet, EcsOnRemove } }, BoxSpatialOnRescope);
    box_spatial_observer(world, "SpatialOnMover", (ecs_observer_desc_t){
        .query.terms = {{ .id = DynamicTransform, .src.id = EcsSelf }},
        .events = { EcsOnAdd, EcsOnRemove } }, BoxSpatialOnRescope);
    box_spatial_observer(world, "SpatialOnIgnore", (ecs_observer_desc_t){
        .query.terms = {{ .id = SpatialIgnore }},
        .events = { EcsOnAdd, EcsOnRemove } }, BoxSpatialOnRescope);
    box_spatial_observer(world, "SpatialOnCameraController", (ecs_observer_desc_t){
        .query.terms = {{ .id = ecs_id(CameraController) }},
        .events = { EcsOnAdd, EcsOnRemove } }, BoxSpatialOnRescope);
    box_spatial_observer(world, "SpatialOnFirstPersonController", (ecs_observer_desc_t){
        .query.terms = {{ .id = ecs_id(FirstPersonController) }},
        .events = { EcsOnAdd, EcsOnRemove } }, BoxSpatialOnRescope);
    box_spatial_transform_observers(world, index);
    box_spatial_local_observers(world);
}

void BoxSpatialImport(
    ecs_world_t *world)
{
    ECS_MODULE(world, BoxSpatial);
    ECS_IMPORT(world, BoxRender);
    ECS_IMPORT(world, BoxControllers);

    ecs_set_name_prefix(world, "Spatial");

    box_spatial_layout_init(world);

    box_spatial_t *index = box_spatial_new(world);
    ECS_COMPONENT_DEFINE(world, SpatialProxy);
    ecs_set_hooks(world, SpatialProxy, {
        .ctor = box_spatial_proxy_ctor,
        .copy = box_spatial_proxy_copy,
        .move = box_spatial_proxy_move
    });
    ecs_add_pair(world, ecs_id(ShapeMesh), EcsWith, ecs_id(SpatialProxy));
    ecs_add_pair(world, ecs_id(LayoutBounds), EcsWith, ecs_id(SpatialProxy));
    ecs_add_pair(world, ecs_id(TextBounds), EcsWith, ecs_id(SpatialProxy));
    ECS_COMPONENT_DEFINE(world, SpatialSubtree);
    ecs_add_id(world, ecs_id(SpatialSubtree), EcsDontFragment);
    ECS_TAG_DEFINE(world, SpatialIgnore);
    ECS_COMPONENT_DEFINE(world, SpatialIndex);
    box_state_hooks_whole(world, SpatialIndex, box_spatial_release);
    ecs_singleton_set(world, SpatialIndex, { .index = index });

    box_spatial_observers(world, index);
    box_spatial_bounds_init(world);

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "Update" }),
        .phase = EcsOnStore,
        .run = BoxSpatialUpdate,
        .ctx = index
    });

    ecs_set_name_prefix(world, NULL);
}
