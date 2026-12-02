/**
 * @file graph/graph.h
 * @brief What the mesh graphs and the texture graphs share: the reverse index of the entities
 * the builds of the graphs reached, and the list of the graphs to build.
 */

#ifndef BOX_GRAPH_H
#define BOX_GRAPH_H

#include <box.h>

/** The entities the last build of each graph reached, each to the graphs that reached it, so a
 * change of an entity finds the graphs to build again */
typedef struct box_graph_reach_t {
    ecs_map_t graphs;       /**< Entity to an ecs_vec_t of ecs_entity_t, the graphs whose last
                             *   build reached it, once per time that build listed it */
} box_graph_reach_t;

/** Initialize a reverse index without entities.
 *
 * @param r The index
 */
void box_graph_reach_init(
    box_graph_reach_t *r);

/** Free a reverse index.
 *
 * @param r The index
 */
void box_graph_reach_fini(
    box_graph_reach_t *r);

/** Add the entities a build of a graph reached.
 *
 * @param r The index
 * @param graph The graph entity
 * @param reached ecs_entity_t, the entities the build reached
 */
void box_graph_reach_add(
    box_graph_reach_t *r,
    ecs_entity_t graph,
    const ecs_vec_t *reached);

/** Remove the entities a build of a graph reached, as box_graph_reach_add added them.
 *
 * @param r The index
 * @param graph The graph entity
 * @param reached ecs_entity_t, the entities the build reached
 */
void box_graph_reach_drop(
    box_graph_reach_t *r,
    ecs_entity_t graph,
    const ecs_vec_t *reached);

/** Get the graphs whose last build reached an entity.
 *
 * @param r The index
 * @param e The entity
 * @param count Receives the number of graphs, a graph once per time its build listed e
 * @return The graph entities, NULL when no build reached e
 */
const ecs_entity_t* box_graph_reach_graphs(
    const box_graph_reach_t *r,
    ecs_entity_t e,
    int32_t *count);

/** Put a graph in the list of graphs to build, once until the list is taken.
 *
 * @param list ecs_entity_t, the graphs to build
 * @param listed Whether the graph is in the list, set by this call
 * @param graph The graph entity
 */
void box_graph_list(
    ecs_vec_t *list,
    bool *listed,
    ecs_entity_t graph);

#endif
