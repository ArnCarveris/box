/**
 * @file pcg/changes.c
 * @brief Track model inputs and invalidate the affected regions.
 */

#include "model.h"
#include "../terrain/tileset.h"
#include <math.h>

bool pcg_overlaps(
    const pcg_extent_t *box,
    pcg_pose_t p,
    float radius)
{
    return p.x + radius >= box->minx && p.z + radius >= box->minz &&
        p.x - radius <= box->maxx && p.z - radius <= box->maxz;
}

/** Start tracking shapes of a target type.
 *
 * @param s Model dependencies and changes
 * @param type Component type
 */
static void pcg_track_kind(
    pcg_changes_t *s,
    ecs_entity_t type)
{
    if (!ecs_map_get(&s->kinds, type)) {
        ecs_map_t *map = ecs_map_ensure_alloc_t(&s->kinds, ecs_map_t, type);
        ecs_map_init(map, NULL);
    }
}

/** Cached geometry of a target used by generation rules */
typedef struct pcg_target_shape_t {
    pcg_shape_t shape;          /**< Resolved footprint or path */
    pcg_extent_t bounds;        /**< Extent of the affected region */
} pcg_target_shape_t;

/** Release the cached shapes in a target map.
 *
 * @param items Items to process
 */
static void pcg_shapes_clear(
    ecs_map_t *items)
{
    ecs_map_iter_t it = ecs_map_iter(items);
    while (ecs_map_next(&it)) {
        pcg_target_shape_t *target = ecs_map_ptr(&it);
        ecs_vec_fini_t(NULL, &target->shape.lines, pcg_line_t);
        ecs_os_free(target);
    }

    ecs_map_clear(items);
}

/** Release the tracked target kinds and affected regions.
 *
 * @param s Model dependencies and changes
 */
static void pcg_influence_fini(
    pcg_changes_t *s)
{
    ecs_map_iter_t it = ecs_map_iter(&s->kinds);
    while (ecs_map_next(&it)) {
        ecs_map_t *items = ecs_map_ptr(&it);
        pcg_shapes_clear(items);
        ecs_map_fini(items);
        ecs_os_free(items);
    }

    ecs_map_fini(&s->kinds);
    ecs_vec_fini_t(NULL, &s->impacts, pcg_extent_t);
}

const pcg_shape_t *pcg_target_shape(
    const ecs_world_t *w,
    pcg_changes_t *s,
    ecs_entity_t e,
    ecs_entity_t type)
{
    ecs_map_t *items = ecs_map_get_deref(&s->kinds, ecs_map_t, type);
    if (!items) {
        pcg_track_kind(s, type);
        items = ecs_map_get_deref(&s->kinds, ecs_map_t, type);
    }

    pcg_target_shape_t *target = ecs_map_get_deref(items, pcg_target_shape_t, e);
    if (target) {
        goto done;
    }

    target = ecs_map_ensure_alloc_t(items, pcg_target_shape_t, e);
    pcg_track_parents(w, s, e);
    ecs_entity_t base = type == ecs_id(TerrainArea) ? ecs_id(PcgSpan) : type;
    pcg_shape_t shape = pcg_shape(w, e, pcg_component(w, e, base));
    if (shape.geometry) {
        *ecs_map_ensure(&s->geometry, e) = shape.geometry_hash;
    }

    float radius = 0;
    if (shape.path) {
        float width = shape.width;
        const pcg_line_t *lines = ecs_vec_first(&shape.lines);
        for (int i = 0; i < ecs_vec_count(&shape.lines); i++) {
            width = fmaxf(width, lines[i].width + fmaxf(0, lines[i].width_delta));
        }

        radius = width;
    }

    const Shell *shell = ecs_get(w, e, Shell);
    if (shell && shell->roof && ecs_is_alive(w, shell->roof)) {
        const Roof *roof = ecs_get(w, shell->roof, Roof);
        shape.overhang = roof ? fmaxf(0, roof->overhang) : 0;
        radius += shape.overhang;
    }

    target->shape = shape;
    if (!ecs_vec_count(&shape.lines)) {
        shape.minx = shape.maxx = shape.pose.x;
        shape.minz = shape.maxz = shape.pose.z;
    }

    radius += 0.001f;
    target->bounds = (pcg_extent_t){ e, type, shape.minx - radius, shape.minz - radius,
        shape.maxx + radius, shape.maxz + radius };
    if (!s->full) {
        *ecs_vec_append_t(NULL, &s->impacts, pcg_extent_t) = target->bounds;
    }
done:
    return &target->shape;
}

void pcg_invalidate_shapes(
    ecs_world_t *w,
    pcg_changes_t *s)
{
    ecs_vec_clear(&s->impacts);
    if (s->full) {
        ecs_map_clear(&s->geometry);
    } else {
        ecs_map_iter_t geometry = ecs_map_iter(&s->geometry);
        while (ecs_map_next(&geometry)) {
            ecs_entity_t e = ecs_map_key(&geometry);
            WorldBounds bounds = { 0 };
            if (!pcg_dirty(s, e) && (!ecs_is_alive(w, e) ||
                pcg_mesh_bounds(w, e, &bounds) != ecs_map_value(&geometry))) {
                ecs_map_ensure(&s->active, e);
            }
        }
    }

    ecs_map_iter_t it = ecs_map_iter(&s->kinds);
    while (ecs_map_next(&it)) {
        ecs_map_t *items = ecs_map_ptr(&it);
        if (s->full) {
            pcg_shapes_clear(items);
        } else {
            ecs_map_iter_t changes = ecs_map_iter(&s->active);
            while (ecs_map_next(&changes)) {
                ecs_entity_t e = ecs_map_key(&changes);
                pcg_target_shape_t *old = ecs_map_get_deref(items, pcg_target_shape_t, e);
                if (old) {
                    if (old->shape.geometry) {
                        ecs_map_remove(&s->geometry, e);
                    }

                    *ecs_vec_append_t(NULL, &s->impacts, pcg_extent_t) = old->bounds;
                    ecs_vec_fini_t(NULL, &old->shape.lines, pcg_line_t);
                    ecs_map_remove_free(items, e);
                }
            }
        }
    }
}

void pcg_influence(
    ecs_world_t *w,
    pcg_changes_t *s)
{
    ecs_map_iter_t it = ecs_map_iter(&s->kinds);
    while (ecs_map_next(&it)) {
        ecs_entity_t type = ecs_map_key(&it);
        if (!ecs_is_alive(w, type)) {
            continue;
        }

        ecs_vec_t list = pcg_instances(w, type);
        for (int i = 0; i < ecs_vec_count(&list); i++) {
            ecs_entity_t e = *ecs_vec_get_t(&list, ecs_entity_t, i);
            pcg_target_shape(w, s, e, type);
        }

        ecs_vec_fini_t(NULL, &list, ecs_entity_t);
    }
}

bool pcg_affected(
    const pcg_changes_t *s,
    pcg_pose_t p,
    float radius,
    const ecs_entity_t *types,
    int count)
{
    bool result = true;
    const pcg_extent_t *boxes = ecs_vec_first(&s->impacts);
    for (int i = 0; i < ecs_vec_count(&s->impacts); i++) {
        if (pcg_overlaps(&boxes[i], p, radius)) {
            for (int j = 0; j < count && types[j]; j++) {
                if (types[j] == boxes[i].type) {
                    goto done;
                }
            }
        }
    }

    result = false;
done:
    return result;
}

void pcg_occupancy_impact(
    pcg_changes_t *s,
    const PcgOccupied *space)
{
    if (space && !s->full) {
        float r = (space->width + space->depth) * 0.5f;
        pcg_pose_t p = space->pose;
        *ecs_vec_append_t(NULL, &s->impacts, pcg_extent_t) =
            (pcg_extent_t){ 0, ecs_id(PcgOccupied), p.x - r, p.z - r, p.x + r, p.z + r };
    }
}

enum {
    PcgObserved = 1,
    PcgModelInput = 2
};

/** Register the types read by a procedural rule.
 *
 * @param s Model dependencies and changes
 * @param types Component types to consider
 * @param count Number of component types
 */
static void pcg_track_types(
    pcg_changes_t *s,
    const ecs_entity_t *types,
    int count)
{
    for (int i = 0; i < count && types[i]; i++) {
        ecs_map_val_t *flags = ecs_map_ensure(&s->watched, types[i]);
        *flags |= PcgModelInput;
        if (!(*flags & PcgObserved)) {
            s->targets = true;
        }

        pcg_track_kind(s, types[i]);
    }
}

/** Track target types referenced by a changed rule.
 *
 * @param it System or observer iterator
 * @param s Model dependencies and changes
 */
static void pcg_track_targets(
    ecs_iter_t *it,
    pcg_changes_t *s)
{
    for (int i = 0; i < it->count; i++) {
        if (it->event_id == ecs_id(PcgContact)) {
            const PcgContact *c = &ecs_field(it, PcgContact, 0)[i];
            pcg_track_types(s, &c->from, 1);
            pcg_track_types(s, &c->to, 1);
        } else if (it->event_id == ecs_id(PcgAttach)) {
            pcg_track_types(s, ecs_field(it, PcgAttach, 0)[i].types, 4);
        } else if (it->event_id == ecs_id(PcgClear)) {
            pcg_track_types(s, ecs_field(it, PcgClear, 0)[i].types, 8);
        } else if (it->event_id == ecs_id(PcgLink)) {
            pcg_track_types(s, ecs_field(it, PcgLink, 0)[i].avoid, 4);
        } else if (it->event_id == ecs_id(Plumb)) {
            pcg_track_types(s, ecs_field(it, Plumb, 0)[i].types, 4);
        }
    }
}

/** Check whether a table contains a tracked model input.
 *
 * @param s Model dependencies and changes
 * @param table Table of the observed event
 * @return True if edits can affect the model
 */
static bool pcg_input(
    const pcg_changes_t *s,
    const ecs_table_t *table)
{
    bool result = true;
    const ecs_type_t *ids = ecs_table_get_type(table);
    for (int i = 0; i < ids->count; i++) {
        ecs_id_t id = ids->array[i];
        const ecs_map_val_t *flags = ecs_map_get(&s->watched, id);
        if ((flags && (*flags & PcgModelInput)) || id == ecs_id(PcgArea) || id == ecs_id(Plumb) ||
            id == ecs_id(PcgClaim) || id == ecs_id(PcgAttach) || id == ecs_id(PcgClear) ||
            id == ecs_id(PcgSocketFrame) || id == ecs_id(TerrainWater) || id == ecs_id(Path3D) ||
            id == ecs_id(Shell) || id == ecs_id(PcgRuns) || id == ecs_id(PcgRegion) ||
            id == ecs_id(PcgSpan)) {
            goto done;
        }
    }

    result = false;
done:
    return result;
}

/** Record changes to a model input and its dependencies.
 *
 * @param it System or observer iterator
 */
static void pcg_changed(
    ecs_iter_t *it)
{
    if (ecs_is_fini(it->world)) {
        goto done;
    }

    pcg_changes_t *s = it->ctx;
    ecs_id_t id = it->event_id;
    bool isa = ECS_IS_PAIR(id) && ECS_PAIR_FIRST(id) == EcsIsA;
    if (id == ecs_id(EcsScript) ||
        (isa && ecs_table_has_id(it->world, it->table, ecs_id(EcsComponent)))) {
        s->templates = true;
        s->rebuild = true;
        goto done;
    }

    if (id == ecs_id(TerrainWater)) {
        s->water = true;
    }

    if (id == ecs_id(Roof)) {
        s->roofs = true;
    }

    if (it->event == EcsOnSet) {
        pcg_track_targets(it, s);
    }

    if (id == ecs_id(PcgContact) || id == ecs_id(PcgAt) || id == ecs_id(PcgLink)) {
        s->rebuild = true;
        goto done;
    }

    bool hierarchy = ECS_IS_PAIR(id) && !isa;
    bool local = isa || hierarchy || id == ecs_id(Position) || id == ecs_id(Rotation) ||
        id == EcsDisabled || id == ecs_id(Box) || id == ecs_id(Rectangle) ||
        id == ecs_id(Ellipse);
    bool visibility = hierarchy && (ecs_table_has_id(it->world, it->table, PcgHidden) ||
        (ecs_map_count(&s->blocked) && pcg_blocked(it->world, s, ecs_pair_second(it->world, id))));
    bool input = visibility || !local || pcg_input(s, it->table);
    for (int i = 0; i < it->count; i++) {
        ecs_entity_t e = it->entities[i];
        if (!input && !ecs_map_get(&s->parents, e)) {
            continue;
        }

        if (it->event != EcsOnRemove) {
            pcg_track_parents(it->world, s, e);
        }

        if (id == ecs_id(PcgClear) && it->event == EcsOnRemove) {
            ecs_map_remove(&s->blocked, e);
            ecs_map_ensure(&s->visibility, e);
        } else if (visibility) {
            ecs_map_ensure(&s->visibility, e);
        }

        ecs_map_ensure(&s->pending, e);
    }
done:
    return;
}

/** Observe a component or relationship used by the model.
 *
 * @param w The world
 * @param s Model dependencies and changes
 * @param id Component or pair to observe
 */
static void pcg_watch(
    ecs_world_t *w,
    pcg_changes_t *s,
    ecs_id_t id)
{
    ecs_observer(w, { .query.terms = { { .id = id } },
                        .query.flags = EcsQueryMatchDisabled,
                        .events = { EcsOnSet, EcsOnAdd, EcsOnRemove },
                        .callback = pcg_changed,
                        .ctx = s });
}

void pcg_watch_targets(
    ecs_world_t *w,
    pcg_changes_t *s)
{
    s->targets = false;
    ecs_map_iter_t it = ecs_map_iter(&s->watched);
    while (ecs_map_next(&it)) {
        ecs_entity_t type = ecs_map_key(&it);
        if (!(ecs_map_value(&it) & PcgObserved) && ecs_is_alive(w, type)) {
            ecs_map_value(&it) |= PcgObserved;
            pcg_watch(w, s, type);
        }
    }
}

void pcg_watch_templates(
    ecs_world_t *w,
    pcg_changes_t *s)
{
    s->templates = false;
    ecs_vec_t v = pcg_entities(w, ecs_id(EcsScript));
    for (int i = 0; i < ecs_vec_count(&v); i++) {
        ecs_entity_t type = *ecs_vec_get_t(&v, ecs_entity_t, i);
        const ecs_map_val_t *registered = ecs_map_get(&s->watched, type);
        if (!ecs_get(w, type, EcsScript)->template_ ||
                (registered && (*registered & PcgObserved))) {
            continue;
        }

        if (ecs_has_pair(w, type, EcsIsA, EcsWildcard) || ecs_has_id(w, type, EcsInheritable)) {
            *ecs_map_ensure(&s->watched, type) = PcgObserved | PcgModelInput;
            pcg_watch(w, s, type);
        }
    }

    ecs_vec_fini_t(NULL, &v, ecs_entity_t);
}

void pcg_changes_free(
    void *ctx)
{
    pcg_changes_t *s = ctx;
    pcg_influence_fini(s);
    box_bvh_fini(&s->occupied);
    ecs_vec_fini_t(NULL, &s->claim_indices, int);
    ecs_vec_fini_t(NULL, &s->output_owners, pcg_output_owner_t);
    ecs_vec_fini_t(NULL, &s->ordered_claims, pcg_claim_t);
    ecs_map_iter_t claims = ecs_map_iter(&s->claims);
    while (ecs_map_next(&claims)) {
        ecs_os_free(ecs_map_ptr(&claims));
    }

    ecs_map_fini(&s->claims);
    ecs_map_fini(&s->renewed);
    ecs_map_fini(&s->geometry);
    ecs_map_fini(&s->visibility);
    ecs_map_fini(&s->blocked);
    ecs_vec_fini_t(NULL, &s->ports, pcg_port_t);
    ecs_vec_fini_t(NULL, &s->next_ports, pcg_port_t);
    ecs_map_fini(&s->kept_links);
    ecs_map_fini(&s->socket_areas);
    ecs_vec_fini_t(NULL, &s->links, pcg_connection_t);
    ecs_vec_fini_t(NULL, &s->next_links, pcg_connection_t);
    ecs_map_fini(&s->watched);
    ecs_map_fini(&s->parents);
    ecs_map_fini(&s->pending);
    ecs_map_fini(&s->active);
    pcg_socket_orders_clear(&s->socket_orders);
    pcg_socket_orders_clear(&s->next_socket_orders);
    ecs_map_fini(&s->socket_orders);
    ecs_map_fini(&s->next_socket_orders);
    ecs_map_fini(&s->port_indices);
    ecs_map_fini(&s->next_port_indices);
    ecs_vec_fini_t(NULL, &s->ground_samples, pcg_ground_sample_t);
    ecs_os_free(s);
}

pcg_changes_t *pcg_changes_init(
    ecs_world_t *w)
{
    pcg_changes_t *s = ecs_os_calloc_t(pcg_changes_t);
    s->templates = s->rebuild = true;
    ecs_map_init(&s->watched, NULL);
    ecs_map_init(&s->claims, NULL);
    box_bvh_init(&s->occupied);
    ecs_vec_init_t(NULL, &s->claim_indices, int, 0);
    ecs_vec_init_t(NULL, &s->output_owners, pcg_output_owner_t, 0);
    ecs_vec_init_t(NULL, &s->ordered_claims, pcg_claim_t, 0);
    s->free_claim = -1;
    ecs_map_init(&s->renewed, NULL);
    ecs_map_init(&s->geometry, NULL);
    ecs_map_init(&s->visibility, NULL);
    ecs_map_init(&s->blocked, NULL);
    ecs_vec_init_t(NULL, &s->ports, pcg_port_t, 0);
    ecs_vec_init_t(NULL, &s->next_ports, pcg_port_t, 0);
    ecs_map_init(&s->kept_links, NULL);
    ecs_map_init(&s->socket_areas, NULL);
    ecs_vec_init_t(NULL, &s->links, pcg_connection_t, 0);
    ecs_vec_init_t(NULL, &s->next_links, pcg_connection_t, 0);
    ecs_map_init(&s->kinds, NULL);
    ecs_vec_init_t(NULL, &s->impacts, pcg_extent_t, 0);
    pcg_track_kind(s, ecs_id(PcgRegion));
    pcg_track_kind(s, ecs_id(TerrainArea));
    ecs_map_init(&s->parents, NULL);
    ecs_map_init(&s->pending, NULL);
    ecs_map_init(&s->active, NULL);
    ecs_map_init(&s->socket_orders, NULL);
    ecs_map_init(&s->next_socket_orders, NULL);
    ecs_map_init(&s->port_indices, NULL);
    ecs_map_init(&s->next_port_indices, NULL);
    ecs_vec_init_t(NULL, &s->ground_samples, pcg_ground_sample_t, 0);
    ecs_id_t inputs[] = { ecs_id(Position), ecs_id(Rotation), ecs_id(Path3D), ecs_id(PathPoints),
        ecs_id(PcgContact), ecs_id(PcgArea), ecs_id(PcgLink), ecs_id(PcgAt), ecs_id(PcgSocketFrame),
        ecs_id(PcgClaim), ecs_id(PcgAttach), ecs_id(PcgClear), ecs_id(PcgRuns), ecs_id(Plumb),
        ecs_id(TerrainWater), ecs_id(TerrainModifier), ecs_id(Roof), ecs_id(Shell),
        ecs_id(Box), ecs_id(Rectangle), ecs_id(Ellipse),
        EcsDisabled, ecs_pair(EcsChildOf, EcsWildcard), ecs_id(EcsScript),
        ecs_pair(EcsIsA, EcsWildcard) };
    for (size_t i = 0; i < sizeof(inputs) / sizeof(*inputs); i++) {
        pcg_watch(w, s, inputs[i]);
        *ecs_map_ensure(&s->watched, inputs[i]) = PcgObserved;
    }

    return s;
}

/** Test whether an exclusion mask applies to an area.
 *
 * @param w The world
 * @param area Area entity
 * @param mask Exclusion entity
 * @param filter Exclusion settings
 * @return Whether the area is filtered
 */
static bool pcg_excludes_area(
    const ecs_world_t *w,
    ecs_entity_t area,
    ecs_entity_t mask,
    const PcgExclude *filter)
{
    bool result = false;
    if (ecs_get_parent(w, area) != ecs_get_parent(w, mask) ||
        !filter->type || !ecs_is_alive(w, filter->type) || !ecs_has_id(w, area, filter->type)) {
        goto done;
    }

    const char *name = ecs_get_name(w, area);
    const ecs_string_t *skip = ecs_vec_first(&filter->skip);
    for (int i = 0; name && i < ecs_vec_count(&filter->skip); i++) {
        if (skip[i] && !ecs_os_strcmp(name, skip[i])) {
            goto done;
        }
    }

    result = true;
done:
    return result;
}

uint64_t pcg_conditions_hash(
    const ecs_world_t *w,
    box_pcg_area_t *a,
    const PcgArea *cfg,
    box_terrain_watch_t *watch,
    uint64_t h)
{
    const box_pcg_prod_t *prod = ecs_vec_first(&a->program.prods);
    bool water = false, claims = false;
    for (int i = 0; i < ecs_vec_count(&a->program.prods); i++) {
        const box_pcg_when_t *when = &prod[i].when;
        if (when->within && ecs_is_alive(w, when->within)) {
            pcg_watch_input(w, watch, when->within);
            h = box_terrain_shape_hash(w, when->within, h);
        }

        water |= when->check_water || prod[i].placement.water;
        claims |= when->claims;
    }

    ecs_vec_clear(&a->exclusions);
    ecs_iter_t masks = ecs_each(w, PcgExclude);
    while (ecs_each_next(&masks)) {
        const PcgExclude *filters = ecs_field(&masks, PcgExclude, 0);
        for (int i = 0; i < masks.count; i++) {
            ecs_entity_t mask = masks.entities[i];
            if (pcg_excludes_area(w, a->entity, mask, &filters[i])) {
                pcg_watch_input(w, watch, mask);
                box_pcg_shape_t shape;
                bool overlap = box_pcg_shape_init(w, mask, 0, &shape) &&
                    shape.bounds[0] <= a->bounds[2] && shape.bounds[2] >= a->bounds[0] &&
                    shape.bounds[1] <= a->bounds[3] && shape.bounds[3] >= a->bounds[1];
                if (overlap) {
                    h = box_pcg_shape_hash(&shape, h);
                }

                box_pcg_shape_fini(&shape);
                if (!overlap) {
                    continue;
                }

                *ecs_vec_append_t(NULL, &a->exclusions, ecs_entity_t) = mask;
                h = box_hash_bytes(h, ecs_vec_first(&filters[i].keep),
                    ecs_vec_count(&filters[i].keep) * ECS_SIZEOF(ecs_entity_t));
            }
        }
    }

    if (cfg->exclusive) {
        ecs_iter_t it = ecs_each(w, PcgArea);
        while (ecs_each_next(&it)) {
            const PcgArea *other = ecs_field(&it, PcgArea, 0);
            for (int i = 0; i < it.count; i++) {
                const PcgArea *b = other + i;
                if (!b->exclusive || b->order > cfg->order ||
                    (b->order == cfg->order && it.entities[i] >= a->entity)) {
                    continue;
                }

                ecs_entity_t e = b->shape ? b->shape : it.entities[i];
                if (ecs_is_alive(w, e)) {
                    pcg_watch_input(w, watch, e);
                    h = box_terrain_shape_hash(w, e, h);
                }
            }
        }
    }

    if (claims) {
        ecs_iter_t it = ecs_each(w, PcgOccupied);
        while (ecs_each_next(&it)) {
            const PcgOccupied *p = ecs_field(&it, PcgOccupied, 0);
            for (int i = 0; i < it.count; i++) {
                float r = p[i].width + p[i].depth;
                if (p[i].pose.x + r >= a->bounds[0] && p[i].pose.x - r <= a->bounds[2] &&
                    p[i].pose.z + r >= a->bounds[1] && p[i].pose.z - r <= a->bounds[3]) {
                    h = box_hash_bytes(h, p + i, sizeof(*p));
                }
            }
        }
    }

    if (water) {
        ecs_iter_t it = ecs_each(w, TerrainWater);
        while (ecs_each_next(&it)) {
            const TerrainWater *v = ecs_field(&it, TerrainWater, 0);
            for (int i = 0; i < it.count; i++) {
                ecs_entity_t e = v[i].shape ? v[i].shape : it.entities[i];
                if (ecs_is_alive(w, e)) {
                    pcg_watch_input(w, watch, e);
                    h = box_hash_bytes(h, v + i, sizeof(*v));
                    h = box_terrain_shape_hash(w, e, h);
                }
            }
        }
    }

    return h;
}

void box_pcg_exclude(
    const ecs_world_t *world,
    ecs_entity_t mask,
    ecs_vec_t *placements)
{
    if (!ecs_vec_count(placements)) {
        goto done;
    }

    const PcgExclude *filter = ecs_get(world, mask, PcgExclude);
    box_pcg_shape_t shape;
    if (box_pcg_shape_init(world, mask, 0, &shape)) {
        const ecs_entity_t *keep = ecs_vec_first(&filter->keep);
        const box_pcg_placement_t *items = ecs_vec_first(placements);
        for (int32_t i = ecs_vec_count(placements) - 1; i >= 0; i --) {
            const Position *p = &items[i].p;
            if (box_pcg_shape_distance(&shape, p->x, p->z) > 0) {
                continue;
            }

            int32_t j = 0;
            while (j < ecs_vec_count(&filter->keep) && keep[j] != items[i].prefab) {
                j ++;
            }

            if (j == ecs_vec_count(&filter->keep)) {
                ecs_vec_remove_t(placements, box_pcg_placement_t, i);
            }
        }
    }

    box_pcg_shape_fini(&shape);
done:
    return;
}
