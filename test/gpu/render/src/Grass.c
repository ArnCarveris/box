/**
 * @file Grass.c
 * @brief Tests for the grass blades the GPU places and draws around the camera (box.grass,
 * gpu_grass.c): the blades stand on the plane or the terrain, take their level of detail from
 * their distance, thin out and widen further away, stay where they are as the camera moves and
 * across a move of the render origin, follow the mask of the terrain, gather in clumps that share
 * their facing, never draw thinner than about a pixel, vary in color over the world, render lit,
 * take a stiffness and the phase of their clump in the wind, bend and move in it, show its gusts
 * as bands of light that roll downwind, show in the GPU stats, cast shadows into the cascades of
 * the sun within their shadow distance and into the spot and point light tiles only with
 * shadow_lights, and are culled behind what hides them from a view that culls by occlusion,
 * from its camera of the frame.
 *
 * The scenes are test/assets/grass/plane.flecs and test/assets/grass/terrain.flecs.
 */

#include <box.h>
#include <bake_test.h>
#include <math.h>
#include <stdlib.h>
#include "render.h"
#include "render_test.h"
#include "terrain.h"
#include "gpu_probes.h"

#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#include <stb_image.h>

/** Seconds of a frame */
#define GR_DELTA (1.0f / 60.0f)

/** Width and height of the captured image, large enough that the blades near the camera are
 * wider than a pixel and none of them thin out for it */
#define GR_WIDTH (640)
#define GR_HEIGHT (480)

/** Width and height of a small image, where the blades near the camera are thinner than a
 * pixel */
#define GR_SMALL_WIDTH (64)
#define GR_SMALL_HEIGHT (48)

/** Frames a test waits at most for the tiles of the terrain */
#define GR_FRAMES (360)

/** Largest distance between a blade and its match in another frame, in meters */
#define GR_MATCH_EPS (1e-3f)

/** Quanta per meter of the map that matches blades */
#define GR_QUANTA (256.0)

/** Meters the line from the eye to the tip of a blade clears the terrain by where it shows */
#define GR_SHOW_MARGIN (0.1f)

/** Meters the terrain rises above the line from the eye to the tip of a blade that is buried
 * deeper behind it than the blade is tall */
#define GR_BURIED (1.5f)

/** Create a headless world that renders on the main thread into a capture surface and run a
 * scene of the tests.
 *
 * @param scene The scene file
 * @param small Whether the capture is GR_SMALL_WIDTH x GR_SMALL_HEIGHT, else GR_WIDTH x GR_HEIGHT
 * @param shadows Whether the views keep the shadows of the scene
 * @return The world
 */
static ecs_world_t* gr_world(
    const char *scene,
    bool small,
    bool shadows)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    ecs_entity_t capture = ecs_entity(world, { .name = "capture" });
    ecs_set(world, capture, Surface, {.width = small ? GR_SMALL_WIDTH : GR_WIDTH,
        .height = small ? GR_SMALL_HEIGHT : GR_HEIGHT, .resolution_scale = 1});
    char *path = box_app_locate(scene);
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    if (!shadows) {
        ecs_iter_t it = ecs_each(world, View);
        while (ecs_each_next(&it)) {
            View *v = ecs_field(&it, View, 0);
            for (int32_t i = 0; i < it.count; i ++) {
                v[i].shadows.enabled = false;
            }
        }
    }

    return world;
}

/** Run frames and wait for the backend after each.
 *
 * @param world The world
 * @param count Frames
 */
static void gr_frames(
    ecs_world_t *world,
    int32_t count)
{
    int32_t i;
    for (i = 0; i < count; i ++) {
        ecs_progress(world, GR_DELTA);
        box_render_sync(world);
    }
}

/** Look up an entity of the scene.
 *
 * @param world The world
 * @param path Its path
 * @return The entity
 */
static ecs_entity_t gr_lookup(
    ecs_world_t *world,
    const char *path)
{
    ecs_entity_t result = ecs_lookup(world, path);
    test_assert(result != 0);

    return result;
}

/** Get the local position of an entity.
 *
 * @param world The world
 * @param e The entity
 * @param out Receives the position
 */
static void gr_position(
    ecs_world_t *world,
    ecs_entity_t e,
    float out[3])
{
    const WorldTransform *t = ecs_get(world, e, WorldTransform);
    test_assert(t != NULL);
    out[0] = t->position[0];
    out[1] = t->position[1];
    out[2] = t->position[2];
}

/** Read back the blades of a Grass.
 *
 * @param world The world
 * @param grass The Grass entity
 * @param out Receives box_render_grass_blade_t, initialized by the caller
 */
static void gr_blades(
    ecs_world_t *world,
    ecs_entity_t grass,
    ecs_vec_t *out)
{
    ecs_vec_clear(out);
    test_bool(box_render_gpu_grass_blades(world, grass, out), true);
}

/** Get the horizontal distance of a blade from a point.
 *
 * @param b The blade
 * @param p The point
 * @return The distance in x and z
 */
static float gr_flat_distance(
    const box_render_grass_blade_t *b,
    const float p[3])
{
    float dx = b->position[0] - p[0], dz = b->position[2] - p[2];

    return sqrtf(dx * dx + dz * dz);
}

/** Get the key of a quantum of the map that matches blades.
 *
 * @param x Absolute x
 * @param z Absolute z
 * @return The key
 */
static uint64_t gr_key(
    int64_t x,
    int64_t z)
{
    return ((uint64_t)(uint32_t)(int32_t)x << 32) | (uint64_t)(uint32_t)(int32_t)z;
}

/** Map the blades of a frame by the quantum of their absolute x and z.
 *
 * @param blades The blades
 * @param origin X and z of the render origin of the frame
 * @param out Receives the index plus one of a blade per quantum
 */
static void gr_map(
    const ecs_vec_t *blades,
    const double origin[2],
    ecs_map_t *out)
{
    int32_t i;
    ecs_map_init(out, NULL);
    for (i = 0; i < ecs_vec_count(blades); i ++) {
        const box_render_grass_blade_t *b = ecs_vec_get_t(blades, box_render_grass_blade_t, i);
        int64_t x = llround(((double)b->position[0] + origin[0]) * GR_QUANTA);
        int64_t z = llround(((double)b->position[2] + origin[1]) * GR_QUANTA);
        *ecs_map_ensure(out, gr_key(x, z)) = (ecs_map_val_t)(i + 1);
    }
}

/** Find the blade of another frame at the absolute place of a blade, with the same size.
 *
 * @param blades The blades of the other frame
 * @param map Their map (gr_map)
 * @param origin X and z of the render origin of the other frame
 * @param b The blade
 * @param at X and z of the render origin of the frame of the blade
 * @return Whether the other frame has it
 */
static bool gr_match(
    const ecs_vec_t *blades,
    ecs_map_t *map,
    const double origin[2],
    const box_render_grass_blade_t *b,
    const double at[2])
{
    double ax = (double)b->position[0] + at[0], az = (double)b->position[2] + at[1];
    int64_t qx = llround(ax * GR_QUANTA), qz = llround(az * GR_QUANTA), dx, dz;
    bool result = false;
    for (dx = -1; dx <= 1 && !result; dx ++) {
        for (dz = -1; dz <= 1 && !result; dz ++) {
            ecs_map_val_t *v = ecs_map_get(map, gr_key(qx + dx, qz + dz));
            if (!v) {
                continue;
            }

            const box_render_grass_blade_t *o = ecs_vec_get_t(blades,
                box_render_grass_blade_t, (int32_t)*v - 1);
            result = fabs((double)o->position[0] + origin[0] - ax) < GR_MATCH_EPS &&
                fabs((double)o->position[2] + origin[1] - az) < GR_MATCH_EPS &&
                fabsf(o->position[1] - b->position[1]) < GR_MATCH_EPS &&
                fabsf(o->height - b->height) < 1e-4f &&
                fabsf(o->yaw - b->yaw) < 1e-4f;
        }
    }

    return result;
}

/** Count the blades of level 0 of a frame in a rectangle ahead of a camera and those of them
 * another frame has at the same absolute place.
 *
 * @param a The blades of the frame
 * @param at X and z of the render origin of the frame
 * @param b The blades of the other frame
 * @param origin X and z of the render origin of the other frame
 * @param x0 Smallest absolute x of the rectangle
 * @param x1 Largest absolute x
 * @param z0 Smallest absolute z
 * @param z1 Largest absolute z
 * @param found Receives the blades the other frame has
 * @return The blades in the rectangle
 */
static int32_t gr_kept(
    const ecs_vec_t *a,
    const double at[2],
    const ecs_vec_t *b,
    const double origin[2],
    double x0,
    double x1,
    double z0,
    double z1,
    int32_t *found)
{
    ecs_map_t map;
    int32_t i, result = 0;
    *found = 0;
    gr_map(b, origin, &map);
    for (i = 0; i < ecs_vec_count(a); i ++) {
        const box_render_grass_blade_t *blade = ecs_vec_get_t(a, box_render_grass_blade_t, i);
        double x = (double)blade->position[0] + at[0], z = (double)blade->position[2] + at[1];
        if (blade->level != 0 || x < x0 || x > x1 || z < z0 || z > z1) {
            continue;
        }

        result ++;
        *found += gr_match(b, &map, origin, blade, at);
    }

    ecs_map_fini(&map);

    return result;
}

/** Check that the backend logged no error.
 *
 * @param world The world
 */
static void gr_expect_no_errors(
    ecs_world_t *world)
{
    box_render_gpu_stats_t stats;
    test_bool(box_render_gpu_stats(world, &stats), true);
    test_int(stats.count.errors, 0);
}

void Grass_plane_places_blades(void) {
    ecs_world_t *world = gr_world("test/assets/grass/plane.flecs", true, false);
    ecs_entity_t meadow = gr_lookup(world, "meadow");
    ecs_entity_t camera = gr_lookup(world, "grass_camera");
    ecs_vec_t blades;
    float eye[3];
    int32_t i, levels[BOX_GRASS_LODS] = {0};
    ecs_vec_init_t(NULL, &blades, box_render_grass_blade_t, 0);
    gr_frames(world, 4);
    gr_position(world, camera, eye);
    gr_blades(world, meadow, &blades);
    test_assert(ecs_vec_count(&blades) > 1000);
    for (i = 0; i < ecs_vec_count(&blades); i ++) {
        const box_render_grass_blade_t *b = ecs_vec_get_t(&blades,
            box_render_grass_blade_t, i);
        float d[3] = {
            b->position[0] - eye[0], b->position[1] - eye[1], b->position[2] - eye[2]
        };
        float distance = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        test_assert(fabsf(b->position[1] - 0.5f) < 1e-4f);
        test_assert(b->level >= 0 && b->level < BOX_GRASS_LODS);
        test_assert(b->height > 0 && b->height <= 0.6f + 1e-4f);
        test_assert(b->width > 0);
        test_assert(b->position[2] < eye[2] + 1.0f);
        levels[b->level] ++;
        if (b->level == 0) {
            test_assert(distance < 12.0f + 1e-3f);
        } else if (b->level == 1) {
            test_assert(distance >= 12.0f - 1e-3f && distance < 40.0f + 1e-3f);
        } else {
            test_assert(distance >= 40.0f - 1e-3f && distance < 120.0f + 1e-3f);
        }
    }

    printf("levels %d %d %d\n", levels[0], levels[1], levels[2]);
    test_assert(levels[0] > 0);
    test_assert(levels[1] > 0);
    test_assert(levels[2] > 0);
    gr_expect_no_errors(world);
    ecs_vec_fini_t(NULL, &blades, box_render_grass_blade_t);
    ecs_fini(world);
}

void Grass_thins_with_distance(void) {
    ecs_world_t *world = gr_world("test/assets/grass/plane.flecs", false, false);
    ecs_entity_t meadow = gr_lookup(world, "meadow");
    ecs_entity_t camera = gr_lookup(world, "grass_camera");
    ecs_vec_t blades;
    float eye[3], near_width = 0, far_width = 0;
    int32_t i, near_count = 0, far_count = 0;
    ecs_vec_init_t(NULL, &blades, box_render_grass_blade_t, 0);
    gr_frames(world, 4);
    gr_position(world, camera, eye);
    gr_blades(world, meadow, &blades);
    for (i = 0; i < ecs_vec_count(&blades); i ++) {
        const box_render_grass_blade_t *b = ecs_vec_get_t(&blades,
            box_render_grass_blade_t, i);
        float d = gr_flat_distance(b, eye);
        if (d >= 4.0f && d < 10.0f) {
            near_count ++;
            near_width += b->width;
        } else if (d >= 60.0f && d < 100.0f) {
            far_count ++;
            far_width += b->width;
        }
    }

    // Blades per square meter of the rings, the share of the rings in view about the same
    double near_density = (double)near_count / (10.0 * 10.0 - 4.0 * 4.0);
    double far_density = (double)far_count / (100.0 * 100.0 - 60.0 * 60.0);
    printf("near %d (%.2f per m2), far %d (%.3f per m2)\n", near_count, near_density,
        far_count, far_density);
    test_assert(near_count > 100);
    test_assert(far_count > 0);
    test_assert(near_density > far_density * 8.0);

    // The blades that stay widen
    test_assert(far_width / (float)far_count > near_width / (float)near_count * 4.0f);
    gr_expect_no_errors(world);
    ecs_vec_fini_t(NULL, &blades, box_render_grass_blade_t);
    ecs_fini(world);
}

void Grass_stays_put_as_camera_moves(void) {
    ecs_world_t *world = gr_world("test/assets/grass/plane.flecs", false, false);
    ecs_entity_t meadow = gr_lookup(world, "meadow");
    ecs_entity_t camera = gr_lookup(world, "grass_camera");
    ecs_vec_t a, b;
    float eye[3];
    double zero[2] = {0, 0};
    int32_t found, count;
    ecs_vec_init_t(NULL, &a, box_render_grass_blade_t, 0);
    ecs_vec_init_t(NULL, &b, box_render_grass_blade_t, 0);
    gr_frames(world, 4);
    gr_position(world, camera, eye);
    gr_blades(world, meadow, &a);

    // Move across the edge of a patch of the grid at x = 0
    ecs_set(world, camera, Position, {eye[0] - 2.37f, eye[1], eye[2] - 0.21f});
    gr_frames(world, 3);
    gr_blades(world, meadow, &b);
    count = gr_kept(&a, zero, &b, zero, eye[0] - 2.0, eye[0] - 0.4, eye[2] - 10.0,
        eye[2] - 5.0, &found);
    printf("kept %d of %d\n", found, count);
    test_assert(count > 50);
    test_assert(found * 100 >= count * 98);
    gr_expect_no_errors(world);
    ecs_vec_fini_t(NULL, &a, box_render_grass_blade_t);
    ecs_vec_fini_t(NULL, &b, box_render_grass_blade_t);
    ecs_fini(world);
}

void Grass_stays_put_across_origin_move(void) {
    ecs_world_t *world = gr_world("test/assets/grass/plane.flecs", false, false);
    ecs_entity_t meadow = gr_lookup(world, "meadow");
    ecs_entity_t camera = gr_lookup(world, "grass_camera");
    ecs_vec_t a, b;
    float eye[3];
    double origin[3];
    int32_t found, count;
    ecs_set(world, camera, Position, {1020, 2.2, 0});
    ecs_vec_init_t(NULL, &a, box_render_grass_blade_t, 0);
    ecs_vec_init_t(NULL, &b, box_render_grass_blade_t, 0);
    gr_frames(world, 4);
    box_render_origin(world, origin);
    double before[2] = { origin[0], origin[2] };
    gr_position(world, camera, eye);
    gr_blades(world, meadow, &a);

    ecs_set(world, camera, Position, {eye[0] + 5.0f, eye[1], eye[2]});
    gr_frames(world, 3);
    box_render_origin(world, origin);
    double after[2] = { origin[0], origin[2] };
    test_assert(before[0] == 0 && after[0] == 1024);
    gr_blades(world, meadow, &b);
    count = gr_kept(&a, before, &b, after, eye[0] + 1.0, eye[0] + 4.0, eye[2] - 10.0,
        eye[2] - 6.0, &found);
    printf("kept %d of %d across the move of the render origin\n", found, count);
    test_assert(count > 50);
    test_assert(found * 100 >= count * 98);
    gr_expect_no_errors(world);
    ecs_vec_fini_t(NULL, &a, box_render_grass_blade_t);
    ecs_vec_fini_t(NULL, &b, box_render_grass_blade_t);
    ecs_fini(world);
}

/** Run frames until the tiles of the terrain around the focus draw and the heights there are
 * resident for the CPU queries, then a few more.
 *
 * @param world The world
 * @param terrain The terrain
 */
static void gr_terrain_wait(
    ecs_world_t *world,
    ecs_entity_t terrain)
{
    int32_t i;
    for (i = 0; i < GR_FRAMES; i ++) {
        const TerrainStatus *status = ecs_get(world, terrain, TerrainStatus);
        if (status && status->drawn && !status->pending &&
            box_terrain_resident(world, terrain, 0, 0, 64, 64))
        {
            break;
        }

        gr_frames(world, 1);
    }

    test_bool(box_terrain_resident(world, terrain, 0, 0, 64, 64), true);
    gr_frames(world, 3);
}

void Grass_follows_terrain_height(void) {
    ecs_world_t *world = gr_world("test/assets/grass/terrain.flecs", true, false);
    ecs_entity_t terrain = gr_lookup(world, "grass_hills");
    ecs_entity_t grass = gr_lookup(world, "grass_unmasked");
    ecs_vec_t blades;
    double origin[3];
    float focus[3] = {32, 0, 32};
    int32_t i, checked = 0;
    test_bool(ecs_has_id(world, terrain, TerrainSampled), true);
    ecs_vec_init_t(NULL, &blades, box_render_grass_blade_t, 0);
    gr_terrain_wait(world, terrain);
    box_terrain_origin(world, terrain, origin);
    gr_blades(world, grass, &blades);
    test_assert(ecs_vec_count(&blades) > 0);
    for (i = 0; i < ecs_vec_count(&blades); i ++) {
        const box_render_grass_blade_t *b = ecs_vec_get_t(&blades,
            box_render_grass_blade_t, i);
        float h = 0;
        if (gr_flat_distance(b, focus) > 24.0f ||
            !box_terrain_height(world, terrain, b->position[0] - origin[0],
                b->position[2] - origin[2], &h))
        {
            continue;
        }

        test_assert(fabsf(b->position[1] - ((float)origin[1] + h)) < 0.05f);
        checked ++;
    }

    printf("checked %d of %d\n", checked, ecs_vec_count(&blades));
    test_assert(checked > 100);
    gr_expect_no_errors(world);
    ecs_vec_fini_t(NULL, &blades, box_render_grass_blade_t);
    ecs_fini(world);
}

void Grass_mask_weighs_density(void) {
    ecs_world_t *world = gr_world("test/assets/grass/terrain.flecs", true, false);
    ecs_entity_t terrain = gr_lookup(world, "grass_hills");
    ecs_vec_t quarter, full, unmasked;
    ecs_vec_init_t(NULL, &quarter, box_render_grass_blade_t, 0);
    ecs_vec_init_t(NULL, &full, box_render_grass_blade_t, 0);
    ecs_vec_init_t(NULL, &unmasked, box_render_grass_blade_t, 0);
    gr_terrain_wait(world, terrain);
    gr_blades(world, gr_lookup(world, "grass_quarter"), &quarter);
    gr_blades(world, gr_lookup(world, "grass_full"), &full);
    gr_blades(world, gr_lookup(world, "grass_unmasked"), &unmasked);
    double q = ecs_vec_count(&quarter), f = ecs_vec_count(&full);
    double u = ecs_vec_count(&unmasked);
    printf("quarter %.0f, full %.0f, unmasked %.0f\n", q, f, u);
    test_assert(f > 1000);
    test_assert(q > f * 0.15 && q < f * 0.35);
    test_assert(u > f * 0.85 && u < f * 1.15);
    gr_expect_no_errors(world);
    ecs_vec_fini_t(NULL, &quarter, box_render_grass_blade_t);
    ecs_vec_fini_t(NULL, &full, box_render_grass_blade_t);
    ecs_vec_fini_t(NULL, &unmasked, box_render_grass_blade_t);
    ecs_fini(world);
}

void Grass_materials_weigh_density(void) {
    ecs_world_t *world = gr_world("test/assets/grass/materials.flecs", true, false);
    ecs_entity_t terrain = gr_lookup(world, "grass_hills");
    const char *names[5] = { "grass_everywhere", "grass_on_meadow", "grass_mixed",
        "grass_on_paving", "grass_short" };
    double counts[5], tallest[5] = {0};
    ecs_vec_t blades;
    int32_t i, k;
    ecs_vec_init_t(NULL, &blades, box_render_grass_blade_t, 0);
    gr_terrain_wait(world, terrain);
    for (i = 0; i < 5; i ++) {
        gr_blades(world, gr_lookup(world, names[i]), &blades);
        counts[i] = ecs_vec_count(&blades);
        for (k = 0; k < ecs_vec_count(&blades); k ++) {
            const box_render_grass_blade_t *b = ecs_vec_get_t(&blades,
                box_render_grass_blade_t, k);
            tallest[i] = b->height > tallest[i] ? b->height : tallest[i];
        }
    }

    /* Meadow and rock weigh 0.5 each: the share of the density is the sum of the weights times
     * the table, 1, 0.5, 0.75, 0 and 1 */
    printf("everywhere %.0f, meadow %.0f, mixed %.0f, paving %.0f, short %.0f\n", counts[0],
        counts[1], counts[2], counts[3], counts[4]);
    printf("tallest everywhere %.3f, short %.3f\n", tallest[0], tallest[4]);
    test_assert(counts[0] > 1000);
    test_assert(counts[1] > counts[0] * 0.4 && counts[1] < counts[0] * 0.6);
    test_assert(counts[2] > counts[0] * 0.65 && counts[2] < counts[0] * 0.85);
    test_assert(counts[3] == 0);
    test_assert(counts[4] > counts[0] * 0.85 && counts[4] < counts[0] * 1.15);
    test_assert(tallest[4] > 0);
    test_assert(tallest[4] < tallest[0] * 0.55);
    gr_expect_no_errors(world);
    ecs_vec_fini_t(NULL, &blades, box_render_grass_blade_t);
    ecs_fini(world);
}

void Grass_stats_show_counts_and_time(void) {
    ecs_world_t *world = gr_world("test/assets/grass/plane.flecs", false, true);
    ecs_singleton_set(world, GpuPanel, { .open = true, .interval = 0 });
    gr_frames(world, 12);

    const GpuStats *s = ecs_singleton_get(world, GpuStats);
    test_bool(s->gpu, true);
    printf("passes %.1f, drawn %.0f of %.0f, levels %.0f %.0f %.0f, %.3f ms\n",
        s->grass.passes, s->grass.drawn, s->grass.generated, s->grass.lod0.drawn,
        s->grass.lod1.drawn, s->grass.lod2.drawn, s->time.grass_ms);
    test_assert(s->grass.passes >= 1);
    test_assert(s->grass.drawn > 0);
    test_assert(s->grass.lod0.drawn > 0);
    test_assert(s->grass.lod1.drawn > 0);
    test_assert(s->grass.lod2.drawn > 0);
    test_assert(s->grass.lod0.generated >= s->grass.lod0.drawn);
    test_assert(s->grass.lod1.generated >= s->grass.lod1.drawn);
    test_assert(s->grass.lod2.generated >= s->grass.lod2.drawn);
    test_assert(s->grass.generated >= s->grass.drawn);

    box_render_gpu_stats_t stats;
    test_bool(box_render_gpu_stats(world, &stats), true);
    test_assert(stats.count.grass_passes > 0);
    test_assert(stats.count.grass_reads > 0);
    if (stats.count.grass_timed) {
        test_assert(stats.count.grass_ns > 0);
        test_bool(s->time.measured, true);
    }

    gr_expect_no_errors(world);
    ecs_fini(world);
}

/** Render the next frame into an image file of the temporary folder and load it.
 *
 * @param world The world
 * @param file Image file
 * @return The RGBA pixels, freed with stbi_image_free
 */
static unsigned char* gr_capture(
    ecs_world_t *world,
    const char *file)
{
    ecs_entity_t e = ecs_lookup(world, "capture");
    ecs_set(world, e, Surface, {.width = GR_WIDTH, .height = GR_HEIGHT,
        .write_to_file = ECS_CONST_CAST(char*, file), .resolution_scale = 1});
    gr_frames(world, 1);

    char *path = flecs_asprintf("%s/%s", ecs_singleton_get(world, AppStatus)->tmp_dir, file);
    int w = 0, h = 0, n = 0;
    unsigned char *result = stbi_load(path, &w, &h, &n, 4);
    test_assert(result != NULL);
    test_int(w, GR_WIDTH);
    test_int(h, GR_HEIGHT);
    ecs_os_free(path);

    return result;
}

/** Set values of the Grass of an entity.
 *
 * @param world The world
 * @param e The Grass entity
 * @param clump_follow How strongly the blades follow their clump
 * @param variation How much the color varies over the world
 */
static void gr_shape(
    ecs_world_t *world,
    ecs_entity_t e,
    float clump_follow,
    float variation)
{
    Grass *g = ecs_ensure(world, e, Grass);
    g->clump_size = 1.5f;
    g->clump_follow = clump_follow;
    g->variation = variation;
    ecs_modified(world, e, Grass);
}

/** Get the mean cosine of the angle between the facings of close blades of level 0 in a
 * rectangle ahead of the camera.
 *
 * @param blades The blades
 * @param eye The camera
 * @param pairs Receives the pairs of close blades
 * @return The mean cosine
 */
static double gr_facing_agreement(
    const ecs_vec_t *blades,
    const float eye[3],
    int32_t *pairs)
{
    ecs_vec_t near_;
    double sum = 0;
    int32_t i, j, count;
    *pairs = 0;
    ecs_vec_init_t(NULL, &near_, box_render_grass_blade_t, 0);
    for (i = 0; i < ecs_vec_count(blades); i ++) {
        const box_render_grass_blade_t *b = ecs_vec_get_t(blades, box_render_grass_blade_t, i);
        float dx = b->position[0] - eye[0], dz = b->position[2] - eye[2];
        if (b->level == 0 && dx > -2.0f && dx < 2.0f && dz > -8.0f && dz < -3.0f) {
            *ecs_vec_append_t(NULL, &near_, box_render_grass_blade_t) = *b;
        }
    }

    count = ecs_vec_count(&near_);
    for (i = 0; i < count; i ++) {
        const box_render_grass_blade_t *a = ecs_vec_get_t(&near_, box_render_grass_blade_t, i);
        for (j = i + 1; j < count; j ++) {
            const box_render_grass_blade_t *b = ecs_vec_get_t(&near_,
                box_render_grass_blade_t, j);
            if (gr_flat_distance(a, b->position) < 0.2f) {
                sum += cos((double)a->yaw - (double)b->yaw);
                (*pairs) ++;
            }
        }
    }

    ecs_vec_fini_t(NULL, &near_, box_render_grass_blade_t);

    return *pairs ? sum / *pairs : 0;
}

void Grass_clumps_share_facing(void) {
    ecs_world_t *world = gr_world("test/assets/grass/plane.flecs", true, false);
    ecs_entity_t meadow = gr_lookup(world, "meadow");
    ecs_entity_t camera = gr_lookup(world, "grass_camera");
    ecs_vec_t blades;
    float eye[3];
    int32_t pairs_free, pairs_clumped;
    ecs_vec_init_t(NULL, &blades, box_render_grass_blade_t, 0);
    gr_position(world, camera, eye);

    gr_shape(world, meadow, 0, 0);
    gr_frames(world, 4);
    gr_blades(world, meadow, &blades);
    double free_ = gr_facing_agreement(&blades, eye, &pairs_free);

    gr_shape(world, meadow, 1, 0);
    gr_frames(world, 3);
    gr_blades(world, meadow, &blades);
    double clumped = gr_facing_agreement(&blades, eye, &pairs_clumped);

    printf("facing agreement %.3f of %d pairs free, %.3f of %d pairs clumped\n", free_,
        pairs_free, clumped, pairs_clumped);
    test_assert(pairs_free > 50);
    test_assert(pairs_clumped > 50);
    test_assert(fabs(free_) < 0.25);
    test_assert(clumped > 0.5);
    gr_expect_no_errors(world);
    ecs_vec_fini_t(NULL, &blades, box_render_grass_blade_t);
    ecs_fini(world);
}

/** Count the blades of level 0 of a Grass.
 *
 * @param blades The blades
 * @return Those of level 0
 */
static int32_t gr_level0(
    const ecs_vec_t *blades)
{
    int32_t i, result = 0;
    for (i = 0; i < ecs_vec_count(blades); i ++) {
        result += ecs_vec_get_t(blades, box_render_grass_blade_t, i)->level == 0;
    }

    return result;
}

void Grass_never_thinner_than_a_pixel(void) {
    ecs_world_t *world = gr_world("test/assets/grass/plane.flecs", false, true);
    ecs_entity_t meadow = gr_lookup(world, "meadow");
    ecs_entity_t camera = gr_lookup(world, "grass_camera");
    ecs_vec_t blades;
    float eye[3];
    int32_t i, large, small;
    ecs_vec_init_t(NULL, &blades, box_render_grass_blade_t, 0);
    gr_frames(world, 4);
    gr_position(world, camera, eye);
    gr_blades(world, meadow, &blades);
    large = gr_level0(&blades);

    // In a small image the blades near the camera are thinner than a pixel
    ecs_set(world, ecs_lookup(world, "capture"), Surface, {.width = GR_SMALL_WIDTH,
        .height = GR_SMALL_HEIGHT, .resolution_scale = 1});
    gr_frames(world, 3);
    gr_blades(world, meadow, &blades);
    small = gr_level0(&blades);
    double pixel = 2.0 * tan(30.0 * GLM_PI / 180.0) / GR_SMALL_HEIGHT;
    for (i = 0; i < ecs_vec_count(&blades); i ++) {
        const box_render_grass_blade_t *b = ecs_vec_get_t(&blades,
            box_render_grass_blade_t, i);
        double d[3] = {
            b->position[0] - eye[0], b->position[1] - eye[1], b->position[2] - eye[2]
        };
        double distance = sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        test_assert((double)b->width >= pixel * distance * 0.995);
    }

    // As many fewer blades as they widen
    printf("level 0 blades %d at %dx%d, %d at %dx%d\n", large, GR_WIDTH, GR_HEIGHT, small,
        GR_SMALL_WIDTH, GR_SMALL_HEIGHT);
    test_assert(small > 0);
    test_assert(small * 10 < large * 6);
    gr_expect_no_errors(world);
    ecs_vec_fini_t(NULL, &blades, box_render_grass_blade_t);
    ecs_fini(world);
}

/** Get the range of the red factor of the tint of the blades.
 *
 * @param blades The blades
 * @param lo Receives the smallest
 * @param hi Receives the largest
 */
static void gr_tint_range(
    const ecs_vec_t *blades,
    float *lo,
    float *hi)
{
    int32_t i;
    *lo = INFINITY;
    *hi = -INFINITY;
    for (i = 0; i < ecs_vec_count(blades); i ++) {
        const box_render_grass_blade_t *b = ecs_vec_get_t(blades, box_render_grass_blade_t, i);
        *lo = b->tint[0] < *lo ? b->tint[0] : *lo;
        *hi = b->tint[0] > *hi ? b->tint[0] : *hi;
    }
}

void Grass_varies_over_world(void) {
    ecs_world_t *world = gr_world("test/assets/grass/plane.flecs", true, false);
    ecs_entity_t meadow = gr_lookup(world, "meadow");
    ecs_vec_t blades;
    float lo, hi;
    ecs_vec_init_t(NULL, &blades, box_render_grass_blade_t, 0);

    gr_shape(world, meadow, 0.7f, 0);
    gr_frames(world, 4);
    gr_blades(world, meadow, &blades);
    test_assert(ecs_vec_count(&blades) > 1000);
    gr_tint_range(&blades, &lo, &hi);
    printf("tint without variation %.3f to %.3f\n", lo, hi);
    test_assert(lo > 0.99f && hi < 1.01f);

    gr_shape(world, meadow, 0.7f, 1);
    gr_frames(world, 3);
    gr_blades(world, meadow, &blades);
    gr_tint_range(&blades, &lo, &hi);
    printf("tint with variation %.3f to %.3f\n", lo, hi);
    test_assert(hi - lo > 0.2f);
    gr_expect_no_errors(world);
    ecs_vec_fini_t(NULL, &blades, box_render_grass_blade_t);
    ecs_fini(world);
}

void Grass_wind_stiffness_and_phase(void) {
    ecs_world_t *world = gr_world("test/assets/grass/plane.flecs", false, false);
    ecs_entity_t meadow = gr_lookup(world, "meadow");
    ecs_entity_t camera = gr_lookup(world, "grass_camera");
    ecs_vec_t blades, near_;
    float eye[3], lo = INFINITY, hi = -INFINITY;
    int32_t i, j, count, pairs = 0, shared = 0, phases[16] = {0}, distinct = 0;
    ecs_vec_init_t(NULL, &blades, box_render_grass_blade_t, 0);
    ecs_vec_init_t(NULL, &near_, box_render_grass_blade_t, 0);

    gr_shape(world, meadow, 0.7f, 0.5f);
    gr_frames(world, 4);
    gr_position(world, camera, eye);
    gr_blades(world, meadow, &blades);
    test_assert(ecs_vec_count(&blades) > 1000);

    // Every blade has its own stiffness and the phase of its clump
    for (i = 0; i < ecs_vec_count(&blades); i ++) {
        const box_render_grass_blade_t *b = ecs_vec_get_t(&blades, box_render_grass_blade_t, i);
        test_assert(b->stiffness >= 0 && b->stiffness <= 1);
        test_assert(b->phase >= 0 && b->phase < 1);
        lo = b->stiffness < lo ? b->stiffness : lo;
        hi = b->stiffness > hi ? b->stiffness : hi;
        phases[(int32_t)(b->phase * 16.0f + 0.5f) & 15] ++;
        float dx = b->position[0] - eye[0], dz = b->position[2] - eye[2];
        if (b->level == 0 && dx > -2.0f && dx < 2.0f && dz > -8.0f && dz < -3.0f) {
            *ecs_vec_append_t(NULL, &near_, box_render_grass_blade_t) = *b;
        }
    }

    for (i = 0; i < 16; i ++) {
        distinct += phases[i] != 0;
    }

    // Close blades mostly share their clump and so the phase of its swing
    count = ecs_vec_count(&near_);
    for (i = 0; i < count; i ++) {
        const box_render_grass_blade_t *a = ecs_vec_get_t(&near_, box_render_grass_blade_t, i);
        for (j = i + 1; j < count; j ++) {
            const box_render_grass_blade_t *b = ecs_vec_get_t(&near_,
                box_render_grass_blade_t, j);
            if (gr_flat_distance(a, b->position) < 0.2f) {
                shared += a->phase == b->phase;
                pairs ++;
            }
        }
    }

    printf("stiffness %.3f to %.3f, %d phases, %d of %d close pairs share it\n", lo, hi,
        distinct, shared, pairs);
    test_assert(lo < 0.3f);
    test_assert(hi > 0.7f);
    test_assert(distinct >= 12);
    test_assert(pairs > 100);
    test_assert(shared * 2 > pairs);
    gr_expect_no_errors(world);
    ecs_vec_fini_t(NULL, &near_, box_render_grass_blade_t);
    ecs_vec_fini_t(NULL, &blades, box_render_grass_blade_t);
    ecs_fini(world);
}

/** Get the GPU stats of a world.
 *
 * @param world The world
 * @return The stats
 */
static box_render_gpu_stats_t gr_stats(
    ecs_world_t *world)
{
    box_render_gpu_stats_t result;
    test_bool(box_render_gpu_stats(world, &result), true);

    return result;
}

void Grass_fields_prepare_blades(void) {
    ecs_world_t *world = gr_world("test/assets/grass/materials.flecs", false, true);
    ecs_remove(world, gr_lookup(world, "grass_everywhere"), Grass);
    ecs_remove(world, gr_lookup(world, "grass_mixed"), Grass);
    ecs_remove(world, gr_lookup(world, "grass_on_paving"), Grass);
    ecs_remove(world, gr_lookup(world, "grass_short"), Grass);
    ecs_entity_t meadow = gr_lookup(world, "grass_on_meadow");
    Grass *g = ecs_get_mut(world, meadow, Grass);
    g->field_pixels = 10;
    g->shadow_distance = 60;
    ecs_modified(world, meadow, Grass);
    ecs_entity_t view = gr_lookup(world, "grass_view");
    ecs_get_mut(world, view, View)->shadows.enabled = true;
    ecs_modified(world, view, View);
    ecs_entity_t camera = gr_lookup(world, "grass_walker");
    Camera *c = ecs_get_mut(world, camera, Camera);
    c->ortho = true;
    c->ortho_height = 128;
    ecs_modified(world, camera, Camera);
    gr_terrain_wait(world, gr_lookup(world, "grass_hills"));
    box_render_gpu_stats_t far_view = gr_stats(world);
    test_int(far_view.count.grass_cascades, 0);

    ecs_get_mut(world, camera, Camera)->ortho_height = 6;
    ecs_modified(world, camera, Camera);
    gr_frames(world, 2);
    box_render_gpu_stats_t close_view = gr_stats(world);
    test_assert(close_view.count.grass_cascades > 0);
    test_int(far_view.count.pipelines, close_view.count.pipelines);
    test_int(far_view.count.compiles, close_view.count.compiles);
    gr_expect_no_errors(world);
    ecs_fini(world);
}

void Grass_casts_into_cascades(void) {
    ecs_world_t *world = gr_world("test/assets/grass/plane.flecs", false, true);
    ecs_entity_t meadow = gr_lookup(world, "meadow");
    gr_frames(world, 12);

    // By default the blades cast into the cascades near the camera, every frame, and not into
    // the light tiles
    box_render_gpu_stats_t stats = gr_stats(world);
    printf("cascades %d, tiles %d, passes %d\n", (int)stats.count.grass_cascades,
        (int)stats.count.grass_tiles, (int)stats.count.grass_passes);
    test_assert(stats.count.grass_cascades >= 12);
    test_int(stats.count.grass_tiles, 0);

    // A Grass with no shadow distance casts none
    Grass *g = ecs_ensure(world, meadow, Grass);
    g->shadow_distance = 0;
    ecs_modified(world, meadow, Grass);
    gr_frames(world, 2);
    int32_t before = gr_stats(world).count.grass_cascades;
    gr_frames(world, 6);
    test_int(gr_stats(world).count.grass_cascades, before);

    // Casting again
    g = ecs_ensure(world, meadow, Grass);
    g->shadow_distance = 20;
    ecs_modified(world, meadow, Grass);
    gr_frames(world, 6);
    test_assert(gr_stats(world).count.grass_cascades > before);

    gr_expect_no_errors(world);
    ecs_fini(world);
}

void Grass_shadow_counts_apart(void) {
    ecs_world_t *world = gr_world("test/assets/grass/plane.flecs", false, true);
    ecs_entity_t meadow = gr_lookup(world, "meadow");
    ecs_singleton_set(world, GpuPanel, { .open = true, .interval = 0 });

    // The blades that cast do not add to the blades the view placed and drew
    Grass *g = ecs_ensure(world, meadow, Grass);
    g->shadow_distance = 0;
    ecs_modified(world, meadow, Grass);
    gr_frames(world, 12);
    double drawn = ecs_singleton_get(world, GpuStats)->grass.drawn;
    g = ecs_ensure(world, meadow, Grass);
    g->shadow_distance = 30;
    ecs_modified(world, meadow, Grass);
    gr_frames(world, 12);
    double casting = ecs_singleton_get(world, GpuStats)->grass.drawn;
    printf("drawn %.0f without shadows, %.0f with\n", drawn, casting);
    test_assert(drawn > 0);
    test_assert(fabs(casting - drawn) < 0.05 * drawn);

    gr_expect_no_errors(world);
    ecs_fini(world);
}

/** Add a spot light and a point light with shadows to the meadow of the plane scene, and turn
 * on the shadows of the spot and point lights of the Scene.
 *
 * @param world The world
 */
static void gr_lights(
    ecs_world_t *world)
{
    Scene *scene = ecs_singleton_ensure(world, Scene);
    scene->punctual_shadows = true;
    ecs_singleton_modified(world, Scene);
    ecs_entity_t spot = ecs_entity(world, { .name = "grass_spot" });
    ecs_set(world, spot, Position, {0, 3, -5});
    ecs_set(world, spot, Rotation, {1.5708f, 0, 0});
    ecs_set(world, spot, SpotLight, {.intensity = 60, .range = 10, .inner_angle = 20,
        .outer_angle = 35, .shadows = true});
    ecs_entity_t point = ecs_entity(world, { .name = "grass_point" });
    ecs_set(world, point, Position, {3, 1.5, -4});
    ecs_set(world, point, PointLight, {.intensity = 30, .range = 8, .shadows = true});
}

void Grass_lights_only_when_enabled(void) {
    ecs_world_t *world = gr_world("test/assets/grass/plane.flecs", false, true);
    ecs_entity_t meadow = gr_lookup(world, "meadow");
    gr_lights(world);
    gr_frames(world, 12);

    // The light tiles render, the blades cast nothing into them
    box_render_gpu_stats_t stats = gr_stats(world);
    printf("tiles %d, grass tiles %d\n", (int)stats.count.shadow_tiles,
        (int)stats.count.grass_tiles);
    test_assert(stats.count.shadow_tiles > 0);
    test_int(stats.count.grass_tiles, 0);

    // With shadow_lights the blades cast into both tiles every frame
    Grass *g = ecs_ensure(world, meadow, Grass);
    g->shadow_lights = true;
    ecs_modified(world, meadow, Grass);
    gr_frames(world, 2);
    int32_t before = gr_stats(world).count.grass_tiles;
    gr_frames(world, 6);
    stats = gr_stats(world);
    printf("grass tiles %d over 6 frames\n", (int)(stats.count.grass_tiles - before));
    test_assert(stats.count.grass_tiles - before >= 6 * 2);

    gr_expect_no_errors(world);
    ecs_fini(world);
}

/** Get the mean brightness of the lower half of an image, the ground and blades near the
 * camera.
 *
 * @param px The image
 * @return The mean of the channels
 */
static double gr_bright(
    const unsigned char *px)
{
    double sum = 0;
    int32_t x, y;
    for (y = GR_HEIGHT / 2; y < GR_HEIGHT; y ++) {
        for (x = 0; x < GR_WIDTH; x ++) {
            const unsigned char *p = &px[(y * GR_WIDTH + x) * 4];
            sum += (double)p[0] + p[1] + p[2];
        }
    }

    return sum / (3.0 * GR_WIDTH * (GR_HEIGHT - GR_HEIGHT / 2));
}

void Grass_reused_cascades_keep_casters(void) {
    ecs_world_t *world = gr_world("test/assets/grass/plane.flecs", false, true);
    ecs_entity_t view = gr_lookup(world, "grass_view");
    ecs_entity_t slab = ecs_entity(world, { .name = "grass_slab" });
    ecs_set(world, slab, Position, {0, 4, -8});
    ecs_set(world, slab, Box, {16, 0.2f, 8});
    gr_frames(world, 4);
    unsigned char *px = gr_capture(world, "grass_every_frame.png");
    double every = gr_bright(px);
    stbi_image_free(px);

    // The cascades keep their casters in their caches and only draw the grass again over them,
    // so the slab still shadows the meadow
    int32_t i, cascades = ecs_get(world, view, View)->shadows.cascades;
    box_render_gpu_stats_t before = gr_stats(world);
    for (i = 0; i < 4; i ++) {
        char file[64];
        ecs_os_snprintf(file, sizeof(file), "grass_reused_%d.png", i);
        px = gr_capture(world, file);
        double bright = gr_bright(px);
        stbi_image_free(px);
        printf("brightness %.2f first, %.2f kept\n", every, bright);
        test_assert(fabs(bright - every) < every * 0.01);
    }

    box_render_gpu_stats_t after = gr_stats(world);
    printf("cascades %d rendered, %d kept, grass cascades %d\n",
        (int)(after.count.shadow_cascades - before.count.shadow_cascades),
        (int)(after.count.shadow_cascades_kept - before.count.shadow_cascades_kept),
        (int)(after.count.grass_cascades - before.count.grass_cascades));
    test_int(after.count.shadow_cascades - before.count.shadow_cascades, 0);
    test_int(after.count.shadow_cascades_kept - before.count.shadow_cascades_kept, 4 * cascades);
    test_assert(after.count.grass_cascades - before.count.grass_cascades >= 4);

    gr_expect_no_errors(world);
    ecs_fini(world);
}


/** Add a wall across the meadow of the plane scene in front of the camera, which hides the
 * ground beyond it from the camera.
 *
 * @param world The world
 * @return The wall
 */
static ecs_entity_t gr_wall(
    ecs_world_t *world)
{
    ecs_entity_t result = ecs_entity(world, { .name = "grass_wall" });
    ecs_set(world, result, Position, {0, 2.0f, -20.0f});
    ecs_set(world, result, Box, {400, 10, 1});
    ecs_set(world, result, Rgb, {120, 120, 120});

    return result;
}

/** Count the blades within a range of x and z.
 *
 * @param blades The blades
 * @param x0 Lowest x
 * @param x1 Highest x
 * @param z0 Lowest z
 * @param z1 Highest z
 * @return The blades
 */
static int32_t gr_within(
    const ecs_vec_t *blades,
    float x0,
    float x1,
    float z0,
    float z1)
{
    int32_t i, result = 0;
    for (i = 0; i < ecs_vec_count(blades); i ++) {
        const box_render_grass_blade_t *b = ecs_vec_get_t(blades, box_render_grass_blade_t, i);
        result += b->position[0] >= x0 && b->position[0] <= x1 &&
            b->position[2] >= z0 && b->position[2] <= z1;
    }

    return result;
}

void Grass_culls_behind_occluder(void) {
    ecs_world_t *world = gr_world("test/assets/grass/plane.flecs", false, true);
    ecs_entity_t meadow = gr_lookup(world, "meadow");
    ecs_vec_t open, walled;
    ecs_vec_init_t(NULL, &open, box_render_grass_blade_t, 0);
    ecs_vec_init_t(NULL, &walled, box_render_grass_blade_t, 0);
    ecs_singleton_set(world, GpuPanel, { .open = true, .interval = 0 });
    gr_frames(world, 12);
    gr_blades(world, meadow, &open);
    const GpuStats *s = ecs_singleton_get(world, GpuStats);
    double drawn_open = s->grass.drawn;
    test_flt(s->grass.culled_patches, 0);
    test_flt(s->grass.culled_blades, 0);

    gr_wall(world);
    gr_frames(world, 12);
    gr_blades(world, meadow, &walled);
    s = ecs_singleton_get(world, GpuStats);
    int32_t behind_open = gr_within(&open, -1000, 1000, -1000, -25);
    int32_t behind = gr_within(&walled, -1000, 1000, -1000, -25);
    int32_t front_open = gr_within(&open, -1000, 1000, -18, 1000);
    int32_t front = gr_within(&walled, -1000, 1000, -18, 1000);
    printf("open %d (%d behind), walled %d (%d behind), drawn %.0f then %.0f, "
        "culled %.1f patches %.0f blades\n", ecs_vec_count(&open), behind_open,
        ecs_vec_count(&walled), behind, drawn_open, s->grass.drawn, s->grass.culled_patches,
        s->grass.culled_blades);

    // Nothing behind the wall, everything in front of it
    test_assert(behind_open > 1000);
    test_int(behind, 0);
    test_assert(front * 100 >= front_open * 99);
    test_assert(s->grass.culled_patches > 10);
    test_assert(s->grass.drawn < drawn_open * 0.8);
    gr_expect_no_errors(world);
    ecs_vec_fini_t(NULL, &open, box_render_grass_blade_t);
    ecs_vec_fini_t(NULL, &walled, box_render_grass_blade_t);
    ecs_fini(world);
}

void Grass_occlusion_follows_camera(void) {
    ecs_world_t *world = gr_world("test/assets/grass/plane.flecs", false, true);
    ecs_entity_t meadow = gr_lookup(world, "meadow");
    ecs_entity_t camera = gr_lookup(world, "grass_camera");
    ecs_entity_t wall = gr_wall(world);
    ecs_vec_t first, settled;
    ecs_vec_init_t(NULL, &first, box_render_grass_blade_t, 0);
    ecs_vec_init_t(NULL, &settled, box_render_grass_blade_t, 0);
    gr_frames(world, 12);

    // Turn away from the wall toward +x: the blades there are all placed in the first frame
    // that looks at them, not a frame after
    ecs_set(world, camera, Rotation, {-0.25f, -1.5707963f, 0});
    gr_frames(world, 1);
    gr_blades(world, meadow, &first);
    gr_frames(world, 4);
    gr_blades(world, meadow, &settled);
    int32_t turned = gr_within(&first, 5, 1000, -15, 15);
    int32_t turned_settled = gr_within(&settled, 5, 1000, -15, 15);
    printf("turned %d, settled %d\n", turned, turned_settled);
    test_assert(turned_settled > 1000);
    test_assert(turned * 100 >= turned_settled * 99);

    // Turn back and remove the wall: the meadow beyond it shows in the first frame
    ecs_set(world, camera, Rotation, {-0.25f, 0, 0});
    gr_frames(world, 4);
    gr_blades(world, meadow, &first);
    test_int(gr_within(&first, -1000, 1000, -1000, -25), 0);
    ecs_delete(world, wall);
    gr_frames(world, 1);
    gr_blades(world, meadow, &first);
    gr_frames(world, 4);
    gr_blades(world, meadow, &settled);
    int32_t shown = gr_within(&first, -1000, 1000, -1000, -25);
    int32_t shown_settled = gr_within(&settled, -1000, 1000, -1000, -25);
    printf("shown %d, settled %d\n", shown, shown_settled);
    test_assert(shown_settled > 1000);
    test_assert(shown * 100 >= shown_settled * 99);
    gr_expect_no_errors(world);
    ecs_vec_fini_t(NULL, &first, box_render_grass_blade_t);
    ecs_vec_fini_t(NULL, &settled, box_render_grass_blade_t);
    ecs_fini(world);
}

/** Get how deep the tip of a blade is buried behind the terrain seen from an eye: the most the
 * resident terrain rises above the line from the eye to the tip, negative where the line clears
 * it everywhere.
 *
 * @param world The world
 * @param terrain The terrain
 * @param origin Origin of the frame of the terrain in the local world
 * @param eye The eye in the local world
 * @param b The blade
 * @return Meters, -1000 where the terrain under the line is not resident
 */
static float gr_buried(
    ecs_world_t *world,
    ecs_entity_t terrain,
    const double origin[3],
    const float eye[3],
    const box_render_grass_blade_t *b)
{
    float d[3] = { b->position[0] - eye[0], b->position[1] + b->height - eye[1],
        b->position[2] - eye[2] };
    float length = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]), result = -1000.0f;
    int32_t i, steps = (int32_t)(length / 0.25f);
    for (i = 4; i < steps - 4; i ++) {
        float t = (float)i / (float)steps, h = 0;
        float x = eye[0] + d[0] * t, z = eye[2] + d[2] * t;
        if (!box_terrain_height(world, terrain, x - origin[0], z - origin[2], &h)) {
            return -1000.0f;
        }

        h = (float)origin[1] + h - (eye[1] + d[1] * t);
        result = h > result ? h : result;
    }

    return result;
}

void Grass_culls_behind_hills(void) {
    ecs_world_t *world = gr_world("test/assets/grass/hills.flecs", false, true);
    ecs_entity_t terrain = gr_lookup(world, "grass_hills");
    ecs_entity_t meadow = gr_lookup(world, "grass_meadow");
    ecs_entity_t view = gr_lookup(world, "grass_view");
    ecs_entity_t walker = gr_lookup(world, "grass_walker");
    ecs_vec_t culled, open;
    ecs_map_t map;
    double origin[3], at[2] = {0, 0};
    float ground = 0, eye[3];
    int32_t i, missing = 0, shown = 0, buried = 0, buried_culled = 0;
    ecs_vec_init_t(NULL, &culled, box_render_grass_blade_t, 0);
    ecs_vec_init_t(NULL, &open, box_render_grass_blade_t, 0);
    ecs_singleton_set(world, GpuPanel, { .open = true, .interval = 0 });
    gr_terrain_wait(world, terrain);

    // Stand at eye height among the hills
    box_terrain_origin(world, terrain, origin);
    test_bool(box_terrain_height(world, terrain, -origin[0], -origin[2], &ground), true);
    eye[0] = 0;
    eye[1] = (float)origin[1] + ground + 1.7f;
    eye[2] = 0;
    ecs_set(world, walker, Position, {eye[0], eye[1], eye[2]});
    gr_frames(world, 12);
    gr_blades(world, meadow, &culled);
    const GpuStats *s = ecs_singleton_get(world, GpuStats);
    double drawn = s->grass.drawn, patches = s->grass.culled_patches;
    double blades = s->grass.culled_blades;

    // The same view without occlusion culling
    View *v = ecs_get_mut(world, view, View);
    v->culling.occlusion = false;
    ecs_modified(world, view, View);
    gr_frames(world, 12);
    gr_blades(world, meadow, &open);
    s = ecs_singleton_get(world, GpuStats);

    // No blade that occlusion dropped shows over the hills, and it drops most of those buried
    // deeper behind them than a blade is tall
    gr_map(&culled, at, &map);
    for (i = 0; i < ecs_vec_count(&open); i ++) {
        const box_render_grass_blade_t *b = ecs_vec_get_t(&open, box_render_grass_blade_t, i);
        bool kept = gr_match(&culled, &map, at, b, at);
        float depth = gr_buried(world, terrain, origin, eye, b);
        missing += !kept;
        shown += !kept && depth < -GR_SHOW_MARGIN;
        buried += depth > GR_BURIED;
        buried_culled += depth > GR_BURIED && !kept;
    }

    ecs_map_fini(&map);
    printf("culled %d, open %d, missing %d (%d shown), buried %d (%d culled), drawn %.0f of "
        "%.0f, culled %.1f patches %.0f blades\n", ecs_vec_count(&culled),
        ecs_vec_count(&open), missing, shown, buried, buried_culled, drawn, s->grass.drawn,
        patches, blades);
    test_int(shown, 0);
    test_assert(buried > 500);
    test_assert(buried_culled * 10 >= buried * 6);
    test_assert(blades + patches > 0);
    test_assert(missing > 500);
    test_assert(drawn < s->grass.drawn);
    test_flt(s->grass.culled_patches, 0);
    test_flt(s->grass.culled_blades, 0);
    gr_expect_no_errors(world);
    ecs_vec_fini_t(NULL, &culled, box_render_grass_blade_t);
    ecs_vec_fini_t(NULL, &open, box_render_grass_blade_t);
    ecs_fini(world);
}

void Grass_cache_kept_until_inputs_change(void) {
    ecs_world_t *world = gr_world("test/assets/grass/plane.flecs", false, false);
    ecs_entity_t meadow = gr_lookup(world, "meadow");
    ecs_entity_t camera = gr_lookup(world, "grass_camera");
    ecs_singleton_set(world, GpuPanel, { .open = true, .interval = 0 });
    gr_frames(world, 12);

    // Once made, the blades of a still camera are not made again
    box_render_gpu_stats_t stats = gr_stats(world);
    int64_t made = stats.count.grass_built_patches;
    test_assert(made > 0);
    test_assert(stats.count.grass_built_blades > 0);
    gr_frames(world, 12);
    stats = gr_stats(world);
    printf("made %d patches, then %d while still\n", (int)made,
        (int)(stats.count.grass_built_patches - made));
    test_int(stats.count.grass_built_patches, made);

    // Turning the camera draws other blades but makes none
    ecs_set(world, camera, Rotation, {-0.25f, 1.2f, 0});
    gr_frames(world, 12);
    stats = gr_stats(world);
    test_int(stats.count.grass_built_patches, made);

    // Moving the camera makes the patches that come into range
    float eye[3];
    gr_position(world, camera, eye);
    ecs_set(world, camera, Position, {eye[0] + 20.0f, eye[1], eye[2]});
    gr_frames(world, 12);
    stats = gr_stats(world);
    int64_t moved = stats.count.grass_built_patches - made;
    printf("made %d patches after moving\n", (int)moved);
    test_assert(moved > 0);
    test_assert(moved < made);

    // Changing the Grass makes them all again
    made = stats.count.grass_built_patches;
    gr_shape(world, meadow, 0.5f, 0.3f);
    gr_frames(world, 12);
    stats = gr_stats(world);
    printf("made %d patches after a change of the Grass\n",
        (int)(stats.count.grass_built_patches - made));
    test_assert(stats.count.grass_built_patches - made >= moved);

    gr_expect_no_errors(world);
    ecs_fini(world);
}

void Grass_dense_patch_pages(void) {
    ecs_world_t *world = gr_world("test/assets/grass/plane.flecs", false, false);
    ecs_entity_t meadow = gr_lookup(world, "meadow");
    ecs_entity_t camera = gr_lookup(world, "grass_camera");
    ecs_singleton_set(world, GpuPanel, { .open = true, .interval = 0 });
    enum { cells = 41 };
    ecs_set(world, meadow, Grass, {.density = cells * cells / 64.0f, .lod = {16, 20, 24},
        .min_width = 0.1f, .max_width = 0.15f});
    ecs_set(world, camera, Rotation, {-1.5707963f, 0, 0});
    ecs_vec_t blades;
    ecs_vec_init_t(NULL, &blades, box_render_grass_blade_t, 0);
    int64_t patches = 0;
    for (int32_t frame = 0; frame < 3; frame ++) {
        float start = frame == 1 ? -64.0f : 0.0f;
        ecs_set(world, camera, Position, {start + 4, 10, 4});
        gr_frames(world, 10);
        box_render_gpu_stats_t stats = gr_stats(world);
        test_assert(stats.count.grass_built_patches > patches);
        patches = stats.count.grass_built_patches;
        test_int(stats.count.grass_built_blades, patches * cells * cells);

        gr_blades(world, meadow, &blades);
        bool seen[cells][cells] = {0};
        int32_t count = 0;
        for (int32_t i = 0; i < ecs_vec_count(&blades); i ++) {
            const box_render_grass_blade_t *b = ecs_vec_get_t(&blades,
                box_render_grass_blade_t, i);
            float x = b->position[0] - start, z = b->position[2];
            if (x >= 0 && x < 8 && z >= 0 && z < 8) {
                int32_t ix = (int32_t)(x * cells / 8), iz = (int32_t)(z * cells / 8);
                test_bool(seen[iz][ix], false);
                seen[iz][ix] = true;
                count ++;
            }
        }

        test_int(count, cells * cells);
    }

    gr_expect_no_errors(world);
    ecs_vec_fini_t(NULL, &blades, box_render_grass_blade_t);
    ecs_fini(world);
}

void Grass_follows_terrain_edit(void) {
    ecs_world_t *world = gr_world("test/assets/grass/terrain.flecs", true, false);
    ecs_entity_t terrain = gr_lookup(world, "grass_hills");
    ecs_entity_t grass = gr_lookup(world, "grass_unmasked");
    ecs_vec_t blades;
    double origin[3];
    float focus[3] = {32, 0, 0};
    float before = 0, after = 0;
    int32_t i, frame, checked = 0, raised = 0;
    ecs_vec_init_t(NULL, &blades, box_render_grass_blade_t, 0);
    gr_terrain_wait(world, terrain);
    gr_blades(world, grass, &blades);
    test_assert(ecs_vec_count(&blades) > 0);
    box_terrain_origin(world, terrain, origin);
    test_bool(box_terrain_height(world, terrain, 32 - origin[0], -origin[2], &before), true);

    // Raise the ground ahead of the camera, the blades there stand on the raised ground
    ecs_entity_t mound = ecs_new_w_pair(world, EcsChildOf, terrain);
    ecs_set(world, mound, Position, {32, 0, 0});
    ecs_set(world, mound, Ellipse, {.radius = {12, 12}});
    ecs_set(world, mound, TerrainModifier, {.op = ModifierAdd, .height = 3, .falloff = 4,
        .strength = 1});
    for (frame = 0; frame < 120; frame ++) {
        gr_frames(world, 1);
    }

    gr_terrain_wait(world, terrain);
    box_terrain_origin(world, terrain, origin);
    test_bool(box_terrain_height(world, terrain, 32 - origin[0], -origin[2], &after), true);
    test_assert(after - before > 2.5f);
    gr_blades(world, grass, &blades);
    for (i = 0; i < ecs_vec_count(&blades); i ++) {
        const box_render_grass_blade_t *b = ecs_vec_get_t(&blades,
            box_render_grass_blade_t, i);
        float h = 0;
        if (gr_flat_distance(b, focus) > 24.0f ||
            !box_terrain_height(world, terrain, b->position[0] - origin[0],
                b->position[2] - origin[2], &h))
        {
            continue;
        }

        test_assert(fabsf(b->position[1] - ((float)origin[1] + h)) < 0.05f);
        raised += gr_flat_distance(b, focus) < 10.0f;
        checked ++;
    }

    printf("checked %d of %d, %d on the mound\n", checked, ecs_vec_count(&blades), raised);
    test_assert(checked > 100);
    test_assert(raised > 20);
    gr_expect_no_errors(world);
    ecs_vec_fini_t(NULL, &blades, box_render_grass_blade_t);
    ecs_fini(world);
}
