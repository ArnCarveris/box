/**
 * @file pcg/path_items.c
 * @brief Place items along paths and clip their station ranges.
 */

#include "model.h"
#include <math.h>
#include <float.h>
#include <string.h>

ecs_value_t pcg_choice(
    const ecs_world_t *w,
    ecs_value_t value,
    int seed,
    PcgPlacement *placement)
{
    ecs_value_t result;
    ecs_entity_t t = pcg_target(value);
    if (t && ecs_has_id(w, t, PcgRule)) {
        ecs_iter_t it = ecs_children(w, t);
        const PcgPlace *p = ecs_get(w, t, PcgPlace);
        while (ecs_children_next(&it)) {
            for (int i = 0; i < it.count && !p; i++) {
                p = ecs_get(w, it.entities[i], PcgPlace);
            }
        }

        if (p) {
            if (placement) {
                *placement = p->placement;
            }

            float sum = 0;
            for (int i = 0; i < BOX_PCG_ITEMS && pcg_target(p->items[i].emit); i++) {
                sum += p->items[i].weight == 0 ? 1 : fmaxf(0, p->items[i].weight);
            }

            float f = box_pcg_rand(seed, 29) * sum;
            for (int i = 0; i < BOX_PCG_ITEMS && pcg_target(p->items[i].emit); i++) {
                f -= p->items[i].weight == 0 ? 1 : fmaxf(0, p->items[i].weight);
                if (f <= 0 && p->items[i].weight >= 0) {
                    result = p->items[i].emit;
                    goto done;
                }
            }
        }

        result = (ecs_value_t){ 0 };
        goto done;
    }

    result = value;
done:
    return result;
}

void pcg_path_set(
    ecs_world_t *w,
    ecs_entity_t e,
    const Path3D *path,
    const PathPoints *points)
{
    const Path3D *old = ecs_get(w, e, Path3D);
    int n = ecs_vec_count(&path->segments);
    if (!old || old->closed != path->closed || old->closing != path->closing ||
        old->quadratic_ends != path->quadratic_ends ||
        memcmp(old->start, path->start, sizeof(vec3)) ||
        ecs_vec_count(&old->segments) != n ||
        memcmp(ecs_vec_first(&old->segments), ecs_vec_first(&path->segments),
            n * sizeof(PathSegment3D))) {
        ecs_set_ptr(w, e, Path3D, path);
    }

    const PathPoints *prev = ecs_get(w, e, PathPoints);
    n = ecs_vec_count(&points->points);
    if (!prev || ecs_vec_count(&prev->points) != n ||
        (n && memcmp(ecs_vec_first(&prev->points), ecs_vec_first(&points->points),
                  n * sizeof(PathPoint)))) {
        ecs_set_ptr(w, e, PathPoints, points);
    }
}

/** Set the path between two sampled sections in the local frame.
 *
 * @param w The world
 * @param e Entity to inspect
 * @param a Start section
 * @param b End section
 * @param yaw Heading in radians
 */
static void pcg_segment(
    ecs_world_t *w,
    ecs_entity_t e,
    PcgSection a,
    PcgSection b,
    float yaw)
{
    pcg_pose_t p = pcg_local((pcg_pose_t){ a.position[0], a.position[1], a.position[2], yaw },
        (pcg_pose_t){ b.position[0], b.position[1], b.position[2], 0 });
    Path3D path = { 0 };
    PathPoints pp = { 0 };
    ecs_vec_init_t(NULL, &path.segments, PathSegment3D, 0);
    ecs_vec_init_t(NULL, &pp.points, PathPoint, 0);
    *ecs_vec_append_t(NULL, &path.segments, PathSegment3D) =
        (PathSegment3D){ .end = { p.x, p.y, p.z } };
    *ecs_vec_append_t(NULL, &pp.points, PathPoint) = (PathPoint){ a.width, a.height };
    *ecs_vec_append_t(NULL, &pp.points, PathPoint) = (PathPoint){ b.width, b.height };
    pcg_path_set(w, e, &path, &pp);
    ecs_vec_fini_t(NULL, &path.segments, PathSegment3D);
    ecs_vec_fini_t(NULL, &pp.points, PathPoint);
}

void box_pcg_place_value(
    ecs_world_t *w,
    ecs_entity_t child,
    const box_pcg_placement_t *pl)
{
    ecs_entity_t e = pl->production, t = pl->prefab;
    ecs_value_t value = { 0 };
    const PcgPlace *place = e ? ecs_get(w, e, PcgPlace) : NULL;
    const PcgScatter *sc = e ? ecs_get(w, e, PcgScatter) : NULL;
    const PcgCluster *cl = e ? ecs_get(w, e, PcgCluster) : NULL;
    const PcgAlong *along = e ? ecs_get(w, e, PcgAlong) : NULL;
    if (place) {
        value = place->items[pl->item].emit;
    } else if (sc || cl) {
        value = sc ? sc->emit : cl->emit;
    } else if (along) {
        value = pl->item == -2 ? along->segment
                : pl->item < 0 ? along->joint
                               : along->items[pl->item].emit;
        value = pcg_choice(w, value, pl->choice_seed, NULL);
    }

    int seed = (int)(pl->id & 0x7fffffff);
    if (box_pcg_derived(w, t, ecs_id(PcgRegion)) && pl->width > 0) {
        PcgRegion r = { .footprint = box_pcg_rect(pl->width, pl->depth),
            .width = pl->width,
            .depth = pl->depth,
            .seed = seed };
        if (value.ptr && value.type == t) {
            r.round = ((PcgRegion *)value.ptr)->round;
        }

        box_pcg_instantiate(w, child, t, value, ecs_id(PcgRegion), &r);
        ecs_vec_fini_t(NULL, &r.footprint, PlanPoint);
    } else if (along && pl->item == -2) {
        pcg_segment(w, child, pl->start, pl->end, pl->r.y);
        const box_path_arc_t *arc = box_path_arc_get(w, child);
        PcgSpan span = { arc ? arc->total : 0, pl->start.width,
            fmaxf(pl->start.width, pl->end.width), seed };
        box_pcg_instantiate(w, child, t, value, ecs_id(PcgSpan), &span);
    } else {
        PcgSocket socket = { pl->start.width, pl->start.height, pl->index, seed };
        box_pcg_instantiate(w, child, t, value, ecs_id(PcgSocket), &socket);
    }
}

/** Place a joint or segment at a path station.
 *
 * @param ev Current evaluation
 * @param prod Active production
 * @param elem Element being evaluated
 * @param c Placement settings along the path
 * @param base Position and heading
 * @param a Section at the placement
 * @param b Next section for a span, NULL for a point
 * @param index Index of the element
 * @param id Component or pair to observe
 * @param offset Lateral offset from the path
 * @param angle Rotation about the vertical axis
 * @param joint Whether the item joins two segments
 * @param ground Whether to place the item on the ground
 */
static void pcg_path_put(
    box_pcg_eval_t *ev,
    const box_pcg_prod_t *prod,
    const box_pcg_elem_t *elem,
    const PcgAlong *c,
    pcg_pose_t base,
    PcgSection a,
    PcgSection *b,
    int index,
    uint64_t id,
    float offset,
    float angle,
    bool joint,
    bool ground)
{
    int seed = (int)(id & 0x7fffffff);
    float pick = box_pcg_rand(seed, 4) * prod->place.weight;
    int k = 0;
    for (; k < BOX_PCG_ALONG_ITEMS - 1 && prod->place.items[k].prefab; k++) {
        pick -= prod->place.items[k].weight;
        if (pick <= 0) {
            break;
        }
    }

    float dir = a.yaw + angle;
    pcg_pose_t q =
        pcg_transform(base, (pcg_pose_t){ a.position[0] + offset * sinf(dir), a.position[1],
                                a.position[2] + offset * cosf(dir), dir });
    if (q.x < ev->own[0] || q.z < ev->own[1] || q.x >= ev->own[2] || q.z >= ev->own[3]) {
        goto done;
    }

    for (int j = 0; j <= (b != NULL); j++) {
        ecs_value_t item = j ? c->segment : joint ? c->joint : c->items[k].emit;
        ecs_value_t value = pcg_choice(ev->world, item, seed, NULL);
        if (!pcg_target(value)) {
            continue;
        }

        box_pcg_elem_t p = {
            .x = q.x, .z = q.z, .id = j ? box_pcg_hash(id, 0, 1) : id, .in = elem->in
        };
        int count = ecs_vec_count(ev->out);
        uint64_t kinds = j ? 0 : joint ? prod->joint_kinds : prod->place.item_kinds[k];
        float yaw = q.yaw;
        pcg_pose_t end = { 0 };
        if (j) {
            end = pcg_transform(
                base, (pcg_pose_t){ b->position[0] + offset * sinf(b->yaw), b->position[1],
                          b->position[2] + offset * cosf(b->yaw), b->yaw });
            yaw = atan2f(q.z - end.z, end.x - q.x);
        }

        box_pcg_put(ev, prod, &p, pcg_target(value), j ? -2 : joint ? -1 : k, kinds, yaw, 1);
        if (count == ecs_vec_count(ev->out)) {
            continue;
        }

        box_pcg_placement_t *pl = ecs_vec_last_t(ev->out, box_pcg_placement_t);
        pl->choice_seed = seed;
        pl->index = index;
        pl->start = a;
        if (!ground && !c->placement.water) {
            pl->p.y = q.y - c->placement.sink;
        }

        if (j) {
            pl->end = *b;
            glm_vec3_copy((vec3){ q.x, q.y, q.z }, pl->start.position);
            glm_vec3_copy((vec3){ end.x, end.y, end.z }, pl->end.position);
        }
    }
done:
    return;
}

/** Candidate index intervals for a clipped path */
typedef struct pcg_path_ranges_t {
    int first[32], last[32];    /**< Inclusive limits of each interval */
    int count, limit;           /**< Interval count and index limit */
    float step, pad;            /**< Station spacing and extra reach for jitter */
} pcg_path_ranges_t;

/** Merge a station interval into the visible ranges.
 *
 * @param ranges Candidate intervals along the path
 * @param start Beginning of the interval
 * @param stop End of the interval
 */
static void pcg_path_span(
    pcg_path_ranges_t *ranges,
    float start,
    float stop)
{
    int first = (int)fmaxf(0, floorf(start / ranges->step - ranges->pad));
    int last = (int)fminf(ranges->limit, ceilf(stop / ranges->step + ranges->pad));
    int n = ranges->count;
    if (n && (ranges->last[n - 1] + 1 >= first || n == 32)) {
        ranges->last[n - 1] = last;
    } else {
        ranges->first[n] = first;
        ranges->last[n] = last;
        ranges->count++;
    }
}

/** Convert a path parameter to a distance along the arc.
 *
 * @param arc Arc length table
 * @param param Segment parameter
 * @return Distance from the start
 */
static float pcg_path_distance_at(
    const box_path_arc_t *arc,
    float param)
{
    int lo = 0, hi = arc->samples - 1;
    while (hi - lo > 1) {
        int mid = (hi + lo) / 2;
        if (arc->params[mid] <= param) {
            lo = mid;
        } else {
            hi = mid;
        }
    }

    float t = (param - arc->params[lo]) / (arc->params[hi] - arc->params[lo]);

    return glm_lerp(arc->lengths[lo], arc->lengths[hi], t);
}

/** Clip a path interval to the evaluation bounds.
 *
 * @param ranges Candidate intervals along the path
 * @param arc Arc length table
 * @param bounds Horizontal clipping rectangle
 * @param p Points of the path segment
 * @param u Clipped parameter on the segment
 * @param v Clipped parameter on the segment
 * @param start Beginning of the interval
 * @param stop End of the interval
 */
static void pcg_path_clip_span(
    pcg_path_ranges_t *ranges,
    const box_path_arc_t *arc,
    const double *bounds,
    vec2 *p,
    float u,
    float v,
    float start,
    float stop)
{
    int outside = 15;
    bool inside = true;
    for (int i = 0; i < 4; i++) {
        int side = (p[i][0] < bounds[0]) | ((p[i][1] < bounds[1]) << 1) |
            ((p[i][0] > bounds[2]) << 2) | ((p[i][1] > bounds[3]) << 3);
        outside &= side;
        inside &= !side;
    }

    if (outside) {
        goto done;
    }

    float mid = (u + v) * 0.5f;
    if (inside || stop - start <= 16 * ranges->step || mid <= u || mid >= v) {
        pcg_path_span(ranges, start, stop);
        goto done;
    }

    vec2 left[4], right[4], middle;
    for (int j = 0; j < 2; j++) {
        left[0][j] = p[0][j];
        left[1][j] = (p[0][j] + p[1][j]) * 0.5f;
        middle[j] = (p[1][j] + p[2][j]) * 0.5f;
        right[2][j] = (p[2][j] + p[3][j]) * 0.5f;
        right[3][j] = p[3][j];
        left[2][j] = (left[1][j] + middle[j]) * 0.5f;
        right[1][j] = (middle[j] + right[2][j]) * 0.5f;
        left[3][j] = right[0][j] = (left[2][j] + right[1][j]) * 0.5f;
    }

    float distance = pcg_path_distance_at(arc, mid);
    pcg_path_clip_span(ranges, arc, bounds, left, u, mid, start, distance);
    pcg_path_clip_span(ranges, arc, bounds, right, mid, v, distance, stop);
done:
    return;
}

/** Find the station intervals that intersect a placement window.
 *
 * @param bounds Horizontal clipping rectangle
 * @param sections Path sections to sample
 * @param c Placement settings along the path
 * @param base Position and heading
 * @param ranges Candidate intervals along the path
 */
static void pcg_path_ranges(
    const double *bounds,
    const pcg_sections_t *sections,
    const PcgAlong *c,
    pcg_pose_t base,
    pcg_path_ranges_t *ranges)
{
    const box_path_arc_t *arc = sections->arc;
    if (c->mode == AlongPoints || !(ranges->step > 0) || ranges->limit < 32) {
        ranges->count = 1;
        ranges->first[0] = 0;
        ranges->last[0] = ranges->limit;
        goto done;
    }

    float width = fabsf(sections->width);
    for (int i = 0; i < sections->count; i++) {
        width = fmaxf(width, fabsf(sections->points[i].width));
    }

    float reach = fabsf(c->inset) + width * 0.5f +
        fmaxf(fabsf(c->offset.min), fabsf(c->offset.max));
    float cs = cosf(base.yaw), sn = sinf(base.yaw);
    ranges->pad = 2 + fmaxf(fabsf(c->jitter.min), fabsf(c->jitter.max));
    if (arc->closed && c->jitter.max) {
        pcg_path_span(ranges, 0, 0);
    }

    for (int i = 0; i < arc->count; i++) {
        vec2 p[4];
        float scale = 0;
        for (int j = 0; j < 4; j++) {
            const float *q = arc->cubics[i][j];
            p[j][0] = base.x + cs * q[0] + sn * q[2];
            p[j][1] = base.z - sn * q[0] + cs * q[2];
            scale = fmaxf(scale, fabsf(q[0]) + fabsf(q[2]));
        }

        float r = reach + 0.001f + 32 * FLT_EPSILON *
            (fabsf(base.x) + fabsf(base.z) + scale + reach);
        double expanded[] = { bounds[0] - r, bounds[1] - r, bounds[2] + r, bounds[3] + r };
        pcg_path_clip_span(ranges, arc, expanded, p, i, i + 1,
            arc->anchors[i], arc->anchors[i + 1]);
    }

    if (arc->closed && c->jitter.max) {
        pcg_path_span(ranges, arc->total, arc->total);
    }
done:
    return;
}

bool box_pcg_path_items(
    box_pcg_eval_t *ev,
    const box_pcg_prod_t *prod,
    const box_pcg_elem_t *elem)
{
    bool result;
    ecs_entity_t e = ev->shape_entity;
    ecs_world_t *w = ev->world;
    ecs_entity_t type = pcg_component(w, e, ecs_id(PcgSpan));
    if (!type || !prod->entity || !ecs_has(w, e, Path3D)) {
        result = false;
        goto done;
    }

    const PcgAlong *c = ecs_get(w, prod->entity, PcgAlong);
    const box_path_arc_t *arc = box_path_arc_get(w, e);
    if (!c || !arc || !arc->valid || !arc->count || c->mode == AlongFit) {
        result = false;
        goto done;
    }

    double bounds[4];
    memcpy(bounds, ev->own, sizeof(bounds));
    if (prod->has_when && prod->when.within &&
        !(ev->stage == BOX_PCG_REGIONS && box_pcg_when_deferred(prod))) {
        const box_pcg_shape_t *mask = pcg_clip_shape(ev, prod->when.within);
        if (!mask->valid) {
            result = true;
            goto done;
        }

        for (int i = 0; i < 2; i++) {
            double pad = 0.001 + 32 * FLT_EPSILON *
                (fabs(mask->bounds[i]) + fabs(mask->bounds[i + 2]));
            bounds[i] = fmax(bounds[i], mask->bounds[i] - pad);
            bounds[i + 2] = fmin(bounds[i + 2], mask->bounds[i + 2] + pad);
            if (bounds[i] > bounds[i + 2]) {
                result = true;
                goto done;
            }
        }
    }

    pcg_sections_t sections = pcg_sections(w, e, arc, type);
    pcg_pose_t base = pcg_pose(w, e);
    float spacing = c->spacing > 0 ? c->spacing : 1;
    int n = c->mode == AlongPoints
                ? arc->count
                : (int)glm_clamp(c->mode == AlongDivide ? ceilf(arc->total / spacing)
                                                        : roundf(arc->total / spacing),
                      1, BOX_PCG_MAX_CANDIDATES);
    float step = arc->total / n;
    bool sides = c->offset.min || c->offset.max || c->caps;
    pcg_path_ranges_t ranges = { .limit = n, .step = step };
    pcg_path_ranges(bounds, &sections, c, base, &ranges);
    for (int k = 0; k < ranges.count; k++) {
        for (int i = ranges.first[k]; i <= ranges.last[k] && i < BOX_PCG_MAX_CANDIDATES; i++) {
            if (i == n && (arc->closed || c->mode == AlongSpacing)) {
                break;
            }

            float d = c->mode == AlongPoints ? arc->anchors[i]
                                             : (i + (c->mode == AlongSpacing ? 0.5f : 0)) * step;
            for (int side = 0; side < 1 + sides; side++) {
                uint64_t id = box_pcg_hash(elem->id, prod->index, i * 2 + side);
                int seed = (int)(id & 0x7fffffff);
                if (box_pcg_rand(seed, 1) >= c->chance) {
                    continue;
                }

                float station = d;
                if (c->jitter.max) {
                    float jitter = glm_lerp(c->jitter.min, c->jitter.max, box_pcg_rand(seed, 2));
                    station += (jitter - 0.5f) * step;
                }

                PcgSection a = pcg_section_at(&sections, station), b;
                float off = c->inset;
                if (sides) {
                    float offset = glm_lerp(c->offset.min, c->offset.max, box_pcg_rand(seed, 3));
                    off += (a.width / 2 + offset) * (side ? -1 : 1);
                }

                bool segment = i < n && pcg_target(c->segment);
                if (segment) {
                    b = pcg_section_at(&sections,
                        c->mode == AlongPoints ? arc->anchors[i + 1] : fminf(arc->total, d + step));
                }

                pcg_path_put(
                    ev, prod, elem, c, base, a, segment ? &b : NULL, i, id, off, 0, false, sides);
            }
        }
    }

    if (prod->joint) {
        for (int i = !arc->closed; i < arc->count; i++) {
            PcgSection a = pcg_section_at(&sections, arc->anchors[i]);
            uint64_t id = box_pcg_hash(elem->id, prod->index, 0x100000000ull + i);
            pcg_path_put(ev, prod, elem, c, base, a, NULL, i, id, c->inset, 0, true, false);
        }
    }

    for (int end = 0; c->caps && !arc->closed && end < 2; end++) {
        PcgSection a = pcg_section_at(&sections, end ? arc->total : 0);
        int count =
            (int)glm_clamp(roundf(GLM_PI * a.width / (2 * spacing)), 1, BOX_PCG_MAX_CANDIDATES);
        for (int i = 0; i < count; i++) {
            uint64_t id = box_pcg_hash(elem->id, prod->index, 0x200000000ull + 2 * i + end);
            int seed = (int)(id & 0x7fffffff);
            if (box_pcg_rand(seed, 1) >= c->chance) {
                continue;
            }

            float f = c->jitter.max ? glm_lerp(c->jitter.min, c->jitter.max, box_pcg_rand(seed, 2))
                                    : 0.5f;
            float angle = (end ? 1 : -1) * GLM_PI * (i + f) / count;
            float off = a.width / 2 + glm_lerp(c->offset.min, c->offset.max, box_pcg_rand(seed, 3));
            pcg_path_put(ev, prod, elem, c, base, a, NULL, i, id, off, angle, false, true);
        }
    }

    result = true;
done:
    return result;
}
