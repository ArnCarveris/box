/**
 * @file BatchLod.c
 * @brief Tests for the meshes of the levels of detail the extract sends with an opaque batch
 * (box_render_batch_t.lods) when a view of the packet has LodSettings.
 *
 * Every case renders with the null backend and reads the packets it received. The batches
 * stay keyed by the mesh of level 0; the GPU picks the level of each instance.
 */

#include <box.h>
#include <bake_test.h>
#include "render.h"
#include "draw.h"
#include "draw_batch.h"
#include <box_render_null.h>
#include "mesh_cache.h"

/** Create a world that renders with a null backend and has a view.
 *
 * @param null Receives the backend
 * @param levels Levels of detail of the view, 0 for none
 * @return The world
 */
static ecs_world_t* lod_world_new(
    box_render_null_t **null,
    int32_t levels)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(*null);
    box_render_set_backend(world, &backend);
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 10});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera,
        .lod = {.levels = levels, .distances = {0, 10, 20, 40}}});

    return world;
}

/** Run a frame and wait until the backend has its packet.
 *
 * @param world The world
 */
static void lod_frame(
    ecs_world_t *world)
{
    ecs_progress(world, 0);
    box_render_sync(world);
}

/** Find the draw of the batch of a shape in the last packet.
 *
 * @param world The world
 * @param null The backend
 * @param e The shape
 * @return The draw
 */
static const box_render_batch_t* lod_draw_of(
    ecs_world_t *world,
    const box_render_null_t *null,
    ecs_entity_t e)
{
    const DrawSlot *slot = ecs_get(world, e, DrawSlot);
    test_assert(slot != NULL && slot->batch >= 0);
    const box_draw_batch_t *b = box_draws_batch(box_draws_state(world), slot->batch);
    const box_render_batch_t *result = NULL;
    int32_t i;
    for (i = 0; i < ecs_vec_count(&null->last.batches); i ++) {
        const box_render_batch_t *draw = ecs_vec_get_t(
            &null->last.batches, box_render_batch_t, i);
        if (draw->mesh == b->key.mesh && draw->view == -1 &&
            draw->first_instance == b->first)
        {
            result = draw;
        }
    }

    test_assert(result != NULL);

    return result;
}

void BatchLod_none_without_view_lod(void) {
    box_render_null_t *null;
    ecs_world_t *world = lod_world_new(&null, 0);
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Position, {0, 0, 0});
    ecs_set(world, e, Sphere, {.segments = 32, .smooth = true, .radius = 1});
    lod_frame(world);

    const box_render_batch_t *draw = lod_draw_of(world, null, e);
    test_uint(draw->mesh, ecs_get(world, e, ShapeMesh)->mesh);
    test_uint(draw->lods[0], draw->mesh);
    for (int32_t l = 1; l < BOX_LOD_LEVELS_MAX; l ++) {
        test_uint(draw->lods[l], 0);
    }

    ecs_fini(world);
    box_render_null_free(null);
}

void BatchLod_cloth_levels(void) {
    box_render_null_t *null;
    ecs_world_t *world = lod_world_new(&null, 4);
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Position, {0, 0, 0});
    ecs_set(world, e, Cloth, {.width = 2, .height = 3, .point = 1, .wind = true,
        .wave = 0.1f, .fold = 0.2f});
    lod_frame(world);

    const box_render_batch_t *draw = lod_draw_of(world, null, e);
    box_mesh_cache_t *cache = box_mesh_cache_of(world);
    const int32_t quads[] = {80, 24, 8, 8};
    for (int32_t l = 0; l < 4; l ++) {
        const box_mesh_t *mesh = box_mesh_cache_get(cache, draw->lods[l]);
        test_assert(mesh != NULL);
        test_int(mesh->index_count, quads[l] * 12);
        test_flt(mesh->min[1], -4);
        test_flt(mesh->max[1], 0);
        test_assert(mesh->data != NULL);
        int32_t side = mesh->vertex_count / 2;
        for (int32_t v = 0; v < side; v ++) {
            const box_vertex_t *a = &mesh->vertices[v], *b = &mesh->vertices[side + v];
            for (int32_t j = 0; j < 3; j ++) {
                test_flt(a->position[j], b->position[j]);
                test_flt(a->normal[j], -b->normal[j]);
            }
        }
    }
    test_uint(draw->lods[2], draw->lods[3]);

    ecs_fini(world);
    box_render_null_free(null);
}

void BatchLod_levels_of_view(void) {
    box_render_null_t *null;
    ecs_world_t *world = lod_world_new(&null, 3);
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Position, {0, 0, 0});
    ecs_set(world, e, Sphere, {.segments = 32, .smooth = true, .radius = 1});
    lod_frame(world);

    box_mesh_cache_t *cache = box_mesh_cache_of(world);
    uint32_t mesh = ecs_get(world, e, ShapeMesh)->mesh;
    const box_render_batch_t *draw = lod_draw_of(world, null, e);
    test_uint(draw->mesh, mesh);
    test_uint(draw->lods[0], mesh);
    test_uint(draw->lods[1], box_mesh_cache_lod(cache, mesh, 1));
    test_uint(draw->lods[2], box_mesh_cache_lod(cache, mesh, 2));
    test_uint(draw->lods[3], 0);
    test_assert(draw->lods[1] != mesh);
    test_assert(draw->lods[2] != draw->lods[1]);
    test_assert(box_mesh_cache_get(cache, draw->lods[2])->index_count <
        box_mesh_cache_get(cache, mesh)->index_count);

    ecs_fini(world);
    box_render_null_free(null);
}

void BatchLod_box_not_reduced(void) {
    box_render_null_t *null;
    ecs_world_t *world = lod_world_new(&null, 4);
    ecs_entity_t box = ecs_new(world);
    ecs_set(world, box, Position, {0, 0, 0});
    ecs_set(world, box, Box, {1, 1, 1});
    ecs_entity_t cylinder = ecs_new(world);
    ecs_set(world, cylinder, Position, {3, 0, 0});
    ecs_set(world, cylinder, Cylinder, {.segments = 32, .smooth = false, .length = 1,
        .radius = 0.5f});
    lod_frame(world);

    const box_render_batch_t *draw = lod_draw_of(world, null, box);
    for (int32_t l = 0; l < BOX_LOD_LEVELS_MAX; l ++) {
        test_uint(draw->lods[l], draw->mesh);
    }

    draw = lod_draw_of(world, null, cylinder);
    for (int32_t l = 0; l < BOX_LOD_LEVELS_MAX; l ++) {
        test_uint(draw->lods[l], draw->mesh);
    }

    ecs_fini(world);
    box_render_null_free(null);
}

void BatchLod_surface_levels(void) {
    box_render_null_t *null;
    ecs_world_t *world = lod_world_new(&null, 3);
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Position, {0, 0, 0});
    ecs_set(world, e, EllipsoidShell, {.radius = {2, 3, 4}, .longitude_end = GLM_PI * 2,
        .latitude_start = -GLM_PI_2, .latitude_end = GLM_PI_2, .thickness = 0.2f,
        .segments = 32, .rings = 16});
    lod_frame(world);

    box_mesh_cache_t *cache = box_mesh_cache_of(world);
    const ShapeMesh *shape = ecs_get(world, e, ShapeMesh);
    test_assert(shape->mesh != 0);
    const box_render_batch_t *draw = lod_draw_of(world, null, e);
    test_uint(draw->mesh, shape->mesh);
    test_uint(draw->lods[0], shape->mesh);
    test_uint(draw->lods[1], box_mesh_cache_lod(cache, shape->mesh, 1));
    test_uint(draw->lods[2], box_mesh_cache_lod(cache, shape->mesh, 2));
    test_assert(draw->lods[1] != draw->lods[0]);
    test_assert(draw->lods[2] != draw->lods[1]);

    const box_mesh_t *level = box_mesh_cache_get(cache, draw->lods[2]);
    const box_mesh_t *source = box_mesh_cache_get(cache,
        box_mesh_cache_lod(cache, shape->mesh, 2));
    test_assert(level->index_count < box_mesh_cache_get(cache, draw->mesh)->index_count);
    test_int(level->index_count, source->index_count);
    test_int(level->vertex_count, source->vertex_count);

    ecs_fini(world);
    box_render_null_free(null);
}

void BatchLod_released_with_shape(void) {
    box_render_null_t *null;
    ecs_world_t *world = lod_world_new(&null, 4);
    box_mesh_cache_t *cache = box_mesh_cache_of(world);
    lod_frame(world);
    int32_t before = box_mesh_cache_count(cache);
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Position, {0, 0, 0});
    ecs_set(world, e, Sphere, {.segments = 32, .smooth = true, .radius = 1});
    lod_frame(world);
    test_assert(box_mesh_cache_count(cache) > before + 1);

    ecs_delete(world, e);
    lod_frame(world);
    lod_frame(world);
    test_int(box_mesh_cache_count(cache), before);

    ecs_fini(world);
    box_render_null_free(null);
}

void BatchLod_projected_mesh_graph(void) {
    box_render_null_t *null;
    ecs_world_t *world = lod_world_new(&null, 0);
    ecs_set(world, ecs_new(world), MeshShader, {.vertex_data = true});
    ecs_entity_t stem = ecs_new(world);
    ecs_set(world, stem, MeshStem, {.length = 4, .segments = 96, .radius = 0.2f});
    ecs_entity_t tube = ecs_new(world);
    ecs_set(world, tube, MeshTube, {.curves = stem, .sides = 32});
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Position, {0, 0, 0});
    ecs_set(world, e, MeshGraph, {.output = tube, .levels = 3});
    lod_frame(world);
    for (int i = 0; i < 100 &&
        ecs_get(world, e, MeshGraphStatus)->load.state == LoadPending; i ++)
    {
        lod_frame(world);
    }
    test_int(ecs_get(world, e, MeshGraphStatus)->load.state, LoadReady);
    lod_frame(world);
    const box_render_batch_t *draw = lod_draw_of(world, null, e);
    box_mesh_cache_t *cache = box_mesh_cache_of(world);
    test_assert(draw->lod_pixels > 0);
    test_uint(draw->lods[0], draw->mesh);
    for (int32_t l = 1; l < 3; l ++) {
        test_uint(draw->lods[l], box_mesh_cache_lod(cache, draw->mesh, l));
        test_assert(draw->lods[l] != draw->lods[l - 1]);
        test_assert(box_mesh_cache_get(cache, draw->lods[l])->index_count > 0);
    }
    test_uint(draw->lods[3], draw->lods[2]);
    ecs_fini(world);
    box_render_null_free(null);
}

void BatchLod_projected_bevel(void) {
    box_render_null_t *null;
    ecs_world_t *world = lod_world_new(&null, 0);
    ecs_entity_t ids[2];
    for (int i = 0; i < 2; i ++) {
        for (int j = 0; j < 20; j ++) {
            ids[i] = ecs_new(world);
            ecs_set(world, ids[i], Position, {j, i, 0});
            ecs_set(world, ids[i], Box, {2, 2, 2});
            ecs_set(world, ids[i], Bevel, {.radius = i ? 0.25f : 0.0625f, .segments = 4});
        }
    }
    lod_frame(world);
    box_mesh_cache_t *cache = box_mesh_cache_of(world);
    const box_render_batch_t *small = lod_draw_of(world, null, ids[0]);
    const box_render_batch_t *large = lod_draw_of(world, null, ids[1]);
    test_assert(large->lod_pixels > 0);
    test_assert(small->lod_pixels > large->lod_pixels * 3);
    test_assert(small->lods[1] && small->lods[1] != small->mesh);
    const box_mesh_t *base = box_mesh_cache_get(cache, small->mesh);
    const box_mesh_t *level = box_mesh_cache_get(cache, small->lods[1]);
    test_assert(level->index_count < base->index_count);
    for (int i = 0; i < 3; i ++) {
        test_flt(base->min[i], level->min[i]);
        test_flt(base->max[i], level->max[i]);
    }
    ecs_fini(world);
    box_render_null_free(null);
}

void BatchLod_projected_facets(void) {
    for (int32_t manual = 0; manual <= 1; manual ++) {
        box_render_null_t *null;
        ecs_world_t *world = lod_world_new(&null, manual ? 3 : 0);
        ecs_entity_t e = 0;
        for (int32_t i = 0; i < 64; i ++) {
            e = ecs_new(world);
            ecs_set(world, e, Position, {i, 0, 0});
            ecs_set(world, e, IcoSphere, {.segments = 1, .radius = 0.25f});
        }
        lod_frame(world);
        box_mesh_cache_t *cache = box_mesh_cache_of(world);
        const box_render_batch_t *draw = lod_draw_of(world, null, e);
        test_int(box_mesh_cache_get(cache, draw->mesh)->index_count, 80 * 3);
        test_int(box_mesh_cache_get(cache, draw->lods[1])->index_count, (manual ? 80 : 20) * 3);
        test_uint(draw->lods[2], draw->lods[1]);
        test_uint(box_mesh_cache_lod(cache, draw->mesh, 1), draw->mesh);
        if (!manual) {
            test_assert(draw->lod_pixels > 0.0f && draw->lod_pixels <= 6.0f);
        }
        ecs_fini(world);
        box_render_null_free(null);
    }
}
