#define BOX_REDUCE_RING (64)

typedef struct reduce_edge_t {
    float cost;
    int32_t from;
    int32_t to;
    int32_t from_stamp;
    int32_t to_stamp;
} reduce_edge_t;

typedef struct mesh_reduce_t {
    box_vertex_t *v;
    const box_mesh_reduce_params_t *params;
    uint32_t *tris;
    int32_t vertex_count;
    int32_t tri_count;
    double (*q)[10];
    ecs_vec_t *faces;
    bool *locked;
    int32_t *border;
    bool *dead;
    bool *gone;
    int32_t *stamp;
    ecs_vec_t heap;
    float error;
    float longest;
} mesh_reduce_t;

static void box_mesh_quadric_add(
    double *q,
    const vec3 n,
    double d)
{
    double a = n[0], b = n[1], c = n[2];
    q[0] += a * a; q[1] += a * b; q[2] += a * c; q[3] += a * d;
    q[4] += b * b; q[5] += b * c; q[6] += b * d;
    q[7] += c * c; q[8] += c * d;
    q[9] += d * d;
}

static float box_mesh_quadric_error(
    const double *a,
    const double *b,
    const vec3 p)
{
    double q[10], x = p[0], y = p[1], z = p[2];
    int32_t i;
    for (i = 0; i < 10; i ++) {
        q[i] = a[i] + b[i];
    }

    double e = q[0] * x * x + 2 * q[1] * x * y + 2 * q[2] * x * z + 2 * q[3] * x +
        q[4] * y * y + 2 * q[5] * y * z + 2 * q[6] * y + q[7] * z * z + 2 * q[8] * z + q[9];

    return (float)(e > 0 ? e : 0);
}

static void box_mesh_reduce_push(
    mesh_reduce_t *r,
    int32_t from,
    int32_t to)
{
    if (from == to || r->locked[from] || r->dead[from] || r->dead[to] ||
        (r->border && r->border[from] && !r->border[to]) ||
        glm_vec3_distance2(r->v[from].position, r->v[to].position) > r->longest ||
        (r->params->overlap && r->params->overlap(r->params->ctx, from, to) <
            r->params->min_overlap))
    {
        goto done;
    }

    float cost = box_mesh_quadric_error(r->q[from], r->q[to], r->v[to].position);
    if (cost > r->error) {
        goto done;
    }

    int32_t i = ecs_vec_count(&r->heap);
    ecs_vec_append_t(NULL, &r->heap, reduce_edge_t);
    reduce_edge_t *heap = ecs_vec_first(&r->heap);
    heap[i] = (reduce_edge_t){
        .cost = cost, .from = from, .to = to,
        .from_stamp = r->stamp[from], .to_stamp = r->stamp[to]
    };

    while (i > 0 && heap[(i - 1) / 2].cost > heap[i].cost) {
        reduce_edge_t swap = heap[i];
        heap[i] = heap[(i - 1) / 2];
        heap[(i - 1) / 2] = swap;
        i = (i - 1) / 2;
    }

done:
    return;
}

static bool box_mesh_reduce_pop(
    mesh_reduce_t *r,
    reduce_edge_t *out)
{
    int32_t count = ecs_vec_count(&r->heap), i = 0;
    reduce_edge_t *heap = ecs_vec_first(&r->heap);
    bool result = count > 0;
    if (!result) {
        goto done;
    }

    *out = heap[0];
    heap[0] = heap[count - 1];
    count --;
    ecs_vec_set_count_t(NULL, &r->heap, reduce_edge_t, count);
    while (true) {
        int32_t l = i * 2 + 1, rr = l + 1, least = i;
        least = l < count && heap[l].cost < heap[least].cost ? l : least;
        least = rr < count && heap[rr].cost < heap[least].cost ? rr : least;
        if (least == i) {
            break;
        }

        reduce_edge_t swap = heap[i];
        heap[i] = heap[least];
        heap[least] = swap;
        i = least;
    }

done:
    return result;
}

static int32_t box_mesh_reduce_ring(
    const mesh_reduce_t *r,
    int32_t v,
    int32_t *out)
{
    const int32_t *faces = ecs_vec_first(&r->faces[v]);
    int32_t i, k, j, result = 0;
    for (i = 0; i < ecs_vec_count(&r->faces[v]) && result >= 0; i ++) {
        const uint32_t *t = &r->tris[faces[i] * 3];
        for (k = 0; k < 3 && !r->gone[faces[i]] && result >= 0; k ++) {
            int32_t n = (int32_t)t[k];
            for (j = 0; j < result && out[j] != n; j ++) {
            }

            if (n != v && j == result) {
                out[result] = n;
                result = result < BOX_REDUCE_RING - 1 ? result + 1 : -1;
            }
        }
    }

    return result;
}

static bool box_mesh_reduce_has(
    const mesh_reduce_t *r,
    int32_t t,
    int32_t v)
{
    const uint32_t *c = &r->tris[t * 3];
    bool result = (int32_t)c[0] == v || (int32_t)c[1] == v || (int32_t)c[2] == v;

    return result;
}

static bool box_mesh_reduce_valid(
    const mesh_reduce_t *r,
    const reduce_edge_t *e)
{
    int32_t ra[BOX_REDUCE_RING], rb[BOX_REDUCE_RING];
    int32_t na = box_mesh_reduce_ring(r, e->from, ra), nb = box_mesh_reduce_ring(r, e->to, rb);
    const int32_t *faces = ecs_vec_first(&r->faces[e->from]);
    int32_t i, k, common = 0, shared = 0;
    bool result = na > 0 && nb > 0;
    for (i = 0; i < na && result; i ++) {
        for (k = 0; k < nb; k ++) {
            common += ra[i] == rb[k];
        }
    }

    for (i = 0; i < ecs_vec_count(&r->faces[e->from]) && result; i ++) {
        int32_t t = faces[i];
        if (r->gone[t]) {
            continue;
        }

        if (box_mesh_reduce_has(r, t, e->to)) {
            shared ++;
            continue;
        }

        vec3 p[3], q[3], ab, ac, before, after;
        for (k = 0; k < 3; k ++) {
            int32_t c = (int32_t)r->tris[t * 3 + k];
            glm_vec3_copy(r->v[c].position, p[k]);
            glm_vec3_copy(r->v[c == e->from ? e->to : c].position, q[k]);
        }

        glm_vec3_sub(p[1], p[0], ab);
        glm_vec3_sub(p[2], p[0], ac);
        glm_vec3_cross(ab, ac, before);
        glm_vec3_sub(q[1], q[0], ab);
        glm_vec3_sub(q[2], q[0], ac);
        glm_vec3_cross(ab, ac, after);
        float lb = glm_vec3_norm(before), la = glm_vec3_norm(after);
        result = la > 1e-12f && glm_vec3_dot(before, after) > 0.3f * lb * la;
    }

    if (r->border) {
        if (r->border[e->from] && r->border[e->to]) {
            return result && shared == 1 && common == 1 && (na > 2 || nb > 2);
        }

        if (na == 3 && nb == 3) {
            return false;
        }
    }

    return result && shared == 2 && common == 2;
}

static void box_mesh_reduce_collapse(
    mesh_reduce_t *r,
    const reduce_edge_t *e)
{
    int32_t ring[BOX_REDUCE_RING];
    int32_t i, k, count = ecs_vec_count(&r->faces[e->from]);
    for (i = 0; i < count; i ++) {
        int32_t t = *ecs_vec_get_t(&r->faces[e->from], int32_t, i);
        if (r->gone[t]) {
            continue;
        }

        if (box_mesh_reduce_has(r, t, e->to)) {
            r->gone[t] = true;
            continue;
        }

        for (k = 0; k < 3; k ++) {
            r->tris[t * 3 + k] = (int32_t)r->tris[t * 3 + k] == e->from ?
                (uint32_t)e->to : r->tris[t * 3 + k];
        }

        *ecs_vec_append_t(NULL, &r->faces[e->to], int32_t) = t;
    }

    for (k = 0; k < 10; k ++) {
        r->q[e->to][k] += r->q[e->from][k];
    }

    r->dead[e->from] = true;
    r->stamp[e->to] ++;
    count = box_mesh_reduce_ring(r, e->to, ring);
    for (i = 0; i < count; i ++) {
        box_mesh_reduce_push(r, e->to, ring[i]);
        box_mesh_reduce_push(r, ring[i], e->to);
    }
}

static void box_mesh_reduce_border(
    mesh_reduce_t *r,
    uint32_t a,
    uint32_t b,
    int32_t t)
{
    const uint32_t *tri = &r->tris[t * 3];
    uint32_t c = tri[0] ^ tri[1] ^ tri[2] ^ a ^ b;
    vec3 edge, other, normal, plane;
    glm_vec3_sub(r->v[b].position, r->v[a].position, edge);
    glm_vec3_sub(r->v[c].position, r->v[a].position, other);
    glm_vec3_cross(edge, other, normal);
    glm_vec3_crossn(normal, edge, plane);
    double d = -glm_vec3_dot(plane, r->v[a].position);
    box_mesh_quadric_add(r->q[a], plane, d);
    box_mesh_quadric_add(r->q[b], plane, d);
    r->border[a] ++;
    r->border[b] ++;
}

static void box_mesh_reduce_init(
    mesh_reduce_t *r)
{
    ecs_map_t edges;
    ecs_map_init(&edges, NULL);
    int32_t t, k;
    for (t = 0; t < r->tri_count; t ++) {
        const uint32_t *c = &r->tris[t * 3];
        vec3 ab, ac, n;
        glm_vec3_sub(r->v[c[1]].position, r->v[c[0]].position, ab);
        glm_vec3_sub(r->v[c[2]].position, r->v[c[0]].position, ac);
        glm_vec3_cross(ab, ac, n);
        float len = glm_vec3_norm(n);
        if (len > 1e-12f) {
            glm_vec3_scale(n, 1.0f / len, n);
        }

        double d = -glm_vec3_dot(n, r->v[c[0]].position);
        for (k = 0; k < 3; k ++) {
            uint32_t a = c[k], b = c[(k + 1) % 3];
            uint64_t key = a < b ? ((uint64_t)a << 32) | b : ((uint64_t)b << 32) | a;
            ecs_map_val_t *value = ecs_map_ensure(&edges, key);
            if (!*value) {
                *value = (uint64_t)t << 32;
            } else if (r->params->paired &&
                r->params->paired[*value >> 32] != r->params->paired[t])
            {
                r->locked[a] = r->locked[b] = true;
            }

            (*value) ++;
            *ecs_vec_append_t(NULL, &r->faces[a], int32_t) = t;
            if (len > 1e-12f) {
                box_mesh_quadric_add(r->q[a], n, d);
            }
        }
    }

    ecs_map_iter_t it = ecs_map_iter(&edges);
    while (ecs_map_next(&it)) {
        uint64_t key = ecs_map_key(&it);
        uint64_t value = ecs_map_value(&it);
        uint32_t a = (uint32_t)(key >> 32), b = (uint32_t)key;
        if (r->border && (uint32_t)value == 1) {
            box_mesh_reduce_border(r, a, b, (int32_t)(value >> 32));
        } else if ((uint32_t)value != 2) {
            r->locked[a] = r->locked[b] = true;
        }
    }

    ecs_map_fini(&edges);
    if (r->border) {
        for (int32_t i = 0; i < r->vertex_count; i ++) {
            if (r->border[i] && r->border[i] != 2) {
                r->locked[i] = true;
            }
        }
    }
}

int32_t box_mesh_reduce(
    const box_mesh_reduce_params_t *params)
{
    mesh_reduce_t r = {
        .v = params->vertices,
        .tris = params->indices,
        .params = params,
        .vertex_count = params->vertex_count,
        .tri_count = params->index_count / 3,
        .error = params->error * params->error,
        .longest = params->longest * params->longest
    };
    int32_t i, k;
    reduce_edge_t e;
    if (r.vertex_count < 4 || r.tri_count < 4 || !(params->error > 0)) {
        return params->index_count;
    }

    r.q = ecs_os_calloc(ECS_SIZEOF(double[10]) * r.vertex_count);
    r.faces = ecs_os_calloc_n(ecs_vec_t, r.vertex_count);
    r.locked = ecs_os_calloc_n(bool, r.vertex_count);
    if (params->simplify_boundary) {
        r.border = ecs_os_calloc_n(int32_t, r.vertex_count);
    }

    r.dead = ecs_os_calloc_n(bool, r.vertex_count);
    r.stamp = ecs_os_calloc_n(int32_t, r.vertex_count);
    r.gone = ecs_os_calloc_n(bool, r.tri_count);
    ecs_vec_init_t(NULL, &r.heap, reduce_edge_t, r.tri_count * 3);
    box_mesh_reduce_init(&r);
    for (i = 0; i < r.tri_count; i ++) {
        for (k = 0; k < 3; k ++) {
            box_mesh_reduce_push(&r, (int32_t)r.tris[i * 3 + k],
                (int32_t)r.tris[i * 3 + (k + 1) % 3]);
            box_mesh_reduce_push(&r, (int32_t)r.tris[i * 3 + (k + 1) % 3],
                (int32_t)r.tris[i * 3 + k]);
        }
    }

    while (box_mesh_reduce_pop(&r, &e)) {
        if (!r.dead[e.from] && !r.dead[e.to] && e.from_stamp == r.stamp[e.from] &&
            e.to_stamp == r.stamp[e.to] && box_mesh_reduce_valid(&r, &e))
        {
            box_mesh_reduce_collapse(&r, &e);
        }
    }

    int32_t written = 0;
    for (i = 0; i < r.tri_count; i ++) {
        if (!r.gone[i]) {
            if (params->paired) {
                params->paired[written / 3] = params->paired[i];
            }

            for (k = 0; k < 3; k ++) {
                r.tris[written ++] = r.tris[3 * i + k];
            }
        }
    }

    for (i = 0; i < r.vertex_count; i ++) {
        ecs_vec_fini_t(NULL, &r.faces[i], int32_t);
    }

    ecs_vec_fini_t(NULL, &r.heap, reduce_edge_t);
    ecs_os_free(r.q);
    ecs_os_free(r.faces);
    ecs_os_free(r.locked);
    ecs_os_free(r.border);
    ecs_os_free(r.dead);
    ecs_os_free(r.stamp);
    ecs_os_free(r.gone);

    return written;
}

static void box_mesh_reduce_faces(
    box_mesh_t *mesh,
    const vec3 *positions,
    int32_t level)
{
    int32_t total = mesh->index_count;
    if (total < 12) {
        return;
    }

    box_mesh_bounds(mesh);
    float diameter = glm_vec3_distance(mesh->min, mesh->max);
    if (!(diameter > 0.0f) || !isfinite(diameter)) {
        return;
    }

    for (int32_t i = 0; i < mesh->vertex_count; i ++) {
        float *p = mesh->vertices[i].position;
        glm_vec3_sub(p, mesh->min, p);
        glm_vec3_scale(p, 1.0f / diameter, p);
    }

    bool *paired = ecs_os_calloc_n(bool, total / 3);
    uint32_t *indices = mesh->indices;
    ecs_map_t edges;
    ecs_map_init(&edges, NULL);
    int32_t count = 0;
    for (int32_t i = 0; i < total; i += 3) {
        const uint32_t *tri = indices + i;
        int32_t k = tri[0] < tri[1] ? 0 : 1;
        k = tri[k] < tri[2] ? k : 2;
        uint32_t a = tri[k], b = tri[(k + 1) % 3], c = tri[(k + 2) % 3];
        const ecs_map_val_t *other = ecs_map_get(&edges, (uint64_t)a << 32 | c);
        if (other && indices[*other + 2] == b && !paired[*other / 3]) {
            paired[*other / 3] = true;
        } else {
            *ecs_map_ensure(&edges, (uint64_t)a << 32 | b) = (uint64_t)count;
            indices[count ++] = a;
            indices[count ++] = b;
            indices[count ++] = c;
        }
    }

    ecs_map_fini(&edges);
    int32_t reduced = box_mesh_reduce(&(box_mesh_reduce_params_t){
        .vertices = mesh->vertices, .vertex_count = mesh->vertex_count,
        .indices = indices, .index_count = count,
        .error = ldexpf(1.0f, level - 7), .longest = 1.0f,
        .simplify_boundary = true, .paired = paired
    });

    for (int32_t i = 0; i < mesh->vertex_count; i ++) {
        ecs_os_memcpy_t(mesh->vertices[i].position, positions[i], vec3);
    }

    mesh->index_count = reduced;
    for (int32_t i = 0; i < reduced; i += 3) {
        if (paired[i / 3]) {
            indices[mesh->index_count ++] = indices[i + 2];
            indices[mesh->index_count ++] = indices[i + 1];
            indices[mesh->index_count ++] = indices[i];
        }
    }

    ecs_os_free(paired);
}
