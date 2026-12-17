static bool pcg_through(const pcg_shape_t *region, const pcg_shape_t *path,
    pcg_line_t edge, pcg_line_t segment, float station)
{
    const pcg_line_t *edges = ecs_vec_first(&region->lines);
    const pcg_line_t *lines = ecs_vec_first(&path->lines);
    int n = ecs_vec_count(&region->lines);
    float area = 0;
    for (int i = 0; i < n; i++) {
        area += edges[i].x * edges[i].dz - edges[i].z * edges[i].dx;
    }
    bool forward = (edge.dx * segment.dz - edge.dz * segment.dx) * area > 0;
    for (int j = 0; j < ecs_vec_count(&path->lines); j++) {
        pcg_line_t m = lines[j];
        if (!path->loop && (forward ? m.station + m.arc_length <= station : m.station >= station)) {
            continue;
        }
        for (int i = 0; i < n; i++) {
            float t, u;
            if (pcg_intersect(edges[i], m, &t, &u)) {
                float delta = m.station + u * m.arc_length - station;
                if (path->loop ? fabsf(delta) > 0.002f : (forward ? delta : -delta) > 0.002f) {
                    return true;
                }
            }
        }
    }
    return false;
}

static void pcg_meet(ecs_world_t *w,
    const ecs_vec_t *rules,
    const pcg_shape_t *a,
    const pcg_shape_t *b,
    pcg_line_t l,
    pcg_line_t m,
    float t,
    float u,
    PcgMeet how,
    float gap,
    int *counts,
    pcg_pose_t *last)
{
    float d = l.station + t * (a->path ? l.arc_length : l.length);
    float od = m.station + u * (b->path ? m.arc_length : m.length);
    PcgSection self = a->path ? box_pcg_section(w, a->e, d)
                              : (PcgSection){ .width = a->width, .height = a->height };
    PcgSection other = b->path ? box_pcg_section(w, b->e, od)
                               : (PcgSection){ .width = b->width, .height = b->height };
    for (int k = 0; k < ecs_vec_count(rules); k++) {
        ecs_entity_t rule = *ecs_vec_get_t(rules, ecs_entity_t, k);
        const PcgContact *c = ecs_get(w, rule, PcgContact);
        if (!c || (c->meet ? !(c->meet & how) : how == MeetNear) ||
            !box_pcg_derived(w, a->type, c->from) ||
            !box_pcg_derived(w, b->type, c->to) ||
            gap > c->reach + c->reach_width * other.width + 1e-4f) {
            continue;
        }
        pcg_pose_t p = { l.x + l.dx * t, a->pose.y + self.position[1], l.z + l.dz * t,
            atan2f(-l.dz, l.dx) };
        if (counts[k] && hypotf(p.x - last[k].x, p.z - last[k].z) < fmaxf(c->spacing, 0.002f)) {
            continue;
        }
        last[k] = p;
        int index = counts[k]++;
        uint64_t key = box_pcg_hash(rule, b->e, index);
        uint64_t seed = box_pcg_hash(pcg_seed(w, a->e), pcg_seed(w, b->e), index);
        PcgGroundSamples *samples = ecs_singleton_get_mut(w, PcgGroundSamples);
        samples->owner = a->e;
        samples->other = b->e;
        PcgCrossing x = { .host = a->e,
            .other = b->e,
            .index = index,
            .angle = atan2f(-m.dz, m.dx) - p.yaw,
            .width = other.width,
            .height = other.height,
            .span = self.width,
            .station = d,
            .other_station = od,
            .gap = gap,
            .side = l.side,
            .ground = pcg_surface(w, a->e, p) - p.y,
            .rise = b->pose.y + other.position[1] + other.height - p.y,
            .end = how == MeetEnd,
            .through = a->closed && b->path && (how == MeetCross || (how == MeetEnd && !gap)) &&
                pcg_through(a, b, l, m, od),
            .water = box_pcg_water(w, (vec3){ p.x, p.y, p.z }),
            .seed = (int)(seed & INT32_MAX) };
        *ecs_vec_append_t(NULL, samples->collect, pcg_ground_sample_t) =
            (pcg_ground_sample_t){ .owner = a->e, .other = b->e,
                .x = p.x, .y = p.y, .z = p.z, .height = x.water, .water = true };
        samples->owner = samples->other = 0;
        pcg_emit_at(w, a->e, key, c->emit, pcg_local(a->pose, p), ecs_id(PcgCrossing), &x);
    }
}

typedef struct pcg_closest_t {
    float gap, middle, t, u;
    int i, j;
} pcg_closest_t;

static void pcg_closest(pcg_closest_t *best, pcg_line_t l, pcg_line_t m,
    int i, int j, float t, float u)
{
    float gap = hypotf(l.x + l.dx * t - m.x - m.dx * u, l.z + l.dz * t - m.z - m.dz * u);
    float middle = fabsf(t - 0.5f);
    if (gap < best->gap - 1e-5f || (fabsf(gap - best->gap) < 1e-5f && middle < best->middle)) {
        *best = (pcg_closest_t){ gap, middle, t, u, i, j };
    }
}

static void pcg_pair(ecs_world_t *w,
    const ecs_vec_t *rules,
    pcg_shape_t *a,
    pcg_shape_t *b,
    float reach,
    int *counts,
    pcg_pose_t *last)
{
    if (a->e == b->e || a->minx > b->maxx + reach || a->minz > b->maxz + reach ||
        b->minx > a->maxx + reach || b->minz > a->maxz + reach) {
        return;
    }
    memset(counts, 0, ecs_vec_count(rules) * sizeof(int));
    pcg_line_t *ls = ecs_vec_first(&a->lines), *ms = ecs_vec_first(&b->lines);
    int n = ecs_vec_count(&a->lines), k = ecs_vec_count(&b->lines);
    bool overlap = false, proximity = false;
    for (int r = 0; r < ecs_vec_count(rules); r++) {
        const PcgContact *c = ecs_get(w, *ecs_vec_get_t(rules, ecs_entity_t, r), PcgContact);
        if (c && (c->meet & MeetNear) && box_pcg_derived(w, a->type, c->from) &&
            box_pcg_derived(w, b->type, c->to)) {
            proximity = true;
            break;
        }
    }
    pcg_closest_t best = { .gap = FLT_MAX };
    if (!n || !k) {
        return;
    }
    for (int i = 0; i < n; i++) {
        pcg_line_t l = ls[i];
        for (int j = 0; j < k; j++) {
            pcg_line_t m = ms[j];
            float t, u;
            if (!pcg_intersect(l, m, &t, &u)) {
                if (proximity) {
                    for (int f = 0; f <= 2; f++) {
                        t = f * 0.5f;
                        u = pcg_project(&m, l.x + t * l.dx, l.z + t * l.dz);
                        pcg_closest(&best, l, m, i, j, t, u);
                        u = f * 0.5f;
                        t = pcg_project(&l, m.x + u * m.dx, m.z + u * m.dz);
                        pcg_closest(&best, l, m, i, j, t, u);
                    }
                }
                continue;
            }
            bool end = b->path && !b->loop && ((j == 0 && u < 1e-4f) || (j == k - 1 && u > 0.9999f));
            PcgMeet how = end                                                  ? MeetEnd
                          : a->closed && b->closed                             ? MeetEdges
                          : a->path && b->closed && !ecs_has(w, b->e, Ellipse) ? MeetEdges
                                                                               : MeetCross;
            pcg_meet(w, rules, a, b, l, m, t, u, how, 0, counts, last);
            overlap = true;
        }
    }
    bool inside_b = b->closed && !overlap && pcg_near_shape(w, b, ls[0].x, ls[0].z).distance < 0;
    bool inside_a = a->closed && !overlap && (b->closed || proximity) &&
        pcg_near_shape(w, a, ms[0].x, ms[0].z).distance < 0;
    if (!overlap && !inside_a && !inside_b && best.gap <= reach) {
        pcg_meet(w, rules, a, b, ls[best.i], ms[best.j], best.t, best.u, MeetNear,
            best.gap, counts, last);
    }
    if (b->path && !b->loop) {
        for (int j = 0; j < 2; j++) {
            pcg_line_t m = ms[j ? k - 1 : 0];
            float x = m.x + j * m.dx, z = m.z + j * m.dz, gap = FLT_MAX, t = 0;
            int at = 0;
            for (int i = 0; i < n; i++) {
                float f = pcg_project(ls + i, x, z);
                float d = hypotf(x - ls[i].x - f * ls[i].dx, z - ls[i].z - f * ls[i].dz);
                if (d < gap) {
                    gap = d;
                    t = f;
                    at = i;
                }
            }
            if (gap > 0.001f && gap <= reach) {
                pcg_meet(w, rules, a, b, ls[at], m, t, j, MeetEnd, gap, counts, last);
            }
        }
    }
    if (a->path && !a->loop) {
        for (int i = 0; i < 2; i++) {
            pcg_line_t l = ls[i ? n - 1 : 0];
            pcg_closest_t end = { .gap = FLT_MAX };
            for (int j = 0; j < k; j++) {
                float u = pcg_project(ms + j, l.x + i * l.dx, l.z + i * l.dz);
                pcg_closest(&end, l, ms[j], i, j, i, u);
            }
            pcg_line_t m = ms[end.j];
            float gap = end.gap - (b->path ? (m.width + end.u * m.width_delta) * 0.5f : 0);
            if (gap <= reach) {
                pcg_meet(w, rules, a, b, l, m, i, end.u, MeetTouch, fmaxf(0, gap), counts, last);
            }
        }
    }
    if (b->closed && (overlap || inside_b || inside_a)) {
        pcg_meet(w, rules, a, b, ls[0], ms[0], 0, 0, MeetOverlap, 0, counts, last);
    }
}

static void pcg_contacts(ecs_world_t *w, ecs_entity_t root, const ecs_vec_t *rules,
    pcg_changes_t *changes)
{
    ecs_vec_t list;
    ecs_vec_init_t(NULL, &list, pcg_shape_t, 0);
    ecs_map_t known;
    ecs_map_init(&known, NULL);
    float base = 0, by_width = 0, widest = 0;
    for (int k = 0; k < ecs_vec_count(rules); k++) {
        const PcgContact *c = ecs_get(w, *ecs_vec_get_t(rules, ecs_entity_t, k), PcgContact);
        if (!c) {
            continue;
        }
        base = fmaxf(base, c->reach);
        by_width = fmaxf(by_width, c->reach_width);
        for (int side = 0; side < 2; side++) {
            ecs_entity_t type = side ? c->to : c->from;
            if (!type || ecs_map_get(&known, type)) {
                continue;
            }
            ecs_map_insert(&known, type, 1);
            ecs_vec_t v = pcg_instances(w, type);
            for (int i = 0; i < ecs_vec_count(&v); i++) {
                ecs_entity_t e = *ecs_vec_get_t(&v, ecs_entity_t, i);
                if (!pcg_under(w, e, root) || ecs_map_get(&known, e)) {
                    continue;
                }
                ecs_map_insert(&known, e, 1);
                *ecs_vec_append_t(NULL, &list, pcg_shape_t) =
                    *pcg_target_shape(w, changes, e, type);
            }
            ecs_vec_fini_t(NULL, &v, ecs_entity_t);
        }
    }
    ecs_map_fini(&known);
    pcg_shape_t *sites = ecs_vec_first(&list);
    int n = ecs_vec_count(&list), nr = ecs_vec_count(rules);
    for (int i = 0; i < n; i++) {
        widest = fmaxf(widest, sites[i].width);
        const pcg_line_t *line = ecs_vec_first(&sites[i].lines);
        for (int j = 0; sites[i].path && j < ecs_vec_count(&sites[i].lines); j++) {
            widest = fmaxf(widest, line[j].width + fmaxf(0, line[j].width_delta));
        }
    }
    float reach = base + widest * (0.5f + by_width);
    if (n) {
        int *counts = ecs_os_calloc_n(int, nr);
        pcg_pose_t *last = ecs_os_calloc_n(pcg_pose_t, nr);
        for (int i = 0; i < n; i++) {
            if (!pcg_dirty(changes, sites[i].e)) {
                continue;
            }
            for (int j = 0; j < n; j++) {
                pcg_pair(w, rules, sites + i, sites + j, reach, counts, last);
                if (!pcg_dirty(changes, sites[j].e)) {
                    pcg_pair(w, rules, sites + j, sites + i, reach, counts, last);
                }
            }
        }
        ecs_os_free(counts);
        ecs_os_free(last);
    }
    ecs_vec_fini_t(NULL, &list, pcg_shape_t);
}
