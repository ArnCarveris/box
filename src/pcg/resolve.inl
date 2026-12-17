typedef struct PcgOutput {
    ecs_entity_t type, owner, producer, other;
    int64_t frame;
} PcgOutput;

static ECS_COMPONENT_DECLARE(PcgOutput);

static int32_t pcg_seed(const ecs_world_t *w, ecs_entity_t e)
{
    uint64_t h = BOX_HASH_SEED;
    for (ecs_entity_t p = e; p; p = ecs_get_parent(w, p)) {
        ecs_entity_t t = pcg_component(w, p, ecs_id(PcgSpan));
        if (!t) {
            t = pcg_component(w, p, ecs_id(PcgRegion));
        }
        if (t) {
            const ecs_member_t *m = pcg_member(w, t, "seed");
            if (m && m->type == ecs_id(ecs_i32_t)) {
                const char *data = ecs_get_id(w, p, t);
                int32_t seed = *(const int32_t *)(data + m->offset);
                if (seed) {
                    return p == e ? seed : (int32_t)(box_pcg_hash(h, seed, 0) & INT32_MAX);
                }
            }
        }
        const char *name = ecs_get_name(w, p);
        if (name) {
            h = box_hash_bytes(h, name, ecs_os_strlen(name) + 1);
        } else if (p == e) {
            h = box_hash_bytes(h, &p, ECS_SIZEOF(p));
        }
    }
    return (int32_t)(h & INT32_MAX);
}

static void pcg_position(ecs_world_t *w, ecs_entity_t e, pcg_pose_t pose)
{
    const Position *p = ecs_get(w, e, Position);
    if (!p || p->x != pose.x || p->y != pose.y || p->z != pose.z) {
        ecs_set(w, e, Position, { pose.x, pose.y, pose.z });
    }
    const Rotation *r = ecs_get(w, e, Rotation);
    if (!r || r->y != pose.yaw) {
        ecs_set(w, e, Rotation, { 0, pose.yaw, 0 });
    }
}

static ecs_entity_t pcg_output(ecs_world_t *w, ecs_entity_t parent, uint64_t key,
    ecs_entity_t type, ecs_entity_t producer, ecs_entity_t other)
{
    if (!type || !ecs_is_alive(w, type)) {
        return 0;
    }
    char name[32];
    snprintf(name, sizeof(name), "out_%016llx", (unsigned long long)key);
    ecs_entity_t e = ecs_lookup_child(w, parent, name);
    PcgOutput *o = e ? ecs_get_mut(w, e, PcgOutput) : NULL;
    if (o && o->type != type) {
        ecs_delete(w, e);
        e = 0;
    }
    if (!e) {
        e = ecs_entity(w, { .parent = parent, .name = name });
        o = ecs_ensure(w, e, PcgOutput);
    }
    if (o) {
        *o = (PcgOutput){ type, parent, producer, other, ecs_get_world_info(w)->frame_count_total };
    }
    return e;
}

static ecs_entity_t pcg_emit_at(ecs_world_t *w,
    ecs_entity_t parent,
    uint64_t key,
    ecs_value_t value,
    pcg_pose_t pose,
    ecs_entity_t base,
    const void *args)
{
    if (pcg_target(value) && ecs_has_id(w, pcg_target(value), PcgRule)) {
        int seed =
            base == ecs_id(PcgCrossing) ? ((const PcgCrossing *)args)->seed : pcg_seed(w, parent);
        value = pcg_choice(w, value, seed, NULL);
    }
    ecs_entity_t t = pcg_target(value);
    ecs_entity_t other = base == ecs_id(PcgCrossing) ? ((const PcgCrossing *)args)->other : 0;
    ecs_entity_t e = pcg_output(w, parent, key, t, base, other);
    if (e) {
        pcg_position(w, e, pose);
        box_pcg_instantiate(w, e, t, value, base, args);
    }
    return e;
}

static void pcg_prune(ecs_world_t *w, const pcg_changes_t *s)
{
    int64_t frame = ecs_get_world_info(w)->frame_count_total;
    ecs_vec_t remove;
    ecs_vec_init_t(NULL, &remove, ecs_entity_t, 0);
    ecs_iter_t it = ecs_each(w, PcgOutput);
    while (ecs_each_next(&it)) {
        const PcgOutput *out = ecs_field(&it, PcgOutput, 0);
        for (int i = 0; i < it.count; i++) {
            const PcgOutput *o = &out[i];
            if (o->frame == frame || (o->producer == ecs_id(PcgLink) &&
                ecs_map_get(&s->kept_links, it.entities[i]))) {
                continue;
            }
            if (o->producer == ecs_id(PcgClaimed) && !s->full &&
                !pcg_renewed(s, o->owner, PcgRenewClaim)) {
                continue;
            }
            if (o->producer == ecs_id(PcgAttached) && !pcg_dirty(s, o->owner) &&
                !pcg_renewed(s, o->owner, PcgRenewAttachment)) {
                continue;
            }
            if (o->producer == ecs_id(PcgSocket) || o->producer == ecs_id(PcgRuns) ||
                o->producer == ecs_id(PcgCrossing)) {
                if (!pcg_dirty(s, o->owner) && !(o->other && pcg_dirty(s, o->other))) {
                    continue;
                }
            }
            *ecs_vec_append_t(NULL, &remove, ecs_entity_t) = it.entities[i];
        }
    }
    for (int i = 0; i < ecs_vec_count(&remove); i++) {
        ecs_entity_t e = *ecs_vec_get_t(&remove, ecs_entity_t, i);
        if (ecs_is_alive(w, e)) {
            ecs_delete(w, e);
        }
    }
    ecs_vec_fini_t(NULL, &remove, ecs_entity_t);
}

static ecs_vec_t pcg_productions(const ecs_world_t *w, ecs_entity_t area)
{
    const PcgArea *a = ecs_get(w, area, PcgArea);
    ecs_vec_t list;
    ecs_vec_init_t(NULL, &list, ecs_entity_t, 0);
    if (a && a->rule && ecs_is_alive(w, a->rule)) {
        *ecs_vec_append_t(NULL, &list, ecs_entity_t) = a->rule;
        ecs_iter_t it = ecs_children(w, a->rule);
        while (ecs_children_next(&it)) {
            for (int i = 0; i < it.count; i++) {
                *ecs_vec_append_t(NULL, &list, ecs_entity_t) = it.entities[i];
            }
        }
        int n = ecs_vec_count(&list);
        if (n > 2 && !ecs_has_id(w, a->rule, EcsOrderedChildren)) {
            qsort(ecs_vec_get_t(&list, ecs_entity_t, 1), n - 1, sizeof(ecs_entity_t),
                box_entity_compare);
        }
    }
    return list;
}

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

typedef struct pcg_decision_t {
    PcgClaimed result;
    float slide;
    ecs_entity_t merged;
    float merged_width, merged_slide;
} pcg_decision_t;

typedef struct pcg_claim_state_t {
    pcg_pose_t pose;
    pcg_decision_t decision;
    pcg_extent_t space;
    int tier, index;
    int64_t frame;
    float reach;
    PcgOccupied occupied;
    bool expanded;
} pcg_claim_state_t;

typedef struct pcg_claim_t {
    ecs_entity_t e;
    pcg_pose_t pose;
    PcgClaim c;
    PcgClaimed result;
    float slide;
    int tier;
    pcg_claim_state_t *state;
    bool dirty;
} pcg_claim_t;

#include "constraints.inl"

static int pcg_claim_order(const void *a, const void *b)
{
    const pcg_claim_t *x = a, *y = b;
    if (x->tier != y->tier) {
        return x->tier < y->tier ? -1 : 1;
    }
    if (x->c.priority != y->c.priority) {
        return x->c.priority > y->c.priority ? -1 : 1;
    }
    return (x->e > y->e) - (x->e < y->e);
}

static bool pcg_conflict(ecs_world_t *w, pcg_claim_t *a, pcg_claim_t *b)
{
    if (!b->result.width || a->c.group != b->c.group ||
        fabsf(a->pose.x - b->pose.x) + fabsf(a->pose.z - b->pose.z) >
            2 * (a->result.width + b->result.width + a->c.size[2] + b->c.size[2] + a->c.pad[0] +
                    b->c.pad[0] + fabsf(a->slide) + fabsf(b->slide)) ||
        pcg_under(w, a->e, b->e) || pcg_under(w, b->e, a->e)) {
        return false;
    }
    pcg_pose_t q = pcg_local(b->pose, pcg_transform(a->pose, (pcg_pose_t){ .x = a->slide }));
    float ax = a->result.width * 0.5f + a->c.pad[0], az = a->c.size[2] * 0.5f;
    float bx = b->result.width * 0.5f + b->c.pad[0], bz = b->c.size[2] * 0.5f;
    float x = q.x - b->slide, z = q.z;
    float c = cosf(q.yaw), s = sinf(q.yaw);
    float ac = fabsf(c), as = fabsf(s);
    return fabsf(q.y) < (a->result.height + b->result.height) * 0.5f + a->c.pad[1] + b->c.pad[1] &&
        fabsf(x) < bx + ac * ax + as * az &&
        fabsf(z) < bz + as * ax + ac * az + 0.001f &&
        fabsf(x*c - z*s) < ax + ac * bx + as * bz &&
        fabsf(x*s + z*c) < az + as * bx + ac * bz + 0.001f;
}

typedef struct pcg_claim_query_t {
    ecs_world_t *world;
    pcg_claim_t *claims;
    pcg_claim_t *candidate;
    int first;
} pcg_claim_query_t;

static bool pcg_claim_visit(int32_t item, void *ctx)
{
    pcg_claim_query_t *q = ctx;
    if (item < q->first && pcg_conflict(q->world, q->candidate, &q->claims[item])) {
        q->first = item;
    }
    return q->first != 0;
}

static void pcg_claim_bounds(const pcg_claim_t *x, vec3 lo, vec3 hi)
{
    float r = fabsf(x->result.width * 0.5f + x->c.pad[0]) +
        fabsf(x->c.size[2]) * 0.5f + fabsf(x->slide) + 0.001f;
    float h = fabsf(x->result.height * 0.5f + x->c.pad[1]) + 0.001f;
    glm_vec3_copy((vec3){ x->pose.x - r, x->pose.y - h, x->pose.z - r }, lo);
    glm_vec3_copy((vec3){ x->pose.x + r, x->pose.y + h, x->pose.z + r }, hi);
}

static int pcg_claim_hit(ecs_world_t *w, const box_bvh_t *tree, pcg_claim_t *claims, int i)
{
    pcg_claim_query_t q = { w, claims, &claims[i], i };
    vec3 lo, hi;
    pcg_claim_bounds(q.candidate, lo, hi);
    box_bvh_overlap(tree, lo, hi, pcg_claim_visit, &q);
    return q.first;
}

static void pcg_claim_impact(ecs_vec_t *changed, const pcg_claim_state_t *state)
{
    if (state->decision.result.width || state->decision.merged) {
        *ecs_vec_append_t(NULL, changed, pcg_extent_t) = state->space;
    }
}

static void pcg_claim_expire(ecs_world_t *w, pcg_changes_t *changes, ecs_vec_t *changed)
{
    int64_t frame = ecs_get_world_info(w)->frame_count_total;
    ecs_vec_t expired;
    ecs_vec_init_t(NULL, &expired, ecs_entity_t, 0);
    ecs_map_iter_t it = ecs_map_iter(&changes->claims);
    while (ecs_map_next(&it)) {
        pcg_claim_state_t *state = ecs_map_ptr(&it);
        if (state->frame != frame) {
            pcg_claim_impact(changed, state);
            if (state->occupied.width) {
                pcg_occupancy_impact(changes, &state->occupied);
            }
            *ecs_vec_append_t(NULL, &expired, ecs_entity_t) = ecs_map_key(&it);
        }
    }
    for (int i = 0; i < ecs_vec_count(&expired); i++) {
        ecs_entity_t e = *ecs_vec_get_t(&expired, ecs_entity_t, i);
        ecs_map_remove_free(&changes->claims, e);
        *ecs_map_ensure(&changes->renewed, e) |= PcgRenewClaim;
        if (ecs_is_alive(w, e)) {
            ecs_remove(w, e, PcgOccupied);
        }
    }
    ecs_vec_fini_t(NULL, &expired, ecs_entity_t);
}

static bool pcg_claim_affected(const pcg_changes_t *changes, const ecs_vec_t *changed,
    const pcg_claim_t *x)
{
    if (x->dirty) {
        return true;
    }
    float reach = x->state->reach;
    const pcg_extent_t *boxes = ecs_vec_first(changed);
    for (int i = 0; i < ecs_vec_count(changed); i++) {
        if (boxes[i].type == x->c.group && pcg_overlaps(&boxes[i], x->pose, reach)) {
            return true;
        }
    }
    ecs_entity_t types[2];
    int n = 0;
    if (x->c.avoid & AvoidVolumes) {
        types[n++] = ecs_id(PcgRegion);
    }
    if (x->c.avoid & AvoidStreets) {
        types[n++] = ecs_id(TerrainArea);
    }
    return n && pcg_affected(changes, x->pose, reach, types, n);
}

static void pcg_claim_solve(ecs_world_t *w, box_bvh_t *tree, const ecs_vec_t *bounds,
    pcg_claim_t *a, int i)
{
    pcg_claim_t *x = &a[i];
    PcgClaim *c = &x->c;
    pcg_claim_state_t *state = x->state;
    x->result = (PcgClaimed){ c->size[0], c->size[1], 0 };
    if (c->snap > 0) {
        float best = c->snap;
        for (int j = 0; j < i; j++) {
            if (!a[j].result.width || a[j].c.group != c->group) {
                continue;
            }
            pcg_pose_t q = pcg_local(x->pose, a[j].pose);
            if (fabsf(q.x) < best && fabsf(q.z) < c->size[2] / 2 && fabsf(q.yaw) < 0.05f) {
                best = fabsf(q.x);
                x->slide = q.x + a[j].slide;
            }
        }
    }
    float snap = x->slide;
    state->reach = fabsf(c->size[0]) * 0.5f + fabsf(c->size[2]) * 0.5f +
        fabsf(c->pad[0]) + fabsf(snap) + c->slide + c->snap + 8 * c->grow + 0.002f;
    bool won = c->force;
    for (int step = 0; !won && step <= 2 * ceilf(c->slide / 0.05f); step++) {
        x->slide = snap + (step % 2 ? -1 : 1) * fminf(c->slide, ((step + 1) / 2) * 0.05f);
        if (c->avoid && !pcg_avoids(w, x, bounds)) {
            continue;
        }
        int j = pcg_claim_hit(w, tree, a, i);
        won = j == i;
        if (!won) {
            pcg_claim_t *b = a + j;
            pcg_pose_t q = pcg_local(b->pose, x->pose);
            float center = q.x + x->slide;
            if (c->merge > 0 && b->c.merge > 0 && fabsf(q.y) < c->merge &&
                fabsf(q.yaw) < 0.02f &&
                fabsf(center - b->slide) < (b->result.width + x->result.width) / 2 + c->merge) {
                float lo = fminf(b->slide - b->result.width / 2, center - x->result.width / 2);
                float hi = fmaxf(b->slide + b->result.width / 2, center + x->result.width / 2);
                b->result.width = hi - lo;
                b->slide = (hi + lo) / 2;
                state->decision.merged = b->e;
                state->decision.merged_width = b->result.width;
                state->decision.merged_slide = b->slide;
                c->slide = 0;
            }
        }
    }
    if (!won) {
        x->result.width = 0;
        return;
    }
    ecs_entity_t host = ecs_get_parent(w, x->e);
    while (host && (c->wrap || c->grow > 0) && !ecs_has(w, host, Shell)) {
        host = ecs_get_parent(w, host);
    }
    const Shell *shell = host ? ecs_get(w, host, Shell) : NULL;
    float limit = FLT_MAX;
    if (shell && !shell->round && (c->wrap || c->grow > 0)) {
        pcg_pose_t p = pcg_local(pcg_pose(w, host), x->pose);
        for (int k = 0; k < ecs_vec_count(&shell->footprint); k++) {
            PcgEdge edge = box_pcg_edge(&shell->footprint, k);
            if (cosf(p.yaw - edge.yaw) > 0.99f) {
                float u = (p.x - edge.start[0]) * cosf(edge.yaw) -
                          (p.z - edge.start[2]) * sinf(edge.yaw) + x->slide;
                limit = fminf(u, edge.length - u);
                if (c->wrap && limit < x->result.width / 2) {
                    x->result.wrap_width =
                        fminf(x->result.width / 2, x->result.width / 2 - limit);
                    x->result.width -= x->result.wrap_width;
                    x->slide += (u > edge.length / 2 ? -1 : 1) * x->result.wrap_width / 2;
                }
            }
        }
    }
    if (c->grow > 0) {
        for (int k = 1; k < 16 && x->result.width + c->grow <= 2 * limit; k++) {
            x->result.width += c->grow;
            if (pcg_claim_hit(w, tree, a, i) != i) {
                x->result.width -= c->grow;
                break;
            }
        }
        if (!c->force && x->result.width + 1e-5f < c->grow * c->grow_min) {
            x->result.width = 0;
        }
    }
}

static void pcg_claims(ecs_world_t *w, pcg_changes_t *changes)
{
    ecs_vec_t changed;
    ecs_vec_init_t(NULL, &changed, pcg_extent_t, 0);
    ecs_vec_t v = pcg_entities(w, ecs_id(PcgClaim));
    int n = ecs_vec_count(&v);
    int64_t frame = ecs_get_world_info(w)->frame_count_total;
    pcg_claim_t *a = n ? ecs_os_calloc_n(pcg_claim_t, n) : NULL;
    for (int i = 0; i < n; i++) {
        ecs_entity_t e = *ecs_vec_get_t(&v, ecs_entity_t, i);
        pcg_claim_state_t *state = ecs_map_get_deref(&changes->claims, pcg_claim_state_t, e);
        bool dirty = !state || pcg_dirty(changes, e);
        if (!state) {
            state = ecs_map_ensure_alloc_t(&changes->claims, pcg_claim_state_t, e);
            *state = (pcg_claim_state_t){ 0 };
        } else if (dirty) {
            pcg_claim_impact(&changed, state);
        }
        const PcgClaim *c = ecs_get(w, e, PcgClaim);
        if (dirty) {
            state->pose = pcg_pose(w, e);
            state->tier = 0;
            for (ecs_entity_t p = ecs_get_parent(w, e); p; p = ecs_get_parent(w, p)) {
                const PcgClaim *parent = ecs_get(w, p, PcgClaim);
                state->tier += parent && parent->group == c->group;
            }
        }
        state->frame = frame;
        a[i] = (pcg_claim_t){ .e = e, .pose = state->pose, .c = *c,
            .tier = state->tier, .state = state, .dirty = dirty };
    }
    pcg_claim_expire(w, changes, &changed);
    if (n > 1) {
        qsort(a, n, sizeof(*a), pcg_claim_order);
    }
    ecs_vec_t bounds;
    ecs_vec_init_t(NULL, &bounds, pcg_shape_t, 0);
    int avoid = 0;
    for (int i = 0; i < n; i++) {
        avoid |= a[i].c.avoid;
    }
    if (avoid & AvoidVolumes) {
        pcg_bounds(w, changes, &bounds, ecs_id(PcgRegion));
    }
    if (avoid & AvoidStreets) {
        pcg_bounds(w, changes, &bounds, ecs_id(TerrainArea));
    }
    box_bvh_t *tree = &changes->occupied;
    for (int i = n; i < changes->claim_count; i++) {
        if (box_bvh_has(tree, i)) {
            box_bvh_remove(tree, i);
        }
    }
    changes->claim_count = n;
    vec3 min, max;
    for (int i = 0; i < n; i++) {
        pcg_claim_t *x = a + i;
        PcgClaim *c = &x->c;
        pcg_claim_state_t *state = x->state;
        bool refit = state->index != i || state->expanded;
        state->expanded = false;
        state->index = i;
        pcg_decision_t old = state->decision;
        bool solve = pcg_claim_affected(changes, &changed, x);
        if (!solve && old.merged) {
            const pcg_claim_state_t *target =
                ecs_map_get_deref(&changes->claims, pcg_claim_state_t, old.merged);
            solve = !target || target->index >= i || a[target->index].e != old.merged ||
                !a[target->index].result.width;
        }
        if (solve) {
            state->decision = (pcg_decision_t){ 0 };
            PcgGroundSamples *samples = ecs_singleton_get_mut(w, PcgGroundSamples);
            samples->owner = x->e;
            samples->producer = PcgRenewGround;
            if (x->c.avoid & AvoidSlope) {
                *ecs_map_ensure(&changes->renewed, x->e) |= PcgRenewGround;
            }
            pcg_claim_solve(w, tree, &bounds, a, i);
            samples->owner = samples->producer = 0;
            state->decision.result = x->result;
            state->decision.slide = x->slide;
        } else {
            x->result = old.result;
            x->slide = old.slide;
        }
        pcg_decision_t *decision = &state->decision;
        bool different = x->dirty || memcmp(&old, decision, sizeof(old));
        if (different && !x->dirty && (old.result.width || old.merged)) {
            *ecs_vec_append_t(NULL, &changed, pcg_extent_t) = state->space;
        }
        pcg_claim_t *occupied = x;
        if (decision->merged) {
            pcg_claim_state_t *target =
                ecs_map_get_deref(&changes->claims, pcg_claim_state_t, decision->merged);
            occupied = &a[target->index];
            occupied->slide = decision->merged_slide;
            occupied->result.width = decision->merged_width;
            pcg_claim_bounds(occupied, min, max);
            target->expanded = true;
            box_bvh_move(tree, target->index, min, max);
        }
        if (different && occupied->result.width) {
            pcg_claim_bounds(occupied, min, max);
            state->space = (pcg_extent_t){ occupied->e, c->group, min[0], min[2], max[0], max[2] };
            if (!changes->full) {
                pcg_claim_impact(&changed, state);
            }
        }
        if (different || refit) {
            bool present = box_bvh_has(tree, i);
            if (x->result.width) {
                pcg_claim_bounds(x, min, max);
                if (present) {
                    box_bvh_move(tree, i, min, max);
                } else {
                    box_bvh_insert(tree, min, max, i);
                }
            } else if (present) {
                box_bvh_remove(tree, i);
            }
        }
    }
    for (int i = 0; i < n; i++) {
        if (!ecs_is_alive(w, a[i].e)) {
            continue;
        }
        const PcgOccupied *old = ecs_get(w, a[i].e, PcgOccupied);
        if (a[i].result.width > 0) {
            PcgOccupied space = { pcg_transform(a[i].pose, (pcg_pose_t){ .x = a[i].slide }),
                a[i].result.width, a[i].result.height, a[i].c.size[2] };
            bool moved = !old || memcmp(old, &space, sizeof(space));
            if (!moved && !a[i].dirty) {
                continue;
            }
            *ecs_map_ensure(&changes->renewed, a[i].e) |= PcgRenewClaim;
            if (moved) {
                pcg_occupancy_impact(changes, old);
                pcg_occupancy_impact(changes, &space);
                a[i].state->occupied = space;
                ecs_set_ptr(w, a[i].e, PcgOccupied, &space);
            }
            pcg_emit_at(w, a[i].e, 1, a[i].c.emit, (pcg_pose_t){ .x = a[i].slide },
                ecs_id(PcgClaimed), &a[i].result);
        } else if (old) {
            *ecs_map_ensure(&changes->renewed, a[i].e) |= PcgRenewClaim;
            pcg_occupancy_impact(changes, old);
            a[i].state->occupied.width = 0;
            ecs_remove(w, a[i].e, PcgOccupied);
        }
    }
    ecs_vec_fini_t(NULL, &bounds, pcg_shape_t);
    ecs_os_free(a);
    ecs_vec_fini_t(NULL, &changed, pcg_extent_t);
    ecs_vec_fini_t(NULL, &v, ecs_entity_t);
}

static void pcg_runs(ecs_world_t *w, const pcg_changes_t *changes)
{
    ecs_vec_t v = pcg_entities(w, ecs_id(PcgRuns));
    for (int k = 0; k < ecs_vec_count(&v); k++) {
        ecs_entity_t e = *ecs_vec_get_t(&v, ecs_entity_t, k);
        if (!pcg_dirty(changes, e)) {
            continue;
        }
        const box_path_arc_t *arc = box_path_arc_get(w, e);
        if (!arc || !arc->valid) {
            continue;
        }
        PcgRuns runs = *ecs_get(w, e, PcgRuns);
        float d = 0;
        int index = 0;
        while (d < arc->total - 1e-5f) {
            PcgSection a = box_pcg_section(w, e, d);
            float end = arc->total;
            for (int j = 0; j < arc->count; j++) {
                float lo = arc->anchors[j], hi = arc->anchors[j + 1];
                if (hi <= d) {
                    continue;
                }
                float h0 = box_pcg_section(w, e, lo).height, h1 = box_pcg_section(w, e, hi).height;
                for (int i = 0; i < 4 && runs.breaks[i] && h1 != h0; i++) {
                    float f = (runs.breaks[i] - h0) / (h1 - h0);
                    float cut = lo + f * (hi - lo);
                    if (f >= 0 && f <= 1 && cut > d + 1e-4f) {
                        end = fminf(end, cut);
                    }
                }
            }
            PcgSection mid = box_pcg_section(w, e, (d + end) / 2);
            int slot = 0;
            while (slot < 4 && runs.breaks[slot] && mid.height >= runs.breaks[slot]) {
                slot++;
            }
            ecs_entity_t type = pcg_target(runs.emit[slot]);
            ecs_entity_t child = pcg_output(w, e, ++index, type, ecs_id(PcgRuns), 0);
            if (child) {
                Path3D path = { .closed = arc->closed && d == 0 && end == arc->total };
                PathPoints points = { 0 };
                ecs_vec_init_t(NULL, &path.segments, PathSegment3D, 0);
                ecs_vec_init_t(NULL, &points.points, PathPoint, 0);
                pcg_position(
                    w, child, (pcg_pose_t){ a.position[0], a.position[1], a.position[2], 0 });
                float max_width = a.width;
                int n = (int)fmaxf(1, ceilf((end - d) * 3));
                for (int i = 0; i <= n; i++) {
                    PcgSection pt = box_pcg_section(w, e, d + (end - d) * i / n);
                    max_width = fmaxf(max_width, pt.width);
                    *ecs_vec_append_t(NULL, &points.points, PathPoint) =
                        (PathPoint){ pt.width, pt.height };
                    if (i) {
                        PathSegment3D *s = ecs_vec_append_t(NULL, &path.segments, PathSegment3D);
                        *s = (PathSegment3D){ 0 };
                        glm_vec3_sub(pt.position, a.position, s->end);
                    }
                }
                pcg_path_set(w, child, &path, &points);
                int32_t seed = (int32_t)(box_pcg_hash(pcg_seed(w, e), index, 0) & INT32_MAX);
                PcgSpan span = { box_path_arc_get(w, child)->total, mid.width, max_width, seed };
                box_pcg_instantiate(w, child, type, runs.emit[slot], ecs_id(PcgSpan), &span);
                ecs_vec_fini_t(NULL, &path.segments, PathSegment3D);
                ecs_vec_fini_t(NULL, &points.points, PathPoint);
            }
            d = end;
        }
    }
    ecs_vec_fini_t(NULL, &v, ecs_entity_t);
}

static bool pcg_free(ecs_world_t *w, pcg_pose_t p, const PcgAttach *c)
{
    if (!c->free.max && !c->pad) {
        return true;
    }
    ecs_iter_t it = ecs_each(w, PcgOccupied);
    while (ecs_each_next(&it)) {
        const PcgOccupied *o = ecs_field(&it, PcgOccupied, 0);
        for (int i = 0; i < it.count; i++) {
            pcg_pose_t q = pcg_local(o[i].pose, p);
            if (fabsf(q.z) <= c->pad + o[i].depth / 2 && fabsf(q.x) <= c->pad + o[i].width / 2 &&
                q.y + c->free.max >= -o[i].height / 2 && q.y + c->free.min <= o[i].height / 2) {
                ecs_iter_fini(&it);
                return false;
            }
        }
    }
    return true;
}

static void pcg_attachments(ecs_world_t *w, pcg_changes_t *changes)
{
    ecs_vec_t v = pcg_entities(w, ecs_id(PcgAttach));
    for (int i = 0; i < ecs_vec_count(&v); i++) {
        ecs_entity_t e = *ecs_vec_get_t(&v, ecs_entity_t, i);
        PcgAttach c = *ecs_get(w, e, PcgAttach);
        pcg_pose_t p = pcg_pose(w, e), out = { 0 };
        ecs_entity_t occupied = ecs_id(PcgOccupied);
        if (!pcg_dirty(changes, e) && !pcg_affected(changes, p, c.reach, c.types, 4) &&
            (!(c.free.max || c.pad) || !pcg_affected(changes, p,
                c.reach + c.slide + 2 * c.pad + 0.06f, &occupied, 1))) {
            continue;
        }
        *ecs_map_ensure(&changes->renewed, e) |= PcgRenewAttachment;
        PcgNear hit = { .distance = c.reach };
        PcgAttached data = { 0 };
        const pcg_shape_t *shape = NULL;
        for (int j = 0; j < 4 && c.types[j]; j++) {
            ecs_vec_t targets = pcg_instances(w, c.types[j]);
            for (int k = 0; k < ecs_vec_count(&targets); k++) {
                ecs_entity_t target = *ecs_vec_get_t(&targets, ecs_entity_t, k);
                if (pcg_under(w, e, target) || pcg_under(w, target, e)) {
                    continue;
                }
                const pcg_shape_t *candidate = pcg_target_shape(w, changes, target, c.types[j]);
                PcgNear q = pcg_near_shape(w, candidate, p.x, p.z);
                if (q.distance <= hit.distance && q.entity) {
                    hit = q;
                    shape = candidate;
                    data.type = candidate->type;
                }
            }
            ecs_vec_fini_t(NULL, &targets, ecs_entity_t);
        }
        if (shape) {
            pcg_pose_t origin = { hit.position[0], hit.bottom, hit.position[2],
                atan2f(hit.normal[0], hit.normal[2]) };
            hit.entity = 0;
            for (int k = 0; k <= 2 * ceilf(c.slide / 0.05f); k++) {
                float slide = (k % 2 ? -1 : 1) * fminf(c.slide, ((k + 1) / 2) * 0.05f);
                pcg_pose_t at = pcg_transform(origin, (pcg_pose_t){ .x = slide, .z = 0.001f });
                PcgNear q = pcg_near_shape(w, shape, at.x, at.z);
                float y = fabsf(p.y - q.bottom) <= c.snap ? q.bottom : fmaxf(p.y, q.bottom);
                pcg_pose_t point = { q.position[0], y, q.position[2],
                    atan2f(q.normal[0], q.normal[2]) };
                if (q.distance <= 0.05f && q.top - y >= c.free.max && pcg_free(w, point, &c)) {
                    hit = q;
                    data.top = q.top - y;
                    out = pcg_local(p, point);
                    break;
                }
            }
            if (!hit.entity) {
                data.type = 0;
            }
        }
        pcg_emit_at(w, e, 1, hit.entity ? c.emit : c.emit_free, out, ecs_id(PcgAttached), &data);
    }
    ecs_vec_fini_t(NULL, &v, ecs_entity_t);
}

typedef struct pcg_port_t {
    ecs_entity_t e;
    ecs_entity_t host;
    pcg_pose_t pose;
    bool used, dirty;
} pcg_port_t;

static ecs_entity_t pcg_port_host(const ecs_world_t *w, ecs_entity_t e)
{
    for (ecs_entity_t p = ecs_get_parent(w, e); p; p = ecs_get_parent(w, p)) {
        if (pcg_component(w, p, ecs_id(PcgRegion))) {
            return p;
        }
    }
    return 0;
}

typedef struct pcg_connection_t {
    ecs_entity_t root, rule, a, b, output;
    float length;
    bool tested, clear;
} pcg_connection_t;

typedef struct pcg_pair_t {
    int i, j;
    float length;
    int cached;
} pcg_pair_t;

static int pcg_pair_order(const void *a, const void *b)
{
    const pcg_pair_t *x = a, *y = b;
    if (x->length != y->length) {
        return x->length < y->length ? -1 : 1;
    }
    return x->i != y->i ? x->i - y->i : x->j - y->j;
}

static bool pcg_link_blocked(ecs_world_t *w, const ecs_vec_t *bounds, pcg_pose_t p,
    float clearance, float pad)
{
    for (int i = 0; i < ecs_vec_count(bounds); i++) {
        const pcg_shape_t *s = ecs_vec_get_t(bounds, pcg_shape_t, i);
        if (!s->path && (p.x < s->minx - pad || p.x > s->maxx + pad ||
            p.z < s->minz - pad || p.z > s->maxz + pad)) {
            continue;
        }
        PcgNear q = pcg_near_shape(w, s, p.x, p.z);
        if (q.distance < pad && p.y >= q.bottom &&
            p.y - clearance < q.top + pcg_roof_surface(w, s->e, p.x, p.z)) {
            return true;
        }
    }
    return false;
}

static bool pcg_link_clear(ecs_world_t *w, const PcgLink *link, const ecs_vec_t *bounds,
    const pcg_port_t *a, const pcg_port_t *b, float length, float drop)
{
    if (!link->clearance && !ecs_vec_count(bounds)) {
        return true;
    }
    int steps = (int)ceilf(length / 0.13f);
    float low = drop > 0 ? glm_clamp(0.5f + (a->pose.y - b->pose.y) / (8 * drop), 0, 1) : 0;
    for (int k = -1; k <= steps; k++) {
        float f = k < 0 ? low : (float)k / steps;
        pcg_pose_t p = { glm_lerp(a->pose.x, b->pose.x, f),
            glm_lerp(a->pose.y, b->pose.y, f) - 4 * f * (1 - f) * drop,
            glm_lerp(a->pose.z, b->pose.z, f) };
        if ((link->clearance > 0 && p.y < pcg_surface(w, a->e, p) + link->clearance) ||
            pcg_link_blocked(w, bounds, p, link->clearance, 0.025f)) {
            return false;
        }
    }
    return true;
}

static void pcg_link(
    ecs_world_t *w, ecs_entity_t root, ecs_entity_t rule, const PcgLink *link,
    const ecs_vec_t *sockets, pcg_changes_t *changes)
{
    int n = 0;
    ecs_map_t indices;
    ecs_map_init(&indices, NULL);
    pcg_port_t *ports = ecs_os_calloc_n(pcg_port_t, ecs_vec_count(sockets) + 1);
    ecs_vec_t pairs, bounds;
    ecs_vec_init_t(NULL, &pairs, pcg_pair_t, 0);
    ecs_vec_init_t(NULL, &bounds, pcg_shape_t, 0);
    for (int i = 0; i < 4 && link->avoid[i]; i++) {
        pcg_bounds(w, changes, &bounds, link->avoid[i]);
    }
    const ecs_entity_t *v = ecs_vec_first(sockets);
    for (int i = 0; i < ecs_vec_count(sockets); i++) {
        const PcgSocketFrame *socket = ecs_get(w, v[i], PcgSocketFrame);
        if (socket->kind != link->kind) {
            continue;
        }
        pcg_pose_t p = pcg_pose(w, v[i]);
        float half = socket->width / 2;
        uint64_t key = box_pcg_hash(rule, root, v[i]);
        float reach = link->length.max > 0 ? link->length.max + half + 0.06f : FLT_MAX;
        bool dirty = pcg_dirty(changes, v[i]) || !ecs_map_get(&changes->sockets, key) ||
            pcg_affected(changes, p, reach, link->avoid, 4);
        if (dirty && half > 0) {
            pcg_pose_t left = pcg_transform(p, (pcg_pose_t){ .x = -half });
            pcg_pose_t right = pcg_transform(p, (pcg_pose_t){ .x = half });
            if (pcg_link_blocked(w, &bounds, left, link->clearance, 0.06f) ||
                pcg_link_blocked(w, &bounds, right, link->clearance, 0.06f)) {
                continue;
            }
        }
        if (dirty) {
            *ecs_map_ensure(&changes->renewed, v[i]) |= PcgRenewLink;
        }
        ecs_map_ensure(&changes->next_sockets, key);
        ecs_map_insert(&indices, v[i], n);
        ports[n++] = (pcg_port_t){ v[i], pcg_port_host(w, v[i]), p, false, dirty };
    }
    const pcg_connection_t *old = ecs_vec_first(&changes->links);
    for (int k = 0; k < ecs_vec_count(&changes->links); k++) {
        const pcg_connection_t *pair = old + k;
        if (pair->root != root || pair->rule != rule) {
            continue;
        }
        const ecs_map_val_t *a = ecs_map_get(&indices, pair->a);
        const ecs_map_val_t *b = ecs_map_get(&indices, pair->b);
        if (a && b && !ports[*a].dirty && !ports[*b].dirty) {
            int i = (int)*a, j = (int)*b;
            *ecs_vec_append_t(NULL, &pairs, pcg_pair_t) = i < j ?
                (pcg_pair_t){ i, j, pair->length, k } :
                (pcg_pair_t){ j, i, pair->length, -1 };
        }
    }
    ecs_map_fini(&indices);
    for (int i = 0; i < n; i++) {
        if (!ports[i].dirty) {
            continue;
        }
        pcg_pose_t a = ports[i].pose;
        for (int j = 0; j < n; j++) {
            if (j == i || (j < i && ports[j].dirty)) {
                continue;
            }
            if (ports[i].host && ports[i].host == ports[j].host) {
                continue;
            }
            pcg_pose_t b = ports[j].pose;
            float d = hypotf(a.x - b.x, a.z - b.z);
            if (d < 1e-4f || d < link->length.min || (link->length.max > 0 && d > link->length.max) ||
                (link->rise && fabsf(a.y - b.y) > link->rise) ||
                pcg_local(a, b).z < link->facing * d || pcg_local(b, a).z < link->facing * d) {
                continue;
            }
            *ecs_vec_append_t(NULL, &pairs, pcg_pair_t) = i < j ?
                (pcg_pair_t){ i, j, d, -1 } : (pcg_pair_t){ j, i, d, -1 };
        }
    }
    int count = ecs_vec_count(&pairs);
    if (count > 1) {
        qsort(ecs_vec_first(&pairs), count, sizeof(pcg_pair_t), pcg_pair_order);
    }
    for (int k = 0; k < count; k++) {
        const pcg_pair_t *pair = ecs_vec_get_t(&pairs, pcg_pair_t, k);
        pcg_port_t *a = ports + pair->i, *b = ports + pair->j;
        pcg_connection_t *next = ecs_vec_append_t(NULL, &changes->next_links, pcg_connection_t);
        *next = pair->cached >= 0 ? old[pair->cached] :
            (pcg_connection_t){ .root = root, .rule = rule, .a = a->e,
                .b = b->e, .length = pair->length };
        if (a->used || b->used) {
            next->output = 0;
            continue;
        }
        float drop = pair->length * link->sag;
        if (link->sag_max > 0) {
            drop = fminf(drop, link->sag_max);
        }
        if (!next->tested) {
            PcgGroundSamples *samples = ecs_singleton_get_mut(w, PcgGroundSamples);
            samples->owner = a->e;
            samples->other = b->e;
            samples->producer = PcgRenewLink;
            next->clear = pcg_link_clear(w, link, &bounds, a, b, pair->length, drop);
            next->tested = true;
            samples->owner = samples->other = samples->producer = 0;
        }
        if (!next->clear) {
            continue;
        }
        a->used = b->used = true;
        if (next->output && ecs_is_alive(w, next->output)) {
            ecs_map_ensure(&changes->kept_links, next->output);
            continue;
        }
        float mid = (a->pose.y + b->pose.y) / 2 - drop;
        ecs_value_t value = mid <= link->split && pcg_target(link->emit_low)
                                ? link->emit_low
                                : link->emit;
        ecs_entity_t t = pcg_target(value);
        ecs_entity_t e = pcg_output(w, a->e, box_pcg_hash(rule, b->e, 0), t, ecs_id(PcgLink), b->e);
        next->output = e;
        if (e) {
            pcg_position(w, e, (pcg_pose_t){ 0 });
            pcg_pose_t end = pcg_local(a->pose, b->pose);
            Path3D path = { 0 };
            ecs_vec_init_t(NULL, &path.segments, PathSegment3D, 0);
            *ecs_vec_append_t(NULL, &path.segments, PathSegment3D) =
                (PathSegment3D){ .kind = PathCubicBezier,
                    .end = { end.x, end.y, end.z },
                    .control1 = { end.x / 3, (end.y - 4 * drop) / 3, end.z / 3 },
                    .control2 = { end.x * 2 / 3, (end.y * 2 - 4 * drop) / 3, end.z * 2 / 3 } };
            pcg_path_set(w, e, &path, &(PathPoints){ 0 });
            ecs_vec_fini_t(NULL, &path.segments, PathSegment3D);
            uint64_t seed =
                box_pcg_hash(pcg_seed(w, a->e), pcg_seed(w, b->e), pcg_seed(w, rule));
            PcgSpan span = { .length = box_path_arc_get(w, e)->total,
                .seed = (int)(seed & INT32_MAX) };
            box_pcg_instantiate(w, e, t, value, ecs_id(PcgSpan), &span);
        }
    }
    ecs_vec_fini_t(NULL, &bounds, pcg_shape_t);
    ecs_vec_fini_t(NULL, &pairs, pcg_pair_t);
    ecs_os_free(ports);
}

static void pcg_sockets(ecs_world_t *w, ecs_entity_t root, const ecs_vec_t *rules,
    pcg_changes_t *changes)
{
    ecs_vec_t sockets;
    ecs_vec_init_t(NULL, &sockets, ecs_entity_t, 0);
    bool found = false;
    for (int k = 0; k < ecs_vec_count(rules); k++) {
        ecs_entity_t rule = *ecs_vec_get_t(rules, ecs_entity_t, k);
        const PcgAt *at = ecs_get(w, rule, PcgAt);
        const PcgLink *link = ecs_get(w, rule, PcgLink);
        if (!at && !link) {
            continue;
        }
        if (!found) {
            ecs_vec_t all = pcg_entities(w, ecs_id(PcgSocketFrame));
            for (int i = 0; i < ecs_vec_count(&all); i++) {
                ecs_entity_t e = *ecs_vec_get_t(&all, ecs_entity_t, i);
                if (pcg_under(w, e, root)) {
                    *ecs_vec_append_t(NULL, &sockets, ecs_entity_t) = e;
                }
            }
            ecs_vec_fini_t(NULL, &all, ecs_entity_t);
            found = true;
        }
        if (link) {
            pcg_link(w, root, rule, link, &sockets, changes);
        }
        int index = 0;
        for (int i = 0; at && i < ecs_vec_count(&sockets); i++) {
            ecs_entity_t e = *ecs_vec_get_t(&sockets, ecs_entity_t, i);
            PcgSocketFrame f = *ecs_get(w, e, PcgSocketFrame);
            if (at->kind && at->kind != f.kind) {
                continue;
            }
            int ordinal = index++;
            uint64_t key = box_pcg_hash(root, rule, ordinal);
            const ecs_map_val_t *previous = ecs_map_get(&changes->sockets, key);
            *ecs_map_ensure(&changes->next_sockets, key) = e;
            if (previous && *previous == e && !pcg_dirty(changes, e)) {
                continue;
            }
            uint64_t seed = box_pcg_hash(pcg_seed(w, e), pcg_seed(w, rule), 0);
            PcgSocket args = { f.width, f.height, ordinal, (int)(seed & INT32_MAX) };
            pcg_pose_t pose = { .yaw = at->orient ? 0 : -pcg_pose(w, e).yaw };
            PcgPlacement place = { 0 };
            ecs_value_t value = pcg_choice(w, at->emit, args.seed, &place);
            pose.yaw +=
                glm_rad(glm_lerp(place.yaw.min, place.yaw.max, box_pcg_rand(args.seed, 30)));
            pose.y -= place.sink;
            ecs_entity_t child = pcg_emit_at(w, e, rule, value, pose, ecs_id(PcgSocket), &args);
            if (child && !box_pcg_derived(w, pcg_target(value), ecs_id(PcgSocket))) {
                float scale = place.scale.max > 0 ? glm_lerp(place.scale.min, place.scale.max,
                                                        box_pcg_rand(args.seed, 31))
                                                  : 1;
                Scale s = { at->stretch && f.width ? f.width * scale : scale,
                    at->stretch && f.height ? f.height * scale : scale, scale };
                const Scale *old = ecs_get(w, child, Scale);
                if (!old || memcmp(old, &s, sizeof(s))) {
                    ecs_set_ptr(w, child, Scale, &s);
                }
            }
        }
    }
    ecs_vec_fini_t(NULL, &sockets, ecs_entity_t);
}

#include "terrain.inl"

static void pcg_resolve(ecs_world_t *w, pcg_changes_t *changes)
{
    ecs_vec_clear(&changes->next_links);
    ecs_map_clear(&changes->kept_links);
    pcg_runs(w, changes);
    pcg_invalidate_shapes(w, changes);
    ecs_vec_t areas = pcg_entities(w, ecs_id(PcgArea));
    for (int i = 0; i < ecs_vec_count(&areas); i++) {
        ecs_entity_t e = *ecs_vec_get_t(&areas, ecs_entity_t, i);
        ecs_vec_t rules = pcg_productions(w, e);
        pcg_contacts(w, e, &rules, changes);
        ecs_vec_fini_t(NULL, &rules, ecs_entity_t);
    }
    pcg_influence(w, changes);
    pcg_claims(w, changes);
    pcg_attachments(w, changes);
    for (int i = 0; i < ecs_vec_count(&areas); i++) {
        ecs_entity_t e = *ecs_vec_get_t(&areas, ecs_entity_t, i);
        ecs_vec_t rules = pcg_productions(w, e);
        pcg_sockets(w, e, &rules, changes);
        ecs_vec_fini_t(NULL, &rules, ecs_entity_t);
    }
    ecs_vec_fini_t(NULL, &areas, ecs_entity_t);
    ecs_vec_t links = changes->links;
    changes->links = changes->next_links;
    changes->next_links = links;
    ecs_map_t previous = changes->sockets;
    changes->sockets = changes->next_sockets;
    changes->next_sockets = previous;
    ecs_map_clear(&changes->next_sockets);
    pcg_plumb(w, changes);
    pcg_clear(w, changes);
    pcg_water_update(w);
    pcg_prune(w, changes);
}
