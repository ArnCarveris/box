static void box_pcg_chunks_resize(
    ecs_world_t *world,
    box_pcg_area_t *a)
{
    ecs_map_iter_t it = ecs_map_iter(&a->chunks);
    while (ecs_map_next(&it)) {
        box_pcg_chunk_t *c = ecs_map_ptr(&it);
        const ecs_entity_t *e = ecs_vec_first(&c->entities);
        for (int32_t i = 0; i < ecs_vec_count(&c->entities); i ++) {
            const ecs_map_val_t *owner = ecs_map_get(&a->owners, e[i]);
            if (owner && (int64_t)*owner == c->key) {
                ecs_map_ensure(&a->displaced, e[i]);
            }
        }
    }

    box_pcg_chunks_clear(world, a, true);
}

static int32_t box_pcg_chunks_reconcile(
    ecs_world_t *world,
    box_pcg_area_t *a)
{
    int32_t released = 0;
    if (ecs_map_count(&a->displaced)) {
        ecs_map_iter_t it = ecs_map_iter(&a->displaced);
        while (ecs_map_next(&it)) {
            ecs_entity_t e = ecs_map_key(&it);
            if (!ecs_map_get(&a->owners, e)) {
                box_pcg_release(world, e, PcgPlaced);
                released ++;
            }
        }

        ecs_map_clear(&a->displaced);
    }

    return released;
}
