#include <box.h>
#include <bake_test.h>
#include <math.h>
#include "mesh_cache.h"

void ArchFrame_continuous_frame(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    box_mesh_cache_t *cache = box_mesh_cache_of(world);
    for (int style = ArchRound; style <= ArchFlat; style ++) {
        ecs_entity_t e = ecs_new(world);
        ecs_set(world, e, ArchFrame, {
            .x = 1.2f, .y = 2, .z = .25f, .thickness = .1f,
            .style = style, .segments = 16
        });
        const ShapeMesh *sm = ecs_get(world, e, ShapeMesh);
        test_assert(sm != NULL);
        const box_mesh_t *mesh = box_mesh_cache_get(cache, sm->mesh);
        test_assert(mesh != NULL);
        test_int(mesh->index_count, 6 * (4 * (style == ArchFlat ? 3 : 18) + 2));
        for (int i = 0; i < mesh->index_count; i += 3) {
            const box_vertex_t *a = &mesh->vertices[mesh->indices[i]];
            const box_vertex_t *b = &mesh->vertices[mesh->indices[i+1]];
            const box_vertex_t *c = &mesh->vertices[mesh->indices[i+2]];
            vec3 u, v, normal;
            glm_vec3_sub((float*)b->position, (float*)a->position, u);
            glm_vec3_sub((float*)c->position, (float*)a->position, v);
            glm_vec3_cross(u, v, normal);
            test_assert(glm_vec3_dot(normal, (float*)a->normal) > 0);
            for (int k = 0; k < 3; k ++) {
                test_assert(fabsf(a->position[k]) <= .50001f);
            }
        }
        for (int i = 0; i < mesh->index_count; i ++) {
            const float *a = mesh->vertices[mesh->indices[i]].position;
            const float *b = mesh->vertices[mesh->indices[i%3 == 2 ? i-2 : i+1]].position;
            int matches = 0;
            for (int j = 0; j < mesh->index_count; j ++) {
                const float *x = mesh->vertices[mesh->indices[j]].position;
                const float *y = mesh->vertices[mesh->indices[j%3 == 2 ? j-2 : j+1]].position;
                if (!memcmp(a, y, sizeof(vec3)) && !memcmp(b, x, sizeof(vec3))) {
                    matches ++;
                }
            }
            test_int(matches, 1);
        }
    }
    ecs_fini(world);
}

void ArchFrame_rise_key(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    test_assert(ecs_script_run(world, "frame",
        "using box.geometry\n"
        "a { ArchFrame: {1, 2, 0.2, 0.1, 0.42, ArchPointed, 24} }\n"
        "b { ArchFrame: {1, 2, 0.2, 0.1, 0.58, ArchPointed, 24} }\n", NULL) == 0);
    const ShapeMesh *a = ecs_get(world, ecs_lookup(world, "a"), ShapeMesh);
    const ShapeMesh *b = ecs_get(world, ecs_lookup(world, "b"), ShapeMesh);
    test_assert(a && b && a->mesh && b->mesh && a->mesh != b->mesh);
    ecs_fini(world);
}

void ArchFrame_projected_ridge(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    box_mesh_cache_t *cache = box_mesh_cache_of(world);
    ecs_entity_t flat = ecs_new(world), raised = ecs_new(world);
    ArchFrame frame = {.x = 1, .y = 2, .z = .2f, .thickness = .1f,
                       .style = ArchPointed, .segments = 24};
    ecs_set_ptr(world, flat, ArchFrame, &frame);
    frame.ridge = .05f;
    ecs_set_ptr(world, raised, ArchFrame, &frame);
    const ShapeMesh *a = ecs_get(world, flat, ShapeMesh);
    const ShapeMesh *b = ecs_get(world, raised, ShapeMesh);
    test_assert(a && b && a->mesh != b->mesh);
    const box_mesh_t *mesh = box_mesh_cache_get(cache, b->mesh);
    int edges = 0, peaks = 0;
    for (int i = 0; i < mesh->index_count; i ++) {
        const float *p = mesh->vertices[mesh->indices[i]].position;
        const float *q = mesh->vertices[mesh->indices[i%3 == 2 ? i-2 : i+1]].position;
        if (fabsf(p[2] - .25f) < .0001f) {
            edges ++;
        }
        if (fabsf(p[2] - .5f) < .0001f) {
            peaks ++;
            if (p[1] == -.5f) {
                test_assert(fabsf(fabsf(p[0]) - .45f) < .0001f);
            }
        }
        test_assert(memcmp(p, q, sizeof(vec3)) != 0);
        int matches = 0;
        for (int j = 0; j < mesh->index_count; j ++) {
            const float *x = mesh->vertices[mesh->indices[j]].position;
            const float *y = mesh->vertices[mesh->indices[j%3 == 2 ? j-2 : j+1]].position;
            matches += !memcmp(p, y, sizeof(vec3)) && !memcmp(q, x, sizeof(vec3));
        }
        test_int(matches, 1);
    }
    test_assert(edges > 0 && peaks > 0);
    ecs_fini(world);
}
