/**
 * @file render/transition_owners.c
 * @brief Where the entities a walk of the transition extract visits read their material
 * components from: the node of the entity, of the IsA base that owns the value, or of the node
 * that leaves it, resolved once per table for the walks of material transitions.
 */

#include "transitions.h"
#include "packet_transition.h"

bool box_transitions_slot_leaving(
    const box_render_transitions_t *s,
    uint32_t node,
    box_render_transition_component_t component)
{
    const box_transition_node_t *n = box_transitions_node_state(s, node);

    const box_transition_slot_t *slot = n && (n->live & (1u << component))
        ? box_transitions_slot(n, component) : NULL;

    return slot && slot->present && slot->leaving;
}

/** Find the node that leaves a component an entity no longer has, owned or inherited: the
 * node of the entity itself, or of the nearest IsA base that left it.
 *
 * @param world The world
 * @param s The state of the extract
 * @param e The entity
 * @param component The component
 * @param depth Levels of IsA walked, which bounds the walk
 * @return The node, 0 for none
 */
static uint32_t box_transition_leaving_node(
    const ecs_world_t *world,
    const box_render_transitions_t *s,
    ecs_entity_t e,
    box_render_transition_component_t component,
    int32_t depth)
{
    uint32_t result = box_render_transitions_node(s, e);
    ecs_entity_t base;
    int32_t i;
    if (result && box_transitions_slot_leaving(s, result, component)) {
        goto done;
    }

    result = 0;
    for (i = 0; !result && depth < 32 && (base = ecs_get_target(world, e, EcsIsA, i)); i ++) {
        result = box_transition_leaving_node(world, s, base, component, depth + 1);
    }
done:
    return result;
}

uint32_t box_transitions_owner(
    const ecs_world_t *world,
    const box_render_transitions_t *s,
    ecs_entity_t e,
    box_render_transition_component_t component)
{
    ecs_entity_t owner = ecs_get_target_for_id(world, e, EcsIsA, box_transitions_id(component));
    uint32_t result = owner ? box_render_transitions_node(s, owner) : 0;
    if (!owner && s->leaving) {
        result = box_transition_leaving_node(world, s, e, component, 0);
    }

    return result;
}

/** Check whether a table has a component, owned or inherited over IsA.
 *
 * @param world The world
 * @param table The table
 * @param id The component
 * @param src Receives the IsA base it comes from, 0 when owned or not found, may be NULL
 * @return Whether the table has it
 */
static bool box_transition_table_has(
    const ecs_world_t *world,
    const ecs_table_t *table,
    ecs_id_t id,
    ecs_entity_t *src)
{
    return ecs_search_relation(world, table, 0, id, EcsIsA, EcsSelf | EcsUp, src, NULL,
        NULL) != -1;
}

void box_transitions_table_resolve(
    const ecs_world_t *world,
    const box_render_transitions_t *s,
    const ecs_table_t *table,
    box_transition_table_t *t)
{
    ecs_entity_t src, base;
    uint32_t materials = BOX_TRANSITION_MASK_TABLE;
    bool prefab, slot, shape, mesh, text;
    int32_t c, j;
    ecs_os_memset_t(t, 0, box_transition_table_t);
    t->table = table;
    if (!table) {
        goto done;
    }

    for (c = 0; materials >> c; c ++) {
        box_render_transition_component_t component = (box_render_transition_component_t)c;
        src = 0;
        if (!(materials & (1u << c))) {
            continue;
        } else if (!box_transition_table_has(world, table, box_transitions_id(component), &src)) {
            t->absent |= 1u << c;
            for (j = 0; s->leaving && !t->nodes[c] &&
                (base = ecs_table_get_target(world, table, EcsIsA, j)); j ++)
            {
                t->nodes[c] = box_transition_leaving_node(world, s, base, component, 1);
            }
        } else if (src) {
            t->nodes[c] = box_render_transitions_node(s, src);
        } else {
            t->owned |= 1u << c;
        }
    }

    if (ecs_table_has_id(world, table, ecs_id(Border))) {
        t->owned |= 1u << BOX_RENDER_TRANSITION_BORDER;
    }

    src = 0;
    prefab = ecs_table_has_flags(ECS_CONST_CAST(ecs_table_t*, table), EcsTableIsPrefab);
    slot = box_transition_table_has(world, table, ecs_id(DrawSlot), NULL);
    shape = box_transition_table_has(world, table, ecs_id(Shape2D), &src);
    mesh = box_transition_table_has(world, table, ecs_id(ShapeMesh), NULL);
    text = box_transition_table_has(world, table, ecs_id(TextSlots), NULL);
    t->glyphs = !prefab && text;
    t->shape_owned = !prefab && slot && shape && !src;
    t->shape = !prefab && slot && src ? ecs_get(world, src, Shape2D) : NULL;
    t->claims = !prefab && slot && mesh && !shape &&
        ecs_table_has_id(world, table, ecs_id(MaterialId));
    t->reads = ecs_table_has_id(world, table, ecs_id(MaterialId)) || text || (slot && shape);
done:
    return;
}

uint32_t box_transitions_table_shading(
    const box_transition_table_t *t,
    const Shape2D *shape)
{
    uint32_t result = t->glyphs ? BOX_TRANSITION_MASK_GLYPH : 0;
    if (shape) {
        result |= BOX_TRANSITION_MASK_SHAPE;
        if (shape->kind == BOX_SHAPE2D_LINE) {
            result &= ~(1u << BOX_RENDER_TRANSITION_BORDER);
        }
    }

    return result;
}

const Shape2D* box_transitions_table_shape(
    const ecs_world_t *world,
    const box_transition_table_t *t,
    ecs_entity_t e)
{
    return t->shape_owned ? ecs_get(world, e, Shape2D) : t->shape;
}

uint32_t box_transitions_table_nodes(
    const box_render_transitions_t *s,
    const box_transition_table_t *t,
    uint32_t own,
    uint32_t mask,
    double time,
    uint32_t *out)
{
    uint32_t result = 0;
    int32_t c;
    ecs_os_memset(out, 0, ECS_SIZEOF(uint32_t) * BOX_RENDER_TRANSITION_COMPONENTS);
    for (c = 0; mask >> c; c ++) {
        uint32_t bit = 1u << c, node = (t->owned & bit) ? own : t->nodes[c];
        box_render_transition_component_t component = (box_render_transition_component_t)c;
        if (!(mask & bit)) {
            continue;
        }

        if ((t->absent & bit) && own && box_transitions_slot_leaving(s, own, component)) {
            node = own;
        }

        if (node && box_render_transitions_active(s, node, component, time)) {
            out[c] = node;
            result |= bit;
        }
    }

    return result;
}

uint32_t box_transitions_table_own(
    const box_render_transitions_t *s,
    const TransitionNode *ids,
    int32_t row,
    ecs_entity_t e)
{
    const box_transition_node_t *node = ids ? box_transitions_node_state(s, ids[row].id) : NULL;

    return node && node->entity == e ? ids[row].id : 0;
}

bool box_render_transitions_leaving(
    const ecs_world_t *world,
    const box_render_transitions_t *s,
    ecs_entity_t entity,
    box_render_transition_component_t component)
{
    return s && s->leaving && box_transition_leaving_node(world, s, entity, component, 0) != 0;
}
