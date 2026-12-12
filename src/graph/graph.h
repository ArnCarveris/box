/**
 * @file graph/graph.h
 * @brief What the mesh graphs and the texture graphs share: the registry of their node kinds,
 * the reverse index of the entities the builds of the graphs reached, the list of the graphs to
 * build and the depth-first walk of a graph from its output.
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

/** Find the node kind of an entity: the kind of the one node component it has or inherits.
 *
 * @param world The world or a stage
 * @param k The registry
 * @param e The entity
 * @param component Receives the node component of the kind
 * @param count Receives the number of different node kinds it has
 * @return The first kind found, NULL without one
 */
void* box_graph_kind_find(
    const ecs_world_t *world,
    const box_graph_kinds_t *k,
    ecs_entity_t e,
    ecs_entity_t *component,
    int32_t *count);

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

/** Outcome of the walk of a graph, from the least to the most severe */
typedef enum box_graph_walk_state_t {
    BOX_GRAPH_WALK_OK = 0,      /**< Every node was visited */
    BOX_GRAPH_WALK_HOLD = 1,    /**< A source is loading, its change builds the graph again */
    BOX_GRAPH_WALK_WAIT = 2,    /**< A node is not ready yet, the graph waits a frame */
    BOX_GRAPH_WALK_ERROR = 3    /**< The graph is invalid, the error says why */
} box_graph_walk_state_t;

typedef struct box_graph_walk_t box_graph_walk_t;

/** Visits a node entity the walk checked: it visits the inputs of the node with
 * box_graph_walk_visit, then compiles the node and writes its result. */
typedef void (*box_graph_walk_node_t)(
    box_graph_walk_t *w,
    ecs_entity_t e,
    void *kind,
    const void *ptr,
    void *result);

/** The depth-first walk of a graph from its output. It checks for missing nodes, cycles, nodes
 * without exactly one node component and graphs with too many nodes, visits each node entity
 * once and records the entities it reached. */
struct box_graph_walk_t {
    const ecs_world_t *world;       /**< The world or a stage */
    const box_graph_kinds_t *kinds; /**< The node kinds */
    const char *what;               /**< What the graph is in errors, such as "mesh graph" */
    ecs_entity_t graph;             /**< The entity named in errors */
    box_graph_walk_node_t node;     /**< Visits a node of a kind */
    ecs_size_t result_size;         /**< Size of the result of a node */
    const void *incomplete;         /**< Result of a node that was not compiled */
    int32_t limit;                  /**< Most nodes of a graph */
    bool wait;                      /**< Wait a frame for a node that is not ready */
    ecs_vec_t *reached;             /**< ecs_entity_t, receives the entities the walk reached
                                     *   once, NULL for none */
    ecs_entity_t substitute;        /**< Node visited as substitute_with wherever the walk
                                     *   reaches it outside substitute_with, 0 for none */
    ecs_entity_t substitute_with;   /**< Node visited in place of substitute */
    int32_t inside;                 /**< Visits of substitute_with in progress */
    ecs_map_t visit;                /**< Node entity to 0 while it is visited, the slot of its
                                     *   result + 1 after */
    ecs_vec_t results;              /**< Results of the visited nodes */
    ecs_map_t reach;                /**< Entity to 1 for the entities in reached */
    int32_t count;                  /**< Nodes visited */
    box_graph_walk_state_t state;   /**< Outcome so far */
    char *error;                    /**< Why the walk failed, the first error, NULL before one */
};

/** Walk a graph from its output. The caller sets the fields up to substitute_with and frees
 * error.
 *
 * @param w The walk
 * @param output The output node, 0 fails the walk
 * @param result Receives the result of the output
 * @return The outcome
 */
box_graph_walk_state_t box_graph_walk_run(
    box_graph_walk_t *w,
    ecs_entity_t output,
    void *result);

/** Visit a node entity: check it, then visit it with its kind once.
 *
 * @param w The walk
 * @param e The node entity
 * @param from The node whose input it is, 0 for the output of the graph
 * @param input Name of that input
 * @param result Receives the result of the node, incomplete when it was not compiled
 */
void box_graph_walk_visit(
    box_graph_walk_t *w,
    ecs_entity_t e,
    ecs_entity_t from,
    const char *input,
    void *result);

/** Fail a walk with an error that names the graph; the first error is kept.
 *
 * @param w The walk
 * @param fmt Format of the problem
 * @param ... Arguments of the format
 */
void box_graph_walk_error(
    box_graph_walk_t *w,
    const char *fmt,
    ...);

/** Fail a walk with an error about a node that names the graph and the node.
 *
 * @param w The walk
 * @param e The node entity
 * @param fmt Format of the problem, after the name of the node
 * @param ... Arguments of the format
 */
void box_graph_walk_node_error(
    box_graph_walk_t *w,
    ecs_entity_t e,
    const char *fmt,
    ...);

/** Wait a frame for a node that is not ready, when the walk waits.
 *
 * @param w The walk
 * @return Whether the walk waits, false when the caller fails it
 */
bool box_graph_walk_wait(
    box_graph_walk_t *w);

/** Hold a walk while a source is loading.
 *
 * @param w The walk
 */
void box_graph_walk_hold(
    box_graph_walk_t *w);

/** Record an entity the walk reached, so its changes build the graph again.
 *
 * @param w The walk
 * @param e The entity, 0 for none
 */
void box_graph_walk_reach(
    box_graph_walk_t *w,
    ecs_entity_t e);

/** Get the name of an entity for an error: its path, its id when it is not alive.
 *
 * @param world The world or a stage
 * @param e The entity
 * @return The name, freed by the caller
 */
char* box_graph_entity_name(
    const ecs_world_t *world,
    ecs_entity_t e);

#endif
