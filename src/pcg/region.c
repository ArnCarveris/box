/**
 * @file pcg/region.c
 * @brief The regions of the placement grammar: oriented rectangles and bands of the region of an
 * evaluation, and the productions that derive them, pcg.Band, pcg.Inset, pcg.Split and pcg.Lots,
 * the instances pcg.Along puts along their edges, and the terrain modifiers and areas pcg.Grade
 * and pcg.Stamp emit on them in the layout.
 */

#include "pcg.h"
#include "../terrain/tileset.h"
#include <math.h>

/** Meters beyond which a band has no end */
#define BOX_PCG_FAR (1e30)

/** Points of the outline of an ellipse */
#define BOX_PCG_ELLIPSE_POINTS (48)

/** Points of the line of a road at most */
#define BOX_PCG_ROAD_POINTS (512)

/** Salts of the values of a lot and of an instance along an edge */
#define BOX_PCG_SALT_LOT_WIDTH (21u)
#define BOX_PCG_SALT_LOT_DEPTH (22u)
#define BOX_PCG_SALT_ALONG (23u)

/** Mixed into the id of a terrain modifier or area a layout emits */
#define BOX_PCG_EMIT_KEY (0xE417ull)

void box_pcg_region_rect(
    box_pcg_region_t *out,
    const double c[2],
    const double u[2],
    const double v[2],
    double hu,
    double hv)
{
    int32_t i;
    *out = (box_pcg_region_t){ .kind = BOX_PCG_REGION_RECT, .c = { c[0], c[1] },
        .u = { u[0], u[1] }, .v = { v[0], v[1] }, .h = { hu, hv }, .to = BOX_PCG_FAR };
    for (i = 0; i < 2; i ++) {
        double e = fabs(u[i]) * hu + fabs(v[i]) * hv;
        out->bounds[i] = c[i] - e;
        out->bounds[i + 2] = c[i] + e;
    }
}

/** Get the signed distance to the rectangle of a region, negative inside.
 *
 * @param r The region
 * @param x Absolute X
 * @param z Absolute Z
 * @return The distance
 */
static double box_pcg_rect_distance(
    const box_pcg_region_t *r,
    double x,
    double z)
{
    double dx = x - r->c[0], dz = z - r->c[1];
    double ex = fabs(dx * r->u[0] + dz * r->u[1]) - r->h[0];
    double ez = fabs(dx * r->v[0] + dz * r->v[1]) - r->h[1];
    double ox = ex > 0 ? ex : 0, oz = ez > 0 ? ez : 0, in = ex > ez ? ex : ez;

    return sqrt(ox * ox + oz * oz) + (in < 0 ? in : 0);
}

double box_pcg_region_distance(
    const box_pcg_eval_t *ev,
    const box_pcg_region_t *r,
    double x,
    double z)
{
    double base = -BOX_PCG_FAR, result;
    if (r && r->kind == BOX_PCG_REGION_RECT) {
        base = box_pcg_rect_distance(r, x, z);
    } else if (ev->shape) {
        base = box_pcg_shape_distance(ev->shape, x, z);
    }

    result = base;
    if (r && (r->from != 0 || r->to < BOX_PCG_FAR)) {
        double t = -base, lo = r->from - t, hi = t - r->to;
        result = r->to < BOX_PCG_FAR && hi > lo ? hi : lo;
    }

    return result;
}

void box_pcg_region_bounds(
    const box_pcg_eval_t *ev,
    const box_pcg_region_t *r,
    double out[4])
{
    if (r && r->kind == BOX_PCG_REGION_RECT) {
        ecs_os_memcpy_n(out, r->bounds, double, 4);
    } else if (ev->shape) {
        ecs_os_memcpy_n(out, ev->shape->bounds, double, 4);
    } else {
        out[0] = out[1] = -1e300;
        out[2] = out[3] = 1e300;
    }
}

bool box_pcg_region_as_rect(
    const box_pcg_eval_t *ev,
    const box_pcg_region_t *r,
    box_pcg_region_t *out)
{
    double from = r ? r->from : 0;
    bool result = false;
    if (r && r->kind == BOX_PCG_REGION_RECT) {
        box_pcg_region_rect(out, r->c, r->u, r->v, r->h[0] - from, r->h[1] - from);
        result = true;
    } else if (ev->shape && ev->shape->d.kind == ShapeRectangle && ev->shape->d.width <= 0) {
        const TexAreaDistance *d = &ev->shape->d;
        double a = (double)d->angle * GLM_PI / 180.0;
        double c[2] = { d->x + (double)d->center[0], d->z + (double)d->center[1] };
        double u[2] = { cos(a), sin(a) }, v[2] = { -sin(a), cos(a) };
        box_pcg_region_rect(out, c, u, v, (double)d->half[0] - from,
            (double)d->half[1] - from);
        result = true;
    }

    return result && out->h[0] > 0 && out->h[1] > 0;
}

/** Get the region of an element, a band of the region of the evaluation for none.
 *
 * @param ev The evaluation
 * @param r The region of the element, NULL for that of the evaluation
 * @param out Receives the region
 */
static void box_pcg_region_of(
    const box_pcg_eval_t *ev,
    const box_pcg_region_t *r,
    box_pcg_region_t *out)
{
    if (r) {
        *out = *r;
    } else {
        *out = (box_pcg_region_t){ .kind = BOX_PCG_REGION_AREA, .to = BOX_PCG_FAR };
        box_pcg_region_bounds(ev, NULL, out->bounds);
    }
}

void box_pcg_band(
    box_pcg_eval_t *ev,
    const box_pcg_prod_t *prod,
    const box_pcg_elem_t *elem)
{
    box_pcg_region_t r;
    if (!elem->region) {
        goto done;
    }

    box_pcg_region_of(ev, elem->in, &r);
    double from = r.from + (prod->band[0] > 0 ? prod->band[0] : 0);
    double to = prod->band[1] > 0 ? r.from + prod->band[1] : BOX_PCG_FAR;
    r.to = to < r.to ? to : r.to;
    r.from = from;
    if (r.to <= r.from) {
        goto done;
    }

    box_pcg_elem_t child = { .id = box_pcg_hash(elem->id, (uint64_t)prod->index, 1),
        .region = true, .in = &r };
    box_pcg_hand(ev, prod, &prod->emit, &child);
done:
    return;
}

void box_pcg_inset(
    box_pcg_eval_t *ev,
    const box_pcg_prod_t *prod,
    const box_pcg_elem_t *elem)
{
    box_pcg_region_t r, rect;
    if (!elem->region) {
        goto done;
    }

    if (box_pcg_region_as_rect(ev, elem->in, &rect)) {
        double front = prod->inset[0] + prod->inset[1], back = prod->inset[0] + prod->inset[2];
        double side = prod->inset[0] + prod->inset[3];
        double hu = rect.h[0] - side, depth = 2.0 * rect.h[1] - front - back;
        double shift = 0.5 * (front - back);
        double c[2] = { rect.c[0] + rect.v[0] * shift, rect.c[1] + rect.v[1] * shift };
        if (hu <= 0 || depth <= 0) {
            goto done;
        }

        box_pcg_region_rect(&r, c, rect.u, rect.v, hu, 0.5 * depth);
    } else {
        box_pcg_region_of(ev, elem->in, &r);
        r.from += prod->inset[0];
        if (r.to <= r.from) {
            goto done;
        }
    }

    box_pcg_elem_t child = { .id = box_pcg_hash(elem->id, (uint64_t)prod->index, 1),
        .region = true, .in = &r };
    box_pcg_hand(ev, prod, &prod->emit, &child);
done:
    return;
}

void box_pcg_split(
    box_pcg_eval_t *ev,
    const box_pcg_prod_t *prod,
    const box_pcg_elem_t *elem)
{
    box_pcg_region_t rect, r;
    double fixed = 0, flex = 0, cursor = 0;
    int32_t k;
    if (!elem->region || !box_pcg_region_as_rect(ev, elem->in, &rect)) {
        goto done;
    }

    bool depth = prod->axis == AxisDepth;
    double total = 2.0 * (depth ? rect.h[1] : rect.h[0]);
    for (k = 0; k < prod->option_count; k ++) {
        fixed += prod->sizes[k] > 0 ? (double)prod->sizes[k] : 0.0;
        flex += prod->sizes[k] > 0 ? 0.0 : (double)prod->flexes[k];
    }

    double rest = total - fixed > 0 ? total - fixed : 0;
    for (k = 0; k < prod->option_count; k ++) {
        double len = prod->sizes[k] > 0 ? (double)prod->sizes[k] :
            flex > 0 ? rest * (double)prod->flexes[k] / flex : 0.0;
        if (cursor + len > total + 1e-6) {
            break;
        }

        double mid = -0.5 * total + cursor + 0.5 * len;
        const double *axis = depth ? rect.v : rect.u;
        double c[2] = { rect.c[0] + axis[0] * mid, rect.c[1] + axis[1] * mid };
        cursor += len;
        if (len <= 1e-6) {
            continue;
        }

        box_pcg_region_rect(&r, c, rect.u, rect.v, depth ? rect.h[0] : 0.5 * len,
            depth ? 0.5 * len : rect.h[1]);
        box_pcg_elem_t child = { .id = box_pcg_hash(elem->id, (uint64_t)prod->index,
            (uint64_t)k + 1), .region = true, .in = &r };
        box_pcg_hand(ev, prod, &prod->options[k], &child);
    }

done:
    return;
}

/** Add the corners of a rectangle to an outline: front left, front right, back right, back left.
 *
 * @param r The rectangle
 * @param out Receives x and z of each, appended
 */
static void box_pcg_rect_corners(
    const box_pcg_region_t *r,
    ecs_vec_t *out)
{
    static const double s[4][2] = { {-1, -1}, {1, -1}, {1, 1}, {-1, 1} };
    int32_t i;
    for (i = 0; i < 4; i ++) {
        double *p = ecs_vec_grow_t(NULL, out, double, 2);
        p[0] = r->c[0] + r->u[0] * r->h[0] * s[i][0] + r->v[0] * r->h[1] * s[i][1];
        p[1] = r->c[1] + r->u[1] * r->h[0] * s[i][0] + r->v[1] * r->h[1] * s[i][1];
    }
}

/** Get the outline of a region: the corners of a rectangle, the points of the polygon or line of
 * the shape of the evaluation, or points around its ellipse.
 *
 * @param ev The evaluation
 * @param in The region, NULL for that of the evaluation
 * @param out Receives x and z of each point, initialized
 * @param closed Receives whether the outline is closed
 * @param rect Receives whether it is the outline of a rectangle, its first edge the front
 * @param offset Receives the meters inside the outline where the region starts
 * @return Points
 */
static int32_t box_pcg_outline(
    const box_pcg_eval_t *ev,
    const box_pcg_region_t *in,
    ecs_vec_t *out,
    bool *closed,
    bool *rect,
    double *offset)
{
    box_pcg_region_t r;
    int32_t i;
    ecs_vec_init_t(NULL, out, double, 0);
    *closed = true;
    *rect = box_pcg_region_as_rect(ev, in, &r);
    *offset = 0;
    if (*rect) {
        box_pcg_rect_corners(&r, out);
    } else if (ev->shape && (!in || in->kind == BOX_PCG_REGION_AREA)) {
        const TexAreaDistance *d = &ev->shape->d;
        *offset = in ? in->from : 0;
        if (d->kind == ShapeEllipse) {
            double a = (double)d->angle * GLM_PI / 180.0, ca = cos(a), sa = sin(a);
            for (i = 0; i < BOX_PCG_ELLIPSE_POINTS; i ++) {
                double t = 2.0 * GLM_PI * (double)i / BOX_PCG_ELLIPSE_POINTS;
                double lx = (double)d->half[0] * cos(t), lz = (double)d->half[1] * sin(t);
                double *p = ecs_vec_grow_t(NULL, out, double, 2);
                p[0] = d->x + (double)d->center[0] + lx * ca - lz * sa;
                p[1] = d->z + (double)d->center[1] + lx * sa + lz * ca;
            }
        } else if (d->kind == ShapePolygon || d->kind == ShapePolyline) {
            const vec2 *v = ecs_vec_first_t(&d->points, vec2);
            *closed = d->kind == ShapePolygon;
            for (i = 0; i < ecs_vec_count(&d->points); i ++) {
                double *p = ecs_vec_grow_t(NULL, out, double, 2);
                p[0] = d->x + (double)v[i][0];
                p[1] = d->z + (double)v[i][1];
            }
        }
    }

    return ecs_vec_count(out) / 2;
}

/** Get the sign that turns the left normal of the edges of an outline into the side of its
 * inside: of the area it encloses, 1 for a line.
 *
 * @param p x and z of each point
 * @param n Points
 * @param closed Whether the outline is closed
 * @return 1 or -1
 */
static double box_pcg_outline_side(
    const double *p,
    int32_t n,
    bool closed)
{
    double area = 0;
    int32_t i;
    for (i = 0; closed && i < n; i ++) {
        const double *a = &p[i * 2], *b = &p[((i + 1) % n) * 2];
        area += a[0] * b[1] - b[0] * a[1];
    }

    return area < 0 ? -1.0 : 1.0;
}

/** A line along which lots run: a road or an edge of the region */
typedef struct box_pcg_road_t {
    ecs_vec_t points;          /**< x and z of each point */
    double half;               /**< Half the width of the road */
    box_pcg_shape_t band;      /**< The band of the road, invalid for a line without width */
} box_pcg_road_t;

/** Measure a road of a pcg.Lots: the line of its path and the band of its width.
 *
 * @param world The world
 * @param e The road entity
 * @param out Receives the road
 * @return Whether it has a line
 */
static bool box_pcg_road_init(
    const ecs_world_t *world,
    ecs_entity_t e,
    box_pcg_road_t *out)
{
    static const double origin[3] = {0, 0, 0};
    const TerrainArea *ta = ecs_id(TerrainArea) && ecs_is_alive(world, e) ?
        ecs_get(world, e, TerrainArea) : NULL;
    ecs_entity_t shape = ta && ta->shape ? ta->shape : e;
    float width = ta && isfinite(ta->width) && ta->width > 0 ? ta->width : 0.0f;
    ecs_vec_t line = {0};
    int32_t i, n = ecs_is_alive(world, shape) ?
        box_terrain_shape_profile(world, shape, origin, BOX_PCG_ROAD_POINTS, &line) : 0;
    const double *p = ecs_vec_first(&line);
    ecs_os_memset_t(out, 0, box_pcg_road_t);
    ecs_vec_init_t(NULL, &out->points, double, n * 2);
    for (i = 0; i < n; i ++) {
        double *q = ecs_vec_grow_t(NULL, &out->points, double, 2);
        q[0] = p[i * 3];
        q[1] = p[i * 3 + 1];
    }

    ecs_vec_fini_t(NULL, &line, double);
    out->half = 0.5 * (double)width;
    if (width > 0) {
        box_pcg_shape_init(world, shape, width, &out->band);
    }

    return n > 1;
}

/** Free a road.
 *
 * @param r The road
 */
static void box_pcg_road_fini(
    box_pcg_road_t *r)
{
    ecs_vec_fini_t(NULL, &r->points, double);
    box_pcg_shape_fini(&r->band);
}

/** Get the point of a line at a distance along it and its left normal there.
 *
 * @param p x and z of each point
 * @param len Distance of each point from the first along the line
 * @param n Points
 * @param d The distance
 * @param out Receives x and z
 * @param normal Receives the unit left normal
 */
static void box_pcg_line_at(
    const double *p,
    const double *len,
    int32_t n,
    double d,
    double out[2],
    double normal[2])
{
    int32_t i = 0;
    while (i + 2 < n && len[i + 1] < d) {
        i ++;
    }

    double seg = len[i + 1] - len[i], t = seg > 1e-12 ? (d - len[i]) / seg : 0.0;
    double tx = p[i * 2 + 2] - p[i * 2], tz = p[i * 2 + 3] - p[i * 2 + 1];
    double l = sqrt(tx * tx + tz * tz);
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    out[0] = p[i * 2] + tx * t;
    out[1] = p[i * 2 + 1] + tz * t;
    normal[0] = l > 1e-12 ? -tz / l : 0;
    normal[1] = l > 1e-12 ? tx / l : 1;
}

/** Check whether two rectangles overlap, by the axes of both.
 *
 * @param a The first rectangle
 * @param b The second rectangle
 * @return Whether they overlap by more than a millimeter
 */
static bool box_pcg_rects_overlap(
    const box_pcg_region_t *a,
    const box_pcg_region_t *b)
{
    const double *axes[4] = { a->u, a->v, b->u, b->v };
    double d[2] = { b->c[0] - a->c[0], b->c[1] - a->c[1] };
    bool result = true;
    int32_t i;
    for (i = 0; i < 4 && result; i ++) {
        const double *l = axes[i];
        double ra = a->h[0] * fabs(a->u[0] * l[0] + a->u[1] * l[1]) +
            a->h[1] * fabs(a->v[0] * l[0] + a->v[1] * l[1]);
        double rb = b->h[0] * fabs(b->u[0] * l[0] + b->u[1] * l[1]) +
            b->h[1] * fabs(b->v[0] * l[0] + b->v[1] * l[1]);
        result = fabs(d[0] * l[0] + d[1] * l[1]) < ra + rb - 1e-3;
    }

    return result;
}

/** Check whether a lot lies inside the region it is cut from and off the bands of the roads.
 *
 * @param ev The evaluation
 * @param in The region
 * @param lot The lot
 * @param roads The roads
 * @param count Roads
 * @return Whether it does
 */
static bool box_pcg_lot_fits(
    const box_pcg_eval_t *ev,
    const box_pcg_region_t *in,
    const box_pcg_region_t *lot,
    const box_pcg_road_t *roads,
    int32_t count)
{
    bool result = true;
    int32_t i, k;
    for (i = 0; i < 9 && result; i ++) {
        double su = (double)(i % 3) - 1.0, sv = (double)(i / 3) - 1.0;
        double x = lot->c[0] + lot->u[0] * lot->h[0] * su + lot->v[0] * lot->h[1] * sv;
        double z = lot->c[1] + lot->u[1] * lot->h[0] * su + lot->v[1] * lot->h[1] * sv;
        result = box_pcg_region_distance(ev, in, x, z) <= 1e-3;
        for (k = 0; k < count && result; k ++) {
            result = !roads[k].band.valid ||
                box_pcg_shape_distance(&roads[k].band, x, z) >= -1e-3;
        }
    }

    return result;
}

/** Cut the lots along one side of a line.
 *
 * @param ev The evaluation
 * @param prod The lots
 * @param elem The region they are cut from
 * @param line The line
 * @param index Index of the line among the roads
 * @param side 1 for the left of the line, -1 for its right
 * @param roads Every road, which lots stay off
 * @param count Roads
 * @param lots The lots kept so far, appended
 * @param ids The id of each lot, appended
 */
static void box_pcg_lots_side(
    const box_pcg_eval_t *ev,
    const box_pcg_prod_t *prod,
    const box_pcg_elem_t *elem,
    const box_pcg_road_t *line,
    int32_t index,
    double side,
    const box_pcg_road_t *roads,
    int32_t count,
    ecs_vec_t *lots,
    ecs_vec_t *ids)
{
    const double *p = ecs_vec_first(&line->points);
    int32_t n = ecs_vec_count(&line->points) / 2, i, k;
    double *len = ecs_os_malloc_n(double, n), cursor = 0, offset = line->half + prod->setback;
    double gap = prod->gap > 0 ? (double)prod->gap : 0.0;
    for (i = 0; i < n; i ++) {
        len[i] = i ? len[i - 1] + hypot(p[i * 2] - p[i * 2 - 2], p[i * 2 + 1] - p[i * 2 - 1]) :
            0.0;
    }

    double total = len[n - 1];
    for (k = 0; ecs_vec_count(lots) < BOX_PCG_LOTS_MAX; k ++) {
        uint64_t key = ((uint64_t)(uint32_t)index << 40) | ((uint64_t)(side > 0) << 39) |
            (uint64_t)(uint32_t)k;
        box_pcg_elem_t lot = { .id = box_pcg_hash(elem->id, (uint64_t)prod->index, key) };
        double w = (double)prod->lot_width.min + (double)(prod->lot_width.max -
            prod->lot_width.min) * box_pcg_random(&lot, BOX_PCG_SALT_LOT_WIDTH);
        double d = (double)prod->lot_depth.min + (double)(prod->lot_depth.max -
            prod->lot_depth.min) * box_pcg_random(&lot, BOX_PCG_SALT_LOT_DEPTH);
        double a[2], b[2], na[2], nb[2];
        if (!(w > 0.1) || !(d > 0.1) || cursor + w > total + 1e-6) {
            break;
        }

        box_pcg_line_at(p, len, n, cursor, a, na);
        box_pcg_line_at(p, len, n, cursor + w, b, nb);
        cursor += w + gap;
        a[0] += na[0] * offset * side;
        a[1] += na[1] * offset * side;
        b[0] += nb[0] * offset * side;
        b[1] += nb[1] * offset * side;
        double ux = b[0] - a[0], uz = b[1] - a[1], chord = sqrt(ux * ux + uz * uz);
        if (chord < 0.5 * w) {
            continue;
        }

        double u[2] = { ux / chord, uz / chord }, v[2] = { -u[1] * side, u[0] * side };
        double c[2] = { 0.5 * (a[0] + b[0]) + v[0] * 0.5 * d,
            0.5 * (a[1] + b[1]) + v[1] * 0.5 * d };
        box_pcg_region_t r;
        box_pcg_region_rect(&r, c, u, v, 0.5 * chord, 0.5 * d);
        const box_pcg_region_t *kept = ecs_vec_first_t(lots, box_pcg_region_t);
        bool clear = box_pcg_lot_fits(ev, elem->in, &r, roads, count);
        for (i = 0; i < ecs_vec_count(lots) && clear; i ++) {
            clear = !box_pcg_rects_overlap(&kept[i], &r);
        }

        if (clear) {
            *ecs_vec_append_t(NULL, lots, box_pcg_region_t) = r;
            *ecs_vec_append_t(NULL, ids, uint64_t) = lot.id;
        }
    }

    ecs_os_free(len);
}

void box_pcg_lots(
    box_pcg_eval_t *ev,
    const box_pcg_prod_t *prod,
    const box_pcg_elem_t *elem)
{
    box_pcg_road_t roads[BOX_PCG_ROADS], edge;
    ecs_vec_t lots, ids;
    int32_t i, count = 0;
    if (!elem->region || !(elem->in || ev->shape)) {
        goto done;
    }

    for (i = 0; i < prod->road_count; i ++) {
        if (box_pcg_road_init(ev->world, prod->roads[i], &roads[count])) {
            count ++;
        } else {
            box_pcg_road_fini(&roads[count]);
        }
    }

    ecs_vec_init_t(NULL, &lots, box_pcg_region_t, 0);
    ecs_vec_init_t(NULL, &ids, uint64_t, 0);
    for (i = 0; i < count; i ++) {
        box_pcg_lots_side(ev, prod, elem, &roads[i], i, 1.0, roads, count, &lots, &ids);
        box_pcg_lots_side(ev, prod, elem, &roads[i], i, -1.0, roads, count, &lots, &ids);
    }

    if (!prod->road_count) {
        bool closed, rect;
        double offset;
        ecs_os_memset_t(&edge, 0, box_pcg_road_t);
        int32_t n = box_pcg_outline(ev, elem->in, &edge.points, &closed, &rect, &offset);
        if (n > 1 && closed) {
            double *p = ecs_vec_grow_t(NULL, &edge.points, double, 2);
            p[0] = ecs_vec_first_t(&edge.points, double)[0];
            p[1] = ecs_vec_first_t(&edge.points, double)[1];
        }

        edge.half = offset;
        if (n > 1) {
            box_pcg_lots_side(ev, prod, elem, &edge, 0, 1.0, NULL, 0, &lots, &ids);
            box_pcg_lots_side(ev, prod, elem, &edge, 0, -1.0, NULL, 0, &lots, &ids);
        }

        box_pcg_road_fini(&edge);
    }

    const box_pcg_region_t *r = ecs_vec_first_t(&lots, box_pcg_region_t);
    const uint64_t *id = ecs_vec_first_t(&ids, uint64_t);
    for (i = 0; i < ecs_vec_count(&lots); i ++) {
        box_pcg_elem_t child = { .id = id[i], .region = true, .in = &r[i] };
        box_pcg_hand(ev, prod, &prod->emit, &child);
    }

    for (i = 0; i < count; i ++) {
        box_pcg_road_fini(&roads[i]);
    }

    ecs_vec_fini_t(NULL, &lots, box_pcg_region_t);
    ecs_vec_fini_t(NULL, &ids, uint64_t);
done:
    return;
}

/** Pick an item of an along by weight among those of a length, any length when it is negative.
 *
 * @param prod The along
 * @param elem The instance, whose random value picks
 * @param length The length
 * @return Index of the item, -1 for none
 */
static int32_t box_pcg_along_pick(
    const box_pcg_prod_t *prod,
    const box_pcg_elem_t *elem,
    float length)
{
    const PcgItem *items = prod->place.items;
    float total = 0, r;
    int32_t result = -1, i;
    for (i = 0; i < BOX_PCG_ALONG_ITEMS; i ++) {
        if (items[i].prefab && (length < 0 || prod->lengths[i] == length)) {
            total += items[i].weight;
        }
    }

    r = (float)box_pcg_random(elem, BOX_PCG_SALT_ALONG) * total;
    for (i = 0; i < BOX_PCG_ALONG_ITEMS && total > 0; i ++) {
        if (!items[i].prefab || (length >= 0 && prod->lengths[i] != length)) {
            continue;
        }

        result = i;
        r -= items[i].weight;
        if (r < 0) {
            break;
        }
    }

    return result;
}

/** Place an instance of an along at a point of an edge.
 *
 * @param ev The evaluation
 * @param prod The along
 * @param elem The region
 * @param key Key of the instance in the region
 * @param item Item, -1 for the joint
 * @param x Absolute X on the edge
 * @param z Absolute Z on the edge
 * @param inward Unit normal of the edge into the region
 * @param offset Meters into the region
 * @param stretch Scale along X
 */
static void box_pcg_along_put(
    box_pcg_eval_t *ev,
    const box_pcg_prod_t *prod,
    const box_pcg_elem_t *elem,
    uint64_t key,
    int32_t item,
    double x,
    double z,
    const double inward[2],
    double offset,
    double stretch)
{
    box_pcg_elem_t inst = { .id = box_pcg_hash(elem->id, (uint64_t)prod->index, key),
        .x = x + inward[0] * offset, .z = z + inward[1] * offset, .in = elem->in };
    double f[2] = { prod->along_inside ? inward[0] : -inward[0],
        prod->along_inside ? inward[1] : -inward[1] };
    ecs_entity_t prefab = item >= 0 ? prod->place.items[item].prefab : prod->joint;
    uint64_t kinds = item >= 0 ? prod->place.item_kinds[item] : prod->joint_kinds;
    box_pcg_put(ev, prod, &inst, prefab, item, kinds, (float)atan2(f[0], f[1]),
        (float)stretch);
}

/** Put the items of an along on an edge by its mode.
 *
 * @param ev The evaluation
 * @param prod The along
 * @param elem The region
 * @param edge Index of the edge
 * @param a Start of the edge
 * @param b End of the edge
 * @param inward Unit normal of the edge into the region
 * @param offset Meters into the region
 */
static void box_pcg_along_edge(
    box_pcg_eval_t *ev,
    const box_pcg_prod_t *prod,
    const box_pcg_elem_t *elem,
    int32_t edge,
    const double *a,
    const double *b,
    const double inward[2],
    double offset)
{
    double tx = b[0] - a[0], tz = b[1] - a[1], len = sqrt(tx * tx + tz * tz);
    double t[2] = { len > 1e-9 ? tx / len : 1, len > 1e-9 ? tz / len : 0 };
    float lengths[BOX_PCG_ALONG_ITEMS];
    int32_t kinds = 0, i, j, k, count = 0;
    if (len < 1e-6 || prod->along_mode == AlongPoints) {
        goto done;
    }

    if (prod->along_mode == AlongSpacing) {
        double step = prod->along_spacing > 0 ? (double)prod->along_spacing : 2.0;
        int32_t n = (int32_t)floor(len / step + 0.5);
        n = n < 1 ? 1 : n > BOX_PCG_ALONG_STEPS ? BOX_PCG_ALONG_STEPS : n;
        step = len / (double)n;
        for (k = 0; k < n; k ++) {
            uint64_t key = ((uint64_t)(uint32_t)edge << 24 | (uint64_t)(uint32_t)k) * 4 + 1;
            box_pcg_elem_t pick = { .id = box_pcg_hash(elem->id, (uint64_t)prod->index, key) };
            int32_t item = box_pcg_along_pick(prod, &pick, -1.0f);
            double d = ((double)k + 0.5) * step;
            if (item >= 0) {
                box_pcg_along_put(ev, prod, elem, key, item, a[0] + t[0] * d, a[1] + t[1] * d,
                    inward, offset, 1.0);
            }
        }

        goto done;
    }

    for (i = 0; i < BOX_PCG_ALONG_ITEMS; i ++) {
        float l = prod->lengths[i];
        bool seen = false;
        if (!prod->place.items[i].prefab || !(l > 0) || !isfinite(l)) {
            continue;
        }

        for (j = 0; j < kinds; j ++) {
            seen |= lengths[j] == l;
        }

        if (!seen) {
            lengths[kinds ++] = l;
        }
    }

    for (i = 1; i < kinds; i ++) {
        for (j = i; j > 0 && lengths[j] > lengths[j - 1]; j --) {
            float s = lengths[j];
            lengths[j] = lengths[j - 1];
            lengths[j - 1] = s;
        }
    }

    float seq[256];
    double sum = 0;
    for (i = 0; i < kinds; i ++) {
        while (len - sum >= (double)lengths[i] - 1e-4 && count < 255) {
            seq[count ++] = lengths[i];
            sum += (double)lengths[i];
        }
    }

    if (kinds && count < 255 && (count == 0 || fabs(len / sum - 1.0) >
        fabs(len / (sum + (double)lengths[kinds - 1]) - 1.0)))
    {
        seq[count ++] = lengths[kinds - 1];
        sum += (double)lengths[kinds - 1];
    }

    double stretch = sum > 0 ? len / sum : 1.0, cursor = 0;
    for (k = 0; k < count; k ++) {
        uint64_t key = ((uint64_t)(uint32_t)edge << 24 | (uint64_t)(uint32_t)k) * 4 + 1;
        box_pcg_elem_t pick = { .id = box_pcg_hash(elem->id, (uint64_t)prod->index, key) };
        int32_t item = box_pcg_along_pick(prod, &pick, seq[k]);
        double d = cursor + 0.5 * (double)seq[k] * stretch;
        cursor += (double)seq[k] * stretch;
        if (item >= 0) {
            box_pcg_along_put(ev, prod, elem, key, item, a[0] + t[0] * d, a[1] + t[1] * d,
                inward, offset, stretch);
        }
    }

done:
    return;
}

void box_pcg_edges(
    box_pcg_eval_t *ev,
    const box_pcg_prod_t *prod,
    const box_pcg_elem_t *elem)
{
    ecs_vec_t pts;
    bool closed, rect;
    double offset;
    int32_t i;
    if (!elem->region) {
        goto done;
    }

    int32_t n = box_pcg_outline(ev, elem->in, &pts, &closed, &rect, &offset);
    const double *p = ecs_vec_first(&pts);
    double side = box_pcg_outline_side(p, n, closed);
    offset += (double)prod->along_inset;
    for (i = 0; i + 1 < n || (closed && i < n && n > 2); i ++) {
        const double *a = &p[i * 2], *b = &p[((i + 1) % n) * 2];
        double tx = b[0] - a[0], tz = b[1] - a[1], l = sqrt(tx * tx + tz * tz);
        double inward[2] = { l > 1e-9 ? -tz / l * side : 0, l > 1e-9 ? tx / l * side : 1 };
        if (!(rect && prod->open_front && i == 0)) {
            box_pcg_along_edge(ev, prod, elem, i, a, b, inward, offset);
        }
    }

    for (i = 0; prod->joint && i < n; i ++) {
        bool inner = closed || (i > 0 && i < n - 1);
        if (!inner || (rect && prod->open_front && (i == 0 || i == 1))) {
            continue;
        }

        const double *prev = &p[((i + n - 1) % n) * 2], *cur = &p[i * 2];
        const double *next = &p[((i + 1) % n) * 2];
        double ax = cur[0] - prev[0], az = cur[1] - prev[1], la = sqrt(ax * ax + az * az);
        double bx = next[0] - cur[0], bz = next[1] - cur[1], lb = sqrt(bx * bx + bz * bz);
        double na[2] = { la > 1e-9 ? -az / la * side : 0, la > 1e-9 ? ax / la * side : 0 };
        double nb[2] = { lb > 1e-9 ? -bz / lb * side : 0, lb > 1e-9 ? bx / lb * side : 0 };
        double nx = na[0] + nb[0], nz = na[1] + nb[1], nl = sqrt(nx * nx + nz * nz);
        double dot = na[0] * nb[0] + na[1] * nb[1];
        double inward[2] = { nl > 1e-9 ? nx / nl : 0, nl > 1e-9 ? nz / nl : 1 };
        double corner = offset * nl / (1.0 + dot > 0.2 ? 1.0 + dot : 0.2);
        uint64_t key = (uint64_t)(uint32_t)i * 4 + 2;
        box_pcg_along_put(ev, prod, elem, key, -1, cur[0], cur[1], inward, corner, 1.0);
    }

    ecs_vec_fini_t(NULL, &pts, double);
done:
    return;
}

void box_pcg_emit_terrain(
    box_pcg_eval_t *ev,
    const box_pcg_prod_t *prod,
    const box_pcg_elem_t *elem)
{
    bool stamp = prod->op == BoxPcgStamp;
    double grow = stamp ? (double)prod->stamp.grow : (double)prod->grade.grow;
    double radius = stamp ? (double)prod->stamp.radius : (double)prod->grade.radius;
    box_pcg_emitted_t e = { .id = box_pcg_hash(elem->id, (uint64_t)prod->index,
        BOX_PCG_EMIT_KEY), .prod = prod };
    box_pcg_region_t rect;
    int32_t gate = ev->gate;
    if (!ev->emits) {
        goto done;
    }

    if (!elem->region) {
        e.shape = 1;
        e.x = elem->x;
        e.z = elem->z;
        e.size[0] = e.size[1] = radius + grow;
    } else if (box_pcg_region_as_rect(ev, elem->in, &rect)) {
        e.x = rect.c[0];
        e.z = rect.c[1];
        e.yaw = atan2(-rect.u[1], rect.u[0]);
        e.size[0] = 2.0 * (rect.h[0] + grow);
        e.size[1] = 2.0 * (rect.h[1] + grow);
    } else if (!elem->in && ev->shape && ev->shape_entity) {
        e.shape = 2;
        e.x = 0.5 * (ev->shape->bounds[0] + ev->shape->bounds[2]);
        e.z = 0.5 * (ev->shape->bounds[1] + ev->shape->bounds[3]);
    } else {
        goto done;
    }

    if (e.size[0] < 0 || e.size[1] < 0 || (e.shape != 2 && (!(e.size[0] > 0) ||
        !(e.size[1] > 0))))
    {
        goto done;
    }

    if (prod->has_when) {
        box_pcg_elem_t at = *elem;
        box_pcg_sample_t g;
        at.x = e.x;
        at.z = e.z;
        if (!box_pcg_keep_at(ev, prod, &at, &g)) {
            goto done;
        }
    }

    if (ev->gates && ev->gate < 0 && !stamp && prod->grade.op == ModifierFlatten &&
        prod->grade.target == TargetGround)
    {
        box_pcg_gate_add(ev, box_pcg_hash(elem->id, (uint64_t)prod->index, BOX_PCG_GATE_KEY),
            e.x, e.z, NULL, 1.0f, 0.0f);
    }

    e.gate = ev->gate;
    *ecs_vec_append_t(NULL, ev->emits, box_pcg_emitted_t) = e;
done:
    ev->gate = gate;
}
