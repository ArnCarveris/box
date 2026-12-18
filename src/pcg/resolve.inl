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
    if (o && (o->type != type || o->owner != parent || o->producer != producer ||
        o->other != other)) {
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

typedef struct pcg_output_owner_t {
    ecs_entity_t e, owner, producer;
} pcg_output_owner_t;

static void pcg_prune(ecs_world_t *w, pcg_changes_t *s, bool before_sockets)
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

#include "contacts.inl"

#include "claims.inl"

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

#include "links.inl"

#include "terrain.inl"

static void pcg_resolve(ecs_world_t *w, pcg_changes_t *changes)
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
