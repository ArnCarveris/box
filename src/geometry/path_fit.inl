static void box_fit_append(Path3D *path, PathSegmentKind kind, vec3 end)
{
    PathSegment3D *segment = ecs_vec_append_t(NULL, &path->segments, PathSegment3D);
    *segment = (PathSegment3D){ .kind = kind };
    glm_vec3_copy(end, segment->end);
}

static bool box_fit_parabola(vec3 *points, const float *lengths, int count,
    float tolerance, vec3 middle)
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

static void box_fit_stroke(Path3D *path, vec3 *points, const float *lengths,
    int count, float tolerance)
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

static void box_path_fit_fn(const ecs_function_ctx_t *ctx, int32_t argc,
    const ecs_value_t *argv, ecs_value_t *result)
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
        return;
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
}

static void box_path_axis_bounds(const float v[4], float *min, float *max)
{
    *min = fminf(*min, fminf(v[0], v[3]));
    *max = fmaxf(*max, fmaxf(v[0], v[3]));
    double a = v[3] - 3.0 * v[2] + 3.0 * v[1] - v[0];
    double b = v[0] - 2.0 * v[1] + v[2], c = v[1] - v[0];
    double disc = b * b - a * c;
    if (disc <= 0) {
        return;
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
}

static void box_path_bounds_xz_fn(const ecs_function_ctx_t *ctx, int32_t argc,
    const ecs_value_t *argv, ecs_value_t *result)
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
