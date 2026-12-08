/**
 * @file animation/skin_reduce.c
 * @brief Reduces the fused surface of a Skin with edge collapses ordered by the quadric error of
 * the planes around them, and repeats its texture across the seams where its u wraps.
 */

#include "skin_reduce.h"
#include <float.h>

/** Most vertices around a vertex a collapse looks at */
#define BOX_SKIN_REDUCE_RING (64)

/** Least share of the bone weights two vertices of a collapse have in common */
#define BOX_SKIN_REDUCE_OVERLAP (0.8f)

/** A collapse of a vertex into a vertex next to it */
typedef struct reduce_edge_t {
    float cost;             /**< Quadric error of the collapse */
    int32_t from;           /**< The vertex that is removed */
    int32_t to;             /**< The vertex it moves into */
    int32_t from_stamp;     /**< Stamp of from when the collapse was weighed */
    int32_t to_stamp;       /**< Stamp of to when the collapse was weighed */
} reduce_edge_t;

/** A surface being reduced */
typedef struct skin_reduce_t {
    box_vertex_t *v;        /**< Its vertices */
    const vec4 *data;       /**< BOX_SKIN_DATA per vertex */
    uint32_t *tris;         /**< Three vertices per triangle */
    int32_t vertex_count;   /**< Vertices */
    int32_t tri_count;      /**< Triangles */
    double (*q)[10];        /**< Quadric of the planes around each vertex */
    ecs_vec_t *faces;       /**< int32_t per vertex, the triangles it is a corner of */
    bool *locked;           /**< Per vertex whether it is on an open border */
    bool *dead;             /**< Per vertex whether it was collapsed */
    bool *gone;             /**< Per triangle whether a collapse removed it */
    int32_t *stamp;         /**< Per vertex the number of collapses into it */
    ecs_vec_t heap;         /**< reduce_edge_t, the collapses, cheapest first */
    float error;            /**< Largest quadric error of a collapse */
    float longest;          /**< Squared length of the longest edge a collapse may make */
} skin_reduce_t;

/** Add a plane to a quadric.
 *
 * @param q The quadric
 * @param n The unit normal of the plane
 * @param d The offset of the plane
 */
static void box_skin_quadric_add(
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

/** Get the error of a point for the sum of two quadrics.
 *
 * @param a A quadric
 * @param b The other quadric
 * @param p The point
 * @return The sum of the squared distances of the point to the planes of the quadrics
 */
static float box_skin_quadric_error(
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

/** Get the share of the bone weights of two vertices they have in common.
 *
 * @param r The surface
 * @param a A vertex
 * @param b The other vertex
 * @return From 0 for no bone in common to 1 for the same weights
 */
static float box_skin_reduce_overlap(
    const skin_reduce_t *r,
    int32_t a,
    int32_t b)
{
    const float *ba = r->data[a * BOX_SKIN_DATA], *wa = r->data[a * BOX_SKIN_DATA + 1];
    const float *bb = r->data[b * BOX_SKIN_DATA], *wb = r->data[b * BOX_SKIN_DATA + 1];
    float result = 0.0f;
    int32_t i, k;
    for (i = 0; i < BOX_SKIN_INFLUENCES; i ++) {
        for (k = 0; k < BOX_SKIN_INFLUENCES; k ++) {
            if (wa[i] > 0.0f && wb[k] > 0.0f && ba[i] == bb[k]) {
                result += glm_min(wa[i], wb[k]);
            }
        }
    }

    return result;
}

/** Add a collapse to the heap, unless its vertex is locked, it joins vertices that bend with
 * different bones or it makes an edge that is too long.
 *
 * @param r The surface
 * @param from The vertex that is removed
 * @param to The vertex it moves into
 */
static void box_skin_reduce_push(
    skin_reduce_t *r,
    int32_t from,
    int32_t to)
{
    if (r->locked[from] || r->dead[from] || r->dead[to] ||
        glm_vec3_distance2(r->v[from].position, r->v[to].position) > r->longest ||
        box_skin_reduce_overlap(r, from, to) < BOX_SKIN_REDUCE_OVERLAP)
    {
        goto done;
    }

    float cost = box_skin_quadric_error(r->q[from], r->q[to], r->v[to].position);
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

/** Take the cheapest collapse from the heap.
 *
 * @param r The surface
 * @param out Receives the collapse
 * @return False when the heap is empty
 */
static bool box_skin_reduce_pop(
    skin_reduce_t *r,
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

/** Collect the vertices around a vertex.
 *
 * @param r The surface
 * @param v The vertex
 * @param out Receives the vertices, BOX_SKIN_REDUCE_RING at most
 * @return The number of vertices, -1 when there are more than fit
 */
static int32_t box_skin_reduce_ring(
    const skin_reduce_t *r,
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
                result = result < BOX_SKIN_REDUCE_RING - 1 ? result + 1 : -1;
            }
        }
    }

    return result;
}

/** Check whether a triangle has a vertex.
 *
 * @param r The surface
 * @param t The triangle
 * @param v The vertex
 * @return True when v is a corner of t
 */
static bool box_skin_reduce_has(
    const skin_reduce_t *r,
    int32_t t,
    int32_t v)
{
    const uint32_t *c = &r->tris[t * 3];
    bool result = (int32_t)c[0] == v || (int32_t)c[1] == v || (int32_t)c[2] == v;

    return result;
}

/** Check whether a collapse keeps the surface a manifold and turns no triangle over: the edge
 * exists, two triangles share it, its ends have two vertices around them in common, and the
 * triangles that move keep facing the way they faced.
 *
 * @param r The surface
 * @param e The collapse
 * @return True when the collapse may be done
 */
static bool box_skin_reduce_valid(
    const skin_reduce_t *r,
    const reduce_edge_t *e)
{
    int32_t ra[BOX_SKIN_REDUCE_RING], rb[BOX_SKIN_REDUCE_RING];
    int32_t na = box_skin_reduce_ring(r, e->from, ra), nb = box_skin_reduce_ring(r, e->to, rb);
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

        if (box_skin_reduce_has(r, t, e->to)) {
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

    return result && shared == 2 && common == 2;
}

/** Collapse a vertex into a vertex next to it and weigh the collapses around it again.
 *
 * @param r The surface
 * @param e The collapse
 */
static void box_skin_reduce_collapse(
    skin_reduce_t *r,
    const reduce_edge_t *e)
{
    int32_t ring[BOX_SKIN_REDUCE_RING];
    int32_t i, k, count = ecs_vec_count(&r->faces[e->from]);
    for (i = 0; i < count; i ++) {
        int32_t t = *ecs_vec_get_t(&r->faces[e->from], int32_t, i);
        if (r->gone[t]) {
            continue;
        }

        if (box_skin_reduce_has(r, t, e->to)) {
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
    count = box_skin_reduce_ring(r, e->to, ring);
    for (i = 0; i < count; i ++) {
        box_skin_reduce_push(r, e->to, ring[i]);
        box_skin_reduce_push(r, ring[i], e->to);
    }
}

/** Find the triangles around each vertex, the quadrics of their planes, and lock the vertices
 * of edges that do not have two triangles.
 *
 * @param r The surface
 */
static void box_skin_reduce_init(
    skin_reduce_t *r)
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
            (*ecs_map_ensure(&edges, key)) ++;
            *ecs_vec_append_t(NULL, &r->faces[a], int32_t) = t;
            if (len > 1e-12f) {
                box_skin_quadric_add(r->q[a], n, d);
            }
        }
    }

    ecs_map_iter_t it = ecs_map_iter(&edges);
    while (ecs_map_next(&it)) {
        uint64_t key = ecs_map_key(&it);
        if (ecs_map_value(&it) != 2) {
            r->locked[key >> 32] = true;
            r->locked[key & 0xFFFFFFFF] = true;
        }
    }

    ecs_map_fini(&edges);
}

/** Write the triangles that are left and the vertices they use over the surface.
 *
 * @param r The surface
 * @param vertices box_vertex_t, the vertices of the surface start at first
 * @param data vec4, BOX_SKIN_DATA per vertex
 * @param indices uint32_t, the indices of the surface start at start
 * @param first The first vertex of the surface
 * @param start The first index of the surface
 */
static void box_skin_reduce_write(
    skin_reduce_t *r,
    ecs_vec_t *vertices,
    ecs_vec_t *data,
    ecs_vec_t *indices,
    int32_t first,
    int32_t start)
{
    int32_t *map = ecs_os_malloc_n(int32_t, r->vertex_count);
    int32_t i, k, used = 0, written = 0;
    for (i = 0; i < r->vertex_count; i ++) {
        map[i] = -1;
    }

    for (i = 0; i < r->tri_count; i ++) {
        for (k = 0; k < 3 && !r->gone[i]; k ++) {
            map[r->tris[i * 3 + k]] = 0;
        }
    }

    for (i = 0; i < r->vertex_count; i ++) {
        if (map[i] < 0) {
            continue;
        }

        map[i] = used;
        r->v[used] = r->v[i];
        ecs_os_memmove_n(ecs_vec_get_t(data, vec4, (first + used) * BOX_SKIN_DATA),
            ecs_vec_get_t(data, vec4, (first + i) * BOX_SKIN_DATA), vec4, BOX_SKIN_DATA);
        used ++;
    }

    uint32_t *out = ecs_vec_get_t(indices, uint32_t, start);
    for (i = 0; i < r->tri_count; i ++) {
        for (k = 0; k < 3 && !r->gone[i]; k ++) {
            out[written ++] = (uint32_t)(first + map[r->tris[i * 3 + k]]);
        }
    }

    ecs_vec_set_count_t(NULL, vertices, box_vertex_t, first + used);
    ecs_vec_set_count_t(NULL, data, vec4, (first + used) * BOX_SKIN_DATA);
    ecs_vec_set_count_t(NULL, indices, uint32_t, start + written);
    ecs_os_free(map);
}

void box_skin_reduce(
    ecs_vec_t *vertices,
    ecs_vec_t *data,
    ecs_vec_t *indices,
    int32_t first,
    int32_t start,
    float error,
    float longest)
{
    skin_reduce_t r = {
        .vertex_count = ecs_vec_count(vertices) - first,
        .tri_count = (ecs_vec_count(indices) - start) / 3,
        .error = error * error,
        .longest = longest * longest
    };
    reduce_edge_t e;
    int32_t i, k;
    if (r.vertex_count < 4 || r.tri_count < 4 || !(error > 0.0f)) {
        goto done;
    }

    r.v = ecs_vec_get_t(vertices, box_vertex_t, first);
    r.data = ecs_vec_get_t(data, vec4, first * BOX_SKIN_DATA);
    r.tris = ecs_os_malloc_n(uint32_t, r.tri_count * 3);
    for (i = 0; i < r.tri_count * 3; i ++) {
        r.tris[i] = *ecs_vec_get_t(indices, uint32_t, start + i) - (uint32_t)first;
    }

    r.q = ecs_os_calloc(ECS_SIZEOF(double[10]) * r.vertex_count);
    r.faces = ecs_os_calloc_n(ecs_vec_t, r.vertex_count);
    r.locked = ecs_os_calloc_n(bool, r.vertex_count);
    r.dead = ecs_os_calloc_n(bool, r.vertex_count);
    r.stamp = ecs_os_calloc_n(int32_t, r.vertex_count);
    r.gone = ecs_os_calloc_n(bool, r.tri_count);
    ecs_vec_init_t(NULL, &r.heap, reduce_edge_t, r.tri_count * 3);
    box_skin_reduce_init(&r);
    for (i = 0; i < r.tri_count; i ++) {
        for (k = 0; k < 3; k ++) {
            box_skin_reduce_push(&r, (int32_t)r.tris[i * 3 + k],
                (int32_t)r.tris[i * 3 + (k + 1) % 3]);
            box_skin_reduce_push(&r, (int32_t)r.tris[i * 3 + (k + 1) % 3],
                (int32_t)r.tris[i * 3 + k]);
        }
    }

    while (box_skin_reduce_pop(&r, &e)) {
        if (!r.dead[e.from] && !r.dead[e.to] && e.from_stamp == r.stamp[e.from] &&
            e.to_stamp == r.stamp[e.to] && box_skin_reduce_valid(&r, &e))
        {
            box_skin_reduce_collapse(&r, &e);
        }
    }

    box_skin_reduce_write(&r, vertices, data, indices, first, start);
    for (i = 0; i < r.vertex_count; i ++) {
        ecs_vec_fini_t(NULL, &r.faces[i], int32_t);
    }

    ecs_vec_fini_t(NULL, &r.heap, reduce_edge_t);
    ecs_os_free(r.tris);
    ecs_os_free(r.q);
    ecs_os_free(r.faces);
    ecs_os_free(r.locked);
    ecs_os_free(r.dead);
    ecs_os_free(r.stamp);
    ecs_os_free(r.gone);
done:
    return;
}

/** Get the copy of a vertex with its u past 1, made on first use.
 *
 * @param vertices box_vertex_t
 * @param data vec4, BOX_SKIN_DATA per vertex
 * @param copies Vertex to its copy
 * @param v The vertex
 * @return The copy
 */
static uint32_t box_skin_seam_copy(
    ecs_vec_t *vertices,
    ecs_vec_t *data,
    ecs_map_t *copies,
    uint32_t v)
{
    ecs_map_val_t *found = ecs_map_get(copies, v);
    uint32_t result;
    if (found) {
        result = (uint32_t)*found;
    } else {
        box_vertex_t copy = *ecs_vec_get_t(vertices, box_vertex_t, (int32_t)v);
        vec4 d[BOX_SKIN_DATA];
        ecs_os_memcpy_n(d, ecs_vec_get_t(data, vec4, (int32_t)v * BOX_SKIN_DATA), vec4,
            BOX_SKIN_DATA);
        copy.uv[0] += 1.0f;
        result = (uint32_t)ecs_vec_count(vertices);
        *ecs_vec_append_t(NULL, vertices, box_vertex_t) = copy;
        ecs_os_memcpy_n(ecs_vec_grow_t(NULL, data, vec4, BOX_SKIN_DATA), d, vec4,
            BOX_SKIN_DATA);
        ecs_map_insert(copies, v, result);
    }

    return result;
}

void box_skin_seams(
    ecs_vec_t *vertices,
    ecs_vec_t *data,
    ecs_vec_t *indices,
    int32_t start)
{
    ecs_map_t copies;
    int32_t i, k, count = ecs_vec_count(indices);
    ecs_map_init(&copies, NULL);
    for (i = start; i + 2 < count; i += 3) {
        uint32_t *t = ecs_vec_get_t(indices, uint32_t, i);
        float lo = FLT_MAX, hi = -FLT_MAX;
        for (k = 0; k < 3; k ++) {
            float u = ecs_vec_get_t(vertices, box_vertex_t, (int32_t)t[k])->uv[0];
            lo = glm_min(lo, u);
            hi = glm_max(hi, u);
        }

        for (k = 0; k < 3 && hi - lo > 0.5f; k ++) {
            if (ecs_vec_get_t(vertices, box_vertex_t, (int32_t)t[k])->uv[0] < 0.5f) {
                t[k] = box_skin_seam_copy(vertices, data, &copies, t[k]);
            }
        }
    }

    ecs_map_fini(&copies);
}
