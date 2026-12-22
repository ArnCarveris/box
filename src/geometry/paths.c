/**
 * @file geometry/paths.c
 * @brief Validation, evaluation and sampling of Path2D and Path3D components.
 */

#include "paths.h"
#include "../std/std.h"
#include <limits.h>
#include <math.h>

bool box_path_finite(
    const float *values,
    int count)
{
    bool result = true;
    for (int i = 0; result && i < count; i ++) {
        result = isfinite(values[i]);
    }

    return result;
}

double box_path_signed_area(
    const float *points,
    int32_t count)
{
    double result = 0;
    for (int32_t i = 0; i < count; i ++) {
        int32_t next = (i + 1) % count;
        result += (double)points[2 * i] * points[2 * next + 1] -
            (double)points[2 * next] * points[2 * i + 1];
    }

    return result;
}

/** Test whether two points are exactly equal.
 *
 * @param a The first point.
 * @param b The second point.
 * @param dimensions The number of coordinates.
 * @return True if all coordinates are equal.
 */
static bool box_path_equal(
    const float *a,
    const float *b,
    int dimensions)
{
    bool result = true;
    for (int i = 0; result && i < dimensions; i ++) {
        result = a[i] == b[i];
    }

    return result;
}

/** Resolve a segment to the four points of its cubic Bezier.
 *
 * @param p0 Anchor before the segment, used by a Catmull-Rom segment.
 * @param p1 Start anchor of the segment.
 * @param p2 End anchor of the segment.
 * @param p3 Anchor after the segment, used by a Catmull-Rom segment.
 * @param control1 First control point, used by a cubic Bezier segment.
 * @param control2 Second control point, used by a cubic Bezier segment.
 * @param kind The segment kind.
 * @param dimensions The number of coordinates.
 * @param out Receives the four cubic points, unused coordinates set to 0.
 */
static void box_path_cubic(const float *p0, const float *p1, const float *p2,
    const float *p3, const float *control1, const float *control2, PathSegmentKind kind,
    int dimensions, vec3 out[4])
{
    float dt[3] = {0};
    if (kind == PathCentripetal) {
        const float *points[] = {p0, p1, p2, p3};
        for (int j = 0; j < 3; j ++) {
            for (int i = 0; i < dimensions; i ++) {
                float d = points[j + 1][i] - points[j][i];
                dt[j] += d * d;
            }
            dt[j] = fmaxf(sqrtf(sqrtf(dt[j])), 1e-5f);
        }
    }
    for (int k = 0; k < 4; k ++) {
        glm_vec3_zero(out[k]);
    }
    for (int i = 0; i < dimensions; i ++) {
        out[0][i] = p1[i];
        out[3][i] = p2[i];
        if (kind == PathCubicBezier) {
            out[1][i] = control1[i];
            out[2][i] = control2[i];
        } else if (kind == PathCentripetal) {
            float d = (p2[i] - p1[i]) / dt[1];
            out[1][i] = p1[i] + dt[1] / 3 * (d + (p1[i] - p0[i]) / dt[0] -
                (p2[i] - p0[i]) / (dt[0] + dt[1]));
            out[2][i] = p2[i] - dt[1] / 3 * (d + (p3[i] - p2[i]) / dt[2] -
                (p3[i] - p1[i]) / (dt[1] + dt[2]));
        } else if (kind == PathCatmullRom) {
            out[1][i] = p1[i] + (p2[i] - p0[i]) / 6;
            out[2][i] = p2[i] - (p3[i] - p1[i]) / 6;
        } else {
            out[1][i] = p1[i] + (p2[i] - p1[i]) / 3;
            out[2][i] = p1[i] + (p2[i] - p1[i]) * (2.0f / 3);
        }
    }
}

int box_path_steps(
    int32_t value)
{
    int result = value > BOX_PATH_MAX_STEPS ? BOX_PATH_MAX_STEPS : value;

    return result <= 0 ? BOX_PATH_STEPS : result;
}

#define BOX_PATH_IMPLEMENT(D, POINT, SEGMENT, PATH) \
bool box_path##D##_valid(const PATH *path) \
{ \
    if (!path || !box_path_finite(path->start, D)) { \
        return false; \
    } \
    int count = ecs_vec_count(&path->segments); \
    if (count <= 0) { \
        return false; \
    } \
    if (count > (INT_MAX / (int)sizeof(POINT) - 1) / BOX_PATH_MAX_STEPS - 1) { \
        ecs_err("path segment capacity exceeded"); \
        return false; \
    } \
    const SEGMENT *segments = ecs_vec_first(&path->segments); \
    if (!segments) { \
        return false; \
    } \
    for (int i = 0; i < count; i ++) { \
        const SEGMENT *s = &segments[i]; \
        if ((s->kind != PathLine && s->kind != PathCubicBezier && \
                s->kind != PathCatmullRom && s->kind != PathCentripetal) || \
            !box_path_finite(s->end, D) || \
            (s->kind == PathCubicBezier && (!box_path_finite(s->control1, D) || \
                !box_path_finite(s->control2, D)))) { \
            return false; \
        } \
    } \
    return true; \
} \
int box_path##D##_count(const PATH *path) \
{ \
    int count = ecs_vec_count(&path->segments); \
    const SEGMENT *segments = ecs_vec_first(&path->segments); \
    return count + (path->closed && \
        !box_path_equal(segments[count - 1].end, path->start, D)); \
} \
static const float* box_path##D##_anchor(const PATH *path, int index) \
{ \
    int count = ecs_vec_count(&path->segments); \
    const SEGMENT *segments = ecs_vec_first(&path->segments); \
    return index > 0 && index <= count ? segments[index - 1].end : path->start; \
} \
PathSegmentKind box_path##D##_cubic(const PATH *path, int index, vec3 out[4]) \
{ \
    int count = ecs_vec_count(&path->segments); \
    int total = box_path##D##_count(path); \
    const SEGMENT *segments = ecs_vec_first(&path->segments); \
    const SEGMENT *s = index < count ? &segments[index] : NULL; \
    PathSegmentKind kind = s ? s->kind : path->closing == PathCloseLine ? PathLine : \
        path->closing == PathCloseCurved ? PathCentripetal : \
        (segments[count - 1].kind >= PathCatmullRom ? segments[count - 1].kind : PathLine); \
    int previous, next; \
    if (path->closed) { \
        previous = (index - 1 + total) % total; \
        next = (index + 2) % total; \
    } else { \
        previous = index ? index - 1 : 0; \
        next = index + 2 <= total ? index + 2 : total; \
    } \
    box_path_cubic(box_path##D##_anchor(path, previous), box_path##D##_anchor(path, index), \
        box_path##D##_anchor(path, index + 1), box_path##D##_anchor(path, next), \
        s ? s->control1 : NULL, s ? s->control2 : NULL, kind, D, out); \
    if (path->quadratic_ends && !path->closed && kind >= PathCatmullRom) { \
        vec3 third; \
        glm_vec3_sub(out[3], out[0], third); \
        glm_vec3_scale(third, 1.0f / 3, third); \
        if (total == 1) { \
            glm_vec3_add(out[0], third, out[1]); \
            glm_vec3_sub(out[3], third, out[2]); \
        } else if (index == 0) { \
            glm_vec3_sub(out[2], third, out[1]); \
        } else if (index == total - 1) { \
            glm_vec3_add(out[1], third, out[2]); \
        } \
    } \
    return kind; \
} \
bool box_path##D##_evaluate(const PATH *path, float t, POINT out) \
{ \
    if (!isfinite(t) || t < 0 || t > 1 || !box_path##D##_valid(path)) { \
        return false; \
    } \
    int total = box_path##D##_count(path); \
    double parameter = (double)t * total; \
    int index = (int)fmin(floor(parameter), total - 1); \
    vec3 cubic[4], point; \
    box_path##D##_cubic(path, index, cubic); \
    box_curve_cubic3(cubic[0], cubic[1], cubic[2], cubic[3], (float)(parameter - index), point); \
    ecs_os_memcpy(out, point, sizeof(POINT)); \
    return box_path_finite(out, D); \
} \
bool box_path##D##_sample_steps(const ecs_world_t *world, ecs_entity_t entity, int steps, \
    ecs_vec_t *points) \
{ \
    const PATH *path = entity && ecs_is_alive(world, entity) ? \
        ecs_get(world, entity, PATH) : NULL; \
    if (!box_path##D##_valid(path)) { \
        return false; \
    } \
    steps = box_path_steps(steps); \
    int total = box_path##D##_count(path); \
    int length = 1; \
    for (int i = 0; i < total; i ++) { \
        vec3 cubic[4]; \
        length += box_path##D##_cubic(path, i, cubic) == PathLine ? 1 : steps; \
    } \
    if ((int64_t)ecs_vec_count(points) + length > INT_MAX / (int)sizeof(POINT)) { \
        ecs_err("path sample allocation exceeds capacity"); \
        return false; \
    } \
    ecs_vec_set_size_t(NULL, points, POINT, ecs_vec_count(points) + length); \
    POINT *first = ecs_vec_append_t(NULL, points, POINT); \
    ecs_os_memcpy(*first, path->start, sizeof(POINT)); \
    for (int i = 0; i < total; i ++) { \
        vec3 cubic[4], point; \
        int count = box_path##D##_cubic(path, i, cubic) == PathLine ? 1 : steps; \
        for (int j = 1; j <= count; j ++) { \
            POINT *sample = ecs_vec_append_t(NULL, points, POINT); \
            if (j == count) { \
                glm_vec3_copy(cubic[3], point); \
            } else { \
                box_curve_cubic3(cubic[0], cubic[1], cubic[2], cubic[3], \
                    (float)j / count, point); \
            } \
            ecs_os_memcpy(*sample, point, sizeof(POINT)); \
        } \
    } \
    if (path->closed) { \
        ecs_vec_remove_last(points); \
    } \
    return true; \
} \
bool box_path##D##_sample(const ecs_world_t *world, ecs_entity_t entity, ecs_vec_t *points) \
{ \
    return box_path##D##_sample_steps(world, entity, BOX_PATH_STEPS, points); \
}

BOX_PATH_IMPLEMENT(2, vec2, PathSegment2D, Path2D)
BOX_PATH_IMPLEMENT(3, vec3, PathSegment3D, Path3D)

bool box_path_spans(
    const float *points,
    int32_t count,
    int32_t stride,
    int32_t dimensions)
{
    bool result = false;
    for (int32_t i = 1; i < count && !result; i ++) {
        result = !box_path_equal(points, points + i * stride, dimensions);
    }

    return result;
}

const char* box_path_check(
    const ecs_world_t *world,
    ecs_entity_t entity,
    bool three,
    int32_t closed,
    int steps,
    ecs_vec_t *points)
{
    const char *reason = NULL;
    const Path2D *p2 = NULL;
    const Path3D *p3 = NULL;
    if (entity && ecs_is_alive(world, entity)) {
        p2 = three ? NULL : ecs_get(world, entity, Path2D);
        p3 = three ? ecs_get(world, entity, Path3D) : NULL;
    }

    if (!p2 && !p3) {
        reason = three ? "missing Path3D with at least one segment" :
            "missing Path2D with at least one segment";
        goto done;
    }

    if (three ? !box_path3_valid(p3) : !box_path2_valid(p2)) {
        reason = "path has no usable segments or contains invalid coordinates";
        goto done;
    }

    bool path_closed = three ? p3->closed : p2->closed;
    if (closed >= 0 && path_closed != (bool)closed) {
        reason = closed ? "profile path must be closed" : "contour path must be open";
        goto done;
    }

    int32_t count = 0;
    bool span = false;
    if (points) {
        int32_t dimensions = three ? 3 : 2;
        int32_t first = ecs_vec_count(points);
        bool ok = three ? box_path3_sample_steps(world, entity, steps, points) :
            box_path2_sample_steps(world, entity, steps, points);
        if (!ok) {
            reason = "path has no usable segments or contains invalid coordinates";
            goto done;
        }

        const float *data = (const float*)ecs_vec_first(points) + first * dimensions;
        count = ecs_vec_count(points) - first;
        span = box_path_spans(data, count, dimensions, dimensions);
        if (span && closed == 1 && !three) {
            if (count < 3) {
                reason = "closed path needs at least three distinct points";
            } else if (fabs(box_path_signed_area(data, count)) < 1e-8) {
                reason = "closed path has zero area; correct its footprint";
            }
        }
    } else {
        const float *start = three ? p3->start : p2->start;
        int32_t total = three ? box_path3_count(p3) : box_path2_count(p2);
        for (int32_t i = 0; i < total && !span; i ++) {
            vec3 cubic[4];
            if (three) {
                box_path3_cubic(p3, i, cubic);
            } else {
                box_path2_cubic(p2, i, cubic);
            }

            span = box_path_spans(cubic[0], 4, 3, three ? 3 : 2) ||
                !box_path_equal(start, cubic[0], three ? 3 : 2);
        }
    }

    if (!span) {
        reason = "path is degenerate; move a point away from the start";
    }
done:
    return reason;
}

/** Append a fitted segment ending at the given point.
 *
 * @param path Path geometry
 * @param kind Kind of segment to append
 * @param end Segment endpoint
 */
static void box_fit_append(
    Path3D *path,
    PathSegmentKind kind,
    vec3 end)
{
    PathSegment3D *segment = ecs_vec_append_t(NULL, &path->segments, PathSegment3D);
    *segment = (PathSegment3D){ .kind = kind };
    glm_vec3_copy(end, segment->end);
}

/** Fit a quadratic curve to a sequence of stroke samples.
 *
 * @param points Points of the stroke
 * @param lengths Accumulated lengths along the stroke
 * @param count Number of stroke samples
 * @param tolerance Maximum deviation from the stroke
 * @param middle Receives the fitted control point
 * @return True within the requested tolerance
 */
static bool box_fit_parabola(
    vec3 *points,
    const float *lengths,
    int count,
    float tolerance,
    vec3 middle)
{
    vec3 chord;
    glm_vec3_sub(points[count - 1], points[0], chord);
    vec3 axis = {0}, flat_midpoint;
    glm_vec3_lerp(points[0], points[count - 1], 0.5f, flat_midpoint);
    float chord2 = glm_vec3_norm2(chord);
    float sag2 = 0;
    for (int i = 1; chord2 > 0 && i < count - 1; i ++) {
        vec3 offset, normal;
        glm_vec3_sub(points[i], flat_midpoint, offset);
        glm_vec3_scale(chord, glm_vec3_dot(offset, chord) / chord2, normal);
        glm_vec3_sub(offset, normal, normal);
        float distance2 = glm_vec3_norm2(normal);
        if (distance2 > sag2) {
            sag2 = distance2;
            glm_vec3_scale(offset, glm_vec3_dot(chord, offset) / glm_vec3_norm2(offset), axis);
            glm_vec3_sub(chord, axis, axis);
        }
    }

    float along = glm_vec3_dot(axis, chord);
    float *params = ecs_os_malloc_n(float, count);
    params[0] = 0;
    params[count - 1] = 1;
    for (int i = 1; i < count - 1; i ++) {
        vec3 offset;
        glm_vec3_sub(points[i], points[0], offset);
        params[i] = along > 0 ? glm_clamp(glm_vec3_dot(axis, offset) / along,
            params[i - 1], 1) : lengths[i] / lengths[count - 1];
    }

    bool fits = false;
    for (int iteration = 0; iteration < 32; iteration ++) {
        vec3 bend = {0};
        float sum = 0;
        for (int i = 1; i < count - 1; i ++) {
            float t = params[i], basis = 4 * t * (1 - t);
            float weight = basis * (lengths[i + 1] - lengths[i - 1]);
            for (int k = 0; k < 3; k ++) {
                bend[k] += weight * (points[i][k] - points[0][k] - t * chord[k]);
            }

            sum += weight * basis;
        }

        if (sum <= 0) {
            break;
        }

        glm_vec3_scale(bend, 1 / sum, bend);
        float worst = 0;
        for (int i = 1; i < count - 1; i ++) {
            float t = params[i], basis = 4 * t * (1 - t);
            vec3 error, tangent;
            for (int k = 0; k < 3; k ++) {
                error[k] = points[i][k] - points[0][k] - t * chord[k] - basis * bend[k];
                tangent[k] = chord[k] + 4 * (1 - 2 * t) * bend[k];
            }

            worst = fmaxf(worst, glm_vec3_norm2(error));
            float speed = glm_vec3_norm2(tangent);
            if (speed > 0) {
                params[i] = glm_clamp(t + glm_vec3_dot(error, tangent) / speed,
                    params[i - 1], params[i + 1]);
            }
        }

        if (worst <= tolerance * tolerance) {
            glm_vec3_lerp(points[0], points[count - 1], 0.5f, middle);
            glm_vec3_add(middle, bend, middle);
            fits = true;
            break;
        }
    }

    ecs_os_free(params);

    return fits;
}

/** Approximate a stroke with line and curve segments.
 *
 * @param path Path geometry
 * @param points Points of the stroke
 * @param lengths Accumulated lengths along the stroke
 * @param count Number of stroke samples
 * @param tolerance Maximum deviation from the stroke
 */
static void box_fit_stroke(
    Path3D *path,
    vec3 *points,
    const float *lengths,
    int count,
    float tolerance)
{
    int last = count - 1;
    bool *anchor = ecs_os_calloc_n(bool, count);
    anchor[0] = anchor[last] = true;
    glm_vec3_copy(points[0], path->start);
    box_fit_append(path, PathLine, points[last]);

    for (;;) {
        box_path_arc_t arc;
        if (!box_path_arc_init3(path, &arc)) {
            box_path_arc_fini(&arc);
            break;
        }

        int added = 0, span = 0, first = 0;
        for (int end = 1; end < count; end ++) {
            if (!anchor[end]) {
                continue;
            }

            float worst = tolerance * tolerance;
            int split = first;
            for (int i = first + 1; i < end; i ++) {
                float t = (lengths[i] - lengths[first]) / (lengths[end] - lengths[first]);
                vec3 p;
                box_path_arc_eval(&arc, glm_lerp(arc.anchors[span], arc.anchors[span + 1], t),
                    p, NULL);
                float error = glm_vec3_distance2(p, points[i]);
                if (error > worst) {
                    worst = error;
                    split = i;
                }
            }

            if (split != first) {
                anchor[split] = true;
                added ++;
            }

            first = end;
            span ++;
        }

        box_path_arc_fini(&arc);
        if (!added) {
            break;
        }

        ecs_vec_clear(&path->segments);
        vec3 middle;
        if (span == 1 && box_fit_parabola(points, lengths, count, tolerance, middle)) {
            path->quadratic_ends = true;
            box_fit_append(path, PathCatmullRom, middle);
            box_fit_append(path, PathCatmullRom, points[last]);
            break;
        }

        for (int i = 1; i < count; i ++) {
            if (anchor[i]) {
                box_fit_append(path, PathCentripetal, points[i]);
            }
        }
    }

    ecs_os_free(anchor);
}

/** Fit the path supplied by a script.
 *
 * @param ctx Script function context
 * @param argc Number of script arguments
 * @param argv Script arguments
 * @param result Receives the result
 */
static void box_path_fit_fn(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    (void)ctx;
    (void)argc;
    const ecs_vec_t *samples = argv[0].ptr;
    vec3 *points = ecs_vec_first(samples);
    int count = ecs_vec_count(samples);
    float tolerance = *(float*)argv[1].ptr;
    Path3D *path = result->ptr;
    ecs_vec_clear(&path->segments);
    path->closed = false;
    path->closing = PathCloseAuto;
    path->quadratic_ends = false;
    glm_vec3_zero(path->start);
    if (!count || !isfinite(tolerance) || tolerance < 0) {
        goto done;
    }

    float *lengths = ecs_os_malloc_n(float, count);
    lengths[0] = 0;
    for (int i = 1; i < count; i ++) {
        lengths[i] = lengths[i - 1] + glm_vec3_distance(points[i - 1], points[i]);
    }

    if (isfinite(lengths[count - 1]) && lengths[count - 1] > 0) {
        box_fit_stroke(path, points, lengths, count, tolerance);
    } else if (box_path_finite(points[0], 3)) {
        glm_vec3_copy(points[0], path->start);
    }

    ecs_os_free(lengths);
done:
    return;
}

/** Include the extrema of a curve along one axis in its bounds.
 *
 * @param v Coordinate to include
 * @param min Minimum coordinates
 * @param max Maximum coordinates
 */
static void box_path_axis_bounds(
    const float v[4],
    float *min,
    float *max)
{
    *min = fminf(*min, fminf(v[0], v[3]));
    *max = fmaxf(*max, fmaxf(v[0], v[3]));
    double a = v[3] - 3.0 * v[2] + 3.0 * v[1] - v[0];
    double b = v[0] - 2.0 * v[1] + v[2], c = v[1] - v[0];
    double disc = b * b - a * c;
    if (disc <= 0) {
        goto done;
    }

    double q = -b - copysign(sqrt(disc), b);
    double roots[2] = { a ? q / a : -1, q ? c / q : -1 };
    for (int i = 0; i < 2; i ++) {
        double t = roots[i], u = 1.0 - t;
        if (t > 0 && t < 1) {
            float value = (float)(u*u*u*v[0] + 3*t*u*u*v[1] + 3*t*t*u*v[2] + t*t*t*v[3]);
            *min = fminf(*min, value);
            *max = fmaxf(*max, value);
        }
    }
done:
    return;
}

/** Return the horizontal bounds of a path to a script.
 *
 * @param ctx Script function context
 * @param argc Number of script arguments
 * @param argv Script arguments
 * @param result Receives the result
 */
static void box_path_bounds_xz_fn(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    const Path3D *path = argv[0].ptr;
    float angle = *(float*)argv[1].ptr, co = cosf(angle), si = sinf(angle);
    float *out = result->ptr;
    out[0] = out[2] = co * path->start[0] + si * path->start[2];
    out[1] = out[3] = co * path->start[2] - si * path->start[0];
    (void)ctx;
    (void)argc;
    if (ecs_vec_count(&path->segments)) {
        int count = box_path3_count(path);
        for (int i = 0; i < count; i ++) {
            vec3 cp[4];
            float x[4], z[4];
            box_path3_cubic(path, i, cp);
            for (int j = 0; j < 4; j ++) {
                x[j] = co * cp[j][0] + si * cp[j][2];
                z[j] = co * cp[j][2] - si * cp[j][0];
            }

            box_path_axis_bounds(x, &out[0], &out[2]);
            box_path_axis_bounds(z, &out[1], &out[3]);
        }
    }
}

void box_geometry_paths_init(
    ecs_world_t *world)
{
    box_owned_hooks(world, Path2D, BOX_OWNED_VEC(Path2D, segments, PathSegment2D));
    box_owned_hooks(world, Path3D, BOX_OWNED_VEC(Path3D, segments, PathSegment3D));
    ecs_add_pair(world, ecs_id(Path2D), EcsOnInstantiate, EcsInherit);
    ecs_add_pair(world, ecs_id(Path3D), EcsOnInstantiate, EcsInherit);

    ecs_function(world, {
        .name = "path_bounds_xz", .return_type = ecs_id(vec4),
        .params = {{ .name = "path", .type = ecs_id(Path3D) },
            { .name = "yaw", .type = ecs_id(ecs_f32_t) }},
        .callback = box_path_bounds_xz_fn
    });
    ecs_function(world, {
        .name = "path_fit", .return_type = ecs_id(Path3D),
        .params = {{ .name = "samples", .type = flecs_script_vector_type(world, ecs_id(vec3)) },
            { .name = "tolerance", .type = ecs_id(ecs_f32_t) }},
        .callback = box_path_fit_fn
    });
}
