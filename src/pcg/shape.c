/**
 * @file pcg/shape.c
 * @brief The region of a pcg.Area: the shape of an entity measured as for a TexAreaDistance,
 * with its exact signed distance on the CPU, negative inside, as the GPU node computes it.
 */

#include "pcg.h"
#include "../terrain/tileset.h"
#include <math.h>

bool box_pcg_shape_init(
    const ecs_world_t *world,
    ecs_entity_t shape,
    float width,
    box_pcg_shape_t *out)
{
    static const double origin[3] = {0, 0, 0};
    ecs_os_memset_t(out, 0, box_pcg_shape_t);
    out->valid = shape && ecs_is_alive(world, shape) &&
        box_terrain_shape_distance(world, shape, origin, width, &out->d, out->bounds);

    return out->valid;
}

void box_pcg_shape_fini(
    box_pcg_shape_t *s)
{
    ecs_vec_fini_t(NULL, &s->d.points, vec2);
    ecs_os_memset_t(s, 0, box_pcg_shape_t);
}

/** Get the distance from a point to a segment.
 *
 * @param px X of the point
 * @param pz Z of the point
 * @param a The start
 * @param b The end
 * @return The distance
 */
static double box_pcg_segment_distance(
    double px,
    double pz,
    const float *a,
    const float *b)
{
    double ax = px - (double)a[0], az = pz - (double)a[1];
    double bx = (double)b[0] - (double)a[0], bz = (double)b[1] - (double)a[1];
    double len2 = bx * bx + bz * bz;
    double h = len2 > 1e-24 ? (ax * bx + az * bz) / len2 : 0.0;
    h = h < 0 ? 0 : h > 1 ? 1 : h;
    double dx = ax - bx * h, dz = az - bz * h;

    return sqrt(dx * dx + dz * dz);
}

/** Get the distance to an ellipse of half sizes a and b at a point along its axes, negative
 * inside.
 *
 * @param qx X along the first axis
 * @param qz Z along the second axis
 * @param a Half size along the first axis
 * @param b Half size along the second axis
 * @return The distance
 */
static double box_pcg_ellipse_distance(
    double qx,
    double qz,
    double a,
    double b)
{
    double rx = a > 1e-4 ? a : 1e-4, rz = b > 1e-4 ? b : 1e-4;
    double px = fabs(qx), pz = fabs(qz), k = rx * rx - rz * rz;
    double tx = 0.70710678, tz = 0.70710678;
    int32_t i;
    for (i = 0; i < 8; i ++) {
        double ex = k * tx * tx * tx / rx, ez = -k * tz * tz * tz / rz;
        double rr = sqrt((rx * tx - ex) * (rx * tx - ex) + (rz * tz - ez) * (rz * tz - ez));
        double qq = sqrt((px - ex) * (px - ex) + (pz - ez) * (pz - ez));
        if (qq < 1e-9) {
            break;
        }

        tx = ((px - ex) * rr / qq + ex) / rx;
        tz = ((pz - ez) * rr / qq + ez) / rz;
        tx = tx < 0 ? 0 : tx > 1 ? 1 : tx;
        tz = tz < 0 ? 0 : tz > 1 ? 1 : tz;
        double l = sqrt(tx * tx + tz * tz);
        tx /= l > 1e-12 ? l : 1e-12;
        tz /= l > 1e-12 ? l : 1e-12;
    }

    double dx = px - rx * tx, dz = pz - rz * tz, d = sqrt(dx * dx + dz * dz);
    double nx = px / rx, nz = pz / rz;

    return nx * nx + nz * nz < 1.0 ? -d : d;
}

/** Get the signed distance to an outline of points, by the even-odd rule for a polygon.
 *
 * @param s The shape
 * @param px X relative to the origin of the points
 * @param pz Z relative to the origin of the points
 * @return The distance
 */
static double box_pcg_outline_distance(
    const box_pcg_shape_t *s,
    double px,
    double pz)
{
    const vec2 *v = ecs_vec_first_t(&s->d.points, vec2);
    int32_t n = ecs_vec_count(&s->d.points), i;
    bool polygon = s->d.kind == ShapePolygon, inside = false;
    double result = 1e30;
    for (i = 0; i + 1 < n || (polygon && i < n); i ++) {
        const float *a = v[i], *b = v[(i + 1) % n];
        double d = box_pcg_segment_distance(px, pz, a, b);
        result = d < result ? d : result;
        if (polygon && (((double)a[1] > pz) != ((double)b[1] > pz))) {
            double t = (pz - (double)a[1]) / ((double)b[1] - (double)a[1]);
            inside ^= px < (double)a[0] + t * ((double)b[0] - (double)a[0]);
        }
    }

    if (s->d.width > 0) {
        result -= 0.5 * (double)s->d.width;
    } else if (inside) {
        result = -result;
    }

    return result;
}

double box_pcg_shape_distance(
    const box_pcg_shape_t *s,
    double x,
    double z)
{
    double result = 1e30;
    if (!s->valid) {
        goto done;
    }

    if (s->d.kind == ShapeEllipse || s->d.kind == ShapeRectangle) {
        double angle = (double)s->d.angle * GLM_PI / 180.0, c = cos(angle), sn = sin(angle);
        double rx = x - s->d.x - (double)s->d.center[0];
        double rz = z - s->d.z - (double)s->d.center[1];
        double qx = rx * c + rz * sn, qz = rz * c - rx * sn;
        double a = (double)s->d.half[0], b = (double)s->d.half[1];
        if (s->d.kind == ShapeEllipse) {
            result = box_pcg_ellipse_distance(qx, qz, a, b);
        } else {
            double ex = fabs(qx) - a, ez = fabs(qz) - b;
            double ox = ex > 0 ? ex : 0, oz = ez > 0 ? ez : 0;
            double in = ex > ez ? ex : ez;
            result = sqrt(ox * ox + oz * oz) + (in < 0 ? in : 0);
        }

        if (s->d.width > 0) {
            result = fabs(result) - 0.5 * (double)s->d.width;
        }
    } else {
        result = box_pcg_outline_distance(s, x - s->d.x, z - s->d.z);
    }

done:
    return result;
}

uint64_t box_pcg_shape_hash(
    const box_pcg_shape_t *s,
    uint64_t h)
{
    h = box_hash_bytes(h, &s->valid, ECS_SIZEOF(bool));
    if (s->valid) {
        h = box_terrain_distance_hash(&s->d, h);
    }

    return h;
}
