/**
 * @file streaming/streaming.c
 * @brief Loads and unloads the content of entities with a StreamingSource: instances of the
 * children of a prefab, a budget of entities a frame, their assets on box.jobs
 * (docs/streaming.md).
 *
 * A file is evaluated whole into a prefab, in one call that cannot be resumed, and then
 * instantiated within the budget like a prefab. Statuses change with an OnSet, after the sources
 * were iterated.
 */

#define BOX_STREAMING_IMPL
#include <box.h>
#include "../jobs/jobs.h"
#include "../app/watch.h"
#include "worker.h"

/** Seconds content is unwanted before it unloads, when unload_after is 0 */
#define BOX_STREAMING_UNLOAD_AFTER (10.0f)

/** Entities created per frame, when budget is 0 */
#define BOX_STREAMING_BUDGET (64)

/** Frames a stream waits after its last instance before its jobs count, as a load is submitted
 * the frame after the entity that asks for it appeared */
#define BOX_STREAMING_SETTLE (2)

/** Milliseconds from the start of the streaming of a frame after which no more is deleted in it */
#define BOX_STREAMING_UNLOAD_MS (8.0)

/** Private state of the stream of an entity */
typedef struct StreamingStream {
    ecs_entity_t content;   /**< Entity the instances are created under, 0 while unloaded */
    ecs_entity_t source;    /**< Prefab a file was evaluated into, 0 while it is read */
    int32_t next;           /**< Child of the prefab to instantiate next */
    int32_t created;        /**< Entities created, counted on the prefab */
    int32_t total;          /**< Entities of the prefab under its root */
    int32_t assets;         /**< Most jobs for the content seen in flight at once */
    int32_t settle;         /**< Frames waited since the last instance */
    float unseen;           /**< Seconds unwanted */
} StreamingStream;

/** A file being read for an entity */
typedef struct box_streaming_read_t {
    ecs_entity_t entity;    /**< The entity */
    char *path;             /**< The file as the source names it */
    char *text;             /**< What was read, NULL when it could not be */
} box_streaming_read_t;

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
    ecs_time_t start;       /**< When the streams started to move on this frame */
    box_streaming_worker_t *worker; /**< Builds the files with a context, NULL until there is one */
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

/** Get the last child of an entity.
 *
 * @param world The world
 * @param e The entity
 * @return The child, 0 when it has none
 */
static ecs_entity_t box_streaming_last_child(
    ecs_world_t *world,
    ecs_entity_t e)
{
    ecs_entity_t result = 0;
    ecs_iter_t it = ecs_children(world, e);

    while (!result && ecs_children_next(&it)) {
        result = it.count ? it.entities[it.count - 1] : 0;
    }

    if (result) {
        ecs_iter_fini(&it);
    }

    return result;
}

/** Check whether something makes or places the children of an entity and would react to the loss of
 * one: a template and an Array make it again, a Distribute moves the others.
 *
 * @param world The world
 * @param e The entity
 * @param child A child of it
 * @return Whether the entity has to be deleted with its children at once
 */
static bool box_streaming_whole(
    ecs_world_t *world,
    ecs_entity_t e,
    ecs_entity_t child)
{
    return ecs_has_pair(world, child, EcsScriptTemplate, EcsWildcard) ||
        ecs_has(world, e, Array) || ecs_has(world, e, Distribute);
}

/** Delete an entity and what is under it, until the time of the frame is up; at least one entity
 * goes. Children go before their parent, and mostly the last one first, so that what others were
 * made with, such as a profile or a material, tends to go after them.
 *
 * shortcut: what a template or an Array made is deleted in one frame, as it is made in one; give
 * the source a context, whose copies have neither, when such content is large
 *
 * @param world The world
 * @param e The entity
 * @param start When the time started
 * @return Whether there is time left, the entity is gone then
 */
static bool box_streaming_delete(
    ecs_world_t *world,
    ecs_entity_t e,
    const ecs_time_t *start)
{
    ecs_entity_t child = box_streaming_last_child(world, e);
    bool more = true;

    while (more && child && !box_streaming_whole(world, e, child)) {
        more = box_streaming_delete(world, child, start);
        child = box_streaming_last_child(world, e);
    }

    if (more) {
        ecs_time_t now = *start;
        ecs_delete(world, e);
        more = ecs_time_measure(&now) * 1000.0 < BOX_STREAMING_UNLOAD_MS;
    }

    return more;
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

/** Get the prefab whose children are the content: the source's, or the one its file was
 * evaluated into.
 *
 * @param source The source
 * @param s The stream
 * @return The prefab, 0 while the file is read
 */
static ecs_entity_t box_streaming_prefab(
    const StreamingSource *source,
    const StreamingStream *s)
{
    return source->prefab ? source->prefab : s->source;
}

/** Read a file on a worker.
 *
 * @param ctx The box_streaming_read_t
 */
static void box_streaming_read_work(
    void *ctx)
{
    box_streaming_read_t *read = ctx;
    char *path = box_file_locate(read->path);

    read->text = path ? box_file_read(path, 0, NULL) : NULL;
    ecs_os_free(path);
}

/** Make loading content Failed: its content goes.
 *
 * @param world The world
 * @param e The entity
 * @param s Its stream
 */
static void box_streaming_fail(
    ecs_world_t *world,
    ecs_entity_t e,
    StreamingStream *s)
{
    if (s->content && ecs_is_alive(world, s->content)) {
        ecs_delete(world, s->content);
    }

    s->content = 0;
    box_streaming_status(world, e, StreamingStateFailed, 0);
}

/** Get the length of the head of a script that must stay at its root: blank lines, line
 * comments and using statements.
 *
 * @param text The script
 * @return Bytes of the head, ending after a newline
 */
static size_t box_streaming_script_head(
    const char *text)
{
    const char *line = text;
    size_t result = 0;

    while (*line) {
        const char *end = strchr(line, '\n');
        const char *at = line;

        while (*at == ' ' || *at == '\t' || *at == '\r') {
            at ++;
        }

        if (*at && *at != '\n' && strncmp(at, "//", 2) && strncmp(at, "using ", 6)) {
            break;
        }

        line = end ? end + 1 : at + strlen(at);
        result = (size_t)(line - text);
    }

    return result;
}

/** Evaluate a script under a new entity.
 *
 * flecs evaluates a script at the root, and a scope statement takes a name, not a path: the
 * statements after the head go into an entity at the root, which then moves under the parent.
 * Line numbers stay those of the file.
 *
 * @param world The world
 * @param parent Parent the entity moves under, 0 to leave it at the root
 * @param name Name of the script, for errors
 * @param text The script
 * @param prefab Whether the entity is a prefab
 * @return The entity, 0 when the script has errors
 */
ecs_entity_t box_streaming_script_run(
    ecs_world_t *world,
    ecs_entity_t parent,
    const char *name,
    const char *text,
    bool prefab)
{
    size_t head = box_streaming_script_head(text);
    ecs_entity_t result = prefab ? ecs_new_w_id(world, EcsPrefab) : ecs_new(world);
    char *scope = flecs_asprintf("box_streaming_source_%u", (uint32_t)result);
    char *scoped = flecs_asprintf("%.*s%s { %s\n}\n", (int)head, text, scope, text + head);

    ecs_set_name(world, result, scope);

    if (ecs_script_run(world, name, scoped, NULL)) {
        ecs_delete(world, result);
        result = 0;
    } else if (parent) {
        ecs_set_name(world, result, NULL);
        ecs_add_pair(world, result, EcsChildOf, parent);
        ecs_set_name(world, result, "source");
    }

    ecs_os_free(scoped);
    ecs_os_free(scope);

    return result;
}

/** Evaluate a file that was read into a prefab named source under the entity, when the entity
 * still waits for it. An error makes it Failed.
 *
 * @param world The world
 * @param ctx The box_streaming_read_t
 */
static void box_streaming_read_complete(
    ecs_world_t *world,
    void *ctx)
{
    box_streaming_read_t *read = ctx;
    ecs_entity_t e = read->entity;
    const StreamingStatus *status = ecs_get(world, e, StreamingStatus);
    const StreamingStream *stream = ecs_get(world, e, StreamingStream);
    StreamingStream s = stream ? *stream : (StreamingStream){0};
    bool waits = status && status->state == StreamingStateLoading && s.content && !s.source;

    if (waits && !read->text) {
        ecs_err("cannot read the streamed file '%s'", read->path);
        box_streaming_fail(world, e, &s);
    } else if (waits) {
        ecs_entity_t prefab = box_streaming_script_run(world, e, read->path,
            read->text, true);

        if (!prefab) {
            box_streaming_fail(world, e, &s);
        } else {
            s.source = prefab;
            s.total = box_streaming_count(world, prefab);
        }
    }

    if (waits) {
        ecs_set_ptr(world, e, StreamingStream, &s);
    }
}

/** Free a file read.
 *
 * @param ctx The box_streaming_read_t
 */
static void box_streaming_read_free(
    void *ctx)
{
    box_streaming_read_t *read = ctx;
    ecs_os_free(read->path);
    ecs_os_free(read->text);
    ecs_os_free(read);
}

/** Start reading the file of a source on box.jobs.
 *
 * shortcut: on the web a file must be in the page's file system (preloaded); fetch it as
 * music does if streamed files ever come from the server
 *
 * @param world The world
 * @param e The entity
 * @param file The file
 * @return Whether the read was submitted
 */
static bool box_streaming_read(
    ecs_world_t *world,
    ecs_entity_t e,
    const char *file)
{
    box_streaming_read_t *read = ecs_os_calloc_t(box_streaming_read_t);
    bool result;

    read->entity = e;
    read->path = ecs_os_strdup(file);
    result = !box_job_submit(world, &(box_job_desc_t){
        .work = box_streaming_read_work,
        .complete = box_streaming_read_complete,
        .ctx_free = box_streaming_read_free,
        .ctx = read,
        .entity = e
    });

    if (!result) {
        box_streaming_read_free(read);
    }

    return result;
}

/** Start loading: create the content entity and read the file of the source, or fail when the
 * source names no prefab that is alive and no file.
 *
 * @param world The world
 * @param e The entity
 * @param source Its source
 * @param s Its stream
 * @param worker The worker that builds the file, NULL to read it here
 */
static void box_streaming_load(
    ecs_world_t *world,
    ecs_entity_t e,
    const StreamingSource *source,
    StreamingStream *s,
    const box_streaming_worker_t *worker)
{
    ecs_entity_t prefab = source->prefab;
    bool file = !prefab && source->file && source->file[0];

    if (!file && (!prefab || !ecs_is_alive(world, prefab))) {
        box_streaming_status(world, e, StreamingStateFailed, 0);
    } else {
        s->content = ecs_new_w_pair(world, EcsChildOf, e);
        ecs_set_name(world, s->content, "content");
        s->source = 0;
        s->next = 0;
        s->created = 0;
        s->total = file ? 0 : box_streaming_count(world, prefab);
        s->assets = 0;
        s->settle = 0;
        box_streaming_status(world, e, StreamingStateLoading, 0);
    }

    if (file && !worker && !box_streaming_read(world, e, source->file)) {
        box_streaming_fail(world, e, s);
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
    ecs_entity_t prefab = box_streaming_prefab(source, s);
    ecs_entity_t child = prefab ? box_streaming_child(world, prefab, s->next) : 0;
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
        child = box_streaming_child(world, prefab, s->next);
    }

    if (prefab && !child) {
        s->settle ++;
    }

    working = box_jobs_under(world, s->content);
    s->assets = working > s->assets ? working : s->assets;
    progress = (float)(s->created + s->assets - working) /
        (float)(s->total + s->assets > 0 ? s->total + s->assets : 1);
    progress = glm_clamp(progress, ecs_get(world, e, StreamingStatus)->progress, 0.99f);

    if (prefab && !child && s->settle > BOX_STREAMING_SETTLE && !working) {
        box_streaming_status(world, e, StreamingStateLoaded, 1.0f);
    } else {
        box_streaming_status(world, e, StreamingStateLoading, progress);
    }
}

/** Get the worker for a source whose file has a context, made for the first one. It loads the
 * context right away, so that it is there when the content is wanted.
 *
 * @param world The world
 * @param streaming The streaming system
 * @param source The source
 * @return The worker, NULL when the source is built on the main thread
 */
static box_streaming_worker_t* box_streaming_worker_of(
    ecs_world_t *world,
    box_streaming_t *streaming,
    const StreamingSource *source)
{
    box_streaming_worker_t *result = NULL;

    if (!source->prefab && source->file && source->file[0] &&
        source->context && source->context[0])
    {
        if (!streaming->worker) {
            streaming->worker = box_streaming_worker_new(world);
        }

        result = streaming->worker;
    }

    if (result) {
        box_streaming_worker_prepare(result, source->context);
    }

    return result;
}

/** Follow loading content the worker world builds, and make it Loaded once all of it is copied and
 * its assets loaded. It waits while the worker is at other content.
 *
 * @param world The world
 * @param worker The worker
 * @param e The entity
 * @param source Its source
 * @param s Its stream
 */
static void box_streaming_worker_follow(
    ecs_world_t *world,
    box_streaming_worker_t *worker,
    ecs_entity_t e,
    const StreamingSource *source,
    StreamingStream *s)
{
    bool failed = false;
    float progress = 0;

    if (box_streaming_worker_has(worker, s->content)) {
        progress = box_streaming_worker_progress(worker, &failed);
    } else {
        box_streaming_worker_load(world, worker, source->file, s->content);
    }

    s->settle += progress >= 1.0f;

    if (failed) {
        box_streaming_worker_done(worker);
        box_streaming_fail(world, e, s);
    } else if (s->settle > BOX_STREAMING_SETTLE && !box_jobs_under(world, s->content)) {
        box_streaming_worker_done(worker);
        box_streaming_status(world, e, StreamingStateLoaded, 1.0f);
    } else {
        box_streaming_status(world, e, StreamingStateLoading, glm_min(progress, 0.99f));
    }
}

/** Start unloading. The worker lets go of the content, as it would copy into what is deleted.
 *
 * @param world The world
 * @param streaming The streaming system
 * @param e The entity
 * @param s Its stream
 * @param progress Its progress, which it keeps until it is unloaded
 */
static void box_streaming_unload(
    ecs_world_t *world,
    box_streaming_t *streaming,
    ecs_entity_t e,
    const StreamingStream *s,
    float progress)
{
    if (streaming->worker && box_streaming_worker_has(streaming->worker, s->content)) {
        box_streaming_worker_done(streaming->worker);
    }

    box_streaming_status(world, e, StreamingStateUnloading, progress);
}

/** Delete more of unloading content, then of the prefab its file was evaluated into, and make it
 * Unloaded once both are gone.
 *
 * @param world The world
 * @param streaming The streaming system
 * @param e The entity
 * @param s Its stream
 */
static void box_streaming_unload_frame(
    ecs_world_t *world,
    box_streaming_t *streaming,
    ecs_entity_t e,
    StreamingStream *s)
{
    ecs_entity_t *roots[] = { &s->content, &s->source };
    bool more = true;
    int32_t i;

    for (i = 0; i < 2 && more; i ++) {
        if (*roots[i] && ecs_is_alive(world, *roots[i])) {
            more = box_streaming_delete(world, *roots[i], &streaming->start);
        }

        if (*roots[i] && !ecs_is_alive(world, *roots[i])) {
            *roots[i] = 0;
        }
    }

    if (!s->content && !s->source) {
        box_streaming_status(world, e, StreamingStateUnloaded, 0);
    }
}

/** Move the stream of an entity a frame on: load, unload or create more of its content. It works
 * on copies of StreamingSource and StreamingStream, as creating the content moves what ecs_get
 * points at.
 *
 * A Release is done once: when the content is gone the request is Auto again, so content that
 * something wants later stays loaded as long as before.
 *
 * @param world The world
 * @param streaming The streaming system
 * @param e The entity
 * @param dt Seconds since the last frame
 */
static void box_streaming_step(
    ecs_world_t *world,
    box_streaming_t *streaming,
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
    bool release = source->request == StreamingRequestRelease;
    bool wanted = source->request == StreamingRequestLoad ||
        ((source->request == StreamingRequestAuto || release) &&
            ecs_map_get(&streaming->wanted, e));
    float after = source->unload_after != 0
        ? source->unload_after
        : BOX_STREAMING_UNLOAD_AFTER;
    box_streaming_worker_t *worker = box_streaming_worker_of(world, streaming, source);

    s->unseen = wanted ? 0 : s->unseen + dt;

    if (state == StreamingStateUnloading) {
        box_streaming_unload_frame(world, streaming, e, s);
    } else if (s->content && (source->request == StreamingRequestUnload ||
        (release && !wanted) ||
        (source->request == StreamingRequestAuto && after >= 0 && s->unseen >= after)))
    {
        box_streaming_unload(world, streaming, e, s, progress);
    } else if (state == StreamingStateUnloaded && wanted) {
        box_streaming_load(world, e, source, s, worker);
    } else if (state == StreamingStateLoading && worker) {
        box_streaming_worker_follow(world, worker, e, source, s);
    } else if (state == StreamingStateLoading) {
        box_streaming_instantiate(world, e, source, s);
    }

    if (release && !s->content && !s->source) {
        ecs_get_mut(world, e, StreamingSource)->request = StreamingRequestAuto;
        ecs_modified(world, e, StreamingSource);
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
    ecs_os_get_time(&streaming->start);
    box_streaming_worker_step(world, streaming->worker);
    count = ecs_vec_count(&streaming->sources);

    for (i = 0; i < count; i ++) {
        ecs_entity_t e = *ecs_vec_get_t(&streaming->sources, ecs_entity_t, i);
        box_streaming_step(world, streaming, e, it->delta_time);
    }

    box_streaming_users(world, streaming, true);
}

/** Construct StreamingStatus values: Loaded, as an entity without a StreamingSource always is.
 *
 * @param ptr The values
 * @param count Number of values
 * @param ti Type info of StreamingStatus
 */
static void box_streaming_status_ctor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    StreamingStatus *statuses = ptr;
    int32_t i;
    (void)ti;

    for (i = 0; i < count; i ++) {
        statuses[i].state = StreamingStateLoaded;
        statuses[i].progress = 1.0f;
    }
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
    box_streaming_worker_free(streaming->worker);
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
    ecs_set_hooks(world, StreamingStatus, { .ctor = box_streaming_status_ctor });
    ecs_add_id(world, ecs_id(StreamingStatus), RuntimeState);
    ECS_META_COMPONENT(world, StreamingRequest);
    ECS_META_COMPONENT(world, StreamingSource);
    ecs_add_pair(world, ecs_id(StreamingSource), EcsWith, ecs_id(StreamingStatus));
    box_owned_hooks(world, StreamingSource, BOX_OWNED_STR(StreamingSource, file),
        BOX_OWNED_STR(StreamingSource, context));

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
