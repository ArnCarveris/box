/**
 * @file render/transition_compare.c
 * @brief Comparison of the transitioned components of a node to the last targets the extract
 * sent: the start records of changes, of an added component that animates in from its neutral
 * value and of a removed one that animates out to it.
 */

#include "transitions.h"
#include "packet_transition.h"

_Static_assert(BOX_RENDER_TRANSITION_COMPONENTS <= 32, "a bit per component in node live");

/** Send a start record and remember it as the last one of the slot.
 *
 * @param p The packet
 * @param node The node id
 * @param component The component
 * @param slot The slot of the component, whose value is the target
 * @param spec The transition, NULL to set the value without one
 */
static void box_transition_send(
    box_render_packet_t *p,
    uint32_t node,
    box_render_transition_component_t component,
    box_transition_slot_t *slot,
    const TransitionSpec *spec)
{
    box_render_transition_record_t *r = box_render_packet_transition(
        p, BOX_RENDER_TRANSITION_START, node);
    slot->start = p->time;
    slot->delay = spec ? spec->delay : 0.0f;
    slot->duration = spec ? spec->duration : 0.0f;
    slot->timing_function = spec ? spec->timing_function : Linear;
    r->component = component;
    r->timing_function = slot->timing_function;
    r->bezier = slot->timing_function == CubicBezier ? spec->bezier : (TransitionBezier){0};
    r->delay = slot->delay;
    r->duration = slot->duration;
    r->start = slot->start;
    ecs_os_memcpy(r->value, slot->value, BOX_RENDER_TRANSITION_VALUE);
}

/** Set or widen the per field range of the targets of a transform component, a BoxShadow or
 * a light.
 *
 * @param component The component, nothing for one without BOX_RENDER_TRANSITION_RANGED
 * @param slot The slot of the component
 * @param value A target, in the layout of the component
 * @param reset Whether the range becomes the target alone
 */
static void box_transition_range_add(
    box_render_transition_component_t component,
    box_transition_slot_t *slot,
    const uint8_t *value,
    bool reset)
{
    const box_render_transition_layout_t *layout;
    int32_t i;
    if (!box_render_transition_has(component, BOX_RENDER_TRANSITION_RANGED)) {
        goto done;
    }

    layout = box_render_transition_layout(component);
    for (i = 0; i < BOX_TRANSITION_RANGE && i < layout->count &&
        layout->fields[i].kind != BOX_RENDER_TRANSITION_U8; i ++)
    {
        float v;
        if (layout->fields[i].kind == BOX_RENDER_TRANSITION_F64) {
            double d;
            ecs_os_memcpy(&d, ECS_OFFSET(value, layout->fields[i].offset), ECS_SIZEOF(double));
            v = (float)d;
        } else {
            ecs_os_memcpy(&v, ECS_OFFSET(value, layout->fields[i].offset), ECS_SIZEOF(float));
        }

        slot->lo[i] = reset ? v : glm_min(slot->lo[i], v);
        slot->hi[i] = reset ? v : glm_max(slot->hi[i], v);
    }
done:
    return;
}

bool box_transitions_opts(
    const ecs_world_t *world,
    box_render_transition_component_t component,
    const TransitionSpec *spec,
    bool remove)
{
    return spec && (remove ? spec->on_remove : spec->on_add) &&
        box_transition_neutral_supported(world, box_transitions_id(component), remove);
}

/** Start a transition of a slot to a new target, from the value the node renders.
 *
 * @param p The packet
 * @param node The node id
 * @param component The component
 * @param slot The slot of the component
 * @param spec The transition
 * @param packed The target, packed
 */
static void box_transition_change(
    box_render_packet_t *p,
    uint32_t node,
    box_render_transition_component_t component,
    box_transition_slot_t *slot,
    const TransitionSpec *spec,
    const uint8_t *packed)
{
    if (!box_render_transition_running(slot->start, slot->delay, slot->duration, p->time)) {
        box_transition_range_add(component, slot, slot->value, true);
    }

    box_transition_range_add(component, slot, packed, false);
    box_render_transition_widen(component, spec, slot->lo, slot->hi);
    ecs_os_memcpy(slot->value, packed, BOX_RENDER_TRANSITION_VALUE);
    box_transition_send(p, node, component, slot, spec);
}

void box_transitions_each_instance(
    ecs_world_t *world,
    box_render_transitions_t *s,
    ecs_entity_t e,
    ecs_map_t *visited,
    box_transitions_table_filter_t filter,
    box_transitions_instance_action_t action,
    void *ctx)
{
    int32_t i, row;
    ecs_vec_clear(&s->instances);
    if (!visited || !ecs_map_get(visited, e)) {
        if (visited) {
            ecs_map_insert(visited, e, 1);
        }

        if (filter) {
            filter(world, s, ecs_get_table(world, e), ctx);
        }

        action(world, s, e, -1, ctx);
        *ecs_vec_append_t(NULL, &s->instances, ecs_entity_t) = e;
    }

    while (ecs_vec_count(&s->instances)) {
        ecs_entity_t cur = *ecs_vec_last_t(&s->instances, ecs_entity_t);
        ecs_vec_remove_last(&s->instances);
        ecs_vec_clear(&s->instance_tables);
        ecs_iter_t it = ecs_each_id(world, ecs_pair(EcsIsA, cur));
        while (ecs_each_next(&it)) {
            *ecs_vec_append_t(NULL, &s->instance_tables, ecs_table_t*) = it.table;
        }

        for (i = 0; i < ecs_vec_count(&s->instance_tables); i ++) {
            ecs_table_t *table = *ecs_vec_get_t(&s->instance_tables, ecs_table_t*, i);
            bool bases = ecs_table_has_flags(table, EcsTableHasTraversable);
            bool reads = !filter || filter(world, s, table, ctx);
            if (!reads && !bases) {
                continue;
            }

            const ecs_entity_t *entities = ecs_table_entities(table);
            for (row = 0; row < ecs_table_count(table); row ++) {
                ecs_entity_t inst = entities[row];
                bool base = bases && ecs_id_in_use(world, ecs_pair(EcsIsA, inst));
                if ((!reads && !base) || (visited && ecs_map_get(visited, inst))) {
                    continue;
                }

                if (visited) {
                    ecs_map_insert(visited, inst, 1);
                }

                if (reads) {
                    action(world, s, inst, row, ctx);
                }

                if (base) {
                    *ecs_vec_append_t(NULL, &s->instances, ecs_entity_t) = inst;
                }
            }
        }
    }
}

/** Mark the shapes of an entity as changed, an action of box_transitions_each_instance.
 *
 * @param world The world
 * @param s The state of the extract
 * @param e The entity
 * @param row Unused
 * @param ctx Unused
 */
static void box_transition_lobe_mark(
    ecs_world_t *world,
    box_render_transitions_t *s,
    ecs_entity_t e,
    int32_t row,
    void *ctx)
{
    (void)row;
    (void)ctx;
    box_draws_mark(world, s->draws, e, BOX_DRAW_ALL | BOX_DRAW_KEY);
}

/** Mark the shapes that read the material lobes of an entity as changed: the entity and its
 * IsA instances, down every level.
 *
 * @param world The world
 * @param s The state of the extract
 * @param e The entity of a node
 */
static void box_transition_lobe_left(
    ecs_world_t *world,
    box_render_transitions_t *s,
    ecs_entity_t e)
{
    if (s->draws && ecs_is_alive(world, e)) {
        box_transitions_each_instance(world, s, e, NULL, NULL, box_transition_lobe_mark, NULL);
    }
}

void box_transitions_lobes_left(
    ecs_world_t *world,
    box_render_transitions_t *s,
    const box_transition_node_t *node)
{
    bool leaving = false;
    int32_t c;
    for (c = 0; (node->live >> c) && !leaving; c ++) {
        leaving = (node->live & (1u << c)) &&
            box_transitions_slot(node, (box_render_transition_component_t)c)->leaving &&
            box_render_transition_has((box_render_transition_component_t)c,
                BOX_RENDER_TRANSITION_LOBE);
    }

    if (leaving) {
        box_transition_lobe_left(world, s, node->entity);
    }
}

void box_transitions_compare(
    ecs_world_t *world,
    box_render_transitions_t *s,
    box_render_packet_t *p,
    ecs_entity_t e,
    uint32_t node,
    box_render_transition_component_t component,
    box_transition_slot_t *slot,
    const TransitionSpec *spec,
    const void *value)
{
    uint8_t packed[BOX_RENDER_TRANSITION_VALUE];
    bool added = slot->absent, leaving = slot->leaving;
    bool light = component == BOX_RENDER_TRANSITION_POINT_LIGHT ||
        component == BOX_RENDER_TRANSITION_SPOT_LIGHT;
    bool same = spec && value && slot->present &&
        box_render_transition_equal(component, slot->value, value);
    slot->absent = false;
    if (value && (!same || light)) {
        box_render_transition_pack(component, value, packed);
    }

    if (spec && value) {
        if (!slot->present && added && box_transitions_opts(world, component, spec, false)) {
            box_render_transition_neutral(component, packed, slot->value);
            box_transition_range_add(component, slot, slot->value, true);
            slot->present = true;
            box_transition_send(p, node, component, slot, NULL);
            box_transition_change(p, node, component, slot, spec, packed);
        } else if (!slot->present) {
            ecs_os_memcpy(slot->value, packed, BOX_RENDER_TRANSITION_VALUE);
            box_transition_range_add(component, slot, packed, true);
            slot->present = true;
            box_transition_send(p, node, component, slot, NULL);
        } else if (!same) {
            box_transition_change(p, node, component, slot, spec, packed);
        } else if (light) {
            ecs_os_memcpy(slot->value, packed, BOX_RENDER_TRANSITION_VALUE);
        }

        slot->leaving = false;
    } else if (slot->leaving && !value && box_transitions_opts(world, component, spec, true) &&
        !ecs_has_id(world, e, box_transitions_id(component)))
    {
        if (!box_render_transition_running(slot->start, slot->delay, slot->duration, p->time)) {
            slot->present = false;
            slot->leaving = false;
        }
    } else if (slot->present && !value && !slot->leaving &&
        box_transitions_opts(world, component, spec, true) &&
        !ecs_has_id(world, e, box_transitions_id(component)))
    {
        box_render_transition_neutral(component, slot->value, packed);
        box_transition_change(p, node, component, slot, spec, packed);
        slot->leaving = true;
    } else if (slot->present) {
        if (value) {
            ecs_os_memcpy(slot->value, packed, BOX_RENDER_TRANSITION_VALUE);
            box_transition_range_add(component, slot, packed, true);
        }

        box_transition_send(p, node, component, slot, NULL);
        slot->present = false;
        slot->leaving = false;
    }

    if (!value && box_transitions_opts(world, component, spec, false)) {
        slot->absent = !ecs_has_id(world, e, box_transitions_id(component));
    }

    if (slot->leaving) {
        s->leaving ++;
    } else if (leaving && box_render_transition_has(component, BOX_RENDER_TRANSITION_LOBE)) {
        box_transition_lobe_left(world, s, e);
    }
}

bool box_transitions_runs(
    const box_transition_node_t *node,
    double time)
{
    bool result = node->live && time < node->until;
    int32_t c;
    for (c = BOX_RENDER_TRANSITION_POINT_LIGHT; !result && node->live &&
        c <= BOX_RENDER_TRANSITION_SPOT_LIGHT; c ++)
    {
        result = box_transitions_slot_runs(node, (box_render_transition_component_t)c, time);
    }

    return result;
}

bool box_transitions_slot_runs(
    const box_transition_node_t *node,
    box_render_transition_component_t component,
    double time)
{
    const box_transition_slot_t *slot = node->live & (1u << component)
        ? box_transitions_slot(node, component) : NULL;

    return slot && slot->present && (slot->leaving ||
        box_render_transition_running(slot->start, slot->delay, slot->duration, time));
}

void box_transitions_advance(
    ecs_world_t *world,
    box_render_transitions_t *s,
    box_transition_node_t *node,
    double time)
{
    bool lobe_left = false;
    int32_t c;
    for (c = 0; node->live >> c; c ++) {
        box_transition_slot_t *slot = box_transitions_slot(
            node, (box_render_transition_component_t)c);
        if (!(node->live & (1u << c)) || !slot->leaving) {
            continue;
        }

        if (box_render_transition_running(slot->start, slot->delay, slot->duration, time)) {
            s->leaving ++;
        } else {
            slot->present = false;
            slot->leaving = false;
            box_transitions_track(node, (box_render_transition_component_t)c);
            lobe_left |= box_render_transition_has(
                (box_render_transition_component_t)c, BOX_RENDER_TRANSITION_LOBE);
        }
    }

    if (lobe_left) {
        box_transition_lobe_left(world, s, node->entity);
    }
}

const box_transition_node_t* box_transitions_running(
    const box_render_transitions_t *s,
    int32_t index,
    int32_t *id)
{
    *id = *ecs_vec_get_t(&s->running, int32_t, index);

    return ecs_vec_get_t(&s->nodes, box_transition_node_t, *id);
}

bool box_transitions_specs(
    const ecs_world_t *world,
    const Transition *map,
    void *const *columns,
    const TransitionSpec **specs,
    uint32_t *mask)
{
    bool result = false;
    int32_t c;
    ecs_os_memset_n(specs, 0, const TransitionSpec*, BOX_RENDER_TRANSITION_COMPONENTS);
    *mask = 0;
    if (!ecs_map_is_init(map)) {
        goto done;
    }

    ecs_map_iter_t it = ecs_map_iter(map);
    while (ecs_map_next(&it)) {
        ecs_entity_t cid = ecs_map_key(&it);
        const TransitionSpec *spec = ecs_map_ptr(&it);
        for (c = 0; c < BOX_RENDER_TRANSITION_COMPONENTS; c ++) {
            box_render_transition_component_t component = (box_render_transition_component_t)c;
            if (box_transitions_id(component) != cid) {
                continue;
            }

            if (spec && box_transition_valid(world, cid, spec)) {
                specs[c] = spec;
                *mask |= 1u << c;
                result |= columns[c] || box_transitions_opts(world, component, spec, false) ||
                    box_transitions_opts(world, component, spec, true);
            }

            break;
        }
    }

done:
    return result;
}

box_transition_slot_t* box_transitions_slot(
    const box_transition_node_t *node,
    box_render_transition_component_t component)
{
    box_transition_slot_t *result = NULL;
    if (node->stored & (1u << component)) {
        result = &node->slots[box_render_transition_index(node->stored, component)];
    }

    return result;
}

void box_transitions_slots_fit(
    box_transition_node_t *node,
    uint32_t mask)
{
    box_transition_slot_t *slots = NULL;
    int32_t c, i = 0;
    if (mask == node->stored) {
        goto done;
    }

    if (mask) {
        slots = ecs_os_malloc_n(box_transition_slot_t,
            box_render_transition_index(mask, BOX_RENDER_TRANSITION_COMPONENTS));
    }

    for (c = 0; mask >> c; c ++) {
        const box_transition_slot_t *slot;
        if (!(mask & (1u << c))) {
            continue;
        }

        slot = box_transitions_slot(node, (box_render_transition_component_t)c);
        if (slot) {
            slots[i ++] = *slot;
        } else {
            ecs_os_memset_t(&slots[i ++], 0, box_transition_slot_t);
        }
    }

    ecs_os_free(node->slots);
    node->slots = slots;
    node->stored = mask;
done:
    return;
}

void box_transitions_track(
    box_transition_node_t *node,
    box_render_transition_component_t component)
{
    const box_transition_slot_t *slot = box_transitions_slot(node, component);
    uint32_t bit = 1u << component;
    double end = slot->start + (double)slot->delay +
        (slot->duration > 0.0f ? (double)slot->duration : 0.0);
    node->live = (slot->present || slot->leaving || slot->absent)
        ? (node->live | bit) : (node->live & ~bit);
    if (end > node->until) {
        node->until = end;
    }
}
