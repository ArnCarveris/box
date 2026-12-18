/**
 * @file Roof.c
 * @brief Roof shape: the straight skeleton of convex footprints, gables, half hips, sheds,
 * overhang, thickness, sag, UVs in the units of the footprint and the script functions.
 */

#include <box.h>
#include <bake_test.h>
#include <math.h>
#include <stdio.h>
#include "mesh_cache.h"

void Roof_defaults(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    ecs_entity_t e = ecs_new(world);
    ecs_add(world, e, Roof);
    const Roof *roof = ecs_get(world, e, Roof);
    test_assert(roof != NULL);
    test_int(roof->form, RoofHip);
    test_flt(roof->pitch, 0.7853982f);
    test_flt(roof->overhang, 0.4f);
    test_flt(roof->thickness, 0.15f);
    test_flt(roof->sag, 0.0f);
    test_flt(roof->half_hip, 0.4f);
    test_int(ecs_vec_count(&roof->footprint), 0);
    ecs_fini(world);
}

void Roof_hip_planes(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    box_mesh_cache_t *cache = box_mesh_cache_of(world);
    PlanPoint shapes[6][6] = {
        { {-3, 5}, {3, 5}, {3, -5}, {-3, -5} },
        { {-2.5f, 3}, {2.5f, 2.4f}, {4.2f, -8}, {-3.6f, -7} },
        { {-4, 3}, {4.5f, 3.5f}, {1.6f, -6}, {-1, -6} },
        { {-3, -2}, {3, -2}, {0, 2} },
        { {-3, 5}, {1.5f, 5}, {3, 3.5f}, {3, -5}, {-3, -5} },
        { {-3, 3.5f}, {-1.5f, 5}, {1.5f, 5}, {3, 3.5f}, {3, -3.5f}, {-3, -3.5f} }
    };
    int32_t counts[6] = { 4, 4, 4, 3, 5, 6 };
    float ridge[6] = { 3.0f, -1.0f, -1.0f, 1.5f, 3.0f, 3.0f };
    for (int32_t s = 0; s < 6; s ++) {
        Roof value = { .footprint = BOX_VEC_VIEW(PlanPoint, {0}), .form = RoofHip,
            .pitch = 0.7853982f };
        value.footprint.array = shapes[s];
        value.footprint.count = value.footprint.size = counts[s];
        ecs_entity_t e = ecs_new(world);
        ecs_set_ptr(world, e, Roof, &value);
        const Roof *roof = ecs_get(world, e, Roof);
        const box_mesh_t *mesh = box_mesh_cache_get(cache, ecs_get(world, e, ShapeMesh)->mesh);
        test_assert(mesh != NULL);
        test_assert(mesh->index_count > 0);
        float top = -INFINITY;
        for (int32_t v = 0; v < mesh->vertex_count; v ++) {
            const float *p = mesh->vertices[v].position;
            top = fmaxf(top, p[1]);
            test_assert(fabsf(p[1] - box_roof_height(roof, p[0], p[2])) < 1e-3f);
        }

        if (ridge[s] > 0.0f) {
            test_assert(fabsf(top - ridge[s]) < 1e-3f);
        }

        for (int32_t t = 0; t < mesh->index_count; t += 3) {
            const float *a = mesh->vertices[mesh->indices[t]].position;
            const float *b = mesh->vertices[mesh->indices[t + 1]].position;
            const float *c = mesh->vertices[mesh->indices[t + 2]].position;
            vec3 ab, ac, normal;
            glm_vec3_sub((float*)b, (float*)a, ab);
            glm_vec3_sub((float*)c, (float*)a, ac);
            glm_vec3_cross(ab, ac, normal);
            glm_vec3_normalize(normal);
            test_assert(fabsf(normal[1] - 0.7071068f) < 1e-4f);
            int32_t planes = 0;
            for (int32_t i = 0; i < counts[s]; i ++) {
                const PlanPoint *p0 = &shapes[s][i], *p1 = &shapes[s][(i + 1) % counts[s]];
                float dx = p1->x - p0->x, dz = p1->z - p0->z, len = sqrtf(dx * dx + dz * dz);
                bool on = true;
                for (int32_t k = 0; k < 3; k ++) {
                    const float *p = mesh->vertices[mesh->indices[t + k]].position;
                    float d = fabsf(((p[0] - p0->x) * dz - (p[2] - p0->z) * dx) / len);
                    on = on && fabsf(p[1] - d) < 1e-3f;
                }

                planes += on;
            }

            test_assert(planes >= 1);
        }
    }

    ecs_fini(world);
}

void Roof_hip_collapse(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Roof, {
        .footprint = BOX_VEC_VIEW(PlanPoint, {-4, -2}, {4, -2}, {1, 2}, {-1, 2}),
        .form = RoofHip, .pitch = 0.7853982f });
    const box_mesh_t *mesh = box_mesh_cache_get(box_mesh_cache_of(world),
        ecs_get(world, e, ShapeMesh)->mesh);
    test_assert(mesh != NULL);
    float top = -INFINITY;
    for (int32_t v = 0; v < mesh->vertex_count; v ++) {
        top = fmaxf(top, mesh->vertices[v].position[1]);
    }

    test_assert(fabsf(top - 2.0f) < 1e-3f);
    int32_t apex = 0;
    for (int32_t v = 0; v < mesh->vertex_count; v ++) {
        const float *p = mesh->vertices[v].position;
        if (p[1] > top - 0.01f) {
            test_assert(fabsf(p[0]) < 1e-3f && fabsf(p[2]) < 1e-3f);
            apex ++;
        }
    }

    test_assert(apex >= 4);
    vec3 normals[16];
    int32_t normal_count = 0;
    for (int32_t v = 0; v < mesh->vertex_count; v ++) {
        bool found = false;
        for (int32_t n = 0; n < normal_count && !found; n ++) {
            found = glm_vec3_distance(normals[n], mesh->vertices[v].normal) < 1e-4f;
        }

        if (!found && normal_count < 16) {
            glm_vec3_copy(mesh->vertices[v].normal, normals[normal_count ++]);
        }
    }

    test_int(normal_count, 4);
    ecs_fini(world);
}

void Roof_gable_rectangle(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Roof, {
        .footprint = BOX_VEC_VIEW(PlanPoint, {-3, 5}, {3, 5}, {3, -5}, {-3, -5}),
        .form = RoofGable, .ridge_edge = 1, .pitch = 0.7853982f });
    const Roof *roof = ecs_get(world, e, Roof);
    RoofEdge edge;
    test_assert(box_roof_edge(roof, 0, &edge));
    test_bool(edge.gable, true);
    test_flt(edge.length, 6.0f);
    test_flt(edge.start, 0.0f);
    test_flt(edge.end, 0.0f);
    test_flt(edge.peak, 3.0f);
    test_flt(edge.peak_from, 3.0f);
    test_flt(edge.peak_to, 3.0f);
    test_assert(box_roof_edge(roof, 2, &edge));
    test_bool(edge.gable, true);
    test_flt(edge.peak, 3.0f);
    test_assert(box_roof_edge(roof, 1, &edge));
    test_bool(edge.gable, false);
    test_flt(edge.peak, 0.0f);
    test_assert(!box_roof_edge(roof, 4, &edge));
    test_flt(box_roof_height(roof, 0, 0), 3.0f);
    test_flt(box_roof_height(roof, 0, 4.9f), 3.0f);
    test_flt(box_roof_height(roof, 2, -4.9f), 1.0f);

    const box_mesh_t *mesh = box_mesh_cache_get(box_mesh_cache_of(world),
        ecs_get(world, e, ShapeMesh)->mesh);
    test_assert(mesh != NULL);
    for (int32_t v = 0; v < mesh->vertex_count; v ++) {
        const box_vertex_t *vertex = &mesh->vertices[v];
        if (vertex->normal[1] > 0.1f) {
            test_assert(fabsf(vertex->normal[2]) < 1e-5f);
            test_assert(fabsf(fabsf(vertex->normal[0]) - 0.7071068f) < 1e-4f);
        }
    }

    ecs_fini(world);
}

void Roof_gable_trapezoid(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Roof, {
        .footprint = BOX_VEC_VIEW(PlanPoint, {-3, 5}, {3, 5}, {2, -5}, {-2, -5}),
        .form = RoofGable, .ridge_edge = 1, .pitch = 0.7853982f, .overhang = 0.3f });
    const Roof *roof = ecs_get(world, e, Roof);
    RoofEdge front, back;
    test_assert(box_roof_edge(roof, 0, &front));
    test_assert(box_roof_edge(roof, 2, &back));
    test_bool(front.gable, true);
    test_bool(back.gable, true);
    test_flt(front.peak, 30.0f / sqrtf(101.0f));
    test_flt(back.peak, 20.0f / sqrtf(101.0f));
    test_flt(front.peak_from, 3.0f);
    test_flt(back.peak_from, 2.0f);
    test_assert(ecs_get(world, e, ShapeMesh)->mesh != 0);
    ecs_fini(world);
}

void Roof_half_hip(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Roof, {
        .footprint = BOX_VEC_VIEW(PlanPoint, {-3, 5}, {3, 5}, {3, -5}, {-3, -5}),
        .form = RoofHalfHip, .ridge_edge = 1, .pitch = 0.7853982f, .half_hip = 0.4f });
    const Roof *roof = ecs_get(world, e, Roof);
    RoofEdge edge;
    test_assert(box_roof_edge(roof, 0, &edge));
    test_bool(edge.gable, true);
    test_flt(edge.peak, 1.8f);
    test_flt(edge.peak_from, 1.8f);
    test_flt(edge.peak_to, 4.2f);
    test_flt(box_roof_height(roof, 0, 5), 1.8f);
    test_flt(box_roof_height(roof, 0, 4), 2.8f);
    test_flt(box_roof_height(roof, 0, 0), 3.0f);
    const box_mesh_t *mesh = box_mesh_cache_get(box_mesh_cache_of(world),
        ecs_get(world, e, ShapeMesh)->mesh);
    int32_t hips = 0;
    for (int32_t v = 0; v < mesh->vertex_count; v ++) {
        const box_vertex_t *vertex = &mesh->vertices[v];
        if (vertex->normal[1] > 0.1f && fabsf(vertex->normal[0]) < 1e-5f) {
            test_assert(fabsf(fabsf(vertex->normal[2]) - 0.7071068f) < 1e-4f);
            hips ++;
        }
    }

    test_assert(hips > 0);
    ecs_fini(world);
}

void Roof_shed(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Roof, {
        .footprint = BOX_VEC_VIEW(PlanPoint, {-3, 5}, {3, 5}, {3, -5}, {-3, -5}),
        .form = RoofShed, .ridge_edge = 0, .pitch = 0.3f });
    const Roof *roof = ecs_get(world, e, Roof);
    float high = 10.0f * tanf(0.3f);
    RoofEdge edge;
    test_assert(box_roof_edge(roof, 0, &edge));
    test_bool(edge.gable, false);
    test_assert(box_roof_edge(roof, 1, &edge));
    test_bool(edge.gable, true);
    test_flt(edge.start, 0.0f);
    test_flt(edge.end, high);
    test_flt(edge.peak, high);
    test_flt(edge.peak_from, 10.0f);
    test_assert(box_roof_edge(roof, 2, &edge));
    test_bool(edge.gable, true);
    test_flt(edge.start, high);
    test_flt(edge.end, high);
    test_flt(edge.peak_from, 0.0f);
    test_flt(edge.peak_to, 6.0f);
    test_assert(box_roof_edge(roof, 3, &edge));
    test_flt(edge.start, high);
    test_flt(edge.end, 0.0f);
    test_flt(box_roof_height(roof, 1, 0), 5.0f * tanf(0.3f));
    ecs_fini(world);
}

void Roof_overhang(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Roof, {
        .footprint = BOX_VEC_VIEW(PlanPoint, {-3, 5}, {3, 5}, {3, -5}, {-3, -5}),
        .form = RoofHip, .pitch = 0.7853982f, .overhang = 0.5f });
    const box_mesh_t *mesh = box_mesh_cache_get(box_mesh_cache_of(world),
        ecs_get(world, e, ShapeMesh)->mesh);
    vec3 lo = { INFINITY, INFINITY, INFINITY }, hi = { -INFINITY, -INFINITY, -INFINITY };
    for (int32_t v = 0; v < mesh->vertex_count; v ++) {
        glm_vec3_minv(lo, mesh->vertices[v].position, lo);
        glm_vec3_maxv(hi, mesh->vertices[v].position, hi);
    }

    test_assert(fabsf(lo[0] - (-3.5f)) < 1e-3f);
    test_assert(fabsf(hi[0] - (3.5f)) < 1e-3f);
    test_assert(fabsf(lo[2] - (-5.5f)) < 1e-3f);
    test_assert(fabsf(hi[2] - (5.5f)) < 1e-3f);
    test_assert(fabsf(lo[1] - (-0.5f)) < 1e-3f);
    test_assert(fabsf(hi[1] - (3.0f)) < 1e-3f);
    ecs_fini(world);
}

void Roof_thickness(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Roof, {
        .footprint = BOX_VEC_VIEW(PlanPoint, {-3, 5}, {3, 5}, {3, -5}, {-3, -5}),
        .form = RoofGable, .ridge_edge = 1, .pitch = 0.7853982f, .thickness = 0.2f });
    const box_mesh_t *mesh = box_mesh_cache_get(box_mesh_cache_of(world),
        ecs_get(world, e, ShapeMesh)->mesh);
    float lo = INFINITY, hi = -INFINITY;
    int32_t up = 0, down = 0, side = 0;
    for (int32_t v = 0; v < mesh->vertex_count; v ++) {
        const box_vertex_t *vertex = &mesh->vertices[v];
        lo = fminf(lo, vertex->position[1]);
        hi = fmaxf(hi, vertex->position[1]);
        up += vertex->normal[1] > 0.1f;
        down += vertex->normal[1] < -0.1f;
        side += vertex->normal[1] == 0.0f;
    }

    test_assert(fabsf(lo) < 1e-3f);
    test_assert(fabsf(hi - 3.0f - 0.2f / cosf(0.7853982f)) < 1e-3f);
    test_assert(up > 0);
    test_int(up, down);
    test_assert(side > 0);
    ecs_fini(world);
}

void Roof_sag(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    ecs_entity_t flat = ecs_new(world), sag = ecs_new(world);
    ecs_set(world, flat, Roof, {
        .footprint = BOX_VEC_VIEW(PlanPoint, {-3, 5}, {3, 5}, {3, -5}, {-3, -5}),
        .form = RoofGable, .ridge_edge = 1, .pitch = 0.7853982f });
    ecs_set(world, sag, Roof, {
        .footprint = BOX_VEC_VIEW(PlanPoint, {-3, 5}, {3, 5}, {3, -5}, {-3, -5}),
        .form = RoofGable, .ridge_edge = 1, .pitch = 0.7853982f, .sag = 0.2f });
    const Roof *roof = ecs_get(world, sag, Roof);
    test_flt(box_roof_height(roof, 0, 0), 2.8f);
    test_flt(box_roof_height(roof, 0, 5), 3.0f);
    test_flt(box_roof_height(roof, 3, 0), -0.2f);
    RoofEdge edge;
    test_assert(box_roof_edge(roof, 0, &edge));
    test_flt(edge.peak, 3.0f);

    box_mesh_cache_t *cache = box_mesh_cache_of(world);
    const box_mesh_t *a = box_mesh_cache_get(cache, ecs_get(world, flat, ShapeMesh)->mesh);
    const box_mesh_t *b = box_mesh_cache_get(cache, ecs_get(world, sag, ShapeMesh)->mesh);
    test_assert(b->index_count > a->index_count);
    float lo = INFINITY;
    for (int32_t v = 0; v < b->vertex_count; v ++) {
        const float *p = b->vertices[v].position;
        lo = fminf(lo, p[1]);
        test_assert(fabsf(p[1] - box_roof_height(roof, p[0], p[2])) < 1e-4f);
    }

    test_assert(fabsf(lo + 0.2f) < 1e-3f);
    ecs_fini(world);
}

void Roof_uv_metres(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Roof, {
        .footprint = BOX_VEC_VIEW(PlanPoint, {-2.5f, 3}, {2.5f, 2.4f}, {4.2f, -8}, {-3.6f, -7}),
        .form = RoofHip, .pitch = 0.9f, .overhang = 0.4f, .thickness = 0.2f });
    const box_mesh_t *mesh = box_mesh_cache_get(box_mesh_cache_of(world),
        ecs_get(world, e, ShapeMesh)->mesh);
    test_assert(mesh != NULL);
    for (int32_t t = 0; t < mesh->index_count; t += 3) {
        const box_vertex_t *v[3];
        for (int32_t k = 0; k < 3; k ++) {
            v[k] = &mesh->vertices[mesh->indices[t + k]];
        }

        for (int32_t k = 0; k < 3; k ++) {
            const box_vertex_t *a = v[k], *b = v[(k + 1) % 3];
            float d = glm_vec3_distance((float*)a->position, (float*)b->position);
            float du = b->uv[0] - a->uv[0], dv = b->uv[1] - a->uv[1];
            test_assert(fabsf(sqrtf(du * du + dv * dv) - d) < 1e-3f);
            if (fabsf(b->position[1] - a->position[1]) > 1e-3f) {
                test_assert((b->position[1] - a->position[1]) * (b->uv[1] - a->uv[1]) < 0.0f);
            }
        }

        vec3 ab, ac, du;
        glm_vec3_sub((float*)v[1]->position, (float*)v[0]->position, ab);
        glm_vec3_sub((float*)v[2]->position, (float*)v[0]->position, ac);
        float u1 = v[1]->uv[0] - v[0]->uv[0], u2 = v[2]->uv[0] - v[0]->uv[0];
        float w1 = v[1]->uv[1] - v[0]->uv[1], w2 = v[2]->uv[1] - v[0]->uv[1];
        float det = u1 * w2 - u2 * w1;
        glm_vec3_scale(ab, w2 / det, du);
        glm_vec3_muladds(ac, -w1 / det, du);
        test_assert(fabsf(du[1]) < 1e-3f);
        test_assert(det < 0.0f);
    }

    ecs_fini(world);
}

void Roof_winding(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    Roof cw = { .footprint = BOX_VEC_VIEW(PlanPoint, {-3, 5}, {3, 5}, {2, -5}, {-2, -5}),
        .form = RoofGable, .ridge_edge = 1, .pitch = 0.7853982f };
    Roof ccw = { .footprint = BOX_VEC_VIEW(PlanPoint, {-2, -5}, {2, -5}, {3, 5}, {-3, 5}),
        .form = RoofGable, .ridge_edge = 1, .pitch = 0.7853982f };
    RoofEdge a, b;
    test_assert(box_roof_edge(&cw, 0, &a));
    test_assert(box_roof_edge(&ccw, 2, &b));
    test_bool(a.gable, true);
    test_bool(b.gable, true);
    test_flt(a.peak, b.peak);
    test_assert(box_roof_edge(&cw, 1, &a));
    test_assert(box_roof_edge(&ccw, 1, &b));
    test_bool(a.gable, false);
    test_bool(b.gable, false);
    test_flt(box_roof_height(&cw, 0.5f, 1), box_roof_height(&ccw, 0.5f, 1));
    ecs_fini(world);
}

void Roof_invalid(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    Roof two = { .footprint = BOX_VEC_VIEW(PlanPoint, {0, 0}, {1, 0}), .pitch = 0.5f };
    Roof seven = { .footprint = BOX_VEC_VIEW(PlanPoint, {0, 0}, {1, 0}, {2, 1}, {2, 2},
        {1, 3}, {0, 3}, {-1, 1}), .pitch = 0.5f };
    Roof concave = { .footprint = BOX_VEC_VIEW(PlanPoint, {0, 0}, {4, 0}, {1, 1}, {0, 4}),
        .pitch = 0.5f };
    RoofEdge edge;
    test_assert(box_roof_footprint_error(&two) != NULL);
    test_assert(box_roof_footprint_error(&seven) == NULL);
    test_assert(box_roof_footprint_error(&concave) == NULL);
    test_assert(box_roof_edge(&concave, 0, &edge));
    test_flt(box_roof_height(&concave, 1, 1), 0.0f);
    ecs_log_set_level(-4);
    ecs_entity_t e = ecs_new(world);
    ecs_set_ptr(world, e, Roof, &concave);
    const ShapeMesh *shape = ecs_get(world, e, ShapeMesh);
    const box_mesh_t *mesh = shape ? box_mesh_cache_get(box_mesh_cache_of(world), shape->mesh)
        : NULL;
    test_assert(mesh && mesh->index_count);
    ecs_fini(world);
}

void Roof_cache_key(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    ecs_entity_t a = ecs_new(world), b = ecs_new(world), c = ecs_new(world);
    ecs_set(world, a, Roof, {
        .footprint = BOX_VEC_VIEW(PlanPoint, {-3, 5}, {3, 5}, {3, -5}, {-3, -5}),
        .pitch = 0.7f, .overhang = 0.4f });
    ecs_set(world, b, Roof, {
        .footprint = BOX_VEC_VIEW(PlanPoint, {-3, 5}, {3, 5}, {3, -5}, {-3, -5}),
        .pitch = 0.7f, .overhang = 0.4f });
    ecs_set(world, c, Roof, {
        .footprint = BOX_VEC_VIEW(PlanPoint, {-3, 5}, {3, 5}, {3, -5}, {-3, -6}),
        .pitch = 0.7f, .overhang = 0.4f });
    uint32_t ma = ecs_get(world, a, ShapeMesh)->mesh;
    test_assert(ma != 0);
    test_uint(ecs_get(world, b, ShapeMesh)->mesh, ma);
    test_assert(ecs_get(world, c, ShapeMesh)->mesh != ma);
    ecs_set(world, b, Roof, {
        .footprint = BOX_VEC_VIEW(PlanPoint, {-3, 5}, {3, 5}, {3, -5}, {-3, -5}),
        .pitch = 0.7f, .overhang = 0.4f, .form = RoofGable });
    test_assert(ecs_get(world, b, ShapeMesh)->mesh != ma);
    ecs_fini(world);
}

void Roof_script(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    test_assert(ecs_script_run(world, "roof", "using box.geometry\nusing box.transform\n"
        "r { Roof: {footprint: [{-3, 5}, {3, 5}, {3, -5}, {-3, -5}], form: RoofHalfHip,\n"
        "  ridge_edge: 1, overhang: 0, half_hip: 0.5} }\n"
        "const g = roof_edge(r, 0)\n"
        "const e = roof_edge(r, 1)\n"
        "out { Position: {g.peak, g.peak_to - g.peak_from, roof_height(r, 0, 0)} }\n"
        "eave { Position: {e.length, e.peak, 0} }\n"
        "const pts = edit_points(r, true)\n"
        "handles { Position: {pts.count(), pts[2].point.x, pts[2].point.z} }\n", NULL) == 0);
    const Position *out = ecs_get(world, ecs_lookup(world, "out"), Position);
    test_flt(out->x, 1.5f);
    test_flt(out->y, 3.0f);
    test_flt(out->z, 3.0f);
    const Position *eave = ecs_get(world, ecs_lookup(world, "eave"), Position);
    test_flt(eave->x, 10.0f);
    test_flt(eave->y, 0.0f);
    const Position *handles = ecs_get(world, ecs_lookup(world, "handles"), Position);
    test_flt(handles->x, 4.0f);
    test_flt(handles->y, 3.0f);
    test_flt(handles->z, -5.0f);
    ecs_fini(world);
}

void Roof_level_eaves(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    for (int i = 0; i < 3; i ++) {
        ecs_entity_t e = ecs_new(world);
        ecs_set(world, e, Roof, {
            .footprint = BOX_VEC_VIEW(PlanPoint, {-3, 2}, {3, 2}, {2, -2}, {-2, -2}),
            .form = RoofHip, .pitch = 0.4f + 0.4f * i, .overhang = 0.4f, .level_eaves = true});
        const Roof *roof = ecs_get(world, e, Roof);
        test_assert(fabsf(box_roof_height(roof, 0, 2.4f)) < 0.0001f);
        const box_mesh_t *mesh = box_mesh_cache_get(box_mesh_cache_of(world),
            ecs_get(world, e, ShapeMesh)->mesh);
        for (int j = 0; j < mesh->vertex_count; j ++) {
            test_assert(mesh->vertices[j].position[1] >= -0.001f);
        }
    }
    ecs_fini(world);
}

void Roof_gable_columns(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Roof, {
        .footprint = BOX_VEC_VIEW(PlanPoint, {-3, 5}, {3, 5}, {3, -5}, {-3, -5}),
        .form = RoofGable, .ridge_edge = 1, .pitch = 0.7853982f, .sag = 0.2f,
        .columns = 14, .level_eaves = true, .thickness = 0.1f });
    const Roof *roof = ecs_get(world, e, Roof);
    const box_mesh_t *mesh = box_mesh_cache_get(
        box_mesh_cache_of(world), ecs_get(world, e, ShapeMesh)->mesh);
    test_assert(mesh->index_count <= 1800 * 3);
    int32_t ridge = 0;
    for (int32_t i = 0; i < mesh->vertex_count; i ++) {
        const float *p = mesh->vertices[i].position;
        if (mesh->vertices[i].normal[1] >= 0.0f) {
            continue;
        }
        test_assert(fabsf(p[1] - box_roof_height(roof, p[0], p[2])) < 1e-4f);
        if (fabsf(p[0]) < 1e-5f) {
            int32_t column = (int32_t)roundf(14 * (p[2] + 5) / 10);
            test_assert(column >= 0 && column <= 14);
            ridge |= 1 << column;
        }
    }
    test_int(ridge, (1 << 15) - 1);
    ecs_fini(world);
}
