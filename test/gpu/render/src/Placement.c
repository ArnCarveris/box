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
#include "render_test.h"
#include "terrain.h"
#include "gpu_probes.h"
#include "place.h"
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
        .ground = terrain, .gpu = true});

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
        "align: 1} } }\n"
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
        .shadows = {.enabled = true, .cascades = 2, .resolution = 512, .max_distance = 100,
            .interval = {1, 1}},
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
        .shadows = {.enabled = true, .cascades = 2, .resolution = 512, .max_distance = 100,
            .interval = {1, 1}}});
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
    ecs_entity_t wall = ecs_new_w_id(world, EcsPrefab);
    ecs_set(world, wall, Box, {6, 2, 0.5f});
    ecs_set(world, wall, PcgInstancing, {InstanceEntity});
    ecs_entity_t joint = ecs_new_w_id(world, EcsPrefab);
    ecs_set(world, joint, Box, {1, 3, 1});
    ecs_set(world, joint, PcgInstancing, {InstanceEntity});
    ecs_entity_t skirt = ecs_new_w_id(world, EcsPrefab);
    ecs_set(world, skirt, Box, {1, 1, 1});
    ecs_set(world, skirt, PcgInstancing, {InstanceEntity});
    PathPlace config = { .mode = PathPlaceFit, .items = {{wall, 6, 1}}, .joint = joint,
        .spacing = 1, .stretch = true, .scale_min = 1, .scale_max = 1, .level = true,
        .ground = terrain, .ground_mode = PathGroundStepped, .sink = 0.2f, .skirt = skirt };
    ecs_entity_t path = ecs_new(world);
    ecs_set(world, path, Path3D, {.start = {-30, 0, -10}});
    Path3D *p3 = ecs_ensure(world, path, Path3D);
    *ecs_vec_append_t(NULL, &p3->segments, PathSegment3D) =
        (PathSegment3D){ .kind = PathLine, .end = {30, 0, -10} };
    *ecs_vec_append_t(NULL, &p3->segments, PathSegment3D) =
        (PathSegment3D){ .kind = PathLine, .end = {30, 0, 25} };
    ecs_modified(world, path, Path3D);
    config.path = path;
    ecs_entity_t cpu = ecs_new(world);
    ecs_set(world, cpu, Position, {0, 0, 0});
    ecs_set_ptr(world, cpu, PathPlace, &config);
    config.gpu = true;
    ecs_entity_t gpu = ecs_new(world);
    ecs_set(world, gpu, Position, {0, 0, 0});
    ecs_set_ptr(world, gpu, PathPlace, &config);
    ecs_entity_t area = 0;
    int32_t i, k, n = 0;
    for (i = 0; i < PL_FRAMES && (!area || !n); i ++) {
        ecs_progress(world, PL_DELTA);
        box_render_sync(world);
        ecs_iter_t it = ecs_children(world, gpu);
        while (ecs_children_next(&it)) {
            for (k = 0; k < it.count; k ++) {
                area = ecs_has(world, it.entities[k], PcgArea) ? it.entities[k] : area;
            }
        }

        const PathPlaceStatus *cs = ecs_get(world, cpu, PathPlaceStatus);
        n = cs && !cs->waiting && cs->evaluations ? cs->instances : 0;
    }

    test_assert(area != 0);
    test_assert(n > 4);
    pl_settle(world, area);
    for (i = 0; i < 4; i ++) {
        ecs_progress(world, PL_DELTA);
        box_render_sync(world);
    }

    const PathPlaceStatus *gs = ecs_get(world, gpu, PathPlaceStatus);
    const PathPlaceStatus *cs = ecs_get(world, cpu, PathPlaceStatus);
    const ecs_entity_t *cpu_insts = box_path_place_instances(world, cpu, &n);
    ecs_vec_t v;
    pl_collect(world, area, &v);
    const pl_instance_t *o = ecs_vec_first_t(&v, pl_instance_t);
    test_int(gs->items, cs->items);
    test_int(gs->points, cs->points);
    test_int(gs->instances, ecs_vec_count(&v));
    test_int(ecs_vec_count(&v), n);
    for (i = 0; i < ecs_vec_count(&v); i ++) {
        ecs_entity_t e = 0;
        uint64_t id = o[i].id;
        ecs_entity_t inst = box_pcg_instance(world, area, id);
        const Rotation *gr = ecs_get(world, inst, Rotation);
        const Scale *gsc = ecs_get(world, inst, Scale);
        for (k = 0; k < n && !e; k ++) {
            const Position *cp = ecs_get(world, cpu_insts[k], Position);
            bool same = ecs_get_target(world, cpu_insts[k], EcsIsA, 0) == o[i].prefab &&
                fabs(cp->x - o[i].p[0]) < 0.01 && fabs(cp->z - o[i].p[2]) < 0.01;
            e = same ? cpu_insts[k] : 0;
        }

        test_assert(e != 0);
        const Position *cp = ecs_get(world, e, Position);
        const Rotation *cr = ecs_get(world, e, Rotation);
        const Scale *cs2 = ecs_get(world, e, Scale);
        test_assert(fabs(cp->y - o[i].p[1]) < 0.3);
        test_assert(fabs(cr->y - gr->y) < 1e-3);
        test_assert(fabs(cs2->x - gsc->x) < 1e-3);
        test_assert(fabs(cs2->y - gsc->y) < 0.3);
    }

    ecs_vec_fini_t(NULL, &v, pl_instance_t);
    pl_expect_no_errors(world);
    ecs_fini(world);
}
