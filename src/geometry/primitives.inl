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
    if (t == ecs_id(Cloth)) {
        const Cloth *c = in->value;
        int columns = c->columns > 0 ? glm_min(c->columns, 256) : 10;
        int rows = c->rows > 0 ? glm_min(c->rows, 256) : 8;
        key->i[2] = box_shape_lod_count(columns, 4, in->level);
        key->i[3] = box_shape_lod_count(rows, 2, in->level);
        if (c->point && !(columns & 1)) {
            key->i[2] += key->i[2] & 1;
        }
    }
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
        int steps = roof && !s->round && (roof->sag || roof->flare) ? 8 : 1;
        for (int k = 0; k < 3 * steps; k++) {
            int part = k / steps;
            float interval = (cuts[part + 1] - cuts[part]) / steps;
            float u = cuts[part] + (k % steps) * interval, v = u + interval;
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
        ecs_vec_t tris;
        ecs_vec_init_t(NULL, &tris, int, 0);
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

static float primitive_leaf_rand(int i, int j)
{
    double v = sin(i * 127.1 + j * 311.7) * 43758.5453123;
    return (float)(v - floor(v));
}

static void primitive_foliage(
    const box_shape_input_t *in, const box_shape_key_t *key, box_mesh_t *m)
{
    const Foliage *f = in->value;
    int n = glm_clamp(f->lobes, 1, 64);
    float r = f->radius, h = f->trunk;
    vec3 crown = { 0, h, 0 };
    (void)key;
    if (r <= 0) {
        return;
    }
    if (h > 0) {
        primitive_branch(m, (vec3){ 0 }, crown, f->trunk_radius, f->wood);
    }
    for (int i = 0; i < n; i++) {
        float a = i * 2.39996f + f->seed, level = (float)i / n;
        float radius = r * (0.49f + 0.27f * primitive_leaf_rand(f->seed, i));
        float reach = (0.6f - 0.42f * level) * r;
        vec3 center = { reach * cosf(a), h + r * (level - 0.51f) * 1.08f, reach * sinf(a) };
        if (h > 0) {
            primitive_branch(m, (vec3){ 0, h * 0.6f, 0 }, center, radius * 0.06f, f->wood);
        }
        int count = glm_clamp(radius * radius * f->density, 40, 560);
        for (int j = 0; j < count; j++) {
            int k = (int)((uint32_t)f->seed + i * 31 + j);
            float y = 2 * (j + 0.5f) / count - 1, xz = sqrtf(1 - y * y);
            float angle = j * 2.39996f + i, c = cosf(angle), s = sinf(angle);
            vec3 normal = { c * xz, y, s * xz }, p, smooth;
            glm_vec3_scale(normal, radius * (0.78f + 0.22f * primitive_leaf_rand(j, k)), p);
            glm_vec3_add(p, center, p);
            float tilt = primitive_leaf_rand(f->seed, k), bend = primitive_leaf_rand(k, f->seed) - 0.5f;
            vec3 u = { -s, tilt - 0.5f, c };
            vec3 v = { normal[0] - s * bend, y + 0.58f, normal[2] + c * bend };
            glm_vec3_scale_as(u, radius * f->leaf[0] * (0.7f + 0.5f * tilt), u);
            glm_vec3_scale_as(v, radius * f->leaf[1], v);
            vec3 start, end, left, right, a1, a2, b1, b2;
            glm_vec3_scale(v, -0.54f, start);
            glm_vec3_add(start, p, start);
            glm_vec3_add(p, v, end);
            glm_vec3_sub(p, u, left);
            glm_vec3_add(p, u, right);
            glm_vec3_lerp(right, start, 0.24f, a1);
            glm_vec3_lerp(right, end, 0.42f, a2);
            glm_vec3_lerp(left, start, 0.24f, b1);
            glm_vec3_lerp(left, end, 0.42f, b2);
            rgb color = primitive_leaf_rand(k, 1) < f->accent_chance ? f->accent : f->leaves;
            float shade = 0.78f + 0.29f * level + 0.24f * primitive_leaf_rand(k, i);
            color.r = glm_min(255, color.r * shade);
            color.g = glm_min(255, color.g * shade);
            color.b = glm_min(255, color.b * shade);
            int first = m->vertex_count;
            primitive_face(m, start, a1, a2, end, color);
            primitive_face(m, start, end, b2, b1, color);
            glm_vec3_sub(p, crown, smooth);
            glm_vec3_scale(smooth, 0.75f / r, smooth);
            glm_vec3_add(smooth, normal, smooth);
            smooth[1] += 0.35f;
            glm_vec3_normalize(smooth);
            for (int t = first; t < m->vertex_count; t++) {
                glm_vec3_copy(smooth, m->vertices[t].normal);
            }
        }
    }
}

static void primitive_cloth(const box_shape_input_t *in, const box_shape_key_t *key, box_mesh_t *m)
{
    const Cloth *c = in->value;
    int n = key->i[2];
    int rows = key->i[3];
    for (int side = 0; side < 2; side++) {
        int start = m->vertex_count;
        for (int j = 0; j <= rows; j++) {
            float v = (float)j / rows;
            for (int i = 0; i <= n; i++) {
                float u = (float)i / n;
                float hem = c->height + c->point * (1 - fabsf(2 * u - 1));
                float phase = 7 * u + 4 * v + c->seed;
                vec3 point = {(u - 0.5f) * c->width, -v * hem,
                    c->fold * sinf(GLM_PI * u) + c->wave * v * sinf(phase)};
                vec3 du = {c->width, -2 * v * c->point * ((u < 0.5f) - (u > 0.5f)),
                    c->fold * GLM_PI * cosf(GLM_PI * u) + 7 * c->wave * v * cosf(phase)};
                vec3 dv = {0, -hem, c->wave * (sinf(phase) + 4 * v * cosf(phase))};
                vec3 normal;
                glm_vec3_crossn(dv, du, normal);
                if (side) {
                    glm_vec3_negate(normal);
                }
                int index = box_mesh_vertex(m, point, normal, u, v);
                if (c->wind) {
                    vec4 data, parent, ancestors;
                    box_wind_sway_vertex(data, parent, ancestors, (vec3){0}, 0, v, NULL, NULL);
                    box_mesh_vertex_data(m, index, data, GLM_VEC4_ZERO);
                }
                if (i && j) {
                    int d = start + j * (n + 1) + i;
                    int a = d - n - 2;
                    int b = side ? a + 1 : d - 1;
                    int cidx = side ? d - 1 : a + 1;
                    box_mesh_triangle(m, a, b, d);
                    box_mesh_triangle(m, a, d, cidx);
                }
            }
        }
    }
}

static void primitive_import(ecs_world_t *w)
{
#define PRIMITIVE(T, fn) box_shape_register(w,&(box_shape_desc_t){.component=ecs_id(T), \
    .key=primitive_key,.generate=fn,.ctx=&ecs_id(T)})
    PRIMITIVE(Shell, primitive_shell);
    PRIMITIVE(Rock, primitive_rock);
    box_shape_register(w, &(box_shape_desc_t){.component = ecs_id(Cloth),
        .key = primitive_key, .generate = primitive_cloth, .ctx = &ecs_id(Cloth),
        .lod = true, .lod_pixels = 64.0f});
    PRIMITIVE(Foliage, primitive_foliage);
#undef PRIMITIVE
}
