/**
 * @file task/task.c
 * @brief Registers the box.task module: the InProgressTask singleton, which the reports of the
 * work modules do in the background write on the main thread.
 */

#define BOX_TASK_IMPL
#include <box.h>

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
    tasks->count --;
    ecs_os_memmove_n(&tasks->tasks[index], &tasks->tasks[index + 1], InProgressTaskItem,
        tasks->count - index);
    tasks->tasks[tasks->count] = (InProgressTaskItem){0};
}

/** Add the entry of a new task after the tasks that started before it, the blocking ones
 * first.
 *
 * @param tasks The tasks, with fewer than BOX_TASK_MAX entries
 * @param name What the task is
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
        .name = ECS_CONST_CAST(char*, name),
        .blocking = blocking
    };
    tasks->count ++;
    tasks->blocking += blocking;

    return &tasks->tasks[index];
}

void box_task_report(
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

const InProgressTaskItem* box_task_find(
    const InProgressTask *tasks,
    const char *name)
{
    int32_t index = tasks && name ? box_task_index(tasks, name) : -1;

    return index >= 0 ? &tasks->tasks[index] : NULL;
}

void BoxTaskImport(
    ecs_world_t *world)
{
    ECS_MODULE(world, BoxTask);
    ECS_IMPORT(world, BoxTypes);

    ECS_META_COMPONENT(world, InProgressTaskItem);
    ECS_META_COMPONENT(world, InProgressTask);
    ecs_singleton_set(world, InProgressTask, {0});
}
