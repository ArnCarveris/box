/**
 * @file graph/reach.c
 * @brief The reverse index from the entities graph builds reached to the graphs, and the list of
 * the graphs to build.
 */

#include "graph.h"

void box_graph_reach_init(
    box_graph_reach_t *r)
{
    ecs_map_init(&r->graphs, NULL);
}

void box_graph_reach_fini(
    box_graph_reach_t *r)
{
    ecs_map_iter_t it = ecs_map_iter(&r->graphs);
    while (ecs_map_next(&it)) {
        ecs_vec_t *graphs = ecs_map_ptr(&it);
        ecs_vec_fini_t(NULL, graphs, ecs_entity_t);
        ecs_os_free(graphs);
    }

    ecs_map_fini(&r->graphs);
}

void box_graph_reach_add(
    box_graph_reach_t *r,
    ecs_entity_t graph,
    const ecs_vec_t *reached)
{
    const ecs_entity_t *entities = ecs_vec_first_t(reached, ecs_entity_t);
    int32_t i, count = ecs_vec_count(reached);
    for (i = 0; i < count; i ++) {
        ecs_vec_t *graphs = ecs_map_get_deref(&r->graphs, ecs_vec_t, entities[i]);
        if (!graphs) {
            graphs = ecs_map_insert_alloc_t(&r->graphs, ecs_vec_t, entities[i]);
            ecs_vec_init_t(NULL, graphs, ecs_entity_t, 1);
        }

        *ecs_vec_append_t(NULL, graphs, ecs_entity_t) = graph;
    }
}

void box_graph_reach_drop(
    box_graph_reach_t *r,
    ecs_entity_t graph,
    const ecs_vec_t *reached)
{
    const ecs_entity_t *entities = ecs_vec_first_t(reached, ecs_entity_t);
    int32_t i, j, count = ecs_vec_count(reached);
    for (i = 0; i < count; i ++) {
        ecs_vec_t *graphs = ecs_map_get_deref(&r->graphs, ecs_vec_t, entities[i]);
        ecs_entity_t *g = graphs ? ecs_vec_first_t(graphs, ecs_entity_t) : NULL;
        int32_t users = graphs ? ecs_vec_count(graphs) : 0;
        for (j = 0; j < users; j ++) {
            if (g[j] == graph) {
                g[j] = g[-- users];
                ecs_vec_remove_last(graphs);
                break;
            }
        }

        if (graphs && !users) {
            ecs_vec_fini_t(NULL, graphs, ecs_entity_t);
            ecs_map_remove_free(&r->graphs, entities[i]);
        }
    }
}

const ecs_entity_t* box_graph_reach_graphs(
    const box_graph_reach_t *r,
    ecs_entity_t e,
    int32_t *count)
{
    const ecs_vec_t *graphs = ecs_map_get_deref(&r->graphs, ecs_vec_t, e);
    *count = graphs ? ecs_vec_count(graphs) : 0;

    return graphs ? ecs_vec_first_t(graphs, ecs_entity_t) : NULL;
}

void box_graph_list(
    ecs_vec_t *list,
    bool *listed,
    ecs_entity_t graph)
{
    if (!*listed) {
        *listed = true;
        *ecs_vec_append_t(NULL, list, ecs_entity_t) = graph;
    }
}
