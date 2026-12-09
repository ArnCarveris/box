/**
 * @file Stairs.c
 * @brief Stairs mesh: equal steps filling a unit box, solid or with a sloped soffit.
 */

#include <box.h>
#include <bake_test.h>
#include <math.h>
#include "mesh_cache.h"
#include "face_uvs.h"

void Stairs_defaults(void) {
    // renderer/meshes
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);

    ecs_entity_t e = ecs_new(world);
    ecs_add(world, e, Stairs);
    const Stairs *v = ecs_get(world, e, Stairs);
    test_assert(v != NULL);
    test_int(v->steps, 6);
    test_bool(v->soffit, false);

    test_assert(ecs_script_run(world, "stairs",
        "using box.geometry\n"
        "flight { Stairs: {1.2, 2, 2.5, soffit: true} }\n", NULL) == 0);
    ecs_entity_t flight = ecs_lookup(world, "flight");
    v = ecs_get(world, flight, Stairs);
    test_assert(v != NULL);
    test_flt(v->x, 1.2f);
    test_flt(v->y, 2.0f);
    test_flt(v->z, 2.5f);
    test_int(v->steps, 6);
    test_bool(v->soffit, true);
    const ShapeMesh *sm = ecs_get(world, flight, ShapeMesh);
    test_assert(sm != NULL);
    test_assert(sm->mesh != 0);

    ecs_fini(world);
}

void Stairs_size(void) {
    // renderer/meshes
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    box_mesh_cache_t *cache = box_mesh_cache_of(world);
    Stairs shapes[] = {
        { .x = 1.5f, .y = 1.5f, .z = 2, .steps = 6 },
        { .x = 1.2f, .y = 2, .z = 2.5f, .steps = 8, .soffit = true },
        { .x = 3, .y = 0.5f, .z = 1, .steps = 1 },
        { .x = 3, .y = 0.5f, .z = 1, .steps = 1, .soffit = true },
        { .x = 1, .y = 1, .z = 1, .steps = 0 }
    };

    for (int32_t s = 0; s < (int32_t)(sizeof(shapes) / sizeof(shapes[0])); s ++) {
        ecs_entity_t e = ecs_new(world);
        ecs_set_ptr(world, e, Stairs, &shapes[s]);
        const ShapeMesh *sm = ecs_get(world, e, ShapeMesh);
        test_assert(sm != NULL);
        const box_mesh_t *mesh = box_mesh_cache_get(cache, sm->mesh);
        test_assert(mesh != NULL);
        test_flt(sm->scale[0], shapes[s].x);
        test_flt(sm->scale[1], shapes[s].y);
        test_flt(sm->scale[2], shapes[s].z);
        for (int32_t k = 0; k < 3; k ++) {
            test_assert(fabsf(mesh->min[k] + 0.5f) < 1e-6f);
            test_assert(fabsf(mesh->max[k] - 0.5f) < 1e-6f);
        }

        for (int32_t i = 0; i < mesh->vertex_count; i ++) {
            const box_vertex_t *v = &mesh->vertices[i];
            test_assert(fabsf(glm_vec3_norm(ECS_CONST_CAST(float*, v->normal)) - 1.0f) < 1e-4f);
            test_assert(v->uv[0] >= 0.0f && v->uv[0] <= 1.0f);
            test_assert(v->uv[1] >= 0.0f && v->uv[1] <= 1.0f);
        }

        test_int(face_uvs_check(mesh), 63);
    }

    ecs_fini(world);
}

void Stairs_counts(void) {
    // renderer/meshes
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    box_mesh_cache_t *cache = box_mesh_cache_of(world);
    for (int32_t n = 1; n <= 12; n ++) {
        for (int32_t soffit = 0; soffit < 2; soffit ++) {
            ecs_entity_t e = ecs_new(world);
            ecs_set(world, e, Stairs, { .x = 1, .y = 1, .z = 1, .steps = n,
                .soffit = soffit != 0 });
            const box_mesh_t *mesh = box_mesh_cache_get(cache,
                ecs_get(world, e, ShapeMesh)->mesh);
            test_assert(mesh != NULL);
            test_int(mesh->vertex_count, 16 * n + (soffit && n > 1 ? 10 : 8));
            test_int(mesh->index_count, 36 * n);
        }
    }

    ecs_fini(world);
}

void Stairs_steps(void) {
    // renderer/meshes
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    box_mesh_cache_t *cache = box_mesh_cache_of(world);
    int32_t n = 5;
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Stairs, { .x = 2, .y = 1, .z = 3, .steps = n });
    const box_mesh_t *mesh = box_mesh_cache_get(cache, ecs_get(world, e, ShapeMesh)->mesh);
    test_assert(mesh != NULL);
    int32_t treads[8] = {0}, risers[8] = {0}, back = 0, bottom = 0;
    for (int32_t i = 0; i < mesh->vertex_count; i ++) {
        const box_vertex_t *v = &mesh->vertices[i];
        if (v->normal[1] > 0.9999f) {
            float step = (v->position[1] + 0.5f) * (float)n;
            int32_t k = (int32_t)roundf(step);
            test_assert(fabsf(step - (float)k) < 1e-4f);
            test_assert(k >= 1 && k <= n);
            float front = 0.5f - (float)(k - 1) / (float)n;
            float rear = 0.5f - (float)k / (float)n;
            test_assert(v->position[2] < front + 1e-4f && v->position[2] > rear - 1e-4f);
            treads[k] ++;
        } else if (v->normal[2] > 0.9999f) {
            float step = (0.5f - v->position[2]) * (float)n;
            int32_t k = (int32_t)roundf(step);
            test_assert(fabsf(step - (float)k) < 1e-4f);
            test_assert(k >= 0 && k < n);
            float lo = -0.5f + (float)k / (float)n, hi = -0.5f + (float)(k + 1) / (float)n;
            test_assert(v->position[1] > lo - 1e-4f && v->position[1] < hi + 1e-4f);
            risers[k] ++;
        } else if (v->normal[2] < -0.9999f) {
            test_flt(v->position[2], -0.5f);
            back ++;
        } else if (v->normal[1] < -0.9999f) {
            test_flt(v->position[1], -0.5f);
            bottom ++;
        } else {
            test_assert(fabsf(fabsf(v->normal[0]) - 1.0f) < 1e-6f);
            test_flt(fabsf(v->position[0]), 0.5f);
        }
    }

    for (int32_t k = 0; k < n; k ++) {
        test_int(treads[k + 1], 4);
        test_int(risers[k], 4);
    }

    test_int(back, 4);
    test_int(bottom, 2 * (n + 1));

    ecs_fini(world);
}

void Stairs_soffit(void) {
    // renderer/meshes
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    box_mesh_cache_t *cache = box_mesh_cache_of(world);
    int32_t n = 4;
    float step = 1.0f / (float)n;
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Stairs, { .x = 1, .y = 2, .z = 3, .steps = n, .soffit = true });
    const box_mesh_t *mesh = box_mesh_cache_get(cache, ecs_get(world, e, ShapeMesh)->mesh);
    test_assert(mesh != NULL);
    int32_t soffit = 0, bottom = 0, back = 0;
    for (int32_t i = 0; i < mesh->vertex_count; i ++) {
        const box_vertex_t *v = &mesh->vertices[i];
        if (v->normal[1] < -0.5f && v->normal[2] < -0.5f) {
            test_assert(fabsf(v->normal[1] - v->normal[2]) < 1e-6f);
            test_assert(fabsf(v->position[1] + v->position[2] + step) < 1e-5f);
            soffit ++;
        } else if (v->normal[1] < -0.9999f) {
            test_flt(v->position[1], -0.5f);
            test_assert(v->position[2] > 0.5f - step - 1e-5f);
            bottom ++;
        } else if (v->normal[2] < -0.9999f) {
            test_flt(v->position[2], -0.5f);
            test_assert(v->position[1] > 0.5f - step - 1e-5f);
            back ++;
        }
    }

    test_int(soffit, 2 * n);
    test_int(bottom, 4);
    test_int(back, 4);

    int32_t faces = 0;
    for (int32_t t = 0; t < mesh->index_count; t += 3) {
        const box_vertex_t *a = &mesh->vertices[mesh->indices[t]];
        const box_vertex_t *b = &mesh->vertices[mesh->indices[t + 1]];
        const box_vertex_t *c = &mesh->vertices[mesh->indices[t + 2]];
        if (a->normal[1] < -0.5f && a->normal[2] < -0.5f) {
            vec3 e1, e2, face, du, dv, cross;
            glm_vec3_sub(ECS_CONST_CAST(float*, b->position),
                ECS_CONST_CAST(float*, a->position), e1);
            glm_vec3_sub(ECS_CONST_CAST(float*, c->position),
                ECS_CONST_CAST(float*, a->position), e2);
            glm_vec3_cross(e1, e2, face);
            test_assert(glm_vec3_dot(face, ECS_CONST_CAST(float*, a->normal)) > 0.0f);
            float u1 = b->uv[0] - a->uv[0], v1 = b->uv[1] - a->uv[1];
            float u2 = c->uv[0] - a->uv[0], v2 = c->uv[1] - a->uv[1];
            float det = u1 * v2 - u2 * v1;
            test_assert(fabsf(det) > 1e-8f);
            glm_vec3_scale(e1, v2 / det, du);
            glm_vec3_muladds(e2, -v1 / det, du);
            glm_vec3_scale(e2, u1 / det, dv);
            glm_vec3_muladds(e1, -u2 / det, dv);
            glm_vec3_cross(du, dv, cross);
            test_assert(glm_vec3_dot(cross, face) < 0.0f);
            faces ++;
        }
    }

    test_int(faces, 2 * (n - 1));

    ecs_fini(world);
}

void Stairs_cache_key(void) {
    // renderer/meshes
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);

    ecs_entity_t a = ecs_new(world);
    ecs_entity_t b = ecs_new(world);
    ecs_entity_t c = ecs_new(world);
    ecs_entity_t d = ecs_new(world);
    ecs_set(world, a, Stairs, { .x = 1, .y = 1, .z = 1, .steps = 6 });
    ecs_set(world, b, Stairs, { .x = 4, .y = 0.5f, .z = 9, .steps = 6 });
    ecs_set(world, c, Stairs, { .x = 1, .y = 1, .z = 1, .steps = 7 });
    ecs_set(world, d, Stairs, { .x = 1, .y = 1, .z = 1, .steps = 6, .soffit = true });
    uint32_t mesh = ecs_get(world, a, ShapeMesh)->mesh;
    test_uint(ecs_get(world, b, ShapeMesh)->mesh, mesh);
    test_assert(ecs_get(world, c, ShapeMesh)->mesh != mesh);
    test_assert(ecs_get(world, d, ShapeMesh)->mesh != mesh);

    ecs_entity_t one = ecs_new(world);
    ecs_entity_t one_soffit = ecs_new(world);
    ecs_set(world, one, Stairs, { .x = 1, .y = 1, .z = 1, .steps = 1 });
    ecs_set(world, one_soffit, Stairs, { .x = 1, .y = 1, .z = 1, .steps = 1, .soffit = true });
    test_uint(ecs_get(world, one, ShapeMesh)->mesh, ecs_get(world, one_soffit, ShapeMesh)->mesh);

    ecs_set(world, a, Stairs, { .x = 1, .y = 1, .z = 1, .steps = 7 });
    test_uint(ecs_get(world, a, ShapeMesh)->mesh, ecs_get(world, c, ShapeMesh)->mesh);

    ecs_fini(world);
}
