static void box_pcg_select_variants(const ecs_world_t *world, ecs_vec_t *placements)
{
    box_pcg_placement_t *items = ecs_vec_first(placements);
    int32_t kept = 0;
    for (int32_t i = 0; i < ecs_vec_count(placements); i ++) {
        box_pcg_placement_t *pl = &items[i];
        ecs_entity_t set = pl->prefab;
        const PcgVariants *v = set && ecs_is_alive(world, set)
            ? ecs_get(world, set, PcgVariants) : NULL;
        if (v) {
            uint32_t count = (uint32_t)ecs_vec_count(&v->models);
            if (!count || ecs_get_typeid(world, set)) {
                continue;
            }
            const ecs_entity_t *models = ecs_vec_first(&v->models);
            ecs_entity_t model = models[(pl->id & INT32_MAX) % count];
            if (!model || !ecs_is_alive(world, model) || !ecs_has_id(world, model, EcsPrefab)) {
                continue;
            }
            pl->variant_set = set;
            pl->prefab = model;
        }
        if (kept != i) {
            items[kept] = *pl;
        }
        kept ++;
    }
    ecs_vec_set_count_t(NULL, placements, box_pcg_placement_t, kept);
}

static void box_pcg_instances_apply(
    ecs_world_t *world,
    box_pcg_area_t *a,
    uint64_t key,
    ecs_vec_t *held,
    ecs_vec_t *placements,
    PcgStatus *status)
{
    int32_t count = ecs_vec_count(placements), last = ecs_vec_count(held);
    if (!count && !last) {
        return;
    }

    ecs_vec_t next;
    ecs_vec_init_t(NULL, &next, ecs_entity_t, count);
    status->created += box_pcg_named_apply(world, a->entity, PcgPlaced, placements,
        a->anchor, &next);
    const ecs_entity_t *e = ecs_vec_first_t(&next, ecs_entity_t);
    const ecs_entity_t *old = ecs_vec_first_t(held, ecs_entity_t);
    int32_t i, first = 0, end = ecs_vec_count(&next);
    for (i = 0; i < end; i ++) {
        ecs_map_val_t *owner = ecs_map_get(&a->owners, e[i]);
        if (!owner) {
            ecs_map_insert(&a->owners, e[i], key);
            a->instances ++;
        } else {
            *owner = key;
        }
    }

    while (first < end && first < last && e[first] == old[first]) {
        first ++;
    }

    while (first < end && first < last && e[end - 1] == old[last - 1]) {
        last --;
        end --;
    }

    if (first < last) {
        ecs_map_t kept;
        ecs_map_init(&kept, NULL);
        for (i = first; i < end; i ++) {
            ecs_map_ensure(&kept, e[i]);
        }

        for (i = first; i < last; i ++) {
            const ecs_map_val_t *owner = ecs_map_get(&a->owners, old[i]);
            if (owner && *owner == key && !ecs_map_get(&kept, old[i])) {
                ecs_map_remove(&a->owners, old[i]);
                box_pcg_release(world, old[i], PcgPlaced);
                status->deleted ++;
                a->instances --;
            }
        }

        ecs_map_fini(&kept);
    }

    ecs_vec_fini_t(NULL, held, ecs_entity_t);
    *held = next;
}
