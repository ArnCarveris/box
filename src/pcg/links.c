/**
 * @file pcg/links.c
 * @brief Match sockets, test clearance and emit connecting spans.
 */

#include "model.h"
#include <math.h>
#include <float.h>
#include <stdlib.h>
#include <string.h>

/** Restore the order of retained sockets.
 *
 * @param a Port to compare
 * @param b Port to compare
 * @return Comparison order
 */
static int pcg_port_order(
    const void *a,
    const void *b)
{
    const pcg_port_t *x = a, *y = b;

    return (x->order > y->order) - (x->order < y->order);
}

/** Find the enclosing region of a socket.
 *
 * @param w The world
 * @param e Entity to inspect
 * @return Host entity or zero
 */
static ecs_entity_t pcg_port_host(
    const ecs_world_t *w,
    ecs_entity_t e)
{
    ecs_entity_t result;
    for (ecs_entity_t p = ecs_get_parent(w, e); p; p = ecs_get_parent(w, p)) {
        if (pcg_component(w, p, ecs_id(PcgRegion))) {
            result = p;
            goto done;
        }
    }

    result = 0;
done:
    return result;
}

/** Candidate connection between two sockets */
typedef struct pcg_pair_t {
    int i, j;                   /**< Indices of the two ports */
    float length;               /**< Horizontal distance between ports */
    int cached;                 /**< Prior connection index, negative for a new pair */
} pcg_pair_t;

/** Order possible links by distance and stable socket order.
 *
 * @param a Socket pair to compare
 * @param b Socket pair to compare
 * @return Comparison order
 */
static int pcg_pair_order(
    const void *a,
    const void *b)
{
    int result;
    const pcg_pair_t *x = a, *y = b;
    if (x->length != y->length) {
        result = x->length < y->length ? -1 : 1;
        goto done;
    }

    result = x->i != y->i ? x->i - y->i : x->j - y->j;
done:
    return result;
}

/** Test a point of a link against its clearance obstacles.
 *
 * @param w The world
 * @param bounds Bounds of nearby obstacles
 * @param p Position and heading
 * @param clearance Required distance from obstacles
 * @param pad Extra clearance at the endpoint
 * @return True when blocked
 */
static bool pcg_link_blocked(
    ecs_world_t *w,
    const ecs_vec_t *bounds,
    pcg_pose_t p,
    float clearance,
    float pad)
{
    bool result = true;
    for (int i = 0; i < ecs_vec_count(bounds); i++) {
        const pcg_shape_t *s = ecs_vec_get_t(bounds, pcg_shape_t, i);
        if (!s->path && (p.x < s->minx - pad || p.x > s->maxx + pad ||
            p.z < s->minz - pad || p.z > s->maxz + pad)) {
            continue;
        }

        PcgNear q = pcg_near_shape(w, s, p.x, p.z);
        if (q.distance < pad && p.y >= q.bottom &&
            p.y - clearance < q.top + pcg_roof_surface(w, s->e, p.x, p.z)) {
            goto done;
        }
    }

    result = false;
done:
    return result;
}

/** Check the full sagging link against terrain and nearby shapes.
 *
 * @param w The world
 * @param link Link parameters
 * @param bounds Bounds of nearby obstacles
 * @param nearby Scratch space for nearby shapes
 * @param a Endpoint of the link
 * @param b Endpoint of the link
 * @param length Distance between the sockets
 * @param drop Vertical sag at the midpoint
 * @return Whether the link is clear
 */
static bool pcg_link_clear(
    ecs_world_t *w,
    const PcgLink *link,
    const ecs_vec_t *bounds,
    ecs_vec_t *nearby,
    const pcg_port_t *a,
    const pcg_port_t *b,
    float length,
    float drop)
{
    bool result;
    const float pad = 0.025f;
    float minx = fminf(a->pose.x, b->pose.x), maxx = fmaxf(a->pose.x, b->pose.x);
    float minz = fminf(a->pose.z, b->pose.z), maxz = fmaxf(a->pose.z, b->pose.z);
    ecs_vec_clear(nearby);
    const pcg_shape_t *shapes = ecs_vec_first(bounds);
    for (int i = 0; i < ecs_vec_count(bounds); i++) {
        const pcg_shape_t *s = &shapes[i];
        if (s->path || (maxx >= s->minx - pad && minx <= s->maxx + pad &&
            maxz >= s->minz - pad && minz <= s->maxz + pad)) {
            *ecs_vec_append_t(NULL, nearby, pcg_shape_t) = *s;
        }
    }

    if (!link->clearance && !ecs_vec_count(nearby)) {
        result = true;
        goto done;
    }

    ecs_entity_t terrain = link->clearance > 0 ? pcg_ground_of(w, a->e) : 0;
    int steps = (int)ceilf(length / 0.13f);
    float low = drop > 0 ? glm_clamp(0.5f + (a->pose.y - b->pose.y) / (8 * drop), 0, 1) : 0;
    for (int k = -1; k <= steps; k++) {
        float f = k < 0 ? low : (float)k / steps;
        pcg_pose_t p = { glm_lerp(a->pose.x, b->pose.x, f),
            glm_lerp(a->pose.y, b->pose.y, f) - 4 * f * (1 - f) * drop,
            glm_lerp(a->pose.z, b->pose.z, f) };
        if ((link->clearance > 0 && p.y < pcg_surface_at(w, terrain, p) + link->clearance) ||
            pcg_link_blocked(w, nearby, p, link->clearance, pad)) {
            result = false;
            goto done;
        }
    }

    result = true;
done:
    return result;
}

/** Socket entity and its attachment frame */
typedef struct pcg_socket_t {
    ecs_entity_t entity;        /**< Entity with the socket */
    PcgSocketFrame frame;       /**< Opening and orientation of the socket */
} pcg_socket_t;

/** Emit a span between two sockets using a cubic curve for sag.
 *
 * @param w The world
 * @param rule Link rule entity
 * @param link Link parameters
 * @param a Endpoint of the link
 * @param b Endpoint of the link
 * @param drop Vertical sag at the midpoint
 * @return Generated entity or zero
 */
static ecs_entity_t pcg_link_emit(
    ecs_world_t *w,
    ecs_entity_t rule,
    const PcgLink *link,
    const pcg_port_t *a,
    const pcg_port_t *b,
    float drop)
{
    float mid = (a->pose.y + b->pose.y) / 2 - drop;
    ecs_value_t value = mid <= link->split && pcg_target(link->emit_low)
                            ? link->emit_low
                            : link->emit;
    ecs_entity_t t = pcg_target(value);
    ecs_entity_t e = pcg_output(w, a->e, box_pcg_hash(rule, b->e, 0), t, ecs_id(PcgLink), b->e);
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

    return e;
}

/** Pair compatible sockets and reuse unchanged connections.
 *
 * @param w The world
 * @param root Root of the hierarchy
 * @param rule Link rule entity
 * @param link Link parameters
 * @param sockets Sockets eligible for this rule
 * @param changes Model dependencies and changes
 */
static void pcg_link(
    ecs_world_t *w,
    ecs_entity_t root,
    ecs_entity_t rule,
    const PcgLink *link,
    const ecs_vec_t *sockets,
    pcg_changes_t *changes)
{
    int n = 0;
    ecs_map_t indices;
    ecs_map_init(&indices, NULL);
    int first = ecs_vec_count(&changes->next_ports);
    pcg_port_t *ports = ecs_vec_grow_t(NULL, &changes->next_ports, pcg_port_t,
        ecs_vec_count(sockets));
    ecs_vec_t pairs, bounds, nearby;
    ecs_vec_init_t(NULL, &pairs, pcg_pair_t, 0);
    ecs_vec_init_t(NULL, &bounds, pcg_shape_t, 0);
    ecs_vec_init_t(NULL, &nearby, pcg_shape_t, 0);
    for (int i = 0; i < 4 && link->avoid[i]; i++) {
        pcg_bounds(w, changes, &bounds, link->avoid[i]);
    }

    const pcg_socket_t *v = ecs_vec_first(sockets);
    bool reorder = false;
    for (int i = 0; i < ecs_vec_count(sockets); i++) {
        ecs_entity_t e = v[i].entity;
        uint64_t key = box_pcg_hash(rule, root, e);
        const ecs_map_val_t *prev = ecs_map_get(&changes->port_indices, key);
        bool found = prev && *prev && *prev <= (uint64_t)ecs_vec_count(&changes->ports);
        const pcg_port_t *cached = found
            ? ecs_vec_get_t(&changes->ports, pcg_port_t, (int32_t)*prev - 1) : NULL;
        bool moved = !cached || cached->e != e || pcg_dirty(changes, e);
        pcg_pose_t p = moved ? pcg_pose(w, e) : cached->pose;
        float half = v[i].frame.width / 2;
        float reach = link->length.max > 0 ? link->length.max + half + 0.06f : FLT_MAX;
        bool check = moved || pcg_affected(changes, p, reach, link->avoid, 4);
        if (check && half > 0) {
            pcg_pose_t left = pcg_transform(p, (pcg_pose_t){ .x = -half });
            pcg_pose_t right = pcg_transform(p, (pcg_pose_t){ .x = half });
            if (pcg_link_blocked(w, &bounds, left, link->clearance, 0.06f) ||
                pcg_link_blocked(w, &bounds, right, link->clearance, 0.06f)) {
                continue;
            }
        }

        if (check) {
            *ecs_map_ensure(&changes->renewed, e) |= PcgRenewLink;
        }

        ecs_entity_t host = moved ? pcg_port_host(w, e) : cached->host;
        uint32_t order = cached && cached->e == e ? (uint32_t)*prev - 1 :
            (uint32_t)ecs_vec_count(&changes->ports) + (uint32_t)i;
        reorder |= n && ports[n - 1].order > order;
        ports[n++] = (pcg_port_t){ e, host, p, order, false, moved, check };
    }

    if (reorder) {
        qsort(ports, n, sizeof(pcg_port_t), pcg_port_order);
    }

    for (int i = 0; i < n; i++) {
        uint64_t key = box_pcg_hash(rule, root, ports[i].e);
        *ecs_map_ensure(&changes->next_port_indices, key) = (uint64_t)(first + i + 1);
        ecs_map_insert(&indices, ports[i].e, i);
    }

    ecs_vec_set_count_t(NULL, &changes->next_ports, pcg_port_t, first + n);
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
            *ecs_vec_append_t(NULL, &pairs, pcg_pair_t) =
                (pcg_pair_t){ i, j, pair->length, k };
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
            if (d < 1e-4f || d < link->length.min ||
                (link->length.max > 0 && d > link->length.max) ||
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
        if (a->check || b->check) {
            next->tested = false;
        }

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
            next->clear = pcg_link_clear(w, link, &bounds, &nearby, a, b, pair->length, drop);
            next->tested = true;
            samples->owner = samples->other = samples->producer = 0;
        }

        if (!next->clear) {
            next->output = 0;
            continue;
        }

        a->used = b->used = true;
        if (next->output && ecs_is_alive(w, next->output)) {
            ecs_map_ensure(&changes->kept_links, next->output);
            continue;
        }

        next->output = pcg_link_emit(w, rule, link, a, b, drop);
    }

    ecs_vec_fini_t(NULL, &nearby, pcg_shape_t);
    ecs_vec_fini_t(NULL, &bounds, pcg_shape_t);
    ecs_vec_fini_t(NULL, &pairs, pcg_pair_t);
}

/** Test and cache membership of a socket in an area.
 *
 * @param w The world
 * @param s Model dependencies and changes
 * @param e Entity to inspect
 * @param root Root of the hierarchy
 * @return Whether the socket belongs to the area
 */
static bool pcg_socket_under(
    const ecs_world_t *w,
    pcg_changes_t *s,
    ecs_entity_t e,
    ecs_entity_t root)
{
    bool result;
    const ecs_map_val_t *area = ecs_map_get(&s->socket_areas, e);
    if (area && *area == root) {
        result = true;
        goto done;
    }

    if (!pcg_under(w, e, root)) {
        result = false;
        goto done;
    }

    *ecs_map_ensure(&s->socket_areas, e) = root;
    result = true;
done:
    return result;
}

/** Group sockets by kind and optionally collect the complete list.
 *
 * @param w The world
 * @param root Root of the hierarchy
 * @param s Model dependencies and changes
 * @param groups Sockets grouped by type
 * @param all Optional list of all sockets
 */
static void pcg_socket_collect(
    const ecs_world_t *w,
    ecs_entity_t root,
    pcg_changes_t *s,
    ecs_map_t *groups,
    ecs_vec_t *all)
{
    ecs_iter_t it = ecs_each(w, PcgSocketFrame);
    while (ecs_each_next(&it)) {
        if (ecs_table_has_flags(it.table, EcsTableIsPrefab) ||
            ecs_table_has_flags(it.table, EcsTableIsDisabled)) {
            continue;
        }

        const PcgSocketFrame *frames = ecs_field(&it, PcgSocketFrame, 0);
        for (int i = 0; i < it.count; i++) {
            ecs_entity_t e = it.entities[i];
            if (!pcg_socket_under(w, s, e, root)) {
                continue;
            }

            const PcgSocketFrame *frame = &frames[i];
            ecs_vec_t *group = ecs_map_get_deref(groups, ecs_vec_t, frame->kind);
            if (!group) {
                group = ecs_map_ensure_alloc_t(groups, ecs_vec_t, frame->kind);
                ecs_vec_init_t(NULL, group, pcg_socket_t, 0);
            }

            pcg_socket_t socket = {e, *frame};
            *ecs_vec_append_t(NULL, group, pcg_socket_t) = socket;
            if (all) {
                *ecs_vec_append_t(NULL, all, pcg_socket_t) = socket;
            }
        }
    }
}

/** Cached traversal order of sockets for a link rule */
typedef struct pcg_socket_order_t {
    ecs_entity_t root, rule;    /**< Hierarchy and link rule */
    ecs_vec_t entities;         /**< Sockets in traversal order */
} pcg_socket_order_t;

void pcg_socket_orders_clear(
    ecs_map_t *orders)
{
    ecs_map_iter_t it = ecs_map_iter(orders);
    while (ecs_map_next(&it)) {
        pcg_socket_order_t *order = ecs_map_ptr(&it);
        ecs_vec_fini_t(NULL, &order->entities, ecs_entity_t);
        ecs_os_free(order);
    }

    ecs_map_clear(orders);
}

/** Retain the previous socket traversal order for a rule.
 *
 * @param s Model dependencies and changes
 * @param root Root of the hierarchy
 * @param rule Link rule entity
 * @return Vector of socket entities
 */
static ecs_vec_t *pcg_socket_order(
    pcg_changes_t *s,
    ecs_entity_t root,
    ecs_entity_t rule)
{
    uint64_t key = ecs_pair(root, rule);
    pcg_socket_order_t *order = ecs_map_remove_ptr(&s->socket_orders, key);
    if (!order) {
        order = ecs_os_malloc_t(pcg_socket_order_t);
        ecs_vec_init_t(NULL, &order->entities, ecs_entity_t, 0);
    } else if (order->root != root || order->rule != rule) {
        ecs_vec_clear(&order->entities);
    }

    order->root = root;
    order->rule = rule;
    ecs_map_insert_ptr(&s->next_socket_orders, key, order);

    return &order->entities;
}

void pcg_sockets(
    ecs_world_t *w,
    ecs_entity_t root,
    const ecs_vec_t *rules,
    pcg_changes_t *changes)
{
    bool needed = false, wildcard = false;
    for (int k = 0; k < ecs_vec_count(rules); k++) {
        ecs_entity_t rule = *ecs_vec_get_t(rules, ecs_entity_t, k);
        const PcgAt *at = ecs_get(w, rule, PcgAt);
        needed |= at || ecs_has(w, rule, PcgLink);
        wildcard |= at && !at->kind;
    }

    if (!needed) {
        goto done;
    }

    ecs_map_t groups;
    ecs_vec_t all;
    ecs_map_init(&groups, NULL);
    ecs_vec_init_t(NULL, &all, pcg_socket_t, 0);
    pcg_socket_collect(w, root, changes, &groups, wildcard ? &all : NULL);
    for (int k = 0; k < ecs_vec_count(rules); k++) {
        ecs_entity_t rule = *ecs_vec_get_t(rules, ecs_entity_t, k);
        const PcgLink *link = ecs_get(w, rule, PcgLink);
        if (link) {
            const ecs_vec_t *ports = ecs_map_get_deref(&groups, ecs_vec_t, link->kind);
            if (ports) {
                pcg_link(w, root, rule, link, ports, changes);
            }
        }

        const PcgAt *at = ecs_get(w, rule, PcgAt);
        if (!at) {
            continue;
        }

        const ecs_vec_t *sockets = at->kind
            ? ecs_map_get_deref(&groups, ecs_vec_t, at->kind) : &all;
        if (!sockets || !ecs_vec_count(sockets)) {
            continue;
        }

        ecs_vec_t *order = pcg_socket_order(changes, root, rule);
        int previous = ecs_vec_count(order);
        int count = ecs_vec_count(sockets);
        ecs_vec_set_count_t(NULL, order, ecs_entity_t, count);
        ecs_entity_t *entities = ecs_vec_first(order);
        const pcg_socket_t *v = ecs_vec_first(sockets);
        for (int ordinal = 0; ordinal < count; ordinal++) {
            ecs_entity_t e = v[ordinal].entity;
            if (ordinal < previous && entities[ordinal] == e && !pcg_dirty(changes, e)) {
                continue;
            }

            entities[ordinal] = e;
            PcgSocketFrame f = v[ordinal].frame;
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

    ecs_map_iter_t it = ecs_map_iter(&groups);
    while (ecs_map_next(&it)) {
        ecs_vec_fini_t(NULL, ecs_map_ptr(&it), pcg_socket_t);
        ecs_os_free(ecs_map_ptr(&it));
    }

    ecs_map_fini(&groups);
    ecs_vec_fini_t(NULL, &all, pcg_socket_t);
done:
    return;
}
