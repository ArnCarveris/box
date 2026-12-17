static bool box_course_host(ecs_entity_t id)
{
    return id == ecs_id(Shell) || id == ecs_id(Sweep) || id == ecs_id(Box);
}

static const Courses *box_shape_courses(const ecs_world_t *w, ecs_entity_t e,
                                        const box_shape_t *shape)
{
    if (!box_course_host(shape->desc.component)) {
        return NULL;
    }
    const Courses *c = ecs_get(w, e, Courses);
    return c && c->pattern <= CoursesBrick && c->height > 0 && c->length > 0 &&
                   (c->relief > 0 || c->bevel > 0)
               ? c
               : NULL;
}

static bool box_courses_baked(const ecs_world_t *w, ecs_entity_t e)
{
    const ShapeMesh *s = ecs_get(w, e, ShapeMesh);
    const box_mesh_cache_t *cache = box_mesh_cache_of(w);
    return s && box_course_host(box_mesh_cache_component(cache, s->mesh)) &&
           box_mesh_cache_get(cache, s->mesh)->colors;
}

typedef struct course_span_t {
    const Courses *c;
    const box_surface_data_t *sweep;
    const Roof *roof;
    float corner[3];
    float length, height, rx, rz;
    vec3 start, along;
    int side;
    bool reversed;
} course_span_t;

typedef struct course_section_t {
    vec3 foot, up, normal;
    float height, depth;
} course_section_t;

static rgb course_tint(rgb a, rgb b, float mix, float shade)
{
    return (rgb){glm_clamp((a.r + (b.r - a.r) * mix) * shade, 1, 255),
                 glm_clamp((a.g + (b.g - a.g) * mix) * shade, 1, 255),
                 glm_clamp((a.b + (b.b - a.b) * mix) * shade, 1, 255)};
}

static course_section_t course_section(const course_span_t *span, float at)
{
    course_section_t s = {.height = span->height, .up = {0, 1, 0}};
    if (span->sweep) {
        const box_surface_data_t *d = span->sweep;
        float distance = glm_clamp(at, 0, span->length);
        float v = box_surface_sweep_parameter(d, distance / span->length);
        vec3 corners[3], n;
        for (int i = 0; i < 3; i++) {
            box_surface_point(d, 0, span->corner[i], v, corners[i], n);
        }
        glm_vec3_center(corners[0], corners[1], s.foot);
        glm_vec3_sub(corners[0], corners[1], s.normal);
        glm_vec3_sub(corners[2], corners[0], s.up);
        s.depth = glm_vec3_norm(s.normal) * 0.5f;
        s.height = glm_vec3_norm(s.up);
        glm_vec3_normalize(s.normal);
        glm_vec3_normalize(s.up);
        if (at != distance) {
            vec3 along;
            glm_vec3_cross(s.up, s.normal, along);
            glm_vec3_muladds(along, at - distance, s.foot);
        }
    } else if (span->rx) {
        float angle = at * 2 * GLM_PI / span->length;
        float x = sinf(angle), z = cosf(angle);
        s.foot[0] = span->rx * x;
        s.foot[2] = span->rz * z;
        s.normal[0] = span->rz * x;
        s.normal[2] = span->rx * z;
        glm_vec3_normalize(s.normal);
    } else {
        for (int i = 0; i < 3; i++) {
            s.foot[i] = span->start[i] + span->along[i] * at;
        }
        s.normal[0] = -span->along[2];
        s.normal[2] = span->along[0];
    }
    return s;
}

static void course_point(course_section_t *s, float y, float depth, vec3 p)
{
    glm_vec3_copy(s->foot, p);
    glm_vec3_muladds(s->up, y, p);
    glm_vec3_muladds(s->normal, depth, p);
}

static void course_block(box_mesh_t *m, const course_span_t *span, float left, float right,
                         float bottom, float top, int seed, rgb color)
{
    const Courses *c = span->c;
    float relief = fmaxf(c->relief, c->bevel);
    float offset = relief * (0.37f + primitive_rand(seed, 1) * (span->sweep ? 0.45f : 0.81f));
    float bevel = c->bevel * (span->sweep ? 1 : 0.5f + 0.6f * primitive_rand(seed, 2));
    float half_gap = c->joint * 0.5f;
    left += half_gap;
    right -= half_gap;
    if (right - left < 0.01f) {
        return;
    }
    course_section_t end[] = {course_section(span, left), course_section(span, right)};
    if (span->rx) {
        course_section_t mid = course_section(span, (left + right) * 0.5f);
        for (int i = 0; i < 2; i++) {
            vec3 delta;
            glm_vec3_sub(mid.foot, end[i].foot, delta);
            float lift = glm_vec3_dot(delta, mid.normal);
            glm_vec3_muladds(mid.normal, lift, end[i].foot);
            glm_vec3_copy(mid.normal, end[i].normal);
            end[i].depth = -lift;
        }
    }
    float low = bottom + half_gap;
    float high[2];
    float b = fminf(bevel, fminf((right - left) * 0.23f, offset * 0.75f));
    for (int i = 0; i < 2; i++) {
        float h = end[i].height;
        if (span->roof && top >= span->height - fabsf(span->roof->sag) -
                                     (offset + c->length) * fabsf(tanf(span->roof->pitch))) {
            vec3 p;
            course_point(&end[i], 0, offset, p);
            h += box_roof_height(span->roof, p[0], p[2]);
        }
        high[i] = fminf(top, h) - half_gap;
        if (span->sweep && top == span->height) {
            high[i] = h + (bottom == 0 ? offset : -half_gap);
        }
    }
    for (int i = 0; i < 2; i++) {
        if (high[i] < low + 0.005f) {
            if (!span->sweep || high[1 - i] <= low + 0.01f) {
                return;
            }
            float fraction = (low + 0.005f - high[i]) / (high[1 - i] - high[i]);
            float at = i ? right - fraction * (right - left) : left + fraction * (right - left);
            end[i] = course_section(span, at);
            high[i] = low + 0.005f;
        }
        b = fminf(b, 0.4f * (high[i] - low));
    }
    vec3 rim[2][4], face[4];
    rgb edge = course_tint(color, color, 0, span->sweep ? 1 : 1.04f);
    rgb side = course_tint(color, color, 0, 0.92f);
    for (int k = 0; k < 2; k++) {
        int sign = k ? -1 : 1;
        for (int j = 0; j < 4; j++) {
            int i = j == 1 || j == 2;
            float y = j < 2 ? low : high[i];
            float d = (span->sweep ? end[i].depth : 0) + offset;
            if (k && !span->sweep) {
                course_point(&end[i], y, end[i].depth - 0.002f, rim[k][j]);
                continue;
            }
            course_point(&end[i], y, sign * (d - b), rim[k][j]);
            course_point(&end[i], y + (j < 2 ? b : -b), sign * d, face[j]);
        }
        if (k && !span->sweep) {
            break;
        }
        if (b > 0) {
            float f = b / (right - left);
            for (int i = 0; i < 4; i += 2) {
                vec3 delta;
                glm_vec3_sub(face[i + 1], face[i], delta);
                glm_vec3_muladds(delta, f, face[i]);
                glm_vec3_muladds(delta, -f, face[i + 1]);
            }
            for (int i = 0; i < 4; i++) {
                int j = (i + sign + 4) % 4;
                primitive_face(m, face[i], rim[k][i], rim[k][j], face[j], edge);
            }
        }
        primitive_face(m, face[0], face[2 - sign], face[2], face[2 + sign], color);
    }
    for (int i = 0; i < 4; i++) {
        int j = (i + 1) % 4;
        primitive_face(m, rim[0][i], rim[1][i], rim[1][j], rim[0][j], side);
    }
}

static void course_fieldstone(box_mesh_t *m, const course_span_t *span, float left, float right,
                              float bottom, float top, int seed, rgb color)
{
    const Courses *c = span->c;
    float cap = top == span->height && !span->roof
                    ? c->relief * (0.55f + 1.4f * primitive_rand(seed, 1))
                    : 0;
    float relief = fmaxf(c->bevel, c->relief) * (0.5f + 0.82f * primitive_rand(seed, 2));
    float width = right - left - c->joint;
    vec3 ring[3][8];
    for (int i = 0; i < 4; i++) {
        int x = i == 0 || i == 3 ? 1 : -1;
        int z = i < 2 ? 1 : -1;
        float cut = glm_clamp(c->bevel / (top - bottom) *
                                  (1 + c->jitter * (primitive_rand(seed, i + 3) * 2 - 1)),
                              0.02f, 0.35f);
        for (int j = 0; j < 2; j++) {
            bool side = (x == z) == (j == 0);
            float u = x * width * (side ? 0.5f : 0.5f - cut);
            course_section_t s = course_section(span, (left + right) * 0.5f + u);
            float d = z * (s.depth + relief) * (side ? 1 - cut * 2 : 1);
            float scale = s.height / span->height;
            float y = bottom * scale + c->joint * 0.5f;
            float h = (top - bottom) * scale - c->joint + cap;
            if (!span->sweep && z < 0) {
                d = -0.002f;
            }
            if (span->roof) {
                vec3 p;
                course_point(&s, 0, d, p);
                h = fminf(h, span->height + box_roof_height(span->roof, p[0], p[2]) - y);
            }
            if (h < 0.005f) {
                return;
            }
            int k = i * 2 + j;
            course_point(&s, y, d * 0.95f, ring[0][k]);
            course_point(&s, y + h - fminf(h * 0.35f, c->bevel * 1.35f), d, ring[1][k]);
            course_point(&s, y + h, d * 0.86f, ring[2][k]);
        }
    }
    rgb bevel = course_tint(color, color, 0, 1.06f);
    for (int i = 0; i < 8; i++) {
        int j = (i + 1) % 8;
        primitive_face(m, ring[0][j], ring[0][i], ring[1][i], ring[1][j], color);
        primitive_face(m, ring[1][j], ring[1][i], ring[2][i], ring[2][j], bevel);
        if (i > 0 && i < 7) {
            primitive_face(m, ring[2][0], ring[2][j], ring[2][i], NULL, color);
            primitive_face(m, ring[0][0], ring[0][i], ring[0][j], NULL, color);
        }
    }
}

static float course_gable_limit(const course_span_t *span, float outside, float peak, float rise)
{
    for (int i = 0; i < 10; i++) {
        float at = (outside + peak) * 0.5f;
        float x = span->start[0] + span->along[0] * at;
        float z = span->start[2] + span->along[2] * at;
        if (box_roof_height(span->roof, x, z) > rise) {
            peak = at;
        } else {
            outside = at;
        }
    }
    return peak;
}

static void course_rows(box_mesh_t *m, course_span_t *span)
{
    const Courses *c = span->c;
    bool rubble = c->pattern == CoursesRubble;
    bool brick = c->pattern == CoursesBrick;
    float jitter = glm_clamp(c->jitter, 0, rubble ? 0.9f : 0.6f);
    float course_jitter = brick ? 0 : jitter;
    float h = span->height;
    if (span->length < 0.01f || h < 0.01f) {
        return;
    }
    int rows = glm_clamp(rubble ? ceilf(h / c->height) : roundf(h / c->height), 1, 256);
    RoofEdge edge = {0};
    if (span->roof && !span->rx && span->roof->form == RoofGable) {
        box_roof_edge(span->roof, span->side, &edge);
    }
    int extra = edge.gable ? glm_clamp(ceilf(edge.peak / c->height), 0, 256) : 0;
    float peak = (edge.peak_from + edge.peak_to) * 0.5f;
    if (span->reversed) {
        peak = span->length - peak;
    }
    float bottom = 0;
    for (int i = 0; i < rows + extra; i++) {
        int seed = (int)((uint32_t)c->seed * 31u + i * 37u);
        float top = h;
        float limits[] = {-FLT_MAX, FLT_MAX};
        if (i >= rows) {
            float rise = bottom - h + c->joint + 0.02f;
            limits[0] = course_gable_limit(span, 0, peak, rise);
            limits[1] = course_gable_limit(span, span->length, peak, rise);
            top = bottom + c->height;
        } else if (i < rows - 1) {
            float shift = (primitive_rand(seed, 0) - 0.5f) * course_jitter;
            top = h * (i + 1 + shift * (rubble ? 0.32f : 1.5f)) / rows;
        }
        seed = (int)((uint32_t)seed + span->side * 1009u);
        float length =
            c->length * (1 + course_jitter * (primitive_rand(seed, 14) - 0.5f) * (rubble ? 0.3f : 2));
        int count = glm_clamp(roundf(span->length / length), span->rx ? 5 : 1, 2048);
        float step = span->length / count;
        bool stagger = (i % 2) && !rubble;
        float origin = span->rx && stagger ? -0.5f * step : 0;
        float left = origin;
        int n = count + (stagger && !span->rx);
        for (int j = 0; j < n; j++) {
            int stone = (int)((uint32_t)seed * 4099u + j);
            float shift = (primitive_rand(stone, 0) - 0.5f) * (brick ? fminf(jitter, 0.1f) : jitter);
            float right =
                j == n - 1 ? span->length + origin
                           : (j + 1 - (stagger ? 0.5f : 0) + shift * (rubble ? 1.0f : 1.5f)) * step;
            bool corner = !span->rx && !span->sweep && (!j || j == n - 1);
            if (m->vertex_count >= 2000000) {
                return;
            }
            if (right - left > c->joint &&
                (corner || c->keep <= 0 || primitive_rand(stone, 7) <= c->keep)) {
                float mix = primitive_rand(stone, 8) * 0.48f;
                float shade =
                    1 + (primitive_rand(stone, 9) - 0.5f) * c->shade * (span->sweep ? 1 : 1.35f);
                if (rubble) {
                    shade *= 0.92f;
                }
                rgb color = course_tint(c->stone, c->infill, mix, shade);
                float overhang = corner ? c->relief * 0.45f : 0;
                if (span->sweep && (!j || j == n - 1)) {
                    overhang =
                        c->joint * 0.5f + c->relief * (0.18f + 0.32f * primitive_rand(stone, 10));
                }
                float a = fmaxf(left - (!j ? overhang : 0), limits[0]);
                float b = fminf(right + (j == n - 1 ? overhang : 0), limits[1]);
                if (b - a <= c->joint) {
                    left = right;
                    continue;
                }
                if (rubble) {
                    course_fieldstone(m, span, a, b, bottom, top, stone, color);
                } else {
                    course_block(m, span, a, b, bottom, top, stone, color);
                }
            }
            left = right;
        }
        bottom = top;
    }
}

static bool course_sweep(course_span_t *span, const box_surface_data_t *d)
{
    if (d->p[5][1] != 4 || d->p[5][2] != 4 || !d->p[4][3]) {
        return false;
    }
    const vec4 *profile = d->assets + (int)d->p[5][0] - 24;
    const float *bounds = d->p[6];
    int found = 0;
    for (int i = 0; i < 4; i++) {
        int corner = (profile[i][0] == bounds[1]) + (profile[i][1] == bounds[2]) * 2;
        if (profile[i][0] != bounds[corner & 1] || profile[i][1] != bounds[3 - (corner >> 1)]) {
            return false;
        }
        found |= 1 << corner;
        if (corner < 3) {
            span->corner[corner] = 0.25f * i;
        }
    }
    if (found != 15) {
        return false;
    }
    span->sweep = d;
    span->length = d->p[9][2];
    int sections = (int)d->p[8][2];
    float h = d->p[2][1];
    if (sections) {
        h = 0;
        for (int i = 0; i <= (int)d->p[4][1]; i++) {
            h = fmaxf(h, d->assets[sections - 24 + i][1]);
        }
    }
    span->height = h * (bounds[3] - bounds[2]);
    return true;
}

void box_mesh_courses(const box_shape_input_t *in, ecs_entity_t component, const Courses *courses,
                      box_mesh_t *m)
{
    Courses c = *courses;
    if (!c.stone.r && !c.stone.g && !c.stone.b) {
        return;
    }
    if (!c.infill.r && !c.infill.g && !c.infill.b) {
        c.infill = c.stone;
    }
    c.bevel = fmaxf(0, c.bevel);
    c.joint = fmaxf(0, c.joint);
    course_span_t span = {.c = &c};
    const Shell *shell = component == ecs_id(Shell) ? in->value : NULL;
    const Box *box = component == ecs_id(Box) ? in->value : NULL;
    if (component == ecs_id(Sweep) && !course_sweep(&span, in->surface)) {
        return;
    }
    if (box && (box->x <= 0 || box->y <= 0 || box->z <= 0)) {
        return;
    }
    int base = m->vertex_count;
    if (span.sweep) {
        course_rows(m, &span);
    } else {
        span.height = shell ? shell->height : box->y;
        if (shell && shell->roof && ecs_is_alive(in->world, shell->roof)) {
            span.roof = ecs_get(in->world, shell->roof, Roof);
        }
        float x = box ? box->x * 0.5f : 0, z = box ? box->z * 0.5f : 0;
        PlanPoint rect[] = {{-x, z}, {x, z}, {x, -z}, {-x, -z}};
        const PlanPoint *p = shell ? ecs_vec_first(&shell->footprint) : rect;
        int n = shell ? ecs_vec_count(&shell->footprint) : 4;
        float area = 0;
        for (int i = 0; i < n; i++) {
            int j = (i + 1) % n;
            area += p[i].x * p[j].z - p[j].x * p[i].z;
        }
        if (shell && shell->round) {
            for (int i = 0; i < n; i++) {
                span.rx = fmaxf(span.rx, fabsf(p[i].x));
                span.rz = fmaxf(span.rz, fabsf(p[i].z));
            }
            span.length = GLM_PI * (span.rx + span.rz);
            course_rows(m, &span);
        } else {
            for (int i = 0; i < n; i++) {
                int j = (i + 1) % n;
                PlanPoint a = p[area > 0 ? j : i], b = p[area > 0 ? i : j];
                span.side = i;
                span.reversed = area > 0;
                glm_vec3_copy((vec3){a.x, box ? -box->y * 0.5f : 0, a.z}, span.start);
                glm_vec3_copy((vec3){b.x - a.x, 0, b.z - a.z}, span.along);
                span.length = glm_vec3_norm(span.along);
                glm_vec3_normalize(span.along);
                course_rows(m, &span);
            }
        }
        if (box) {
            vec3 size = {box->x, box->y, box->z};
            for (int i = base; i < m->vertex_count; i++) {
                box_vertex_t *v = &m->vertices[i];
                glm_vec3_div(v->position, size, v->position);
                glm_vec3_mul(v->normal, size, v->normal);
                glm_vec3_normalize(v->normal);
            }
        }
    }
    if (m->vertex_count > base || (c.keep > 0 && c.keep < 1)) {
        if (!m->colors) {
            m->colors = ecs_os_malloc_n(rgba, m->vertex_capacity);
        }
        rgb mortar = c.keep > 0 && c.keep < 1 ? c.infill : course_tint(c.stone, c.infill, 0, 0.76f);
        for (int i = 0; i < base; i++) {
            m->colors[i] = (rgba){mortar.r, mortar.g, mortar.b, 255};
            box_mesh_vertex_data(m, i,
                                 (vec4){mortar.r / 255.f, mortar.g / 255.f, mortar.b / 255.f, 1},
                                 GLM_VEC4_ZERO);
        }
    }
}

static void box_courses_changed(ecs_iter_t *it)
{
    ecs_world_t *w = it->world;
    if (ecs_is_fini(w) || (it->event == EcsOnRemove && !it->other_table)) {
        return;
    }
    box_mesh_cache_t *cache = box_mesh_cache_of(w);
    for (int i = 0; i < it->count; i++) {
        ecs_entity_t e = it->entities[i];
        const ShapeMesh *mesh = ecs_get(w, e, ShapeMesh);
        ecs_entity_t id = mesh ? box_mesh_cache_component(cache, mesh->mesh) : 0;
        if (!box_course_host(id) || (id == ecs_id(Box) && ecs_has(w, e, Bevel))) {
            continue;
        }
        const box_shape_t *shape = box_mesh_cache_shape(cache, id);
        const Courses *courses = it->event == EcsOnRemove ? NULL : box_shape_courses(w, e, shape);
        if (!courses && !box_mesh_cache_get(cache, mesh->mesh)->colors) {
            continue;
        }
        const void *value = ecs_get_id(w, e, id);
        if (value && (it->event != EcsOnRemove ||
                      ecs_search_relation(w, it->other_table, 0, id, EcsIsA, EcsSelf | EcsUp, NULL,
                                          NULL, NULL) != -1)) {
            box_shape_resolved_t resolved;
            box_shape_resolve_value(shape, (box_shape_value_t){value, courses, e}, &resolved);
            box_shape_write(w, it->stage, shape, e, &resolved);
        }
    }
}
