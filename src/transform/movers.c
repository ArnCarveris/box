/**
 * @file transform/movers.c
 * @brief The mover registry: one index per mover in use, its world transform and the movers
 * that moved, shared by the spatial index and the render extract.
 *
 * A mover with a Position and without ManualTransform is moved by TransformDynamic, which
 * records it when it writes a new WorldTransform. A set WorldTransform records a ManualTransform
 * mover. A mover without either takes the pose of an ancestor, which the sync compares.
 */

#include "transform.h"

ECS_COMPONENT_DECLARE(TransformMovers);

/** A mover of the registry */
typedef struct {
    ecs_entity_t entity;    /**< The mover, 0 for the identity or a free index */
    WorldTransform pose;    /**< World transform of the mover as last recorded */
    int32_t refs;           /**< References to the index */
    int32_t next;           /**< Next free index, while free */
    int64_t fence;          /**< Packets acquired when the index was freed, while in quarantine */
    bool polled;            /**< Neither TransformDynamic nor a set records its moves */
} box_transform_mover_t;

struct box_transform_movers_t {
    ecs_vec_t entries;      /**< box_transform_mover_t by index, 0 the identity */
    ecs_map_t index_of;     /**< Mover to its index */
    ecs_vec_t moved;        /**< uint32_t, indices of the movers that moved */
    int64_t moved_base;     /**< Position of the first index of moved since the start */
    ecs_vec_t watchers;     /**< int64_t, position in moved each reader read up to */
    ecs_vec_t quarantine;   /**< uint32_t, freed indices in the order they were freed */
    int32_t free;           /**< First free index, -1 for none */
    int32_t polled;         /**< Movers with polled set */
    int64_t acquired;       /**< Packets handed out at the last fence */
    int64_t released;       /**< Packets finished at the last fence */
    bool fenced;            /**< A fence was set: freed indices go to the quarantine */
};

/** Get a mover of the registry.
 *
 * @param movers The registry
 * @param index The index
 * @return The mover
 */
static box_transform_mover_t* transformMover(
    const box_transform_movers_t *movers,
    uint32_t index)
{
    return ecs_vec_get_t(&movers->entries, box_transform_mover_t, (int32_t)index);
}

/** Free a registry.
 *
 * @param ptr The registry
 */
static void transformMoversFree(
    void *ptr)
{
    box_transform_movers_t *movers = ptr;
    ecs_vec_fini_t(NULL, &movers->entries, box_transform_mover_t);
    ecs_map_fini(&movers->index_of);
    ecs_vec_fini_t(NULL, &movers->moved, uint32_t);
    ecs_vec_fini_t(NULL, &movers->watchers, int64_t);
    ecs_vec_fini_t(NULL, &movers->quarantine, uint32_t);
    ecs_os_free(movers);
}

/** Create a registry with the identity at index 0.
 *
 * @return The registry
 */
static box_transform_movers_t* transformMoversNew(void)
{
    box_transform_movers_t *result = ecs_os_calloc_t(box_transform_movers_t);
    ecs_vec_init_t(NULL, &result->entries, box_transform_mover_t, 0);
    box_transform_mover_t *identity = ecs_vec_append_t(
        NULL, &result->entries, box_transform_mover_t);
    ecs_os_memset_t(identity, 0, box_transform_mover_t);
    glm_mat3_identity(identity->pose.basis);
    ecs_map_init(&result->index_of, NULL);
    ecs_vec_init_t(NULL, &result->moved, uint32_t, 0);
    ecs_vec_init_t(NULL, &result->watchers, int64_t, 0);
    ecs_vec_init_t(NULL, &result->quarantine, uint32_t, 0);
    result->free = -1;

    return result;
}

box_transform_movers_t* box_transform_movers(
    const ecs_world_t *world)
{
    return box_state(world, TransformMovers);
}

ecs_entity_t box_transform_mover_frame(
    const ecs_world_t *world,
    ecs_entity_t mover)
{
    ecs_entity_t result = 0;
    for (; mover && !result; mover = ecs_get_parent(world, mover)) {
        if (ecs_has(world, mover, Position) || ecs_has_id(world, mover, ManualTransform)) {
            result = mover;
        }
    }

    return result;
}

/** Compute the pose of a mover: the world transform of its frame (box_transform_mover_frame).
 *
 * @param world The world
 * @param e The mover
 * @param out Receives the pose, the identity when it has no frame
 */
static void transformMoverPose(
    const ecs_world_t *world,
    ecs_entity_t e,
    WorldTransform *out)
{
    WorldTransform buf;
    ecs_entity_t frame = box_transform_mover_frame(world, e);
    const WorldTransform *t = frame ? box_transform_world(world, frame, &buf) : NULL;

    if (t) {
        *out = *t;
    } else {
        ecs_os_memset_t(out, 0, WorldTransform);
        glm_mat3_identity(out->basis);
    }
}

/** Test whether the moves of a mover are polled: it has neither a Position, which
 * TransformDynamic moves it by, nor ManualTransform, whose sets record its moves.
 *
 * @param world The world
 * @param e The mover
 * @return Whether the sync compares its pose
 */
static bool transformMoverPolled(
    const ecs_world_t *world,
    ecs_entity_t e)
{
    return !ecs_has(world, e, Position) && !ecs_has_id(world, e, ManualTransform);
}

/** Set the polled flag of a mover, counting the polled movers.
 *
 * @param movers The registry
 * @param m The mover
 * @param polled Whether the sync compares its pose
 */
static void transformMoverSetPolled(
    box_transform_movers_t *movers,
    box_transform_mover_t *m,
    bool polled)
{
    movers->polled += (int32_t)polled - (int32_t)m->polled;
    m->polled = polled;
}

uint32_t box_transform_mover_ref(
    const ecs_world_t *world,
    box_transform_movers_t *movers,
    ecs_entity_t mover)
{
    uint32_t result = 0;
    box_transform_mover_t *m;
    if (!mover) {
        goto done;
    }

    ecs_map_val_t *v = ecs_map_get(&movers->index_of, mover);
    if (v) {
        result = (uint32_t)*v;
        transformMover(movers, result)->refs ++;
        goto done;
    }

    if (movers->free >= 0) {
        result = (uint32_t)movers->free;
        m = transformMover(movers, result);
        movers->free = m->next;
    } else {
        result = (uint32_t)ecs_vec_count(&movers->entries);
        m = ecs_vec_append_t(NULL, &movers->entries, box_transform_mover_t);
    }

    ecs_os_memset_t(m, 0, box_transform_mover_t);
    m->entity = mover;
    m->refs = 1;
    transformMoverPose(world, mover, &m->pose);
    transformMoverSetPolled(movers, m, transformMoverPolled(world, mover));
    ecs_map_insert(&movers->index_of, mover, (ecs_map_val_t)result);
done:
    return result;
}

void box_transform_mover_unref(
    box_transform_movers_t *movers,
    uint32_t index)
{
    box_transform_mover_t *m;
    if (!index || index >= (uint32_t)ecs_vec_count(&movers->entries)) {
        goto done;
    }

    m = transformMover(movers, index);
    if (!m->entity || -- m->refs > 0) {
        goto done;
    }

    ecs_map_remove(&movers->index_of, m->entity);
    transformMoverSetPolled(movers, m, false);
    m->entity = 0;
    m->refs = 0;
    if (movers->fenced) {
        m->fence = movers->acquired;
        *ecs_vec_append_t(NULL, &movers->quarantine, uint32_t) = index;
    } else {
        m->next = movers->free;
        movers->free = (int32_t)index;
    }
done:
    return;
}

uint32_t box_transform_mover_find(
    const box_transform_movers_t *movers,
    ecs_entity_t mover)
{
    ecs_map_val_t *v = mover ? ecs_map_get(&movers->index_of, mover) : NULL;

    return v ? (uint32_t)*v : 0;
}

ecs_entity_t box_transform_mover_entity(
    const box_transform_movers_t *movers,
    uint32_t index)
{
    return index < (uint32_t)ecs_vec_count(&movers->entries)
        ? transformMover(movers, index)->entity : 0;
}

const WorldTransform* box_transform_mover_pose(
    const box_transform_movers_t *movers,
    uint32_t index)
{
    return &transformMover(movers, index)->pose;
}

uint32_t box_transform_movers_count(
    const box_transform_movers_t *movers)
{
    return (uint32_t)ecs_vec_count(&movers->entries);
}

int32_t box_transform_movers_watch(
    box_transform_movers_t *movers)
{
    int32_t result = ecs_vec_count(&movers->watchers);
    *ecs_vec_append_t(NULL, &movers->watchers, int64_t) =
        movers->moved_base + ecs_vec_count(&movers->moved);

    return result;
}

const uint32_t* box_transform_movers_moved(
    box_transform_movers_t *movers,
    int32_t watcher,
    int32_t *count)
{
    int64_t *cursor = ecs_vec_get_t(&movers->watchers, int64_t, watcher);
    int32_t from = (int32_t)(*cursor - movers->moved_base);
    uint32_t *moved = ecs_vec_first(&movers->moved);
    *count = ecs_vec_count(&movers->moved) - from;
    *cursor = movers->moved_base + ecs_vec_count(&movers->moved);

    return moved ? moved + from : NULL;
}

void box_transform_movers_fence(
    box_transform_movers_t *movers,
    int64_t acquired,
    int64_t released)
{
    int32_t i, count = ecs_vec_count(&movers->quarantine);
    uint32_t *quarantine = ecs_vec_first(&movers->quarantine);
    movers->fenced = true;
    movers->acquired = acquired;
    movers->released = released;
    for (i = 0; i < count; i ++) {
        box_transform_mover_t *m = transformMover(movers, quarantine[i]);
        if (m->fence > released) {
            break;
        }

        m->next = movers->free;
        movers->free = (int32_t)quarantine[i];
    }

    if (i) {
        ecs_os_memmove_n(quarantine, quarantine + i, uint32_t, count - i);
        ecs_vec_set_count_t(NULL, &movers->quarantine, uint32_t, count - i);
    }
}

/** Record a mover that moved, with its new pose.
 *
 * @param movers The registry
 * @param index The index of the mover
 * @param pose The pose
 */
static void transformMoverMoved(
    box_transform_movers_t *movers,
    uint32_t index,
    const WorldTransform *pose)
{
    transformMover(movers, index)->pose = *pose;
    *ecs_vec_append_t(NULL, &movers->moved, uint32_t) = index;
}

void transformMoversWritten(
    box_transform_movers_t *movers,
    ecs_entity_t e,
    const WorldTransform *pose)
{
    uint32_t index = movers && ecs_map_count(&movers->index_of)
        ? box_transform_mover_find(movers, e) : 0;
    if (index) {
        transformMoverMoved(movers, index, pose);
    }
}

/** Record the ManualTransform movers whose WorldTransform was set.
 *
 * @param it The iterator of the observer, its ctx the registry
 */
static void TransformMovers_OnManual(
    ecs_iter_t *it)
{
    const WorldTransform *t = ecs_field(it, WorldTransform, 0);
    int32_t i;
    for (i = 0; i < it->count; i ++) {
        transformMoversWritten(it->ctx, it->entities[i], &t[i]);
    }
}

/** Poll the moves of movers that lost or gained the Position or ManualTransform their moves
 * are recorded by.
 *
 * @param it The iterator of the observer, its ctx the registry
 */
static void TransformMovers_OnSource(
    ecs_iter_t *it)
{
    box_transform_movers_t *movers = it->ctx;
    int32_t i;
    for (i = 0; ecs_map_count(&movers->index_of) && i < it->count; i ++) {
        uint32_t index = box_transform_mover_find(movers, it->entities[i]);
        if (index) {
            transformMoverSetPolled(movers, transformMover(movers, index), true);
        }
    }
}

/** Compare the poses of the polled movers and trim the moved list to what a reader has yet to
 * read.
 *
 * @param it The iterator of the system
 */
static void TransformMoversSync(
    ecs_iter_t *it)
{
    box_transform_movers_t *movers = box_transform_movers(it->world);
    int32_t i, count = ecs_vec_count(&movers->entries);
    for (i = 1; movers->polled && i < count; i ++) {
        box_transform_mover_t *m = transformMover(movers, (uint32_t)i);
        WorldTransform pose;
        if (!m->polled || !ecs_is_alive(it->world, m->entity)) {
            continue;
        }

        transformMoverSetPolled(movers, m, transformMoverPolled(it->world, m->entity));
        transformMoverPose(it->world, m->entity, &pose);
        if (!box_transform_equal(&pose, &m->pose)) {
            transformMoverMoved(movers, (uint32_t)i, &pose);
        }
    }

    int64_t end = movers->moved_base + ecs_vec_count(&movers->moved);
    int64_t read = end;
    for (i = 0; i < ecs_vec_count(&movers->watchers); i ++) {
        int64_t cursor = *ecs_vec_get_t(&movers->watchers, int64_t, i);
        read = cursor < read ? cursor : read;
    }

    int32_t drop = (int32_t)(read - movers->moved_base);
    if (drop) {
        uint32_t *moved = ecs_vec_first(&movers->moved);
        ecs_os_memmove_n(moved, moved + drop, uint32_t, ecs_vec_count(&movers->moved) - drop);
        ecs_vec_set_count_t(NULL, &movers->moved, uint32_t,
            ecs_vec_count(&movers->moved) - drop);
        movers->moved_base = read;
    }
}

void TransformMoversImport(
    ecs_world_t *world)
{
    ecs_set_name_prefix(world, "Transform");
    ECS_COMPONENT_DEFINE(world, TransformMovers);
    ecs_set_name_prefix(world, NULL);
    box_state_hooks(world, TransformMovers, transformMoversFree);
    ecs_singleton_set(world, TransformMovers, { .movers = transformMoversNew() });

    ecs_entity_t scope = transformScopePush(world, "movers");
    box_state_observer(world, TransformMovers, {
        .entity = ecs_entity(world, { .name = "OnManual" }),
        .query.terms = {
            { .id = ecs_id(WorldTransform) },
            { .id = ManualTransform, .inout = EcsInOutNone },
            { .id = DynamicTransform, .inout = EcsInOutNone }
        },
        .events = { EcsOnSet },
        .callback = TransformMovers_OnManual
    });
    box_state_observer(world, TransformMovers, {
        .entity = ecs_entity(world, { .name = "OnSource" }),
        .query.terms = {
            { .id = ecs_id(Position) },
            { .id = DynamicTransform, .inout = EcsInOutNone }
        },
        .events = { EcsOnRemove },
        .callback = TransformMovers_OnSource
    });
    box_state_observer(world, TransformMovers, {
        .entity = ecs_entity(world, { .name = "OnManualRemove" }),
        .query.terms = {
            { .id = ManualTransform },
            { .id = DynamicTransform, .inout = EcsInOutNone }
        },
        .events = { EcsOnRemove },
        .callback = TransformMovers_OnSource
    });
    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "Sync" }),
        .phase = EcsPreStore,
        .run = TransformMoversSync
    });
    ecs_set_scope(world, scope);
}
