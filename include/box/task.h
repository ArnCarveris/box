/**
 * @file box/task.h
 * @brief The work box does in the background: the InProgressTask singleton, the JobGroup and Job
 * entities, and the API through which modules report it.
 *
 * Every module reports its own work, such as the shaders it compiles or the fonts it loads, with
 * box_task_report, which writes the entry of the task in InProgressTask when it changed, and
 * reports its end the same way. The job groups of box.jobs report their jobs in flight.
 *
 * The JobGroup of a kind of work counts its units, and a Job child of it the units for one
 * entity, such as the texture a load is for. Modules count the units with box_task_submit and
 * box_task_finish, the job groups of box.jobs with a task count their jobs, and a task reported
 * by name counts the units box_task_report reports.
 *
 * A task is blocking when the scene cannot be shown as intended until it finishes, such as a
 * pipeline the first frame draws with or a texture the scene uses, and not blocking when it
 * refines what is already shown, such as a probe bake or a sound that does not play yet.
 */

#ifndef BOX_TASK_H
#define BOX_TASK_H

#include "types.h"

#ifdef BOX_TASK_IMPL
#define ECS_META_IMPL IMPL
#else
#define ECS_META_IMPL EXTERN
#endif

#ifdef __cplusplus
extern "C" {
#endif

/** Entries of InProgressTask, the size of InProgressTask.tasks; further tasks are dropped */
#define BOX_TASK_MAX (16)

/** Name of the task of the shader modules and pipelines whose compile has not finished */
#define BOX_TASK_SHADERS "Compiling shaders"

/** Name of the task of the irradiance probes left to bake */
#define BOX_TASK_PROBES "Baking light probes"

/** Name of the task of the reflection probes left to capture */
#define BOX_TASK_REFLECTIONS "Capturing reflections"

/** Name of the task of the font loads and glyph fields in flight */
#define BOX_TASK_FONTS "Loading fonts"

/** Name of the task of the texture files in flight */
#define BOX_TASK_TEXTURES "Loading textures"

/** Name of the task of the TextureGen generations in flight */
#define BOX_TASK_TEXTURE_GEN "Generating textures"

/** Name of the task of the EnvironmentImage loads in flight */
#define BOX_TASK_ENVIRONMENT "Loading environment"

/** Name of the task of the sound decodes in flight */
#define BOX_TASK_SOUNDS "Decoding sounds"

/** Name of the task of the mesh graph evaluations in flight */
#define BOX_TASK_MESHES "Generating meshes"

/** A task in progress */
ECS_STRUCT(InProgressTaskItem, {
    char *name;         /**< What the task is, short and stable, such as "Compiling shaders";
                         *   owned, NULL for an unused entry */
    bool blocking;      /**< The scene cannot be shown as intended until the task finishes */
    int32_t done;       /**< Units of the task that finished, such as pipelines or glyphs */
    int32_t total;      /**< Units of the task, 0 when unknown */
});

/** The tasks box is working on, written by box_task_report, read only for applications.
 *
 * The blocking tasks come first, each group in the order its tasks started. Entries from count
 * on are zero.
 */
ECS_STRUCT(InProgressTask, {
    int32_t count;      /**< Tasks in progress, at most BOX_TASK_MAX */
    int32_t blocking;   /**< Tasks among them that are blocking */
    InProgressTaskItem tasks[16]; /**< The tasks, BOX_TASK_MAX entries */
});

/** State of the work of a JobGroup or a Job */
ECS_ENUM(JobState, {
    JobIdle = 0,        /**< No unit of work was submitted yet */
    JobRunning = 1,     /**< Units of the work are in flight */
    JobFinished = 2,    /**< Every unit finished and none failed */
    JobFailed = 3       /**< Every unit finished and one or more failed */
});

/** A kind of work box does in the background, such as generating textures, on a child entity of
 * box.task.groups. Read only for applications, written at the start of a frame when it changed.
 *
 * Its counts are of the units submitted since it was last idle. When the last of them finishes,
 * the counts stay with the state the work ended in until a unit is submitted again. The work it
 * counts for an entity is in a Job child.
 */
ECS_STRUCT(JobGroup, {
    char *name;         /**< What the work is, such as "Generating textures"; owned */
    bool blocking;      /**< The scene cannot be shown as intended until the work finishes */
    JobState state;     /**< Whether units are in flight, and how the last of them ended */
    int32_t submitted;  /**< Units submitted since the group was last idle */
    int32_t finished;   /**< Units among them that finished, the failed ones included */
    int32_t failed;     /**< Units among them that failed */
    double started;     /**< AppStatus.elapsed when the first of the units was submitted */
    double ended;       /**< AppStatus.elapsed when the last of them finished, 0 while running */
});

/** The units of a JobGroup for one entity, such as the texture a load is for, on a child entity
 * of the group. Read only for applications, written at the start of a frame when it changed.
 *
 * It is made while units for the entity are in flight across a frame and deleted when they
 * finish. When one of them failed it stays with the error, until a unit for the entity is
 * submitted again or the entity is deleted.
 */
ECS_STRUCT(Job, {
    ecs_entity_t target; /**< The entity the work is for */
    JobState state;      /**< Whether units are in flight, JobFailed when one failed */
    int32_t submitted;   /**< Units submitted for the entity */
    int32_t finished;    /**< Units among them that finished, the failed ones included */
    int32_t failed;      /**< Units among them that failed */
    double started;      /**< AppStatus.elapsed when the first of the units was submitted */
    double ended;        /**< AppStatus.elapsed when the last of them finished, 0 while running */
    char *error;         /**< Why the last unit that failed failed, NULL when none failed; owned */
});

/** Total of box_task_report that ends a task */
#define BOX_TASK_END (-1)

/** Report the progress of a task, writing its entry of InProgressTask when it changed. A new
 * task is listed after older ones, blocking ones first, and dropped when BOX_TASK_MAX are listed.
 * Call on the main thread. Does nothing without box.task.
 *
 * @param world The world or a stage
 * @param name What the task is, short and stable, such as "Compiling shaders", copied
 * @param blocking The scene cannot be shown as intended until the task finishes
 * @param done Units of the task that finished
 * @param total Units of the task, 0 when unknown, BOX_TASK_END when the task finished or was
 * dropped
 */
void box_task_report(
    ecs_world_t *world,
    const char *name,
    bool blocking,
    int32_t done,
    int32_t total);

/** Find a task of InProgressTask by name.
 *
 * @param tasks The tasks
 * @param name The name
 * @return The entry, NULL when no task of the name is in progress
 */
const InProgressTaskItem* box_task_find(
    const InProgressTask *tasks,
    const char *name);

/** Find the JobGroup entity of a kind of work by its name, making it when there is none. Call on
 * the main thread.
 *
 * A group whose units are counted with box_task_submit takes no counts from box_task_report,
 * which reports the work of a name through the group of the name otherwise.
 *
 * @param world The world or a stage
 * @param name What the work is, such as "Generating textures", copied
 * @param blocking The scene cannot be shown as intended until the work finishes
 * @return The group, 0 without box.task
 */
ecs_entity_t box_task_group(
    ecs_world_t *world,
    const char *name,
    bool blocking);

/** Count units of work of a JobGroup as submitted. Call on the main thread; the JobGroup and the
 * Job of the entity are written at the start of the next frame.
 *
 * @param world The world or a stage
 * @param group The group, from box_task_group
 * @param target The entity the units are for, 0 for none
 * @param count Units submitted
 */
void box_task_submit(
    ecs_world_t *world,
    ecs_entity_t group,
    ecs_entity_t target,
    int32_t count);

/** Count a unit of work of a JobGroup as finished. Call on the main thread.
 *
 * @param world The world or a stage
 * @param group The group, from box_task_group
 * @param target The entity the unit was submitted for, 0 for none
 * @param error Why the unit failed, copied, NULL when it succeeded
 */
void box_task_finish(
    ecs_world_t *world,
    ecs_entity_t group,
    ecs_entity_t target,
    const char *error);

/** Register the box.task module.
 *
 * Creates the InProgressTask singleton, empty, the box.task.groups entity the JobGroup entities
 * are made under, and the box.task.jobs(group, state, limit) script function: the Job children
 * of a group in a state, the running ones oldest first and the others newest first, at most
 * limit of them.
 *
 * @param world The world
 */
void BoxTaskImport(
    ecs_world_t *world);

#ifdef __cplusplus
}
#endif

#undef ECS_META_IMPL

#endif
