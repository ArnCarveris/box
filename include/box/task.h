/**
 * @file box/task.h
 * @brief The work box does in the background: the InProgressTask singleton and the API through
 * which modules report it.
 *
 * Every module reports its own work, such as the shaders it compiles or the fonts it loads, with
 * box_task_report, which writes the entry of the task in InProgressTask when it changed, and
 * reports its end the same way. The job groups of box.jobs report their jobs in flight.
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

/** A task in progress */
ECS_STRUCT(InProgressTaskItem, {
    char *name;         /**< What the task is, short and stable, such as "Compiling shaders";
                         *   the string of its report, NULL for an unused entry */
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

/** Total of box_task_report that ends a task */
#define BOX_TASK_END (-1)

/** Report the progress of a task, writing its entry of InProgressTask when it changed. A new
 * task is listed after the tasks that started before it, the blocking ones first; when
 * BOX_TASK_MAX tasks are listed it is dropped. Call on the main thread. Does nothing without
 * box.task.
 *
 * @param world The world or a stage
 * @param name What the task is, short and stable, such as "Compiling shaders": a string that
 * outlives the world, such as a literal, kept by InProgressTask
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

/** Register the box.task module.
 *
 * Creates the InProgressTask singleton, empty.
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
