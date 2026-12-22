/**
 * @file TerrainSample.c
 * @brief Tests for the sampling of a Terrain on the GPU (TerrainSampled, terrain_sample.wgsl): a
 * compute shader reads the heights, normals and masks of the tiles that draw by absolute world
 * position, which match the CPU queries where the finest level draws, also far from the origin
 * of the world, answers from coarser levels further out and finds nothing far beyond them, and
 * a terrain without the tag has no bindings.
 *
 * The scene is test/assets/terrain/sample.flecs: smooth hills of noise with masks, the focus at
 * (32, 32). The probe is test/assets/terrain/sample_probe.wgsl.
 */

#include <box.h>
#include <bake_test.h>
#include <math.h>
#include "render.h"
#include "render_test.h"
#include "terrain.h"
#include "gpu_probes.h"
#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#include <stb_image.h>

/** Seconds of a frame */
#define TS_DELTA (1.0f / 60.0f)

/** Frames a test waits at most for the tiles of the terrain */
#define TS_FRAMES (360)

/** Largest difference of a sampled height from the CPU query where level 0 draws, in meters */
#define TS_HEIGHT_EPS (0.03f)

/** Smallest dot product of a sampled normal with the normal of the CPU query */
#define TS_NORMAL_DOT (0.999f)

/** Largest difference of a sampled mask channel from the CPU query, an RGBA8 atlas */
#define TS_MASK_EPS (0.02f)

/** Most points a test probes */
#define TS_POINTS (64)

/** The probe shader */
#define TS_PROBE "test/assets/terrain/sample_probe.wgsl"

/** A point of the probe (ProbePoint of sample_probe.wgsl) */
typedef struct ts_point_t {
    int32_t whole[2];       /**< Absolute x and z, whole meters */
    float rest[2];          /**< The rest */
} ts_point_t;

/** What the probe found at a point (ProbeResult of sample_probe.wgsl) */
typedef struct ts_result_t {
    float found;            /**< 1 when a tile answered and the height alone agrees */
    float level;            /**< Level of the tile */
    float height;           /**< Height in the frame of the terrain */
    float y;                /**< Local world y of the surface */
    float normal[4];        /**< Unit normal */
    float mask[4];          /**< Masks */
} ts_result_t;

/** Create a headless world that renders on the main thread into a capture surface and run the
 * scene of the tests.
 *
 * @param terrain Receives the terrain
 * @return The world
 */
static ecs_world_t* ts_world(
    ecs_entity_t *terrain)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    ecs_entity_t capture = ecs_entity(world, { .name = "capture" });
    ecs_set(world, capture, Surface, {.width = 64, .height = 48, .resolution_scale = 1});
    char *path = box_app_locate("test/assets/terrain/sample.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    *terrain = ecs_lookup(world, "sample_hills");
    test_assert(*terrain != 0);
    test_bool(ecs_has_id(world, *terrain, TerrainSampled), true);

    return world;
}

/** Run a frame and wait for the backend.
 *
 * @param world The world
 */
static void ts_frame(
    ecs_world_t *world)
{
    ecs_progress(world, TS_DELTA);
    box_render_sync(world);
}

/** Run frames until the tiles the focus wants draw and a rectangle is resident for the CPU
 * queries, then two more, so the heights of the tiles that draw are in their slots.
 *
 * @param world The world
 * @param terrain The terrain
 * @param x0 Minimum x
 * @param z0 Minimum z
 * @param x1 Maximum x
 * @param z1 Maximum z
 */
static void ts_wait(
    ecs_world_t *world,
    ecs_entity_t terrain,
    double x0,
    double z0,
    double x1,
    double z1)
{
    int32_t i;
    for (i = 0; i < TS_FRAMES; i ++) {
        const TerrainStatus *status = ecs_get(world, terrain, TerrainStatus);
        if (status && status->drawn && !status->pending &&
            box_terrain_resident(world, terrain, x0, z0, x1, z1))
        {
            break;
        }

        ts_frame(world);
    }

    const TerrainStatus *status = ecs_get(world, terrain, TerrainStatus);
    test_assert(status != NULL);
    test_int(status->pending, 0);
    test_bool(box_terrain_resident(world, terrain, x0, z0, x1, z1), true);
    ts_frame(world);
    ts_frame(world);
}

/** Split an absolute coordinate into whole meters and the rest.
 *
 * @param v The coordinate
 * @param whole Receives the whole meters
 * @param rest Receives the rest
 */
static void ts_split(
    double v,
    int32_t *whole,
    float *rest)
{
    double w = floor(v);
    *whole = (int32_t)w;
    *rest = (float)(v - w);
}

/** Sample the terrain at absolute positions with the probe shader.
 *
 * @param world The world
 * @param terrain The terrain
 * @param points The points
 * @param count Number of points, at most TS_POINTS
 * @param out Receives a result per point
 */
static void ts_probe(
    ecs_world_t *world,
    ecs_entity_t terrain,
    const ts_point_t *points,
    int32_t count,
    ts_result_t *out)
{
    test_assert(count > 0 && count <= TS_POINTS);
    test_bool(box_render_gpu_terrain_compute(world, terrain, TS_PROBE, points,
        (uint32_t)(count * ECS_SIZEOF(ts_point_t)), out,
        (uint32_t)(count * ECS_SIZEOF(ts_result_t)), 1), true);
}

/** Sample the terrain at absolute x and z, split in double precision.
 *
 * @param world The world
 * @param terrain The terrain
 * @param xz The points
 * @param count Number of points, at most TS_POINTS
 * @param out Receives a result per point
 */
static void ts_probe_absolute(
    ecs_world_t *world,
    ecs_entity_t terrain,
    const double (*xz)[2],
    int32_t count,
    ts_result_t *out)
{
    ts_point_t points[TS_POINTS];
    int32_t i;
    for (i = 0; i < count; i ++) {
        ts_split(xz[i][0], &points[i].whole[0], &points[i].rest[0]);
        ts_split(xz[i][1], &points[i].whole[1], &points[i].rest[1]);
    }

    ts_probe(world, terrain, points, count, out);
}

/** Fill points on a ring of rings around a center, all within a radius.
 *
 * @param cx X of the center
 * @param cz Z of the center
 * @param radius Largest distance from the center
 * @param out Receives TS_POINTS points
 */
static void ts_points(
    double cx,
    double cz,
    double radius,
    double (*out)[2])
{
    int32_t i;
    for (i = 0; i < TS_POINTS; i ++) {
        double a = (double)i * 2.399963;
        double r = radius * sqrt(((double)i + 0.5) / (double)TS_POINTS);
        out[i][0] = cx + r * cos(a);
        out[i][1] = cz + r * sin(a);
    }
}

/** Check the samples of points against the CPU queries of the terrain where level 0 draws.
 *
 * @param world The world
 * @param terrain The terrain
 * @param xz The points
 * @param results The samples
 * @param count Number of points
 * @param y_offset Local y of the frame of the terrain, which the local y of a sample adds
 */
static void ts_expect_queries(
    ecs_world_t *world,
    ecs_entity_t terrain,
    const double (*xz)[2],
    const ts_result_t *results,
    int32_t count,
    float y_offset)
{
    int32_t i, c;
    for (i = 0; i < count; i ++) {
        const ts_result_t *r = &results[i];
        float h = 0;
        vec3 n;
        vec4 m;
        test_bool(box_terrain_height(world, terrain, xz[i][0], xz[i][1], &h), true);
        test_bool(box_terrain_normal(world, terrain, xz[i][0], xz[i][1], n), true);
        test_bool(box_terrain_mask(world, terrain, xz[i][0], xz[i][1], m), true);
        if (r->found != 1.0f || r->level != 0.0f || fabsf(r->height - h) >= TS_HEIGHT_EPS) {
            printf("sample at %g %g: found %g level %g height %g, query %g\n",
                xz[i][0], xz[i][1], r->found, r->level, r->height, h);
        }

        test_flt(r->found, 1.0f);
        test_flt(r->level, 0.0f);
        test_assert(fabsf(r->height - h) < TS_HEIGHT_EPS);
        test_assert(fabsf(r->y - (r->height + y_offset)) < 1e-3f);
        float dot = r->normal[0] * n[0] + r->normal[1] * n[1] + r->normal[2] * n[2];
        if (dot < TS_NORMAL_DOT) {
            printf("normal at %g %g: %g %g %g, query %g %g %g\n", xz[i][0], xz[i][1],
                r->normal[0], r->normal[1], r->normal[2], n[0], n[1], n[2]);
        }

        test_assert(dot >= TS_NORMAL_DOT);
        for (c = 0; c < 4; c ++) {
            if (fabsf(r->mask[c] - m[c]) >= TS_MASK_EPS) {
                printf("mask %d at %g %g: %g, query %g\n", c, xz[i][0], xz[i][1], r->mask[c],
                    m[c]);
            }

            test_assert(fabsf(r->mask[c] - m[c]) < TS_MASK_EPS);
        }
    }
}

/** Check that the backend logged no error.
 *
 * @param world The world
 */
static void ts_expect_no_errors(
    ecs_world_t *world)
{
    box_render_gpu_stats_t stats;
    test_bool(box_render_gpu_stats(world, &stats), true);
    test_int(stats.count.errors, 0);
}

void TerrainSample_matches_queries(void) {
    ecs_entity_t terrain;
    ecs_world_t *world = ts_world(&terrain);
    ts_wait(world, terrain, -8, -8, 72, 72);
    double xz[TS_POINTS][2];
    ts_result_t results[TS_POINTS];
    ts_points(32, 32, 40, xz);
    ts_probe_absolute(world, terrain, (const double (*)[2])xz, TS_POINTS, results);
    ts_expect_queries(world, terrain, (const double (*)[2])xz, results, TS_POINTS, 0.0f);
    ts_expect_no_errors(world);
    ecs_fini(world);
}

void TerrainSample_tile_edges(void) {
    ecs_entity_t terrain;
    ecs_world_t *world = ts_world(&terrain);
    ts_wait(world, terrain, -8, -8, 72, 72);

    // Points on and next to the edges and corners of the tiles of level 0 and between the
    // vertices of their grid
    double xz[TS_POINTS][2];
    ts_result_t results[TS_POINTS];
    int32_t i;
    for (i = 0; i < TS_POINTS; i ++) {
        double edge = (double)((i / 2) % 3) * 32.0;
        double along = 0.25 + (double)(i / 4) * 3.7;
        double nudge = (i % 3) == 0 ? 0.0 : (i % 3) == 1 ? 1e-3 : -1e-3;
        xz[i][0] = (i & 1) ? edge + nudge : along;
        xz[i][1] = (i & 1) ? along : edge + nudge;
    }

    ts_probe_absolute(world, terrain, (const double (*)[2])xz, TS_POINTS, results);
    ts_expect_queries(world, terrain, (const double (*)[2])xz, results, TS_POINTS, 0.0f);
    ts_expect_no_errors(world);
    ecs_fini(world);
}

void TerrainSample_far_from_origin(void) {
    ecs_entity_t terrain;
    ecs_world_t *world = ts_world(&terrain);
    const double x = 262144.25, z = -131072.5;
    ecs_entity_t walker = ecs_lookup(world, "sample_walker");
    test_assert(walker != 0);
    ecs_set(world, walker, Position, {x + 32, 30, z + 32});
    ts_wait(world, terrain, x - 8, z - 8, x + 72, z + 72);

    // The samples at world positions far from the origin of the world match the queries; the
    // y of a sample is relative to the render origin, which follows the walker
    double xz[TS_POINTS][2], origin[3];
    ts_result_t far[TS_POINTS];
    ts_points(x + 32, z + 32, 40, xz);
    ts_probe_absolute(world, terrain, (const double (*)[2])xz, TS_POINTS, far);
    box_render_origin(world, origin);
    test_assert(origin[0] == 262144 && origin[1] == 0 && origin[2] == -131072);
    ts_expect_queries(world, terrain, (const double (*)[2])xz, far, TS_POINTS, 0.0f);

    // The same positions as the render origin plus an x and z relative to it
    // (terrain_sample_local): the whole meters of the origin plus the offset
    ts_point_t points[TS_POINTS];
    ts_result_t local[TS_POINTS];
    int32_t i;
    for (i = 0; i < TS_POINTS; i ++) {
        points[i].whole[0] = (int32_t)origin[0];
        points[i].whole[1] = (int32_t)origin[2];
        points[i].rest[0] = (float)(xz[i][0] - origin[0]);
        points[i].rest[1] = (float)(xz[i][1] - origin[2]);
    }

    ts_probe(world, terrain, points, TS_POINTS, local);
    ts_expect_queries(world, terrain, (const double (*)[2])xz, local, TS_POINTS, 0.0f);
    ts_expect_no_errors(world);
    ecs_fini(world);
}

void TerrainSample_coarse_levels_further_out(void) {
    ecs_entity_t terrain;
    ecs_world_t *world = ts_world(&terrain);
    ts_wait(world, terrain, -8, -8, 72, 72);

    // Well beyond the range of level 0 (128 m) coarser tiles answer, near the heights of the
    // graph
    double xz[TS_POINTS][2];
    ts_result_t results[TS_POINTS];
    int32_t i, coarse = 0;
    for (i = 0; i < TS_POINTS; i ++) {
        double a = (double)i * 2.399963, r = 300.0 + (double)(i % 8) * 40.0;
        xz[i][0] = 32.0 + r * cos(a);
        xz[i][1] = 32.0 + r * sin(a);
    }

    ts_probe_absolute(world, terrain, (const double (*)[2])xz, TS_POINTS, results);
    for (i = 0; i < TS_POINTS; i ++) {
        float h = 0;
        test_flt(results[i].found, 1.0f);
        test_assert(results[i].level >= 1.0f);
        coarse += results[i].level >= 2.0f;
        if (box_terrain_height(world, terrain, xz[i][0], xz[i][1], &h)) {
            test_assert(fabsf(results[i].height - h) < 0.5f);
        }
    }

    test_assert(coarse > 0);
    ts_expect_no_errors(world);
    ecs_fini(world);
}

void TerrainSample_beyond_windows_not_found(void) {
    ecs_entity_t terrain;
    ecs_world_t *world = ts_world(&terrain);
    ts_wait(world, terrain, -8, -8, 72, 72);
    double xz[2][2] = {{100000.5, 32}, {32, -250000.25}};
    ts_result_t results[2];
    ts_probe_absolute(world, terrain, (const double (*)[2])xz, 2, results);
    int32_t i;
    for (i = 0; i < 2; i ++) {
        test_flt(results[i].found, 0.0f);
        test_flt(results[i].height, 0.0f);
        test_flt(results[i].normal[0], 0.0f);
        test_flt(results[i].normal[1], 1.0f);
        test_flt(results[i].normal[2], 0.0f);
        test_flt(results[i].mask[0], 0.0f);
    }

    ts_expect_no_errors(world);
    ecs_fini(world);
}

void TerrainSample_untagged_has_no_bindings(void) {
    ecs_entity_t terrain;
    ecs_world_t *world = ts_world(&terrain);
    ts_wait(world, terrain, -8, -8, 72, 72);
    ecs_remove_id(world, terrain, TerrainSampled);
    ts_frame(world);
    ts_result_t results[1];
    ts_point_t point = {{32, 32}, {0.5f, 0.5f}};
    test_bool(box_render_gpu_terrain_compute(world, terrain, TS_PROBE, &point,
        ECS_SIZEOF(point), results, ECS_SIZEOF(results), 1), false);

    // Tagged again, it is sampled from the next frame
    ecs_add_id(world, terrain, TerrainSampled);
    ts_frame(world);
    ts_probe(world, terrain, &point, 1, results);
    test_flt(results[0].found, 1.0f);
    ts_expect_no_errors(world);
    ecs_fini(world);
}

void TerrainSample_grid_built_on_change(void) {
    ecs_entity_t terrain;
    ecs_world_t *world = ts_world(&terrain);
    ts_wait(world, terrain, -8, -8, 72, 72);
    int32_t i, heights, grids, h, g;
    for (i = 0; i < 8; i ++) {
        ts_frame(world);
    }

    box_render_terrain_counters(world, &heights, &grids);
    test_assert(grids > 0);
    for (i = 0; i < 8; i ++) {
        ts_frame(world);
    }

    box_render_terrain_counters(world, &h, &g);
    test_int(g, grids);
    test_int(h, heights);
    double xz[TS_POINTS][2];
    ts_result_t results[TS_POINTS];
    ts_points(32, 32, 40, xz);
    ts_probe_absolute(world, terrain, (const double (*)[2])xz, TS_POINTS, results);
    ts_expect_queries(world, terrain, (const double (*)[2])xz, results, TS_POINTS, 0.0f);

    ecs_entity_t walker = ecs_lookup(world, "sample_walker");
    test_assert(walker != 0);
    ecs_set(world, walker, Position, {232, 30, 32});
    ts_frame(world);
    ts_wait(world, terrain, 192, -8, 272, 72);
    box_render_terrain_counters(world, &h, &g);
    test_assert(g > grids);
    ts_points(232, 32, 40, xz);
    ts_probe_absolute(world, terrain, (const double (*)[2])xz, TS_POINTS, results);
    ts_expect_queries(world, terrain, (const double (*)[2])xz, results, TS_POINTS, 0.0f);
    ts_expect_no_errors(world);
    ecs_fini(world);
}

/** A layer whose altitude is above the ground covers a quad on the hills up to 2 meters over
 * the terrain under it, not the world height: row 38 of the center column sees 1 meter and row
 * 20 3.6 meters over the ground at (32, 32) */
void TerrainSample_ground_layer(void) {
    ecs_entity_t terrain;
    ecs_world_t *world = ts_world(&terrain);
    ecs_singleton_set(world, Scene, {0});
    ecs_set(world, ecs_new(world), MeshShader, {0});
    ecs_set(world, ecs_new(world), MeshShader, {.texture_layers = true});
    ecs_entity_t capture = ecs_lookup(world, "capture");
    ecs_set(world, capture, Surface, {.width = 64, .height = 48, .resolution_scale = 1,
        .write_to_file = "terrain_ground_layer.png"});
    ts_wait(world, terrain, -8, -8, 72, 72);
    float ground = 0;
    test_bool(box_terrain_height(world, terrain, 32, 32, &ground), true);

    ecs_entity_t walker = ecs_lookup(world, "sample_walker");
    ecs_set(world, walker, Position, {32, ground + 3, 38});
    ecs_entity_t layer = ecs_new(world);
    ecs_set(world, layer, TextureLayer, {.amount = 1, .direction = {0, 0, 1}, .contrast = 8,
        .albedo = LayerMix, .roughness = LayerKeep, .metallic = LayerKeep,
        .occlusion = LayerKeep, .altitude = 2, .altitude_fade = -0.1f, .above_ground = true});
    ecs_set(world, layer, Rgb, {200, 40, 30});
    ecs_entity_t quad = ecs_new(world);
    ecs_set(world, quad, Position, {32, ground + 2.5f, 32});
    ecs_set(world, quad, Quad, {4, 4});
    ecs_set(world, quad, Rgb, {40, 90, 220});
    ecs_set(world, quad, PbrMaterial, {.roughness = 1});
    ecs_set(world, quad, TextureLayers, {.layers = {layer}});
    int32_t i;
    for (i = 0; i < 4; i ++) {
        ts_frame(world);
    }

    ts_expect_no_errors(world);
    const char *tmp = ecs_singleton_get(world, AppStatus)->tmp_dir;
    char *path = flecs_asprintf("%s/terrain_ground_layer.png", tmp);
    int w = 0, h = 0, n = 0;
    unsigned char *img = stbi_load(path, &w, &h, &n, 4);
    test_assert(img != NULL);
    test_int(w, 64);
    test_int(h, 48);
    const unsigned char *covered = &img[(38 * 64 + 32) * 4];
    const unsigned char *above = &img[(20 * 64 + 32) * 4];
    test_assert(covered[0] > covered[2]);
    test_assert(above[2] > above[0]);
    stbi_image_free(img);
    ecs_os_free(path);
    ecs_fini(world);
}

void TerrainSample_level(void) {
    ecs_entity_t terrain;
    ecs_world_t *world = ts_world(&terrain);
    ts_wait(world, terrain, -8, -8, 72, 72);

    ts_point_t points[TS_POINTS];
    float results[TS_POINTS * 3][4];
    double xz[TS_POINTS][2];
    int32_t i, l, k;
    ts_points(32, 32, 40, xz);
    for (i = 0; i < TS_POINTS; i ++) {
        ts_split(xz[i][0], &points[i].whole[0], &points[i].rest[0]);
        ts_split(xz[i][1], &points[i].whole[1], &points[i].rest[1]);
    }

    test_bool(box_render_gpu_terrain_compute(world, terrain, "test/assets/terrain/level_probe.wgsl",
        points, (uint32_t)sizeof(points), results, (uint32_t)sizeof(results), 1), true);
    for (i = 0; i < TS_POINTS; i ++) {
        test_flt(results[i * 3][0], 1.0f);
        test_flt(results[i * 3 + 1][0], 0.0f);
        test_flt(results[i * 3 + 2][0], 0.0f);
    }

    box_terrain_retain(world, terrain, (1u << 1) | (1u << 2));
    for (k = 0; k < TS_FRAMES; k ++) {
        int32_t count, resident = 0, retained = 0;
        box_terrain_tile_t *const *tiles = box_terrain_tiles(world, terrain, &count);
        for (i = 0; i < count; i ++) {
            retained += tiles[i]->retained;
            resident += tiles[i]->resident;
        }

        if (retained && resident == retained) {
            break;
        }

        ts_frame(world);
    }

    ts_frame(world);
    ts_frame(world);
    test_bool(box_render_gpu_terrain_compute(world, terrain, "test/assets/terrain/level_probe.wgsl",
        points, (uint32_t)sizeof(points), results, (uint32_t)sizeof(results), 1), true);
    for (i = 0; i < TS_POINTS; i ++) {
        float h = 0;
        test_bool(box_terrain_height(world, terrain, xz[i][0], xz[i][1], &h), true);
        for (l = 0; l < 3; l ++) {
            const float *r = results[i * 3 + l];
            test_flt(r[0], 1.0f);
            test_flt(r[1], (float)l);
            test_assert(fabsf(r[2] - h) < 0.1f * (float)(1 << l) + TS_HEIGHT_EPS);
        }

        test_assert(results[i * 3][3] != results[i * 3 + 1][3]);
    }

    ts_result_t drawn[TS_POINTS];
    ts_probe_absolute(world, terrain, (const double (*)[2])xz, TS_POINTS, drawn);
    ts_expect_queries(world, terrain, (const double (*)[2])xz, drawn, TS_POINTS, 0);
    ts_expect_no_errors(world);
    ecs_fini(world);
}

void TerrainSample_rectangular_resize(void) {
    ecs_entity_t terrain;
    ecs_world_t *world = ts_world(&terrain);
    Terrain *t = ecs_get_mut(world, terrain, Terrain);
    t->extent = 60;
    t->extent_z = 40;
    ecs_modified(world, terrain, Terrain);
    const double points[][2] = {{35, 32}, {32, 35}, {32, -35}};
    ts_result_t results[3];
    ts_wait(world, terrain, 30, 30, 36, 36);
    ts_probe_absolute(world, terrain, points, 3, results);
    test_flt(results[1].found, 1);
    t = ecs_get_mut(world, terrain, Terrain);
    t->extent_z = 33;
    ecs_modified(world, terrain, Terrain);
    ts_frame(world);
    ts_wait(world, terrain, 30, 30, 36, 32);
    ts_probe_absolute(world, terrain, points, 3, results);
    test_flt(results[0].found, 1);
    test_flt(results[1].found, 0);
    test_flt(results[2].found, 0);
    ts_expect_no_errors(world);
    ecs_fini(world);
}
