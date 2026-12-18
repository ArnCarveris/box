/**
 * @file geometry/roof.c
 * @brief The Roof shape: the lower envelope of the planes of its eaves over its footprint, which
 * is the straight skeleton of a convex footprint, and the script functions roof_edge and
 * roof_height.
 *
 * Over a convex footprint the wavefront of the edges at a time is the intersection of the edges
 * moved inward by it, so the height of the roof at a point is the lowest of the planes rising
 * from the eaves.
 *
 * The face of a plane is the part of the footprint, extended by the overhang, where it is the
 * lowest: the footprint clipped by one half plane per other plane. The events of the skeleton,
 * edges that shrink away and faces that meet, are where those half planes cross.
 */

#include "mesh_cache.h"
#include "paths.h"
#include <math.h>

/** Most corners of a Roof footprint */
#define BOX_ROOF_CORNERS (48)

/** Most corners of a face: the extended footprint clipped by the other planes, then split where
 * the corners of other faces touch its edges */
#define BOX_ROOF_FACE_MAX (96)

/** Most distinct corners of all faces */
#define BOX_ROOF_VERTEX_MAX (BOX_ROOF_CORNERS * BOX_ROOF_FACE_MAX)

/** Distance under which two corners of faces are one */
#define BOX_ROOF_EPSILON (1e-4)

/** Longest step of the grid that bends a sagging roof */
#define BOX_ROOF_SAG_STEP (1.0)

/** Most steps of the grid that bends a sagging roof across a face */
#define BOX_ROOF_SAG_STEPS (16)

/** Parameters of a Roof, as read from the component or from its mesh key */
typedef struct box_roof_params_t {
    int32_t count;                      /**< Corners */
    float points[BOX_ROOF_CORNERS][2];  /**< Corners in x, z */
    int32_t form;                       /**< RoofForm */
    int32_t ridge_edge;                 /**< Edge the ridge runs along */
    float pitch;                        /**< Slope in radians */
    float overhang;                     /**< Overhang */
    float thickness;                    /**< Thickness across the faces */
    float sag;                          /**< Sag */
    float half_hip;                     /**< Part of a gable a half hip hips */
    float flare;                /**< Flare of the lower roof profile */
    int32_t columns;            /**< Subdivisions along an edge */
    bool concave;               /**< Whether the footprint has a reflex corner */
    bool level_eaves;           /**< Keep hip roof eaves at one elevation */
} box_roof_params_t;

/** A Roof resolved into the planes of its faces */
typedef struct box_roof_t {
    int32_t count;                        /**< Corners */
    double p[BOX_ROOF_CORNERS][2];        /**< Corners, counterclockwise in x, z */
    double n[BOX_ROOF_CORNERS][2];        /**< Inward unit normal of each edge */
    int32_t input[BOX_ROOF_CORNERS];      /**< Edge of the component of each edge */
    bool eave[BOX_ROOF_CORNERS];          /**< The edge is an eave */
    bool plane[BOX_ROOF_CORNERS];         /**< The edge has a plane: an eave or a half hip */
    double c[BOX_ROOF_CORNERS];           /**< Height of the plane over its edge */
    double k;                             /**< Rise of the planes per unit inward */
    double outer[BOX_ROOF_CORNERS][2];    /**< Corners of the footprint extended by overhang */
    double axis[2];                       /**< Unit direction of the ridge edge */
    double axis_min;                      /**< Lowest projection of the outer corners on axis */
    double axis_max;                      /**< Highest projection of the outer corners on axis */
    double sag;                           /**< Sag */
    double rise;                          /**< Vertical distance between underside and top */
    float flare;                /**< Flare of the lower roof profile */
    int32_t columns;            /**< Subdivisions along an edge */
    bool concave;               /**< Whether the footprint has a reflex corner */
    bool level_eaves;           /**< Keep hip roof eaves at one elevation */
} box_roof_t;

/** A face of a roof: a convex polygon of indices into the vertices of the roof */
typedef struct box_roof_face_t {
    int32_t plane;                        /**< Edge whose plane the face lies in */
    int32_t count;                        /**< Corners */
    int32_t v[BOX_ROOF_FACE_MAX];         /**< Corners, counterclockwise */
} box_roof_face_t;

/** The faces of a roof */
typedef struct box_roof_faces_t {
    int32_t count;                              /**< Faces */
    box_roof_face_t faces[BOX_ROOF_CORNERS];    /**< Faces */
    int32_t vertex_count;                       /**< Distinct corners */
    double v[BOX_ROOF_VERTEX_MAX][2];           /**< Distinct corners in x, z */
} box_roof_faces_t;

/** Mesh key of a Roof: its parameters, quantized */
typedef struct box_roof_key_t {
    box_shape_key_t key;                  /**< count, form, ridge edge, valid */
    float points[BOX_ROOF_CORNERS][2];    /**< Corners */
    float pitch;                          /**< Pitch */
    float overhang;                       /**< Overhang */
    float thickness;                      /**< Thickness */
    float sag;                            /**< Sag */
    float half_hip;                       /**< Half hip */
    float flare;                /**< Flare of the lower roof profile */
    int32_t columns;            /**< Subdivisions along an edge */
    bool concave;               /**< Whether the footprint has a reflex corner */
    bool level_eaves;           /**< Keep hip roof eaves at one elevation */
} box_roof_key_t;

const char* box_roof_footprint_error(
    const Roof *roof)
{
    int32_t count = ecs_vec_count(&roof->footprint);
    const PlanPoint *points = ecs_vec_first(&roof->footprint);
    const char *result = NULL;
    if (count < 3 || count > BOX_ROOF_CORNERS) {
        result = "footprint needs 3 to 48 corners";
        goto done;
    }

    for (int32_t i = 0; i < count && !result; i ++) {
        const PlanPoint *a = &points[i], *b = &points[(i + 1) % count];
        const PlanPoint *c = &points[(i + 2) % count];
        float cross = (b->x - a->x) * (c->z - b->z) - (b->z - a->z) * (c->x - b->x);
        if (!isfinite(cross) || fabsf(cross) < 0.000001f) {
            result = "footprint must be finite and nondegenerate";
        }
    }

done:
    return result;
}

/** Read the parameters of a Roof component.
 *
 * @param roof The Roof
 * @param out Receives the parameters
 * @return Whether the roof is valid
 */
static bool box_roof_params(
    const Roof *roof,
    box_roof_params_t *out)
{
    bool result = false;
    ecs_os_memset_t(out, 0, box_roof_params_t);
    if (box_roof_footprint_error(roof) || !isfinite(roof->pitch) ||
        !isfinite(roof->overhang) || !isfinite(roof->thickness) || !isfinite(roof->sag) ||
        !isfinite(roof->half_hip) || !isfinite(roof->flare))
    {
        goto done;
    }

    const PlanPoint *points = ecs_vec_first(&roof->footprint);
    out->count = ecs_vec_count(&roof->footprint);
    for (int32_t i = 0; i < out->count; i ++) {
        out->points[i][0] = points[i].x;
        out->points[i][1] = points[i].z;
    }

    if (roof->round) {
        float rx = 0, rz = 0;
        for (int i = 0; i < out->count; i ++) {
            rx = fmaxf(rx, fabsf(points[i].x));
            rz = fmaxf(rz, fabsf(points[i].z));
        }

        out->count = roof->segments >= 3 ? glm_min(roof->segments, BOX_ROOF_CORNERS) : 24;
        for (int i = 0; i < out->count; i ++) {
            float a = 2 * GLM_PI * i / out->count;
            out->points[i][0] = rx * sinf(a);
            out->points[i][1] = rz * cosf(a);
        }
    }

    out->columns = glm_clamp(roof->columns, 0, 256);
    out->flare = glm_clamp(roof->flare, 0, 1);
    out->form = roof->round ? RoofHip : (int32_t)roof->form;
    out->ridge_edge = roof->ridge_edge;
    out->pitch = roof->pitch;
    out->overhang = roof->overhang;
    out->level_eaves = roof->level_eaves;
    out->thickness = roof->thickness;
    out->sag = roof->sag;
    out->half_hip = roof->half_hip;
    result = true;

done:
    return result;
}

/** Height of a plane of a roof at a point.
 *
 * @param r The roof
 * @param i Edge of the plane
 * @param x The point in x, z
 * @return The height
 */
static double box_roof_plane(
    const box_roof_t *r,
    int32_t i,
    const double x[2])
{
    return r->c[i] + r->k * ((x[0] - r->p[i][0]) * r->n[i][0] + (x[1] - r->p[i][1]) * r->n[i][1]);
}

/** Height of the underside of a roof without its sag: the lowest of its planes.
 *
 * @param r The roof
 * @param x The point in x, z
 * @return The height
 */
static double box_roof_envelope(
    const box_roof_t *r,
    const double x[2])
{
    double result = INFINITY;
    for (int32_t i = 0; i < r->count; i ++) {
        if (r->plane[i]) {
            if (r->concave) {
                const double *a = r->p[i], *b = r->p[(i + 1) % r->count];
                double u = b[0] - a[0], v = b[1] - a[1];
                double dx = x[0] - a[0], dz = x[1] - a[1];
                double t = fmax(0, fmin(1, (dx * u + dz * v) / (u * u + v * v)));
                result = fmin(result, hypot(dx - t * u, dz - t * v) * r->k + r->c[i]);
            } else {
                result = fmin(result, box_roof_plane(r, i, x));
            }
        }
    }

    return result;
}

/** How far a point of a roof sinks with its sag, and the gradient of that sink.
 *
 * @param r The roof
 * @param x The point in x, z
 * @param gradient Receives the gradient in x, z, NULL to skip
 * @return The sink, at most 0
 */
static double box_roof_sink(
    const box_roof_t *r,
    const double x[2],
    double gradient[2])
{
    double span = r->axis_max - r->axis_min;
    double s = span > 0.0 ? ((x[0] * r->axis[0] + x[1] * r->axis[1]) - r->axis_min) / span : 0.5;
    double s0 = r->columns ? floor(s * r->columns) / r->columns : s;
    double s1 = r->columns ? s0 + 1.0 / r->columns : s;
    double result = -r->sag * 4.0 * (s0 * (1 - s0) + (s - s0) * (1 - s0 - s1));
    if (r->level_eaves && r->sag > 0) {
        double h = fmax(0, box_roof_envelope(r, x));
        result *= h / (h + r->sag);
    }

    if (r->flare) {
        double h = box_roof_envelope(r, x);
        result -= r->flare * h * exp(-fabs(h));
    }

    if (gradient) {
        double d = span > 0.0 ? -r->sag * 4.0 * (1.0 - s0 - s1) / span : 0.0;
        gradient[0] = d * r->axis[0];
        gradient[1] = d * r->axis[1];
    }

    return result;
}

/** Highest point of the underside of a roof without its sag over a segment: the lowest of the
 * planes is concave along it and bends only where two planes cross.
 *
 * @param r The roof
 * @param a Start of the segment
 * @param b End of the segment
 * @param from Receives the fraction of the segment where the highest point starts
 * @param to Receives the fraction where it ends
 * @return The height of the highest point
 */
static double box_roof_peak(
    const box_roof_t *r,
    const double a[2],
    const double b[2],
    double *from,
    double *to)
{
    double t[2 + BOX_ROOF_CORNERS * BOX_ROOF_CORNERS];
    int32_t count = 0;
    t[count ++] = 0.0;
    t[count ++] = 1.0;
    for (int32_t i = 0; i < r->count; i ++) {
        for (int32_t j = i + 1; j < r->count; j ++) {
            if (!r->plane[i] || !r->plane[j]) {
                continue;
            }

            double ha = box_roof_plane(r, i, a) - box_roof_plane(r, j, a);
            double hb = box_roof_plane(r, i, b) - box_roof_plane(r, j, b);
            if (fabs(ha - hb) > 1e-12) {
                double s = ha / (ha - hb);
                if (s > 0.0 && s < 1.0) {
                    t[count ++] = s;
                }
            }
        }
    }

    double result = -INFINITY;
    double h[2 + BOX_ROOF_CORNERS * BOX_ROOF_CORNERS];
    for (int32_t i = 0; i < count; i ++) {
        double x[2] = { a[0] + (b[0] - a[0]) * t[i], a[1] + (b[1] - a[1]) * t[i] };
        h[i] = box_roof_envelope(r, x);
        result = fmax(result, h[i]);
    }

    *from = 1.0;
    *to = 0.0;
    for (int32_t i = 0; i < count; i ++) {
        if (h[i] >= result - 1e-6) {
            *from = fmin(*from, t[i]);
            *to = fmax(*to, t[i]);
        }
    }

    return result;
}

/** Resolve the planes of a roof.
 *
 * @param params The parameters
 * @param r Receives the roof
 */
static void box_roof_solve(
    const box_roof_params_t *params,
    box_roof_t *r)
{
    int32_t n = params->count;
    double area = 0.0;
    ecs_os_memset_t(r, 0, box_roof_t);
    r->count = n;
    for (int32_t i = 0; i < n; i ++) {
        const float *a = params->points[i], *b = params->points[(i + 1) % n];
        area += (double)a[0] * b[1] - (double)b[0] * a[1];
    }

    for (int32_t i = 0; i < n; i ++) {
        int32_t from = area > 0.0 ? i : n - 1 - i;
        r->p[i][0] = params->points[from][0];
        r->p[i][1] = params->points[from][1];
        r->input[i] = area > 0.0 ? i : ((n - 2 - i) % n + n) % n;
    }

    double dir[BOX_ROOF_CORNERS][2];
    for (int32_t i = 0; i < n; i ++) {
        const double *a = r->p[i], *b = r->p[(i + 1) % n];
        double dx = b[0] - a[0], dz = b[1] - a[1], len = sqrt(dx * dx + dz * dz);
        dir[i][0] = dx / len;
        dir[i][1] = dz / len;
        r->n[i][0] = -dir[i][1];
        r->n[i][1] = dir[i][0];
    }

    for (int i = 0; i < n; i ++) {
        int j = (i + 1) % n;
        r->concave |= dir[i][0] * dir[j][1] < dir[j][0] * dir[i][1];
    }

    r->flare = params->flare;
    r->columns = params->columns;
    int32_t ridge = ((params->ridge_edge % n) + n) % n;
    for (int32_t i = 0; i < n; i ++) {
        if (r->input[i] == ridge) {
            ridge = i;
            break;
        }
    }

    int32_t form = params->form;
    int32_t eaves = 0;
    for (int32_t i = 0; i < n; i ++) {
        double along = fabs(dir[i][0] * dir[ridge][0] + dir[i][1] * dir[ridge][1]);
        r->eave[i] = form == RoofHip || i == ridge ||
            (form != RoofShed && along > 0.70711 + 1e-4);
        eaves += r->eave[i];
    }

    if (eaves < 2 && form != RoofShed) {
        int32_t best = -1;
        double best_along = -1.0;
        for (int32_t i = 0; i < n; i ++) {
            double along = fabs(dir[i][0] * dir[ridge][0] + dir[i][1] * dir[ridge][1]);
            if (i != ridge && along > best_along) {
                best = i;
                best_along = along;
            }
        }

        r->eave[best] = true;
    }

    float pitch = glm_clamp(params->pitch, 0.02f, 1.4f);
    r->k = tan((double)pitch);
    for (int32_t i = 0; i < n; i ++) {
        r->plane[i] = r->eave[i];
    }

    float half_hip = glm_clamp(params->half_hip, 0.0f, 1.0f);
    if (form == RoofHalfHip && half_hip > 0.0f) {
        double c[BOX_ROOF_CORNERS];
        for (int32_t i = 0; i < n; i ++) {
            double from, to;
            c[i] = r->eave[i] ? 0.0 :
                (1.0 - half_hip) * box_roof_peak(r, r->p[i], r->p[(i + 1) % n], &from, &to);
        }

        for (int32_t i = 0; i < n; i ++) {
            r->c[i] = c[i];
            r->plane[i] = true;
        }
    }

    double overhang = glm_clamp(params->overhang, 0.0f, 100.0f);
    for (int32_t i = 0; i < n; i ++) {
        const double *a = r->n[(i + n - 1) % n], *b = r->n[i];
        if (params->level_eaves) {
            r->c[i] += overhang * r->k;
        }

        double scale = overhang / (1.0 + a[0] * b[0] + a[1] * b[1]);
        r->outer[i][0] = r->p[i][0] - (a[0] + b[0]) * scale;
        r->outer[i][1] = r->p[i][1] - (a[1] + b[1]) * scale;
    }

    r->axis[0] = dir[ridge][0];
    r->axis[1] = dir[ridge][1];
    r->axis_min = INFINITY;
    r->axis_max = -INFINITY;
    for (int32_t i = 0; i < n; i ++) {
        double s = r->outer[i][0] * r->axis[0] + r->outer[i][1] * r->axis[1];
        r->axis_min = fmin(r->axis_min, s);
        r->axis_max = fmax(r->axis_max, s);
    }

    r->level_eaves = params->level_eaves && form == RoofHip;
    r->sag = glm_clamp(params->sag, 0.0f, 100.0f);
    r->rise = fmax(params->thickness, 0.0f) / cos((double)pitch);
}

/** Find or add a distinct corner of the faces of a roof.
 *
 * @param faces The faces
 * @param x The corner
 * @return Its index
 */
static int32_t box_roof_vertex(
    box_roof_faces_t *faces,
    const double x[2])
{
    int32_t result = -1;
    for (int32_t i = 0; i < faces->vertex_count && result < 0; i ++) {
        if (fabs(faces->v[i][0] - x[0]) < BOX_ROOF_EPSILON &&
            fabs(faces->v[i][1] - x[1]) < BOX_ROOF_EPSILON)
        {
            result = i;
        }
    }

    if (result < 0 && faces->vertex_count < BOX_ROOF_VERTEX_MAX) {
        result = faces->vertex_count ++;
        faces->v[result][0] = x[0];
        faces->v[result][1] = x[1];
    }

    return result;
}

/** Twice the signed area of a polygon of corners of the faces of a roof.
 *
 * @param faces The faces
 * @param face The polygon
 * @return The area, positive counterclockwise
 */
static double box_roof_face_area(
    const box_roof_faces_t *faces,
    const box_roof_face_t *face)
{
    double result = 0.0;
    for (int32_t i = 0; i < face->count; i ++) {
        const double *a = faces->v[face->v[i]], *b = faces->v[face->v[(i + 1) % face->count]];
        result += a[0] * b[1] - b[0] * a[1];
    }

    return result;
}

/** Find the faces of a roof: for each plane the extended footprint where it is the lowest, its
 * corners shared with the faces next to it and split where a corner of another face touches an
 * edge, so that the faces meet without gaps.
 *
 * @param r The roof
 * @param out Receives the faces
 */
static void box_roof_faces(
    const box_roof_t *r,
    box_roof_faces_t *out)
{
    ecs_os_memset_t(out, 0, box_roof_faces_t);
    for (int32_t j = 0; j < r->count; j ++) {
        if (!r->plane[j]) {
            continue;
        }

        double poly[BOX_ROOF_FACE_MAX][2], next[BOX_ROOF_FACE_MAX][2];
        int32_t count = r->count;
        for (int32_t i = 0; i < count; i ++) {
            poly[i][0] = r->outer[i][0];
            poly[i][1] = r->outer[i][1];
        }

        for (int32_t i = 0; i < r->count && count >= 3; i ++) {
            if (i == j || !r->plane[i]) {
                continue;
            }

            int32_t kept = 0;
            for (int32_t m = 0; m < count && kept < BOX_ROOF_FACE_MAX - 1; m ++) {
                const double *a = poly[m], *b = poly[(m + 1) % count];
                double fa = box_roof_plane(r, j, a) - box_roof_plane(r, i, a);
                double fb = box_roof_plane(r, j, b) - box_roof_plane(r, i, b);
                if (fa <= 0.0) {
                    next[kept][0] = a[0];
                    next[kept][1] = a[1];
                    kept ++;
                }

                if ((fa < 0.0 && fb > 0.0) || (fa > 0.0 && fb < 0.0)) {
                    double t = fa / (fa - fb);
                    next[kept][0] = a[0] + (b[0] - a[0]) * t;
                    next[kept][1] = a[1] + (b[1] - a[1]) * t;
                    kept ++;
                }
            }

            ecs_os_memcpy(poly, next, kept * ECS_SIZEOF(double[2]));
            count = kept;
        }

        box_roof_face_t *face = &out->faces[out->count];
        face->plane = j;
        face->count = 0;
        for (int32_t m = 0; m < count; m ++) {
            int32_t v = box_roof_vertex(out, poly[m]);
            if (v >= 0 && (!face->count || face->v[face->count - 1] != v) &&
                (!face->count || face->v[0] != v || m != count - 1))
            {
                face->v[face->count ++] = v;
            }
        }

        if (face->count >= 3 && box_roof_face_area(out, face) > 1e-9) {
            out->count ++;
        }
    }

    for (int32_t f = 0; f < out->count; f ++) {
        box_roof_face_t *face = &out->faces[f];
        box_roof_face_t split = { .plane = face->plane };
        for (int32_t m = 0; m < face->count; m ++) {
            int32_t ia = face->v[m], ib = face->v[(m + 1) % face->count];
            const double *a = out->v[ia], *b = out->v[ib];
            double dx = b[0] - a[0], dz = b[1] - a[1], len2 = dx * dx + dz * dz;
            int32_t on[BOX_ROOF_VERTEX_MAX];
            double at[BOX_ROOF_VERTEX_MAX];
            int32_t on_count = 0;
            if (split.count < BOX_ROOF_FACE_MAX) {
                split.v[split.count ++] = ia;
            }

            for (int32_t w = 0; w < out->vertex_count; w ++) {
                if (w == ia || w == ib) {
                    continue;
                }

                const double *x = out->v[w];
                double t = ((x[0] - a[0]) * dx + (x[1] - a[1]) * dz) / len2;
                double ex = a[0] + dx * t - x[0], ez = a[1] + dz * t - x[1];
                if (t > 0.0 && t < 1.0 && ex * ex + ez * ez < BOX_ROOF_EPSILON * BOX_ROOF_EPSILON) {
                    int32_t p = on_count ++;
                    while (p > 0 && at[p - 1] > t) {
                        on[p] = on[p - 1];
                        at[p] = at[p - 1];
                        p --;
                    }

                    on[p] = w;
                    at[p] = t;
                }
            }

            for (int32_t w = 0; w < on_count && split.count < BOX_ROOF_FACE_MAX; w ++) {
                split.v[split.count ++] = on[w];
            }
        }

        *face = split;
    }
}

/** Sample a shared roof edge in a consistent direction.
 *
 * @param a Start of the edge
 * @param b End of the edge
 * @param i Sample index
 * @param steps Number of subdivisions
 * @param out Receives the interpolated point
 */
static void box_roof_edge_point(
    const double a[2],
    const double b[2],
    int32_t i,
    int32_t steps,
    double out[2])
{
    if (!i || i == steps) {
        const double *corner = i ? b : a;
        out[0] = corner[0];
        out[1] = corner[1];
        goto done;
    }

    bool forward = a[0] < b[0] || (a[0] == b[0] && a[1] < b[1]);
    const double *s = forward ? a : b, *e = forward ? b : a;
    double t = (double)(forward ? i : steps - i) / steps;
    out[0] = s[0] + (e[0] - s[0]) * t;
    out[1] = s[1] + (e[1] - s[1]) * t;
done:
    return;
}

/** Check whether the first corner can anchor a triangle fan.
 *
 * @param faces Faces of the roof
 * @param face Roof face to test
 * @return True for a nondegenerate fan
 */
static bool box_roof_corner_fan(
    const box_roof_faces_t *faces,
    const box_roof_face_t *face)
{
    bool result = false;
    const double *c = faces->v[face->v[0]];
    for (int32_t i = 1; i + 1 < face->count; i ++) {
        const double *a = faces->v[face->v[i]], *b = faces->v[face->v[i + 1]];
        double area = (a[0] - c[0]) * (b[1] - c[1]) - (b[0] - c[0]) * (a[1] - c[1]);
        if (area <= 1e-9) {
            goto done;
        }
    }

    result = true;
done:
    return result;
}

/** Get a point of the grid of a triangle of a face: corners c, a, b, with the points on the edge
 * from a to b at the same place as on the face next to it.
 *
 * @param c The center of the face
 * @param a A corner
 * @param b The next corner
 * @param i Steps toward a
 * @param j Steps toward b
 * @param steps Steps of the grid
 * @param out Receives the point
 */
static void box_roof_grid(
    const double c[2],
    const double a[2],
    const double b[2],
    int32_t i,
    int32_t j,
    int32_t steps,
    double out[2])
{
    if (i + j == steps) {
        box_roof_edge_point(a, b, j, steps, out);
    } else if (!j) {
        box_roof_edge_point(c, a, i, steps, out);
    } else if (!i) {
        box_roof_edge_point(c, b, j, steps, out);
    } else {
        double ti = (double)i / (double)steps, tj = (double)j / (double)steps;
        out[0] = c[0] + (a[0] - c[0]) * ti + (b[0] - c[0]) * tj;
        out[1] = c[1] + (a[1] - c[1]) * ti + (b[1] - c[1]) * tj;
    }
}

/** Add a vertex of a sloped surface of a roof to its mesh.
 *
 * @param mesh The mesh
 * @param r The roof
 * @param plane Edge of the plane of the face
 * @param x The point in x, z
 * @param top Whether the vertex is on the top, else on the underside
 * @return The index of the vertex
 */
static int32_t box_roof_surface_vertex(
    box_mesh_t *mesh,
    const box_roof_t *r,
    int32_t plane,
    const double x[2],
    bool top)
{
    double gradient[2];
    double y = box_roof_envelope(r, x) + (top ? r->rise : 0.0);
    double sink = box_roof_sink(r, x, gradient);
    const double *n = r->n[plane];
    double gx = r->k * n[0] + gradient[0], gz = r->k * n[1] + gradient[1];
    if (r->concave || r->flare || (r->level_eaves && r->sag > 0)) {
        double u[2] = {x[0] + 0.0001, x[1]}, v[2] = {x[0], x[1] + 0.0001};
        double h = box_roof_envelope(r, x) + sink;
        gx = (box_roof_envelope(r, u) + box_roof_sink(r, u, NULL) - h) * 10000;
        gz = (box_roof_envelope(r, v) + box_roof_sink(r, v, NULL) - h) * 10000;
    }

    double gl = sqrt(gx * gx + 1.0 + gz * gz);
    float side = top ? 1.0f : -1.0f;
    vec3 position = { (float)x[0], (float)(y + sink), (float)x[1] };
    vec3 normal = { side * (float)(-gx / gl), side * (float)(1.0 / gl), side * (float)(-gz / gl) };
    double ul = sqrt(1.0 + r->k * r->k);
    vec3 up = { (float)(n[0] / ul), (float)(r->k / ul), (float)(n[1] / ul) };
    vec3 face = { (float)(-r->k * n[0] / ul) * side, (float)(1.0 / ul) * side,
        (float)(-r->k * n[1] / ul) * side };
    vec3 right, flat = { (float)x[0], (float)y, (float)x[1] };
    glm_vec3_cross(up, face, right);
    glm_vec3_normalize(right);

    return box_mesh_vertex(mesh, position, normal, glm_vec3_dot(flat, right),
        -glm_vec3_dot(flat, up));
}

/** Add a triangle to a mesh, wound so that its front faces along a direction.
 *
 * @param mesh The mesh
 * @param a First vertex
 * @param b Second vertex
 * @param c Third vertex
 * @param facing The direction its front faces
 */
static void box_roof_triangle(
    box_mesh_t *mesh,
    int32_t a,
    int32_t b,
    int32_t c,
    const vec3 facing)
{
    vec3 ab, ac, normal;
    glm_vec3_sub(mesh->vertices[b].position, mesh->vertices[a].position, ab);
    glm_vec3_sub(mesh->vertices[c].position, mesh->vertices[a].position, ac);
    glm_vec3_cross(ab, ac, normal);
    if (glm_vec3_dot(normal, ECS_CONST_CAST(float*, facing)) >= 0.0f) {
        box_mesh_triangle(mesh, a, b, c);
    } else {
        box_mesh_triangle(mesh, a, c, b);
    }
}

/** Add a sloped surface of a roof to its mesh: each face as a fan of triangles around its
 * center, each triangle a grid of steps along its edges.
 *
 * @param mesh The mesh
 * @param r The roof
 * @param faces The faces
 * @param steps Steps of the grids
 * @param top Whether to add the top, else the underside
 */
static void box_roof_surface(
    box_mesh_t *mesh,
    const box_roof_t *r,
    const box_roof_faces_t *faces,
    int32_t steps,
    bool top)
{
    int32_t *index = ecs_os_malloc_n(int32_t, (steps + 1) * (steps + 1));
    for (int32_t f = 0; f < faces->count; f ++) {
        const box_roof_face_t *face = &faces->faces[f];
        const double *n = r->n[face->plane];
        vec3 facing = { (float)(-r->k * n[0]), 1.0f, (float)(-r->k * n[1]) };
        if (!top) {
            glm_vec3_negate(facing);
        }

        bool corner = !r->concave && box_roof_corner_fan(faces, face);
        double center[2] = { 0.0, 0.0 };
        const double *c = faces->v[face->v[0]];
        if (!corner) {
            for (int32_t m = 0; m < face->count; m ++) {
                center[0] += faces->v[face->v[m]][0] / face->count;
                center[1] += faces->v[face->v[m]][1] / face->count;
            }

            c = center;
        }

        for (int32_t m = corner; m < face->count - corner; m ++) {
            int32_t ia = face->v[m], ib = face->v[(m + 1) % face->count];
            const double *a = faces->v[ia], *b = faces->v[ib];
            for (int32_t i = 0; i <= steps; i ++) {
                for (int32_t j = 0; i + j <= steps; j ++) {
                    double x[2];
                    box_roof_grid(c, a, b, i, j, steps, x);
                    index[i * (steps + 1) + j] =
                        box_roof_surface_vertex(mesh, r, face->plane, x, top);
                }
            }

            for (int32_t i = 0; i < steps; i ++) {
                for (int32_t j = 0; i + j < steps; j ++) {
                    int32_t p00 = index[i * (steps + 1) + j];
                    int32_t p10 = index[(i + 1) * (steps + 1) + j];
                    int32_t p01 = index[i * (steps + 1) + j + 1];
                    box_roof_triangle(mesh, p00, p10, p01, facing);
                    if (i + j + 2 <= steps) {
                        int32_t p11 = index[(i + 1) * (steps + 1) + j + 1];
                        box_roof_triangle(mesh, p10, p11, p01, facing);
                    }
                }
            }
        }
    }

    ecs_os_free(index);
}

/** Add the fascia of a roof to its mesh: a vertical band from the underside to the top along
 * every edge of a face that no other face shares, in the steps of the faces.
 *
 * @param mesh The mesh
 * @param r The roof
 * @param faces The faces
 * @param steps Steps of the grids
 */
static void box_roof_fascia(
    box_mesh_t *mesh,
    const box_roof_t *r,
    const box_roof_faces_t *faces,
    int32_t steps)
{
    for (int32_t f = 0; f < faces->count; f ++) {
        const box_roof_face_t *face = &faces->faces[f];
        for (int32_t m = 0; m < face->count; m ++) {
            int32_t ia = face->v[m], ib = face->v[(m + 1) % face->count];
            bool shared = false;
            for (int32_t g = 0; g < faces->count && !shared; g ++) {
                const box_roof_face_t *other = &faces->faces[g];
                for (int32_t o = 0; o < other->count && g != f; o ++) {
                    if (other->v[o] == ib && other->v[(o + 1) % other->count] == ia) {
                        shared = true;
                    }
                }
            }

            if (shared) {
                continue;
            }

            const double *a = faces->v[ia], *b = faces->v[ib];
            double dx = b[0] - a[0], dz = b[1] - a[1], len = sqrt(dx * dx + dz * dz);
            vec3 normal = { (float)(dz / len), 0.0f, (float)(-dx / len) };
            vec3 right = { normal[2], 0.0f, -normal[0] };
            int32_t previous[2] = { -1, -1 };
            for (int32_t s = 0; s <= steps; s ++) {
                double x[2];
                box_roof_edge_point(a, b, s, steps, x);
                double y = box_roof_envelope(r, x) + box_roof_sink(r, x, NULL);
                vec3 bottom = { (float)x[0], (float)y, (float)x[1] };
                vec3 top = { (float)x[0], (float)(y + r->rise), (float)x[1] };
                float u = glm_vec3_dot(bottom, right);
                int32_t vb = box_mesh_vertex(mesh, bottom, normal, u, -bottom[1]);
                int32_t vt = box_mesh_vertex(mesh, top, normal, u, -top[1]);
                if (previous[0] >= 0) {
                    box_roof_triangle(mesh, previous[0], vb, vt, normal);
                    box_roof_triangle(mesh, previous[0], vt, previous[1], normal);
                }

                previous[0] = vb;
                previous[1] = vt;
            }
        }
    }
}

/** Steps of the grid of the faces of a roof: one without sag, else enough that no step is
 * longer than BOX_ROOF_SAG_STEP across the extended footprint.
 *
 * @param r The roof
 * @return The steps
 */
static int32_t box_roof_steps(
    const box_roof_t *r)
{
    double extent = 0.0;
    int32_t result = 1;
    if (r->sag > 0.0) {
        for (int32_t i = 0; i < r->count; i ++) {
            for (int32_t j = i + 1; j < r->count; j ++) {
                double dx = r->outer[j][0] - r->outer[i][0], dz = r->outer[j][1] - r->outer[i][1];
                extent = fmax(extent, sqrt(dx * dx + dz * dz));
            }
        }

        result = (int32_t)ceil(extent / BOX_ROOF_SAG_STEP);
        result = result < 1 ? 1 : result > BOX_ROOF_SAG_STEPS ? BOX_ROOF_SAG_STEPS : result;
    }

    return result;
}

/** Key of the mesh of a Roof: its parameters, quantized.
 *
 * @param in The Roof
 * @param key The key
 */
static void box_roof_key(
    const box_shape_input_t *in,
    box_shape_key_t *key)
{
    box_roof_key_t *k = (box_roof_key_t*)key;
    box_roof_params_t params;
    if (!box_roof_params(in->value, &params)) {
        goto done;
    }

    key->i[0] = params.count;
    key->i[1] = params.form;
    key->i[2] = ((params.ridge_edge % params.count) + params.count) % params.count;
    key->i[3] = 1;
    for (int32_t i = 0; i < params.count; i ++) {
        k->points[i][0] = box_shape_quantize(params.points[i][0]);
        k->points[i][1] = box_shape_quantize(params.points[i][1]);
    }

    k->pitch = box_shape_quantize(glm_clamp(params.pitch, 0.02f, 1.4f));
    k->level_eaves = params.level_eaves;
    k->overhang = box_shape_quantize(glm_clamp(params.overhang, 0.0f, 100.0f));
    k->thickness = box_shape_quantize(fmaxf(params.thickness, 0.0f));
    k->sag = box_shape_quantize(glm_clamp(params.sag, 0.0f, 100.0f));
    k->columns = params.columns;
    k->flare = params.flare;
    k->half_hip = params.form == RoofHalfHip
        ? box_shape_quantize(glm_clamp(params.half_hip, 0.0f, 1.0f)) : 0.0f;

done:
    return;
}

/** Construct the faces of a concave roof.
 *
 * @param r Roof geometry
 * @param faces Faces of the roof
 */
static void box_roof_concave_faces(
    const box_roof_t *r,
    box_roof_faces_t *faces)
{
    vec4 v[BOX_ROOF_CORNERS];
    ecs_vec_t triangles;
    ecs_vec_init_t(NULL, &triangles, int, 0);
    for (int i = 0; i < r->count; i++) {
        v[i][0] = faces->v[i][0] = r->outer[i][0];
        v[i][1] = faces->v[i][1] = r->outer[i][1];
        v[i][2] = 0;
        v[i][3] = (i + 1) % r->count;
    }

    faces->vertex_count = r->count;
    if (box_triangulate(v, r->count, r->count, &triangles)) {
        const int *ix = ecs_vec_first(&triangles);
        for (int i = 0; i < ecs_vec_count(&triangles); i += 3) {
            box_roof_face_t *face = &faces->faces[faces->count++];
            *face = (box_roof_face_t){
                .count = 3, .v = { ix[i], ix[i + 1], ix[i + 2] }, .plane = ix[i]
            };
        }
    }

    ecs_vec_fini_t(NULL, &triangles, int);
}

/** Generate the mesh of a Roof from its key: the top, and with thickness the underside and
 * the fascia, in the units of the footprint.
 *
 * @param in The Roof
 * @param key The key
 * @param mesh The mesh
 */
static void box_roof_generate(
    const box_shape_input_t *in,
    const box_shape_key_t *key,
    box_mesh_t *mesh)
{
    const box_roof_key_t *k = (const box_roof_key_t*)key;
    box_roof_params_t params = {
        .count = key->i[0], .form = key->i[1], .ridge_edge = key->i[2], .pitch = k->pitch,
        .level_eaves = k->level_eaves, .overhang = k->overhang,
        .thickness = k->thickness, .sag = k->sag,
        .half_hip = k->half_hip, .flare = k->flare, .columns = k->columns
    };
    box_roof_t r;
    box_roof_faces_t *faces = NULL;
    (void)in;
    if (!key->i[3]) {
        goto done;
    }

    ecs_os_memcpy(params.points, k->points, ECS_SIZEOF(params.points));
    box_roof_solve(&params, &r);
    faces = ecs_os_calloc_t(box_roof_faces_t);
    if (r.concave) {
        box_roof_concave_faces(&r, faces);
    } else {
        box_roof_faces(&r, faces);
    }

    int32_t steps = box_roof_steps(&r);
    if (r.concave || r.flare || (r.columns > 0 && r.sag > 0)) {
        steps = glm_max(steps, r.concave ? 16 : r.flare ? 5 : glm_min(r.columns, 16));
    }

    box_roof_surface(mesh, &r, faces, steps, true);
    if (r.rise > 0.0) {
        box_roof_surface(mesh, &r, faces, steps, false);
        box_roof_fascia(mesh, &r, faces, steps);
    }

done:
    ecs_os_free(faces);
}

bool box_roof_edge(
    const Roof *roof,
    int32_t edge,
    RoofEdge *out)
{
    box_roof_params_t params;
    box_roof_t r;
    bool result = false;
    ecs_os_memset_t(out, 0, RoofEdge);
    if (!box_roof_params(roof, &params) || edge < 0 || edge >= params.count) {
        goto done;
    }

    box_roof_solve(&params, &r);
    double a[2] = { params.points[edge][0], params.points[edge][1] };
    double b[2] = { params.points[(edge + 1) % params.count][0],
        params.points[(edge + 1) % params.count][1] };
    double length = sqrt((b[0] - a[0]) * (b[0] - a[0]) + (b[1] - a[1]) * (b[1] - a[1]));
    out->length = (float)length;
    result = true;
    for (int32_t i = 0; i < r.count; i ++) {
        if (r.input[i] == edge) {
            out->gable = !r.eave[i];
        }
    }

    if (out->gable || params.level_eaves) {
        double from, to;
        double peak = box_roof_peak(&r, a, b, &from, &to);
        double x[2] = { a[0] + (b[0] - a[0]) * from, a[1] + (b[1] - a[1]) * from };
        out->start = (float)(box_roof_envelope(&r, a) + box_roof_sink(&r, a, NULL));
        out->end = (float)(box_roof_envelope(&r, b) + box_roof_sink(&r, b, NULL));
        out->peak = (float)(peak + box_roof_sink(&r, x, NULL));
        out->peak_from = (float)(from * length);
        out->peak_to = (float)(to * length);
    }

done:
    return result;
}

float box_roof_height(
    const Roof *roof,
    float x,
    float z)
{
    box_roof_params_t params;
    box_roof_t r;
    float result = 0.0f;
    if (box_roof_params(roof, &params)) {
        double p[2] = { x, z };
        box_roof_solve(&params, &r);
        result = (float)(box_roof_envelope(&r, p) + box_roof_sink(&r, p, NULL));
    }

    return result;
}

/** The roof_edge function: the underside of the Roof of an entity over an edge.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The entity and the edge
 * @param result Receives the RoofEdge, zeroed without a Roof
 */
static void box_roof_edge_fn(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    ecs_entity_t e = *(ecs_entity_t*)argv[0].ptr;
    int32_t edge = *(int32_t*)argv[1].ptr;
    bool alive = e && ecs_is_alive(ctx->world, e);
    const Roof *roof = alive ? ecs_get(ctx->world, e, Roof) : NULL;
    (void)argc;
    if (alive) {
        ecs_function_read(ctx, e, ecs_id(Roof));
    }

    if (roof) {
        box_roof_edge(roof, edge, result->ptr);
    } else {
        ecs_os_memset_t(result->ptr, 0, RoofEdge);
    }
}

/** The roof_height function: the height of the underside of the Roof of an entity above a
 * point.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The entity, x and z
 * @param result Receives the height, 0 without a Roof
 */
static void box_roof_height_fn(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    ecs_entity_t e = *(ecs_entity_t*)argv[0].ptr;
    bool alive = e && ecs_is_alive(ctx->world, e);
    const Roof *roof = alive ? ecs_get(ctx->world, e, Roof) : NULL;
    (void)argc;
    if (alive) {
        ecs_function_read(ctx, e, ecs_id(Roof));
    }

    *(float*)result->ptr = roof
        ? box_roof_height(roof, *(float*)argv[1].ptr, *(float*)argv[2].ptr) : 0.0f;
}

void box_geometry_roof_init(
    ecs_world_t *world)
{
    box_owned_hooks(world, Roof, BOX_OWNED_VEC(Roof, footprint, PlanPoint));
    box_types_default(world, Roof, { .form = RoofHip, .pitch = 0.7853982f,
        .overhang = 0.4f, .thickness = 0.15f, .half_hip = 0.4f });
    box_shape_register(world, &(box_shape_desc_t){
        .component = ecs_id(Roof),
        .key = box_roof_key,
        .generate = box_roof_generate,
        .key_size = ECS_SIZEOF(box_roof_key_t)
    });
    ecs_function(world, {
        .name = "roof_edge",
        .return_type = ecs_id(RoofEdge),
        .params = {
            { .name = "entity", .type = ecs_id(ecs_entity_t) },
            { .name = "edge", .type = ecs_id(ecs_i32_t) }
        },
        .callback = box_roof_edge_fn,
        .reactive = true
    });
    ecs_function(world, {
        .name = "roof_height",
        .return_type = ecs_id(ecs_f32_t),
        .params = {
            { .name = "entity", .type = ecs_id(ecs_entity_t) },
            { .name = "x", .type = ecs_id(ecs_f32_t) },
            { .name = "z", .type = ecs_id(ecs_f32_t) }
        },
        .callback = box_roof_height_fn,
        .reactive = true
    });
}
