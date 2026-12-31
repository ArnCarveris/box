/**
 * @file transform/transform.c
 * @brief Registers transform module.
 */

#define BOX_TRANSFORM_IMPL
#include "transform.h"
#include <math.h>

ECS_TAG_DECLARE(DynamicTransform);
ECS_TAG_DECLARE(ManualTransform);
ECS_DECLARE(DynamicTransformSpread);
ECS_COMPONENT_DECLARE(TransformWorldCache);

ECS_CTOR(Scale, ptr, {
    ptr->x = 1;
    ptr->y = 1;
    ptr->z = 1;
})

ECS_CTOR(WorldTransformVersion, ptr, {
    ptr->version = 0;
})

ECS_DTOR(TransformWorldCache, ptr, {
    if (ptr->cache) {
        ecs_map_fini(&ptr->cache->versions);
        ecs_os_free(ptr->cache->entries);
        ecs_os_free(ptr->cache);
    }
})

ECS_MOVE(TransformWorldCache, dst, src, {
    if (dst->cache && dst->cache != src->cache) {
        ecs_map_fini(&dst->cache->versions);
        ecs_os_free(dst->cache->entries);
        ecs_os_free(dst->cache);
    }

    dst->cache = src->cache;
    src->cache = NULL;
})

void box_transform_rotation(
    const mat3 m,
    Rotation *out)
{
    float s = glm_clamp(-m[2][1], -1.0f, 1.0f);
    out->x = asinf(s);
    if (fabsf(s) < 0.99999f) {
        out->y = atan2f(m[2][0], m[2][2]);
        out->z = atan2f(m[0][1], m[1][1]);
    } else {
        out->y = atan2f(-m[0][2], m[0][0]);
        out->z = 0;
    }
}

void box_transform_turn(
    const Rotation *r,
    const vec3 axis,
    float angle,
    Rotation *out)
{
    mat4 m, turn;
    mat3 basis;
    vec3 a;
    Rotation result = *r;
    glm_vec3_copy(ECS_CONST_CAST(float*, axis), a);
    if (glm_vec3_norm(a) <= 0.0f) {
        goto done;
    }

    glm_vec3_normalize(a);
    glm_euler_yxz((vec3){ r->x, r->y, r->z }, m);
    glm_rotate_make(turn, angle, a);
    glm_mat4_mul(turn, m, m);
    glm_mat4_pick3(m, basis);
    box_transform_rotation(basis, &result);
done:
    *out = result;
}

void box_transform_turn_local(
    const Rotation *r,
    const vec3 axis,
    float angle,
    Rotation *out)
{
    mat4 m, turn;
    mat3 basis;
    vec3 a;
    Rotation result = *r;
    glm_vec3_copy(ECS_CONST_CAST(float*, axis), a);
    if (glm_vec3_norm(a) <= 0.0f) {
        goto done;
    }

    glm_vec3_normalize(a);
    glm_euler_yxz((vec3){ r->x, r->y, r->z }, m);
    glm_rotate_make(turn, angle, a);
    glm_mat4_mul(m, turn, m);
    glm_mat4_pick3(m, basis);
    box_transform_rotation(basis, &result);
done:
    *out = result;
}

/** The script function box.transform.rotate(rotation, axis, angle), box_transform_turn.
 *
 * @param ctx The function context
 * @param argc Number of arguments
 * @param argv The rotation, the axis and the angle
 * @param result Receives the turned rotation
 */
static void box_transform_rotate_function(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    (void)ctx;
    (void)argc;
    box_transform_turn(argv[0].ptr, argv[1].ptr, *(const float*)argv[2].ptr, result->ptr);
}

/** The script function box.transform.rotate_local(rotation, axis, angle),
 * box_transform_turn_local.
 *
 * @param ctx The function context
 * @param argc Number of arguments
 * @param argv The rotation, the axis of its own space and the angle
 * @param result Receives the turned rotation
 */
static void box_transform_rotate_local_function(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    (void)ctx;
    (void)argc;
    box_transform_turn_local(argv[0].ptr, argv[1].ptr, *(const float*)argv[2].ptr,
        result->ptr);
}

/** The script function box.transform.basis_rotation(basis): the Euler angles of a basis of
 * rotation and scale, such as the basis of a WorldTransform, its columns normalized.
 *
 * @param ctx The function context
 * @param argc Number of arguments
 * @param argv The basis
 * @param result Receives the rotation
 */
static void box_transform_basis_rotation_function(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    (void)ctx;
    (void)argc;
    mat3 m;
    int32_t i;
    glm_mat3_copy(*(mat3*)argv[0].ptr, m);
    for (i = 0; i < 3; i ++) {
        glm_vec3_normalize(m[i]);
    }

    box_transform_rotation(m, result->ptr);
}

void box_transform_local(
    const Position *p,
    const Rotation *r,
    const Scale *s,
    WorldTransform *out)
{
    if (r) {
        mat4 m;
        glm_euler_yxz((vec3){ r->x, r->y, r->z }, m);
        glm_mat4_pick3(m, out->basis);
    } else {
        glm_mat3_identity(out->basis);
    }

    if (s) {
        glm_vec3_scale(out->basis[0], s->x, out->basis[0]);
        glm_vec3_scale(out->basis[1], s->y, out->basis[1]);
        glm_vec3_scale(out->basis[2], s->z, out->basis[2]);
    }

    out->position[0] = p->x;
    out->position[1] = p->y;
    out->position[2] = p->z;
}

void box_transform_mat4(
    const WorldTransform *t,
    const double *origin,
    mat4 out)
{
    int32_t i;
    for (i = 0; i < 3; i ++) {
        out[i][0] = t->basis[i][0];
        out[i][1] = t->basis[i][1];
        out[i][2] = t->basis[i][2];
        out[i][3] = 0.0f;
        out[3][i] = (float)(t->position[i] - (origin ? origin[i] : 0.0));
    }

    out[3][3] = 1.0f;
}

void box_transform_from_mat4(
    const mat4 m,
    const double *origin,
    WorldTransform *out)
{
    int32_t i;
    for (i = 0; i < 3; i ++) {
        out->basis[i][0] = m[i][0];
        out->basis[i][1] = m[i][1];
        out->basis[i][2] = m[i][2];
        out->position[i] = (double)m[3][i] + (origin ? origin[i] : 0.0);
    }
}

void box_transform_point(
    const WorldTransform *t,
    const vec3 local,
    dvec3 out)
{
    int32_t i;
    for (i = 0; i < 3; i ++) {
        out[i] = t->position[i] + (double)(t->basis[0][i] * local[0] + t->basis[1][i] * local[1] +
            t->basis[2][i] * local[2]);
    }
}

/** Round an f64 coordinate to the f32 at or below it.
 *
 * @param v The coordinate
 * @return The f32 coordinate
 */
static float box_transform_round_down(
    double v)
{
    float result = (float)v;
    if ((double)result > v) {
        result = nextafterf(result, -INFINITY);
    }

    return result;
}

/** Round an f64 coordinate to the f32 at or above it.
 *
 * @param v The coordinate
 * @return The f32 coordinate
 */
static float box_transform_round_up(
    double v)
{
    float result = (float)v;
    if ((double)result < v) {
        result = nextafterf(result, INFINITY);
    }

    return result;
}

void box_transform_bounds(
    const WorldTransform *t,
    const vec3 min,
    const vec3 max,
    vec3 out_min,
    vec3 out_max)
{
    const vec3 *basis = t->basis;
    double c[3], e[3];
    int32_t i;
    for (i = 0; i < 3; i ++) {
        c[i] = ((double)min[i] + (double)max[i]) * 0.5;
        e[i] = ((double)max[i] - (double)min[i]) * 0.5;
    }

    for (i = 0; i < 3; i ++) {
        double wc = t->position[i] + basis[0][i] * c[0] + basis[1][i] * c[1] + basis[2][i] * c[2];
        double we = fabs((double)basis[0][i]) * e[0] + fabs((double)basis[1][i]) * e[1] +
            fabs((double)basis[2][i]) * e[2];
        out_min[i] = box_transform_round_down(wc - we);
        out_max[i] = box_transform_round_up(wc + we);
    }
}

void box_transform_mul(
    const WorldTransform *parent,
    const WorldTransform *local,
    WorldTransform *out)
{
    mat3 m;
    dvec3 position;
    int32_t i;
    for (i = 0; i < 3; i ++) {
        position[i] = parent->position[i] +
            (double)parent->basis[0][i] * local->position[0] +
            (double)parent->basis[1][i] * local->position[1] +
            (double)parent->basis[2][i] * local->position[2];
    }

    glm_mat3_mul(ECS_CONST_CAST(vec3*, parent->basis), ECS_CONST_CAST(vec3*, local->basis), m);
    glm_mat3_copy(m, out->basis);
    out->position[0] = position[0];
    out->position[1] = position[1];
    out->position[2] = position[2];
}

void box_transform_inverse(
    const WorldTransform *t,
    WorldTransform *out)
{
    mat3 m;
    dvec3 position;
    int32_t i;
    glm_mat3_inv(ECS_CONST_CAST(vec3*, t->basis), m);
    for (i = 0; i < 3; i ++) {
        position[i] = -((double)m[0][i] * t->position[0] + (double)m[1][i] * t->position[1] +
            (double)m[2][i] * t->position[2]);
    }

    glm_mat3_copy(m, out->basis);
    box_dvec3_copy(position, out->position);
}

bool box_transform_equal(
    const WorldTransform *a,
    const WorldTransform *b)
{
    return !ecs_os_memcmp(a->position, b->position, ECS_SIZEOF(dvec3)) &&
        !ecs_os_memcmp(a->basis, b->basis, ECS_SIZEOF(mat3));
}

float box_transform_world_scale(
    const WorldTransform *transform)
{
    float result = cbrtf(fabsf(glm_mat3_det(ECS_CONST_CAST(vec3*, transform->basis))));
    if (!isfinite(result)) {
        result = 1.0f;
    } else if (fabsf(result - 1.0f) < 1e-5f) {
        result = 1.0f;
    }

    return result;
}

void transformSingle(
    const WorldTransform *t_parent,
    WorldTransform *t,
    const Position *p,
    const Rotation *r,
    const Scale *s)
{
    ecs_assert(p != NULL, ECS_INTERNAL_ERROR, "missing position");

    if (t_parent) {
        WorldTransform local;
        box_transform_local(p, r, s, &local);
        box_transform_mul(t_parent, &local, t);
    } else {
        box_transform_local(p, r, s, t);
    }
}

bool box_transform_spread(
    const ecs_world_t *world,
    const ecs_table_t *table)
{
    const ecs_type_t *type = table ? ecs_table_get_type(table) : NULL;
    const ecs_id_t pair = ecs_pair(EcsIsA, DynamicTransformSpread);
    bool spread = false, own = false, kept = false, placed = false;
    int32_t i;

    for (i = 0; type && i < type->count && !own; i ++) {
        ecs_id_t id = type->array[i];
        spread |= id == pair;
        own = id == DynamicTransform || id == ManualTransform;
        kept |= id == ecs_id(WorldTransform);
        placed |= id == ecs_id(Position);
    }

    return spread && !own && kept && (placed || ecs_search_relation(ecs_get_world(world), table, 0,
        ecs_id(Position), EcsIsA, EcsSelf | EcsUp, NULL, NULL, NULL) != -1);
}

void transformWorldCacheInvalidate(
    const ecs_world_t *world)
{
    const TransformWorldCache *c = box_types_fini(world) ? NULL :
        ecs_singleton_get(world, TransformWorldCache);
    if (c && c->cache) {
        c->cache->epoch ++;
        if (ecs_map_count(&c->cache->versions)) {
            ecs_map_clear(&c->cache->versions);
        }
    }
}

/** Find the anchor of an entity: its nearest ancestor that keeps its WorldTransform.
 *
 * @param world The world
 * @param e The entity
 * @return The anchor, 0 when no ancestor keeps one
 */
static ecs_entity_t transformAnchorOf(
    const ecs_world_t *world,
    ecs_entity_t e)
{
    const ecs_world_t *real = ecs_get_world(world);
    ecs_entity_t result = ecs_get_parent(world, e);
    while (result) {
        const ecs_table_t *table = ecs_get_table(world, result);
        if (!box_transform_spread(world, table) &&
            ecs_table_has_id(real, table, ecs_id(WorldTransform)))
        {
            break;
        }

        result = ecs_get_parent(world, result);
    }

    return result;
}

void transformWorldCacheLocal(
    const ecs_iter_t *it)
{
    const TransformWorldCache *c = ecs_singleton_get(it->world, TransformWorldCache);
    int32_t i;
    if (!c || !c->cache || !box_transform_spread(it->world, it->table)) {
        goto done;
    }

    for (i = 0; i < it->count; i ++) {
        ecs_entity_t anchor = transformAnchorOf(it->world, it->entities[i]);
        (*ecs_map_ensure(&c->cache->versions, anchor)) ++;
    }
done:
    return;
}

/** Get the cache of computed world transforms of a world, allocating its entries.
 *
 * @param world The world
 * @return The cache, NULL when the world has none
 */
static transform_world_cache_t* transformWorldCache(
    const ecs_world_t *world)
{
    const TransformWorldCache *c = ecs_singleton_get(world, TransformWorldCache);
    transform_world_cache_t *result = c ? c->cache : NULL;
    if (result && !result->entries) {
        result->entries = ecs_os_calloc_n(transform_world_cached_t, TRANSFORM_WORLD_CACHE);
    }

    return result;
}

/** Get the version of an anchor in the cache.
 *
 * @param cache The cache
 * @param anchor The anchor, 0 for none
 * @return The version
 */
static uint64_t transformAnchorVersion(
    const transform_world_cache_t *cache,
    ecs_entity_t anchor)
{
    const ecs_map_val_t *v = ecs_map_get(&cache->versions, anchor);

    return v ? *v : 0;
}

/** Get the entry of a spread entity in the cache when it is valid.
 *
 * @param cache The cache, NULL for none
 * @param e The entity
 * @param entry Receives the slot of the entity
 * @return Whether the entry holds the transform of the entity
 */
static bool transformRelCached(
    transform_world_cache_t *cache,
    ecs_entity_t e,
    transform_world_cached_t **entry)
{
    uint32_t slot = ((uint32_t)e * 2654435761u) & (TRANSFORM_WORLD_CACHE - 1);
    transform_world_cached_t *cur = cache ? &cache->entries[slot] : NULL;
    *entry = cur;

    return cur && cur->entity == e && cur->epoch == cache->epoch &&
        cur->version == transformAnchorVersion(cache, cur->anchor);
}

/** Compute the transform of a spread entity relative to its anchor, from the local transforms
 * between them, through the cache.
 *
 * @param world The world
 * @param cache The cache, NULL for none
 * @param e The spread entity
 * @param anchor Receives the anchor, 0 for none
 * @param rel Receives the transform relative to the anchor
 */
static void transformRelIn(
    const ecs_world_t *world,
    transform_world_cache_t *cache,
    ecs_entity_t e,
    ecs_entity_t *anchor,
    WorldTransform *rel)
{
    const ecs_world_t *real = ecs_get_world(world);
    transform_world_cached_t *entry;
    WorldTransform base;
    bool based = false;
    if (transformRelCached(cache, e, &entry)) {
        *anchor = entry->anchor;
        *rel = entry->rel;
        goto done;
    }

    *anchor = 0;
    ecs_entity_t p = ecs_get_parent(world, e);
    while (p) {
        const ecs_table_t *table = ecs_get_table(world, p);
        if (box_transform_spread(world, table)) {
            transformRelIn(world, cache, p, anchor, &base);
            based = true;
            break;
        }

        if (ecs_table_has_id(real, table, ecs_id(WorldTransform))) {
            *anchor = p;
            break;
        }

        p = ecs_get_parent(world, p);
    }

    transformSingle(based ? &base : NULL, rel, ecs_get(world, e, Position),
        ecs_get(world, e, Rotation), ecs_get(world, e, Scale));
    if (entry) {
        *entry = (transform_world_cached_t){ .entity = e, .anchor = *anchor,
            .epoch = cache->epoch, .version = transformAnchorVersion(cache, *anchor),
            .rel = *rel };
    }
done:
    return;
}

const WorldTransform* box_transform_spread_world(
    const ecs_world_t *world,
    ecs_entity_t e,
    WorldTransform *buf)
{
    transform_world_cache_t *cache = transformWorldCache(world);
    transform_world_cached_t *entry;
    ecs_entity_t anchor = 0;
    WorldTransform rel;
    if (transformRelCached(cache, e, &entry)) {
        anchor = entry->anchor;
        rel = entry->rel;
    } else {
        transformRelIn(world, cache, e, &anchor, &rel);
    }

    const WorldTransform *t_anchor = anchor ? ecs_get(world, anchor, WorldTransform) : NULL;
    if (t_anchor) {
        box_transform_mul(t_anchor, &rel, buf);
    } else {
        *buf = rel;
    }

    return buf;
}

const WorldTransform* box_transform_world(
    const ecs_world_t *world,
    ecs_entity_t e,
    WorldTransform *buf)
{
    const ecs_table_t *table = e ? ecs_get_table(world, e) : NULL;
    const WorldTransform *result = NULL;
    if (box_transform_spread(world, table)) {
        result = box_transform_spread_world(world, e, buf);
    } else if (table) {
        result = ecs_get(world, e, WorldTransform);
    }

    return result;
}

bool box_transform_world_read(
    const ecs_function_ctx_t *ctx,
    ecs_entity_t e,
    WorldTransform *out)
{
    const ecs_world_t *world = ctx->world;
    bool found = false;
    const ecs_entity_t root = e;
    *out = (WorldTransform){ .basis = GLM_MAT3_IDENTITY_INIT };
    while (e && ecs_is_alive(world, e)) {
        ecs_function_read_has(ctx, e, ManualTransform);
        ecs_function_read_has(ctx, e, ecs_id(Position));
        const Position *p = ecs_get(world, e, Position);
        if (ecs_has_id(world, e, ManualTransform) || !p) {
            ecs_function_read_has(ctx, e, ecs_id(WorldTransform));
            const WorldTransform *t = ecs_get(world, e, WorldTransform);
            if (t) {
                ecs_function_read(ctx, e, ecs_id(WorldTransform));
                box_transform_mul(t, out, out);
                found |= e == root;
                break;
            }
        } else {
            WorldTransform local;
            ecs_function_read(ctx, e, ecs_id(Position));
            ecs_function_read(ctx, e, ecs_id(Rotation));
            ecs_function_read_has(ctx, e, ecs_id(Rotation));
            ecs_function_read(ctx, e, ecs_id(Scale));
            ecs_function_read_has(ctx, e, ecs_id(Scale));
            box_transform_local(p, ecs_get(world, e, Rotation), ecs_get(world, e, Scale), &local);
            box_transform_mul(&local, out, out);
            found |= e == root;
        }

        ecs_function_read_has(ctx, e, ecs_childof(EcsWildcard));
        ecs_function_read(ctx, e, ecs_id(EcsParent));
        ecs_function_read_has(ctx, e, ecs_id(EcsParent));
        e = ecs_get_parent(world, e);
    }

    return found;
}

/** Read an entity's world pose for a script.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The entity
 * @param result Receives the world transform
 */
static void box_transform_world_function(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    (void)argc;
    box_transform_world_read(ctx, *(ecs_entity_t*)argv[0].ptr, result->ptr);
}

const WorldTransform* transformGetParentWorldTransform(
    const ecs_world_t *world,
    ecs_entity_t parent,
    WorldTransform *buf)
{
    const WorldTransform *t = box_transform_world(world, parent, buf);
    while (!t && parent) {
        parent = ecs_get_parent(world, parent);
        if (parent) {
            t = box_transform_world(world, parent, buf);
        }
    }

    return t;
}

bool box_transform_dynamic(
    const ecs_world_t *world,
    const ecs_table_t *table)
{
    return table && ecs_search_relation(world, table, 0, DynamicTransform, EcsIsA,
        EcsSelf | EcsUp, NULL, NULL, NULL) != -1;
}

ecs_entity_t box_transform_mover_of(
    const ecs_world_t *world,
    ecs_entity_t e)
{
    ecs_entity_t result = 0;
    for (; e && !result; e = ecs_get_parent(world, e)) {
        if (ecs_owns_id(world, e, DynamicTransform) || (ecs_has_id(world, e, DynamicTransform) &&
            !ecs_has_pair(world, e, EcsIsA, DynamicTransformSpread)))
        {
            result = e;
        }
    }

    return result;
}

/** Test whether the parent of an entity is being deleted.
 *
 * @param world The world
 * @param e The entity
 * @return true when flecs marked the children of the parent for deletion
 */
static bool transformParentDeleting(
    const ecs_world_t *world,
    ecs_entity_t e)
{
    ecs_entity_t parent = ecs_get_parent(world, e);

    return parent && (ecs_id_get_flags(world, ecs_childof(parent)) & EcsIdMarkedForDelete);
}

bool transformDeleting(
    const ecs_iter_t *it)
{
    return it->event == EcsOnRemove && (box_types_fini(it->world) || !it->other_table ||
        (!ecs_table_get_type(it->other_table)->count && it->table && it->count &&
            (ecs_table_has_flags(it->table, EcsTableMarkedForDelete) ||
                transformParentDeleting(it->world, it->entities[0]))));
}

ecs_entity_t transformScopePush(
    ecs_world_t *world,
    const char *name)
{
    ecs_entity_t scope = ecs_get_scope(world);
    ecs_entity_t ns = ecs_entity(world, { .name = name, .parent = scope });
    ecs_add_id(world, ns, EcsModule);
    ecs_set_scope(world, ns);

    return scope;
}

/** Drop every transform box_transform_world computed when an entity loses its
 * WorldTransform, which changes the anchors.
 *
 * @param it The observer iterator
 */
static void TransformCache_OnStructure(
    ecs_iter_t *it)
{
    transformWorldCacheInvalidate(it->world);
}

void BoxTransformImport(
    ecs_world_t *world)
{
    ECS_MODULE(world, BoxTransform);
    ECS_IMPORT(world, BoxTypes);

    ECS_META_COMPONENT(world, Position);
    ECS_META_COMPONENT(world, Rotation);
    ECS_META_COMPONENT(world, Scale);
    ECS_META_COMPONENT(world, WorldTransform);
    ECS_META_COMPONENT(world, WorldTransformVersion);
    ecs_add_id(world, ecs_id(WorldTransform), RuntimeState);
    ecs_add_id(world, ecs_id(WorldTransformVersion), RuntimeState);

    ECS_TAG_DEFINE(world, DynamicTransform);
    ECS_TAG_DEFINE(world, ManualTransform);
    ecs_add_pair(world, DynamicTransform, EcsOnInstantiate, EcsInherit);
    DynamicTransformSpread = ecs_entity(world, { .name = "DynamicTransformSpread" });
    ecs_add_id(world, DynamicTransformSpread, EcsPrefab);
    ecs_add(world, DynamicTransformSpread, DynamicTransform);

    ecs_function(world, {
        .name = "rotate",
        .return_type = ecs_id(Rotation),
        .params = {
            { "rotation", ecs_id(Rotation) }, { "axis", ecs_id(vec3) },
            { "angle", ecs_id(ecs_f32_t) }
        },
        .callback = box_transform_rotate_function
    });

    ecs_function(world, {
        .name = "rotate_local",
        .return_type = ecs_id(Rotation),
        .params = {
            { "rotation", ecs_id(Rotation) }, { "axis", ecs_id(vec3) },
            { "angle", ecs_id(ecs_f32_t) }
        },
        .callback = box_transform_rotate_local_function
    });

    ecs_function(world, {
        .name = "basis_rotation",
        .return_type = ecs_id(Rotation),
        .params = {{ "basis", ecs_id(mat3) }},
        .callback = box_transform_basis_rotation_function
    });

    ecs_function(world, {
        .name = "world",
        .return_type = ecs_id(WorldTransform),
        .params = {{ "entity", ecs_id(ecs_entity_t) }},
        .callback = box_transform_world_function,
        .reactive = true
    });

    ecs_add_pair(world, ecs_id(WorldTransform), EcsWith, ecs_id(WorldTransformVersion));
    ecs_add_pair(world, ecs_id(Position), EcsWith, ecs_id(WorldTransform));
    ecs_add_pair(world, ecs_id(Rotation), EcsWith, ecs_id(WorldTransform));
    ecs_add_pair(world, ecs_id(Rotation), EcsWith, ecs_id(Position));
    ecs_add_pair(world, ecs_id(Scale), EcsWith, ecs_id(WorldTransform));
    ecs_add_pair(world, ecs_id(Scale), EcsWith, ecs_id(Position));

    ecs_set_hooks(world, Scale, { .ctor = ecs_ctor(Scale) });
    ecs_set_hooks(world, WorldTransformVersion, {
        .ctor = ecs_ctor(WorldTransformVersion)
    });

    ecs_set_name_prefix(world, "Transform");
    ECS_COMPONENT_DEFINE(world, TransformWorldCache);
    ecs_set_name_prefix(world, NULL);
    ecs_set_hooks(world, TransformWorldCache, {
        .ctor = flecs_default_ctor,
        .dtor = ecs_dtor(TransformWorldCache),
        .move = ecs_move(TransformWorldCache)
    });
    TransformWorldCache *c = ecs_singleton_ensure(world, TransformWorldCache);
    c->cache = ecs_os_calloc_t(transform_world_cache_t);
    c->cache->epoch = 1;
    ecs_map_init(&c->cache->versions, NULL);
    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "OnRemoveWorldTransform" }),
        .query.terms = {{ .id = ecs_id(WorldTransform) }},
        .events = { EcsOnRemove },
        .callback = TransformCache_OnStructure
    });

    TransformDynamicImport(world);
    TransformStaticImport(world);
    TransformMoversImport(world);
}
