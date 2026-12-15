static void box_pcg_at(box_pcg_eval_t *ev, const box_pcg_prod_t *prod, const box_pcg_elem_t *parent)
{
    const PcgAt *at = &prod->at;
    if (!parent->region || !at->source || !ecs_is_alive(ev->world, at->source)) {
        return;
    }
    const PcgSockets *sockets = ecs_get(ev->world, at->source, PcgSockets);
    if (!sockets) {
        return;
    }
    const PcgSocket *points = ecs_vec_first(&sockets->points);
    for (int32_t i = 0; i < ecs_vec_count(&sockets->points); i++) {
        const PcgSocket *p = &points[i];
        if (at->kind && p->kind != at->kind) {
            continue;
        }
        box_pcg_elem_t point = {
            .id = box_pcg_hash(parent->id, prod->index, p->id ? p->id : (uint64_t)i + 1),
            .x = p->position[0],
            .z = p->position[2],
            .in = parent->in};
        if (!box_pcg_inside(ev, point.in, point.x, point.z)) {
            continue;
        }
        box_pcg_sample_t g;
        box_pcg_sample(&ev->ground, point.x, point.z, &g);
        g.y = p->position[1];
        g.height = (float)(g.y - ev->ground.plane);
        if (box_pcg_when_keep(ev, prod, &point, &g) != BOX_PCG_KEPT) {
            continue;
        }
        int32_t first = ecs_vec_count(ev->out);
        box_pcg_emit(ev, prod, &prod->emit, &point, &g);
        for (int32_t j = first; j < ecs_vec_count(ev->out); j++) {
            box_pcg_placement_t *pl = ecs_vec_get_t(ev->out, box_pcg_placement_t, j);
            if (p->owner) {
                pl->source = (PcgSource){at->source, p->owner};
            }
            if (at->orient) {
                pl->r.y = p->yaw;
            }
            if (at->stretch) {
                if (p->width > 0) {
                    pl->s.x *= p->width;
                }
                if (p->height > 0) {
                    pl->s.y *= p->height;
                }
            }
        }
    }
}
