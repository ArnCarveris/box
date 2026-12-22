/**
 * @file jobs/jobs.h
 * @brief Job system that box modules use to run long work such as IO on worker threads.
 *
 * Workers run without the world. The main thread handles completions in box.jobs.Complete in
 * submission order per group. Each group reports jobs in flight through a task and its JobGroup.
 *
 * A group drops replaced loads and watches loaded files. Headless frames wait for it to finish.
 */

#ifndef BOX_JOBS_H
#define BOX_JOBS_H

#include <box.h>
#include "../app/watch.h"

/** Worker setting that sizes the pool from the core count and the CPU budget */
#define BOX_JOBS_AUTO (-1)

/** Largest number of worker threads the pool starts */
#define BOX_JOBS_MAX_WORKERS (16)

/** Largest number of job groups of a world, the default group included */
#define BOX_JOBS_MAX_GROUPS (16)

/** Cores kept free for the main thread, the render thread and the audio thread of the device */
#define BOX_JOBS_RESERVED_CORES (3)

/** Work of a job, run on a worker thread; it may not touch the world.
 *
 * @param ctx The context of the job
 */
typedef void (*box_job_work_t)(
    void *ctx);

/** Completion of a job, run on the main thread after its work finished.
 *
 * @param world The world
 * @param ctx The context of the job
 */
typedef void (*box_job_complete_t)(
    ecs_world_t *world,
    void *ctx);

/** Frees the context of a job after its completion, or at shutdown instead of it.
 *
 * @param ctx The context of the job
 */
typedef void (*box_job_free_t)(
    void *ctx);

/** Handle of a job group, 0 for the default group */
typedef int32_t box_job_group_t;

/** Warns that a headless frame stopped waiting for the work of a group.
 *
 * @param world The world
 * @param working Jobs of the group whose work did not finish
 * @param waited Seconds the frame waited
 */
typedef void (*box_job_warn_t)(
    ecs_world_t *world,
    int32_t working,
    double waited);

/** Description of a job group. The strings must outlive the world, such as literals. */
typedef struct box_job_group_desc_t {
    const char *name;            /**< What the jobs make, such as "texture", for warnings */
    const char *task;            /**< Task the jobs in flight report, NULL for none */
    bool blocking;               /**< The task blocks the scene */
    double headless_wait;        /**< Seconds a headless frame waits for the work of the group
                                  *   before its completions run, 0 does not wait */
    box_job_warn_t warn;         /**< Warns that the wait gave up, NULL logs a generic warning */
    int32_t watch;               /**< Kind of the file watch the file of a job is watched under
                                  *   before its completion runs, 0 for none */
    box_job_group_t requests;    /**< Group whose requests a job for an entity replaces, 0 for
                                  *   the group itself */
} box_job_group_desc_t;

/** File a job read: set by its work, watched for the entity of the job before its completion
 * runs. Owned by the context of the job. */
typedef struct box_job_file_t {
    char *path;                  /**< The file as it was read, NULL when none was found */
    box_file_stamp_t stamp;      /**< Stamp of the file, taken before it was read */
} box_job_file_t;

/** Description of a job */
typedef struct box_job_desc_t {
    box_job_work_t work;         /**< Runs on a worker thread, required */
    box_job_complete_t complete; /**< Runs on the main thread, optional */
    box_job_free_t ctx_free;     /**< Frees ctx on the main thread, optional */
    void *ctx;                   /**< Passed to every callback */
    box_job_group_t group;       /**< Group of the job, 0 for the default group */
    ecs_entity_t entity;        /**< Request entity, 0 for none. Replacement or cancellation
                                 *   skips pending work and completion. Deletion skips
                                 *   completion. ctx_free still runs */
    box_job_file_t *file;        /**< File the work reads, in ctx, NULL for none */
    ecs_entity_t target;         /**< Entity the job works for in the JobGroup of the task of its
                                  *   group, 0 for entity */
} box_job_desc_t;

/** Register the box.jobs module.
 *
 * @param world The world
 */
void BoxJobsImport(
    ecs_world_t *world);

/** Create a job group. Call on the main thread, when a module is imported.
 *
 * @param world The world
 * @param desc The group
 * @return The group, 0 when box.jobs is not imported
 */
box_job_group_t box_job_group_init(
    ecs_world_t *world,
    const box_job_group_desc_t *desc);

/** Cancel the request in flight for an entity: the completion of its jobs is skipped, and the
 * work of those no worker took yet.
 *
 * @param world The world
 * @param group The group of the jobs, or the group they take their requests from
 * @param entity The entity
 */
void box_job_cancel(
    ecs_world_t *world,
    box_job_group_t group,
    ecs_entity_t entity);

/** Mark the job whose completion runs as failed in the JobGroup of the task of its group. Call
 * from a completion; does nothing outside one.
 *
 * @param world The world
 * @param error Why the job failed, copied
 */
void box_job_fail(
    ecs_world_t *world,
    const char *error);

/** Count the jobs of a group whose work did not finish.
 *
 * @param world The world
 * @param group The group
 * @return Number of jobs queued or working
 */
int32_t box_job_group_working(
    ecs_world_t *world,
    box_job_group_t group);

/** Count the jobs whose completion did not run yet for an entity or its descendants, in every
 * group, such as the loads of the textures of a subtree. Call on the main thread.
 *
 * @param world The world
 * @param root The entity
 * @return Number of jobs in flight for root or an entity under it
 */
int32_t box_jobs_under(
    ecs_world_t *world,
    ecs_entity_t root);

/** Queue a job. The first job of a world starts its workers.
 *
 * Jobs that have not completed when the world is deleted never reach their completion:
 * queued work is dropped, running work finishes and ctx_free runs for every job.
 *
 * @param world The world or a stage
 * @param desc The job
 * @return 0 when the job was queued, nonzero when it was not
 */
int box_job_submit(
    ecs_world_t *world,
    const box_job_desc_t *desc);

/** Set the number of workers before the first job starts them.
 *
 * @param world The world
 * @param workers Number of worker threads, 0 runs jobs inline at the end of the frame,
 *                BOX_JOBS_AUTO sizes the pool from the core count and the CPU budget
 * @return 0 when the setting was applied, nonzero when the workers already started
 */
int box_jobs_set_workers(
    ecs_world_t *world,
    int32_t workers);

/** Count the jobs whose completion has not run yet.
 *
 * @param world The world
 * @return Number of submitted jobs that did not complete
 */
int32_t box_jobs_pending(
    ecs_world_t *world);

/** Count the jobs a worker took whose work is not marked finished yet.
 *
 * @param world The world
 * @return Number of jobs whose work runs or just returned
 */
int32_t box_jobs_running(
    ecs_world_t *world);

/** Read the seconds every worker of the pool of a world ran jobs, a running job up to now
 * included. Inline jobs run on the main thread and count for none.
 *
 * @param world The world
 * @param busy Receives the seconds of every worker, at least BOX_JOBS_MAX_WORKERS
 * @return Number of workers, 0 before the first job or without workers
 */
int32_t box_jobs_load(
    ecs_world_t *world,
    double *busy);

/** Compute the size of the pool.
 *
 * @param cores Number of online cores
 * @param cpu_budget Percentage of one core the process may use, 0 for no limit
 * @return Number of worker threads, at least 1 and at most BOX_JOBS_MAX_WORKERS
 */
int32_t box_jobs_worker_count(
    int32_t cores,
    float cpu_budget);

#endif
