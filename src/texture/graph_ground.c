/**
 * @file texture/graph_ground.c
 * @brief The TexFootprint node kind of texture graphs: the objects that stand on the ground,
 * the TexAreaDistance node kind: the signed distance to a shape on the ground, the TexPathValue
 * node kind: a value along a line on the ground, and the TexWindShadow node kind: where wind drops
 * sand around obstacles.
 */

#include "texture.h"
#include <float.h>
#include <math.h>

/** Whether a shape of a TexFootprint is within its range of an area.
 *
 * @param fp The TexFootprint
 * @param s The shape
 * @param area World x and z of the least and the greatest corner of the area
 * @return Whether it is
 */
static bool box_texture_footprint_near(
    const TexFootprint *fp,
    const TexFootprintShape *s,
    const double *area)
{
    double x = fp->x + s->center[0], z = fp->z + s->center[1];
    double dx = glm_max(glm_max(area[0] - x, x - area[2]), 0.0);
    double dz = glm_max(glm_max(area[1] - z, z - area[3]), 0.0);

    return sqrt(dx * dx + dz * dz) - hypot(s->half[0], s->half[1]) <= fp->range;
}

/** Pack the shapes of a TexFootprint: per shape (center, half) and (the angle as a fraction of a
 * turn in bits 0..15, the plateau in 16..23, the kind in 24..25, the profile in 26..27, contact
 * in 28; height, rim, base).
 *
 * On DomainWorld the centers are relative to the origin of the window, so a graph changes only
 * when its own shapes do. With a range only the first max of the shapes within range of the area,
 * which the engine writes widest first.
 *
 * @param node The TexFootprint
 * @param origin The origin of the window on DomainWorld, NULL for none
 * @param area The area of the graph on DomainWorld, NULL for none
 * @param max Most shapes
 * @param out Receives two vec4 per shape
 * @param count Receives the number of shapes written
 * @return Why a shape is invalid, NULL when they are valid
 */
static char* box_texture_footprint_pack(
    const void *node,
    const double *origin,
    const double *area,
    int32_t max,
    uint32_t *out,
    int32_t *count)
{
    const TexFootprint *fp = node;
    const TexFootprintShape *shapes = ecs_vec_first(&fp->shapes);
    bool culls = area && fp->range > 0;
    char *result = NULL;
    int32_t i, n = ecs_vec_count(&fp->shapes);
    *count = 0;
    if (n > max && !culls) {
        result = flecs_asprintf("has %d shapes, more than %d", n, max);
    }

    for (i = 0; i < n && !result; i ++) {
        const TexFootprintShape *s = &shapes[i];
        uint32_t *v = &out[*count * 8];
        double turn = fmod((double)s->angle / 360.0, 1.0);
        float plateau = glm_clamp(s->plateau, 0.0f, 1.0f);
        if (!(s->half[0] >= 0) || !(s->half[1] >= 0) || !isfinite(s->half[0]) ||
            !isfinite(s->half[1]) || !isfinite(s->angle))
        {
            result = flecs_asprintf("shape %d has an invalid size or angle", i);
        }

        if (result || *count >= max || (culls && !box_texture_footprint_near(fp, s, area))) {
            continue;
        }

        float center[2] = {
            origin ? (float)(fp->x + s->center[0] - origin[0]) : s->center[0],
            origin ? (float)(fp->z + s->center[1] - origin[1]) : s->center[1]
        };
        turn = turn < 0 ? turn + 1.0 : turn;
        ecs_os_memcpy(&v[0], center, 2 * ECS_SIZEOF(float));
        ecs_os_memcpy(&v[2], s->half, 2 * ECS_SIZEOF(float));
        v[4] = ((uint32_t)(turn * 65536.0) & 0xffffu) |
            ((uint32_t)(plateau * 255.0f + 0.5f) << 16) |
            (((uint32_t)s->kind & 3u) << 24) |
            (((uint32_t)s->profile & 3u) << 26) |
            ((s->contact ? 1u : 0u) << 28);
        ecs_os_memcpy(&v[5], &s->height, ECS_SIZEOF(float));
        ecs_os_memcpy(&v[6], &s->rim, ECS_SIZEOF(float));
        ecs_os_memcpy(&v[7], &s->base, ECS_SIZEOF(float));
        (*count) ++;
    }

    return result;
}

/** Get a segment of the outline of a TexAreaDistance.
 *
 * @param d The TexAreaDistance
 * @param points Its points
 * @param index Index of the segment
 * @param out Receives x and z of the start and the end relative to the origin of the node
 */
static void box_texture_area_segment(
    const TexAreaDistance *d,
    const vec2 *points,
    int32_t index,
    double *out)
{
    int32_t n = ecs_vec_count(&d->points), next = index + 1 < n ? index + 1 : 0;
    out[0] = points[index][0];
    out[1] = points[index][1];
    out[2] = points[next][0];
    out[3] = points[next][1];
}

/** Get the segments of the outline of a TexAreaDistance: a polygon closes back to its first
 * point, an ellipse and a rectangle have none.
 *
 * @param d The TexAreaDistance
 * @return Number of segments
 */
static int32_t box_texture_area_segments(
    const TexAreaDistance *d)
{
    int32_t n = ecs_vec_count(&d->points);
    int32_t result = d->kind == ShapePolygon ? (n > 2 ? n : n - 1) :
        d->kind == ShapePolyline ? n - 1 : 0;

    return result > 0 ? result : 0;
}

/** Get the distance from a point to a segment.
 *
 * @param x X of the point
 * @param z Z of the point
 * @param s X and z of the start and the end of the segment
 * @return The distance
 */
static double box_texture_area_segment_distance(
    double x,
    double z,
    const double *s)
{
    double ex = s[2] - s[0], ez = s[3] - s[1], px = x - s[0], pz = z - s[1];
    double len = ex * ex + ez * ez;
    double h = len > 0.0 ? glm_clamp((px * ex + pz * ez) / len, 0.0, 1.0) : 0.0;

    return hypot(px - ex * h, pz - ez * h);
}

/** Measure a point against the outline of a polygon: its distance to the nearest segment and
 * whether it is inside by the even-odd rule.
 *
 * @param d The TexAreaDistance
 * @param x X of the point relative to the origin of the node
 * @param z Z of the point
 * @param inside Receives whether it is inside
 * @return The distance
 */
static double box_texture_area_measure(
    const TexAreaDistance *d,
    double x,
    double z,
    bool *inside)
{
    const vec2 *points = ecs_vec_first(&d->points);
    int32_t i, n = box_texture_area_segments(d);
    double best = DBL_MAX;
    *inside = false;
    for (i = 0; i < n; i ++) {
        double s[4];
        box_texture_area_segment(d, points, i, s);
        best = glm_min(best, box_texture_area_segment_distance(x, z, s));
        if ((s[1] > z) != (s[3] > z) &&
            x < s[0] + (z - s[1]) * (s[2] - s[0]) / (s[3] - s[1]))
        {
            *inside = !*inside;
        }
    }

    return best;
}

/** Pack the outline of a TexAreaDistance: the reference point a texel counts the crossings of
 * the polygon to and whether it is inside, the center of an ellipse or rectangle, then (start,
 * end) of each segment, relative to the origin of the window on DomainWorld.
 *
 * With an area only the segments within range of it, plus half the width: the distance beyond
 * them is out of range, and the segment from a texel to the reference point, both in the area,
 * crosses no other segment. The reference point is the farthest of nine points of the area.
 *
 * @param node The TexAreaDistance
 * @param origin The origin of the window on DomainWorld, NULL for none
 * @param area The area of the graph on DomainWorld, NULL for none
 * @param max Most elements
 * @param out Receives a vec4 per element
 * @param count Receives the number of elements written
 * @return Why the shape is invalid, NULL when it is valid
 */
char* box_texture_area_pack(
    const void *node,
    const double *origin,
    const double *area,
    int32_t max,
    uint32_t *out,
    int32_t *count)
{
    const TexAreaDistance *d = node;
    const vec2 *points = ecs_vec_first(&d->points);
    double ox = origin ? origin[0] - d->x : 0.0, oz = origin ? origin[1] - d->z : 0.0;
    double reach = (double)d->range + (d->width > 0.0f ? 0.5 * (double)d->width : 0.0);
    int32_t i, n = box_texture_area_segments(d), written = 2;
    char *result = NULL;
    float header[4] = {0};
    *count = 0;
    if (!isfinite(d->range) || !isfinite(d->width) || !isfinite(d->angle) ||
        !isfinite(d->half[0]) || !isfinite(d->half[1]))
    {
        result = flecs_asprintf("has an invalid range, width, angle or size");
        goto done;
    }

    for (i = 0; i < ecs_vec_count(&d->points); i ++) {
        if (!isfinite(points[i][0]) || !isfinite(points[i][1])) {
            result = flecs_asprintf("point %d is not finite", i);
            goto done;
        }
    }

    double rect[4] = { -DBL_MAX, -DBL_MAX, DBL_MAX, DBL_MAX };
    if (area) {
        rect[0] = area[0] - d->x;
        rect[1] = area[1] - d->z;
        rect[2] = area[2] - d->x;
        rect[3] = area[3] - d->z;
    }

    double rx = area ? 0.5 * (rect[0] + rect[2]) : 0.0, rz = area ? 0.5 * (rect[1] + rect[3]) : 0.0;
    bool inside = false;
    if (d->kind == ShapePolygon && n > 0) {
        double best = -1.0;
        int32_t k;
        if (!area) {
            rx = points[0][0];
            rz = points[0][1];
            for (i = 0; i < ecs_vec_count(&d->points); i ++) {
                rx = glm_min(rx, (double)points[i][0]);
                rz = glm_min(rz, (double)points[i][1]);
            }

            rx -= 1.0;
            rz -= 1.0;
        }

        for (k = 0; area && k < 9; k ++) {
            double x = rect[0] + (rect[2] - rect[0]) * (double)(k % 3) * 0.5;
            double z = rect[1] + (rect[3] - rect[1]) * (double)(k / 3) * 0.5;
            bool in;
            double dist = box_texture_area_measure(d, x, z, &in);
            if (dist > best) {
                best = dist;
                rx = x;
                rz = z;
            }
        }

        box_texture_area_measure(d, rx, rz, &inside);
    }

    header[0] = (float)(rx - ox);
    header[1] = (float)(rz - oz);
    ecs_os_memcpy(&out[0], header, 2 * ECS_SIZEOF(float));
    out[2] = inside ? 1u : 0u;
    out[3] = 0;
    header[0] = (float)((double)d->center[0] - ox);
    header[1] = (float)((double)d->center[1] - oz);
    ecs_os_memcpy(&out[4], header, 2 * ECS_SIZEOF(float));
    const float *scales = ecs_vec_first(&d->scales);
    bool tapered = false;
    if (d->kind == ShapePolyline && n && ecs_vec_count(&d->scales) == n + 1) {
        for (i = 0; i <= n && !tapered; i ++) {
            tapered = scales[i] != 1.0f;
        }
    }

    if (tapered) {
        int32_t first = 0, last = n;
        if (area) {
            first = n;
            last = 0;
            for (i = 0; i < n; i ++) {
                double dx = fmax(rect[0] - fmax(points[i][0], points[i + 1][0]),
                    fmin(points[i][0], points[i + 1][0]) - rect[2]);
                double dz = fmax(rect[1] - fmax(points[i][1], points[i + 1][1]),
                    fmin(points[i][1], points[i + 1][1]) - rect[3]);
                if (dx <= reach && dz <= reach) {
                    first = i < first ? i : first;
                    last = i + 1;
                }
            }

            if (first >= last) {
                *count = written;
                goto done;
            }
        }

        if (last - first + 1 > max - written) {
            result = flecs_asprintf("too many tapered path points (%d)", last - first + 1);
            goto done;
        }

        out[3] = 1;
        for (i = first; i <= last; i ++) {
            float v[4] = { (float)(points[i][0] - ox), (float)(points[i][1] - oz),
                scales[i], 0 };
            ecs_os_memcpy(&out[written * 4], v, ECS_SIZEOF(v));
            written ++;
        }

        *count = written;
        goto done;
    }

    for (i = 0; i < n; i ++) {
        double s[4];
        box_texture_area_segment(d, points, i, s);
        double dx = glm_max(glm_max(rect[0] - glm_max(s[0], s[2]),
            glm_min(s[0], s[2]) - rect[2]), 0.0);
        double dz = glm_max(glm_max(rect[1] - glm_max(s[1], s[3]),
            glm_min(s[1], s[3]) - rect[3]), 0.0);
        if (area && dx * dx + dz * dz > reach * reach) {
            continue;
        }

        if (written >= max) {
            result = flecs_asprintf("has more than %d segments within range of a window",
                max - 2);
            goto done;
        }

        float v[4] = { (float)(s[0] - ox), (float)(s[1] - oz), (float)(s[2] - ox),
            (float)(s[3] - oz) };
        ecs_os_memcpy(&out[written * 4], v, 4 * ECS_SIZEOF(float));
        written ++;
    }

    *count = written;
done:
    return result;
}

/** Pack the line of a TexPathValue: per segment (start, end) and (value at the start, value at
 * the end), relative to the origin of the window on DomainWorld. With an area only the segments
 * within range of it.
 *
 * @param node The TexPathValue
 * @param origin The origin of the window on DomainWorld, NULL for none
 * @param area The area of the graph on DomainWorld, NULL for none
 * @param max Most segments
 * @param out Receives two vec4 per segment
 * @param count Receives the number of segments written
 * @return Why the line is invalid, NULL when it is valid
 */
static char* box_texture_path_value_pack(
    const void *node,
    const double *origin,
    const double *area,
    int32_t max,
    uint32_t *out,
    int32_t *count)
{
    const TexPathValue *pv = node;
    const vec3 *points = ecs_vec_first(&pv->points);
    double ox = origin ? origin[0] - pv->x : 0.0, oz = origin ? origin[1] - pv->z : 0.0;
    double reach = (double)pv->range;
    int32_t i, n = ecs_vec_count(&pv->points);
    char *result = NULL;
    *count = 0;
    if (!isfinite(pv->range) || !isfinite(pv->blend)) {
        result = flecs_asprintf("has an invalid range or blend");
        goto done;
    }

    for (i = 0; i < n; i ++) {
        if (!isfinite(points[i][0]) || !isfinite(points[i][1]) || !isfinite(points[i][2])) {
            result = flecs_asprintf("point %d is not finite", i);
            goto done;
        }
    }

    for (i = 0; i + 1 < n; i ++) {
        const float *a = points[i], *b = points[i + 1];
        if (area) {
            double dx = glm_max(glm_max(area[0] - pv->x - glm_max(a[0], b[0]),
                glm_min(a[0], b[0]) - (area[2] - pv->x)), 0.0);
            double dz = glm_max(glm_max(area[1] - pv->z - glm_max(a[1], b[1]),
                glm_min(a[1], b[1]) - (area[3] - pv->z)), 0.0);
            if (dx * dx + dz * dz > reach * reach) {
                continue;
            }
        }

        if (*count >= max) {
            result = flecs_asprintf("has more than %d segments within range of a window", max);
            goto done;
        }

        float v[8] = { (float)(a[0] - ox), (float)(a[1] - oz), (float)(b[0] - ox),
            (float)(b[1] - oz), a[2], b[2], 0.0f, 0.0f };
        ecs_os_memcpy(&out[*count * 8], v, 8 * ECS_SIZEOF(float));
        (*count) ++;
    }

done:
    return result;
}

/** Get the reach of a TexWindShadow node on DomainWorld: the longer of its walks upwind and
 * downwind, and the texel its bilinear reads span.
 *
 * @param node The TexWindShadow
 * @param texel Meters between neighbouring texels
 * @return Texels
 */
static float box_texture_wind_shadow_reach(
    const void *node,
    float texel)
{
    const TexWindShadow *wind = node;
    float reach = glm_max(wind->reach, wind->windward > 0 ? wind->windward_reach : 0.0f);
    float steps = glm_min(reach / texel, (float)BOX_TEX_WIND_SHADOW_STEPS);

    return steps > 0 ? steps + 2.0f : 0.0f;
}

void box_texture_ground_register(
    ecs_world_t *world)
{
    box_texture_node_register(world, &(box_texture_node_desc_t){
        .component = ecs_id(TexFootprint),
        .output = TexVector,
        .params = {
            { "range", offsetof(TexFootprint, range), ECS_SIZEOF(float), BOX_TEXTURE_PARAM_F32 }
        },
        .array = {
            .name = "shapes",
            .offset = offsetof(TexFootprint, shapes),
            .size = ECS_SIZEOF(TexFootprintShape),
            .max = BOX_TEX_FOOTPRINT_SHAPES,
            .stride = 2,
            .pack = box_texture_footprint_pack,
            .area = true
        },
        .function = "box_tex_footprint",
        .file = "etc/shaders/texture_nodes/footprint.wgsl"
    });

    box_texture_node_register(world, &(box_texture_node_desc_t){
        .component = ecs_id(TexAreaDistance),
        .output = TexScalar,
        .params = {
            { "kind", offsetof(TexAreaDistance, kind), ECS_SIZEOF(int32_t),
                BOX_TEXTURE_PARAM_I32 },
            { "width", offsetof(TexAreaDistance, width), ECS_SIZEOF(float),
                BOX_TEXTURE_PARAM_F32 },
            { "range", offsetof(TexAreaDistance, range), ECS_SIZEOF(float),
                BOX_TEXTURE_PARAM_F32 },
            { "angle", offsetof(TexAreaDistance, angle), ECS_SIZEOF(float),
                BOX_TEXTURE_PARAM_F32 },
            { "half", offsetof(TexAreaDistance, half), ECS_SIZEOF(vec2), BOX_TEXTURE_PARAM_F32 }
        },
        .array = {
            .name = "points",
            .offset = offsetof(TexAreaDistance, points),
            .size = ECS_SIZEOF(vec2),
            .max = BOX_TEX_AREA_SEGMENTS + 2,
            .pack = box_texture_area_pack,
            .area = true
        },
        .function = "box_tex_area_distance",
        .file = "etc/shaders/texture_nodes/area_distance.wgsl"
    });

    box_texture_node_register(world, &(box_texture_node_desc_t){
        .component = ecs_id(TexPathValue),
        .output = TexScalar,
        .params = {
            { "range", offsetof(TexPathValue, range), ECS_SIZEOF(float),
                BOX_TEXTURE_PARAM_F32 },
            { "blend", offsetof(TexPathValue, blend), ECS_SIZEOF(float),
                BOX_TEXTURE_PARAM_F32 }
        },
        .array = {
            .name = "points",
            .offset = offsetof(TexPathValue, points),
            .size = ECS_SIZEOF(vec3),
            .max = BOX_TEX_PATH_SEGMENTS,
            .stride = 2,
            .pack = box_texture_path_value_pack,
            .area = true
        },
        .function = "box_tex_path_value",
        .file = "etc/shaders/texture_nodes/path_value.wgsl"
    });

    box_texture_node_register(world, &(box_texture_node_desc_t){
        .component = ecs_id(TexWindShadow),
        .output = TexScalar,
        .inputs = {
            { "height", offsetof(TexWindShadow, height), TexScalar, "height_value",
                offsetof(TexWindShadow, height_value) },
            { "distance", offsetof(TexWindShadow, distance), TexScalar }
        },
        .params = {
            { "direction", offsetof(TexWindShadow, direction), 8, BOX_TEXTURE_PARAM_F32 },
            { "angle_min", offsetof(TexWindShadow, angle_min), 4, BOX_TEXTURE_PARAM_F32 },
            { "angle_max", offsetof(TexWindShadow, angle_max), 4, BOX_TEXTURE_PARAM_F32 },
            { "length_min", offsetof(TexWindShadow, length_min), 4, BOX_TEXTURE_PARAM_F32 },
            { "length_max", offsetof(TexWindShadow, length_max), 4, BOX_TEXTURE_PARAM_F32 },
            { "taper", offsetof(TexWindShadow, taper), 4, BOX_TEXTURE_PARAM_F32 },
            { "reach", offsetof(TexWindShadow, reach), 4, BOX_TEXTURE_PARAM_F32 },
            { "height_min", offsetof(TexWindShadow, height_min), 4, BOX_TEXTURE_PARAM_F32 },
            { "windward", offsetof(TexWindShadow, windward), 4, BOX_TEXTURE_PARAM_F32 },
            { "windward_reach", offsetof(TexWindShadow, windward_reach), 4,
                BOX_TEXTURE_PARAM_F32 }
        },
        .function = "box_tex_wind_shadow",
        .file = "etc/shaders/texture_nodes/wind_shadow.wgsl",
        .flags = BOX_TEXTURE_NODE_NEIGHBOURHOOD,
        .reach = box_texture_wind_shadow_reach
    });
}
