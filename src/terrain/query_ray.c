/**
 * @file terrain/query_ray.c
 * @brief Rays through the resident heights of the query tiles of the terrains.
 */

#include "query.h"
#include <math.h>
#include <float.h>

/** Clip a ray to a box: the part of the ray inside it.
 *
 * @param p Origin of the ray
 * @param d Unit direction
 * @param min Minimum corner
 * @param max Maximum corner
 * @param t0 Start of the part, written in place
 * @param t1 End of the part, written in place
 * @return Whether a part is left
 */
static bool box_terrain_ray_clip(
    const double p[3],
    const double d[3],
    const double min[3],
    const double max[3],
    double *t0,
    double *t1)
{
    int32_t i;
    bool result = true;
    for (i = 0; i < 3 && result; i ++) {
        if (fabs(d[i]) < 1e-12) {
            result = p[i] >= min[i] && p[i] <= max[i];
        } else {
            double a = (min[i] - p[i]) / d[i], b = (max[i] - p[i]) / d[i];
            if (a > b) {
                double v = a;
                a = b;
                b = v;
            }

            *t0 = fmax(*t0, a);
            *t1 = fmin(*t1, b);
        }
    }

    return result && *t0 <= *t1;
}

/** March a ray through the resident heights of a terrain.
 *
 * The ray is clipped to the box of the resident query tiles between the lowest and highest
 * height, then steps half a spacing of the level below it along the ground until it goes from
 * above the surface to below it, where bisection finds the crossing.
 *
 * @param world The world
 * @param q The tiles of the terrain
 * @param origin Origin in the world
 * @param dir Unit direction
 * @param reach Longest distance that counts
 * @param out Receives the distance of the hit
 * @return Whether the ray hit the terrain
 */
static bool box_terrain_query_ray(
    const ecs_world_t *world,
    const box_terrain_query_t *q,
    const vec3 origin,
    const vec3 dir,
    double reach,
    float *out)
{
    const box_terrain_query_settings_t *s = &q->settings;
    box_terrain_query_tile_t *const *tiles = ecs_vec_first(&q->set.list);
    double o[3], p[3], d[3], min[3], max[3], t0 = 0.0, t1 = reach;
    double flat, t, prev_t = 0.0, prev_diff = 0.0;
    int32_t i, count = ecs_vec_count(&q->set.list);
    bool result = false, any = false, prev = false;
    box_terrain_sampler_t sm;
    box_terrain_sampler_start(world, q, &sm);
    box_dvec3_copy(sm.origin, o);
    for (i = 0; i < 3; i ++) {
        p[i] = (double)origin[i] - o[i];
        d[i] = (double)dir[i];
    }

    min[0] = min[2] = DBL_MAX;
    max[0] = max[2] = -DBL_MAX;
    min[1] = (double)s->min_height;
    max[1] = (double)s->max_height;
    for (i = 0; i < count; i ++) {
        const box_terrain_query_tile_t *tile = tiles[i];
        double edge = box_terrain_query_edge(s, tile->level);
        box_texture_copy_t copy;
        if (!box_terrain_query_copy(world, tile, false, &copy)) {
            continue;
        }

        min[0] = fmin(min[0], (double)tile->ix * edge);
        min[2] = fmin(min[2], (double)tile->iz * edge);
        max[0] = fmax(max[0], (double)(tile->ix + 1) * edge);
        max[2] = fmax(max[2], (double)(tile->iz + 1) * edge);
        any = true;
    }

    if (!any || !box_terrain_ray_clip(p, d, min, max, &t0, &t1)) {
        goto done;
    }

    flat = sqrt(d[0] * d[0] + d[2] * d[2]);
    t = t0;
    for (i = 0; i < BOX_TERRAIN_RAY_STEPS && t <= t1; i ++) {
        float h[4];
        int32_t level = BOX_TERRAIN_QUERY_LEVELS - 1;
        double x = p[0] + d[0] * t, y = p[1] + d[1] * t, z = p[2] + d[2] * t;
        bool known = box_terrain_query_sample(&sm, x, z, false, h, &level);
        double diff = y - (double)h[0];
        if (known && prev && prev_diff > 0.0 && diff <= 0.0) {
            double a = prev_t, b = t;
            int32_t k;
            for (k = 0; k < BOX_TERRAIN_RAY_REFINE; k ++) {
                double m = (a + b) * 0.5, hy;
                float hm[4];
                if (!box_terrain_query_sample(&sm, p[0] + d[0] * m, p[2] + d[2] * m, false, hm,
                    NULL))
                {
                    break;
                }

                hy = p[1] + d[1] * m - (double)hm[0];
                if (hy > 0.0) {
                    a = m;
                } else {
                    b = m;
                }
            }

            *out = (float)b;
            result = true;
            break;
        }

        prev = known;
        prev_diff = diff;
        prev_t = t;
        if (t >= t1) {
            break;
        }

        double step = box_terrain_query_spacing(s, level) * BOX_TERRAIN_RAY_STEP;
        step = flat > 1e-3 ? step / flat : step * 1e3;
        t = fmin(t + fmax(step, 1e-4), t1);
    }

done:
    return result;
}

bool box_terrain_ray(
    const ecs_world_t *world,
    ecs_entity_t scene,
    const vec3 origin,
    const vec3 dir,
    float max_distance,
    ecs_entity_t *terrain,
    float *distance)
{
    box_terrain_query_ctx_t *ctx = box_terrain_query_ctx(world);
    float len = glm_vec3_norm(ECS_CONST_CAST(float*, dir)), best = 0.0f;
    double reach = max_distance > 0.0f ? (double)max_distance : 1e7;
    ecs_entity_t hit = 0;
    vec3 unit;
    int32_t i;
    bool result = false;
    if (!ctx || !(len > 0.0f) || !isfinite(len)) {
        goto done;
    }

    glm_vec3_scale(ECS_CONST_CAST(float*, dir), 1.0f / len, unit);
    ecs_iter_t it = ecs_each_id(world, ecs_id(TerrainQueryTiles));
    while (ecs_each_next(&it)) {
        const TerrainQueryTiles *values = ecs_field(&it, TerrainQueryTiles, 0);
        for (i = 0; i < it.count; i ++) {
            const box_terrain_query_t *q = values[i].query;
            float t = 0.0f;
            if (!q || !q->made || !q->settings.height || q->scene != scene) {
                continue;
            }

            if (box_terrain_query_ray(world, q, origin, unit, reach, &t)) {
                best = t;
                reach = t;
                hit = q->entity;
                result = true;
            }
        }
    }

done:
    if (terrain) {
        *terrain = hit;
    }

    if (distance) {
        *distance = best;
    }

    return result;
}

bool box_terrain_entity_ray(
    const ecs_world_t *world,
    ecs_entity_t terrain,
    const vec3 origin,
    const vec3 dir,
    float *distance)
{
    const box_terrain_query_t *q = box_terrain_query_get(world, terrain);
    float len = glm_vec3_norm(ECS_CONST_CAST(float*, dir)), t = 0.0f;
    vec3 unit;
    bool result = false;
    if (q && len > 0.0f && isfinite(len)) {
        glm_vec3_scale(ECS_CONST_CAST(float*, dir), 1.0f / len, unit);
        result = box_terrain_query_ray(world, q, origin, unit, 1e7, &t);
    }

    *distance = result ? t : 0.0f;

    return result;
}
