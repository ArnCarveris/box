static void box_pcg_producers_update(box_pcg_world_t *pw)
{
    box_pcg_producer_t *prev = ecs_vec_first(&pw->producers);
    int32_t count = ecs_vec_count(&pw->producers);
    box_pcg_area_t **areas = ecs_vec_first(&pw->areas);
    ecs_vec_clear(&pw->next_producers);
    for (int32_t i = 0; pw->active && i < ecs_vec_count(&pw->areas); i ++) {
        box_pcg_area_t *a = areas[i];
        if (!a->places) {
            continue;
        }

        box_pcg_producer_t *old = a->producer < count ? &prev[a->producer] : NULL;
        if (old && old->entity != a->entity) {
            old = NULL;
        }
        a->producer = ecs_vec_count(&pw->next_producers);
        box_pcg_producer_t *p = ecs_vec_append_t(NULL, &pw->next_producers, box_pcg_producer_t);
        p->entity = a->entity;
        p->inputs = a->inputs;
        p->kinds = a->places;
        ecs_os_memcpy_n(p->bounds, a->bounds, double, 4);
        if (old && old->inputs == p->inputs && old->kinds == p->kinds) {
            old->kinds = 0;
            continue;
        }

        if (old && !ecs_os_memcmp(old->bounds, p->bounds, ECS_SIZEOF(p->bounds))) {
            box_pcg_changed(pw, old->kinds | p->kinds, p->bounds);
            old->kinds = 0;
        } else if (pw->frame > 1) {
            box_pcg_changed(pw, p->kinds, p->bounds);
        }
    }

    for (int32_t i = 0; pw->active && i < count; i ++) {
        if (prev[i].kinds) {
            box_pcg_changed(pw, prev[i].kinds, prev[i].bounds);
        }
    }

    ecs_vec_t tmp = pw->producers;
    pw->producers = pw->next_producers;
    pw->next_producers = tmp;
}
