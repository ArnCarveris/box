#include <box.h>
#include <bake_test.h>

void Benchmark_terrain_without_surface(void)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_singleton_set(world, App, {
        .headless = true, .benchmark = true, .timeout = 4, .unguarded = true
    });
    test_assert(ecs_script_run(world, "benchmark_terrain",
        "using box.transform\n"
        "using box.texture\n"
        "using box.terrain\n"
        "using box.camera\n"
        "using box.view\n"
        "camera {\n"
        "  Position: {0, 10, 20}\n"
        "  Camera: {fov: 60}\n"
        "}\n"
        "view { View: {camera: camera} }\n"
        "hills {\n"
        "  bumps { nodes.Noise: {frequency: 0.05, octaves: 2, seed: 4} }\n"
        "  height { nodes.Multiply: {a: bumps, b_value: {6, 6, 6, 6}} }\n"
        "  Terrain: {height: height, tile_size: 32, resolution: 33, levels: 3,\n"
        "    lod_distance: 64, min_height: -8, max_height: 8, budget: 64}\n"
        "}\n", NULL) == 0);

    box_app_run(world);

    ecs_entity_t hills = ecs_lookup(world, "hills");
    const TerrainQueryStatus *status = ecs_get(world, hills, TerrainQueryStatus);
    test_assert(status != NULL);
    test_assert(status->tiles > 0);
    test_int(status->resident, status->tiles);
    test_int(status->pending, 0);
    ecs_iter_t it = ecs_each(world, Surface);
    test_bool(ecs_each_next(&it), true);
    ecs_iter_fini(&it);
    ecs_fini(world);
}
