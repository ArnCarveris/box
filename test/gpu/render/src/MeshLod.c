/**
 * @file MeshLod.c
 * @brief Tests for the levels of detail the cull pass of each view picks per instance
 * (LodSettings): what the draws of a view and of its cascades drew, read back from the indirect
 * draw arguments.
 *
 * The camera looks down -z from the origin into a 64x64 image. The views with levels have three:
 * level 1 from 10 units and level 2 from 30 units, measured from the camera to the nearest point
 * of the bounding sphere of an instance.
 */

#include <box.h>
#include <bake_test.h>
#include "render.h"
#include "render_test.h"
#include "mesh_cache.h"
#include "gpu_probes.h"

/** Levels of detail of the views with levels */
static const LodSettings lod_three = {.levels = 3, .distances = {0, 10, 30}};

/** Create a headless world that renders with the GPU on the main thread, with a surface.
 *
 * @return The world
 */
static ecs_world_t* world_new(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    ecs_entity_t s = ecs_new(world);
    ecs_set(world, s, Surface, {.width = 64, .height = 64, .resolution_scale = 1});

    return world;
}

/** Create the camera at the origin looking down -z.
 *
 * @param world The world
 * @return The camera
 */
static ecs_entity_t camera_new(
    ecs_world_t *world)
{
    ecs_entity_t result = ecs_new(world);
    ecs_set(world, result, Position, {0, 0, 0});
    ecs_set(world, result, Camera, {.fov = 60, .near_ = 0.1f, .far_ = 1000});

    return result;
}

/** Create a view of a camera.
 *
 * @param world The world
 * @param camera The camera
 * @param lod Levels of detail of the view
 * @param culling Whether the view culls
 * @param occlusion Whether it culls by occlusion too
 * @return The view
 */
static ecs_entity_t view_new(
    ecs_world_t *world,
    ecs_entity_t camera,
    LodSettings lod,
    bool culling,
    bool occlusion)
{
    ecs_entity_t result = ecs_new(world);
    ecs_set(world, result, View, {.camera = camera,
        .culling = {.enabled = culling, .occlusion = occlusion},
        .clear = {.enabled = true, .color = {0, 0, 0, 255}},
        .lod = lod});

    return result;
}

/** Create a smooth sphere.
 *
 * @param world The world
 * @param z Its z position, negative in front of the camera
 * @param radius Its radius
 * @return The sphere
 */
static ecs_entity_t sphere_new(
    ecs_world_t *world,
    float z,
    float radius)
{
    ecs_entity_t result = ecs_new(world);
    ecs_set(world, result, Position, {0, 0, z});
    ecs_set(world, result, Sphere, {.segments = 32, .smooth = true, .radius = radius});
    ecs_set(world, result, Rgb, {255, 255, 255});

    return result;
}

/** Get the index count of a level of the mesh of a shape.
 *
 * @param world The world
 * @param e The shape
 * @param level The level
 * @return The indices of the mesh of the level
 */
static int64_t level_indices(
    ecs_world_t *world,
    ecs_entity_t e,
    int32_t level)
{
    box_mesh_cache_t *cache = box_mesh_cache_of(world);
    const ShapeMesh *sm = ecs_get(world, e, ShapeMesh);
    test_assert(sm != NULL && sm->mesh != 0);
    const box_mesh_t *mesh = box_mesh_cache_get(cache, box_mesh_cache_lod(cache, sm->mesh, level));
    test_assert(mesh != NULL);

    return (int64_t)mesh->index_count;
}

/** Run frames and wait until the backend rendered them.
 *
 * @param world The world
 * @param count Frames
 */
static void frames(
    ecs_world_t *world,
    int32_t count)
{
    for (int32_t i = 0; i < count; i ++) {
        ecs_progress(world, 0);
        box_render_sync(world);
    }
}

void MeshLod_levels_by_distance(void) {
    ecs_world_t *world = world_new();
    ecs_entity_t camera = camera_new(world);
    ecs_entity_t view = view_new(world, camera, lod_three, true, false);
    ecs_entity_t near = sphere_new(world, -5, 1);
    sphere_new(world, -20, 1);
    sphere_new(world, -60, 1);
    frames(world, 2);

    box_render_cull_stats_t stats;
    test_bool(box_render_gpu_cull_stats(world, view, &stats), true);
    test_int(stats.visible, 3);
    test_int(stats.levels[0], 1);
    test_int(stats.levels[1], 1);
    test_int(stats.levels[2], 1);
    test_assert(level_indices(world, near, 2) < level_indices(world, near, 0));
    test_int(stats.indices, level_indices(world, near, 0) + level_indices(world, near, 1) +
        level_indices(world, near, 2));

    ecs_fini(world);
}

void MeshLod_projected_radius(void) {
    ecs_world_t *world = world_new();
    ecs_entity_t camera = camera_new(world);
    ecs_entity_t view = view_new(world, camera, (LodSettings){0}, true, false);
    ecs_entity_t manual = view_new(world, camera, lod_three, true, false);
    ecs_entity_t sphere = 0;
    for (int32_t i = 0; i < 4; i ++) {
        sphere = sphere_new(world, -4, 1);
        sphere_new(world, -10, 1);
        sphere_new(world, -20, 1);
        sphere_new(world, -40, 1);
    }

    frames(world, 2);
    box_render_cull_stats_t stats;
    test_bool(box_render_gpu_cull_stats(world, view, &stats), true);
    test_int(stats.visible, 16);
    for (int32_t l = 0; l < 4; l ++) {
        test_int(stats.levels[l], 4);
    }

    test_bool(box_render_gpu_cull_stats(world, manual, &stats), true);
    test_int(stats.visible, 16);
    test_int(stats.levels[0], 8);
    test_int(stats.levels[1], 4);
    test_int(stats.levels[2], 4);

    const float heights[] = {4, 10, 20, 40, 4};
    for (int32_t i = 0; i < 5; i ++) {
        ecs_set(world, camera, Camera, {.ortho = true, .ortho_height = heights[i],
            .near_ = 0.1f, .far_ = 1000});
        frames(world, 2);
        test_bool(box_render_gpu_cull_stats(world, view, &stats), true);
        test_int(stats.visible, 16);
        test_int(stats.levels[i % 4], 16);
        test_int(stats.indices, level_indices(world, sphere, i % 4) * 16);
    }

    ecs_fini(world);
}

void MeshLod_second_view_without_lod(void) {
    ecs_world_t *world = world_new();
    ecs_entity_t camera = camera_new(world);
    ecs_entity_t reduced = view_new(world, camera, lod_three, true, false);
    ecs_entity_t full = view_new(world, camera, (LodSettings){0}, true, false);
    ecs_entity_t sphere = sphere_new(world, -60, 1);
    frames(world, 2);

    box_render_cull_stats_t stats;
    test_bool(box_render_gpu_cull_stats(world, reduced, &stats), true);
    test_int(stats.visible, 1);
    test_int(stats.levels[2], 1);
    test_int(stats.indices, level_indices(world, sphere, 2));

    test_bool(box_render_gpu_cull_stats(world, full, &stats), true);
    test_int(stats.visible, 1);
    test_int(stats.levels[0], 1);
    test_int(stats.levels[2], 0);
    test_int(stats.indices, level_indices(world, sphere, 0));

    ecs_fini(world);
}

void MeshLod_flat_cylinder_and_box_not_reduced(void) {
    ecs_world_t *world = world_new();
    ecs_entity_t camera = camera_new(world);
    ecs_entity_t view = view_new(world, camera, lod_three, true, false);
    ecs_entity_t cylinder = ecs_new(world);
    ecs_set(world, cylinder, Position, {-2, 0, -60});
    ecs_set(world, cylinder, Cylinder, {.segments = 32, .smooth = false, .length = 2,
        .radius = 1});
    ecs_set(world, cylinder, Rgb, {255, 255, 255});
    ecs_entity_t box = ecs_new(world);
    ecs_set(world, box, Position, {2, 0, -60});
    ecs_set(world, box, Box, {2, 2, 2});
    ecs_set(world, box, Rgb, {255, 255, 255});
    frames(world, 2);

    box_render_cull_stats_t stats;
    test_bool(box_render_gpu_cull_stats(world, view, &stats), true);
    test_int(stats.visible, 2);
    test_int(stats.levels[0], 2);
    test_int(stats.levels[1], 0);
    test_int(stats.levels[2], 0);
    test_int(stats.indices, level_indices(world, cylinder, 0) + level_indices(world, box, 0));

    ecs_fini(world);
}

void MeshLod_shadow_one_level_coarser(void) {
    ecs_world_t *world = world_new();
    ecs_entity_t camera = camera_new(world);
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera,
        .culling = {.enabled = true},
        .clear = {.enabled = true, .color = {0, 0, 0, 255}}, .lighting.enabled = true,
        .shadows = {.enabled = true, .depth_bias = 2, .normal_offset = 1.5f,
            .cascades = 1, .resolution = 1024, .max_distance = 100, .split_lambda = 0.5f,
            .filter_size = 3},
        .lod = lod_three});
    ecs_singleton_set(world, AmbientLight, {.intensity = 0});
    ecs_entity_t sun = ecs_new(world);
    ecs_set(world, sun, Rotation, {(float)GLM_PI_4, 0, 0});
    ecs_set(world, sun, DirectionalLight, {.intensity = GLM_PIf});
    ecs_entity_t near = sphere_new(world, -5, 1);
    sphere_new(world, -20, 1);
    sphere_new(world, -60, 1);
    frames(world, 1);

    box_render_cull_stats_t stats;
    test_bool(box_render_gpu_cull_frustum(world, view, -1, &stats), true);
    test_int(stats.visible, 3);
    test_int(stats.levels[0], 1);
    test_int(stats.levels[1], 1);
    test_int(stats.levels[2], 1);

    // the static casters of the cascade, which keeps them in its cache wherever the camera
    // moves, pick their levels at the distance its slice starts at, one level coarser
    test_bool(box_render_gpu_cull_frustum(world, view, BOX_GPU_CASCADE_STATIC(0, 0), &stats),
        true);
    test_int(stats.visible, 3);
    test_int(stats.levels[0], 0);
    test_int(stats.levels[1], 3);
    test_int(stats.levels[2], 0);
    test_int(stats.indices, 3 * level_indices(world, near, 1));

    test_bool(box_render_gpu_cull_stats(world, view, &stats), true);
    test_int(stats.casters_visible, 3);
    test_int(stats.casters_levels[0], 0);
    test_int(stats.casters_levels[1], 3);
    test_int(stats.casters_levels[2], 0);

    ecs_fini(world);
}

/** Get the index count of a level of the mesh a shape resolved against its surface.
 *
 * @param world The world
 * @param e The shape
 * @param level The level
 * @return The indices of the resolved mesh of the level
 */
static int64_t resolved_level_indices(
    ecs_world_t *world,
    ecs_entity_t e,
    int32_t level)
{
    box_mesh_cache_t *cache = box_mesh_cache_of(world);
    const ShapeMesh *sm = ecs_get(world, e, ShapeMesh);
    test_assert(sm != NULL && sm->mesh != 0);
    const box_mesh_t *mesh = box_mesh_cache_get(cache,
        box_mesh_cache_lod(cache, sm->mesh, level));
    test_assert(mesh != NULL);

    return (int64_t)mesh->index_count;
}

void MeshLod_far_lathe_and_sweep_level_2(void) {
    ecs_world_t *world = world_new();
    ecs_entity_t camera = camera_new(world);
    ecs_entity_t view = view_new(world, camera, lod_three, true, false);
    test_assert(ecs_script(world, { .code =
        "using box.transform\n"
        "using box.geometry\n"
        "using box.material\n"
        "vase {\n"
        "  Path2D: {start: {0, 0}, segments: [{kind: Line, end: {0.4, 0}},\n"
        "    {kind: CatmullRom, end: {0.75, 0.6}}, {kind: CatmullRom, end: {0.5, 1.8}}]}\n"
        "}\n"
        "round {\n"
        "  Path2D: {start: {0.3, 0}, closed: true, segments: [\n"
        "    {kind: CatmullRom, end: {0, 0.3}}, {kind: CatmullRom, end: {-0.3, 0}},\n"
        "    {kind: CatmullRom, end: {0, -0.3}}, {kind: CatmullRom, end: {0.3, 0}}]}\n"
        "}\n"
        "round_section { Profile2D: {outer: round} }\n"
        "bend {\n"
        "  Path3D: {start: {-1, 0, 0}, segments: [{kind: CatmullRom, end: {0, 0.5, 0}},\n"
        "    {kind: CatmullRom, end: {1, 0, 0}}]}\n"
        "}\n"
        "lathe {\n"
        "  Position: {-2, 0, -60}\n"
        "  Lathe: {profile: vase, cap_start: true, cap_end: true, segments: 32, rings: 24}\n"
        "  Rgb: {255, 255, 255}\n"
        "}\n"
        "sweep {\n"
        "  Position: {2, 0, -60}\n"
        "  Sweep: {path: bend, profile: round_section, segments: 16, rings: 32}\n"
        "  Rgb: {255, 255, 255}\n"
        "}\n" }) != 0);
    ecs_entity_t lathe = ecs_lookup(world, "lathe");
    ecs_entity_t sweep = ecs_lookup(world, "sweep");
    frames(world, 2);

    test_assert(resolved_level_indices(world, lathe, 2) <
        resolved_level_indices(world, lathe, 0));
    test_assert(resolved_level_indices(world, sweep, 2) <
        resolved_level_indices(world, sweep, 0));
    box_render_cull_stats_t stats;
    test_bool(box_render_gpu_cull_stats(world, view, &stats), true);
    test_int(stats.visible, 2);
    test_int(stats.levels[0], 0);
    test_int(stats.levels[2], 2);
    test_int(stats.indices, resolved_level_indices(world, lathe, 2) +
        resolved_level_indices(world, sweep, 2));

    ecs_fini(world);
}

void MeshLod_levels_per_view(void) {
    LodSettings fade = lod_three;
    fade.fade = 0.2f;
    const struct {
        LodSettings lod;
        bool culling, occlusion;
        int32_t visible;
        struct {
            float x, z, radius;
            bool ranged;
            int32_t levels;
        } spheres[3];
    } views[] = {
        {lod_three, true, false, 1, {{0, -40, 30, false, 1}}},
        {{.levels = 1, .distances = {0, 1, 2, 3}}, true, false, 1, {{0, -60, 1, false, 1}}},
        {lod_three, false, false, 3, {{0, -5, 1, false, 1}, {0, -60, 1, false, 4},
            {0, 60, 1, false, 4}}},
        {lod_three, true, true, 2, {{3, -5, 1, false, 1}, {0, -60, 1, false, 4}}},
        {fade, true, false, -1, {{0, -11, 1, true, 3}}},
        {fade, true, false, -1, {{0, -11, 1, false, 1}}},
        {fade, true, false, -1, {{0, -20, 1, true, 2}}}
    };
    int32_t count = (int32_t)(sizeof(views) / sizeof(views[0]));
    ecs_entity_t view[7], sphere[7][3] = {{0}};
    int32_t i, j, l;

    ecs_world_t *world = world_new();
    for (i = 0; i < count; i ++) {
        ecs_entity_t scene = ecs_new(world);
        ecs_add(world, scene, Scene);
        ecs_set(world, ecs_new_w_pair(world, EcsChildOf, scene), MeshShader, {.draw_range = true});
        ecs_entity_t camera = camera_new(world);
        ecs_add_pair(world, camera, EcsChildOf, scene);
        view[i] = view_new(world, camera, views[i].lod, views[i].culling, views[i].occlusion);
        for (j = 0; j < 3 && views[i].spheres[j].levels; j ++) {
            sphere[i][j] = sphere_new(world, views[i].spheres[j].z, views[i].spheres[j].radius);
            ecs_add_pair(world, sphere[i][j], EcsChildOf, scene);
            ecs_set(world, sphere[i][j], Position, {views[i].spheres[j].x, 0,
                views[i].spheres[j].z});
            if (views[i].spheres[j].ranged) {
                ecs_set(world, sphere[i][j], DrawRange, {.far_ = 500});
            }
        }
    }

    frames(world, 3);

    for (i = 0; i < count; i ++) {
        box_render_cull_stats_t stats;
        int32_t levels[3] = {0, 0, 0};
        int64_t indices = 0;
        for (j = 0; j < 3 && sphere[i][j]; j ++) {
            for (l = 0; l < 3; l ++) {
                if (views[i].spheres[j].levels & (1 << l)) {
                    levels[l] ++;
                    indices += level_indices(world, sphere[i][j], l);
                }
            }
        }

        test_bool(box_render_gpu_cull_stats(world, view[i], &stats), true);
        if (views[i].visible >= 0) {
            test_int(stats.visible, views[i].visible);
        }

        test_int(stats.levels[0], levels[0]);
        test_int(stats.levels[1], levels[1]);
        test_int(stats.levels[2], levels[2]);
        test_int(stats.indices, indices);
    }

    ecs_fini(world);
}

void MeshLod_levels_up_to_last_distinct(void) {
    ecs_world_t *world = world_new();
    ecs_entity_t camera = camera_new(world);
    ecs_entity_t view = view_new(world, camera,
        (LodSettings){.levels = 4, .distances = {0, 10, 30, 50}}, true, false);
    ecs_entity_t near = ecs_new(world);
    ecs_set(world, near, Position, {0, 0, -5});
    ecs_set(world, near, Sphere, {.segments = 4, .smooth = true, .radius = 1});
    ecs_set(world, near, Rgb, {255, 255, 255});
    ecs_entity_t far = ecs_new(world);
    ecs_set(world, far, Position, {0, 0, -80});
    ecs_set(world, far, Sphere, {.segments = 4, .smooth = true, .radius = 1});
    ecs_set(world, far, Rgb, {255, 255, 255});
    frames(world, 3);

    test_assert(level_indices(world, near, 1) != level_indices(world, near, 0));
    test_int(level_indices(world, near, 3), level_indices(world, near, 1));

    box_render_cull_stats_t stats;
    test_bool(box_render_gpu_cull_stats(world, view, &stats), true);
    test_int(stats.visible, 2);
    test_int(stats.levels[0], 1);
    test_int(stats.levels[1], 1);
    test_int(stats.levels[2], 0);
    test_int(stats.levels[3], 0);
    test_int(stats.indices, level_indices(world, near, 0) + level_indices(world, far, 1));

    ecs_fini(world);
}

void MeshLod_projected_variants(void) {
    ecs_world_t *world = world_new();
    ecs_entity_t camera = camera_new(world);
    ecs_entity_t view = view_new(world, camera, (LodSettings){0}, true, true);
    ecs_entity_t cloth = 0;
    for (int i = 0; i < 24; i ++) {
        cloth = ecs_new(world);
        ecs_set(world, cloth, Position, {0, 0.4f, -2});
        ecs_set(world, cloth, Cloth, {.columns = 14, .rows = 12,
            .width = 0.60f + i * 0.001f, .height = 0.8f});
        ecs_set(world, cloth, Rgb, {200, 60, 20});
    }
    const float heights[] = {0.4f, 0.75f, 1.5f, 3, 0.4f};
    for (int i = 0; i < 5; i ++) {
        ecs_set(world, camera, Camera, {.ortho = true, .ortho_height = heights[i],
            .near_ = 0.1f, .far_ = 100});
        frames(world, 2);
        box_render_cull_stats_t stats;
        test_bool(box_render_gpu_cull_stats(world, view, &stats), true);
        test_int(stats.visible, 24);
        test_int(stats.levels[i % 4], 24);
        test_int(stats.indices, 24 * level_indices(world, cloth, i % 4));
    }
    ecs_fini(world);
}

void MeshLod_projected_batch_scale(void) {
    ecs_world_t *world = world_new();
    ecs_entity_t camera = camera_new(world);
    ecs_set(world, camera, Camera, {.ortho = true, .ortho_height = 10,
        .near_ = 0.1f, .far_ = 100});
    ecs_entity_t view = view_new(world, camera, (LodSettings){0}, true, false);
    ecs_entity_t first = sphere_new(world, -10, 1);
    ecs_entity_t second = sphere_new(world, -15, 1);
    sphere_new(world, -20, 1);
    const float scales[][2] = {{1, 1}, {2, 1}, {2, 2}, {1, 1}};
    const int near[] = {0, 1, 2, 0};
    for (int i = 0; i < 4; i ++) {
        float a = scales[i][0], b = scales[i][1];
        ecs_set(world, first, Scale, {a, a, a});
        ecs_set(world, second, Scale, {b, b, b});
        frames(world, 2);
        box_render_cull_stats_t stats;
        test_bool(box_render_gpu_cull_stats(world, view, &stats), true);
        test_int(stats.visible, 3);
        test_int(stats.levels[0], near[i]);
        test_int(stats.levels[1], 3 - near[i]);
        test_int(stats.indices, near[i] * level_indices(world, first, 0) +
            (3 - near[i]) * level_indices(world, first, 1));
    }
    ecs_fini(world);
}
