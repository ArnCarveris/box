static uint64_t pcg_value_hash(const ecs_world_t *w, uint64_t h, ecs_value_t v)
{
    ecs_entity_t t = pcg_target(v);
    h = box_hash_bytes(h, &t, sizeof(t));
    if (v.ptr && v.type != ecs_id(ecs_entity_t) && t && ecs_is_alive(w, t)) {
        char *text = ecs_ptr_to_expr(w, t, v.ptr);
        if (text) {
            h = box_hash_bytes(h, text, ecs_os_strlen(text));
            ecs_os_free(text);
        }
    }
    return h;
}

static uint64_t pcg_emissions_hash(const ecs_world_t *w, const box_pcg_program_t *out)
{
    uint64_t h = out->hash;
    const box_pcg_prod_t *prod = ecs_vec_first(&out->prods);
    for (int i = 0; i < ecs_vec_count(&out->prods); i++) {
        ecs_entity_t e = prod[i].entity;
        if (!e) {
            continue;
        }
        const PcgScatter *s = ecs_get(w, e, PcgScatter);
        const PcgCluster *c = ecs_get(w, e, PcgCluster);
        const PcgPlace *p = ecs_get(w, e, PcgPlace);
        const PcgAlong *a = ecs_get(w, e, PcgAlong);
        if (s || c) {
            h = pcg_value_hash(w, h, s ? s->emit : c->emit);
        } else if (p) {
            for (int j = 0; j < BOX_PCG_ITEMS; j++) {
                h = pcg_value_hash(w, h, p->items[j].emit);
            }
        } else if (a) {
            for (int j = 0; j < BOX_PCG_ALONG_ITEMS; j++) {
                h = pcg_value_hash(w, h, a->items[j].emit);
            }
            h = pcg_value_hash(w, h, a->segment);
            h = pcg_value_hash(w, h, a->joint);
            h = box_hash_bytes(h, &a->offset, sizeof(a->offset));
            h = box_hash_bytes(h, &a->jitter, sizeof(a->jitter));
            h = box_hash_bytes(h, &a->chance, sizeof(a->chance));
            h = box_hash_bytes(h, &a->caps, sizeof(a->caps));
        }
    }
    return h;
}
