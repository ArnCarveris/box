/**
 * @file geometry/mesh.c
 * @brief Mesh building operations shared by the generators and the shape registry.
 */

#include "mesh_cache.h"
#include "mesh_gen.h"
#include <math.h>

int32_t box_mesh_vertex(
    box_mesh_t *mesh,
    const vec3 position,
    const vec3 normal,
    float u,
    float v)
{
    if (mesh->vertex_count == mesh->vertex_capacity) {
        mesh->vertex_capacity = mesh->vertex_capacity ? mesh->vertex_capacity * 2 : 64;
        mesh->vertices = ecs_os_realloc_n(
            mesh->vertices, box_vertex_t, mesh->vertex_capacity);
        if (mesh->data) {
            mesh->data = ecs_os_realloc_n(mesh->data, vec4, mesh->vertex_capacity * 2);
        }

        if (mesh->data_upper) {
            mesh->data_upper = ecs_os_realloc_n(
                mesh->data_upper, vec4, mesh->vertex_capacity * 2);
        }
    }

    if (mesh->data) {
        glm_vec4_zero(mesh->data[mesh->vertex_count * 2]);
        glm_vec4_zero(mesh->data[mesh->vertex_count * 2 + 1]);
    }

    if (mesh->data_upper) {
        glm_vec4_zero(mesh->data_upper[mesh->vertex_count * 2]);
        glm_vec4_zero(mesh->data_upper[mesh->vertex_count * 2 + 1]);
    }

    box_vertex_t *vert = &mesh->vertices[mesh->vertex_count];
    glm_vec3_copy((float*)position, vert->position);
    glm_vec3_copy((float*)normal, vert->normal);
    vert->uv[0] = u;
    vert->uv[1] = v;

    return mesh->vertex_count ++;
}

void box_mesh_vertex_data(
    box_mesh_t *mesh,
    int32_t index,
    const vec4 data0,
    const vec4 data1)
{
    ecs_assert(index >= 0 && index < mesh->vertex_count, ECS_INVALID_PARAMETER, NULL);
    if (!mesh->data) {
        int32_t capacity = mesh->vertex_capacity ? mesh->vertex_capacity : 1;
        mesh->data = ecs_os_calloc_n(vec4, capacity * 2);
    }

    glm_vec4_copy(ECS_CONST_CAST(float*, data0), mesh->data[index * 2]);
    glm_vec4_copy(ECS_CONST_CAST(float*, data1), mesh->data[index * 2 + 1]);
}

void box_mesh_vertex_data_upper(
    box_mesh_t *mesh,
    int32_t index,
    const vec4 data2,
    const vec4 data3)
{
    ecs_assert(index >= 0 && index < mesh->vertex_count, ECS_INVALID_PARAMETER, NULL);
    int32_t capacity = mesh->vertex_capacity ? mesh->vertex_capacity : 1;
    if (!mesh->data) {
        mesh->data = ecs_os_calloc_n(vec4, capacity * 2);
    }

    if (!mesh->data_upper) {
        mesh->data_upper = ecs_os_calloc_n(vec4, capacity * 2);
    }

    glm_vec4_copy(ECS_CONST_CAST(float*, data2), mesh->data_upper[index * 2]);
    glm_vec4_copy(ECS_CONST_CAST(float*, data3), mesh->data_upper[index * 2 + 1]);
}

/** Append one index to a mesh.
 *
 * @param mesh The mesh
 * @param index The index
 */
static void box_mesh_index(
    box_mesh_t *mesh,
    int32_t index)
{
    if (mesh->index_count == mesh->index_capacity) {
        mesh->index_capacity = mesh->index_capacity ? mesh->index_capacity * 2 : 192;
        mesh->indices = ecs_os_realloc_n(mesh->indices, uint32_t, mesh->index_capacity);
    }

    mesh->indices[mesh->index_count ++] = (uint32_t)index;
}

void box_mesh_face_normal(
    const box_mesh_t *mesh,
    int32_t a,
    int32_t b,
    int32_t c,
    vec3 out)
{
    vec3 ab, ac;
    glm_vec3_sub(mesh->vertices[b].position, mesh->vertices[a].position, ab);
    glm_vec3_sub(mesh->vertices[c].position, mesh->vertices[a].position, ac);
    glm_vec3_cross(ab, ac, out);
}

void box_mesh_triangle(
    box_mesh_t *mesh,
    int32_t a,
    int32_t b,
    int32_t c)
{
    vec3 face, sum;
    box_mesh_face_normal(mesh, a, b, c, face);
    glm_vec3_add(mesh->vertices[a].normal, mesh->vertices[b].normal, sum);
    glm_vec3_add(mesh->vertices[c].normal, sum, sum);

    box_mesh_index(mesh, a);
    if (glm_vec3_dot(face, sum) < 0.0f) {
        box_mesh_index(mesh, c);
        box_mesh_index(mesh, b);
    } else {
        box_mesh_index(mesh, b);
        box_mesh_index(mesh, c);
    }
}

float box_shape_quantize(
    float value)
{
    return roundf(value * 4096.0f) / 4096.0f;
}

void box_mesh_fini(
    box_mesh_t *mesh)
{
    ecs_os_free(mesh->vertices);
    ecs_os_free(mesh->indices);
    ecs_os_free(mesh->colors);
    ecs_os_free(mesh->data);
    ecs_os_free(mesh->data_upper);
    ecs_os_free(mesh->surface_assets);
    ecs_os_memset_t(mesh, 0, box_mesh_t);
}

void box_mesh_bounds(
    box_mesh_t *mesh)
{
    glm_vec3_zero(mesh->min);
    glm_vec3_zero(mesh->max);
    if (mesh->vertex_count) {
        glm_vec3_copy(mesh->vertices[0].position, mesh->min);
        glm_vec3_copy(mesh->vertices[0].position, mesh->max);
    }

    for (int32_t i = 1; i < mesh->vertex_count; i ++) {
        glm_vec3_minv(mesh->min, mesh->vertices[i].position, mesh->min);
        glm_vec3_maxv(mesh->max, mesh->vertices[i].position, mesh->max);
    }
}

uint32_t box_mesh_check(
    const box_mesh_t *mesh)
{
    uint32_t result = 0;
    uint32_t count = (uint32_t)mesh->vertex_count;
    for (int32_t i = 0; i + 2 < mesh->index_count; i += 3) {
        uint32_t a = mesh->indices[i], b = mesh->indices[i + 1], c = mesh->indices[i + 2];
        if (a >= count || b >= count || c >= count) {
            result |= BoxMeshIndexOutOfRange;
            continue;
        }

        vec3 ab, ac, normal;
        glm_vec3_sub(mesh->vertices[b].position, mesh->vertices[a].position, ab);
        glm_vec3_sub(mesh->vertices[c].position, mesh->vertices[a].position, ac);
        glm_vec3_cross(ab, ac, normal);
        for (int32_t j = 0; j < 3; j ++) {
            if (!isfinite(normal[j])) {
                result |= BoxMeshNotFinite;
            } else if (fabsf(normal[j]) > 1e-10f) {
                result |= (uint32_t)BoxMeshNormalX << j;
            }
        }
    }

    return result;
}

void box_mesh_facet(
    box_mesh_t *mesh)
{
    box_mesh_t flat = {0};
    int32_t count = mesh->index_count - mesh->index_count % 3;
    if (mesh->colors) {
        flat.colors = ecs_os_malloc_n(rgba, count ? count : 1);
    }

    if (mesh->data) {
        flat.vertex_capacity = count ? count : 1;
        flat.vertices = ecs_os_malloc_n(box_vertex_t, flat.vertex_capacity);
        flat.data = ecs_os_malloc_n(vec4, flat.vertex_capacity * 2);
        if (mesh->data_upper) {
            flat.data_upper = ecs_os_malloc_n(vec4, flat.vertex_capacity * 2);
        }
    }

    for (int32_t t = 0; t < count; t += 3) {
        int32_t idx[3] = {
            (int32_t)mesh->indices[t],
            (int32_t)mesh->indices[t + 1],
            (int32_t)mesh->indices[t + 2]
        };
        vec3 normal;
        box_mesh_face_normal(mesh, idx[0], idx[1], idx[2], normal);
        if (glm_vec3_norm2(normal) < 1e-20f) {
            glm_vec3_add(mesh->vertices[idx[0]].normal, mesh->vertices[idx[1]].normal, normal);
            glm_vec3_add(mesh->vertices[idx[2]].normal, normal, normal);
        }

        if (glm_vec3_norm2(normal) < 1e-20f) {
            glm_vec3_copy((vec3){0.0f, 1.0f, 0.0f}, normal);
        }

        glm_vec3_normalize(normal);
        for (int32_t k = 0; k < 3; k ++) {
            const box_vertex_t *src = &mesh->vertices[idx[k]];
            int32_t v = box_mesh_vertex(&flat, src->position, normal, src->uv[0], src->uv[1]);
            if (flat.colors) {
                flat.colors[v] = mesh->colors[idx[k]];
            }

            if (flat.data) {
                box_mesh_vertex_data(&flat, v, mesh->data[idx[k] * 2],
                    mesh->data[idx[k] * 2 + 1]);
            }

            if (flat.data_upper) {
                box_mesh_vertex_data_upper(&flat, v, mesh->data_upper[idx[k] * 2],
                    mesh->data_upper[idx[k] * 2 + 1]);
            }

            box_mesh_index(&flat, v);
        }
    }

    box_mesh_fini(mesh);
    *mesh = flat;
}

/** Whether a profile point is a tip: on the axis with a normal that leans away from it.
 *
 * @param p The profile point
 * @return Whether the point is a tip
 */
static bool box_lathe_tip(
    const box_lathe_point_t *p)
{
    return p->r == 0.0f && p->nr != 0.0f;
}

/** Point of a profile segment, interpolated between its ends.
 *
 * @param a Start of the segment
 * @param b End of the segment
 * @param t Fraction from a to b
 * @return The point
 */
static box_lathe_point_t box_lathe_lerp(
    const box_lathe_point_t *a,
    const box_lathe_point_t *b,
    float t)
{
    return (box_lathe_point_t){
        a->r + (b->r - a->r) * t,
        a->y + (b->y - a->y) * t,
        a->nr + (b->nr - a->nr) * t,
        a->ny + (b->ny - a->ny) * t,
        a->v + (b->v - a->v) * t
    };
}

/** Add the rings toward the tips of a profile, see box_mesh_lathe.
 *
 * @param points The profile
 * @param count Number of profile points, set to the number of points of the result
 * @param slices Steps around the axis
 * @return The profile with rings, which the caller frees, or NULL when it has no tips
 */
static box_lathe_point_t* box_lathe_tip_rings(
    const box_lathe_point_t *points,
    int32_t *count,
    int32_t slices)
{
    int32_t rings = 0, tips = 0, n = *count;
    while ((1 << rings) < slices) {
        rings ++;
    }

    for (int32_t i = 0; i < n - 1; i ++) {
        tips += (box_lathe_tip(&points[i]) && points[i + 1].r != 0.0f) ||
            (box_lathe_tip(&points[i + 1]) && points[i].r != 0.0f);
    }

    box_lathe_point_t *result = NULL;
    int32_t out = 0;
    if (!tips || !rings) {
        goto done;
    }

    result = ecs_os_malloc_n(box_lathe_point_t, n + tips * rings);
    for (int32_t i = 0; i < n - 1; i ++) {
        const box_lathe_point_t *a = &points[i], *b = &points[i + 1];
        result[out ++] = *a;
        if (box_lathe_tip(b) && a->r != 0.0f) {
            for (int32_t k = 1; k <= rings; k ++) {
                result[out ++] = box_lathe_lerp(a, b, 1.0f - ldexpf(1.0f, -k));
            }
        } else if (box_lathe_tip(a) && b->r != 0.0f) {
            for (int32_t k = rings; k >= 1; k --) {
                result[out ++] = box_lathe_lerp(a, b, ldexpf(1.0f, -k));
            }
        }
    }

    result[out ++] = points[n - 1];
    *count = out;
done:
    return result;
}

void box_mesh_lathe(
    box_mesh_t *mesh,
    const box_lathe_point_t *profile,
    int32_t count,
    int32_t slices,
    float arc,
    bool planar)
{
    box_lathe_point_t *rings = box_lathe_tip_rings(profile, &count, slices);
    const box_lathe_point_t *points = rings ? rings : profile;
    int32_t base = mesh->vertex_count;
    int32_t stride = slices + 1;
    for (int32_t i = 0; i < count; i ++) {
        const box_lathe_point_t *p = &points[i];
        for (int32_t s = 0; s <= slices; s ++) {
            float step = (p->r == 0.0f && s < slices) ? (float)s + 0.5f : (float)s;
            float angle = arc * step / (float)slices;
            float ca = cosf(angle), sa = sinf(angle);
            vec3 pos = { p->r * ca, p->y, p->r * sa };
            vec3 normal = { p->nr * ca, p->ny, p->nr * sa };
            glm_vec3_normalize(normal);
            if (planar) {
                box_mesh_vertex(mesh, pos, normal, 0.5f + 0.5f * pos[0], 0.5f + 0.5f * pos[2]);
            } else {
                box_mesh_vertex(mesh, pos, normal, step / (float)slices, p->v);
            }
        }
    }

    for (int32_t i = 0; i < count - 1; i ++) {
        bool pole_a = points[i].r == 0.0f;
        bool pole_b = points[i + 1].r == 0.0f;
        for (int32_t s = 0; s < slices; s ++) {
            int32_t a = base + i * stride + s;
            int32_t b = a + 1;
            int32_t c = a + stride;
            int32_t d = c + 1;
            if (!pole_a && !pole_b) {
                box_mesh_triangle(mesh, a, b, d);
                box_mesh_triangle(mesh, a, d, c);
            } else if (!pole_b) {
                box_mesh_triangle(mesh, a, d, c);
            } else if (!pole_a) {
                box_mesh_triangle(mesh, a, b, c);
            }
        }
    }

    ecs_os_free(rings);
}

void box_mesh_lathe_facets(
    box_mesh_t *mesh,
    const box_lathe_point_t *points,
    int32_t count,
    int32_t slices,
    float arc)
{
    float h = 0.5f * arc / (float)slices;
    float ch = cosf(h);
    for (int32_t s = 0; s < slices; s ++) {
        float a0 = arc * (float)s / (float)slices;
        float a1 = arc * (float)(s + 1) / (float)slices;
        float mid = arc * ((float)s + 0.5f) / (float)slices;
        float c0 = cosf(a0), s0 = sinf(a0), c1 = cosf(a1), s1 = sinf(a1);
        float cm = cosf(mid), sm = sinf(mid);
        int32_t base = mesh->vertex_count;
        for (int32_t i = 0; i < count; i ++) {
            const box_lathe_point_t *p = &points[i];
            vec3 normal = { p->nr * cm, p->ny * ch, p->nr * sm };
            glm_vec3_normalize(normal);
            if (p->r == 0.0f) {
                vec3 pos = { 0.0f, p->y, 0.0f };
                box_mesh_vertex(mesh, pos, normal, ((float)s + 0.5f) / (float)slices, p->v);
                box_mesh_vertex(mesh, pos, normal, ((float)s + 0.5f) / (float)slices, p->v);
            } else {
                vec3 pos0 = { p->r * c0, p->y, p->r * s0 };
                vec3 pos1 = { p->r * c1, p->y, p->r * s1 };
                box_mesh_vertex(mesh, pos0, normal, (float)s / (float)slices, p->v);
                box_mesh_vertex(mesh, pos1, normal, (float)(s + 1) / (float)slices, p->v);
            }
        }

        for (int32_t i = 0; i < count - 1; i ++) {
            bool pole_a = points[i].r == 0.0f;
            bool pole_b = points[i + 1].r == 0.0f;
            int32_t a = base + i * 2;
            int32_t b = a + 1;
            int32_t c = a + 2;
            int32_t d = c + 1;
            if (!pole_a && !pole_b) {
                box_mesh_triangle(mesh, a, b, d);
                box_mesh_triangle(mesh, a, d, c);
            } else if (!pole_b) {
                box_mesh_triangle(mesh, a, d, c);
            } else if (!pole_a) {
                box_mesh_triangle(mesh, a, b, c);
            }
        }
    }
}
