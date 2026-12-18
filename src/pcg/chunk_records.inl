static box_pcg_tile_t* box_pcg_chunk_tile(
    box_pcg_area_t *a,
    const box_pcg_chunk_t *c)
{
    box_pcg_gpu_area_t *p = a->place;
    return p && p->from_chunks ?
        ecs_map_get_deref(&p->tiles, box_pcg_tile_t, (uint64_t)c->key) : NULL;
}

static void box_pcg_chunk_records_drop(
    box_pcg_area_t *a,
    const box_pcg_chunk_t *c)
{
    box_pcg_tile_t *t = box_pcg_chunk_tile(a, c);
    if (t) {
        a->visible -= t->visible;
        ecs_map_remove(&a->place->tiles, t->key);
        box_pcg_records_free(t);
    }
}

static void box_pcg_chunk_items_prune(
    box_pcg_gpu_area_t *p,
    uint64_t program)
{
    int32_t i, n = ecs_vec_count(&p->program.items);
    if (p->compiled == program) {
        return;
    }

    p->compiled = program;
    if (!n) {
        return;
    }

    bool *used = ecs_os_calloc_n(bool, n);
    ecs_map_iter_t it = ecs_map_iter(&p->tiles);
    while (ecs_map_next(&it)) {
        const box_pcg_tile_t *t = ecs_map_ptr(&it);
        const uint32_t *w = ecs_vec_first(&t->records);
        for (i = BOX_PCG_REC_ITEM; i < ecs_vec_count(&t->records); i += BOX_PCG_RECORD_WORDS) {
            used[w[i]] = true;
        }
    }

    box_pcg_item_t *items = ecs_vec_first(&p->program.items);
    for (i = 0; i < n; i ++) {
        if (!used[i] && items[i].prefab) {
            items[i].prefab = 0;
            p->items = box_pcg_hash(p->items, 0, (uint64_t)i);
        }
    }

    ecs_os_free(used);
}

static void box_pcg_chunk_records_prepare(
    ecs_world_t *world,
    box_pcg_world_t *pw,
    box_pcg_area_t *a,
    bool entities,
    bool render)
{
    box_pcg_gpu_area_t *p = a->place;
    bool records = entities && render;
    if (!entities && (!p || !p->from_chunks)) {
        return;
    }

    if (p && (!records || !p->from_chunks)) {
        box_pcg_place_free(world, a);
        pw->epoch ++;
        p = NULL;
    }

    if (!records) {
        return;
    }

    if (!p) {
        p = box_pcg_records_new(a);
        p->from_chunks = true;
    }

    box_pcg_chunk_items_prune(p, a->program.hash);
    bool moved = ecs_os_memcmp(p->frame, a->anchor, ECS_SIZEOF(double) * 3) != 0;
    ecs_os_memcpy_n(p->frame, a->anchor, double, 3);
    if (box_pcg_looks_update(world, pw, a->entity, p) || p->declared != a->declared || moved) {
        ecs_map_iter_t it = ecs_map_iter(&a->chunks);
        while (ecs_map_next(&it)) {
            box_pcg_chunk_t *c = ecs_map_ptr(&it);
            box_pcg_chunk_dirty(a, c);
            box_pcg_tile_t *t = moved ? box_pcg_chunk_tile(a, c) : NULL;
            if (t) {
                t->generation = ++ a->generation;
            }
        }

        p->declared = a->declared;
    }
}

static int32_t box_pcg_chunk_item(
    ecs_world_t *world,
    box_pcg_world_t *pw,
    box_pcg_area_t *a,
    const box_pcg_placement_t *pl)
{
    if (!pl->prefab || pl->name[0] || pl->tags || pl->s.x != pl->s.y || pl->s.x != pl->s.z) {
        return -1;
    }

    box_pcg_gpu_area_t *p = a->place;
    ecs_vec_t *items = &p->program.items;
    const box_pcg_item_t *list = ecs_vec_first(items);
    int32_t i, count = ecs_vec_count(items), vacant = count;
    for (i = 0; i < count; i ++) {
        if (list[i].prefab == pl->prefab && list[i].variant_set == pl->variant_set) {
            break;
        }
        if (!list[i].prefab) {
            vacant = i;
        }
    }

    if (i == count) {
        if (!ecs_is_alive(world, pl->prefab) || !ecs_has_id(world, pl->prefab, EcsPrefab) ||
            ecs_has(world, pl->prefab, EcsScript))
        {
            return -1;
        }

        i = vacant;
        box_pcg_item_t *entry = i == count ? ecs_vec_append_t(NULL, items, box_pcg_item_t) :
            ecs_vec_get_t(items, box_pcg_item_t, i);
        *entry = (box_pcg_item_t){ .prefab = pl->prefab, .variant_set = pl->variant_set };
        p->items = box_pcg_hash(p->items, pl->prefab, (uint64_t)i);
        box_pcg_looks_update(world, pw, a->entity, p);
    }

    const box_pcg_look_t *l = ecs_vec_get_t(&p->looks, box_pcg_look_t, i);
    return l->mode == BOX_PCG_VISUAL && l->parts ? i : -1;
}

static void box_pcg_chunk_records(
    ecs_world_t *world,
    box_pcg_world_t *pw,
    box_pcg_area_t *a,
    box_pcg_chunk_t *c,
    ecs_vec_t *placements)
{
    box_pcg_gpu_area_t *p = a->place;
    if (!p || !p->from_chunks) {
        return;
    }

    box_pcg_tile_t *t = box_pcg_chunk_tile(a, c);
    int32_t i, count = ecs_vec_count(placements), entities = 0, records = 0, visible = 0;
    int32_t last = t ? ecs_vec_count(&t->shown) : 0;
    box_pcg_placement_t *pls = ecs_vec_first(placements);
    bool changed = false, shown_changed = false;
    for (i = 0; i < count; i ++) {
        const box_pcg_placement_t *pl = &pls[i];
        int32_t item = box_pcg_chunk_item(world, pw, a, pl);
        if (item >= 0) {
            if (!t) {
                t = box_pcg_records_tile(p, (uint64_t)c->key);
                t->wanted = true;
            }

            float f[7] = { (float)(pl->p.x - p->frame[0]), (float)(pl->p.y - p->frame[1]),
                (float)(pl->p.z - p->frame[2]), pl->r.x, pl->r.y, pl->r.z, pl->s.x };
            uint32_t r[BOX_PCG_RECORD_WORDS];
            ecs_os_memcpy_n(r, f, float, 7);
            r[BOX_PCG_REC_ITEM] = (uint32_t)item;
            r[BOX_PCG_REC_ID] = (uint32_t)pl->id;
            r[BOX_PCG_REC_ID + 1] = (uint32_t)(pl->id >> 32);
            uint8_t draw = !box_pcg_record_entity(world, a, p, r, false);
            uint32_t *w;
            uint8_t *shown;
            if (records < last) {
                w = ecs_vec_get_t(&t->records, uint32_t, records * BOX_PCG_RECORD_WORDS);
                shown = ecs_vec_get_t(&t->shown, uint8_t, records);
                changed |= memcmp(w, r, sizeof(r)) != 0;
                shown_changed |= *shown != draw;
            } else {
                w = ecs_vec_grow_t(NULL, &t->records, uint32_t, BOX_PCG_RECORD_WORDS);
                shown = ecs_vec_append_t(NULL, &t->shown, uint8_t);
            }

            ecs_os_memcpy_n(w, r, uint32_t, BOX_PCG_RECORD_WORDS);
            *shown = draw;
            records ++;
            if (draw) {
                visible ++;
                continue;
            }
        }

        if (entities != i) {
            pls[entities] = *pl;
        }

        entities ++;
    }

    if (records) {
        ecs_vec_set_count_t(NULL, &t->records, uint32_t, records * BOX_PCG_RECORD_WORDS);
        ecs_vec_set_count_t(NULL, &t->shown, uint8_t, records);
        ecs_vec_set_count_t(NULL, placements, box_pcg_placement_t, entities);
        if (changed || last != records) {
            box_pcg_record_bounds(t);
            t->generation = ++ a->generation;
        }

        t->shown_revision += shown_changed || last != records;
        a->visible += visible - t->visible;
        t->visible = visible;
    } else if (t) {
        box_pcg_chunk_records_drop(a, c);
    }
}
