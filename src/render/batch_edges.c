/**
 * @file render/batch_edges.c
 * @brief Edge adjacency of the meshes of the batches for the wireframe of a view
 * (etc/shaders/debug_wire.wgsl): the triangle across each edge of each triangle, over the
 * vertices welded by position, so a wire draw tells the edges of the silhouette and of the
 * border of a mesh. Built from the mesh in the mesh cache on the main thread, for the meshes a
 * view with a wireframe draws, and sent once per mesh with the packet.
 */

#include "draw.h"
#include "draw_batch.h"

/** Distance up to which the vertices of a mesh weld, relative to its largest coordinate: wider
 * than the rounding of the positions a seam computes twice (the sine of 0 and of 2 pi), far
 * below the size of a triangle. */
#define BOX_DRAWS_EDGE_WELD (1e-5f)

/** Get the cell of a weld grid a coordinate is in.
 *
 * @param x The coordinate
 * @param cell The size of a cell
 * @return The cell
 */
static int32_t box_draws_edge_cell(
    float x,
    float cell)
{
    return (int32_t)floorf(x / cell);
}

/** Hash of a cell of the weld grid.
 *
 * @param c The cell
 * @return The hash
 */
static uint64_t box_draws_edge_cell_hash(
    const int32_t *c)
{
    return box_hash_bytes(BOX_HASH_SEED, c, 3 * ECS_SIZEOF(int32_t));
}

/** Find a vertex within the weld distance of a position in a cell of the weld grid.
 *
 * @param vertices The vertices
 * @param table The open addressing hash table of the vertices by cell, vertex + 1, 0 when empty
 * @param size The number of slots of the table, a power of two
 * @param p The position
 * @param c The cell
 * @param cell The size of a cell
 * @param eps The weld distance
 * @return The slot of the vertex, or the empty slot that ends the probe when there is none
 */
static uint32_t box_draws_edge_weld_find(
    const box_vertex_t *vertices,
    const uint32_t *table,
    uint32_t size,
    const float *p,
    const int32_t *c,
    float cell,
    float eps)
{
    uint32_t slot = (uint32_t)box_draws_edge_cell_hash(c) & (size - 1);
    while (table[slot]) {
        const float *q = vertices[table[slot] - 1].position;
        if (box_draws_edge_cell(q[0], cell) == c[0] &&
            box_draws_edge_cell(q[1], cell) == c[1] &&
            box_draws_edge_cell(q[2], cell) == c[2] &&
            fabsf(p[0] - q[0]) <= eps && fabsf(p[1] - q[1]) <= eps &&
            fabsf(p[2] - q[2]) <= eps)
        {
            break;
        }

        slot = (slot + 1) & (size - 1);
    }

    return slot;
}

/** Weld the vertices of a mesh by position: for each, the first vertex within the weld distance
 * (BOX_DRAWS_EDGE_WELD), found in a grid of cells twice that size hashed by cell, in the cell of
 * the vertex and those its weld distance reaches.
 *
 * @param vertices The vertices
 * @param vertex_count Number of vertices
 * @return The vertex each vertex welds to, freed with ecs_os_free
 */
static uint32_t* box_draws_edge_weld(
    const box_vertex_t *vertices,
    uint32_t vertex_count)
{
    uint32_t *weld = ecs_os_malloc_n(uint32_t, vertex_count);
    uint32_t size = 1, i, k;
    float largest = 0.0f;
    while (size < vertex_count * 2u) {
        size <<= 1;
    }

    for (i = 0; i < vertex_count; i ++) {
        for (k = 0; k < 3; k ++) {
            float x = fabsf(vertices[i].position[k]);
            largest = isfinite(x) && x > largest ? x : largest;
        }
    }

    float eps = BOX_DRAWS_EDGE_WELD * (largest > 1e-30f ? largest : 1e-30f);
    float cell = eps * 2.0f;
    uint32_t *table = ecs_os_calloc_n(uint32_t, size);
    for (i = 0; i < vertex_count; i ++) {
        const float *p = vertices[i].position;
        weld[i] = i;
        if (!isfinite(p[0]) || !isfinite(p[1]) || !isfinite(p[2])) {
            continue;
        }

        int32_t lo[3], hi[3], c[3];
        for (k = 0; k < 3; k ++) {
            lo[k] = box_draws_edge_cell(p[k] - eps, cell);
            hi[k] = box_draws_edge_cell(p[k] + eps, cell);
        }

        uint32_t slot = 0;
        bool found = false;
        for (k = 0; k < 8 && !found; k ++) {
            c[0] = k & 1 ? hi[0] : lo[0];
            c[1] = k & 2 ? hi[1] : lo[1];
            c[2] = k & 4 ? hi[2] : lo[2];
            if (((k & 1) && hi[0] == lo[0]) || ((k & 2) && hi[1] == lo[1]) ||
                ((k & 4) && hi[2] == lo[2]))
            {
                continue;
            }

            slot = box_draws_edge_weld_find(vertices, table, size, p, c, cell, eps);
            found = table[slot] != 0;
        }

        if (found) {
            weld[i] = table[slot] - 1;
            continue;
        }

        for (k = 0; k < 3; k ++) {
            c[k] = box_draws_edge_cell(p[k], cell);
        }

        slot = (uint32_t)box_draws_edge_cell_hash(c) & (size - 1);
        while (table[slot]) {
            slot = (slot + 1) & (size - 1);
        }

        table[slot] = i + 1;
    }

    ecs_os_free(table);

    return weld;
}

/** An edge of a triangle of a mesh, by the welded vertices it joins */
typedef struct box_draws_edge_t {
    uint64_t key;                   /**< The two welded vertices, the lower in the high bits */
    uint32_t index;                 /**< Index of the corner opposite the edge */
} box_draws_edge_t;

/** Order edges by their vertices, then by the corner opposite them.
 *
 * @param a The first edge
 * @param b The second edge
 * @return Negative, zero or positive as a sorts before, with or after b
 */
static int box_draws_edge_compare(
    const void *a,
    const void *b)
{
    const box_draws_edge_t *ea = a, *eb = b;
    int result = (ea->key > eb->key) - (ea->key < eb->key);
    if (!result) {
        result = (ea->index > eb->index) - (ea->index < eb->index);
    }

    return result;
}

/** Compute the edge adjacency of a mesh by matching the edges of its welded vertices, sorted by
 * the pairs of vertices they join.
 *
 * The edge opposite corner k of a triangle is the one between its corners k + 1 and k + 2, so
 * the neighbor across the edge e gets the vertex indices[e]. An edge of more than two triangles
 * keeps the first one as the neighbor of the others.
 *
 * A triangle with two vertices at one position draws nothing and is no neighbor, so the
 * triangles around the pole of a sphere or the center of a cap join each other.
 *
 * @param vertices The vertices
 * @param vertex_count Number of vertices
 * @param indices The indices, three per triangle
 * @param index_count Number of indices
 * @param result Receives one neighbor per index
 */
static void box_draws_edges_build(
    const box_vertex_t *vertices,
    uint32_t vertex_count,
    const uint32_t *indices,
    uint32_t index_count,
    uint32_t *result)
{
    uint32_t *weld = box_draws_edge_weld(vertices, vertex_count);
    box_draws_edge_t *edges = ecs_os_malloc_n(box_draws_edge_t,
        index_count ? index_count : 1);
    uint32_t i, k, count = 0;
    for (i = 0; i < index_count; i ++) {
        result[i] = BOX_RENDER_EDGE_NONE;
    }

    for (i = 0; i + 2 < index_count; i += 3) {
        if (indices[i] >= vertex_count || indices[i + 1] >= vertex_count ||
            indices[i + 2] >= vertex_count)
        {
            continue;
        }

        uint32_t w[3] = {weld[indices[i]], weld[indices[i + 1]], weld[indices[i + 2]]};
        if (w[0] == w[1] || w[1] == w[2] || w[2] == w[0]) {
            continue;
        }

        for (k = 0; k < 3; k ++) {
            uint32_t a = w[(k + 1) % 3];
            uint32_t b = w[(k + 2) % 3];
            edges[count ++] = (box_draws_edge_t){
                .key = a < b ? ((uint64_t)a << 32) | b : ((uint64_t)b << 32) | a,
                .index = i + k
            };
        }
    }

    qsort(edges, count, sizeof(box_draws_edge_t), box_draws_edge_compare);
    for (i = 0; i < count; i = k) {
        uint32_t o = edges[i].index;
        for (k = i + 1; k < count && edges[k].key == edges[i].key; k ++) {
            uint32_t e = edges[k].index;
            result[e] = indices[o];
            if (result[o] == BOX_RENDER_EDGE_NONE) {
                result[o] = indices[e];
            }
        }
    }

    ecs_os_free(edges);
    ecs_os_free(weld);
}

/** Check whether a view with a wireframe draws a batch: a mesh batch of the scene of the view,
 * drawn by every view of the scene or by that view, as the cull pass selects the batches of a
 * view.
 *
 * @param p The packet
 * @param b The batch
 * @return Whether the wire draws of a view draw the batch
 */
static bool box_draws_edges_wired(
    const box_render_packet_t *p,
    const box_render_batch_t *b)
{
    bool result = false;
    int32_t i;
    if (!box_render_is_mesh(b->pipeline) || !b->instance_count) {
        goto done;
    }

    for (i = 0; i < ecs_vec_count(&p->views) && !result; i ++) {
        const box_render_view_t *v = ecs_vec_get_t(&p->views, box_render_view_t, i);
        result = v->debug.wireframe != WireframeOff && v->scene == b->scene &&
            (b->view == -1 || b->view == i);
    }

done:
    return result;
}

/** Send the edge adjacency of a mesh the backend has, unless it has it too.
 *
 * @param p The packet
 * @param d The state
 * @param cache The mesh cache
 * @param handle The mesh handle
 */
static void box_draws_edges_mesh(
    box_render_packet_t *p,
    box_render_draws_t *d,
    box_mesh_cache_t *cache,
    uint32_t handle)
{
    ecs_map_val_t *sent = ecs_map_get(&d->meshes, handle);
    const box_mesh_t *mesh = sent && !(*sent & BOX_DRAWS_MESH_EDGES)
        ? box_mesh_cache_get(cache, handle) : NULL;
    if (!mesh || !mesh->vertex_count || !mesh->index_count) {
        goto done;
    }

    uint64_t index_size = (uint64_t)mesh->index_count * sizeof(uint32_t);
    uint64_t total_size = sizeof(box_render_mesh_edges_t) + index_size * 2;
    if (total_size + (uint64_t)ecs_vec_count(&p->data) + BOX_RENDER_DATA_ALIGN > INT32_MAX) {
        ecs_err("surface render packet capacity exceeded");
        goto done;
    }

    box_render_mesh_edges_t *desc = box_render_packet_resource(p, BOX_RENDER_MESH_EDGES,
        BOX_RENDER_CREATE, handle, (uint32_t)total_size);
    uint32_t *indices = (uint32_t*)(desc + 1);
    desc->index_count = (uint32_t)mesh->index_count;
    ecs_os_memcpy(indices, mesh->indices, (ecs_size_t)index_size);
    box_draws_edges_build(mesh->vertices, (uint32_t)mesh->vertex_count, mesh->indices,
        desc->index_count, indices + desc->index_count);
    *sent |= BOX_DRAWS_MESH_EDGES;
done:
    return;
}

void box_draws_edges_send(
    box_render_packet_t *p,
    box_render_draws_t *d,
    box_mesh_cache_t *cache)
{
    int32_t i;
    for (i = 0; i < ecs_vec_count(&p->views); i ++) {
        if (ecs_vec_get_t(&p->views, box_render_view_t, i)->debug.wireframe != WireframeOff) {
            break;
        }
    }

    if (i == ecs_vec_count(&p->views)) {
        goto done;
    }

    for (i = 0; i < ecs_vec_count(&p->batches); i ++) {
        const box_render_batch_t *b = ecs_vec_get_t(&p->batches, box_render_batch_t, i);
        if (box_draws_edges_wired(p, b)) {
            box_draws_edges_mesh(p, d, cache, b->mesh);
        }
    }

done:
    return;
}
