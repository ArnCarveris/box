/**
 * @file Primitives.c
 * @brief Size, segments, normals, texture coordinates, cache sharing and scale of the primitive
 * shape meshes, one table of shapes per property.
 */

#include <box.h>
#include <bake_test.h>
#include <math.h>
#include "mesh_cache.h"
#include "lod_keys.h"

void Primitives_size(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    box_mesh_cache_t *cache = box_mesh_cache_of(world);
    struct { ecs_entity_t id; const void *value; vec3 extent; bool rounded; } shapes[] = {
        { ecs_id(Box), &(Box){1, 2, 3}, { 1, 2, 3 }, false },
        { ecs_id(Quad), &(Quad){2, 3}, { 2, 3, 0 }, false },
        { ecs_id(Triangle), &(Triangle){2, 3}, { 2, 3, 0 }, false },
        { ecs_id(RightTriangle), &(RightTriangle){2, 3}, { 2, 3, 0 }, false },
        { ecs_id(TrianglePrism), &(TrianglePrism){2, 3, 4}, { 2, 3, 4 }, false },
        { ecs_id(RightTrianglePrism), &(RightTrianglePrism){2, 3, 4}, { 2, 3, 4 }, false },
        { ecs_id(RoundedBox),
            &(RoundedBox){ .x = 2, .y = 1, .z = 1, .radius = 0.25f, .segments = 4 }, { 2, 1, 1 },
                true },
    };

    for (int32_t s = 0; s < (int32_t)(sizeof(shapes) / sizeof(shapes[0])); s ++) {
        ecs_entity_t e = ecs_new(world);
        ecs_set_id(world, e, shapes[s].id,
            (size_t)ecs_get_type_info(world, shapes[s].id)->size, shapes[s].value);
        const ShapeMesh *sm = ecs_get(world, e, ShapeMesh);
        test_assert(sm != NULL);
        const box_mesh_t *mesh = box_mesh_cache_get(cache, sm->mesh);
        test_assert(mesh != NULL);
        vec3 lo = { 1e9f, 1e9f, 1e9f };
        vec3 hi = { -1e9f, -1e9f, -1e9f };
        for (int32_t i = 0; i < mesh->vertex_count; i ++) {
            glm_vec3_minv(lo, mesh->vertices[i].position, lo);
            glm_vec3_maxv(hi, mesh->vertices[i].position, hi);
        }

        for (int32_t k = 0; k < 3; k ++) {
            test_assert(fabsf((hi[k] - lo[k]) * sm->scale[k] - shapes[s].extent[k]) < 1e-4f);
        }

        for (int32_t i = 0; shapes[s].rounded && i < mesh->vertex_count; i ++) {
            const float *p = mesh->vertices[i].position;
            bool corner = fabsf(p[0]) > hi[0] - 1e-4f && fabsf(p[1]) > hi[1] - 1e-4f &&
                fabsf(p[2]) > hi[2] - 1e-4f;
            test_assert(!corner);
        }
    }

    ecs_fini(world);
}

void Primitives_segments(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    box_mesh_cache_t *cache = box_mesh_cache_of(world);
    struct { ecs_entity_t id; const void *value; int32_t axis; int32_t count; } shapes[] = {
        { ecs_id(NGon), &(NGon){ .sides = 5, .radius = 2 }, 1, 5 },
        { ecs_id(Capsule),
            &(Capsule){ .segments = 8, .smooth = true, .length = 2, .radius = 1 }, 2, 8 },
        { ecs_id(Cone), &(Cone){ .segments = 8, .smooth = true, .length = 2, .radius = 1 }, 2, 8 },
        { ecs_id(Cylinder),
            &(Cylinder){ .segments = 8, .smooth = true, .length = 2, .radius = 1 }, 2, 8 },
        { ecs_id(Frustum),
            &(Frustum){ .segments = 8, .smooth = true, .length = 2, .radius_bottom = 2,
                .radius_top = 1 }, 2, 8 },
        { ecs_id(HemiSphere), &(HemiSphere){ .segments = 8, .smooth = true, .radius = 2 }, 2, 8 },
        { ecs_id(Sphere), &(Sphere){ .segments = 6, .smooth = true, .radius = 10 }, 2, 6 },
        { ecs_id(Torus),
            &(Torus){ .segments = 8, .rings = 4, .smooth = true, .radius = 2, .tube = 0.5f },
                2, 8 },
        { ecs_id(Tube),
            &(Tube){ .segments = 8, .smooth = true, .length = 2, .radius = 2, .thickness = 1 },
                2, 8 },
    };

    for (int32_t s = 0; s < (int32_t)(sizeof(shapes) / sizeof(shapes[0])); s ++) {
        ecs_entity_t e = ecs_new(world);
        ecs_set_id(world, e, shapes[s].id,
            (size_t)ecs_get_type_info(world, shapes[s].id)->size, shapes[s].value);
        const ShapeMesh *sm = ecs_get(world, e, ShapeMesh);
        test_assert(sm != NULL);
        const box_mesh_t *mesh = box_mesh_cache_get(cache, sm->mesh);
        test_assert(mesh != NULL);
        int32_t k = shapes[s].axis;
        float angles[64];
        int32_t count = 0;
        for (int32_t i = 0; i < mesh->vertex_count; i ++) {
            const float *p = mesh->vertices[i].position;
            if (sqrtf(p[0] * p[0] + p[k] * p[k]) < 1e-4f) {
                continue;
            }

            float angle = atan2f(p[k], p[0]);
            bool known = false;
            for (int32_t j = 0; j < count; j ++) {
                float d = fabsf(angle - angles[j]);
                known |= d < 1e-3f || fabsf(d - 2.0f * GLM_PIf) < 1e-3f;
            }

            if (!known && count < 64) {
                angles[count ++] = angle;
            }
        }

        test_int(count, shapes[s].count);
    }

    ecs_fini(world);
}

void Primitives_flat_faces(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    box_mesh_cache_t *cache = box_mesh_cache_of(world);
    struct { ecs_entity_t id; const void *value; } shapes[] = {
        { ecs_id(Capsule), &(Capsule){ .segments = 8, .smooth = false, .length = 2, .radius = 1 } },
        { ecs_id(Cone), &(Cone){ .segments = 8, .smooth = false, .length = 2, .radius = 1 } },
        { ecs_id(Cylinder),
            &(Cylinder){ .segments = 8, .smooth = false, .length = 2, .radius = 1 } },
        { ecs_id(Frustum),
            &(Frustum){ .segments = 8, .smooth = false, .length = 2, .radius_bottom = 2,
                .radius_top = 1 } },
        { ecs_id(HemiSphere), &(HemiSphere){ .segments = 8, .smooth = false, .radius = 2 } },
        { ecs_id(Sphere), &(Sphere){ .segments = 6, .smooth = false, .radius = 10 } },
        { ecs_id(Torus),
            &(Torus){ .segments = 8, .rings = 4, .smooth = false, .radius = 2, .tube = 0.5f } },
        { ecs_id(Tube),
            &(Tube){ .segments = 8, .smooth = false, .length = 2, .radius = 2, .thickness = 1 } },
        { ecs_id(IcoSphere), &(IcoSphere){ .segments = 1, .smooth = false, .radius = 2 } },
    };

    for (int32_t s = 0; s < (int32_t)(sizeof(shapes) / sizeof(shapes[0])); s ++) {
        ecs_entity_t e = ecs_new(world);
        ecs_set_id(world, e, shapes[s].id,
            (size_t)ecs_get_type_info(world, shapes[s].id)->size, shapes[s].value);
        const ShapeMesh *sm = ecs_get(world, e, ShapeMesh);
        test_assert(sm != NULL);
        const box_mesh_t *mesh = box_mesh_cache_get(cache, sm->mesh);
        test_assert(mesh != NULL);
        int32_t faces = 0;
        for (int32_t t = 0; t < mesh->index_count; t += 3) {
            const box_vertex_t *a = &mesh->vertices[mesh->indices[t]];
            const box_vertex_t *b = &mesh->vertices[mesh->indices[t + 1]];
            const box_vertex_t *c = &mesh->vertices[mesh->indices[t + 2]];
            vec3 ab, ac, face;
            glm_vec3_sub((float*)b->position, (float*)a->position, ab);
            glm_vec3_sub((float*)c->position, (float*)a->position, ac);
            glm_vec3_cross(ab, ac, face);
            if (glm_vec3_norm(face) < 1e-8f) {
                continue;
            }

            glm_vec3_normalize(face);
            test_assert(glm_vec3_dot(face, (float*)a->normal) > 0.999f);
            test_assert(glm_vec3_dot(face, (float*)b->normal) > 0.999f);
            test_assert(glm_vec3_dot(face, (float*)c->normal) > 0.999f);
            faces ++;
        }

        test_assert(faces > 0);
    }

    ecs_fini(world);
}

void Primitives_normals(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    box_mesh_cache_t *cache = box_mesh_cache_of(world);
    struct { ecs_entity_t id; const void *value; int32_t kind; } shapes[] = {
        { ecs_id(Box), &(Box){1, 2, 3}, 0 },
        { ecs_id(Quad), &(Quad){2, 3}, 1 },
        { ecs_id(Triangle), &(Triangle){2, 3}, 1 },
        { ecs_id(RightTriangle), &(RightTriangle){2, 3}, 1 },
        { ecs_id(TrianglePrism), &(TrianglePrism){2, 3, 4}, 0 },
        { ecs_id(RightTrianglePrism), &(RightTrianglePrism){2, 3, 4}, 0 },
        { ecs_id(RoundedBox),
            &(RoundedBox){ .x = 2, .y = 1, .z = 1, .radius = 0.25f, .segments = 4 }, 0 },
        { ecs_id(NGon), &(NGon){ .sides = 5, .radius = 2 }, 1 },
        { ecs_id(Capsule),
            &(Capsule){ .segments = 8, .smooth = true, .length = 2, .radius = 1 }, 0 },
        { ecs_id(Cone), &(Cone){ .segments = 8, .smooth = true, .length = 2, .radius = 1 }, 0 },
        { ecs_id(Cylinder),
            &(Cylinder){ .segments = 8, .smooth = true, .length = 2, .radius = 1 }, 0 },
        { ecs_id(Frustum),
            &(Frustum){ .segments = 8, .smooth = true, .length = 2, .radius_bottom = 2,
                .radius_top = 1 }, 0 },
        { ecs_id(HemiSphere), &(HemiSphere){ .segments = 8, .smooth = true, .radius = 2 }, 0 },
        { ecs_id(Sphere), &(Sphere){ .segments = 6, .smooth = true, .radius = 10 }, 0 },
        { ecs_id(Torus),
            &(Torus){ .segments = 8, .rings = 4, .smooth = true, .radius = 2, .tube = 0.5f }, 2 },
        { ecs_id(Tube),
            &(Tube){ .segments = 8, .smooth = true, .length = 2, .radius = 2, .thickness = 1 }, 3 },
        { ecs_id(IcoSphere), &(IcoSphere){ .segments = 1, .smooth = true, .radius = 2 }, 0 },
        { ecs_id(Capsule),
            &(Capsule){ .segments = 8, .smooth = false, .length = 2, .radius = 1 }, 0 },
        { ecs_id(Cone), &(Cone){ .segments = 8, .smooth = false, .length = 2, .radius = 1 }, 0 },
        { ecs_id(Cylinder),
            &(Cylinder){ .segments = 8, .smooth = false, .length = 2, .radius = 1 }, 0 },
        { ecs_id(Frustum),
            &(Frustum){ .segments = 8, .smooth = false, .length = 2, .radius_bottom = 2,
                .radius_top = 1 }, 0 },
        { ecs_id(HemiSphere), &(HemiSphere){ .segments = 8, .smooth = false, .radius = 2 }, 0 },
        { ecs_id(Sphere), &(Sphere){ .segments = 6, .smooth = false, .radius = 10 }, 0 },
        { ecs_id(Torus),
            &(Torus){ .segments = 8, .rings = 4, .smooth = false, .radius = 2, .tube = 0.5f }, 2 },
        { ecs_id(Tube),
            &(Tube){ .segments = 8, .smooth = false, .length = 2, .radius = 2, .thickness = 1 },
                3 },
        { ecs_id(IcoSphere), &(IcoSphere){ .segments = 1, .smooth = false, .radius = 2 }, 0 },
    };

    for (int32_t s = 0; s < (int32_t)(sizeof(shapes) / sizeof(shapes[0])); s ++) {
        ecs_entity_t e = ecs_new(world);
        ecs_set_id(world, e, shapes[s].id,
            (size_t)ecs_get_type_info(world, shapes[s].id)->size, shapes[s].value);
        const ShapeMesh *sm = ecs_get(world, e, ShapeMesh);
        test_assert(sm != NULL);
        const box_mesh_t *mesh = box_mesh_cache_get(cache, sm->mesh);
        test_assert(mesh != NULL);
        vec3 center = {0};
        for (int32_t i = 0; i < mesh->vertex_count; i ++) {
            test_assert(fabsf(glm_vec3_norm((float*)mesh->vertices[i].normal) - 1.0f) < 1e-4f);
            glm_vec3_add(center, mesh->vertices[i].position, center);
        }

        glm_vec3_scale(center, 1.0f / (float)mesh->vertex_count, center);
        for (int32_t i = 0; i < mesh->vertex_count; i ++) {
            const box_vertex_t *v = &mesh->vertices[i];
            if (shapes[s].kind == 0) {
                vec3 d;
                glm_vec3_sub((float*)v->position, center, d);
                test_assert(glm_vec3_dot((float*)v->normal, d) > 0.0f);
            } else if (shapes[s].kind == 1) {
                test_flt(v->normal[0], 0.0f);
                test_flt(v->normal[1], 0.0f);
                test_flt(v->normal[2], 1.0f);
                test_flt(v->position[2], 0.0f);
            } else if (shapes[s].kind == 2) {
                vec3 q;
                glm_vec3_scale((float*)v->normal, 0.01f, q);
                glm_vec3_add((float*)v->position, q, q);
                float rp = sqrtf(v->position[0] * v->position[0] +
                    v->position[2] * v->position[2]);
                float rq = sqrtf(q[0] * q[0] + q[2] * q[2]);
                float dp = sqrtf((rp - 1.0f) * (rp - 1.0f) + v->position[1] * v->position[1]);
                float dq = sqrtf((rq - 1.0f) * (rq - 1.0f) + q[1] * q[1]);
                test_assert(dq > dp);
            } else {
                float rho = sqrtf(v->position[0] * v->position[0] +
                    v->position[2] * v->position[2]);
                float radial = (v->normal[0] * v->position[0] +
                    v->normal[2] * v->position[2]) / rho;
                if (fabsf(v->normal[1]) > 0.99f) {
                    test_assert(v->normal[1] * v->position[1] > 0.0f);
                } else if (rho > 0.99f) {
                    test_assert(radial > 0.5f);
                } else {
                    test_flt(rho, 0.5f);
                    test_assert(radial < -0.5f);
                }
            }
        }

        for (int32_t t = 0; t < mesh->index_count; t += 3) {
            const box_vertex_t *a = &mesh->vertices[mesh->indices[t]];
            const box_vertex_t *b = &mesh->vertices[mesh->indices[t + 1]];
            const box_vertex_t *c = &mesh->vertices[mesh->indices[t + 2]];
            vec3 ab, ac, face, sum;
            glm_vec3_sub((float*)b->position, (float*)a->position, ab);
            glm_vec3_sub((float*)c->position, (float*)a->position, ac);
            glm_vec3_cross(ab, ac, face);
            glm_vec3_add((float*)a->normal, (float*)b->normal, sum);
            glm_vec3_add((float*)c->normal, sum, sum);
            test_assert(glm_vec3_dot(face, sum) > 0.0f);
        }
    }

    ecs_fini(world);
}

void Primitives_uvs(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    box_mesh_cache_t *cache = box_mesh_cache_of(world);
    struct { ecs_entity_t id; const void *value; } shapes[] = {
        { ecs_id(Box), &(Box){1, 2, 3} },
        { ecs_id(Quad), &(Quad){2, 3} },
        { ecs_id(Triangle), &(Triangle){2, 3} },
        { ecs_id(RightTriangle), &(RightTriangle){2, 3} },
        { ecs_id(TrianglePrism), &(TrianglePrism){2, 3, 4} },
        { ecs_id(RightTrianglePrism), &(RightTrianglePrism){2, 3, 4} },
        { ecs_id(RoundedBox),
            &(RoundedBox){ .x = 2, .y = 1, .z = 1, .radius = 0.25f, .segments = 4 } },
        { ecs_id(NGon), &(NGon){ .sides = 5, .radius = 2 } },
        { ecs_id(Capsule), &(Capsule){ .segments = 8, .smooth = true, .length = 2, .radius = 1 } },
        { ecs_id(Cone), &(Cone){ .segments = 8, .smooth = true, .length = 2, .radius = 1 } },
        { ecs_id(Cylinder),
            &(Cylinder){ .segments = 8, .smooth = true, .length = 2, .radius = 1 } },
        { ecs_id(Frustum),
            &(Frustum){ .segments = 8, .smooth = true, .length = 2, .radius_bottom = 2,
                .radius_top = 1 } },
        { ecs_id(HemiSphere), &(HemiSphere){ .segments = 8, .smooth = true, .radius = 2 } },
        { ecs_id(Sphere), &(Sphere){ .segments = 6, .smooth = true, .radius = 10 } },
        { ecs_id(Torus),
            &(Torus){ .segments = 8, .rings = 4, .smooth = true, .radius = 2, .tube = 0.5f } },
        { ecs_id(Tube),
            &(Tube){ .segments = 8, .smooth = true, .length = 2, .radius = 2, .thickness = 1 } },
        { ecs_id(IcoSphere), &(IcoSphere){ .segments = 1, .smooth = true, .radius = 2 } },
    };

    for (int32_t s = 0; s < (int32_t)(sizeof(shapes) / sizeof(shapes[0])); s ++) {
        ecs_entity_t e = ecs_new(world);
        ecs_set_id(world, e, shapes[s].id,
            (size_t)ecs_get_type_info(world, shapes[s].id)->size, shapes[s].value);
        const ShapeMesh *sm = ecs_get(world, e, ShapeMesh);
        test_assert(sm != NULL);
        const box_mesh_t *mesh = box_mesh_cache_get(cache, sm->mesh);
        test_assert(mesh != NULL);
        for (int32_t i = 0; i < mesh->vertex_count; i ++) {
            test_assert(mesh->vertices[i].uv[0] >= 0.0f && mesh->vertices[i].uv[0] <= 1.0f);
            test_assert(mesh->vertices[i].uv[1] >= 0.0f && mesh->vertices[i].uv[1] <= 1.0f);
        }
    }

    ecs_fini(world);
}

void Primitives_cache_shared(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    struct {
        ecs_entity_t id; const void *value; const void *scaled; const void *other;
    } shapes[] = {
        { ecs_id(Box),
            &(Box){1, 2, 3},
            &(Box){4, 5, 6},
            NULL },
        { ecs_id(Quad),
            &(Quad){1, 1},
            &(Quad){4, 5},
            NULL },
        { ecs_id(Triangle),
            &(Triangle){1, 1},
            &(Triangle){4, 5},
            NULL },
        { ecs_id(RightTriangle),
            &(RightTriangle){1, 1},
            &(RightTriangle){4, 5},
            NULL },
        { ecs_id(TrianglePrism),
            &(TrianglePrism){1, 1, 1},
            &(TrianglePrism){4, 5, 6},
            NULL },
        { ecs_id(RightTrianglePrism),
            &(RightTrianglePrism){1, 1, 1},
            &(RightTrianglePrism){4, 5, 6},
            NULL },
        { ecs_id(RoundedBox),
            &(RoundedBox){ .x = 2, .y = 1, .z = 1, .radius = 0.25f, .segments = 4 },
            &(RoundedBox){ .x = 8, .y = 4, .z = 4, .radius = 1, .segments = 4 },
            &(RoundedBox){ .x = 2, .y = 2, .z = 1, .radius = 0.25f, .segments = 4 } },
        { ecs_id(NGon),
            &(NGon){ .sides = 5, .radius = 1 },
            &(NGon){ .sides = 5, .radius = 3 },
            &(NGon){ .sides = 7, .radius = 1 } },
        { ecs_id(Capsule),
            &(Capsule){ .segments = 8, .length = 2, .radius = 1 },
            &(Capsule){ .segments = 8, .length = 6, .radius = 3 },
            &(Capsule){ .segments = 8, .length = 3, .radius = 1 } },
        { ecs_id(Cone),
            &(Cone){ .segments = 8, .length = 1, .radius = 1 },
            &(Cone){ .segments = 8, .length = 7, .radius = 3 },
            &(Cone){ .segments = 8, .smooth = true, .length = 1, .radius = 1 } },
        { ecs_id(Cylinder),
            &(Cylinder){ .segments = 8, .length = 1, .radius = 1 },
            &(Cylinder){ .segments = 8, .length = 7, .radius = 3 },
            &(Cylinder){ .segments = 16, .length = 1, .radius = 1 } },
        { ecs_id(Frustum),
            &(Frustum){ .segments = 8, .length = 1, .radius_bottom = 2, .radius_top = 1 },
            &(Frustum){ .segments = 8, .length = 3, .radius_bottom = 4, .radius_top = 2 },
            &(Frustum){ .segments = 8, .length = 1, .radius_bottom = 1, .radius_top = 2 } },
        { ecs_id(HemiSphere),
            &(HemiSphere){ .segments = 8, .radius = 1 },
            &(HemiSphere){ .segments = 8, .radius = 5 },
            &(HemiSphere){ .segments = 12, .radius = 1 } },
        { ecs_id(Sphere),
            &(Sphere){ .segments = 6, .smooth = true, .radius = 1 },
            &(Sphere){ .segments = 6, .smooth = true, .radius = 10 },
            &(Sphere){ .segments = 8, .smooth = true, .radius = 1 } },
        { ecs_id(Torus),
            &(Torus){ .segments = 8, .rings = 4, .radius = 1, .tube = 0.25f },
            &(Torus){ .segments = 8, .rings = 4, .radius = 4, .tube = 1 },
            &(Torus){ .segments = 8, .rings = 4, .radius = 1, .tube = 0.5f } },
        { ecs_id(Tube),
            &(Tube){ .segments = 8, .length = 1, .radius = 1, .thickness = 0.25f },
            &(Tube){ .segments = 8, .length = 5, .radius = 4, .thickness = 1 },
            &(Tube){ .segments = 8, .length = 1, .radius = 1, .thickness = 0.5f } },
        { ecs_id(IcoSphere),
            &(IcoSphere){ .segments = 2, .radius = 1 },
            &(IcoSphere){ .segments = 2, .radius = 5 },
            &(IcoSphere){ .segments = 1, .radius = 1 } },
    };

    for (int32_t s = 0; s < (int32_t)(sizeof(shapes) / sizeof(shapes[0])); s ++) {
        size_t size = (size_t)ecs_get_type_info(world, shapes[s].id)->size;
        ecs_entity_t e1 = ecs_new(world);
        ecs_entity_t e2 = ecs_new(world);
        ecs_set_id(world, e1, shapes[s].id, size, shapes[s].value);
        ecs_set_id(world, e2, shapes[s].id, size, shapes[s].scaled);
        const ShapeMesh *m1 = ecs_get(world, e1, ShapeMesh);
        const ShapeMesh *m2 = ecs_get(world, e2, ShapeMesh);
        test_assert(m1 != NULL);
        test_assert(m2 != NULL);
        test_assert(m1->mesh != 0);
        test_uint(m1->mesh, m2->mesh);
        if (shapes[s].other) {
            uint32_t mesh = m1->mesh;
            ecs_entity_t e3 = ecs_new(world);
            ecs_set_id(world, e3, shapes[s].id, size, shapes[s].other);
            const ShapeMesh *m3 = ecs_get(world, e3, ShapeMesh);
            test_assert(m3 != NULL);
            test_assert(m3->mesh != 0);
            test_assert(m3->mesh != mesh);
        }
    }

    ecs_fini(world);
}

void Primitives_scale(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    box_mesh_cache_t *cache = box_mesh_cache_of(world);
    struct { ecs_entity_t id; const void *value; vec3 scale; } shapes[] = {
        { ecs_id(Box), &(Box){1, 2, 3}, { 1, 2, 3 } },
        { ecs_id(Quad), &(Quad){2, 3}, { 2, 3, 1 } },
        { ecs_id(Triangle), &(Triangle){2, 3}, { 2, 3, 1 } },
        { ecs_id(RightTriangle), &(RightTriangle){2, 3}, { 2, 3, 1 } },
        { ecs_id(TrianglePrism), &(TrianglePrism){2, 3, 4}, { 2, 3, 4 } },
        { ecs_id(RightTrianglePrism), &(RightTrianglePrism){2, 3, 4}, { 2, 3, 4 } },
        { ecs_id(RoundedBox),
            &(RoundedBox){ .x = 2, .y = 3, .z = 1, .radius = 0.5f }, { 3, 3, 3 } },
        { ecs_id(NGon), &(NGon){ .sides = 5, .radius = 2 }, { 2, 2, 1 } },
        { ecs_id(Capsule), &(Capsule){ .segments = 8, .length = 4, .radius = 2 }, { 2, 2, 2 } },
        { ecs_id(Cone), &(Cone){ .segments = 8, .length = 4, .radius = 2 }, { 2, 4, 2 } },
        { ecs_id(Cylinder), &(Cylinder){ .segments = 8, .length = 4, .radius = 2 }, { 2, 4, 2 } },
        { ecs_id(Frustum),
            &(Frustum){ .segments = 8, .length = 3, .radius_bottom = 1, .radius_top = 2 },
                { 2, 3, 2 } },
        { ecs_id(HemiSphere), &(HemiSphere){ .segments = 8, .radius = 3 }, { 3, 3, 3 } },
        { ecs_id(Sphere), &(Sphere){ .segments = 6, .radius = 10 }, { 10, 10, 10 } },
        { ecs_id(Torus), &(Torus){ .segments = 8, .radius = 3, .tube = 1 }, { 3, 3, 3 } },
        { ecs_id(Tube),
            &(Tube){ .segments = 8, .length = 4, .radius = 2, .thickness = 1 }, { 2, 4, 2 } },
        { ecs_id(IcoSphere), &(IcoSphere){ .segments = 1, .radius = 3 }, { 3, 3, 3 } },
    };

    for (int32_t s = 0; s < (int32_t)(sizeof(shapes) / sizeof(shapes[0])); s ++) {
        ecs_entity_t e = ecs_new(world);
        ecs_set_id(world, e, shapes[s].id,
            (size_t)ecs_get_type_info(world, shapes[s].id)->size, shapes[s].value);
        const ShapeMesh *sm = ecs_get(world, e, ShapeMesh);
        test_assert(sm != NULL);
        test_assert(box_mesh_cache_get(cache, sm->mesh) != NULL);
        test_flt(sm->scale[0], shapes[s].scale[0]);
        test_flt(sm->scale[1], shapes[s].scale[1]);
        test_flt(sm->scale[2], shapes[s].scale[2]);
    }

    ecs_fini(world);
}

void Primitives_lod_levels(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    Bevel bevel = { .radius = 0.1f, .segments = 8 };
    struct {
        ecs_entity_t id; const void *value; const void *plain; const Bevel *bevel;
    } shapes[] = {
        { ecs_id(Capsule),
            &(Capsule){ .segments = 20, .smooth = true, .length = 2, .radius = 1 },
            &(Capsule){ .segments = 20, .smooth = false, .length = 2, .radius = 1 }, NULL },
        { ecs_id(Cone),
            &(Cone){ .segments = 20, .smooth = true, .length = 2, .radius = 1 },
            &(Cone){ .segments = 20, .smooth = false, .length = 2, .radius = 1 }, NULL },
        { ecs_id(Cylinder),
            &(Cylinder){ .segments = 20, .smooth = true, .length = 2, .radius = 1 },
            &(Cylinder){ .segments = 20, .smooth = false, .length = 2, .radius = 1 }, NULL },
        { ecs_id(Frustum),
            &(Frustum){ .segments = 20, .smooth = true, .length = 2, .radius_bottom = 1,
                .radius_top = 0.5f },
            &(Frustum){ .segments = 20, .smooth = false, .length = 2, .radius_bottom = 1,
                .radius_top = 0.5f }, NULL },
        { ecs_id(HemiSphere),
            &(HemiSphere){ .segments = 24, .smooth = true, .radius = 1 },
            &(HemiSphere){ .segments = 24, .smooth = false, .radius = 1 }, NULL },
        { ecs_id(Sphere),
            &(Sphere){ .segments = 24, .smooth = true, .radius = 1 },
            &(Sphere){ .segments = 3, .smooth = true, .radius = 1 }, NULL },
        { ecs_id(Torus),
            &(Torus){ .segments = 24, .rings = 12, .smooth = true, .radius = 1, .tube = 0.25f },
            &(Torus){ .segments = 24, .rings = 12, .smooth = false, .radius = 1, .tube = 0.25f },
            NULL },
        { ecs_id(Tube),
            &(Tube){ .segments = 20, .smooth = true, .length = 2, .radius = 1,
                .thickness = 0.2f },
            &(Tube){ .segments = 20, .smooth = false, .length = 2, .radius = 1,
                .thickness = 0.2f }, NULL },
        { ecs_id(IcoSphere),
            &(IcoSphere){ .segments = 3, .smooth = true, .radius = 1 },
            &(IcoSphere){ .segments = 3, .smooth = false, .radius = 1 }, NULL },
        { ecs_id(RoundedBox),
            &(RoundedBox){ .x = 1, .y = 1, .z = 1, .radius = 0.2f, .segments = 16 },
            &(RoundedBox){ .x = 1, .y = 2, .z = 1, .radius = 0.2f, .segments = 2 }, NULL },
        { ecs_id(Box), &(Box){ 1, 1, 1 }, &(Box){ 1, 1, 1 }, &bevel },
        { ecs_id(Cylinder),
            &(Cylinder){ .segments = 24, .smooth = true, .length = 2, .radius = 1 }, NULL,
            &bevel },
        { ecs_id(Cone),
            &(Cone){ .segments = 24, .smooth = true, .length = 2, .radius = 1 }, NULL, &bevel },
        { ecs_id(Frustum),
            &(Frustum){ .segments = 24, .smooth = true, .length = 2, .radius_bottom = 1,
                .radius_top = 0.5f }, NULL, &bevel },
        { ecs_id(Tube),
            &(Tube){ .segments = 24, .smooth = true, .length = 2, .radius = 1,
                .thickness = 0.3f }, NULL, &bevel },
        { ecs_id(TrianglePrism), &(TrianglePrism){ 1, 1, 2 }, NULL, &bevel },
        { ecs_id(RightTrianglePrism), &(RightTrianglePrism){ 1, 1, 2 }, NULL, &bevel },
    };

    for (int32_t s = 0; s < (int32_t)(sizeof(shapes) / sizeof(shapes[0])); s ++) {
        size_t size = (size_t)ecs_get_type_info(world, shapes[s].id)->size;
        ecs_entity_t e = ecs_new(world);
        ecs_set_id(world, e, shapes[s].id, size, shapes[s].value);
        if (shapes[s].bevel) {
            ecs_set_ptr(world, e, Bevel, shapes[s].bevel);
        }

        test_uint(lod_mesh(world, e, 0), ecs_get(world, e, ShapeMesh)->mesh);
        lod_test_fewer_indices(world, e, 1);
        lod_test_fewer_indices(world, e, 3);
        if (shapes[s].plain) {
            ecs_entity_t plain = ecs_new(world);
            ecs_set_id(world, plain, shapes[s].id, size, shapes[s].plain);
            test_uint(lod_mesh(world, plain, 1), lod_mesh(world, plain, 0));
            test_uint(lod_mesh(world, plain, 3), lod_mesh(world, plain, 0));
        }
    }

    ecs_fini(world);
}

void Primitives_smooth_cone_normals_continuous(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    box_mesh_cache_t *cache = box_mesh_cache_of(world);
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Cone, { .segments = 24, .smooth = true, .length = 1, .radius = 1 });
    const ShapeMesh *sm = ecs_get(world, e, ShapeMesh);
    test_assert(sm != NULL);
    const box_mesh_t *mesh = box_mesh_cache_get(cache, sm->mesh);
    test_assert(mesh != NULL);

    float slant = sqrtf(2.0f);
    float longest = 0.0f;
    int32_t shared = 0;
    for (int32_t t = 0; t < mesh->index_count; t += 3) {
        for (int32_t u = t + 3; u < mesh->index_count; u += 3) {
            const uint32_t *ti = &mesh->indices[t];
            const uint32_t *ui = &mesh->indices[u];
            bool side = true;
            for (int32_t k = 0; k < 3; k ++) {
                side &= fabsf(mesh->vertices[ti[k]].normal[1]) < 0.99f;
                side &= fabsf(mesh->vertices[ui[k]].normal[1]) < 0.99f;
            }

            if (!side) {
                continue;
            }

            for (int32_t a = 0; a < 3; a ++) {
                const box_vertex_t *t0 = &mesh->vertices[ti[a]];
                const box_vertex_t *t1 = &mesh->vertices[ti[(a + 1) % 3]];
                for (int32_t b = 0; b < 3; b ++) {
                    const box_vertex_t *u0 = &mesh->vertices[ui[b]];
                    const box_vertex_t *u1 = &mesh->vertices[ui[(b + 1) % 3]];
                    if (glm_vec3_distance((float*)t0->position, (float*)u1->position) > 1e-5f ||
                        glm_vec3_distance((float*)t1->position, (float*)u0->position) > 1e-5f ||
                        glm_vec3_distance((float*)t0->position, (float*)t1->position) < 1e-5f)
                    {
                        continue;
                    }

                    vec3 nt, nu;
                    glm_vec3_add((float*)t0->normal, (float*)t1->normal, nt);
                    glm_vec3_add((float*)u0->normal, (float*)u1->normal, nu);
                    glm_vec3_normalize(nt);
                    glm_vec3_normalize(nu);
                    shared ++;
                    if (glm_vec3_dot(nt, nu) < 0.99995f) {
                        float length = glm_vec3_distance(
                            (float*)t0->position, (float*)t1->position);
                        longest = length > longest ? length : longest;
                    }
                }
            }
        }
    }

    test_assert(shared > 0);
    test_assert(longest <= slant / 24.0f);

    ecs_fini(world);
}
