/**
 * @file Placement.c
 * @brief Tests for the placement of pcg.Area instances on the GPU (src/pcg/place.c,
 * pcg_place.wgsl): its hashes match the CPU, its instances do not depend on the order or the
 * batching of its jobs, nor on where the focus came from, nothing is placed twice across tiles,
 * nested clusters, conditions and relations hold, a moved object places again, no ground is read
 * back for it and its pipelines do not grow with its rules.
 *
 * The scene is test/assets/pcg/place.flecs, the rules test/assets/pcg/rules.flecs.
 */

#include <box.h>
#include <bake_test.h>
#include <math.h>
#include "render.h"
#include "draw.h"
#include "draw_batch.h"
#include "render_test.h"
#include "terrain.h"
#include "gpu_probes.h"
#include "place.h"
#include "place_area.h"
#include "modifier.h"

/** Seconds of a frame */
#define PL_DELTA (1.0f / 60.0f)

/** Frames a test waits at most for its areas */
#define PL_FRAMES (900)

/** An instance of an area */
typedef struct pl_instance_t {
    uint64_t id;            /**< Its id */
    ecs_entity_t prefab;    /**< Its prefab */
    double p[3];            /**< Its position */
} pl_instance_t;

/** An instance a test expects */
typedef struct pl_want_t {
    ecs_entity_t prefab;    /**< Its prefab */
    double x, y, z;         /**< Its position */
    double yaw;             /**< Its yaw */
    double sx, sy;          /**< Its scale along X and Y */
    bool found;             /**< Whether an instance matched it */
} pl_want_t;

/** Create a headless world that renders on the main thread and run the scene and the rules.
 *
 * @param terrain Receives the terrain
 * @return The world
 */
static ecs_world_t* pl_world(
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
    const char *files[2] = { "test/assets/pcg/place.flecs", "test/assets/pcg/rules.flecs" };
    int32_t i;
    for (i = 0; i < 2; i ++) {
        char *path = box_app_locate(files[i]);
        test_assert(path != NULL);
        test_assert(ecs_script_run_file(world, path) == 0);
        ecs_os_free(path);
    }

    *terrain = ecs_lookup(world, "place_hills");
    test_assert(*terrain != 0);

    return world;
}

/** Add an area that places a rule on the GPU, centered on the origin.
 *
 * @param world The world
 * @param terrain The terrain
 * @param rule Name of the rule
 * @param size Edge of the area
 * @return The area
 */
static ecs_entity_t pl_area(
    ecs_world_t *world,
    ecs_entity_t terrain,
    const char *rule,
    float size)
{
    ecs_entity_t area = ecs_new(world);
    ecs_set(world, area, Position, {0, 0, 0});
    ecs_set(world, area, Rectangle, {{size, size}});
    ecs_set(world, area, PcgArea, {.rule = ecs_lookup(world, rule), .seed = 3,
        .ground = terrain, .gpu = true, .entity_radius = 1e6});

    return area;
}

/** Run frames until an area has placed every tile of its rings and no job runs, for a few
 * frames in a row.
 *
 * @param world The world
 * @param area The area
 */
static void pl_settle(
    ecs_world_t *world,
    ecs_entity_t area)
{
    int32_t i, still = 0;
    for (i = 0; i < PL_FRAMES && still < 8; i ++) {
        ecs_progress(world, PL_DELTA);
        box_render_sync(world);
        const PcgStatus *s = ecs_get(world, area, PcgStatus);
        still = s && s->chunks && s->evaluations && !s->pending && !s->waiting && !s->created && !s->deleted ?
            still + 1 : 0;
    }

    const PcgStatus *s = ecs_get(world, area, PcgStatus);
    test_assert(s != NULL);
    test_bool(s->invalid, false);
    test_int(s->pending, 0);
    test_assert(s->evaluations > 0);
}

/** Order instances by id.
 *
 * @param a The first instance
 * @param b The second instance
 * @return The order
 */
static int pl_cmp(
    const void *a,
    const void *b)
{
    const pl_instance_t *ia = a, *ib = b;

    return (ia->id > ib->id) - (ia->id < ib->id);
}

/** Get the instances of an area by id.
 *
 * @param world The world
 * @param area The area
 * @param out Receives pl_instance_t
 */
static void pl_collect(
    ecs_world_t *world,
    ecs_entity_t area,
    ecs_vec_t *out)
{
    int32_t i;
    ecs_vec_init_t(NULL, out, pl_instance_t, 0);
    ecs_iter_t it = ecs_children(world, area);
    while (ecs_children_next(&it)) {
        for (i = 0; i < it.count; i ++) {
            uint64_t id = box_pcg_instance_id(world, it.entities[i]);
            const Position *p = ecs_get(world, it.entities[i], Position);
            if (!id || !p) {
                continue;
            }

            *ecs_vec_append_t(NULL, out, pl_instance_t) = (pl_instance_t){ .id = id,
                .prefab = ecs_get_target(world, it.entities[i], EcsIsA, 0),
                .p = { p->x, p->y, p->z } };
        }
    }

    qsort(ecs_vec_first(out), (size_t)ecs_vec_count(out), sizeof(pl_instance_t), pl_cmp);
}

/** Get the smallest distance between instances of two prefabs, not counting an instance with
 * itself.
 *
 * @param world The world
 * @param v The instances
 * @param a The first prefab
 * @param b The second prefab
 * @return The distance in x and z, 1e30 for none
 */
static double pl_nearest(
    ecs_world_t *world,
    const ecs_vec_t *v,
    const char *a,
    const char *b)
{
    const pl_instance_t *o = ecs_vec_first_t(v, pl_instance_t);
    ecs_entity_t pa = ecs_lookup(world, a), pb = ecs_lookup(world, b);
    double result = 1e30;
    int32_t i, k;
    for (i = 0; i < ecs_vec_count(v); i ++) {
        for (k = 0; o[i].prefab == pa && k < ecs_vec_count(v); k ++) {
            if (k != i && o[k].prefab == pb) {
                double dx = o[i].p[0] - o[k].p[0], dz = o[i].p[2] - o[k].p[2];
                double d = sqrt(dx * dx + dz * dz);
                result = d < result ? d : result;
            }
        }
    }

    return result;
}

/** Count the instances of a prefab.
 *
 * @param world The world
 * @param v The instances
 * @param prefab Name of the prefab
 * @return The count
 */
static int32_t pl_count(
    ecs_world_t *world,
    const ecs_vec_t *v,
    const char *prefab)
{
    const pl_instance_t *o = ecs_vec_first_t(v, pl_instance_t);
    ecs_entity_t e = ecs_lookup(world, prefab);
    int32_t i, result = 0;
    for (i = 0; i < ecs_vec_count(v); i ++) {
        result += o[i].prefab == e;
    }

    return result;
}

/** Check that a world logged no backend error.
 *
 * @param world The world
 */
static void pl_expect_no_errors(
    ecs_world_t *world)
{
    box_render_gpu_stats_t stats;
    test_bool(box_render_gpu_stats(world, &stats), true);
    test_int(stats.count.errors, 0);
}

void Placement_ids(void) {
    ecs_entity_t terrain;
    ecs_world_t *world = pl_world(&terrain);
    for (int32_t i = 0; i < 60; i ++) {
        ecs_progress(world, PL_DELTA);
        box_render_sync(world);
    }

    uint32_t in[8][4] = {
        {0, 0, 0, 0}, {1, 2, 3, 4}, {0xdeadbeefu, 0x12345678u, 7, 0xffffffffu},
        {5, 0, (uint32_t)-3, (uint32_t)-9}, {42, 15, (uint32_t)-7, 11}, {1, 2, 10, 0},
        {0xdeadbeefu, 0x12345678u, 6, 99}, {0x9e3779b9u, 1, 1u << 31, 12345}
    };
    uint32_t out[8][4];
    int32_t i;
    test_bool(box_render_gpu_terrain_compute(world, terrain, "test/assets/pcg/hash_probe.wgsl",
        in, (uint32_t)sizeof(in), out, (uint32_t)sizeof(out), 1), true);
    for (i = 0; i < 8; i ++) {
        box_pcg_id_t id = { in[i][0], in[i][1] };
        box_pcg_id_t h = box_pcg_id_hash(id, in[i][2], in[i][3]);
        box_pcg_id_t c = box_pcg_id_cell(in[i][0], (int32_t)in[i][2], (int32_t)in[i][3],
            in[i][1]);
        float r = box_pcg_id_random(id, in[i][2]), g;
        ecs_os_memcpy(&g, &out[i][2], ECS_SIZEOF(float));
        test_uint(out[i][0], h.lo);
        test_uint(out[i][1], h.hi);
        test_flt(g, r);
        test_uint(out[i][3], c.lo);
    }

    pl_expect_no_errors(world);
    ecs_fini(world);
}

void Placement_determinism(void) {
    ecs_vec_t runs[3];
    int32_t r, i;
    for (r = 0; r < 3; r ++) {
        ecs_entity_t terrain;
        ecs_world_t *world = pl_world(&terrain);
        box_pcg_place_order(world, r == 2 ? 1 : 0, r == 1 ? 7 : 0);
        ecs_entity_t area = pl_area(world, terrain, "PlLayered", 160);
        pl_settle(world, area);
        pl_collect(world, area, &runs[r]);
        test_assert(ecs_vec_count(&runs[r]) > 0);
        pl_expect_no_errors(world);
        ecs_fini(world);
    }

    for (r = 1; r < 3; r ++) {
        const pl_instance_t *a = ecs_vec_first_t(&runs[0], pl_instance_t);
        const pl_instance_t *b = ecs_vec_first_t(&runs[r], pl_instance_t);
        test_int(ecs_vec_count(&runs[r]), ecs_vec_count(&runs[0]));
        for (i = 0; i < ecs_vec_count(&runs[0]); i ++) {
            test_uint(a[i].id, b[i].id);
            test_assert(fabs(a[i].p[0] - b[i].p[0]) < 1e-4);
            test_assert(fabs(a[i].p[2] - b[i].p[2]) < 1e-4);
        }
    }

    for (r = 0; r < 3; r ++) {
        ecs_vec_fini_t(NULL, &runs[r], pl_instance_t);
    }
}

void Placement_order_independence(void) {
    ecs_vec_t runs[2];
    int32_t r, i, k;
    for (r = 0; r < 2; r ++) {
        ecs_entity_t terrain;
        ecs_world_t *world = pl_world(&terrain);
        ecs_entity_t walker = ecs_lookup(world, "place_walker");
        if (r) {
            ecs_set(world, walker, Position, {-200, 30, -150});
            for (i = 0; i < 120; i ++) {
                ecs_progress(world, PL_DELTA);
                box_render_sync(world);
            }
        }

        ecs_entity_t area = pl_area(world, terrain, "PlLayered", 160);
        for (i = 0; r && i < 60; i ++) {
            ecs_progress(world, PL_DELTA);
            box_render_sync(world);
        }

        ecs_set(world, walker, Position, {32, 30, 32});
        pl_settle(world, area);
        pl_collect(world, area, &runs[r]);
        pl_expect_no_errors(world);
        ecs_fini(world);
    }

    const pl_instance_t *a = ecs_vec_first_t(&runs[0], pl_instance_t);
    const pl_instance_t *b = ecs_vec_first_t(&runs[1], pl_instance_t);
    int32_t matched = 0, near = 0;
    for (i = 0, k = 0; i < ecs_vec_count(&runs[0]); i ++) {
        double dx = a[i].p[0] - 32, dz = a[i].p[2] - 32;
        if (dx * dx + dz * dz > 60.0 * 60.0) {
            continue;
        }

        near ++;
        while (k < ecs_vec_count(&runs[1]) && b[k].id < a[i].id) {
            k ++;
        }

        if (k < ecs_vec_count(&runs[1]) && b[k].id == a[i].id &&
            fabs(a[i].p[0] - b[k].p[0]) < 1e-4 && fabs(a[i].p[2] - b[k].p[2]) < 1e-4)
        {
            matched ++;
        }
    }

    test_assert(near > 0);
    test_int(matched, near);
    ecs_vec_fini_t(NULL, &runs[0], pl_instance_t);
    ecs_vec_fini_t(NULL, &runs[1], pl_instance_t);
}

void Placement_no_doubles(void) {
    ecs_entity_t terrain;
    ecs_world_t *world = pl_world(&terrain);
    ecs_entity_t area = pl_area(world, terrain, "PlTrees", 240);
    ecs_vec_t v;
    int32_t i;
    pl_settle(world, area);
    pl_collect(world, area, &v);
    const pl_instance_t *o = ecs_vec_first_t(&v, pl_instance_t);
    test_assert(ecs_vec_count(&v) > 50);
    for (i = 1; i < ecs_vec_count(&v); i ++) {
        test_assert(o[i].id != o[i - 1].id);
    }

    double d = pl_nearest(world, &v, "PlOak", "PlOak");
    d = fmin(d, pl_nearest(world, &v, "PlOak", "PlPine"));
    d = fmin(d, pl_nearest(world, &v, "PlPine", "PlPine"));
    test_assert(d >= 4.0 - 1e-3);
    test_assert(pl_count(world, &v, "PlOak") > pl_count(world, &v, "PlPine"));
    ecs_vec_fini_t(NULL, &v, pl_instance_t);
    pl_expect_no_errors(world);
    ecs_fini(world);
}

void Placement_nested_clusters(void) {
    ecs_entity_t terrain;
    ecs_world_t *world = pl_world(&terrain);
    ecs_entity_t area = pl_area(world, terrain, "PlGroves", 160);
    ecs_vec_t v;
    int32_t i, k;
    pl_settle(world, area);
    pl_collect(world, area, &v);
    const pl_instance_t *o = ecs_vec_first_t(&v, pl_instance_t);
    ecs_entity_t oak = ecs_lookup(world, "PlOak"), fern = ecs_lookup(world, "PlFern");
    int32_t oaks = pl_count(world, &v, "PlOak"), ferns = pl_count(world, &v, "PlFern");
    test_assert(oaks > 0);
    test_assert(ferns >= oaks);
    for (i = 0; i < ecs_vec_count(&v); i ++) {
        double nearest = 1e30;
        for (k = 0; o[i].prefab == fern && k < ecs_vec_count(&v); k ++) {
            if (o[k].prefab == oak) {
                double dx = o[i].p[0] - o[k].p[0], dz = o[i].p[2] - o[k].p[2];
                nearest = fmin(nearest, sqrt(dx * dx + dz * dz));
            }
        }

        test_assert(o[i].prefab != fern || nearest <= 3.0 + 1e-3);
    }

    ecs_vec_fini_t(NULL, &v, pl_instance_t);
    pl_expect_no_errors(world);
    ecs_fini(world);
}

void Placement_parallel_clusters(void) {
    ecs_entity_t terrain;
    ecs_world_t *world = pl_world(&terrain);
    test_assert(ecs_script_run(world, "clusters", "using box.world\n"
        "PlBranch { pcg.Rule\n"
        "  leaf { pcg.Cluster: {count: {9, 9}, radius: 0, emit: PlFern} } }\n"
        "PlRoot { pcg.Rule\n"
        "  direct { pcg.Place: {items: [{PlStone, 1}]} }\n"
        "  fork { pcg.Cluster: {count: {5, 5}, radius: 0, emit: PlBranch} }\n"
        "  other { pcg.Cluster: {count: {3, 3}, radius: 0, emit: PlFlower} } }\n"
        "PlForest { pcg.Rule\n"
        "  sites { pcg.Scatter: {density: 0.2, spacing: 5, seed: 19, emit: PlRoot} } }",
        NULL) == 0);
    ecs_entity_t area = pl_area(world, terrain, "PlForest", 96);
    ecs_vec_t v;
    pl_settle(world, area);
    pl_collect(world, area, &v);
    int32_t sites = pl_count(world, &v, "PlStone");
    test_assert(sites > 0);
    test_int(pl_count(world, &v, "PlFern"), 45 * sites);
    test_int(pl_count(world, &v, "PlFlower"), 3 * sites);
    const pl_instance_t *o = ecs_vec_first_t(&v, pl_instance_t);
    for (int32_t i = 1; i < ecs_vec_count(&v); i ++) {
        test_assert(o[i - 1].id != o[i].id);
    }

    ecs_vec_fini_t(NULL, &v, pl_instance_t);
    pl_expect_no_errors(world);
    ecs_fini(world);
}

void Placement_filters(void) {
    ecs_entity_t terrain;
    ecs_world_t *world = pl_world(&terrain);
    test_assert(ecs_script_run(world, "filters", "using box.world\n"
        "PlLowHigh { pcg.Rule\n"
        "  low { pcg.Scatter: {density: 4, spacing: 0.8, mode: ScatterPoisson, seed: 31, "
        "emit: PlFlower}\n    pcg.When: {height: {-100, 20}} }\n"
        "  high { pcg.Scatter: {density: 4, spacing: 0.8, mode: ScatterPoisson, seed: 32, "
        "emit: PlStone}\n    pcg.When: {height: {20, 100}, slope: {0, 30}} } }\n", NULL) == 0);
    ecs_entity_t area = pl_area(world, terrain, "PlLowHigh", 160);
    ecs_vec_t v;
    int32_t i;
    pl_settle(world, area);
    pl_collect(world, area, &v);
    const pl_instance_t *o = ecs_vec_first_t(&v, pl_instance_t);
    ecs_entity_t flower = ecs_lookup(world, "PlFlower"), stone = ecs_lookup(world, "PlStone");
    test_assert(pl_count(world, &v, "PlFlower") > 0);
    test_assert(pl_count(world, &v, "PlStone") > 0);
    for (i = 0; i < ecs_vec_count(&v); i ++) {
        test_assert(o[i].prefab != flower || o[i].p[1] <= 20.0 + 0.5);
        test_assert(o[i].prefab != stone || o[i].p[1] >= 20.0 - 0.5);
    }

    const PcgStatus *s = ecs_get(world, area, PcgStatus);
    test_assert(s->filtered > 0);
    ecs_vec_fini_t(NULL, &v, pl_instance_t);
    pl_expect_no_errors(world);
    ecs_fini(world);
}

void Placement_relations(void) {
    ecs_entity_t terrain;
    ecs_world_t *world = pl_world(&terrain);
    ecs_entity_t area = pl_area(world, terrain, "PlLayered", 160);
    ecs_vec_t v;
    int32_t i, k;
    pl_settle(world, area);
    pl_collect(world, area, &v);
    const pl_instance_t *o = ecs_vec_first_t(&v, pl_instance_t);
    ecs_entity_t fern = ecs_lookup(world, "PlFern"), bush = ecs_lookup(world, "PlBush");
    test_assert(pl_count(world, &v, "PlOak") > 0);
    test_assert(pl_count(world, &v, "PlBush") > 0);
    test_assert(pl_count(world, &v, "PlFern") > 0);
    test_assert(pl_nearest(world, &v, "PlBush", "PlOak") >= 2.0 + 1.5 - 1e-3);
    test_assert(pl_nearest(world, &v, "PlFern", "PlFern") >= 1.0 + 0.3 - 1e-3);
    for (i = 0; i < ecs_vec_count(&v); i ++) {
        double nearest = 1e30;
        for (k = 0; o[i].prefab == fern && k < ecs_vec_count(&v); k ++) {
            if (o[k].prefab == bush) {
                double dx = o[i].p[0] - o[k].p[0], dz = o[i].p[2] - o[k].p[2];
                nearest = fmin(nearest, sqrt(dx * dx + dz * dz));
            }
        }

        test_assert(o[i].prefab != fern || nearest <= 4.0 + 1.0 + 0.8 + 1e-3);
    }

    ecs_vec_fini_t(NULL, &v, pl_instance_t);
    pl_expect_no_errors(world);
    ecs_fini(world);
}

void Placement_invalidation(void) {
    ecs_entity_t terrain;
    ecs_world_t *world = pl_world(&terrain);
    ecs_entity_t marker = ecs_new_w_id(world, ecs_lookup(world, "PlMarker"));
    ecs_set(world, marker, Position, {10, 0, 10});
    ecs_entity_t area = pl_area(world, terrain, "PlAvoid", 160);
    double at[2][2] = {{10, 10}, {40, 40}};
    int32_t r, i;
    for (r = 0; r < 2; r ++) {
        ecs_vec_t v;
        if (r) {
            ecs_set(world, marker, Position, {40, 0, 40});
        }

        pl_settle(world, area);
        pl_collect(world, area, &v);
        const pl_instance_t *o = ecs_vec_first_t(&v, pl_instance_t);
        double gone = 1e30, back = 1e30;
        for (i = 0; i < ecs_vec_count(&v); i ++) {
            double dx = o[i].p[0] - at[r][0], dz = o[i].p[2] - at[r][1];
            double ox = o[i].p[0] - at[0][0], oz = o[i].p[2] - at[0][1];
            gone = fmin(gone, sqrt(dx * dx + dz * dz));
            back = fmin(back, sqrt(ox * ox + oz * oz));
        }

        test_assert(ecs_vec_count(&v) > 0);
        test_assert(gone >= 3.0 - 1e-3);
        test_assert(!r || back < 3.0);
        ecs_vec_fini_t(NULL, &v, pl_instance_t);
    }

    pl_expect_no_errors(world);
    ecs_fini(world);
}

void Placement_no_ground_readback(void) {
    ecs_entity_t terrain;
    ecs_world_t *world = pl_world(&terrain);
    ecs_entity_t marker = ecs_new_w_id(world, ecs_lookup(world, "PlMarker"));
    ecs_set(world, marker, Position, {10, 0, 10});
    ecs_entity_t area = pl_area(world, terrain, "PlAvoid", 160);
    box_render_gpu_stats_t before, after;
    int32_t i;
    pl_settle(world, area);
    for (i = 0; i < 30; i ++) {
        ecs_progress(world, PL_DELTA);
        box_render_sync(world);
    }

    int32_t graphs = ecs_count_id(world, ecs_id(TextureGraph));
    test_bool(box_render_gpu_stats(world, &before), true);
    ecs_set(world, marker, Position, {-30, 0, 20});
    pl_settle(world, area);
    test_bool(box_render_gpu_stats(world, &after), true);
    test_int(after.count.maps[BOX_RENDER_MAP_TEXTURE], before.count.maps[BOX_RENDER_MAP_TEXTURE]);
    test_assert(after.count.maps[BOX_RENDER_MAP_PLACEMENT] >
        before.count.maps[BOX_RENDER_MAP_PLACEMENT]);
    test_assert(after.count.pcg_jobs > before.count.pcg_jobs);
    test_int(ecs_count_id(world, ecs_id(TextureGraph)), graphs);
    pl_expect_no_errors(world);
    ecs_fini(world);
}

void Placement_program_count(void) {
    int32_t sizes[3] = { 5, 50, 500 }, cached[3], r, i;
    for (r = 0; r < 3; r ++) {
        ecs_entity_t terrain;
        ecs_world_t *world = pl_world(&terrain);
        ecs_strbuf_t buf = ECS_STRBUF_INIT;
        ecs_strbuf_appendstr(&buf, "using box.world\nPcTop { pcg.Rule\n");
        for (i = 0; i < sizes[r]; i ++) {
            ecs_strbuf_append(&buf, " s%d { pcg.Scatter: {density: 0.2, spacing: 4, seed: %d, "
                "emit: %s} }\n", i, i + 1, i % 2 ? "PlOak" : "PlPine");
        }

        ecs_strbuf_appendstr(&buf, "}\n");
        char *code = ecs_strbuf_get(&buf);
        test_assert(ecs_script_run(world, "rules", code, NULL) == 0);
        ecs_os_free(code);
        ecs_entity_t area = pl_area(world, terrain, "PcTop", 64);
        pl_settle(world, area);
        box_render_gpu_stats_t stats;
        test_bool(box_render_gpu_stats(world, &stats), true);
        test_assert(stats.count.pcg_dispatches > 0);
        test_assert(ecs_get(world, area, PcgStatus)->instances > 0);
        cached[r] = stats.gauge.pipelines_cached;
        pl_expect_no_errors(world);
        ecs_fini(world);
    }

    test_int(cached[1], cached[0]);
    test_int(cached[2], cached[0]);
}

void Placement_unread_object_keeps_tiles(void) {
    ecs_entity_t terrain;
    ecs_world_t *world = pl_world(&terrain);
    ecs_entity_t marker = ecs_new_w_id(world, ecs_lookup(world, "PlMarker"));
    ecs_set(world, marker, Position, {10, 0, 10});
    ecs_entity_t area = pl_area(world, terrain, "PlAvoid", 160);
    ecs_entity_t other = ecs_new_w_id(world, ecs_lookup(world, "PlMarker"));
    box_render_gpu_stats_t before, after;
    int32_t i;
    pl_settle(world, area);
    test_bool(box_render_gpu_stats(world, &before), true);
    for (i = 0; i < 60; i ++) {
        ecs_set(world, other, Position, {100.5f + (float)(i % 2) * 0.25f, 0, 0});
        ecs_progress(world, PL_DELTA);
        box_render_sync(world);
    }

    test_bool(box_render_gpu_stats(world, &after), true);
    const PcgStatus *s = ecs_get(world, area, PcgStatus);
    test_assert(s != NULL);
    test_int(s->pending, 0);
    test_int(after.count.pcg_jobs, before.count.pcg_jobs);
    pl_expect_no_errors(world);
    ecs_fini(world);
}

void Placement_layout_grounded(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    ecs_entity_t capture = ecs_entity(world, { .name = "capture" });
    ecs_set(world, capture, Surface, {.width = 64, .height = 48, .resolution_scale = 1});
    char *path = box_app_locate("test/assets/pcg/layout.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    ecs_entity_t terrain = ecs_lookup(world, "lay_land");
    ecs_entity_t house = ecs_lookup(world, "LyHouse");
    test_assert(terrain != 0);
    ecs_entity_t area = ecs_entity(world, { .name = "town", .parent = terrain });
    ecs_set(world, area, Position, {0, 0, 0});
    ecs_set(world, area, Rectangle, {{60, 60}});
    ecs_set(world, area, PcgArea, {.rule = ecs_lookup(world, "LyLevelStreet"), .seed = 3,
        .ground = terrain, .gpu = true});
    int32_t f, i, still = 0, houses = 0, mods = 0;
    for (f = 0; f < PL_FRAMES && still < 8; f ++) {
        ecs_progress(world, PL_DELTA);
        box_render_sync(world);
        const PcgStatus *s = ecs_get(world, area, PcgStatus);
        still = s && s->chunks && s->evaluations && !s->pending && !s->waiting &&
            !s->created && !s->deleted ? still + 1 : 0;
    }

    const PcgStatus *s = ecs_get(world, area, PcgStatus);
    test_assert(s != NULL);
    test_bool(s->invalid, false);
    test_int(s->pending, 0);
    test_bool(s->layout, true);
    test_assert(s->modifiers >= 6);
    ecs_iter_t it = ecs_children(world, area);
    while (ecs_children_next(&it)) {
        for (i = 0; i < it.count; i ++) {
            ecs_entity_t e = it.entities[i];
            const TerrainModifier *m = ecs_get(world, e, TerrainModifier);
            if (m) {
                test_assert(m->source != 0);
                test_assert(ecs_has(world, m->source, TerrainAnchor));
                mods ++;
            } else if (box_pcg_instance_id(world, e)) {
                test_assert(ecs_has_pair(world, e, EcsIsA, house));
                test_assert(fabs(ecs_get(world, e, Position)->y - 2.5) < 0.02);
                houses ++;
            }
        }
    }

    test_int(mods, s->modifiers);
    test_int(houses, s->modifiers);
    test_int(houses, s->instances);
    pl_expect_no_errors(world);
    ecs_fini(world);
}

void Placement_grades_anchored(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    ecs_entity_t capture = ecs_entity(world, { .name = "capture" });
    ecs_set(world, capture, Surface, {.width = 64, .height = 48, .resolution_scale = 1});
    char *path = box_app_locate("test/assets/pcg/layout.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    ecs_entity_t terrain = ecs_lookup(world, "lay_land");
    ecs_entity_t house = ecs_lookup(world, "LyHouse");
    test_assert(terrain != 0);
    ecs_entity_t area = ecs_entity(world, { .name = "town", .parent = terrain });
    ecs_set(world, area, Position, {0, 0, 0});
    ecs_set(world, area, Rectangle, {{60, 60}});
    ecs_set(world, area, PcgArea, {.rule = ecs_lookup(world, "LyLevelStreet"), .seed = 3,
        .ground = terrain, .gpu = true});
    int32_t f, i, still = 0, early = 0, seen = 0;
    for (f = 0; f < PL_FRAMES && still < 8; f ++) {
        ecs_progress(world, PL_DELTA);
        box_render_sync(world);
        ecs_iter_t it = ecs_children(world, area);
        while (ecs_children_next(&it)) {
            for (i = 0; i < it.count; i ++) {
                ecs_entity_t e = it.entities[i];
                if (box_pcg_instance_id(world, e) && ecs_has_pair(world, e, EcsIsA, house)) {
                    early += fabs(ecs_get(world, e, Position)->y - 2.5) >= 0.02;
                    seen ++;
                }
            }
        }

        const PcgStatus *s = ecs_get(world, area, PcgStatus);
        still = s && s->chunks && s->evaluations && !s->pending && !s->waiting &&
            !s->created && !s->deleted ? still + 1 : 0;
    }

    const PcgStatus *s = ecs_get(world, area, PcgStatus);
    test_assert(s != NULL);
    test_int(s->pending, 0);
    test_assert(s->modifiers >= 6);
    test_assert(seen > 0);
    test_int(early, 0);
    const box_terrain_modifiers_t *mods = box_terrain_modifiers_get(world, terrain);
    test_assert(mods != NULL);
    box_terrain_modifier_t **list = ecs_vec_first(&mods->list);
    int32_t emitted = 0;
    for (i = 0; i < ecs_vec_count(&mods->list); i ++) {
        const TerrainModifierStatus *ms = ecs_get(world, list[i]->entity,
            TerrainModifierStatus);
        test_bool(list[i]->emitted, true);
        test_assert(list[i]->anchor != 0);
        test_int(ecs_vec_count(&list[i]->probes), 0);
        test_assert(ms != NULL);
        test_bool(ms->resolved, true);
        test_assert(ecs_has(world, list[i]->anchor, TextureGraph));
        test_assert(!ecs_has(world, list[i]->anchor, TextureReadback));
        emitted ++;
    }

    test_int(emitted, s->modifiers);
    ecs_iter_t rit = ecs_each(world, TextureReadback);
    while (ecs_each_next(&rit)) {
        for (i = 0; i < rit.count; i ++) {
            const TextureGraph *g = ecs_get(world, rit.entities[i], TextureGraph);
            test_assert(!g || g->width != 3 || g->height != 3);
        }
    }

    pl_expect_no_errors(world);
    ecs_fini(world);
}

void Placement_layout_gates(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    ecs_entity_t capture = ecs_entity(world, { .name = "capture" });
    ecs_set(world, capture, Surface, {.width = 64, .height = 48, .resolution_scale = 1});
    char *path = box_app_locate("test/assets/pcg/layout.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    ecs_entity_t terrain = ecs_lookup(world, "lay_land");
    ecs_entity_t house = ecs_lookup(world, "LyHouse");
    test_assert(terrain != 0);
    ecs_entity_t area = ecs_entity(world, { .name = "town", .parent = terrain });
    ecs_set(world, area, Position, {0, 0, 0});
    ecs_set(world, area, Rectangle, {{60, 60}});
    const char *rules[2] = { "LyLowStreet", "LyLowerStreet" };
    int32_t r, f, i;
    for (r = 0; r < 2; r ++) {
        int32_t still = 0, houses = 0;
        ecs_set(world, area, PcgArea, {.rule = ecs_lookup(world, rules[r]), .seed = 3,
            .ground = terrain, .gpu = true});
        for (f = 0; f < PL_FRAMES && still < 8; f ++) {
            ecs_progress(world, PL_DELTA);
            box_render_sync(world);
            const PcgStatus *s = ecs_get(world, area, PcgStatus);
            still = s && s->chunks && s->evaluations && !s->pending && !s->waiting &&
                !s->created && !s->deleted ? still + 1 : 0;
        }

        const PcgStatus *s = ecs_get(world, area, PcgStatus);
        test_assert(s != NULL);
        test_bool(s->invalid, false);
        test_int(s->pending, 0);
        test_assert(s->modifiers >= 6);
        ecs_iter_t it = ecs_children(world, area);
        while (ecs_children_next(&it)) {
            for (i = 0; i < it.count; i ++) {
                ecs_entity_t e = it.entities[i];
                if (box_pcg_instance_id(world, e) && ecs_has_pair(world, e, EcsIsA, house)) {
                    test_assert(fabs(ecs_get(world, e, Position)->y - 7.0) < 0.02);
                    houses ++;
                }
            }
        }

        test_int(houses, r ? 0 : s->modifiers);
        test_int(s->instances, houses);
    }

    pl_expect_no_errors(world);
    ecs_fini(world);
}

void Placement_layout_yards(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    ecs_entity_t capture = ecs_entity(world, { .name = "capture" });
    ecs_set(world, capture, Surface, {.width = 64, .height = 48, .resolution_scale = 1});
    char *path = box_app_locate("test/assets/pcg/layout.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    ecs_entity_t terrain = ecs_lookup(world, "lay_land");
    ecs_entity_t house = ecs_lookup(world, "LyHouse"), shrub = ecs_lookup(world, "LyShrub");
    ecs_entity_t yard = ecs_lookup(world, "ly_yard");
    test_assert(terrain != 0);
    ecs_entity_t area = ecs_entity(world, { .name = "town", .parent = terrain });
    ecs_set(world, area, Position, {0, 0, 0});
    ecs_set(world, area, Rectangle, {{60, 60}});
    const char *rules[2] = { "LyYardStreet", "LyLowerYardStreet" };
    int32_t r, f, i;
    for (r = 0; r < 2; r ++) {
        int32_t still = 0, houses = 0, shrubs = 0, yards = 0;
        ecs_set(world, area, PcgArea, {.rule = ecs_lookup(world, rules[r]), .seed = 3,
            .ground = terrain});
        for (f = 0; f < PL_FRAMES && still < 8; f ++) {
            ecs_progress(world, PL_DELTA);
            box_render_sync(world);
            const PcgStatus *s = ecs_get(world, area, PcgStatus);
            still = s && s->chunks && s->evaluations && !s->pending && !s->waiting &&
                !s->created && !s->deleted ? still + 1 : 0;
        }

        const PcgStatus *s = ecs_get(world, area, PcgStatus);
        test_assert(s != NULL);
        test_bool(s->invalid, false);
        test_int(s->pending, 0);
        test_int(s->modifiers, 0);
        test_assert(s->areas >= 6);
        ecs_iter_t it = ecs_children(world, area);
        while (ecs_children_next(&it)) {
            for (i = 0; i < it.count; i ++) {
                ecs_entity_t e = it.entities[i];
                const TerrainArea *ta = ecs_get(world, e, TerrainArea);
                const Position *p = ecs_get(world, e, Position);
                if (ta) {
                    test_assert(ta->biome == yard);
                    test_flt(ta->opacity, 1.0);
                    test_bool(ta->mask != 0, r == 1);
                    test_assert(fabs(p->z) > 13);
                    yards ++;
                } else if (box_pcg_instance_id(world, e) && ecs_has_pair(world, e, EcsIsA, house)) {
                    test_assert(fabs(fabs(p->z) - 9.0) < 1e-3);
                    test_assert(fabs(p->y - 2.0) < 0.02);
                    houses ++;
                } else if (box_pcg_instance_id(world, e) && ecs_has_pair(world, e, EcsIsA, shrub)) {
                    test_assert(fabs(p->z) >= 14 - 1e-3);
                    test_assert(fabs(p->y - 2.0) < 0.02);
                    shrubs ++;
                }
            }
        }

        test_int(yards, s->areas);
        test_int(houses, r ? 0 : s->areas);
        if (r) {
            test_int(shrubs, 0);
        } else {
            test_assert(shrubs > houses);
        }

        test_int(s->instances, houses + shrubs);
    }

    pl_expect_no_errors(world);
    ecs_fini(world);
}

void Placement_bounded_edges(void) {
    ecs_entity_t terrain;
    ecs_world_t *world = pl_world(&terrain);
    Terrain *t = ecs_get_mut(world, terrain, Terrain);
    t->extent = 48;
    ecs_modified(world, terrain, Terrain);
    ecs_set(world, ecs_lookup(world, "place_walker"), Position, {0, 30, 0});
    ecs_entity_t area = pl_area(world, terrain, "PlAvoid", 96);
    int32_t strips[4] = {0}, i;
    ecs_vec_t v;
    pl_settle(world, area);
    pl_collect(world, area, &v);
    const pl_instance_t *o = ecs_vec_first_t(&v, pl_instance_t);
    for (i = 0; i < ecs_vec_count(&v); i ++) {
        test_assert(fabs(o[i].p[0]) <= 48.0 && fabs(o[i].p[2]) <= 48.0);
        strips[0] += o[i].p[0] < -40.0;
        strips[1] += o[i].p[0] > 40.0;
        strips[2] += o[i].p[2] < -40.0;
        strips[3] += o[i].p[2] > 40.0;
    }

    for (i = 0; i < 4; i ++) {
        test_assert(strips[i] > 0);
    }

    test_int(ecs_get(world, area, PcgStatus)->waiting, 0);
    ecs_vec_fini_t(NULL, &v, pl_instance_t);
    pl_expect_no_errors(world);
    ecs_fini(world);
}

void Placement_fixed_align(void) {
    ecs_entity_t terrain;
    ecs_world_t *world = pl_world(&terrain);
    test_assert(ecs_script_run(world, "aligned", "using box.world\n"
        "PlUprightSite { pcg.Rule\n  stone { pcg.Place: {items: [{PlStone, 1}], fit: Center} } }\n"
        "PlTiltedSite { pcg.Rule\n  stone { pcg.Place: {items: [{PlStone, 1}], fit: Center, "
        "placement: {align: 1}} } }\n"
        "PlUpright { pcg.Rule\n  site { pcg.Inset: {front: 1, back: 1, sides: 1, "
        "emit: PlUprightSite} } }\n"
        "PlTilted { pcg.Rule\n  site { pcg.Inset: {front: 1, back: 1, sides: 1, "
        "emit: PlTiltedSite} } }\n", NULL) == 0);
    const char *rules[2] = { "PlUpright", "PlTilted" };
    float tilt[2];
    int32_t r;
    for (r = 0; r < 2; r ++) {
        ecs_entity_t area = ecs_new(world);
        ecs_set(world, area, Position, {60, 0, 20});
        ecs_set(world, area, Rectangle, {{8, 8}});
        ecs_set(world, area, PcgArea, {.rule = ecs_lookup(world, rules[r]), .seed = 3,
            .ground = terrain, .gpu = true});
        ecs_vec_t v;
        pl_settle(world, area);
        pl_collect(world, area, &v);
        test_int(ecs_vec_count(&v), 1);
        ecs_entity_t e = 0;
        ecs_iter_t it = ecs_children(world, area);
        while (ecs_children_next(&it)) {
            for (int32_t i = 0; i < it.count; i ++) {
                e = box_pcg_instance_id(world, it.entities[i]) ? it.entities[i] : e;
            }
        }

        const Rotation *rot = ecs_get(world, e, Rotation);
        test_assert(rot != NULL);
        tilt[r] = fabsf(rot->x) + fabsf(rot->z);
        ecs_vec_fini_t(NULL, &v, pl_instance_t);
    }

    test_assert(tilt[0] < 1e-4f);
    test_assert(tilt[1] > 0.01f);
    pl_expect_no_errors(world);
    ecs_fini(world);
}

void Placement_visual_records(void) {
    ecs_entity_t terrain;
    ecs_world_t *world = pl_world(&terrain);
    char *path = box_app_locate("test/assets/pcg/looks.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    ecs_entity_t area = pl_area(world, terrain, "PlRocks", 160);
    box_render_placed_stats_t placed;
    ecs_vec_t v;
    int32_t i;
    pl_settle(world, area);
    for (i = 0; i < 4; i ++) {
        ecs_progress(world, PL_DELTA);
        box_render_sync(world);
    }

    pl_collect(world, area, &v);
    const PcgStatus *s = ecs_get(world, area, PcgStatus);
    test_int(ecs_vec_count(&v), 0);
    test_assert(s->instances > 100);
    test_bool(box_render_draws_placed(world, &placed), true);
    test_int(placed.slots, s->instances);
    test_int(placed.batches, 1);
    ecs_vec_fini_t(NULL, &v, pl_instance_t);
    pl_expect_no_errors(world);
    ecs_fini(world);
}

void Placement_visual_outline(void) {
    ecs_entity_t terrain;
    ecs_world_t *world = pl_world(&terrain);
    char *path = box_app_locate("test/assets/pcg/looks.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    ecs_entity_t parent = ecs_new(world);
    ecs_entity_t area = pl_area(world, terrain, "PlRocks", 64);
    ecs_add_pair(world, area, EcsChildOf, parent);
    pl_settle(world, area);
    ecs_entity_t view = ecs_lookup(world, "place_view");
    ViewOutline *o = ecs_ensure(world, view, ViewOutline);
    *ecs_vec_append_t(NULL, &o->entities, ecs_entity_t) = parent;
    o->width = 3;
    o->active = parent;
    o->active_color = (rgba){0, 255, 0, 255};
    ecs_modified(world, view, ViewOutline);
    ecs_progress(world, PL_DELTA);
    box_render_sync(world);
    box_render_draws_t *d = box_draws_state(world);
    int32_t count = ecs_vec_count(&d->outlines), i;
    test_assert(count > 0);
    test_int(count, ecs_get(world, area, PcgStatus)->instances);
    for (i = 0; i < count; i ++) {
        test_int(ecs_vec_get_t(&d->outlines, box_render_outline_t, i)->active, 1);
    }

    ecs_delete(world, area);
    ecs_progress(world, PL_DELTA);
    box_render_sync(world);
    test_int(ecs_vec_count(&d->outlines), 0);
    pl_expect_no_errors(world);
    ecs_fini(world);
}

void Placement_hybrid(void) {
    ecs_entity_t terrain;
    ecs_world_t *world = pl_world(&terrain);
    char *path = box_app_locate("test/assets/pcg/looks.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    ecs_entity_t walker = ecs_lookup(world, "place_walker");
    ecs_entity_t area = ecs_new(world);
    ecs_set(world, area, Position, {0, 0, 0});
    ecs_set(world, area, Rectangle, {{160, 160}});
    ecs_set(world, area, PcgArea, {.rule = ecs_lookup(world, "PlLamps"), .seed = 3,
        .ground = terrain, .gpu = true, .entity_radius = 30});
    double at[2][2] = {{32, 32}, {-30, -20}};
    int32_t r, i;
    for (r = 0; r < 2; r ++) {
        box_render_placed_stats_t placed;
        ecs_vec_t v;
        ecs_set(world, walker, Position, {(float)at[r][0], 30, (float)at[r][1]});
        pl_settle(world, area);
        for (i = 0; i < 4; i ++) {
            ecs_progress(world, PL_DELTA);
            box_render_sync(world);
        }

        pl_collect(world, area, &v);
        const pl_instance_t *o = ecs_vec_first_t(&v, pl_instance_t);
        const PcgStatus *s = ecs_get(world, area, PcgStatus);
        test_assert(ecs_vec_count(&v) > 0);
        for (i = 0; i < ecs_vec_count(&v); i ++) {
            double dx = o[i].p[0] - at[r][0], dz = o[i].p[2] - at[r][1];
            test_assert(dx * dx + dz * dz < 34.0 * 34.0);
            test_assert(o[i].prefab == ecs_lookup(world, "PlLamp"));
        }

        test_bool(box_render_draws_placed(world, &placed), true);
        test_assert(placed.slots > 0);
        test_int(placed.slots + ecs_vec_count(&v), s->instances);
        ecs_vec_fini_t(NULL, &v, pl_instance_t);
    }

    pl_expect_no_errors(world);
    ecs_fini(world);
}

void Placement_overrides(void) {
    ecs_entity_t terrain;
    ecs_world_t *world = pl_world(&terrain);
    char *path = box_app_locate("test/assets/pcg/looks.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    ecs_entity_t walker = ecs_lookup(world, "place_walker");
    ecs_entity_t rock = ecs_lookup(world, "PlRock");
    ecs_entity_t area = ecs_entity(world, { .name = "rocks_area" });
    ecs_set(world, area, Position, {0, 0, 0});
    ecs_set(world, area, Rectangle, {{400, 400}});
    ecs_set(world, area, PcgArea, {.rule = ecs_lookup(world, "PlRocks"), .seed = 3,
        .ground = terrain, .gpu = true});
    box_render_placed_stats_t placed;
    uint64_t ids[2] = {0, 0};
    ecs_entity_t hit_area = 0;
    double distance = 0;
    int32_t i, x, z, found = 0;
    pl_settle(world, area);
    for (x = 20; x < 44 && found < 2; x ++) {
        for (z = 20; z < 44 && found < 2; z ++) {
            double o[3] = {x, 200, z};
            float dir[3] = {0, -1, 0};
            uint64_t id = 0;
            if (box_pcg_pick_instance(world, o, dir, 1000, &hit_area, &id, &distance) &&
                (!found || id != ids[0]))
            {
                ids[found ++] = id;
            }
        }
    }

    test_int(found, 2);
    test_assert(hit_area == area);
    const PcgStatus *s = ecs_get(world, area, PcgStatus);
    int32_t instances = s->instances;
    test_bool(box_render_draws_placed(world, &placed), true);
    int32_t slots = placed.slots;
    test_int(slots, instances);

    ecs_entity_t promoted = box_pcg_promote(world, area, ids[0]);
    test_assert(promoted != 0);
    test_assert(ecs_has_pair(world, promoted, EcsIsA, rock));
    test_assert(ecs_has_id(world, promoted, PcgPlaced));
    test_assert(box_pcg_instance_id(world, promoted) == ids[0]);

    char name[32];
    ecs_os_snprintf(name, 32, "p%016llx", (unsigned long long)ids[1]);
    char *code = flecs_asprintf(
        "using box.material\nrocks_area {\n  %s { Rgb: {4, 0, 0} }\n}\n", name);
    ecs_entity_t script = ecs_script(world, {
        .entity = ecs_entity(world, { .name = "rocks_script" }), .code = code });
    test_assert(script != 0);
    ecs_os_free(code);
    for (i = 0; i < 8; i ++) {
        ecs_progress(world, PL_DELTA);
        box_render_sync(world);
    }

    ecs_entity_t declared = ecs_lookup_child(world, area, name);
    test_assert(declared != 0);
    test_assert(ecs_has_pair(world, declared, EcsIsA, rock));
    test_assert(ecs_has_id(world, declared, PcgPlaced));
    test_int(ecs_get(world, declared, Rgb)->r, 4);
    test_int(ecs_get(world, area, PcgStatus)->instances, instances);
    test_bool(box_render_draws_placed(world, &placed), true);
    test_int(placed.slots, slots - 2);

    ecs_set(world, walker, Position, {-1500, 30, -1500});
    pl_settle(world, area);
    test_assert(ecs_is_alive(world, declared));
    test_assert(!ecs_has_id(world, declared, PcgPlaced));
    test_int(ecs_get(world, declared, Rgb)->r, 4);
    ecs_set(world, walker, Position, {32, 30, 32});
    pl_settle(world, area);
    for (i = 0; i < 4; i ++) {
        ecs_progress(world, PL_DELTA);
        box_render_sync(world);
    }

    test_assert(ecs_lookup_child(world, area, name) == declared);
    test_assert(ecs_has_id(world, declared, PcgPlaced));
    test_assert(ecs_has_pair(world, declared, EcsIsA, rock));
    test_int(ecs_get(world, declared, Rgb)->r, 4);
    promoted = box_pcg_instance(world, area, ids[0]);
    test_assert(promoted != 0);
    test_assert(ecs_has_id(world, promoted, PcgPlaced));
    test_int(ecs_get(world, area, PcgStatus)->instances, instances);
    test_bool(box_render_draws_placed(world, &placed), true);
    test_int(placed.slots, slots - 2);
    pl_expect_no_errors(world);
    ecs_fini(world);
}

void Placement_pick(void) {
    ecs_entity_t terrain;
    ecs_world_t *world = pl_world(&terrain);
    char *path = box_app_locate("test/assets/pcg/looks.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    ecs_entity_t area = pl_area(world, terrain, "PlRocks", 160);
    ecs_entity_t hit_area = 0;
    uint64_t id = 0;
    double distance = 0, best = 1e30;
    int32_t x, z, hits = 0;
    pl_settle(world, area);
    for (x = 20; x < 44; x ++) {
        for (z = 20; z < 44; z ++) {
            double o[3] = {x, 200, z};
            float dir[3] = {0, -1, 0};
            if (box_pcg_pick_instance(world, o, dir, 1000, &hit_area, &id, &distance)) {
                test_assert(hit_area == area);
                test_assert(id != 0);
                test_assert(distance > 0 && distance < 400);
                best = distance < best ? distance : best;
                hits ++;
            }
        }
    }

    test_assert(hits > 0);
    double up[3] = {32, 200, 32};
    float sky[3] = {0, 1, 0};
    test_bool(box_pcg_pick_instance(world, up, sky, 1000, &hit_area, &id, &distance), false);
    double low[3] = {32, 200, 32};
    float down[3] = {0, -1, 0};
    test_bool(box_pcg_pick_instance(world, low, down, best * 0.5, &hit_area, &id, &distance),
        false);
    pl_expect_no_errors(world);
    ecs_fini(world);
}

void Placement_placed_shadows_lod(void) {
    ecs_entity_t terrain;
    ecs_world_t *world = pl_world(&terrain);
    char *path = box_app_locate("test/assets/pcg/looks.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    ecs_entity_t view = ecs_lookup(world, "place_view");
    ecs_set(world, view, View, {.camera = ecs_lookup(world, "place_walker"),
        .clear = {.enabled = true, .color = {20, 30, 60, 255}},
        .lighting = {.enabled = true},
        .shadows = {.enabled = true, .cascades = 2, .resolution = 512, .max_distance = 100},
        .lod = {.levels = 2, .distances = {0, 20}}});
    ecs_entity_t area = pl_area(world, terrain, "PlPosts", 160);
    box_render_placed_stats_t placed;
    box_render_gpu_stats_t before, after;
    int32_t i;
    test_assert(box_render_gpu_stats(world, &before));
    pl_settle(world, area);
    for (i = 0; i < 4; i ++) {
        ecs_progress(world, PL_DELTA);
        box_render_sync(world);
    }

    test_assert(box_render_gpu_stats(world, &after));
    test_bool(box_render_draws_placed(world, &placed), true);
    test_int(placed.batches, 1);
    test_int(placed.slots, ecs_get(world, area, PcgStatus)->instances);
    test_int(placed.casters, 1);
    test_int(placed.leveled, 1);
    test_int(placed.ranged, 1);
    test_assert(after.count.shadow_draws > before.count.shadow_draws);
    pl_expect_no_errors(world);
    ecs_fini(world);
}

void Placement_pooled_draws(void) {
    ecs_entity_t terrain;
    ecs_world_t *world = pl_world(&terrain);
    char *path = box_app_locate("test/assets/pcg/looks.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    ecs_entity_t view = ecs_lookup(world, "place_view");
    ecs_set(world, view, View, {.camera = ecs_lookup(world, "place_walker"),
        .clear = {.enabled = true, .color = {20, 30, 60, 255}},
        .lighting = {.enabled = true},
        .shadows = {.enabled = true, .cascades = 2, .resolution = 512, .max_distance = 100}});
    ecs_entity_t area = pl_area(world, terrain, "PlMixed", 160);
    box_render_placed_stats_t placed;
    box_render_gpu_stats_t before, after;
    ecs_vec_t v;
    int32_t i;
    pl_settle(world, area);
    test_assert(box_render_gpu_stats(world, &before));
    for (i = 0; i < 4; i ++) {
        ecs_progress(world, PL_DELTA);
        box_render_sync(world);
    }

    test_assert(box_render_gpu_stats(world, &after));
    test_bool(box_render_draws_placed(world, &placed), true);
    pl_collect(world, area, &v);
    test_int(placed.batches, 2);
    test_int(placed.slots + ecs_vec_count(&v), ecs_get(world, area, PcgStatus)->instances);
    ecs_vec_fini_t(NULL, &v, pl_instance_t);
    int64_t pooled = after.count.pooled_draws - before.count.pooled_draws;
    int64_t runs = after.count.pooled_runs - before.count.pooled_runs;
    int64_t draws = after.count.placed_draws - before.count.placed_draws;
    test_assert(pooled > 0);
    test_assert(runs >= 2 * pooled);
    test_assert(draws - pooled + runs > draws);
    pl_expect_no_errors(world);
    ecs_fini(world);
}

void Placement_pick_view(void) {
    ecs_entity_t terrain;
    ecs_world_t *world = pl_world(&terrain);
    char *path = box_app_locate("test/assets/pcg/looks.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    ecs_entity_t area = pl_area(world, terrain, "PlRocks", 160);
    PickHit hit = {0};
    char expr[128];
    int32_t x, y;
    pl_settle(world, area);
    for (y = 24; y < 48 && !hit.record; y += 2) {
        for (x = 0; x < 64 && !hit.record; x += 2) {
            ecs_value_t v = {0};
            ecs_os_snprintf(expr, ECS_SIZEOF(expr), "box.picking.pick(place_view, %d, %d)", x, y);
            test_assert(ecs_expr_run(world, expr, &v, NULL) != NULL);
            test_assert(v.type == ecs_id(PickHit));
            hit = *(const PickHit*)v.ptr;
            ecs_ptr_free(world, v.type, v.ptr);
        }
    }

    test_assert(hit.valid);
    test_assert(hit.record != 0);
    test_uint(hit.area, area);
    ecs_entity_t hit_area = 0;
    uint64_t id = 0;
    double origin[3] = { hit.origin[0], hit.origin[1], hit.origin[2] };
    double reach = hit.entity ? (double)hit.distance : 1e30;
    test_bool(box_pcg_pick_instance(world, origin, hit.dir, reach, &hit_area, &id, NULL), true);
    test_uint(id, hit.record);
    ecs_value_t v = {0};
    ecs_os_snprintf(expr, ECS_SIZEOF(expr), "box.world.pcg.promote(#%u, %llu)",
        (uint32_t)area, (unsigned long long)hit.record);
    test_assert(ecs_expr_run(world, expr, &v, NULL) != NULL);
    test_assert(v.type == ecs_id(ecs_entity_t));
    ecs_entity_t promoted = *(const ecs_entity_t*)v.ptr;
    ecs_ptr_free(world, v.type, v.ptr);
    test_assert(promoted != 0);
    test_assert(ecs_is_alive(world, promoted));
    test_uint(ecs_get_parent(world, promoted), area);
    test_assert(ecs_has_pair(world, promoted, EcsIsA, ecs_lookup(world, "PlRock")));
    pl_expect_no_errors(world);
    ecs_fini(world);
}

void Placement_pick_deleted_area(void) {
    ecs_entity_t terrain;
    ecs_world_t *world = pl_world(&terrain);
    char *path = box_app_locate("test/assets/pcg/looks.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    ecs_entity_t area = pl_area(world, terrain, "PlRocks", 160);
    ecs_entity_t ignore = ecs_new(world), hit_area = 0;
    uint64_t id = 0;
    double origin[3] = {0, 200, 0};
    float down[3] = {0, -1, 0};
    int32_t x, z;
    pl_settle(world, area);
    for (x = 20; x < 44 && !hit_area; x ++) {
        for (z = 20; z < 44 && !hit_area; z ++) {
            origin[0] = x;
            origin[2] = z;
            box_pcg_pick_instance(world, origin, down, 1000, &hit_area, &id, NULL);
        }
    }

    test_uint(hit_area, area);
    test_int(ecs_vec_count(&box_pcg_world_get(world)->areas), 1);
    ecs_delete(world, area);
    test_int(ecs_vec_count(&box_pcg_world_get(world)->areas), 0);
    test_bool(box_pcg_pick_instance(world, origin, down, 1000, &hit_area, &id, NULL), false);
    test_uint(hit_area, 0);
    test_uint(id, 0);
    test_bool(box_pcg_pick_instance_except(world, origin, down, 1000, ignore, &hit_area, &id,
        NULL), false);
    test_uint(hit_area, 0);
    ecs_progress(world, PL_DELTA);
    test_bool(box_pcg_pick_instance(world, origin, down, 1000, &hit_area, &id, NULL), false);
    pl_expect_no_errors(world);
    ecs_fini(world);
}

void Placement_placed_follow_prefab(void) {
    ecs_entity_t terrain;
    ecs_world_t *world = pl_world(&terrain);
    char *path = box_app_locate("test/assets/pcg/looks.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    ecs_set(world, ecs_new(world), MeshShader, {.impostors = true});
    ecs_set(world, ecs_new(world), MeshShader, {.blend = AlphaBlend});
    ecs_entity_t rock = ecs_lookup(world, "PlRock");
    ecs_entity_t body = ecs_lookup(world, "PlRock.body");
    test_assert(rock != 0 && body != 0);
    ecs_entity_t area = pl_area(world, terrain, "PlRocks", 160);
    box_render_placed_stats_t placed;
    int32_t i, slots;
    pl_settle(world, area);
    test_bool(box_render_draws_placed(world, &placed), true);
    slots = placed.slots;
    test_assert(slots > 0);
    test_int(placed.batches, 1);
    test_int(placed.tinted, 0);
    test_int(placed.blended, 0);
    test_int(placed.cards, 0);

    ecs_set(world, rock, Tint, {255, 0, 0, 128});
    for (i = 0; i < 2; i ++) {
        ecs_progress(world, PL_DELTA);
        box_render_sync(world);
    }

    test_bool(box_render_draws_placed(world, &placed), true);
    test_int(placed.slots, slots);
    test_int(placed.tinted, slots);

    ecs_set(world, body, Opacity, {0.5f});
    ecs_set(world, body, BlendMode, {AlphaBlend});
    for (i = 0; i < 2; i ++) {
        ecs_progress(world, PL_DELTA);
        box_render_sync(world);
    }

    test_bool(box_render_draws_placed(world, &placed), true);
    test_int(placed.slots, slots);
    test_int(placed.blended, 1);
    ecs_remove(world, body, Opacity);
    ecs_remove(world, body, BlendMode);

    ecs_set(world, rock, Impostor, {.frames = 5, .resolution = 64, .hemisphere = true,
        .distance = 20, .fade = 2});
    for (i = 0; i < 400; i ++) {
        ecs_progress(world, PL_DELTA);
        box_render_sync(world);
        const ImpostorStatus *st = ecs_get(world, rock, ImpostorStatus);
        test_assert(box_render_draws_placed(world, &placed));
        if (st && st->ready && placed.cards) {
            break;
        }
    }

    for (i = 0; i < 4; i ++) {
        ecs_progress(world, PL_DELTA);
        box_render_sync(world);
    }

    test_bool(box_render_draws_placed(world, &placed), true);
    test_int(placed.batches, 2);
    test_int(placed.cards * 2, placed.slots);
    test_int(placed.cards, slots);
    test_int(placed.ranged, 1);
    test_int(placed.blended, 0);
    test_int(placed.tinted, placed.slots);
    pl_expect_no_errors(world);
    ecs_fini(world);
}

void Placement_static_meshes_visual(void) {
    ecs_entity_t terrain;
    ecs_world_t *world = pl_world(&terrain);
    char *path = box_app_locate("test/assets/pcg/static_looks.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    ecs_entity_t area = pl_area(world, terrain, "SlStatics", 120);
    box_render_placed_stats_t placed;
    ecs_vec_t v;
    int32_t i;
    pl_settle(world, area);
    for (i = 0; i < 4; i ++) {
        ecs_progress(world, PL_DELTA);
        box_render_sync(world);
    }

    pl_collect(world, area, &v);
    const PcgStatus *s = ecs_get(world, area, PcgStatus);
    test_int(ecs_vec_count(&v), 0);
    test_assert(s->instances > 30);
    test_bool(box_render_draws_placed(world, &placed), true);
    test_int(placed.batches, 4);
    test_assert(placed.slots > s->instances);
    ecs_vec_fini_t(NULL, &v, pl_instance_t);
    pl_expect_no_errors(world);
    ecs_fini(world);
}

void Placement_scatter_lowered(void) {
    ecs_entity_t terrain;
    ecs_world_t *world = pl_world(&terrain);
    ecs_entity_t prefab = ecs_new_w_id(world, EcsPrefab);
    ecs_set(world, prefab, Box, {1, 1, 1});
    ecs_set(world, prefab, PcgInstancing, {InstanceEntity});
    ecs_entity_t scatter = ecs_new(world);
    ecs_set(world, scatter, Position, {-40, 0, -40});
    ecs_set(world, scatter, Scatter, {.items = {{prefab, 1}}, .density = 4, .spacing = 3,
        .mode = ScatterPoisson, .seed = 5, .extent = {80, 80}, .ground = terrain,
        .mask_channel = -1, .material_min = 0.5f, .slope_max = 90, .yaw = 360,
        .scale_min = 1, .scale_max = 1, .gpu = true});
    ecs_entity_t area = 0;
    ecs_vec_t v;
    int32_t i, n = 0;
    for (i = 0; i < 4 && !area; i ++) {
        ecs_progress(world, PL_DELTA);
        box_render_sync(world);
        ecs_iter_t it = ecs_children(world, scatter);
        while (ecs_children_next(&it)) {
            int32_t k;
            for (k = 0; k < it.count; k ++) {
                area = ecs_has(world, it.entities[k], PcgArea) ? it.entities[k] : area;
            }
        }
    }

    test_assert(area != 0);
    pl_settle(world, area);
    for (i = 0; i < 4; i ++) {
        ecs_progress(world, PL_DELTA);
        box_render_sync(world);
    }

    const PcgStatus *ps = ecs_get(world, area, PcgStatus);
    const ScatterStatus *ss = ecs_get(world, scatter, ScatterStatus);
    test_assert(ps->instances > 50);
    test_int(ss->instances, ps->instances);
    test_assert(ecs_get(world, area, PcgArea)->gpu);
    test_assert(box_scatter_instances(world, scatter, &n) == NULL || n == 0);
    test_int(n, 0);
    pl_collect(world, area, &v);
    const pl_instance_t *o = ecs_vec_first_t(&v, pl_instance_t);
    test_int(ecs_vec_count(&v), ps->instances);
    for (i = 0; i < ecs_vec_count(&v); i ++) {
        test_assert(o[i].p[0] >= -40.01 && o[i].p[0] <= 40.01);
        test_assert(o[i].p[2] >= -40.01 && o[i].p[2] <= 40.01);
        test_assert(o[i].prefab == prefab);
    }

    ecs_vec_fini_t(NULL, &v, pl_instance_t);
    pl_expect_no_errors(world);
    ecs_fini(world);
}

void Placement_path_place_lowered(void) {
    ecs_entity_t terrain;
    ecs_world_t *world = pl_world(&terrain);
    char *file = box_app_locate("test/assets/pcg/scatter.flecs");
    test_assert(file != NULL);
    test_assert(ecs_script_run_file(world, file) == 0);
    ecs_os_free(file);
    ecs_set(world, ecs_lookup(world, "place_walker"), Position, {0, 30, 7});
    ecs_entity_t land = ecs_lookup(world, "sc_land");
    ecs_entity_t wall = ecs_new_w_id(world, EcsPrefab);
    ecs_set(world, wall, Box, {6, 2, 0.5f});
    ecs_set(world, wall, PcgInstancing, {InstanceEntity});
    ecs_entity_t joint = ecs_new_w_id(world, EcsPrefab);
    ecs_set(world, joint, Box, {1, 3, 1});
    ecs_set(world, joint, PcgInstancing, {InstanceEntity});
    ecs_entity_t skirt = ecs_new_w_id(world, EcsPrefab);
    ecs_set(world, skirt, Box, {1, 1, 1});
    ecs_set(world, skirt, PcgInstancing, {InstanceEntity});
    ecs_entity_t path = ecs_new(world);
    Path3D *p3 = ecs_ensure(world, path, Path3D);
    p3->start[0] = -30;
    p3->start[2] = -10;
    *ecs_vec_append_t(NULL, &p3->segments, PathSegment3D) =
        (PathSegment3D){ .kind = PathLine, .end = {30, 0, -10} };
    *ecs_vec_append_t(NULL, &p3->segments, PathSegment3D) =
        (PathSegment3D){ .kind = PathLine, .end = {30, 0, 25} };
    ecs_modified(world, path, Path3D);
    PathPlace config = { .path = path, .mode = PathPlaceFit, .items = {{wall, 6, 1}},
        .joint = joint, .spacing = 1, .stretch = true, .scale_min = 1, .scale_max = 1,
        .level = true, .ground = land, .ground_mode = PathGroundStepped, .sink = 0.2f,
        .skirt = skirt };
    ecs_entity_t place = ecs_new(world);
    ecs_set(world, place, Position, {0, 0, 0});
    ecs_set_ptr(world, place, PathPlace, &config);
    ecs_entity_t area = 0;
    int32_t i, k, e;
    for (i = 0; i < PL_FRAMES && !area; i ++) {
        ecs_progress(world, PL_DELTA);
        box_render_sync(world);
        ecs_iter_t it = ecs_children(world, place);
        while (ecs_children_next(&it)) {
            for (k = 0; k < it.count; k ++) {
                area = ecs_has(world, it.entities[k], PcgArea) ? it.entities[k] : area;
            }
        }
    }

    test_assert(area != 0);
    pl_settle(world, area);
    for (i = 0; i < 4; i ++) {
        ecs_progress(world, PL_DELTA);
        box_render_sync(world);
    }

    pl_want_t want[40];
    int32_t n = 0;
    for (i = 0; i < 16; i ++) {
        bool first = i < 10;
        double stretch = first ? 1.0 : 35.0 / 36.0;
        double dx = first ? 1.0 : 0.0, dz = first ? 0.0 : 1.0;
        double cx = first ? -27.0 + 6.0 * i : 30.0;
        double cz = first ? -10.0 : -10.0 + (i - 10 + 0.5) * 35.0 / 6.0;
        double half = 3.0 * stretch, lo = 1e30, hi = -1e30;
        for (e = 0; e < 2; e ++) {
            double gx = cx + (e ? half : -half) * dx;
            double t = gx <= 0 ? 0 : gx >= 10 ? 1 : gx / 10;
            double g = 20.0 * t * t * (3.0 - 2.0 * t);
            lo = g < lo ? g : lo;
            hi = g > hi ? g : hi;
        }

        double yaw = first ? 0.0 : -GLM_PI_2;
        want[n++] = (pl_want_t){ wall, cx, hi - 0.2, cz, yaw, stretch, 1.0, false };
        want[n++] = (pl_want_t){ skirt, cx, hi - 0.2, cz, yaw, 6.0 * stretch,
            hi - lo + 0.2, false };
    }

    want[n++] = (pl_want_t){ joint, 30, 20 - 0.2, -10, -GLM_PI_4, 1.0, 1.0, false };
    const PathPlaceStatus *ps = ecs_get(world, place, PathPlaceStatus);
    test_bool(ps->waiting, false);
    test_bool(ps->invalid, false);
    test_int(ps->items, 16);
    test_int(ps->points, 1);
    test_int(ps->skirts, 16);
    test_int(ps->instances, 33);
    ecs_iter_t it = ecs_children(world, area);
    int32_t found = 0;
    while (ecs_children_next(&it)) {
        for (i = 0; i < it.count; i ++) {
            const Position *pos = ecs_get(world, it.entities[i], Position);
            const Rotation *rot = ecs_get(world, it.entities[i], Rotation);
            const Scale *sc = ecs_get(world, it.entities[i], Scale);
            ecs_entity_t prefab = ecs_get_target(world, it.entities[i], EcsIsA, 0);
            if (!box_pcg_instance_id(world, it.entities[i]) || !pos || !rot || !sc) {
                continue;
            }

            int32_t m = -1;
            for (k = 0; k < n && m < 0; k ++) {
                m = !want[k].found && want[k].prefab == prefab &&
                    fabs(want[k].x - pos->x) < 0.01 && fabs(want[k].z - pos->z) < 0.01 ? k : -1;
            }

            test_assert(m >= 0);
            want[m].found = true;
            test_assert(fabs(want[m].y - pos->y) < 0.1);
            test_assert(fabs(want[m].yaw - rot->y) < 1e-3);
            test_assert(fabs(want[m].sx - sc->x) < 1e-3);
            test_assert(fabs(want[m].sy - sc->y) < 0.1);
            test_assert(fabs(sc->z - 1.0) < 1e-3);
            found ++;
        }
    }

    test_int(found, 33);
    test_int(n, 33);
    for (i = 0; i < n; i ++) {
        test_assert(want[i].found);
    }

    pl_expect_no_errors(world);
    ecs_fini(world);
}

void Placement_scatter_filters(void) {
    ecs_entity_t terrain;
    ecs_world_t *world = pl_world(&terrain);
    char *path = box_app_locate("test/assets/pcg/scatter.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    ecs_set(world, ecs_lookup(world, "place_walker"), Position, {0, 30, 0});
    ecs_entity_t land = ecs_lookup(world, "sc_land");
    ecs_entity_t tree = ecs_lookup(world, "ScTree");
    Scatter c = {.items = {{tree, 1}}, .density = 25, .spacing = 0.5f,
        .mode = ScatterPoisson, .seed = 5, .extent = {60, 60}, .ground = land,
        .mask_channel = -1, .material_min = 0.5f, .slope_max = 90, .yaw = 360,
        .scale_min = 1, .scale_max = 1};
    ecs_entity_t sc[4], areas[4] = {0};
    int32_t i, k, f;
    for (k = 0; k < 4; k ++) {
        Scatter ck = c;
        ck.seed = 5 + k;
        if (k == 0) {
            ck.slope_max = 20;
        } else if (k == 1) {
            ck.height_min = 10;
            ck.height_max = 30;
        } else if (k == 2) {
            ck.mask_channel = 0;
            ck.mask_min = 0.5f;
            ck.mask_max = 1;
        } else {
            ck.materials[0] = ecs_lookup(world, "sc_sand");
        }

        sc[k] = ecs_new(world);
        ecs_set(world, sc[k], Position, {-30, 0, -30});
        ecs_set_ptr(world, sc[k], Scatter, &ck);
    }

    for (f = 0; f < 8; f ++) {
        ecs_progress(world, PL_DELTA);
        box_render_sync(world);
    }

    for (k = 0; k < 4; k ++) {
        ecs_iter_t it = ecs_children(world, sc[k]);
        while (ecs_children_next(&it)) {
            for (i = 0; i < it.count; i ++) {
                areas[k] = ecs_has(world, it.entities[i], PcgArea) ? it.entities[i] : areas[k];
            }
        }

        test_assert(areas[k] != 0);
    }

    for (k = 0; k < 4; k ++) {
        pl_settle(world, areas[k]);
    }

    for (k = 0; k < 4; k ++) {
        ecs_vec_t v;
        pl_collect(world, areas[k], &v);
        const pl_instance_t *o = ecs_vec_first_t(&v, pl_instance_t);
        const ScatterStatus *ss = ecs_get(world, sc[k], ScatterStatus);
        test_assert(ecs_vec_count(&v) > 10);
        test_int(ss->instances, ecs_vec_count(&v));
        test_assert(ss->filtered > 0);
        for (i = 0; i < ecs_vec_count(&v); i ++) {
            double x = o[i].p[0], z = o[i].p[2];
            test_assert(x >= -30.01 && x <= 30.01 && z >= -30.01 && z <= 30.01);
            if (k == 0) {
                test_assert(x < 1 || x > 9);
            } else if (k == 1) {
                test_assert(x > 4);
                test_assert(o[i].p[1] >= 10 - 0.5);
            } else if (k == 2) {
                test_assert(z > -1.5);
            } else {
                test_assert(x < -17);
            }
        }

        ecs_vec_fini_t(NULL, &v, pl_instance_t);
    }

    pl_expect_no_errors(world);
    ecs_fini(world);
}

void Placement_scatter_kinds(void) {
    ecs_entity_t terrain;
    ecs_world_t *world = pl_world(&terrain);
    char *path = box_app_locate("test/assets/pcg/scatter.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    ecs_set(world, ecs_lookup(world, "place_walker"), Position, {0, 30, 0});
    ecs_entity_t land = ecs_lookup(world, "sc_land");
    ecs_entity_t tree = ecs_lookup(world, "ScTree");
    ecs_entity_t grass = ecs_new(world), road = ecs_new(world), bank = ecs_new(world);
    ecs_entity_t absent = ecs_new(world);
    ecs_entity_t tiles = ecs_new(world);
    ecs_set(world, tiles, Position, {0, -50, 0});
    ecs_set(world, tiles, TileTerrain, {
        .size = 10,
        .kinds = BOX_VEC_VIEW(TileKind, {'g', grass}, {'r', road}, {'b', bank}),
        .tiles = "ggrr\nggrr\nbbgg\nbbgg"});
    ecs_entity_t small = ecs_new(world);
    ecs_set(world, small, Position, {0, -50, 0});
    ecs_set(world, small, TileTerrain, {
        .size = 10,
        .kinds = BOX_VEC_VIEW(TileKind, {'g', grass}, {'r', road}),
        .tiles = "gr\ngr"});
    Scatter c = {.items = {{tree, 1}}, .density = 25, .spacing = 0.5f,
        .mode = ScatterPoisson, .seed = 3, .extent = {40, 40}, .ground = land,
        .tiles = tiles, .mask_channel = -1, .material_min = 0.5f, .slope_max = 90,
        .yaw = 360, .scale_min = 1, .scale_max = 1};
    ecs_entity_t sc[10], areas[10] = {0};
    ecs_vec_t v[10];
    int32_t i, k, f, n[10];
    for (k = 0; k < 10; k ++) {
        Scatter ck = c;
        if (k == 1) {
            ck.kinds[0] = road;
        } else if (k == 2) {
            ck.kinds[0] = road;
            ck.kinds[1] = bank;
        } else if (k == 3) {
            ck.exclude_kinds[0] = road;
        } else if (k == 4) {
            ck.kinds[0] = absent;
        } else if (k == 5) {
            ck.tiles = 0;
            ck.kinds[0] = road;
        } else if (k == 6) {
            ck.kinds[0] = bank;
            ck.kind_edge = 5;
        } else if (k == 7) {
            ck.kinds[0] = grass;
            ck.exclude_kinds[0] = road;
            ck.kind_edge = 15;
        } else if (k == 8) {
            ck.tiles = small;
            ck.exclude_kinds[0] = road;
        } else if (k == 9) {
            ck.tiles = small;
            ck.kinds[0] = grass;
        }

        sc[k] = ecs_new(world);
        ecs_set(world, sc[k], Position, {-20, 0, -20});
        ecs_set_ptr(world, sc[k], Scatter, &ck);
    }

    for (f = 0; f < 8; f ++) {
        ecs_progress(world, PL_DELTA);
        box_render_sync(world);
    }

    for (k = 0; k < 10; k ++) {
        ecs_iter_t it = ecs_children(world, sc[k]);
        while (ecs_children_next(&it)) {
            for (i = 0; i < it.count; i ++) {
                areas[k] = ecs_has(world, it.entities[i], PcgArea) ? it.entities[i] : areas[k];
            }
        }

        test_assert(areas[k] != 0);
    }

    for (k = 0; k < 10; k ++) {
        pl_settle(world, areas[k]);
    }

    for (k = 0; k < 10; k ++) {
        pl_collect(world, areas[k], &v[k]);
        n[k] = ecs_vec_count(&v[k]);
        test_int(ecs_get(world, sc[k], ScatterStatus)->instances, n[k]);
    }

    test_assert(n[0] > 200);
    test_assert(n[1] > 50 && n[1] < n[0]);
    test_assert(n[2] > n[1]);
    test_assert(n[3] > 50 && n[3] < n[0]);
    test_int(n[4], 0);
    test_int(n[5], n[0]);
    int32_t in_road = 0, in_bank = 0, beyond = 0, banks = 0, outside = 0;
    for (k = 1; k < 10; k ++) {
        const pl_instance_t *o = ecs_vec_first_t(&v[k], pl_instance_t);
        for (i = 0; i < n[k]; i ++) {
            double x = o[i].p[0], z = o[i].p[2];
            bool road_tile = x >= 0 && z < 0, bank_tile = x < 0 && z >= 0;
            if (k == 1) {
                test_assert(road_tile);
            } else if (k == 2) {
                test_assert(road_tile || bank_tile);
                in_road += road_tile;
                in_bank += bank_tile;
            } else if (k == 3) {
                test_assert(!road_tile);
            } else if (k == 6) {
                double dx = x > 0 ? x : 0, dz = z < 0 ? -z : 0;
                test_assert(sqrt(dx * dx + dz * dz) <= 5.01);
                beyond += !bank_tile;
            } else if (k == 7) {
                test_assert(!road_tile);
                banks += bank_tile;
            } else if (k == 8) {
                test_assert(!(x >= 0 && x < 10 && z >= -10 && z < 10));
                outside += x < -10 || x >= 10 || z < -10 || z >= 10;
            } else if (k == 9) {
                test_assert(x >= -10 && x < 0 && z >= -10 && z < 10);
            }
        }
    }

    test_int(in_road, n[1]);
    test_assert(in_bank > 50);
    test_assert(beyond > 0);
    test_assert(banks > 0);
    test_assert(outside > 100);
    test_assert(n[9] > 10 && n[9] < 150);
    for (k = 0; k < 10; k ++) {
        ecs_vec_fini_t(NULL, &v[k], pl_instance_t);
    }

    pl_expect_no_errors(world);
    ecs_fini(world);
}

void Placement_scatter_ground_changes(void) {
    ecs_entity_t terrain;
    ecs_world_t *world = pl_world(&terrain);
    char *path = box_app_locate("test/assets/pcg/scatter.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    ecs_set(world, ecs_lookup(world, "place_walker"), Position, {0, 30, 0});
    ecs_entity_t land = ecs_lookup(world, "sc_land");
    ecs_entity_t tree = ecs_lookup(world, "ScTree");
    ecs_entity_t grass = ecs_new(world), road = ecs_new(world);
    ecs_entity_t tiles = ecs_new(world);
    ecs_set(world, tiles, Position, {0, -50, 0});
    ecs_set(world, tiles, TileTerrain, {.size = 20,
        .kinds = BOX_VEC_VIEW(TileKind, {'g', grass}, {'r', road}), .tiles = "gg\ngg"});
    Scatter c = {.items = {{tree, 1}}, .density = 25, .spacing = 0.5f,
        .mode = ScatterPoisson, .seed = 3, .extent = {40, 40}, .ground = land,
        .mask_channel = -1, .material_min = 0.5f, .slope_max = 90, .yaw = 360,
        .scale_min = 1, .scale_max = 1};
    ecs_entity_t sc[3], areas[3] = {0};
    int32_t i, k, f, r;
    for (k = 0; k < 3; k ++) {
        Scatter ck = c;
        if (k == 1) {
            ck.mask_channel = 0;
            ck.mask_min = 0.5f;
            ck.mask_max = 1;
        } else if (k == 2) {
            ck.tiles = tiles;
            ck.kinds[0] = road;
        }

        sc[k] = ecs_new(world);
        ecs_set(world, sc[k], Position, {-20, 0, -20});
        ecs_set_ptr(world, sc[k], Scatter, &ck);
    }

    for (f = 0; f < 8; f ++) {
        ecs_progress(world, PL_DELTA);
        box_render_sync(world);
    }

    for (k = 0; k < 3; k ++) {
        ecs_iter_t it = ecs_children(world, sc[k]);
        while (ecs_children_next(&it)) {
            for (i = 0; i < it.count; i ++) {
                areas[k] = ecs_has(world, it.entities[i], PcgArea) ? it.entities[i] : areas[k];
            }
        }

        test_assert(areas[k] != 0);
    }

    for (r = 0; r < 4; r ++) {
        if (r == 1) {
            test_assert(ecs_script_run(world, "change", "using box.texture\n"
                "sc_land {\n"
                "  height { nodes.Multiply: {a: sc_land.step, b_value: {30, 30, 30, 30}} }\n"
                "  masks { nodes.Combine: {r_value: 0, a_value: 1} }\n"
                "}\n", NULL) == 0);
            ecs_set(world, tiles, TileTerrain, {.size = 20,
                .kinds = BOX_VEC_VIEW(TileKind, {'g', grass}, {'r', road}),
                .tiles = "rr\nrr"});
        } else if (r == 2) {
            ecs_set(world, land, Position, {0, 5, 0});
        }

        for (f = 0; f < 4; f ++) {
            ecs_progress(world, PL_DELTA);
            box_render_sync(world);
        }

        for (k = 0; k < 3; k ++) {
            pl_settle(world, areas[k]);
        }

        for (f = 0; f < 30; f ++) {
            ecs_progress(world, PL_DELTA);
            box_render_sync(world);
        }

        if (r == 3) {
            break;
        }

        double high = r == 0 ? 20 : r == 1 ? 30 : 35, low = r == 2 ? 5 : 0;
        ecs_vec_t v[3];
        int32_t checked = 0;
        for (k = 0; k < 3; k ++) {
            pl_collect(world, areas[k], &v[k]);
        }

        const pl_instance_t *o = ecs_vec_first_t(&v[0], pl_instance_t);
        test_assert(ecs_vec_count(&v[0]) > 200);
        for (i = 0; i < ecs_vec_count(&v[0]); i ++) {
            if (o[i].p[0] > 11) {
                test_assert(fabs(o[i].p[1] - high) < 0.1);
                checked ++;
            } else if (o[i].p[0] < -1) {
                test_assert(fabs(o[i].p[1] - low) < 0.1);
                checked ++;
            }
        }

        test_assert(checked > 100);
        if (r == 0) {
            test_assert(ecs_vec_count(&v[1]) > 50);
            test_int(ecs_vec_count(&v[2]), 0);
        } else {
            test_int(ecs_vec_count(&v[1]), 0);
            test_int(ecs_vec_count(&v[2]), ecs_vec_count(&v[0]));
        }

        for (k = 0; k < 3; k ++) {
            ecs_vec_fini_t(NULL, &v[k], pl_instance_t);
        }
    }

    pl_expect_no_errors(world);
    ecs_fini(world);
}

void Placement_scatter_waits_and_aligns(void) {
    ecs_entity_t terrain;
    ecs_world_t *world = pl_world(&terrain);
    char *path = box_app_locate("test/assets/pcg/scatter.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    ecs_set(world, ecs_lookup(world, "place_walker"), Position, {0, 30, 0});
    ecs_entity_t land = ecs_lookup(world, "sc_land");
    ecs_entity_t tree = ecs_lookup(world, "ScTree");
    ecs_entity_t s = ecs_new(world);
    ecs_set(world, s, Position, {-20, 0, -20});
    ecs_set(world, s, Scatter, {.items = {{tree, 1}}, .density = 25, .spacing = 0.5f,
        .mode = ScatterPoisson, .seed = 3, .extent = {40, 40}, .ground = land,
        .mask_channel = -1, .material_min = 0.5f, .slope_max = 90, .align = 1,
        .scale_min = 1, .scale_max = 1});
    ecs_entity_t area = 0;
    int32_t i, f;
    ecs_progress(world, PL_DELTA);
    box_render_sync(world);
    const ScatterStatus *st = ecs_get(world, s, ScatterStatus);
    test_assert(st != NULL);
    test_int(st->instances, 0);
    bool waited = false;
    for (f = 0; f < 8; f ++) {
        st = ecs_get(world, s, ScatterStatus);
        waited |= st->waiting;
        ecs_progress(world, PL_DELTA);
        box_render_sync(world);
    }

    ecs_iter_t it = ecs_children(world, s);
    while (ecs_children_next(&it)) {
        for (i = 0; i < it.count; i ++) {
            area = ecs_has(world, it.entities[i], PcgArea) ? it.entities[i] : area;
        }
    }

    test_assert(area != 0);
    pl_settle(world, area);
    st = ecs_get(world, s, ScatterStatus);
    test_bool(waited, true);
    test_bool(st->waiting, false);
    test_assert(st->instances > 200);
    test_assert(st->evaluations > 0);
    int32_t sloped = 0, flat = 0;
    it = ecs_children(world, area);
    while (ecs_children_next(&it)) {
        for (i = 0; i < it.count; i ++) {
            const Position *p = ecs_get(world, it.entities[i], Position);
            const Rotation *rot = ecs_get(world, it.entities[i], Rotation);
            if (!box_pcg_instance_id(world, it.entities[i]) || !p || !rot) {
                continue;
            }

            double t = p->x <= 0 ? 0 : p->x >= 10 ? 1 : p->x / 10;
            double h = 20 * t * t * (3 - 2 * t);
            float tilt = fabsf(rot->x) + fabsf(rot->z);
            test_assert(fabs(p->y - h) < 0.15);
            if (p->x < -1 || p->x > 11) {
                test_assert(tilt < 0.02f);
                flat ++;
            } else if (p->x > 3 && p->x < 7) {
                test_assert(tilt > 0.5f);
                sloped ++;
            }
        }
    }

    test_assert(flat > 100);
    test_assert(sloped > 10);
    pl_expect_no_errors(world);
    ecs_fini(world);
}

void Placement_placed_material_prefab(void) {
    ecs_entity_t terrain;
    ecs_world_t *world = pl_world(&terrain);
    char *path = box_app_locate("test/assets/pcg/looks.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    ecs_set(world, ecs_new(world), MeshShader, {.wind = true});
    ecs_entity_t bush = ecs_lookup(world, "PlBush");
    test_assert(bush != 0);
    ecs_entity_t inst = ecs_new_w_pair(world, EcsIsA, bush);
    ecs_set(world, inst, Position, {0, 200, 0});
    ecs_entity_t area = pl_area(world, terrain, "PlBushes", 120);
    box_render_placed_stats_t placed;
    int32_t i, k, s, slots = 0;
    pl_settle(world, area);
    for (i = 0; i < 4; i ++) {
        ecs_progress(world, PL_DELTA);
        box_render_sync(world);
    }

    ecs_entity_t leaves = ecs_lookup_child(world, inst, "leaves");
    test_assert(leaves != 0);
    const MaterialId *id = ecs_get(world, leaves, MaterialId);
    test_assert(id != NULL);
    test_assert(id->value != UINT32_MAX);
    box_render_draws_t *d = box_draws_state(world);
    test_assert(d != NULL);
    uint32_t was = 0;
    for (k = 0; k < 2; k ++) {
        if (k) {
            ecs_set(world, ecs_lookup(world, "PlLeaves"), Rgb, {200, 40, 40});
            for (i = 0; i < 4; i ++) {
                ecs_progress(world, PL_DELTA);
                box_render_sync(world);
            }
        }

        id = ecs_get(world, leaves, MaterialId);
        test_assert(id->value != UINT32_MAX);
        test_bool(box_render_draws_placed(world, &placed), true);
        test_assert(placed.slots > 0);
        const box_render_material_t *records = ecs_vec_first_t(&d->materials.records,
            box_render_material_t);
        uint32_t want = records[id->value].color;
        test_assert(want != records[0].color);
        test_assert(want != was);
        was = want;
        slots = 0;
        for (i = 0; i < ecs_vec_count(&d->batches); i ++) {
            box_draw_batch_t *b = ecs_vec_get_t(&d->batches, box_draw_batch_t, i);
            if (!b->alive || !b->key.placed) {
                continue;
            }

            for (s = 0; s < ecs_vec_count(&b->entities); s ++) {
                uint32_t m = box_draws_slot_mesh_shading(b, s)->material &
                    BOX_RENDER_MESH_MATERIAL_MASK;
                test_assert(m < (uint32_t)ecs_vec_count(&d->materials.records));
                test_uint(records[m].color, want);
                slots ++;
            }
        }

        test_int(slots, placed.slots);
    }

    pl_expect_no_errors(world);
    ecs_fini(world);
}

void Placement_path_place_grounded(void) {
    ecs_entity_t terrain;
    ecs_world_t *world = pl_world(&terrain);
    char *path = box_app_locate("test/assets/pcg/scatter.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    ecs_set(world, ecs_lookup(world, "place_walker"), Position, {0, 30, 0});
    ecs_entity_t land = ecs_lookup(world, "sc_land");
    ecs_entity_t post = ecs_lookup(world, "ScTree");
    ecs_entity_t wall = ecs_lookup(world, "ScBush");
    ecs_entity_t skirt = ecs_lookup(world, "ScFarBush");
    ecs_entity_t line = ecs_new(world);
    Path3D *p3 = ecs_ensure(world, line, Path3D);
    p3->start[0] = -14;
    p3->start[2] = -10;
    *ecs_vec_append_t(NULL, &p3->segments, PathSegment3D) =
        (PathSegment3D){ .kind = PathLine, .end = {26, 0, -10} };
    ecs_modified(world, line, Path3D);
    ecs_entity_t pp[2], areas[2] = {0};
    PathPlace each = { .path = line, .items = {{post, 2}}, .spacing = 4, .ground = land,
        .ground_mode = PathGroundEach, .sink = 0.1f, .scale_min = 1, .scale_max = 1 };
    PathPlace stepped = { .path = line, .mode = PathPlaceFit, .items = {{wall, 4, 1}},
        .stretch = true, .level = true, .ground = land, .ground_mode = PathGroundStepped,
        .skirt = skirt, .scale_min = 1, .scale_max = 1 };
    int32_t i, k, f, r;
    pp[0] = ecs_new(world);
    ecs_set(world, pp[0], Position, {0, 0, 0});
    ecs_set_ptr(world, pp[0], PathPlace, &each);
    pp[1] = ecs_new(world);
    ecs_set(world, pp[1], Position, {0, 0, 0});
    ecs_set_ptr(world, pp[1], PathPlace, &stepped);
    for (f = 0; f < 8; f ++) {
        ecs_progress(world, PL_DELTA);
        box_render_sync(world);
    }

    for (k = 0; k < 2; k ++) {
        ecs_iter_t it = ecs_children(world, pp[k]);
        while (ecs_children_next(&it)) {
            for (i = 0; i < it.count; i ++) {
                areas[k] = ecs_has(world, it.entities[i], PcgArea) ? it.entities[i] : areas[k];
            }
        }

        test_assert(areas[k] != 0);
        test_assert(ecs_get(world, areas[k], PcgArea)->gpu);
    }

    for (r = 0; r < 2; r ++) {
        double scale = r ? 30 : 20;
        if (r) {
            test_assert(ecs_script_run(world, "change", "using box.texture\n"
                "sc_land {\n"
                "  height { nodes.Multiply: {a: sc_land.step, b_value: {30, 30, 30, 30}} }\n"
                "}\n", NULL) == 0);
            for (f = 0; f < 4; f ++) {
                ecs_progress(world, PL_DELTA);
                box_render_sync(world);
            }
        }

        for (k = 0; k < 2; k ++) {
            pl_settle(world, areas[k]);
        }

        const PathPlaceStatus *se = ecs_get(world, pp[0], PathPlaceStatus);
        const PathPlaceStatus *ss = ecs_get(world, pp[1], PathPlaceStatus);
        test_bool(se->waiting, false);
        test_int(se->items, 11);
        test_bool(ss->waiting, false);
        test_assert(ss->items >= 9);
        test_assert(ss->skirts > 0);
        int32_t n = 0, skirts = 0, high = 0;
        ecs_iter_t it = ecs_children(world, areas[0]);
        while (ecs_children_next(&it)) {
            for (i = 0; i < it.count; i ++) {
                const Position *p = ecs_get(world, it.entities[i], Position);
                const Rotation *rot = ecs_get(world, it.entities[i], Rotation);
                if (!box_pcg_instance_id(world, it.entities[i]) || !p || !rot) {
                    continue;
                }

                double t = p->x <= 0 ? 0 : p->x >= 10 ? 1 : p->x / 10;
                double h = scale * t * t * (3 - 2 * t);
                test_assert(fabs(p->y - (h - 0.1)) < 0.15);
                test_assert(p->x > -1 || fabsf(rot->z) < 1e-3f);
                test_assert(p->x < 1 || p->x > 9 || fabsf(rot->z) > 0.1f);
                n ++;
            }
        }

        test_int(n, 11);
        it = ecs_children(world, areas[1]);
        while (ecs_children_next(&it)) {
            for (i = 0; i < it.count; i ++) {
                const Position *p = ecs_get(world, it.entities[i], Position);
                const Rotation *rot = ecs_get(world, it.entities[i], Rotation);
                ecs_entity_t prefab = ecs_get_target(world, it.entities[i], EcsIsA, 0);
                if (!box_pcg_instance_id(world, it.entities[i]) || !p || !rot) {
                    continue;
                }

                skirts += prefab == skirt;
                if (prefab == wall) {
                    test_assert(fabsf(rot->z) < 1e-3f);
                    test_assert(p->y >= -0.2 && p->y <= scale + 0.2);
                    high += p->x > 13 && fabs(p->y - scale) < 0.2;
                }
            }
        }

        test_assert(skirts > 0);
        test_assert(high > 0);
    }

    pl_expect_no_errors(world);
    ecs_fini(world);
}

void Placement_area_materials(void) {
    ecs_entity_t terrain;
    ecs_world_t *world = pl_world(&terrain);
    char *path = box_app_locate("test/assets/pcg/scatter.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    test_assert(ecs_script_run(world, "materials", "using box.world\n"
        "sc_sand { pcg.Scatter: {density: 25, seed: 4, emit: ScBush} }\n"
        "ScForest { pcg.Rule\n"
        "  trees { pcg.Scatter: {density: 25, seed: 3, emit: ScTree} } }\n"
        "ScSandy { pcg.Rule\n"
        "  trees { pcg.Scatter: {density: 25, seed: 3, emit: ScTree}\n"
        "    pcg.When: {materials: [sc_sand], material_min: 0.5} } }\n", NULL) == 0);
    ecs_set(world, ecs_lookup(world, "place_walker"), Position, {0, 30, 0});
    ecs_entity_t land = ecs_lookup(world, "sc_land");
    ecs_entity_t tree = ecs_lookup(world, "ScTree"), bush = ecs_lookup(world, "ScBush");
    ecs_entity_t areas[3];
    ecs_vec_t v[3];
    int32_t i, k;
    for (k = 0; k < 3; k ++) {
        areas[k] = ecs_new(world);
        ecs_set(world, areas[k], Position, {0, 0, 0});
        ecs_set(world, areas[k], Rectangle, {{60, 60}});
        ecs_set(world, areas[k], PcgArea, {.seed = 1, .ground = land,
            .rule = k == 0 ? ecs_lookup(world, "ScForest") :
                k == 1 ? ecs_lookup(world, "ScSandy") : 0,
            .materials = k == 2});
    }

    for (k = 0; k < 3; k ++) {
        pl_settle(world, areas[k]);
        pl_collect(world, areas[k], &v[k]);
    }

    int32_t na = ecs_vec_count(&v[0]), ns = ecs_vec_count(&v[1]), nb = ecs_vec_count(&v[2]);
    test_assert(na > 400);
    test_assert(ns > 20 && ns < na / 3);
    test_assert(nb > 20 && nb < na / 3);
    const pl_instance_t *a = ecs_vec_first_t(&v[0], pl_instance_t);
    const pl_instance_t *s = ecs_vec_first_t(&v[1], pl_instance_t);
    const pl_instance_t *b = ecs_vec_first_t(&v[2], pl_instance_t);
    for (i = 0, k = 0; i < ns; i ++) {
        test_assert(s[i].prefab == tree);
        test_assert(s[i].p[0] < -17);
        while (k < na && a[k].id < s[i].id) {
            k ++;
        }

        test_assert(k < na && a[k].id == s[i].id);
        test_assert(fabs(a[k].p[0] - s[i].p[0]) < 1e-3 && fabs(a[k].p[2] - s[i].p[2]) < 1e-3);
    }

    for (i = 0; i < nb; i ++) {
        test_assert(b[i].prefab == bush);
        test_assert(b[i].p[0] < -17);
    }

    for (k = 0; k < 3; k ++) {
        ecs_vec_fini_t(NULL, &v[k], pl_instance_t);
    }

    pl_expect_no_errors(world);
    ecs_fini(world);
}

void Placement_relation_ground_changes(void) {
    ecs_entity_t terrain;
    ecs_world_t *world = pl_world(&terrain);
    char *path = box_app_locate("test/assets/pcg/scatter.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    test_assert(ecs_script_run(world, "grove", "using box.world\n"
        "ScGrove { pcg.Rule\n"
        "  oaks { pcg.Scatter: {density: 30, seed: 5, emit: PlOak}\n"
        "    pcg.When: {relations: [{kind: PlTree, min: 3}]} } }\n", NULL) == 0);
    ecs_set(world, ecs_lookup(world, "place_walker"), Position, {0, 30, 0});
    ecs_entity_t land = ecs_lookup(world, "sc_land");
    ecs_entity_t area = ecs_new(world);
    ecs_set(world, area, Position, {0, 0, 0});
    ecs_set(world, area, Rectangle, {{50, 50}});
    ecs_set(world, area, PcgArea, {.rule = ecs_lookup(world, "ScGrove"), .seed = 6,
        .ground = land});
    int32_t r, i, f;
    for (r = 0; r < 2; r ++) {
        double scale = r ? 30 : 20;
        ecs_vec_t v;
        if (r) {
            test_assert(ecs_script_run(world, "change", "using box.texture\n"
                "sc_land {\n"
                "  height { nodes.Multiply: {a: sc_land.step, b_value: {30, 30, 30, 30}} }\n"
                "}\n", NULL) == 0);
            for (f = 0; f < 4; f ++) {
                ecs_progress(world, PL_DELTA);
                box_render_sync(world);
            }
        }

        pl_settle(world, area);
        pl_collect(world, area, &v);
        const pl_instance_t *o = ecs_vec_first_t(&v, pl_instance_t);
        int32_t checked = 0;
        test_assert(ecs_vec_count(&v) > 20);
        test_assert(pl_nearest(world, &v, "PlOak", "PlOak") >= 3.0 - 1e-3);
        for (i = 0; i < ecs_vec_count(&v); i ++) {
            double t = o[i].p[0] <= 0 ? 0 : o[i].p[0] >= 10 ? 1 : o[i].p[0] / 10;
            bool flat = o[i].p[0] < -1 || o[i].p[0] > 11;
            test_assert(!flat || fabs(o[i].p[1] - scale * t * t * (3 - 2 * t)) < 0.1);
            test_assert(fabs(o[i].p[1] - scale * t * t * (3 - 2 * t)) < 0.5);
            checked += o[i].p[0] > 11;
        }

        test_assert(checked > 10);
        ecs_vec_fini_t(NULL, &v, pl_instance_t);
    }

    pl_expect_no_errors(world);
    ecs_fini(world);
}

void Placement_scatter_grid(void) {
    ecs_entity_t terrain;
    ecs_world_t *world = pl_world(&terrain);
    char *path = box_app_locate("test/assets/pcg/scatter.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    test_assert(ecs_script_run(world, "grid", "using box.world\n"
        "sc_grid { ChunkGrid: {template: ScCell, cell_size: {16, 0, 16}, levels: [24, 48], "
        "hysteresis: 4, extent: [3, 0, 3]} }\n", NULL) == 0);
    ecs_set(world, ecs_lookup(world, "place_walker"), Position, {0, 30, 0});
    ecs_entity_t grid = ecs_lookup(world, "sc_grid");
    ecs_entity_t tree = ecs_lookup(world, "ScTree"), bush = ecs_lookup(world, "ScBush");
    ecs_entity_t far_bush = ecs_lookup(world, "ScFarBush");
    ecs_entity_t area = 0;
    int32_t i, k, f, areas = 0, cells = 0;
    for (f = 0; f < 30; f ++) {
        ecs_progress(world, PL_DELTA);
        box_render_sync(world);
    }

    ecs_iter_t it = ecs_children(world, grid);
    while (ecs_children_next(&it)) {
        for (i = 0; i < it.count; i ++) {
            if (ecs_has(world, it.entities[i], PcgArea)) {
                area = it.entities[i];
                areas ++;
            }

            cells += ecs_has(world, it.entities[i], ChunkGridCell);
        }
    }

    test_int(areas, 1);
    test_int(cells, 0);
    test_assert(ecs_get(world, area, PcgArea)->gpu);
    pl_settle(world, area);
    ecs_vec_t v;
    pl_collect(world, area, &v);
    const pl_instance_t *o = ecs_vec_first_t(&v, pl_instance_t);
    int32_t trees = 0, bushes = 0;
    ecs_entity_t band = 0;
    for (i = 0; i < ecs_vec_count(&v); i ++) {
        test_assert(o[i].p[0] >= -48.01 && o[i].p[0] <= 48.01);
        test_assert(o[i].p[2] >= -48.01 && o[i].p[2] <= 48.01);
        if (o[i].prefab == tree) {
            trees ++;
            continue;
        }

        test_assert(band == 0 || band == o[i].prefab);
        band = o[i].prefab;
        bushes ++;
        for (k = 0; k < ecs_vec_count(&v); k ++) {
            double dx = o[i].p[0] - o[k].p[0], dz = o[i].p[2] - o[k].p[2];
            test_assert(o[k].prefab != tree || sqrt(dx * dx + dz * dz) >= 3.0 - 1e-3);
        }
    }

    test_assert(trees > 20);
    test_assert(bushes > 100);
    test_assert(ecs_has_id(world, band, EcsPrefab));
    int32_t parts = 0;
    it = ecs_children(world, band);
    while (ecs_children_next(&it)) {
        for (i = 0; i < it.count; i ++) {
            const DrawRange *dr = ecs_get(world, it.entities[i], DrawRange);
            test_assert(dr != NULL);
            if (ecs_has_pair(world, it.entities[i], EcsIsA, bush)) {
                test_flt(dr->near_, 0);
                test_flt(dr->far_, 24);
            } else {
                test_assert(ecs_has_pair(world, it.entities[i], EcsIsA, far_bush));
                test_flt(dr->near_, 24);
                test_flt(dr->far_, 0);
            }

            test_flt(dr->fade, 4);
            parts ++;
        }
    }

    test_int(parts, 2);
    ecs_vec_fini_t(NULL, &v, pl_instance_t);
    pl_expect_no_errors(world);
    ecs_fini(world);
}

void Placement_scatter_range(void) {
    ecs_entity_t terrain;
    ecs_world_t *world = pl_world(&terrain);
    test_assert(ecs_script_run(world, "ranged", "using box.world\n"
        "PlNear { pcg.Rule\n"
        "  trees { pcg.Scatter: {density: 0.5, spacing: 6, seed: 41, emit: PlFlower} } }\n"
        "PlFar { pcg.Rule\n"
        "  trees { pcg.Scatter: {density: 0.5, spacing: 6, seed: 41, emit: PlFlower, "
        "range: 200} } }\n", NULL) == 0);
    ecs_entity_t near_area = pl_area(world, terrain, "PlNear", 700);
    ecs_entity_t far_area = pl_area(world, terrain, "PlFar", 700);
    ecs_vec_t v[2];
    int32_t i, k, beyond[2] = {0, 0};
    double reach[2] = {0, 0};
    pl_settle(world, near_area);
    pl_settle(world, far_area);
    pl_collect(world, near_area, &v[0]);
    pl_collect(world, far_area, &v[1]);
    for (k = 0; k < 2; k ++) {
        const pl_instance_t *o = ecs_vec_first_t(&v[k], pl_instance_t);
        test_assert(ecs_vec_count(&v[k]) > 10);
        for (i = 0; i < ecs_vec_count(&v[k]); i ++) {
            double dx = o[i].p[0] - 32, dz = o[i].p[2] - 32;
            double d = sqrt(dx * dx + dz * dz);
            beyond[k] += d > 160;
            reach[k] = d > reach[k] ? d : reach[k];
        }
    }

    test_int(beyond[0], 0);
    test_assert(beyond[1] > 10);
    test_assert(reach[1] >= 200);
    test_assert(reach[1] < 450);
    ecs_vec_fini_t(NULL, &v[0], pl_instance_t);
    ecs_vec_fini_t(NULL, &v[1], pl_instance_t);
    pl_expect_no_errors(world);
    ecs_fini(world);
}

void Placement_plane_area(void) {
    ecs_entity_t terrain;
    ecs_world_t *world = pl_world(&terrain);
    ecs_entity_t area = ecs_new(world);
    ecs_set(world, area, Position, {0, 5, 0});
    ecs_set(world, area, Rectangle, {{60, 60}});
    ecs_set(world, area, PcgArea, {.rule = ecs_lookup(world, "PlLayered"), .seed = 3,
        .gpu = true});
    ecs_vec_t v;
    int32_t i;
    pl_settle(world, area);
    pl_collect(world, area, &v);
    const pl_instance_t *o = ecs_vec_first_t(&v, pl_instance_t);
    test_assert(pl_count(world, &v, "PlOak") > 10);
    test_assert(pl_count(world, &v, "PlBush") > 10);
    test_assert(pl_nearest(world, &v, "PlBush", "PlOak") >= 2.0 - 1e-3);
    test_int(ecs_vec_count(&v), ecs_get(world, area, PcgStatus)->instances);
    for (i = 0; i < ecs_vec_count(&v); i ++) {
        test_assert(fabs(o[i].p[0]) <= 30.01 && fabs(o[i].p[2]) <= 30.01);
        test_assert(fabs(o[i].p[1]) < 1e-3);
    }

    ecs_vec_fini_t(NULL, &v, pl_instance_t);
    pl_expect_no_errors(world);
    ecs_fini(world);
}

void Placement_cross_area_relations(void) {
    ecs_entity_t terrain;
    ecs_world_t *world = pl_world(&terrain);
    test_assert(ecs_script_run(world, "cross", "using box.world\n"
        "PlAwayBushes { pcg.Rule\n  bushes {\n"
        "    pcg.Scatter: {density: 6, spacing: 2, mode: ScatterPoisson, seed: 12, emit: PlBush}\n"
        "    pcg.When: {relations: [{kind: PlTree, min: 2}]}\n  }\n}\n", NULL) == 0);
    ecs_entity_t trees = pl_area(world, terrain, "PlTrees", 60);
    ecs_entity_t bushes = pl_area(world, terrain, "PlAwayBushes", 60);
    ecs_vec_t a, b, all;
    int32_t i, n = 0, still = 0;
    for (i = 0; i < PL_FRAMES && still < 8; i ++) {
        ecs_progress(world, PL_DELTA);
        box_render_sync(world);
        const PcgStatus *s[2] = { ecs_get(world, trees, PcgStatus),
            ecs_get(world, bushes, PcgStatus) };
        bool done = true;
        for (int32_t k = 0; k < 2; k ++) {
            done = done && s[k] && s[k]->chunks && s[k]->evaluations && !s[k]->pending &&
                !s[k]->waiting && !s[k]->created && !s[k]->deleted;
        }

        still = done ? still + 1 : 0;
    }

    pl_collect(world, trees, &a);
    pl_collect(world, bushes, &b);
    ecs_vec_init_t(NULL, &all, pl_instance_t, 0);
    for (i = 0; i < ecs_vec_count(&a); i ++) {
        *ecs_vec_append_t(NULL, &all, pl_instance_t) = ecs_vec_first_t(&a, pl_instance_t)[i];
    }

    for (i = 0; i < ecs_vec_count(&b); i ++) {
        *ecs_vec_append_t(NULL, &all, pl_instance_t) = ecs_vec_first_t(&b, pl_instance_t)[i];
        n ++;
    }

    test_assert(ecs_vec_count(&a) > 10);
    test_assert(n > 10);
    test_assert(pl_nearest(world, &all, "PlBush", "PlOak") >= 2.0 - 1e-3);
    test_assert(pl_nearest(world, &all, "PlBush", "PlPine") >= 2.0 - 1e-3);
    ecs_vec_fini_t(NULL, &a, pl_instance_t);
    ecs_vec_fini_t(NULL, &b, pl_instance_t);
    ecs_vec_fini_t(NULL, &all, pl_instance_t);
    pl_expect_no_errors(world);
    ecs_fini(world);
}

void Placement_along_relations(void) {
    ecs_entity_t terrain;
    ecs_world_t *world = pl_world(&terrain);
    test_assert(ecs_script_run(world, "along", "using box.world\n"
        "PlAwayEdge { pcg.Rule\n  edge {\n"
        "    pcg.Along: {spacing: 2, items: [{PlFlower, 0, 1}]}\n"
        "    pcg.When: {relations: [{kind: PlMarker, min: 6}]}\n  }\n}\n"
        "PlAwayLot { pcg.Rule\n"
        "  site { pcg.Inset: {front: 1, back: 1, sides: 1, emit: PlAwayEdge} }\n}\n",
        NULL) == 0);
    ecs_entity_t marker = ecs_new_w_id(world, ecs_lookup(world, "PlMarker"));
    ecs_set(world, marker, Position, {-15, 0, -15});
    ecs_entity_t area = pl_area(world, terrain, "PlAwayLot", 32);
    ecs_vec_t v;
    int32_t i, near = 0;
    pl_settle(world, area);
    pl_collect(world, area, &v);
    const pl_instance_t *o = ecs_vec_first_t(&v, pl_instance_t);
    test_assert(ecs_vec_count(&v) > 20);
    test_int(ecs_vec_count(&v), ecs_get(world, area, PcgStatus)->instances);
    for (i = 0; i < ecs_vec_count(&v); i ++) {
        double dx = o[i].p[0] + 15, dz = o[i].p[2] + 15;
        test_assert(sqrt(dx * dx + dz * dz) >= 6.0 - 1e-3);
        test_assert(fabs(fabs(o[i].p[0]) - 15) < 1e-3 || fabs(fabs(o[i].p[2]) - 15) < 1e-3);
        near += sqrt(dx * dx + dz * dz) < 12.0;
    }

    test_assert(near > 0);
    ecs_vec_fini_t(NULL, &v, pl_instance_t);
    pl_expect_no_errors(world);
    ecs_fini(world);
}

void Placement_scatter_avoid(void) {
    ecs_entity_t terrain;
    ecs_world_t *world = pl_world(&terrain);
    char *path = box_app_locate("test/assets/pcg/scatter.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    ecs_set(world, ecs_lookup(world, "place_walker"), Position, {0, 30, 0});
    ecs_entity_t land = ecs_lookup(world, "sc_land");
    ecs_entity_t tree = ecs_lookup(world, "ScTree"), bush = ecs_lookup(world, "ScBush");
    ecs_entity_t sc[2];
    int32_t i, k, f, n[2] = {0};
    for (k = 0; k < 2; k ++) {
        sc[k] = ecs_new(world);
        ecs_set(world, sc[k], Position, {-30, 0, -30});
        ecs_set(world, sc[k], Scatter, {.items = {{k ? bush : tree, 1}},
            .density = k ? 6.0f : 1.0f, .spacing = k ? 1.0f : 4.0f, .mode = ScatterPoisson,
            .seed = 3 + k, .extent = {60, 60}, .ground = land, .mask_channel = -1,
            .material_min = 0.5f, .slope_max = 90, .scale_min = 1, .scale_max = 1,
            .avoid = { k ? sc[0] : 0 }, .avoid_radius = k ? 3.0f : 0.0f});
    }

    for (f = 0; f < PL_FRAMES; f ++) {
        ecs_progress(world, PL_DELTA);
        box_render_sync(world);
    }

    ecs_vec_t all;
    ecs_vec_init_t(NULL, &all, pl_instance_t, 0);
    for (k = 0; k < 2; k ++) {
        ecs_iter_t it = ecs_children(world, sc[k]);
        while (ecs_children_next(&it)) {
            for (i = 0; i < it.count; i ++) {
                if (!ecs_has(world, it.entities[i], PcgArea)) {
                    continue;
                }

                ecs_vec_t v;
                pl_collect(world, it.entities[i], &v);
                n[k] += ecs_vec_count(&v);
                for (int32_t j = 0; j < ecs_vec_count(&v); j ++) {
                    *ecs_vec_append_t(NULL, &all, pl_instance_t) =
                        ecs_vec_first_t(&v, pl_instance_t)[j];
                }

                ecs_vec_fini_t(NULL, &v, pl_instance_t);
            }
        }

        test_int(ecs_get(world, sc[k], ScatterStatus)->instances, n[k]);
    }

    test_assert(n[0] > 20);
    test_assert(n[1] > 100);
    test_assert(pl_nearest(world, &all, "ScBush", "ScTree") >= 3.0 - 1e-3);
    ecs_vec_fini_t(NULL, &all, pl_instance_t);
    pl_expect_no_errors(world);
    ecs_fini(world);
}

void Placement_idle_checks_nothing(void) {
    ecs_entity_t terrain;
    ecs_world_t *world = pl_world(&terrain);
    char *path = box_app_locate("test/assets/pcg/looks.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    ecs_entity_t area = pl_area(world, terrain, "PlRocks", 160);
    int32_t checks, looks, c, l, i;
    pl_settle(world, area);
    for (i = 0; i < 4; i ++) {
        ecs_progress(world, PL_DELTA);
        box_render_sync(world);
    }

    test_bool(box_pcg_place_counters(world, area, &checks, &looks), true);
    test_assert(checks > 0);
    test_assert(looks > 0);
    for (i = 0; i < 8; i ++) {
        ecs_progress(world, PL_DELTA);
        box_render_sync(world);
    }

    test_bool(box_pcg_place_counters(world, area, &c, &l), true);
    test_int(c, checks);
    test_int(l, looks);
    pl_expect_no_errors(world);
    ecs_fini(world);
}

void Placement_inputs_check_again(void) {
    ecs_entity_t terrain;
    ecs_world_t *world = pl_world(&terrain);
    char *path = box_app_locate("test/assets/pcg/looks.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    ecs_entity_t rock = ecs_lookup(world, "PlRock");
    ecs_entity_t body = ecs_lookup(world, "PlRock.body");
    ecs_entity_t walker = ecs_lookup(world, "place_walker");
    test_assert(rock != 0 && body != 0 && walker != 0);
    ecs_entity_t area = pl_area(world, terrain, "PlRocks", 160);
    int32_t checks, looks, c, l, i;
    pl_settle(world, area);
    box_pcg_place_counters(world, area, &checks, &looks);

    ecs_set(world, body, Rgb, {200, 10, 10});
    ecs_progress(world, PL_DELTA);
    box_render_sync(world);
    box_pcg_place_counters(world, area, &c, &l);
    test_assert(l > looks);
    test_int(c, checks);
    looks = l;

    ecs_entity_t pebble = ecs_entity(world, { .parent = body });
    ecs_set(world, pebble, Box, {0.2f, 0.2f, 0.2f});
    ecs_progress(world, PL_DELTA);
    box_render_sync(world);
    box_pcg_place_counters(world, area, &c, &l);
    test_assert(l > looks);
    for (i = 0; i < 4; i ++) {
        ecs_progress(world, PL_DELTA);
        box_render_sync(world);
    }

    box_pcg_place_counters(world, area, &checks, &looks);
    ecs_set(world, walker, Position, {-40, 30, -40});
    for (i = 0; i < 2; i ++) {
        ecs_progress(world, PL_DELTA);
        box_render_sync(world);
    }

    box_pcg_place_counters(world, area, &c, &l);
    test_assert(c > checks);
    pl_settle(world, area);
    for (i = 0; i < 4; i ++) {
        ecs_progress(world, PL_DELTA);
        box_render_sync(world);
    }

    box_pcg_place_counters(world, area, &checks, &looks);
    int32_t evaluations = ecs_get(world, area, PcgStatus)->evaluations;
    ecs_set(world, area, PcgArea, {.rule = ecs_lookup(world, "PlRocks"), .seed = 4,
        .ground = terrain, .gpu = true, .entity_radius = 1e6});
    pl_settle(world, area);
    box_pcg_place_counters(world, area, &c, &l);
    test_assert(c > checks);
    test_assert(ecs_get(world, area, PcgStatus)->evaluations > evaluations);
    pl_expect_no_errors(world);
    ecs_fini(world);
}

void Placement_chunk_records(void) {
    ecs_entity_t terrain;
    ecs_world_t *world = pl_world(&terrain);
    char *path = box_app_locate("test/assets/pcg/looks.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    test_int(ecs_script_run(world, "records",
        "using box.world\nusing box.geometry\nusing box.transform\n"
        "template PlBand : pcg.Span {}\n"
        "pcg.Rule PlRow { pcg.Along: {mode: AlongDivide, spacing: 2,"
        " items: [{PlRock, 0, 1}]} }\n"
        "PlBand row(width: 1) {\n"
        " Path3D: {start: {-10, 0, 0}, segments: [{kind: Line, end: {10, 0, 0}}]}\n"
        " pcg.Area: {rule: PlRow, ground: place_hills, chunk: 8}\n}\n", NULL), 0);
    ecs_entity_t area = ecs_lookup(world, "row");
    pl_settle(world, area);
    box_render_placed_stats_t placed;
    test_int(ecs_get(world, area, PcgStatus)->instances, 11);
    test_assert(box_render_draws_placed(world, &placed));
    test_int(placed.slots, 11);
    ecs_entity_t hit = 0;
    uint64_t ids[2];
    int32_t i;
    for (i = 0; i < 2; i ++) {
        double origin[3] = {-2 + 4 * i, 100, 0};
        float dir[3] = {0, -1, 0};
        test_assert(box_pcg_pick_instance(world, origin, dir, 200, &hit, &ids[i], NULL));
        test_uint(hit, area);
    }

    test_assert(ids[0] != ids[1]);
    ecs_entity_t child = box_pcg_promote(world, area, ids[0]);
    test_assert(child != 0);
    test_uint(box_pcg_promote(world, area, ids[0]), child);
    test_uint(box_pcg_instance_id(world, child), ids[0]);
    char *code = flecs_asprintf("row { p%016llx { box.material.Rgb: {1, 2, 3} } }\n",
        (unsigned long long)ids[1]);
    ecs_entity_t script = ecs_script(world, {
        .entity = ecs_entity(world, { .name = "custom" }), .code = code });
    test_assert(script != 0);
    ecs_os_free(code);
    pl_settle(world, area);
    ecs_entity_t declared = box_pcg_instance(world, area, ids[1]);
    test_assert(declared != 0);
    test_assert(ecs_has_id(world, declared, PcgPlaced));
    test_assert(box_render_draws_placed(world, &placed));
    test_int(placed.slots, 9);
    ecs_set(world, area, Position, {128, 1, -4});
    pl_settle(world, area);
    test_int(ecs_get(world, area, PcgStatus)->instances, 11);
    test_assert(box_render_draws_placed(world, &placed));
    test_int(placed.slots, 9);
    test_uint(box_pcg_instance(world, area, ids[1]), declared);
    test_assert(box_pcg_instance(world, area, ids[0]) != 0);
    test_assert(box_pcg_pick_instance(world, (double[3]){128, 100, -4},
        (float[3]){0, -1, 0}, 200, &hit, &ids[0], NULL));
    ecs_delete(world, area);
    ecs_progress(world, PL_DELTA);
    box_render_sync(world);
    test_assert(box_render_draws_placed(world, &placed));
    test_int(placed.slots, 0);
    pl_expect_no_errors(world);
    ecs_fini(world);
}

void Placement_chunk_prefab_modes(void) {
    ecs_entity_t terrain;
    ecs_world_t *world = pl_world(&terrain);
    char *path = box_app_locate("test/assets/pcg/looks.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    ecs_entity_t area = pl_area(world, terrain, "PlRocks", 96);
    PcgArea *cfg = ecs_get_mut(world, area, PcgArea);
    cfg->exclusive = true;
    cfg->cap = 7;
    ecs_modified(world, area, PcgArea);
    pl_settle(world, area);
    box_render_placed_stats_t placed;
    test_int(ecs_get(world, area, PcgStatus)->instances, 7);
    test_assert(box_render_draws_placed(world, &placed));
    test_int(placed.slots, 7);
    ecs_entity_t rock = ecs_lookup(world, "PlRock");
    ecs_set(world, rock, PcgInstancing, {InstanceEntity});
    pl_settle(world, area);
    ecs_vec_t v;
    pl_collect(world, area, &v);
    test_int(ecs_vec_count(&v), 7);
    ecs_vec_fini_t(NULL, &v, pl_instance_t);
    test_assert(box_render_draws_placed(world, &placed));
    test_int(placed.slots, 0);
    ecs_remove(world, rock, PcgInstancing);
    pl_settle(world, area);
    test_assert(box_render_draws_placed(world, &placed));
    test_int(placed.slots, 7);
    cfg = ecs_get_mut(world, area, PcgArea);
    cfg->rule = ecs_lookup(world, "PlLamps");
    ecs_modified(world, area, PcgArea);
    pl_settle(world, area);
    pl_collect(world, area, &v);
    test_int(ecs_vec_count(&v), 7);
    ecs_vec_fini_t(NULL, &v, pl_instance_t);
    test_assert(box_render_draws_placed(world, &placed));
    test_int(placed.slots, 0);
    pl_expect_no_errors(world);
    ecs_fini(world);
}

void Placement_chunk_ground_changes(void) {
    ecs_entity_t terrain;
    ecs_world_t *world = pl_world(&terrain);
    ecs_entity_t height = ecs_new(world);
    ecs_get_mut(world, terrain, Terrain)->height = height;
    ecs_modified(world, terrain, Terrain);
    ecs_set(world, ecs_lookup(world, "place_walker"), Position, {0, 30, 0});
    ecs_entity_t area = pl_area(world, terrain, "PlTrees", 20);
    ecs_get_mut(world, area, PcgArea)->exclusive = true;
    ecs_modified(world, area, PcgArea);

    for (int pass = 0; pass < 2; pass ++) {
        float expected = pass ? 7.0f : 3.0f;
        ecs_set(world, height, TexConstant, {.value = {expected, 0, 0, 1}});
        float y = 0;
        for (int i = 0; i < PL_FRAMES; i ++) {
            ecs_progress(world, PL_DELTA);
            box_render_sync(world);
            if (box_terrain_height(world, terrain, 0, 0, &y) && y == expected) {
                break;
            }
        }

        test_flt(y, expected);
        pl_settle(world, area);
        ecs_vec_t trees;
        pl_collect(world, area, &trees);
        test_assert(ecs_vec_count(&trees) > 0);
        for (int i = 0; i < ecs_vec_count(&trees); i ++) {
            test_flt(ecs_vec_get_t(&trees, pl_instance_t, i)->p[1], expected);
        }

        ecs_vec_fini_t(NULL, &trees, pl_instance_t);
    }

    pl_expect_no_errors(world);
    ecs_fini(world);
}

void Placement_chunk_moves(void) {
    ecs_entity_t terrain;
    ecs_world_t *world = pl_world(&terrain);
    char *path = box_app_locate("test/assets/pcg/looks.flecs");
    test_assert(path != NULL);
    test_assert(ecs_script_run_file(world, path) == 0);
    ecs_os_free(path);
    test_int(ecs_script_run(world, "moves",
        "using box.world\nusing box.geometry\nusing box.transform\n"
        "template PlBand : pcg.Span {}\n"
        "pcg.Rule PlRow { pcg.Along: {mode: AlongDivide, spacing: 2,"
        " items: [{PlRock, 0, 1}]} }\n"
        "PlBand row(width: 1) {\n"
        " Path3D: {start: {2, 0, 4}, segments: [{kind: Line, end: {22, 0, 4}}]}\n"
        " pcg.Area: {rule: PlRow, ground: place_hills}\n}\n", NULL), 0);
    ecs_entity_t area = ecs_lookup(world, "row");
    box_render_draws_t *d = box_draws_state(world);
    int32_t slots[11], i, step;
    float x[11];
    for (step = 0; step < 4; step ++) {
        if (step) {
            ecs_set(world, area, Position, {step, 0, 0});
        }

        pl_settle(world, area);
        test_int(ecs_map_count(&d->placed_tiles), 1);
        ecs_map_iter_t it = ecs_map_iter(&d->placed_tiles);
        test_assert(ecs_map_next(&it));
        const box_draw_placed_tile_t *t = ecs_map_ptr(&it);
        test_int(ecs_vec_count(&t->handles), 11);
        const int32_t *handles = ecs_vec_first(&t->handles);
        for (i = 0; i < 11; i ++) {
            const DrawSlot *s = ecs_vec_get_t(&d->placed_slots, DrawSlot, handles[i]);
            box_draw_batch_t *b = box_draws_batch(d, s->batch);
            const box_render_transform_t *pose = box_draws_slot_transform(b, s->slot);
            if (!step) {
                slots[i] = handles[i];
                x[i] = pose->rows[0][3];
            } else {
                test_int(handles[i], slots[i]);
                test_assert(fabsf(pose->rows[0][3] - x[i] - step) < 0.001f);
            }
        }
    }

    pl_expect_no_errors(world);
    ecs_fini(world);
}

void Placement_visual_texture_fit(void) {
    ecs_entity_t terrain;
    ecs_world_t *world = pl_world(&terrain);
    test_int(ecs_script_run(world, NULL,
        "using box.world\n"
        "prefab FittedPost { body { box.transform.Position: {0, 1, 0}\n"
        "  box.geometry.Cylinder: {radius: 0.5, length: 2, smooth: true}\n"
        "  box.material.texture.Mapping: {mode: MappingFit, size: 0.5} } }\n"
        "FitRule { pcg.Rule\n"
        "  post { pcg.Place: {items: [{FittedPost, 1}], placement: {scale: {1, 2}}} } }\n"
        "FitRows { pcg.Rule\n"
        "  posts { pcg.Scatter: {density: 4, spacing: 3, seed: 61, emit: FitRule} } }",
        NULL), 0);
    ecs_entity_t body = ecs_lookup(world, "FittedPost.body");
    ecs_entity_t area = pl_area(world, terrain, "FitRows", 96);
    pl_settle(world, area);
    box_render_draws_t *d = box_draws_state(world);
    for (int phase = 0; phase < 2; phase ++) {
        float size = phase ? 0.25f : 0.5f;
        ecs_set(world, body, TextureMapping, {.mode = MappingFit, .size = size});
        for (int i = 0; i < 4; i ++) {
            ecs_progress(world, PL_DELTA);
            box_render_sync(world);
        }
        const box_render_material_t *records = ecs_vec_first(&d->materials.records);
        int32_t count = 0;
        float min = 1e6f, max = 0;
        for (int i = 0; i < ecs_vec_count(&d->batches); i ++) {
            box_draw_batch_t *b = ecs_vec_get_t(&d->batches, box_draw_batch_t, i);
            if (!b->alive || !b->key.placed) {
                continue;
            }
            for (int j = 0; j < ecs_vec_count(&b->entities); j ++) {
                uint32_t id = box_draws_slot_mesh_shading(b, j)->material &
                    BOX_RENDER_MESH_MATERIAL_MASK;
                const box_render_transform_t *tr = box_draws_slot_transform(b, j);
                float length = glm_vec3_norm((vec3){
                    tr->rows[0][1], tr->rows[1][1], tr->rows[2][1] });
                float scale = length / ecs_get(world, body, ShapeMesh)->scale[1];
                float repeat = roundf(scale * 2.0f / size);
                test_uint(records[id].mapping & 255, BOX_RENDER_MAPPING_FIT_UV);
                test_flt(records[id].uv[1], repeat);
                min = fminf(min, repeat);
                max = fmaxf(max, repeat);
                count ++;
            }
        }
        test_assert(count > 10);
        test_int(count, ecs_get(world, area, PcgStatus)->instances);
        test_assert(max > min);
    }
    pl_expect_no_errors(world);
    ecs_fini(world);
}

void Placement_model_variants(void) {
    ecs_entity_t terrain;
    ecs_world_t *world = pl_world(&terrain);
    test_int(ecs_script_run(world, "variants",
        "using box.world\nusing box.geometry\nusing box.transform\n"
        "prefab Short { body { Position: {0, 1, 0}; Box: {1, 2, 1} } }\n"
        "prefab Tall { body { Position: {0, 2, 0}; Box: {1, 4, 1} } }\n"
        "Pillar { pcg.Variants: {models: [Short, Tall]} }\n"
        "pcg.Rule Pillars { pcg.Scatter: {density: 20, spacing: 1, emit: Pillar} }",
        NULL), 0);
    ecs_entity_t set = ecs_lookup(world, "Pillar");
    ecs_entity_t area = pl_area(world, 0, "Pillars", 16);
    pl_settle(world, area);
    box_render_placed_stats_t placed;
    int32_t count = ecs_get(world, area, PcgStatus)->instances;
    test_assert(count > 10);
    test_assert(box_render_draws_placed(world, &placed));
    test_int(placed.slots, count);
    test_int(ecs_count_id(world, set), 0);
    ecs_entity_t hit = 0;
    uint64_t id = 0;
    for (int x = -8; x < 8 && !hit; x ++) {
        for (int z = -8; z < 8 && !hit; z ++) {
            double origin[3] = {x, 100, z};
            float dir[3] = {0, -1, 0};
            box_pcg_pick_instance(world, origin, dir, 200, &hit, &id, NULL);
        }
    }
    test_uint(hit, area);
    ecs_entity_t child = box_pcg_promote(world, area, id);
    test_assert(child != 0);
    test_assert(ecs_has_id(world, child, set));
    ecs_entity_t model = ecs_lookup(world, id & 1 ? "Tall" : "Short");
    test_assert(ecs_has_pair(world, child, EcsIsA, model));
    pl_settle(world, area);
    test_uint(box_pcg_instance(world, area, id), child);
    test_assert(box_render_draws_placed(world, &placed));
    test_int(placed.slots, count - 1);
    pl_expect_no_errors(world);
    ecs_fini(world);
}

void Placement_placed_sources(void) {
    ecs_entity_t terrain;
    ecs_world_t *world = pl_world(&terrain);
    char *path = box_app_locate("test/assets/pcg/looks.flecs");
    test_assert(path != NULL);
    test_int(ecs_script_run_file(world, path), 0);
    ecs_os_free(path);
    ecs_entity_t parent = ecs_new(world);
    ecs_entity_t area = pl_area(world, terrain, "PlRocks", 160);
    ecs_add_pair(world, area, EcsChildOf, parent);
    pl_settle(world, area);

    box_render_placed_stats_t placed;
    test_assert(box_render_draws_placed(world, &placed));
    test_assert(placed.slots > 0);
    test_int(placed.tinted, 0);
    int32_t slots = placed.slots;
    box_render_draws_t *d = box_draws_state(world);
    uint64_t found = d->placed_found;
    ecs_entity_t other = ecs_new(world);
    ecs_set(world, other, Opacity, {0.5f});
    ecs_set(world, other, Tint, {255, 0, 0, 180});
    ecs_entity_t prefab = ecs_new_w_id(world, EcsPrefab);
    ecs_set(world, prefab, Rgb, {180, 0, 0});
    ecs_delete(world, other);
    ecs_progress(world, PL_DELTA);
    box_render_sync(world);
    test_uint(d->placed_found, found);

    ecs_set(world, parent, Tint, {0, 255, 0, 128});
    ecs_progress(world, PL_DELTA);
    box_render_sync(world);
    test_assert(box_render_draws_placed(world, &placed));
    test_int(placed.slots, slots);
    test_int(placed.tinted, slots);

    ecs_add_pair(world, area, EcsChildOf, ecs_new(world));
    pl_settle(world, area);
    test_assert(box_render_draws_placed(world, &placed));
    test_int(placed.slots, slots);
    test_int(placed.tinted, 0);
    pl_expect_no_errors(world);
    ecs_fini(world);
}

void Placement_placed_share(void) {
    ecs_entity_t terrain;
    ecs_world_t *world = pl_world(&terrain);
    char *path = box_app_locate("test/assets/pcg/looks.flecs");
    test_assert(path != NULL);
    test_int(ecs_script_run_file(world, path), 0);
    ecs_os_free(path);
    ecs_entity_t a = pl_area(world, terrain, "PlRocks", 160);
    ecs_entity_t b = pl_area(world, terrain, "PlRocks", 160);
    pl_settle(world, a);
    pl_settle(world, b);
    box_render_placed_stats_t placed;
    test_assert(box_render_draws_placed(world, &placed));
    test_assert(placed.slots > 0);
    int32_t slots = placed.slots;
    box_render_draws_t *d = box_draws_state(world);
    test_int(ecs_vec_count(&d->placed_parts), 1);
    test_int(placed.tinted, 0);

    ecs_set(world, a, Tint, {0, 0, 255, 180});
    pl_settle(world, a);
    test_int(ecs_vec_count(&d->placed_parts), 2);
    test_assert(box_render_draws_placed(world, &placed));
    test_int(placed.slots, slots);
    test_assert(placed.tinted > 0);
    test_assert(placed.tinted < slots);

    ecs_remove(world, a, Tint);
    pl_settle(world, a);
    test_int(ecs_vec_count(&d->placed_parts), 1);
    test_assert(box_render_draws_placed(world, &placed));
    test_int(placed.slots, slots);
    test_int(placed.tinted, 0);
    pl_expect_no_errors(world);
    ecs_fini(world);
}

void Placement_pick_offset_bounds(void) {
    ecs_entity_t terrain;
    ecs_world_t *world = pl_world(&terrain);
    char *path = box_app_locate("test/assets/pcg/looks.flecs");
    test_assert(path != NULL);
    test_int(ecs_script_run_file(world, path), 0);
    ecs_os_free(path);
    ecs_entity_t area = pl_area(world, terrain, "PlRocks", 160);
    ecs_entity_t body = ecs_lookup(world, "PlRock.body");
    ecs_entity_t hit = 0;
    uint64_t id = 0;
    double origin[3] = {0, 200, 0}, distance = 0;
    float down[3] = {0, -1, 0};
    pl_settle(world, area);
    for (int x = 20; x < 44 && !hit; x ++) {
        for (int z = 20; z < 44 && !hit; z ++) {
            origin[0] = x;
            origin[2] = z;
            box_pcg_pick_instance(world, origin, down, 1000, &hit, &id, &distance);
        }
    }

    test_uint(hit, area);
    uint64_t expected = id;
    origin[1] += 257 - distance;
    test_assert(!box_pcg_pick_instance(world, origin, down, 2, &hit, &id, NULL));
    ecs_set(world, body, Position, {0, 256.4f, 0});
    pl_settle(world, area);
    test_assert(box_pcg_pick_instance(world, origin, down, 2, &hit, &id, &distance));
    test_uint(hit, area);
    test_uint(id, expected);
    test_assert(fabs(distance - 1) < 0.01);
    pl_expect_no_errors(world);
    ecs_fini(world);
}
