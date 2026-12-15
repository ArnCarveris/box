int32_t box_arch_outline(ArchStyle style, int32_t segments, float width, float spring, float rise,
                         vec2 *out)
{
    box_profile_point_t curve[BOX_ARCH_SEGMENTS_MAX + 4];
    int32_t count = box_arch_curve(style, segments, width * .5f, spring, rise, curve);
    int32_t n = 0;
    for (int32_t i = 0; i < count; i++) {
        if ((style == ArchFlat && (i == 1 || i == 3)) || (style == ArchPointed && i == count / 2)) {
            continue;
        }
        glm_vec2_copy(curve[i].p, out[n++]);
    }
    out[0][1] = out[n - 1][1] = spring;
    return n;
}

static void box_arch_frame_key(const box_shape_input_t *in, box_shape_key_t *key)
{
    const ArchFrame *v = in->value;
    ArchStyle style = box_arch_style(v->style);
    float w = glm_max(.0001f, v->x), h = glm_max(.0001f, v->y);
    float border = glm_clamp(v->thickness, .001f, glm_min(w * .49f, h * .99f));
    float rise = v->rise > 0 ? v->rise : (w - 2 * border) * box_arch_rises[style];
    key->i[0] = box_arch_segments(style, v->segments, in->level);
    key->i[1] = style;
    key->f[0] = border / w;
    key->f[1] = border / h;
    key->f[3] = glm_clamp(v->ridge / glm_max(v->z, .0001f), 0, .99f);
    key->f[2] = style == ArchFlat ? 0 : glm_min(1 - key->f[1], rise / h);
}

static void box_arch_frame_build(const box_shape_key_t *key, float x, float y, float z,
                                 box_arch_quad_t emit, void *ctx)
{
    vec2 inner[BOX_ARCH_SEGMENTS_MAX + 3], outer[BOX_ARCH_SEGMENTS_MAX + 3];
    float w = x * (1 - 2 * key->f[0]), rise = key->f[2] * y;
    float spring = y * (.5f - key->f[1]) - rise;
    ArchStyle style = key->i[1];
    int32_t n = box_arch_outline(style, key->i[0], w, spring, rise, inner + 1);
    box_arch_outline(style, key->i[0], x, spring + (style == ArchFlat ? key->f[1] * y : 0),
                     rise + key->f[1] * y, outer + 1);
    int32_t start = 1, end = n;
    if (spring > -.5f * y + 1e-6f) {
        start = 0;
        end = n + 1;
        for (int i = 0; i < 2; i++) {
            float sign = i ? .5f : -.5f;
            int32_t at = i ? end : start;
            inner[at][0] = w * sign;
            outer[at][0] = x * sign;
            inner[at][1] = outer[at][1] = -.5f * y;
        }
    }
    float d = z * .5f, face = d - key->f[3] * z;
    for (int32_t i = start; i < end; i++) {
        vec3 a = {inner[i][0], inner[i][1], face}, b = {inner[i + 1][0], inner[i + 1][1], face};
        vec3 c = {outer[i + 1][0], outer[i + 1][1], face}, e = {outer[i][0], outer[i][1], face};
        vec3 A = {a[0], a[1], -d}, B = {b[0], b[1], -d};
        vec3 C = {c[0], c[1], -d}, E = {e[0], e[1], -d};
        if (key->f[3] > 0) {
            vec3 p = {(a[0] + e[0]) * .5f, (a[1] + e[1]) * .5f, d};
            vec3 q = {(b[0] + c[0]) * .5f, (b[1] + c[1]) * .5f, d};
            emit(ctx, a, b, q, p);
            emit(ctx, p, q, c, e);
            if (i == start) {
                emit(ctx, a, p, e, e);
            }
            if (i == end - 1) {
                emit(ctx, c, q, b, b);
            }
        } else {
            emit(ctx, a, b, c, e);
        }
        emit(ctx, E, C, B, A);
        emit(ctx, A, B, b, a);
        emit(ctx, e, c, C, E);
        if (i == start) {
            emit(ctx, A, a, e, E);
        }
        if (i == end - 1) {
            emit(ctx, b, B, C, c);
        }
    }
}

void box_arch_frame_emit(const ArchFrame *frame, box_arch_quad_t emit, void *ctx)
{
    box_shape_key_t key = {0};
    box_arch_frame_key(&(box_shape_input_t){.value = frame}, &key);
    box_arch_frame_build(&key, frame->x, frame->y, frame->z, emit, ctx);
}

static void box_arch_frame_quad(void *ctx, vec3 a, vec3 b, vec3 c, vec3 d)
{
    box_mesh_t *mesh = ctx;
    vec3 normal, x, y;
    glm_vec3_sub(b, a, x);
    glm_vec3_sub(d, a, y);
    glm_vec3_crossn(x, y, normal);
    int32_t base = box_mesh_vertex(mesh, a, normal, 0, 0);
    box_mesh_vertex(mesh, b, normal, 1, 0);
    box_mesh_vertex(mesh, c, normal, 1, 1);
    box_mesh_triangle(mesh, base, base + 1, base + 2);
    if (c != d) {
        box_mesh_vertex(mesh, d, normal, 0, 1);
        box_mesh_triangle(mesh, base, base + 2, base + 3);
    }
}

static void box_arch_frame_generate(const box_shape_input_t *in, const box_shape_key_t *key,
                                    box_mesh_t *mesh)
{
    (void)in;
    box_arch_frame_build(key, 1, 1, 1, box_arch_frame_quad, mesh);
}
