/**
 * @file terrain/path_edits.c
 * @brief Find the terrain windows affected by edits to a path.
 */

#include "tileset.h"
#include <math.h>

/** Compare path points in world coordinates including their scales.
 *
 * @param a Previous path
 * @param i Index in the previous path
 * @param b Updated path
 * @param j Index in the updated path
 * @return Whether the points coincide
 */
static bool box_terrain_same_point(
    const TexAreaDistance *a,
    int i,
    const TexAreaDistance *b,
    int j)
{
    const vec2 *p = ecs_vec_first(&a->points);
    const vec2 *q = ecs_vec_first(&b->points);
    const float *u = ecs_vec_first(&a->scales);
    const float *v = ecs_vec_first(&b->scales);

    return a->x + p[i][0] == b->x + q[j][0] && a->z + p[i][1] == b->z + q[j][1] &&
        (ecs_vec_count(&a->scales) > i ? u[i] : 1.0f) ==
        (ecs_vec_count(&b->scales) > j ? v[j] : 1.0f);
}

void box_terrain_segment_edit(
    ecs_vec_t *dirty,
    const float *p,
    const float *q,
    double x,
    double z,
    double reach)
{
    double *b = ecs_vec_grow_t(NULL, dirty, double, 4);
    b[0] = x + fmin(p[0], q[0]) - reach;
    b[1] = z + fmin(p[1], q[1]) - reach;
    b[2] = x + fmax(p[0], q[0]) + reach;
    b[3] = z + fmax(p[1], q[1]) + reach;
}

void box_terrain_path_edits(
    ecs_vec_t *dirty,
    const TexAreaDistance *a,
    const TexAreaDistance *b,
    double reach)
{
    int n = ecs_vec_count(&a->points), m = ecs_vec_count(&b->points);
    int start = 0, end = 0;
    while (start < n && start < m && box_terrain_same_point(a, start, b, start)) {
        start ++;
    }
    while (end < n - start && end < m - start &&
        box_terrain_same_point(a, n - end - 1, b, m - end - 1))
    {
        end ++;
    }

    for (int k = 0; k < 2; k ++) {
        const TexAreaDistance *d = k ? b : a;
        const vec2 *p = ecs_vec_first(&d->points);
        int count = ecs_vec_count(&d->points);
        for (int i = start ? start - 1 : 0; i + 1 < count && i < count - end; i ++) {
            if (n == m && box_terrain_same_point(a, i, b, i) &&
                box_terrain_same_point(a, i + 1, b, i + 1))
            {
                continue;
            }

            box_terrain_segment_edit(dirty, p[i], p[i + 1], d->x, d->z, reach);
        }
    }
}
