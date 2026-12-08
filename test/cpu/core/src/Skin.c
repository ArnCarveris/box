/**
 * @file Skin.c
 * @brief Tests for Skin: the bake of a rig into one mesh bound to bones, the clips sampled into
 * poses, the fades between clips and the fused surfaces of its shapes.
 */

#include <box.h>
#include <bake_test.h>
#include <math.h>
#include "animation.h"
#include "skin.h"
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
    "hold {\n"
    "  Clip: {duration: 1}\n"
    "  lift { Track: {component: Position, member: \"y\", target: \"arm\","
    "    curve: {keys: [{0, 5}, {1, 5}]}} }\n"
    "}\n"
    "prefab Rig {\n"
    "  body { Position: {0, 0, 0}; Box: {1, 1, 1}; Rgb: {255, 0, 0};"
    "    PbrMaterial: {metallic: 1, roughness: 0.5} }\n"
    "  arm {\n"
    "    Position: {0, 1, 0}\n"
    "    hand { Position: {2, 0, 0}; Box: {1, 1, 1} }\n"
    "  }\n"
    "}\n"
    "prefab Hero { Skin: {rig: Rig, clips: [wave, hold], fade: 0.5}; Rgb: {255, 255, 255} }\n"
    "a : Hero { Position: {0, 0, 0}; Animator: {clip: wave} }\n"
    "b : Hero { Position: {5, 0, 0}; Animator: {clip: wave, time: 1} }\n";

static const char *bend_script =
    "using box.transform\n"
    "using box.geometry\n"
    "using box.material\n"
    "using box.animation\n"
    "using box.curve\n"
    "bend {\n"
    "  Clip: {duration: 1}\n"
    "  a { Track: {component: Rotation, member: \"x\", target: \"leg\","
    "    curve: {keys: [{0, 0}, {1, 0}]}} }\n"
    "  b { Track: {component: Rotation, member: \"x\", target: \"leg.shin\","
    "    curve: {keys: [{0, 0}, {1, 1}]}} }\n"
    "}\n"
    "prefab Rig {\n"
    "  leg {\n"
    "    Position: {0, 0.9, 0}\n"
    "    Rotation: {0, 0, 0}\n"
    "    { Position: {0, -0.2, 0}; Capsule: {radius: 0.06, length: 0.4};"
    "      Rgb: {255, 0, 0}; SkinFuse: {smooth: 0.05} }\n"
    "    shin {\n"
    "      Position: {0, -0.4, 0}\n"
    "      Rotation: {0, 0, 0}\n"
    "      { Position: {0, -0.2, 0}; Capsule: {radius: 0.05, length: 0.4};"
    "        Rgb: {255, 0, 0}; SkinFuse: {smooth: 0.05} }\n"
    "    }\n"
    "  }\n"
    "}\n"
    "prefab Hero { Skin: {rig: Rig, clips: [bend], cell: 0.02}; Rgb: {255, 255, 255} }\n"
    "a : Hero { Position: {0, 0, 0}; Animator: {clip: bend, speed: 0} }\n";

static const char *reach_script =
    "using box.transform\n"
    "using box.geometry\n"
    "using box.material\n"
    "using box.animation\n"
    "using box.curve\n"
    "swing {\n"
    "  Clip: {duration: 1}\n"
    "  a { Track: {component: Rotation, member: \"x\", target: \"leg\","
    "    curve: {keys: [{0, 0}, {1, 1}]}} }\n"
    "  b { Track: {component: Rotation, member: \"x\", target: \"arm\","
    "    curve: {keys: [{0, 0}, {1, 1}]}} }\n"
    "}\n"
    "prefab Rig {\n"
    "  leg {\n"
    "    Position: {0.08, 0.9, 0}\n"
    "    Rotation: {0, 0, 0}\n"
    "    { Position: {0, -0.3, 0}; Capsule: {radius: 0.06, length: 0.6};"
    "      Rgb: {255, 0, 0}; SkinFuse: {smooth: 0.05} }\n"
    "  }\n"
    "  arm {\n"
    "    Position: {0.3, 0.9, 0}\n"
    "    Rotation: {0, 0, 0}\n"
    "    { Position: {0, -0.2, 0}; Capsule: {radius: 0.03, length: 0.4};"
    "      Rgb: {0, 0, 255}; SkinFuse: {smooth: 0} }\n"
    "  }\n"
    "  { Position: {0, 0.75, 0}; Cylinder: {radius: 0.2, length: 0.5}; Rgb: {0, 255, 0};"
    "    SkinFuse: {smooth: 0.01, reach: 0.15} }\n"
    "}\n"
    "prefab Hero { Skin: {rig: Rig, clips: [swing], cell: 0.02}; Rgb: {255, 255, 255} }\n"
    "a : Hero { Position: {0, 0, 0}; Animator: {clip: swing, speed: 0} }\n";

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

void Skin_bounds_cover_clips(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    test_int(ecs_script_run(world, "skin", skin_script, NULL), 0);
    ecs_progress(world, 0.1f);

    const ShapeSurface *surface = ecs_get(world, ecs_lookup(world, "a"), ShapeSurface);
    test_assert(surface != NULL);
    test_assert(fabsf(surface->min[1] + 0.5f) < 1e-4f);
    test_assert(fabsf(surface->max[1] - 5.5f) < 1e-4f);
    test_assert(fabsf(surface->max[0] - 2.5f) < 1e-4f);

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
    test_assert(assets[0][0] == 2.0f);
    test_assert(assets[0][1] == 2.0f);
    int32_t first = (int32_t)assets[1][0], frames = (int32_t)assets[1][1];
    test_int(first, 3);
    test_int(frames, 61);
    test_assert(assets[1][2] == 2.0f);
    test_int((int32_t)assets[2][0], 3 + 61 * 2 * 3);
    test_int((int32_t)assets[2][1], 31);
    test_assert(assets[2][2] == 1.0f);
    test_int(mesh->surface_asset_count, 3 + 61 * 2 * 3 + 31 * 2 * 3);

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
    test_assert(playback.from == 0);

    ecs_fini(world);
}

void Skin_fade_from_clip(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    test_int(ecs_script_run(world, "skin", skin_script, NULL), 0);
    ecs_entity_t a = ecs_lookup(world, "a");
    ecs_set(world, a, Animator, {.clip = ecs_lookup(world, "wave"), .speed = 1});
    ecs_progress(world, 0.125f);
    ecs_progress(world, 0.125f);
    float time = ecs_get(world, a, Animator)->time;

    ecs_set(world, a, Animator, {.clip = ecs_lookup(world, "hold"), .speed = 1});
    ecs_progress(world, 0.125f);
    double now = box_game_time(world);

    box_animator_playback_t playback;
    test_assert(box_animator_playback(world, a, &playback));
    test_assert(playback.clip == ecs_lookup(world, "hold"));
    test_assert(playback.from == ecs_lookup(world, "wave"));
    test_flt(playback.from_time, time);
    test_assert(fabs(playback.switched - now) < 1e-6);
    test_assert(ecs_get(world, a, Animator)->time > 0.0f);

    ecs_progress(world, 0.125f);
    test_assert(box_animator_playback(world, a, &playback));
    test_assert(playback.from == ecs_lookup(world, "wave"));
    test_assert(fabs(playback.switched - now) < 1e-6);

    ecs_fini(world);
}

void Skin_fused_surface_bends_at_joint(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    test_int(ecs_script_run(world, "skin", bend_script, NULL), 0);
    ecs_progress(world, 0.1f);

    const ShapeMesh *sm = ecs_get(world, ecs_lookup(world, "a"), ShapeMesh);
    test_assert(sm != NULL);
    const box_mesh_t *mesh = box_mesh_cache_get(box_mesh_cache_of(world), sm->mesh);
    test_assert(mesh != NULL);
    test_assert(mesh->vertex_count > 100);
    test_int(mesh->index_count % 3, 0);

    int32_t i, k, top = -1, bottom = -1, blended = 0;
    for (i = 0; i < mesh->vertex_count; i ++) {
        const float *bones = mesh->data[i * 2];
        const float *weights = mesh->data[i * 2 + 1];
        const float *shade = mesh->data_upper[i * 2];
        const float *p = mesh->vertices[i].position;
        float total = 0.0f;
        for (k = 0; k < 4; k ++) {
            test_assert(weights[k] >= 0.0f);
            total += weights[k];
        }

        test_assert(fabsf(total - 1.0f) < 1e-4f);
        test_assert(shade[0] > 0.5f);
        if (p[1] > 0.6f && p[1] < 0.9f && weights[0] > 0.999f) {
            top = (int32_t)bones[0];
        } else if (p[1] < 0.1f && weights[0] > 0.999f) {
            bottom = (int32_t)bones[0];
        } else if (fabsf(p[1] - 0.5f) < 0.05f && weights[1] > 0.1f) {
            blended ++;
        }
    }

    test_assert(top >= 0);
    test_assert(bottom >= 0);
    test_assert(top != bottom);
    test_assert(blended > 0);

    ecs_fini(world);
}

void Skin_fused_reach_follows_bones_inside(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    test_int(ecs_script_run(world, "skin", reach_script, NULL), 0);
    ecs_progress(world, 0.1f);

    const ShapeMesh *sm = ecs_get(world, ecs_lookup(world, "a"), ShapeMesh);
    test_assert(sm != NULL);
    const box_mesh_t *mesh = box_mesh_cache_get(box_mesh_cache_of(world), sm->mesh);
    test_assert(mesh != NULL);

    int32_t i, k, arm = -1, skirt = 0, on_leg = 0, on_arm = 0;
    for (i = 0; i < mesh->vertex_count; i ++) {
        const float *shade = mesh->data_upper[i * 2];
        if (shade[2] > 0.5f && shade[0] < 0.5f) {
            arm = (int32_t)mesh->data[i * 2][0];
        }
    }

    test_assert(arm >= 0);
    for (i = 0; i < mesh->vertex_count; i ++) {
        const float *bones = mesh->data[i * 2];
        const float *weights = mesh->data[i * 2 + 1];
        const float *shade = mesh->data_upper[i * 2];
        if (shade[1] < 0.5f || shade[0] > 0.5f || shade[2] > 0.5f) {
            continue;
        }

        skirt ++;
        for (k = 0; k < 4; k ++) {
            on_arm += weights[k] > 0.0f && (int32_t)bones[k] == arm;
            on_leg += weights[k] > 0.0f && (int32_t)bones[k] != arm && bones[k] != 0.0f;
        }
    }

    test_assert(skirt > 50);
    test_assert(on_leg > 0);
    test_int(on_arm, 0);

    ecs_fini(world);
}
