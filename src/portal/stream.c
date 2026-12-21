/**
 * @file portal/stream.c
 * @brief Spaces as a user of box.streaming: keeps a space's StreamingSource in step with its
 * SpaceSource and its SpaceStatus with its StreamingStatus, wants the spaces that views, sensors
 * and actors need, and gives each portal the status of its least loaded side (docs/portal.md).
 */

#include "portal.h"

/** What the space streaming hooks keep between frames */
typedef struct box_portal_streams_t {
    ecs_query_t *actors;    /**< Entities with PortalActor */
    ecs_query_t *spaces;    /**< Entities with SpaceSource */
    ecs_vec_t occupied;     /**< ecs_entity_t, spaces that hold an actor this frame */
    const box_portal_index_t *index; /**< The index this frame, NULL when nothing streams */
    bool streamed;          /**< A space was streamed last frame */
} box_portal_streams_t;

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
 * An actor in an apart space (VisSpace.apart) occupies only that space: it is not where it stands.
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
    ecs_entity_t space = ecs_get_target(world, e, InSpace, 0);
    int32_t in = box_space_index_of(index->space, space);

    *ecs_vec_append_t(NULL, &streams->occupied, ecs_entity_t) = space;

    if (in > 0 && ecs_vec_get_t(&index->space->spaces, box_space_t, in)->apart) {
        t = NULL;
    }

    if (t) {
        vec3 p = { (float)t->position[0], (float)t->position[1], (float)t->position[2] };
        int32_t at = box_space_index_at(index->space,
            ecs_get_target_for(world, e, EcsChildOf, Scene), p);

        *ecs_vec_append_t(NULL, &streams->occupied, ecs_entity_t) =
            ecs_vec_get_t(&index->space->spaces, box_space_t, at)->entity;
    }
}

/** Want the streamed spaces that a view saw, a sensor of one of their portals is near or an
 * actor is in, before box.streaming moves them on.
 *
 * @param world The world
 * @param ctx The box_portal_streams_t
 */
static void box_portal_streams_before(
    ecs_world_t *world,
    void *ctx)
{
    box_portal_streams_t *streams = ctx;
    ecs_iter_t it = ecs_query_iter(world, streams->spaces);
    bool any = ecs_iter_is_true(&it);
    int32_t i;

    streams->index = any || streams->streamed ? box_portal_index(world) : NULL;
    streams->streamed = any;
    ecs_vec_clear(&streams->occupied);

    if (any) {
        ecs_iter_t actors = ecs_query_iter(world, streams->actors);

        while (ecs_query_next(&actors)) {
            for (i = 0; i < actors.count; i ++) {
                box_portal_stream_actor(world, streams->index, streams, actors.entities[i]);
            }
        }

        it = ecs_query_iter(world, streams->spaces);
    }

    while (any && ecs_query_next(&it)) {
        for (i = 0; i < it.count; i ++) {
            ecs_entity_t space = it.entities[i];

            if (box_portal_stream_occupied(streams, space) ||
                box_portal_stream_wanted(world, streams->index, space))
            {
                box_streaming_want(world, space);
            }
        }
    }
}

/** Give every portal the status of its least loaded side once box.streaming moved the spaces
 * on, and forget the spaces the views saw.
 *
 * @param world The world
 * @param ctx The box_portal_streams_t
 */
static void box_portal_streams_after(
    ecs_world_t *world,
    void *ctx)
{
    box_portal_streams_t *streams = ctx;

    if (streams->index) {
        const box_portal_index_t *index = box_portal_index(world);

        box_portal_stream_portals(world, index);
        ecs_map_clear(&ECS_CONST_CAST(box_portal_index_t*, index)->seen);
        streams->index = NULL;
    }
}

/** Start a space that gets a SpaceSource unloaded, before a door or the index reads it.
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

/** Keep the StreamingSource of a space in step with its SpaceSource.
 *
 * @param it The observer iterator
 */
static void BoxPortalStreamSourceSet(
    ecs_iter_t *it)
{
    const SpaceSource *sources = ecs_field(it, SpaceSource, 0);
    int32_t i;

    for (i = 0; i < it->count; i ++) {
        ecs_set(it->world, it->entities[i], StreamingSource, {
            .prefab = sources[i].prefab,
            .file = sources[i].file,
            .unload_after = sources[i].unload_after,
            .budget = sources[i].budget,
            .request = (StreamingRequest)sources[i].request
        });
    }
}

/** Keep the SpaceStatus of a streamed space in step with its StreamingStatus.
 *
 * @param it The observer iterator
 */
static void BoxPortalStreamStatus(
    ecs_iter_t *it)
{
    const StreamingStatus *statuses = ecs_field(it, StreamingStatus, 0);
    int32_t i;

    for (i = 0; i < it->count; i ++) {
        box_portal_stream_status(it->world, it->entities[i],
            (SpaceState)statuses[i].state, statuses[i].progress);
    }
}

/** Free the space streaming hooks.
 *
 * @param world The world
 * @param ctx The box_portal_streams_t
 */
static void box_portal_streams_free(
    ecs_world_t *world,
    void *ctx)
{
    box_portal_streams_t *streams = ctx;
    (void)world;
    ecs_vec_fini_t(NULL, &streams->occupied, ecs_entity_t);
    ecs_os_free(streams);
}

void box_portal_streams_import(
    ecs_world_t *world)
{
    box_portal_streams_t *streams = ecs_os_calloc_t(box_portal_streams_t);

    ecs_vec_init_t(NULL, &streams->occupied, ecs_entity_t, 0);

    ecs_add_pair(world, ecs_id(SpaceSource), EcsWith, ecs_id(StreamingSource));

    streams->actors = ecs_query(world, {
        .entity = ecs_entity(world, { .name = "StreamActors" }),
        .terms = {{ .id = PortalActor }}
    });

    streams->spaces = ecs_query(world, {
        .entity = ecs_entity(world, { .name = "StreamSpaces" }),
        .terms = {{ .id = ecs_id(SpaceSource), .inout = EcsIn }}
    });

    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "StreamSource" }),
        .query.terms = {{ .id = ecs_id(SpaceSource) }},
        .events = { EcsOnAdd },
        .callback = BoxPortalStreamSource
    });

    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "StreamSourceSet" }),
        .query.terms = {{ .id = ecs_id(SpaceSource), .inout = EcsIn }},
        .events = { EcsOnSet },
        .callback = BoxPortalStreamSourceSet
    });

    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "StreamStatus" }),
        .query.terms = {
            { .id = ecs_id(StreamingStatus), .inout = EcsIn },
            { .id = ecs_id(SpaceSource), .inout = EcsInOutFilter }
        },
        .events = { EcsOnSet },
        .callback = BoxPortalStreamStatus
    });

    box_streaming_hook(world, box_portal_streams_before, box_portal_streams_after, streams);

    ecs_atfini(world, box_portal_streams_free, streams);
}
