/**
 * @file jobs/jobs.c
 * @brief Registers the box.jobs module, its worker pool and the systems that finish jobs.
 */

#include "jobs.h"
#include "../app/load.h"
#include "../posix.h"

/** Seconds a headless frame sleeps between two looks at the work of the groups */
#define BOX_JOBS_WAIT_SLEEP (0.001)

/** A job from submission until its completion ran */
typedef struct box_job_t {
    box_job_desc_t desc;            /**< What to run */
    struct box_job_t *next;         /**< Next job of its group in submission order, or on the
                                     *   free list */
    struct box_job_t *next_pending; /**< Next job waiting for a worker */
    uint32_t request;               /**< Request of the entity of the job it belongs to */
    bool done;                      /**< The work finished */
    bool cancelled;                 /**< A newer request or a cancel replaced the request of
                                     *   the job before a worker took it, so its work is
                                     *   skipped, guarded by lock */
} box_job_t;

/** A group of jobs: its jobs in flight and the requests of their entities */
typedef struct box_jobs_group_t {
    box_job_group_desc_t desc;      /**< The group, read only */
    box_job_t *head;                /**< Oldest job that did not complete, guarded by lock */
    box_job_t *tail;                /**< Newest job that did not complete, guarded by lock */
    int32_t working;                /**< Jobs whose work did not finish, guarded by lock */
    int32_t count;                  /**< Jobs that did not complete, main thread */
    ecs_map_t requests;             /**< Entity to its request in the low and its jobs in
                                     *   flight in the high 32 bits, main thread */
    int32_t task_done;              /**< Jobs completed since the group was last idle, main
                                     *   thread */
    int32_t task_total;             /**< Jobs submitted since the group was last idle */
    ecs_entity_t task_group;        /**< JobGroup of the task, 0 without a task */
} box_jobs_group_t;

typedef struct box_jobs_t box_jobs_t;

/** A worker thread of a pool and the seconds it worked */
typedef struct box_jobs_worker_t {
    box_jobs_t *jobs;             /**< The pool */
    box_load_clock_t clock;       /**< Busy while the worker runs a job */
} box_jobs_worker_t;

/** Worker pool of one world; every field after workers_of is guarded by lock */
struct box_jobs_t {
    ecs_os_mutex_t lock;          /**< Guards the queues and flags */
    ecs_os_cond_t wake;           /**< Signalled when work arrives or the pool stops */
    ecs_os_thread_t *threads;     /**< Worker threads */
    box_jobs_worker_t *workers_of; /**< State of every worker thread */
    int32_t thread_count;         /**< Number of worker threads, 0 runs jobs inline */
    int32_t workers;              /**< Configured worker count or BOX_JOBS_AUTO */
    bool started;                 /**< The workers were started */
    bool quit;                    /**< Workers exit when they see this */
    box_jobs_group_t *groups;     /**< Groups, the default group first */
    int32_t group_count;          /**< Number of groups */
    box_job_t *pending_head;      /**< Oldest job waiting for a worker */
    box_job_t *pending_tail;      /**< Newest job waiting for a worker */
    box_job_t *free_list;         /**< Jobs that can be reused */
    int32_t count;                /**< Jobs that did not complete */
    int32_t running;              /**< Jobs taken for work whose done flag is not set */
    bool completing;              /**< A completion runs, main thread */
    char *failure;                /**< Why the job whose completion runs failed, main thread */
};

/** Private singleton that holds the pool of a world */
typedef struct JobPool {
    box_jobs_t *jobs; /**< Freed when the world is deleted */
} JobPool;

static ECS_COMPONENT_DECLARE(JobPool);

/** Take the oldest job that waits for a worker.
 *
 * @param jobs The pool, locked
 * @return The job, or NULL when none is waiting
 */
static box_job_t* box_jobs_take(
    box_jobs_t *jobs)
{
    box_job_t *result = jobs->pending_head;
    if (result) {
        jobs->pending_head = result->next_pending;
        if (!jobs->pending_head) {
            jobs->pending_tail = NULL;
        }

        result->next_pending = NULL;
        jobs->running ++;
    }

    return result;
}

/** Run jobs until the pool stops.
 *
 * @param arg The worker
 * @return NULL
 */
static void* box_jobs_worker(
    void *arg)
{
    box_jobs_worker_t *worker = arg;
    box_jobs_t *jobs = worker->jobs;
    box_load_bind(&worker->clock);
    ecs_os_mutex_lock(jobs->lock);
    while (!jobs->quit) {
        box_job_t *job = box_jobs_take(jobs);
        if (job) {
            bool cancelled = job->cancelled;
            ecs_os_mutex_unlock(jobs->lock);
            if (!cancelled) {
                box_load_clock_enter(&worker->clock, BOX_LOAD_BUSY);
                job->desc.work(job->desc.ctx);
                box_load_clock_enter(&worker->clock, BOX_LOAD_IDLE);
            }

            ecs_os_mutex_lock(jobs->lock);
            job->done = true;
            jobs->running --;
            jobs->groups[job->desc.group].working --;
        } else {
            ecs_os_cond_wait(jobs->wake, jobs->lock);
        }
    }

    ecs_os_mutex_unlock(jobs->lock);
    box_load_bind(NULL);

    return NULL;
}

/** Count the online cores of the machine.
 *
 * @return Number of cores, at least 1
 */
static int32_t box_jobs_cores(void)
{
    long result = sysconf(_SC_NPROCESSORS_ONLN);
    if (result < 1) {
        result = 1;
    }

    return (int32_t)result;
}

/** Decide how many workers a world gets.
 *
 * @param world The world
 * @param jobs The pool
 * @return Number of worker threads, 0 to run jobs inline
 */
static int32_t box_jobs_thread_count(
    const ecs_world_t *world,
    const box_jobs_t *jobs)
{
    int32_t result = jobs->workers;
#ifdef __EMSCRIPTEN__
    result = 0;
#else
    if (result == BOX_JOBS_AUTO) {
        const App *app = ecs_singleton_get(world, App);
        float budget = 0;
        if (app && app->headless && !app->unpaced && !app->benchmark) {
            budget = app->cpu_budget;
        }

        result = box_jobs_worker_count(box_jobs_cores(), budget);
    }
#endif

    return result;
}

/** Start the workers of a pool.
 *
 * @param world The world
 * @param jobs The pool
 */
static void box_jobs_start(
    const ecs_world_t *world,
    box_jobs_t *jobs)
{
    int32_t i, count = box_jobs_thread_count(world, jobs);
    jobs->started = true;
    jobs->thread_count = count;
    if (count) {
        jobs->threads = ecs_os_calloc_n(ecs_os_thread_t, count);
        jobs->workers_of = ecs_os_calloc_n(box_jobs_worker_t, count);
    }

    for (i = 0; i < count; i ++) {
        jobs->workers_of[i].jobs = jobs;
        box_load_clock_init(&jobs->workers_of[i].clock);
        jobs->threads[i] = ecs_os_thread_new(box_jobs_worker, &jobs->workers_of[i]);
    }
}

/** Stop the workers and free the pool, freeing the context of every job that did not
 * complete.
 *
 * @param world The world
 * @param ctx The pool
 */
static void box_jobs_fini(
    ecs_world_t *world,
    void *ctx)
{
    box_jobs_t *jobs = ctx;
    box_job_t *job, *next;
    int32_t i;
    (void)world;

    ecs_os_mutex_lock(jobs->lock);
    jobs->quit = true;
    ecs_os_cond_broadcast(jobs->wake);
    ecs_os_mutex_unlock(jobs->lock);

    for (i = 0; i < jobs->thread_count; i ++) {
        ecs_os_thread_join(jobs->threads[i]);
        box_load_clock_fini(&jobs->workers_of[i].clock);
    }

    for (i = 0; i < jobs->group_count; i ++) {
        for (job = jobs->groups[i].head; job; job = next) {
            next = job->next;
            if (job->desc.ctx_free) {
                job->desc.ctx_free(job->desc.ctx);
            }

            ecs_os_free(job);
        }

        ecs_map_fini(&jobs->groups[i].requests);
    }

    for (job = jobs->free_list; job; job = next) {
        next = job->next;
        ecs_os_free(job);
    }

    ecs_os_free(jobs->failure);
    ecs_os_free(jobs->groups);
    ecs_os_free(jobs->threads);
    ecs_os_free(jobs->workers_of);
    ecs_os_cond_free(jobs->wake);
    ecs_os_mutex_free(jobs->lock);
    ecs_os_free(jobs);
}

/** Find the pool of a world.
 *
 * @param world The world or a stage
 * @return The pool, or NULL when box.jobs is not imported
 */
static box_jobs_t* box_jobs_get(
    const ecs_world_t *world)
{
    const JobPool *pool = NULL;
    box_jobs_t *result = NULL;
    if (ecs_id(JobPool)) {
        pool = ecs_singleton_get(ecs_get_world(world), JobPool);
    }

    if (pool) {
        result = pool->jobs;
    }

    return result;
}

/** Run the queued work of a pool without workers, as the browser build does.
 *
 * @param it The iterator of the system
 */
static void BoxJobsInline(
    ecs_iter_t *it)
{
    box_jobs_t *jobs = it->ctx;
    box_job_t *job;
    if (jobs->thread_count) {
        goto done;
    }

    ecs_os_mutex_lock(jobs->lock);
    while ((job = box_jobs_take(jobs))) {
        bool cancelled = job->cancelled;
        ecs_os_mutex_unlock(jobs->lock);
        if (!cancelled) {
            job->desc.work(job->desc.ctx);
        }

        ecs_os_mutex_lock(jobs->lock);
        job->done = true;
        jobs->running --;
        jobs->groups[job->desc.group].working --;
    }

    ecs_os_mutex_unlock(jobs->lock);
done:
    return;
}

/** Warn that a headless frame stopped waiting for the work of a group.
 *
 * @param world The world
 * @param group The group
 * @param working Jobs of the group whose work did not finish
 * @param waited Seconds the frame waited
 */
static void box_jobs_warn(
    ecs_world_t *world,
    const box_jobs_group_t *group,
    int32_t working,
    double waited)
{
    if (group->desc.warn) {
        group->desc.warn(world, working, waited);
    } else {
        ecs_warn("headless %s wait timed out after %.1f s: %d job(s) in flight",
            group->desc.name ? group->desc.name : "job", waited, working);
    }
}

/** In a headless run without async loads, wait for the work of the groups that ask for it, so
 * their completions run in this frame as they would have on a machine that keeps up. A group
 * that is not done by its timeout is warned about and no longer waited for in this frame.
 *
 * @param world The world
 * @param jobs The pool
 */
static void box_jobs_wait(
    ecs_world_t *world,
    box_jobs_t *jobs)
{
    const App *app = ecs_singleton_get(world, App);
    bool timed_out[BOX_JOBS_MAX_GROUPS] = {0};
    int32_t working[BOX_JOBS_MAX_GROUPS];
    ecs_time_t start = {0};
    int32_t i;
    bool busy = true;
    if (!app || !app->headless || app->async_loads || !jobs->thread_count) {
        goto done;
    }

    ecs_time_measure(&start);
    while (busy) {
        ecs_time_t now = start;
        double waited = ecs_time_measure(&now);
        busy = false;
        ecs_os_mutex_lock(jobs->lock);
        for (i = 0; i < jobs->group_count; i ++) {
            working[i] = jobs->groups[i].working;
        }

        ecs_os_mutex_unlock(jobs->lock);
        for (i = 0; i < jobs->group_count; i ++) {
            const box_jobs_group_t *group = &jobs->groups[i];
            if (timed_out[i] || !working[i] || group->desc.headless_wait <= 0) {
                continue;
            }

            if (waited > group->desc.headless_wait) {
                timed_out[i] = true;
                box_jobs_warn(world, group, working[i], waited);
            } else {
                busy = true;
            }
        }

        if (busy) {
            ecs_sleepf(BOX_JOBS_WAIT_SLEEP);
        }
    }

done:
    return;
}

/** Take the leading run of jobs of a group whose work finished.
 *
 * @param group The group, with the pool locked
 * @param first Receives the first job of the run
 * @return The last job of the run, NULL when the oldest job did not finish
 */
static box_job_t* box_jobs_finished(
    box_jobs_group_t *group,
    box_job_t **first)
{
    box_job_t *job, *last = NULL;
    *first = group->head;
    for (job = group->head; job && job->done; job = job->next) {
        last = job;
    }

    if (last) {
        group->head = last->next;
        if (!group->head) {
            group->tail = NULL;
        }

        last->next = NULL;
    }

    return last;
}

/** Whether a newer request replaced the request of a job, which forgets the job.
 *
 * @param world The world
 * @param jobs The pool
 * @param job The job
 * @return Whether the completion of the job is skipped
 */
static bool box_jobs_stale(
    ecs_world_t *world,
    box_jobs_t *jobs,
    const box_job_t *job)
{
    ecs_entity_t e = job->desc.entity;
    box_jobs_group_t *group = &jobs->groups[job->desc.group];
    box_jobs_group_t *owner = &jobs->groups[group->desc.requests];
    uint64_t *request;
    bool result = false;
    if (!e) {
        goto done;
    }

    request = ecs_map_get(&owner->requests, e);
    result = !request || (uint32_t)*request != job->request || !ecs_is_alive(world, e);
    if (request && (*request >> 32) > 1) {
        *request -= (uint64_t)1 << 32;
    } else if (request) {
        ecs_map_remove(&owner->requests, e);
    }

done:
    return result;
}

/** Run the completion of a job, unless a newer request replaced it, after watching the file
 * its work read.
 *
 * @param world The world
 * @param jobs The pool
 * @param job The job
 */
static void box_jobs_complete(
    ecs_world_t *world,
    box_jobs_t *jobs,
    box_job_t *job)
{
    const box_jobs_group_t *group = &jobs->groups[job->desc.group];
    const box_job_file_t *file = job->desc.file;
    if (box_jobs_stale(world, jobs, job)) {
        goto done;
    }

    if (file && file->path && group->desc.watch && job->desc.entity) {
        box_file_watch_clear(world, group->desc.watch, job->desc.entity);
        box_file_watch_add(world, group->desc.watch, job->desc.entity, file->path,
            &file->stamp);
    }

    if (job->desc.complete) {
        jobs->completing = true;
        job->desc.complete(world, job->desc.ctx);
        jobs->completing = false;
    }

done:
    if (group->task_group) {
        box_task_finish(world, group->task_group,
            job->desc.target ? job->desc.target : job->desc.entity, jobs->failure);
    }

    ecs_os_free(jobs->failure);
    jobs->failure = NULL;
    if (job->desc.ctx_free) {
        job->desc.ctx_free(job->desc.ctx);
    }
}

/** Run the completions of finished jobs, in submission order within each group: a group
 * stops at its first job whose work did not finish. Report the jobs in flight of the groups
 * with a task.
 *
 * @param it The iterator of the system
 */
static void BoxJobsComplete(
    ecs_iter_t *it)
{
    box_jobs_t *jobs = it->ctx;
    box_job_t *first[BOX_JOBS_MAX_GROUPS], *last[BOX_JOBS_MAX_GROUPS], *job, *next;
    int32_t i, count = 0;

    box_jobs_wait(it->world, jobs);
    ecs_os_mutex_lock(jobs->lock);
    for (i = 0; i < jobs->group_count; i ++) {
        last[i] = box_jobs_finished(&jobs->groups[i], &first[i]);
    }

    ecs_os_mutex_unlock(jobs->lock);
    for (i = 0; i < jobs->group_count; i ++) {
        for (job = last[i] ? first[i] : NULL; job; job = job->next) {
            box_jobs_complete(it->world, jobs, job);
            jobs->groups[i].count --;
            jobs->groups[i].task_done ++;
            count ++;
        }
    }

    ecs_os_mutex_lock(jobs->lock);
    for (i = 0; i < jobs->group_count; i ++) {
        for (job = last[i] ? first[i] : NULL; job; job = next) {
            next = job->next;
            job->next = jobs->free_list;
            jobs->free_list = job;
        }
    }

    jobs->count -= count;
    ecs_os_mutex_unlock(jobs->lock);
    for (i = 0; i < jobs->group_count; i ++) {
        box_jobs_group_t *group = &jobs->groups[i];
        if (!group->desc.task || !group->task_total) {
            continue;
        }

        box_task_report(it->world, group->desc.task, group->desc.blocking, group->task_done,
            group->count ? group->task_total : BOX_TASK_END);
        if (!group->count) {
            group->task_done = 0;
            group->task_total = 0;
        }
    }
}

int32_t box_jobs_worker_count(
    int32_t cores,
    float cpu_budget)
{
    int32_t result = cores - BOX_JOBS_RESERVED_CORES;
    if (cpu_budget > 0) {
        int32_t budget = (int32_t)(cpu_budget / 100.0f) - 1;
        if (budget < result) {
            result = budget;
        }
    }

    if (result < 1) {
        result = 1;
    }

    if (result > BOX_JOBS_MAX_WORKERS) {
        result = BOX_JOBS_MAX_WORKERS;
    }

    return result;
}

/** Mark the jobs of an entity that wait for a worker cancelled, in every group that takes its
 * requests from a group, so that their work is skipped. Call with the lock held.
 *
 * @param jobs The pool
 * @param owner The group the jobs take their requests from
 * @param entity The entity
 */
static void box_jobs_cancel_entity(
    box_jobs_t *jobs,
    int32_t owner,
    ecs_entity_t entity)
{
    int32_t i;
    for (i = 0; i < jobs->group_count; i ++) {
        box_job_t *job = jobs->groups[i].head;
        while (job && jobs->groups[i].desc.requests == owner) {
            if (job->desc.entity == entity) {
                job->cancelled = true;
            }

            job = job->next;
        }
    }
}

int box_job_submit(
    ecs_world_t *world,
    const box_job_desc_t *desc)
{
    box_jobs_t *jobs = box_jobs_get(world);
    box_jobs_group_t *group;
    box_job_t *job;
    uint32_t request = 0;
    int result = -1;
    if (!jobs) {
        ecs_err("box.jobs is not imported");
        goto done;
    }

    if (!desc || !desc->work) {
        ecs_err("a job needs a work callback");
        goto done;
    }

    if (desc->group < 0 || desc->group >= jobs->group_count) {
        ecs_err("a job names a group that does not exist");
        goto done;
    }

    group = &jobs->groups[desc->group];
    if (desc->entity) {
        box_jobs_group_t *owner = &jobs->groups[group->desc.requests];
        uint64_t *value = ecs_map_ensure(&owner->requests, desc->entity);
        request = (uint32_t)*value + 1;
        *value = ((*value >> 32) + 1) << 32 | request;
    }

    ecs_os_mutex_lock(jobs->lock);
    if (!jobs->started) {
        box_jobs_start(ecs_get_world(world), jobs);
    }

    if (desc->entity) {
        box_jobs_cancel_entity(jobs, group->desc.requests, desc->entity);
    }

    job = jobs->free_list;
    if (job) {
        jobs->free_list = job->next;
    } else {
        job = ecs_os_malloc_t(box_job_t);
    }

    *job = (box_job_t){ .desc = *desc, .request = request };
    if (group->tail) {
        group->tail->next = job;
    } else {
        group->head = job;
    }

    group->tail = job;
    group->working ++;
    group->count ++;
    group->task_total ++;
    if (jobs->pending_tail) {
        jobs->pending_tail->next_pending = job;
    } else {
        jobs->pending_head = job;
    }

    jobs->pending_tail = job;
    jobs->count ++;
    ecs_os_cond_signal(jobs->wake);
    ecs_os_mutex_unlock(jobs->lock);
    if (group->task_group) {
        box_task_submit(world, group->task_group, desc->target ? desc->target : desc->entity,
            1);
    }

    result = 0;
done:
    return result;
}

int box_jobs_set_workers(
    ecs_world_t *world,
    int32_t workers)
{
    box_jobs_t *jobs = box_jobs_get(world);
    int result = -1;
    if (!jobs) {
        goto done;
    }

    ecs_os_mutex_lock(jobs->lock);
    if (!jobs->started) {
        jobs->workers = workers;
        result = 0;
    }

    ecs_os_mutex_unlock(jobs->lock);
done:
    return result;
}

int32_t box_jobs_pending(
    ecs_world_t *world)
{
    box_jobs_t *jobs = box_jobs_get(world);
    int32_t result = 0;
    if (jobs) {
        ecs_os_mutex_lock(jobs->lock);
        result = jobs->count;
        ecs_os_mutex_unlock(jobs->lock);
    }

    return result;
}

box_job_group_t box_job_group_init(
    ecs_world_t *world,
    const box_job_group_desc_t *desc)
{
    box_jobs_t *jobs = box_jobs_get(world);
    box_job_group_t result = 0;
    if (!jobs || !desc) {
        goto done;
    }

    if (jobs->group_count == BOX_JOBS_MAX_GROUPS) {
        ecs_err("box.jobs: more than %d job groups", BOX_JOBS_MAX_GROUPS);
        goto done;
    }

    ecs_os_mutex_lock(jobs->lock);
    result = jobs->group_count ++;
    jobs->groups[result] = (box_jobs_group_t){ .desc = *desc };
    if (!desc->requests) {
        jobs->groups[result].desc.requests = result;
    }

    ecs_map_init(&jobs->groups[result].requests, NULL);
    ecs_os_mutex_unlock(jobs->lock);
    if (desc->task) {
        jobs->groups[result].task_group = box_task_group(world, desc->task, desc->blocking);
    }

done:
    return result;
}

void box_job_cancel(
    ecs_world_t *world,
    box_job_group_t group,
    ecs_entity_t entity)
{
    box_jobs_t *jobs = box_jobs_get(world);
    uint64_t *request;
    if (!jobs || group < 0 || group >= jobs->group_count) {
        goto done;
    }

    request = ecs_map_get(&jobs->groups[jobs->groups[group].desc.requests].requests, entity);
    if (request) {
        *request = (*request >> 32) << 32 | (uint32_t)(*request + 1);
        ecs_os_mutex_lock(jobs->lock);
        box_jobs_cancel_entity(jobs, jobs->groups[group].desc.requests, entity);
        ecs_os_mutex_unlock(jobs->lock);
    }

done:
    return;
}

void box_job_fail(
    ecs_world_t *world,
    const char *error)
{
    box_jobs_t *jobs = box_jobs_get(world);
    if (jobs && jobs->completing) {
        ecs_os_free(jobs->failure);
        jobs->failure = ecs_os_strdup(error ? error : "failed");
    }
}

int32_t box_job_group_working(
    ecs_world_t *world,
    box_job_group_t group)
{
    box_jobs_t *jobs = box_jobs_get(world);
    int32_t result = 0;
    if (jobs && group >= 0 && group < jobs->group_count) {
        ecs_os_mutex_lock(jobs->lock);
        result = jobs->groups[group].working;
        ecs_os_mutex_unlock(jobs->lock);
    }

    return result;
}

/** Check whether an entity is a root or under it.
 *
 * @param world The world
 * @param e The entity
 * @param root The root
 * @return Whether it is
 */
static bool box_jobs_entity_under(
    ecs_world_t *world,
    ecs_entity_t e,
    ecs_entity_t root)
{
    while (e && e != root && ecs_is_alive(world, e)) {
        e = ecs_get_target(world, e, EcsChildOf, 0);
    }

    return e != 0 && e == root;
}

int32_t box_jobs_under(
    ecs_world_t *world,
    ecs_entity_t root)
{
    box_jobs_t *jobs = box_jobs_get(world);
    int32_t i, result = 0;

    if (jobs && root) {
        ecs_os_mutex_lock(jobs->lock);
    }

    for (i = 0; jobs && root && i < jobs->group_count; i ++) {
        const box_job_t *job = jobs->groups[i].head;

        while (job) {
            if (!job->cancelled && box_jobs_entity_under(world, job->desc.entity, root)) {
                result ++;
            }

            job = job->next;
        }
    }

    if (jobs && root) {
        ecs_os_mutex_unlock(jobs->lock);
    }

    return result;
}

void BoxJobsImport(
    ecs_world_t *world)
{
    ECS_MODULE(world, BoxJobs);

    ECS_COMPONENT_DEFINE(world, JobPool);

    box_jobs_t *jobs = ecs_os_calloc_t(box_jobs_t);
    jobs->lock = ecs_os_mutex_new();
    jobs->wake = ecs_os_cond_new();
    jobs->workers = BOX_JOBS_AUTO;
    jobs->groups = ecs_os_calloc_n(box_jobs_group_t, BOX_JOBS_MAX_GROUPS);
    jobs->group_count = 1;
    ecs_map_init(&jobs->groups[0].requests, NULL);
    ecs_singleton_set(world, JobPool, { .jobs = jobs });
    ecs_atfini(world, box_jobs_fini, jobs);

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "Complete" }),
        .phase = EcsOnLoad,
        .run = BoxJobsComplete,
        .ctx = jobs,
        .immediate = true
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "Inline" }),
        .phase = EcsPostFrame,
        .run = BoxJobsInline,
        .ctx = jobs
    });
}

int32_t box_jobs_running(
    ecs_world_t *world)
{
    box_jobs_t *jobs = box_jobs_get(world);
    int32_t result = 0;
    if (jobs) {
        ecs_os_mutex_lock(jobs->lock);
        result = jobs->running;
        ecs_os_mutex_unlock(jobs->lock);
    }

    return result;
}

int32_t box_jobs_load(
    ecs_world_t *world,
    double *busy)
{
    box_jobs_t *jobs = box_jobs_get(world);
    int32_t i, result = 0;
    double wait;
    if (jobs) {
        ecs_os_mutex_lock(jobs->lock);
        result = jobs->thread_count;
        ecs_os_mutex_unlock(jobs->lock);
    }

    for (i = 0; i < result; i ++) {
        box_load_clock_read(&jobs->workers_of[i].clock, &busy[i], &wait);
    }

    return result;
}
