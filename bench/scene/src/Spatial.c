/**
 * @file Spatial.c
 * @brief Benchmarks for the spatial index of a scene with one million static shapes.
 *
 * Shapes of random size stand on a 1000 x 1000 grid with a spacing of 1.5 units. Query cases
 * cast rays down onto the grid and test small boxes and spheres around random grid points.
 * Idle cases time the per frame update of 100k shapes that do not move, a tenth dynamic.
 */

#include <box.h>
#include <bake_bench.h>
#include "spatial.h"
#include "index.h"

/** Shapes per row of the grid */
#define BENCH_ROW (1000)

/** Static shapes of the scene */
#define BENCH_STATIC (BENCH_ROW * BENCH_ROW)

/** Distance between grid points */
#define BENCH_SPACING (1.5f)

/** Queries per iteration of a query case */
#define BENCH_QUERIES (1000)

/** Milliseconds the first frame of the last world took, which indexed every shape */
static double bench_first_frame_ms;

/** Get a random number between 0 and 1.
 *
 * @param seed The state of the generator
 * @return The number
 */
static float bench_random(
    uint32_t *seed)
{
    *seed = *seed * 1664525u + 1013904223u;

    return (float)(*seed >> 8) / 16777216.0f;
}

/** Get half the surface area of a box.
 *
 * @param min Minimum corner
 * @param max Maximum corner
 * @return The area
 */
static float bench_bvh_area(
    const vec3 min,
    const vec3 max)
{
    float x = max[0] - min[0], y = max[1] - min[1], z = max[2] - min[2];

    return x * y + y * z + z * x;
}

/** Get the surface area heuristic cost of a hierarchy: the summed area of its nodes over the
 * area of its root, the number of nodes a random ray through the root visits.
 *
 * @param tree The tree
 * @return The cost, 0 for a tree without nodes
 */
static float bench_bvh_cost(
    const box_bvh_t *tree)
{
    int32_t i, k, count = ecs_vec_count(&tree->nodes);
    float result = 0;
    float area = tree->root != BOX_BVH_NULL ? bench_bvh_area(tree->min, tree->max) : 0;
    for (i = 0; i < count && area > 0; i ++) {
        const box_bvh_node_t *n = ecs_vec_get_t(&tree->nodes, box_bvh_node_t, i);
        if (n->height > 0) {
            vec3 min, max;
            for (k = 0; k < 3; k ++) {
                min[k] = n->min[0][k] < n->min[1][k] ? n->min[0][k] : n->min[1][k];
                max[k] = n->max[0][k] > n->max[1][k] ? n->max[0][k] : n->max[1][k];
            }

            result += bench_bvh_area(min, max) / area;
        }
    }

    return result;
}

/** Create a world with the static shapes of the grid and run its first frame.
 *
 * @param shapes Receives the shapes, NULL when not needed
 * @return The world
 */
static ecs_world_t* bench_spatial_world(
    ecs_entity_t **shapes)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    uint32_t seed = 1;
    int32_t i;
    if (shapes) {
        *shapes = ecs_os_malloc_n(ecs_entity_t, BENCH_STATIC);
    }

    for (i = 0; i < BENCH_STATIC; i ++) {
        ecs_entity_t e = ecs_new(world);
        float s = 0.3f + bench_random(&seed) * 0.9f;
        ecs_set(world, e, Position, {(float)(i % BENCH_ROW) * BENCH_SPACING,
            bench_random(&seed) * 3.0f, (float)(i / BENCH_ROW) * BENCH_SPACING});
        ecs_set(world, e, Box, {s, s * (0.5f + bench_random(&seed)), s});
        if (shapes) {
            (*shapes)[i] = e;
        }
    }

    ecs_time_t t = {0};
    ecs_time_measure(&t);
    ecs_progress(world, 0);
    bench_first_frame_ms = ecs_time_measure(&t) * 1000.0;

    return world;
}

/** Fill random rays that point down onto the grid.
 *
 * @param rays The rays
 * @param seed The state of the generator
 */
static void bench_spatial_rays(
    box_spatial_ray_t *rays,
    uint32_t *seed)
{
    float extent = BENCH_ROW * BENCH_SPACING;
    int32_t i;
    for (i = 0; i < BENCH_QUERIES; i ++) {
        rays[i] = (box_spatial_ray_t){
            .origin = { bench_random(seed) * extent, 20, bench_random(seed) * extent },
            .dir = { bench_random(seed) - 0.5f, -1, bench_random(seed) - 0.5f }
        };
    }
}

/** Fill random grid points to test around.
 *
 * @param points The points
 * @param seed The state of the generator
 */
static void bench_spatial_points(
    vec3 *points,
    uint32_t *seed)
{
    float extent = BENCH_ROW * BENCH_SPACING;
    int32_t i;
    for (i = 0; i < BENCH_QUERIES; i ++) {
        points[i][0] = bench_random(seed) * extent;
        points[i][1] = 1.0f;
        points[i][2] = bench_random(seed) * extent;
    }
}

void Spatial_build_1m(
    bench_t *b)
{
    // scenes/spatial
    ecs_world_t *world = bench_spatial_world(NULL);
    bench_set_items(b, BENCH_STATIC);
    while (bench_iter(b)) {
        box_spatial_rebuild(world);
    }

    bench_counter(b, "first_frame_ms", bench_first_frame_ms);
    ecs_fini(world);
}

void Spatial_ray_1m(
    bench_t *b)
{
    // scenes/spatial
    ecs_world_t *world = bench_spatial_world(NULL);
    box_spatial_ray_t *rays = ecs_os_malloc_n(box_spatial_ray_t, BENCH_QUERIES);
    uint32_t seed = 7;
    int32_t i, hits = 0;
    bench_spatial_rays(rays, &seed);
    bench_set_items(b, BENCH_QUERIES);
    while (bench_iter(b)) {
        hits = 0;
        for (i = 0; i < BENCH_QUERIES; i ++) {
            box_spatial_hit_t hit;
            hits += box_spatial_ray(world, &rays[i], &hit);
        }

        bench_keep(hits);
    }

    bench_counter(b, "hits", hits);
    ecs_os_free(rays);
    bench_counter(b, "first_frame_ms", bench_first_frame_ms);
    ecs_fini(world);
}

void Spatial_ray_all_1m(
    bench_t *b)
{
    // scenes/spatial
    ecs_world_t *world = bench_spatial_world(NULL);
    box_spatial_ray_t *rays = ecs_os_malloc_n(box_spatial_ray_t, BENCH_QUERIES);
    ecs_vec_t hits;
    uint32_t seed = 7;
    int32_t i, count = 0;
    ecs_vec_init_t(NULL, &hits, box_spatial_hit_t, 0);
    bench_spatial_rays(rays, &seed);
    for (i = 0; i < BENCH_QUERIES; i ++) {
        rays[i].max_distance = 30;
    }

    bench_set_items(b, BENCH_QUERIES);
    while (bench_iter(b)) {
        count = 0;
        for (i = 0; i < BENCH_QUERIES; i ++) {
            ecs_vec_clear(&hits);
            count += box_spatial_ray_all(world, &rays[i], &hits);
        }

        bench_keep(count);
    }

    bench_counter(b, "hits_per_ray", (double)count / BENCH_QUERIES);
    ecs_vec_fini_t(NULL, &hits, box_spatial_hit_t);
    ecs_os_free(rays);
    bench_counter(b, "first_frame_ms", bench_first_frame_ms);
    ecs_fini(world);
}

void Spatial_overlap_box_1m(
    bench_t *b)
{
    // scenes/spatial
    ecs_world_t *world = bench_spatial_world(NULL);
    vec3 *points = ecs_os_malloc_n(vec3, BENCH_QUERIES);
    ecs_vec_t out;
    uint32_t seed = 11;
    int32_t i, count = 0;
    ecs_vec_init_t(NULL, &out, ecs_entity_t, 0);
    bench_spatial_points(points, &seed);
    bench_set_items(b, BENCH_QUERIES);
    while (bench_iter(b)) {
        count = 0;
        for (i = 0; i < BENCH_QUERIES; i ++) {
            vec3 min, max;
            glm_vec3_subs(points[i], 2.0f, min);
            glm_vec3_adds(points[i], 2.0f, max);
            ecs_vec_clear(&out);
            count += box_spatial_overlap_box(world, 0, min, max, &out);
        }

        bench_keep(count);
    }

    bench_counter(b, "results_per_query", (double)count / BENCH_QUERIES);
    ecs_vec_fini_t(NULL, &out, ecs_entity_t);
    ecs_os_free(points);
    bench_counter(b, "first_frame_ms", bench_first_frame_ms);
    ecs_fini(world);
}

void Spatial_overlap_sphere_1m(
    bench_t *b)
{
    // scenes/spatial
    ecs_world_t *world = bench_spatial_world(NULL);
    vec3 *points = ecs_os_malloc_n(vec3, BENCH_QUERIES);
    ecs_vec_t out;
    uint32_t seed = 13;
    int32_t i, count = 0;
    ecs_vec_init_t(NULL, &out, ecs_entity_t, 0);
    bench_spatial_points(points, &seed);
    bench_set_items(b, BENCH_QUERIES);
    while (bench_iter(b)) {
        count = 0;
        for (i = 0; i < BENCH_QUERIES; i ++) {
            ecs_vec_clear(&out);
            count += box_spatial_overlap_sphere(world, 0, points[i], 2.0f, &out);
        }

        bench_keep(count);
    }

    bench_counter(b, "results_per_query", (double)count / BENCH_QUERIES);
    ecs_vec_fini_t(NULL, &out, ecs_entity_t);
    ecs_os_free(points);
    bench_counter(b, "first_frame_ms", bench_first_frame_ms);
    ecs_fini(world);
}

/** Turn off the per frame update of the index, so a case can time it on its own.
 *
 * @param world The world
 */
static void bench_spatial_manual(
    ecs_world_t *world)
{
    ecs_entity_t system = ecs_lookup(world, "box.spatial.Update");
    ecs_enable(world, system, false);
}

void Spatial_update_static_1pct(
    bench_t *b)
{
    // scenes/spatial
    ecs_entity_t *shapes = NULL;
    ecs_world_t *world = bench_spatial_world(&shapes);
    uint32_t seed = 17;
    int32_t i, moved = BENCH_STATIC / 100;
    box_spatial_stats_t stats = {0};
    bench_spatial_manual(world);
    bench_set_items(b, moved);
    while (bench_iter(b)) {
        bench_pause(b);
        for (i = 0; i < moved; i ++) {
            int32_t index = (int32_t)(bench_random(&seed) * (BENCH_STATIC - 1));
            const Position *p = ecs_get(world, shapes[index], Position);
            ecs_set(world, shapes[index], Position, {p->x + bench_random(&seed) - 0.5f,
                p->y, p->z + bench_random(&seed) - 0.5f});
        }

        ecs_progress(world, 0);
        bench_resume(b);
        box_spatial_update(world);
    }

    box_spatial_stats(world, &stats);
    bench_counter(b, "updated", stats.updated);
    ecs_os_free(shapes);
    bench_counter(b, "first_frame_ms", bench_first_frame_ms);
    ecs_fini(world);
}

void Spatial_update_dynamic_10k(
    bench_t *b)
{
    // scenes/spatial
    ecs_world_t *world = bench_spatial_world(NULL);
    ecs_entity_t *movers = ecs_os_malloc_n(ecs_entity_t, 10000);
    uint32_t seed = 19;
    int32_t i, frame = 0;
    box_spatial_stats_t stats = {0};
    for (i = 0; i < 10000; i ++) {
        movers[i] = ecs_new(world);
        ecs_add(world, movers[i], DynamicTransform);
        ecs_set(world, movers[i], Position, {bench_random(&seed) * BENCH_ROW * BENCH_SPACING, 5,
            bench_random(&seed) * BENCH_ROW * BENCH_SPACING});
        ecs_set(world, movers[i], Sphere, {.segments = 8, .radius = 0.5f});
    }

    ecs_progress(world, 0);
    bench_spatial_manual(world);
    bench_set_items(b, 10000);
    while (bench_iter(b)) {
        bench_pause(b);
        frame ++;
        for (i = 0; i < 10000; i ++) {
            Position *p = ecs_get_mut(world, movers[i], Position);
            p->x += 0.05f * (float)((i + frame / 50) % 3 - 1);
            p->z += 0.05f;
        }

        ecs_progress(world, 0);
        bench_resume(b);
        box_spatial_update(world);
    }

    box_spatial_stats(world, &stats);
    bench_counter(b, "moved_in_tree", stats.moved);
    ecs_os_free(movers);
    bench_counter(b, "first_frame_ms", bench_first_frame_ms);
    ecs_fini(world);
}

void Spatial_update_dynamic_100k_1pct(
    bench_t *b)
{
    // spatial_perf/dynamic_bounds
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t *shapes = ecs_os_malloc_n(ecs_entity_t, 100000);
    box_spatial_stats_t stats = {0};
    int32_t i, frame = 0, moved = 0, rebound = 0;
    for (i = 0; i < 100000; i ++) {
        shapes[i] = ecs_new(world);
        ecs_add(world, shapes[i], DynamicTransform);
        ecs_set(world, shapes[i], Position, {(float)(i % BENCH_ROW) * BENCH_SPACING, 0,
            (float)(i / BENCH_ROW) * BENCH_SPACING});
        ecs_set(world, shapes[i], Box, {1, 1, 1});
    }

    ecs_progress(world, 0);
    bench_spatial_manual(world);
    box_spatial_update(world);
    float cost = bench_bvh_cost(&box_spatial_of(world)->root->trees[1]);
    bench_set_items(b, 100000);
    while (bench_iter(b)) {
        bench_pause(b);
        frame ++;
        for (i = 0; i < 100000; i += 100) {
            Position *p = ecs_get_mut(world, shapes[i], Position);
            p->x += 0.05f * (float)((i / 100 + frame / 50) % 3 - 1);
            p->z += 0.03f;
        }

        ecs_progress(world, 0);
        bench_resume(b);
        box_spatial_update(world);
        box_spatial_stats(world, &stats);
        moved += stats.moved;
        rebound += stats.rebound;
    }

    bench_counter(b, "moved_in_tree_per_frame", frame ? (double)moved / frame : 0);
    bench_counter(b, "rebound_per_frame", frame ? (double)rebound / frame : 0);
    bench_counter(b, "sah_cost", cost);
    ecs_os_free(shapes);
    ecs_fini(world);
}

/** Create a world with dynamic shapes on the grid and run its first frame.
 *
 * @param count Shapes of the world
 * @param shapes Receives the shapes
 * @return The world
 */
static ecs_world_t* bench_spatial_dynamic_world(
    int32_t count,
    ecs_entity_t **shapes)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    int32_t i;
    *shapes = ecs_os_malloc_n(ecs_entity_t, count);
    for (i = 0; i < count; i ++) {
        ecs_entity_t e = (*shapes)[i] = ecs_new(world);
        ecs_add(world, e, DynamicTransform);
        ecs_set(world, e, Position, {(float)(i % BENCH_ROW) * BENCH_SPACING, 0,
            (float)(i / BENCH_ROW) * BENCH_SPACING});
        ecs_set(world, e, Box, {1, 1, 1});
    }

    ecs_progress(world, 0);
    box_spatial_update(world);

    return world;
}

/** Run box overlap queries around random points of a grid of 100k shapes.
 *
 * @param b The bench
 * @param world The world
 * @return Results of the last iteration
 */
static int32_t bench_spatial_overlap_100k(
    bench_t *b,
    ecs_world_t *world)
{
    vec3 *points = ecs_os_malloc_n(vec3, BENCH_QUERIES);
    ecs_vec_t out;
    uint32_t seed = 29;
    int32_t i, count = 0;
    ecs_vec_init_t(NULL, &out, ecs_entity_t, 0);
    for (i = 0; i < BENCH_QUERIES; i ++) {
        points[i][0] = bench_random(&seed) * BENCH_ROW * BENCH_SPACING;
        points[i][1] = 0;
        points[i][2] = bench_random(&seed) * 100 * BENCH_SPACING;
    }

    while (bench_iter(b)) {
        count = 0;
        for (i = 0; i < BENCH_QUERIES; i ++) {
            vec3 min, max;
            glm_vec3_subs(points[i], 2.0f, min);
            glm_vec3_adds(points[i], 2.0f, max);
            ecs_vec_clear(&out);
            count += box_spatial_overlap_box(world, 0, min, max, &out);
        }

        bench_keep(count);
    }

    ecs_vec_fini_t(NULL, &out, ecs_entity_t);
    ecs_os_free(points);

    return count;
}

void Spatial_overlap_after_teleports_100k(
    bench_t *b)
{
    // spatial_perf/dynamic_bounds
    ecs_entity_t *shapes = NULL;
    ecs_world_t *world = bench_spatial_dynamic_world(100000, &shapes);
    uint32_t seed = 23;
    int32_t i;
    for (i = 0; i < 100000; i += 10) {
        Position *p = ecs_get_mut(world, shapes[i], Position);
        p->x = bench_random(&seed) * BENCH_ROW * BENCH_SPACING;
        p->z = bench_random(&seed) * 100 * BENCH_SPACING;
    }

    for (i = 0; i < 3; i ++) {
        ecs_progress(world, 0);
        box_spatial_update(world);
    }

    bench_set_items(b, BENCH_QUERIES);
    int32_t count = bench_spatial_overlap_100k(b, world);
    bench_counter(b, "results_per_query", (double)count / BENCH_QUERIES);
    ecs_os_free(shapes);
    ecs_fini(world);
}

void Spatial_overlap_sparse_movers_100k(
    bench_t *b)
{
    // spatial_perf/dynamic_bounds
    ecs_entity_t *shapes = NULL;
    ecs_world_t *world = bench_spatial_dynamic_world(100000, &shapes);
    int32_t i, f;
    for (f = 0; f < 30; f ++) {
        for (i = 0; i < 100000; i += 100) {
            ecs_get_mut(world, shapes[i], Position)->x += 0.1f;
        }

        ecs_progress(world, 0);
    }

    box_spatial_update(world);
    bench_set_items(b, BENCH_QUERIES);
    int32_t count = bench_spatial_overlap_100k(b, world);
    bench_counter(b, "results_per_query", (double)count / BENCH_QUERIES);
    ecs_os_free(shapes);
    ecs_fini(world);
}

/** Create a world with 100k static shapes on the grid and move some of them in each of 10
 * frames by a random offset on the x and z axes.
 *
 * @param step Distance between moved shapes, 100 moves every hundredth shape
 * @param range Largest offset of a move on an axis
 * @return The world
 */
static ecs_world_t* bench_spatial_static_moves_world(
    int32_t step,
    float range)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t *shapes = ecs_os_malloc_n(ecs_entity_t, 100000);
    uint32_t seed = 37;
    int32_t i, f;
    for (i = 0; i < 100000; i ++) {
        shapes[i] = ecs_new(world);
        ecs_set(world, shapes[i], Position, {(float)(i % BENCH_ROW) * BENCH_SPACING, 0,
            (float)(i / BENCH_ROW) * BENCH_SPACING});
        ecs_set(world, shapes[i], Box, {1, 1, 1});
    }

    ecs_progress(world, 0);
    for (f = 0; f < 10; f ++) {
        for (i = 0; i < 100000; i += step) {
            ecs_entity_t e = shapes[i];
            const Position *p = ecs_get(world, e, Position);
            ecs_set(world, e, Position, {p->x + (bench_random(&seed) - 0.5f) * 2.0f * range,
                p->y, p->z + (bench_random(&seed) - 0.5f) * 2.0f * range});
        }

        ecs_progress(world, 0);
    }

    box_spatial_update(world);
    ecs_os_free(shapes);

    return world;
}

/** Report the cost of the static tree, then of the tree built again from scratch.
 *
 * @param b The bench
 * @param world The world
 */
static void bench_spatial_rebuilt_cost(
    bench_t *b,
    ecs_world_t *world)
{
    bench_counter(b, "sah_cost", bench_bvh_cost(&box_spatial_of(world)->root->trees[0]));
    box_spatial_rebuild(world);
    bench_counter(b, "sah_cost_rebuilt",
        bench_bvh_cost(&box_spatial_of(world)->root->trees[0]));
}

/** Cast 1000 rays down onto a grid of 100k shapes.
 *
 * @param b The bench
 * @param world The world
 */
static void bench_spatial_ray_100k(
    bench_t *b,
    ecs_world_t *world)
{
    box_spatial_ray_t *rays = ecs_os_malloc_n(box_spatial_ray_t, BENCH_QUERIES);
    uint32_t seed = 41;
    int32_t i, hits = 0;
    for (i = 0; i < BENCH_QUERIES; i ++) {
        rays[i] = (box_spatial_ray_t){
            .origin = { bench_random(&seed) * BENCH_ROW * BENCH_SPACING, 20,
                bench_random(&seed) * 100 * BENCH_SPACING },
            .dir = { bench_random(&seed) - 0.5f, -1, bench_random(&seed) - 0.5f }
        };
    }

    bench_set_items(b, BENCH_QUERIES);
    while (bench_iter(b)) {
        hits = 0;
        for (i = 0; i < BENCH_QUERIES; i ++) {
            box_spatial_hit_t hit;
            hits += box_spatial_ray(world, &rays[i], &hit);
        }

        bench_keep(hits);
    }

    bench_counter(b, "hits", hits);
    ecs_os_free(rays);
}

void Spatial_ray_after_static_moves_100k(
    bench_t *b)
{
    // spatial_perf/bvh_quality
    ecs_world_t *world = bench_spatial_static_moves_world(100, 3.0f);
    bench_spatial_ray_100k(b, world);
    bench_spatial_rebuilt_cost(b, world);
    ecs_fini(world);
}

void Spatial_ray_after_static_churn_100k(
    bench_t *b)
{
    // spatial_perf/bvh_quality
    ecs_world_t *world = bench_spatial_static_moves_world(2, 15.0f);
    bench_spatial_ray_100k(b, world);
    bench_spatial_rebuilt_cost(b, world);
    ecs_fini(world);
}

void Spatial_overlap_after_static_moves_100k(
    bench_t *b)
{
    // spatial_perf/bvh_quality
    ecs_world_t *world = bench_spatial_static_moves_world(100, 3.0f);
    bench_set_items(b, BENCH_QUERIES);
    int32_t count = bench_spatial_overlap_100k(b, world);
    bench_counter(b, "results_per_query", (double)count / BENCH_QUERIES);
    bench_spatial_rebuilt_cost(b, world);
    ecs_fini(world);
}

void Spatial_overlap_after_static_churn_100k(
    bench_t *b)
{
    // spatial_perf/bvh_quality
    ecs_world_t *world = bench_spatial_static_moves_world(2, 15.0f);
    bench_set_items(b, BENCH_QUERIES);
    int32_t count = bench_spatial_overlap_100k(b, world);
    bench_counter(b, "results_per_query", (double)count / BENCH_QUERIES);
    bench_spatial_rebuilt_cost(b, world);
    ecs_fini(world);
}

void Spatial_spawn_2k_at_one_spot(
    bench_t *b)
{
    // spatial_perf/bvh_quality
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t *shapes = ecs_os_malloc_n(ecs_entity_t, 2000);
    int32_t i;
    bench_spatial_manual(world);
    bench_set_items(b, 2000);
    while (bench_iter(b)) {
        for (i = 0; i < 2000; i ++) {
            shapes[i] = ecs_new(world);
            ecs_add(world, shapes[i], DynamicTransform);
            ecs_set(world, shapes[i], Position, {5, 0, 5});
            ecs_set(world, shapes[i], Box, {1, 1, 1});
        }

        ecs_progress(world, 0);
        box_spatial_update(world);
        for (i = 0; i < 2000; i ++) {
            ecs_delete(world, shapes[i]);
        }

        box_spatial_update(world);
    }

    ecs_os_free(shapes);
    ecs_fini(world);
}

void Spatial_spawn_2k_nested_at_one_spot(
    bench_t *b)
{
    // spatial_perf/bvh_quality
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t *shapes = ecs_os_malloc_n(ecs_entity_t, 2000);
    uint32_t seed = 43;
    int32_t i;
    bench_spatial_manual(world);
    bench_set_items(b, 2000);
    while (bench_iter(b)) {
        for (i = 0; i < 2000; i ++) {
            shapes[i] = ecs_new(world);
            ecs_add(world, shapes[i], DynamicTransform);
            ecs_set(world, shapes[i], Position, {5, 0, 5});
            float size = 0.5f + bench_random(&seed) * 4.5f;
            ecs_set(world, shapes[i], Box, {size, size, size});
        }

        ecs_progress(world, 0);
        box_spatial_update(world);
        for (i = 0; i < 2000; i ++) {
            ecs_delete(world, shapes[i]);
        }

        box_spatial_update(world);
    }

    ecs_os_free(shapes);
    ecs_fini(world);
}

void Spatial_update_dynamic_coincident_10k(
    bench_t *b)
{
    // spatial_perf/bvh_quality
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t *shapes = ecs_os_malloc_n(ecs_entity_t, 10000);
    box_spatial_stats_t stats = {0};
    int32_t i, k, frame = 0, moved = 0;
    for (i = 0; i < 10000; i ++) {
        shapes[i] = ecs_new(world);
        ecs_add(world, shapes[i], DynamicTransform);
        ecs_set(world, shapes[i], Position, {0, 0, 0});
        ecs_set(world, shapes[i], Box, {1, 1, 1});
    }

    ecs_progress(world, 0);
    bench_spatial_manual(world);
    box_spatial_update(world);
    bench_set_items(b, 10000);
    while (bench_iter(b)) {
        for (k = 0; k < 8; k ++) {
            bench_pause(b);
            frame ++;
            for (i = 0; i < 10000; i ++) {
                ecs_get_mut(world, shapes[i], Position)->x += 0.1f;
            }

            ecs_progress(world, 0);
            bench_resume(b);
            box_spatial_update(world);
            box_spatial_stats(world, &stats);
            moved += stats.moved;
        }
    }

    bench_counter(b, "moved_in_tree_per_frame", frame ? (double)moved / frame : 0);
    ecs_os_free(shapes);
    ecs_fini(world);
}

/** Create a world with static and dynamic shapes that do not move and run its first frames.
 *
 * @param count Shapes of the world, a tenth of them dynamic
 * @return The world
 */
static ecs_world_t* bench_spatial_idle_world(
    int32_t count)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    int32_t i;
    for (i = 0; i < count; i ++) {
        ecs_entity_t e = ecs_new(world);
        if (!(i % 10)) {
            ecs_add(world, e, DynamicTransform);
        }

        ecs_set(world, e, Position, {(float)(i % BENCH_ROW) * BENCH_SPACING, 0,
            (float)(i / BENCH_ROW) * BENCH_SPACING});
        ecs_set(world, e, Box, {1, 1, 1});
    }

    ecs_progress(world, 0);
    ecs_progress(world, 0);

    return world;
}

void Spatial_idle_100k(
    bench_t *b)
{
    // scenes/spatial_idle_cost
    ecs_world_t *world = bench_spatial_idle_world(100000);
    ecs_entity_t system = ecs_lookup(world, "box.spatial.Update");
    box_spatial_stats_t stats = {0};
    bench_set_items(b, 100000);
    while (bench_iter(b)) {
        ecs_run(world, system, 0, NULL);
    }

    box_spatial_stats(world, &stats);
    bench_counter(b, "indexed", stats.entities);
    bench_counter(b, "updated", stats.updated);
    ecs_fini(world);
}

void Spatial_idle_ray_100k(
    bench_t *b)
{
    // scenes/spatial_idle_cost
    ecs_world_t *world = bench_spatial_idle_world(100000);
    ecs_entity_t system = ecs_lookup(world, "box.spatial.Update");
    box_spatial_ray_t ray = { .origin = {10, 20, 10}, .dir = {0, -1, 0} };
    box_spatial_stats_t stats = {0};
    int32_t hits = 0;
    bench_set_items(b, 100000);
    while (bench_iter(b)) {
        box_spatial_hit_t hit;
        ecs_run(world, system, 0, NULL);
        hits += box_spatial_ray(world, &ray, &hit);
    }

    box_spatial_stats(world, &stats);
    bench_keep(hits);
    bench_counter(b, "indexed", stats.entities);
    bench_counter(b, "moved_in_tree", stats.moved);
    ecs_fini(world);
}

/** Rows and columns of the parts of a ship */
#define BENCH_SHIP_SIDE (100)

/** Parts of a ship */
#define BENCH_SHIP_PARTS (BENCH_SHIP_SIDE * BENCH_SHIP_SIDE)

/** Distance between the parts of a ship */
#define BENCH_SHIP_SPACING (1.2f)

/** Create a world with ships, movers with a grid of box parts in the XZ plane, and run its
 * first frames.
 *
 * @param count Number of ships, side by side along X
 * @param side Parts per row and column of a ship
 * @param nested Put each row of parts under an entity with a Position
 * @param ships Receives the ships, NULL when not needed
 * @param parts Receives the parts of all ships, allocated here, NULL when not needed
 * @return The world
 */
static ecs_world_t* bench_spatial_ship_world(
    int32_t count,
    int32_t side,
    bool nested,
    ecs_entity_t *ships,
    ecs_entity_t **parts)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    if (parts) {
        *parts = ecs_os_malloc_n(ecs_entity_t, count * side * side);
    }

    uint32_t seed = 47;
    float width = (float)side * BENCH_SHIP_SPACING;
    int32_t i, x, z;
    for (i = 0; i < count; i ++) {
        ecs_entity_t ship = ecs_new(world);
        ecs_set(world, ship, Position, {(float)i * (width + 2), 0, 0});
        ecs_set(world, ship, Rotation, {0, 0.3f, 0});
        ecs_add(world, ship, DynamicTransform);
        if (ships) {
            ships[i] = ship;
        }

        for (z = 0; z < side; z ++) {
            ecs_entity_t row = ship;
            if (nested) {
                row = ecs_new_w_pair(world, EcsChildOf, ship);
                ecs_set(world, row, Position, {0, 0, (float)z * BENCH_SHIP_SPACING});
            }

            for (x = 0; x < side; x ++) {
                ecs_entity_t e = ecs_new_w_pair(world, EcsChildOf, row);
                float s = 0.4f + bench_random(&seed) * 0.6f;
                ecs_set(world, e, Position, {(float)x * BENCH_SHIP_SPACING,
                    bench_random(&seed) * 2.0f, nested ? 0 : (float)z * BENCH_SHIP_SPACING});
                ecs_set(world, e, Box, {s, s * (0.5f + bench_random(&seed)), s});
                if (parts) {
                    (*parts)[(i * side + z) * side + x] = e;
                }
            }
        }
    }

    ecs_progress(world, 0);
    ecs_progress(world, 0);

    return world;
}

/** Fill random rays that point down onto a ship.
 *
 * @param rays The rays
 * @param side Parts per row and column of the ship
 * @param seed The state of the generator
 */
static void bench_spatial_ship_rays(
    box_spatial_ray_t *rays,
    int32_t side,
    uint32_t *seed)
{
    float extent = (float)side * BENCH_SHIP_SPACING;
    int32_t i;
    for (i = 0; i < BENCH_QUERIES; i ++) {
        rays[i] = (box_spatial_ray_t){
            .origin = { bench_random(seed) * extent, 20, bench_random(seed) * extent },
            .dir = { bench_random(seed) - 0.5f, -1, bench_random(seed) - 0.5f },
            .shapes = true
        };
    }
}

/** Accept a hit at the distance of its bounds, as a filter that tests nothing more.
 *
 * @param ctx Counter of the calls
 * @param e The entity
 * @param distance Distance of the hit
 * @return true
 */
static bool bench_spatial_accept(
    void *ctx,
    ecs_entity_t e,
    float *distance)
{
    (void)e;
    (void)distance;
    (*(int32_t*)ctx) ++;

    return true;
}

/** Cast the rays at the shapes of a world and count the hits and the filter calls.
 *
 * @param b The benchmark
 * @param world The world
 * @param rays The rays
 * @param filter Whether the rays have a filter
 */
static void bench_spatial_ship_cast(
    bench_t *b,
    ecs_world_t *world,
    box_spatial_ray_t *rays,
    bool filter)
{
    int32_t i, hits = 0, calls = 0;
    for (i = 0; i < BENCH_QUERIES; i ++) {
        rays[i].filter = filter ? bench_spatial_accept : NULL;
        rays[i].ctx = &calls;
    }

    bench_set_items(b, BENCH_QUERIES);
    while (bench_iter(b)) {
        hits = 0;
        calls = 0;
        for (i = 0; i < BENCH_QUERIES; i ++) {
            box_spatial_hit_t hit;
            hits += box_spatial_ray(world, &rays[i], &hit);
        }

        bench_keep(hits);
    }

    bench_counter(b, "hits", hits);
    bench_counter(b, "filter_calls", calls);
}

void Spatial_ray_ship_10k(
    bench_t *b)
{
    // spatial_perf/mover_tree
    ecs_world_t *world = bench_spatial_ship_world(1, BENCH_SHIP_SIDE, false, NULL, NULL);
    box_spatial_ray_t *rays = ecs_os_malloc_n(box_spatial_ray_t, BENCH_QUERIES);
    uint32_t seed = 53;
    bench_spatial_ship_rays(rays, BENCH_SHIP_SIDE, &seed);
    bench_spatial_ship_cast(b, world, rays, false);
    ecs_os_free(rays);
    ecs_fini(world);
}

void Spatial_ray_ship_10k_filter(
    bench_t *b)
{
    // spatial_perf/mover_tree
    ecs_world_t *world = bench_spatial_ship_world(1, BENCH_SHIP_SIDE, false, NULL, NULL);
    box_spatial_ray_t *rays = ecs_os_malloc_n(box_spatial_ray_t, BENCH_QUERIES);
    uint32_t seed = 53;
    bench_spatial_ship_rays(rays, BENCH_SHIP_SIDE, &seed);
    bench_spatial_ship_cast(b, world, rays, true);
    ecs_os_free(rays);
    ecs_fini(world);
}

void Spatial_ray_ship_10k_nested(
    bench_t *b)
{
    // spatial_perf/mover_tree
    ecs_world_t *world = bench_spatial_ship_world(1, BENCH_SHIP_SIDE, true, NULL, NULL);
    box_spatial_ray_t *rays = ecs_os_malloc_n(box_spatial_ray_t, BENCH_QUERIES);
    uint32_t seed = 53;
    bench_spatial_ship_rays(rays, BENCH_SHIP_SIDE, &seed);
    bench_spatial_ship_cast(b, world, rays, true);
    ecs_os_free(rays);
    ecs_fini(world);
}

void Spatial_ray_small_ships_1k(
    bench_t *b)
{
    // spatial_perf/mover_tree
    ecs_world_t *world = bench_spatial_ship_world(1000, 3, false, NULL, NULL);
    box_spatial_ray_t *rays = ecs_os_malloc_n(box_spatial_ray_t, BENCH_QUERIES);
    uint32_t seed = 59;
    int32_t i;
    float extent = 1000 * (3 * BENCH_SHIP_SPACING + 2);
    for (i = 0; i < BENCH_QUERIES; i ++) {
        rays[i] = (box_spatial_ray_t){
            .origin = { bench_random(&seed) * extent, 20, bench_random(&seed) * 3.6f },
            .dir = { bench_random(&seed) - 0.5f, -1, bench_random(&seed) - 0.5f },
            .shapes = true
        };
    }

    bench_spatial_ship_cast(b, world, rays, true);
    ecs_os_free(rays);
    ecs_fini(world);
}

void Spatial_expand_ship_10k(
    bench_t *b)
{
    // spatial_perf/mover_tree
    ecs_world_t *world = bench_spatial_ship_world(1, BENCH_SHIP_SIDE, false, NULL, NULL);
    vec3 *points = ecs_os_malloc_n(vec3, BENCH_QUERIES);
    float extent = BENCH_SHIP_SIDE * BENCH_SHIP_SPACING;
    uint32_t seed = 61;
    int32_t i, j, found = 0;
    ecs_vec_t hits, shapes;
    ecs_vec_init_t(NULL, &hits, ecs_entity_t, 0);
    ecs_vec_init_t(NULL, &shapes, ecs_entity_t, 0);
    for (i = 0; i < BENCH_QUERIES; i ++) {
        points[i][0] = bench_random(&seed) * extent;
        points[i][1] = 1.0f;
        points[i][2] = bench_random(&seed) * extent;
    }

    bench_set_items(b, BENCH_QUERIES);
    while (bench_iter(b)) {
        found = 0;
        for (i = 0; i < BENCH_QUERIES; i ++) {
            vec3 min = {points[i][0] - 1, points[i][1] - 1, points[i][2] - 1};
            vec3 max = {points[i][0] + 1, points[i][1] + 1, points[i][2] + 1};
            ecs_vec_clear(&hits);
            ecs_vec_clear(&shapes);
            int32_t count = box_spatial_overlap_box(world, 0, min, max, &hits);
            for (j = 0; j < count; j ++) {
                found += box_spatial_expand_box(world,
                    *ecs_vec_get_t(&hits, ecs_entity_t, j), min, max, &shapes);
            }
        }

        bench_keep(found);
    }

    bench_counter(b, "found", found);
    ecs_vec_fini_t(NULL, &hits, ecs_entity_t);
    ecs_vec_fini_t(NULL, &shapes, ecs_entity_t);
    ecs_os_free(points);
    ecs_fini(world);
}

void Spatial_moving_ship_10k(
    bench_t *b)
{
    // spatial_perf/mover_tree
    ecs_entity_t ship;
    ecs_world_t *world = bench_spatial_ship_world(1, BENCH_SHIP_SIDE, false, &ship, NULL);
    box_spatial_ray_t ray = { .origin = {60, 20, 60}, .dir = {0.1f, -1, 0.05f},
        .shapes = true };
    int32_t frame = 0, hits = 0;
    bench_spatial_manual(world);
    bench_set_items(b, 1);
    while (bench_iter(b)) {
        bench_pause(b);
        frame ++;
        ecs_set(world, ship, Position, {(float)(frame % 100) * 0.1f, 0, 0});
        ecs_set(world, ship, Rotation, {0, 0.3f + (float)(frame % 50) * 0.01f, 0});
        ecs_progress(world, 0);
        bench_resume(b);
        box_spatial_update(world);
        box_spatial_hit_t hit;
        hits += box_spatial_ray(world, &ray, &hit);
    }

    bench_counter(b, "hits", hits);
    ecs_fini(world);
}

void Spatial_refit_ship_10k(
    bench_t *b)
{
    // spatial_perf/mover_tree
    ecs_entity_t *parts;
    ecs_world_t *world = bench_spatial_ship_world(1, BENCH_SHIP_SIDE, false, NULL, &parts);
    box_spatial_ray_t ray = { .origin = {60, 20, 60}, .dir = {0.1f, -1, 0.05f},
        .shapes = true };
    uint32_t seed = 67;
    int32_t i, hits = 0, moved = BENCH_SHIP_PARTS / 100;
    bench_spatial_manual(world);
    bench_set_items(b, moved);
    while (bench_iter(b)) {
        bench_pause(b);
        for (i = 0; i < moved; i ++) {
            int32_t index = (int32_t)(bench_random(&seed) * (BENCH_SHIP_PARTS - 1));
            const Position *p = ecs_get(world, parts[index], Position);
            ecs_set(world, parts[index], Position, {p->x, bench_random(&seed) * 2.0f, p->z});
        }

        ecs_progress(world, 0);
        bench_resume(b);
        box_spatial_update(world);
        box_spatial_hit_t hit;
        hits += box_spatial_ray(world, &ray, &hit);
    }

    bench_counter(b, "hits", hits);
    ecs_os_free(parts);
    ecs_fini(world);
}
