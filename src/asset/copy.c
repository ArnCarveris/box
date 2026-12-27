/**
 * @file asset/copy.c
 * @brief A copy of a hierarchy into a scene of its own, in the same world or from another one.
 *
 * Only the components of the box modules that draw are copied, with the components of the
 * bases of an instance flattened into it. Entity members are mapped to the copies of the
 * entities they name; across worlds an entity outside of the hierarchy is copied too.
 */

#include "asset.h"
#include <string.h>

/** Deepest type nesting the mapping of entity members walks */
#define BOX_ASSET_TYPE_DEPTH (16)

/** Deepest IsA chain whose components are flattened into a copy */
#define BOX_ASSET_BASE_DEPTH (16)

/** Modules whose components a copy leaves out: what renders a view, takes input, runs game
 * logic, plays audio or is engine state, so the copy only draws. Also the meshes of shapes,
 * handles into the mesh cache of the world that the world of the copy finds from the shapes */
static const char *box_asset_copy_skip[] = {
    "box.view.", "box.surface.", "box.camera.", "box.input.", "box.picking.",
    "box.controllers.", "box.movement.", "box.physics.", "box.audio", "box.command.", "box.ui.",
    "box.task.", "box.app.", "box.console.", "box.fps.", "box.startup.", "box.projection.",
    "box.transition.", "box.asset.", "box.world.", "box.std.", "box.perf.", "box.spatial.",
    "box.render.", "box.shader.", "box.jobs.", "box.geometry.ShapeMesh",
    "box.mesh.MeshGraphRecord", NULL
};

/** Check whether a component of a path is copied.
 *
 * @param path Path of the component
 * @return Whether it is a component of a box module a copy keeps
 */
static bool box_asset_copy_module(
    const char *path)
{
    bool result = path && !strncmp(path, "box.", 4);
    int32_t i;
    for (i = 0; result && box_asset_copy_skip[i]; i ++) {
        result = strncmp(path, box_asset_copy_skip[i], strlen(box_asset_copy_skip[i])) != 0;
    }

    return result;
}

void box_asset_copy_init(
    box_asset_copy_t *copy,
    ecs_world_t *src,
    ecs_world_t *dst,
    ecs_entity_t refs)
{
    ecs_os_zeromem(copy);
    copy->src = src;
    copy->dst = dst;
    copy->refs = refs;
    ecs_map_init(&copy->map, NULL);
    ecs_map_init(&copy->kinds, NULL);
    ecs_vec_init_t(NULL, &copy->queue, ecs_entity_t, 0);
    ecs_vec_init_t(NULL, &copy->textures, ecs_entity_t, 0);
}

void box_asset_copy_fini(
    box_asset_copy_t *copy)
{
    ecs_map_fini(&copy->map);
    ecs_map_fini(&copy->kinds);
    ecs_vec_fini_t(NULL, &copy->queue, ecs_entity_t);
    ecs_vec_fini_t(NULL, &copy->textures, ecs_entity_t);
}

/** Get the component of the copy of a component of the source.
 *
 * @param copy The copy
 * @param id The component in the source world
 * @return The component in the world of the copy, 0 when it is not copied
 */
static ecs_entity_t box_asset_copy_kind(
    box_asset_copy_t *copy,
    ecs_id_t id)
{
    ecs_map_val_t *cached = ecs_map_get(&copy->kinds, id);
    ecs_entity_t result = 0;
    if (cached) {
        result = (ecs_entity_t)*cached;
        goto done;
    }

    if (!ECS_IS_PAIR(id) && !(id & ECS_ID_FLAGS_MASK)) {
        char *path = ecs_get_path(copy->src, id);
        ecs_entity_t dst = 0;
        if (box_asset_copy_module(path)) {
            dst = copy->src == copy->dst ? id : ecs_lookup(copy->dst, path);
        }

        const ecs_type_info_t *ti_src = ecs_get_type_info(copy->src, id);
        const ecs_type_info_t *ti_dst = dst ? ecs_get_type_info(copy->dst, dst) : NULL;
        if (dst && ((ti_src == NULL) != (ti_dst == NULL) ||
            (ti_src && ti_src->size != ti_dst->size) || ecs_has(copy->dst, dst, EcsScript)))
        {
            dst = 0;
        }

        result = dst;
        ecs_os_free(path);
    }

    ecs_map_insert(&copy->kinds, id, (ecs_map_val_t)result);
done:
    return result;
}

/** Check whether an entity is a module, a part of one or a type, which a copy in another world
 * finds by its path instead of copying it.
 *
 * @param world The world
 * @param e The entity
 * @return Whether the entity belongs to a module or is a type
 */
static bool box_asset_copy_shared(
    const ecs_world_t *world,
    ecs_entity_t e)
{
    bool result = ecs_has(world, e, EcsComponent);
    while (e && !result) {
        result = ecs_has_id(world, e, EcsModule);
        e = ecs_get_parent(world, e);
    }

    return result;
}

/** Make the copies of an entity and its children, whose components are copied later.
 *
 * @param copy The copy
 * @param src The entity
 * @param parent Parent of its copy
 * @return The copy
 */
static ecs_entity_t box_asset_copy_make(
    box_asset_copy_t *copy,
    ecs_entity_t src,
    ecs_entity_t parent)
{
    ecs_map_val_t *mapped = ecs_map_get(&copy->map, src);
    ecs_entity_t result = 0;
    const char *name = ecs_get_name(copy->src, src);
    ecs_vec_t children;
    int32_t i;
    if (mapped) {
        result = (ecs_entity_t)*mapped;
        goto done;
    }

    result = ecs_new_w_pair(copy->dst, EcsChildOf, parent);
    if (name && !ecs_lookup_child(copy->dst, parent, name)) {
        ecs_set_name(copy->dst, result, name);
    }

    ecs_map_insert(&copy->map, src, result);
    ecs_vec_append_t(NULL, &copy->queue, ecs_entity_t)[0] = src;
    ecs_vec_append_t(NULL, &copy->queue, ecs_entity_t)[0] = result;
    ecs_vec_init_t(NULL, &children, ecs_entity_t, 0);
    ecs_iter_t it = ecs_children(copy->src, src);
    while (ecs_children_next(&it)) {
        for (i = 0; i < it.count; i ++) {
            ecs_vec_append_t(NULL, &children, ecs_entity_t)[0] = it.entities[i];
        }
    }

    for (i = 0; i < ecs_vec_count(&children); i ++) {
        box_asset_copy_make(copy, *ecs_vec_get_t(&children, ecs_entity_t, i), result);
    }

    ecs_vec_fini_t(NULL, &children, ecs_entity_t);
done:
    return result;
}

/** Get the copy of an entity a member of a copied component names.
 *
 * @param copy The copy
 * @param e The entity in the source world
 * @return The entity in the world of the copy, 0 when there is none
 */
static ecs_entity_t box_asset_copy_ref(
    box_asset_copy_t *copy,
    ecs_entity_t e)
{
    ecs_entity_t result = 0;
    ecs_map_val_t *mapped = e ? ecs_map_get(&copy->map, e) : NULL;
    if (mapped) {
        result = (ecs_entity_t)*mapped;
    } else if (!e || !ecs_is_alive(copy->src, e)) {
        result = 0;
    } else if (copy->src == copy->dst) {
        result = e;
    } else if (box_asset_copy_shared(copy->src, e)) {
        char *path = ecs_get_path(copy->src, e);
        result = ecs_lookup(copy->dst, path);
        ecs_os_free(path);
    } else {
        result = box_asset_copy_make(copy, e, copy->refs);
    }

    if (result) {
        ecs_vec_append_t(NULL, &copy->textures, ecs_entity_t)[0] = result;
    }

    return result;
}

/** Map the entity members of a value of the world of the copy to the copies of what they name.
 *
 * @param copy The copy
 * @param type The type of the value in the world of the copy
 * @param ptr The value
 * @param depth Type levels above this one
 */
static void box_asset_copy_remap(
    box_asset_copy_t *copy,
    ecs_entity_t type,
    void *ptr,
    int32_t depth)
{
    const EcsStruct *st = ecs_get(copy->dst, type, EcsStruct);
    const EcsArray *arr = st ? NULL : ecs_get(copy->dst, type, EcsArray);
    const EcsVector *vec = st || arr ? NULL : ecs_get(copy->dst, type, EcsVector);
    int32_t i, k;
    if (depth > BOX_ASSET_TYPE_DEPTH) {
        goto done;
    }

    if (type == ecs_id(ecs_entity_t)) {
        ecs_entity_t *e = ptr;
        *e = box_asset_copy_ref(copy, *e);
    } else if (st) {
        const ecs_member_t *members = ecs_vec_first(&st->members);
        for (i = 0; i < ecs_vec_count(&st->members); i ++) {
            const ecs_type_info_t *ti = ecs_get_type_info(copy->dst, members[i].type);
            int32_t count = members[i].count > 1 ? members[i].count : 1;
            for (k = 0; ti && k < count; k ++) {
                box_asset_copy_remap(copy, members[i].type,
                    ECS_OFFSET(ptr, members[i].offset + k * ti->size), depth + 1);
            }
        }
    } else if (arr || vec) {
        ecs_entity_t elem = arr ? arr->type : vec->type;
        const ecs_type_info_t *ti = ecs_get_type_info(copy->dst, elem);
        ecs_vec_t *v = vec ? ptr : NULL;
        int32_t count = arr ? arr->count : ecs_vec_count(v);
        void *first = arr ? ptr : ecs_vec_first(v);
        for (k = 0; ti && first && k < count; k ++) {
            box_asset_copy_remap(copy, elem, ECS_OFFSET(first, k * ti->size), depth + 1);
        }
    }

done:
    return;
}

/** Add the components of an entity and of its bases to a set, the entity's own first.
 *
 * @param world The world
 * @param e The entity
 * @param ids Set of the components, in the order they were found
 * @param seen Map of the components in ids
 * @param depth IsA levels above this one
 */
static void box_asset_copy_ids(
    const ecs_world_t *world,
    ecs_entity_t e,
    ecs_vec_t *ids,
    ecs_map_t *seen,
    int32_t depth)
{
    const ecs_type_t *type = ecs_get_type(world, e);
    int32_t i;
    for (i = 0; type && i < type->count; i ++) {
        ecs_id_t id = type->array[i];
        if (ECS_IS_PAIR(id) && ECS_PAIR_FIRST(id) == EcsIsA && depth < BOX_ASSET_BASE_DEPTH) {
            box_asset_copy_ids(world, ecs_pair_second(world, id), ids, seen, depth + 1);
        } else if (!ECS_IS_PAIR(id) && !ecs_map_get(seen, id)) {
            ecs_map_insert(seen, id, 1);
            ecs_vec_append_t(NULL, ids, ecs_id_t)[0] = id;
        }
    }
}

/** Copy the components of an entity onto its copy.
 *
 * @param copy The copy
 * @param src The entity
 * @param dst Its copy
 */
static void box_asset_copy_components(
    box_asset_copy_t *copy,
    ecs_entity_t src,
    ecs_entity_t dst)
{
    ecs_vec_t ids;
    ecs_map_t seen;
    int32_t i;
    ecs_vec_init_t(NULL, &ids, ecs_id_t, 0);
    ecs_map_init(&seen, NULL);
    box_asset_copy_ids(copy->src, src, &ids, &seen, 0);
    for (i = 0; i < ecs_vec_count(&ids); i ++) {
        ecs_id_t id = *ecs_vec_get_t(&ids, ecs_id_t, i);
        ecs_entity_t kind = box_asset_copy_kind(copy, id);
        const ecs_type_info_t *ti = kind ? ecs_get_type_info(copy->dst, kind) : NULL;
        const void *value = ti ? ecs_get_id(copy->src, src, id) : NULL;
        if (!kind) {
            continue;
        }

        if (!ti || !value) {
            ecs_add_id(copy->dst, dst, kind);
            continue;
        }

        void *tmp = ecs_os_malloc(ti->size);
        if (ti->hooks.ctor) {
            ti->hooks.ctor(tmp, 1, ti);
        } else {
            ecs_os_memset(tmp, 0, ti->size);
        }

        if (ti->hooks.copy) {
            ti->hooks.copy(tmp, value, 1, ti);
        } else {
            ecs_os_memcpy(tmp, value, ti->size);
        }

        box_asset_copy_remap(copy, ecs_get_typeid(copy->dst, kind), tmp, 0);
        ecs_set_id(copy->dst, dst, kind, (size_t)ti->size, tmp);
        if (ti->hooks.dtor) {
            ti->hooks.dtor(tmp, 1, ti);
        }

        ecs_os_free(tmp);
    }

    ecs_map_fini(&seen);
    ecs_vec_fini_t(NULL, &ids, ecs_id_t);
}

ecs_entity_t box_asset_copy_tree(
    box_asset_copy_t *copy,
    ecs_entity_t src,
    ecs_entity_t parent)
{
    return box_asset_copy_make(copy, src, parent);
}

bool box_asset_copy_step(
    box_asset_copy_t *copy,
    int32_t count)
{
    int32_t done = 0;
    while (ecs_vec_count(&copy->queue) >= 2 && done < count) {
        int32_t queued = ecs_vec_count(&copy->queue);
        ecs_entity_t s = *ecs_vec_get_t(&copy->queue, ecs_entity_t, queued - 2);
        ecs_entity_t d = *ecs_vec_get_t(&copy->queue, ecs_entity_t, queued - 1);
        ecs_vec_set_count_t(NULL, &copy->queue, ecs_entity_t, queued - 2);
        box_asset_copy_components(copy, s, d);
        done ++;
    }

    return ecs_vec_count(&copy->queue) < 2;
}

int32_t box_asset_copy_count(
    const ecs_world_t *world,
    ecs_entity_t root,
    int32_t max)
{
    ecs_vec_t stack;
    int32_t i, result = 0;
    ecs_vec_init_t(NULL, &stack, ecs_entity_t, 0);
    ecs_vec_append_t(NULL, &stack, ecs_entity_t)[0] = root;
    while (ecs_vec_count(&stack) && result <= max) {
        ecs_entity_t e = *ecs_vec_last_t(&stack, ecs_entity_t);
        ecs_vec_remove_last(&stack);
        result ++;
        ecs_iter_t it = ecs_children(world, e);
        while (ecs_children_next(&it)) {
            for (i = 0; i < it.count; i ++) {
                ecs_vec_append_t(NULL, &stack, ecs_entity_t)[0] = it.entities[i];
            }
        }
    }

    ecs_vec_fini_t(NULL, &stack, ecs_entity_t);

    return result;
}
