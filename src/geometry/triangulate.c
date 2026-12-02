/**
 * @file geometry/triangulate.c
 * @brief Ear clipping triangulation of profiles with holes and the polygon tests it uses.
 */

#include "paths.h"
#include <limits.h>
#include <math.h>

/** Compute the 2D cross product of (b - a) and (c - a) in double precision.
 *
 * @param a The origin point
 * @param b The first point
 * @param c The second point
 * @return The signed cross product, positive if a, b, c turn counterclockwise
 */
static double box_cross2(
    const float *a,
    const float *b,
    const float *c)
{
    return ((double)b[0] - a[0]) * ((double)c[1] - a[1]) -
        ((double)b[1] - a[1]) * ((double)c[0] - a[0]);
}

/** Test whether two 2D points are exactly equal.
 *
 * @param a The first point
 * @param b The second point
 * @return True if both coordinates are equal
 */
static bool box_equal2(
    const float *a,
    const float *b)
{
    return a[0] == b[0] && a[1] == b[1];
}

/** Test whether segments ab and cd intersect, ignoring segments that share an endpoint.
 *
 * @param a Start of the first segment
 * @param b End of the first segment
 * @param c Start of the second segment
 * @param d End of the second segment
 * @return True if the segments intersect and share no endpoint
 */
bool box_intersects(
    const float *a,
    const float *b,
    const float *c,
    const float *d)
{
    return !(box_equal2(a, c) || box_equal2(a, d) || box_equal2(b, c) || box_equal2(b, d)) &&
        box_cross2(a, b, c) * box_cross2(a, b, d) <= 0 &&
        box_cross2(c, d, a) * box_cross2(c, d, b) <= 0;
}

/** Even-odd point in polygon test over profile points linked by their next index (w).
 *
 * @param points The profile points
 * @param count Number of points
 * @param x The x coordinate of the test point
 * @param z The z coordinate of the test point
 * @return True if the point is inside
 */
bool box_polygon_contains(
    const vec4 *points,
    int count,
    float x,
    float z)
{
    bool inside = false;
    for (int i = 0; i < count; i ++) {
        const float *a = points[i], *b = points[(int)points[i][3]];
        if ((a[1] > z) != (b[1] > z) &&
            x < (b[0] - a[0]) * (z - a[1]) / (b[1] - a[1]) + a[0])
        {
            inside = !inside;
        }
    }

    return inside;
}

/** Triangulate a profile by bridging holes into the outer ring and ear clipping.
 *
 * @param points The profile points, outer ring first followed by hole rings
 * @param count Number of points
 * @param outer Number of points in the outer ring
 * @param triangles Output vector of int triangle indices, cleared on failure
 * @return True if triangulation succeeded
 */
bool box_triangulate(
    const vec4 *points,
    int count,
    int outer,
    ecs_vec_t *triangles)
{
    bool success = false;
    if (count > INT_MAX / (int)(sizeof(int) * 9)) {
        ecs_err("profile triangulation capacity exceeded");
        goto error;
    }

    int capacity = count * 3;
    int *polygon = ecs_os_malloc_n(int, capacity);
    int *merged = ecs_os_malloc_n(int, capacity);
    if (!polygon || !merged) {
        ecs_os_free(polygon);
        ecs_os_free(merged);
        goto error;
    }

    int length = outer;
    for (int i = 0; i < outer; i ++) {
        polygon[i] = i;
    }

    for (int first = outer; first < count;) {
        int end = first + 1;
        while (end < count && points[end][2] == points[first][2]) {
            end ++;
        }

        int n = end - first, best_i = -1, best_j = -1;
        double best = INFINITY;
        for (int i = 0; i < length; i ++) {
            for (int j = first; j < end; j ++) {
                const float *a = points[polygon[i]], *b = points[j];
                bool valid = box_polygon_contains(points, count,
                    (a[0] + b[0]) * 0.5f, (a[1] + b[1]) * 0.5f);
                for (int k = 0; valid && k < count; k ++) {
                    valid = !box_intersects(a, b, points[k], points[(int)points[k][3]]);
                }

                for (int k = 0; valid && k < length; k ++) {
                    valid = !box_intersects(a, b, points[polygon[k]],
                        points[polygon[(k + 1) % length]]);
                }

                double dx = (double)a[0] - b[0], dy = (double)a[1] - b[1];
                double distance = dx * dx + dy * dy;
                if (valid && distance < best) {
                    best = distance;
                    best_i = i;
                    best_j = j - first;
                }
            }
        }

        if (best_i < 0 || length + n + 2 > capacity) {
            goto done;
        }

        int next = 0;
        for (int i = 0; i < length; i ++) {
            merged[next ++] = polygon[i];
            if (i == best_i) {
                for (int j = 0; j <= n; j ++) {
                    merged[next ++] = first + (best_j + j) % n;
                }

                merged[next ++] = polygon[i];
            }
        }

        int *swap = polygon;
        polygon = merged;
        merged = swap;
        length = next;
        first = end;
    }
    while (length > 2) {
        bool found = false;
        for (int i = 0; i < length; i ++) {
            int ia = polygon[(i + length - 1) % length], ib = polygon[i];
            int ic = polygon[(i + 1) % length];
            const float *a = points[ia], *b = points[ib], *c = points[ic];
            bool ear = box_cross2(a, b, c) > 1e-8;
            for (int j = 0; ear && j < length; j ++) {
                const float *p = points[polygon[j]];
                if (box_equal2(p, a) || box_equal2(p, b) || box_equal2(p, c)) {
                    continue;
                }

                if (box_cross2(a, b, p) >= -1e-8 && box_cross2(b, c, p) >= -1e-8 &&
                    box_cross2(c, a, p) >= -1e-8)
                {
                    ear = false;
                }
            }

            if (ear) {
                *ecs_vec_append_t(NULL, triangles, int) = ia;
                *ecs_vec_append_t(NULL, triangles, int) = ib;
                *ecs_vec_append_t(NULL, triangles, int) = ic;
                for (int j = i; j + 1 < length; j ++) {
                    polygon[j] = polygon[j + 1];
                }

                length --;
                found = true;
                break;
            }
        }

        if (!found) {
            goto done;
        }
    }

    success = true;
done:
    ecs_os_free(polygon);
    ecs_os_free(merged);
    if (!success) {
        ecs_vec_clear(triangles);
        ecs_err("profile triangulation failed");
    }
error:
    return success;
}
