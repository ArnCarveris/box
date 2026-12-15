/**
 * @file ArchPanel.c
 * @brief ArchPanel mesh: the solid outline of the opening of an Arch, and the slices of it that
 * make the leaves of a door.
 */

#include <box.h>
#include <bake_test.h>
#include <math.h>
#include "mesh_cache.h"
#include "lod_keys.h"

void ArchPanel_defaults(void) {
    // renderer/meshes
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);

    ecs_entity_t e = ecs_new(world);
    ecs_add(world, e, ArchPanel);
    const ArchPanel *v = ecs_get(world, e, ArchPanel);
    test_assert(v != NULL);
    test_flt(v->start, 0.0f);
    test_flt(v->end, 1.0f);
    test_int(v->style, ArchRound);
    test_int(v->segments, 16);

    test_assert(ecs_script_run(world, "panel",
        "using box.geometry\n"
        "leaf { ArchPanel: {1.2, 1.85, 0.1, start: 0.5, style: ArchPointed} }\n", NULL) == 0);
    ecs_entity_t leaf = ecs_lookup(world, "leaf");
    v = ecs_get(world, leaf, ArchPanel);
    test_assert(v != NULL);
    test_flt(v->x, 1.2f);
    test_flt(v->y, 1.85f);
    test_flt(v->z, 0.1f);
    test_flt(v->start, 0.5f);
    test_flt(v->end, 1.0f);
    test_int(v->style, ArchPointed);
    test_int(v->segments, 16);
    const ShapeMesh *sm = ecs_get(world, leaf, ShapeMesh);
    test_assert(sm != NULL);
    test_assert(sm->mesh != 0);

    ecs_fini(world);
}

void ArchPanel_size(void) {
    // renderer/meshes
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    box_mesh_cache_t *cache = box_mesh_cache_of(world);
    ArchPanel shapes[] = {
        { .x = 1.2f, .y = 1.85f, .z = 0.1f, .end = 1, .segments = 16 },
        { .x = 1.2f, .y = 1.85f, .z = 0.1f, .end = 0.5f, .segments = 16 },
        { .x = 1.2f, .y = 1.85f, .z = 0.1f, .start = 0.5f, .end = 1, .segments = 16 },
        { .x = 1.1f, .y = 2.4f, .z = 0.2f, .start = 0.25f, .end = 0.75f,
            .style = ArchPointed, .segments = 12 },
        { .x = 0.9f, .y = 1.5f, .z = 0.05f, .start = 0.1f, .end = 0.3f, .style = ArchFlat },
        { .x = 4, .y = 1, .z = 0.2f, .end = 1, .segments = 8 }
    };

    for (int32_t s = 0; s < (int32_t)(sizeof(shapes) / sizeof(shapes[0])); s ++) {
        ecs_entity_t e = ecs_new(world);
        ecs_set_ptr(world, e, ArchPanel, &shapes[s]);
        const ShapeMesh *sm = ecs_get(world, e, ShapeMesh);
        test_assert(sm != NULL);
        const box_mesh_t *mesh = box_mesh_cache_get(cache, sm->mesh);
        test_assert(mesh != NULL);
        test_assert(mesh->index_count > 0);
        test_flt(sm->scale[0], shapes[s].x);
        test_flt(sm->scale[1], shapes[s].y);
        test_flt(sm->scale[2], shapes[s].z);
        test_assert(fabsf(mesh->min[0] - (shapes[s].start - 0.5f)) < 1e-3f);
        test_assert(fabsf(mesh->max[0] - (shapes[s].end - 0.5f)) < 1e-3f);
        test_assert(fabsf(mesh->min[1] + 0.5f) < 1e-6f);
        test_assert(mesh->max[1] <= 0.5f + 1e-6f);
        test_assert(fabsf(mesh->min[2] + 0.5f) < 1e-6f);
        test_assert(fabsf(mesh->max[2] - 0.5f) < 1e-6f);
        bool center = shapes[s].start <= 0.5f && shapes[s].end >= 0.5f;
        if (center) {
            test_assert(fabsf(mesh->max[1] - 0.5f) < 1e-6f);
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

void ArchPanel_counts(void) {
    // renderer/meshes
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    box_mesh_cache_t *cache = box_mesh_cache_of(world);
    struct { ArchPanel value; int32_t vertices; int32_t indices; } shapes[] = {
        { { .x = 1.2f, .y = 1.85f, .z = 0.1f, .end = 1, .segments = 16 },
            4 * 16 + 16, 12 * 16 + 24 },
        { { .x = 1.2f, .y = 1.85f, .z = 0.1f, .end = 0.5f, .segments = 16 }, 50, 120 },
        { { .x = 1.2f, .y = 1.85f, .z = 0.1f, .start = 0.5f, .end = 1, .segments = 16 },
            50, 120 },
        { { .x = 1.2f, .y = 2.5f, .z = 0.1f, .end = 1, .style = ArchPointed, .segments = 16 },
            82, 216 },
        { { .x = 1.2f, .y = 2.5f, .z = 0.1f, .end = 1, .style = ArchPointed, .segments = 15 },
            82, 216 },
        { { .x = 1.2f, .y = 1.85f, .z = 0.1f, .end = 1, .style = ArchFlat, .segments = 16 },
            24, 36 },
        { { .x = 1.2f, .y = 1.85f, .z = 0.1f, .start = 0.2f, .end = 0.4f, .style = ArchFlat },
            24, 36 }
    };

    for (int32_t s = 0; s < (int32_t)(sizeof(shapes) / sizeof(shapes[0])); s ++) {
        ecs_entity_t e = ecs_new(world);
        ecs_set_ptr(world, e, ArchPanel, &shapes[s].value);
        const box_mesh_t *mesh = box_mesh_cache_get(cache, ecs_get(world, e, ShapeMesh)->mesh);
        test_assert(mesh != NULL);
        test_int(mesh->vertex_count, shapes[s].vertices);
        test_int(mesh->index_count, shapes[s].indices);
    }

    ecs_fini(world);
}

void ArchPanel_opening(void) {
    // renderer/meshes
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    ArchOpening o;
    float m = 1.0f / 256.0f;

    test_bool(box_arch_opening(&(Arch){ .x = 2, .y = 2.5f, .z = 0.6f, .opening = 0.6f,
        .spring = 0.5f, .segments = 16 }, &o), true);
    test_bool(o.valid, true);
    test_assert(fabsf(o.x - 1.2f) < 1e-3f);
    test_assert(fabsf(o.y - 1.85f) < 1e-3f);
    test_assert(fabsf(o.position[0]) < 1e-6f);
    test_assert(fabsf(o.position[1] + 0.325f) < 1e-3f);
    test_assert(fabsf(o.position[2]) < 1e-6f);

    test_bool(box_arch_opening(&(Arch){ .x = 2, .y = 2.5f, .z = 0.6f, .opening = 0.6f,
        .spring = 0.5f, .sill = 0.2f, .segments = 16 }, &o), true);
    test_assert(fabsf(o.x - 1.2f) < 1e-3f);
    test_assert(fabsf(o.y - 1.35f) < 1e-3f);
    test_assert(fabsf(o.position[1] + 0.075f) < 1e-3f);

    test_bool(box_arch_opening(&(Arch){ .x = 3, .y = 4, .z = 1, .opening = 0.5f,
        .spring = 0.4f, .style = ArchPointed, .segments = 12 }, &o), true);
    test_assert(fabsf(o.x - 1.5f) < 1e-3f);
    test_assert(fabsf(o.y - (1.6f + 1.5f * 0.8660254f)) < 1e-3f);

    test_bool(box_arch_opening(&(Arch){ .x = 2, .y = 2, .z = 1, .opening = 0.5f,
        .spring = 0.75f, .sill = 0.25f, .style = ArchFlat }, &o), true);
    test_assert(fabsf(o.x - 1.0f) < 1e-3f);
    test_assert(fabsf(o.y - 1.0f) < 1e-3f);
    test_assert(fabsf(o.position[1]) < 1e-3f);

    test_bool(box_arch_opening(&(Arch){ .x = 4, .y = 1, .z = 1, .opening = 0.9f,
        .spring = 0.8f, .segments = 8 }, &o), true);
    test_assert(o.x < 3.6f);
    test_assert(fabsf(o.y - (0.5f * o.x + m)) < 2e-3f);
    test_assert(fabsf(o.position[1] + 0.5f - 0.5f * o.y) < 1e-3f);

    test_bool(box_arch_opening(&(Arch){ .x = 4, .y = 1, .z = 1, .opening = 0,
        .spring = 0.5f, .segments = 8 }, &o), false);
    test_bool(o.valid, false);
    test_flt(o.x, 0);
    test_flt(o.y, 0);

    test_assert(ecs_script_run(world, "opening",
        "using box.geometry\n"
        "gate { Arch: {2, 2.5, 0.6, opening: 0.6} }\n"
        "wall { Box: {1, 1, 1} }\n", NULL) == 0);
    ecs_value_t v = {0};
    test_assert(ecs_expr_run(world, "box.geometry.arch_opening(gate)", &v, NULL) != NULL);
    test_uint(v.type, ecs_id(ArchOpening));
    const ArchOpening *r = v.ptr;
    test_bool(r->valid, true);
    test_assert(fabsf(r->x - 1.2f) < 1e-3f);
    test_assert(fabsf(r->y - 1.85f) < 1e-3f);
    test_assert(fabsf(r->position[1] + 0.325f) < 1e-3f);
    ecs_ptr_free(world, v.type, v.ptr);

    v = (ecs_value_t){0};
    test_assert(ecs_expr_run(world, "box.geometry.arch_opening(wall)", &v, NULL) != NULL);
    test_bool(((const ArchOpening*)v.ptr)->valid, false);
    ecs_ptr_free(world, v.type, v.ptr);

    ecs_fini(world);
}

void ArchPanel_fits_arch(void) {
    // renderer/meshes
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    box_mesh_cache_t *cache = box_mesh_cache_of(world);
    ArchStyle styles[3] = { ArchRound, ArchPointed, ArchFlat };
    Arch arches[3] = {
        { .x = 4, .y = 5, .z = 1, .opening = 0.5f, .spring = 0.55f, .segments = 16 },
        { .x = 3, .y = 3, .z = 0.6f, .opening = 0.45f, .spring = 0.4f, .sill = 0.2f,
            .segments = 7 },
        { .x = 6, .y = 2, .z = 1, .opening = 0.8f, .spring = 0.7f, .segments = 10 }
    };
    float cuts[4][4] = {
        { 0, 1, 1, 1 }, { 0, 0.5f, 1, 1 }, { 0, 0.3f, 0.65f, 1 }, { 0, 0.5f, 0.5f, 1 }
    };
    int32_t leaves[4] = { 1, 2, 3, 2 };
    float eps = 2e-3f;
    int32_t tested = 0, skipped = 0;

    for (int32_t st = 0; st < 3; st ++) {
        for (int32_t a = 0; a < 3; a ++) {
            for (int32_t c = 0; c < 4; c ++) {
                Arch arch = arches[a];
                arch.style = styles[st];
                ArchOpening o;
                test_bool(box_arch_opening(&arch, &o), true);
                ecs_entity_t shapes[4];
                vec3 at[4] = {{0}};
                int32_t count = 0;
                shapes[count ++] = ecs_new(world);
                ecs_set_ptr(world, shapes[0], Arch, &arch);
                for (int32_t l = 0; l < leaves[c]; l ++) {
                    float lo = cuts[c][l], hi = cuts[c][l + 1];
                    if (c == 3) {
                        lo = l ? 0.5f : 0.0f;
                        hi = l ? 1.0f : 0.5f;
                    }

                    shapes[count] = ecs_new(world);
                    ecs_set(world, shapes[count], ArchPanel, { .x = o.x, .y = o.y, .z = 0.1f,
                        .start = lo, .end = hi, .style = arch.style,
                        .segments = arch.segments });
                    glm_vec3_copy(o.position, at[count]);
                    count ++;
                }

                for (int32_t i = 0; i < 120; i ++) {
                    for (int32_t j = 0; j < 150; j ++) {
                        float px = arch.x * (((float)i + 0.37f) / 120.0f - 0.5f);
                        float py = arch.y * (((float)j + 0.61f) / 150.0f - 0.5f);
                        int32_t covered = 0;
                        bool near = false;
                        for (int32_t sh = 0; sh < count && !near; sh ++) {
                            const ShapeMesh *sm = ecs_get(world, shapes[sh], ShapeMesh);
                            const box_mesh_t *mesh = box_mesh_cache_get(cache, sm->mesh);
                            test_assert(mesh != NULL);
                            for (int32_t t = 0; t < mesh->index_count && !near; t += 3) {
                                vec2 p[3];
                                bool front = true;
                                for (int32_t k = 0; k < 3; k ++) {
                                    const box_vertex_t *v =
                                        &mesh->vertices[mesh->indices[t + k]];
                                    front = front && v->normal[2] > 0.99f;
                                    p[k][0] = v->position[0] * sm->scale[0] + at[sh][0];
                                    p[k][1] = v->position[1] * sm->scale[1] + at[sh][1];
                                }

                                if (!front) {
                                    continue;
                                }

                                float area = (p[1][0] - p[0][0]) * (p[2][1] - p[0][1]) -
                                    (p[2][0] - p[0][0]) * (p[1][1] - p[0][1]);
                                float sign = area < 0.0f ? -1.0f : 1.0f;
                                float lo = 1e30f;
                                for (int32_t k = 0; k < 3; k ++) {
                                    const float *e0 = p[k], *e1 = p[(k + 1) % 3];
                                    float ex = e1[0] - e0[0], ey = e1[1] - e0[1];
                                    float len = sqrtf(ex * ex + ey * ey);
                                    float d = sign * (ex * (py - e0[1]) - ey * (px - e0[0])) /
                                        len;
                                    lo = d < lo ? d : lo;
                                }

                                if (lo > eps) {
                                    covered ++;
                                } else if (lo > -eps) {
                                    near = true;
                                }
                            }
                        }

                        if (near) {
                            skipped ++;
                        } else {
                            if (covered != 1) {
                                printf("style %d arch %d cut %d: (%f, %f) covered %d times\n",
                                    st, a, c, (double)px, (double)py, covered);
                            }

                            test_int(covered, 1);
                            tested ++;
                        }
                    }
                }
            }
        }
    }

    test_assert(skipped < tested / 10);

    ecs_fini(world);
}

void ArchPanel_slices(void) {
    // renderer/meshes
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    box_mesh_cache_t *cache = box_mesh_cache_of(world);
    ArchStyle styles[3] = { ArchRound, ArchPointed, ArchFlat };
    float cuts[5] = { 0, 0.25f, 0.5f, 0.875f, 1 };

    for (int32_t st = 0; st < 3; st ++) {
        float areas[5] = {0};
        float edge_top[5][2] = {{0}};
        for (int32_t c = 0; c < 5; c ++) {
            float lo = c < 4 ? cuts[c] : 0.0f, hi = c < 4 ? cuts[c + 1] : 1.0f;
            ecs_entity_t e = ecs_new(world);
            ecs_set(world, e, ArchPanel, { .x = 2, .y = 3, .z = 0.1f, .start = lo, .end = hi,
                .style = styles[st], .segments = 16 });
            const box_mesh_t *mesh = box_mesh_cache_get(cache,
                ecs_get(world, e, ShapeMesh)->mesh);
            test_assert(mesh != NULL);
            edge_top[c][0] = edge_top[c][1] = -1.0f;
            for (int32_t i = 0; i < mesh->vertex_count; i ++) {
                const box_vertex_t *v = &mesh->vertices[i];
                test_assert(v->position[0] > lo - 0.5f - 1e-5f);
                test_assert(v->position[0] < hi - 0.5f + 1e-5f);
                for (int32_t side = 0; side < 2; side ++) {
                    float x = side ? hi - 0.5f : lo - 0.5f;
                    if (fabsf(v->position[0] - x) < 1e-5f && v->position[1] > edge_top[c][side]) {
                        edge_top[c][side] = v->position[1];
                    }
                }
            }

            for (int32_t t = 0; t < mesh->index_count; t += 3) {
                const box_vertex_t *a = &mesh->vertices[mesh->indices[t]];
                const box_vertex_t *b = &mesh->vertices[mesh->indices[t + 1]];
                const box_vertex_t *d = &mesh->vertices[mesh->indices[t + 2]];
                if (a->normal[2] > 0.99f && b->normal[2] > 0.99f && d->normal[2] > 0.99f) {
                    float cross = (b->position[0] - a->position[0]) *
                        (d->position[1] - a->position[1]) - (d->position[0] - a->position[0]) *
                        (b->position[1] - a->position[1]);
                    test_assert(cross > 0.0f);
                    areas[c] += 0.5f * cross;
                }
            }
        }

        test_assert(fabsf(areas[0] + areas[1] + areas[2] + areas[3] - areas[4]) < 1e-4f);
        for (int32_t c = 0; c < 3; c ++) {
            test_assert(fabsf(edge_top[c][1] - edge_top[c + 1][0]) < 1e-5f);
        }

        test_assert(fabsf(edge_top[0][0] - edge_top[4][0]) < 1e-5f);
        test_assert(fabsf(edge_top[3][1] - edge_top[4][1]) < 1e-5f);
        if (styles[st] != ArchFlat) {
            test_assert(edge_top[1][1] > 0.5f - 1e-5f);
            test_assert(edge_top[0][0] < edge_top[0][1]);
            test_assert(edge_top[3][1] < edge_top[3][0]);
        }
    }

    ecs_fini(world);
}

void ArchPanel_normals(void) {
    // renderer/meshes
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    box_mesh_cache_t *cache = box_mesh_cache_of(world);
    ArchPanel shapes[] = {
        { .x = 2, .y = 3, .z = 0.1f, .end = 1, .segments = 16 },
        { .x = 2, .y = 3, .z = 0.1f, .end = 0.5f, .segments = 16 },
        { .x = 2, .y = 3, .z = 0.1f, .start = 0.3f, .end = 0.9f, .segments = 9 }
    };

    for (int32_t s = 0; s < (int32_t)(sizeof(shapes) / sizeof(shapes[0])); s ++) {
        ecs_entity_t e = ecs_new(world);
        ecs_set_ptr(world, e, ArchPanel, &shapes[s]);
        const ShapeMesh *sm = ecs_get(world, e, ShapeMesh);
        const box_mesh_t *mesh = box_mesh_cache_get(cache, sm->mesh);
        test_assert(mesh != NULL);
        float radius = 0.5f * shapes[s].x;
        vec3 center = { 0.0f, 0.5f * shapes[s].y - radius, 0.0f };
        int32_t curved = 0, caps = 0, sides = 0, bottom = 0;
        for (int32_t i = 0; i < mesh->vertex_count; i ++) {
            const box_vertex_t *v = &mesh->vertices[i];
            vec3 p, n, from;
            glm_vec3_mul(ECS_CONST_CAST(float*, v->position), ECS_CONST_CAST(float*, sm->scale),
                p);
            glm_vec3_div(ECS_CONST_CAST(float*, v->normal), ECS_CONST_CAST(float*, sm->scale),
                n);
            glm_vec3_normalize(n);
            if (fabsf(n[2]) > 0.9999f) {
                test_assert(fabsf(fabsf(v->position[2]) - 0.5f) < 1e-6f);
                test_assert(n[2] * v->position[2] > 0.0f);
                caps ++;
                continue;
            }

            if (n[1] < -0.9999f) {
                test_assert(fabsf(v->position[1] + 0.5f) < 1e-6f);
                bottom ++;
                continue;
            }

            bool edge = fabsf(v->position[0] - (shapes[s].start - 0.5f)) < 1e-3f ||
                fabsf(v->position[0] - (shapes[s].end - 0.5f)) < 1e-3f;
            if (fabsf(n[0]) > 0.9999f && edge) {
                test_assert(n[0] * (v->position[0] + 0.5f - 0.5f *
                    (shapes[s].start + shapes[s].end)) > 0.0f);
                sides ++;
                continue;
            }

            glm_vec3_sub(p, center, from);
            from[2] = 0.0f;
            test_assert(edge || fabsf(glm_vec3_norm(from) - radius) < 1e-3f * radius);
            glm_vec3_normalize(from);
            test_assert(glm_vec3_dot(from, n) > (edge ? 0.99f : 0.9999f));
            curved ++;
        }

        test_assert(curved > 0);
        test_assert(caps > 0);
        test_int(bottom, 4);
        test_assert(sides >= 4);
    }

    ecs_fini(world);
}

void ArchPanel_squashed(void) {
    // renderer/meshes
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    box_mesh_cache_t *cache = box_mesh_cache_of(world);
    ArchPanel shapes[] = {
        { .x = 4, .y = 1, .z = 0.1f, .end = 1, .segments = 8 },
        { .x = 4, .y = 1, .z = 0.1f, .end = 0.5f, .style = ArchPointed, .segments = 8 },
        { .x = 1, .y = 1, .z = 0.1f, .start = NAN, .end = NAN, .segments = 8 },
        { .x = 1, .y = 1, .z = 0.1f, .start = 2, .end = -1, .segments = 0 }
    };

    for (int32_t s = 0; s < (int32_t)(sizeof(shapes) / sizeof(shapes[0])); s ++) {
        ecs_entity_t e = ecs_new(world);
        ecs_set_ptr(world, e, ArchPanel, &shapes[s]);
        const box_mesh_t *mesh = box_mesh_cache_get(cache, ecs_get(world, e, ShapeMesh)->mesh);
        test_assert(mesh != NULL);
        test_assert(mesh->index_count > 0);
        test_assert(fabsf(mesh->min[1] + 0.5f) < 1e-6f);
        if (s < 3) {
            test_assert(fabsf(mesh->max[1] - 0.5f) < 1e-6f);
        } else {
            test_assert(mesh->min[0] > 0.499f);
            test_assert(fabsf(mesh->max[0] - 0.5f) < 1e-6f);
        }

        for (int32_t i = 0; i < mesh->vertex_count; i ++) {
            const box_vertex_t *v = &mesh->vertices[i];
            for (int32_t k = 0; k < 3; k ++) {
                test_assert(isfinite(v->position[k]) && isfinite(v->normal[k]));
                test_assert(fabsf(v->position[k]) <= 0.5f + 1e-6f);
            }
        }
    }

    ecs_fini(world);
}

void ArchPanel_end_before_start(void) {
    // renderer/meshes
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);

    ecs_entity_t whole = ecs_new(world);
    ecs_set(world, whole, ArchPanel, { .x = 1.2f, .y = 1.85f, .z = 0.1f, .end = 1,
        .segments = 16 });
    ecs_entity_t zeroed = ecs_new(world);
    ecs_set(world, zeroed, ArchPanel, { .x = 1.2f, .y = 1.85f, .z = 0.1f, .segments = 16 });
    test_uint(ecs_get(world, zeroed, ShapeMesh)->mesh, ecs_get(world, whole, ShapeMesh)->mesh);

    ecs_entity_t right = ecs_new(world);
    ecs_set(world, right, ArchPanel, { .x = 1.2f, .y = 1.85f, .z = 0.1f, .start = 0.5f,
        .end = 1, .segments = 16 });
    ecs_entity_t before = ecs_new(world);
    ecs_set(world, before, ArchPanel, { .x = 1.2f, .y = 1.85f, .z = 0.1f, .start = 0.5f,
        .end = 0.25f, .segments = 16 });
    test_uint(ecs_get(world, before, ShapeMesh)->mesh, ecs_get(world, right, ShapeMesh)->mesh);

    ecs_fini(world);
}

void ArchPanel_cache_key(void) {
    // renderer/meshes
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    ecs_entity_t e[9];
    ArchPanel values[9] = {
        { .x = 1.2f, .y = 1.85f, .z = 0.1f, .end = 1, .segments = 16 },
        { .x = 1.2f, .y = 1.85f, .z = 3, .end = 1, .segments = 16 },
        { .x = 2.4f, .y = 3.7f, .z = 0.1f, .end = 1, .segments = 16 },
        { .x = 1.2f, .y = 2, .z = 0.1f, .end = 1, .segments = 16 },
        { .x = 1.2f, .y = 1.85f, .z = 0.1f, .end = 1, .segments = 8 },
        { .x = 1.2f, .y = 1.85f, .z = 0.1f, .end = 1, .style = ArchPointed, .segments = 16 },
        { .x = 1.2f, .y = 1.85f, .z = 0.1f, .end = 0.5f, .segments = 16 },
        { .x = 1.2f, .y = 1.85f, .z = 0.1f, .start = 0.1f, .end = 1, .segments = 16 },
        { .x = 1.2f, .y = 1.85f, .z = 0.1f, .end = 1.00001f, .segments = 16 }
    };

    for (int32_t i = 0; i < 9; i ++) {
        e[i] = ecs_new(world);
        ecs_set_ptr(world, e[i], ArchPanel, &values[i]);
    }

    uint32_t mesh = ecs_get(world, e[0], ShapeMesh)->mesh;
    test_uint(ecs_get(world, e[1], ShapeMesh)->mesh, mesh);
    test_uint(ecs_get(world, e[2], ShapeMesh)->mesh, mesh);
    test_assert(ecs_get(world, e[3], ShapeMesh)->mesh != mesh);
    test_assert(ecs_get(world, e[4], ShapeMesh)->mesh != mesh);
    test_assert(ecs_get(world, e[5], ShapeMesh)->mesh != mesh);
    test_assert(ecs_get(world, e[6], ShapeMesh)->mesh != mesh);
    test_assert(ecs_get(world, e[7], ShapeMesh)->mesh != mesh);
    test_uint(ecs_get(world, e[8], ShapeMesh)->mesh, mesh);

    ecs_entity_t flat = ecs_new(world);
    ecs_set(world, flat, ArchPanel, { .x = 1, .y = 1, .z = 1, .end = 1, .style = ArchFlat,
        .segments = 16 });
    ecs_entity_t other = ecs_new(world);
    ecs_set(world, other, ArchPanel, { .x = 2, .y = 2, .z = 1, .end = 1, .style = ArchFlat,
        .segments = 5 });
    test_uint(ecs_get(world, flat, ShapeMesh)->mesh, ecs_get(world, other, ShapeMesh)->mesh);
    ecs_entity_t wide = ecs_new(world);
    ecs_set(world, wide, ArchPanel, { .x = 3, .y = 1, .z = 1, .end = 1, .style = ArchFlat,
        .segments = 16 });
    test_assert(ecs_get(world, wide, ShapeMesh)->mesh != ecs_get(world, flat, ShapeMesh)->mesh);

    ecs_entity_t arch = ecs_new(world);
    ecs_set(world, arch, Arch, { .x = 1.2f, .y = 1.85f, .z = 0.1f, .opening = 0.5f,
        .spring = 0.5f, .segments = 16 });
    test_assert(ecs_get(world, arch, ShapeMesh)->mesh != mesh);

    ecs_fini(world);
}

void ArchPanel_lod(void) {
    // renderer/meshes
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);

    ecs_entity_t round = ecs_new(world);
    ecs_set(world, round, ArchPanel, { .x = 1.2f, .y = 1.85f, .z = 0.1f, .end = 0.5f,
        .segments = 16 });
    test_int(lod_key(world, round, 0)->i[0], 16);
    test_int(lod_key(world, round, 1)->i[0], 8);
    test_int(lod_key(world, round, 2)->i[0], 4);
    test_int(lod_key(world, round, 3)->i[0], 4);
    lod_test_fewer_indices(world, round, 1);

    ecs_entity_t pointed = ecs_new(world);
    ecs_set(world, pointed, ArchPanel, { .x = 1.2f, .y = 2.5f, .z = 0.1f, .end = 1,
        .style = ArchPointed, .segments = 16 });
    test_int(lod_key(world, pointed, 0)->i[0], 16);
    test_int(lod_key(world, pointed, 1)->i[0], 8);
    test_int(lod_key(world, pointed, 2)->i[0], 4);
    test_int(lod_key(world, pointed, 3)->i[0], 4);
    lod_test_fewer_indices(world, pointed, 1);

    ecs_entity_t flat = ecs_new(world);
    ecs_set(world, flat, ArchPanel, { .x = 1.2f, .y = 1.85f, .z = 0.1f, .end = 1,
        .style = ArchFlat, .segments = 16 });
    test_uint(lod_mesh(world, flat, 1), lod_mesh(world, flat, 0));

    ecs_entity_t arch = ecs_new(world);
    ecs_set(world, arch, Arch, { .x = 2, .y = 2.5f, .z = 0.6f, .opening = 0.6f,
        .spring = 0.5f, .segments = 16 });
    for (int32_t level = 0; level < 4; level ++) {
        test_int(lod_key(world, round, level)->i[0], lod_key(world, arch, level)->i[0]);
    }

    ecs_fini(world);
}

void ArchPanel_uv_continuous(void) {
    // renderer/meshes
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    box_mesh_cache_t *cache = box_mesh_cache_of(world);

    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, ArchPanel, { .x = 2, .y = 3, .z = 0.2f, .end = 1, .segments = 16 });
    const box_mesh_t *mesh = box_mesh_cache_get(cache, ecs_get(world, e, ShapeMesh)->mesh);
    test_assert(mesh != NULL);
    int32_t checked = 0;
    for (int32_t t = 0; t < mesh->index_count; t += 3) {
        const box_vertex_t *v[3];
        bool side = true, oblique = false;
        for (int32_t k = 0; k < 3; k ++) {
            v[k] = &mesh->vertices[mesh->indices[t + k]];
            side = side && fabsf(v[k]->normal[2]) < 1e-4f;
            oblique = oblique || (fabsf(v[k]->normal[0]) < 0.9999f &&
                fabsf(v[k]->normal[1]) < 0.9999f);
        }

        if (!side || !oblique) {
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

void ArchPanel_edge_length(void) {
    // renderer/meshes
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    float curve = 0.0f, quarter = 0.0f;
    for (int32_t j = 1; j <= 16; j ++) {
        float a0 = GLM_PIf * (float)(j - 1) / 16.0f, a1 = GLM_PIf * (float)j / 16.0f;
        float d = hypotf(cosf(a1) - cosf(a0), sinf(a1) - sinf(a0));
        curve += d;
        quarter += j <= 8 ? d : 0.0f;
    }

    ArchPanel panel = { .x = 2, .y = 4, .z = 0.25f, .end = 1, .segments = 16 };
    float length = box_arch_panel_edge_length(&panel, (vec3){ 1, 1, 1 });
    test_assert(fabsf(length - (6.0f + curve)) < 1e-3f);
    test_assert(fabsf(box_arch_panel_edge_length(&panel, (vec3){ 3, 3, 1 }) - 3.0f * length) <
        2e-3f);

    panel.end = 0.5f;
    test_assert(fabsf(box_arch_panel_edge_length(&panel, (vec3){ 1, 1, 1 }) -
        (3.0f + quarter + 4.0f)) < 1e-3f);

    ArchPanel flat = { .x = 2, .y = 4, .z = 0.25f, .end = 1, .style = ArchFlat };
    test_assert(fabsf(box_arch_panel_edge_length(&flat, (vec3){ 1, 1, 1 }) - 10.0f) < 1e-4f);
    test_assert(fabsf(box_arch_panel_edge_length(&flat, (vec3){ 2, 1, 1 }) - 12.0f) < 1e-4f);
    flat.start = 0.25f;
    flat.end = 0.75f;
    test_assert(fabsf(box_arch_panel_edge_length(&flat, (vec3){ 1, 1, 1 }) - 9.0f) < 1e-4f);

    ecs_fini(world);
}

void ArchPanel_fit_faces(void) {
    // renderer/meshes
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    box_mesh_cache_t *cache = box_mesh_cache_of(world);
    uint8_t sides = BOX_TEXTURE_FIT_NEG_Y | BOX_TEXTURE_FIT_POS_Z | BOX_TEXTURE_FIT_NEG_Z;
    ArchStyle styles[3] = { ArchRound, ArchPointed, ArchFlat };
    float cuts[4][2] = { { 0, 1 }, { 0, 0.5f }, { 0.5f, 1 }, { 0.25f, 0.875f } };

    for (int32_t s = 0; s < 3; s ++) {
        for (int32_t c = 0; c < 4; c ++) {
            ecs_entity_t e = ecs_new(world);
            ecs_set(world, e, ArchPanel, { .x = 1.6f, .y = 2, .z = 0.3f, .start = cuts[c][0],
                .end = cuts[c][1], .style = styles[s], .segments = 16 });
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
                        test_assert(v->normal[1] > -0.9999f);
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
    }

    ecs_fini(world);
}
