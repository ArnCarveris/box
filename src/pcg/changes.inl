enum {
    PcgObserved = 1,
    PcgModelInput = 2
};

static void pcg_track_types(pcg_changes_t *s, const ecs_entity_t *types, int count)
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

static void pcg_track_targets(ecs_iter_t *it, pcg_changes_t *s)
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

static bool pcg_input(const pcg_changes_t *s, const ecs_table_t *table)
{
    const ecs_type_t *ids = ecs_table_get_type(table);
    for (int i = 0; i < ids->count; i++) {
        ecs_id_t id = ids->array[i];
        const ecs_map_val_t *flags = ecs_map_get(&s->watched, id);
        if ((flags && (*flags & PcgModelInput)) || id == ecs_id(PcgArea) || id == ecs_id(Plumb) ||
            id == ecs_id(PcgClaim) || id == ecs_id(PcgAttach) || id == ecs_id(PcgClear) ||
            id == ecs_id(PcgSocketFrame) || id == ecs_id(TerrainWater) || id == ecs_id(Path3D) ||
            id == ecs_id(Shell) || id == ecs_id(PcgRuns) || id == ecs_id(PcgRegion) ||
            id == ecs_id(PcgSpan)) {
            return true;
        }
    }
    return false;
}

static void pcg_changed(ecs_iter_t *it)
{
    if (ecs_is_fini(it->world)) {
        return;
    }
    pcg_changes_t *s = it->ctx;
    ecs_id_t id = it->event_id;
    bool isa = ECS_IS_PAIR(id) && ECS_PAIR_FIRST(id) == EcsIsA;
    if (id == ecs_id(EcsScript) || (isa && ecs_table_has_id(it->world, it->table, ecs_id(EcsComponent)))) {
        s->templates = true;
        s->rebuild = true;
        return;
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
        return;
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
}

static void pcg_watch(ecs_world_t *w, pcg_changes_t *s, ecs_id_t id)
{
    ecs_observer(w, { .query.terms = { { .id = id } },
                        .query.flags = EcsQueryMatchDisabled,
                        .events = { EcsOnSet, EcsOnAdd, EcsOnRemove },
                        .callback = pcg_changed,
                        .ctx = s });
}

static void pcg_watch_targets(ecs_world_t *w, pcg_changes_t *s)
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

static void pcg_watch_templates(ecs_world_t *w, pcg_changes_t *s)
{
    s->templates = false;
    ecs_vec_t v = pcg_entities(w, ecs_id(EcsScript));
    for (int i = 0; i < ecs_vec_count(&v); i++) {
        ecs_entity_t type = *ecs_vec_get_t(&v, ecs_entity_t, i);
        const ecs_map_val_t *registered = ecs_map_get(&s->watched, type);
        if (!ecs_get(w, type, EcsScript)->template_ || (registered && (*registered & PcgObserved))) {
            continue;
        }
        if (ecs_has_pair(w, type, EcsIsA, EcsWildcard) || ecs_has_id(w, type, EcsInheritable)) {
            *ecs_map_ensure(&s->watched, type) = PcgObserved | PcgModelInput;
            pcg_watch(w, s, type);
        }
    }
    ecs_vec_fini_t(NULL, &v, ecs_entity_t);
}

static void pcg_changes_free(void *ctx)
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

static pcg_changes_t *pcg_changes_init(ecs_world_t *w)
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
        EcsDisabled, ecs_pair(EcsChildOf, EcsWildcard), ecs_id(EcsScript), ecs_pair(EcsIsA, EcsWildcard) };
    for (size_t i = 0; i < sizeof(inputs) / sizeof(*inputs); i++) {
        pcg_watch(w, s, inputs[i]);
        *ecs_map_ensure(&s->watched, inputs[i]) = PcgObserved;
    }
    return s;
}

static bool pcg_excludes_area(
    const ecs_world_t *w, ecs_entity_t area, ecs_entity_t mask, const PcgExclude *filter)
{
    if (ecs_get_parent(w, area) != ecs_get_parent(w, mask) ||
        !filter->type || !ecs_is_alive(w, filter->type) || !ecs_has_id(w, area, filter->type)) {
        return false;
    }
    const char *name = ecs_get_name(w, area);
    const ecs_string_t *skip = ecs_vec_first(&filter->skip);
    for (int i = 0; name && i < ecs_vec_count(&filter->skip); i++) {
        if (skip[i] && !ecs_os_strcmp(name, skip[i])) {
            return false;
        }
    }
    return true;
}

static uint64_t pcg_conditions_hash(
    const ecs_world_t *w, box_pcg_area_t *a, const PcgArea *cfg,
    box_terrain_watch_t *watch, uint64_t h)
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

static void box_pcg_exclude(
    const ecs_world_t *world,
    ecs_entity_t mask,
    ecs_vec_t *placements)
{
    if (!ecs_vec_count(placements)) {
        return;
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
}
