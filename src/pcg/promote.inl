static bool box_pcg_record_read(
    const box_pcg_gpu_area_t *p,
    const uint32_t *r,
    box_pcg_placement_t *pl)
{
    const box_pcg_item_t *items = ecs_vec_first_t(&p->program.items, box_pcg_item_t);
    int32_t item_count = ecs_vec_count(&p->program.items);
    float f[7];
    int32_t item = (int32_t)r[BOX_PCG_REC_ITEM];
    if (item < 0 || item >= item_count || !items[item].prefab) {
        return false;
    }

    ecs_os_memcpy_n(f, r, float, 7);
    uint64_t id = box_pcg_id_value((box_pcg_id_t){ r[BOX_PCG_REC_ID],
        r[BOX_PCG_REC_ID + 1] });
    const ecs_map_val_t *fi = items[item].node < 0 ? ecs_map_get(&p->fixed_ids, id) : NULL;
    const box_pcg_fixed_t *fx = fi ? ecs_vec_get_t(&p->fixed, box_pcg_fixed_t,
        (int32_t)*fi - 1) : NULL;
    if (items[item].node < 0 && !fx) {
        return false;
    }

    *pl = (box_pcg_placement_t){
        .variant_set = items[item].variant_set,
        .id = id, .prefab = items[item].prefab, .item = item, .kinds = items[item].kinds,
        .tags = items[item].tags[0] ? items[item].tags : NULL, .group = -1,
        .p = { p->frame[0] + (double)f[0], p->frame[1] + (double)f[1],
            p->frame[2] + (double)f[2] },
        .r = { f[3], f[4], f[5] }, .s = { f[6], f[6], f[6] }
    };
    if (fx) {
        pl->s = fx->s;
        pl->s.y = fx->ground & BOX_PCG_GROUND_SKIRT ? f[6] : fx->s.y;
    }

    return true;
}

static void box_pcg_chunk_promote(
    ecs_world_t *world,
    box_pcg_area_t *a,
    box_pcg_tile_t *t,
    int32_t index)
{
    uint8_t *shown = ecs_vec_get_t(&t->shown, uint8_t, index);
    box_pcg_chunk_t *c = ecs_map_get_deref(&a->chunks, box_pcg_chunk_t, t->key);
    if (!*shown || !c) {
        return;
    }

    const uint32_t *r = ecs_vec_get_t(&t->records, uint32_t, index * BOX_PCG_RECORD_WORDS);
    box_pcg_placement_t pl;
    if (!box_pcg_record_read(a->place, r, &pl)) {
        return;
    }

    ecs_vec_t v;
    ecs_vec_init_t(NULL, &v, box_pcg_placement_t, 1);
    *ecs_vec_append_t(NULL, &v, box_pcg_placement_t) = pl;
    int32_t count = ecs_vec_count(&c->entities);
    box_pcg_named_apply(world, a->entity, PcgPlaced, &v, a->anchor, &c->entities);
    ecs_vec_fini_t(NULL, &v, box_pcg_placement_t);
    if (count != ecs_vec_count(&c->entities)) {
        ecs_entity_t e = *ecs_vec_last_t(&c->entities, ecs_entity_t);
        a->instances += !ecs_map_get(&a->owners, e);
        *ecs_map_ensure(&a->owners, e) = t->key;
        t->shown_revision ++;
        t->visible --;
        a->visible --;
        *shown = 0;
    }
}
