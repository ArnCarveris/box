/**
 * @file app/app.c
 * @brief Registers the box.app module, its stop conditions, the CPU budget and the run loop.
 */

#define BOX_APP_IMPL
#include "app.h"
#include "benchmark.h"
#include "watch.h"
#include "assign.h"
#include "../render/render.h"
#include "../transform/transform_version.h"
#include "../audio/output.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "../posix.h"

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

/** Samples of one series of FrameTiming, the most recent BOX_FRAME_WINDOW frames */
typedef struct box_app_series_t {
    double values[BOX_FRAME_WINDOW];    /**< Samples in milliseconds, a ring */
    int32_t count;                      /**< Samples stored, at most BOX_FRAME_WINDOW */
    int32_t next;                       /**< Slot the next sample goes to */
} box_app_series_t;

/** Clock of the frame systems: the CPU budget and the frame timing */
typedef struct box_app_clock_t {
    double start;               /**< Wall seconds when the module was imported */
    double cpu;                 /**< Process CPU seconds at the end of the previous frame */
    double wall;                /**< Wall seconds at the end of the previous frame */
    double pace;                /**< Deadline the CPU budget waited to at the end of the
                                 *   previous frame, its wall time when it did not wait */
    ecs_world_t *world;         /**< World of the frame loop, for the browser's frame callback */
    double begin;               /**< Wall seconds at the start of the previous frame, 0 none */
    double web_next;            /**< Wall seconds the next browser frame is due at the cap */
    int32_t presented;          /**< RenderStatus.presented at the previous frame */
    box_app_series_t delta;     /**< Deltas of the recent frames */
    box_app_series_t interval;  /**< Intervals of the recent frames */
    box_app_series_t error;     /**< Differences of delta and interval of the recent frames */
    box_app_series_t present;   /**< Present intervals of the recent frames */
    box_app_series_t late;      /**< 1 for a recent frame with a late delta, else 0 */
    box_app_series_t dropped;   /**< 1 for a recent dropped frame, else 0 */
    int32_t errors;             /**< Errors the process had logged when the module was imported */
    ecs_entity_t scene;         /**< Script entity of App.scene, 0 when none was loaded */
    bool serving;               /**< The REST API is served */
    bool stats;                 /**< The flecs stats are collected for a client of the REST API */
    int64_t requests;           /**< HTTP requests the process had received at the last one seen */
    double requested;           /**< Wall seconds of the frame that saw the last request */
} box_app_clock_t;

/** Seconds without a request to the REST API after which the flecs stats are no longer
 * collected */
#define BOX_APP_STATS_IDLE (5.0)

/** Messages of error level the process has logged while the log hook was installed */
static int32_t box_app_log_errors;

/** Worlds that import box.app, which share the log hook */
static int32_t box_app_log_users;

/** Log callback the hook passes messages on to */
static ecs_os_api_log_t box_app_log_prev;

_Static_assert(sizeof(((FrameSamples*)0)->interval) == BOX_FRAME_WINDOW * sizeof(double),
    "FrameSamples.interval holds BOX_FRAME_WINDOW samples");

/** Name of the system whose context is the clock of the frame loop */
#define BOX_APP_TIMING_SYSTEM "box.app.FrameTimingUpdate"

/** Create the clock of the frame system.
 *
 * @return The clock, freed by box_app_clock_free
 */
static box_app_clock_t* box_app_clock_new(void)
{
    box_app_clock_t *result = ecs_os_calloc_t(box_app_clock_t);
    result->start = box_app_wall_time();
    result->errors = box_app_log_errors;

    return result;
}

/** Free the clock of the frame system.
 *
 * @param ctx The clock
 */
static void box_app_clock_free(
    void *ctx)
{
    ecs_os_free(ctx);
}

/** Log hook: count the messages of error level and pass them on to the previous hook.
 *
 * @param level The flecs log level
 * @param file The file that logged
 * @param line The line that logged
 * @param msg The message
 */
static void box_app_log_hook(
    int32_t level,
    const char *file,
    int32_t line,
    const char *msg)
{
    if (level <= -3) {
        ecs_os_ainc(&box_app_log_errors);
    }

    if (box_app_log_prev) {
        box_app_log_prev(level, file, line, msg);
    }
}

/** Remove the log hook when the last world that uses it is deleted and nothing hooked the log
 * after it; else the hook stays and passes messages on.
 *
 * @param world The world
 * @param ctx Unused
 */
static void box_app_log_fini(
    ecs_world_t *world,
    void *ctx)
{
    (void)world;
    (void)ctx;
    box_app_log_users --;
    if (!box_app_log_users && ecs_os_api.log_ == box_app_log_hook) {
        ecs_os_api.log_ = box_app_log_prev;
        box_app_log_prev = NULL;
    }
}

/** Install the log hook that counts errors for the world.
 *
 * @param world The world
 */
static void box_app_log_init(
    ecs_world_t *world)
{
    if (!box_app_log_users && ecs_os_api.log_ != box_app_log_hook) {
        box_app_log_prev = ecs_os_api.log_;
        ecs_os_api.log_ = box_app_log_hook;
    }

    box_app_log_users ++;
    ecs_atfini(world, box_app_log_fini, NULL);
}

/** Errors logged since the world imported box.app.
 *
 * @param clock The clock of the frame loop
 * @return The count
 */
static int32_t box_app_errors(
    const box_app_clock_t *clock)
{
    return box_app_log_errors - clock->errors;
}

float box_app_fps(
    const ecs_world_t *world)
{
    const App *app = ecs_singleton_get(world, App);
    const FpsTarget *target = ecs_singleton_get(world, FpsTarget);
    float result = 0;
    if (app && app->benchmark) {
        result = 0;
    } else if (app && app->fps > 0) {
        result = app->fps;
    } else if (target && target->value > 0) {
        result = target->value;
    }

    return result;
}

/** Make a cap the target fps of flecs; 0 for no cap. The browser keeps flecs uncapped, since a
 * flecs sleep spins its main thread, and box_app_web_frame skips animation frames to match the
 * cap instead.
 *
 * @param world The world
 * @param fps The cap, box_app_fps
 */
static void box_app_target_fps(
    ecs_world_t *world,
    float fps)
{
#ifdef __EMSCRIPTEN__
    (void)fps;
    ecs_set_target_fps(world, 0);
#else
    ecs_set_target_fps(world, fps);
#endif
}

/** Make a FpsTarget that is set or removed the target fps of flecs. On remove the component is
 * still there, so the cap is App.fps alone.
 *
 * @param it The iterator of the observer
 */
static void BoxAppFpsTargetOnSet(
    ecs_iter_t *it)
{
    ecs_world_t *world = ECS_CONST_CAST(ecs_world_t*, ecs_get_world(it->world));
    const App *app = ecs_singleton_get(world, App);
    float fps = box_app_fps(world);
    if (it->event == EcsOnRemove) {
        fps = app && app->fps > 0 ? app->fps : 0;
    }

    box_app_target_fps(world, fps);
}

/** Read the delta time the next frame advances from the App singleton, so a change through the
 * command port or a script applies on the next frame.
 *
 * @param world The world
 * @return App.delta_time, 0 when flecs measures the delta
 */
static float box_app_frame_delta(
    const ecs_world_t *world)
{
    const App *app = ecs_singleton_get(world, App);

    return app ? app->delta_time : 0;
}

/** Make a new App true: flecs caps the frames at box_app_fps and a headless process gets its
 * temporary folder.
 *
 * @param it The iterator of the observer
 */
static void BoxAppOnSet(
    ecs_iter_t *it)
{
    ecs_world_t *world = ECS_CONST_CAST(ecs_world_t*, ecs_get_world(it->world));
    const App *app = ecs_field(it, App, 0);
    AppStatus *status = ecs_singleton_get_mut(world, AppStatus);
    box_app_target_fps(world, box_app_fps(world));
    if (!status) {
        goto done;
    }

    if (app->headless && !status->tmp_dir) {
        status->tmp_dir = box_app_tmp_create(world);
    }

done:
    return;
}

/** Collect the flecs stats only while a client uses the REST API.
 *
 * The stats cost every frame: the monitor systems copy them and flecs times every system. A
 * request turns them on, and they stay on until no request arrived for BOX_APP_STATS_IDLE
 * seconds, so the explorer, which polls, sees them while it is connected.
 *
 * It runs in an immediate system: enabling FlecsStats is a structural change the readonly world
 * refuses.
 *
 * @param world The world
 * @param clock The clock of the frame systems
 * @param wall Wall seconds of the frame
 */
static void box_app_stats(
    ecs_world_t *world,
    box_app_clock_t *clock,
    double wall)
{
#ifdef __EMSCRIPTEN__
    (void)world;
    (void)clock;
    (void)wall;
#else
    int64_t requests = clock->serving ? ecs_http_request_received_count : clock->requests;
    bool stats = clock->stats;
    if (requests != clock->requests) {
        clock->requests = requests;
        clock->requested = wall;
        stats = true;
    } else if (stats && wall - clock->requested > BOX_APP_STATS_IDLE) {
        stats = false;
    }

    if (stats != clock->stats) {
        clock->stats = stats;
        ecs_enable(world, ecs_id(FlecsStats), stats);
        ecs_measure_system_time(ECS_CONST_CAST(ecs_world_t*, ecs_get_world(world)), stats);
    }
#endif
}

/** Count the frame, start the clock on the first frame, stop the world when App says so and
 * sleep when a headless process used more than its CPU budget since the previous frame.
 *
 * The sleep waits to a deadline that advances from the previous one, as the virtual
 * scheduling form of a leaky bucket (GCRA) does: a wait that wakes late shortens the next one,
 * so timer leeway does not lower the CPU share below the budget.
 *
 * A frame under its budget starts the next interval at its own wall time: idle earns no credit.
 *
 * @param it The iterator of the system
 */
static void BoxAppFrame(
    ecs_iter_t *it)
{
    box_app_clock_t *clock = it->ctx;
    const App *app = ecs_singleton_get(it->world, App);
    AppStatus *status = ecs_singleton_get_mut(it->world, AppStatus);
    bool paced = app && app->headless && !app->unpaced && !app->benchmark;
    double cpu = paced ? box_app_cpu_time() : 0;
    double wall = box_app_wall_time();
    double pace = wall;
    if (!app || !status) {
        goto done;
    }

    if (clock->wall == 0) {
        clock->start = wall;
    }

    status->frame ++;
    status->elapsed = wall - clock->start;
    status->delta_time = ecs_get_world_info(it->world)->delta_time;
    status->errors = box_app_errors(clock);
    if (app->frames > 0 && status->frame >= app->frames) {
        ecs_quit(it->world);
    }

    if (app->timeout > 0 && status->elapsed >= app->timeout) {
        ecs_quit(it->world);
    }

    if (paced && clock->wall > 0 && clock->cpu > 0) {
        double sleep = box_app_pace(cpu - clock->cpu, wall - clock->pace, app->cpu_budget);
        if (sleep > 0) {
            double now = box_wait_until(wall + sleep);
            status->slept += now - wall;
            pace = wall + sleep;
            wall = now;
        }
    }

done:
    clock->cpu = cpu;
    clock->wall = wall;
    clock->pace = pace;
}

/** Private state of a SetAt entity, added with SetAt through With: the components written to
 * the entity since it has SetAt and the components it had before SetAt was added.
 */
typedef struct SetAtWritten {
    ecs_vec_t written;  /**< ecs_id_t of the components set since the entity has SetAt */
    ecs_vec_t before;   /**< ecs_id_t of the components the entity had before SetAt */
} SetAtWritten;

static ECS_COMPONENT_DECLARE(SetAtWritten);

/** Destruct SetAtWritten components.
 *
 * @param ptr The components
 * @param count Number of components
 * @param ti Type info
 */
static void box_app_set_at_written_dtor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    SetAtWritten *w = ptr;
    int32_t i;
    (void)ti;
    for (i = 0; i < count; i ++) {
        ecs_vec_fini_t(NULL, &w[i].written, ecs_id_t);
        ecs_vec_fini_t(NULL, &w[i].before, ecs_id_t);
    }
}

/** Move SetAtWritten components.
 *
 * @param dst The destination components
 * @param src The source components
 * @param count Number of components
 * @param ti Type info
 */
static void box_app_set_at_written_move(
    void *dst,
    void *src,
    int32_t count,
    const ecs_type_info_t *ti)
{
    box_app_set_at_written_dtor(dst, count, ti);
    ecs_os_memcpy(dst, src, ti->size * count);
    ecs_os_memset(src, 0, ti->size * count);
}

/** Copy SetAtWritten components, as when a prefab with SetAt is instantiated.
 *
 * @param dst The destination components
 * @param src The source components
 * @param count Number of components
 * @param ti Type info
 */
static void box_app_set_at_written_copy(
    void *dst,
    const void *src,
    int32_t count,
    const ecs_type_info_t *ti)
{
    SetAtWritten *d = dst;
    const SetAtWritten *s = src;
    int32_t i;
    box_app_set_at_written_dtor(dst, count, ti);
    for (i = 0; i < count; i ++) {
        d[i].written = ecs_vec_copy_t(NULL, &s[i].written, ecs_id_t);
        d[i].before = ecs_vec_copy_t(NULL, &s[i].before, ecs_id_t);
    }
}

/** Check whether a list of ids holds an id.
 *
 * @param ids The list of ecs_id_t
 * @param id The id
 * @return Whether the list holds id
 */
static bool box_app_set_at_has(
    const ecs_vec_t *ids,
    ecs_id_t id)
{
    const ecs_id_t *array = ecs_vec_first_t(ids, ecs_id_t);
    int32_t i, count = ecs_vec_count(ids);
    bool result = false;
    for (i = 0; i < count && !result; i ++) {
        result = array[i] == id;
    }

    return result;
}

/** Record a component written to SetAt entities: OnSet of a component of an entity with
 * SetAt. A component that With adds without a value gets OnAdd but no OnSet, so it is not
 * recorded.
 *
 * @param it The iterator of the observer
 */
static void BoxAppSetAtOnSet(
    ecs_iter_t *it)
{
    ecs_id_t id = it->event_id;
    bool skip = ECS_IS_PAIR(id) || id == ecs_id(SetAt) || id == ecs_id(SetAtWritten);
    int32_t i;
    for (i = 0; i < it->count && !skip; i ++) {
        SetAtWritten *w = ecs_get_mut(it->world, it->entities[i], SetAtWritten);
        if (w && !box_app_set_at_has(&w->written, id)) {
            ecs_vec_append_t(NULL, &w->written, ecs_id_t)[0] = id;
        }
    }
}

/** State of the SetAt observers. The writes to SetAt entities are recorded by one OnSet observer
 * per component that a table with SetAtWritten has, created while the world has SetAt entities.
 *
 * A wildcard OnSet observer would make flecs emit OnSet for every set of every table that
 * exists while it does, even after it is deleted, since flecs never clears the table flags. The
 * tables of a component a SetAt entity wrote keep emitting OnSet for it for the same reason.
 */
typedef struct box_app_set_at_t {
    ecs_entity_t module;    /**< The box.app module */
    ecs_entity_t scope;     /**< SetAtOnSet, parent of the observers, 0 without SetAt entities */
    ecs_vec_t ids;          /**< ecs_id_t of the components with an observer */
    int32_t count;          /**< SetAt entities in the world */
} box_app_set_at_t;

/** Free the state of the SetAt observers.
 *
 * @param ptr The state
 */
static void box_app_set_at_free(
    void *ptr)
{
    box_app_set_at_t *state = ptr;
    ecs_vec_fini_t(NULL, &state->ids, ecs_id_t);
    ecs_os_free(state);
}

/** Create the observers that record the writes to the components of a table with SetAtWritten,
 * for the components that have none yet.
 *
 * @param world The world
 * @param state The state of the SetAt observers
 * @param table The table
 */
static void box_app_set_at_observe_table(
    ecs_world_t *world,
    box_app_set_at_t *state,
    ecs_table_t *table)
{
    const ecs_type_t *type = ecs_table_get_type(table);
    int32_t i;
    for (i = 0; i < type->count; i ++) {
        ecs_id_t id = type->array[i];
        if (ECS_IS_PAIR(id) || id == ecs_id(SetAt) || id == ecs_id(SetAtWritten) ||
            !ecs_get_type_info(world, id) || box_app_set_at_has(&state->ids, id))
        {
            continue;
        }

        ecs_vec_append_t(NULL, &state->ids, ecs_id_t)[0] = id;
        ecs_observer(world, {
            .entity = ecs_entity(world, { .parent = state->scope }),
            .query = {
                .terms = {
                    { .id = id },
                    { .id = ecs_id(SetAtWritten), .inout = EcsInOutFilter }
                },
                .flags = EcsQueryMatchDisabled
            },
            .events = { EcsOnSet },
            .callback = BoxAppSetAtOnSet
        });
    }
}

/** Create the observers of the components of every table with SetAtWritten, when the world gets
 * its first SetAt entity.
 *
 * @param world The world
 * @param state The state of the SetAt observers
 */
static void box_app_set_at_observe(
    ecs_world_t *world,
    box_app_set_at_t *state)
{
    state->scope = ecs_entity(world, { .name = "SetAtOnSet", .parent = state->module });
    ecs_query_t *q = ecs_query(world, {
        .terms = {{ .id = ecs_id(SetAtWritten) }},
        .flags = EcsQueryMatchDisabled | EcsQueryMatchEmptyTables
    });
    ecs_iter_t it = ecs_query_iter(world, q);
    while (ecs_query_next(&it)) {
        box_app_set_at_observe_table(world, state, it.table);
    }

    ecs_query_fini(q);
}

/** Delete the observers that record the writes to SetAt entities, when the world has no SetAt
 * entity left.
 *
 * @param world The world
 * @param state The state of the SetAt observers
 */
static void box_app_set_at_unobserve(
    ecs_world_t *world,
    box_app_set_at_t *state)
{
    ecs_entity_t scope = state->scope;
    state->scope = 0;
    ecs_vec_clear(&state->ids);
    if (scope) {
        ecs_delete(world, scope);
    }
}

/** Create the observers of the components of a new table with SetAtWritten, while the world has
 * SetAt entities. A table created before the first SetAt entity is covered when it is added.
 *
 * @param it The iterator of the observer
 */
static void BoxAppSetAtOnTable(
    ecs_iter_t *it)
{
    ecs_world_t *world = (ecs_world_t*)ecs_get_world(it->world);
    box_app_set_at_t *state = it->ctx;
    if (!ecs_is_fini(world) && state->scope) {
        box_app_set_at_observe_table(world, state, it->table);
    }
}

/** Add the non pair ids of a type to a list of ids.
 *
 * @param ids The list of ecs_id_t
 * @param type The type
 */
static void box_app_set_at_add_type(
    ecs_vec_t *ids,
    const ecs_type_t *type)
{
    int32_t i;
    for (i = 0; i < type->count; i ++) {
        ecs_id_t id = type->array[i];
        if (!ECS_IS_PAIR(id) && !box_app_set_at_has(ids, id)) {
            ecs_vec_append_t(NULL, ids, ecs_id_t)[0] = id;
        }
    }
}

static bool box_app_set_at_implied(
    const ecs_world_t *world,
    const ecs_type_t *type,
    ecs_id_t id,
    const ecs_type_info_t *ti,
    const void *value);

/** Check whether a component is one the engine computes and scripts do not write. One that
 * another component adds with With and that holds its constructed value is not ambiguous.
 *
 * @param id The component
 * @return Whether the component is computed
 */
static bool box_app_set_at_is_computed(
    ecs_id_t id)
{
    return id == ecs_id(MaterialId) || id == ecs_id(WorldTransform) ||
        id == ecs_id(WorldTransformVersion) || id == ecs_id(ProjectedBounds) ||
        id == ecs_id(LayoutBounds) || id == ecs_id(LayoutContent) ||
        id == ecs_id(TextBounds) || id == ecs_id(ActionState) ||
        id == ecs_id(TextEditStatus);
}

/** Warn, once per SetAt entity, when it had a component before SetAt was added that SetAt cannot
 * tell was written: another of its components adds it with With and it holds its constructed
 * value, as Position: {0, 0, 0} written before Rotation and SetAt. Such a component is not copied.
 *
 * Only components with reflection, which scripts can write, are reported.
 *
 * @param world The world
 * @param e The SetAt entity
 * @param before The type of the entity before SetAt was added
 */
static void box_app_set_at_warn(
    ecs_world_t *world,
    ecs_entity_t e,
    const ecs_type_t *before)
{
    const ecs_type_t *type = ecs_get_type(world, e);
    ecs_id_t ambiguous = 0;
    int32_t i;
    for (i = 0; i < before->count && type && !ambiguous; i ++) {
        ecs_id_t id = before->array[i];
        bool skip = ECS_IS_PAIR(id) || id == ecs_id(SetAt) || id == ecs_id(SetAtWritten) ||
            id == EcsDisabled || box_app_set_at_is_computed(id) || !ecs_get(world, id, EcsType);
        const ecs_type_info_t *ti = skip ? NULL : ecs_get_type_info(world, id);
        const void *value = ti ? ecs_get_id(world, e, id) : NULL;
        if (value && box_app_set_at_implied(world, type, id, ti, value)) {
            ambiguous = id;
        }
    }

    if (ambiguous) {
        char *path = ecs_get_path(world, e);
        char *component = ecs_get_path(world, ambiguous);
        ecs_warn("SetAt of '%s' cannot tell whether %s was written before it: write SetAt "
            "first in the body", path, component);
        ecs_os_free(component);
        ecs_os_free(path);
    }
}

/** Record the components a SetAt entity had before SetAt was added, as when a script body
 * writes SetAt after the other components.
 *
 * Count the SetAt entities: the first one added creates the observers of SetAtOnSet, the
 * last one removed or deleted deletes them.
 *
 * @param it The iterator of the observer
 */
static void BoxAppSetAtOnAddRemove(
    ecs_iter_t *it)
{
    ecs_world_t *world = (ecs_world_t*)ecs_get_world(it->world);
    box_app_set_at_t *state = it->ctx;
    bool add = !ecs_is_fini(world) && it->event == EcsOnAdd;
    if (!ecs_is_fini(world) && it->event == EcsOnRemove) {
        state->count -= it->count;
        if (state->count <= 0) {
            state->count = 0;
            box_app_set_at_unobserve(world, state);
        }
    } else if (add) {
        state->count += it->count;
        if (!state->scope) {
            box_app_set_at_observe(world, state);
        }
    }

    const ecs_type_t *before = add && it->other_table ? ecs_table_get_type(it->other_table) : NULL;
    int32_t i;
    for (i = 0; i < it->count && before; i ++) {
        SetAtWritten *w = ecs_get_mut(it->world, it->entities[i], SetAtWritten);
        if (w) {
            box_app_set_at_add_type(&w->before, before);
            box_app_set_at_warn(it->world, it->entities[i], before);
        }
    }
}

/** Check whether two values of a type are equal. A reflected struct is compared member by member,
 * so the padding between its members, such as after a bool, is not compared.
 *
 * @param world The world
 * @param type The type of the values
 * @param a The first value
 * @param b The second value
 * @param size The size of the values
 * @return Whether the values are equal
 */
static bool box_app_set_at_equal(
    const ecs_world_t *world,
    ecs_entity_t type,
    const void *a,
    const void *b,
    ecs_size_t size)
{
    const EcsStruct *st = ecs_get(world, type, EcsStruct);
    const ecs_member_t *members = st ? ecs_vec_first_t(&st->members, ecs_member_t) : NULL;
    int32_t count = st ? ecs_vec_count(&st->members) : 0;
    bool result = st || !ecs_os_memcmp(a, b, size);
    int32_t i;
    for (i = 0; i < count && result; i ++) {
        const ecs_member_t *m = &members[i];
        const ecs_type_info_t *ti = ecs_get_type_info(world, m->type);
        int32_t elements = m->count ? m->count : 1;
        int32_t e;
        for (e = 0; ti && e < elements && result; e ++) {
            ecs_size_t offset = m->offset + e * ti->size;
            result = box_app_set_at_equal(world, m->type,
                ECS_OFFSET(a, offset), ECS_OFFSET(b, offset), ti->size);
        }
    }

    return result;
}

/** Check whether a component holds the value it is constructed with.
 *
 * @param world The world
 * @param id The component
 * @param ti The type info of the component
 * @param value The value of the component
 * @return Whether value is the constructed value
 */
static bool box_app_set_at_constructed(
    const ecs_world_t *world,
    ecs_id_t id,
    const ecs_type_info_t *ti,
    const void *value)
{
    void *constructed = ecs_os_calloc(ti->size);
    if (ti->hooks.ctor) {
        ti->hooks.ctor(constructed, 1, ti);
    }

    bool result = box_app_set_at_equal(world, id, constructed, value, ti->size);
    if (ti->hooks.dtor) {
        ti->hooks.dtor(constructed, 1, ti);
    }

    ecs_os_free(constructed);

    return result;
}

/** Check whether a component a SetAt entity had before SetAt was added is one the engine
 * added: another of its components adds it through the With trait (a material component adds
 * MaterialId, Rotation adds Position) and it still holds the value it was constructed with.
 *
 * Only these components are compared by value: they were written, if at all, before the
 * entity had SetAt.
 *
 * @param world The world
 * @param type The type of the entity
 * @param id The component
 * @param ti The type info of the component
 * @param value The value of the component
 * @return Whether the component is not copied
 */
static bool box_app_set_at_implied(
    const ecs_world_t *world,
    const ecs_type_t *type,
    ecs_id_t id,
    const ecs_type_info_t *ti,
    const void *value)
{
    bool result = false;
    int32_t i;
    for (i = 0; i < type->count && !result; i ++) {
        ecs_id_t other = type->array[i];
        result = !ECS_IS_PAIR(other) && other != id && ecs_has_pair(world, other, EcsWith, id);
    }

    return result && box_app_set_at_constructed(world, id, ti, value);
}

/** Copy the components written to a SetAt entity to its target entity: the ones set since it
 * has SetAt, the ones it had before, except those the engine added, and the low id ones that no
 * longer hold their constructed value.
 *
 * A stage merge sets a low id component without OnSet when it had no OnSet hook or observer as
 * the stage queued the set (a light), with SetAt or in a later batch: such an unrecorded write
 * is copied when it differs from the constructed value.
 *
 * Pairs, tags, SetAt and the components only added are not copied. A high id component only
 * added may hold uninitialized memory, so it is not compared: it emits OnSet when written.
 *
 * @param world The world
 * @param from The entity with SetAt
 * @param to The entity that receives the values
 */
static void box_app_set_at_copy(
    ecs_world_t *world,
    ecs_entity_t from,
    ecs_entity_t to)
{
    const SetAtWritten *w = ecs_get(world, from, SetAtWritten);
    const ecs_type_t *type = ecs_get_type(world, from);
    int32_t i;
    for (i = 0; i < type->count && w; i ++) {
        ecs_id_t id = type->array[i];
        bool written = box_app_set_at_has(&w->written, id);
        bool before = !written && box_app_set_at_has(&w->before, id);
        const ecs_type_info_t *ti = !ECS_IS_PAIR(id) &&
            id != ecs_id(SetAt) && id != ecs_id(SetAtWritten)
                ? ecs_get_type_info(world, id) : NULL;
        const void *value = ti ? ecs_get_id(world, from, id) : NULL;
        if (value && (written ||
            (before && !box_app_set_at_implied(world, type, id, ti, value)) ||
            (!before && id < FLECS_HI_COMPONENT_ID &&
                !box_app_set_at_constructed(world, id, ti, value))))
        {
            ecs_set_id(world, to, id, (size_t)ti->size, value);
        }
    }
}

/** Set the values of the SetAt entities whose frame has come, then delete them.
 *
 * The entities are collected first, since setting the values and deleting the entities change
 * the tables the query iterates.
 *
 * @param it The iterator of the system
 */
static void BoxAppSetAt(
    ecs_iter_t *it)
{
    ecs_world_t *world = it->world;
    const AppStatus *status = ecs_singleton_get(world, AppStatus);
    int32_t frame = status ? status->frame : 0;
    ecs_vec_t due = {0};
    int32_t i, count;
    while (ecs_query_next(it)) {
        const SetAt *s = ecs_field(it, SetAt, 0);
        for (i = 0; i < it->count; i ++) {
            if (frame >= s[i].frame) {
                ecs_vec_append_t(NULL, &due, ecs_entity_t)[0] = it->entities[i];
            }
        }
    }

    count = ecs_vec_count(&due);
    for (i = 0; i < count; i ++) {
        ecs_entity_t e = ecs_vec_get_t(&due, ecs_entity_t, i)[0];
        ecs_entity_t to = ecs_get(world, e, SetAt)->entity;
        if (to && ecs_is_alive(world, to)) {
            box_app_set_at_copy(world, e, to);
        } else {
            char *name = ecs_get_path(world, e);
            ecs_err("SetAt of '%s' has no entity", name);
            ecs_os_free(name);
        }

        ecs_delete(world, e);
    }

    ecs_vec_fini_t(NULL, &due, ecs_entity_t);
}

/** Add a sample to a series of FrameTiming.
 *
 * @param series The series
 * @param value The sample
 */
static void box_app_series_add(
    box_app_series_t *series,
    double value)
{
    series->values[series->next] = value;
    series->next = (series->next + 1) % BOX_FRAME_WINDOW;
    if (series->count < BOX_FRAME_WINDOW) {
        series->count ++;
    }
}

/** Compute the range of a series.
 *
 * @param series The series
 * @param range The range to fill, zero without samples
 * @return The sum of the samples
 */
static double box_app_series_range(
    const box_app_series_t *series,
    FrameRange *range)
{
    double sum = 0;
    int32_t i;
    *range = (FrameRange){0};
    for (i = 0; i < series->count; i ++) {
        double v = series->values[i];
        range->min = !i || v < range->min ? v : range->min;
        range->max = !i || v > range->max ? v : range->max;
        sum += v;
    }

    range->mean = series->count ? sum / (double)series->count : 0;

    return sum;
}

/** Get the slot of a ring of FrameSamples, from a slot that a script may have set out of range.
 *
 * @param slot The slot
 * @return The slot in 0..BOX_FRAME_WINDOW - 1
 */
static int32_t box_frame_slot(
    int32_t slot)
{
    int32_t result = slot % BOX_FRAME_WINDOW;

    return result < 0 ? result + BOX_FRAME_WINDOW : result;
}

void box_frame_samples_add(
    FrameSamples *samples,
    double interval_ms)
{
    int32_t slot = box_frame_slot(samples->next);
    samples->interval[slot] = interval_ms;
    samples->next = box_frame_slot(slot + 1);
    if (samples->count < 0) {
        samples->count = 0;
    }

    if (samples->count < BOX_FRAME_WINDOW) {
        samples->count ++;
    }
}

double box_frame_sample(
    const FrameSamples *samples,
    int32_t age)
{
    int32_t count = samples->count < BOX_FRAME_WINDOW ? samples->count : BOX_FRAME_WINDOW;
    double result = 0;
    if (age >= 0 && age < count) {
        result = samples->interval[box_frame_slot(samples->next - 1 - age)];
    }

    return result;
}

/** Get the clock of the frame loop of a world.
 *
 * @param world The world
 * @return The clock, NULL when box.app is not imported
 */
static box_app_clock_t* box_app_clock(
    const ecs_world_t *world)
{
    ecs_entity_t e = ecs_lookup(world, BOX_APP_TIMING_SYSTEM);
    const ecs_system_t *system = e ? ecs_system_get(world, e) : NULL;

    return system ? system->ctx : NULL;
}

/** Record the timing of the frame that starts: its delta, the wall time since the previous one
 * and the presents, and publish the ranges of the recent frames in FrameTiming.
 *
 * The system is immediate, so FrameTiming and FrameSamples are set while the world is not
 * readonly: their OnSet runs at once and a reactive script that reads them, such as the fps
 * panel, can update its entities.
 *
 * @param it The iterator of the system
 */
static void BoxAppTiming(
    ecs_iter_t *it)
{
    box_app_clock_t *clock = it->ctx;
    const RenderStatus *render = ecs_id(RenderStatus)
        ? ecs_singleton_get(it->world, RenderStatus)
        : NULL;
    FrameTiming *timing = ecs_singleton_get_mut(it->world, FrameTiming);
    FrameSamples *samples = ecs_singleton_get_mut(it->world, FrameSamples);
    FrameRange counts;
    double now = box_app_wall_time();
    double delta = (double)ecs_get_world_info(it->world)->delta_time_raw * 1000.0;
    double interval = clock->begin > 0 ? (now - clock->begin) * 1000.0 : 0;
    float fps = box_app_fps(it->world);
    double target = fps > 0 ? 1000.0 / (double)fps : 0;
    bool late, dropped;
    clock->begin = now;
    box_app_stats(it->world, clock, now);
    if (!timing || interval <= 0) {
        goto done;
    }

    late = fabs(delta - interval) > BOX_FRAME_TOLERANCE_MS;
    dropped = target > 0 && interval > target * BOX_FRAME_DROPPED;
    box_app_series_add(&clock->delta, delta);
    box_app_series_add(&clock->interval, interval);
    if (samples && !samples->hold) {
        box_frame_samples_add(samples, interval);
        ecs_singleton_modified(it->world, FrameSamples);
    }

    box_app_series_add(&clock->error, fabs(delta - interval));
    box_app_series_add(&clock->late, late);
    box_app_series_add(&clock->dropped, dropped);
    if (render && clock->presented > 0 && render->presented != clock->presented) {
        box_app_series_add(&clock->present, render->present_ms);
    }

    clock->presented = render ? render->presented : 0;
    timing->frames = clock->delta.count;
    timing->target_ms = target;
    timing->vsync = render && render->vsync;
    timing->delta_ms = delta;
    timing->interval_ms = interval;
    box_app_series_range(&clock->delta, &timing->delta);
    box_app_series_range(&clock->interval, &timing->interval);
    box_app_series_range(&clock->error, &timing->error);
    box_app_series_range(&clock->present, &timing->present);
    timing->late = (int32_t)box_app_series_range(&clock->late, &counts);
    timing->dropped = (int32_t)box_app_series_range(&clock->dropped, &counts);
    timing->total ++;
    timing->total_late += late;
    timing->total_dropped += dropped;
    ecs_singleton_modified(it->world, FrameTiming);
done:
    return;
}

/** Serve the REST API, which includes the shell endpoints, on a port.
 *
 * The browser cannot listen on a port and has no threads for the server, so the web build
 * serves nothing.
 *
 * @param world The world
 * @param port The port
 */
static void box_app_serve(
    ecs_world_t *world,
    int32_t port)
{
#ifdef __EMSCRIPTEN__
    (void)world;
    (void)port;
#else
    box_app_clock_t *clock = box_app_clock(world);
    ECS_IMPORT(world, FlecsStats);
    ecs_enable(world, ecs_id(FlecsStats), false);
    ecs_measure_system_time(world, false);
    if (clock) {
        clock->serving = true;
        clock->requests = ecs_http_request_received_count;
    }

    ecs_singleton_set(world, EcsRest, { .port = (uint16_t)port });
#endif
}

char* box_app_locate(
    const char *path)
{
    char dir[4096];
    char *result = NULL;
    if (BOX_POSIX_ABSOLUTE(path) || !access(path, R_OK) || !getcwd(dir, sizeof(dir))) {
        goto done;
    }

    char *slash = NULL;
    do {
        result = flecs_asprintf("%s/%s", dir, path);
        if (!access(result, R_OK)) {
            goto done;
        }

        ecs_os_free(result);
        result = NULL;
        slash = strrchr(dir, '/');
        if (slash) {
            *slash = '\0';
        }
    } while (slash && dir[0]);

done:
    return result ? result : ecs_os_strdup(path);
}

/** Check the settings of a run and load its scene.
 *
 * ecs_script returns the entity of a managed script also when it fails to parse or evaluate. A
 * scene that fails to load is logged and the world still runs, so a scene that waits for
 * something that does not exist yet evaluates again once it does.
 *
 * The audio output opens here and nowhere else, so a world that imports box opens no device.
 *
 * @param world The world
 * @return 0 when the world may run, nonzero when it may not
 */
static int box_app_start(
    ecs_world_t *world)
{
    const App *app = ecs_singleton_get(world, App);
    const AppStatus *status = ecs_singleton_get(world, AppStatus);
    int result = -1;
    if (!app || !status) {
        ecs_err("box.app is not imported");
        goto done;
    }

    if (app->headless && app->frames <= 0 && app->timeout == 0 && !app->benchmark) {
        ecs_err("headless mode requires --frames, --timeout or --benchmark");
        goto done;
    }

    if (app->headless && !status->tmp_dir) {
        ecs_err("headless mode requires its temporary folder in %s", BOX_TMP_ROOT);
        goto done;
    }

    if (app->headless && !app->unguarded && box_app_guard(app->cpu_budget)) {
        goto done;
    }

    if (app->scene && app->scene[0]) {
        char *scene = box_app_locate(app->scene);
        ecs_trace("loading scene '%s'", app->scene);
        ecs_entity_t script = ecs_script(world, {
            .entity = ecs_new_from_path_w_sep(world, 0, app->scene, "/", "/"),
            .filename = scene
        });
        const EcsScript *loaded = script ? ecs_get(world, script, EcsScript) : NULL;
        box_app_clock(world)->scene = script;
        ecs_os_free(scene);
        if (!loaded || !loaded->script || loaded->error) {
            ecs_err("failed to load scene '%s'", app->scene);
        } else {
            ecs_trace("loaded scene '%s'", app->scene);
        }
    } else {
        ecs_trace("no scene specified");
    }

    ecs_trace("creating views%s", app->headless ? " (headless)" : "");
    if (box_app_views(world)) {
        goto done;
    }

    app = ecs_singleton_get(world, App);
    if (app->port > 0 && app->benchmark) {
        ecs_trace("not serving the REST API during a benchmark");
    } else if (app->port > 0) {
        ecs_trace("serving REST API on port %d", app->port);
        box_app_serve(world, app->port);
    }

    box_app_target_fps(world, box_app_fps(world));

    if (app->no_audio) {
        ecs_trace("audio disabled");
    } else {
        ecs_trace("opening audio output%s", app->headless ? " (headless)" : "");
    }

    box_audio_output_open(world, &(box_audio_output_desc_t){
        .headless = app->headless,
        .disabled = app->no_audio
    });
    result = 0;
done:
    return result;
}

#ifdef __EMSCRIPTEN__
/** Run a frame from the animation frame callback of the browser and end the loop when the
 * world quits. The target fps of flecs stays 0: with a box_app_fps cap, animation frames that
 * come before the next frame is due are skipped, so the frames match the cap without a sleep.
 *
 * @param arg The clock of the frame loop
 */
static void box_app_web_frame(
    void *arg)
{
    box_app_clock_t *clock = arg;
    ecs_world_t *world = clock->world;
    const App *app = ecs_singleton_get(world, App);
    float fps = box_app_fps(world);
    if (fps > 0) {
        double now = box_app_wall_time();
        double interval = 1.0 / (double)fps;
        if (now < clock->web_next - 0.002) {
            goto done;
        }

        clock->web_next = now - clock->web_next > interval
            ? now + interval
            : clock->web_next + interval;
    }

    if (!ecs_progress(world, app ? app->delta_time : 0)) {
        ecs_singleton_get_mut(world, AppStatus)->running = false;
        emscripten_cancel_main_loop();
    }
done:
    return;
}
#endif

/** Check how a run ended: with App.scene set the scene must be loaded, and with
 * App.fail_on_error no error may have been logged since the world was created.
 *
 * A scene that failed to load and loaded later, once what it waited for appeared, passes.
 *
 * @param world The world
 * @param clock The clock of the frame loop
 * @return 0 when the run passes, nonzero when it fails
 */
static int box_app_end(
    ecs_world_t *world,
    box_app_clock_t *clock)
{
    const App *app = ecs_singleton_get(world, App);
    AppStatus *status = ecs_singleton_get_mut(world, AppStatus);
    int result = 0;
    if (app->scene && app->scene[0]) {
        ecs_entity_t script = clock->scene;
        const EcsScript *loaded = script && ecs_is_alive(world, script)
            ? ecs_get(world, script, EcsScript) : NULL;
        if (!loaded || !loaded->script || loaded->error) {
            ecs_err("run ended with scene '%s' not loaded", app->scene);
            result = -1;
        }
    }

    if (box_app_benchmark_end(world)) {
        result = -1;
    }

    status->errors = box_app_errors(clock);
    if (app->fail_on_error && status->errors > 0) {
        ecs_err("run ended with %d error%s logged (--fail-on-error)",
            status->errors, status->errors == 1 ? "" : "s");
        result = -1;
    }

    return result;
}

int box_app_run(
    ecs_world_t *world)
{
    AppStatus *status;
    int result = box_app_start(world);
    if (result) {
        goto done;
    }

    status = ecs_singleton_get_mut(world, AppStatus);
    status->running = true;
    box_app_clock_t *clock = box_app_clock(world);
    clock->world = world;
    ecs_trace("running");
#ifdef __EMSCRIPTEN__
    emscripten_set_main_loop_arg(box_app_web_frame, clock, 0, true);
#else
    while (ecs_progress(world, box_app_frame_delta(world))) { }
    ecs_trace("stopped after %d frames", (int32_t)ecs_get_world_info(world)->frame_count_total);
#endif

    status = ecs_singleton_get_mut(world, AppStatus);
    status->running = false;
    result = box_app_end(world, clock);
done:
    return result;
}

void BoxAppImport(
    ecs_world_t *world)
{
    ECS_MODULE(world, BoxApp);

    ECS_META_COMPONENT(world, App);
    ECS_META_COMPONENT(world, FpsTarget);
    ecs_set_name_prefix(world, "App");
    ECS_META_COMPONENT(world, AppStatus);
    ecs_set_name_prefix(world, NULL);
    ECS_META_COMPONENT(world, FrameRange);
    ECS_META_COMPONENT(world, FrameTiming);
    ECS_META_COMPONENT(world, FrameSamples);
    ecs_set_hooks(world, FrameSamples, { .ctor = flecs_default_ctor });
    box_owned_hooks(world, App, BOX_OWNED_STR(App, scene), BOX_OWNED_STR(App, camera),
        BOX_OWNED_STR(App, out));
    box_owned_hooks(world, AppStatus, BOX_OWNED_STR(AppStatus, tmp_dir));
    ECS_META_COMPONENT(world, FileWatch);
    ECS_META_COMPONENT(world, FileWatchStatus);
    box_owned_hooks(world, FileWatchStatus, BOX_OWNED_STR(FileWatchStatus, last));
    ECS_META_COMPONENT(world, SetAt);
    ECS_COMPONENT_DEFINE(world, SetAtWritten);
    ecs_set_hooks(world, SetAtWritten, {
        .ctor = flecs_default_ctor,
        .dtor = box_app_set_at_written_dtor,
        .move = box_app_set_at_written_move,
        .copy = box_app_set_at_written_copy
    });
    ecs_add_pair(world, ecs_id(SetAt), EcsWith, EcsDisabled);
    ecs_add_pair(world, ecs_id(SetAt), EcsWith, ecs_id(SetAtWritten));

    box_audio_output_init(world);
    box_app_log_init(world);

    ecs_singleton_set(world, AppStatus, {0});
    ecs_singleton_set(world, FrameTiming, {0});
    ecs_singleton_add(world, FrameSamples);
    box_file_watch_init(world);
    box_app_assign_init(world);

    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "OnSet" }),
        .query.terms = {{ .id = ecs_id(App) }},
        .events = { EcsOnSet },
        .callback = BoxAppOnSet
    });

    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "FpsTargetOnSet" }),
        .query.terms = {{ .id = ecs_id(FpsTarget) }},
        .events = { EcsOnSet, EcsOnRemove },
        .callback = BoxAppFpsTargetOnSet
    });

    box_app_set_at_t *set_at = ecs_os_calloc_t(box_app_set_at_t);
    set_at->module = ecs_id(BoxApp);
    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "SetAtOnAdd" }),
        .query = {
            .terms = {{ .id = ecs_id(SetAt) }},
            .flags = EcsQueryMatchDisabled
        },
        .events = { EcsOnAdd, EcsOnRemove },
        .callback = BoxAppSetAtOnAddRemove,
        .ctx = set_at,
        .ctx_free = box_app_set_at_free
    });

    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "SetAtOnTable" }),
        .query = {
            .terms = {{ .id = ecs_id(SetAtWritten) }},
            .flags = EcsQueryMatchDisabled
        },
        .events = { EcsOnTableCreate },
        .callback = BoxAppSetAtOnTable,
        .ctx = set_at
    });

    box_app_clock_t *clock = box_app_clock_new();
    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "FrameTimingUpdate" }),
        .phase = EcsPreFrame,
        .run = BoxAppTiming,
        .ctx = clock,
        .ctx_free = box_app_clock_free,
        .immediate = true
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "SetAtUpdate" }),
        .query = {
            .terms = {{ .id = ecs_id(SetAt) }},
            .flags = EcsQueryMatchDisabled
        },
        .phase = EcsPreFrame,
        .run = BoxAppSetAt,
        .immediate = true
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "Frame" }),
        .phase = EcsPostFrame,
        .run = BoxAppFrame,
        .ctx = clock
    });

    box_app_benchmark_init(world);

    ecs_singleton_set(world, App, {
        .cpu_budget = 100,
        .port = BOX_APP_PORT
    });
}
