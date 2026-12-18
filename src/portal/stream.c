/**
 * @file portal/stream.c
 * @brief Loads and unloads the content of spaces with a SpaceSource: instances of the children
 * of a prefab, a budget of entities a frame, their assets on box.jobs (see docs/portal.md).
 *
 * A prefab, not a script file, is the source: a scene is evaluated in one call that cannot be
 * resumed. Statuses change with an OnSet, after the spaces were iterated, as PortalSensor.near.
 */

#include "portal.h"
#include "../jobs/jobs.h"

/** Seconds a space is unseen and without actors before it unloads, when unload_after is 0 */
#define BOX_PORTAL_STREAM_UNLOAD_AFTER (10.0f)

/** Entities created per frame, when budget is 0 */
#define BOX_PORTAL_STREAM_BUDGET (64)

/** Frames a space waits after its last instance before its jobs count, as a load is submitted
 * the frame after the entity that asks for it appeared */
#define BOX_PORTAL_STREAM_SETTLE (2)

/** Private state of the stream of a space */
typedef struct SpaceStream {
    ecs_entity_t content;   /**< Entity the instances are created under, 0 while unloaded */
    int32_t next;           /**< Child of the prefab to instantiate next */
    int32_t created;        /**< Entities created, counted on the prefab */
    int32_t total;          /**< Entities of the prefab under its root */
    int32_t assets;         /**< Most jobs for the content seen in flight at once */
    int32_t settle;         /**< Frames waited since the last instance */
    float unseen;           /**< Seconds unseen and without actors */
} SpaceStream;

static ECS_COMPONENT_DECLARE(SpaceStream);

/** What the stream system keeps between frames */
typedef struct box_portal_streams_t {
    ecs_query_t *actors;    /**< Entities with PortalActor */
    ecs_vec_t spaces;       /**< ecs_entity_t, streamed spaces of the frame */
    ecs_vec_t occupied;     /**< ecs_entity_t, spaces that hold an actor this frame */
    bool streamed;          /**< A space was streamed last frame */
} box_portal_streams_t;

/** Count the entities under an entity.
 *
 * @param world The world
 * @param e The entity
 * @return Its descendants
 */
static int32_t box_portal_stream_count(
    ecs_world_t *world,
    ecs_entity_t e)
{
    int32_t result = 0;
    ecs_iter_t it = ecs_children(world, e);

    while (ecs_children_next(&it)) {
        int32_t i;

        for (i = 0; i < it.count; i ++) {
            result += 1 + box_portal_stream_count(world, it.entities[i]);
        }
    }

    return result;
}

/** Get a child of an entity by its place among the children.
 *
 * @param world The world
 * @param e The entity
 * @param n The place, from 0
 * @return The child, 0 when it has n or fewer children
 */
static ecs_entity_t box_portal_stream_child(
    ecs_world_t *world,
    ecs_entity_t e,
    int32_t n)
{
    ecs_entity_t result = 0;
    int32_t at = 0;
    ecs_iter_t it = ecs_children(world, e);

    while (ecs_children_next(&it)) {
        int32_t i;

        for (i = 0; i < it.count; i ++, at ++) {
            result = at == n ? it.entities[i] : result;
        }
    }

    return result;
}

/** Set the status of an entity when it changed.
 *
 * @param world The world
 * @param e The entity
 * @param state The state
 * @param progress The progress
 */
static void box_portal_stream_status(
    ecs_world_t *world,
    ecs_entity_t e,
    SpaceState state,
    float progress)
{
    const SpaceStatus *status = ecs_get(world, e, SpaceStatus);

    if (!status || status->state != state || status->progress != progress) {
        ecs_set(world, e, SpaceStatus, { .state = state, .progress = progress });
    }
}

/** Start loading a space: create its content entity, or fail when it names no prefab.
 *
 * @param world The world
 * @param space The space
 * @param source Its source
 * @param s Its stream
 */
static void box_portal_stream_load(
    ecs_world_t *world,
    ecs_entity_t space,
    const SpaceSource *source,
    SpaceStream *s)
{
    ecs_entity_t prefab = source->prefab;

    if (!prefab || !ecs_is_alive(world, prefab)) {
        box_portal_stream_status(world, space, SpaceStateFailed, 0);
    } else {
        s->content = ecs_new_w_pair(world, EcsChildOf, space);
        ecs_set_name(world, s->content, "content");
        s->next = 0;
        s->created = 0;
        s->total = box_portal_stream_count(world, prefab);
        s->assets = 0;
        s->settle = 0;
        box_portal_stream_status(world, space, SpaceStateLoading, 0);
    }
}

/** Create the next instances of the content of a loading space within its budget, and make it
 * Loaded once they are all there and their assets loaded. Progress stays below 1 until then.
 *
 * shortcut: a top-level child of the prefab is created whole, so one with more entities than the
 * budget takes a frame of its own; split such a child to keep frames even
 *
 * @param world The world
 * @param space The space
 * @param source Its source
 * @param s Its stream
 */
static void box_portal_stream_instantiate(
    ecs_world_t *world,
    ecs_entity_t space,
    const SpaceSource *source,
    SpaceStream *s)
{
    int32_t budget = source->budget > 0 ? source->budget : BOX_PORTAL_STREAM_BUDGET;
    int32_t made = 0, working;
    ecs_entity_t child = box_portal_stream_child(world, source->prefab, s->next);
    float progress;

    while (child) {
        int32_t count = 1 + box_portal_stream_count(world, child);

        if (made && made + count > budget) {
            break;
        }

        ecs_entity_t e = ecs_new_w_pair(world, EcsChildOf, s->content);
        const char *name = ecs_get_name(world, child);

        if (name) {
            ecs_set_name(world, e, name);
        }

        ecs_add_pair(world, e, EcsIsA, child);
        made += count;
        s->created += count;
        s->next ++;
        child = box_portal_stream_child(world, source->prefab, s->next);
    }

    if (!child) {
        s->settle ++;
    }

    working = box_jobs_under(world, s->content);
    s->assets = working > s->assets ? working : s->assets;
    progress = (float)(s->created + s->assets - working) /
        (float)(s->total + s->assets > 0 ? s->total + s->assets : 1);
    progress = glm_clamp(progress, ecs_get(world, space, SpaceStatus)->progress, 0.99f);

    if (!child && s->settle > BOX_PORTAL_STREAM_SETTLE && !working) {
        box_portal_stream_status(world, space, SpaceStateLoaded, 1.0f);
    } else {
        box_portal_stream_status(world, space, SpaceStateLoading, progress);
    }
}

/** Check whether a space is wanted: a view saw it or a portal into it, or the sensor of one of
 * its portals is near.
 *
 * @param world The world
 * @param index The index
 * @param space The space
 * @return Whether it is
 */
static bool box_portal_stream_wanted(
    ecs_world_t *world,
    const box_portal_index_t *index,
    ecs_entity_t space)
{
    int32_t at = box_space_index_of(index->space, space), k;
    const box_space_t *a = at > 0
        ? ecs_vec_get_t(&index->space->spaces, box_space_t, at)
        : NULL;
    box_portal_links_t links = box_portal_space_links(index, at);
    bool result = ecs_map_get(&index->seen, space) != NULL;

    for (k = 0; a && k < links.count && !result; k ++) {
        int32_t portal = *ecs_vec_get_t(&index->links, int32_t, links.first + k);
        ecs_entity_t e = ecs_vec_get_t(&index->portals, box_portal_portal_t, portal)->entity;
        const PortalSensor *sensor = ecs_get(world, e, PortalSensor);

        result = sensor && sensor->near;
    }

    int32_t count = ecs_vec_count(&index->portals);
    for (k = 0; a && k < count && !result; k ++) {
        const box_portal_portal_t *p = ecs_vec_get_t(&index->portals, box_portal_portal_t, k);
        const PortalSensor *sensor = p->link >= 0 && p->back == at
            ? ecs_get(world, p->entity, PortalSensor)
            : NULL;

        result = sensor && sensor->near;
    }

    return result;
}

/** Check whether an actor is in a space this frame.
 *
 * @param streams The stream system
 * @param space The space
 * @return Whether one is
 */
static bool box_portal_stream_occupied(
    const box_portal_streams_t *streams,
    ecs_entity_t space)
{
    const ecs_entity_t *occupied = ecs_vec_first_t(&streams->occupied, ecs_entity_t);
    int32_t i, count = ecs_vec_count(&streams->occupied);
    bool result = false;

    for (i = 0; i < count && !result; i ++) {
        result = occupied[i] == space;
    }

    return result;
}

/** Move the stream of a space a frame on: load, unload or create more of its content. It works
 * on copies of SpaceSource and SpaceStream, as creating the content moves what ecs_get points at.
 *
 * @param world The world
 * @param streams The stream system
 * @param index The index
 * @param space The space
 * @param dt Seconds since the last frame
 */
static void box_portal_stream_step(
    ecs_world_t *world,
    const box_portal_streams_t *streams,
    const box_portal_index_t *index,
    ecs_entity_t space,
    float dt)
{
    const SpaceStream *stream = ecs_get(world, space, SpaceStream);
    SpaceSource source_value = *ecs_get(world, space, SpaceSource);
    SpaceStream stream_value = stream ? *stream : (SpaceStream){0};
    const SpaceSource *source = &source_value;
    SpaceStream *s = &stream_value;
    SpaceState state = ecs_get(world, space, SpaceStatus)->state;
    bool occupied = box_portal_stream_occupied(streams, space);
    bool wanted = source->request == SpaceRequestLoad || (source->request == SpaceRequestAuto &&
        (occupied || box_portal_stream_wanted(world, index, space)));
    bool kept = wanted || occupied;
    float after = source->unload_after != 0
        ? source->unload_after
        : BOX_PORTAL_STREAM_UNLOAD_AFTER;

    s->unseen = kept ? 0 : s->unseen + dt;

    if (state == SpaceStateUnloading) {
        if (s->content && ecs_is_alive(world, s->content)) {
            ecs_delete(world, s->content);
        }

        s->content = 0;
        box_portal_stream_status(world, space, SpaceStateUnloaded, 0);
    } else if (s->content && (source->request == SpaceRequestUnload ||
        (source->request == SpaceRequestAuto && after >= 0 && s->unseen >= after)))
    {
        box_portal_stream_status(world, space, SpaceStateUnloading,
            ecs_get(world, space, SpaceStatus)->progress);
    } else if (state == SpaceStateUnloaded && wanted) {
        box_portal_stream_load(world, space, source, s);
    } else if (state == SpaceStateLoading) {
        box_portal_stream_instantiate(world, space, source, s);
    }

    ecs_set_ptr(world, space, SpaceStream, s);
}

/** Get how loaded a side of a portal is.
 *
 * @param world The world
 * @param index The index
 * @param space Index of the space of the side
 * @param out Receives its status, Loaded for the outdoors
 */
static void box_portal_stream_side(
    ecs_world_t *world,
    const box_portal_index_t *index,
    int32_t space,
    SpaceStatus *out)
{
    ecs_entity_t e = ecs_vec_get_t(&index->space->spaces, box_space_t, space)->entity;
    const SpaceStatus *status = e ? ecs_get(world, e, SpaceStatus) : NULL;

    out->state = status ? status->state : SpaceStateLoaded;
    out->progress = status ? status->progress : 1.0f;
}

/** Give every portal of the index the status of its least loaded side.
 *
 * @param world The world
 * @param index The index
 */
static void box_portal_stream_portals(
    ecs_world_t *world,
    const box_portal_index_t *index)
{
    int32_t i, count = ecs_vec_count(&index->portals);

    for (i = 0; i < count; i ++) {
        const box_portal_portal_t *p = ecs_vec_get_t(&index->portals, box_portal_portal_t, i);
        SpaceStatus front, back;
        const SpaceStatus *least = &front;

        box_portal_stream_side(world, index, p->front, &front);
        box_portal_stream_side(world, index, p->back, &back);

        if (front.state == SpaceStateLoaded ||
            (back.state != SpaceStateLoaded && back.progress < front.progress))
        {
            least = &back;
        }

        box_portal_stream_status(world, p->entity, least->state, least->progress);
    }
}

/** Note the spaces an actor occupies: the one it is in, and the one that holds its position.
 * They differ while it stands past a shut portal into a space that is not Loaded, which it
 * enters only once that space loaded (box_space_index_kept).
 *
 * shortcut: where spaces share a position the lowest slot is noted, which may load a space the
 * actor is not in; look up by its walk instead if streamed spaces ever overlap others
 *
 * @param world The world
 * @param index The index
 * @param streams The stream system
 * @param e The actor
 */
static void box_portal_stream_actor(
    ecs_world_t *world,
    const box_portal_index_t *index,
    box_portal_streams_t *streams,
    ecs_entity_t e)
{
    WorldTransform buf;
    const WorldTransform *t = box_transform_world(world, e, &buf);

    *ecs_vec_append_t(NULL, &streams->occupied, ecs_entity_t) =
        ecs_get_target(world, e, InSpace, 0);

    if (t) {
        vec3 p = { (float)t->position[0], (float)t->position[1], (float)t->position[2] };
        int32_t at = box_space_index_at(index->space,
            ecs_get_target_for(world, e, EcsChildOf, Scene), p);

        *ecs_vec_append_t(NULL, &streams->occupied, ecs_entity_t) =
            ecs_vec_get_t(&index->space->spaces, box_space_t, at)->entity;
    }
}

/** Stream the spaces with a SpaceSource and the status of their portals.
 *
 * @param it The system iterator
 */
static void BoxPortalStreams(
    ecs_iter_t *it)
{
    box_portal_streams_t *streams = it->ctx;
    ecs_world_t *world = it->world;
    const box_portal_index_t *index;
    int32_t i, count;

    ecs_vec_clear(&streams->spaces);
    ecs_vec_clear(&streams->occupied);

    while (ecs_query_next(it)) {
        for (i = 0; i < it->count; i ++) {
            *ecs_vec_append_t(NULL, &streams->spaces, ecs_entity_t) = it->entities[i];
        }
    }

    count = ecs_vec_count(&streams->spaces);
    index = count || streams->streamed ? box_portal_index(world) : NULL;

    if (index) {
        ecs_iter_t actors = ecs_query_iter(world, streams->actors);

        while (ecs_query_next(&actors)) {
            for (i = 0; i < actors.count; i ++) {
                box_portal_stream_actor(world, index, streams, actors.entities[i]);
            }
        }

        for (i = 0; i < count; i ++) {
            ecs_entity_t space = *ecs_vec_get_t(&streams->spaces, ecs_entity_t, i);
            box_portal_stream_step(world, streams, index, space, it->delta_time);
        }

        index = box_portal_index(world);
        box_portal_stream_portals(world, index);
        ecs_map_clear(&ECS_CONST_CAST(box_portal_index_t*, index)->seen);
    }

    streams->streamed = count > 0;
}

/** Start a space that gets a SpaceSource unloaded, before a door or the index reads it.
 *
 * shortcut: a space that loses its SpaceSource keeps its content and status; reset them here on
 * EcsOnRemove (minding the deletion of the space) if scripts ever remove a source
 *
 * @param it The observer iterator
 */
static void BoxPortalStreamSource(
    ecs_iter_t *it)
{
    int32_t i;

    for (i = 0; i < it->count; i ++) {
        ecs_set(it->world, it->entities[i], SpaceStatus, {
            .state = SpaceStateUnloaded, .progress = 0
        });
    }
}

/** Free the stream system.
 *
 * @param ctx The box_portal_streams_t
 */
static void box_portal_streams_free(
    void *ctx)
{
    box_portal_streams_t *streams = ctx;
    ecs_vec_fini_t(NULL, &streams->spaces, ecs_entity_t);
    ecs_vec_fini_t(NULL, &streams->occupied, ecs_entity_t);
    ecs_os_free(streams);
}

void box_portal_streams_import(
    ecs_world_t *world)
{
    box_portal_streams_t *streams = ecs_os_calloc_t(box_portal_streams_t);

    ECS_COMPONENT_DEFINE(world, SpaceStream);
    ecs_set_hooks(world, SpaceStream, { .ctor = flecs_default_ctor });
    ecs_vec_init_t(NULL, &streams->spaces, ecs_entity_t, 0);
    ecs_vec_init_t(NULL, &streams->occupied, ecs_entity_t, 0);

    streams->actors = ecs_query(world, {
        .entity = ecs_entity(world, { .name = "StreamActors" }),
        .terms = {{ .id = PortalActor }}
    });

    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "StreamSource" }),
        .query.terms = {{ .id = ecs_id(SpaceSource) }},
        .events = { EcsOnAdd },
        .callback = BoxPortalStreamSource
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "Streams" }),
        .phase = EcsPreUpdate,
        .query.terms = {
            { .id = ecs_id(SpaceSource), .inout = EcsIn }
        },
        .run = BoxPortalStreams,
        .immediate = true,
        .ctx = streams,
        .ctx_free = box_portal_streams_free
    });
}
