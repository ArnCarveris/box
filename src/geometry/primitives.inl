static void primitive_face(box_mesh_t *m, vec3 a, vec3 b, vec3 c, vec3 d, rgb color)
{
    vec3 u, v, n;
    glm_vec3_sub(b, a, u);
    glm_vec3_sub(c, a, v);
    glm_vec3_cross(u, v, n);
    if (glm_vec3_norm2(n) < 1e-15f) {
        return;
    }
    glm_vec3_normalize(n);
    int capacity = m->vertex_capacity;
    int start = m->vertex_count;
    box_mesh_vertex(m, a, n, 0, 0);
    box_mesh_vertex(m, b, n, 1, 0);
    box_mesh_vertex(m, c, n, 1, 1);
    if (d) {
        box_mesh_vertex(m, d, n, 0, 1);
    }
    if (color.r || color.g || color.b) {
        if (!m->colors || capacity != m->vertex_capacity) {
            m->colors = ecs_os_realloc_n(m->colors, rgba, m->vertex_capacity);
        }
        for (int i = start; i < m->vertex_count; i++) {
            m->colors[i] = (rgba){ color.r, color.g, color.b, 255 };
            box_mesh_vertex_data(m, i,
                (vec4){ color.r / 255.f, color.g / 255.f, color.b / 255.f, 1 }, GLM_VEC4_ZERO);
        }
    }
    box_mesh_triangle(m, start, start + 1, start + 2);
    if (d) {
        box_mesh_triangle(m, start, start + 2, start + 3);
    }
}

static void primitive_key(const box_shape_input_t *in, box_shape_key_t *key)
{
    ecs_entity_t t = *(ecs_entity_t *)in->ctx;
    uint64_t h = BOX_HASH_SEED;
    if (t == ecs_id(Shell)) {
        const Shell *s = in->value;
        h = box_hash_bytes(
            h, ecs_vec_first(&s->footprint), ecs_vec_count(&s->footprint) * sizeof(PlanPoint));
        h = box_hash_bytes(h, &s->round, offsetof(Shell, roof) - offsetof(Shell, round));
        const Roof *r =
            s->roof && ecs_is_alive(in->world, s->roof) ? ecs_get(in->world, s->roof, Roof) : NULL;
        if (r) {
            h = box_hash_bytes(h, &r->round, sizeof(*r) - offsetof(Roof, round));
            h = box_hash_bytes(
                h, ecs_vec_first(&r->footprint), ecs_vec_count(&r->footprint) * sizeof(PlanPoint));
        }
    } else {
        h = box_hash_bytes(h, in->value, ecs_get_type_info(in->world, t)->size);
    }
    memcpy(key->i, &h, sizeof(h));
}

static void primitive_shell(const box_shape_input_t *in, const box_shape_key_t *key, box_mesh_t *m)
{
    const Shell *s = in->value;
    const PlanPoint *fp = ecs_vec_first(&s->footprint);
    int count = ecs_vec_count(&s->footprint);
    (void)key;
    if (count < 3 || !s->height) {
        return;
    }
    const Roof *roof =
        s->roof && ecs_is_alive(in->world, s->roof) ? ecs_get(in->world, s->roof, Roof) : NULL;
    float rx = 0, rz = 0;
    for (int i = 0; i < count; i++) {
        rx = fmaxf(rx, fabsf(fp[i].x));
        rz = fmaxf(rz, fabsf(fp[i].z));
    }
    int n = s->round ? (s->segments >= 3 ? glm_min(s->segments, 512) : 24) : count;
    vec4 *ring = ecs_os_malloc_n(vec4, n);
    float area = 0;
    for (int i = 0; i < n; i++) {
        float a = i * 2 * GLM_PI / n;
        ring[i][0] = s->round ? rx * sinf(a) : fp[i].x;
        ring[i][1] = s->round ? rz * cosf(a) : fp[i].z;
        ring[i][2] = ring[i][3] = 0;
    }
    for (int i = 0; i < n; i++) {
        int j = (i + 1) % n;
        area += ring[i][0] * ring[j][1] - ring[j][0] * ring[i][1];
    }
    bool solid = s->thickness >= fminf(rx, rz);
    for (int i = 0; i < n; i++) {
        int j = (i + 1) % n;
        float *a = ring[area > 0 ? j : i], *b = ring[area > 0 ? i : j];
        float dx = b[0] - a[0], dz = b[1] - a[1], len = hypotf(dx, dz);
        if (len < 1e-6f) {
            continue;
        }
        float ox = dz * s->thickness / len, oz = -dx * s->thickness / len;
        RoofEdge edge = { 0 };
        if (roof && !s->round) {
            box_roof_edge(roof, i, &edge);
        }
        float cuts[] = { 0, edge.peak_from / len, edge.peak_to / len, 1 };
        for (int k = 0; k < 3; k++) {
            float u = cuts[k], v = cuts[k + 1];
            if (v - u < 1e-6f) {
                continue;
            }
            float x = a[0] + u * dx, z = a[1] + u * dz, X = a[0] + v * dx, Z = a[1] + v * dz;
            float y = s->height + (roof && !s->round ? box_roof_height(roof, x, z) : 0);
            float Y = s->height + (roof && !s->round ? box_roof_height(roof, X, Z) : 0);
            primitive_face(m, (vec3){ x, 0, z }, (vec3){ X, 0, Z }, (vec3){ X, Y, Z },
                (vec3){ x, y, z }, (rgb){ 0 });
            if (s->thickness > 0 && !solid) {
                primitive_face(m, (vec3){ X + ox, 0, Z + oz }, (vec3){ x + ox, 0, z + oz },
                    (vec3){ x + ox, y, z + oz }, (vec3){ X + ox, Y, Z + oz }, (rgb){ 0 });
                primitive_face(m, (vec3){ x, y, z }, (vec3){ X, Y, Z }, (vec3){ X + ox, Y, Z + oz },
                    (vec3){ x + ox, y, z + oz }, (rgb){ 0 });
            }
        }
    }
    if (solid) {
        if (area < 0) {
            for (int i = 0; i < n / 2; i++) {
                vec4 tmp;
                glm_vec4_copy(ring[i], tmp);
                glm_vec4_copy(ring[n - i - 1], ring[i]);
                glm_vec4_copy(tmp, ring[n - i - 1]);
            }
        }
        ecs_vec_t tris = { 0 };
        if (box_triangulate(ring, n, n, &tris)) {
            const int *ix = ecs_vec_first(&tris);
            for (int side = 0; side < 2; side++) {
                int start = m->vertex_count;
                for (int k = 0; k < n; k++) {
                    box_mesh_vertex(m, (vec3){ ring[k][0], side * s->height, ring[k][1] },
                        (vec3){ 0, side ? 1 : -1, 0 }, ring[k][0], ring[k][1]);
                }
                for (int k = 0; k < ecs_vec_count(&tris); k += 3) {
                    box_mesh_triangle(
                        m, start + ix[k], start + ix[k + 1 + side], start + ix[k + 2 - side]);
                }
            }
        }
        ecs_vec_fini_t(NULL, &tris, int);
    }
    ecs_os_free(ring);
}

static float primitive_rand(int seed, int i)
{
    uint32_t h = (uint32_t)seed * 747796405u + (uint32_t)i * 2891336453u;
    h = ((h >> ((h >> 28) + 4)) ^ h) * 277803737u;
    return (float)((h >> 22) ^ h) / 4294967296.f;
}

static void primitive_rock(const box_shape_input_t *in, const box_shape_key_t *key, box_mesh_t *m)
{
    const Rock *r = in->value;
    int n = r->sides > 2 ? glm_min(128, r->sides) : 7;
    (void)key;
    vec3 a = { 0 }, b = { 0 };
    for (int i = 0; i <= n; i++) {
        int j = i % n;
        float angle = (j + primitive_rand(r->seed, j) * 0.35f) * 2 * GLM_PI / n;
        float rad = r->radius * (0.8f + 0.3f * primitive_rand(r->seed, j + n));
        float h = r->height * (1 - r->drop * primitive_rand(r->seed, j + 2 * n));
        vec3 c = { rad * sinf(angle), -r->height * r->drop, rad * cosf(angle) };
        vec3 d = { c[0] * 0.73f, h, c[2] * 0.73f };
        if (i) {
            primitive_face(m, a, c, d, b, r->color);
            primitive_face(m, b, d, (vec3){ 0, r->height, 0 }, NULL, r->color);
            primitive_face(m, c, a, (vec3){ 0, c[1], 0 }, NULL, r->color);
        }
        glm_vec3_copy(c, a);
        glm_vec3_copy(d, b);
    }
}

static void primitive_branch(box_mesh_t *m, vec3 a, vec3 b, float r, rgb color)
{
    for (int j = 0; j < 7; j++) {
        float t = j * 2 * GLM_PI / 7, u = (j + 1) * 2 * GLM_PI / 7;
        vec3 p = { r * sinf(t), 0, r * cosf(t) }, q = { r * sinf(u), 0, r * cosf(u) };
        vec3 x, y, z, v;
        glm_vec3_add(a, p, x);
        glm_vec3_add(a, q, y);
        glm_vec3_scale(p, 0.46f, p);
        glm_vec3_scale(q, 0.46f, q);
        glm_vec3_add(b, p, v);
        glm_vec3_add(b, q, z);
        primitive_face(m, x, y, z, v, color);
    }
}

static void primitive_foliage(
    const box_shape_input_t *in, const box_shape_key_t *key, box_mesh_t *m)
{
    const Foliage *f = in->value;
    int n = glm_clamp(f->lobes, 1, 64);
    int leaves = glm_clamp(f->density * f->radius * f->radius / n, 6, 512);
    float r = f->radius, h = f->trunk, stem = f->trunk_radius;
    (void)key;
    primitive_branch(m, (vec3){ 0 }, (vec3){ 0, h, 0 }, stem, f->wood);
    for (int i = 0; i < n; i++) {
        float a = i * 2.399963f, v = 1 - 2 * (i + 0.5f) / n, l = sqrtf(1 - v * v) * r * 0.61f;
        vec3 center = { l * cosf(a), h + v * r * 0.58f, l * sinf(a) };
        primitive_branch(m, (vec3){ 0, h * 0.52f, 0 }, center, stem * 0.38f, f->wood);
        for (int j = 0; j < leaves; j++) {
            int seed = f->seed + i * 71;
            float t = primitive_rand(seed, j) * 2 * GLM_PI,
                  y = primitive_rand(seed, j + leaves) * 2 - 1;
            float xz = sqrtf(1 - y * y),
                  rad = r * (0.2f + 0.32f * primitive_rand(seed, j + 2 * leaves));
            vec3 normal = { cosf(t) * xz, y, sinf(t) * xz };
            vec3 p, u = { sinf(t), 0, -cosf(t) }, b;
            glm_vec3_scale(normal, rad, p);
            glm_vec3_add(p, center, p);
            glm_vec3_cross(normal, u, b);
            glm_vec3_scale(u, f->leaf[0], u);
            glm_vec3_scale(b, f->leaf[1], b);
            vec3 A, B, C, D;
            glm_vec3_sub(p, u, A);
            glm_vec3_sub(p, b, B);
            glm_vec3_add(p, u, C);
            glm_vec3_add(p, b, D);
            rgb color =
                primitive_rand(seed, j + 3 * leaves) < f->accent_chance ? f->accent : f->leaves;
            primitive_face(m, A, B, C, D, color);
            primitive_face(m, D, C, B, A, color);
        }
    }
}

static void primitive_cloth(const box_shape_input_t *in, const box_shape_key_t *key, box_mesh_t *m)
{
    const Cloth *c = in->value;
    int n = c->columns > 0 ? glm_min(c->columns, 256) : 10;
    int rows = c->rows > 0 ? glm_min(c->rows, 256) : 8;
    (void)key;
    for (int i = 0; i < n; i++) {
        for (int j = 0; j < rows; j++) {
            vec3 pts[4];
            for (int k = 0; k < 4; k++) {
                float u = (float)(i + (k == 1 || k == 2)) / n, v = (float)(j + (k < 2)) / rows;
                pts[k][0] = (u - 0.5f) * c->width;
                pts[k][1] = -v * (c->height + c->point * (1 - fabsf(2 * u - 1)));
                pts[k][2] =
                    c->fold * sinf(GLM_PI * u) + c->wave * v * sinf(7 * u + 4 * v + c->seed);
            }
            primitive_face(m, pts[0], pts[1], pts[2], pts[3], (rgb){ 0 });
            primitive_face(m, pts[3], pts[2], pts[1], pts[0], (rgb){ 0 });
        }
    }
}

static void primitive_import(ecs_world_t *w)
{
#define PRIMITIVE(T, fn) box_shape_register(w,&(box_shape_desc_t){.component=ecs_id(T), \
    .key=primitive_key,.generate=fn,.ctx=&ecs_id(T)})
    PRIMITIVE(Shell, primitive_shell);
    PRIMITIVE(Rock, primitive_rock);
    PRIMITIVE(Cloth, primitive_cloth);
    PRIMITIVE(Foliage, primitive_foliage);
#undef PRIMITIVE
}
