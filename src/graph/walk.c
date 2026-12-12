/**
 * @file graph/walk.c
 * @brief The depth-first walk of a graph from its output, with the checks every graph module
 * shares.
 */

#include "graph.h"
#include <stdarg.h>

char* box_graph_entity_name(
    const ecs_world_t *world,
    ecs_entity_t e)
{
    char *result = e && ecs_is_alive(world, e)
        ? ecs_get_path(world, e)
        : flecs_asprintf("#%u", (uint32_t)e);

    return result;
}

/** Fail a walk with a formatted problem.
 *
 * @param w The walk
 * @param fmt Format of the problem
 * @param args Arguments of the format
 */
static void box_graph_walk_verror(
    box_graph_walk_t *w,
    const char *fmt,
    va_list args)
{
    if (!w->error) {
        char *problem = flecs_vasprintf(fmt, args);
        char *name = box_graph_entity_name(w->world, w->graph);
        w->error = flecs_asprintf("%s '%s': %s", w->what, name, problem);
        ecs_os_free(name);
        ecs_os_free(problem);
    }

    w->state = BOX_GRAPH_WALK_ERROR;
}

void box_graph_walk_error(
    box_graph_walk_t *w,
    const char *fmt,
    ...)
{
    va_list args;
    va_start(args, fmt);
    box_graph_walk_verror(w, fmt, args);
    va_end(args);
}

void box_graph_walk_node_error(
    box_graph_walk_t *w,
    ecs_entity_t e,
    const char *fmt,
    ...)
{
    va_list args;
    if (w->error) {
        w->state = BOX_GRAPH_WALK_ERROR;
        goto done;
    }

    va_start(args, fmt);
    char *problem = flecs_vasprintf(fmt, args);
    va_end(args);
    char *name = box_graph_entity_name(w->world, e);
    box_graph_walk_error(w, "node '%s' %s", name, problem);
    ecs_os_free(name);
    ecs_os_free(problem);
done:
    return;
}

bool box_graph_walk_wait(
    box_graph_walk_t *w)
{
    if (w->wait && w->state < BOX_GRAPH_WALK_WAIT) {
        w->state = BOX_GRAPH_WALK_WAIT;
    }

    return w->wait;
}

void box_graph_walk_hold(
    box_graph_walk_t *w)
{
    if (w->state < BOX_GRAPH_WALK_HOLD) {
        w->state = BOX_GRAPH_WALK_HOLD;
    }
}

void box_graph_walk_reach(
    box_graph_walk_t *w,
    ecs_entity_t e)
{
    if (w->reached && e && !ecs_map_get(&w->reach, e)) {
        ecs_map_insert(&w->reach, e, 1);
        *ecs_vec_append_t(NULL, w->reached, ecs_entity_t) = e;
    }
}

void box_graph_walk_visit(
    box_graph_walk_t *w,
    ecs_entity_t e,
    ecs_entity_t from,
    const char *input,
    void *result)
{
    ecs_size_t size = w->result_size;
    const ecs_map_val_t *mark = NULL;
    ecs_entity_t component = 0;
    const void *ptr = NULL;
    void *kind = NULL;
    int32_t kinds = 0;
    bool enter = false;
    ecs_os_memcpy(result, w->incomplete, size);
    if (w->state == BOX_GRAPH_WALK_ERROR) {
        goto done;
    }

    if (w->substitute && w->substitute_with && e == w->substitute && !w->inside) {
        e = w->substitute_with;
    }

    enter = w->substitute && e == w->substitute_with;
    w->inside += enter;
    box_graph_walk_reach(w, e);
    if (!e || !ecs_is_alive(w->world, e)) {
        if (from) {
            char *from_name = box_graph_entity_name(w->world, from);
            box_graph_walk_error(w, "input '%s' of node '%s' is a missing node #%u", input,
                from_name, (uint32_t)e);
            ecs_os_free(from_name);
        } else {
            box_graph_walk_error(w, "the output is a missing node #%u", (uint32_t)e);
        }

        goto done;
    }

    mark = ecs_map_get(&w->visit, e);
    if (mark && !*mark) {
        box_graph_walk_node_error(w, e, "is part of a cycle");
        goto done;
    }

    if (mark) {
        ecs_os_memcpy(result, ecs_vec_get(&w->results, size, (int32_t)*mark - 1), size);
        goto done;
    }

    if (++ w->count > w->limit) {
        box_graph_walk_error(w, "more than %d nodes", w->limit);
        goto done;
    }

    ecs_map_insert(&w->visit, e, 0);
    kind = box_graph_kind_find(w->world, w->kinds, e, &component, &kinds);
    ptr = kind ? ecs_get_id(w->world, e, component) : NULL;
    if (kinds > 1) {
        box_graph_walk_node_error(w, e, "has more than one node component");
    } else if (ptr) {
        w->node(w, e, kind, ptr, result);
    } else if (!box_graph_walk_wait(w)) {
        box_graph_walk_node_error(w, e, "has no node component");
    }

    ecs_os_memcpy(ecs_vec_append(NULL, &w->results, size), result, size);
    ecs_map_ensure(&w->visit, e)[0] = (ecs_map_val_t)ecs_vec_count(&w->results);
done:
    w->inside -= enter;
}

box_graph_walk_state_t box_graph_walk_run(
    box_graph_walk_t *w,
    ecs_entity_t output,
    void *result)
{
    w->count = 0;
    w->inside = 0;
    w->state = BOX_GRAPH_WALK_OK;
    w->error = NULL;
    ecs_os_memcpy(result, w->incomplete, w->result_size);
    if (!output) {
        box_graph_walk_error(w, "no output node");
        goto done;
    }

    ecs_map_init(&w->visit, NULL);
    ecs_map_init(&w->reach, NULL);
    ecs_vec_init(NULL, &w->results, w->result_size, 0);
    box_graph_walk_visit(w, output, 0, NULL, result);
    ecs_vec_fini(NULL, &w->results, w->result_size);
    ecs_map_fini(&w->reach);
    ecs_map_fini(&w->visit);
done:
    return w->state;
}
