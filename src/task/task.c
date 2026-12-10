/**
 * @file task/task.c
 * @brief Registers the box.task module: the InProgressTask singleton, which the reports of the
 * work modules do in the background write on the main thread, and the JobGroup and Job entities,
 * which the counts of that work are written into at the start of a frame.
 */

#define BOX_TASK_IMPL
#include <box.h>
#include "../std/std.h"

/** The units of a group for one entity */
typedef struct box_task_job_t {
    ecs_entity_t target;    /**< The entity the units are for */
    ecs_entity_t entity;    /**< Its Job entity, 0 while it has none */
    int32_t submitted;      /**< Units submitted */
    int32_t finished;       /**< Units among them that finished, the failed ones included */
    int32_t failed;         /**< Units among them that failed */
    double started;         /**< AppStatus.elapsed when the first unit was submitted */
    double ended;           /**< AppStatus.elapsed when the last unit finished */
    char *error;            /**< Why the last unit that failed failed, NULL when none failed */
    bool dirty;             /**< Listed in the changed jobs of its group */
} box_task_job_t;

/** A kind of work and its units */
typedef struct box_task_group_t {
    ecs_entity_t entity;    /**< Its JobGroup entity */
    char *name;             /**< What the work is */
    bool blocking;          /**< The scene cannot be shown as intended until the work finishes */
    bool counted;           /**< Its units are counted with box_task_submit */
    bool running;           /**< Units are in flight */
    int32_t submitted;      /**< Units submitted since the group was last idle */
    int32_t finished;       /**< Units among them that finished, the failed ones included */
    int32_t failed;         /**< Units among them that failed */
    double started;         /**< AppStatus.elapsed when the first of the units was submitted */
    double ended;           /**< AppStatus.elapsed when the last of them finished */
    bool dirty;             /**< Listed in the changed groups */
    int32_t kept;           /**< Jobs kept for a failure */
    ecs_map_t jobs;         /**< Target to its box_task_job_t */
    ecs_vec_t changed;      /**< box_task_job_t*, jobs that changed since the last write */
} box_task_group_t;

/** The groups of a world */
typedef struct box_task_registry_t {
    ecs_entity_t scope;     /**< Entity the JobGroup entities are made under */
    ecs_vec_t groups;       /**< box_task_group_t*, in the order they were made */
    ecs_vec_t changed;      /**< box_task_group_t*, groups that changed since the last write */
} box_task_registry_t;

/** Private singleton that holds the groups of a world */
typedef struct TaskRegistry {
    box_task_registry_t *registry; /**< Freed when the world is deleted */
} TaskRegistry;

static ECS_COMPONENT_DECLARE(TaskRegistry);

/** Find a task of InProgressTask by name.
 *
 * @param tasks The tasks
 * @param name The name
 * @return Index of the entry, -1 when no task of the name is in progress
 */
static int32_t box_task_index(
    const InProgressTask *tasks,
    const char *name)
{
    int32_t i, result = -1;
    for (i = 0; i < tasks->count && result < 0; i ++) {
        if (!ecs_os_strcmp(tasks->tasks[i].name, name)) {
            result = i;
        }
    }

    return result;
}

/** Remove the entry of a task.
 *
 * @param tasks The tasks
 * @param index Index of the entry
 */
static void box_task_remove(
    InProgressTask *tasks,
    int32_t index)
{
    tasks->blocking -= tasks->tasks[index].blocking;
    ecs_os_free(tasks->tasks[index].name);
    tasks->count --;
    ecs_os_memmove_n(&tasks->tasks[index], &tasks->tasks[index + 1], InProgressTaskItem,
        tasks->count - index);
    tasks->tasks[tasks->count] = (InProgressTaskItem){0};
}

/** Add the entry of a new task after the tasks that started before it, the blocking ones
 * first.
 *
 * @param tasks The tasks, with fewer than BOX_TASK_MAX entries
 * @param name What the task is, copied
 * @param blocking The task blocks the scene
 * @return The entry
 */
static InProgressTaskItem* box_task_insert(
    InProgressTask *tasks,
    const char *name,
    bool blocking)
{
    int32_t index = blocking ? tasks->blocking : tasks->count;
    ecs_os_memmove_n(&tasks->tasks[index + 1], &tasks->tasks[index], InProgressTaskItem,
        tasks->count - index);
    tasks->tasks[index] = (InProgressTaskItem){
        .name = ecs_os_strdup(name),
        .blocking = blocking
    };
    tasks->count ++;
    tasks->blocking += blocking;

    return &tasks->tasks[index];
}

/** Write the entry of a task in InProgressTask when it changed.
 *
 * @param world The world or a stage
 * @param name What the task is
 * @param blocking The task blocks the scene
 * @param done Units of the task that finished
 * @param total Units of the task, 0 when unknown, BOX_TASK_END when it finished
 */
static void box_task_entry(
    ecs_world_t *world,
    const char *name,
    bool blocking,
    int32_t done,
    int32_t total)
{
    InProgressTask *tasks = world && name && ecs_id(InProgressTask)
        ? ecs_singleton_get_mut(world, InProgressTask)
        : NULL;
    InProgressTaskItem *item;
    int32_t index;
    if (!tasks) {
        goto done;
    }

    index = box_task_index(tasks, name);
    item = index >= 0 ? &tasks->tasks[index] : NULL;
    if (total == BOX_TASK_END) {
        if (item) {
            box_task_remove(tasks, index);
            ecs_singleton_modified(world, InProgressTask);
        }

        goto done;
    }

    total = total > 0 ? total : 0;
    done = done > 0 ? done : 0;
    if (item && item->blocking == blocking && item->done == done && item->total == total) {
        goto done;
    }

    if (item && item->blocking != blocking) {
        box_task_remove(tasks, index);
        item = NULL;
    }

    if (!item && tasks->count == BOX_TASK_MAX) {
        goto done;
    }

    if (!item) {
        item = box_task_insert(tasks, name, blocking);
    }

    item->done = done;
    item->total = total;
    ecs_singleton_modified(world, InProgressTask);
done:
    return;
}

/** Find the groups of a world.
 *
 * @param world The world or a stage
 * @return The groups, NULL without box.task
 */
static box_task_registry_t* box_task_registry(
    const ecs_world_t *world)
{
    const TaskRegistry *r = world && ecs_id(TaskRegistry)
        ? ecs_singleton_get(ecs_get_world(world), TaskRegistry)
        : NULL;

    return r ? r->registry : NULL;
}

/** Read the clock the JobGroup and Job times are on.
 *
 * @param world The world or a stage
 * @return AppStatus.elapsed, 0 without box.app
 */
static double box_task_now(
    const ecs_world_t *world)
{
    const AppStatus *status = ecs_id(AppStatus)
        ? ecs_singleton_get(ecs_get_world(world), AppStatus)
        : NULL;

    return status ? status->elapsed : 0;
}

/** Find a group by its entity.
 *
 * @param r The groups
 * @param entity The JobGroup entity
 * @return The group, NULL when the entity is not one
 */
static box_task_group_t* box_task_group_of(
    const box_task_registry_t *r,
    ecs_entity_t entity)
{
    box_task_group_t **groups = ecs_vec_first(&r->groups), *result = NULL;
    int32_t i, count = ecs_vec_count(&r->groups);
    for (i = 0; i < count && entity && !result; i ++) {
        if (groups[i]->entity == entity) {
            result = groups[i];
        }
    }

    return result;
}

/** Find a group by its name.
 *
 * @param r The groups
 * @param name What the work is
 * @return The group, NULL when there is none
 */
static box_task_group_t* box_task_group_find(
    const box_task_registry_t *r,
    const char *name)
{
    box_task_group_t **groups = ecs_vec_first(&r->groups), *result = NULL;
    int32_t i, count = ecs_vec_count(&r->groups);
    for (i = 0; i < count && !result; i ++) {
        if (!ecs_os_strcmp(groups[i]->name, name)) {
            result = groups[i];
        }
    }

    return result;
}

/** Find a group by its name, making it when there is none, through the main stage while the
 * world is read only.
 *
 * @param world The world or a stage
 * @param r The groups
 * @param name What the work is
 * @param blocking The work blocks the scene
 * @return The group
 */
static box_task_group_t* box_task_group_named(
    ecs_world_t *world,
    box_task_registry_t *r,
    const char *name,
    bool blocking)
{
    box_task_group_t *result = box_task_group_find(r, name);
    if (!result) {
        if (ecs_get_world(world) == world && ecs_stage_is_readonly(world)) {
            world = ecs_get_stage(world, 0);
        }

        result = ecs_os_calloc_t(box_task_group_t);
        result->name = ecs_os_strdup(name);
        result->blocking = blocking;
        result->entity = ecs_new(world);
        ecs_add_pair(world, result->entity, EcsChildOf, r->scope);
        ecs_map_init(&result->jobs, NULL);
        ecs_vec_init_t(NULL, &result->changed, box_task_job_t*, 0);
        ecs_set(world, result->entity, JobGroup, { .name = result->name,
            .blocking = blocking });
        *ecs_vec_append_t(NULL, &r->groups, box_task_group_t*) = result;
    }

    return result;
}

/** List a group as changed.
 *
 * @param r The groups
 * @param g The group
 */
static void box_task_group_changed(
    box_task_registry_t *r,
    box_task_group_t *g)
{
    if (!g->dirty) {
        g->dirty = true;
        *ecs_vec_append_t(NULL, &r->changed, box_task_group_t*) = g;
    }
}

/** List a job as changed, and its group.
 *
 * @param r The groups
 * @param g The group of the job
 * @param job The job
 */
static void box_task_job_changed(
    box_task_registry_t *r,
    box_task_group_t *g,
    box_task_job_t *job)
{
    if (!job->dirty) {
        job->dirty = true;
        *ecs_vec_append_t(NULL, &g->changed, box_task_job_t*) = job;
    }

    box_task_group_changed(r, g);
}

/** Free a job.
 *
 * @param job The job
 */
static void box_task_job_free(
    box_task_job_t *job)
{
    ecs_os_free(job->error);
    ecs_os_free(job);
}

/** Count the units of a group as submitted, starting it again when it was idle.
 *
 * @param g The group
 * @param count Units submitted
 * @param now The time
 */
static void box_task_group_submit(
    box_task_group_t *g,
    int32_t count,
    double now)
{
    if (!g->running) {
        g->running = true;
        g->submitted = 0;
        g->finished = 0;
        g->failed = 0;
        g->started = now;
        g->ended = 0;
    }

    g->submitted += count;
}

ecs_entity_t box_task_group(
    ecs_world_t *world,
    const char *name,
    bool blocking)
{
    box_task_registry_t *r = box_task_registry(world);

    return r && name ? box_task_group_named(world, r, name, blocking)->entity : 0;
}

void box_task_submit(
    ecs_world_t *world,
    ecs_entity_t group,
    ecs_entity_t target,
    int32_t count)
{
    box_task_registry_t *r = box_task_registry(world);
    box_task_group_t *g = r ? box_task_group_of(r, group) : NULL;
    box_task_job_t *job = NULL;
    double now;
    if (!g || count <= 0) {
        goto done;
    }

    now = box_task_now(world);
    g->counted = true;
    box_task_group_submit(g, count, now);
    box_task_group_changed(r, g);
    if (!target) {
        goto done;
    }

    job = ecs_map_get_deref(&g->jobs, box_task_job_t, target);
    if (!job) {
        job = ecs_os_calloc_t(box_task_job_t);
        job->target = target;
        ecs_map_insert_ptr(&g->jobs, target, job);
    }

    if (job->finished >= job->submitted) {
        g->kept -= job->failed > 0;
        job->submitted = 0;
        job->finished = 0;
        job->failed = 0;
        job->started = now;
        job->ended = 0;
        ecs_os_free(job->error);
        job->error = NULL;
    }

    job->submitted += count;
    box_task_job_changed(r, g, job);
done:
    return;
}

void box_task_finish(
    ecs_world_t *world,
    ecs_entity_t group,
    ecs_entity_t target,
    const char *error)
{
    box_task_registry_t *r = box_task_registry(world);
    box_task_group_t *g = r ? box_task_group_of(r, group) : NULL;
    box_task_job_t *job = NULL;
    double now;
    if (!g || !g->running) {
        goto done;
    }

    now = box_task_now(world);
    g->finished ++;
    g->failed += error != NULL;
    if (g->finished >= g->submitted) {
        g->running = false;
        g->ended = now;
    }

    box_task_group_changed(r, g);
    job = target ? ecs_map_get_deref(&g->jobs, box_task_job_t, target) : NULL;
    if (!job || job->finished >= job->submitted) {
        goto done;
    }

    job->finished ++;
    if (error) {
        job->failed ++;
        ecs_os_free(job->error);
        job->error = ecs_os_strdup(error);
    }

    if (job->finished >= job->submitted) {
        job->ended = now;
        g->kept += job->failed > 0;
    }

    box_task_job_changed(r, g, job);
done:
    return;
}

/** Count the units a report of a task gives in the group of its name, unless the group counts
 * its units with box_task_submit.
 *
 * @param world The world or a stage
 * @param name What the task is
 * @param blocking The task blocks the scene
 * @param done Units of the task that finished
 * @param total Units of the task, 0 when unknown, BOX_TASK_END when it finished
 */
static void box_task_mirror(
    ecs_world_t *world,
    const char *name,
    bool blocking,
    int32_t done,
    int32_t total)
{
    box_task_registry_t *r = box_task_registry(world);
    box_task_group_t *g = NULL;
    if (!r || !name || (total == BOX_TASK_END && !box_task_group_find(r, name))) {
        goto done;
    }

    g = box_task_group_named(world, r, name, blocking);
    if (g->counted) {
        goto done;
    }

    if (total == BOX_TASK_END) {
        if (g->running) {
            g->running = false;
            g->finished = g->submitted;
            g->ended = box_task_now(world);
            box_task_group_changed(r, g);
        }

        goto done;
    }

    done = done > 0 ? done : 0;
    total = total > done ? total : done;
    if (g->running && g->finished == done && g->submitted == total &&
        g->blocking == blocking)
    {
        goto done;
    }

    box_task_group_submit(g, 0, box_task_now(world));
    g->blocking = blocking;
    g->submitted = total;
    g->finished = done;
    box_task_group_changed(r, g);
done:
    return;
}

void box_task_report(
    ecs_world_t *world,
    const char *name,
    bool blocking,
    int32_t done,
    int32_t total)
{
    box_task_entry(world, name, blocking, done, total);
    box_task_mirror(world, name, blocking, done, total);
}

const InProgressTaskItem* box_task_find(
    const InProgressTask *tasks,
    const char *name)
{
    int32_t index = tasks && name ? box_task_index(tasks, name) : -1;

    return index >= 0 ? &tasks->tasks[index] : NULL;
}

/** Write a job into its Job entity, made when the job has none, or delete the entity when the
 * units of the job finished and none failed, which forgets the job.
 *
 * The job is forgotten before its entity is deleted and its value is copied before it is set,
 * as the observers of the write may count units again.
 *
 * @param world The world
 * @param g The group of the job
 * @param job The job
 */
static void box_task_job_write(
    ecs_world_t *world,
    box_task_group_t *g,
    box_task_job_t *job)
{
    bool running = job->finished < job->submitted;
    ecs_entity_t e = job->entity;
    job->dirty = false;
    if (running || job->failed) {
        Job value = {
            .target = job->target,
            .state = running ? JobRunning : JobFailed,
            .submitted = job->submitted,
            .finished = job->finished,
            .failed = job->failed,
            .started = job->started,
            .ended = job->ended,
            .error = job->error
        };

        if (!e) {
            e = job->entity = ecs_new_w_pair(world, EcsChildOf, g->entity);
        }

        value.error = ecs_os_strdup(value.error);
        ecs_set_ptr(world, e, Job, &value);
        ecs_os_free(value.error);
    } else {
        ecs_map_remove(&g->jobs, job->target);
        box_task_job_free(job);
        if (e) {
            ecs_delete(world, e);
        }
    }
}

/** Forget the jobs of a group kept for a failure whose entity was deleted.
 *
 * @param world The world
 * @param r The groups
 * @param g The group
 */
static void box_task_sweep(
    ecs_world_t *world,
    box_task_registry_t *r,
    box_task_group_t *g)
{
    ecs_map_iter_t it = ecs_map_iter(&g->jobs);
    while (ecs_map_next(&it)) {
        box_task_job_t *job = ecs_map_ptr(&it);
        if (job->failed && job->finished >= job->submitted && !job->dirty &&
            !ecs_is_alive(world, job->target))
        {
            job->failed = 0;
            g->kept --;
            box_task_job_changed(r, g, job);
        }
    }
}

/** Write the groups and the jobs that changed since the last frame into their entities.
 *
 * @param it The iterator of the system
 */
static void BoxTaskWrite(
    ecs_iter_t *it)
{
    ecs_world_t *world = it->world;
    box_task_registry_t *r = it->ctx;
    box_task_group_t **groups = ecs_vec_first(&r->groups);
    int32_t i, j, count = ecs_vec_count(&r->groups);
    for (i = 0; i < count; i ++) {
        if (groups[i]->kept) {
            box_task_sweep(world, r, groups[i]);
        }
    }

    ecs_vec_t changed = r->changed;
    ecs_vec_init_t(NULL, &r->changed, box_task_group_t*, 0);
    groups = ecs_vec_first(&changed);
    count = ecs_vec_count(&changed);
    for (i = 0; i < count; i ++) {
        box_task_group_t *g = groups[i];
        ecs_vec_t jobs = g->changed;
        int32_t job_count = ecs_vec_count(&jobs);
        ecs_vec_init_t(NULL, &g->changed, box_task_job_t*, 0);
        g->dirty = false;
        for (j = 0; j < job_count; j ++) {
            box_task_job_write(world, g, ecs_vec_get_t(&jobs, box_task_job_t*, j)[0]);
        }

        ecs_vec_fini_t(NULL, &jobs, box_task_job_t*);
        ecs_set(world, g->entity, JobGroup, {
            .name = g->name,
            .blocking = g->blocking,
            .state = g->running ? JobRunning : g->failed ? JobFailed : JobFinished,
            .submitted = g->submitted,
            .finished = g->finished,
            .failed = g->failed,
            .started = g->started,
            .ended = g->ended
        });
    }

    ecs_vec_fini_t(NULL, &changed, box_task_group_t*);
}

/** A Job the jobs function lists, with the time it is ordered by */
typedef struct box_task_listed_t {
    ecs_entity_t entity;    /**< The Job entity */
    double time;            /**< When it started, or minus when it ended */
} box_task_listed_t;

/** Order the Jobs the jobs function lists by their time.
 *
 * @param ptr_a The first Job
 * @param ptr_b The second Job
 * @return Less than zero when the first comes first, more than zero when the second does
 */
static int box_task_listed_compare(
    const void *ptr_a,
    const void *ptr_b)
{
    const box_task_listed_t *a = ptr_a, *b = ptr_b;
    int result = (a->time > b->time) - (a->time < b->time);
    if (!result) {
        result = (a->entity > b->entity) - (a->entity < b->entity);
    }

    return result;
}

/** The box.task.jobs function: the Job children of a group that are running, oldest first, or
 * that ended, newest first, at most limit of them. A reactive script calls it again when a Job
 * is made, changed or deleted.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The group, whether to list running Jobs and the limit
 * @param result Receives the Job entities
 */
static void box_task_jobs_fn(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    ecs_world_t *world = ctx->world;
    ecs_entity_t group = *(ecs_entity_t*)argv[0].ptr;
    bool running = *(bool*)argv[1].ptr;
    int32_t i, count, limit = *(int32_t*)argv[2].ptr;
    ecs_vec_t *found = result->ptr, listed;
    (void)argc;
    ecs_function_read_has(ctx, 0, ecs_id(Job));
    ecs_function_read(ctx, 0, ecs_id(Job));
    if (!group || limit <= 0 || !ecs_is_alive(world, group)) {
        goto done;
    }

    ecs_vec_init_t(NULL, &listed, box_task_listed_t, 0);
    ecs_iter_t it = ecs_children(world, group);
    while (ecs_children_next(&it)) {
        for (i = 0; i < it.count; i ++) {
            const Job *job = ecs_get(world, it.entities[i], Job);
            if (job && (job->state == JobRunning) == running) {
                *ecs_vec_append_t(NULL, &listed, box_task_listed_t) = (box_task_listed_t){
                    .entity = it.entities[i],
                    .time = running ? job->started : -job->ended
                };
            }
        }
    }

    count = ecs_vec_count(&listed);
    if (count > 1) {
        qsort(ecs_vec_first(&listed), (size_t)count, sizeof(box_task_listed_t),
            box_task_listed_compare);
    }

    for (i = 0; i < count && i < limit; i ++) {
        *ecs_vec_append_t(NULL, found, ecs_entity_t) =
            ecs_vec_get_t(&listed, box_task_listed_t, i)->entity;
    }

    ecs_vec_fini_t(NULL, &listed, box_task_listed_t);
done:
    return;
}

/** Free the groups of a world.
 *
 * @param world The world
 * @param ctx The groups
 */
static void box_task_fini(
    ecs_world_t *world,
    void *ctx)
{
    box_task_registry_t *r = ctx;
    box_task_group_t **groups = ecs_vec_first(&r->groups);
    int32_t i, count = ecs_vec_count(&r->groups);
    (void)world;
    for (i = 0; i < count; i ++) {
        ecs_map_iter_t it = ecs_map_iter(&groups[i]->jobs);
        while (ecs_map_next(&it)) {
            box_task_job_free(ecs_map_ptr(&it));
        }

        ecs_map_fini(&groups[i]->jobs);
        ecs_vec_fini_t(NULL, &groups[i]->changed, box_task_job_t*);
        ecs_os_free(groups[i]->name);
        ecs_os_free(groups[i]);
    }

    ecs_vec_fini_t(NULL, &r->groups, box_task_group_t*);
    ecs_vec_fini_t(NULL, &r->changed, box_task_group_t*);
    ecs_os_free(r);
}

/** Install the owned hooks of InProgressTask, listing the name of every entry so the hooks
 * follow the shape of the struct.
 *
 * @param world The world
 */
static void box_task_hooks(
    ecs_world_t *world)
{
    const InProgressTask *tasks = NULL;
    int32_t count = (int32_t)(sizeof(tasks->tasks) / sizeof(tasks->tasks[0]));
    box_owned_t owned[BOX_TASK_MAX];
    int32_t i;
    ecs_assert(count == BOX_TASK_MAX, ECS_INTERNAL_ERROR, NULL);
    for (i = 0; i < count; i ++) {
        owned[i] = (box_owned_t){ (ecs_size_t)offsetof(InProgressTask, tasks) +
            ECS_SIZEOF(InProgressTaskItem) * i + (ecs_size_t)offsetof(InProgressTaskItem, name) };
    }

    box_types_owned_hooks(world, ecs_id(InProgressTask), owned, count);
}

void BoxTaskImport(
    ecs_world_t *world)
{
    ECS_MODULE(world, BoxTask);
    ECS_IMPORT(world, BoxTypes);

    ECS_META_COMPONENT(world, InProgressTaskItem);
    box_owned_hooks(world, InProgressTaskItem, BOX_OWNED_STR(InProgressTaskItem, name));
    ECS_META_COMPONENT(world, InProgressTask);
    ecs_add_id(world, ecs_id(InProgressTask), RuntimeState);
    box_task_hooks(world);
    ecs_singleton_set(world, InProgressTask, {0});

    ECS_COMPONENT_DEFINE(world, TaskRegistry);
    ECS_META_COMPONENT(world, JobState);
    ECS_META_COMPONENT(world, JobGroup);
    box_owned_hooks(world, JobGroup, BOX_OWNED_STR(JobGroup, name));
    ecs_add_id(world, ecs_id(JobGroup), RuntimeState);
    ECS_META_COMPONENT(world, Job);
    box_owned_hooks(world, Job, BOX_OWNED_STR(Job, error));
    ecs_add_id(world, ecs_id(Job), RuntimeState);

    box_task_registry_t *r = ecs_os_calloc_t(box_task_registry_t);
    r->scope = ecs_entity(world, { .name = "groups" });
    ecs_vec_init_t(NULL, &r->groups, box_task_group_t*, 0);
    ecs_vec_init_t(NULL, &r->changed, box_task_group_t*, 0);
    ecs_singleton_set(world, TaskRegistry, { .registry = r });
    ecs_atfini(world, box_task_fini, r);

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "Write" }),
        .phase = EcsPostLoad,
        .run = BoxTaskWrite,
        .ctx = r,
        .immediate = true
    });

    ecs_function(world, {
        .name = "jobs",
        .parent = ecs_get_scope(world),
        .return_type = flecs_script_vector_type(world, ecs_id(ecs_entity_t)),
        .params = {
            { .name = "group", .type = ecs_id(ecs_entity_t) },
            { .name = "running", .type = ecs_id(ecs_bool_t) },
            { .name = "limit", .type = ecs_id(ecs_i32_t) }
        },
        .callback = box_task_jobs_fn,
        .reactive = true
    });
}
