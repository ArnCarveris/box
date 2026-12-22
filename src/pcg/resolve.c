/**
 * @file pcg/resolve.c
 * @brief Create outputs for contacts, runs and attachments.
 */

#include "model.h"
#include <math.h>
#include <float.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

ECS_COMPONENT_DECLARE(PcgOutput);

int32_t pcg_seed(
    const ecs_world_t *w,
    ecs_entity_t e)
{
    int32_t result;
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
                    result = p == e ? seed : (int32_t)(box_pcg_hash(h, seed, 0) & INT32_MAX);
                    goto done;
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

    result = (int32_t)(h & INT32_MAX);
done:
    return result;
}

void pcg_position(
    ecs_world_t *w,
    ecs_entity_t e,
    pcg_pose_t pose)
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

ecs_entity_t pcg_output(
    ecs_world_t *w,
    ecs_entity_t parent,
    uint64_t key,
    ecs_entity_t type,
    ecs_entity_t producer,
    ecs_entity_t other)
{
    ecs_entity_t result = 0;
    if (!type || !ecs_is_alive(w, type)) {
        goto done;
    }

    char name[32];
    snprintf(name, sizeof(name), "out_%016llx", (unsigned long long)key);
    ecs_entity_t e = ecs_lookup_child(w, parent, name);
    PcgOutput *o = e ? ecs_get_mut(w, e, PcgOutput) : NULL;
    if (o && (o->type != type || o->owner != parent || o->producer != producer ||
        o->other != other)) {
        ecs_delete(w, e);
        e = 0;
    }

    if (!e) {
        e = ecs_new_w_parent(w, parent, name);
        o = ecs_ensure(w, e, PcgOutput);
    }

    if (o) {
        *o = (PcgOutput){ type, parent, producer, other, ecs_get_world_info(w)->frame_count_total };
    }

    result = e;
done:
    return result;
}

ecs_entity_t pcg_emit_at(
    ecs_world_t *w,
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

/** Remove generated outputs that were not renewed.
 *
 * @param w The world
 * @param s Model dependencies and changes
 * @param before_sockets Whether this pass precedes socket resolution
 */
static void pcg_prune(
    ecs_world_t *w,
    pcg_changes_t *s,
    bool before_sockets)
{
    int64_t frame = ecs_get_world_info(w)->frame_count_total;
    ecs_vec_t remove;
    ecs_vec_init_t(NULL, &remove, ecs_entity_t, 0);
    ecs_iter_t it = ecs_each(w, PcgOutput);
    while (ecs_each_next(&it)) {
        int previous = ecs_vec_count(&s->output_owners);
        ecs_vec_set_count_t(NULL, &s->output_owners, pcg_output_owner_t, it.count);
        pcg_output_owner_t *owners = ecs_vec_first(&s->output_owners);
        for (int i = 0; i < it.count; i++) {
            ecs_entity_t e = it.entities[i];
            if (i >= previous || owners[i].e != e) {
                const PcgOutput *o = ecs_field_at(&it, PcgOutput, 0, i);
                owners[i] = (pcg_output_owner_t){ e, o->owner, o->producer };
            }

            ecs_entity_t producer = owners[i].producer, owner = owners[i].owner;
            bool early = producer == ecs_id(PcgClaimed) || producer == ecs_id(PcgAttached) ||
                producer == ecs_id(PcgCrossing) || producer == ecs_id(PcgRuns);
            if (early != before_sockets) {
                continue;
            }

            if (producer == ecs_id(PcgClaimed)) {
                if (!s->full && !pcg_renewed(s, owner, PcgRenewClaim)) {
                    continue;
                }
            } else if (producer == ecs_id(PcgAttached)) {
                if (!pcg_dirty(s, owner) && !pcg_renewed(s, owner, PcgRenewAttachment)) {
                    continue;
                }
            } else if (producer == ecs_id(PcgSocket) || producer == ecs_id(PcgRuns)) {
                if (!pcg_dirty(s, owner)) {
                    continue;
                }
            } else if (producer == ecs_id(PcgLink) && ecs_map_get(&s->kept_links, e)) {
                continue;
            }

            const PcgOutput *o = ecs_field_at(&it, PcgOutput, 0, i);
            if (o->frame == frame || (producer == ecs_id(PcgCrossing) &&
                !pcg_dirty(s, owner) && !pcg_dirty(s, o->other))) {
                continue;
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

/** Collect the productions applied to an area.
 *
 * @param w The world
 * @param area Area entity
 * @return Vector of rule entities
 */
static ecs_vec_t pcg_productions(
    const ecs_world_t *w,
    ecs_entity_t area)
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

/** Check if a path crosses a region boundary.
 *
 * @param region Shape to query
 * @param path Shape to query
 * @param edge Path segment
 * @param segment Path segment
 * @param station Distance along the path
 * @return Whether the path continues through the region
 */
static bool pcg_through(
    const pcg_shape_t *region,
    const pcg_shape_t *path,
    pcg_line_t edge,
    pcg_line_t segment,
    float station)
{
    bool result = true;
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
                    goto done;
                }
            }
        }
    }

    result = false;
done:
    return result;
}

/** Apply the matching contact rules at a meeting point.
 *
 * @param w The world
 * @param rules Rules to evaluate
 * @param a First shape
 * @param b Second shape
 * @param l First segment
 * @param m Second segment
 * @param t Parameter on the first segment
 * @param u Parameter on the second segment
 * @param how Kind of contact
 * @param gap Separation at the contact
 * @param counts Counts for the individual rules
 * @param last Position and heading
 */
static void pcg_meet(
    ecs_world_t *w,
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

/** Closest approach between segments of two paths */
typedef struct pcg_closest_t {
    float gap, middle, t, u;    /**< Separation, tie breaker and segment parameters */
    int i, j;                   /**< Segment indices */
} pcg_closest_t;

/** Retain the closest pair of points between two segments.
 *
 * @param best Closest pair found so far
 * @param l First segment
 * @param m Second segment
 * @param i First segment index
 * @param j Second segment index
 * @param t Parameter on the first segment
 * @param u Parameter on the second segment
 */
static void pcg_closest(
    pcg_closest_t *best,
    pcg_line_t l,
    pcg_line_t m,
    int i,
    int j,
    float t,
    float u)
{
    float gap = hypotf(l.x + l.dx * t - m.x - m.dx * u, l.z + l.dz * t - m.z - m.dz * u);
    float middle = fabsf(t - 0.5f);
    if (gap < best->gap - 1e-5f || (fabsf(gap - best->gap) < 1e-5f && middle < best->middle)) {
        *best = (pcg_closest_t){ gap, middle, t, u, i, j };
    }
}

/** Find and emit the contacts between two shapes.
 *
 * @param w The world
 * @param rules Rules to evaluate
 * @param a First shape
 * @param b Second shape
 * @param reach Maximum distance to consider
 * @param counts Counts for the individual rules
 * @param last Position and heading
 */
static void pcg_pair(
    ecs_world_t *w,
    const ecs_vec_t *rules,
    pcg_shape_t *a,
    pcg_shape_t *b,
    float reach,
    int *counts,
    pcg_pose_t *last)
{
    if (a->e == b->e || a->minx > b->maxx + reach || a->minz > b->maxz + reach ||
        b->minx > a->maxx + reach || b->minz > a->maxz + reach) {
        goto done;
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
        goto done;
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

            bool end = b->path && !b->loop &&
                    ((j == 0 && u < 1e-4f) || (j == k - 1 && u > 0.9999f));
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
done:
    return;
}

/** Resolve contacts between matching instances in the area.
 *
 * @param w The world
 * @param root Root of the hierarchy
 * @param rules Rules to evaluate
 * @param changes Model dependencies and changes
 */
static void pcg_contacts(
    ecs_world_t *w,
    ecs_entity_t root,
    const ecs_vec_t *rules,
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

/** Split spans at rule breakpoints and emit the resulting runs.
 *
 * @param w The world
 * @param changes Model dependencies and changes
 */
static void pcg_runs(
    ecs_world_t *w,
    const pcg_changes_t *changes)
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

/** Check whether an attachment clears occupied volumes.
 *
 * @param w The world
 * @param p Position and heading
 * @param c Attachment requirements
 * @return Whether the attachment fits
 */
static bool pcg_free(
    ecs_world_t *w,
    pcg_pose_t p,
    const PcgAttach *c)
{
    bool result;
    if (!c->free.max && !c->pad) {
        result = true;
        goto done;
    }

    ecs_iter_t it = ecs_each(w, PcgOccupied);
    while (ecs_each_next(&it)) {
        const PcgOccupied *o = ecs_field(&it, PcgOccupied, 0);
        for (int i = 0; i < it.count; i++) {
            pcg_pose_t q = pcg_local(o[i].pose, p);
            if (fabsf(q.z) <= c->pad + o[i].depth / 2 && fabsf(q.x) <= c->pad + o[i].width / 2 &&
                q.y + c->free.max >= -o[i].height / 2 && q.y + c->free.min <= o[i].height / 2) {
                ecs_iter_fini(&it);
                result = false;
                goto done;
            }
        }
    }

    result = true;
done:
    return result;
}

/** Place attachments on nearby surfaces or emit their free variants.
 *
 * @param w The world
 * @param changes Model dependencies and changes
 */
static void pcg_attachments(
    ecs_world_t *w,
    pcg_changes_t *changes)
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

void pcg_resolve(
    ecs_world_t *w,
    pcg_changes_t *changes)
{
    ecs_vec_clear(&changes->next_links);
    ecs_vec_clear(&changes->next_ports);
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
    pcg_prune(w, changes, true);
    for (int i = 0; i < ecs_vec_count(&areas); i++) {
        ecs_entity_t e = *ecs_vec_get_t(&areas, ecs_entity_t, i);
        if (!ecs_is_alive(w, e)) {
            continue;
        }

        ecs_vec_t rules = pcg_productions(w, e);
        pcg_sockets(w, e, &rules, changes);
        ecs_vec_fini_t(NULL, &rules, ecs_entity_t);
    }

    ecs_vec_fini_t(NULL, &areas, ecs_entity_t);
    ecs_vec_t ports = changes->ports;
    changes->ports = changes->next_ports;
    changes->next_ports = ports;
    ecs_vec_t links = changes->links;
    changes->links = changes->next_links;
    changes->next_links = links;
    ecs_map_t previous = changes->port_indices;
    changes->port_indices = changes->next_port_indices;
    changes->next_port_indices = previous;
    ecs_map_clear(&changes->next_port_indices);
    previous = changes->socket_orders;
    changes->socket_orders = changes->next_socket_orders;
    changes->next_socket_orders = previous;
    pcg_socket_orders_clear(&changes->next_socket_orders);
    pcg_plumb(w, changes);
    pcg_clear(w, changes);
    pcg_water_update(w);
    pcg_prune(w, changes, false);
}
