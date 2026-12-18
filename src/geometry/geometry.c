/**
 * @file geometry/geometry.c
 * @brief Registers the shape components of box.geometry and resolves shapes to cached meshes.
 */

#define BOX_GEOMETRY_IMPL
#include "shape2d.h"
#include "paths.h"
#include <math.h>

ECS_COMPONENT_DECLARE(ShapeMesh);
ECS_COMPONENT_DECLARE(ShapeSurface);

/** Check whether a shape supports masonry courses.
 *
 * @param id Component or pair to observe
 * @return True for a wall, sweep or box
 */
static bool box_course_host(
    ecs_entity_t id)
{
    return id == ecs_id(Shell) || id == ecs_id(Sweep) || id == ecs_id(Box);
}

/** Find the courses to bake into a shape.
 *
 * @param w The world
 * @param e Entity to inspect
 * @param shape Registered shape
 * @return Applicable courses or NULL
 */
static const Courses *box_shape_courses(
    const ecs_world_t *w,
    ecs_entity_t e,
    const box_shape_t *shape)
{
    const Courses *result = NULL;
    if (!box_course_host(shape->desc.component)) {
        goto done;
    }

    const Courses *c = ecs_get(w, e, Courses);
    result = c && c->pattern <= CoursesBrick && c->height > 0 && c->length > 0 &&
                   (c->relief > 0 || c->bevel > 0)
               ? c
               : NULL;
done:
    return result;
}

bool box_courses_baked(
    const ecs_world_t *w,
    ecs_entity_t e)
{
    const ShapeMesh *s = ecs_get(w, e, ShapeMesh);
    const box_mesh_cache_t *cache = box_mesh_cache_of(w);

    return s && box_course_host(box_mesh_cache_component(cache, s->mesh)) &&
           box_mesh_cache_get(cache, s->mesh)->colors;
}

/** Mesh and surface a shape value resolved to */
typedef struct box_shape_resolved_t {
    ShapeMesh mesh;       /**< The mesh and instance scale, holding a reference to the mesh */
    ShapeSurface surface; /**< The surface, p[0][0] is 0 for none */
} box_shape_resolved_t;

/** Construct ShapeMesh values without a mesh.
 *
 * @param ptr The values
 * @param count Number of values
 * @param ti The type info
 */
static void box_shape_mesh_ctor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    (void)ti;
    ShapeMesh *values = ptr;
    for (int32_t i = 0; i < count; i ++) {
        values[i] = (ShapeMesh){0};
        glm_vec3_one(values[i].scale);
    }
}

/** Destruct ShapeMesh values, dropping their mesh references.
 *
 * @param ptr The values
 * @param count Number of values
 * @param ti The type info
 */
static void box_shape_mesh_dtor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    ShapeMesh *values = ptr;
    for (int32_t i = 0; i < count; i ++) {
        box_shape_mesh_release(ti->hooks.ctx, &values[i]);
    }
}

/** Copy ShapeMesh values, taking a reference for every copy.
 *
 * @param dst_ptr The destination values
 * @param src_ptr The source values
 * @param count Number of values
 * @param ti The type info
 */
static void box_shape_mesh_copy(
    void *dst_ptr,
    const void *src_ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    ShapeMesh *dst = dst_ptr;
    const ShapeMesh *src = src_ptr;
    for (int32_t i = 0; i < count; i ++) {
        box_mesh_cache_keep(ti->hooks.ctx, src[i].mesh);
        box_shape_mesh_release(ti->hooks.ctx, &dst[i]);
        dst[i] = src[i];
    }
}

/** Move ShapeMesh values, the source gives up its references.
 *
 * @param dst_ptr The destination values
 * @param src_ptr The source values
 * @param count Number of values
 * @param ti The type info
 */
static void box_shape_mesh_move(
    void *dst_ptr,
    void *src_ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    ShapeMesh *dst = dst_ptr;
    ShapeMesh *src = src_ptr;
    for (int32_t i = 0; i < count; i ++) {
        if (&dst[i] != &src[i]) {
            box_shape_mesh_release(ti->hooks.ctx, &dst[i]);
            dst[i] = src[i];
            src[i].mesh = 0;
        }
    }
}

/** Whether a shape resolves to a surface, which its entities hold in ShapeSurface.
 *
 * @param shape The shape
 * @return True when the shape has a surface callback
 */
static bool box_shape_has_surface(
    const box_shape_t *shape)
{
    return shape->desc.surface != NULL;
}

/** Resolve one shape value to a mesh and an instance scale, taking a reference to the mesh.
 *
 * A value whose mesh has no triangles resolves to no mesh.
 *
 * @param shape The shape
 * @param value The shape value
 * @param resolved The resolved value
 */
static void box_shape_resolve_value(
    const box_shape_t *shape,
    box_shape_value_t value,
    box_shape_resolved_t *resolved)
{
    Sweep sweep;
    if (shape->desc.component == ecs_id(Sweep) && !((const Sweep*)value.ptr)->path) {
        sweep = *(const Sweep*)value.ptr;
        for (ecs_entity_t e = value.entity; e; e = ecs_get_parent(shape->world, e)) {
            if (ecs_has(shape->world, e, Path3D)) {
                sweep.path = e;
                break;
            }
        }

        value.ptr = &sweep;
    }

    *resolved = (box_shape_resolved_t){0};
    ShapeSurface *surface = &resolved->surface;
    resolved->mesh.mesh = box_mesh_cache_acquire_surface(shape->cache, shape, value,
        &surface->surface, surface->min, surface->max);
    glm_vec3_one(resolved->mesh.scale);
    const box_mesh_t *mesh = box_mesh_cache_get(shape->cache, resolved->mesh.mesh);
    if (!mesh || !mesh->vertex_count || !mesh->index_count) {
        box_shape_mesh_release(shape->cache, &resolved->mesh);
        *resolved = (box_shape_resolved_t){0};
        glm_vec3_one(resolved->mesh.scale);
    }

    if (shape->desc.scale) {
        shape->desc.scale(&(box_shape_input_t){
            .world = shape->world, .value = value.ptr, .ctx = shape->desc.ctx
        }, resolved->mesh.scale);
    }
}

/** Resolve the shape values of an event to meshes, taking a reference to each.
 *
 * Entities that inherit the shape take the mesh their source resolved. The source's own OnSet
 * runs before the event propagates to its instances, so an inherited shape such as a Mesh3 is
 * keyed once per prefab instead of once per instance.
 *
 * @param it The iterator
 * @param shape The shape
 * @param resolved The resolved values, one per entity
 */
static void box_shape_resolve(
    ecs_iter_t *it,
    const box_shape_t *shape,
    box_shape_resolved_t *resolved)
{
    const void *values = ecs_field_w_size(it, (size_t)shape->size, 0);
    bool self = ecs_field_is_self(it, 0);
    const ShapeMesh *shared = NULL;
    const ShapeSurface *shared_surface = NULL;
    if (!self) {
        shared = ecs_get(it->world, ecs_field_src(it, 0), ShapeMesh);
        shared_surface = ecs_get(it->world, ecs_field_src(it, 0), ShapeSurface);
    }

    for (int32_t i = 0; i < it->count; i ++) {
        const Courses *courses = box_shape_courses(it->world, it->entities[i], shape);
        if (shared && shared->mesh && !courses) {
            box_mesh_cache_keep(shape->cache, shared->mesh);
            resolved[i] = (box_shape_resolved_t){.mesh = *shared};
            if (shared_surface) {
                resolved[i].surface = *shared_surface;
            }
        } else {
            const void *value = ECS_ELEM(values, shape->size, self ? i : 0);
            box_shape_resolve_value(shape,
                (box_shape_value_t){value, courses, it->entities[i]}, &resolved[i]);
        }
    }
}

/** Write the surface of a resolved shape to the ShapeSurface of an entity.
 *
 * ShapeSurface comes with the shapes that have a surface through the With trait, so it is
 * written in place. An entity whose shape has no surface loses ShapeSurface, except a prefab,
 * which keeps it zeroed as it keeps ShapeMesh (box_shape_drop).
 *
 * @param world The world
 * @param stage The stage for structural changes
 * @param shape The shape
 * @param e The entity
 * @param resolved The resolved surface
 * @return True when the ShapeSurface of the entity changed
 */
static bool box_shape_write_surface(
    ecs_world_t *world,
    ecs_world_t *stage,
    const box_shape_t *shape,
    ecs_entity_t e,
    const ShapeSurface *resolved)
{
    bool result = false;
    bool has = box_shape_has_surface(shape);
    ShapeSurface *dst = ecs_get_mut(world, e, ShapeSurface);
    if (dst && (has || ecs_has_id(world, e, EcsPrefab))) {
        result = !glm_vec3_eqv(dst->min, ECS_CONST_CAST(float*, resolved->min)) ||
            !glm_vec3_eqv(dst->max, ECS_CONST_CAST(float*, resolved->max)) ||
            ecs_os_memcmp_t(&dst->surface, &resolved->surface, box_surface_data_t);
        if (result) {
            *dst = *resolved;
            ecs_modified(stage, e, ShapeSurface);
        }
    } else if (dst) {
        ecs_remove(stage, e, ShapeSurface);
        result = true;
    } else if (has) {
        ecs_set_ptr(stage, e, ShapeSurface, resolved);
        result = true;
    }

    return result;
}

/** Write a resolved shape to the ShapeMesh and ShapeSurface of an entity, whose ShapeMesh takes
 * over the reference of the resolved mesh.
 *
 * ShapeMesh comes with the shape through the With trait, so the value is written in place
 * without moving the entity, which also holds while the entity is being instantiated. A
 * value that resolves to the mesh and surface the entity already has is left alone.
 *
 * A change of the surface alone also modifies ShapeMesh, which the readers of both observe.
 *
 * @param world The world
 * @param stage The stage for structural changes
 * @param shape The shape
 * @param e The entity
 * @param resolved The resolved value
 */
static void box_shape_write(
    ecs_world_t *world,
    ecs_world_t *stage,
    const box_shape_t *shape,
    ecs_entity_t e,
    box_shape_resolved_t *resolved)
{
    box_surface_materials_apply(world, e, &resolved->surface);
    bool surface = box_shape_write_surface(world, stage, shape, e, &resolved->surface);
    ShapeMesh *dst = ecs_get_mut(world, e, ShapeMesh);
    bool same = !surface && dst && dst->mesh == resolved->mesh.mesh &&
        glm_vec3_eqv(dst->scale, resolved->mesh.scale);
    if (same) {
        box_shape_mesh_release(shape->cache, &resolved->mesh);
    } else if (dst) {
        box_shape_mesh_release(shape->cache, dst);
        *dst = resolved->mesh;
        ecs_modified(stage, e, ShapeMesh);
    } else {
        ecs_set_ptr(stage, e, ShapeMesh, &resolved->mesh);
        box_shape_mesh_release(shape->cache, &resolved->mesh);
    }
}

void box_shape_apply(
    ecs_world_t *world,
    ecs_world_t *stage,
    const box_shape_t *shape,
    ecs_entity_t e,
    const void *value)
{
    box_shape_resolved_t resolved;
    const Courses *courses = box_shape_courses(world, e, shape);
    box_shape_resolve_value(shape, (box_shape_value_t){value, courses, e}, &resolved);
    box_shape_write(world, stage, shape, e, &resolved);
}

/** Resolve the affected meshes after adding, changing or removing courses.
 *
 * @param it System or observer iterator
 */
static void box_courses_changed(
    ecs_iter_t *it)
{
    ecs_world_t *w = it->world;
    if (ecs_is_fini(w) || (it->event == EcsOnRemove && !it->other_table)) {
        goto done;
    }

    box_mesh_cache_t *cache = box_mesh_cache_of(w);
    for (int i = 0; i < it->count; i++) {
        ecs_entity_t e = it->entities[i];
        const ShapeMesh *mesh = ecs_get(w, e, ShapeMesh);
        ecs_entity_t id = mesh ? box_mesh_cache_component(cache, mesh->mesh) : 0;
        if (!box_course_host(id) || (id == ecs_id(Box) && ecs_has(w, e, Bevel))) {
            continue;
        }

        const box_shape_t *shape = box_mesh_cache_shape(cache, id);
        const Courses *courses = it->event == EcsOnRemove ? NULL : box_shape_courses(w, e, shape);
        if (!courses && !box_mesh_cache_get(cache, mesh->mesh)->colors) {
            continue;
        }

        const void *value = ecs_get_id(w, e, id);
        if (value && (it->event != EcsOnRemove ||
                      ecs_search_relation(w, it->other_table, 0, id, EcsIsA, EcsSelf | EcsUp, NULL,
                                          NULL, NULL) != -1)) {
            box_shape_resolved_t resolved;
            box_shape_resolve_value(shape, (box_shape_value_t){value, courses, e}, &resolved);
            box_shape_write(w, it->stage, shape, e, &resolved);
        }
    }
done:
    return;
}

/** Resolve an entity with a host shape and a Bevel: the bevel mesh, or the plain host mesh
 * when the Bevel rounds no edge of the host so that the entity shares the batches of plain
 * shapes.
 *
 * @param world The world
 * @param stage The stage for structural changes
 * @param bevel The Bevel variant of the host
 * @param e The entity
 * @param value The host value followed by the Bevel of the entity
 */
static void box_bevel_resolve(
    ecs_world_t *world,
    ecs_world_t *stage,
    const box_shape_t *bevel,
    ecs_entity_t e,
    const void *value)
{
    if (bevel->flat(value, bevel->desc.ctx)) {
        const box_shape_t *host = box_mesh_cache_shape(bevel->cache, bevel->host);
        box_shape_apply(world, stage, host, e, value);
    } else {
        box_shape_apply(world, stage, bevel, e, value);
    }
}

/** Resolve the entities of an iterator that have a host shape and a Bevel through the Bevel
 * variant of the host, reading the host values and the Bevels from the fields that hold them
 * and from the entities otherwise.
 *
 * @param it The iterator
 * @param bevel The Bevel variant of the host
 * @param hosts Host values of the entities, NULL to read them from the entities
 * @param host_self Whether hosts has a value per entity
 * @param bevels Bevels of the entities, NULL to read them from the entities
 * @param bevel_self Whether bevels has a value per entity
 */
static void box_bevel_resolve_all(
    ecs_iter_t *it,
    const box_shape_t *bevel,
    const void *hosts,
    bool host_self,
    const Bevel *bevels,
    bool bevel_self)
{
    int32_t count = it->count;
    ecs_size_t size = bevel->size;
    uint8_t *values = ecs_os_calloc(size * count);
    ecs_entity_t *entities = ecs_os_memdup_n(it->entities, ecs_entity_t, count);
    bool *valid = ecs_os_calloc_n(bool, count);
    for (int32_t i = 0; i < count; i ++) {
        const void *host = hosts ? ECS_ELEM(hosts, bevel->host_size, host_self ? i : 0)
            : ecs_get_id(it->world, entities[i], bevel->host);
        const Bevel *b = bevels ? &bevels[bevel_self ? i : 0]
            : ecs_get(it->world, entities[i], Bevel);
        valid[i] = host && b;
        if (valid[i]) {
            ecs_os_memcpy(values + size * i, host, bevel->host_size);
            ecs_os_memcpy(values + size * i + bevel->bevel_offset, b, ECS_SIZEOF(Bevel));
        }
    }

    for (int32_t i = 0; i < count; i ++) {
        if (valid[i]) {
            box_bevel_resolve(it->world, it->stage, bevel, entities[i], values + size * i);
        }
    }

    ecs_os_free(valid);
    ecs_os_free(values);
    ecs_os_free(entities);
}

/** Find the Bevel variant of the host shape of the entities of a table, owned or inherited.
 *
 * @param world The world
 * @param cache The cache of the shapes
 * @param table The table
 * @return The variant, NULL when the table has no host with a Bevel variant
 */
static const box_shape_t* box_bevel_variant(
    const ecs_world_t *world,
    const box_mesh_cache_t *cache,
    const ecs_table_t *table)
{
    const box_shape_t *result = NULL;
    const ecs_type_t *type = table ? ecs_table_get_type(table) : NULL;
    int32_t i, count = type ? type->count : 0;
    for (i = 0; i < count && !result; i ++) {
        const box_shape_t *shape = ECS_IS_PAIR(type->array[i])
            ? NULL : box_mesh_cache_shape(cache, type->array[i]);
        result = shape ? shape->bevel : NULL;
    }

    for (i = 0; i < count && !result; i ++) {
        ecs_id_t id = type->array[i];
        if (ECS_IS_PAIR(id) && ECS_PAIR_FIRST(id) == EcsIsA) {
            ecs_entity_t base = ecs_pair_second(world, id);
            result = base ? box_bevel_variant(world, cache, ecs_get_table(world, base)) : NULL;
        }
    }

    return result;
}

/** Resolve the entities whose Bevel was set through the Bevel variant of their host shape.
 *
 * @param it The iterator
 */
static void box_bevel_on_set(
    ecs_iter_t *it)
{
    const box_shape_t *bevel = box_bevel_variant(it->world, it->ctx, it->table);
    if (bevel) {
        box_bevel_resolve_all(it, bevel, NULL, false, ecs_field(it, Bevel, 0),
            ecs_field_is_self(it, 0));
    }
}

/** Resolve an entity that loses its Bevel and keeps a host shape, its own or inherited, back to
 * the plain host.
 *
 * An entity that is deleted resolves nothing, and one that also loses its host drops its
 * ShapeMesh in the remove observer of the host.
 *
 * @param it The iterator
 */
static void box_bevel_on_remove(
    ecs_iter_t *it)
{
    const box_shape_t *bevel = it->other_table && ecs_table_get_type(it->other_table)->count
        ? box_bevel_variant(it->world, it->ctx, it->other_table) : NULL;
    const box_shape_t *host = bevel ? box_mesh_cache_shape(bevel->cache, bevel->host) : NULL;
    void *copy = host ? ecs_os_malloc(bevel->host_size) : NULL;
    for (int32_t i = 0; host && i < it->count; i ++) {
        ecs_entity_t e = it->entities[i];
        const void *value = ecs_get_id(it->world, e, bevel->host);
        if (value) {
            ecs_os_memcpy(copy, value, bevel->host_size);
            box_shape_apply(it->world, it->stage, host, e, copy);
        }
    }

    ecs_os_free(copy);
}

/** Resolve set shape values to a cached mesh and an instance scale, through the Bevel variant
 * of the shape for entities that have a Bevel.
 *
 * @param it The iterator
 */
static void box_shape_on_set(
    ecs_iter_t *it)
{
    const box_shape_t *shape = it->ctx;
    bool self = ecs_field_is_self(it, 0);
    int32_t count = it->count;
    if (shape->bevel && ecs_search_relation(it->world, it->table, 0, ecs_id(Bevel), EcsIsA,
        EcsSelf | EcsUp, NULL, NULL, NULL) != -1)
    {
        box_bevel_resolve_all(it, shape->bevel, ecs_field_w_size(it, (size_t)shape->size, 0),
            self, NULL, false);
    } else {
        box_shape_resolved_t *resolved = ecs_os_malloc_n(box_shape_resolved_t, count);
        ecs_entity_t *entities = ecs_os_memdup_n(it->entities, ecs_entity_t, count);
        box_shape_resolve(it, shape, resolved);
        for (int32_t i = 0; i < count; i ++) {
            box_shape_write(it->world, it->stage, shape, entities[i], &resolved[i]);
        }

        ecs_os_free(resolved);
        ecs_os_free(entities);
    }
}

/** Drop the resolved mesh and surface of an entity.
 *
 * Flecs forbids adding or removing a copied component such as ShapeMesh on a prefab once it has
 * instances, so a prefab keeps ShapeMesh without a mesh and a zero ShapeSurface; other entities
 * lose both.
 *
 * @param world The world
 * @param stage The stage for structural changes
 * @param shape The shape
 * @param table The table of the entity
 * @param e The entity
 */
static void box_shape_drop(
    ecs_world_t *world,
    ecs_world_t *stage,
    const box_shape_t *shape,
    const ecs_table_t *table,
    ecs_entity_t e)
{
    ShapeMesh *dst = NULL;
    ShapeSurface *surface = NULL;
    if (ecs_table_has_id(world, table, EcsPrefab)) {
        dst = ecs_get_mut(world, e, ShapeMesh);
        surface = ecs_get_mut(world, e, ShapeSurface);
    } else {
        ecs_remove(stage, e, ShapeMesh);
        ecs_remove(stage, e, ShapeSurface);
    }

    if (surface) {
        *surface = (ShapeSurface){0};
    }

    if (dst) {
        box_shape_mesh_release(shape->cache, dst);
        dst->mesh = 0;
        glm_vec3_one(dst->scale);
    }
}

/** Drop the resolved mesh of the instances that inherit a shape their base no longer has.
 *
 * Flecs reports the removal to these instances without a destination table, the same way it
 * reports the deletion of an instance, so the base walks its instances instead.
 *
 * @param world The world
 * @param stage The stage for structural changes
 * @param shape The shape
 * @param base The base that lost the shape
 */
static void box_shape_drop_instances(
    ecs_world_t *world,
    ecs_world_t *stage,
    const box_shape_t *shape,
    ecs_entity_t base)
{
    ecs_iter_t it = ecs_each_id(world, ecs_pair(EcsIsA, base));
    while (ecs_each_next(&it)) {
        bool owned = ecs_table_has_id(world, it.table, shape->desc.component);
        for (int32_t i = 0; !owned && i < it.count; i ++) {
            box_shape_drop(world, stage, shape, it.table, it.entities[i]);
            box_shape_drop_instances(world, stage, shape, it.entities[i]);
        }
    }
}

/** Remove the resolved mesh when a live entity loses the shape.
 *
 * Only an inherited shape (Mesh3) stays reachable through IsA: an instance that removes its own
 * value keeps the prefab's, which the OnSet flecs then emits resolves. A copied shape is gone.
 *
 * An entity that loses an inherited shape also drops it from the instances that inherit it.
 *
 * @param it The iterator
 */
static void box_shape_on_remove(
    ecs_iter_t *it)
{
    const box_shape_t *shape = it->ctx;
    ecs_entity_t component = shape->desc.component;
    if (!it->other_table || !ecs_table_get_type(it->other_table)->count) {
        goto done;
    }

    bool inherited = ecs_has_pair(it->world, component, EcsOnInstantiate, EcsInherit);
    bool kept = inherited && ecs_search_relation(it->world, it->other_table, 0,
        component, EcsIsA, EcsSelf | EcsUp, NULL, NULL, NULL) != -1;
    bool self = ecs_field_is_self(it, 0);
    bool replaced = false;
    const ecs_type_t *type = ecs_table_get_type(it->other_table);
    for (int32_t i = 0; !replaced && i < type->count; i ++) {
        ecs_id_t id = type->array[i];
        replaced = !ecs_id_is_pair(id) && !(id & ECS_ID_FLAGS_MASK) &&
            ecs_has_pair(it->world, id, EcsWith, ecs_id(ShapeMesh));
    }

    for (int32_t i = 0; !kept && !replaced && i < it->count; i ++) {
        box_shape_drop(it->world, it->stage, shape, it->table, it->entities[i]);
        if (inherited && self) {
            box_shape_drop_instances(it->world, it->stage, shape, it->entities[i]);
        }
    }

done:
    return;
}

int box_shape_register(
    ecs_world_t *world,
    const box_shape_desc_t *desc)
{
    int result = -1;
    box_mesh_cache_t *cache = box_mesh_cache_of(world);
    const ecs_type_info_t *ti = NULL;
    box_shape_t *shape = NULL;
    if (!cache || !desc || !desc->component || !desc->generate || desc->key_size < 0 ||
        (desc->key_size && desc->key_size < ECS_SIZEOF(box_shape_key_t)) ||
        desc->key_size > BOX_SHAPE_KEY_SIZE_MAX)
    {
        ecs_err("box_shape_register: invalid shape registration");
        goto done;
    }

    ti = ecs_get_type_info(world, desc->component);
    if (!ti) {
        ecs_err("box_shape_register: shape is not a component");
        goto done;
    }

    if (ecs_id_in_use(world, desc->component)) {
        ecs_err("box_shape_register: shape is already in use, register it before using it");
        goto done;
    }

    shape = box_mesh_cache_add_shape(cache, desc);
    if (!shape) {
        ecs_err("box_shape_register: shape is already registered");
        goto done;
    }

    shape->size = ti->size;
    shape->world = world;
    ecs_add_pair(world, desc->component, EcsWith, ecs_id(ShapeMesh));
    if (box_shape_has_surface(shape)) {
        ecs_add_pair(world, desc->component, EcsWith, ecs_id(ShapeSurface));
    }

    ecs_observer(world, {
        .query.terms = {{ .id = desc->component }},
        .query.flags = EcsQueryMatchPrefab | EcsQueryMatchDisabled,
        .events = { EcsOnSet },
        .callback = box_shape_on_set,
        .ctx = shape
    });
    ecs_observer(world, {
        .query.terms = {{ .id = desc->component }},
        .query.flags = EcsQueryMatchPrefab | EcsQueryMatchDisabled,
        .events = { EcsOnRemove },
        .callback = box_shape_on_remove,
        .ctx = shape
    });
    result = 0;
done:
    return result;
}

box_shape_t* box_geometry_bevel_host(
    ecs_world_t *world,
    const box_shape_desc_t *desc,
    ecs_entity_t host,
    ecs_size_t host_size,
    ecs_size_t offset,
    ecs_size_t size,
    box_bevel_flat_fn flat)
{
    box_mesh_cache_t *cache = box_mesh_cache_of(world);
    box_shape_t *host_shape = box_mesh_cache_shape(cache, host);
    box_shape_desc_t variant = *desc;
    box_shape_t *bevel = NULL;
    variant.component = ecs_pair(ecs_id(Bevel), host);
    ecs_assert(host_shape != NULL, ECS_INVALID_PARAMETER, "host shape is not registered");
    bevel = box_mesh_cache_add_shape(cache, &variant);
    if (bevel) {
        bevel->size = size;
        bevel->world = world;
        bevel->host = host;
        bevel->host_size = host_size;
        bevel->bevel_offset = offset;
        bevel->flat = flat;
        host_shape->bevel = bevel;
    }

    return bevel;
}

void BoxGeometryImport(
    ecs_world_t *world)
{
    ECS_MODULE(world, BoxGeometry);
    ECS_IMPORT(world, BoxTypes);

    ECS_META_COMPONENT(world, Mesh3);
    ecs_add_pair(world, ecs_id(Mesh3), EcsOnInstantiate, EcsInherit);
    box_owned_hooks(world, Mesh3,
        BOX_OWNED_VEC(Mesh3, vertices, vec3),
        BOX_OWNED_VEC(Mesh3, normals, vec3),
        BOX_OWNED_VEC(Mesh3, uvs, vec2),
        BOX_OWNED_VEC(Mesh3, indices, uint32_t),
        BOX_OWNED_VEC(Mesh3, colors, rgba),
        BOX_OWNED_VEC(Mesh3, data0, vec4),
        BOX_OWNED_VEC(Mesh3, data1, vec4),
        BOX_OWNED_VEC(Mesh3, data2, vec4),
        BOX_OWNED_VEC(Mesh3, data3, vec4));
    ECS_META_COMPONENT(world, Box);
    ECS_META_COMPONENT(world, Quad);
    ECS_META_COMPONENT(world, Triangle);
    ECS_META_COMPONENT(world, RightTriangle);
    ECS_META_COMPONENT(world, TrianglePrism);
    ECS_META_COMPONENT(world, RightTrianglePrism);
    ECS_META_COMPONENT(world, ArchStyle);
    ECS_META_COMPONENT(world, Arch);
    ECS_META_COMPONENT(world, ArchPanel);
    ECS_META_COMPONENT(world, ArchFrame);
    ECS_META_COMPONENT(world, ArchOpening);
    ECS_META_COMPONENT(world, Stairs);
    ECS_META_COMPONENT(world, NGon);
    ECS_META_COMPONENT(world, Sphere);
    ECS_META_COMPONENT(world, HemiSphere);
    ECS_META_COMPONENT(world, IcoSphere);
    ECS_META_COMPONENT(world, Cone);
    ECS_META_COMPONENT(world, Cylinder);
    ECS_META_COMPONENT(world, Torus);
    ECS_META_COMPONENT(world, Capsule);
    ECS_META_COMPONENT(world, Tube);
    ECS_META_COMPONENT(world, Frustum);
    ECS_META_COMPONENT(world, RoundedBox);
    ECS_META_COMPONENT(world, Bevel);
    ECS_META_COMPONENT(world, Star);
    ECS_META_COMPONENT(world, SurfaceRegion);
    ECS_COMPONENT_DEFINE(world, PathSegmentKind);
    ecs_enum(world, {.entity = ecs_id(PathSegmentKind), .constants = {
        {.name = "Line", .value = PathLine}, {.name = "CubicBezier", .value = PathCubicBezier},
        {.name = "CatmullRom", .value = PathCatmullRom},
        {.name = "PathCentripetal", .value = PathCentripetal}}});
    ECS_META_COMPONENT(world, PathSegment2D);
    ECS_META_COMPONENT(world, PathSegment3D);
    ECS_META_COMPONENT(world, PathClosure);
    ECS_META_COMPONENT(world, Path2D);
    ECS_META_COMPONENT(world, Path3D);
    ECS_META_COMPONENT(world, PlanPoint);
    ECS_META_COMPONENT(world, RoofForm);
    ECS_META_COMPONENT(world, CutoutMode);
    ECS_META_COMPONENT(world, CutoutAxis);
    ECS_META_COMPONENT(world, CutoutFill);
    ECS_META_COMPONENT(world, Cutout);
    ECS_META_COMPONENT(world, PathPoint);
    ECS_META_COMPONENT(world, PathPoints);
    ECS_META_COMPONENT(world, PathSection);
    ECS_META_COMPONENT(world, Shell);
    ECS_META_COMPONENT(world, CoursesPattern);
    ECS_META_COMPONENT(world, Courses);
    ECS_META_COMPONENT(world, TilesPattern);
    ECS_META_COMPONENT(world, Tiles);
    ECS_META_COMPONENT(world, Foliage);
    ECS_META_COMPONENT(world, Rock);
    ECS_META_COMPONENT(world, Cloth);
    ECS_META_COMPONENT(world, Plumb);
    box_owned_hooks(world, PathPoints, BOX_OWNED_VEC(PathPoints, points, PathPoint));
    box_owned_hooks(world, Shell, BOX_OWNED_VEC(Shell, footprint, PlanPoint));
    ECS_META_COMPONENT(world, Roof);
    ECS_META_COMPONENT(world, RoofEdge);
    ecs_add_pair(world, ecs_id(Roof), EcsOnInstantiate, EcsInherit);
    ECS_META_COMPONENT(world, EditPointKind);
    ECS_META_COMPONENT(world, EditPoint);
    ECS_META_COMPONENT(world, EditPointsChange);
    ECS_META_COMPONENT(world, Sweep);
    ECS_META_COMPONENT(world, LoftSection);
    ECS_META_COMPONENT(world, Loft);
    ECS_META_COMPONENT(world, Lathe);
    ECS_META_COMPONENT(world, EllipsoidShell);
    ECS_META_COMPONENT(world, TorusShell);
    ECS_META_COMPONENT(world, BeveledPrism);
    ECS_META_COMPONENT(world, Profile2D);
    ECS_META_COMPONENT(world, ProfileExtrusion);
    ecs_entity_t surfaces[] = {ecs_id(Sweep), ecs_id(Loft), ecs_id(Lathe),
        ecs_id(EllipsoidShell), ecs_id(TorusShell), ecs_id(BeveledPrism), ecs_id(ProfileExtrusion)};
    for (size_t i = 0; i < sizeof(surfaces) / sizeof(surfaces[0]); i ++) {
        ecs_add_pair(world, surfaces[i], EcsOnInstantiate, EcsInherit);
    }

    ECS_META_COMPONENT(world, SurfaceAttachment);
    ECS_META_COMPONENT(world, SurfaceMaterial);
    ECS_META_COMPONENT(world, SurfaceMaterials);
    ECS_META_COMPONENT(world, Rect);
    ECS_META_COMPONENT(world, Circle);
    ECS_META_COMPONENT(world, Line);
    ECS_META_COMPONENT(world, Polygon2D);
    ECS_META_COMPONENT(world, Border);
    ECS_META_COMPONENT(world, BoxShadow);
    ECS_META_COMPONENT(world, Image);
    ECS_META_COMPONENT(world, SliceFill);
    ECS_META_COMPONENT(world, ImageSlice);

    ECS_COMPONENT_DEFINE(world, ShapeMesh);
    ecs_set_hooks(world, ShapeMesh, {
        .ctor = box_shape_mesh_ctor,
        .dtor = box_shape_mesh_dtor,
        .copy = box_shape_mesh_copy,
        .move = box_shape_mesh_move,
        .ctx = box_mesh_cache_new(),
        .ctx_free = box_mesh_cache_free
    });
    ECS_COMPONENT_DEFINE(world, ShapeSurface);

    ecs_observer(world, {
        .query.terms = {{ .id = ecs_id(Bevel) }},
        .query.flags = EcsQueryMatchPrefab | EcsQueryMatchDisabled,
        .events = { EcsOnSet },
        .callback = box_bevel_on_set,
        .ctx = box_mesh_cache_of(world)
    });
    ecs_observer(world, {
        .query.terms = {{ .id = ecs_id(Bevel) }},
        .query.flags = EcsQueryMatchPrefab | EcsQueryMatchDisabled,
        .events = { EcsOnRemove },
        .callback = box_bevel_on_remove,
        .ctx = box_mesh_cache_of(world)
    });
    box_geometry_shapes_init(world);
    box_surface_materials_init(world);
    box_geometry_paths_init(world);
    box_geometry_path_arc_init(world);
    box_geometry_edit_points_init(world);
    box_geometry_surfaces_init(world);
    box_geometry_profiles_init(world);
    box_geometry_attachments_init(world);
    box_geometry_star_init(world);
    box_geometry_architecture_init(world);
    box_geometry_roof_init(world);
    box_primitive_import(world);
    ecs_observer(world, {
        .query.terms = {{ .id = ecs_id(Courses) }},
        .query.flags = EcsQueryMatchPrefab | EcsQueryMatchDisabled,
        .events = { EcsOnSet, EcsOnRemove },
        .callback = box_courses_changed
    });
    box_cut_import(world);
    box_geometry_shapes2d_init(world);
    box_geometry_validation_init(world);
}
