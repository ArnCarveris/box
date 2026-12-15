/**
 * @file types/hooks.c
 * @brief Lifecycle hooks for reflected components with members that own heap memory or a
 * default value.
 */

#include <box.h>

/** An owned member of a component and the type info of its elements */
typedef struct box_owned_member_t {
    box_owned_t m;              /**< The owned member */
    const ecs_type_info_t *ti;  /**< Type info of its elements, NULL when trivially copyable */
} box_owned_member_t;

/** Owned members of a component, stored as the lifecycle context of its hooks */
typedef struct box_owned_hooks_t {
    int32_t count;              /**< Number of owned members */
    box_owned_member_t members[]; /**< The owned members */
} box_owned_hooks_t;

/** Free the owned members of one value.
 *
 * @param owned The owned members of the type
 * @param value The value
 */
static void box_owned_free(
    const box_owned_hooks_t *owned,
    void *value)
{
    int32_t i;
    for (i = 0; i < owned->count; i ++) {
        const box_owned_t *m = &owned->members[i].m;
        const ecs_type_info_t *ti = owned->members[i].ti;
        void *ptr = ECS_OFFSET(value, m->offset);
        if (m->elem_size == BOX_OWNED_ONE) {
            if (ti->hooks.dtor) {
                ti->hooks.dtor(ptr, 1, ti);
            }
        } else if (m->elem_size) {
            ecs_vec_t *v = ptr;
            if (ti && ti->hooks.dtor && v->count) {
                ti->hooks.dtor(v->array, v->count, ti);
            }

            ecs_vec_fini(NULL, v, m->elem_size);
        } else {
            ecs_os_free(*(char**)ptr);
        }
    }
}

/** Reset the owned members of one value to empty vecs and NULL strings that it does not own.
 *
 * @param owned The owned members of the type
 * @param value The value
 */
static void box_owned_clear(
    const box_owned_hooks_t *owned,
    void *value)
{
    int32_t i;
    for (i = 0; i < owned->count; i ++) {
        const box_owned_t *m = &owned->members[i].m;
        void *ptr = ECS_OFFSET(value, m->offset);
        if (m->elem_size == BOX_OWNED_ONE) {
            ecs_os_memset(ptr, 0, owned->members[i].ti->size);
        } else if (m->elem_size) {
            ecs_vec_init(NULL, ptr, m->elem_size, 0);
        } else {
            *(char**)ptr = NULL;
        }
    }
}

/** Replace the owned members of a value that was copied bit for bit with copies of their own.
 *
 * @param owned The owned members of the type
 * @param value The value
 */
static void box_owned_dup(
    const box_owned_hooks_t *owned,
    void *value)
{
    int32_t i;
    for (i = 0; i < owned->count; i ++) {
        const box_owned_t *m = &owned->members[i].m;
        const ecs_type_info_t *ti = owned->members[i].ti;
        void *ptr = ECS_OFFSET(value, m->offset);
        if (m->elem_size == BOX_OWNED_ONE) {
            void *src = ecs_os_memdup(ptr, ti->size);
            ecs_os_memset(ptr, 0, ti->size);
            ti->hooks.copy(ptr, src, 1, ti);
            ecs_os_free(src);
        } else if (m->elem_size) {
            ecs_vec_t *v = ptr;
            if (v->array && ti && ti->hooks.copy_ctor) {
                ecs_vec_t src = *v;
                ecs_vec_init(NULL, v, m->elem_size, src.count);
                ecs_vec_set_count(NULL, v, m->elem_size, src.count);
                ti->hooks.copy_ctor(v->array, src.array, src.count, ti);
            } else if (v->array) {
                *v = ecs_vec_copy(NULL, v, m->elem_size);
            } else {
                ecs_vec_init(NULL, v, m->elem_size, 0);
            }
        } else {
            *(char**)ptr = ecs_os_strdup(*(char**)ptr);
        }
    }
}

/** Construct zeroed values with empty owned vecs.
 *
 * @param ptr The values
 * @param count Number of values
 * @param ti Type info
 */
static void box_owned_ctor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    const box_owned_hooks_t *owned = ti->hooks.lifecycle_ctx;
    int32_t i;
    ecs_os_memset(ptr, 0, ti->size * count);
    for (i = 0; i < count; i ++) {
        box_owned_clear(owned, ECS_ELEM(ptr, ti->size, i));
    }
}

/** Free the owned members of values.
 *
 * @param ptr The values
 * @param count Number of values
 * @param ti Type info
 */
static void box_owned_dtor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    const box_owned_hooks_t *owned = ti->hooks.lifecycle_ctx;
    int32_t i;
    for (i = 0; i < count; i ++) {
        box_owned_free(owned, ECS_ELEM(ptr, ti->size, i));
    }
}

/** Copy values, giving the destination copies of the owned members.
 *
 * @param dst_ptr The destination values
 * @param src_ptr The source values
 * @param count Number of values
 * @param ti Type info
 */
static void box_owned_copy(
    void *dst_ptr,
    const void *src_ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    const box_owned_hooks_t *owned = ti->hooks.lifecycle_ctx;
    int32_t i;
    for (i = 0; i < count; i ++) {
        void *dst = ECS_ELEM(dst_ptr, ti->size, i);
        const void *src = ECS_ELEM(src_ptr, ti->size, i);
        if (dst != src) {
            box_owned_free(owned, dst);
            ecs_os_memcpy(dst, src, ti->size);
            box_owned_dup(owned, dst);
        }
    }
}

/** Move values, handing the owned members from the source to the destination.
 *
 * @param dst_ptr The destination values
 * @param src_ptr The source values
 * @param count Number of values
 * @param ti Type info
 */
static void box_owned_move(
    void *dst_ptr,
    void *src_ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    const box_owned_hooks_t *owned = ti->hooks.lifecycle_ctx;
    int32_t i;
    for (i = 0; i < count; i ++) {
        void *dst = ECS_ELEM(dst_ptr, ti->size, i);
        void *src = ECS_ELEM(src_ptr, ti->size, i);
        if (dst != src) {
            box_owned_free(owned, dst);
            ecs_os_memcpy(dst, src, ti->size);
            box_owned_clear(owned, src);
        }
    }
}

/** Compare elements of an owned member.
 *
 * @param ti Type info of the elements, NULL when trivially copyable
 * @param a The first elements
 * @param b The second elements
 * @param count Number of elements
 * @param elem_size Size of an element
 * @return Whether the elements are equal, false when they cannot be compared
 */
static bool box_owned_elems_equal(
    const ecs_type_info_t *ti,
    const void *a,
    const void *b,
    int32_t count,
    ecs_size_t elem_size)
{
    bool result = true;
    if (count && a != b) {
        if (ti && ti->hooks.equals && !(ti->hooks.flags & ECS_TYPE_HOOK_EQUALS_ILLEGAL)) {
            int32_t i;
            for (i = 0; result && i < count; i ++) {
                result = ti->hooks.equals(
                    ECS_ELEM(a, elem_size, i), ECS_ELEM(b, elem_size, i), ti);
            }
        } else if (ti && (ti->hooks.copy || ti->hooks.dtor)) {
            result = false;
        } else {
            result = !ecs_os_memcmp(a, b, elem_size * count);
        }
    }

    return result;
}

/** Compare an owned member of two values by content.
 *
 * @param member The owned member
 * @param a The member in the first value
 * @param b The member in the second value
 * @return Whether the members are equal
 */
static bool box_owned_member_equal(
    const box_owned_member_t *member,
    const void *a,
    const void *b)
{
    const box_owned_t *m = &member->m;
    bool result;
    if (m->elem_size == BOX_OWNED_ONE) {
        result = box_owned_elems_equal(member->ti, a, b, 1, member->ti->size);
    } else if (m->elem_size) {
        const ecs_vec_t *va = a, *vb = b;
        result = va->count == vb->count &&
            box_owned_elems_equal(member->ti, va->array, vb->array, va->count, m->elem_size);
    } else {
        const char *sa = *(char* const*)a, *sb = *(char* const*)b;
        result = sa == sb || (sa && sb && !ecs_os_strcmp(sa, sb));
    }

    return result;
}

/** Get the bytes an owned member takes up in its component.
 *
 * @param member The owned member
 * @return The size of the member
 */
static ecs_size_t box_owned_member_size(
    const box_owned_member_t *member)
{
    ecs_size_t result = member->m.elem_size ? ECS_SIZEOF(ecs_vec_t) : ECS_SIZEOF(char*);
    if (member->m.elem_size == BOX_OWNED_ONE) {
        result = member->ti->size;
    }

    return result;
}

/** Compare two values, the owned members by content and the other bytes as they are.
 *
 * @param a_ptr The first value
 * @param b_ptr The second value
 * @param ti Type info
 * @return Whether the values are equal
 */
static bool box_owned_equals(
    const void *a_ptr,
    const void *b_ptr,
    const ecs_type_info_t *ti)
{
    const box_owned_hooks_t *owned = ti->hooks.lifecycle_ctx;
    bool result = true;
    int32_t i;
    for (i = 0; result && i < owned->count; i ++) {
        const box_owned_member_t *member = &owned->members[i];
        result = box_owned_member_equal(member, ECS_OFFSET(a_ptr, member->m.offset),
            ECS_OFFSET(b_ptr, member->m.offset));
    }

    const ecs_size_t *ranges = (const ecs_size_t*)&owned->members[owned->count];
    while (result && ranges[1]) {
        result = !ecs_os_memcmp(ECS_OFFSET(a_ptr, ranges[0]),
            ECS_OFFSET(b_ptr, ranges[0]), ranges[1]);
        ranges += 2;
    }

    return result;
}

/** Free the context of hooks or of an observer when it goes away.
 *
 * @param ctx The context
 */
static void box_hooks_ctx_free(
    void *ctx)
{
    ecs_os_free(ctx);
}

void box_types_owned_hooks(
    ecs_world_t *world,
    ecs_entity_t component,
    const box_owned_t *members,
    int32_t count)
{
    ecs_assert(count > 0, ECS_INVALID_PARAMETER, NULL);
    ecs_size_t size = ECS_SIZEOF(box_owned_member_t) * count;
    const EcsType *type = ecs_get(world, component, EcsType);
    const EcsStruct *layout = type && !type->partial ? ecs_get(world, component, EcsStruct) : NULL;
    int32_t fields = layout ? ecs_vec_count(&layout->members) : 0;
    ecs_size_t capacity = 2 * ECS_SIZEOF(ecs_size_t) * (fields + count + 2);
    box_owned_hooks_t *owned = ecs_os_malloc(ECS_SIZEOF(box_owned_hooks_t) + size + capacity);
    ecs_size_t *ranges = (ecs_size_t*)&owned->members[count];
    int32_t i;
    owned->count = count;
    for (i = 0; i < count; i ++) {
        owned->members[i].m = members[i];
        owned->members[i].ti = members[i].elem_type ?
            ecs_get_type_info(world, members[i].elem_type) : NULL;
        ecs_assert(!members[i].elem_type || owned->members[i].ti, ECS_INVALID_PARAMETER,
            "element component of an owned vec is not registered");
        ecs_assert(members[i].elem_size != BOX_OWNED_ONE || owned->members[i].ti,
            ECS_INVALID_PARAMETER, "component of an owned value is not registered");
    }

    const ecs_type_info_t *ti = ecs_get_type_info(world, component);
    for (i = 0; i < (fields ? fields : 1); i ++) {
        const ecs_member_t *field = fields
            ? ecs_vec_get_t(&layout->members, ecs_member_t, i) : NULL;
        ecs_size_t offset = field ? field->offset : 0;
        ecs_size_t end = field ? offset + field->size : ti->size;
        while (offset < end) {
            ecs_size_t next = end, skip = 0;
            for (int32_t j = 0; j < count; j ++) {
                const box_owned_member_t *m = &owned->members[j];
                if (m->m.offset >= offset && m->m.offset < next) {
                    next = m->m.offset;
                    skip = box_owned_member_size(m);
                }
            }

            if (next > offset) {
                *ranges ++ = offset;
                *ranges ++ = next - offset;
            }

            offset = next + skip;
        }
    }

    ranges[0] = ranges[1] = 0;
    ecs_set_hooks_id(world, component, &(ecs_type_hooks_t){
        .ctor = box_owned_ctor,
        .dtor = box_owned_dtor,
        .copy = box_owned_copy,
        .move = box_owned_move,
        .equals = box_owned_equals,
        .lifecycle_ctx = owned,
        .lifecycle_ctx_free = box_hooks_ctx_free
    });
}

/** The function that frees the state of a component, stored as the lifecycle context of its
 * hooks */
typedef struct box_state_hooks_t {
    ecs_ctx_free_t free; /**< Frees the state */
    bool whole;          /**< Whether free releases all the state observers keep */
} box_state_hooks_t;

/** Free the state the first member of each value points to.
 *
 * @param ptr The values
 * @param count Number of values
 * @param ti Type info, its lifecycle ctx the box_state_hooks_t
 */
static void box_state_dtor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    const box_state_hooks_t *h = ti->hooks.lifecycle_ctx;
    int32_t i;
    for (i = 0; i < count; i ++) {
        void **state = ECS_ELEM(ptr, ti->size, i);
        if (*state) {
            h->free(*state);
            *state = NULL;
        }
    }
}

/** Hand the state of each value over to the destination, freeing the state it replaces.
 *
 * @param dst_ptr The destination values
 * @param src_ptr The source values
 * @param count Number of values
 * @param ti Type info, its lifecycle ctx the box_state_hooks_t
 */
static void box_state_move(
    void *dst_ptr,
    void *src_ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    const box_state_hooks_t *h = ti->hooks.lifecycle_ctx;
    int32_t i;
    for (i = 0; i < count; i ++) {
        void **dst = ECS_ELEM(dst_ptr, ti->size, i);
        void **src = ECS_ELEM(src_ptr, ti->size, i);
        if (dst == src) {
            continue;
        }

        if (*dst && *dst != *src) {
            h->free(*dst);
        }

        ecs_os_memcpy(dst, src, ti->size);
        *src = NULL;
    }
}

void box_types_state_hooks(
    ecs_world_t *world,
    ecs_entity_t component,
    ecs_ctx_free_t free,
    bool whole)
{
    const ecs_type_info_t *ti = ecs_get_type_info(world, component);
    box_state_hooks_t *h = ecs_os_malloc_t(box_state_hooks_t);
    ecs_assert(ti != NULL, ECS_INVALID_PARAMETER, NULL);
    ecs_assert(ti->size >= ECS_SIZEOF(void*), ECS_INVALID_PARAMETER,
        "the first member of a state component is a pointer");
    ecs_assert(free != NULL, ECS_INVALID_PARAMETER, NULL);
    (void)ti;
    h->free = free;
    h->whole = whole;
    ecs_set_hooks_id(world, component, &(ecs_type_hooks_t){
        .ctor = flecs_default_ctor,
        .dtor = box_state_dtor,
        .move = box_state_move,
        .lifecycle_ctx = h,
        .lifecycle_ctx_free = box_hooks_ctx_free
    });
}

bool box_types_fini(
    const ecs_world_t *world)
{
    return (ecs_world_get_flags(world) & (EcsWorldFiniRoots | EcsWorldFini)) != 0;
}

void* box_types_state(
    const ecs_world_t *world,
    ecs_entity_t component)
{
    const void *value = component && ecs_is_alive(world, component)
        ? ecs_get_id(world, component, component) : NULL;

    return value ? *(void*const*)value : NULL;
}

/** The singleton whose state an observer reads and the callback it runs */
typedef struct box_state_observer_t {
    ecs_entity_t component;     /**< The singleton */
    ecs_iter_action_t callback; /**< The callback, run with the state as it->ctx */
    bool whole;                 /**< Whether the state is freed whole, see box_state_hooks_t */
} box_state_observer_t;

/** Run the callback of a state observer with the state, when the world still has it and
 * ecs_fini does not delete the entities of a state that is freed whole.
 *
 * @param it The observer iterator, its callback_ctx the box_state_observer_t
 */
static void box_state_observer_invoke(
    ecs_iter_t *it)
{
    const box_state_observer_t *o = it->callback_ctx;
    void *state = o->whole && box_types_fini(it->world) ? NULL :
        box_types_state(it->world, o->component);
    if (state) {
        it->ctx = state;
        o->callback(it);
    }
}

ecs_entity_t box_types_state_observer(
    ecs_world_t *world,
    ecs_entity_t component,
    const ecs_observer_desc_t *desc)
{
    ecs_observer_desc_t d = *desc;
    const ecs_type_info_t *ti = ecs_get_type_info(world, component);
    box_state_observer_t *o = ecs_os_malloc_t(box_state_observer_t);
    ecs_assert(desc->callback != NULL, ECS_INVALID_PARAMETER, NULL);
    ecs_assert(ti != NULL && ti->hooks.dtor == box_state_dtor, ECS_INVALID_OPERATION,
        "install the state hooks before the state observers");
    ecs_assert(!desc->ctx && !desc->callback_ctx && !desc->run, ECS_INVALID_PARAMETER,
        "a state observer gets the state as its ctx");
    o->component = component;
    o->callback = desc->callback;
    o->whole = ((const box_state_hooks_t*)ti->hooks.lifecycle_ctx)->whole;
    d.callback = box_state_observer_invoke;
    d.callback_ctx = o;
    d.callback_ctx_free = box_hooks_ctx_free;

    return ecs_observer_init(world, &d);
}

/** Construct values as copies of the default value in the ctx of the hooks.
 *
 * @param ptr The values
 * @param count Number of values
 * @param ti Type info, its hooks ctx the default value
 */
static void box_default_ctor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    int32_t i;
    for (i = 0; i < count; i ++) {
        ecs_os_memcpy(ECS_ELEM(ptr, ti->size, i), ti->hooks.ctx, ti->size);
    }
}

/** Free the default value of a component when its type info goes away.
 *
 * @param ctx The default value
 */
static void box_default_free(
    void *ctx)
{
    ecs_os_free(ctx);
}

void box_types_default_hooks(
    ecs_world_t *world,
    ecs_entity_t component,
    const void *value)
{
    const ecs_type_info_t *ti = ecs_get_type_info(world, component);
    void *ctx;
    ecs_assert(ti != NULL, ECS_INVALID_PARAMETER, NULL);
    ecs_assert(!ti->hooks.ctx, ECS_INVALID_OPERATION,
        "a default value needs the hooks ctx of the component");
    ctx = ecs_os_memdup(value, ti->size);
    if (ti->hooks.ctor == box_owned_ctor) {
        const box_owned_hooks_t *owned = ti->hooks.lifecycle_ctx;
        int32_t i;
        for (i = 0; i < owned->count; i ++) {
            const box_owned_t *m = &owned->members[i].m;
            if (m->elem_size > 0) {
                ecs_vec_init_if(ECS_OFFSET(ctx, m->offset), m->elem_size);
            }
        }
    }

    ecs_set_hooks_id(world, component, &(ecs_type_hooks_t){
        .ctor = box_default_ctor,
        .ctx = ctx,
        .ctx_free = box_default_free
    });
}

/** Remove the status of the entities that lose the component it follows.
 *
 * @param it The observer iterator, its ctx the status
 */
static void box_status_remove(
    ecs_iter_t *it)
{
    ecs_entity_t status = *(const ecs_entity_t*)it->ctx;
    int32_t i;
    for (i = 0; i < it->count; i ++) {
        ecs_remove_id(it->stage, it->entities[i], status);
    }
}

/** Free the status of a status observer.
 *
 * @param ctx The status
 */
static void box_status_free(
    void *ctx)
{
    ecs_os_free(ctx);
}

void box_types_status(
    ecs_world_t *world,
    ecs_entity_t component,
    ecs_entity_t status)
{
    const ecs_type_info_t *ti = ecs_get_type_info(world, status);
    ecs_entity_t *ctx = ecs_os_malloc_t(ecs_entity_t);
    ecs_assert(ti != NULL, ECS_INVALID_PARAMETER, NULL);
    if (!ti->hooks.ctor) {
        ecs_set_hooks_id(world, status, &(ecs_type_hooks_t){ .ctor = flecs_default_ctor });
    }

    *ctx = status;
    ecs_add_pair(world, component, EcsWith, status);
    ecs_observer(world, {
        .query.terms = {{ .id = component }},
        .events = { EcsOnRemove },
        .callback = box_status_remove,
        .ctx = ctx,
        .ctx_free = box_status_free
    });
}
