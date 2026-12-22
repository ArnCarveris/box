/**
 * @file portal/stream.c
 * @brief Sectors as a user of box.streaming: wants the sectors that views, sensors and actors need,
 * and gives each portal the status of its least loaded side (docs/portal.md).
 */

#include "portal.h"

/** What the sector streaming hooks keep between frames */
typedef struct box_portal_streams_t {
    ecs_query_t *actors;    /**< Entities with PortalActor */
    ecs_query_t *sectors;   /**< Sectors with a StreamingSource */
    ecs_vec_t occupied;     /**< ecs_entity_t, sectors that hold an actor this frame */
    const box_portal_index_t *index; /**< The index this frame, NULL when nothing streams */
    bool streamed;          /**< A sector was streamed last frame */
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
    StreamingState state,
    float progress)
{
    const StreamingStatus *status = ecs_get(world, e, StreamingStatus);

    if (!status || status->state != state || status->progress != progress) {
        ecs_set(world, e, StreamingStatus, { .state = state, .progress = progress });
    }
}

/** Check whether a sector is wanted: a view saw it or a portal into it, or the sensor of one of
 * its portals is near.
 *
 * @param world The world
 * @param index The index
 * @param sector The sector
 * @return Whether it is
 */
static bool box_portal_stream_wanted(
    ecs_world_t *world,
    const box_portal_index_t *index,
    ecs_entity_t sector)
{
    int32_t at = box_sector_index_of(index->sector, sector), k;
    const box_sector_t *a = at > 0
        ? ecs_vec_get_t(&index->sector->sectors, box_sector_t, at)
        : NULL;
    box_portal_links_t links = box_portal_sector_links(index, at);
    bool result = ecs_map_get(&index->seen, sector) != NULL;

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

/** Check whether an actor is in a sector this frame.
 *
 * @param streams The stream system
 * @param sector The sector
 * @return Whether one is
 */
static bool box_portal_stream_occupied(
    const box_portal_streams_t *streams,
    ecs_entity_t sector)
{
    const ecs_entity_t *occupied = ecs_vec_first_t(&streams->occupied, ecs_entity_t);
    int32_t i, count = ecs_vec_count(&streams->occupied);
    bool result = false;

    for (i = 0; i < count && !result; i ++) {
        result = occupied[i] == sector;
    }

    return result;
}

/** Get how loaded a side of a portal is.
 *
 * @param world The world
 * @param index The index
 * @param sector Index of the sector of the side
 * @param out Receives its status, Loaded for the outdoors
 */
static void box_portal_stream_side(
    ecs_world_t *world,
    const box_portal_index_t *index,
    int32_t sector,
    StreamingStatus *out)
{
    ecs_entity_t e = ecs_vec_get_t(&index->sector->sectors, box_sector_t, sector)->entity;
    const StreamingStatus *status = e ? ecs_get(world, e, StreamingStatus) : NULL;

    out->state = status ? status->state : StreamingStateLoaded;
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
        StreamingStatus front, back;
        const StreamingStatus *least = &front;

        box_portal_stream_side(world, index, p->front, &front);
        box_portal_stream_side(world, index, p->back, &back);

        if (front.state == StreamingStateLoaded ||
            (back.state != StreamingStateLoaded && back.progress < front.progress))
        {
            least = &back;
        }

        box_portal_stream_status(world, p->entity, least->state, least->progress);
    }
}

/** Note the sectors an actor occupies: the one it is in, and the one that holds its position.
 * They differ while it stands past a shut portal into a sector that is not Loaded, which it
 * enters only once that sector loaded (box_sector_index_kept).
 *
 * An actor in an apart sector (Sector.apart) occupies only that sector: it is not where it stands.
 *
 * shortcut: where sectors share a position the lowest slot is noted, which may load a sector the
 * actor is not in; look up by its walk instead if streamed sectors ever overlap others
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
    ecs_entity_t sector = ecs_get_target(world, e, InSector, 0);
    int32_t in = box_sector_index_of(index->sector, sector);

    *ecs_vec_append_t(NULL, &streams->occupied, ecs_entity_t) = sector;

    if (in > 0 && ecs_vec_get_t(&index->sector->sectors, box_sector_t, in)->apart) {
        t = NULL;
    }

    if (t) {
        vec3 p = { (float)t->position[0], (float)t->position[1], (float)t->position[2] };
        int32_t at = box_sector_index_at(index->sector, box_view_scene_of(world, e), p);

        *ecs_vec_append_t(NULL, &streams->occupied, ecs_entity_t) =
            ecs_vec_get_t(&index->sector->sectors, box_sector_t, at)->entity;
    }
}

/** Want the streamed sectors that a view saw, a sensor of one of their portals is near or an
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
    ecs_iter_t it = ecs_query_iter(world, streams->sectors);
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

        it = ecs_query_iter(world, streams->sectors);
    }

    while (any && ecs_query_next(&it)) {
        for (i = 0; i < it.count; i ++) {
            ecs_entity_t sector = it.entities[i];

            if (box_portal_stream_occupied(streams, sector) ||
                box_portal_stream_wanted(world, streams->index, sector))
            {
                box_streaming_want(world, sector);
            }
        }
    }
}

/** Give every portal the status of its least loaded side once box.streaming moved the sectors
 * on, and forget the sectors the views saw.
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

/** Free the sector streaming hooks.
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


    streams->actors = ecs_query(world, {
        .entity = ecs_entity(world, { .name = "StreamActors" }),
        .terms = {{ .id = PortalActor }}
    });

    streams->sectors = ecs_query(world, {
        .entity = ecs_entity(world, { .name = "StreamSectors" }),
        .terms = {
            { .id = ecs_id(StreamingSource), .inout = EcsIn },
            { .id = ecs_id(Sector), .inout = EcsInOutNone }
        }
    });

    box_streaming_hook(world, box_portal_streams_before, box_portal_streams_after, streams);

    ecs_atfini(world, box_portal_streams_free, streams);
}
