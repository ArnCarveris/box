/**
 * @file controllers/collide_mesh.c
 * @brief The faces of a unit mesh that controllers collide with, built once per mesh.
 *
 * Coplanar neighbouring triangles merge into convex faces, which a capsule or a ray tests in
 * place of the triangles; the controller scratch keeps the faces while shapes use the mesh.
 */

#include "controllers.h"
#include "../geometry/mesh_cache.h"
#include <math.h>
#include <string.h>

/** Step of the grid corners of a mesh are welded on, relative to the size of the mesh */
#define BOX_COLLIDE_WELD (1e-6f)

/** Distance from the plane of a face within which a corner lies on it, relative to the size of
 * the mesh */
#define BOX_COLLIDE_FLAT (1e-5f)

/** Sine of the angle below which three corners of a face run in a line */
#define BOX_COLLIDE_LINE (1e-4f)

/** Passes over the edges of a mesh that merge the faces on either side */
#define BOX_COLLIDE_PASSES (8)

/** Updates in a row a mesh has no users before its faces are dropped */
#define BOX_COLLIDE_MESH_IDLE (60)

/** Most meshes one update drops the faces of */
#define BOX_COLLIDE_MESH_DROP (64)

/** A corner of a mesh rounded to the grid corners are welded on */
typedef struct box_collide_weld_t {
    int64_t key[3]; /**< Position in steps of the grid */
    int32_t vertex; /**< The vertex */
} box_collide_weld_t;

/** An edge of a triangle, keyed by its corners in either order */
typedef struct box_collide_edge_t {
    uint64_t key;     /**< Lower corner in the high half, higher corner in the low half */
    int32_t tri;      /**< The triangle */
    int32_t from;     /**< Corner the triangle runs the edge from */
} box_collide_edge_t;

/** Faces of a mesh while coplanar neighbours are merged */
typedef struct box_collide_build_t {
    const vec3 *points;  /**< Welded corners */
    int32_t *parent;     /**< Triangle each triangle merged into, itself for a face */
    int32_t *start;      /**< Offset of the corners of a face in the pool */
    int32_t *size;       /**< Corners of a face */
    vec3 *normal;        /**< Unit normal of the triangle a face started from */
    ecs_vec_t pool;      /**< int32_t corners of the faces, in order around their normal */
    float flat;          /**< Distance from the plane of a face within which a corner is on it */
} box_collide_build_t;

/** Order corners rounded to the weld grid.
 *
 * @param a The first corner
 * @param b The second corner
 * @return Negative, zero or positive as a sorts before, with or after b
 */
static int box_collide_weld_cmp(
    const void *a,
    const void *b)
{
    const box_collide_weld_t *wa = a, *wb = b;
    int32_t i;
    int result = 0;
    for (i = 0; i < 3 && !result; i ++) {
        result = (wa->key[i] > wb->key[i]) - (wa->key[i] < wb->key[i]);
    }

    return result ? result : (wa->vertex > wb->vertex) - (wa->vertex < wb->vertex);
}

/** Order edges by their corners.
 *
 * @param a The first edge
 * @param b The second edge
 * @return Negative, zero or positive as a sorts before, with or after b
 */
static int box_collide_edge_cmp(
    const void *a,
    const void *b)
{
    const box_collide_edge_t *ea = a, *eb = b;
    int result = (ea->key > eb->key) - (ea->key < eb->key);

    return result ? result : (ea->tri > eb->tri) - (ea->tri < eb->tri);
}

/** Find the face a triangle merged into.
 *
 * @param b The build
 * @param tri The triangle
 * @return The triangle that names the face
 */
static int32_t box_collide_face_of(
    box_collide_build_t *b,
    int32_t tri)
{
    int32_t root = tri;
    while (b->parent[root] != root) {
        root = b->parent[root];
    }

    while (b->parent[tri] != root) {
        int32_t next = b->parent[tri];
        b->parent[tri] = root;
        tri = next;
    }

    return root;
}

/** Test whether three corners of a face turn the way of its normal, or run in a line.
 *
 * @param b The build
 * @param n The normal of the face
 * @param prev The corner before
 * @param cur The corner
 * @param next The corner after
 * @param line Receives whether the corners run in a line
 * @return true when the face is convex at the corner
 */
static bool box_collide_convex(
    const box_collide_build_t *b,
    const vec3 n,
    int32_t prev,
    int32_t cur,
    int32_t next,
    bool *line)
{
    vec3 e1, e2, cross;
    float turn, scale;
    glm_vec3_sub(ECS_CONST_CAST(float*, b->points[cur]), ECS_CONST_CAST(float*, b->points[prev]),
        e1);
    glm_vec3_sub(ECS_CONST_CAST(float*, b->points[next]), ECS_CONST_CAST(float*, b->points[cur]),
        e2);
    glm_vec3_cross(e1, e2, cross);
    turn = glm_vec3_dot(cross, ECS_CONST_CAST(float*, n));
    scale = BOX_COLLIDE_LINE * glm_vec3_norm(e1) * glm_vec3_norm(e2);
    if (line) {
        *line = glm_vec3_norm(cross) <= scale && glm_vec3_dot(e1, e2) > 0;
    }

    return turn >= -scale;
}

/** Merge the faces on either side of an edge when they lie in one plane and stay convex.
 *
 * The corners of the merged face run from the corner where the edge starts around the face on
 * the other side, then from the corner where the edge ends around the face it started on.
 *
 * @param b The build
 * @param e The edge, as the first face runs it
 * @param other The triangle on the other side
 * @return true when the faces merged
 */
static bool box_collide_merge(
    box_collide_build_t *b,
    const box_collide_edge_t *e,
    int32_t other)
{
    int32_t p = box_collide_face_of(b, e->tri), q = box_collide_face_of(b, other);
    int32_t from = e->from, to = (int32_t)(e->key >> 32) == from ?
        (int32_t)(e->key & 0xFFFFFFFF) : (int32_t)(e->key >> 32);
    int32_t ip = -1, iq = -1, i, j, np, nq, count;
    int32_t merged[BOX_COLLIDE_CORNERS];
    const int32_t *cp, *cq;
    const float *n = b->normal[p];
    bool result = false;
    if (p == q || glm_vec3_dot(b->normal[p], b->normal[q]) <= 0) {
        goto done;
    }

    np = b->size[p];
    nq = b->size[q];
    count = np + nq - 2;
    if (count > BOX_COLLIDE_CORNERS) {
        goto done;
    }

    cp = ecs_vec_get_t(&b->pool, int32_t, b->start[p]);
    cq = ecs_vec_get_t(&b->pool, int32_t, b->start[q]);
    for (i = 0; i < np && ip < 0; i ++) {
        ip = cp[i] == from && cp[(i + 1) % np] == to ? i : -1;
    }

    for (i = 0; i < nq && iq < 0; i ++) {
        iq = cq[i] == to && cq[(i + 1) % nq] == from ? i : -1;
    }

    if (ip < 0 || iq < 0) {
        goto done;
    }

    merged[0] = from;
    for (i = 0; i < nq - 2; i ++) {
        int32_t corner = cq[(iq + 2 + i) % nq];
        vec3 d;
        glm_vec3_sub(ECS_CONST_CAST(float*, b->points[corner]),
            ECS_CONST_CAST(float*, b->points[from]), d);
        if (fabsf(glm_vec3_dot(d, ECS_CONST_CAST(float*, n))) > b->flat) {
            goto done;
        }

        for (j = 0; j < np; j ++) {
            if (cp[j] == corner) {
                goto done;
            }
        }

        merged[1 + i] = corner;
    }

    merged[nq - 1] = to;
    for (i = 0; i < np - 2; i ++) {
        merged[nq + i] = cp[(ip + 2 + i) % np];
    }

    if (!box_collide_convex(b, n, merged[count - 1], merged[0], merged[1], NULL) ||
        !box_collide_convex(b, n, merged[nq - 2], merged[nq - 1], merged[nq % count], NULL))
    {
        goto done;
    }

    b->start[p] = ecs_vec_count(&b->pool);
    b->size[p] = count;
    ecs_os_memcpy_n(ecs_vec_grow_t(NULL, &b->pool, int32_t, count), merged, int32_t, count);
    b->parent[q] = p;
    result = true;

done:
    return result;
}

/** Collect the faces of a unit mesh and build their hierarchy.
 *
 * Corners that round to one point of a fine grid are welded. Neighbouring triangles that lie in
 * one plane, such as the rings a lathe adds for shading, merge into convex faces, whose corners
 * that run in a line are dropped. The faces of a closed mesh wind around their outward normal.
 *
 * @param mesh The unit mesh
 * @param out The faces, written
 */
static void box_collide_mesh_build(
    const box_mesh_t *mesh,
    box_collide_mesh_t *out)
{
    int32_t i, k, j, count = (mesh->index_count ? mesh->index_count : mesh->vertex_count) / 3;
    int32_t vertices = mesh->vertex_count, unique = 0, tris = 0, edges = 0, pass, merges = 1;
    box_collide_weld_t *weld = ecs_os_malloc_n(box_collide_weld_t, vertices + 1);
    int32_t *id = ecs_os_malloc_n(int32_t, vertices + 1);
    vec3 *points = ecs_os_malloc_n(vec3, vertices + 1);
    int32_t *corners = ecs_os_malloc_n(int32_t, count * 3 + 1);
    box_collide_edge_t *edge = ecs_os_malloc_n(box_collide_edge_t, count * 3 + 1);
    box_bvh_leaf_t *leaves = ecs_os_malloc_n(box_bvh_leaf_t, count + 1);
    box_collide_build_t b = { .points = points };
    ecs_vec_t kept, spheres, planes;
    float extent = 0, grid;
    double volume = 0;
    bool closed = true;
    ecs_vec_init_t(NULL, &b.pool, int32_t, count * 3);
    ecs_vec_init_t(NULL, &kept, vec3, count * 3);
    ecs_vec_init_t(NULL, &spheres, vec4, count);
    ecs_vec_init_t(NULL, &planes, vec4, count);
    b.parent = ecs_os_malloc_n(int32_t, count + 1);
    b.start = ecs_os_malloc_n(int32_t, count + 1);
    b.size = ecs_os_malloc_n(int32_t, count + 1);
    b.normal = ecs_os_malloc_n(vec3, count + 1);
    for (i = 0; i < vertices; i ++) {
        const float *v = mesh->vertices[i].position;
        if (isfinite(v[0] + v[1] + v[2])) {
            extent = fmaxf(extent, fmaxf(fmaxf(fabsf(v[0]), fabsf(v[1])), fabsf(v[2])));
        }
    }

    grid = fmaxf(extent, FLT_MIN) * BOX_COLLIDE_WELD;
    b.flat = fmaxf(extent, FLT_MIN) * BOX_COLLIDE_FLAT;
    for (i = 0; i < vertices; i ++) {
        const float *v = mesh->vertices[i].position;
        bool finite = isfinite(v[0] + v[1] + v[2]);
        for (k = 0; k < 3; k ++) {
            weld[i].key[k] = finite ? (int64_t)llround((double)v[k] / (double)grid) : INT64_MAX;
        }

        weld[i].vertex = i;
    }

    qsort(weld, (size_t)vertices, sizeof(box_collide_weld_t), box_collide_weld_cmp);
    for (i = 0; i < vertices; i ++) {
        if (!i || memcmp(weld[i - 1].key, weld[i].key, sizeof(weld[i].key))) {
            glm_vec3_copy(mesh->vertices[weld[i].vertex].position, points[unique ++]);
        }

        id[weld[i].vertex] = weld[i].key[0] == INT64_MAX ? -1 : unique - 1;
    }

    for (i = 0; i < count; i ++) {
        int32_t *c = &corners[tris * 3];
        vec3 e1, e2, n;
        bool valid = true;
        for (k = 0; k < 3 && valid; k ++) {
            uint32_t index = mesh->index_count ? mesh->indices[i * 3 + k] : (uint32_t)(i * 3 + k);
            valid = index < (uint32_t)vertices && id[index] >= 0;
            c[k] = valid ? id[index] : -1;
        }

        if (!valid || c[0] == c[1] || c[1] == c[2] || c[2] == c[0]) {
            continue;
        }

        glm_vec3_sub(points[c[1]], points[c[0]], e1);
        glm_vec3_sub(points[c[2]], points[c[0]], e2);
        glm_vec3_cross(e1, e2, n);
        if (!(glm_vec3_norm2(n) > 0)) {
            continue;
        }

        glm_vec3_cross(points[c[1]], points[c[2]], e1);
        volume += (double)glm_vec3_dot(points[c[0]], e1);
        glm_vec3_normalize_to(n, b.normal[tris]);
        b.parent[tris] = tris;
        b.start[tris] = ecs_vec_count(&b.pool);
        b.size[tris] = 3;
        ecs_os_memcpy_n(ecs_vec_grow_t(NULL, &b.pool, int32_t, 3), c, int32_t, 3);
        for (k = 0; k < 3; k ++) {
            int32_t from = c[k], to = c[(k + 1) % 3];
            uint32_t lo = (uint32_t)(from < to ? from : to), hi = (uint32_t)(from < to ? to : from);
            edge[edges ++] = (box_collide_edge_t){
                .key = ((uint64_t)lo << 32) | hi, .tri = tris, .from = from };
        }

        tris ++;
    }

    qsort(edge, (size_t)edges, sizeof(box_collide_edge_t), box_collide_edge_cmp);
    for (i = 0; i < edges && closed; i += 2) {
        closed = i + 1 < edges && edge[i].key == edge[i + 1].key &&
            edge[i].from != edge[i + 1].from && (i + 2 >= edges || edge[i + 2].key != edge[i].key);
    }

    closed = closed && tris > 0;
    out->closed = closed;
    for (pass = 0; pass < BOX_COLLIDE_PASSES && merges; pass ++) {
        merges = 0;
        for (i = 0; i + 1 < edges; i ++) {
            bool pair = edge[i].key == edge[i + 1].key && edge[i].from != edge[i + 1].from &&
                (i + 2 >= edges || edge[i + 2].key != edge[i].key) &&
                (!i || edge[i - 1].key != edge[i].key);
            if (pair) {
                merges += box_collide_merge(&b, &edge[i], edge[i + 1].tri);
            }
        }
    }

    out->starts = ecs_os_malloc_n(int32_t, tris + 1);
    out->count = 0;
    box_bvh_init(&out->tree);
    for (i = 0; i < tris; i ++) {
        int32_t ring[BOX_COLLIDE_CORNERS], n = b.size[i], removed = 1;
        vec4 *sphere, *plane;
        vec3 center = {0};
        if (b.parent[i] != i) {
            continue;
        }

        ecs_os_memcpy_n(ring, ecs_vec_get_t(&b.pool, int32_t, b.start[i]), int32_t, n);
        while (removed && n >= 3) {
            removed = 0;
            for (k = 0; k < n && n >= 3; k ++) {
                bool line = false;
                box_collide_convex(&b, b.normal[i], ring[(k + n - 1) % n], ring[k],
                    ring[(k + 1) % n], &line);
                if (line) {
                    for (j = k; j < n - 1; j ++) {
                        ring[j] = ring[j + 1];
                    }

                    n --;
                    k --;
                    removed ++;
                }
            }
        }

        if (n < 3) {
            continue;
        }

        for (k = 0; closed && volume < 0 && k < n / 2; k ++) {
            int32_t swap = ring[k];
            ring[k] = ring[n - 1 - k];
            ring[n - 1 - k] = swap;
        }

        out->starts[out->count] = ecs_vec_count(&kept);
        glm_vec3_copy(points[ring[0]], leaves[out->count].min);
        glm_vec3_copy(points[ring[0]], leaves[out->count].max);
        for (k = 0; k < n; k ++) {
            glm_vec3_copy(points[ring[k]], *ecs_vec_append_t(NULL, &kept, vec3));
            glm_vec3_minv(leaves[out->count].min, points[ring[k]], leaves[out->count].min);
            glm_vec3_maxv(leaves[out->count].max, points[ring[k]], leaves[out->count].max);
        }

        plane = ecs_vec_append_t(NULL, &planes, vec4);
        glm_vec4_zero(*plane);
        for (k = 0; k < n; k ++) {
            const float *u = points[ring[k]], *w = points[ring[(k + 1) % n]];
            (*plane)[0] += (u[1] - w[1]) * (u[2] + w[2]);
            (*plane)[1] += (u[2] - w[2]) * (u[0] + w[0]);
            (*plane)[2] += (u[0] - w[0]) * (u[1] + w[1]);
            glm_vec3_muladds(points[ring[k]], 1.0f / (float)n, center);
        }

        glm_vec3_normalize(*plane);
        (*plane)[3] = glm_vec3_dot(*plane, center);
        sphere = ecs_vec_append_t(NULL, &spheres, vec4);
        glm_vec3_center(leaves[out->count].min, leaves[out->count].max, *sphere);
        (*sphere)[3] = 0;
        for (k = 0; k < n; k ++) {
            (*sphere)[3] = fmaxf((*sphere)[3], glm_vec3_distance(*sphere, points[ring[k]]));
        }

        leaves[out->count].item = out->count;
        out->count ++;
    }

    out->starts[out->count] = ecs_vec_count(&kept);
    out->points = ecs_vec_first_t(&kept, vec3);
    out->spheres = ecs_vec_first_t(&spheres, vec4);
    out->planes = ecs_vec_first_t(&planes, vec4);
    if (out->count) {
        box_bvh_build(&out->tree, leaves, out->count);
    }

    ecs_vec_fini_t(NULL, &b.pool, int32_t);
    ecs_os_free(b.parent);
    ecs_os_free(b.start);
    ecs_os_free(b.size);
    ecs_os_free(b.normal);
    ecs_os_free(leaves);
    ecs_os_free(edge);
    ecs_os_free(corners);
    ecs_os_free(points);
    ecs_os_free(id);
    ecs_os_free(weld);
}

const box_collide_mesh_t* box_collider_mesh(
    ControllerScratch *scratch,
    box_mesh_cache_t *cache,
    uint32_t handle)
{
    box_collide_mesh_t *result = ecs_map_get_deref(&scratch->meshes, box_collide_mesh_t,
        handle);
    const box_mesh_t *mesh = result ? NULL : box_mesh_cache_get(cache, handle);
    if (mesh) {
        result = ecs_os_calloc_t(box_collide_mesh_t);
        result->handle = handle;
        box_collide_mesh_build(mesh, result);
        box_mesh_cache_hold(cache, handle);
        ecs_map_insert_ptr(&scratch->meshes, handle, result);
    }

    return result;
}

/** Free the faces of a mesh.
 *
 * @param mesh The faces
 */
static void box_collide_mesh_free(
    box_collide_mesh_t *mesh)
{
    box_bvh_fini(&mesh->tree);
    ecs_os_free(mesh->points);
    ecs_os_free(mesh->spheres);
    ecs_os_free(mesh->planes);
    ecs_os_free(mesh->starts);
    ecs_os_free(mesh);
}

void box_collider_meshes_prune(
    const ecs_world_t *world,
    ControllerScratch *scratch)
{
    box_mesh_cache_t *cache = box_mesh_cache_of(world);
    ecs_map_iter_t it = ecs_map_iter(&scratch->meshes);
    uint32_t drop[BOX_COLLIDE_MESH_DROP];
    int32_t i, count = 0;
    while (cache && ecs_map_next(&it)) {
        box_collide_mesh_t *mesh = ecs_map_ptr(&it);
        mesh->idle = box_mesh_cache_users(cache, mesh->handle) ? 0 : mesh->idle + 1;
        if (mesh->idle > BOX_COLLIDE_MESH_IDLE && count < BOX_COLLIDE_MESH_DROP) {
            drop[count ++] = mesh->handle;
        }
    }

    for (i = 0; i < count; i ++) {
        box_collide_mesh_t *mesh = ecs_map_get_deref(&scratch->meshes, box_collide_mesh_t,
            drop[i]);
        ecs_map_remove(&scratch->meshes, drop[i]);
        box_mesh_cache_unhold(cache, mesh->handle);
        box_collide_mesh_free(mesh);
    }
}

void box_collider_meshes_fini(
    ControllerScratch *scratch)
{
    ecs_map_iter_t it = ecs_map_iter(&scratch->meshes);
    while (ecs_map_next(&it)) {
        box_collide_mesh_free(ecs_map_ptr(&it));
    }

    ecs_map_fini(&scratch->meshes);
}
