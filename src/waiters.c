/**
 * @file waiters.c
 * @brief The script tasks that await an event of an entity.
 */

#include "waiters.h"

void box_waiters_init(
    box_waiters_t *w)
{
    ecs_vec_init_t(NULL, &w->waiters, box_waiter_t, 0);
}

void box_waiters_fini(
    box_waiters_t *w)
{
    int32_t i;
    box_waiter_t *waiters = ecs_vec_first_t(&w->waiters, box_waiter_t);
    for (i = 0; i < ecs_vec_count(&w->waiters); i ++) {
        ecs_script_future_release(waiters[i].future);
    }

    ecs_vec_fini_t(NULL, &w->waiters, box_waiter_t);
}

void box_waiters_add(
    box_waiters_t *w,
    ecs_script_future_t *future,
    ecs_entity_t target,
    int32_t kind)
{
    ecs_vec_append_t(NULL, &w->waiters, box_waiter_t)[0] = (box_waiter_t){
        .future = future, .target = target, .kind = kind };
}

void box_waiters_cancel(
    box_waiters_t *w,
    ecs_script_future_t *future)
{
    int32_t i;
    for (i = 0; i < ecs_vec_count(&w->waiters); i ++) {
        if (ecs_vec_get_t(&w->waiters, box_waiter_t, i)->future == future) {
            ecs_script_future_release(future);
            ecs_vec_remove_ordered_t(&w->waiters, box_waiter_t, i);
            break;
        }
    }
}

int32_t box_waiters_deliver(
    box_waiters_t *w,
    ecs_entity_t target,
    int32_t kind,
    ecs_entity_t type,
    const void *value)
{
    int32_t i = 0, result = 0;
    while (i < ecs_vec_count(&w->waiters)) {
        box_waiter_t waiter = *ecs_vec_get_t(&w->waiters, box_waiter_t, i);
        if (waiter.target != target || waiter.kind != kind) {
            i ++;
            continue;
        }

        ecs_vec_remove_ordered_t(&w->waiters, box_waiter_t, i);
        ecs_script_future_resolve(waiter.future, &(ecs_value_t){
            .type = type, .ptr = ECS_CONST_CAST(void*, value) });
        ecs_script_future_release(waiter.future);
        result ++;
    }

    return result;
}

int32_t box_waiters_count(
    const box_waiters_t *w)
{
    return ecs_vec_count(&w->waiters);
}
