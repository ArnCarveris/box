/**
 * @file mesh_graph/plan.c
 * @brief Plans of mesh graphs: the walk of a graph into hashed node snapshots, their evaluation
 * and the value cache.
 */

#include "mesh_graph.h"
#include <stdarg.h>

/** Seed of the content hashes of the nodes */
#define BOX_MG_HASH_SEED (14695981039346656037ull)

/** Index of a node in the plan for each level of a walk, -1 where it is incomplete */
typedef struct box_mg_walk_levels_t {
    int32_t index[BOX_LOD_LEVELS_MAX]; /**< Index per level */
} box_mg_walk_levels_t;

/** State of the walk of one graph */
typedef struct box_mg_walk_ctx_t {
    const ecs_world_t *world;    /**< The world */
    box_mesh_graphs_t *g;        /**< The state */
    box_mg_plan_t *plan;         /**< The plan the nodes go to */
    const char *graph;           /**< Name of the graph */
    ecs_map_t visit;             /**< Node entity to 0 while visited, its slot in results + 1
                                  *   after */
    ecs_vec_t results;           /**< box_mg_walk_levels_t of the visited node entities */
    ecs_vec_t *reached;          /**< ecs_entity_t, the entities reached, NULL for none */
    bool wait;                   /**< Wait for a node without a node component */
    int32_t first;               /**< Level of detail of the first level of the walk */
    int32_t levels;              /**< Levels of detail the walk produces nodes for */
    int32_t count;               /**< Nodes visited */
    box_mg_walk_t state;         /**< Outcome so far */
    char *error;                 /**< Why the walk failed, NULL while it did not */
} box_mg_walk_ctx_t;

void box_mg_plan_init(
    box_mg_plan_t *plan)
{
    ecs_os_memset_t(plan, 0, box_mg_plan_t);
    ecs_vec_init_t(NULL, &plan->nodes, box_mg_node_t, 0);
    ecs_vec_init_t(NULL, &plan->links, int32_t, 0);
    ecs_vec_init_t(NULL, &plan->targets, box_mg_target_t, 0);
    ecs_map_init(&plan->by_hash, NULL);
}

void box_mg_plan_fini(
    box_mg_plan_t *plan)
{
    int32_t i, count = ecs_vec_count(&plan->nodes);
    box_mg_node_t *nodes = ecs_vec_first_t(&plan->nodes, box_mg_node_t);
    for (i = 0; i < count; i ++) {
        ecs_os_free(nodes[i].params);
        ecs_os_free(nodes[i].name);
        ecs_os_free(nodes[i].error);
        box_mg_value_release(nodes[i].value);
    }

    ecs_vec_fini_t(NULL, &plan->nodes, box_mg_node_t);
    ecs_vec_fini_t(NULL, &plan->links, int32_t);
    ecs_vec_fini_t(NULL, &plan->targets, box_mg_target_t);
    ecs_map_fini(&plan->by_hash);
    ecs_os_free(plan->live);
    if (plan->lock) {
        ecs_os_mutex_free(plan->lock);
    }
}

/** Fail a walk with an error that names the graph; the first error is kept.
 *
 * @param w The walk
 * @param fmt Format of the problem
 * @param ... Arguments of the format
 */
static void box_mg_walk_error(
    box_mg_walk_ctx_t *w,
    const char *fmt,
    ...)
{
    va_list args;
    if (!w->error) {
        va_start(args, fmt);
        char *problem = flecs_vasprintf(fmt, args);
        va_end(args);
        w->error = flecs_asprintf("mesh graph '%s': %s", w->graph, problem);
        ecs_os_free(problem);
    }

    w->state = BOX_MG_WALK_ERROR;
}

/** Note an entity the walk reached, so its changes build the graph again.
 *
 * @param w The walk
 * @param e The entity
 */
static void box_mg_walk_reach(
    box_mg_walk_ctx_t *w,
    ecs_entity_t e)
{
    if (w->reached && e) {
        *ecs_vec_append_t(NULL, w->reached, ecs_entity_t) = e;
    }
}

/** Find the node kind of an entity.
 *
 * @param w The walk
 * @param e The node entity
 * @param name Name of the node in errors
 * @return The kind, NULL for none or more than one, which fails the walk
 */
static box_mg_kind_t* box_mg_walk_kind(
    box_mg_walk_ctx_t *w,
    ecs_entity_t e,
    const char *name)
{
    box_mg_kind_t *result = NULL;
    const ecs_type_t *type = ecs_get_type(w->world, e);
    int32_t i, found = 0;
    for (i = 0; type && i < type->count; i ++) {
        box_mg_kind_t *kind = box_mesh_kind_of(w->g, type->array[i]);
        if (kind) {
            result = result ? result : kind;
            found ++;
        }
    }

    if (found > 1) {
        box_mg_walk_error(w, "'%s' has more than one node component", name);
        result = NULL;
    }

    return result;
}

static void box_mg_walk_visit(
    box_mg_walk_ctx_t *w,
    ecs_entity_t e,
    const char *from,
    const char *port,
    box_mg_walk_levels_t *out);

/** Visit the input nodes of a port of a node.
 *
 * @param w The walk
 * @param name Name of the node
 * @param ptr The node component
 * @param input The port
 * @param children Receives the indices of the input nodes per level, -1 for an incomplete one
 * @return The number of input nodes
 */
static int32_t box_mg_walk_port(
    box_mg_walk_ctx_t *w,
    const char *name,
    const void *ptr,
    const box_mg_port_t *input,
    ecs_vec_t *children)
{
    const ecs_entity_t *entities = NULL;
    int32_t i, l, count = 0;
    if (input->list) {
        const ecs_vec_t *list = ECS_OFFSET(ptr, input->offset);
        entities = ecs_vec_first_t(list, ecs_entity_t);
        count = ecs_vec_count(list);
    } else {
        entities = ECS_OFFSET(ptr, input->offset);
        count = entities[0] ? 1 : 0;
    }

    if (!count && !input->optional) {
        box_mg_walk_error(w, "input '%s' of '%s' has no node", input->name, name);
    }

    for (i = 0; i < count && w->state != BOX_MG_WALK_ERROR; i ++) {
        box_mg_walk_levels_t child;
        box_mg_walk_visit(w, entities[i], name, input->name, &child);
        for (l = 0; l < w->levels; l ++) {
            *ecs_vec_append_t(NULL, &children[l], int32_t) = child.index[l];
        }
    }

    return count;
}

/** Check the types of the input nodes of a node and find the type of its value.
 *
 * @param w The walk
 * @param kind The kind
 * @param name Name of the node
 * @param counts Input nodes of each port
 * @param children Indices of the input nodes, all complete
 * @return The type of the value of the node
 */
static MeshValueType box_mg_walk_types(
    box_mg_walk_ctx_t *w,
    const box_mg_kind_t *kind,
    const char *name,
    const int32_t *counts,
    const int32_t *children)
{
    MeshValueType result = kind->output;
    bool any = false;
    int32_t p, i, link = 0;
    const box_mg_node_t *nodes = ecs_vec_first_t(&w->plan->nodes, box_mg_node_t);
    for (p = 0; p < kind->input_count; p ++) {
        MeshValueType want = kind->inputs[p].type;
        for (i = 0; i < counts[p]; i ++) {
            const box_mg_node_t *child = &nodes[children[link ++]];
            if (want != MeshValueAny && child->type != want) {
                box_mg_walk_error(w, "input '%s' of '%s' takes %s, '%s' outputs %s",
                    kind->inputs[p].name, name, box_mg_type_name(want), child->name,
                    box_mg_type_name(child->type));
            } else if (want == MeshValueAny && kind->output == MeshValueAny) {
                if (any && child->type != result) {
                    box_mg_walk_error(w, "inputs of '%s' output %s and %s", name,
                        box_mg_type_name(result), box_mg_type_name(child->type));
                }

                result = any ? result : child->type;
                any = true;
            }
        }
    }

    if (result == MeshValueAny) {
        box_mg_walk_error(w, "'%s' has no input to take its type from", name);
    }

    return result;
}

/** Snapshot the parameters of a node: a copy of its component with only the parameters.
 *
 * @param kind The kind
 * @param ptr The node component
 * @return The snapshot
 */
static void* box_mg_walk_params(
    const box_mg_kind_t *kind,
    const void *ptr)
{
    void *result = ecs_os_calloc(kind->size > 0 ? kind->size : 1);
    int32_t i;
    for (i = 0; i < kind->param_count; i ++) {
        const box_mg_param_t *param = &kind->params[i];
        ecs_os_memcpy(ECS_OFFSET(result, param->offset), ECS_OFFSET(ptr, param->offset),
            param->size);
    }

    return result;
}

/** Read the value of a source node.
 *
 * @param w The walk
 * @param kind The kind
 * @param e The node entity
 * @param name Name of the node
 * @param ptr The node component
 * @return The value, of the output type of the kind, NULL when the walk waits, holds or
 * failed
 */
static box_mg_value_t* box_mg_walk_capture(
    box_mg_walk_ctx_t *w,
    const box_mg_kind_t *kind,
    ecs_entity_t e,
    const char *name,
    const void *ptr)
{
    box_mg_value_t *result = box_mg_value_new(kind->output);
    ecs_entity_t source = 0;
    char *error = NULL;
    int rc = kind->capture(w->world, e, ptr, result, &source, &error);
    box_mg_walk_reach(w, source);
    if (rc == BOX_MESH_CAPTURE_WAIT && w->wait) {
        w->state = w->state == BOX_MG_WALK_OK ? BOX_MG_WALK_WAIT : w->state;
    } else if (rc == BOX_MESH_CAPTURE_WAIT) {
        box_mg_walk_error(w, "'%s': %s", name, error ? error : "its source is not ready");
    } else if (rc == BOX_MESH_CAPTURE_HOLD) {
        w->state = w->state != BOX_MG_WALK_ERROR ? BOX_MG_WALK_HOLD : w->state;
    } else if (rc != BOX_MESH_CAPTURE_OK) {
        box_mg_walk_error(w, "'%s': %s", name, error ? error : "its source is invalid");
    }

    if (rc != BOX_MESH_CAPTURE_OK) {
        box_mg_value_release(result);
        result = NULL;
    }

    ecs_os_free(error);

    return result;
}

/** Add a node to the plan, or find the node of the plan with its hash, and look its value up
 * in the cache.
 *
 * @param w The walk
 * @param node The node, the plan takes what it owns
 * @param children Indices of its input nodes
 * @param link_count Number of input nodes
 * @return The index of the node in the plan
 */
static int32_t box_mg_walk_add(
    box_mg_walk_ctx_t *w,
    box_mg_node_t *node,
    const int32_t *children,
    int32_t link_count)
{
    box_mg_plan_t *plan = w->plan;
    ecs_map_val_t *found = ecs_map_get(&plan->by_hash, node->hash);
    int32_t result;
    if (found) {
        result = (int32_t)*found - 1;
        ecs_os_free(node->params);
        ecs_os_free(node->name);
        box_mg_value_release(node->value);
    } else {
        box_mg_entry_t *entry = ecs_map_get_deref(&w->g->cache, box_mg_entry_t, node->hash);
        if (entry && !node->value) {
            node->value = box_mg_value_keep(entry->value);
            box_mg_cache_touch(w->g, entry);
            w->g->stats.hits ++;
        }

        node->link = ecs_vec_count(&plan->links);
        if (link_count) {
            ecs_os_memcpy_n(ecs_vec_grow_t(NULL, &plan->links, int32_t, link_count),
                children, int32_t, link_count);
        }

        result = ecs_vec_count(&plan->nodes);
        *ecs_vec_append_t(NULL, &plan->nodes, box_mg_node_t) = *node;
        ecs_map_insert(&plan->by_hash, node->hash, (ecs_map_val_t)(result + 1));
    }

    return result;
}

/** Visit the inputs of a Detail node that its levels of detail pick, which stand for the
 * node at their level.
 *
 * @param w The walk
 * @param e The node entity
 * @param kind The kind, whose first input is the list of the levels
 * @param name Name of the node
 * @param out Receives the index of the picked input per level, -1 where it is incomplete
 */
static void box_mg_walk_detail(
    box_mg_walk_ctx_t *w,
    ecs_entity_t e,
    const box_mg_kind_t *kind,
    const char *name,
    box_mg_walk_levels_t *out)
{
    const void *ptr = ecs_get_id(w->world, e, kind->component);
    const box_mg_port_t *input = &kind->inputs[0];
    const ecs_entity_t *entities = NULL;
    int32_t l, count = 0;
    if (input->list) {
        const ecs_vec_t *list = ECS_OFFSET(ptr, input->offset);
        entities = ecs_vec_first_t(list, ecs_entity_t);
        count = ecs_vec_count(list);
    } else {
        entities = ECS_OFFSET(ptr, input->offset);
        count = entities[0] ? 1 : 0;
    }

    if (!count) {
        box_mg_walk_error(w, "input '%s' of '%s' has no node", input->name, name);
    }

    for (l = 0; l < w->levels && count; l ++) {
        int32_t level = w->first + l;
        box_mg_walk_levels_t child;
        box_mg_walk_visit(w, entities[level < count ? level : count - 1], name, input->name,
            &child);
        out->index[l] = child.index[l];
    }
}

/** Snapshot the parameters of a node for a level of detail.
 *
 * @param kind The kind
 * @param params The parameters of the node
 * @param level The level of detail
 * @return The snapshot, owned by the caller
 */
static void* box_mg_walk_snapshot(
    const box_mg_kind_t *kind,
    const void *params,
    int32_t level)
{
    ecs_size_t size = kind->size > 0 ? kind->size : 1;
    void *result = ecs_os_malloc(size);
    ecs_os_memcpy(result, params, size);
    if (kind->lod && level > 0) {
        kind->lod(result, level);
    }

    if (kind->lod_rule.kind != BOX_MESH_LOD_NONE && level > 0) {
        box_mg_lod_rule_apply(&kind->lod_rule, result, level);
    }

    return result;
}

/** Visit a node entity with its kind: read its component, snapshot its parameters and capture
 * its source once, then add a node for every level whose snapshot or inputs differ from the
 * level before.
 *
 * @param w The walk
 * @param e The node entity
 * @param kind The kind
 * @param name Name of the node
 * @param out Receives the index of the node per level, -1 where it is incomplete
 */
static void box_mg_walk_node(
    box_mg_walk_ctx_t *w,
    ecs_entity_t e,
    const box_mg_kind_t *kind,
    const char *name,
    box_mg_walk_levels_t *out)
{
    const void *ptr = ecs_get_id(w->world, e, kind->component);
    ecs_vec_t children[BOX_LOD_LEVELS_MAX];
    int32_t counts[BOX_MESH_NODE_INPUTS] = {0};
    int32_t p, i, l;
    void *params = NULL;
    box_mg_value_t *captured = NULL;
    uint64_t captured_hash = 0;
    for (l = 0; l < w->levels; l ++) {
        ecs_vec_init_t(NULL, &children[l], int32_t, 0);
    }

    for (p = 0; p < kind->input_count && w->state != BOX_MG_WALK_ERROR; p ++) {
        counts[p] = box_mg_walk_port(w, name, ptr, &kind->inputs[p], children);
    }

    if (w->state == BOX_MG_WALK_ERROR) {
        goto done;
    }

    if (kind->capture) {
        captured = box_mg_walk_capture(w, kind, e, name, ptr);
        if (!captured) {
            goto done;
        }

        captured_hash = box_mg_value_hash(BOX_MG_HASH_SEED, captured);
    }

    params = box_mg_walk_params(kind, ptr);
    for (l = 0; l < w->levels && w->state != BOX_MG_WALK_ERROR; l ++) {
        const int32_t *links = ecs_vec_first_t(&children[l], int32_t);
        int32_t link_count = ecs_vec_count(&children[l]);
        bool complete = true;
        for (i = 0; i < link_count; i ++) {
            complete = complete && links[i] >= 0;
        }

        if (!complete) {
            continue;
        }

        void *snapshot = box_mg_walk_snapshot(kind, params, w->first + l);
        const box_mg_node_t *nodes = ecs_vec_first_t(&w->plan->nodes, box_mg_node_t);
        if (l && out->index[l - 1] >= 0 && link_count == ecs_vec_count(&children[l - 1]) &&
            !ecs_os_memcmp(snapshot, nodes[out->index[l - 1]].params, kind->size) &&
            (!link_count || !ecs_os_memcmp(links, ecs_vec_first(&children[l - 1]),
                link_count * ECS_SIZEOF(int32_t))))
        {
            out->index[l] = out->index[l - 1];
            ecs_os_free(snapshot);
            continue;
        }

        box_mg_node_t node = { .eval = kind->eval, .params = snapshot };
        ecs_os_memcpy_n(node.counts, counts, int32_t, BOX_MESH_NODE_INPUTS);
        node.type = box_mg_walk_types(w, kind, name, node.counts, links);
        if (w->state == BOX_MG_WALK_ERROR) {
            ecs_os_free(snapshot);
            break;
        }

        node.name = ecs_os_strdup(name);
        node.hash = box_mg_hash(BOX_MG_HASH_SEED, &kind->id, ECS_SIZEOF(int32_t));
        node.hash = box_mg_hash(node.hash, node.params, kind->size);
        node.hash = box_mg_hash(node.hash, node.counts, ECS_SIZEOF(node.counts));
        if (captured) {
            node.value = box_mg_value_keep(captured);
            node.hash = box_mg_hash(node.hash, &captured_hash, ECS_SIZEOF(uint64_t));
        }

        for (i = 0; i < link_count; i ++) {
            node.hash = box_mg_hash(node.hash, &nodes[links[i]].hash, ECS_SIZEOF(uint64_t));
        }

        node.hash = node.hash ? node.hash : 1;
        out->index[l] = box_mg_walk_add(w, &node, links, link_count);
    }

done:
    box_mg_value_release(captured);
    ecs_os_free(params);
    for (l = 0; l < w->levels; l ++) {
        ecs_vec_fini_t(NULL, &children[l], int32_t);
    }
}

/** Visit a node entity: check it, then add it and its inputs to the plan for every level.
 *
 * @param w The walk
 * @param e The node entity
 * @param from Name of the node that reads it, NULL for the output
 * @param port The input of from that reads it, NULL for the output
 * @param out Receives the index of the node per level, -1 where it is incomplete or the walk
 * failed
 */
static void box_mg_walk_visit(
    box_mg_walk_ctx_t *w,
    ecs_entity_t e,
    const char *from,
    const char *port,
    box_mg_walk_levels_t *out)
{
    box_mg_walk_levels_t result;
    ecs_map_val_t *mark;
    char *name = NULL;
    int32_t l;
    for (l = 0; l < BOX_LOD_LEVELS_MAX; l ++) {
        result.index[l] = -1;
    }

    if (w->state == BOX_MG_WALK_ERROR) {
        goto done;
    }

    if (!e || !ecs_is_alive(w->world, e)) {
        if (from) {
            box_mg_walk_error(w, "input '%s' of '%s' is a missing node", port, from);
        } else {
            box_mg_walk_error(w, "output is a missing node");
        }

        goto done;
    }

    mark = ecs_map_get(&w->visit, e);
    if (mark) {
        if (!*mark) {
            name = ecs_get_path(w->world, e);
            box_mg_walk_error(w, "'%s' is part of a cycle", name);
        } else {
            result = *ecs_vec_get_t(&w->results, box_mg_walk_levels_t, (int32_t)*mark - 1);
        }

        goto done;
    }

    if (++ w->count > BOX_MESH_GRAPH_NODES) {
        box_mg_walk_error(w, "more than %d nodes", BOX_MESH_GRAPH_NODES);
        goto done;
    }

    box_mg_walk_reach(w, e);
    ecs_map_insert(&w->visit, e, 0);
    name = ecs_get_path(w->world, e);
    box_mg_kind_t *kind = box_mg_walk_kind(w, e, name);
    if (kind && (kind->flags & BOX_MESH_NODE_DETAIL)) {
        box_mg_walk_detail(w, e, kind, name, &result);
    } else if (kind) {
        box_mg_walk_node(w, e, kind, name, &result);
    } else if (w->state != BOX_MG_WALK_ERROR && w->wait) {
        w->state = w->state == BOX_MG_WALK_OK ? BOX_MG_WALK_WAIT : w->state;
    } else {
        box_mg_walk_error(w, "'%s' has no node component", name);
    }

    *ecs_vec_append_t(NULL, &w->results, box_mg_walk_levels_t) = result;
    ecs_map_ensure(&w->visit, e)[0] = (ecs_map_val_t)ecs_vec_count(&w->results);
done:
    ecs_os_free(name);
    *out = result;
}

box_mg_walk_t box_mg_plan_walk(
    const ecs_world_t *world,
    box_mesh_graphs_t *g,
    box_mg_plan_t *plan,
    const char *graph,
    ecs_entity_t output,
    bool wait,
    int32_t first,
    int32_t levels,
    ecs_vec_t *reached,
    int32_t *nodes,
    char **error)
{
    box_mg_walk_ctx_t w = {
        .world = world, .g = g, .plan = plan, .graph = graph, .reached = reached,
        .wait = wait, .first = first, .levels = levels
    };
    box_mg_walk_levels_t result;
    int32_t l;
    ecs_map_init(&w.visit, NULL);
    ecs_vec_init_t(NULL, &w.results, box_mg_walk_levels_t, 0);
    box_mg_walk_visit(&w, output, NULL, NULL, &result);
    for (l = 0; l < levels; l ++) {
        nodes[l] = result.index[l];
        if (w.state == BOX_MG_WALK_OK && nodes[l] < 0) {
            box_mg_walk_error(&w, "output is incomplete");
        }
    }

    ecs_vec_fini_t(NULL, &w.results, box_mg_walk_levels_t);
    ecs_map_fini(&w.visit);
    *error = w.error;

    return w.state;
}

void box_mg_plan_need(
    box_mg_plan_t *plan,
    int32_t node)
{
    box_mg_node_t *n = ecs_vec_get_t(&plan->nodes, box_mg_node_t, node);
    int32_t i, links = 0;
    if (n->needed) {
        goto done;
    }

    n->needed = true;
    if (n->value) {
        goto done;
    }

    for (i = 0; i < BOX_MESH_NODE_INPUTS; i ++) {
        links += n->counts[i];
    }

    for (i = 0; i < links; i ++) {
        box_mg_plan_need(plan, *ecs_vec_get_t(&plan->links, int32_t, n->link + i));
    }

done:
    return;
}

/** Evaluate one node whose inputs have values or errors.
 *
 * @param plan The plan
 * @param n The node
 */
static void box_mg_plan_eval_node(
    box_mg_plan_t *plan,
    box_mg_node_t *n)
{
    box_mg_node_t *nodes = ecs_vec_first_t(&plan->nodes, box_mg_node_t);
    int32_t i, count = 0;
    for (i = 0; i < BOX_MESH_NODE_INPUTS; i ++) {
        count += n->counts[i];
    }

    const int32_t *links = count ? ecs_vec_get_t(&plan->links, int32_t, n->link) : NULL;

    const box_mg_value_t **inputs = ecs_os_calloc_n(const box_mg_value_t*, count + 1);
    for (i = 0; i < count && !n->error; i ++) {
        const box_mg_node_t *child = &nodes[links[i]];
        inputs[i] = child->value;
        if (!child->value) {
            n->error = ecs_os_strdup(child->error ? child->error : "an input has no value");
        }
    }

    if (!n->error && n->eval) {
        box_mg_value_t *value = box_mg_value_new(n->type);
        char *error = NULL;
        if (n->eval(n->params, inputs, n->counts, value, &error)) {
            n->error = flecs_asprintf("node '%s': %s", n->name,
                error ? error : "evaluation failed");
            box_mg_value_release(value);
        } else {
            n->value = value;
            n->computed = true;
        }

        ecs_os_free(error);
    } else if (!n->error) {
        n->error = flecs_asprintf("node '%s' has no value", n->name);
    }

    ecs_os_free(ECS_CONST_CAST(void*, inputs));
}

/** Find the root of the set of a node in the union find of a partition.
 *
 * @param parent Parent of each node
 * @param node The node
 * @return The root of its set
 */
static int32_t box_mg_plan_root(
    int32_t *parent,
    int32_t node)
{
    while (parent[node] != node) {
        parent[node] = parent[parent[node]];
        node = parent[node];
    }

    return node;
}

/** Join the sets of two nodes in the union find of a partition.
 *
 * @param parent Parent of each node
 * @param a A node
 * @param b Another node
 */
static void box_mg_plan_join(
    int32_t *parent,
    int32_t a,
    int32_t b)
{
    a = box_mg_plan_root(parent, a);
    b = box_mg_plan_root(parent, b);
    if (a != b) {
        parent[a > b ? a : b] = a > b ? b : a;
    }
}

/** Whether the plan evaluates a node: a target needs it and it has no value yet.
 *
 * @param n The node
 * @return Whether the node is evaluated
 */
static bool box_mg_plan_evaluates(
    const box_mg_node_t *n)
{
    return n->needed && !n->value && !n->error;
}

int32_t box_mg_plan_partition(
    box_mg_plan_t *plan)
{
    int32_t i, j, count = ecs_vec_count(&plan->nodes);
    int32_t target_count = ecs_vec_count(&plan->targets);
    box_mg_node_t *nodes = ecs_vec_first_t(&plan->nodes, box_mg_node_t);
    box_mg_target_t *targets = ecs_vec_first_t(&plan->targets, box_mg_target_t);
    const int32_t *links = ecs_vec_first_t(&plan->links, int32_t);
    int32_t *parent = ecs_os_malloc_n(int32_t, count ? count : 1);
    for (i = 0; i < count; i ++) {
        parent[i] = i;
    }

    for (i = 0; i < count; i ++) {
        int32_t inputs = 0;
        if (!box_mg_plan_evaluates(&nodes[i])) {
            continue;
        }

        for (j = 0; j < BOX_MESH_NODE_INPUTS; j ++) {
            inputs += nodes[i].counts[j];
        }

        for (j = 0; j < inputs; j ++) {
            if (box_mg_plan_evaluates(&nodes[links[nodes[i].link + j]])) {
                box_mg_plan_join(parent, i, links[nodes[i].link + j]);
            }
        }
    }

    for (i = 0; i < target_count; i ++) {
        int32_t first = -1;
        for (j = 0; j < targets[i].levels; j ++) {
            if (!box_mg_plan_evaluates(&nodes[targets[i].nodes[j]])) {
                continue;
            }

            if (first < 0) {
                first = targets[i].nodes[j];
            } else {
                box_mg_plan_join(parent, first, targets[i].nodes[j]);
            }
        }

        targets[i].component = first;
    }

    plan->components = 0;
    for (i = 0; i < count; i ++) {
        int32_t root = box_mg_plan_root(parent, i);
        nodes[i].component = -1;
        if (box_mg_plan_evaluates(&nodes[i])) {
            nodes[i].component = root == i ? plan->components ++ : nodes[root].component;
        }
    }

    ecs_os_free(plan->live);
    plan->live = ecs_os_calloc_n(int32_t, plan->components ? plan->components : 1);
    for (i = 0; i < target_count; i ++) {
        if (targets[i].component >= 0) {
            targets[i].component = nodes[targets[i].component].component;
            plan->live[targets[i].component] ++;
        }
    }

    if (!plan->lock) {
        plan->lock = ecs_os_mutex_new();
    }

    ecs_os_free(parent);

    return plan->components;
}

void box_mg_plan_drop(
    box_mg_plan_t *plan,
    int32_t target)
{
    box_mg_target_t *t = ecs_vec_get_t(&plan->targets, box_mg_target_t, target);
    if (!t->dropped && t->component >= 0) {
        t->dropped = true;
        ecs_os_mutex_lock(plan->lock);
        plan->live[t->component] --;
        ecs_os_mutex_unlock(plan->lock);
    }
}

/** Whether a record still waits for a target of a component of a plan.
 *
 * @param plan The plan, partitioned
 * @param component The component
 * @return Whether the component is still needed
 */
static bool box_mg_plan_live(
    box_mg_plan_t *plan,
    int32_t component)
{
    ecs_os_mutex_lock(plan->lock);
    bool result = plan->live[component] > 0;
    ecs_os_mutex_unlock(plan->lock);

    return result;
}

void box_mg_plan_eval(
    box_mg_plan_t *plan,
    int32_t component)
{
    int32_t i, count = ecs_vec_count(&plan->nodes);
    box_mg_node_t *nodes = ecs_vec_first_t(&plan->nodes, box_mg_node_t);
    for (i = 0; i < count; i ++) {
        box_mg_node_t *n = &nodes[i];
        if (component >= 0 && n->component != component) {
            continue;
        }

        if (box_mg_plan_evaluates(n)) {
            if (component >= 0 && !box_mg_plan_live(plan, component)) {
                break;
            }

            box_mg_plan_eval_node(plan, n);
        }
    }
}

void box_mg_plan_cache(
    const ecs_world_t *world,
    box_mesh_graphs_t *g,
    box_mg_plan_t *plan,
    int32_t component)
{
    int32_t i, count = ecs_vec_count(&plan->nodes);
    box_mg_node_t *nodes = ecs_vec_first_t(&plan->nodes, box_mg_node_t);
    for (i = 0; i < count; i ++) {
        box_mg_node_t *n = &nodes[i];
        if (!n->computed || !n->value || (component >= 0 && n->component != component)) {
            continue;
        }

        n->computed = false;
        g->stats.evaluated ++;
        box_mg_entry_t *entry = ecs_map_get_deref(&g->cache, box_mg_entry_t, n->hash);
        if (entry) {
            box_mg_value_release(n->value);
            n->value = box_mg_value_keep(entry->value);
        } else {
            entry = ecs_map_insert_alloc_t(&g->cache, box_mg_entry_t, n->hash);
            *entry = (box_mg_entry_t){
                .hash = n->hash,
                .value = box_mg_value_keep(n->value),
                .bytes = box_mg_value_bytes(n->value)
            };
            g->cache_bytes += entry->bytes;
            g->stats.values ++;
        }

        box_mg_cache_touch(g, entry);
    }

    box_mg_cache_trim(world, g);
}

/** Remove an entry from the use order of the cache.
 *
 * @param g The state
 * @param entry The entry
 */
static void box_mg_cache_unlink(
    box_mesh_graphs_t *g,
    box_mg_entry_t *entry)
{
    if (entry->prev) {
        entry->prev->next = entry->next;
    } else if (g->lru_first == entry) {
        g->lru_first = entry->next;
    }

    if (entry->next) {
        entry->next->prev = entry->prev;
    } else if (g->lru_last == entry) {
        g->lru_last = entry->prev;
    }

    entry->prev = entry->next = NULL;
}

void box_mg_cache_touch(
    box_mesh_graphs_t *g,
    box_mg_entry_t *entry)
{
    box_mg_cache_unlink(g, entry);
    entry->prev = g->lru_last;
    if (g->lru_last) {
        g->lru_last->next = entry;
    } else {
        g->lru_first = entry;
    }

    g->lru_last = entry;
}

void box_mg_cache_trim(
    const ecs_world_t *world,
    box_mesh_graphs_t *g)
{
    const MeshGraphCache *settings = ecs_singleton_get(world, MeshGraphCache);
    int64_t budget = settings && settings->budget > 0 ? settings->budget : BOX_MESH_CACHE_BUDGET;
    box_mg_entry_t *entry = g->lru_first;
    while (entry && g->cache_bytes > budget) {
        box_mg_entry_t *next = entry->next;
        if (entry->value->refs == 1) {
            box_mg_cache_unlink(g, entry);
            g->cache_bytes -= entry->bytes;
            g->stats.values --;
            g->stats.evicted ++;
            box_mg_value_release(entry->value);
            ecs_map_remove_free(&g->cache, entry->hash);
        }

        entry = next;
    }

    g->stats.bytes = g->cache_bytes;
}

void box_mg_cache_fini(
    box_mesh_graphs_t *g)
{
    ecs_map_iter_t it = ecs_map_iter(&g->cache);
    while (ecs_map_next(&it)) {
        box_mg_entry_t *entry = ecs_map_ptr(&it);
        box_mg_value_release(entry->value);
    }

    ecs_map_fini(&g->cache);
    g->cache_bytes = 0;
    g->lru_first = g->lru_last = NULL;
}
