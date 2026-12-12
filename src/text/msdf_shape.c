/**
 * @file text/msdf_shape.c
 * @brief Outlines for multi channel signed distance fields: contours built from lines, quadratic
 * and cubic curves, oriented by the nonzero fill and with their edges colored so that two
 * channels meet at every corner, after msdfgen.
 */

#include "msdf_internal.h"
#include <math.h>
#include <stdlib.h>

/** Channel bit of red */
#define BOX_MSDF_RED (1)

/** Channel bit of green */
#define BOX_MSDF_GREEN (2)

/** Channel bit of blue */
#define BOX_MSDF_BLUE (4)

/** Channels of yellow, red and green */
#define BOX_MSDF_YELLOW (3)

/** Channels of magenta, red and blue */
#define BOX_MSDF_MAGENTA (5)

/** Channels of cyan, green and blue */
#define BOX_MSDF_CYAN (6)

/** Every channel */
#define BOX_MSDF_WHITE (7)

/** Sine of 3 radians: two edges that turn by more than this meet at a corner */
#define BOX_MSDF_CORNER (0.14112000805986721)

/** Quadratic curves a cubic curve is approximated by */
#define BOX_MSDF_CUBIC_SPLIT (4)

/** Dot product of the directions at a vertex below which, minus one, the vertex is a cusp
 * (msdfgen's MSDFGEN_CORNER_DOT_EPSILON) */
#define BOX_MSDF_CUSP_DOT (0.000001)

/** Overshoot of the turn that pushes the curves of a cusp apart (msdfgen) */
#define BOX_MSDF_DECONVERGE (1.11111111111111111)

void box_msdf_shape_init(
    box_msdf_shape_t *shape)
{
    ecs_os_memset_t(shape, 0, box_msdf_shape_t);
    ecs_vec_init_t(NULL, &shape->edges, box_msdf_edge_t, 0);
    ecs_vec_init_t(NULL, &shape->contours, int32_t, 0);
}

void box_msdf_shape_fini(
    box_msdf_shape_t *shape)
{
    ecs_vec_fini_t(NULL, &shape->edges, box_msdf_edge_t);
    ecs_vec_fini_t(NULL, &shape->contours, int32_t);
}

/** Append an edge to the contour being built.
 *
 * @param shape The shape
 * @param edge The edge
 */
static void box_msdf_push(
    box_msdf_shape_t *shape,
    const box_msdf_edge_t *edge)
{
    *ecs_vec_append_t(NULL, &shape->edges, box_msdf_edge_t) = *edge;
    *ecs_vec_last_t(&shape->contours, int32_t) += 1;
    shape->pen = edge->p[2];
}

void box_msdf_line_to(
    box_msdf_shape_t *shape,
    double x,
    double y)
{
    box_msdf_point_t end = { x, y };
    if (!shape->open || (end.x == shape->pen.x && end.y == shape->pen.y)) {
        goto done;
    }

    box_msdf_edge_t edge = {
        .p = { shape->pen, box_msdf_mix(shape->pen, end, 0.5), end },
        .degree = 1,
        .color = BOX_MSDF_WHITE
    };
    box_msdf_push(shape, &edge);
done:
    return;
}

void box_msdf_quad_to(
    box_msdf_shape_t *shape,
    double cx,
    double cy,
    double x,
    double y)
{
    box_msdf_point_t c = { cx, cy }, end = { x, y };
    bool flat = (c.x == shape->pen.x && c.y == shape->pen.y) || (c.x == x && c.y == y);
    if (!shape->open || (end.x == shape->pen.x && end.y == shape->pen.y)) {
        goto done;
    }

    if (flat || fabs(box_msdf_cross(box_msdf_sub(c, shape->pen),
        box_msdf_sub(end, shape->pen))) < 1e-9)
    {
        box_msdf_line_to(shape, x, y);
        goto done;
    }

    box_msdf_edge_t edge = {
        .p = { shape->pen, c, end },
        .degree = 2,
        .color = BOX_MSDF_WHITE
    };
    box_msdf_push(shape, &edge);
done:
    return;
}

/** Point of a cubic curve at a parameter.
 *
 * @param p The four points of the curve
 * @param t The parameter
 * @return The point
 */
static box_msdf_point_t box_msdf_cubic_at(
    const box_msdf_point_t *p,
    double t)
{
    double s = 1.0 - t;
    double a = s * s * s, b = 3.0 * s * s * t, c = 3.0 * s * t * t, d = t * t * t;

    return (box_msdf_point_t){
        a * p[0].x + b * p[1].x + c * p[2].x + d * p[3].x,
        a * p[0].y + b * p[1].y + c * p[2].y + d * p[3].y
    };
}

/** Tangent of a cubic curve at a parameter.
 *
 * @param p The four points of the curve
 * @param t The parameter
 * @return The derivative
 */
static box_msdf_point_t box_msdf_cubic_tangent(
    const box_msdf_point_t *p,
    double t)
{
    double s = 1.0 - t;
    double a = 3.0 * s * s, b = 6.0 * s * t, c = 3.0 * t * t;

    return (box_msdf_point_t){
        a * (p[1].x - p[0].x) + b * (p[2].x - p[1].x) + c * (p[3].x - p[2].x),
        a * (p[1].y - p[0].y) + b * (p[2].y - p[1].y) + c * (p[3].y - p[2].y)
    };
}

void box_msdf_cubic_to(
    box_msdf_shape_t *shape,
    double c1x,
    double c1y,
    double c2x,
    double c2y,
    double x,
    double y)
{
    box_msdf_point_t p[4] = { shape->pen, { c1x, c1y }, { c2x, c2y }, { x, y } };
    int32_t i;
    for (i = 0; i < BOX_MSDF_CUBIC_SPLIT; i ++) {
        double t0 = (double)i / BOX_MSDF_CUBIC_SPLIT;
        double t1 = (double)(i + 1) / BOX_MSDF_CUBIC_SPLIT;
        double h = (t1 - t0) / 3.0;
        box_msdf_point_t a = box_msdf_cubic_at(p, t0), d = box_msdf_cubic_at(p, t1);
        box_msdf_point_t da = box_msdf_cubic_tangent(p, t0), dd = box_msdf_cubic_tangent(p, t1);
        box_msdf_point_t b = { a.x + da.x * h, a.y + da.y * h };
        box_msdf_point_t c = { d.x - dd.x * h, d.y - dd.y * h };
        double cx = (3.0 * (b.x + c.x) - a.x - d.x) * 0.25;
        double cy = (3.0 * (b.y + c.y) - a.y - d.y) * 0.25;
        if (i == BOX_MSDF_CUBIC_SPLIT - 1) {
            d = p[3];
        }

        box_msdf_quad_to(shape, cx, cy, d.x, d.y);
    }
}

/** Pick the next color of an edge, never the banned one.
 *
 * @param color The current color
 * @param seed The state of the choice
 * @param banned Color that must not come next, 0 for none
 * @return The next color
 */
static int32_t box_msdf_switch(
    int32_t color,
    uint64_t *seed,
    int32_t banned)
{
    static const int32_t start[3] = { BOX_MSDF_CYAN, BOX_MSDF_MAGENTA, BOX_MSDF_YELLOW };
    int32_t combined = color & banned;
    int32_t result;
    if (combined == BOX_MSDF_RED || combined == BOX_MSDF_GREEN || combined == BOX_MSDF_BLUE) {
        result = combined ^ BOX_MSDF_WHITE;
    } else if (color == 0 || color == BOX_MSDF_WHITE) {
        result = start[*seed % 3];
        *seed /= 3;
    } else {
        int32_t shifted = color << (1 + (int32_t)(*seed & 1));
        result = (shifted | shifted >> 3) & BOX_MSDF_WHITE;
        *seed >>= 1;
    }

    return result;
}

/** Split an edge into three parts of equal parameter range.
 *
 * @param e The edge
 * @param out Receives the parts
 */
static void box_msdf_thirds(
    const box_msdf_edge_t *e,
    box_msdf_edge_t *out)
{
    int32_t i;
    for (i = 0; i < 3; i ++) {
        double t0 = (double)i / 3.0, t1 = (double)(i + 1) / 3.0;
        out[i] = *e;
        out[i].p[0] = box_msdf_at(e, t0);
        out[i].p[2] = box_msdf_at(e, t1);
        out[i].p[1] = box_msdf_mix(out[i].p[0], out[i].p[2], 0.5);
        if (e->degree == 2) {
            out[i].p[1] = box_msdf_mix(box_msdf_mix(e->p[0], e->p[1], t1),
                box_msdf_mix(e->p[1], e->p[2], t1), t0);
        }
    }
}

/** Color a contour with one corner: the edges around it take three colors, an edge or two are
 * split in thirds first.
 *
 * @param shape The shape, the contour is its last
 * @param first Index of the first edge of the contour
 * @param corner Index of the corner edge in the contour
 * @param seed The state of the color choice
 */
static void box_msdf_teardrop(
    box_msdf_shape_t *shape,
    int32_t first,
    int32_t corner,
    uint64_t *seed)
{
    int32_t colors[3] = { BOX_MSDF_WHITE, BOX_MSDF_WHITE, BOX_MSDF_WHITE };
    int32_t i, count = ecs_vec_count(&shape->edges) - first;
    box_msdf_edge_t *edges = ecs_vec_get_t(&shape->edges, box_msdf_edge_t, first);
    box_msdf_edge_t parts[6];
    colors[0] = box_msdf_switch(colors[0], seed, 0);
    colors[2] = box_msdf_switch(colors[0], seed, 0);
    if (count >= 3) {
        for (i = 0; i < count; i ++) {
            int32_t third = (int32_t)(3.0 + 2.875 * i / (count - 1) - 1.4375 + 0.5) - 3;
            edges[(corner + i) % count].color = colors[1 + third];
        }

        goto done;
    }

    box_msdf_thirds(&edges[0], &parts[corner ? 3 : 0]);
    if (count == 2) {
        box_msdf_thirds(&edges[1], &parts[corner ? 0 : 3]);
        for (i = 0; i < 6; i ++) {
            parts[i].color = colors[i / 2];
        }
    } else {
        for (i = 0; i < 3; i ++) {
            parts[i].color = colors[i];
        }
    }

    ecs_vec_set_count_t(NULL, &shape->edges, box_msdf_edge_t, first);
    for (i = 0; i < count * 3; i ++) {
        *ecs_vec_append_t(NULL, &shape->edges, box_msdf_edge_t) = parts[i];
    }

    *ecs_vec_last_t(&shape->contours, int32_t) = count * 3;
done:
    return;
}

/** Color the edges of the last contour so that two channels meet at every corner.
 *
 * @param shape The shape
 * @param seed The state of the color choice
 */
static void box_msdf_color_contour(
    box_msdf_shape_t *shape,
    uint64_t *seed)
{
    int32_t count = *ecs_vec_last_t(&shape->contours, int32_t);
    int32_t first = ecs_vec_count(&shape->edges) - count;
    box_msdf_edge_t *edges = ecs_vec_get_t(&shape->edges, box_msdf_edge_t, first);
    ecs_vec_t corners;
    int32_t i, spline = 0;
    ecs_vec_init_t(NULL, &corners, int32_t, 0);
    box_msdf_point_t prev = box_msdf_normalize(box_msdf_direction(&edges[count - 1], 1.0));
    for (i = 0; i < count; i ++) {
        box_msdf_point_t dir = box_msdf_normalize(box_msdf_direction(&edges[i], 0.0));
        if (box_msdf_dot(prev, dir) <= 0.0 || fabs(box_msdf_cross(prev, dir)) > BOX_MSDF_CORNER) {
            *ecs_vec_append_t(NULL, &corners, int32_t) = i;
        }

        prev = box_msdf_normalize(box_msdf_direction(&edges[i], 1.0));
    }

    int32_t corner_count = ecs_vec_count(&corners);
    int32_t *c = ecs_vec_first(&corners);
    if (corner_count == 1) {
        box_msdf_teardrop(shape, first, c[0], seed);
    } else if (corner_count > 1) {
        int32_t color = box_msdf_switch(BOX_MSDF_WHITE, seed, 0);
        int32_t initial = color;
        for (i = 0; i < count; i ++) {
            int32_t index = (c[0] + i) % count;
            if (spline + 1 < corner_count && c[spline + 1] == index) {
                spline ++;
                color = box_msdf_switch(color, seed,
                    spline == corner_count - 1 ? initial : 0);
            }

            edges[index].color = color;
        }
    }

    ecs_vec_fini_t(NULL, &corners, int32_t);
}

/** Order two edges that leave a corner in opposite directions, after msdfgen's
 * convergentCurveOrdering: the sign of the cross product of the points of both edges at the
 * same small distance from the corner.
 *
 * @param a The edge that ends at the corner
 * @param b The edge that starts at the corner
 * @return 1 when b lies counter clockwise of a near the corner, -1 when clockwise, 0 for a tie
 */
static int32_t box_msdf_convergent_order(
    const box_msdf_edge_t *a,
    const box_msdf_edge_t *b)
{
    box_msdf_point_t corner = b->p[0];
    box_msdf_point_t a1 = box_msdf_sub(a->degree == 2 ? a->p[1] : a->p[0], corner);
    box_msdf_point_t b1 = box_msdf_sub(b->degree == 2 ? b->p[1] : b->p[2], corner);
    box_msdf_point_t a2 = { 0.0, 0.0 }, b2 = { 0.0, 0.0 };
    int32_t result = 0;
    if (a->degree == 2) {
        a2 = box_msdf_sub(box_msdf_sub(a->p[0], a->p[1]), a1);
    }

    if (b->degree == 2) {
        b2 = box_msdf_sub(box_msdf_sub(b->p[2], b->p[1]), b1);
    }

    a1 = (box_msdf_point_t){ a1.x * a->degree, a1.y * a->degree };
    b1 = (box_msdf_point_t){ b1.x * b->degree, b1.y * b->degree };
    double as = box_msdf_length(a1), bs = box_msdf_length(b1);
    double third = as * box_msdf_cross(a1, b2) + bs * box_msdf_cross(a2, b1);
    double fourth = as * bs * box_msdf_cross(a2, b2);
    if (third != 0.0) {
        result = third > 0.0 ? 1 : -1;
    } else if (fourth != 0.0) {
        result = fourth > 0.0 ? 1 : -1;
    }

    return result;
}

/** Push apart the curves of every cusp of the last contour, where the edges before and after a
 * vertex leave it in opposite directions, after msdfgen's Shape::normalize.
 *
 * The control point of each curve turns its tangent away from the other by a tiny angle, so the
 * distances of the two edges no longer tie beyond the tip. A line keeps its direction.
 *
 * @param shape The shape
 */
static void box_msdf_deconverge(
    box_msdf_shape_t *shape)
{
    int32_t count = *ecs_vec_last_t(&shape->contours, int32_t);
    int32_t i, first = ecs_vec_count(&shape->edges) - count;
    box_msdf_edge_t *edges = ecs_vec_get_t(&shape->edges, box_msdf_edge_t, first);
    double eps = BOX_MSDF_CUSP_DOT - 1.0;
    double factor = BOX_MSDF_DECONVERGE * sqrt(1.0 - eps * eps) / eps;
    for (i = 0; i < count && count > 1; i ++) {
        box_msdf_edge_t *a = &edges[(i + count - 1) % count], *b = &edges[i];
        box_msdf_point_t da = box_msdf_normalize(box_msdf_direction(a, 1.0));
        box_msdf_point_t db = box_msdf_normalize(box_msdf_direction(b, 0.0));
        if (box_msdf_dot(da, db) >= eps) {
            continue;
        }

        box_msdf_point_t axis = box_msdf_normalize(box_msdf_sub(db, da));
        double f = box_msdf_convergent_order(a, b) < 0 ? -factor : factor;
        axis = (box_msdf_point_t){ axis.x * f, axis.y * f };
        if (a->degree == 2) {
            double len = box_msdf_length(box_msdf_sub(a->p[1], a->p[2]));
            a->p[1].x -= axis.y * len;
            a->p[1].y += axis.x * len;
        }

        if (b->degree == 2) {
            double len = box_msdf_length(box_msdf_sub(b->p[1], b->p[0]));
            b->p[1].x += axis.y * len;
            b->p[1].y -= axis.x * len;
        }
    }
}

/** Close the contour being built and color its edges.
 *
 * @param shape The shape
 */
static void box_msdf_close(
    box_msdf_shape_t *shape)
{
    uint64_t seed = 0;
    if (!shape->open) {
        goto done;
    }

    box_msdf_line_to(shape, shape->start.x, shape->start.y);
    shape->open = false;
    if (!*ecs_vec_last_t(&shape->contours, int32_t)) {
        ecs_vec_remove_last(&shape->contours);
        goto done;
    }

    box_msdf_deconverge(shape);
    box_msdf_color_contour(shape, &seed);
done:
    return;
}

void box_msdf_move_to(
    box_msdf_shape_t *shape,
    double x,
    double y)
{
    box_msdf_close(shape);
    *ecs_vec_append_t(NULL, &shape->contours, int32_t) = 0;
    shape->start = (box_msdf_point_t){ x, y };
    shape->pen = shape->start;
    shape->open = true;
}

/** Reverse every contour when the largest one runs counter clockwise, so that the distances of
 * a well formed outline are positive inside.
 *
 * @param shape The shape
 */
static void box_msdf_orient(
    box_msdf_shape_t *shape)
{
    int32_t i, contours = ecs_vec_count(&shape->contours), count = ecs_vec_count(&shape->edges);
    int32_t first = 0, k, largest = 0;
    int32_t *counts = ecs_vec_first(&shape->contours);
    box_msdf_edge_t *edges = ecs_vec_first(&shape->edges);
    double *totals = ecs_os_malloc_n(double, contours);
    box_msdf_windings(shape, NULL, totals);
    for (k = 1; k < contours; k ++) {
        largest = fabs(totals[k]) > fabs(totals[largest]) ? k : largest;
    }

    if (totals[largest] >= 0.0) {
        goto done;
    }

    for (i = 0; i < count; i ++) {
        box_msdf_point_t p = edges[i].p[0];
        edges[i].p[0] = edges[i].p[2];
        edges[i].p[2] = p;
    }

    for (k = 0; k < contours; k ++) {
        for (i = 0; i < counts[k] / 2; i ++) {
            box_msdf_edge_t e = edges[first + i];
            edges[first + i] = edges[first + counts[k] - 1 - i];
            edges[first + counts[k] - 1 - i] = e;
        }

        first += counts[k];
    }

done:
    ecs_os_free(totals);
}

void box_msdf_shape_finish(
    box_msdf_shape_t *shape)
{
    box_msdf_close(shape);
    if (ecs_vec_count(&shape->contours)) {
        box_msdf_orient(shape);
    }
}
