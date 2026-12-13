/**
 * @file world/path_place.c
 * @brief PathPlace: the front end of the production along a path (pcg/along.c). The instances
 * are named children of the PathPlace entity, one per slot, so that they can be selected and
 * keep what is set on them across evaluations.
 */

#include "world.h"
#include "../pcg/pcg.h"
#include "../pcg/place.h"
#include "../terrain/terrain.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

ECS_TAG_DECLARE(PathPlaced);

/** The hash of a value of a prefab when the instances got it */
typedef struct box_path_place_value_t {
    ecs_entity_t entity;       /**< The prefab or a descendant */
    ecs_id_t id;               /**< The component or tag */
    uint64_t hash;             /**< Hash of the value */
} box_path_place_value_t;

/** Engine state of a PathPlace, added with it */
typedef struct PathPlaceState {
    uint64_t hash;             /**< Hash of the inputs of the last finished evaluation */
    bool done;                 /**< Whether hash belongs to a finished evaluation */
    uint64_t terrain;          /**< box_terrain_revision at the last finished evaluation */
    uint64_t placed;           /**< Hash of the instances of the last finished evaluation */
    int32_t evaluations;       /**< Finished evaluations */
    ecs_vec_t instances;       /**< ecs_entity_t of the instances it placed */
    ecs_vec_t values;          /**< box_path_place_value_t of the prefabs of the instances, by
                                *   entity and id */
    uint64_t prefabs;          /**< Revision of the prefabs the values are of */
    ecs_entity_t area;         /**< pcg.Area that grounds its stations on the GPU, 0 for none */
    ecs_entity_t rule;         /**< Empty pcg.Rule of the area */
    PathPlaceStatus stations;  /**< Counts of the stations it found last */
} PathPlaceState;

static ECS_COMPONENT_DECLARE(PathPlaceState);


/** Construct PathPlace values with the defaults, their padding zero so that the system can
 * hash a value by its bytes.
 *
 * @param ptr The components
 * @param count Number of components
 * @param ti Type info
 */
static void box_path_place_ctor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    PathPlace *values = ptr;
    int32_t i;
    (void)ti;
    ecs_os_memset(values, 0, ECS_SIZEOF(PathPlace) * count);
    for (i = 0; i < count; i ++) {
        values[i].spacing = 1;
        values[i].stretch = true;
        values[i].scale_min = 1;
        values[i].scale_max = 1;
        values[i].level = true;
    }
}

/** Construct PathPlaceState values without instances.
 *
 * @param ptr The components
 * @param count Number of components
 * @param ti Type info
 */
static void box_path_place_state_ctor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    PathPlaceState *values = ptr;
    int32_t i;
    (void)ti;
    ecs_os_memset(values, 0, ECS_SIZEOF(PathPlaceState) * count);
    for (i = 0; i < count; i ++) {
        ecs_vec_init_t(NULL, &values[i].instances, ecs_entity_t, 0);
        ecs_vec_init_t(NULL, &values[i].values, box_path_place_value_t, 0);
    }
}

/** Free the instance lists of PathPlaceState values, without deleting the instances.
 *
 * @param ptr The components
 * @param count Number of components
 * @param ti Type info
 */
static void box_path_place_state_dtor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    PathPlaceState *values = ptr;
    int32_t i;
    (void)ti;
    for (i = 0; i < count; i ++) {
        ecs_vec_fini_t(NULL, &values[i].instances, ecs_entity_t);
        ecs_vec_fini_t(NULL, &values[i].values, box_path_place_value_t);
    }
}

/** Move PathPlaceState values, the instances and the values of their prefabs with them.
 *
 * @param dst_ptr The destination components, constructed
 * @param src_ptr The source components, left without instances
 * @param count Number of components
 * @param ti Type info
 */
static void box_path_place_state_move(
    void *dst_ptr,
    void *src_ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    PathPlaceState *dst = dst_ptr, *src = src_ptr;
    int32_t i;
    (void)ti;
    for (i = 0; i < count; i ++) {
        ecs_vec_fini_t(NULL, &dst[i].instances, ecs_entity_t);
        ecs_vec_fini_t(NULL, &dst[i].values, box_path_place_value_t);
        dst[i] = src[i];
        ecs_vec_init_t(NULL, &src[i].instances, ecs_entity_t, 0);
        ecs_vec_init_t(NULL, &src[i].values, box_path_place_value_t, 0);
    }
}

/** Copy PathPlaceState values as new ones: the instances belong to the source, so the copy owns
 * none and evaluates again.
 *
 * @param dst_ptr The destination components, constructed
 * @param src_ptr The source components
 * @param count Number of components
 * @param ti Type info
 */
static void box_path_place_state_copy(
    void *dst_ptr,
    const void *src_ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    (void)src_ptr;
    box_path_place_state_dtor(dst_ptr, count, ti);
    box_path_place_state_ctor(dst_ptr, count, ti);
}


/** Delete the pcg.Area and pcg.Rule entities a PathPlace grounds its stations through.
 *
 * @param world The world
 * @param state The state of the PathPlace
 */
static void box_path_place_lowered_clear(
    ecs_world_t *world,
    PathPlaceState *state)
{
    if (state->area && ecs_is_alive(world, state->area)) {
        ecs_delete(world, state->area);
    }

    if (state->rule && ecs_is_alive(world, state->rule)) {
        ecs_delete(world, state->rule);
    }

    state->area = state->rule = 0;
}

/** Release a list of instances.
 *
 * @param world The world
 * @param instances The ecs_entity_t
 */
static void box_path_place_release_all(
    ecs_world_t *world,
    const ecs_vec_t *instances)
{
    const ecs_entity_t *entities = ecs_vec_first_t(instances, ecs_entity_t);
    int32_t i, count = ecs_vec_count(instances);
    for (i = 0; i < count; i ++) {
        box_pcg_release(world, entities[i], PathPlaced);
    }
}

/** Release the instances of PathPlace entities whose PathPlace is removed.
 *
 * @param it The iterator
 */
static void box_path_place_on_remove(
    ecs_iter_t *it)
{
    int32_t i;
    if (ecs_is_fini(it->world)) {
        goto done;
    }

    for (i = 0; i < it->count; i ++) {
        PathPlaceState *state = ecs_get_mut(it->world, it->entities[i], PathPlaceState);
        if (state) {
            box_path_place_release_all(it->world, &state->instances);
            ecs_vec_clear(&state->instances);
            box_path_place_lowered_clear(it->world, state);
            state->done = false;
        }
    }

done:
    return;
}

/** Add bytes to a FNV-1a hash.
 *
 * @param h The hash
 * @param data The bytes
 * @param size Number of bytes
 * @return The hash
 */
static uint64_t box_path_place_hash(
    uint64_t h,
    const void *data,
    ecs_size_t size)
{
    const uint8_t *b = data;
    ecs_size_t i;
    for (i = 0; i < size; i ++) {
        h = (h ^ b[i]) * 0x100000001B3ull;
    }

    return h;
}

/** Get the path entity of a PathPlace.
 *
 * @param e The PathPlace entity
 * @param config The PathPlace
 * @return The entity with the path
 */
static ecs_entity_t box_path_place_path(
    ecs_entity_t e,
    const PathPlace *config)
{
    return config->path ? config->path : e;
}

/** Hash what an evaluation of a PathPlace depends on: the PathPlace, its path and, when it
 * places on the ground, the place of the entity in the world.
 *
 * @param world The world
 * @param e The PathPlace entity
 * @param config The PathPlace
 * @return The hash
 */
static uint64_t box_path_place_inputs(
    const ecs_world_t *world,
    ecs_entity_t e,
    const PathPlace *config)
{
    uint64_t h = box_path_place_hash(0xCBF29CE484222325ull, config, ECS_SIZEOF(PathPlace));
    ecs_entity_t pe = box_path_place_path(e, config);
    const Path3D *p3 = ecs_is_alive(world, pe) ? ecs_get(world, pe, Path3D) : NULL;
    const Path2D *p2 = !p3 && ecs_is_alive(world, pe) ? ecs_get(world, pe, Path2D) : NULL;
    h = box_path_place_hash(h, &pe, ECS_SIZEOF(ecs_entity_t));
    if (p3) {
        h = box_path_place_hash(h, p3->start, ECS_SIZEOF(vec3));
        h = box_path_place_hash(h, &p3->closed, ECS_SIZEOF(bool));
        h = box_path_place_hash(h, ecs_vec_first(&p3->segments),
            ecs_vec_count(&p3->segments) * ECS_SIZEOF(PathSegment3D));
    } else if (p2) {
        h = box_path_place_hash(h, p2->start, ECS_SIZEOF(vec2));
        h = box_path_place_hash(h, &p2->closed, ECS_SIZEOF(bool));
        h = box_path_place_hash(h, ecs_vec_first(&p2->segments),
            ecs_vec_count(&p2->segments) * ECS_SIZEOF(PathSegment2D));
    }

    if (config->ground_mode != PathGroundNone) {
        WorldTransform buf;
        const WorldTransform *wt = box_transform_world(world, e, &buf);
        dvec3 position = {0, 0, 0};
        box_world_position(world, e, position);
        h = box_path_place_hash(h, position, ECS_SIZEOF(dvec3));
        if (wt) {
            h = box_path_place_hash(h, wt->basis, ECS_SIZEOF(mat3));
        }
    }

    return h;
}


/** Hash the instances an evaluation found.
 *
 * @param out The box_pcg_placement_t
 * @return The hash
 */
static uint64_t box_path_place_hash_out(
    const ecs_vec_t *out)
{
    const box_pcg_placement_t *insts = ecs_vec_first_t(out, box_pcg_placement_t);
    int32_t i, count = ecs_vec_count(out);
    uint64_t h = box_path_place_hash(0xCBF29CE484222325ull, &count, ECS_SIZEOF(int32_t));
    for (i = 0; i < count; i ++) {
        const box_pcg_placement_t *inst = &insts[i];
        h = box_path_place_hash(h, inst->name, ecs_os_strlen(inst->name));
        h = box_path_place_hash(h, &inst->prefab, ECS_SIZEOF(ecs_entity_t));
        h = box_path_place_hash(h, &inst->p, ECS_SIZEOF(Position));
        h = box_path_place_hash(h, &inst->r, ECS_SIZEOF(Rotation));
        h = box_path_place_hash(h, &inst->s, ECS_SIZEOF(Scale));
    }

    return h;
}

/** Check that the instances of an evaluation are all still alive.
 *
 * @param world The world
 * @param owned The ecs_entity_t
 * @return Whether they are
 */
static bool box_path_place_intact(
    const ecs_world_t *world,
    const ecs_vec_t *owned)
{
    const ecs_entity_t *entities = ecs_vec_first_t(owned, ecs_entity_t);
    int32_t i, count = ecs_vec_count(owned);
    bool result = true;
    for (i = 0; i < count && result; i ++) {
        result = ecs_is_alive(world, entities[i]);
    }

    return result;
}

/** Create or update the instances of an evaluation and release those it no longer has.
 *
 * @param world The world
 * @param e The PathPlace entity
 * @param out The box_pcg_placement_t
 * @param owned The ecs_entity_t of its instances, replaced
 */
static void box_path_place_apply(
    ecs_world_t *world,
    ecs_entity_t e,
    const ecs_vec_t *out,
    ecs_vec_t *owned)
{
    static const double zero[3] = {0, 0, 0};
    int32_t i, j;
    ecs_vec_t next;
    ecs_vec_init_t(NULL, &next, ecs_entity_t, ecs_vec_count(out));
    box_pcg_named_apply(world, e, PathPlaced, out, zero, &next);
    const ecs_entity_t *old = ecs_vec_first_t(owned, ecs_entity_t);
    const ecs_entity_t *kept = ecs_vec_first_t(&next, ecs_entity_t);
    int32_t old_count = ecs_vec_count(owned), kept_count = ecs_vec_count(&next);
    for (i = 0; i < old_count; i ++) {
        bool keep = false;
        for (j = 0; j < kept_count && !keep; j ++) {
            keep = kept[j] == old[i];
        }

        if (!keep) {
            box_pcg_release(world, old[i], PathPlaced);
        }
    }

    ecs_vec_fini_t(NULL, owned, ecs_entity_t);
    *owned = next;
}

/** Whether an instance keeps a value of its prefab in step with the prefab: what instantiation
 * copies, without the place a PathPlace gives an instance and what an instance inherits.
 *
 * @param world The world
 * @param id The component or tag
 * @param root Whether the value is of the prefab, not of a descendant
 * @return Whether it does
 */
static bool box_path_place_synced(
    const ecs_world_t *world,
    ecs_id_t id,
    bool root)
{
    ecs_id_t flags = id & ECS_ID_FLAGS_MASK;
    ecs_entity_t c = ECS_IS_PAIR(id) ? ecs_pair_first(world, id) : id;
    bool result = (!flags || flags == ECS_PAIR) && id != EcsPrefab &&
        id != EcsOrderedChildren && c && c != EcsChildOf && c != EcsIsA &&
        c != ecs_id(EcsIdentifier) && c != ecs_id(EcsParent) && c != ecs_id(EcsTreeSpawner) &&
        (!ecs_id(EcsScript) || c != ecs_id(EcsScript)) &&
        !ecs_has_pair(world, c, EcsOnInstantiate, EcsDontInherit);

    return result && (!root || (c != ecs_id(Position) && c != ecs_id(Rotation) &&
        c != ecs_id(Scale) && !ecs_has_pair(world, c, EcsOnInstantiate, EcsInherit)));
}

/** Hash a value of an entity: the bytes of a value without hooks, else the text of its value.
 *
 * @param world The world
 * @param e The entity
 * @param id The component or tag, which the entity has
 * @param out Receives the hash
 * @return Whether the value has a hash
 */
static bool box_path_place_value_hash(
    const ecs_world_t *world,
    ecs_entity_t e,
    ecs_id_t id,
    uint64_t *out)
{
    const ecs_type_info_t *ti = ecs_get_type_info(world, id);
    uint64_t h = box_path_place_hash(0xCBF29CE484222325ull, &id, ECS_SIZEOF(ecs_id_t));
    bool result = true;
    if (ti && ti->size) {
        const void *ptr = ecs_get_id(world, e, id);
        if (!ptr) {
            result = false;
        } else if (!ti->hooks.copy && !ti->hooks.dtor) {
            h = box_path_place_hash(h, ptr, ti->size);
        } else if (ecs_has(world, ti->component, EcsTypeSerializer)) {
            char *text = ecs_ptr_to_expr(world, ti->component, ptr);
            result = text != NULL;
            if (text) {
                h = box_path_place_hash(h, text, ecs_os_strlen(text));
                ecs_os_free(text);
            }
        } else {
            result = false;
        }
    }

    *out = h;

    return result;
}

/** Order values by entity, then by id.
 *
 * @param a A box_path_place_value_t
 * @param b A box_path_place_value_t
 * @return Their order
 */
static int box_path_place_value_cmp(
    const void *a,
    const void *b)
{
    const box_path_place_value_t *va = a, *vb = b;
    int result = (va->entity > vb->entity) - (va->entity < vb->entity);

    return result ? result : (va->id > vb->id) - (va->id < vb->id);
}

/** Find the value of an entity of a prefab.
 *
 * @param values The box_path_place_value_t, ordered
 * @param e The entity
 * @param id The component or tag
 * @return The value, NULL for none
 */
static const box_path_place_value_t* box_path_place_value_find(
    const ecs_vec_t *values,
    ecs_entity_t e,
    ecs_id_t id)
{
    box_path_place_value_t key = { .entity = e, .id = id };

    return bsearch(&key, ecs_vec_first(values), (size_t)ecs_vec_count(values),
        sizeof(box_path_place_value_t), box_path_place_value_cmp);
}

/** Get the children of an entity.
 *
 * @param world The world
 * @param e The entity
 * @param out Receives the ecs_entity_t, initialized
 */
static void box_path_place_children(
    const ecs_world_t *world,
    ecs_entity_t e,
    ecs_vec_t *out)
{
    ecs_vec_init_t(NULL, out, ecs_entity_t, 0);
    ecs_iter_t it = ecs_children(world, e);
    while (ecs_children_next(&it)) {
        int32_t i;
        for (i = 0; i < it.count; i ++) {
            *ecs_vec_append_t(NULL, out, ecs_entity_t) = it.entities[i];
        }
    }
}

/** Add the values of a prefab and its descendants.
 *
 * @param world The world
 * @param e The prefab or a descendant
 * @param root Whether e is the prefab
 * @param depth Depth of e below the prefab
 * @param values The box_path_place_value_t, appended to
 */
static void box_path_place_values_add(
    const ecs_world_t *world,
    ecs_entity_t e,
    bool root,
    int32_t depth,
    ecs_vec_t *values)
{
    const ecs_type_t *type = ecs_get_type(world, e);
    int32_t i, count = type ? type->count : 0;
    for (i = 0; i < count; i ++) {
        box_path_place_value_t v = { .entity = e, .id = type->array[i] };
        if (box_path_place_synced(world, v.id, root) &&
            box_path_place_value_hash(world, e, v.id, &v.hash))
        {
            *ecs_vec_append_t(NULL, values, box_path_place_value_t) = v;
        }
    }

    if (depth < 32) {
        ecs_vec_t children;
        box_path_place_children(world, e, &children);
        const ecs_entity_t *c = ecs_vec_first_t(&children, ecs_entity_t);
        for (i = 0; i < ecs_vec_count(&children); i ++) {
            box_path_place_values_add(world, c[i], false, depth + 1, values);
        }

        ecs_vec_fini_t(NULL, &children, ecs_entity_t);
    }
}

/** Take the values of the prefabs of instances.
 *
 * @param world The world
 * @param instances The ecs_entity_t of the instances
 * @param values Receives the box_path_place_value_t, ordered, initialized
 */
static void box_path_place_values_take(
    const ecs_world_t *world,
    const ecs_vec_t *instances,
    ecs_vec_t *values)
{
    ecs_vec_t prefabs;
    ecs_vec_init_t(NULL, &prefabs, ecs_entity_t, 0);
    ecs_vec_init_t(NULL, values, box_path_place_value_t, 0);
    const ecs_entity_t *insts = ecs_vec_first_t(instances, ecs_entity_t);
    int32_t i, j, count = ecs_vec_count(instances);
    for (i = 0; i < count; i ++) {
        ecs_entity_t prefab = ecs_is_alive(world, insts[i]) ?
            ecs_get_target(world, insts[i], EcsIsA, 0) : 0;
        const ecs_entity_t *seen = ecs_vec_first_t(&prefabs, ecs_entity_t);
        bool found = !prefab;
        for (j = 0; j < ecs_vec_count(&prefabs) && !found; j ++) {
            found = seen[j] == prefab;
        }

        if (!found) {
            *ecs_vec_append_t(NULL, &prefabs, ecs_entity_t) = prefab;
            box_path_place_values_add(world, prefab, true, 0, values);
        }
    }

    ecs_vec_fini_t(NULL, &prefabs, ecs_entity_t);
    if (ecs_vec_count(values) > 1) {
        qsort(ecs_vec_first(values), (size_t)ecs_vec_count(values),
            sizeof(box_path_place_value_t), box_path_place_value_cmp);
    }
}

/** Check whether two lists of values are the same.
 *
 * @param a The box_path_place_value_t
 * @param b The box_path_place_value_t
 * @return Whether they are
 */
static bool box_path_place_values_eq(
    const ecs_vec_t *a,
    const ecs_vec_t *b)
{
    int32_t count = ecs_vec_count(a);

    return count == ecs_vec_count(b) && (!count || !ecs_os_memcmp(ecs_vec_first(a),
        ecs_vec_first(b), count * ECS_SIZEOF(box_path_place_value_t)));
}

/** Give an instance and its descendants the values of its prefab that changed since the values
 * were taken, unless the instance overrides them: an instance overrides a value when it has
 * another value than the one the prefab had.
 *
 * @param world The world
 * @param inst The instance or a descendant
 * @param prefab The prefab or the descendant of the same name
 * @param root Whether inst is the instance
 * @param depth Depth of inst below the instance
 * @param values The box_path_place_value_t taken before the change, ordered
 */
static void box_path_place_sync(
    ecs_world_t *world,
    ecs_entity_t inst,
    ecs_entity_t prefab,
    bool root,
    int32_t depth,
    const ecs_vec_t *values)
{
    const ecs_type_t *type = ecs_get_type(world, prefab);
    int32_t i, count = type ? type->count : 0;
    ecs_id_t *ids = count ? ecs_os_malloc_n(ecs_id_t, count) : NULL;
    if (count) {
        ecs_os_memcpy_n(ids, type->array, ecs_id_t, count);
    }

    for (i = 0; i < count; i ++) {
        ecs_id_t id = ids[i];
        uint64_t h, cur;
        if (!box_path_place_synced(world, id, root) ||
            !box_path_place_value_hash(world, prefab, id, &h))
        {
            continue;
        }

        const box_path_place_value_t *old = box_path_place_value_find(values, prefab, id);
        bool owns = ecs_owns_id(world, inst, id);
        if (old ? (old->hash == h || !owns ||
            !box_path_place_value_hash(world, inst, id, &cur) || cur != old->hash) : owns)
        {
            continue;
        }

        const ecs_type_info_t *ti = ecs_get_type_info(world, id);
        if (ti && ti->size) {
            ecs_set_id(world, inst, id, ti->size, ecs_get_id(world, prefab, id));
        } else {
            ecs_add_id(world, inst, id);
        }
    }

    ecs_os_free(ids);

    box_path_place_value_t key = { .entity = prefab };
    const box_path_place_value_t *v = ecs_vec_first_t(values, box_path_place_value_t);
    int32_t n = ecs_vec_count(values), lo = 0, hi = n;
    while (lo < hi) {
        int32_t mid = (lo + hi) / 2;
        if (box_path_place_value_cmp(&v[mid], &key) < 0) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }

    for (i = lo; i < n && v[i].entity == prefab; i ++) {
        uint64_t cur;
        if (!ecs_owns_id(world, prefab, v[i].id) && ecs_owns_id(world, inst, v[i].id) &&
            box_path_place_value_hash(world, inst, v[i].id, &cur) && cur == v[i].hash)
        {
            ecs_remove_id(world, inst, v[i].id);
        }
    }

    if (depth < 32) {
        ecs_vec_t children;
        box_path_place_children(world, prefab, &children);
        const ecs_entity_t *c = ecs_vec_first_t(&children, ecs_entity_t);
        for (i = 0; i < ecs_vec_count(&children); i ++) {
            const char *name = ecs_get_name(world, c[i]);
            ecs_entity_t child = name ? ecs_lookup_child(world, inst, name) : 0;
            if (child) {
                box_path_place_sync(world, child, c[i], false, depth + 1, values);
            }
        }

        ecs_vec_fini_t(NULL, &children, ecs_entity_t);
    }
}

/** Give the instances of a PathPlace what their prefabs changed since it took their values, and
 * take the values again.
 *
 * @param world The world
 * @param e The PathPlace entity
 * @param revision Revision of the prefabs
 */
static void box_path_place_follow(
    ecs_world_t *world,
    ecs_entity_t e,
    uint64_t revision)
{
    PathPlaceState *state = ecs_get_mut(world, e, PathPlaceState);
    ecs_vec_t instances = state->instances, values = state->values, next;
    ecs_vec_init_t(NULL, &state->instances, ecs_entity_t, 0);
    ecs_vec_init_t(NULL, &state->values, box_path_place_value_t, 0);
    box_path_place_values_take(world, &instances, &next);
    if (!box_path_place_values_eq(&values, &next)) {
        const ecs_entity_t *insts = ecs_vec_first_t(&instances, ecs_entity_t);
        int32_t i, count = ecs_vec_count(&instances);
        for (i = 0; i < count; i ++) {
            ecs_entity_t prefab = ecs_is_alive(world, insts[i]) ?
                ecs_get_target(world, insts[i], EcsIsA, 0) : 0;
            if (prefab) {
                box_path_place_sync(world, insts[i], prefab, true, 0, &values);
            }
        }
    }

    ecs_vec_fini_t(NULL, &values, box_path_place_value_t);
    state = ecs_ensure(world, e, PathPlaceState);
    ecs_vec_fini_t(NULL, &state->instances, ecs_entity_t);
    ecs_vec_fini_t(NULL, &state->values, box_path_place_value_t);
    state->instances = instances;
    state->values = next;
    state->prefabs = revision;
}

/** Raise the revision of the prefabs for a change to a prefab.
 *
 * @param it The iterator of the observer
 */
static void box_path_place_prefab_changed(
    ecs_iter_t *it)
{
    uint64_t *revision = it->ctx;
    (*revision) ++;
}

/** Free the revision of the prefabs.
 *
 * @param ctx The revision
 */
static void box_path_place_revision_free(
    void *ctx)
{
    ecs_os_free(ctx);
}

/** Evaluate a PathPlace: wait for its ground, then place its instances unless they are the
 * instances it placed last.
 *
 * A refresh, for a change of the terrains only, does not ask for the ground and keeps the
 * instances where the ground is not resident.
 *
 * @param world The world
 * @param e The PathPlace entity
 * @param config The PathPlace
 * @param refresh Whether the evaluation is a refresh
 * @param owned The ecs_entity_t of its instances, replaced when it finishes
 * @param placed The hash of its last instances, updated
 * @param status Receives the counts, unchanged by a refresh that keeps the instances
 * @return Whether it finished, false while it waits for the ground
 */
static bool box_path_place_evaluate(
    ecs_world_t *world,
    ecs_entity_t e,
    const PathPlace *config,
    bool refresh,
    ecs_vec_t *owned,
    uint64_t *placed,
    PathPlaceStatus *status)
{
    PathPlaceStatus st = {0};
    bool result = true;
    ecs_vec_t out;
    ecs_vec_init_t(NULL, &out, box_pcg_placement_t, 0);
    if (!box_pcg_along(world, e, config, refresh, &out, &st)) {
        status->waiting = !refresh;
        result = refresh;
        goto done;
    }

    uint64_t h = box_path_place_hash_out(&out);
    if (h != *placed || st.invalid || !box_path_place_intact(world, owned)) {
        box_path_place_apply(world, e, &out, owned);
        *placed = h;
    }

    st.instances = ecs_vec_count(owned);
    *status = st;
done:
    ecs_vec_fini_t(NULL, &out, box_pcg_placement_t);

    return result;
}

/** Check whether a PathPlace grounds its instances on the GPU: it asks to, and places on a
 * ground Terrain with a ground_mode.
 *
 * @param world The world
 * @param config The PathPlace
 * @return Whether it grounds on the GPU
 */
static bool box_path_place_lowers(
    const ecs_world_t *world,
    const PathPlace *config)
{
    return config->gpu && config->ground_mode != PathGroundNone &&
        box_pcg_terrain(world, config->ground) != 0;
}

/** Ground the instances of a PathPlace on the GPU: its stations become those of a pcg.Area below
 * its entity, found again when its inputs change, and take the counts of the area.
 *
 * @param world The world
 * @param e The PathPlace entity
 * @param config The PathPlace
 * @param state Its state
 * @param hash Hash of its inputs
 * @param status Receives the counts
 */
static void box_path_place_lower(
    ecs_world_t *world,
    ecs_entity_t e,
    const PathPlace *config,
    PathPlaceState *state,
    uint64_t hash,
    PathPlaceStatus *status)
{
    bool fresh = !state->area || !ecs_is_alive(world, state->area);
    ecs_entity_t terrain = box_pcg_terrain(world, config->ground);
    if (fresh) {
        box_path_place_lowered_clear(world, state);
        state->rule = ecs_new_w_pair(world, EcsChildOf, e);
        ecs_add_id(world, state->rule, PcgRule);
        state->area = ecs_new_w_pair(world, EcsChildOf, e);
    }

    const PcgArea *pa = ecs_get(world, state->area, PcgArea);
    if (!pa || pa->ground != terrain || pa->rule != state->rule || pa->seed != config->seed) {
        ecs_set(world, state->area, PcgArea, { .rule = state->rule, .seed = config->seed,
            .ground = terrain, .chunk = 64, .gpu = true });
    }

    if (fresh || !state->done || state->hash != hash) {
        ecs_vec_t out;
        PathPlaceStatus st = {0};
        int32_t i;
        ecs_vec_init_t(NULL, &out, box_pcg_placement_t, 0);
        bool valid = box_pcg_along_stations(world, e, config, &out, &st);
        int32_t n = valid ? ecs_vec_count(&out) : 0;
        const box_pcg_placement_t *pl = ecs_vec_first_t(&out, box_pcg_placement_t);
        box_pcg_fixed_t *list = ecs_os_calloc_n(box_pcg_fixed_t, n ? n : 1);
        for (i = 0; i < n; i ++) {
            list[i] = (box_pcg_fixed_t){ .id = pl[i].id, .prefab = pl[i].prefab,
                .p = pl[i].p, .r = pl[i].r, .s = pl[i].s, .ground = pl[i].ground,
                .half = pl[i].half, .heading = pl[i].heading };
        }

        box_pcg_area_stations(world, state->area, list, n);
        ecs_os_free(list);
        ecs_vec_fini_t(NULL, &out, box_pcg_placement_t);
        state->stations = st;
        state->hash = hash;
        state->done = true;
        state->evaluations ++;
    }

    *status = state->stations;
    const PcgStatus *ps = ecs_get(world, state->area, PcgStatus);
    status->instances = ps ? ps->instances : 0;
    status->waiting = !ps || ps->pending > 0;
    status->evaluations = state->evaluations;
}

/** Evaluate the PathPlaces whose inputs changed since their last evaluation, and those that
 * wait for their ground.
 *
 * @param it The iterator of the system
 */
static void BoxWorldPathPlace(
    ecs_iter_t *it)
{
    ecs_world_t *world = it->world;
    uint64_t revision = ecs_id(Terrain) ? box_terrain_revision(world) : 0;
    uint64_t prefabs = *(const uint64_t*)it->ctx;
    ecs_vec_t pending, stale;
    ecs_vec_init_t(NULL, &pending, ecs_entity_t, 0);
    ecs_vec_init_t(NULL, &stale, ecs_entity_t, 0);
    while (ecs_query_next(it)) {
        const PathPlace *c = ecs_field(it, PathPlace, 0);
        const PathPlaceState *s = ecs_field(it, PathPlaceState, 1);
        int32_t i;
        for (i = 0; i < it->count; i ++) {
            bool ground = c[i].ground_mode != PathGroundNone && c[i].ground;
            if (box_path_place_lowers(world, &c[i]) || s[i].area ||
                !s[i].done || (ground && s[i].terrain != revision) ||
                s[i].hash != box_path_place_inputs(world, it->entities[i], &c[i]))
            {
                *ecs_vec_append_t(NULL, &pending, ecs_entity_t) = it->entities[i];
            }

            if (s[i].prefabs != prefabs) {
                *ecs_vec_append_t(NULL, &stale, ecs_entity_t) = it->entities[i];
            }
        }
    }

    const ecs_entity_t *entities = ecs_vec_first_t(&stale, ecs_entity_t);
    int32_t i, count = ecs_vec_count(&stale);
    for (i = 0; i < count; i ++) {
        if (ecs_is_alive(world, entities[i]) && ecs_has(world, entities[i], PathPlaceState)) {
            box_path_place_follow(world, entities[i], prefabs);
        }
    }

    ecs_vec_fini_t(NULL, &stale, ecs_entity_t);

    entities = ecs_vec_first_t(&pending, ecs_entity_t);
    count = ecs_vec_count(&pending);
    for (i = 0; i < count; i ++) {
        ecs_entity_t e = entities[i];
        const PathPlace *ptr = ecs_is_alive(world, e) ? ecs_get(world, e, PathPlace) : NULL;
        if (!ptr) {
            continue;
        }

        PathPlace config;
        PathPlaceStatus status = {0};
        ecs_os_memcpy_t(&config, ptr, PathPlace);
        uint64_t hash = box_path_place_inputs(world, e, &config);
        PathPlaceState *state = ecs_ensure(world, e, PathPlaceState);
        if (box_path_place_lowers(world, &config)) {
            if (!state->area) {
                box_path_place_release_all(world, &state->instances);
                ecs_vec_clear(&state->instances);
                state->done = false;
                state->placed = 0;
            }

            box_path_place_lower(world, e, &config, state, hash, &status);
            const PathPlaceStatus *last = ecs_get(world, e, PathPlaceStatus);
            if (!last || ecs_os_memcmp_t(last, &status, PathPlaceStatus)) {
                ecs_set_ptr(world, e, PathPlaceStatus, &status);
            }

            continue;
        }

        if (state->area) {
            box_path_place_lowered_clear(world, state);
            state->done = false;
        }

        bool refresh = state->done && state->hash == hash;
        uint64_t placed = state->placed;
        ecs_vec_t owned = state->instances;
        ecs_vec_init_t(NULL, &state->instances, ecs_entity_t, 0);
        const PathPlaceStatus *last = ecs_get(world, e, PathPlaceStatus);
        if (refresh && last) {
            status = *last;
        }

        bool done = box_path_place_evaluate(world, e, &config, refresh, &owned, &placed,
            &status);
        state = ecs_ensure(world, e, PathPlaceState);
        if (state->placed != placed) {
            ecs_vec_fini_t(NULL, &state->values, box_path_place_value_t);
            box_path_place_values_take(world, &owned, &state->values);
            state->prefabs = prefabs;
        }

        state->placed = placed;
        state->terrain = revision;
        ecs_vec_fini_t(NULL, &state->instances, ecs_entity_t);
        state->instances = owned;
        state->hash = hash;
        state->done = done;
        state->evaluations += done;
        status.evaluations = state->evaluations;
        ecs_set_ptr(world, e, PathPlaceStatus, &status);
    }

    ecs_vec_fini_t(NULL, &pending, ecs_entity_t);
}

const ecs_entity_t* box_path_place_instances(
    const ecs_world_t *world,
    ecs_entity_t e,
    int32_t *count)
{
    const PathPlaceState *state = ecs_get(world, e, PathPlaceState);
    *count = state ? ecs_vec_count(&state->instances) : 0;

    return state ? ecs_vec_first_t(&state->instances, ecs_entity_t) : NULL;
}

void box_world_path_place_import(
    ecs_world_t *world)
{
    ECS_TAG_DEFINE(world, PathPlaced);
    ECS_COMPONENT_DEFINE(world, PathPlaceState);
    ecs_add_pair(world, PathPlaced, EcsOnInstantiate, EcsDontInherit);

    ecs_set_hooks(world, PathPlace, {
        .ctor = box_path_place_ctor,
        .on_remove = box_path_place_on_remove
    });
    ecs_set_hooks(world, PathPlaceState, {
        .ctor = box_path_place_state_ctor,
        .dtor = box_path_place_state_dtor,
        .move = box_path_place_state_move,
        .copy = box_path_place_state_copy
    });
    ecs_add_pair(world, ecs_id(PathPlace), EcsWith, ecs_id(PathPlaceState));
    ecs_add_pair(world, ecs_id(PathPlace), EcsWith, ecs_id(PathPlaceStatus));

    uint64_t *prefabs = ecs_os_calloc_t(uint64_t);
    ecs_observer(world, {
        .query.terms = {
            { .id = EcsWildcard },
            { .id = EcsPrefab, .inout = EcsInOutFilter }
        },
        .events = { EcsOnAdd, EcsOnRemove, EcsOnSet },
        .callback = box_path_place_prefab_changed,
        .ctx = prefabs,
        .ctx_free = box_path_place_revision_free
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "PathPlaceUpdate" }),
        .query.terms = {
            { .id = ecs_id(PathPlace), .src.id = EcsSelf, .inout = EcsIn },
            { .id = ecs_id(PathPlaceState), .src.id = EcsSelf, .inout = EcsIn }
        },
        .phase = EcsPostUpdate,
        .run = BoxWorldPathPlace,
        .ctx = prefabs,
        .immediate = true
    });
}
