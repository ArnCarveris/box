/**
 * @file animation/skin_reduce.c
 * @brief Reduces the fused surface of a Skin with edge collapses ordered by the quadric error of
 * the planes around them, and repeats its texture across the seams where its u wraps.
 */

#include "skin_reduce.h"
#include "../geometry/mesh_gen.h"
#include <float.h>

/** Least share of the bone weights two vertices of a collapse have in common */
#define BOX_SKIN_REDUCE_OVERLAP (0.8f)

/** Get the share of the bone weights of two vertices they have in common.
 *
 * @param r The surface
 * @param a A vertex
 * @param b The other vertex
 * @return From 0 for no bone in common to 1 for the same weights
 */
static float box_skin_reduce_overlap(
    const void *r,
    int32_t a,
    int32_t b)
{
    const vec4 *data = r;
    const float *ba = data[a * BOX_SKIN_DATA], *wa = data[a * BOX_SKIN_DATA + 1];
    const float *bb = data[b * BOX_SKIN_DATA], *wb = data[b * BOX_SKIN_DATA + 1];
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

void box_skin_reduce(
    ecs_vec_t *vertices,
    ecs_vec_t *data,
    ecs_vec_t *indices,
    int32_t first,
    int32_t start,
    float error,
    float longest)
{
    int32_t count = ecs_vec_count(vertices) - first;
    int32_t total = ecs_vec_count(indices) - start;
    if (count < 4 || total < 12 || !(error > 0.0f)) {
        goto done;
    }

    box_vertex_t *v = ecs_vec_get_t(vertices, box_vertex_t, first);
    uint32_t *tris = ecs_vec_get_t(indices, uint32_t, start);
    for (int32_t i = 0; i < total; i ++) {
        tris[i] -= (uint32_t)first;
    }

    int32_t written = box_mesh_reduce(&(box_mesh_reduce_params_t){
        .vertices = v, .vertex_count = count, .indices = tris, .index_count = total,
        .error = error, .longest = longest,
        .ctx = ecs_vec_get_t(data, vec4, first * BOX_SKIN_DATA),
        .overlap = box_skin_reduce_overlap, .min_overlap = BOX_SKIN_REDUCE_OVERLAP
    });

    int32_t *map = ecs_os_malloc_n(int32_t, count);
    int32_t i, used = 0;
    for (i = 0; i < count; i ++) {
        map[i] = -1;
    }

    for (i = 0; i < written; i ++) {
        map[tris[i]] = 0;
    }

    for (i = 0; i < count; i ++) {
        if (map[i] < 0) {
            continue;
        }

        map[i] = used;
        v[used] = v[i];
        ecs_os_memmove_n(ecs_vec_get_t(data, vec4, (first + used) * BOX_SKIN_DATA),
            ecs_vec_get_t(data, vec4, (first + i) * BOX_SKIN_DATA), vec4, BOX_SKIN_DATA);
        used ++;
    }

    for (i = 0; i < written; i ++) {
        tris[i] = (uint32_t)(first + map[tris[i]]);
    }

    ecs_vec_set_count_t(NULL, vertices, box_vertex_t, first + used);
    ecs_vec_set_count_t(NULL, data, vec4, (first + used) * BOX_SKIN_DATA);
    ecs_vec_set_count_t(NULL, indices, uint32_t, start + written);
    ecs_os_free(map);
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
