/**
 * @file graph/graph.h
 * @brief What the mesh graphs and the texture graphs share: the registry of their node kinds,
 * the reverse index of the entities the builds of the graphs reached, and the list of the graphs
 * to build.
 */

#ifndef BOX_GRAPH_H
#define BOX_GRAPH_H

#include <box.h>

/** Frees what a node kind owns, not the kind itself */
typedef void (*box_graph_kind_fini_t)(
    void *kind);

/** The node kinds of a graph module, by id and by node component */
typedef struct box_graph_kinds_t {
    ecs_vec_t kinds;            /**< void*, the kind of id i + 1 at i */
    ecs_map_t components;       /**< Node component to kind id */
    box_graph_kind_fini_t fini; /**< Frees what a kind owns */
} box_graph_kinds_t;

/** Initialize a registry without kinds.
 *
 * @param k The registry
 * @param fini Frees what a kind owns
 */
void box_graph_kinds_init(
    box_graph_kinds_t *k,
    box_graph_kind_fini_t fini);

/** Free a registry and its kinds.
 *
 * @param k The registry
 */
void box_graph_kinds_fini(
    box_graph_kinds_t *k);

/** Get the number of kinds of a registry, the highest kind id.
 *
 * @param k The registry
 * @return The kinds
 */
int32_t box_graph_kinds_count(
    const box_graph_kinds_t *k);

/** Get a kind by id.
 *
 * @param k The registry
 * @param id The kind id, from 1
 * @return The kind, NULL for an id no kind has
 */
void* box_graph_kind(
    const box_graph_kinds_t *k,
    int32_t id);

/** Get the kind of a node component.
 *
 * @param k The registry
 * @param component The node component
 * @return The kind, NULL when the component is no node component
 */
void* box_graph_kind_of(
    const box_graph_kinds_t *k,
    ecs_entity_t component);

/** Store the kind of a node component. A kind the component already has is freed and replaced
 * in place, keeping its id and address.
 *
 * Otherwise the kind gets the next id and an observer calls changed when the component is set
 * on or removed from any entity, prefabs and disabled ones included: graphs reach through IsA.
 *
 * @param world The world
 * @param k The registry
 * @param component The node component
 * @param kind The kind, allocated with ecs_os_malloc, which the registry takes over
 * @param size Size of the kind
 * @param changed Callback of the observer of the component
 * @param id Receives the id of the kind
 * @return The stored kind, kind or the replaced one
 */
void* box_graph_kind_put(
    ecs_world_t *world,
    box_graph_kinds_t *k,
    ecs_entity_t component,
    void *kind,
    ecs_size_t size,
    ecs_iter_action_t changed,
    int32_t *id);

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
