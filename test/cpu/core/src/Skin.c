/**
 * @file Skin.c
 * @brief Tests for Skin: the bake of a rig into one mesh bound to bones, the poses of its clips
 * and the playback of the Animator of an instance.
 */

#include <box.h>
#include <bake_test.h>
#include <math.h>
#include "animation.h"
#include "mesh_cache.h"

static const char *skin_script =
    "using box.transform\n"
    "using box.geometry\n"
    "using box.material\n"
    "using box.animation\n"
    "using box.curve\n"
    "wave {\n"
    "  Clip: {duration: 2}\n"
    "  lift { Track: {component: Position, member: \"y\", target: \"arm\","
    "    curve: {keys: [{0, 1}, {2, 5}]}} }\n"
    "}\n"
    "prefab Rig {\n"
    "  body { Position: {0, 0, 0}; Box: {1, 1, 1}; Rgb: {255, 0, 0};"
    "    PbrMaterial: {metallic: 1, roughness: 0.5} }\n"
    "  arm {\n"
    "    Position: {0, 1, 0}\n"
    "    hand { Position: {2, 0, 0}; Box: {1, 1, 1} }\n"
    "  }\n"
    "}\n"
    "prefab Hero { Skin: {rig: Rig, clips: [wave]}; Rgb: {255, 255, 255} }\n"
    "a : Hero { Position: {0, 0, 0}; Animator: {clip: wave} }\n"
    "b : Hero { Position: {5, 0, 0}; Animator: {clip: wave, time: 1} }\n";

void Skin_bakes_one_mesh(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    test_int(ecs_script_run(world, "skin", skin_script, NULL), 0);
    ecs_progress(world, 0.1f);

    ecs_entity_t a = ecs_lookup(world, "a");
    ecs_entity_t b = ecs_lookup(world, "b");
    const ShapeMesh *sa = ecs_get(world, a, ShapeMesh);
    const ShapeMesh *sb = ecs_get(world, b, ShapeMesh);
    test_assert(sa != NULL);
    test_assert(sb != NULL);
    test_assert(sa->mesh != 0);
    test_int(sa->mesh, sb->mesh);
    test_int((int)ecs_get(world, a, ShapeSurface)->surface.p[0][0], BOX_SKIN_SURFACE);

    const box_mesh_t *mesh = box_mesh_cache_get(box_mesh_cache_of(world), sa->mesh);
    test_assert(mesh != NULL);
    test_int(mesh->vertex_count, 48);
    test_int(mesh->index_count, 72);
    test_assert(mesh->data != NULL);
    test_assert(mesh->data_upper != NULL);
    test_assert(mesh->surface_assets != NULL);
    test_int((int)mesh->surface_assets[0][0], 1);
    test_int((int)mesh->surface_assets[0][1], 2);

    ecs_fini(world);
}

void Skin_vertices_bound_to_bones(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    test_int(ecs_script_run(world, "skin", skin_script, NULL), 0);
    ecs_progress(world, 0.1f);

    const ShapeMesh *sm = ecs_get(world, ecs_lookup(world, "a"), ShapeMesh);
    const box_mesh_t *mesh = box_mesh_cache_get(box_mesh_cache_of(world), sm->mesh);
    test_assert(mesh != NULL);
    int32_t i, body = 0, hand = 0;
    for (i = 0; i < mesh->vertex_count; i ++) {
        const float *bones = mesh->data[i * 2];
        const float *weights = mesh->data[i * 2 + 1];
        const float *p = mesh->vertices[i].position;
        test_assert(weights[0] == 1.0f);
        test_assert(weights[1] == 0.0f);
        if (p[0] > 1.0f) {
            test_int((int)bones[0], 1);
            test_assert(p[1] >= 0.5f && p[1] <= 1.5f);
            hand ++;
        } else {
            test_int((int)bones[0], 0);
            body ++;
        }
    }

    test_int(body, 24);
    test_int(hand, 24);

    ecs_fini(world);
}

void Skin_material_per_vertex(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    test_int(ecs_script_run(world, "skin", skin_script, NULL), 0);
    ecs_progress(world, 0.1f);

    const ShapeMesh *sm = ecs_get(world, ecs_lookup(world, "a"), ShapeMesh);
    const box_mesh_t *mesh = box_mesh_cache_get(box_mesh_cache_of(world), sm->mesh);
    test_assert(mesh != NULL);
    int32_t i;
    for (i = 0; i < mesh->vertex_count; i ++) {
        const float *shade = mesh->data_upper[i * 2];
        const float *extra = mesh->data_upper[i * 2 + 1];
        if (mesh->vertices[i].position[0] > 1.0f) {
            test_assert(fabsf(shade[0] - 0.6038f) < 0.001f);
            test_assert(shade[3] == 1.0f);
            test_assert(extra[0] == 0.0f);
        } else {
            test_assert(shade[0] == 1.0f);
            test_assert(shade[1] == 0.0f);
            test_assert(shade[2] == 0.0f);
            test_assert(shade[3] == 0.5f);
            test_assert(extra[0] == 1.0f);
        }
    }

    ecs_fini(world);
}

void Skin_poses_sampled(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    test_int(ecs_script_run(world, "skin", skin_script, NULL), 0);
    ecs_progress(world, 0.1f);

    const ShapeMesh *sm = ecs_get(world, ecs_lookup(world, "a"), ShapeMesh);
    const box_mesh_t *mesh = box_mesh_cache_get(box_mesh_cache_of(world), sm->mesh);
    test_assert(mesh != NULL);
    const vec4 *assets = mesh->surface_assets;
    int32_t first = (int32_t)assets[1][0], frames = (int32_t)assets[1][1];
    test_int(first, 2);
    test_int(frames, 61);
    test_assert(assets[1][2] == 2.0f);
    test_int(mesh->surface_asset_count, 2 + 61 * 2 * 3);

    int32_t f;
    for (f = 0; f < frames; f ++) {
        const vec4 *root = &assets[first + f * 6];
        const vec4 *arm = &assets[first + f * 6 + 3];
        float lift = 4.0f * (float)f / 60.0f;
        test_assert(root[0][0] == 1.0f && root[0][3] == 0.0f);
        test_assert(root[1][1] == 1.0f && root[1][3] == 0.0f);
        test_assert(arm[0][0] == 1.0f && arm[0][3] == 0.0f);
        test_assert(fabsf(arm[1][3] - lift) < 1e-4f);
        test_assert(arm[2][2] == 1.0f && arm[2][3] == 0.0f);
    }

    const ShapeSurface *surface = ecs_get(world, ecs_lookup(world, "a"), ShapeSurface);
    test_assert(fabsf(surface->min[1] + 0.5f) < 1e-4f);
    test_assert(fabsf(surface->max[1] - 5.5f) < 1e-4f);
    test_assert(fabsf(surface->max[0] - 2.5f) < 1e-4f);

    ecs_fini(world);
}

void Skin_animator_writes_no_components(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    test_int(ecs_script_run(world, "skin", skin_script, NULL), 0);
    ecs_entity_t a = ecs_lookup(world, "a");
    ecs_entity_t b = ecs_lookup(world, "b");
    ecs_progress(world, 0.25f);
    ecs_progress(world, 0.25f);

    test_assert(fabsf(ecs_get(world, a, Animator)->time - 0.5f) < 1e-5f);
    test_assert(fabsf(ecs_get(world, b, Animator)->time - 1.5f) < 1e-5f);
    test_assert(ecs_get(world, a, Position)->y == 0.0);
    test_assert(!ecs_owns_id(world, a, DynamicTransform));
    ecs_iter_t it = ecs_children(world, a);
    int32_t children = 0;
    while (ecs_children_next(&it)) {
        children += it.count;
    }

    test_int(children, 0);

    box_animator_playback_t playback;
    test_assert(box_animator_playback(world, b, &playback));
    test_assert(playback.clip == ecs_lookup(world, "wave"));
    test_assert(fabsf(playback.phase - 1.5f) < 1e-5f);
    test_assert(playback.rate == 1.0f);
    test_assert(playback.duration == 2.0f);

    ecs_fini(world);
}
