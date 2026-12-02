/**
 * @file waiters.h
 * @brief The script tasks that await an event of an entity, kept by the modules whose async
 * functions suspend them (on.assign, the on.* actions of box.input, the on.* events of box.ui and
 * on.scroll of box.picking). A module keeps its event sources and the entities it delivers to.
 */

#ifndef BOX_WAITERS_H
#define BOX_WAITERS_H

#include <box.h>

/** A script task waiting for an event of an entity */
typedef struct box_waiter_t {
    ecs_script_future_t *future;    /**< Future the event resolves */
    ecs_entity_t target;            /**< Entity whose event the task waits for */
    int32_t kind;                   /**< Kind of event, 0 for a module with one kind */
} box_waiter_t;

/** The waiting tasks of a module */
typedef struct box_waiters_t {
    ecs_vec_t waiters;              /**< box_waiter_t, in the order the tasks started waiting */
} box_waiters_t;

/** Initialize a list of waiting tasks.
 *
 * @param w The list
 */
void box_waiters_init(
    box_waiters_t *w);

/** Release the futures of the waiting tasks and free the list.
 *
 * @param w The list
 */
void box_waiters_fini(
    box_waiters_t *w);

/** Add a task that waits for an event of an entity.
 *
 * @param w The list
 * @param future Future the event resolves, released by the list
 * @param target The entity
 * @param kind The kind of event
 */
void box_waiters_add(
    box_waiters_t *w,
    ecs_script_future_t *future,
    ecs_entity_t target,
    int32_t kind);

/** Forget the task of a cancelled future.
 *
 * @param w The list
 * @param future The cancelled future
 */
void box_waiters_cancel(
    box_waiters_t *w,
    ecs_script_future_t *future);

/** Resolve the tasks waiting for an event of a kind of an entity, in the order they started
 * waiting.
 *
 * @param w The list
 * @param target The entity
 * @param kind The kind of event
 * @param type Type of the value the tasks resume with
 * @param value The value
 * @return Number of tasks resolved
 */
int32_t box_waiters_deliver(
    box_waiters_t *w,
    ecs_entity_t target,
    int32_t kind,
    ecs_entity_t type,
    const void *value);

/** Count the waiting tasks.
 *
 * @param w The list
 * @return Number of tasks
 */
int32_t box_waiters_count(
    const box_waiters_t *w);

#endif
