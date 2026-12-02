/**
 * @file text/msdf_internal.h
 * @brief Types and math shared by the outline, the generator and the corrector of the multi
 * channel signed distance fields.
 */

#ifndef BOX_TEXT_MSDF_INTERNAL_H
#define BOX_TEXT_MSDF_INTERNAL_H

#include "msdf.h"
#include <math.h>

/** Lines a quadratic curve is split into for the fill test */
#define BOX_MSDF_FLATTEN (16)

/** Distance from a point to an edge, ordered by magnitude, then by how head on the edge is */
typedef struct box_msdf_dist_t {
    double distance; /**< Signed distance in font units, positive inside */
    double dot;      /**< Cosine between the edge end and the point, 0 along the edge */
} box_msdf_dist_t;

/** Nearest edge of one channel among a set of edges, after msdfgen's perpendicular selector */
typedef struct box_msdf_sel_t {
    box_msdf_dist_t near;  /**< True distance to the nearest edge */
    double neg;            /**< Nearest perpendicular distance beyond an edge end that is <= 0 */
    double pos;            /**< Nearest perpendicular distance beyond an edge end that is >= 0 */
    int32_t edge;          /**< Index of the nearest edge, -1 before one is found */
    double param;          /**< Parameter of the nearest point, outside 0..1 beyond an end */
} box_msdf_sel_t;

/** Nearest edges of red, green and blue among a set of edges */
typedef struct box_msdf_multi_t {
    box_msdf_sel_t c[3]; /**< Red, green and blue */
} box_msdf_multi_t;

/** Distances of a point: red, green, blue and the true distance, positive inside */
typedef struct box_msdf_value_t {
    double v[4]; /**< Red, green, blue and true distance in font units */
} box_msdf_value_t;

/** Constants of an edge that every texel uses, computed once per field */
typedef struct box_msdf_prep_t {
    box_msdf_point_t a_dir; /**< Unit direction at the start, zero for a degenerate edge */
    box_msdf_point_t b_dir; /**< Unit direction at the end, zero for a degenerate edge */
    box_msdf_point_t a_end; /**< The start */
    box_msdf_point_t b_end; /**< The end, as the edge gives it at parameter 1 */
    box_msdf_point_t a_unit; /**< Unit direction at the start, up for a degenerate edge */
    box_msdf_point_t b_unit; /**< Unit direction at the end, up for a degenerate edge */
    box_msdf_point_t a_bis; /**< Unit bisector of the corner at the start */
    box_msdf_point_t b_bis; /**< Unit bisector of the corner at the end */
    box_msdf_point_t min;   /**< Lower corner of the box around the points of the edge */
    box_msdf_point_t max;   /**< Upper corner of the box around the points of the edge */
    double extent;          /**< Largest magnitude of a coordinate of the edge, plus one */
} box_msdf_prep_t;

/** Terms of an end of an edge that rule out its perpendicular distance at the texels of a row.
 * At a texel x, x - x0 times the direction plus the row term gives the distance ahead of the
 * end, the distance on the side of the corner bisector and the perpendicular distance. */
typedef struct box_msdf_cull_end_t {
    double x0;     /**< x of the end */
    double ux;     /**< x of the unit direction away from the edge */
    double uy;     /**< y of the unit direction away from the edge */
    double bx;     /**< x of the unit bisector, pointing away from the corner */
    double ahead;  /**< Row term of the distance ahead of the end */
    double side;   /**< Row term of the distance along the bisector */
    double perp;   /**< Row term of the perpendicular distance */
} box_msdf_cull_end_t;

/** Constants of an edge for the texels of one row, to skip the edge where it cannot matter */
typedef struct box_msdf_cull_t {
    box_msdf_cull_end_t a; /**< The start */
    box_msdf_cull_end_t b; /**< The end */
    double dy;             /**< Distance from the row to the box around the edge */
    double slack;          /**< Margin for the rounding of the row, without the texel x */
} box_msdf_cull_t;

/** Edges of a contour that are not culled along a span of a row */
typedef struct box_msdf_span_t {
    double x1;       /**< x of the last texel of the span, the span starts anew after it */
    double limit[3]; /**< Largest limit of each channel at a texel the edges hold for */
    int32_t count;   /**< Number of edges, stored from the first edge of the contour on */
} box_msdf_span_t;

/** State of the generation of one field */
typedef struct box_msdf_gen_t {
    const box_msdf_shape_t *shape;   /**< The shape */
    const box_msdf_raster_t *raster; /**< The texels */
    int32_t *windings;               /**< Orientation of each contour: 1, -1 or 0 */
    box_msdf_prep_t *prep;           /**< Constants of each edge */
    box_msdf_cull_t *cull;           /**< Constants of each edge for the current row */
    box_msdf_span_t *span;           /**< Span of each contour in the current row */
    int32_t *span_edges;             /**< Edges of the spans, in the slots of each contour */
    box_msdf_multi_t *multi;         /**< Scratch selectors, one per contour, the nearest edges
                                      *   of the last texel near the outline until a texel
                                      *   resets them */
    box_msdf_value_t *contour;       /**< Scratch distances, one per contour */
    float *values;                   /**< Four floats per texel, 0.5 on the outline */
    uint8_t *stencil;                /**< BOX_MSDF_ERROR and BOX_MSDF_PROTECTED per texel */
    uint8_t *near;                   /**< Per texel, whether it lies near the outline */
    float *medians;                  /**< Median of the channels of each texel while
                                      *   box_msdf_correct runs */
} box_msdf_gen_t;

/** Subtract two vectors.
 *
 * @param a The first vector
 * @param b The second vector
 * @return a - b
 */
static inline box_msdf_point_t box_msdf_sub(
    box_msdf_point_t a,
    box_msdf_point_t b)
{
    return (box_msdf_point_t){ a.x - b.x, a.y - b.y };
}

/** Interpolate between two vectors.
 *
 * @param a The vector at 0
 * @param b The vector at 1
 * @param t The parameter
 * @return The interpolated vector
 */
static inline box_msdf_point_t box_msdf_mix(
    box_msdf_point_t a,
    box_msdf_point_t b,
    double t)
{
    return (box_msdf_point_t){ a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t };
}

/** Dot product of two vectors.
 *
 * @param a The first vector
 * @param b The second vector
 * @return The dot product
 */
static inline double box_msdf_dot(
    box_msdf_point_t a,
    box_msdf_point_t b)
{
    return a.x * b.x + a.y * b.y;
}

/** Cross product of two vectors.
 *
 * @param a The first vector
 * @param b The second vector
 * @return The z of the cross product
 */
static inline double box_msdf_cross(
    box_msdf_point_t a,
    box_msdf_point_t b)
{
    return a.x * b.y - a.y * b.x;
}

/** Length of a vector.
 *
 * @param a The vector
 * @return The length
 */
static inline double box_msdf_length(
    box_msdf_point_t a)
{
    return sqrt(a.x * a.x + a.y * a.y);
}

/** Scale a vector to unit length.
 *
 * @param a The vector
 * @return The unit vector, up for a zero vector
 */
static inline box_msdf_point_t box_msdf_normalize(
    box_msdf_point_t a)
{
    double len = box_msdf_length(a);
    box_msdf_point_t result = { 0.0, 1.0 };
    if (len > 0.0) {
        result = (box_msdf_point_t){ a.x / len, a.y / len };
    }

    return result;
}

/** Point of an edge at a parameter.
 *
 * @param e The edge
 * @param t The parameter
 * @return The point
 */
static inline box_msdf_point_t box_msdf_at(
    const box_msdf_edge_t *e,
    double t)
{
    box_msdf_point_t result = box_msdf_mix(e->p[0], e->p[2], t);
    if (e->degree == 2) {
        result = box_msdf_mix(box_msdf_mix(e->p[0], e->p[1], t),
            box_msdf_mix(e->p[1], e->p[2], t), t);
    }

    return result;
}

/** Direction of an edge at a parameter, not normalized.
 *
 * @param e The edge
 * @param t The parameter
 * @return The tangent
 */
static inline box_msdf_point_t box_msdf_direction(
    const box_msdf_edge_t *e,
    double t)
{
    box_msdf_point_t result = box_msdf_sub(e->p[2], e->p[0]);
    if (e->degree == 2) {
        box_msdf_point_t d = box_msdf_mix(box_msdf_sub(e->p[1], e->p[0]),
            box_msdf_sub(e->p[2], e->p[1]), t);
        if (d.x != 0.0 || d.y != 0.0) {
            result = d;
        }
    }

    return result;
}

/** Solve a x^2 + b x + c = 0.
 *
 * @param x Receives the roots
 * @param a The quadratic coefficient
 * @param b The linear coefficient
 * @param c The constant
 * @return The number of roots
 */
int32_t box_msdf_quadratic(
    double x[2],
    double a,
    double b,
    double c);

/** Median of three floats.
 *
 * @param a The first value
 * @param b The second value
 * @param c The third value
 * @return The median
 */
float box_msdf_median3(
    float a,
    float b,
    float c);

/** Median of the three channels of a texel.
 *
 * @param v The channels
 * @return The median
 */
float box_msdf_median(
    const float *v);

/** Signed distance from a point to the nearest of a set of edges. Edges whose box is farther
 * than the nearest edge so far are skipped, so the set should start with the likely nearest.
 *
 * @param edges The edges of the shape
 * @param prep The constants of the edges of the shape
 * @param indices Indices of the edges of the set
 * @param count Number of edges of the set
 * @param p The point, in font units
 * @return The distance in font units, positive inside, infinite for an empty set
 */
double box_msdf_edges_distance(
    const box_msdf_edge_t *edges,
    const box_msdf_prep_t *prep,
    const int32_t *indices,
    int32_t count,
    box_msdf_point_t p);

/** Check whether a point is inside the outline by the nonzero fill, as the sign of the field
 * of a texel at the point would take it.
 *
 * @param shape The finished shape
 * @param p The point, in font units
 * @return Whether the point is inside
 */
bool box_msdf_inside(
    const box_msdf_shape_t *shape,
    box_msdf_point_t p);

/** Correct the artifacts of the field after msdfgen's MSDFErrorCorrection without a distance
 * check.
 *
 * Protects corners and edges, then flattens the texels whose interpolation leaves the range
 * their distance allows. Where the interpolated median around a corner leaves the side its edges
 * give, moves the clashing channels without changing the median of their texel.
 *
 * @param gen The generation
 */
void box_msdf_correct(
    box_msdf_gen_t *gen);

/** Median of three doubles.
 *
 * @param v The values
 * @return The median
 */
double box_msdf_median_d(
    const double *v);

/** Shoelace sum of each contour, after msdfgen's Contour::winding: positive for a contour
 * that runs clockwise with y up.
 *
 * @param shape The shape
 * @param windings Receives the sign of each contour, or NULL
 * @param totals Receives the sum of each contour, or NULL
 */
void box_msdf_windings(
    const box_msdf_shape_t *shape,
    int32_t *windings,
    double *totals);

#endif
