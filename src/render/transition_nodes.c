/**
 * @file render/transition_nodes.c
 * @brief Nodes of the transition extract and the entities it visits: a change detecting query
 * finds the tables whose Transition, transitioned components or Disabled changed, owned or
 * inherited over IsA, and the extract visits their entities and advances the nodes whose
 * transitions run or leave without visiting them.
 *
 * The first extract visits every entity of the query, so entities made before the query
 * existed get their nodes.
 */

#include "transitions.h"
#include "packet_transition.h"

ECS_COMPONENT_DECLARE(TransitionNode);

/** Copy TransitionNode values: a copy is a new entity that has no node yet.
 *
 * @param dst The destination components
 * @param src The source components
 * @param count Number of components
 * @param ti Type info
 */
static void box_transitions_node_copy(
    void *dst,
    const void *src,
    int32_t count,
    const ecs_type_info_t *ti)
{
    (void)src;
    ecs_os_memset(dst, 0, ti->size * count);
}

/** Move TransitionNode values with the entity they belong to.
 *
 * @param dst The destination components
 * @param src The source components
 * @param count Number of components
 * @param ti Type info
 */
static void box_transitions_node_move(
    void *dst,
    void *src,
    int32_t count,
    const ecs_type_info_t *ti)
{
    ecs_os_memcpy(dst, src, ti->size * count);
}

void box_transitions_node_define(
    ecs_world_t *world)
{
    ECS_COMPONENT_DEFINE(world, TransitionNode);
    ecs_set_hooks(world, TransitionNode, {
        .ctor = flecs_default_ctor,
        .copy = box_transitions_node_copy,
        .move = box_transitions_node_move
    });
    ecs_add_pair(world, ecs_id(TransitionNode), EcsOnInstantiate, EcsDontInherit);
}

/** Give an entity a node, reusing a freed id first, send its creation and add it to the nodes
 * whose id box_transitions_created stores in the TransitionNode of their entity, which moves
 * the entity to another table.
 *
 * @param s The state of the extract
 * @param p The packet
 * @param entity The entity
 * @return The node id
 */
static uint32_t box_transitions_node_new(
    box_render_transitions_t *s,
    box_render_packet_t *p,
    ecs_entity_t entity)
{
    uint32_t result;
    int32_t free_count = ecs_vec_count(&s->free);
    if (free_count) {
        result = *ecs_vec_get_t(&s->free, uint32_t, free_count - 1);
        ecs_vec_remove_last(&s->free);
    } else {
        result = (uint32_t)ecs_vec_count(&s->nodes);
        if (!result) {
            ecs_os_memset_t(ecs_vec_append_t(NULL, &s->nodes, box_transition_node_t), 0,
                box_transition_node_t);
            result = 1;
        }

        ecs_vec_append_t(NULL, &s->nodes, box_transition_node_t);
    }

    box_transition_node_t *node = ecs_vec_get_t(
        &s->nodes, box_transition_node_t, (int32_t)result);
    ecs_os_memset_t(node, 0, box_transition_node_t);
    node->entity = entity;
    s->node_count ++;
    box_render_packet_transition(p, BOX_RENDER_TRANSITION_CREATE, result);
    *ecs_vec_append_t(NULL, &s->created, uint32_t) = result;

    return result;
}

/** Store the ids of the nodes made since the last call in the TransitionNode of their entity,
 * after the visits that made them so that the entities do not move while visited.
 *
 * @param world The world
 * @param s The state of the extract
 */
static void box_transitions_created(
    ecs_world_t *world,
    box_render_transitions_t *s)
{
    int32_t i;
    for (i = 0; i < ecs_vec_count(&s->created); i ++) {
        uint32_t id = *ecs_vec_get_t(&s->created, uint32_t, i);
        const box_transition_node_t *node = box_transitions_node_state(s, id);
        if (node && node->entity && ecs_is_alive(world, node->entity)) {
            ecs_ensure(world, node->entity, TransitionNode)->id = id;
        }
    }

    ecs_vec_clear(&s->created);
}

/** Add a node to the active nodes or remove it from them.
 *
 * @param s The state of the extract
 * @param node The node
 * @param id The node id
 * @param active Whether a transition of the node runs or a slot leaves
 */
static void box_transitions_node_activate(
    box_render_transitions_t *s,
    box_transition_node_t *node,
    uint32_t id,
    bool active)
{
    uint32_t moved;
    if (active && !node->active) {
        *ecs_vec_append_t(NULL, &s->active, uint32_t) = id;
        node->active = ecs_vec_count(&s->active);
    } else if (!active && node->active) {
        moved = *ecs_vec_last_t(&s->active, uint32_t);
        *ecs_vec_get_t(&s->active, uint32_t, node->active - 1) = moved;
        ecs_vec_get_t(&s->nodes, box_transition_node_t, (int32_t)moved)->active = node->active;
        ecs_vec_remove_last(&s->active);
        node->active = 0;
    }
}

/** Send the destruction of a node and free its id.
 *
 * @param world The world
 * @param s The state of the extract
 * @param p The packet
 * @param id The node id
 */
static void box_transitions_node_free(
    ecs_world_t *world,
    box_render_transitions_t *s,
    box_render_packet_t *p,
    uint32_t id)
{
    box_transition_node_t *node = ecs_vec_get_t(&s->nodes, box_transition_node_t, (int32_t)id);
    box_render_packet_transition(p, BOX_RENDER_TRANSITION_DESTROY, id);
    box_transitions_lobes_left(world, s, node);
    box_transitions_node_activate(s, node, id, false);
    box_transitions_slots_fit(node, 0);
    s->node_count --;
    node->entity = 0;
    *ecs_vec_append_t(NULL, &s->free, uint32_t) = id;
}

/** Check whether a node has a slot that leaves.
 *
 * @param node The node
 * @return Whether one of its slots leaves
 */
static bool box_transitions_node_leaves(
    const box_transition_node_t *node)
{
    bool result = false;
    int32_t c;
    for (c = 0; (node->live >> c) && !result; c ++) {
        result = (node->live & (1u << c)) &&
            box_transitions_slot(node, (box_render_transition_component_t)c)->leaving;
    }

    return result;
}

/** Compare the transitioned components of an entity to the last targets its node sent, giving
 * it a node when it becomes one and freeing its node when it no longer is one.
 *
 * An entity is a node when it is enabled and owns Transition, or inherits it and owns a value
 * it lists or one of its entries animates in or out. A node that runs or leaves is active.
 *
 * @param world The world
 * @param s The state of the extract
 * @param p The packet
 * @param e The entity
 * @param id The node id of its TransitionNode, 0 for none
 * @param is_node Whether the entity is a node
 * @param values The value of each transitioned component the entity owns, NULL for none
 * @param specs The spec of each component its Transition map lists, NULL for none
 * @param mask 1 << component per component with a spec
 */
static void box_transitions_visit(
    ecs_world_t *world,
    box_render_transitions_t *s,
    box_render_packet_t *p,
    ecs_entity_t e,
    uint32_t id,
    bool is_node,
    void *const *values,
    const TransitionSpec *const *specs,
    uint32_t mask)
{
    box_transition_node_t *node = box_transitions_node_state(s, id);
    uint32_t visit;
    int32_t c;
    if (node && node->entity != e) {
        node = NULL;
        id = 0;
    }

    if (node && node->seen == s->stamp) {
        goto done;
    }

    if (!is_node) {
        if (node) {
            box_transitions_node_free(world, s, p, id);
        }

        goto done;
    }

    if (!node) {
        id = box_transitions_node_new(s, p, e);
        node = ecs_vec_get_t(&s->nodes, box_transition_node_t, (int32_t)id);
    }

    node->seen = s->stamp;
    node->listed = mask;
    visit = mask | node->live;
    box_transitions_slots_fit(node, visit);
    for (c = 0; visit >> c; c ++) {
        box_render_transition_component_t component = (box_render_transition_component_t)c;
        if (visit & (1u << c)) {
            box_transitions_compare(world, s, p, e, id, component,
                box_transitions_slot(node, component), specs[c], values[c]);
            box_transitions_track(node, component);
        }
    }

    box_transitions_slots_fit(node, mask | node->live);

    box_transitions_node_activate(s, node, id,
        box_transitions_runs(node, p->time) || box_transitions_node_leaves(node));
done:
    return;
}

/** Visit the entities of a table of the query that changed, resolving the specs once for the
 * table when it inherits Transition and reading the values from the fields of the query.
 *
 * @param world The world
 * @param s The state of the extract
 * @param p The packet
 * @param it The iterator of the query at the table
 */
static void box_transitions_visit_table(
    ecs_world_t *world,
    box_render_transitions_t *s,
    box_render_packet_t *p,
    ecs_iter_t *it)
{
    void *columns[BOX_RENDER_TRANSITION_COMPONENTS];
    void *values[BOX_RENDER_TRANSITION_COMPONENTS];
    ecs_size_t sizes[BOX_RENDER_TRANSITION_COMPONENTS];
    const TransitionSpec *specs[BOX_RENDER_TRANSITION_COMPONENTS];
    const Transition *maps = NULL;
    const TransitionNode *own = NULL;
    bool owns = ecs_field_is_self(it, 0), listed = false;
    uint32_t mask = 0;
    int32_t i, c;
    if (!ecs_table_has_flags(it->table, EcsTableIsDisabled)) {
        maps = ecs_field(it, Transition, 0);
    }

    if (ecs_field_is_set(it, BOX_RENDER_TRANSITION_COMPONENTS + 1)) {
        own = ecs_field(it, TransitionNode, BOX_RENDER_TRANSITION_COMPONENTS + 1);
    }

    for (c = 0; c < BOX_RENDER_TRANSITION_COMPONENTS; c ++) {
        int8_t field = (int8_t)(c + 1);
        columns[c] = NULL;
        sizes[c] = 0;
        if (ecs_field_is_set(it, field) && ecs_field_is_self(it, field)) {
            sizes[c] = (ecs_size_t)ecs_field_size(it, field);
            columns[c] = ecs_field_w_size(it, (size_t)sizes[c], field);
        }
    }

    if (maps && !owns) {
        listed = box_transitions_specs(world, s, maps, columns, specs, &mask);
    }

    for (i = 0; i < it->count; i ++) {
        for (c = 0; c < BOX_RENDER_TRANSITION_COMPONENTS; c ++) {
            values[c] = columns[c] ? ECS_ELEM(columns[c], sizes[c], i) : NULL;
        }

        if (maps && owns) {
            listed = box_transitions_specs(world, s, &maps[i], values, specs, &mask);
        }

        box_transitions_visit(world, s, p, it->entities[i], own ? own[i].id : 0,
            maps && (listed || owns), values, specs, mask);
    }
}

/** Visit an entity that lost Transition, which leaves the query when it no longer inherits it.
 *
 * @param world The world
 * @param s The state of the extract
 * @param p The packet
 * @param e The entity
 */
static void box_transitions_visit_entity(
    ecs_world_t *world,
    box_render_transitions_t *s,
    box_render_packet_t *p,
    ecs_entity_t e)
{
    void *values[BOX_RENDER_TRANSITION_COMPONENTS];
    const TransitionSpec *specs[BOX_RENDER_TRANSITION_COMPONENTS];
    ecs_table_t *table = ecs_get_table(world, e);
    const TransitionNode *own = ecs_get(world, e, TransitionNode);
    const Transition *map = NULL;
    uint32_t mask = 0;
    bool listed = false;
    int32_t c;
    if (table && !ecs_table_has_flags(table, EcsTableIsDisabled)) {
        map = ecs_get(world, e, Transition);
    }

    for (c = 0; c < BOX_RENDER_TRANSITION_COMPONENTS; c ++) {
        values[c] = ecs_get_mut_id(world, e,
            box_transitions_id((box_render_transition_component_t)c));
    }

    if (map) {
        listed = box_transitions_specs(world, s, map, values, specs, &mask);
    }

    box_transitions_visit(world, s, p, e, own ? own->id : 0,
        map && (listed || ecs_owns(world, e, Transition)), values, specs, mask);
    box_transitions_created(world, s);
}

/** Visit the entities of the tables of the query whose Transition, transitioned components or
 * table changed since the last extract. A table the query matches anew counts as changed, so
 * the first extract visits every entity.
 *
 * @param world The world
 * @param s The state of the extract
 * @param p The packet, acquired when a table changed and NULL is passed
 * @return The packet
 */
static box_render_packet_t* box_transitions_collect(
    ecs_world_t *world,
    box_render_transitions_t *s,
    box_render_packet_t *p)
{
    ecs_iter_t it = ecs_query_iter(world, s->query);
    while (ecs_query_next(&it)) {
        if (ecs_iter_changed(&it)) {
            if (!p) {
                p = box_render_packet(world);
            }

            box_transitions_visit_table(world, s, p, &it);
        }
    }

    box_transitions_created(world, s);

    return p;
}

/** Advance the active nodes no change visited in this extract, drop the nodes that went idle
 * and fill the running list with the nodes in which a transition runs.
 *
 * @param world The world
 * @param s The state of the extract
 * @param p The packet
 */
static void box_transitions_sweep(
    ecs_world_t *world,
    box_render_transitions_t *s,
    box_render_packet_t *p)
{
    int32_t i;
    for (i = ecs_vec_count(&s->active) - 1; i >= 0; i --) {
        uint32_t id = *ecs_vec_get_t(&s->active, uint32_t, i);
        box_transition_node_t *node = ecs_vec_get_t(&s->nodes, box_transition_node_t, (int32_t)id);
        if (!ecs_is_alive(world, node->entity)) {
            box_transitions_node_free(world, s, p, id);
            continue;
        }

        if (node->seen != s->stamp) {
            box_transitions_advance(world, s, node, p->time);
        }

        if (box_transitions_runs(node, p->time)) {
            *ecs_vec_append_t(NULL, &s->running, int32_t) = (int32_t)id;
            box_render_redraw_live(p, box_view_scene_of(world, node->entity));
        } else if (!box_transitions_node_leaves(node)) {
            box_transitions_node_activate(s, node, id, false);
        }
    }
}

box_render_packet_t* box_transitions_changes(
    ecs_world_t *world,
    box_render_transitions_t *s)
{
    box_render_packet_t *p = NULL;
    int32_t i;
    s->stamp ++;
    s->leaving = 0;
    ecs_vec_clear(&s->running);

    if (s->node_count || ecs_vec_count(&s->dirty)) {
        p = box_render_packet(world);
    }

    for (i = 0; i < ecs_vec_count(&s->gone); i ++) {
        uint32_t id = *ecs_vec_get_t(&s->gone, uint32_t, i);
        const box_transition_node_t *node = box_transitions_node_state(s, id);
        if (node && !ecs_is_alive(world, node->entity)) {
            box_transitions_node_free(world, s, p, id);
        }
    }

    p = box_transitions_collect(world, s, p);

    for (i = 0; i < ecs_vec_count(&s->dirty); i ++) {
        ecs_entity_t e = *ecs_vec_get_t(&s->dirty, ecs_entity_t, i);
        if (ecs_is_alive(world, e)) {
            box_transitions_visit_entity(world, s, p, e);
        }
    }

    if (ecs_vec_count(&s->active)) {
        box_transitions_sweep(world, s, p);
    }

    ecs_vec_clear(&s->gone);
    ecs_vec_clear(&s->dirty);

    return p;
}

/** Add the entities that lose Transition, owned or inherited, to the changed entities: they
 * leave the query, so only this event has their nodes visited and freed.
 *
 * @param it The iterator of the observer
 */
static void BoxTransitionsOnRemove(
    ecs_iter_t *it)
{
    box_render_transitions_t *s = it->ctx;
    ecs_os_memcpy_n(ecs_vec_grow_t(NULL, &s->dirty, ecs_entity_t, it->count),
        it->entities, ecs_entity_t, it->count);
}

/** Add the nodes of entities that lose TransitionNode, as deleted ones do, to the nodes the
 * next extract frees when their entity is gone.
 *
 * @param it The iterator of the observer
 */
static void BoxTransitionsOnNodeRemove(
    ecs_iter_t *it)
{
    box_render_transitions_t *s = it->ctx;
    const TransitionNode *ids = ecs_field(it, TransitionNode, 0);
    int32_t i;
    for (i = 0; i < it->count; i ++) {
        if (ids[i].id) {
            *ecs_vec_append_t(NULL, &s->gone, uint32_t) = ids[i].id;
        }
    }
}

/** Register an observer that runs with the state of the extract as it->ctx while the world has
 * it.
 *
 * @param world The world
 * @param name Name of the observer
 * @param desc The observer, without entity, callback and context
 * @param callback The callback
 */
static void box_transitions_observer(
    ecs_world_t *world,
    const char *name,
    ecs_observer_desc_t desc,
    ecs_iter_action_t callback)
{
    desc.entity = ecs_entity(world, { .name = name });
    desc.callback = callback;
    desc.query.flags |= EcsQueryMatchPrefab | EcsQueryMatchDisabled;
    box_types_state_observer(world, ecs_id(RenderTransitionState), &desc);
}

void box_transitions_tracking(
    ecs_world_t *world,
    box_render_transitions_t *s)
{
    ecs_query_desc_t desc = {
        .entity = ecs_entity(world, { .name = "Transitions" }),
        .terms = {{
            .id = ecs_id(Transition),
            .src.id = EcsSelf | EcsUp,
            .trav = EcsIsA,
            .inout = EcsIn
        }},
        .flags = EcsQueryMatchPrefab | EcsQueryMatchDisabled | EcsQueryDetectChanges,
        .cache_kind = EcsQueryCacheAuto
    };
    int32_t c;
    for (c = 0; c < BOX_RENDER_TRANSITION_COMPONENTS; c ++) {
        ecs_entity_t id = box_transitions_id((box_render_transition_component_t)c);
        bool inherit = ecs_has_pair(world, id, EcsOnInstantiate, EcsInherit);
        desc.terms[c + 1] = (ecs_term_t){
            .id = id,
            .src.id = inherit ? EcsSelf | EcsUp : EcsSelf,
            .trav = inherit ? EcsIsA : 0,
            .inout = EcsIn,
            .oper = EcsOptional
        };
    }

    desc.terms[BOX_RENDER_TRANSITION_COMPONENTS + 1] = (ecs_term_t){
        .id = ecs_id(TransitionNode),
        .src.id = EcsSelf,
        .inout = EcsIn,
        .oper = EcsOptional
    };
    s->query = ecs_query_init(world, &desc);
    box_transitions_observer(world, "TransitionsOnRemove", (ecs_observer_desc_t){
        .query.terms = {{ .id = ecs_id(Transition), .src.id = EcsSelf | EcsUp, .trav = EcsIsA }},
        .events = { EcsOnRemove } }, BoxTransitionsOnRemove);
    box_transitions_observer(world, "TransitionsOnNodeRemove", (ecs_observer_desc_t){
        .query.terms = {{ .id = ecs_id(TransitionNode) }},
        .events = { EcsOnRemove } }, BoxTransitionsOnNodeRemove);
}
