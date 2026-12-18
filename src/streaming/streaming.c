/**
 * @file streaming/streaming.c
 * @brief Loads and unloads the content of entities with a StreamingSource: instances of the
 * children of a prefab, a budget of entities a frame, their assets on box.jobs
 * (docs/streaming.md).
 *
 * A prefab, not a script file, is the source: a scene is evaluated in one call that cannot be
 * resumed. Statuses change with an OnSet, after the sources were iterated.
 */

#define BOX_STREAMING_IMPL
#include <box.h>
#include "../jobs/jobs.h"

/** Seconds content is unwanted before it unloads, when unload_after is 0 */
#define BOX_STREAMING_UNLOAD_AFTER (10.0f)

/** Entities created per frame, when budget is 0 */
#define BOX_STREAMING_BUDGET (64)

/** Frames a stream waits after its last instance before its jobs count, as a load is submitted
 * the frame after the entity that asks for it appeared */
#define BOX_STREAMING_SETTLE (2)

/** Private state of the stream of an entity */
typedef struct StreamingStream {
    ecs_entity_t content;   /**< Entity the instances are created under, 0 while unloaded */
    int32_t next;           /**< Child of the prefab to instantiate next */
    int32_t created;        /**< Entities created, counted on the prefab */
    int32_t total;          /**< Entities of the prefab under its root */
    int32_t assets;         /**< Most jobs for the content seen in flight at once */
    int32_t settle;         /**< Frames waited since the last instance */
    float unseen;           /**< Seconds unwanted */
} StreamingStream;

/** A user of streaming, registered with box_streaming_hook */
typedef struct box_streaming_user_t {
    box_streaming_hook_t before;    /**< Called before the streams move on */
    box_streaming_hook_t after;     /**< Called after */
    void *ctx;                      /**< Passed to both */
} box_streaming_user_t;

/** What the streaming system keeps between frames */
typedef struct box_streaming_t {
    ecs_vec_t sources;      /**< ecs_entity_t, entities with a StreamingSource this frame */
    ecs_vec_t users;        /**< box_streaming_user_t */
    ecs_map_t wanted;       /**< Entities wanted this frame */
} box_streaming_t;

/** Singleton that points at the state of the streaming system */
typedef struct StreamingSystem {
    box_streaming_t *streaming;     /**< The state */
} StreamingSystem;

ECS_COMPONENT_DECLARE(StreamingState);
ECS_COMPONENT_DECLARE(StreamingStatus);
ECS_COMPONENT_DECLARE(StreamingRequest);
ECS_COMPONENT_DECLARE(StreamingSource);
static ECS_COMPONENT_DECLARE(StreamingStream);
static ECS_COMPONENT_DECLARE(StreamingSystem);

/** Count the entities under an entity.
 *
 * @param world The world
 * @param e The entity
 * @return Its descendants
 */
static int32_t box_streaming_count(
    ecs_world_t *world,
    ecs_entity_t e)
{
    int32_t result = 0;
    ecs_iter_t it = ecs_children(world, e);

    while (ecs_children_next(&it)) {
        int32_t i;

        for (i = 0; i < it.count; i ++) {
            result += 1 + box_streaming_count(world, it.entities[i]);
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
static ecs_entity_t box_streaming_child(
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
static void box_streaming_status(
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

/** Start loading: create the content entity, or fail when the source names no prefab.
 *
 * @param world The world
 * @param e The entity
 * @param source Its source
 * @param s Its stream
 */
static void box_streaming_load(
    ecs_world_t *world,
    ecs_entity_t e,
    const StreamingSource *source,
    StreamingStream *s)
{
    ecs_entity_t prefab = source->prefab;

    if (!prefab || !ecs_is_alive(world, prefab)) {
        box_streaming_status(world, e, StreamingStateFailed, 0);
    } else {
        s->content = ecs_new_w_pair(world, EcsChildOf, e);
        ecs_set_name(world, s->content, "content");
        s->next = 0;
        s->created = 0;
        s->total = box_streaming_count(world, prefab);
        s->assets = 0;
        s->settle = 0;
        box_streaming_status(world, e, StreamingStateLoading, 0);
    }
}

/** Create the next instances of loading content within its budget, and make it Loaded once
 * they are all there and their assets loaded. Progress stays below 1 until then.
 *
 * shortcut: a top-level child of the prefab is created whole, so one with more entities than the
 * budget takes a frame of its own; split such a child to keep frames even
 *
 * @param world The world
 * @param e The entity
 * @param source Its source
 * @param s Its stream
 */
static void box_streaming_instantiate(
    ecs_world_t *world,
    ecs_entity_t e,
    const StreamingSource *source,
    StreamingStream *s)
{
    int32_t budget = source->budget > 0 ? source->budget : BOX_STREAMING_BUDGET;
    int32_t made = 0, working;
    ecs_entity_t child = box_streaming_child(world, source->prefab, s->next);
    float progress;

    while (child) {
        int32_t count = 1 + box_streaming_count(world, child);

        if (made && made + count > budget) {
            break;
        }

        ecs_entity_t instance = ecs_new_w_pair(world, EcsChildOf, s->content);
        const char *name = ecs_get_name(world, child);

        if (name) {
            ecs_set_name(world, instance, name);
        }

        ecs_add_pair(world, instance, EcsIsA, child);
        made += count;
        s->created += count;
        s->next ++;
        child = box_streaming_child(world, source->prefab, s->next);
    }

    if (!child) {
        s->settle ++;
    }

    working = box_jobs_under(world, s->content);
    s->assets = working > s->assets ? working : s->assets;
    progress = (float)(s->created + s->assets - working) /
        (float)(s->total + s->assets > 0 ? s->total + s->assets : 1);
    progress = glm_clamp(progress, ecs_get(world, e, StreamingStatus)->progress, 0.99f);

    if (!child && s->settle > BOX_STREAMING_SETTLE && !working) {
        box_streaming_status(world, e, StreamingStateLoaded, 1.0f);
    } else {
        box_streaming_status(world, e, StreamingStateLoading, progress);
    }
}

/** Move the stream of an entity a frame on: load, unload or create more of its content. It works
 * on copies of StreamingSource and StreamingStream, as creating the content moves what ecs_get
 * points at.
 *
 * @param world The world
 * @param streaming The streaming system
 * @param e The entity
 * @param dt Seconds since the last frame
 */
static void box_streaming_step(
    ecs_world_t *world,
    const box_streaming_t *streaming,
    ecs_entity_t e,
    float dt)
{
    const StreamingStream *stream = ecs_get(world, e, StreamingStream);
    StreamingSource source_value = *ecs_get(world, e, StreamingSource);
    StreamingStream stream_value = stream ? *stream : (StreamingStream){0};
    const StreamingSource *source = &source_value;
    StreamingStream *s = &stream_value;
    const StreamingStatus *status = ecs_get(world, e, StreamingStatus);
    StreamingState state = status ? status->state : StreamingStateUnloaded;
    float progress = status ? status->progress : 0;
    bool wanted = source->request == StreamingRequestLoad ||
        (source->request == StreamingRequestAuto && ecs_map_get(&streaming->wanted, e));
    float after = source->unload_after != 0
        ? source->unload_after
        : BOX_STREAMING_UNLOAD_AFTER;

    s->unseen = wanted ? 0 : s->unseen + dt;

    if (state == StreamingStateUnloading) {
        if (s->content && ecs_is_alive(world, s->content)) {
            ecs_delete(world, s->content);
        }

        s->content = 0;
        box_streaming_status(world, e, StreamingStateUnloaded, 0);
    } else if (s->content && (source->request == StreamingRequestUnload ||
        (source->request == StreamingRequestAuto && after >= 0 && s->unseen >= after)))
    {
        box_streaming_status(world, e, StreamingStateUnloading, progress);
    } else if (state == StreamingStateUnloaded && wanted) {
        box_streaming_load(world, e, source, s);
    } else if (state == StreamingStateLoading) {
        box_streaming_instantiate(world, e, source, s);
    }

    ecs_set_ptr(world, e, StreamingStream, s);
}

/** Call the hooks of every user.
 *
 * @param world The world
 * @param streaming The streaming system
 * @param after Whether to call the after hooks, else the before hooks
 */
static void box_streaming_users(
    ecs_world_t *world,
    box_streaming_t *streaming,
    bool after)
{
    int32_t i, count = ecs_vec_count(&streaming->users);

    for (i = 0; i < count; i ++) {
        box_streaming_user_t *user =
            ecs_vec_get_t(&streaming->users, box_streaming_user_t, i);
        box_streaming_hook_t hook = after ? user->after : user->before;

        if (hook) {
            hook(world, user->ctx);
        }
    }
}

/** Move the content of every entity with a StreamingSource on. Users' hooks run before and
 * after, every frame, so they also see the frame after the last source went.
 *
 * @param it The system iterator
 */
static void BoxStreamingStreams(
    ecs_iter_t *it)
{
    box_streaming_t *streaming = it->ctx;
    ecs_world_t *world = it->world;
    int32_t i, count;

    ecs_vec_clear(&streaming->sources);
    ecs_map_clear(&streaming->wanted);

    while (ecs_query_next(it)) {
        for (i = 0; i < it->count; i ++) {
            *ecs_vec_append_t(NULL, &streaming->sources, ecs_entity_t) = it->entities[i];
        }
    }

    box_streaming_users(world, streaming, false);
    count = ecs_vec_count(&streaming->sources);

    for (i = 0; i < count; i ++) {
        ecs_entity_t e = *ecs_vec_get_t(&streaming->sources, ecs_entity_t, i);
        box_streaming_step(world, streaming, e, it->delta_time);
    }

    box_streaming_users(world, streaming, true);
}

/** Start an entity that gets a StreamingSource unloaded.
 *
 * shortcut: an entity that loses its StreamingSource keeps its content and status; reset them
 * here on EcsOnRemove (minding the deletion of the entity) if scripts ever remove a source
 *
 * @param it The observer iterator
 */
static void BoxStreamingSource(
    ecs_iter_t *it)
{
    int32_t i;

    for (i = 0; i < it->count; i ++) {
        ecs_set(it->world, it->entities[i], StreamingStatus, {
            .state = StreamingStateUnloaded, .progress = 0
        });
    }
}

/** Free the streaming system.
 *
 * @param ctx The box_streaming_t
 */
static void box_streaming_free(
    void *ctx)
{
    box_streaming_t *streaming = ctx;
    ecs_vec_fini_t(NULL, &streaming->sources, ecs_entity_t);
    ecs_vec_fini_t(NULL, &streaming->users, box_streaming_user_t);
    ecs_map_fini(&streaming->wanted);
    ecs_os_free(streaming);
}

void box_streaming_hook(
    ecs_world_t *world,
    box_streaming_hook_t before,
    box_streaming_hook_t after,
    void *ctx)
{
    box_streaming_t *streaming = ecs_singleton_get(world, StreamingSystem)->streaming;

    *ecs_vec_append_t(NULL, &streaming->users, box_streaming_user_t) = (box_streaming_user_t){
        .before = before, .after = after, .ctx = ctx
    };
}

void box_streaming_want(
    ecs_world_t *world,
    ecs_entity_t e)
{
    box_streaming_t *streaming = ecs_singleton_get(world, StreamingSystem)->streaming;

    ecs_map_ensure(&streaming->wanted, e)[0] = 1;
}

void BoxStreamingImport(
    ecs_world_t *world)
{
    box_streaming_t *streaming = ecs_os_calloc_t(box_streaming_t);

    ECS_MODULE(world, BoxStreaming);
    ECS_IMPORT(world, BoxTypes);
    ECS_IMPORT(world, BoxJobs);

    ECS_META_COMPONENT(world, StreamingState);
    ECS_META_COMPONENT(world, StreamingStatus);
    ecs_add_id(world, ecs_id(StreamingStatus), RuntimeState);
    ECS_META_COMPONENT(world, StreamingRequest);
    ECS_META_COMPONENT(world, StreamingSource);
    ecs_add_pair(world, ecs_id(StreamingSource), EcsWith, ecs_id(StreamingStatus));

    ECS_COMPONENT_DEFINE(world, StreamingStream);
    ecs_set_hooks(world, StreamingStream, { .ctor = flecs_default_ctor });
    ECS_COMPONENT_DEFINE(world, StreamingSystem);

    ecs_vec_init_t(NULL, &streaming->sources, ecs_entity_t, 0);
    ecs_vec_init_t(NULL, &streaming->users, box_streaming_user_t, 0);
    ecs_map_init(&streaming->wanted, NULL);
    ecs_singleton_set(world, StreamingSystem, { .streaming = streaming });

    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "StreamingSourceAdded" }),
        .query.terms = {{ .id = ecs_id(StreamingSource) }},
        .events = { EcsOnAdd },
        .callback = BoxStreamingSource
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "Streams" }),
        .phase = EcsPreUpdate,
        .query.terms = {
            { .id = ecs_id(StreamingSource), .inout = EcsIn }
        },
        .run = BoxStreamingStreams,
        .immediate = true,
        .ctx = streaming,
        .ctx_free = box_streaming_free
    });
}
