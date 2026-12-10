/**
 * @file Arch.c
 * @brief Arch mesh: a block with an opening, whose curve stays round in the units of the shape.
 */

#include <box.h>
#include <bake_test.h>
#include <math.h>
#include "mesh_cache.h"
#include "lod_keys.h"

void Arch_defaults(void) {
    // renderer/meshes
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);

    ecs_entity_t e = ecs_new(world);
    ecs_add(world, e, Arch);
    const Arch *v = ecs_get(world, e, Arch);
    test_assert(v != NULL);
    test_flt(v->opening, 0.5f);
    test_flt(v->spring, 0.5f);
    test_flt(v->sill, 0.0f);
    test_int(v->style, ArchRound);
    test_int(v->segments, 16);

    test_assert(ecs_script_run(world, "arch",
        "using box.geometry\n"
        "gate { Arch: {2, 2.5, 0.6, style: ArchPointed} }\n", NULL) == 0);
    ecs_entity_t gate = ecs_lookup(world, "gate");
    v = ecs_get(world, gate, Arch);
    test_assert(v != NULL);
    test_flt(v->x, 2.0f);
    test_flt(v->y, 2.5f);
    test_flt(v->z, 0.6f);
    test_flt(v->opening, 0.5f);
    test_flt(v->spring, 0.5f);
    test_int(v->style, ArchPointed);
    test_int(v->segments, 16);
    const ShapeMesh *sm = ecs_get(world, gate, ShapeMesh);
    test_assert(sm != NULL);
    test_assert(sm->mesh != 0);

    ecs_fini(world);
}

void Arch_size(void) {
    // renderer/meshes
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    box_mesh_cache_t *cache = box_mesh_cache_of(world);
    Arch shapes[] = {
        { .x = 2, .y = 2.5f, .z = 0.6f, .opening = 0.6f, .spring = 0.5f, .segments = 16 },
        { .x = 2, .y = 3, .z = 0.6f, .opening = 0.55f, .spring = 0.45f,
            .style = ArchPointed, .segments = 12 },
        { .x = 2, .y = 2.5f, .z = 0.4f, .opening = 0.4f, .spring = 0.6f, .sill = 0.35f,
            .segments = 8 },
        { .x = 2, .y = 2.5f, .z = 0.4f, .opening = 0.45f, .spring = 0.7f, .style = ArchFlat },
        { .x = 5, .y = 1.5f, .z = 1.2f, .opening = 0.7f, .spring = 0.05f, .segments = 24 },
        { .x = 3, .y = 2, .z = 1, .opening = 0, .spring = 0.5f, .segments = 16 }
    };

    for (int32_t s = 0; s < (int32_t)(sizeof(shapes) / sizeof(shapes[0])); s ++) {
        ecs_entity_t e = ecs_new(world);
        ecs_set_ptr(world, e, Arch, &shapes[s]);
        const ShapeMesh *sm = ecs_get(world, e, ShapeMesh);
        test_assert(sm != NULL);
        const box_mesh_t *mesh = box_mesh_cache_get(cache, sm->mesh);
        test_assert(mesh != NULL);
        test_assert(mesh->index_count > 0);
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
    }

    ecs_fini(world);
}

void Arch_counts(void) {
    // renderer/meshes
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    box_mesh_cache_t *cache = box_mesh_cache_of(world);
    struct { Arch value; int32_t vertices; int32_t indices; } shapes[] = {
        { { .x = 2, .y = 2.5f, .z = 1, .opening = 0.5f, .spring = 0.5f, .segments = 16 },
            8 * 16 + 52, 3 * (8 * 16 + 36) },
        { { .x = 2, .y = 2.5f, .z = 1, .opening = 0.5f, .spring = 0.5f, .sill = 0.2f,
            .segments = 16 }, 8 * 16 + 60, 3 * (8 * 16 + 48) },
        { { .x = 2, .y = 2.5f, .z = 1, .opening = 0.5f, .spring = 0.5f, .style = ArchPointed,
            .segments = 16 }, 8 * 16 + 54, 3 * (8 * 16 + 36) },
        { { .x = 2, .y = 2.5f, .z = 1, .opening = 0.5f, .spring = 0.5f, .style = ArchPointed,
            .segments = 15 }, 8 * 16 + 54, 3 * (8 * 16 + 36) },
        { { .x = 2, .y = 2.5f, .z = 1, .opening = 0.5f, .spring = 0.5f, .style = ArchFlat,
            .segments = 16 }, 64, 3 * 44 },
        { { .x = 2, .y = 2.5f, .z = 1, .opening = 0, .spring = 0.5f, .segments = 16 }, 24, 36 }
    };

    for (int32_t s = 0; s < (int32_t)(sizeof(shapes) / sizeof(shapes[0])); s ++) {
        ecs_entity_t e = ecs_new(world);
        ecs_set_ptr(world, e, Arch, &shapes[s].value);
        const box_mesh_t *mesh = box_mesh_cache_get(cache, ecs_get(world, e, ShapeMesh)->mesh);
        test_assert(mesh != NULL);
        test_int(mesh->vertex_count, shapes[s].vertices);
        test_int(mesh->index_count, shapes[s].indices);
    }

    ecs_fini(world);
}

void Arch_round_in_world(void) {
    // renderer/meshes
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    box_mesh_cache_t *cache = box_mesh_cache_of(world);
    Arch shapes[] = {
        { .x = 4, .y = 2, .z = 1, .opening = 0.5f, .spring = 0.25f, .segments = 16 },
        { .x = 1, .y = 3, .z = 0.5f, .opening = 0.6f, .spring = 0.5f, .segments = 9 },
        { .x = 2, .y = 2, .z = 2, .opening = 0.5f, .spring = 0.3f, .sill = 0.1f, .segments = 4 }
    };

    for (int32_t s = 0; s < (int32_t)(sizeof(shapes) / sizeof(shapes[0])); s ++) {
        ecs_entity_t e = ecs_new(world);
        ecs_set_ptr(world, e, Arch, &shapes[s]);
        const ShapeMesh *sm = ecs_get(world, e, ShapeMesh);
        const box_mesh_t *mesh = box_mesh_cache_get(cache, sm->mesh);
        test_assert(mesh != NULL);
        float radius = 0.5f * shapes[s].opening * shapes[s].x;
        vec3 center = { 0.0f, (shapes[s].spring - 0.5f) * shapes[s].y, 0.0f };
        int32_t curved = 0;
        for (int32_t i = 0; i < mesh->vertex_count; i ++) {
            const box_vertex_t *v = &mesh->vertices[i];
            vec3 p, n, to;
            glm_vec3_mul(ECS_CONST_CAST(float*, v->position), ECS_CONST_CAST(float*, sm->scale),
                p);
            glm_vec3_div(ECS_CONST_CAST(float*, v->normal), ECS_CONST_CAST(float*, sm->scale),
                n);
            glm_vec3_normalize(n);
            if (fabsf(n[2]) > 1e-4f || p[1] < center[1] + 1e-4f) {
                continue;
            }

            if (fabsf(n[1]) > 0.9999f && fabsf(p[1] - 0.5f * shapes[s].y) < 1e-4f) {
                continue;
            }

            if (fabsf(n[0]) > 0.9999f && fabsf(fabsf(p[0]) - 0.5f * shapes[s].x) < 1e-4f) {
                continue;
            }

            glm_vec3_sub(center, p, to);
            to[2] = 0.0f;
            test_assert(fabsf(glm_vec3_norm(to) - radius) < 1e-3f * radius + 1e-3f);
            glm_vec3_normalize(to);
            test_assert(glm_vec3_dot(to, n) > 0.9999f);
            curved ++;
        }

        test_int(curved, 2 * (shapes[s].segments - 1));
    }

    ecs_fini(world);
}

void Arch_pointed(void) {
    // renderer/meshes
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    box_mesh_cache_t *cache = box_mesh_cache_of(world);

    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Arch, { .x = 3, .y = 4, .z = 1, .opening = 0.5f, .spring = 0.4f,
        .style = ArchPointed, .segments = 12 });
    const ShapeMesh *sm = ecs_get(world, e, ShapeMesh);
    const box_mesh_t *mesh = box_mesh_cache_get(cache, sm->mesh);
    test_assert(mesh != NULL);
    float width = 0.5f * 3.0f, spring = (0.4f - 0.5f) * 4.0f;
    float crown = spring + width * sqrtf(3.0f) * 0.5f;
    int32_t apex = 0, curved = 0;
    for (int32_t i = 0; i < mesh->vertex_count; i ++) {
        const box_vertex_t *v = &mesh->vertices[i];
        vec3 p, n;
        glm_vec3_mul(ECS_CONST_CAST(float*, v->position), ECS_CONST_CAST(float*, sm->scale), p);
        glm_vec3_div(ECS_CONST_CAST(float*, v->normal), ECS_CONST_CAST(float*, sm->scale), n);
        glm_vec3_normalize(n);
        if (fabsf(n[2]) > 1e-4f || p[1] < spring + 1e-4f || fabsf(n[0]) > 0.9999f ||
            n[1] > 0.0f)
        {
            continue;
        }

        float cx = n[0] > 0.0f ? 0.5f * width : -0.5f * width;
        float dx = p[0] - cx, dy = p[1] - spring;
        test_assert(fabsf(sqrtf(dx * dx + dy * dy) - width) < 1e-3f);
        test_assert(n[0] * p[0] < 1e-4f);
        test_assert(fabsf(n[0] * dx + n[1] * dy + width) < 1e-3f);
        if (fabsf(p[0]) < 1e-5f) {
            test_assert(fabsf(p[1] - crown) < 1e-3f);
            apex ++;
        }

        curved ++;
    }

    test_int(apex, 4);
    test_int(curved, 24);

    ecs_fini(world);
}

void Arch_flat(void) {
    // renderer/meshes
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    box_mesh_cache_t *cache = box_mesh_cache_of(world);

    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Arch, { .x = 2, .y = 2, .z = 1, .opening = 0.5f, .spring = 0.75f,
        .sill = 0.25f, .style = ArchFlat, .segments = 16 });
    const box_mesh_t *mesh = box_mesh_cache_get(cache, ecs_get(world, e, ShapeMesh)->mesh);
    test_assert(mesh != NULL);
    for (int32_t i = 0; i < mesh->vertex_count; i ++) {
        const box_vertex_t *v = &mesh->vertices[i];
        int32_t axes = 0;
        for (int32_t k = 0; k < 3; k ++) {
            axes += fabsf(fabsf(v->normal[k]) - 1.0f) < 1e-6f;
        }

        test_int(axes, 1);
    }

    int32_t lintel = 0, sill = 0, jambs = 0;
    for (int32_t t = 0; t < mesh->index_count; t += 3) {
        const box_vertex_t *a = &mesh->vertices[mesh->indices[t]];
        const box_vertex_t *b = &mesh->vertices[mesh->indices[t + 1]];
        const box_vertex_t *c = &mesh->vertices[mesh->indices[t + 2]];
        float y = (a->position[1] + b->position[1] + c->position[1]) / 3.0f;
        float x = (a->position[0] + b->position[0] + c->position[0]) / 3.0f;
        if (a->normal[1] < -0.5f && fabsf(y - 0.25f) < 1e-4f) {
            lintel ++;
        } else if (a->normal[1] > 0.5f && fabsf(y + 0.25f) < 1e-4f) {
            sill ++;
        } else if (fabsf(a->normal[0]) > 0.5f && fabsf(fabsf(x) - 0.25f) < 1e-4f) {
            test_assert(a->normal[0] * x < 0.0f);
            jambs ++;
        }
    }

    test_int(lintel, 2);
    test_int(sill, 2);
    test_int(jambs, 4);

    ecs_fini(world);
}

void Arch_clamped(void) {
    // renderer/meshes
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    box_mesh_cache_t *cache = box_mesh_cache_of(world);
    Arch shapes[] = {
        { .x = 1, .y = 1, .z = 1, .opening = 2, .spring = 2, .sill = -1, .segments = 8 },
        { .x = 4, .y = 1, .z = 1, .opening = 0.9f, .spring = 0.8f, .segments = 8 },
        { .x = 4, .y = 1, .z = 1, .opening = 0.9f, .spring = 0.8f, .sill = 0.5f,
            .style = ArchPointed, .segments = 8 },
        { .x = 1, .y = 1, .z = 1, .opening = NAN, .spring = NAN, .sill = NAN, .segments = 8 },
        { .x = 0.01f, .y = 10, .z = 1, .opening = 0.9f, .spring = 0.99f, .segments = 8 }
    };

    for (int32_t s = 0; s < (int32_t)(sizeof(shapes) / sizeof(shapes[0])); s ++) {
        ecs_entity_t e = ecs_new(world);
        ecs_set_ptr(world, e, Arch, &shapes[s]);
        const ShapeMesh *sm = ecs_get(world, e, ShapeMesh);
        const box_mesh_t *mesh = box_mesh_cache_get(cache, sm->mesh);
        test_assert(mesh != NULL);
        test_assert(mesh->index_count > 0);
        for (int32_t i = 0; i < mesh->vertex_count; i ++) {
            const box_vertex_t *v = &mesh->vertices[i];
            for (int32_t k = 0; k < 3; k ++) {
                test_assert(isfinite(v->position[k]) && isfinite(v->normal[k]));
                test_assert(fabsf(v->position[k]) <= 0.5f);
            }

            bool inner = fabsf(v->normal[2]) < 1e-4f && fabsf(v->position[0]) < 0.5f &&
                fabsf(v->position[1]) < 0.5f;
            if (inner) {
                test_assert(v->position[1] < 0.5f - 1.0f / 512.0f);
                test_assert(fabsf(v->position[0]) < 0.5f - 1.0f / 512.0f);
            }
        }
    }

    ecs_fini(world);
}

void Arch_spring_drops(void) {
    // renderer/meshes
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    box_mesh_cache_t *cache = box_mesh_cache_of(world);

    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Arch, { .x = 2, .y = 2, .z = 1, .opening = 0.5f, .spring = 0.9f,
        .segments = 8 });
    const ShapeMesh *sm = ecs_get(world, e, ShapeMesh);
    const box_mesh_t *mesh = box_mesh_cache_get(cache, sm->mesh);
    test_assert(mesh != NULL);
    float crown = -1.0f;
    for (int32_t i = 0; i < mesh->vertex_count; i ++) {
        const box_vertex_t *v = &mesh->vertices[i];
        if (fabsf(v->normal[2]) < 1e-4f && v->normal[1] < -0.9999f &&
            v->position[1] > -0.5f + 1e-4f)
        {
            crown = v->position[1];
        }
    }

    float m = 1.0f / 256.0f;
    test_assert(fabsf(crown - (0.5f - m)) < 1e-3f);

    ecs_entity_t narrow = ecs_new(world);
    ecs_set(world, narrow, Arch, { .x = 8, .y = 1, .z = 1, .opening = 0.9f, .spring = 0.5f,
        .sill = 0.5f, .segments = 8 });
    sm = ecs_get(world, narrow, ShapeMesh);
    mesh = box_mesh_cache_get(cache, sm->mesh);
    test_assert(mesh != NULL);
    float half = 0.0f;
    crown = -1.0f;
    for (int32_t i = 0; i < mesh->vertex_count; i ++) {
        const box_vertex_t *v = &mesh->vertices[i];
        if (fabsf(v->normal[2]) < 1e-4f && v->normal[0] > 0.9999f &&
            v->position[0] < 0.5f - 1e-4f)
        {
            half = -v->position[0];
        }

        if (fabsf(v->normal[2]) < 1e-4f && v->normal[1] < -0.9999f &&
            v->position[1] > -0.5f + 1e-4f)
        {
            crown = v->position[1];
        }
    }

    float radius = half * 8.0f;
    float spring = 0.0f + m;
    test_assert(half > 0.0f && half < 0.45f);
    test_assert(fabsf(crown - (0.5f - m)) < 1e-3f);
    test_assert(fabsf((crown - spring) * 1.0f - radius) < 2e-3f);

    ecs_fini(world);
}

void Arch_cache_key(void) {
    // renderer/meshes
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    ecs_entity_t e[8];
    Arch values[8] = {
        { .x = 2, .y = 2.5f, .z = 0.6f, .opening = 0.6f, .spring = 0.5f, .segments = 16 },
        { .x = 2, .y = 2.5f, .z = 3, .opening = 0.6f, .spring = 0.5f, .segments = 16 },
        { .x = 4, .y = 5, .z = 1, .opening = 0.6f, .spring = 0.5f, .segments = 16 },
        { .x = 2, .y = 3, .z = 0.6f, .opening = 0.6f, .spring = 0.5f, .segments = 16 },
        { .x = 2, .y = 2.5f, .z = 0.6f, .opening = 0.6f, .spring = 0.5f, .segments = 8 },
        { .x = 2, .y = 2.5f, .z = 0.6f, .opening = 0.6f, .spring = 0.5f,
            .style = ArchPointed, .segments = 16 },
        { .x = 2, .y = 2.5f, .z = 0.6f, .opening = 0.6f, .spring = 0.5f, .sill = 0.1f,
            .segments = 16 },
        { .x = 2, .y = 2.5f, .z = 0.6f, .opening = 0.60001f, .spring = 0.5f, .segments = 16 }
    };

    for (int32_t i = 0; i < 8; i ++) {
        e[i] = ecs_new(world);
        ecs_set_ptr(world, e[i], Arch, &values[i]);
    }

    uint32_t mesh = ecs_get(world, e[0], ShapeMesh)->mesh;
    test_uint(ecs_get(world, e[1], ShapeMesh)->mesh, mesh);
    test_uint(ecs_get(world, e[2], ShapeMesh)->mesh, mesh);
    test_assert(ecs_get(world, e[3], ShapeMesh)->mesh != mesh);
    test_assert(ecs_get(world, e[4], ShapeMesh)->mesh != mesh);
    test_assert(ecs_get(world, e[5], ShapeMesh)->mesh != mesh);
    test_assert(ecs_get(world, e[6], ShapeMesh)->mesh != mesh);
    test_uint(ecs_get(world, e[7], ShapeMesh)->mesh, mesh);

    ecs_entity_t solid = ecs_new(world);
    ecs_set(world, solid, Arch, { .x = 1, .y = 1, .z = 1, .opening = 0, .segments = 16 });
    ecs_entity_t other = ecs_new(world);
    ecs_set(world, other, Arch, { .x = 3, .y = 1, .z = 1, .opening = 0, .spring = 0.2f,
        .style = ArchPointed, .segments = 5 });
    test_uint(ecs_get(world, solid, ShapeMesh)->mesh, ecs_get(world, other, ShapeMesh)->mesh);

    ecs_fini(world);
}

void Arch_lod(void) {
    // renderer/meshes
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);

    ecs_entity_t round = ecs_new(world);
    ecs_set(world, round, Arch, { .x = 2, .y = 2.5f, .z = 1, .opening = 0.5f, .spring = 0.5f,
        .segments = 16 });
    test_int(lod_key(world, round, 0)->i[0], 16);
    test_int(lod_key(world, round, 1)->i[0], 8);
    test_int(lod_key(world, round, 2)->i[0], 4);
    test_int(lod_key(world, round, 3)->i[0], 4);
    lod_test_fewer_indices(world, round, 1);

    ecs_entity_t pointed = ecs_new(world);
    ecs_set(world, pointed, Arch, { .x = 2, .y = 2.5f, .z = 1, .opening = 0.5f, .spring = 0.5f,
        .style = ArchPointed, .segments = 16 });
    test_int(lod_key(world, pointed, 0)->i[0], 16);
    test_int(lod_key(world, pointed, 1)->i[0], 8);
    test_int(lod_key(world, pointed, 2)->i[0], 4);
    test_int(lod_key(world, pointed, 3)->i[0], 4);
    lod_test_fewer_indices(world, pointed, 1);

    ecs_entity_t flat = ecs_new(world);
    ecs_set(world, flat, Arch, { .x = 2, .y = 2.5f, .z = 1, .opening = 0.5f, .spring = 0.5f,
        .style = ArchFlat, .segments = 16 });
    test_uint(lod_mesh(world, flat, 1), lod_mesh(world, flat, 0));

    ecs_fini(world);
}

void Arch_uv_continuous(void) {
    // renderer/meshes
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    box_mesh_cache_t *cache = box_mesh_cache_of(world);

    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Arch, { .x = 2, .y = 2, .z = 1, .opening = 0.5f, .spring = 0.5f,
        .segments = 16 });
    const box_mesh_t *mesh = box_mesh_cache_get(cache, ecs_get(world, e, ShapeMesh)->mesh);
    test_assert(mesh != NULL);
    int32_t checked = 0;
    for (int32_t t = 0; t < mesh->index_count; t += 3) {
        const box_vertex_t *v[3];
        bool inner = true;
        for (int32_t k = 0; k < 3; k ++) {
            v[k] = &mesh->vertices[mesh->indices[t + k]];
            inner = inner && fabsf(v[k]->normal[2]) < 1e-4f &&
                fabsf(v[k]->position[0]) < 0.5f - 1e-4f && v[k]->position[1] < 0.5f - 1e-4f &&
                v[k]->position[1] > -0.5f + 1e-4f;
        }

        if (!inner) {
            continue;
        }

        vec3 e1, e2, face, du, dv;
        glm_vec3_sub(ECS_CONST_CAST(float*, v[1]->position),
            ECS_CONST_CAST(float*, v[0]->position), e1);
        glm_vec3_sub(ECS_CONST_CAST(float*, v[2]->position),
            ECS_CONST_CAST(float*, v[0]->position), e2);
        glm_vec3_cross(e1, e2, face);
        float u1 = v[1]->uv[0] - v[0]->uv[0], v1 = v[1]->uv[1] - v[0]->uv[1];
        float u2 = v[2]->uv[0] - v[0]->uv[0], v2 = v[2]->uv[1] - v[0]->uv[1];
        float det = u1 * v2 - u2 * v1;
        test_assert(fabsf(det) > 1e-8f);
        glm_vec3_scale(e1, v2 / det, du);
        glm_vec3_muladds(e2, -v1 / det, du);
        glm_vec3_scale(e2, u1 / det, dv);
        glm_vec3_muladds(e1, -u2 / det, dv);
        vec3 cross;
        glm_vec3_cross(du, dv, cross);
        test_assert(glm_vec3_dot(cross, face) < 0.0f);
        test_assert(du[2] < 0.0f);
        checked ++;
    }

    test_int(checked, 2 * 16);

    ecs_fini(world);
}

void Arch_inner_length(void) {
    // renderer/meshes
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    Arch arch = { .x = 4, .y = 3, .z = 1, .opening = 0.5f, .spring = 0.5f, .segments = 16 };
    ArchOpening o;
    test_assert(box_arch_opening(&arch, &o));
    float r = 0.5f * o.x, rise = o.y - 1.5f, curve = 0.0f;
    for (int32_t j = 1; j <= 16; j ++) {
        float a0 = GLM_PIf * (float)(j - 1) / 16.0f, a1 = GLM_PIf * (float)j / 16.0f;
        curve += hypotf(r * (cosf(a1) - cosf(a0)), rise * (sinf(a1) - sinf(a0)));
    }

    bool loop = true;
    float length = box_arch_inner_length(&arch, (vec3){ 1, 1, 1 }, &loop);
    test_assert(!loop);
    test_assert(fabsf(length - (3.0f + curve)) < 1e-3f);

    test_assert(fabsf(box_arch_inner_length(&arch, (vec3){ 2, 2, 5 }, &loop) - 2.0f * length) <
        1e-3f);
    float stretched = box_arch_inner_length(&arch, (vec3){ 1, 2, 1 }, &loop);
    test_assert(stretched > length + 2.9f);

    arch.sill = 0.2f;
    length = box_arch_inner_length(&arch, (vec3){ 1, 1, 1 }, &loop);
    test_assert(loop);
    test_assert(fabsf(length - (2.0f * 0.9f + curve + o.x)) < 1e-3f);

    arch.opening = 0;
    test_flt(box_arch_inner_length(&arch, (vec3){ 1, 1, 1 }, &loop), 0);
    test_assert(!loop);

    ecs_fini(world);
}

void Arch_fit_faces(void) {
    // renderer/meshes
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    box_mesh_cache_t *cache = box_mesh_cache_of(world);
    uint8_t sides = BOX_TEXTURE_FIT_POS_X | BOX_TEXTURE_FIT_NEG_X | BOX_TEXTURE_FIT_POS_Y |
        BOX_TEXTURE_FIT_NEG_Y | BOX_TEXTURE_FIT_POS_Z | BOX_TEXTURE_FIT_NEG_Z;
    Arch shapes[] = {
        { .x = 4, .y = 3, .z = 1, .opening = 0.5f, .spring = 0.5f, .segments = 16 },
        { .x = 4, .y = 3, .z = 1, .opening = 0.5f, .spring = 0.5f, .sill = 0.25f,
            .segments = 16 },
        { .x = 2.6f, .y = 3, .z = 0.8f, .opening = 0.55f, .spring = 0.35f,
            .style = ArchPointed, .segments = 12 },
        { .x = 2.6f, .y = 3, .z = 0.8f, .opening = 0.55f, .spring = 0.35f, .sill = 0.1f,
            .style = ArchPointed, .segments = 12 },
        { .x = 3, .y = 2, .z = 0.5f, .opening = 0.4f, .spring = 0.6f, .style = ArchFlat },
        { .x = 3, .y = 2, .z = 0.5f, .opening = 0.4f, .spring = 0.6f, .sill = 0.3f,
            .style = ArchFlat },
        { .x = 1, .y = 4, .z = 1, .opening = 0.95f, .spring = 0.9f, .segments = 7 }
    };

    for (int32_t s = 0; s < (int32_t)(sizeof(shapes) / sizeof(shapes[0])); s ++) {
        ecs_entity_t e = ecs_new(world);
        ecs_set_ptr(world, e, Arch, &shapes[s]);
        for (int32_t level = 0; level < 3; level ++) {
            const box_mesh_t *mesh = box_mesh_cache_get(cache, lod_mesh(world, e, level));
            test_assert(mesh != NULL);
            bool *bounds = ecs_os_calloc_n(bool, mesh->vertex_count);
            float v_min = 1, v_max = 0;
            int32_t inner = 0;
            for (int32_t i = 0; i < mesh->vertex_count; i ++) {
                const box_vertex_t *v = &mesh->vertices[i];
                vec3 a = { fabsf(v->normal[0]), fabsf(v->normal[1]), fabsf(v->normal[2]) };
                int32_t axis = a[1] >= glm_max(a[0], a[2]) ? 1 : (a[0] >= a[2] ? 0 : 2);
                bool negative = v->normal[axis] < 0.0f;
                int32_t side = 2 * axis + (negative ? 1 : 0);
                bounds[i] = (sides & (1u << side)) && a[axis] > 0.9999f &&
                    fabsf(v->position[axis] - (negative ? -0.5f : 0.5f)) < 1e-4f;
                if (!bounds[i]) {
                    test_assert(fabsf(v->normal[2]) < 1e-6f);
                    test_assert(fabsf(v->uv[0] - (0.5f - v->position[2])) < 1e-6f);
                    v_min = glm_min(v_min, v->uv[1]);
                    v_max = glm_max(v_max, v->uv[1]);
                    inner ++;
                }
            }

            test_assert(inner > 0);
            test_assert(v_min < 1e-6f);
            test_assert(v_max > 1.0f - 1e-6f);
            for (int32_t t = 0; t < mesh->index_count; t += 3) {
                bool b = bounds[mesh->indices[t]];
                test_bool(bounds[mesh->indices[t + 1]], b);
                test_bool(bounds[mesh->indices[t + 2]], b);
            }

            ecs_os_free(bounds);
        }
    }

    ecs_fini(world);
}
