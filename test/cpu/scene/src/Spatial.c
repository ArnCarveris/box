/**
 * @file Spatial.c
 * @brief Spatial index: insert, move, remove, scene scoping, ray and overlap queries.
 *
 * A Box shape of size s at position p has the world bounds p - s/2 .. p + s/2, so most cases
 * compare query results with bounds worked out by hand or by a brute force pass.
 */

#include <box.h>
#include <bake_test.h>
#include <float.h>
#include <math.h>
#include "spatial.h"
#include "portal.h"

/** Order entity ids ascending.
 *
 * @param a The first id
 * @param b The second id
 * @return Negative when a is smaller, positive when b is smaller
 */
static int entity_compare(
    const void *a,
    const void *b)
{
    ecs_entity_t ea = *(const ecs_entity_t*)a;
    ecs_entity_t eb = *(const ecs_entity_t*)b;

    return (ea > eb) - (ea < eb);
}

/** Reject the entity passed as context.
 *
 * @param ctx Pointer to the rejected entity
 * @param e The entity
 * @param distance Distance of the hit
 * @return false for the rejected entity
 */
static bool reject_entity(
    void *ctx,
    ecs_entity_t e,
    float *distance)
{
    (void)distance;

    return e != *(ecs_entity_t*)ctx;
}

/** Move the ManualTransform entity in the context to x = 5 the first time the system runs.
 *
 * @param it The iterator of the system
 */
static void LateManualMove(
    ecs_iter_t *it)
{
    ecs_entity_t *e = it->ctx;
    if (*e) {
        ecs_set(it->world, *e, WorldTransform, {.position = {5, 0, 0},
            .basis = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}});
        *e = 0;
    }
}

/** Create a box at x = 5 the first time the system runs.
 *
 * @param it The iterator of the system, its context receives the box
 */
static void LateCreate(
    ecs_iter_t *it)
{
    ecs_entity_t *e = it->ctx;
    if (!*e) {
        *e = ecs_new(it->world);
        ecs_set(it->world, *e, Position, {5, 0, 0});
        ecs_set(it->world, *e, Box, {1, 1, 1});
    }
}

/** Move the entity in the context to x = 5 the first time the system runs.
 *
 * @param it The iterator of the system
 */
static void LateMove(
    ecs_iter_t *it)
{
    ecs_entity_t *e = it->ctx;
    if (*e) {
        ecs_set(it->world, *e, Position, {5, 0, 0});
        *e = 0;
    }
}

/** Distance of the hit of RayInPreUpdate, -1 without a hit */
static float ray_distance;

/** Cast a ray at the moving shape in PreUpdate, as picking does.
 *
 * @param it The iterator of the system
 */
static void RayInPreUpdate(
    ecs_iter_t *it)
{
    box_spatial_hit_t hit = {0};
    box_spatial_ray_t ray = { .origin = {0, 0, -5}, .dir = {0, 0, 1} };
    ray_distance = box_spatial_ray(it->world, &ray, &hit) ? hit.distance : -1;
}

/** State of the generator of the random cases */
static uint32_t tree_seed;

/** Get a random number between 0 and 1.
 *
 * @return The number
 */
static float tree_random(void)
{
    tree_seed = tree_seed * 1664525u + 1013904223u;

    return (float)(tree_seed >> 8) / 16777216.0f;
}

/** Intersect a ray with a box the way a linear scan of the shapes of a mover does.
 *
 * @param origin Origin of the ray
 * @param dir Direction of the ray, not normalized
 * @param min Minimum corner of the box
 * @param max Maximum corner of the box
 * @param t Receives the distance at which the ray enters the box
 * @return true when the ray hits the box
 */
static bool tree_ray_box(
    const vec3 origin,
    const vec3 dir,
    const vec3 min,
    const vec3 max,
    float *t)
{
    float len = sqrtf(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
    float t_min = 0, t_max = FLT_MAX;
    bool result = true;
    int32_t i;
    for (i = 0; i < 3 && result; i ++) {
        float d = dir[i] / len;
        if (d == 0) {
            result = origin[i] >= min[i] && origin[i] <= max[i];
        } else {
            float inv = 1.0f / d;
            float t1 = (min[i] - origin[i]) * inv, t2 = (max[i] - origin[i]) * inv;
            if (t1 > t2) {
                float tmp = t1;
                t1 = t2;
                t2 = tmp;
            }

            t_min = t1 > t_min ? t1 : t_min;
            t_max = t2 < t_max ? t2 : t_max;
            result = t_min <= t_max;
        }
    }

    *t = t_min;

    return result;
}

/** Test whether a shape of a mover is one a linear scan tests: alive and enabled.
 *
 * @param world The world
 * @param e The shape
 * @return true when queries may return the shape
 */
static bool tree_live(
    const ecs_world_t *world,
    ecs_entity_t e)
{
    return e && ecs_is_alive(world, e) && !ecs_has_id(world, e, EcsDisabled);
}

/** Cast a ray at the shapes of a mover one by one, from their indexed world bounds.
 *
 * @param world The world
 * @param shapes The shapes
 * @param count Number of shapes
 * @param origin Origin of the ray
 * @param dir Direction of the ray
 * @param skip A shape to leave out, 0 for none
 * @param hit Receives the nearest shape hit
 * @param distance Receives the distance of the nearest hit
 * @return Number of shapes hit
 */
static int32_t tree_ray_ref(
    const ecs_world_t *world,
    const ecs_entity_t *shapes,
    int32_t count,
    const vec3 origin,
    const vec3 dir,
    ecs_entity_t skip,
    ecs_entity_t *hit,
    float *distance)
{
    int32_t i, result = 0;
    *hit = 0;
    *distance = FLT_MAX;
    for (i = 0; i < count; i ++) {
        vec3 min, max;
        float t = 0;
        if (!tree_live(world, shapes[i]) || shapes[i] == skip ||
            !box_spatial_bounds(world, shapes[i], NULL, min, max))
        {
            continue;
        }

        if (tree_ray_box(origin, dir, min, max, &t)) {
            result ++;
            if (t < *distance) {
                *distance = t;
                *hit = shapes[i];
            }
        }
    }

    return result;
}

/** Get the distance at which a ray enters the indexed world bounds of a shape.
 *
 * @param world The world
 * @param e The shape
 * @param origin Origin of the ray
 * @param dir Direction of the ray
 * @return The distance, -1 when the ray misses the shape
 */
static float tree_ray_shape(
    const ecs_world_t *world,
    ecs_entity_t e,
    const vec3 origin,
    const vec3 dir)
{
    vec3 min, max;
    float t = 0;
    bool hit = box_spatial_bounds(world, e, NULL, min, max) &&
        tree_ray_box(origin, dir, min, max, &t);

    return hit ? t : -1;
}

/** Pick a random ray from around the bounds of a mover through a point inside them.
 *
 * @param world The world
 * @param mover The mover
 * @param origin Receives the origin
 * @param dir Receives the direction
 */
static void tree_random_ray(
    const ecs_world_t *world,
    ecs_entity_t mover,
    vec3 origin,
    vec3 dir)
{
    vec3 lo, hi, target, away;
    int32_t i;
    test_assert(box_spatial_bounds(world, mover, NULL, lo, hi));
    float radius = glm_vec3_distance(lo, hi);
    for (i = 0; i < 3; i ++) {
        target[i] = lo[i] + tree_random() * (hi[i] - lo[i]);
        away[i] = tree_random() - 0.5f;
    }

    glm_vec3_normalize(away);
    for (i = 0; i < 3; i ++) {
        origin[i] = (lo[i] + hi[i]) * 0.5f + away[i] * radius * 1.5f;
        dir[i] = (target[i] - origin[i]) * (0.5f + tree_random() * 3.0f);
    }
}

/** Check that rays and box queries against the shapes of a mover find what a linear scan of
 * their world bounds finds, distances included. Rays reach three times across the mover, so
 * shapes far from it, as those of a nested mover, stay out of reach.
 *
 * @param world The world
 * @param mover The mover
 * @param shapes The shapes under the mover
 * @param count Number of shapes
 */
static void tree_check(
    ecs_world_t *world,
    ecs_entity_t mover,
    const ecs_entity_t *shapes,
    int32_t count)
{
    ecs_vec_t hits, out;
    ecs_vec_init_t(NULL, &hits, box_spatial_hit_t, 0);
    ecs_vec_init_t(NULL, &out, ecs_entity_t, 0);
    int32_t r, i, j;
    vec3 lo, hi;
    test_assert(box_spatial_bounds(world, mover, NULL, lo, hi));
    float reach = glm_vec3_distance(lo, hi) * 3;
    for (r = 0; r < 200; r ++) {
        vec3 origin, dir;
        ecs_entity_t ref = 0;
        float ref_t = 0;
        tree_random_ray(world, mover, origin, dir);
        int32_t ref_count = tree_ray_ref(world, shapes, count, origin, dir, 0, &ref, &ref_t);

        box_spatial_ray_t ray = { .shapes = true, .max_distance = reach };
        box_spatial_hit_t hit = {0};
        glm_vec3_copy(origin, ray.origin);
        glm_vec3_copy(dir, ray.dir);
        test_assert(box_spatial_ray(world, &ray, &hit) == (ref != 0));
        if (ref) {
            test_flt(hit.distance, ref_t);
            test_flt(tree_ray_shape(world, hit.entity, origin, dir), ref_t);
        }

        ecs_vec_clear(&hits);
        test_int(box_spatial_ray_all(world, &ray, &hits), ref_count);
        for (i = 0; i < ecs_vec_count(&hits); i ++) {
            box_spatial_hit_t *h = ecs_vec_get_t(&hits, box_spatial_hit_t, i);
            test_assert(tree_live(world, h->entity));
            test_flt(h->distance, tree_ray_shape(world, h->entity, origin, dir));
        }

        if (ref) {
            ecs_entity_t next = 0;
            float next_t = 0;
            tree_ray_ref(world, shapes, count, origin, dir, ref, &next, &next_t);
            ray.filter = reject_entity;
            ray.ctx = &ref;
            test_assert(box_spatial_ray(world, &ray, &hit) == (next != 0));
            if (next) {
                test_assert(hit.entity != ref);
                test_flt(hit.distance, next_t);
            }
        }
    }

    for (r = 0; r < 100; r ++) {
        vec3 q_min, q_max;
        for (i = 0; i < 3; i ++) {
            float c = lo[i] + tree_random() * (hi[i] - lo[i]);
            float e = 0.2f + tree_random() * 2.0f;
            q_min[i] = c - e;
            q_max[i] = c + e;
        }

        ecs_vec_clear(&out);
        int32_t found = box_spatial_expand_box(world, mover, q_min, q_max, &out);
        int32_t expected = 0;
        for (i = 0; i < count; i ++) {
            vec3 min, max;
            bool in = false;
            if (!tree_live(world, shapes[i]) ||
                !box_spatial_bounds(world, shapes[i], NULL, min, max))
            {
                continue;
            }

            bool overlap = min[0] <= q_max[0] && max[0] >= q_min[0] &&
                min[1] <= q_max[1] && max[1] >= q_min[1] &&
                min[2] <= q_max[2] && max[2] >= q_min[2];
            for (j = 0; j < found; j ++) {
                in |= *ecs_vec_get_t(&out, ecs_entity_t, j) == shapes[i];
            }

            test_assert(in == overlap);
            expected += overlap;
        }

        test_int(found, expected);
    }

    ecs_vec_fini_t(NULL, &hits, box_spatial_hit_t);
    ecs_vec_fini_t(NULL, &out, ecs_entity_t);
}

/** Create a mover with a grid of box shapes, half of them under an intermediate entity.
 *
 * @param world The world
 * @param side Shapes per row and column of the grid
 * @param shapes Receives the side * side shapes
 * @return The mover
 */
static ecs_entity_t tree_mover(
    ecs_world_t *world,
    int32_t side,
    ecs_entity_t *shapes)
{
    ecs_entity_t mover = ecs_new(world);
    ecs_set(world, mover, Position, {3, 1, -2});
    ecs_add(world, mover, DynamicTransform);
    ecs_entity_t arm = ecs_new_w_pair(world, EcsChildOf, mover);
    ecs_set(world, arm, Position, {0, 2, 0});
    ecs_set(world, arm, Rotation, {0, 0.4f, 0});
    int32_t x, z;
    for (z = 0; z < side; z ++) {
        for (x = 0; x < side; x ++) {
            ecs_entity_t e = ecs_new_w_pair(world, EcsChildOf, (x + z) % 2 ? arm : mover);
            ecs_set(world, e, Position, {(float)x * 1.5f - side * 0.75f,
                tree_random() * 2.0f, (float)z * 1.5f - side * 0.75f});
            ecs_set(world, e, Box, {0.5f + tree_random() * 0.7f, 0.5f + tree_random(),
                0.5f + tree_random() * 0.7f});
            shapes[z * side + x] = e;
        }
    }

    return mover;
}

/** Accept every shape at the distance of its bounds and count the calls.
 *
 * @param ctx Pointer to the counter
 * @param e The entity
 * @param distance Distance of the hit
 * @return true
 */
static bool count_filter(
    void *ctx,
    ecs_entity_t e,
    float *distance)
{
    (void)e;
    (void)distance;
    (*(int32_t*)ctx) ++;

    return true;
}

void Spatial_insert(void) {
    // scenes/spatial
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    {
        ecs_entity_t e = ecs_new(world);
        ecs_set(world, e, Position, {1, 2, 3});
        ecs_set(world, e, Box, {2, 4, 6});
        ecs_progress(world, 0);

        vec3 min, max;
        ecs_entity_t scene = 1;
        test_assert(box_spatial_bounds(world, e, &scene, min, max));
        test_uint(scene, 0);
        test_flt(min[0], 0);
        test_flt(min[1], 0);
        test_flt(min[2], 0);
        test_flt(max[0], 2);
        test_flt(max[1], 4);
        test_flt(max[2], 6);

        box_spatial_hit_t hit = {0};
        box_spatial_ray_t ray = { .origin = {1, 2, -10}, .dir = {0, 0, 2} };
        test_assert(box_spatial_ray(world, &ray, &hit));
        test_uint(hit.entity, e);
        test_flt(hit.distance, 10);

        ecs_vec_t out;
        ecs_vec_init_t(NULL, &out, ecs_entity_t, 0);
        test_int(box_spatial_overlap_box(world, 0, (vec3){1.5f, 3.5f, 5.5f},
            (vec3){3, 5, 7}, &out), 1);
        test_uint(*ecs_vec_get_t(&out, ecs_entity_t, 0), e);
        ecs_vec_clear(&out);
        test_int(box_spatial_overlap_box(world, 0, (vec3){2.5f, 0, 0}, (vec3){3, 1, 1}, &out), 0);
        test_int(box_spatial_overlap_sphere(world, 0, (vec3){1, 2, 3}, 0.1f, &out), 1);

        ecs_vec_fini_t(NULL, &out, ecs_entity_t);

        ecs_delete(world, e);
        ecs_progress(world, 0);
    }

    {
        ecs_entity_t e = ecs_new(world);
        ecs_set(world, e, Position, {10, 0, 0});
        ecs_set(world, e, Rotation, {0, GLM_PI_2f, 0});
        ecs_set(world, e, Scale, {1, 2, 1});
        ecs_set(world, e, Box, {2, 1, 6});
        ecs_progress(world, 0);

        vec3 min, max;
        test_assert(box_spatial_bounds(world, e, NULL, min, max));
        test_assert(fabsf(min[0] - 7) < 1e-4f);
        test_assert(fabsf(max[0] - 13) < 1e-4f);
        test_assert(fabsf(min[1] + 1) < 1e-4f);
        test_assert(fabsf(max[1] - 1) < 1e-4f);
        test_assert(fabsf(min[2] + 1) < 1e-4f);
        test_assert(fabsf(max[2] - 1) < 1e-4f);

        ecs_delete(world, e);
        ecs_progress(world, 0);
    }

    {
        ecs_entity_t parent = ecs_new(world);
        ecs_set(world, parent, Position, {0, 5, 0});
        ecs_entity_t child = ecs_new_w_pair(world, EcsChildOf, parent);
        ecs_set(world, child, Position, {1, 0, 0});
        ecs_set(world, child, Sphere, {.segments = 24, .radius = 2});
        ecs_progress(world, 0);

        vec3 min, max;
        test_assert(!box_spatial_bounds(world, parent, NULL, min, max));
        test_assert(box_spatial_bounds(world, child, NULL, min, max));
        test_assert(fabsf(min[0] + 1) < 1e-4f);
        test_assert(fabsf(max[0] - 3) < 1e-4f);
        test_assert(fabsf(min[1] - 3) < 1e-4f);
        test_assert(fabsf(max[1] - 7) < 1e-4f);

        ecs_delete(world, parent);
        ecs_progress(world, 0);
    }

    ecs_fini(world);
}

void Spatial_move(void) {
    // scenes/spatial
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    {
        ecs_entity_t e = ecs_new(world);
        ecs_set(world, e, Position, {0, 0, 0});
        ecs_set(world, e, Box, {1, 1, 1});
        ecs_progress(world, 0);

        ecs_vec_t out;
        ecs_vec_init_t(NULL, &out, ecs_entity_t, 0);
        test_int(box_spatial_overlap_sphere(world, 0, (vec3){0, 0, 0}, 0.1f, &out), 1);

        ecs_set(world, e, Position, {100, 0, 0});
        ecs_progress(world, 0);
        ecs_vec_clear(&out);
        test_int(box_spatial_overlap_sphere(world, 0, (vec3){0, 0, 0}, 0.1f, &out), 0);
        test_int(box_spatial_overlap_sphere(world, 0, (vec3){100, 0, 0}, 0.1f, &out), 1);
        test_uint(*ecs_vec_get_t(&out, ecs_entity_t, 0), e);

        box_spatial_hit_t hit = {0};
        box_spatial_ray_t ray = { .origin = {0, 0, 0}, .dir = {1, 0, 0} };
        test_assert(box_spatial_ray(world, &ray, &hit));
        test_flt(hit.distance, 99.5f);

        ecs_vec_fini_t(NULL, &out, ecs_entity_t);

        ecs_delete(world, e);
        ecs_progress(world, 0);
    }

    {
        ecs_entity_t parent = ecs_new(world);
        ecs_set(world, parent, Position, {0, 0, 0});
        ecs_entity_t child = ecs_new_w_pair(world, EcsChildOf, parent);
        ecs_set(world, child, Position, {0, 1, 0});
        ecs_set(world, child, Box, {1, 1, 1});
        ecs_entity_t grandchild = ecs_new_w_parent(world, child, NULL);
        ecs_set(world, grandchild, Position, {0, 1, 0});
        ecs_set(world, grandchild, Box, {1, 1, 1});
        ecs_progress(world, 0);

        ecs_set(world, parent, Position, {20, 0, 0});
        ecs_progress(world, 0);

        vec3 min, max;
        test_assert(box_spatial_bounds(world, child, NULL, min, max));
        test_flt(min[0], 19.5f);
        test_flt(min[1], 0.5f);
        test_assert(box_spatial_bounds(world, grandchild, NULL, min, max));
        test_flt(min[0], 19.5f);
        test_flt(min[1], 1.5f);

        ecs_vec_t out;
        ecs_vec_init_t(NULL, &out, ecs_entity_t, 0);
        test_int(box_spatial_overlap_box(world, 0, (vec3){-1, -1, -1}, (vec3){1, 3, 1}, &out), 0);
        test_int(box_spatial_overlap_box(world, 0, (vec3){19, -1, -1}, (vec3){21, 3, 1}, &out), 2);

        ecs_vec_fini_t(NULL, &out, ecs_entity_t);

        ecs_delete(world, parent);
        ecs_progress(world, 0);
    }

    {
        ecs_entity_t e = ecs_new(world);
        ecs_add(world, e, DynamicTransform);
        ecs_set(world, e, Position, {0, 0, 0});
        ecs_set(world, e, Box, {1, 1, 1});
        ecs_progress(world, 0);

        int32_t i;
        ecs_vec_t out;
        ecs_vec_init_t(NULL, &out, ecs_entity_t, 0);
        for (i = 1; i <= 50; i ++) {
            float x = (float)(i * i) * 0.1f;
            ecs_set(world, e, Position, {x, 0, 0});
            ecs_progress(world, 0);
            vec3 min, max;
            test_assert(box_spatial_bounds(world, e, NULL, min, max));
            test_assert(fabsf(min[0] - (x - 0.5f)) < 1e-3f);
            ecs_vec_clear(&out);
            test_int(box_spatial_overlap_sphere(world, 0, (vec3){x, 0, 0}, 0.1f, &out), 1);
            ecs_vec_clear(&out);
            test_int(box_spatial_overlap_sphere(world, 0, (vec3){x - 1.0f, 0, 0}, 0.1f, &out), 0);
            box_spatial_hit_t hit = {0};
            box_spatial_ray_t ray = { .origin = {x, 0, -5}, .dir = {0, 0, 1} };
            test_assert(box_spatial_ray(world, &ray, &hit));
            test_flt(hit.distance, 4.5f);
        }

        ecs_vec_fini_t(NULL, &out, ecs_entity_t);

        ecs_delete(world, e);
        ecs_progress(world, 0);
    }

    {
        ecs_entity_t e = ecs_new(world);
        ecs_set(world, e, Position, {0, 0, 0});
        ecs_set(world, e, Box, {1, 1, 1});
        ecs_progress(world, 0);

        ecs_add(world, e, DynamicTransform);
        ecs_progress(world, 0);
        ecs_set(world, e, Position, {5, 0, 0});
        ecs_progress(world, 0);

        ecs_vec_t out;
        ecs_vec_init_t(NULL, &out, ecs_entity_t, 0);
        test_int(box_spatial_overlap_sphere(world, 0, (vec3){0, 0, 0}, 0.1f, &out), 0);
        test_int(box_spatial_overlap_sphere(world, 0, (vec3){5, 0, 0}, 0.1f, &out), 1);

        ecs_remove(world, e, DynamicTransform);
        ecs_set(world, e, Position, {-5, 0, 0});
        ecs_progress(world, 0);
        ecs_vec_clear(&out);
        test_int(box_spatial_overlap_sphere(world, 0, (vec3){5, 0, 0}, 0.1f, &out), 0);
        test_int(box_spatial_overlap_sphere(world, 0, (vec3){-5, 0, 0}, 0.1f, &out), 1);
        test_uint(*ecs_vec_get_t(&out, ecs_entity_t, 0), e);

        ecs_vec_fini_t(NULL, &out, ecs_entity_t);

        ecs_delete(world, e);
        ecs_progress(world, 0);
    }

    {
        ecs_entity_t e[4];
        int32_t i;
        for (i = 0; i < 4; i ++) {
            e[i] = ecs_new(world);
            ecs_set(world, e[i], Position, {(float)i * 4, 0, 0});
            ecs_set(world, e[i], Box, {1, 1, 1});
        }

        ecs_vec_t out;
        ecs_vec_init_t(NULL, &out, ecs_entity_t, 0);
        ecs_progress(world, 0);
        ecs_progress(world, 0);
        ecs_progress(world, 0);

        /* A moved entity is the only one the update visits */
        ecs_set(world, e[1], Position, {4, 10, 0});
        ecs_progress(world, 0);
        test_int(box_spatial_overlap_sphere(world, 0, (vec3){4, 10, 0}, 0.1f, &out), 1);
        test_assert(*ecs_vec_get_t(&out, ecs_entity_t, 0) == e[1]);
        ecs_vec_clear(&out);
        test_int(box_spatial_overlap_sphere(world, 0, (vec3){4, 0, 0}, 0.1f, &out), 0);
        ecs_progress(world, 0);
        ecs_progress(world, 0);

        /* An added entity is indexed by the next update */
        ecs_entity_t added = ecs_new(world);
        ecs_set(world, added, Position, {0, 20, 0});
        ecs_set(world, added, Box, {1, 1, 1});
        ecs_progress(world, 0);
        test_int(box_spatial_overlap_sphere(world, 0, (vec3){0, 20, 0}, 0.1f, &out), 1);
        ecs_vec_clear(&out);
        ecs_progress(world, 0);
        ecs_progress(world, 0);

        /* A resized entity gets its new bounds */
        ecs_set(world, e[2], Box, {3, 1, 1});
        ecs_progress(world, 0);
        test_int(box_spatial_overlap_sphere(world, 0, (vec3){9.4f, 0, 0}, 0.05f, &out), 1);
        ecs_vec_clear(&out);

        /* A deleted entity leaves the index at once and the updates after it stay idle */
        ecs_delete(world, e[3]);
        test_int(box_spatial_overlap_sphere(world, 0, (vec3){12, 0, 0}, 0.1f, &out), 0);
        ecs_progress(world, 0);
        ecs_progress(world, 0);

        ecs_vec_fini_t(NULL, &out, ecs_entity_t);

        ecs_delete(world, e[0]);
        ecs_delete(world, e[1]);
        ecs_delete(world, e[2]);
        ecs_delete(world, added);
        ecs_progress(world, 0);
    }

    ecs_fini(world);
}

void Spatial_remove(void) {
    // scenes/spatial
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    {
        ecs_entity_t a = ecs_new(world);
        ecs_set(world, a, Position, {0, 0, 0});
        ecs_set(world, a, Box, {1, 1, 1});
        ecs_entity_t b = ecs_new(world);
        ecs_set(world, b, Position, {3, 0, 0});
        ecs_set(world, b, Box, {1, 1, 1});
        ecs_progress(world, 0);

        ecs_remove(world, a, Box);
        ecs_progress(world, 0);

        vec3 min, max;
        test_assert(!box_spatial_bounds(world, a, NULL, min, max));
        box_spatial_hit_t hit = {0};
        box_spatial_ray_t ray = { .origin = {-10, 0, 0}, .dir = {1, 0, 0} };
        test_assert(box_spatial_ray(world, &ray, &hit));
        test_uint(hit.entity, b);

        ecs_delete(world, a);
        ecs_delete(world, b);
        ecs_progress(world, 0);
    }

    {
        ecs_entity_t a = ecs_new(world);
        ecs_set(world, a, Position, {0, 0, 0});
        ecs_set(world, a, Box, {1, 1, 1});
        ecs_entity_t b = ecs_new(world);
        ecs_add(world, b, DynamicTransform);
        ecs_set(world, b, Position, {3, 0, 0});
        ecs_set(world, b, Box, {1, 1, 1});
        ecs_progress(world, 0);

        ecs_delete(world, a);
        ecs_delete(world, b);
        ecs_vec_t out;
        ecs_vec_init_t(NULL, &out, ecs_entity_t, 0);
        test_int(box_spatial_overlap_box(world, 0, (vec3){-10, -10, -10},
            (vec3){10, 10, 10}, &out), 0);
        ecs_progress(world, 0);
        test_int(box_spatial_overlap_box(world, 0, (vec3){-10, -10, -10},
            (vec3){10, 10, 10}, &out), 0);

        ecs_vec_fini_t(NULL, &out, ecs_entity_t);

        ecs_progress(world, 0);
    }

    {
        ecs_entity_t parent = ecs_new(world);
        ecs_set(world, parent, Position, {0, 0, 0});
        ecs_set(world, parent, Box, {1, 1, 1});
        int32_t i;
        for (i = 0; i < 10; i ++) {
            ecs_entity_t child = ecs_new_w_pair(world, EcsChildOf, parent);
            ecs_set(world, child, Position, {(float)i, 2, 0});
            ecs_set(world, child, Box, {1, 1, 1});
        }

        ecs_progress(world, 0);
        ecs_vec_t out;
        ecs_vec_init_t(NULL, &out, ecs_entity_t, 0);
        test_int(box_spatial_overlap_box(world, 0, (vec3){-20, -20, -20}, (vec3){20, 20, 20},
            &out), 11);

        ecs_delete(world, parent);
        ecs_progress(world, 0);
        ecs_vec_clear(&out);
        test_int(box_spatial_overlap_box(world, 0, (vec3){-20, -20, -20},
            (vec3){20, 20, 20}, &out), 0);

        ecs_vec_fini_t(NULL, &out, ecs_entity_t);

        ecs_progress(world, 0);
    }

    {
        ecs_entity_t prefab = ecs_new_w_id(world, EcsPrefab);
        ecs_set(world, prefab, Position, {0, 0, 0});
        ecs_set(world, prefab, Box, {1, 1, 1});
        ecs_progress(world, 0);

        ecs_vec_t out;
        ecs_vec_init_t(NULL, &out, ecs_entity_t, 0);
        test_int(box_spatial_overlap_sphere(world, 0, (vec3){0, 0, 0}, 1, &out), 0);

        ecs_vec_fini_t(NULL, &out, ecs_entity_t);

        ecs_delete(world, prefab);
        ecs_progress(world, 0);
    }

    {
        ecs_entity_t roots[2];
        int32_t i, r;
        for (r = 0; r < 2; r ++) {
            roots[r] = ecs_new(world);
            ecs_set(world, roots[r], Position, {0, 0, 5.0f * (float)r});
            ecs_add(world, roots[r], DynamicTransform);
            for (i = 0; i < 5; i ++) {
                ecs_entity_t e = r ? ecs_new(world) : ecs_new_w_pair(world, EcsChildOf, roots[r]);
                if (r) {
                    ecs_set(world, e, EcsParent, {roots[r]});
                }

                ecs_set(world, e, Position, {(float)i * 2, 0, 0});
                ecs_set(world, e, Box, {1, 1, 1});
            }
        }

        ecs_progress(world, 0);
        vec3 lo = {-20, -20, -20}, hi = {20, 20, 20};
        ecs_vec_t out, shapes;
        ecs_vec_init_t(NULL, &out, ecs_entity_t, 0);
        ecs_vec_init_t(NULL, &shapes, ecs_entity_t, 0);
        test_int(box_spatial_overlap_box(world, 0, lo, hi, &out), 2);
        for (i = 0; i < ecs_vec_count(&out); i ++) {
            box_spatial_expand_box(world, *ecs_vec_get_t(&out, ecs_entity_t, i), lo, hi, &shapes);
        }

        test_int(ecs_vec_count(&shapes), 10);
        ecs_vec_clear(&out);
        test_int(box_spatial_overlap_box(world, 0, (vec3){-20, -20, 3}, (vec3){20, 20, 20},
            &out), 1);
        test_uint(*ecs_vec_get_t(&out, ecs_entity_t, 0), roots[1]);

        ecs_delete(world, roots[0]);
        ecs_progress(world, 0);
        ecs_vec_clear(&out);
        ecs_vec_clear(&shapes);
        test_int(box_spatial_overlap_box(world, 0, lo, hi, &out), 1);
        test_uint(*ecs_vec_get_t(&out, ecs_entity_t, 0), roots[1]);
        test_int(box_spatial_expand_box(world, roots[1], lo, hi, &shapes), 5);
        ecs_vec_clear(&out);
        test_int(box_spatial_overlap_box(world, 0, (vec3){-20, -20, -20}, (vec3){20, 20, 3},
            &out), 0);

        ecs_delete(world, roots[1]);
        ecs_progress(world, 0);
        ecs_vec_clear(&out);
        test_int(box_spatial_overlap_box(world, 0, lo, hi, &out), 0);

        ecs_vec_fini_t(NULL, &out, ecs_entity_t);
        ecs_vec_fini_t(NULL, &shapes, ecs_entity_t);

        ecs_progress(world, 0);
    }

    ecs_fini(world);
}

void Spatial_scenes(void) {
    // scenes/spatial
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    {
        ecs_entity_t a = ecs_new(world);
        ecs_set(world, a, Scene, {0});
        ecs_entity_t b = ecs_new(world);
        ecs_set(world, b, Scene, {0});
        ecs_entity_t group = ecs_new_w_pair(world, EcsChildOf, a);
        ecs_entity_t e = ecs_new_w_pair(world, EcsChildOf, group);
        ecs_set(world, e, Position, {0, 0, 0});
        ecs_set(world, e, Box, {1, 1, 1});
        ecs_entity_t d = ecs_new_w_pair(world, EcsChildOf, group);
        ecs_add(world, d, DynamicTransform);
        ecs_set(world, d, Position, {2, 0, 0});
        ecs_set(world, d, Box, {1, 1, 1});
        ecs_progress(world, 0);

        ecs_entity_t scene = 0;
        vec3 min, max;
        ecs_vec_t out;
        ecs_vec_init_t(NULL, &out, ecs_entity_t, 0);
        test_assert(box_spatial_bounds(world, e, &scene, min, max));
        test_uint(scene, a);
        test_int(box_spatial_overlap_sphere(world, a, (vec3){1, 0, 0}, 2, &out), 2);
        test_int(box_spatial_overlap_sphere(world, b, (vec3){1, 0, 0}, 2, &out), 0);

        ecs_add_pair(world, group, EcsChildOf, b);
        ecs_progress(world, 0);
        test_assert(box_spatial_bounds(world, e, &scene, min, max));
        test_uint(scene, b);
        ecs_vec_clear(&out);
        test_int(box_spatial_overlap_sphere(world, a, (vec3){1, 0, 0}, 2, &out), 0);
        test_int(box_spatial_overlap_sphere(world, b, (vec3){1, 0, 0}, 2, &out), 2);
        test_int(box_spatial_overlap_sphere(world, 0, (vec3){1, 0, 0}, 2, &out), 0);

        ecs_remove_pair(world, group, EcsChildOf, b);
        ecs_progress(world, 0);
        ecs_vec_clear(&out);
        test_int(box_spatial_overlap_sphere(world, b, (vec3){1, 0, 0}, 2, &out), 0);
        test_int(box_spatial_overlap_sphere(world, 0, (vec3){1, 0, 0}, 2, &out), 2);

        ecs_vec_fini_t(NULL, &out, ecs_entity_t);

        ecs_delete(world, group);
        ecs_delete(world, a);
        ecs_delete(world, b);
        ecs_progress(world, 0);
    }

    {
        ecs_entity_t a = ecs_new(world);
        ecs_set(world, a, Scene, {0});
        ecs_entity_t b = ecs_new(world);
        ecs_set(world, b, Scene, {0});
        ecs_entity_t group = ecs_new_w_parent(world, a, NULL);
        ecs_entity_t e = ecs_new_w_parent(world, group, NULL);
        ecs_set(world, e, Position, {0, 0, 0});
        ecs_set(world, e, Box, {1, 1, 1});
        ecs_progress(world, 0);

        box_spatial_hit_t hit = {0};
        box_spatial_ray_t ray = { .scene = a, .origin = {0, 10, 0}, .dir = {0, -1, 0} };
        test_assert(box_spatial_ray(world, &ray, &hit));
        test_uint(hit.entity, e);

        ecs_set(world, group, EcsParent, {b});
        ecs_progress(world, 0);
        test_assert(!box_spatial_ray(world, &ray, &hit));
        ray.scene = b;
        test_assert(box_spatial_ray(world, &ray, &hit));
        test_uint(hit.entity, e);

        ecs_delete(world, e);
        ecs_delete(world, group);
        ecs_delete(world, a);
        ecs_delete(world, b);
        ecs_progress(world, 0);
    }

    {
        ecs_entity_t group = ecs_new(world);
        ecs_entity_t e = ecs_new_w_pair(world, EcsChildOf, group);
        ecs_set(world, e, Position, {0, 0, 0});
        ecs_set(world, e, Box, {1, 1, 1});
        ecs_progress(world, 0);

        ecs_vec_t out;
        ecs_vec_init_t(NULL, &out, ecs_entity_t, 0);
        test_int(box_spatial_overlap_sphere(world, 0, (vec3){0, 0, 0}, 1, &out), 1);

        ecs_set(world, group, Scene, {0});
        ecs_progress(world, 0);
        ecs_vec_clear(&out);
        test_int(box_spatial_overlap_sphere(world, 0, (vec3){0, 0, 0}, 1, &out), 0);
        test_int(box_spatial_overlap_sphere(world, group, (vec3){0, 0, 0}, 1, &out), 1);

        ecs_remove(world, group, Scene);
        ecs_progress(world, 0);
        ecs_vec_clear(&out);
        test_int(box_spatial_overlap_sphere(world, group, (vec3){0, 0, 0}, 1, &out), 0);
        test_int(box_spatial_overlap_sphere(world, 0, (vec3){0, 0, 0}, 1, &out), 1);

        ecs_vec_fini_t(NULL, &out, ecs_entity_t);

        ecs_delete(world, group);
        ecs_progress(world, 0);
    }

    {
        ecs_entity_t outer = ecs_new(world);
        ecs_set(world, outer, Scene, {0});
        ecs_entity_t inner = ecs_new_w_pair(world, EcsChildOf, outer);
        ecs_set(world, inner, Scene, {0});
        ecs_entity_t a = ecs_new_w_pair(world, EcsChildOf, outer);
        ecs_set(world, a, Position, {0, 0, 0});
        ecs_set(world, a, Box, {1, 1, 1});
        ecs_entity_t b = ecs_new_w_pair(world, EcsChildOf, inner);
        ecs_set(world, b, Position, {0, 0, 0});
        ecs_set(world, b, Box, {1, 1, 1});
        ecs_progress(world, 0);

        box_spatial_hit_t hit = {0};
        box_spatial_ray_t ray = { .scene = outer, .origin = {0, 0, -10}, .dir = {0, 0, 1} };
        ecs_vec_t hits;
        ecs_vec_init_t(NULL, &hits, box_spatial_hit_t, 0);
        test_int(box_spatial_ray_all(world, &ray, &hits), 1);
        test_uint(ecs_vec_get_t(&hits, box_spatial_hit_t, 0)->entity, a);
        ray.scene = inner;
        test_assert(box_spatial_ray(world, &ray, &hit));
        test_uint(hit.entity, b);
        ray.scene = 0;
        test_assert(!box_spatial_ray(world, &ray, &hit));

        ecs_vec_fini_t(NULL, &hits, box_spatial_hit_t);

        ecs_delete(world, outer);
        ecs_progress(world, 0);
    }

    {
        ecs_entity_t a = ecs_new(world);
        ecs_set(world, a, Scene, {0});
        ecs_entity_t e = ecs_new_w_pair(world, EcsChildOf, a);
        ecs_set(world, e, Position, {0, 0, 0});
        ecs_set(world, e, Box, {1, 1, 1});
        ecs_progress(world, 0);

        ecs_delete(world, a);
        ecs_progress(world, 0);
        ecs_vec_t out;
        ecs_vec_init_t(NULL, &out, ecs_entity_t, 0);
        test_int(box_spatial_overlap_sphere(world, a, (vec3){0, 0, 0}, 1, &out), 0);

        ecs_entity_t b = ecs_new(world);
        ecs_set(world, b, Scene, {0});
        ecs_entity_t f = ecs_new_w_pair(world, EcsChildOf, b);
        ecs_set(world, f, Position, {0, 0, 0});
        ecs_set(world, f, Box, {1, 1, 1});
        ecs_progress(world, 0);
        test_int(box_spatial_overlap_sphere(world, b, (vec3){0, 0, 0}, 1, &out), 1);

        ecs_vec_fini_t(NULL, &out, ecs_entity_t);

        ecs_delete(world, b);
        ecs_progress(world, 0);
    }

    {
        ecs_entity_t scenes[3] = { 0, ecs_new(world), ecs_new(world) };
        ecs_entity_t shapes[3];
        int32_t i, j;
        ecs_set(world, scenes[1], Scene, {0});
        ecs_set(world, scenes[2], Scene, {0});
        for (i = 0; i < 3; i ++) {
            shapes[i] = scenes[i] ? ecs_new_w_pair(world, EcsChildOf, scenes[i]) : ecs_new(world);
            if (i == 2) {
                ecs_add(world, shapes[i], DynamicTransform);
            }

            ecs_set(world, shapes[i], Position, {0, 0, 0});
            ecs_set(world, shapes[i], Box, {1, 1, 1});
        }

        ecs_progress(world, 0);
        ecs_vec_t out, hits;
        ecs_vec_init_t(NULL, &out, ecs_entity_t, 0);
        ecs_vec_init_t(NULL, &hits, box_spatial_hit_t, 0);
        for (i = 0; i < 3; i ++) {
            box_spatial_hit_t hit = {0};
            box_spatial_ray_t ray = { .scene = scenes[i], .origin = {0, 0, -10}, .dir = {0, 0, 1} };
            test_assert(box_spatial_ray(world, &ray, &hit));
            test_uint(hit.entity, shapes[i]);
            ecs_vec_clear(&hits);
            test_int(box_spatial_ray_all(world, &ray, &hits), 1);
            test_uint(ecs_vec_get_t(&hits, box_spatial_hit_t, 0)->entity, shapes[i]);
            ecs_vec_clear(&out);
            test_int(box_spatial_overlap_box(world, scenes[i], (vec3){-1, -1, -1}, (vec3){1, 1, 1},
                &out), 1);
            test_uint(*ecs_vec_get_t(&out, ecs_entity_t, 0), shapes[i]);
            ecs_vec_clear(&out);
            test_int(box_spatial_overlap_sphere(world, scenes[i], (vec3){0, 0, 0}, 1, &out), 1);
            test_uint(*ecs_vec_get_t(&out, ecs_entity_t, 0), shapes[i]);
            for (j = 0; j < 3; j ++) {
                ecs_entity_t scene = 0;
                vec3 min, max;
                test_assert(box_spatial_bounds(world, shapes[j], &scene, min, max));
                test_assert((scene == scenes[i]) == (i == j));
            }
        }

        ecs_vec_fini_t(NULL, &out, ecs_entity_t);
        ecs_vec_fini_t(NULL, &hits, box_spatial_hit_t);

        ecs_delete(world, shapes[0]);
        ecs_delete(world, scenes[1]);
        ecs_delete(world, scenes[2]);
        ecs_progress(world, 0);
    }

    ecs_fini(world);
}

void Spatial_queries(void) {
    // scenes/spatial
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    {
        ecs_entity_t far = ecs_new(world);
        ecs_set(world, far, Position, {0, 0, 20});
        ecs_set(world, far, Box, {4, 4, 4});
        ecs_entity_t near = ecs_new(world);
        ecs_set(world, near, Position, {0, 0, 10});
        ecs_set(world, near, Box, {2, 2, 2});
        ecs_entity_t side = ecs_new(world);
        ecs_set(world, side, Position, {5, 0, 5});
        ecs_set(world, side, Box, {1, 1, 1});
        ecs_progress(world, 0);

        box_spatial_hit_t hit = {0};
        box_spatial_ray_t ray = { .origin = {0, 0, 0}, .dir = {0, 0, 1} };
        test_assert(box_spatial_ray(world, &ray, &hit));
        test_uint(hit.entity, near);
        test_flt(hit.distance, 9);

        ray.origin[0] = 1.5f;
        test_assert(box_spatial_ray(world, &ray, &hit));
        test_uint(hit.entity, far);
        test_flt(hit.distance, 18);

        ray.dir[2] = -1;
        test_assert(!box_spatial_ray(world, &ray, &hit));

        ecs_delete(world, far);
        ecs_delete(world, near);
        ecs_delete(world, side);
        ecs_progress(world, 0);
    }

    {
        ecs_entity_t e = ecs_new(world);
        ecs_set(world, e, Position, {10, 0, 0});
        ecs_set(world, e, Box, {2, 2, 2});
        ecs_progress(world, 0);

        box_spatial_hit_t hit = {0};
        box_spatial_ray_t ray = { .origin = {0, 0, 0}, .dir = {1, 0, 0}, .max_distance = 8.5f };
        test_assert(!box_spatial_ray(world, &ray, &hit));
        ray.max_distance = 9.5f;
        test_assert(box_spatial_ray(world, &ray, &hit));
        test_uint(hit.entity, e);

        ecs_delete(world, e);
        ecs_progress(world, 0);
    }

    {
        ecs_entity_t e = ecs_new(world);
        ecs_set(world, e, Position, {0, 0, 0});
        ecs_set(world, e, Box, {2, 2, 2});
        ecs_progress(world, 0);

        box_spatial_hit_t hit = {0};
        box_spatial_ray_t ray = { .origin = {0.5f, 0, 0}, .dir = {0, 1, 0} };
        test_assert(box_spatial_ray(world, &ray, &hit));
        test_uint(hit.entity, e);
        test_flt(hit.distance, 0);

        ecs_delete(world, e);
        ecs_progress(world, 0);
    }

    {
        ecs_entity_t shapes[5];
        int32_t order[5] = { 3, 0, 4, 1, 2 };
        int32_t expect[5] = { 1, 3, 4, 0, 2 };
        int32_t i;
        for (i = 0; i < 5; i ++) {
            shapes[i] = ecs_new(world);
            if (i % 2) {
                ecs_add(world, shapes[i], DynamicTransform);
            }

            ecs_set(world, shapes[i], Position, {0, (float)order[i] * 3, 0});
            ecs_set(world, shapes[i], Box, {1, 1, 1});
        }

        ecs_entity_t off = ecs_new(world);
        ecs_set(world, off, Position, {3, 0, 0});
        ecs_set(world, off, Box, {1, 1, 1});
        ecs_progress(world, 0);

        ecs_vec_t hits;
        ecs_vec_init_t(NULL, &hits, box_spatial_hit_t, 0);
        box_spatial_ray_t ray = { .origin = {0, -10, 0}, .dir = {0, 1, 0} };
        test_int(box_spatial_ray_all(world, &ray, &hits), 5);
        for (i = 0; i < 5; i ++) {
            box_spatial_hit_t *hit = ecs_vec_get_t(&hits, box_spatial_hit_t, i);
            test_uint(hit->entity, shapes[expect[i]]);
            test_flt(hit->distance, 9.5f + (float)i * 3);
        }

        ecs_vec_clear(&hits);
        ray.max_distance = 13;
        test_int(box_spatial_ray_all(world, &ray, &hits), 2);

        ecs_vec_fini_t(NULL, &hits, box_spatial_hit_t);

        ecs_delete(world, shapes[0]);
        ecs_delete(world, shapes[1]);
        ecs_delete(world, shapes[2]);
        ecs_delete(world, shapes[3]);
        ecs_delete(world, shapes[4]);
        ecs_delete(world, off);
        ecs_progress(world, 0);
    }

    {
        ecs_entity_t near = ecs_new(world);
        ecs_set(world, near, Position, {0, 0, 5});
        ecs_set(world, near, Box, {1, 1, 1});
        ecs_entity_t far = ecs_new(world);
        ecs_set(world, far, Position, {0, 0, 10});
        ecs_set(world, far, Box, {1, 1, 1});
        ecs_progress(world, 0);

        box_spatial_hit_t hit = {0};
        box_spatial_ray_t ray = {
            .origin = {0, 0, 0}, .dir = {0, 0, 1}, .filter = reject_entity, .ctx = &near
        };
        test_assert(box_spatial_ray(world, &ray, &hit));
        test_uint(hit.entity, far);
        test_flt(hit.distance, 9.5f);

        ecs_vec_t hits;
        ecs_vec_init_t(NULL, &hits, box_spatial_hit_t, 0);
        test_int(box_spatial_ray_all(world, &ray, &hits), 1);

        ecs_vec_fini_t(NULL, &hits, box_spatial_hit_t);

        ecs_delete(world, near);
        ecs_delete(world, far);
        ecs_progress(world, 0);
    }

    {
        ecs_entity_t shapes[9];
        int32_t i;
        for (i = 0; i < 9; i ++) {
            shapes[i] = ecs_new(world);
            ecs_set(world, shapes[i], Position, {(float)(i % 3) * 4, (float)(i / 3) * 4, 0});
            ecs_set(world, shapes[i], Box, {2, 2, 2});
        }

        ecs_progress(world, 0);
        ecs_vec_t out;
        ecs_vec_init_t(NULL, &out, ecs_entity_t, 0);
        test_int(box_spatial_overlap_box(world, 0, (vec3){0.5f, 0.5f, -1}, (vec3){3.5f, 3.5f, 1},
            &out), 4);
        ecs_entity_t expect[4] = { shapes[0], shapes[1], shapes[3], shapes[4] };
        qsort(expect, 4, sizeof(ecs_entity_t), entity_compare);
        qsort(ecs_vec_first(&out), 4, sizeof(ecs_entity_t), entity_compare);
        for (i = 0; i < 4; i ++) {
            test_uint(*ecs_vec_get_t(&out, ecs_entity_t, i), expect[i]);
        }

        ecs_vec_clear(&out);
        test_int(box_spatial_overlap_sphere(world, 0, (vec3){4, 4, 0}, 2.9f, &out), 1);
        ecs_vec_clear(&out);
        test_int(box_spatial_overlap_sphere(world, 0, (vec3){4, 4, 0}, 3.1f, &out), 5);
        ecs_vec_clear(&out);
        test_int(box_spatial_overlap_sphere(world, 0, (vec3){2, 2, 0}, 1.4f, &out), 0);
        test_int(box_spatial_overlap_sphere(world, 0, (vec3){2, 2, 0}, 1.5f, &out), 4);

        ecs_vec_fini_t(NULL, &out, ecs_entity_t);

        for (i = 0; i < 9; i ++) {
            ecs_delete(world, shapes[i]);
        }
        ecs_progress(world, 0);
    }

    {
        int32_t i;
        for (i = 0; i < 100; i ++) {
            ecs_entity_t e = ecs_new(world);
            ecs_set(world, e, Position, {(float)(i % 10) * 2, (float)(i / 10) * 2, 0});
            ecs_set(world, e, Box, {1, 1, 1});
        }

        ecs_progress(world, 0);
        for (i = 0; i < 10; i ++) {
            ecs_entity_t e = ecs_new(world);
            ecs_set(world, e, Position, {(float)i * 2, 30, 0});
            ecs_set(world, e, Box, {1, 1, 1});
        }

        ecs_progress(world, 0);
        ecs_vec_t out;
        ecs_vec_init_t(NULL, &out, ecs_entity_t, 0);
        test_int(box_spatial_overlap_box(world, 0, (vec3){-1, -1, -1},
            (vec3){100, 100, 1}, &out), 110);
        box_spatial_rebuild(world);
        ecs_vec_clear(&out);
        test_int(box_spatial_overlap_box(world, 0, (vec3){-1, -1, -1},
            (vec3){100, 100, 1}, &out), 110);
        ecs_vec_clear(&out);
        test_int(box_spatial_overlap_box(world, 0, (vec3){-1, 29, -1}, (vec3){5, 31, 1}, &out), 3);

        ecs_vec_fini_t(NULL, &out, ecs_entity_t);

        ecs_delete_with(world, ecs_id(Box));
        ecs_progress(world, 0);
    }

    ecs_fini(world);
}

void Spatial_random_vs_brute_force(void) {
    // scenes/spatial
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    enum { COUNT = 3000, QUERIES = 300 };
    ecs_entity_t scenes[3] = { 0, ecs_new(world), ecs_new(world) };
    ecs_entity_t *shapes = ecs_os_malloc_n(ecs_entity_t, COUNT);
    int32_t *scene_of = ecs_os_malloc_n(int32_t, COUNT);
    vec3 *lo = ecs_os_malloc_n(vec3, COUNT);
    vec3 *hi = ecs_os_malloc_n(vec3, COUNT);
    ecs_entity_t *expect = ecs_os_malloc_n(ecs_entity_t, COUNT);
    int32_t i, q, a;
    ecs_set(world, scenes[1], Scene, {0});
    ecs_set(world, scenes[2], Scene, {0});
    tree_seed = 1234;
    for (i = 0; i < COUNT; i ++) {
        float p[3], s[3];
        for (a = 0; a < 3; a ++) {
            p[a] = tree_random() * 100.0f - 50.0f;
            s[a] = 0.2f + tree_random() * 4.0f;
            lo[i][a] = p[a] - s[a] * 0.5f;
            hi[i][a] = p[a] + s[a] * 0.5f;
        }

        scene_of[i] = (int32_t)(tree_random() * 3);
        shapes[i] = scenes[scene_of[i]] ?
            ecs_new_w_pair(world, EcsChildOf, scenes[scene_of[i]]) : ecs_new(world);
        if (i % 5 == 0) {
            ecs_add(world, shapes[i], DynamicTransform);
        }

        ecs_set(world, shapes[i], Position, {p[0], p[1], p[2]});
        ecs_set(world, shapes[i], Box, {s[0], s[1], s[2]});
    }

    ecs_progress(world, 0);
    ecs_vec_t out, hits;
    ecs_vec_init_t(NULL, &out, ecs_entity_t, 0);
    ecs_vec_init_t(NULL, &hits, box_spatial_hit_t, 0);
    for (q = 0; q < QUERIES; q ++) {
        int32_t sc = q % 3, count = 0, nearest = -1;
        float c[3], h[3], d[3], len = 0, best = FLT_MAX, radius;
        for (a = 0; a < 3; a ++) {
            c[a] = tree_random() * 120.0f - 60.0f;
            h[a] = 0.5f + tree_random() * 10.0f;
            d[a] = tree_random() * 2.0f - 1.0f;
            len += d[a] * d[a];
        }

        len = sqrtf(len);
        for (a = 0; a < 3; a ++) {
            d[a] /= len;
        }

        radius = h[0];
        for (i = 0; i < COUNT; i ++) {
            bool hit = scene_of[i] == sc;
            for (a = 0; a < 3; a ++) {
                hit = hit && lo[i][a] <= c[a] + h[a] && hi[i][a] >= c[a] - h[a];
            }

            if (hit) {
                expect[count ++] = shapes[i];
            }
        }

        ecs_vec_clear(&out);
        test_int(box_spatial_overlap_box(world, scenes[sc], (vec3){c[0] - h[0], c[1] - h[1],
            c[2] - h[2]}, (vec3){c[0] + h[0], c[1] + h[1], c[2] + h[2]}, &out), count);
        qsort(expect, (size_t)count, sizeof(ecs_entity_t), entity_compare);
        qsort(ecs_vec_first(&out), (size_t)count, sizeof(ecs_entity_t), entity_compare);
        for (i = 0; i < count; i ++) {
            test_uint(*ecs_vec_get_t(&out, ecs_entity_t, i), expect[i]);
        }

        count = 0;
        for (i = 0; i < COUNT; i ++) {
            float dist = 0;
            for (a = 0; a < 3; a ++) {
                float v = c[a] < lo[i][a] ? lo[i][a] - c[a] : c[a] > hi[i][a] ? c[a] - hi[i][a] : 0;
                dist += v * v;
            }

            if (scene_of[i] == sc && dist <= radius * radius) {
                expect[count ++] = shapes[i];
            }
        }

        ecs_vec_clear(&out);
        test_int(box_spatial_overlap_sphere(world, scenes[sc], c, radius, &out), count);
        qsort(expect, (size_t)count, sizeof(ecs_entity_t), entity_compare);
        qsort(ecs_vec_first(&out), (size_t)count, sizeof(ecs_entity_t), entity_compare);
        for (i = 0; i < count; i ++) {
            test_uint(*ecs_vec_get_t(&out, ecs_entity_t, i), expect[i]);
        }

        count = 0;
        for (i = 0; i < COUNT; i ++) {
            float t0 = 0, t1 = FLT_MAX;
            bool hit = scene_of[i] == sc;
            for (a = 0; a < 3 && hit; a ++) {
                if (d[a] == 0) {
                    hit = c[a] >= lo[i][a] && c[a] <= hi[i][a];
                } else {
                    float ta = (lo[i][a] - c[a]) / d[a], tb = (hi[i][a] - c[a]) / d[a];
                    t0 = glm_max(t0, glm_min(ta, tb));
                    t1 = glm_min(t1, glm_max(ta, tb));
                    hit = t0 <= t1;
                }
            }

            if (hit) {
                count ++;
                if (t0 < best) {
                    best = t0;
                    nearest = i;
                }
            }
        }

        box_spatial_hit_t result = {0};
        box_spatial_ray_t ray = { .scene = scenes[sc], .origin = {c[0], c[1], c[2]},
            .dir = {d[0], d[1], d[2]} };
        test_bool(box_spatial_ray(world, &ray, &result), nearest >= 0);
        if (nearest >= 0) {
            test_uint(result.entity, shapes[nearest]);
            test_assert(fabsf(result.distance - best) < 1e-3f);
        }

        ecs_vec_clear(&hits);
        test_int(box_spatial_ray_all(world, &ray, &hits), count);
        for (i = 1; i < count; i ++) {
            test_assert(ecs_vec_get_t(&hits, box_spatial_hit_t, i - 1)->distance <=
                ecs_vec_get_t(&hits, box_spatial_hit_t, i)->distance);
        }
    }

    ecs_vec_fini_t(NULL, &out, ecs_entity_t);
    ecs_vec_fini_t(NULL, &hits, box_spatial_hit_t);
    ecs_os_free(shapes);
    ecs_os_free(scene_of);
    ecs_os_free(lo);
    ecs_os_free(hi);
    ecs_os_free(expect);
    ecs_fini(world);
}

void Spatial_random_moves_vs_brute_force(void) {
    // scenes/spatial
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    enum { COUNT = 2000, FRAMES = 12, QUERIES = 60 };
    ecs_entity_t *shapes = ecs_os_malloc_n(ecs_entity_t, COUNT);
    vec3 *pos = ecs_os_malloc_n(vec3, COUNT);
    ecs_entity_t *expect = ecs_os_malloc_n(ecs_entity_t, COUNT);
    int32_t i, f, q, a;
    tree_seed = 4321;
    for (i = 0; i < COUNT; i ++) {
        for (a = 0; a < 3; a ++) {
            pos[i][a] = tree_random() * 100.0f - 50.0f;
        }

        shapes[i] = ecs_new(world);
        if (i % 4 == 0) {
            ecs_add(world, shapes[i], DynamicTransform);
        }

        ecs_set(world, shapes[i], Position, {pos[i][0], pos[i][1], pos[i][2]});
        ecs_set(world, shapes[i], Box, {1, 1, 1});
    }

    ecs_progress(world, 0);
    ecs_vec_t out;
    ecs_vec_init_t(NULL, &out, ecs_entity_t, 0);
    for (f = 0; f < FRAMES; f ++) {
        for (i = 0; i < COUNT; i ++) {
            bool dynamic = i % 4 == 0;
            int32_t r = (int32_t)(tree_random() * 100);
            if (!dynamic && r >= 10) {
                continue;
            }

            if (r < 2) {
                ecs_delete(world, shapes[i]);
                shapes[i] = ecs_new(world);
                if (dynamic) {
                    ecs_add(world, shapes[i], DynamicTransform);
                }

                ecs_set(world, shapes[i], Box, {1, 1, 1});
            }

            for (a = 0; a < 3; a ++) {
                pos[i][a] = r < 5 ? tree_random() * 100.0f - 50.0f :
                    pos[i][a] + tree_random() * 0.6f - 0.3f;
            }

            ecs_set(world, shapes[i], Position, {pos[i][0], pos[i][1], pos[i][2]});
        }

        ecs_progress(world, 0);
        for (q = 0; q < QUERIES; q ++) {
            int32_t count = 0;
            float c[3], h = 1.0f + tree_random() * 8.0f;
            for (a = 0; a < 3; a ++) {
                c[a] = tree_random() * 100.0f - 50.0f;
            }

            for (i = 0; i < COUNT; i ++) {
                bool hit = true;
                for (a = 0; a < 3; a ++) {
                    hit = hit && fabsf(pos[i][a] - c[a]) <= h + 0.5f;
                }

                if (hit) {
                    expect[count ++] = shapes[i];
                }
            }

            ecs_vec_clear(&out);
            test_int(box_spatial_overlap_box(world, 0, (vec3){c[0] - h, c[1] - h, c[2] - h},
                (vec3){c[0] + h, c[1] + h, c[2] + h}, &out), count);
            qsort(expect, (size_t)count, sizeof(ecs_entity_t), entity_compare);
            qsort(ecs_vec_first(&out), (size_t)count, sizeof(ecs_entity_t), entity_compare);
            for (i = 0; i < count; i ++) {
                test_uint(*ecs_vec_get_t(&out, ecs_entity_t, i), expect[i]);
            }
        }
    }

    ecs_vec_fini_t(NULL, &out, ecs_entity_t);
    ecs_os_free(shapes);
    ecs_os_free(pos);
    ecs_os_free(expect);
    ecs_fini(world);
}

void Spatial_dynamic_changes(void) {
    // scenes/spatial_idle_cost
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    {
        ecs_entity_t parent = ecs_new(world);
        ecs_add(world, parent, DynamicTransform);
        ecs_set(world, parent, Position, {0, 0, 0});
        ecs_set(world, parent, Box, {1, 1, 1});
        ecs_entity_t child = ecs_new_w_pair(world, EcsChildOf, parent);
        ecs_set(world, child, Position, {0, 5, 0});
        ecs_set(world, child, Box, {1, 1, 1});
        int32_t i;
        for (i = 0; i < 5; i ++) {
            ecs_progress(world, 0);
        }

        ecs_vec_t out;
        ecs_vec_init_t(NULL, &out, ecs_entity_t, 0);
        test_int(box_spatial_overlap_sphere(world, 0, (vec3){0, 5, 0}, 0.1f, &out), 1);
        test_uint(*ecs_vec_get_t(&out, ecs_entity_t, 0), parent);
        for (i = 0; i < 5; i ++) {
            ecs_progress(world, 0);
        }

        ecs_get_mut(world, parent, Position)->x = 10;
        ecs_progress(world, 0);
        ecs_vec_clear(&out);
        test_int(box_spatial_overlap_sphere(world, 0, (vec3){0, 0, 0}, 0.1f, &out), 0);
        test_int(box_spatial_overlap_sphere(world, 0, (vec3){0, 5, 0}, 0.1f, &out), 0);
        test_int(box_spatial_overlap_sphere(world, 0, (vec3){10, 0, 0}, 0.1f, &out), 1);
        test_uint(*ecs_vec_get_t(&out, ecs_entity_t, 0), parent);
        ecs_vec_clear(&out);
        test_int(box_spatial_overlap_sphere(world, 0, (vec3){10, 5, 0}, 0.1f, &out), 1);
        test_uint(*ecs_vec_get_t(&out, ecs_entity_t, 0), parent);
        vec3 min, max;
        test_assert(box_spatial_bounds(world, child, NULL, min, max));
        test_flt(min[0], 9.5f);
        test_flt(max[1], 5.5f);
        box_spatial_hit_t hit = {0};
        box_spatial_ray_t ray = { .origin = {10, 20, 0}, .dir = {0, -1, 0}, .shapes = true };
        test_assert(box_spatial_ray(world, &ray, &hit));
        test_uint(hit.entity, child);

        ecs_vec_fini_t(NULL, &out, ecs_entity_t);

        ecs_delete(world, parent);
        ecs_progress(world, 0);
    }

    {
        ecs_entity_t e = ecs_new(world);
        ecs_add(world, e, DynamicTransform);
        ecs_set(world, e, Position, {0, 0, 0});
        ecs_set(world, e, Rotation, {0, 0, 0});
        ecs_set(world, e, Box, {1, 1, 4});
        ecs_progress(world, 0);

        vec3 min, max;
        test_assert(box_spatial_bounds(world, e, NULL, min, max));
        test_flt(min[2], -2.0f);
        ecs_get_mut(world, e, Rotation)->y = GLM_PI_2f;
        ecs_progress(world, 0);

        test_assert(box_spatial_bounds(world, e, NULL, min, max));
        test_assert(fabsf(min[0] + 2.0f) < 1e-4f);
        test_assert(fabsf(max[0] - 2.0f) < 1e-4f);
        test_assert(fabsf(min[2] + 0.5f) < 1e-4f);
        ecs_vec_t out;
        ecs_vec_init_t(NULL, &out, ecs_entity_t, 0);
        test_int(box_spatial_overlap_sphere(world, 0, (vec3){1.5f, 0, 0}, 0.1f, &out), 1);
        ecs_vec_clear(&out);
        test_int(box_spatial_overlap_sphere(world, 0, (vec3){0, 0, 1.5f}, 0.1f, &out), 0);

        ecs_vec_fini_t(NULL, &out, ecs_entity_t);

        ecs_delete(world, e);
        ecs_progress(world, 0);
    }

    {
        ecs_entity_t e = ecs_new(world);
        ecs_add(world, e, DynamicTransform);
        ecs_set(world, e, Position, {0, 0, 0});
        ecs_set(world, e, Box, {1, 1, 1});
        ecs_progress(world, 0);

        ecs_remove(world, e, Box);
        ecs_progress(world, 0);
        vec3 min, max;
        test_assert(!box_spatial_bounds(world, e, NULL, min, max));
        ecs_vec_t out;
        ecs_vec_init_t(NULL, &out, ecs_entity_t, 0);
        test_int(box_spatial_overlap_sphere(world, 0, (vec3){0, 0, 0}, 0.1f, &out), 0);

        ecs_get_mut(world, e, Position)->x = 5;
        ecs_progress(world, 0);
        ecs_set(world, e, Box, {1, 1, 1});
        ecs_progress(world, 0);
        test_assert(box_spatial_bounds(world, e, NULL, min, max));
        test_flt(min[0], 4.5f);
        test_int(box_spatial_overlap_sphere(world, 0, (vec3){5, 0, 0}, 0.1f, &out), 1);

        ecs_get_mut(world, e, Position)->x = -5;
        ecs_progress(world, 0);
        ecs_vec_clear(&out);
        test_int(box_spatial_overlap_sphere(world, 0, (vec3){5, 0, 0}, 0.1f, &out), 0);
        test_int(box_spatial_overlap_sphere(world, 0, (vec3){-5, 0, 0}, 0.1f, &out), 1);
        test_uint(*ecs_vec_get_t(&out, ecs_entity_t, 0), e);

        ecs_vec_fini_t(NULL, &out, ecs_entity_t);

        ecs_delete(world, e);
        ecs_progress(world, 0);
    }

    {
        ecs_entity_t e = ecs_new(world);
        ecs_add(world, e, DynamicTransform);
        ecs_set(world, e, Position, {0, 0, 0});
        ecs_set(world, e, Box, {1, 1, 1});
        ecs_progress(world, 0);

        ecs_remove(world, e, DynamicTransform);
        ecs_progress(world, 0);
        ecs_set(world, e, Position, {3, 0, 0});
        ecs_progress(world, 0);
        ecs_vec_t out;
        ecs_vec_init_t(NULL, &out, ecs_entity_t, 0);
        test_int(box_spatial_overlap_sphere(world, 0, (vec3){3, 0, 0}, 0.1f, &out), 1);

        ecs_add(world, e, DynamicTransform);
        ecs_progress(world, 0);
        ecs_get_mut(world, e, Position)->x = 7;
        ecs_progress(world, 0);
        ecs_vec_clear(&out);
        test_int(box_spatial_overlap_sphere(world, 0, (vec3){3, 0, 0}, 0.1f, &out), 0);
        test_int(box_spatial_overlap_sphere(world, 0, (vec3){7, 0, 0}, 0.1f, &out), 1);
        test_uint(*ecs_vec_get_t(&out, ecs_entity_t, 0), e);

        ecs_vec_fini_t(NULL, &out, ecs_entity_t);

        ecs_delete(world, e);
        ecs_progress(world, 0);
    }

    {
        ecs_entity_t e = ecs_new(world);
        ecs_add(world, e, DynamicTransform);
        ecs_set(world, e, Position, {0, 0, 0});
        ecs_set(world, e, Box, {1, 1, 1});
        ecs_progress(world, 0);

        ecs_vec_t out;
        ecs_vec_init_t(NULL, &out, ecs_entity_t, 0);
        float x = 0, step = 3;
        int32_t f;
        for (f = 0; f < 40; f ++) {
            if (f == 20) {
                step = 0;
            } else if (f == 25) {
                step = -3;
            }

            x += step;
            ecs_get_mut(world, e, Position)->x = x;
            ecs_progress(world, 0);
            vec3 min, max;
            test_assert(box_spatial_bounds(world, e, NULL, min, max));
            test_flt(min[0], x - 0.5f);
            test_flt(max[0], x + 0.5f);
            ecs_vec_clear(&out);
            test_int(box_spatial_overlap_sphere(world, 0, (vec3){x, 0, 0}, 0.1f, &out), 1);
            test_int(box_spatial_overlap_sphere(world, 0, (vec3){x + 1.5f, 0, 0}, 0.1f, &out), 0);
            test_int(box_spatial_overlap_sphere(world, 0, (vec3){x - 1.5f, 0, 0}, 0.1f, &out), 0);
            box_spatial_hit_t hit = {0};
            box_spatial_ray_t ray = { .origin = {x + 1.5f, 0, -5}, .dir = {0, 0, 1} };
            test_assert(!box_spatial_ray(world, &ray, &hit));
        }

        ecs_vec_fini_t(NULL, &out, ecs_entity_t);

        ecs_delete(world, e);
        ecs_progress(world, 0);
    }

    {
        ecs_entity_t e = ecs_new(world);
        ecs_add(world, e, DynamicTransform);
        ecs_set(world, e, Position, {0, 0, 0});
        ecs_set(world, e, Box, {1, 1, 1});
        ecs_progress(world, 0);
        ecs_vec_t out;
        ecs_vec_init_t(NULL, &out, ecs_entity_t, 0);
        test_int(box_spatial_overlap_sphere(world, 0, (vec3){1.2f, 0, 0}, 0.1f, &out), 0);

        ecs_set(world, e, Box, {3, 1, 1});
        ecs_progress(world, 0);
        vec3 min, max;
        test_assert(box_spatial_bounds(world, e, NULL, min, max));
        test_flt(min[0], -1.5f);
        test_flt(max[0], 1.5f);
        test_flt(max[2], 0.5f);
        test_int(box_spatial_overlap_sphere(world, 0, (vec3){1.2f, 0, 0}, 0.1f, &out), 1);
        box_spatial_hit_t hit = {0};
        box_spatial_ray_t ray = { .origin = {1.2f, 0, -5}, .dir = {0, 0, 1} };
        test_assert(box_spatial_ray(world, &ray, &hit));
        test_uint(hit.entity, e);
        test_flt(hit.distance, 4.5f);

        ecs_set(world, e, Box, {1, 1, 1});
        ecs_progress(world, 0);
        ecs_vec_clear(&out);
        test_int(box_spatial_overlap_sphere(world, 0, (vec3){1.2f, 0, 0}, 0.1f, &out), 0);
        test_assert(!box_spatial_ray(world, &ray, &hit));

        ecs_vec_fini_t(NULL, &out, ecs_entity_t);

        ecs_delete(world, e);
        ecs_progress(world, 0);
    }

    ecs_fini(world);
}

void Spatial_static_moved(void) {
    // scenes/spatial_lazy_test
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    {
        ecs_entity_t a = ecs_new(world);
        ecs_set(world, a, Position, {0, 0, 0});
        ecs_set(world, a, Box, {1, 1, 1});
        ecs_entity_t b = ecs_new(world);
        ecs_set(world, b, Position, {0, 10, 0});
        ecs_set(world, b, Box, {1, 1, 1});
        ecs_progress(world, 0);

        int32_t i;
        for (i = 1; i <= 4; i ++) {
            ecs_set(world, a, Position, {10.0f * i, 0, 0});
            ecs_set(world, b, Position, {0, 10, 10.0f * i});
            ecs_progress(world, 0);
        }

        ecs_vec_t out;
        ecs_vec_init_t(NULL, &out, ecs_entity_t, 0);
        test_int(box_spatial_overlap_sphere(world, 0, (vec3){0, 0, 0}, 0.1f, &out), 0);
        test_int(box_spatial_overlap_sphere(world, 0, (vec3){10, 0, 0}, 0.1f, &out), 0);
        test_int(box_spatial_overlap_sphere(world, 0, (vec3){0, 10, 0}, 0.1f, &out), 0);
        test_int(box_spatial_overlap_sphere(world, 0, (vec3){40, 0, 0}, 0.1f, &out), 1);
        test_uint(*ecs_vec_get_t(&out, ecs_entity_t, 0), a);
        ecs_vec_clear(&out);
        test_int(box_spatial_overlap_box(
            world, 0, (vec3){-1, 9, 39}, (vec3){1, 11, 41}, &out), 1);
        test_uint(*ecs_vec_get_t(&out, ecs_entity_t, 0), b);

        vec3 min, max;
        test_assert(box_spatial_bounds(world, a, NULL, min, max));
        test_flt(min[0], 39.5f);
        test_flt(max[0], 40.5f);

        box_spatial_hit_t hit = {0};
        box_spatial_ray_t ray = { .origin = {0, 0, 0}, .dir = {1, 0, 0} };
        test_assert(box_spatial_ray(world, &ray, &hit));
        test_uint(hit.entity, a);
        test_flt(hit.distance, 39.5f);

        ray.origin[1] = 10;
        ray.origin[2] = 0;
        ray.dir[0] = 0;
        ray.dir[2] = 1;
        test_assert(box_spatial_ray(world, &ray, &hit));
        test_uint(hit.entity, b);
        test_flt(hit.distance, 39.5f);

        ecs_vec_fini_t(NULL, &out, ecs_entity_t);

        ecs_delete(world, a);
        ecs_delete(world, b);
        ecs_progress(world, 0);
    }

    {
        ecs_entity_t a = ecs_new(world);
        ecs_set(world, a, Position, {0, 0, 0});
        ecs_set(world, a, Box, {1, 1, 1});
        ecs_entity_t b = ecs_new(world);
        ecs_set(world, b, Position, {0, 10, 0});
        ecs_set(world, b, Box, {1, 1, 1});
        ecs_entity_t c = ecs_new(world);
        ecs_set(world, c, Position, {0, 20, 0});
        ecs_set(world, c, Box, {1, 1, 1});
        ecs_progress(world, 0);

        ecs_set(world, a, Position, {10, 0, 0});
        ecs_set(world, b, Position, {10, 10, 0});
        ecs_set(world, c, Position, {10, 20, 0});
        ecs_progress(world, 0);
        ecs_set(world, a, Position, {20, 0, 0});
        ecs_set(world, b, Position, {20, 10, 0});
        ecs_set(world, c, Position, {20, 20, 0});
        ecs_progress(world, 0);
        ecs_remove(world, a, Box);
        ecs_delete(world, b);
        ecs_progress(world, 0);
        ecs_progress(world, 0);

        ecs_vec_t out;
        ecs_vec_init_t(NULL, &out, ecs_entity_t, 0);
        test_int(box_spatial_overlap_box(
            world, 0, (vec3){-100, -100, -100}, (vec3){100, 100, 100}, &out), 1);
        test_uint(*ecs_vec_get_t(&out, ecs_entity_t, 0), c);
        ecs_vec_clear(&out);
        test_int(box_spatial_overlap_sphere(world, 0, (vec3){20, 0, 0}, 0.1f, &out), 0);
        test_int(box_spatial_overlap_sphere(world, 0, (vec3){20, 10, 0}, 0.1f, &out), 0);
        test_int(box_spatial_overlap_sphere(world, 0, (vec3){20, 20, 0}, 0.1f, &out), 1);

        vec3 min, max;
        test_assert(!box_spatial_bounds(world, a, NULL, min, max));

        box_spatial_hit_t hit = {0};
        box_spatial_ray_t ray = { .origin = {0, 0, 0}, .dir = {1, 0, 0} };
        test_assert(!box_spatial_ray(world, &ray, &hit));
        ray.origin[1] = 20;
        test_assert(box_spatial_ray(world, &ray, &hit));
        test_uint(hit.entity, c);

        ecs_vec_fini_t(NULL, &out, ecs_entity_t);

        ecs_delete(world, a);
        ecs_delete(world, c);
        ecs_progress(world, 0);
    }

    {
        ecs_entity_t a = ecs_new(world);
        ecs_set(world, a, Position, {5, 0, 0});
        ecs_set(world, a, Box, {1, 1, 1});
        ecs_entity_t b = ecs_new(world);
        ecs_set(world, b, Position, {-5, 0, 0});
        ecs_set(world, b, Box, {1, 1, 1});
        ecs_progress(world, 0);

        ecs_set(world, a, Position, {50, 0, 0});
        ecs_progress(world, 0);
        ecs_set(world, a, Position, {80, 0, 0});
        ecs_progress(world, 0);
        ecs_set(world, a, Position, {5, 0, 0});
        ecs_progress(world, 0);
        ecs_progress(world, 0);

        ecs_vec_t out;
        ecs_vec_init_t(NULL, &out, ecs_entity_t, 0);
        test_int(box_spatial_overlap_sphere(world, 0, (vec3){5, 0, 0}, 0.1f, &out), 1);
        test_uint(*ecs_vec_get_t(&out, ecs_entity_t, 0), a);
        ecs_vec_clear(&out);
        test_int(box_spatial_overlap_sphere(world, 0, (vec3){50, 0, 0}, 0.1f, &out), 0);
        test_int(box_spatial_overlap_sphere(world, 0, (vec3){80, 0, 0}, 0.1f, &out), 0);
        test_int(box_spatial_overlap_sphere(world, 0, (vec3){-5, 0, 0}, 0.1f, &out), 1);
        test_uint(*ecs_vec_get_t(&out, ecs_entity_t, 0), b);

        vec3 min, max;
        test_assert(box_spatial_bounds(world, a, NULL, min, max));
        test_flt(min[0], 4.5f);
        test_flt(max[0], 5.5f);

        box_spatial_hit_t hit = {0};
        box_spatial_ray_t ray = { .origin = {0, 0, 0}, .dir = {1, 0, 0} };
        test_assert(box_spatial_ray(world, &ray, &hit));
        test_uint(hit.entity, a);
        test_flt(hit.distance, 4.5f);

        ecs_vec_fini_t(NULL, &out, ecs_entity_t);

        ecs_delete(world, a);
        ecs_delete(world, b);
        ecs_progress(world, 0);
    }

    ecs_fini(world);
}

void Spatial_created_in_late_phases(void) {
    // scenes/spatial_late
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t phases[3] = { EcsPostUpdate, EcsPreStore, EcsOnStore };
    ecs_vec_t out;
    ecs_vec_init_t(NULL, &out, ecs_entity_t, 0);
    int32_t i;
    for (i = 0; i < 3; i ++) {
        ecs_entity_t e = 0;
        ecs_entity_t system = ecs_system(world, {
            .phase = phases[i],
            .callback = LateCreate,
            .ctx = &e,
            .immediate = true
        });
        ecs_progress(world, 0);
        ecs_progress(world, 0);
        ecs_progress(world, 0);
        test_assert(e != 0);

        box_spatial_hit_t hit = {0};
        box_spatial_ray_t ray = { .origin = {5, 0, -10}, .dir = {0, 0, 1} };
        test_assert(box_spatial_ray(world, &ray, &hit));
        test_uint(hit.entity, e);
        test_flt(hit.distance, 9.5f);

        ecs_vec_clear(&out);
        test_int(box_spatial_overlap_sphere(world, 0, (vec3){5, 0, 0}, 0.1f, &out), 1);
        test_uint(*ecs_vec_get_t(&out, ecs_entity_t, 0), e);
        ecs_vec_clear(&out);
        test_int(box_spatial_overlap_box(world, 0, (vec3){-1, -1, -1}, (vec3){1, 1, 1}, &out),
            0);

        ecs_delete(world, system);
        ecs_delete(world, e);
        ecs_progress(world, 0);
    }

    ecs_vec_fini_t(NULL, &out, ecs_entity_t);
    ecs_fini(world);
}

void Spatial_moved_in_late_phases(void) {
    // scenes/spatial_late
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t phases[3] = { EcsPostUpdate, EcsPreStore, EcsOnStore };
    ecs_vec_t out;
    ecs_vec_init_t(NULL, &out, ecs_entity_t, 0);
    int32_t i;
    for (i = 0; i < 3; i ++) {
        ecs_entity_t e = ecs_new(world);
        ecs_set(world, e, Position, {0, 0, 0});
        ecs_set(world, e, Box, {1, 1, 1});
        ecs_progress(world, 0);
        ecs_entity_t moving = e;
        ecs_entity_t system = ecs_system(world, {
            .phase = phases[i],
            .callback = LateMove,
            .ctx = &moving,
            .immediate = true
        });
        ecs_progress(world, 0);
        ecs_progress(world, 0);
        ecs_progress(world, 0);
        test_uint(moving, 0);

        box_spatial_hit_t hit = {0};
        box_spatial_ray_t ray = { .origin = {5, 0, -10}, .dir = {0, 0, 1} };
        test_assert(box_spatial_ray(world, &ray, &hit));
        test_uint(hit.entity, e);
        test_flt(hit.distance, 9.5f);

        ecs_vec_clear(&out);
        test_int(box_spatial_overlap_sphere(world, 0, (vec3){5, 0, 0}, 0.1f, &out), 1);
        test_uint(*ecs_vec_get_t(&out, ecs_entity_t, 0), e);
        ecs_vec_clear(&out);
        test_int(box_spatial_overlap_sphere(world, 0, (vec3){0, 0, 0}, 0.1f, &out), 0);

        ecs_delete(world, system);
        ecs_delete(world, e);
        ecs_progress(world, 0);
    }

    for (i = 0; i < 2; i ++) {
        bool manual = i == 1;
        ecs_entity_t parent = ecs_new(world);
        if (manual) {
            ecs_add(world, parent, ManualTransform);
            ecs_set(world, parent, WorldTransform, {.position = {0, 0, 0},
                .basis = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}});
        } else {
            ecs_set(world, parent, Position, {0, 0, 0});
        }

        ecs_entity_t child = ecs_new_w_pair(world, EcsChildOf, parent);
        ecs_set(world, child, Position, {0, 2, 0});
        ecs_set(world, child, Box, {1, 1, 1});
        ecs_progress(world, 0);
        ecs_entity_t moving = parent;
        ecs_entity_t system = ecs_system(world, {
            .phase = EcsPreStore,
            .callback = manual ? LateManualMove : LateMove,
            .ctx = &moving,
            .immediate = true
        });
        ecs_progress(world, 0);
        ecs_progress(world, 0);
        ecs_progress(world, 0);
        test_uint(moving, 0);

        box_spatial_hit_t hit = {0};
        box_spatial_ray_t ray = { .origin = {5, 2, -10}, .dir = {0, 0, 1} };
        test_assert(box_spatial_ray(world, &ray, &hit));
        test_uint(hit.entity, child);
        test_flt(hit.distance, 9.5f);

        ecs_vec_clear(&out);
        test_int(box_spatial_overlap_sphere(world, 0, (vec3){0, 2, 0}, 0.1f, &out), 0);

        ecs_delete(world, system);
        ecs_delete(world, parent);
        ecs_progress(world, 0);
    }

    ecs_vec_fini_t(NULL, &out, ecs_entity_t);
    ecs_fini(world);
}

void Spatial_dynamic_random_moves_vs_brute_force(void) {
    // spatial_perf/dynamic_bounds
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    enum { COUNT = 600, FRAMES = 30, QUERIES = 20 };
    ecs_entity_t *shapes = ecs_os_malloc_n(ecs_entity_t, COUNT);
    vec3 *vel = ecs_os_malloc_n(vec3, COUNT);
    vec3 *min = ecs_os_malloc_n(vec3, COUNT);
    vec3 *max = ecs_os_malloc_n(vec3, COUNT);
    ecs_entity_t *expect = ecs_os_malloc_n(ecs_entity_t, COUNT);
    int32_t i, f, q, a;
    tree_seed = 97;
    for (i = 0; i < COUNT; i ++) {
        bool child = i % 3 == 2;
        float range = child ? 2.0f : 40.0f;
        shapes[i] = child ? ecs_new_w_pair(world, EcsChildOf, shapes[i - 1]) : ecs_new(world);
        if (!child) {
            ecs_add(world, shapes[i], DynamicTransform);
        }

        for (a = 0; a < 3; a ++) {
            vel[i][a] = i % 5 ? tree_random() - 0.5f : 0.0f;
        }

        ecs_set(world, shapes[i], Position, {
            (tree_random() * 2.0f - 1.0f) * range,
            (tree_random() * 2.0f - 1.0f) * range,
            (tree_random() * 2.0f - 1.0f) * range});
        ecs_set(world, shapes[i], Rotation, {0, 0, 0});
        ecs_set(world, shapes[i], Scale, {1, 1, 1});
        ecs_set(world, shapes[i], Box, {0.5f + tree_random(),
            0.5f + tree_random(), 0.5f + tree_random()});
    }

    ecs_progress(world, 0);
    ecs_vec_t out, movers;
    ecs_vec_init_t(NULL, &out, ecs_entity_t, 0);
    ecs_vec_init_t(NULL, &movers, ecs_entity_t, 0);
    for (f = 0; f < FRAMES; f ++) {
        for (i = 0; i < COUNT; i ++) {
            int32_t r = (int32_t)(tree_random() * 100);
            Position *p = ecs_get_mut(world, shapes[i], Position);
            if (r < 3) {
                p->x = tree_random() * 80.0f - 40.0f;
            } else if (r < 8) {
                glm_vec3_zero(vel[i]);
            } else if (r < 13) {
                glm_vec3_negate(vel[i]);
            } else if (r < 18) {
                Rotation *rot = ecs_get_mut(world, shapes[i], Rotation);
                rot->x += 0.3f;
                rot->y += 0.7f;
            } else if (r < 21) {
                ecs_get_mut(world, shapes[i], Scale)->x = 0.5f + tree_random();
            }

            p->x += vel[i][0];
            p->y += vel[i][1];
            p->z += vel[i][2];
            ecs_modified(world, shapes[i], Position);
            ecs_modified(world, shapes[i], Rotation);
            ecs_modified(world, shapes[i], Scale);
        }

        ecs_progress(world, 0);
        for (i = 0; i < COUNT; i ++) {
            WorldTransform t_buf;
            const WorldTransform *t = box_transform_world(world, shapes[i], &t_buf);
            const Box *b = ecs_get(world, shapes[i], Box);
            vec3 got_min, got_max;
            for (a = 0; a < 3; a ++) {
                float e = (fabsf(t->basis[0][a]) * b->x + fabsf(t->basis[1][a]) * b->y +
                    fabsf(t->basis[2][a]) * b->z) * 0.5f;
                min[i][a] = (float)t->position[a] - e;
                max[i][a] = (float)t->position[a] + e;
            }

            test_assert(box_spatial_bounds(world, shapes[i], NULL, got_min, got_max));
            for (a = 0; a < 3; a ++) {
                test_assert(fabsf(got_min[a] - min[i][a]) < 1e-3f);
                test_assert(fabsf(got_max[a] - max[i][a]) < 1e-3f);
            }
        }

        for (q = 0; q < QUERIES; q ++) {
            int32_t count = 0;
            float c[3], h = 2.0f + tree_random() * 8.0f;
            for (a = 0; a < 3; a ++) {
                c[a] = tree_random() * 90.0f - 45.0f;
            }

            for (i = 0; i < COUNT; i ++) {
                bool hit = true;
                for (a = 0; a < 3; a ++) {
                    hit = hit && min[i][a] <= c[a] + h && max[i][a] >= c[a] - h;
                }

                if (hit) {
                    expect[count ++] = shapes[i];
                }
            }

            vec3 lo = {c[0] - h, c[1] - h, c[2] - h}, hi = {c[0] + h, c[1] + h, c[2] + h};
            ecs_vec_clear(&movers);
            ecs_vec_clear(&out);
            box_spatial_overlap_box(world, 0, lo, hi, &movers);
            for (i = 0; i < ecs_vec_count(&movers); i ++) {
                box_spatial_expand_box(world, *ecs_vec_get_t(&movers, ecs_entity_t, i),
                    lo, hi, &out);
            }

            test_int(ecs_vec_count(&out), count);
            qsort(expect, (size_t)count, sizeof(ecs_entity_t), entity_compare);
            qsort(ecs_vec_first(&out), (size_t)count, sizeof(ecs_entity_t), entity_compare);
            for (i = 0; i < count; i ++) {
                test_uint(*ecs_vec_get_t(&out, ecs_entity_t, i), expect[i]);
            }
        }
    }

    ecs_vec_fini_t(NULL, &out, ecs_entity_t);
    ecs_vec_fini_t(NULL, &movers, ecs_entity_t);
    ecs_os_free(shapes);
    ecs_os_free(vel);
    ecs_os_free(min);
    ecs_os_free(max);
    ecs_os_free(expect);
    ecs_fini(world);
}

void Spatial_dynamic_moved_without_queries(void) {
    // spatial_perf/dynamic_bounds
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    enum { COUNT = 300, ROUNDS = 6, FRAMES = 5, QUERIES = 20 };
    ecs_entity_t *shapes = ecs_os_malloc_n(ecs_entity_t, COUNT);
    vec3 *start = ecs_os_malloc_n(vec3, COUNT);
    vec3 *min = ecs_os_malloc_n(vec3, COUNT);
    vec3 *max = ecs_os_malloc_n(vec3, COUNT);
    ecs_entity_t *expect = ecs_os_malloc_n(ecs_entity_t, COUNT);
    int32_t i, r, f, q, a;
    tree_seed = 31;
    for (i = 0; i < COUNT; i ++) {
        for (a = 0; a < 3; a ++) {
            start[i][a] = tree_random() * 60.0f - 30.0f;
        }

        shapes[i] = ecs_new(world);
        ecs_add(world, shapes[i], DynamicTransform);
        ecs_set(world, shapes[i], Position, {start[i][0], start[i][1], start[i][2]});
        ecs_set(world, shapes[i], Rotation, {0, 0, 0});
        ecs_set(world, shapes[i], Box, {1, 2, 0.5f});
    }

    ecs_progress(world, 0);
    ecs_vec_t out;
    ecs_vec_init_t(NULL, &out, ecs_entity_t, 0);
    for (r = 0; r < ROUNDS; r ++) {
        for (f = 0; f < FRAMES; f ++) {
            for (i = 0; i < COUNT; i ++) {
                Position *p = ecs_get_mut(world, shapes[i], Position);
                Rotation *rot = ecs_get_mut(world, shapes[i], Rotation);
                int32_t kind = (i + r) % 5;
                if (kind == 0 && f == FRAMES - 1) {
                    *p = (Position){start[i][0], start[i][1], start[i][2]};
                    *rot = (Rotation){0, 0, 0};
                } else if (kind == 0) {
                    p->x += 0.4f;
                    rot->y += 0.5f;
                } else if (kind == 1 && f == 0) {
                    p->z += 30.0f;
                } else if (kind == 2 && f < 2) {
                    rot->x += 0.4f;
                } else if (kind == 3 && f < 2) {
                    p->y += 0.3f;
                }
            }

            ecs_progress(world, 0);
        }

        for (i = 0; i < COUNT; i ++) {
            const WorldTransform *t = ecs_get(world, shapes[i], WorldTransform);
            vec3 got_min, got_max;
            for (a = 0; a < 3; a ++) {
                float e = (fabsf(t->basis[0][a]) * 1.0f + fabsf(t->basis[1][a]) * 2.0f +
                    fabsf(t->basis[2][a]) * 0.5f) * 0.5f;
                min[i][a] = (float)t->position[a] - e;
                max[i][a] = (float)t->position[a] + e;
            }

            test_assert(box_spatial_bounds(world, shapes[i], NULL, got_min, got_max));
            for (a = 0; a < 3; a ++) {
                test_assert(fabsf(got_min[a] - min[i][a]) < 1e-3f);
                test_assert(fabsf(got_max[a] - max[i][a]) < 1e-3f);
            }
        }

        for (q = 0; q < QUERIES; q ++) {
            int32_t count = 0;
            float c[3], h = 2.0f + tree_random() * 6.0f;
            for (a = 0; a < 3; a ++) {
                c[a] = tree_random() * 70.0f - 35.0f;
            }

            for (i = 0; i < COUNT; i ++) {
                bool hit = true;
                for (a = 0; a < 3; a ++) {
                    hit = hit && min[i][a] <= c[a] + h && max[i][a] >= c[a] - h;
                }

                if (hit) {
                    expect[count ++] = shapes[i];
                }
            }

            ecs_vec_clear(&out);
            test_int(box_spatial_overlap_box(world, 0, (vec3){c[0] - h, c[1] - h, c[2] - h},
                (vec3){c[0] + h, c[1] + h, c[2] + h}, &out), count);
            qsort(expect, (size_t)count, sizeof(ecs_entity_t), entity_compare);
            qsort(ecs_vec_first(&out), (size_t)count, sizeof(ecs_entity_t), entity_compare);
            for (i = 0; i < count; i ++) {
                test_uint(*ecs_vec_get_t(&out, ecs_entity_t, i), expect[i]);
            }
        }
    }

    ecs_vec_fini_t(NULL, &out, ecs_entity_t);
    ecs_os_free(shapes);
    ecs_os_free(start);
    ecs_os_free(min);
    ecs_os_free(max);
    ecs_os_free(expect);
    ecs_fini(world);
}

void Spatial_dynamic_placed_by_queries(void) {
    // spatial_perf/picking_cost
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    {
        ecs_entity_t e = ecs_new(world);
        ecs_add(world, e, DynamicTransform);
        ecs_set(world, e, Position, {0, 0, 0});
        ecs_set(world, e, Box, {1, 1, 1});
        ECS_SYSTEM(world, RayInPreUpdate, EcsPreUpdate, 0);
        ecs_progress(world, 0);
        ecs_progress(world, 0);

        int32_t i;
        for (i = 1; i <= 10; i ++) {
            ecs_set(world, e, Position, {0, 0, (float)i * 0.25f});
            ecs_progress(world, 0);

            test_flt(ray_distance, 4.5f + (float)(i - 1) * 0.25f);
            vec3 min, max;
            test_assert(box_spatial_bounds(world, e, NULL, min, max));
            test_flt(min[2], (float)i * 0.25f - 0.5f);
        }

        ecs_delete(world, e);
        ecs_delete(world, ecs_id(RayInPreUpdate));
        ecs_progress(world, 0);
    }

    {
        ecs_entity_t e = ecs_new(world);
        ecs_add(world, e, DynamicTransform);
        ecs_set(world, e, Position, {0, 0, 0});
        ecs_set(world, e, Box, {1, 1, 1});
        ecs_progress(world, 0);

        vec3 min, max;
        test_assert(box_spatial_bounds(world, e, NULL, min, max));
        ecs_set(world, e, Position, {2, 0, 0});
        ecs_progress(world, 0);

        ecs_set(world, e, Position, {4, 0, 0});
        ecs_progress(world, 0);
        test_assert(box_spatial_bounds(world, e, NULL, min, max));
        test_flt(min[0], 3.5f);

        ecs_set(world, e, Position, {6, 0, 0});
        ecs_progress(world, 0);
        ecs_set(world, e, Position, {8, 0, 0});
        ecs_progress(world, 0);
        ecs_set(world, e, Position, {10, 0, 0});
        ecs_progress(world, 0);
        ecs_vec_t out;
        ecs_vec_init_t(NULL, &out, ecs_entity_t, 0);
        test_int(box_spatial_overlap_sphere(world, 0, (vec3){10, 0, 0}, 0.1f, &out), 1);
        ecs_vec_clear(&out);
        test_int(box_spatial_overlap_sphere(world, 0, (vec3){4, 0, 0}, 0.1f, &out), 0);
        ecs_vec_fini_t(NULL, &out, ecs_entity_t);

        ecs_delete(world, e);
        ecs_progress(world, 0);
    }

    ecs_fini(world);
}

void Spatial_movers(void) {
    // spatial/movers
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    {
        ecs_entity_t mover = ecs_new(world);
        ecs_set(world, mover, Position, {0, 0, 0});
        ecs_add(world, mover, DynamicTransform);
        ecs_entity_t a = ecs_new_w_pair(world, EcsChildOf, mover);
        ecs_set(world, a, Position, {-2, 0, 0});
        ecs_set(world, a, Box, {1, 1, 1});
        ecs_entity_t b = ecs_new_w_pair(world, EcsChildOf, mover);
        ecs_set(world, b, Position, {2, 0, 0});
        ecs_set(world, b, Box, {1, 1, 1});
        ecs_entity_t c = ecs_new_w_pair(world, EcsChildOf, b);
        ecs_set(world, c, Position, {0, 2, 0});
        ecs_set(world, c, Box, {1, 1, 1});
        ecs_progress(world, 0);


        ecs_vec_t out;
        ecs_vec_init_t(NULL, &out, ecs_entity_t, 0);
        test_int(box_spatial_overlap_box(world, 0, (vec3){-10, -10, -10},
            (vec3){10, 10, 10}, &out), 1);
        test_uint(*ecs_vec_get_t(&out, ecs_entity_t, 0), mover);

        vec3 min, max;
        test_assert(box_spatial_bounds(world, mover, NULL, min, max));
        test_flt(min[0], -2.5f);
        test_flt(max[0], 2.5f);
        test_flt(min[1], -0.5f);
        test_flt(max[1], 2.5f);
        test_assert(box_spatial_bounds(world, c, NULL, min, max));
        test_flt(min[0], 1.5f);
        test_flt(min[1], 1.5f);

        ecs_vec_fini_t(NULL, &out, ecs_entity_t);

        ecs_delete(world, mover);
        ecs_progress(world, 0);
    }

    {
        ecs_entity_t mover = ecs_new(world);
        ecs_set(world, mover, Position, {0, 0, 0});
        ecs_add(world, mover, DynamicTransform);
        ecs_entity_t a = ecs_new_w_pair(world, EcsChildOf, mover);
        ecs_set(world, a, Position, {-4, 0, 0});
        ecs_set(world, a, Box, {1, 1, 1});
        ecs_entity_t b = ecs_new_w_pair(world, EcsChildOf, mover);
        ecs_set(world, b, Position, {4, 0, 0});
        ecs_set(world, b, Box, {1, 1, 1});
        ecs_progress(world, 0);

        box_spatial_hit_t hit = {0};
        box_spatial_ray_t ray = { .origin = {4, 0, -10}, .dir = {0, 0, 1} };
        test_assert(box_spatial_ray(world, &ray, &hit));
        test_uint(hit.entity, mover);
        ray.shapes = true;
        test_assert(box_spatial_ray(world, &ray, &hit));
        test_uint(hit.entity, b);
        test_flt(hit.distance, 9.5f);

        box_spatial_ray_t gap = { .origin = {0, 0, -10}, .dir = {0, 0, 1} };
        test_assert(box_spatial_ray(world, &gap, &hit));
        test_uint(hit.entity, mover);
        gap.shapes = true;
        test_assert(!box_spatial_ray(world, &gap, &hit));

        ecs_vec_t hits;
        ecs_vec_init_t(NULL, &hits, box_spatial_hit_t, 0);
        box_spatial_ray_t across = { .origin = {-10, 0, 0}, .dir = {1, 0, 0}, .shapes = true };
        test_int(box_spatial_ray_all(world, &across, &hits), 2);
        test_uint(ecs_vec_get_t(&hits, box_spatial_hit_t, 0)->entity, a);
        test_uint(ecs_vec_get_t(&hits, box_spatial_hit_t, 1)->entity, b);

        ecs_vec_fini_t(NULL, &hits, box_spatial_hit_t);

        ecs_delete(world, mover);
        ecs_progress(world, 0);
    }

    {
        ecs_entity_t mover = ecs_new(world);
        ecs_set(world, mover, Position, {0, 0, 0});
        ecs_set(world, mover, AngularVelocity, {0, 1, 0});
        int32_t i;
        for (i = 0; i < 20; i ++) {
            ecs_entity_t e = ecs_new_w_pair(world, EcsChildOf, mover);
            ecs_set(world, e, Position, {cosf((float)i) * 5, 0, sinf((float)i) * 5});
            ecs_set(world, e, Box, {0.5f, 0.5f, 0.5f});
        }

        ecs_progress(world, 0.1f);
        vec3 min, max;
        for (i = 0; i < 5; i ++) {
            box_spatial_static_bounds(world, 0, min, max);
            ecs_progress(world, 0.1f);
        }

        ecs_iter_t it = ecs_children(world, mover);
        test_assert(ecs_children_next(&it));
        ecs_entity_t e = it.entities[0];
        ecs_iter_fini(&it);
        WorldTransform t_buf;
        const WorldTransform *t = box_transform_world(world, e, &t_buf);
        box_spatial_hit_t hit = {0};
        box_spatial_ray_t ray = {
            .origin = {t->position[0], 10, t->position[2]}, .dir = {0, -1, 0}, .shapes = true };
        test_assert(box_spatial_ray(world, &ray, &hit));
        test_uint(hit.entity, e);

        ecs_delete(world, mover);
        ecs_progress(world, 0);
    }

    {
        ecs_entity_t mover = ecs_new(world);
        ecs_set(world, mover, Position, {0, 0, 0});
        ecs_add(world, mover, DynamicTransform);
        ecs_entity_t arm = ecs_new_w_pair(world, EcsChildOf, mover);
        ecs_set(world, arm, Position, {0, 0, 0});
        ecs_entity_t hand = ecs_new_w_pair(world, EcsChildOf, arm);
        ecs_set(world, hand, Position, {1, 0, 0});
        ecs_set(world, hand, Box, {1, 1, 1});
        ecs_progress(world, 0);

        vec3 min, max;
        test_assert(box_spatial_bounds(world, mover, NULL, min, max));
        test_flt(max[0], 1.5f);

        ecs_set(world, arm, Position, {5, 0, 0});
        ecs_progress(world, 0);
        test_assert(box_spatial_bounds(world, mover, NULL, min, max));
        test_flt(min[0], 5.5f);
        test_flt(max[0], 6.5f);

        ecs_set(world, hand, Box, {3, 1, 1});
        ecs_progress(world, 0);
        test_assert(box_spatial_bounds(world, mover, NULL, min, max));
        test_flt(min[0], 4.5f);
        test_flt(max[0], 7.5f);

        ecs_vec_t out;
        ecs_vec_init_t(NULL, &out, ecs_entity_t, 0);
        test_int(box_spatial_overlap_sphere(world, 0, (vec3){6, 0, 0}, 0.1f, &out), 1);
        test_uint(*ecs_vec_get_t(&out, ecs_entity_t, 0), mover);
        test_int(box_spatial_overlap_sphere(world, 0, (vec3){1, 0, 0}, 0.1f, &out), 0);

        ecs_vec_fini_t(NULL, &out, ecs_entity_t);

        ecs_delete(world, mover);
        ecs_progress(world, 0);
    }

    {
        ecs_entity_t mover = ecs_new(world);
        ecs_set(world, mover, Position, {0, 0, 0});
        ecs_add(world, mover, DynamicTransform);
        ecs_entity_t a = ecs_new_w_pair(world, EcsChildOf, mover);
        ecs_set(world, a, Position, {-4, 0, 0});
        ecs_set(world, a, Box, {1, 1, 1});
        ecs_entity_t b = ecs_new_w_pair(world, EcsChildOf, mover);
        ecs_set(world, b, Position, {4, 0, 0});
        ecs_set(world, b, Box, {1, 1, 1});
        ecs_entity_t still = ecs_new(world);
        ecs_set(world, still, Position, {4, 0, 3});
        ecs_set(world, still, Box, {1, 1, 1});
        ecs_progress(world, 0);

        vec3 lo = {3, -1, -1}, hi = {5, 1, 4};
        ecs_vec_t hits, out;
        ecs_vec_init_t(NULL, &hits, ecs_entity_t, 0);
        ecs_vec_init_t(NULL, &out, ecs_entity_t, 0);
        test_int(box_spatial_overlap_box(world, 0, lo, hi, &hits), 2);
        int32_t i;
        for (i = 0; i < ecs_vec_count(&hits); i ++) {
            box_spatial_expand_box(world, *ecs_vec_get_t(&hits, ecs_entity_t, i), lo, hi, &out);
        }

        test_int(ecs_vec_count(&out), 2);
        ecs_entity_t e0 = *ecs_vec_get_t(&out, ecs_entity_t, 0);
        ecs_entity_t e1 = *ecs_vec_get_t(&out, ecs_entity_t, 1);
        test_assert((e0 == b && e1 == still) || (e0 == still && e1 == b));
        test_assert(e0 != a && e1 != a);

        ecs_vec_fini_t(NULL, &hits, ecs_entity_t);
        ecs_vec_fini_t(NULL, &out, ecs_entity_t);

        ecs_delete(world, mover);
        ecs_delete(world, still);
        ecs_progress(world, 0);
    }

    {
        ecs_entity_t parent = ecs_new(world);
        ecs_set(world, parent, Position, {0, 0, 0});
        ecs_entity_t a = ecs_new_w_pair(world, EcsChildOf, parent);
        ecs_set(world, a, Position, {-2, 0, 0});
        ecs_set(world, a, Box, {1, 1, 1});
        ecs_entity_t b = ecs_new_w_pair(world, EcsChildOf, parent);
        ecs_set(world, b, Position, {2, 0, 0});
        ecs_set(world, b, Box, {1, 1, 1});
        ecs_progress(world, 0);


        ecs_add(world, parent, DynamicTransform);
        ecs_progress(world, 0);
        ecs_vec_t out;
        ecs_vec_init_t(NULL, &out, ecs_entity_t, 0);
        test_int(box_spatial_overlap_box(world, 0, (vec3){-10, -10, -10},
            (vec3){10, 10, 10}, &out), 1);
        test_uint(*ecs_vec_get_t(&out, ecs_entity_t, 0), parent);

        ecs_add(world, b, DynamicTransform);
        ecs_progress(world, 0);
        ecs_vec_clear(&out);
        test_int(box_spatial_overlap_sphere(world, 0, (vec3){2, 0, 0}, 0.1f, &out), 1);
        test_uint(*ecs_vec_get_t(&out, ecs_entity_t, 0), b);

        ecs_remove(world, parent, DynamicTransform);
        ecs_remove(world, b, DynamicTransform);
        ecs_progress(world, 0);
        ecs_vec_clear(&out);
        test_int(box_spatial_overlap_box(world, 0, (vec3){-10, -10, -10},
            (vec3){10, 10, 10}, &out), 2);

        ecs_vec_fini_t(NULL, &out, ecs_entity_t);

        ecs_delete(world, parent);
        ecs_progress(world, 0);
    }

    {
        ecs_entity_t ring = ecs_new(world);
        ecs_set(world, ring, Position, {0, 0, 0});
        ecs_set(world, ring, AngularVelocity, {0, 1, 0});
        ecs_entity_t hull = ecs_new_w_pair(world, EcsChildOf, ring);
        ecs_set(world, hull, Position, {5, 0, 0});
        ecs_set(world, hull, Box, {1, 1, 1});
        ecs_entity_t car = ecs_new_w_pair(world, EcsChildOf, ring);
        ecs_set(world, car, Position, {0, 0, 5});
        ecs_set(world, car, Velocity, {0, 1, 0});
        ecs_entity_t cab = ecs_new_w_pair(world, EcsChildOf, car);
        ecs_set(world, cab, Position, {0, 0, 0});
        ecs_set(world, cab, Box, {1, 1, 1});
        ecs_progress(world, 0.1f);
        ecs_progress(world, 0.1f);


        WorldTransform t_buf;
        const WorldTransform *t = box_transform_world(world, cab, &t_buf);
        box_spatial_hit_t hit = {0};
        box_spatial_ray_t ray = { .origin = {t->position[0], t->position[1] + 10, t->position[2]},
            .dir = {0, -1, 0} };
        test_assert(box_spatial_ray(world, &ray, &hit));
        test_uint(hit.entity, car);
        ray.shapes = true;
        test_assert(box_spatial_ray(world, &ray, &hit));
        test_uint(hit.entity, cab);

        ecs_delete(world, ring);
        ecs_progress(world, 0);
    }

    {
        ecs_entity_t wall = ecs_new(world);
        ecs_set(world, wall, Position, {0, 0, 0});
        ecs_set(world, wall, Box, {1, 1, 1});
        ecs_progress(world, 0);
        ecs_progress(world, 0);

        /* Without movers nothing overlaps, static shapes do not count and nothing is placed */
        test_bool(box_spatial_movers_overlap_box(world, 0, (vec3){-1, -1, -1}, (vec3){1, 1, 1}),
            false);
        ecs_progress(world, 0);
        ecs_set(world, wall, Position, {0, 0, 0});
        ecs_progress(world, 0);
        ecs_entity_t scene = ecs_new(world);
        ecs_set(world, scene, Scene, {0});
        test_bool(box_spatial_movers_overlap_box(world, scene, (vec3){-1, -1, -1},
            (vec3){1, 1, 1}), false);

        ecs_entity_t mover = ecs_new(world);
        ecs_add(world, mover, DynamicTransform);
        ecs_set(world, mover, Position, {10, 0, 0});
        ecs_set(world, mover, Box, {1, 1, 1});
        ecs_progress(world, 0);
        test_bool(box_spatial_movers_overlap_box(world, 0, (vec3){9, -1, -1}, (vec3){11, 1, 1}),
            true);
        test_bool(box_spatial_movers_overlap_box(world, 0, (vec3){-1, -1, -1}, (vec3){1, 1, 1}),
            false);
        test_bool(box_spatial_movers_overlap_box(world, scene, (vec3){9, -1, -1},
            (vec3){11, 1, 1}), false);

        /* The mover is placed where it moved to before the box is tested */
        ecs_set(world, mover, Position, {30, 0, 0});
        ecs_progress(world, 0);
        test_bool(box_spatial_movers_overlap_box(world, 0, (vec3){29, -1, -1}, (vec3){31, 1, 1}),
            true);
        test_bool(box_spatial_movers_overlap_box(world, 0, (vec3){9, -1, -1}, (vec3){11, 1, 1}),
            false);

        /* A disabled mover does not count */
        ecs_enable(world, mover, false);
        test_bool(box_spatial_movers_overlap_box(world, 0, (vec3){29, -1, -1}, (vec3){31, 1, 1}),
            false);
        ecs_enable(world, mover, true);
        test_bool(box_spatial_movers_overlap_box(world, 0, (vec3){29, -1, -1}, (vec3){31, 1, 1}),
            true);

        ecs_delete(world, mover);
        ecs_progress(world, 0);
        test_bool(box_spatial_movers_overlap_box(world, 0, (vec3){29, -1, -1}, (vec3){31, 1, 1}),
            false);

        ecs_delete(world, wall);
        ecs_delete(world, scene);
        ecs_progress(world, 0);
    }

    ecs_fini(world);
}

void Spatial_mover_child_picked(void) {
    // spatial/movers
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 20});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f, .far_ = 100});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera});
    ecs_entity_t back = ecs_new(world);
    ecs_set(world, back, Position, {0, 0, -5});
    ecs_set(world, back, Box, {100, 100, 1});
    ecs_add(world, back, Interactive);

    ecs_entity_t mover = ecs_new(world);
    ecs_set(world, mover, Position, {0, 0, 0});
    ecs_add(world, mover, DynamicTransform);
    ecs_entity_t left = ecs_new_w_pair(world, EcsChildOf, mover);
    ecs_set(world, left, Position, {-6, 0, 0});
    ecs_set(world, left, Box, {2, 2, 2});
    ecs_entity_t right = ecs_new_w_pair(world, EcsChildOf, mover);
    ecs_set(world, right, Position, {6, 0, 0});
    ecs_set(world, right, Box, {2, 2, 2});
    ecs_add(world, right, Interactive);

    box_input_mouse_move(world, 640, 360, false);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    const PickStatus *status = ecs_singleton_get(world, PickStatus);
    test_uint(status->hit, back);
    test_uint(status->target, back);

    ecs_set(world, mover, Position, {-6, 0, 0});
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    status = ecs_singleton_get(world, PickStatus);
    test_uint(status->hit, right);
    test_uint(status->target, right);
    test_assert(ecs_has(world, right, Hovered));

    ecs_fini(world);
}

void Spatial_mover_tree(void) {
    // spatial/mover_tree
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    {
        ecs_entity_t shapes[100];
        tree_seed = 1;
        ecs_entity_t mover = tree_mover(world, 10, shapes);
        ecs_set(world, mover, Rotation, {0.3f, 0.7f, 0.2f});
        ecs_progress(world, 0);
        tree_check(world, mover, shapes, 100);

        ecs_set(world, mover, Rotation, {-0.5f, 1.9f, 0.1f});
        ecs_set(world, mover, Position, {-4, 2, 7});
        ecs_progress(world, 0);
        tree_check(world, mover, shapes, 100);

        ecs_delete(world, mover);
        ecs_progress(world, 0);
    }

    {
        ecs_entity_t shapes[144];
        tree_seed = 2;
        ecs_entity_t mover = tree_mover(world, 12, shapes);
        ecs_set(world, mover, Rotation, {0.2f, -0.6f, 0.4f});
        ecs_set(world, mover, Scale, {2, 0.5f, 1.5f});
        ecs_progress(world, 0);
        tree_check(world, mover, shapes, 144);

        ecs_set(world, mover, Scale, {0.25f, 3, 1});
        ecs_progress(world, 0);
        tree_check(world, mover, shapes, 144);

        ecs_delete(world, mover);
        ecs_progress(world, 0);
    }

    {
        ecs_entity_t mover = ecs_new(world);
        ecs_set(world, mover, Position, {0, 0, 0});
        ecs_add(world, mover, DynamicTransform);
        ecs_entity_t row[64];
        int32_t i;
        for (i = 0; i < 64; i ++) {
            row[i] = ecs_new_w_pair(world, EcsChildOf, mover);
            ecs_set(world, row[i], Position, {(float)i * 2, 0, 0});
            ecs_set(world, row[i], Box, {1, 1, 1});
        }

        ecs_progress(world, 0);

        int32_t calls = 0;
        box_spatial_hit_t hit = {0};
        box_spatial_ray_t ray = { .origin = {-10, 0, 0}, .dir = {1, 0, 0}, .shapes = true,
            .filter = count_filter, .ctx = &calls };
        test_assert(box_spatial_ray(world, &ray, &hit));
        test_uint(hit.entity, row[0]);
        test_flt(hit.distance, 9.5f);
        test_assert(calls < 8);

        ray = (box_spatial_ray_t){ .origin = {200, 0, 0}, .dir = {-1, 0, 0}, .shapes = true,
            .filter = reject_entity, .ctx = &row[63] };
        test_assert(box_spatial_ray(world, &ray, &hit));
        test_uint(hit.entity, row[62]);
        test_flt(hit.distance, 200 - 124.5f);

        ecs_vec_t hits;
        ecs_vec_init_t(NULL, &hits, box_spatial_hit_t, 0);
        ray.filter = NULL;
        test_int(box_spatial_ray_all(world, &ray, &hits), 64);
        test_uint(ecs_vec_get_t(&hits, box_spatial_hit_t, 0)->entity, row[63]);
        test_uint(ecs_vec_get_t(&hits, box_spatial_hit_t, 63)->entity, row[0]);
        ecs_vec_fini_t(NULL, &hits, box_spatial_hit_t);

        tree_seed = 3;
        tree_check(world, mover, row, 64);

        ecs_delete(world, mover);
        ecs_progress(world, 0);
    }

    {
        ecs_entity_t shapes[110];
        int32_t i;
        tree_seed = 4;
        ecs_entity_t mover = tree_mover(world, 10, shapes);
        ecs_set(world, mover, Rotation, {0, 0.5f, 0});
        ecs_progress(world, 0);
        tree_check(world, mover, shapes, 100);

        for (i = 100; i < 110; i ++) {
            shapes[i] = ecs_new_w_pair(world, EcsChildOf, mover);
            ecs_set(world, shapes[i], Position, {(float)i - 105, 4, 0});
            ecs_set(world, shapes[i], Box, {1, 1, 1});
        }

        ecs_progress(world, 0);
        tree_check(world, mover, shapes, 110);

        ecs_set(world, shapes[3], Position, {20, 0, 20});
        ecs_set(world, shapes[57], Position, {-3, -6, 1});
        ecs_progress(world, 0);
        tree_check(world, mover, shapes, 110);

        for (i = 0; i < 110; i ++) {
            const Position *p = ecs_get(world, shapes[i], Position);
            ecs_set(world, shapes[i], Position, {p->x + 0.5f, p->y - 1, p->z});
        }

        ecs_progress(world, 0);
        tree_check(world, mover, shapes, 110);

        ecs_enable(world, shapes[10], false);
        ecs_enable(world, shapes[11], false);
        ecs_progress(world, 0);
        tree_check(world, mover, shapes, 110);

        const WorldTransform *t = ecs_get(world, shapes[10], WorldTransform);
        box_spatial_hit_t hit = {0};
        box_spatial_ray_t ray = { .origin = {t->position[0], t->position[1] + 50, t->position[2]},
            .dir = {0, -1, 0}, .shapes = true };
        test_assert(!box_spatial_ray(world, &ray, &hit) || hit.entity != shapes[10]);

        ecs_enable(world, shapes[10], true);
        ecs_progress(world, 0);
        tree_check(world, mover, shapes, 110);

        ecs_add(world, shapes[20], SpatialIgnore);
        ecs_progress(world, 0);
        shapes[20] = 0;
        tree_check(world, mover, shapes, 110);

        ecs_delete(world, mover);
        ecs_progress(world, 0);
    }

    {
        ecs_entity_t shapes[100];
        int32_t i;
        tree_seed = 5;
        ecs_entity_t mover = tree_mover(world, 10, shapes);
        ecs_progress(world, 0);
        tree_check(world, mover, shapes, 100);

        ecs_delete(world, shapes[99]);
        ecs_delete(world, shapes[98]);
        shapes[99] = shapes[98] = 0;
        ecs_progress(world, 0);
        tree_check(world, mover, shapes, 100);

        for (i = 0; i < 40; i += 3) {
            ecs_delete(world, shapes[i]);
            shapes[i] = 0;
        }

        ecs_progress(world, 0);
        tree_check(world, mover, shapes, 100);

        ecs_entity_t extra = ecs_new_w_pair(world, EcsChildOf, mover);
        ecs_set(world, extra, Position, {0, 8, 0});
        ecs_set(world, extra, Box, {2, 2, 2});
        shapes[0] = extra;
        ecs_delete(world, shapes[50]);
        shapes[50] = 0;
        ecs_progress(world, 0);
        tree_check(world, mover, shapes, 100);

        for (i = 0; i < 100; i ++) {
            if (shapes[i] && i > 8) {
                ecs_delete(world, shapes[i]);
                shapes[i] = 0;
            }
        }

        ecs_progress(world, 0);
        tree_check(world, mover, shapes, 100);

        ecs_delete(world, mover);
        ecs_progress(world, 0);
    }

    {
        ecs_entity_t shapes[100], inner[20];
        int32_t i;
        tree_seed = 6;
        ecs_entity_t mover = tree_mover(world, 10, shapes);
        ecs_entity_t car = ecs_new_w_pair(world, EcsChildOf, mover);
        ecs_set(world, car, Position, {0, 500, 0});
        ecs_set(world, car, Velocity, {0, 0, 1});
        for (i = 0; i < 20; i ++) {
            inner[i] = ecs_new_w_pair(world, EcsChildOf, car);
            ecs_set(world, inner[i], Position, {(float)i - 10, 0, 0});
            ecs_set(world, inner[i], Box, {0.5f, 0.5f, 0.5f});
        }

        ecs_progress(world, 0.1f);
        ecs_progress(world, 0.1f);
        tree_check(world, mover, shapes, 100);

        ecs_vec_t out;
        ecs_vec_init_t(NULL, &out, ecs_entity_t, 0);
        vec3 lo, hi;
        test_assert(box_spatial_bounds(world, car, NULL, lo, hi));
        box_spatial_expand_box(world, mover, lo, hi, &out);
        for (i = 0; i < ecs_vec_count(&out); i ++) {
            ecs_entity_t e = *ecs_vec_get_t(&out, ecs_entity_t, i);
            test_assert(!ecs_has_pair(world, e, EcsChildOf, car));
        }

        ecs_vec_clear(&out);
        test_int(box_spatial_expand_box(world, car, lo, hi, &out), 20);
        ecs_vec_fini_t(NULL, &out, ecs_entity_t);

        WorldTransform t_buf;
        const WorldTransform *t = box_transform_world(world, inner[4], &t_buf);
        box_spatial_hit_t hit = {0};
        box_spatial_ray_t ray = { .origin = {t->position[0], t->position[1] + 50, t->position[2]},
            .dir = {0, -1, 0}, .shapes = true, .filter = count_filter };
        int32_t calls = 0;
        ray.ctx = &calls;
        test_assert(box_spatial_ray(world, &ray, &hit));
        test_assert(calls > 0);
        ray.filter = NULL;
        ecs_vec_t hits;
        ecs_vec_init_t(NULL, &hits, box_spatial_hit_t, 0);
        box_spatial_ray_all(world, &ray, &hits);
        bool found = false;
        for (i = 0; i < ecs_vec_count(&hits); i ++) {
            found |= ecs_vec_get_t(&hits, box_spatial_hit_t, i)->entity == inner[4];
        }

        test_assert(found);
        ecs_vec_fini_t(NULL, &hits, box_spatial_hit_t);

        ecs_progress(world, 0.1f);
        tree_check(world, mover, shapes, 100);

        ecs_delete(world, mover);
        ecs_progress(world, 0);
    }

    ecs_fini(world);
}

void Spatial_idle_update_visits_nothing(void) {
    // spatial/index
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    int32_t i;
    for (i = 0; i < 16; i ++) {
        ecs_entity_t e = ecs_new(world);
        ecs_set(world, e, Position, {(float)i * 2, 0, 0});
        ecs_set(world, e, Box, {1, 1, 1});
    }

    box_spatial_stats_t stats;
    ecs_progress(world, 0);
    box_spatial_stats(world, &stats);
    test_int(stats.entities, 16);
    test_assert(stats.visited >= 16);
    ecs_progress(world, 0);

    /* Frames in which nothing changes visit no entity, with and without queries */
    for (i = 0; i < 4; i ++) {
        ecs_progress(world, 0);
        box_spatial_stats(world, &stats);
        test_int(stats.visited, 0);
        test_int(stats.updated, 0);
        test_int(stats.rebound, 0);
        test_int(stats.moved, 0);
        test_int(stats.entities, 16);
    }

    ecs_vec_t out;
    ecs_vec_init_t(NULL, &out, ecs_entity_t, 0);
    for (i = 0; i < 4; i ++) {
        ecs_vec_clear(&out);
        test_int(box_spatial_overlap_box(world, 0, (vec3){-1, -1, -1}, (vec3){2.4f, 1, 1},
            &out), 2);
        ecs_progress(world, 0);
        box_spatial_stats(world, &stats);
        test_int(stats.visited, 0);
        test_int(stats.updated, 0);
    }

    ecs_vec_fini_t(NULL, &out, ecs_entity_t);
    ecs_fini(world);
}

void Spatial_static_revision(void) {
    // spatial/index
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    {
        ecs_entity_t a = ecs_new(world);
        ecs_set(world, a, Position, {0, 0, 0});
        ecs_set(world, a, Box, {1, 1, 1});
        uint64_t before = box_spatial_static_revision(world, 0);
        ecs_progress(world, 0);
        uint64_t r = box_spatial_static_revision(world, 0);
        test_assert(r != before);

        /* Idle frames and queries leave it as it is */
        ecs_vec_t out;
        ecs_vec_init_t(NULL, &out, ecs_entity_t, 0);
        ecs_progress(world, 0);
        ecs_progress(world, 0);
        test_int(box_spatial_overlap_sphere(world, 0, (vec3){0, 0, 0}, 0.1f, &out), 1);
        ecs_progress(world, 0);
        test_assert(box_spatial_static_revision(world, 0) == r);

        /* An entity indexed */
        ecs_entity_t b = ecs_new(world);
        ecs_set(world, b, Position, {5, 0, 0});
        ecs_set(world, b, Box, {1, 1, 1});
        test_assert(box_spatial_static_revision(world, 0) == r);
        ecs_progress(world, 0);
        test_assert(box_spatial_static_revision(world, 0) != r);
        r = box_spatial_static_revision(world, 0);
        ecs_progress(world, 0);
        test_assert(box_spatial_static_revision(world, 0) == r);

        /* Moved: the counter changed by the time a query finds it at its new place */
        ecs_set(world, b, Position, {8, 0, 0});
        ecs_progress(world, 0);
        test_assert(box_spatial_static_revision(world, 0) != r);
        r = box_spatial_static_revision(world, 0);
        ecs_vec_clear(&out);
        test_int(box_spatial_overlap_sphere(world, 0, (vec3){8, 0, 0}, 0.1f, &out), 1);
        test_assert(box_spatial_static_revision(world, 0) == r);

        /* Resized */
        ecs_set(world, b, Box, {2, 1, 1});
        ecs_progress(world, 0);
        test_assert(box_spatial_static_revision(world, 0) != r);
        r = box_spatial_static_revision(world, 0);

        /* Disabled and enabled, at once */
        ecs_enable(world, b, false);
        test_assert(box_spatial_static_revision(world, 0) != r);
        r = box_spatial_static_revision(world, 0);
        ecs_enable(world, b, true);
        test_assert(box_spatial_static_revision(world, 0) != r);
        r = box_spatial_static_revision(world, 0);
        ecs_progress(world, 0);
        ecs_progress(world, 0);
        r = box_spatial_static_revision(world, 0);
        ecs_progress(world, 0);
        test_assert(box_spatial_static_revision(world, 0) == r);

        /* Removed, at once */
        ecs_delete(world, b);
        test_assert(box_spatial_static_revision(world, 0) != r);
        r = box_spatial_static_revision(world, 0);
        ecs_remove(world, a, Box);
        test_assert(box_spatial_static_revision(world, 0) != r);

        ecs_vec_fini_t(NULL, &out, ecs_entity_t);

        ecs_delete(world, a);
        ecs_progress(world, 0);
    }

    {
        ecs_entity_t e = ecs_new(world);
        ecs_set(world, e, Position, {0, 0, 0});
        ecs_set(world, e, Rotation, {0, 0.5f, 0});
        ecs_set(world, e, Box, {2, 1, 1});
        ecs_progress(world, 0);
        ecs_progress(world, 0);
        uint64_t r = box_spatial_static_revision(world, 0);
        vec3 min, max, min2, max2;
        test_assert(box_spatial_bounds(world, e, NULL, min, max));

        /* Set to the values it has: the entity is visited but nothing about it changed */
        ecs_set(world, e, Position, {0, 0, 0});
        ecs_set(world, e, Box, {2, 1, 1});
        ecs_progress(world, 0);
        ecs_progress(world, 0);
        test_assert(box_spatial_static_revision(world, 0) == r);

        /* Mirrored rotation: the same world bounds around another box */
        ecs_set(world, e, Rotation, {0, -0.5f, 0});
        ecs_progress(world, 0);
        test_assert(box_spatial_bounds(world, e, NULL, min2, max2));
        test_flt(min[0], min2[0]);
        test_flt(max[2], max2[2]);
        test_assert(box_spatial_static_revision(world, 0) != r);

        ecs_delete(world, e);
        ecs_progress(world, 0);
    }

    {
        ecs_entity_t scene = ecs_new(world);
        ecs_set(world, scene, Scene, {0});
        ecs_entity_t other = ecs_new(world);
        ecs_set(world, other, Position, {0, 0, 0});
        ecs_set(world, other, Box, {1, 1, 1});
        ecs_progress(world, 0);
        ecs_progress(world, 0);
        uint64_t root = box_spatial_static_revision(world, 0);
        uint64_t none = box_spatial_static_revision(world, scene);

        /* The scene gets an index with its first entity, which leaves the default scene alone */
        ecs_entity_t e = ecs_new_w_pair(world, EcsChildOf, scene);
        ecs_set(world, e, Position, {0, 0, 0});
        ecs_set(world, e, Box, {1, 1, 1});
        ecs_progress(world, 0);
        uint64_t first = box_spatial_static_revision(world, scene);
        test_assert(first != none);
        test_assert(box_spatial_static_revision(world, 0) == root);
        ecs_progress(world, 0);
        ecs_progress(world, 0);
        test_assert(box_spatial_static_revision(world, scene) == first);

        /* It loses the index with its last entity */
        ecs_delete(world, e);
        uint64_t removed = box_spatial_static_revision(world, scene);
        test_assert(removed != first);
        ecs_progress(world, 0);
        uint64_t gone = box_spatial_static_revision(world, scene);
        test_assert(gone != first && gone != none);
        test_assert(box_spatial_static_revision(world, 0) == root);

        /* And gets a new one, which no earlier value of the counter stands for */
        e = ecs_new_w_pair(world, EcsChildOf, scene);
        ecs_set(world, e, Position, {0, 0, 0});
        ecs_set(world, e, Box, {1, 1, 1});
        ecs_progress(world, 0);
        uint64_t again = box_spatial_static_revision(world, scene);
        test_assert(again != gone && again != removed && again != first && again != none);

        ecs_delete(world, e);
        ecs_delete(world, scene);
        ecs_delete(world, other);
        ecs_progress(world, 0);
    }

    {
        ecs_entity_t wall = ecs_new(world);
        ecs_set(world, wall, Position, {0, 0, 0});
        ecs_set(world, wall, Box, {1, 1, 1});
        ecs_progress(world, 0);
        ecs_progress(world, 0);
        uint64_t r = box_spatial_static_revision(world, 0);

        /* A mover enters the dynamic tree, moves and leaves it */
        ecs_entity_t mover = ecs_new(world);
        ecs_add(world, mover, DynamicTransform);
        ecs_set(world, mover, Position, {10, 0, 0});
        ecs_set(world, mover, Box, {1, 1, 1});
        ecs_progress(world, 0);
        vec3 min, max;
        test_assert(box_spatial_bounds(world, mover, NULL, min, max));
        ecs_set(world, mover, Position, {12, 0, 0});
        ecs_progress(world, 0);
        test_assert(box_spatial_bounds(world, mover, NULL, min, max));
        test_flt(min[0], 11.5f);
        ecs_progress(world, 0);
        test_assert(box_spatial_static_revision(world, 0) == r);
        ecs_delete(world, mover);
        ecs_progress(world, 0);
        test_assert(box_spatial_static_revision(world, 0) == r);

        /* A static entity that becomes a mover leaves the static tree */
        ecs_add(world, wall, DynamicTransform);
        ecs_progress(world, 0);
        test_assert(box_spatial_static_revision(world, 0) != r);

        ecs_delete(world, wall);
        ecs_progress(world, 0);
    }

    ecs_fini(world);
}

void Spatial_overlap_shapes(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t ball = ecs_new(world);
    ecs_set(world, ball, Position, {0, 0, 0});
    ecs_set(world, ball, Sphere, {.segments = 32, .radius = 1});
    ecs_entity_t mover = ecs_new(world);
    ecs_set(world, mover, Position, {10, 0, 0});
    ecs_add(world, mover, DynamicTransform);
    ecs_entity_t block = ecs_new_w_pair(world, EcsChildOf, mover);
    ecs_set(world, block, Position, {-1, 0, 0});
    ecs_set(world, block, Box, {1, 2, 3});
    ecs_entity_t pill = ecs_new_w_pair(world, EcsChildOf, mover);
    ecs_set(world, pill, Position, {1, 0, 0});
    ecs_set(world, pill, Capsule, {.segments = 16, .length = 1, .radius = 0.5f});
    ecs_entity_t can = ecs_new(world);
    ecs_set(world, can, Position, {0, 0, 20});
    ecs_set(world, can, Cylinder, {.segments = 16, .length = 2, .radius = 1});
    ecs_entity_t bare = ecs_new(world);
    ecs_set(world, bare, Position, {0, 0, 0});
    ecs_progress(world, 0);

    ecs_vec_t out;
    ecs_vec_init_t(NULL, &out, box_spatial_shape_t, 0);
    test_int(box_spatial_overlap_shapes(world, 0, (vec3){-2, -2, -2}, (vec3){12, 2, 2}, NULL, &out),
        3);
    bool seen[3] = {false, false, false};
    int32_t i;
    for (i = 0; i < ecs_vec_count(&out); i ++) {
        const box_spatial_shape_t *s = ecs_vec_get_t(&out, box_spatial_shape_t, i);
        if (s->entity == ball) {
            test_int(s->solid, BoxSpatialSolidSphere);
            seen[0] = true;
        } else if (s->entity == block) {
            test_int(s->solid, BoxSpatialSolidBox);
            test_flt(s->min[0], -0.5f);
            test_flt(s->min[1], -1);
            test_flt(s->min[2], -1.5f);
            test_flt(s->max[0], 0.5f);
            test_flt(s->max[1], 1);
            test_flt(s->max[2], 1.5f);
            seen[1] = true;
        } else if (s->entity == pill) {
            test_int(s->solid, BoxSpatialSolidCapsule);
            seen[2] = true;
        }
    }

    test_assert(seen[0] && seen[1] && seen[2]);

    ecs_vec_clear(&out);
    test_int(box_spatial_overlap_shapes(world, 0, (vec3){-2, -2, 18}, (vec3){2, 2, 22}, NULL, &out),
        1);
    test_uint(ecs_vec_get_t(&out, box_spatial_shape_t, 0)->entity, can);
    test_int(ecs_vec_get_t(&out, box_spatial_shape_t, 0)->solid, BoxSpatialSolidCylinder);

    box_spatial_shape_t shape;
    test_assert(box_spatial_shape_of(world, pill, &shape));
    test_uint(shape.entity, pill);
    test_int(shape.solid, BoxSpatialSolidCapsule);
    test_assert(box_spatial_shape_of(world, block, &shape));
    test_flt(shape.max[2], 1.5f);
    test_assert(!box_spatial_shape_of(world, bare, &shape));

    ecs_vec_fini_t(NULL, &out, box_spatial_shape_t);
    ecs_fini(world);
}

/** Test that queries with the scope of an entity find one shape, the one it stands with.
 *
 * @param world The world
 * @param e The entity
 * @param shape The shape
 */
static void sector_finds(
    ecs_world_t *world,
    ecs_entity_t e,
    ecs_entity_t shape)
{
    box_spatial_ray_t ray = {
        .origin = {-10, 1, 5}, .dir = {1, 0, 0}, .shapes = true,
        .sector = box_portal_scope_of(world, 0, e)
    };
    box_spatial_hit_t hit = {0};
    ecs_vec_t out;

    test_assert(ray.sector.index != NULL);
    test_assert(box_spatial_ray(world, &ray, &hit));
    test_uint(hit.entity, shape);

    ecs_vec_init_t(NULL, &out, box_spatial_hit_t, 0);
    test_int(box_spatial_ray_all(world, &ray, &out), 1);
    ecs_vec_fini_t(NULL, &out, box_spatial_hit_t);

    ecs_vec_init_t(NULL, &out, box_spatial_shape_t, 0);
    test_int(box_spatial_overlap_shapes(world, 0, (vec3){-9, 0, 0}, (vec3){9, 3, 10},
        &ray.sector, &out), 1);
    test_uint(ecs_vec_get_t(&out, box_spatial_shape_t, 0)->entity, shape);
    ecs_vec_fini_t(NULL, &out, box_spatial_shape_t);
}

void Spatial_sector_only(void) {
    // spatial/query
    /* Two rooms at one position, a mover with a shape of each, and a shape outdoors: a query with
     * the scope of one finds only its own, one without finds all */
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    test_int(ecs_script_run(world, "rooms",
        "using box.transform\n"
        "using box.geometry\n"
        "using box.view\n"
        "twin {\n"
        "  a { Sector; AreaVolume: {shape: [{-9, 0}, {9, 0}, {9, 10}, {-9, 10}], height: 3} }\n"
        "  b { Sector; AreaVolume: {shape: [{-9, 0}, {9, 0}, {9, 10}, {-9, 10}], height: 3} }\n"
        "}\n"
        "crate { Position: {-4, 1, 5}; Box: {1, 1, 1}; (InSector, twin.a) }\n"
        "rock { Position: {0, 1, 5}; Box: {1, 1, 1} }\n"
        "cart {\n"
        "  Position: {4, 1, 5}\n"
        "  DynamicTransform\n"
        "  load { Position: {0, 0, 0}; Box: {1, 1, 1}; (InSector, twin.b) }\n"
        "}\n", NULL), 0);
    ecs_progress(world, 0.1f);

    sector_finds(world, ecs_lookup(world, "crate"), ecs_lookup(world, "crate"));
    sector_finds(world, ecs_lookup(world, "rock"), ecs_lookup(world, "rock"));
    sector_finds(world, ecs_lookup(world, "cart.load"), ecs_lookup(world, "cart.load"));

    box_spatial_ray_t ray = { .origin = {-10, 1, 5}, .dir = {1, 0, 0}, .shapes = true };
    ecs_vec_t out;
    ecs_vec_init_t(NULL, &out, box_spatial_hit_t, 0);
    test_int(box_spatial_ray_all(world, &ray, &out), 3);
    ecs_vec_fini_t(NULL, &out, box_spatial_hit_t);

    ecs_fini(world);
}

void Spatial_shape_owner(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t body = ecs_new(world);
    ecs_set(world, body, Position, {0, 0, 0});
    ecs_entity_t arm = ecs_new_w_pair(world, EcsChildOf, body);
    ecs_set(world, arm, Position, {1, 0, 0});
    ecs_set(world, arm, Box, {1, 1, 1});
    ecs_entity_t rider = ecs_new(world);
    ecs_set(world, rider, Position, {10, 0, 0});
    ecs_add(world, rider, DynamicTransform);
    ecs_entity_t seat = ecs_new_w_pair(world, EcsChildOf, rider);
    ecs_set(world, seat, Position, {0, 0, 0});
    ecs_set(world, seat, Box, {1, 1, 1});
    ecs_progress(world, 0);

    box_spatial_shape_t shape;
    test_assert(box_spatial_shape_of(world, arm, &shape));
    test_uint(shape.owner, 0);
    test_assert(box_spatial_shape_of(world, seat, &shape));
    test_uint(shape.owner, 0);

    ecs_add(world, body, CameraController);
    ecs_add(world, rider, FirstPersonController);
    ecs_progress(world, 0);

    test_assert(box_spatial_shape_of(world, arm, &shape));
    test_uint(shape.owner, body);
    test_assert(box_spatial_shape_of(world, seat, &shape));
    test_uint(shape.owner, rider);

    ecs_vec_t out;
    ecs_vec_init_t(NULL, &out, box_spatial_shape_t, 0);
    test_int(box_spatial_overlap_shapes(world, 0, (vec3){8, -2, -2}, (vec3){12, 2, 2}, NULL, &out),
        1);
    test_uint(ecs_vec_get_t(&out, box_spatial_shape_t, 0)->owner, rider);
    ecs_vec_fini_t(NULL, &out, box_spatial_shape_t);

    ecs_remove(world, rider, FirstPersonController);
    ecs_progress(world, 0);

    test_assert(box_spatial_shape_of(world, seat, &shape));
    test_uint(shape.owner, 0);

    ecs_fini(world);
}

/** Find the shapes in a box of the default scene.
 *
 * @param world The world
 * @param min Minimum corner of the box
 * @param max Maximum corner of the box
 * @param found Receives them, box_spatial_shape_t
 * @return How many there are
 */
static int32_t spatial_shapes(
    const ecs_world_t *world,
    const vec3 min,
    const vec3 max,
    ecs_vec_t *found)
{
    ecs_vec_clear(found);
    box_spatial_overlap_shapes(world, 0, min, max, NULL, found);

    return ecs_vec_count(found);
}

/** Check whether a shape was found.
 *
 * @param found The shapes, box_spatial_shape_t
 * @param e The shape
 * @return Whether it is one of them
 */
static bool spatial_shapes_have(
    const ecs_vec_t *found,
    ecs_entity_t e)
{
    bool result = false;
    int32_t i;

    for (i = 0; i < ecs_vec_count(found); i ++) {
        result |= ecs_vec_get_t(found, box_spatial_shape_t, i)->entity == e;
    }

    return result;
}

void Spatial_mover_searched_between_updates(void) {
    // spatial_perf/picking_cost
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t mover = ecs_new(world), parts[12];
    ecs_add(world, mover, DynamicTransform);
    ecs_set(world, mover, Position, {100, 0, 0});
    int32_t i;
    for (i = 0; i < 12; i ++) {
        parts[i] = ecs_new_w_pair(world, EcsChildOf, mover);
        ecs_set(world, parts[i], Position, {(float)i * 10, 0, 0});
        ecs_set(world, parts[i], Box, {1, 1, 1});
    }

    ecs_progress(world, 0);
    ecs_progress(world, 0);

    ecs_vec_t found;
    ecs_vec_init_t(NULL, &found, box_spatial_shape_t, 0);
    test_int(spatial_shapes(world, (vec3){129, -1, -1}, (vec3){131, 1, 1}, &found), 1);

    /* A part moves, one goes and one comes: the others are found meanwhile, the gone one is not */
    ecs_set(world, parts[0], Position, {0, 50, 0});
    ecs_delete(world, parts[5]);
    ecs_entity_t late = ecs_new_w_pair(world, EcsChildOf, mover);
    ecs_set(world, late, Position, {0, 90, 0});
    ecs_set(world, late, Box, {1, 1, 1});
    test_int(spatial_shapes(world, (vec3){129, -1, -1}, (vec3){161, 1, 1}, &found), 3);
    test_bool(spatial_shapes_have(&found, parts[3]), true);
    test_bool(spatial_shapes_have(&found, parts[4]), true);
    test_bool(spatial_shapes_have(&found, parts[6]), true);

    /* The next update has them all in place */
    ecs_progress(world, 0);
    test_int(spatial_shapes(world, (vec3){99, 49, -1}, (vec3){101, 91, 1}, &found), 2);
    test_int(spatial_shapes(world, (vec3){99, -1, -1}, (vec3){101, 1, 1}, &found), 0);

    ecs_vec_fini_t(NULL, &found, box_spatial_shape_t);
    ecs_fini(world);
}
