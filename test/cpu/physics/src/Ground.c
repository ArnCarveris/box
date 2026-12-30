/**
 * @file Ground.c
 * @brief Rigid bodies on the ground of a Terrain.
 *
 * The null backend computes no image, so the tests store the copies of the images of the query
 * tiles themselves every frame, of a known height function and of a rule that is 1 where x is
 * positive.
 */

#include <box.h>
#include <bake_test.h>
#include <math.h>
#include "render.h"
#include "texture.h"
#include "terrain.h"

/** Height of the ground at the origin */
static float ground_base;

/** Get the height of the ground, a plane that rises to +X and more to +Z.
 *
 * @param x X
 * @param z Z
 * @return The height
 */
static double ground_height(
    double x,
    double z)
{
    return (double)ground_base + 0.05 * x + 0.1 * z;
}

/** Store the image of a texture and its revision.
 *
 * @param world The world
 * @param e The texture
 * @param data The texels, which are taken
 * @param n Texels along an edge
 * @param format Their format
 * @param revision The revision
 */
static void ground_store(
    ecs_world_t *world,
    ecs_entity_t e,
    void *data,
    int32_t n,
    int32_t format,
    int32_t revision)
{
    box_textures_t *textures = box_textures_get(world);
    box_texture_readback_store(textures, box_texture_readback_get(textures, e), data, n, n,
        format, (uint32_t)revision, 0);
    box_texture_status(world, e, LoadReady, revision, NULL);
}

/** Store the images of the query tiles that are not of a revision yet.
 *
 * @param world The world
 * @param terrain The terrain
 * @param revision The revision
 */
static void ground_fill(
    ecs_world_t *world,
    ecs_entity_t terrain,
    int32_t revision)
{
    int32_t count;
    box_terrain_query_tile_t *const *tiles = box_terrain_query_tiles(world, terrain, &count);
    for (int32_t k = 0; k < count; k ++) {
        const box_terrain_query_tile_t *t = tiles[k];
        const box_terrain_query_control_t *c = t->control;
        int32_t n = t->texels;
        box_texture_copy_t copy = {0};
        if (!box_texture_readback(world, t->heights, &copy) || copy.revision < revision) {
            float *data = ecs_os_malloc_n(float, n * n);
            double step = t->window[2] / (n - 1);
            for (int32_t i = 0; i < n * n; i ++) {
                data[i] = (float)ground_height(t->window[0] + (i % n) * step,
                    t->window[1] + (double)(i / n) * step);
            }

            ground_store(world, t->heights, data, n, ReadbackR32Float, revision);
        }

        for (int32_t i = 0; c && i < c->rule_count; i ++) {
            if (!box_texture_readback(world, c->rules[i], &copy)) {
                int32_t size = c->texels * c->texels * 4;
                uint8_t *data = ecs_os_malloc(size);
                double step = c->window[2] / (c->texels - 1);
                for (int32_t j = 0; j < size; j ++) {
                    data[j] = c->window[0] + (j / 4 % c->texels) * step > 0 ? 255 : 0;
                }

                ground_store(world, c->rules[i], data, c->texels, ReadbackRGBA8, 1);
            }
        }
    }
}

/** Progress a world by frames of a 60th of a second and store the images of new query tiles.
 *
 * @param world The world
 * @param terrain The terrain
 * @param revision The revision of the heights
 * @param frames Number of frames
 */
static void ground_frames(
    ecs_world_t *world,
    ecs_entity_t terrain,
    int32_t revision,
    int32_t frames)
{
    for (int32_t i = 0; i < frames; i ++) {
        ecs_progress(world, 1.0f / 60.0f);
        ground_fill(world, terrain, revision);
    }
}

/** Create a world from a scene with a terrain named land, whose ground at the origin is at 2.
 *
 * @param scene The scene
 * @param terrain Receives the terrain
 * @return The world
 */
static ecs_world_t* ground_world(
    const char *scene,
    ecs_entity_t *terrain)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ground_base = 2;
    test_int(ecs_script_run(world, "ground", scene, NULL), 0);
    *terrain = ecs_lookup(world, "land");

    return world;
}

/** Get how far a body is above the ground below it.
 *
 * @param world The world
 * @param name The body
 * @return The distance from the ground to its center
 */
static double ground_above(
    const ecs_world_t *world,
    const char *name)
{
    const Position *p = ecs_get(world, ecs_lookup(world, name), Position);

    return p->y - ground_height(p->x, p->z);
}

/** A terrain and balls that do not roll away in the time of a test */
static const char *ground_scene =
    "using box.transform\n"
    "using box.geometry\n"
    "using box.texture\n"
    "using box.terrain\n"
    "using box.physics\n"
    "zero { nodes.Constant: {value: {0, 0, 0, 0}} }\n"
    "flat { nodes.Split: {input: zero, channel: ChannelR} }\n"
    "land {\n"
    "  Terrain: {height: flat, extent: 40, extent_z: 24, tile_size: 16, resolution: 17,\n"
    "    levels: 2, budget: 1000, query_spacing: 0.5, query_radius: 8}\n"
    "  RigidBody: {kind: Static}\n"
    "  mark { Position: {5, 9, 5}; Rectangle: {size: {4, 4}} }\n"
    "}\n"
    "prefab Ball { Sphere: {radius: 0.5}; RigidBody: {} }\n"
    "near : Ball { Position: {5, 6, 5} }\n"
    "far : Ball { Position: {-33.3, 3.5, 17.2} }\n";

void Ground_bodies_rest_on_heights(void) {
    ecs_entity_t terrain;
    ecs_world_t *world = ground_world(ground_scene, &terrain);

    for (int32_t i = 0; i < 30; i ++) {
        ecs_progress(world, 1.0f / 60.0f);
    }

    test_assert(ecs_get(world, ecs_lookup(world, "near"), Position)->y == 6);
    ground_frames(world, terrain, 1, 90);
    test_assert(fabs(ground_above(world, "near") - 0.503) < 0.01);
    test_assert(fabs(ground_above(world, "far") - 0.503) < 0.01);

    ecs_fini(world);
}

void Ground_follows_changed_heights(void) {
    ecs_entity_t terrain;
    ecs_world_t *world = ground_world(ground_scene, &terrain);

    ground_frames(world, terrain, 1, 60);
    ground_base = -1;
    ground_frames(world, terrain, 2, 90);
    test_assert(fabs(ground_above(world, "near") - 0.503) < 0.01);

    ecs_fini(world);
}

void Ground_player_waits_and_stands(void) {
    ecs_entity_t terrain;
    ecs_world_t *world = ground_world(ground_scene, &terrain);
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Position, { 0, 4.2, 0 });
    ecs_add(world, e, FirstPersonController);
    ecs_get_mut(world, e, FirstPersonController)->physics = true;
    ecs_get_mut(world, e, FirstPersonController)->ground = -50;
    ecs_entity_t hull = ecs_new(world);
    ecs_set(world, hull, Position, { 5, 10, 5 });
    ecs_set(world, hull, Box, { 1, 1, 1 });
    ecs_add(world, hull, RigidBody);
    ecs_set(world, hull, Buoyancy, { .size = { 1, 1, 1 }, .level = 100 });

    for (int32_t i = 0; i < 30; i ++) {
        ecs_progress(world, 1.0f / 60.0f);
    }

    test_assert(fabs(ecs_get(world, e, Position)->y - 4.2) < 0.02);
    ground_frames(world, terrain, 1, 60);
    test_assert(fabsf(ecs_get(world, hull, RigidBody)->velocity[1]) < 0.1f);
    test_bool(ecs_get(world, e, FirstPersonController)->grounded, true);
    test_assert(fabs(ecs_get(world, e, Position)->y - 3.7) < 0.03);

    ecs_fini(world);
}

void Ground_materials_have_friction(void) {
    ecs_entity_t terrain;
    ecs_world_t *world = ground_world(
        "using box.transform\n"
        "using box.geometry\n"
        "using box.texture\n"
        "using box.terrain\n"
        "using box.physics\n"
        "ice { TerrainMaterial: {}; SurfaceFriction: {0} }\n"
        "rough { TerrainMaterial: {}; SurfaceFriction: {1} }\n"
        "zero { nodes.Constant: {value: {0, 0, 0, 0}} }\n"
        "flat { nodes.Split: {input: zero, channel: ChannelR} }\n"
        "all_ice { Biome: {layers: [{material: ice}]} }\n"
        "all_rough { Biome: {layers: [{material: rough}]} }\n"
        "land {\n"
        "  Terrain: {height: flat, biome: all_ice, extent: 32, tile_size: 16, resolution: 17,\n"
        "    levels: 2, budget: 1000, query_spacing: 0.5, query_radius: 8}\n"
        "  RigidBody: {kind: Static}\n"
        "  square {\n"
        "    Position: {16, 0, 0}\n"
        "    Rectangle: {size: {24, 60}}\n"
        "    TerrainArea: {biome: all_rough}\n"
        "  }\n"
        "}\n"
        "prefab Crate { Box: {1, 0.5, 1}; RigidBody: {friction: 1} }\n"
        "on_ice : Crate { Position: {-16, 1.8, 0}; Rotation: {-0.1, 0, 0} }\n"
        "on_rough : Crate { Position: {16, 3.4, 0}; Rotation: {-0.1, 0, 0} }\n", &terrain);

    ground_frames(world, terrain, 1, 120);
    test_assert(ecs_get(world, ecs_lookup(world, "on_ice"), Position)->z < -0.8);
    test_assert(ecs_get(world, ecs_lookup(world, "on_rough"), Position)->z > -0.2);

    ecs_fini(world);
}
