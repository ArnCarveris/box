/**
 * @file MeshShader.c
 * @brief Tests for the mesh shaders of a scene: the batch of a shape with a frame mapping and the
 * features of a view.
 *
 * Every case renders with the null backend and reads the batch keys of the extract or the views
 * of the last packet.
 */

#include <box.h>
#include <bake_test.h>
#include <string.h>
#include "render.h"
#include "draw.h"
#include "draw_batch.h"
#include "packet_material.h"
#include "packet_probe.h"
#include "packet_texture_graph.h"
#include "packet_water.h"
#include "stats.h"
#include <box_render_null.h>

/** A MappingFrame shape draws with the plain mesh shader in a frame batch, with the triplanar
 * one once it has a triplanar blend; a MappingWorld shape next to it stays out of the frame
 * store. */
void MeshShader_frame_mapping_batch(void) {
    // render/mesh_shader
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 10});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera});
    box_render_draws_t *d = box_draws_state(world);
    ecs_set(world, ecs_new(world), MeshShader, {0});
    ecs_set(world, ecs_new(world), MeshShader, {.triplanar = true});
    ecs_entity_t frame = ecs_new(world);
    ecs_add(world, frame, TextureFrame);
    ecs_entity_t shape = ecs_new_w_pair(world, EcsChildOf, frame);
    ecs_set(world, shape, Position, {0, 0, 0});
    ecs_set(world, shape, Box, {1, 1, 1});
    ecs_set(world, shape, TextureMapping, {.mode = MappingFrame, .size = 1, .blend = 0});
    ecs_entity_t other = ecs_new_w_pair(world, EcsChildOf, frame);
    ecs_set(world, other, Position, {2, 0, 0});
    ecs_set(world, other, Box, {1, 1, 1});
    ecs_set(world, other, TextureMapping, {.mode = MappingWorld, .size = 1, .blend = 0});
    ecs_progress(world, 0);
    box_render_sync(world);

    const DrawSlot *shape_slot = ecs_get(world, shape, DrawSlot);
    test_assert(shape_slot != NULL && shape_slot->batch >= 0);
    box_draw_batch_t *b = box_draws_batch(d, shape_slot->batch);
    test_assert(!(b->key.features & BOX_RENDER_FEATURE_TRIPLANAR));
    test_bool(b->key.frame, true);
    test_assert(box_draws_batch_store(d, b) == &d->stores[BOX_DRAWS_STORE_FRAME]);

    const DrawSlot *other_slot = ecs_get(world, other, DrawSlot);
    test_assert(other_slot != NULL && other_slot->batch >= 0);
    b = box_draws_batch(d, other_slot->batch);
    test_bool(b->key.frame, false);
    test_assert(box_draws_batch_store(d, b) == &d->stores[BOX_DRAWS_STORE_MESH]);

    ecs_set(world, shape, TextureMapping, {.mode = MappingFrame, .size = 1, .blend = 0.25f});
    ecs_progress(world, 0);
    box_render_sync(world);

    shape_slot = ecs_get(world, shape, DrawSlot);
    test_assert(shape_slot != NULL && shape_slot->batch >= 0);
    b = box_draws_batch(d, shape_slot->batch);
    test_assert(b->key.features & BOX_RENDER_FEATURE_TRIPLANAR);
    test_bool(b->key.frame, true);

    ecs_set(world, shape, TextureMapping, {.mode = MappingWorld, .size = 1, .blend = 0});
    ecs_progress(world, 0);
    box_render_sync(world);

    shape_slot = ecs_get(world, shape, DrawSlot);
    b = box_draws_batch(d, shape_slot->batch);
    test_bool(b->key.frame, false);
    test_assert(!(b->key.features & BOX_RENDER_FEATURE_TRIPLANAR));

    ecs_fini(world);
    box_render_null_free(null);
}

void MeshShader_view_features_default(void) {
    // render/mesh_shader
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 10});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t view = ecs_new(world);
    ecs_add(world, view, View);
    ecs_get_mut(world, view, View)->camera = camera;
    ecs_modified(world, view, View);
    ecs_progress(world, 0);
    box_render_sync(world);

    test_int(ecs_vec_count(&null->last.views), 1);
    const box_render_view_t *v = ecs_vec_first(&null->last.views);
    test_uint(v->features, BOX_RENDER_FEATURE_DEPTH_PREPASS | BOX_RENDER_FEATURE_SURFACES);
    test_uint(v->scene_features, BOX_RENDER_FEATURE_SURFACES);

    ecs_fini(world);
    box_render_null_free(null);
}

void MeshShader_view_features_literal(void) {
    // render/mesh_shader
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 10});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_singleton_set(world, Scene, {.baked = true, .reflections = true});
    ecs_set(world, ecs_new(world), MeshShader, {0});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera, .lighting.enabled = true});
    ecs_progress(world, 0);
    box_render_sync(world);

    test_int(ecs_vec_count(&null->last.views), 1);
    const box_render_view_t *v = ecs_vec_first(&null->last.views);
    test_uint(v->features, 0);
    test_uint(v->scene_features, BOX_RENDER_FEATURE_BAKED | BOX_RENDER_FEATURE_REFLECTIONS);

    ecs_fini(world);
    box_render_null_free(null);
}

void MeshShader_view_features_from_scene(void) {
    // render/mesh_shader
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 10});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_singleton_set(world, Scene, {.baked = true, .reflections = true, .punctual_shadows = true,
        .cookies = true, .environment = true, .aerial_perspective = true});
    ecs_set(world, ecs_new(world), MeshShader, {.sheen = true});
    ecs_entity_t view = ecs_new(world);
    ecs_add(world, view, View);
    ecs_get_mut(world, view, View)->camera = camera;
    ecs_modified(world, view, View);
    ecs_progress(world, 0);
    box_render_sync(world);

    test_int(ecs_vec_count(&null->last.views), 1);
    const box_render_view_t *v = ecs_vec_first(&null->last.views);
    uint32_t scene = BOX_RENDER_FEATURE_BAKED | BOX_RENDER_FEATURE_REFLECTIONS |
        BOX_RENDER_FEATURE_PUNCTUAL_SHADOWS | BOX_RENDER_FEATURE_COOKIES |
        BOX_RENDER_FEATURE_ENVIRONMENT | BOX_RENDER_FEATURE_AERIAL | BOX_RENDER_FEATURE_SHEEN;
    test_uint(v->scene_features, scene);
    test_uint(v->features, scene | BOX_RENDER_FEATURE_DEPTH_PREPASS);

    ecs_fini(world);
    box_render_null_free(null);
}

void MeshShader_view_opts_out_of_scene_features(void) {
    // render/mesh_shader
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 10});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_singleton_set(world, Scene, {.baked = true, .reflections = true,
        .aerial_perspective = true, .cookies = true});
    ecs_set(world, ecs_new(world), MeshShader, {0});
    ecs_entity_t view = ecs_new(world);
    ecs_add(world, view, View);
    View *value = ecs_get_mut(world, view, View);
    value->camera = camera;
    value->lighting.baked = false;
    value->lighting.reflections = false;
    value->lighting.atmosphere = false;
    value->lighting.depth_prepass = false;
    ecs_modified(world, view, View);
    ecs_progress(world, 0);
    box_render_sync(world);

    test_int(ecs_vec_count(&null->last.views), 1);
    const box_render_view_t *v = ecs_vec_first(&null->last.views);
    test_uint(v->features, BOX_RENDER_FEATURE_COOKIES);
    test_uint(v->scene_features, BOX_RENDER_FEATURE_BAKED | BOX_RENDER_FEATURE_REFLECTIONS |
        BOX_RENDER_FEATURE_AERIAL | BOX_RENDER_FEATURE_COOKIES);

    ecs_fini(world);
    box_render_null_free(null);
}

void MeshShader_scene_features_script(void) {
    // render/mesh_shader
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 10});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    test_assert(ecs_script_run(world, "features",
        "using box.view\n"
        "using box.material\n"
        "garden { Scene: {baked: true}\n"
        "  cutout { MeshShader: {alpha_cutout: true} } }\n"
        "view { View: {lighting: {depth_prepass: false}} }\n", NULL) == 0);
    const Scene *f = ecs_get(world, ecs_lookup(world, "garden"), Scene);
    test_assert(f != NULL);
    test_bool(f->baked, true);
    const MeshShader *m = ecs_get(world, ecs_lookup(world, "garden.cutout"), MeshShader);
    test_assert(m != NULL);
    test_bool(m->alpha_cutout, true);
    test_bool(f->reflections, false);
    test_bool(m->sheen, false);
    const View *view = ecs_get(world, ecs_lookup(world, "view"), View);
    test_assert(view != NULL);
    test_bool(view->lighting.depth_prepass, false);
    test_bool(view->lighting.baked, true);
    test_bool(view->lighting.reflections, true);
    (void)camera;

    ecs_fini(world);
    box_render_null_free(null);
}

void MeshShader_other_scene_keeps_shapes(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 10});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera});
    ecs_set(world, ecs_new(world), MeshShader, {0});
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Position, {0, 0, 0});
    ecs_set(world, e, Box, {1, 1, 1});
    int32_t i;
    for (i = 0; i < 3; i ++) {
        ecs_progress(world, 0);
        box_render_sync(world);
    }

    int32_t batch = ecs_get(world, e, DrawSlot)->batch;
    test_assert(batch >= 0);

    ecs_entity_t root = ecs_new(world);
    ecs_set(world, root, Scene, {0});
    ecs_set(world, ecs_new_w_pair(world, EcsChildOf, root), MeshShader, {0});
    ecs_set(world, ecs_new_w_pair(world, EcsChildOf, root), MeshShader, {.triplanar = true});
    ecs_progress(world, 0);
    box_render_sync(world);

    box_render_draws_stats_t stats;
    box_render_draws_stats(world, &stats);
    test_int(stats.processed, 0);
    test_int(ecs_get(world, e, DrawSlot)->batch, batch);

    ecs_delete(world, root);
    ecs_progress(world, 0);
    box_render_sync(world);

    box_render_draws_stats(world, &stats);
    test_int(stats.processed, 0);
    test_int(ecs_get(world, e, DrawSlot)->batch, batch);

    ecs_set(world, ecs_new(world), MeshShader, {.triplanar = true});
    ecs_progress(world, 0);
    box_render_sync(world);

    box_render_draws_stats(world, &stats);
    test_int(stats.processed, 1);

    ecs_fini(world);
    box_render_null_free(null);
}
