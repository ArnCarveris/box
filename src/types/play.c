/**
 * @file types/play.c
 * @brief Play sessions: the entities of a scene as a session found them, and how a stop puts
 * them back.
 */

#include "play.h"

/** What a stop does with a component of an entity of the scene */
typedef enum box_play_kind_t {
    BoxPlayIgnore,  /**< Left alone: builtin data, runtime state or data without reflection */
    BoxPlayTag,     /**< Added or removed, it has no value */
    BoxPlayValue,   /**< Added, removed or set to the value it had */
    BoxPlayRuntime  /**< Left alone, but when it changed the components it follows are set */
} box_play_kind_t;

/** A component of an entity of the scene as a session found it */
typedef struct box_play_id_t {
    ecs_id_t id;            /**< The component, tag or pair */
    box_play_kind_t kind;   /**< What a stop does with it */
    ecs_value_t value;      /**< Copy of its value, no type for a tag */
} box_play_id_t;

/** An entity of the scene as a session found it */
typedef struct box_play_entity_t {
    ecs_entity_t entity;    /**< The entity */
    ecs_entity_t parent;    /**< Its parent, 0 for none */
    char *name;             /**< Its name, NULL for none */
    int32_t depth;          /**< Number of its ancestors */
    int32_t first;          /**< Index of its first component in box_play_t.ids */
    int32_t count;          /**< Number of its components */
} box_play_entity_t;

/** A play session: the scene as it was when the session started */
typedef struct box_play_t {
    bool playing;           /**< A session runs */
    ecs_entity_t scene;     /**< Script of the scene */
    ecs_entity_t included;  /**< The relationship of a script to the scripts that include it */
    ecs_vec_t scripts;      /**< ecs_entity_t: the scene and the scripts it includes */
    ecs_vec_t entities;     /**< box_play_entity_t, parents before their children */
    ecs_vec_t ids;          /**< box_play_id_t of the entities */
    ecs_map_t index;        /**< Entity to its index in entities plus one */
    ecs_map_t moved;        /**< Index of a kept entity a stop made with a new id, to that id */
    GameTime time;          /**< Game time when the session started */
} box_play_t;

/** The session of a world, a singleton */
typedef struct BoxPlaySession {
    box_play_t *state;      /**< The session */
} BoxPlaySession;

static ECS_COMPONENT_DECLARE(BoxPlaySession);

/** Whether an entity is part of flecs.
 *
 * @param world The world
 * @param e The entity
 * @return Whether e is flecs or in its scope
 */
static bool box_play_builtin(
    const ecs_world_t *world,
    ecs_entity_t e)
{
    bool result = false;
    int32_t depth = 0;
    while (e && !result && depth ++ < 64) {
        result = e == EcsFlecs;
        e = ecs_get_parent(world, e);
    }

    return result;
}

/** Whether a builtin tag is one a stop puts back: inheritance, Disabled, Prefab and the pairs
 * that tie an entity to the script that made it.
 *
 * @param id The id
 * @param first The component, or the relationship of a pair
 * @return Whether the tag is put back
 */
static bool box_play_builtin_tag(
    ecs_id_t id,
    ecs_entity_t first)
{
    return first == EcsIsA || id == EcsDisabled || id == EcsPrefab ||
        first == ecs_id(EcsScript) || first == EcsScriptTemplate;
}

/** Whether a component on an entity is followed by a derived component: it adds it with a
 * (With, derived) pair, as box_types_status does.
 *
 * @param world The world
 * @param type The components of the entity
 * @param derived The derived component
 * @return Whether a component of type adds derived
 */
static bool box_play_followed(
    const ecs_world_t *world,
    const ecs_type_t *type,
    ecs_id_t derived)
{
    bool result = false;
    int32_t i;
    for (i = 0; type && !result && i < type->count; i ++) {
        ecs_id_t id = type->array[i];
        result = !ECS_IS_PAIR(id) && id != derived && ecs_has_pair(world, id, EcsWith, derived);
    }

    return result;
}

/** What a stop does with a component of an entity that is not builtin.
 *
 * @param world The world
 * @param type The components of the entity
 * @param id The component
 * @param first The component, or the relationship of a pair
 * @return What a stop does with it
 */
static box_play_kind_t box_play_kind_of(
    const ecs_world_t *world,
    const ecs_type_t *type,
    ecs_id_t id,
    ecs_entity_t first)
{
    box_play_kind_t result = BoxPlayIgnore;
    ecs_entity_t typeid = ecs_get_typeid(world, id);
    const ecs_type_info_t *ti = typeid ? ecs_get_type_info(world, id) : NULL;
    bool reflected = ti && ecs_has(world, typeid, EcsType) &&
        !(ti->hooks.flags & (ECS_TYPE_HOOK_COPY_ILLEGAL | ECS_TYPE_HOOK_CTOR_ILLEGAL));
    bool runtime = ecs_has_id(world, first, RuntimeState) ||
        (typeid && ecs_has_id(world, typeid, RuntimeState));
    bool game = ecs_has_id(world, first, GameState) ||
        (typeid && ecs_has_id(world, typeid, GameState));
    if (runtime && !game) {
        result = reflected && box_play_followed(world, type, id) ?
            BoxPlayRuntime : BoxPlayIgnore;
    } else if (!ti) {
        result = BoxPlayTag;
    } else if (reflected) {
        result = BoxPlayValue;
    }

    return result;
}

/** What a stop does with a component of an entity.
 *
 * @param world The world
 * @param type The components of the entity
 * @param id The component
 * @return What a stop does with it
 */
static box_play_kind_t box_play_kind(
    const ecs_world_t *world,
    const ecs_type_t *type,
    ecs_id_t id)
{
    box_play_kind_t result = BoxPlayIgnore;
    bool pair = ECS_IS_PAIR(id);
    if (pair || !(id & ECS_ID_FLAGS_MASK)) {
        ecs_entity_t first = pair ? ecs_pair_first(world, id) : id;
        if (!first || first == EcsChildOf || first == ecs_id(EcsIdentifier)) {
            result = BoxPlayIgnore;
        } else if (box_play_builtin(world, first)) {
            result = box_play_builtin_tag(id, first) ? BoxPlayTag : BoxPlayIgnore;
        } else {
            result = box_play_kind_of(world, type, id, first);
        }
    }

    return result;
}

/** Whether two values of a component are the same. A value of a type that has no equals hook
 * but copy or dtor hooks is never the same, so a stop sets it.
 *
 * @param ti Type info of the component
 * @param a The first value
 * @param b The second value
 * @return Whether the values are the same
 */
static bool box_play_equal(
    const ecs_type_info_t *ti,
    const void *a,
    const void *b)
{
    bool result = false;
    if (ti->hooks.equals && !(ti->hooks.flags & ECS_TYPE_HOOK_EQUALS_ILLEGAL)) {
        result = ti->hooks.equals(a, b, ti);
    } else if (!ti->hooks.copy && !ti->hooks.dtor) {
        result = !ecs_os_memcmp(a, b, ti->size);
    }

    return result;
}

/** Whether two names are the same, NULL for no name.
 *
 * @param a The first name
 * @param b The second name
 * @return Whether they are the same
 */
static bool box_play_name_eq(
    const char *a,
    const char *b)
{
    return (!a && !b) || (a && b && !strcmp(a, b));
}

/** Drop what a session kept.
 *
 * @param world The world
 * @param p The session
 */
static void box_play_clear(
    const ecs_world_t *world,
    box_play_t *p)
{
    box_play_entity_t *entities = ecs_vec_first(&p->entities);
    box_play_id_t *ids = ecs_vec_first(&p->ids);
    int32_t i;
    for (i = 0; i < ecs_vec_count(&p->entities); i ++) {
        ecs_os_free(entities[i].name);
    }

    for (i = 0; i < ecs_vec_count(&p->ids); i ++) {
        if (ids[i].value.ptr) {
            ecs_value_fini(world, &ids[i].value);
        }
    }

    ecs_vec_clear(&p->scripts);
    ecs_vec_clear(&p->entities);
    ecs_vec_clear(&p->ids);
    ecs_map_clear(&p->index);
    ecs_map_clear(&p->moved);
    p->playing = false;
    p->scene = 0;
}

/** Free a session. Its scene is gone by the time ecs_fini frees it, so whatever it still keeps
 * is freed without the hooks of components that may be gone too.
 *
 * @param ctx The session
 */
static void box_play_free(
    void *ctx)
{
    box_play_t *p = ctx;
    box_play_entity_t *entities = ecs_vec_first(&p->entities);
    box_play_id_t *ids = ecs_vec_first(&p->ids);
    int32_t i;
    for (i = 0; i < ecs_vec_count(&p->entities); i ++) {
        ecs_os_free(entities[i].name);
    }

    for (i = 0; i < ecs_vec_count(&p->ids); i ++) {
        ecs_os_free(ids[i].value.ptr);
    }

    ecs_vec_fini_t(NULL, &p->scripts, ecs_entity_t);
    ecs_vec_fini_t(NULL, &p->entities, box_play_entity_t);
    ecs_vec_fini_t(NULL, &p->ids, box_play_id_t);
    ecs_map_fini(&p->index);
    ecs_map_fini(&p->moved);
    ecs_os_free(p);
}

/** Find the scripts of a scene: the scene and the scripts it includes, at any depth.
 *
 * @param world The world
 * @param p The session, its included relationship and scripts are set
 * @param scene The script of the scene
 */
static void box_play_scripts(
    const ecs_world_t *world,
    box_play_t *p,
    ecs_entity_t scene)
{
    int32_t i, j;
    if (!p->included) {
        p->included = ecs_lookup(world, "flecs.script.ScriptIncludedBy");
    }

    ecs_vec_clear(&p->scripts);
    ecs_vec_append_t(NULL, &p->scripts, ecs_entity_t)[0] = scene;
    for (i = 0; p->included && i < ecs_vec_count(&p->scripts); i ++) {
        ecs_entity_t s = *ecs_vec_get_t(&p->scripts, ecs_entity_t, i);
        ecs_iter_t it = ecs_each_id(world, ecs_pair(p->included, s));
        while (ecs_each_next(&it)) {
            for (j = 0; j < it.count; j ++) {
                bool known = false;
                int32_t k;
                for (k = 0; !known && k < ecs_vec_count(&p->scripts); k ++) {
                    known = *ecs_vec_get_t(&p->scripts, ecs_entity_t, k) == it.entities[j];
                }

                if (!known) {
                    ecs_vec_append_t(NULL, &p->scripts, ecs_entity_t)[0] = it.entities[j];
                }
            }
        }
    }
}

/** Find the entities of a scene: those its scripts own and those the templates of the scene made
 * below them, which a template that evaluates again while the game plays does not mark as owned.
 *
 * @param world The world
 * @param p The session, its scripts are found again
 * @param out The ecs_entity_t vector the entities are added to, parents before their children
 */
static void box_play_scope(
    const ecs_world_t *world,
    box_play_t *p,
    ecs_vec_t *out)
{
    ecs_map_t seen;
    int32_t i, j;
    ecs_map_init(&seen, NULL);
    box_play_scripts(world, p, p->scene);
    for (i = 0; i < ecs_vec_count(&p->scripts); i ++) {
        ecs_entity_t s = *ecs_vec_get_t(&p->scripts, ecs_entity_t, i);
        ecs_iter_t it = ecs_each_pair_t(world, EcsScript, s);
        while (ecs_each_next(&it)) {
            for (j = 0; j < it.count; j ++) {
                if (!ecs_map_get(&seen, it.entities[j])) {
                    ecs_map_insert(&seen, it.entities[j], 1);
                    ecs_vec_append_t(NULL, out, ecs_entity_t)[0] = it.entities[j];
                }
            }
        }
    }

    for (i = 0; i < ecs_vec_count(out); i ++) {
        ecs_iter_t it = ecs_children(world, *ecs_vec_get_t(out, ecs_entity_t, i));
        while (ecs_children_next(&it)) {
            for (j = 0; j < it.count; j ++) {
                ecs_entity_t e = it.entities[j];
                if (!ecs_map_get(&seen, e) &&
                    ecs_has_pair(world, e, EcsScriptTemplate, EcsWildcard))
                {
                    ecs_map_insert(&seen, e, 1);
                    ecs_vec_append_t(NULL, out, ecs_entity_t)[0] = e;
                }
            }
        }
    }

    ecs_map_fini(&seen);
}

/** Order two kept entities by their number of ancestors, for qsort.
 *
 * @param a The first entity
 * @param b The second entity
 * @return Negative, zero or positive as a has fewer, as many or more ancestors than b
 */
static int box_play_depth_cmp(
    const void *a,
    const void *b)
{
    const box_play_entity_t *ea = a;
    const box_play_entity_t *eb = b;

    return ea->depth - eb->depth;
}

/** Keep the components of an entity of the scene.
 *
 * @param world The world
 * @param p The session
 * @param rec The kept entity, its first and count are set
 */
static void box_play_keep_ids(
    const ecs_world_t *world,
    box_play_t *p,
    box_play_entity_t *rec)
{
    const ecs_type_t *type = ecs_get_type(world, rec->entity);
    int32_t i;
    rec->first = ecs_vec_count(&p->ids);
    for (i = 0; type && i < type->count; i ++) {
        ecs_id_t id = type->array[i];
        box_play_kind_t kind = box_play_kind(world, type, id);
        if (kind != BoxPlayIgnore) {
            box_play_id_t *kept = ecs_vec_append_t(NULL, &p->ids, box_play_id_t);
            *kept = (box_play_id_t){ .id = id, .kind = kind };
            if (kind != BoxPlayTag) {
                kept->value = ecs_value_init(world, ecs_get_typeid(world, id),
                    ecs_get_id(world, rec->entity, id));
            }
        }
    }

    rec->count = ecs_vec_count(&p->ids) - rec->first;
}

/** Start a session: keep the entities of the scripts of a scene and the game time.
 *
 * @param world The world
 * @param p The session
 * @param scene The script of the scene
 */
static void box_play_start(
    ecs_world_t *world,
    box_play_t *p,
    ecs_entity_t scene)
{
    ecs_vec_t scope;
    int32_t i;
    box_play_clear(world, p);
    p->scene = scene;
    ecs_vec_init_t(NULL, &scope, ecs_entity_t, 0);
    box_play_scope(world, p, &scope);
    for (i = 0; i < ecs_vec_count(&scope); i ++) {
        ecs_entity_t e = *ecs_vec_get_t(&scope, ecs_entity_t, i);
        const char *name = ecs_get_name(world, e);
        ecs_entity_t up = ecs_get_parent(world, e);
        int32_t depth = 0;
        while (up && depth < 64) {
            depth ++;
            up = ecs_get_parent(world, up);
        }

        *ecs_vec_append_t(NULL, &p->entities, box_play_entity_t) = (box_play_entity_t){
            .entity = e, .parent = ecs_get_parent(world, e),
            .name = name ? ecs_os_strdup(name) : NULL, .depth = depth };
    }

    ecs_vec_fini_t(NULL, &scope, ecs_entity_t);

    box_play_entity_t *entities = ecs_vec_first(&p->entities);
    int32_t count = ecs_vec_count(&p->entities);
    if (count) {
        qsort(entities, (size_t)count, sizeof(box_play_entity_t), box_play_depth_cmp);
    }

    ecs_map_clear(&p->index);
    for (i = 0; i < count; i ++) {
        ecs_map_insert(&p->index, entities[i].entity, (ecs_map_val_t)i + 1);
        box_play_keep_ids(world, p, &entities[i]);
    }

    const GameTime *time = ecs_singleton_get(world, GameTime);
    p->time = time ? *time : (GameTime){0};
    p->playing = true;
}

/** Delete the entities of the scene that play created.
 *
 * @param world The world
 * @param p The session, its scripts are found again
 * @return Number of entities deleted
 */
static int32_t box_play_delete_created(
    ecs_world_t *world,
    box_play_t *p)
{
    ecs_vec_t scope, created;
    int32_t i, result = 0;
    ecs_vec_init_t(NULL, &scope, ecs_entity_t, 0);
    ecs_vec_init_t(NULL, &created, ecs_entity_t, 0);
    box_play_scope(world, p, &scope);
    for (i = 0; i < ecs_vec_count(&scope); i ++) {
        ecs_entity_t e = *ecs_vec_get_t(&scope, ecs_entity_t, i);
        if (!ecs_map_get(&p->index, e)) {
            ecs_vec_append_t(NULL, &created, ecs_entity_t)[0] = e;
        }
    }

    ecs_vec_fini_t(NULL, &scope, ecs_entity_t);

    for (i = 0; i < ecs_vec_count(&created); i ++) {
        ecs_entity_t e = *ecs_vec_get_t(&created, ecs_entity_t, i);
        if (ecs_is_alive(world, e)) {
            ecs_delete(world, e);
            result ++;
        }
    }

    ecs_vec_fini_t(NULL, &created, ecs_entity_t);

    return result;
}

/** The entity a kept entity is now: itself, or the entity a stop made in its place when another
 * entity took its id.
 *
 * @param p The session
 * @param e The kept entity, 0 for none
 * @return The entity, 0 for none
 */
static ecs_entity_t box_play_now(
    const box_play_t *p,
    ecs_entity_t e)
{
    ecs_entity_t result = e;
    ecs_map_val_t *index = e ? ecs_map_get(&p->index, e) : NULL;
    if (index) {
        result = ecs_vec_get_t(&p->entities, box_play_entity_t, (int32_t)*index - 1)->entity;
    }

    return result;
}

/** Make the entities of the scene that play deleted again, with the same id when no other
 * entity took it, their parents first.
 *
 * @param world The world
 * @param p The session; an entity made with a new id replaces the kept one and is added to moved
 * @return Number of entities made again
 */
static int32_t box_play_create_deleted(
    ecs_world_t *world,
    box_play_t *p)
{
    box_play_entity_t *entities = ecs_vec_first(&p->entities);
    int32_t i, result = 0;
    for (i = 0; i < ecs_vec_count(&p->entities); i ++) {
        box_play_entity_t *rec = &entities[i];
        if (!ecs_is_alive(world, rec->entity)) {
            ecs_entity_t parent = box_play_now(p, rec->parent);
            const char *name = rec->name;
            ecs_entity_t taken = name ? ecs_lookup_child(world, parent, name) : 0;
            ecs_entity_t old = rec->entity;
            ecs_entity_t e = 0;
            if (!ecs_get_alive(world, (uint32_t)rec->entity)) {
                e = rec->entity;
                ecs_make_alive(world, e);
            }

            rec->entity = ecs_entity_init(world, &(ecs_entity_desc_t){
                .id = e, .parent = parent, .name = taken ? NULL : name });
            if (!e) {
                ecs_map_insert(&p->moved, (uint32_t)old, rec->entity);
            }

            result ++;
        }
    }

    return result;
}

/** The id a kept id has now: a pair whose relationship or target a stop made with a new id
 * gets that id.
 *
 * @param p The session
 * @param id The kept id
 * @return The id
 */
static ecs_id_t box_play_now_id(
    const box_play_t *p,
    ecs_id_t id)
{
    ecs_id_t result = id;
    if (ECS_IS_PAIR(id)) {
        ecs_map_val_t *first = ecs_map_get(&p->moved, ECS_PAIR_FIRST(id));
        ecs_map_val_t *second = ecs_map_get(&p->moved, ECS_PAIR_SECOND(id));
        if (first || second) {
            result = ecs_pair(first ? *first : ECS_PAIR_FIRST(id),
                second ? *second : ECS_PAIR_SECOND(id));
        }
    }

    return result;
}

static void box_play_now_value(
    const ecs_world_t *world,
    const box_play_t *p,
    ecs_entity_t type,
    void *ptr);

/** Point the entities and ids in a kept value at what they are now, by the serializer
 * instructions of its type.
 *
 * @param world The world
 * @param p The session
 * @param ops The instructions
 * @param count Number of instructions
 * @param base The value the instructions are relative to
 */
static void box_play_now_ops(
    const ecs_world_t *world,
    const box_play_t *p,
    const ecs_meta_op_t *ops,
    int32_t count,
    void *base)
{
    int32_t i, e;
    for (i = 0; i < count; i ++) {
        const ecs_meta_op_t *op = &ops[i];
        void *ptr = ECS_OFFSET(base, op->offset);
        if (op->kind == EcsOpPushStruct) {
            box_play_now_ops(world, p, op + 1, op->op_count - 2, ptr);
        } else if (op->kind == EcsOpPushArray) {
            for (e = 0; e < ecs_meta_op_get_elem_count(op, ptr); e ++) {
                box_play_now_ops(world, p, op + 1, op->op_count - 2,
                    ECS_ELEM(ptr, op->elem_size, e));
            }
        } else if (op->kind == EcsOpPushVector) {
            ecs_vec_t *vec = ptr;
            for (e = 0; e < vec->count; e ++) {
                box_play_now_ops(world, p, op + 1, op->op_count - 2,
                    ECS_ELEM(vec->array, op->elem_size, e));
            }
        } else if (op->kind == EcsOpForward) {
            box_play_now_value(world, p, op->type, ptr);
        } else if (op->kind == EcsOpEntity) {
            *(ecs_entity_t*)ptr = box_play_now(p, *(ecs_entity_t*)ptr);
        } else if (op->kind == EcsOpId) {
            ecs_id_t id = *(ecs_id_t*)ptr;
            *(ecs_id_t*)ptr = ECS_IS_PAIR(id) ? box_play_now_id(p, id) : box_play_now(p, id);
        }

        i += op->op_count - 1;
    }
}

/** Point the entities and ids in a kept value at what they are now.
 *
 * @param world The world
 * @param p The session
 * @param type The type of the value
 * @param ptr The value
 */
static void box_play_now_value(
    const ecs_world_t *world,
    const box_play_t *p,
    ecs_entity_t type,
    void *ptr)
{
    const EcsTypeSerializer *ts = ecs_get(world, type, EcsTypeSerializer);
    if (ts) {
        box_play_now_ops(world, p, ecs_vec_first(&ts->ops), ecs_vec_count(&ts->ops), ptr);
    }
}

/** Point the kept components of the scene at the entities a stop made with a new id, as the
 * entities they were taken from were deleted and others took their ids.
 *
 * @param world The world
 * @param p The session
 */
static void box_play_now_all(
    const ecs_world_t *world,
    box_play_t *p)
{
    box_play_id_t *ids = ecs_vec_first(&p->ids);
    int32_t i;
    for (i = 0; ecs_map_count(&p->moved) && i < ecs_vec_count(&p->ids); i ++) {
        ids[i].id = box_play_now_id(p, ids[i].id);
        if (ids[i].value.ptr) {
            box_play_now_value(world, p, ids[i].value.type, ids[i].value.ptr);
        }
    }
}

/** Remove the tags and components play added to an entity of the scene.
 *
 * @param world The world
 * @param e The entity
 * @param kept Its components as the session found them
 * @param count Number of kept components
 * @return Whether play had added any
 */
static bool box_play_remove_added(
    ecs_world_t *world,
    ecs_entity_t e,
    const box_play_id_t *kept,
    int32_t count)
{
    const ecs_type_t *type = ecs_get_type(world, e);
    ecs_id_t *added = NULL;
    int32_t i, j, n = 0;
    if (type && type->count) {
        added = ecs_os_malloc_n(ecs_id_t, type->count);
    }

    for (i = 0; type && i < type->count; i ++) {
        ecs_id_t id = type->array[i];
        box_play_kind_t kind = box_play_kind(world, type, id);
        bool found = false;
        for (j = 0; !found && j < count; j ++) {
            found = kept[j].id == id;
        }

        if (!found && (kind == BoxPlayTag || kind == BoxPlayValue)) {
            added[n ++] = id;
        }
    }

    for (i = 0; i < n; i ++) {
        ecs_remove_id(world, e, added[i]);
    }

    ecs_os_free(added);

    return n > 0;
}

/** Set the components a derived component follows again when play changed it, so the engine
 * derives it from them again.
 *
 * @param world The world
 * @param e The entity
 * @param kept Its components as the session found them
 * @param count Number of kept components
 * @param derived The kept derived component
 */
static void box_play_rederive(
    ecs_world_t *world,
    ecs_entity_t e,
    const box_play_id_t *kept,
    int32_t count,
    const box_play_id_t *derived)
{
    const ecs_type_info_t *ti = ecs_get_type_info(world, derived->id);
    const void *now = ecs_get_id(world, e, derived->id);
    bool changed = ti && now && !box_play_equal(ti, now, derived->value.ptr);
    int32_t i;
    for (i = 0; changed && i < count; i ++) {
        if (kept[i].kind == BoxPlayValue && !ECS_IS_PAIR(kept[i].id) &&
            ecs_has_pair(world, kept[i].id, EcsWith, derived->id) &&
            ecs_owns_id(world, e, kept[i].id))
        {
            ecs_modified_id(world, e, kept[i].id);
        }
    }
}

/** Put back the parent, name, tags and components of an entity of the scene.
 *
 * @param world The world
 * @param p The session
 * @param rec The kept entity
 * @return Whether its parent, name, tags or components changed
 */
static bool box_play_put_back(
    ecs_world_t *world,
    const box_play_t *p,
    const box_play_entity_t *rec)
{
    ecs_entity_t e = rec->entity;
    ecs_entity_t parent = box_play_now(p, rec->parent);
    const box_play_id_t *kept = ecs_vec_get_t(&p->ids, box_play_id_t, rec->first);
    bool result = false;
    int32_t i;
    if (ecs_get_parent(world, e) != parent) {
        if (parent) {
            ecs_add_pair(world, e, EcsChildOf, parent);
        } else {
            ecs_remove_pair(world, e, EcsChildOf, EcsWildcard);
        }

        result = true;
    }

    if (!box_play_name_eq(ecs_get_name(world, e), rec->name) &&
        (!rec->name || !ecs_lookup_child(world, parent, rec->name)))
    {
        ecs_set_name(world, e, rec->name);
        result = true;
    }

    result |= box_play_remove_added(world, e, kept, rec->count);
    for (i = 0; i < rec->count; i ++) {
        const box_play_id_t *k = &kept[i];
        const ecs_type_info_t *ti = k->kind == BoxPlayValue ?
            ecs_get_type_info(world, k->id) : NULL;
        if (k->kind == BoxPlayTag && !ecs_owns_id(world, e, k->id)) {
            ecs_add_id(world, e, k->id);
            result = true;
        } else if (ti && (!ecs_owns_id(world, e, k->id) ||
            !box_play_equal(ti, ecs_get_id(world, e, k->id), k->value.ptr)))
        {
            ecs_set_id(world, e, k->id, (size_t)ti->size, k->value.ptr);
            result = true;
        }
    }

    for (i = 0; i < rec->count; i ++) {
        if (kept[i].kind == BoxPlayRuntime && ecs_owns_id(world, e, kept[i].id)) {
            box_play_rederive(world, e, kept, rec->count, &kept[i]);
        }
    }

    return result;
}

/** Stop a session: put the scene back the way the session found it, and the game time.
 *
 * A scene whose script is gone, such as one an editor closed, is not put back.
 *
 * @param world The world
 * @param p The session
 * @param status Receives what the stop did
 */
static void box_play_stop(
    ecs_world_t *world,
    box_play_t *p,
    PlayStatus *status)
{
    int32_t i;
    if (ecs_is_alive(world, p->scene)) {
        status->deleted = box_play_delete_created(world, p);
        status->created = box_play_create_deleted(world, p);
        box_play_now_all(world, p);
        for (i = 0; i < ecs_vec_count(&p->entities); i ++) {
            const box_play_entity_t *rec = ecs_vec_get_t(&p->entities, box_play_entity_t, i);
            if (ecs_is_alive(world, rec->entity) && box_play_put_back(world, p, rec)) {
                status->changed ++;
            }
        }

        ecs_singleton_set(world, GameTime, { .delta_time = 0, .time = p->time.time });
    }

    box_play_clear(world, p);
}

/** Start or stop a session when Play.playing changed, at the start of a frame.
 *
 * @param it The iterator of the system
 */
static void BoxPlay(
    ecs_iter_t *it)
{
    ecs_world_t *world = it->world;
    box_play_t *p = box_state(world, BoxPlaySession);
    const Play *play = ecs_singleton_get(world, Play);
    bool playing = play && play->playing && play->scene && ecs_is_alive(world, play->scene);
    if (p && p->playing && (!playing || play->scene != p->scene)) {
        PlayStatus status = { 0 };
        box_play_stop(world, p, &status);
        ecs_set_ptr(world, ecs_id(Play), PlayStatus, &status);
    }

    if (p && playing && !p->playing) {
        box_play_start(world, p, play->scene);
        ecs_set(world, ecs_id(Play), PlayStatus, {
            .playing = true, .entities = ecs_vec_count(&p->entities) });
    }
}

/** End a session without putting anything back when its scene script is deleted, as when an
 * editor opens another scene or the world is deleted.
 *
 * @param it The iterator of the observer, its ctx the session
 */
static void BoxPlayScriptRemove(
    ecs_iter_t *it)
{
    box_play_t *p = it->ctx;
    int32_t i;
    for (i = 0; p->playing && i < it->count; i ++) {
        if (it->entities[i] == p->scene) {
            box_play_clear(ecs_get_world(it->world), p);
            if (!box_types_fini(it->world)) {
                ecs_set(it->world, ecs_id(Play), PlayStatus, { 0 });
            }
        }
    }
}

void box_types_play_init(
    ecs_world_t *world)
{
    box_play_t *p = ecs_os_calloc_t(box_play_t);
    ecs_vec_init_t(NULL, &p->scripts, ecs_entity_t, 0);
    ecs_vec_init_t(NULL, &p->entities, box_play_entity_t, 0);
    ecs_vec_init_t(NULL, &p->ids, box_play_id_t, 0);
    ecs_map_init(&p->index, NULL);
    ecs_map_init(&p->moved, NULL);

    ECS_COMPONENT_DEFINE(world, BoxPlaySession);
    box_state_hooks(world, BoxPlaySession, box_play_free);
    ecs_singleton_set(world, BoxPlaySession, { p });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "BoxPlay" }),
        .phase = EcsPreFrame,
        .run = BoxPlay,
        .immediate = true
    });

    box_types_state_observer(world, ecs_id(BoxPlaySession), &(ecs_observer_desc_t){
        .query.terms = {{ .id = ecs_id(EcsScript) }},
        .events = { EcsOnRemove },
        .callback = BoxPlayScriptRemove
    });
}
