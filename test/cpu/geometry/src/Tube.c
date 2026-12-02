/**
 * @file Tube.c
 * @brief Tube mesh: keyed by segments, smooth, the wall to radius ratio and the arc.
 */

#include <box.h>
#include <bake_test.h>
#include <math.h>
#include "mesh_cache.h"

void Tube_partial_arc(void) {
    // renderer/meshes
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, BoxGeometry);
    box_mesh_cache_t *cache = box_mesh_cache_of(world);

    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Tube,
        { .segments = 8, .smooth = true, .radius = 2, .thickness = 1, .arc = 3.14159265f });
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

    float sides[4] = { hi[0], -lo[0], hi[2], -lo[2] };
    int32_t open = 0;
    for (int32_t i = 0; i < 4; i ++) {
        open += fabsf(sides[i]) < 1e-4f;
    }

    test_int(open, 1);

    ecs_fini(world);
}
