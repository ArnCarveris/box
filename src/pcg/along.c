/**
 * @file pcg/along.c
 * @brief The production along a path, today's PathPlace: instances of prefabs at a spacing,
 * fitted end to end between the points of a path or at its points, on the ground or at the
 * height of the path, each named after its slot.
 */

#include "pcg.h"
#include "../terrain/terrain.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

/** Instances an evaluation places at most */
#define BOX_PCG_ALONG_MAX (4096)

/** Meters above the path that the ray into the meshes below starts */
#define BOX_PCG_ALONG_PROBE (10.0f)

/** Salts of the random values of a slot */
#define BOX_PCG_ALONG_SALT_ITEM (1u)
#define BOX_PCG_ALONG_SALT_YAW (2u)
#define BOX_PCG_ALONG_SALT_X (3u)
#define BOX_PCG_ALONG_SALT_Z (4u)
#define BOX_PCG_ALONG_SALT_SCALE (5u)

/** What an instance is */
typedef enum box_pcg_along_kind_t {
    BoxAlongItem,              /**< An item between the points */
    BoxAlongPoint,             /**< A joint or an at prefab at a point */
    BoxAlongSkirt              /**< A skirt under a stepped item */
} box_pcg_along_kind_t;

/** A PathPlace prepared for an evaluation */
typedef struct box_pcg_along_ctx_t {
    ecs_world_t *world;        /**< The world */
    ecs_entity_t entity;       /**< The PathPlace entity */
    const PathPlace *config;   /**< The PathPlace */
    const box_path_arc_t *arc; /**< The path */
    bool flat;                 /**< The path is a Path2D, its y on Z */
    int32_t points;            /**< Points of the path */
    bool flip;                 /**< The +Z of the instances faces left of the path */
    ecs_entity_t terrain;      /**< Ground Terrain, 0 for the meshes below */
    double frame[3];           /**< World position of the origin of the frame of the terrain */
    dvec3 origin;              /**< World position of the PathPlace entity */
    mat3 basis;                /**< World axes of the PathPlace entity */
    ecs_entity_t scene;        /**< Scene of the entity, for the meshes below */
    bool refresh;              /**< Evaluated for a change of the terrains only: the ground is
                                *   not asked for */
    bool stations;             /**< Stations for the GPU to ground, at absolute X and Z */
    ecs_vec_t *out;            /**< box_pcg_placement_t */
    PathPlaceStatus status;    /**< Counts */
} box_pcg_along_ctx_t;

/** Add bytes to a FNV-1a hash.
 *
 * @param h The hash
 * @param data The bytes
 * @param size Number of bytes
 * @return The hash
 */
static uint64_t box_pcg_along_hash(
    uint64_t h,
    const void *data,
    ecs_size_t size)
{
    const uint8_t *b = data;
    ecs_size_t i;
    for (i = 0; i < size; i ++) {
        h = (h ^ b[i]) * 0x100000001B3ull;
    }

    return h;
}

/** Get a random value of a slot in [0, 1).
 *
 * @param seed The seed
 * @param name Name of the slot
 * @param salt What the value is for
 * @return The value
 */
static double box_pcg_along_random(
    int32_t seed,
    const char *name,
    uint32_t salt)
{
    uint64_t h = box_pcg_along_hash(0xCBF29CE484222325ull, name, ecs_os_strlen(name));
    h = box_random_mix(h ^ ((uint64_t)(uint32_t)seed << 32) ^ salt);

    return box_random_double(box_random_mix(h));
}

/** Get the path entity of a PathPlace.
 *
 * @param e The PathPlace entity
 * @param config The PathPlace
 * @return The entity with the path
 */
static ecs_entity_t box_pcg_along_path(
    ecs_entity_t e,
    const PathPlace *config)
{
    return config->path ? config->path : e;
}


/** Map a point of the path to the space of the PathPlace entity: a Path2D lies in XZ.
 *
 * @param ctx The PathPlace
 * @param in The point of the path
 * @param out Receives the point, may alias in
 */
static void box_pcg_along_map(
    const box_pcg_along_ctx_t *ctx,
    const vec3 in,
    vec3 out)
{
    if (ctx->flat) {
        float x = in[0], y = in[1];
        out[0] = x;
        out[1] = 0;
        out[2] = y;
    } else if (out != in) {
        glm_vec3_copy(ECS_CONST_CAST(float*, in), out);
    }
}

/** Evaluate the path at a distance in the space of the PathPlace entity.
 *
 * @param ctx The PathPlace
 * @param distance The distance
 * @param point Receives the point, may be NULL
 * @param tangent Receives the unit tangent, may be NULL
 */
static void box_pcg_along_eval(
    const box_pcg_along_ctx_t *ctx,
    float distance,
    vec3 point,
    vec3 tangent)
{
    box_path_arc_eval(ctx->arc, distance, point, tangent);
    if (point) {
        box_pcg_along_map(ctx, point, point);
    }

    if (tangent) {
        box_pcg_along_map(ctx, tangent, tangent);
    }
}

/** Get a point of the path.
 *
 * @param ctx The PathPlace
 * @param i Index of the point, 0 to points - 1
 * @param out Receives the point
 */
static void box_pcg_along_point(
    const box_pcg_along_ctx_t *ctx,
    int32_t i,
    vec3 out)
{
    const box_path_arc_t *arc = ctx->arc;
    if (i < arc->count) {
        glm_vec3_copy(arc->cubics[i][0], out);
    } else {
        glm_vec3_copy(arc->cubics[arc->count - 1][3], out);
    }

    box_pcg_along_map(ctx, out, out);
}

/** Get the direction of a segment where it leaves its start or reaches its end.
 *
 * @param ctx The PathPlace
 * @param segment The segment
 * @param end Whether at its end
 * @param out Receives the unit direction
 */
static void box_pcg_along_segment_dir(
    const box_pcg_along_ctx_t *ctx,
    int32_t segment,
    bool end,
    vec3 out)
{
    vec3 *c = ctx->arc->cubics[segment];
    if (end) {
        glm_vec3_sub(c[3], c[2], out);
    } else {
        glm_vec3_sub(c[1], c[0], out);
    }

    if (glm_vec3_norm2(out) < 1e-12f) {
        glm_vec3_sub(c[3], c[0], out);
    }

    box_pcg_along_map(ctx, out, out);
    if (glm_vec3_norm2(out) > 1e-12f) {
        glm_vec3_normalize(out);
    } else {
        glm_vec3_copy((vec3){1, 0, 0}, out);
    }
}

/** Get the prefab at a point of the path: its at prefab, else the joint between two segments.
 *
 * @param ctx The PathPlace
 * @param i Index of the point
 * @return The prefab, 0 for none
 */
static ecs_entity_t box_pcg_along_point_prefab(
    const box_pcg_along_ctx_t *ctx,
    int32_t i)
{
    const PathPlace *c = ctx->config;
    bool inner = ctx->arc->closed || (i > 0 && i < ctx->points - 1);
    ecs_entity_t result = inner ? c->joint : 0;
    int32_t a;
    for (a = 0; a < BOX_WORLD_PATH_AT; a ++) {
        int32_t at = c->at[a].point < 0 ? ctx->points + c->at[a].point : c->at[a].point;
        if (c->at[a].prefab && at == i) {
            result = c->at[a].prefab;
        }
    }

    return result;
}

/** Get the ground under a point in the space of the PathPlace entity.
 *
 * @param ctx The PathPlace
 * @param p The point
 * @param out Receives the Y of the ground in the space of the PathPlace entity
 * @return Whether the ground there is known
 */
static bool box_pcg_along_ground(
    const box_pcg_along_ctx_t *ctx,
    const vec3 p,
    float *out)
{
    const float *b = &ctx->basis[0][0];
    vec3 turned;
    glm_mat3_mulv(ECS_CONST_CAST(vec3*, ctx->basis), ECS_CONST_CAST(float*, p), turned);
    double wx = ctx->origin[0] + (double)turned[0];
    double wy = ctx->origin[1] + (double)turned[1];
    double wz = ctx->origin[2] + (double)turned[2];
    double ground = 0;
    bool result = false;
    if (ctx->terrain) {
        float h = 0;
        result = box_terrain_height(ctx->world, ctx->terrain, wx - ctx->frame[0],
            wz - ctx->frame[2], &h);
        ground = ctx->frame[1] + (double)h;
    } else if (ecs_id(PickHit)) {
        PickHit hit = {0};
        vec3 from = {(float)wx, (float)(wy + BOX_PCG_ALONG_PROBE), (float)wz};
        result = box_pick_ray(ctx->world, ctx->scene, from, (vec3){0, -1, 0}, 0,
            ctx->entity, &hit) && hit.entity;
        ground = (double)hit.point[1];
    }

    if (result) {
        float up = b[4];
        *out = p[1] + (float)((ground - wy) / (double)(fabsf(up) > 1e-6f ? up : 1.0f));
    }

    return result;
}

/** Add a station of an instance for the GPU to ground, and the station of its skirt.
 *
 * @param ctx The PathPlace
 * @param kind What it is
 * @param name Name of the slot
 * @param prefab The prefab
 * @param at Its point in the space of the PathPlace entity, Y above the ground without the
 * offset
 * @param hx X of the direction of its length
 * @param hz Z of the direction of its length
 * @param yaw Its yaw in the space of the PathPlace entity
 * @param half Half its length
 * @param stretch Scale along X
 * @param length Length of the item, 0 for a point
 */
static void box_pcg_along_station(
    box_pcg_along_ctx_t *ctx,
    box_pcg_along_kind_t kind,
    const char *name,
    ecs_entity_t prefab,
    const vec3 at,
    float hx,
    float hz,
    float yaw,
    float half,
    float stretch,
    float length)
{
    const PathPlace *c = ctx->config;
    bool stepped = c->ground_mode == PathGroundStepped && kind == BoxAlongItem;
    vec3 p = { at[0], 0, at[2] }, h = { hx, 0, hz }, wp, wh;
    glm_mat3_mulv(ctx->basis, p, wp);
    glm_mat3_mulv(ctx->basis, h, wh);
    float turn = atan2f(-ctx->basis[0][2], ctx->basis[0][0]);
    float scale = c->scale_min + (c->scale_max - c->scale_min) *
        (float)box_pcg_along_random(c->seed, name, BOX_PCG_ALONG_SALT_SCALE);
    box_pcg_placement_t *inst = ecs_vec_append_t(NULL, ctx->out, box_pcg_placement_t);
    ecs_os_memset_t(inst, 0, box_pcg_placement_t);
    inst->group = -1;
    inst->gate = -1;
    ecs_os_strncpy(inst->name, name, ECS_SIZEOF(inst->name) - 1);
    inst->name[ECS_SIZEOF(inst->name) - 1] = '\0';
    inst->id = box_pcg_along_hash(0xCBF29CE484222325ull, inst->name,
        ecs_os_strlen(inst->name));
    inst->item = (int32_t)kind;
    inst->prefab = prefab;
    inst->p = (Position){ (float)(ctx->origin[0] + (double)wp[0]), at[1] + c->offset[1],
        (float)(ctx->origin[2] + (double)wp[2]) };
    inst->r = (Rotation){ 0, yaw + turn, 0 };
    inst->s = (Scale){ scale * stretch, scale, scale };
    inst->half = half;
    inst->heading = atan2f(wh[2], wh[0]);
    inst->ground = (stepped ? BOX_PCG_GROUND_STEPPED : 0u) |
        (!c->level && !stepped ? BOX_PCG_GROUND_ROLL : 0u) |
        (ctx->flip ? BOX_PCG_GROUND_FLIP : 0u);
    if (kind == BoxAlongItem) {
        ctx->status.items ++;
    } else if (kind == BoxAlongPoint) {
        ctx->status.points ++;
    }

    if (stepped && c->skirt && ecs_vec_count(ctx->out) < BOX_PCG_ALONG_MAX) {
        box_pcg_placement_t *skirt = ecs_vec_append_t(NULL, ctx->out,
            box_pcg_placement_t);
        *skirt = ecs_vec_last_t(ctx->out, box_pcg_placement_t)[-1];
        snprintf(skirt->name, ECS_SIZEOF(skirt->name), "skirt%s", name + 4);
        skirt->id = box_pcg_along_hash(0xCBF29CE484222325ull, skirt->name,
            ecs_os_strlen(skirt->name));
        skirt->item = (int32_t)BoxAlongSkirt;
        skirt->prefab = c->skirt;
        skirt->p.y = at[1];
        skirt->s = (Scale){ (length > 0 ? length : 1.0f) * stretch * scale, 1, scale };
        skirt->ground = BOX_PCG_GROUND_STEPPED | BOX_PCG_GROUND_SKIRT;
        ctx->status.skirts ++;
    }
}

/** Add an instance at a point of the path, facing along a direction.
 *
 * @param ctx The PathPlace
 * @param kind What it is
 * @param name Name of the slot
 * @param prefab The prefab
 * @param p The point on the path
 * @param dir The direction of the path there
 * @param length Length of the instance along the path, for the slope and the steps
 * @param stretch Scale of the instance along X
 */
static void box_pcg_along_add(
    box_pcg_along_ctx_t *ctx,
    box_pcg_along_kind_t kind,
    const char *name,
    ecs_entity_t prefab,
    const vec3 p,
    const vec3 dir,
    float length,
    float stretch)
{
    const PathPlace *c = ctx->config;
    int32_t seed = c->seed;
    if (ecs_vec_count(ctx->out) >= BOX_PCG_ALONG_MAX) {
        goto done;
    }

    float yaw = atan2f(-dir[2], dir[0]) + (ctx->flip ? GLM_PIf : 0.0f) +
        glm_rad(c->yaw);
    if (c->jitter_yaw != 0) {
        yaw += glm_rad(c->jitter_yaw) *
            (float)(box_pcg_along_random(seed, name, BOX_PCG_ALONG_SALT_YAW) * 2.0 - 1.0);
    }

    float ox = c->offset[0], oz = c->offset[2];
    if (c->jitter_offset != 0) {
        ox += c->jitter_offset *
            (float)(box_pcg_along_random(seed, name, BOX_PCG_ALONG_SALT_X) * 2.0 - 1.0);
        oz += c->jitter_offset *
            (float)(box_pcg_along_random(seed, name, BOX_PCG_ALONG_SALT_Z) * 2.0 - 1.0);
    }

    float base = atan2f(-dir[2], dir[0]) + (ctx->flip ? GLM_PIf : 0.0f);
    float cb = cosf(base), sb = sinf(base);
    vec3 at = {p[0] + ox * cb + oz * sb, p[1], p[2] - ox * sb + oz * cb};
    float hx = dir[0], hz = dir[2], hl = sqrtf(hx * hx + hz * hz);
    hx = hl > 1e-6f ? hx / hl : 1;
    hz = hl > 1e-6f ? hz / hl : 0;
    float half = (length > 0 ? length : 1.0f) * stretch * 0.5f;
    vec3 a = {at[0] - hx * half, at[1], at[2] - hz * half};
    vec3 b = {at[0] + hx * half, at[1], at[2] + hz * half};
    float roll = 0, depth = 0;
    bool stepped = c->ground_mode == PathGroundStepped && kind == BoxAlongItem;
    if (ctx->stations) {
        at[1] = -c->sink;
    } else if (c->ground_mode != PathGroundNone) {
        float g = at[1], ga = at[1], gb = at[1], lo = 0, hi = 0;
        int32_t k;
        bool known = box_pcg_along_ground(ctx, at, &g);
        if (stepped) {
            lo = hi = g;
            for (k = 0; k <= 4; k ++) {
                vec3 q;
                float gq = g;
                glm_vec3_lerp(a, b, (float)k / 4.0f, q);
                if (box_pcg_along_ground(ctx, q, &gq)) {
                    known = true;
                    lo = gq < lo ? gq : lo;
                    hi = gq > hi ? gq : hi;
                }
            }

            g = hi;
            depth = hi - lo + c->sink;
        }

        if (!c->level && !stepped) {
            box_pcg_along_ground(ctx, a, &ga);
            box_pcg_along_ground(ctx, b, &gb);
            roll = atan2f(gb - ga, half * 2.0f);
        }

        if (known) {
            at[1] = g - c->sink;
        }
    } else if (!c->level) {
        roll = atan2f(dir[1], hl);
    }

    if (ctx->stations) {
        box_pcg_along_station(ctx, kind, name, prefab, at, hx, hz, yaw, half, stretch,
            length);
        goto done;
    }

    at[1] += c->offset[1];
    float scale = c->scale_min + (c->scale_max - c->scale_min) *
        (float)box_pcg_along_random(seed, name, BOX_PCG_ALONG_SALT_SCALE);
    box_pcg_placement_t *inst = ecs_vec_append_t(NULL, ctx->out, box_pcg_placement_t);
    ecs_os_memset_t(inst, 0, box_pcg_placement_t);
    inst->group = -1;
    ecs_os_strncpy(inst->name, name, ECS_SIZEOF(inst->name) - 1);
    inst->name[ECS_SIZEOF(inst->name) - 1] = '\0';
    inst->id = box_pcg_along_hash(0xCBF29CE484222325ull, inst->name,
        ecs_os_strlen(inst->name));
    inst->item = (int32_t)kind;
    inst->prefab = prefab;
    inst->p = (Position){ at[0], at[1], at[2] };
    inst->r = (Rotation){ 0, yaw, ctx->flip ? -roll : roll };
    inst->s = (Scale){ scale * stretch, scale, scale };
    if (kind == BoxAlongItem) {
        ctx->status.items ++;
    } else if (kind == BoxAlongPoint) {
        ctx->status.points ++;
    }

    if (stepped && c->skirt && depth > 0.01f &&
        ecs_vec_count(ctx->out) < BOX_PCG_ALONG_MAX)
    {
        box_pcg_placement_t *skirt = ecs_vec_append_t(NULL, ctx->out,
            box_pcg_placement_t);
        *skirt = ecs_vec_last_t(ctx->out, box_pcg_placement_t)[-1];
        snprintf(skirt->name, ECS_SIZEOF(skirt->name), "skirt%s", name + 4);
        skirt->id = box_pcg_along_hash(0xCBF29CE484222325ull, skirt->name,
            ecs_os_strlen(skirt->name));
        skirt->item = (int32_t)BoxAlongSkirt;
        skirt->prefab = c->skirt;
        skirt->p.y = at[1] - c->offset[1];
        skirt->s = (Scale){ (length > 0 ? length : 1.0f) * stretch * scale, depth, scale };
        skirt->r.z = 0;
        ctx->status.skirts ++;
    }

done:
    return;
}

/** Pick an item by weight among those of a length, any length when length is negative.
 *
 * @param ctx The PathPlace
 * @param name Name of the slot
 * @param length The length
 * @return Index of the item, -1 for none
 */
static int32_t box_pcg_along_pick(
    const box_pcg_along_ctx_t *ctx,
    const char *name,
    float length)
{
    const PathPlace *c = ctx->config;
    float total = 0, r;
    int32_t result = -1, i;
    for (i = 0; i < BOX_WORLD_PATH_ITEMS; i ++) {
        if (c->items[i].prefab && (length < 0 || c->items[i].length == length)) {
            total += c->items[i].weight > 0 ? c->items[i].weight : 1.0f;
        }
    }

    r = (float)box_pcg_along_random(c->seed, name, BOX_PCG_ALONG_SALT_ITEM) * total;
    for (i = 0; i < BOX_WORLD_PATH_ITEMS && total > 0; i ++) {
        if (!c->items[i].prefab || (length >= 0 && c->items[i].length != length)) {
            continue;
        }

        result = i;
        r -= c->items[i].weight > 0 ? c->items[i].weight : 1.0f;
        if (r < 0) {
            break;
        }
    }

    return result;
}

/** Whether a point of the path has a prefab of the at list, which items keep clear of.
 *
 * @param ctx The PathPlace
 * @param i Index of the point, wrapped for a closed path
 * @return Whether it does
 */
static bool box_pcg_along_point_taken(
    const box_pcg_along_ctx_t *ctx,
    int32_t i)
{
    const PathPlace *c = ctx->config;
    bool result = false;
    int32_t a;
    if (ctx->arc->closed) {
        i = ((i % ctx->points) + ctx->points) % ctx->points;
    }

    for (a = 0; a < BOX_WORLD_PATH_AT && i >= 0 && i < ctx->points; a ++) {
        int32_t at = c->at[a].point < 0 ? ctx->points + c->at[a].point : c->at[a].point;
        result |= c->at[a].prefab && at == i;
    }

    return result;
}

/** Place the joints and at prefabs at the points of the path.
 *
 * @param ctx The PathPlace
 */
static void box_pcg_along_points(
    box_pcg_along_ctx_t *ctx)
{
    const box_path_arc_t *arc = ctx->arc;
    int32_t i;
    for (i = 0; i < ctx->points; i ++) {
        ecs_entity_t prefab = box_pcg_along_point_prefab(ctx, i);
        vec3 p, din, dout, dir;
        char name[32];
        if (!prefab) {
            continue;
        }

        box_pcg_along_point(ctx, i, p);
        bool has_in = arc->closed || i > 0, has_out = arc->closed || i < arc->count;
        if (has_in) {
            box_pcg_along_segment_dir(ctx, (i + arc->count - 1) % arc->count, true, din);
        }

        if (has_out) {
            box_pcg_along_segment_dir(ctx, i % arc->count, false, dout);
        }

        if (has_in && has_out) {
            glm_vec3_add(din, dout, dir);
            dir[1] = 0;
            if (glm_vec3_norm2(dir) < 1e-8f) {
                glm_vec3_copy(dout, dir);
            }
        } else {
            glm_vec3_copy(has_in ? din : dout, dir);
        }

        snprintf(name, ECS_SIZEOF(name), "point_%d", i);
        box_pcg_along_add(ctx, BoxAlongPoint, name, prefab, p, dir, 0, 1);
    }
}

/** Distance along the path to the nearest point with a prefab of the at list.
 *
 * @param ctx The PathPlace
 * @param d The distance along the path
 * @return The distance to the point, a large value without one
 */
static float box_pcg_along_point_gap(
    const box_pcg_along_ctx_t *ctx,
    float d)
{
    float result = 1e30f;
    int32_t i;
    for (i = 0; i < ctx->points; i ++) {
        if (!box_pcg_along_point_taken(ctx, i)) {
            continue;
        }

        float g = fabsf(d - ctx->arc->anchors[i]);
        if (ctx->arc->closed) {
            float w = ctx->arc->total - g;
            g = w < g ? w : g;
        }

        result = g < result ? g : result;
    }

    return result;
}

/** Place items every spacing meters along the path.
 *
 * @param ctx The PathPlace
 */
static void box_pcg_along_spacing(
    box_pcg_along_ctx_t *ctx)
{
    const PathPlace *c = ctx->config;
    float total = ctx->arc->total, step = c->spacing, first = c->start;
    int32_t n, k;
    if (!(step > 0) || !isfinite(step)) {
        goto done;
    }

    if (ctx->arc->closed) {
        n = (int32_t)roundf(total / step);
        n = n < 1 ? 1 : n;
        step = total / (float)n;
        first = 0;
    } else {
        n = first <= total ? (int32_t)floorf((total - first) / step + 1e-4f) + 1 : 0;
    }

    if (n > BOX_PCG_ALONG_MAX) {
        ecs_warn("PathPlace: more than %d items, spacing too small for the path",
            BOX_PCG_ALONG_MAX);
        goto done;
    }

    for (k = 0; k < n; k ++) {
        float d = first + step * (float)k;
        char name[32];
        vec3 p, t;
        if (c->clearance > 0 && box_pcg_along_point_gap(ctx, d) < c->clearance) {
            continue;
        }

        snprintf(name, ECS_SIZEOF(name), "item_%d", k);
        int32_t item = box_pcg_along_pick(ctx, name, -1.0f);
        if (item < 0) {
            break;
        }

        box_pcg_along_eval(ctx, d, p, t);
        box_pcg_along_add(ctx, BoxAlongItem, name, c->items[item].prefab, p, t,
            c->items[item].length > 0 ? c->items[item].length : step, 1);
    }

done:
    return;
}

/** Fit items end to end along every segment of the path, longest first.
 *
 * Greedy from the longest length, then the sum with one more of the shortest; with stretch the
 * one whose stretch is nearest 1, else the one that fits.
 *
 * @param ctx The PathPlace
 */
static void box_pcg_along_fit(
    box_pcg_along_ctx_t *ctx)
{
    const PathPlace *c = ctx->config;
    const box_path_arc_t *arc = ctx->arc;
    float lengths[BOX_WORLD_PATH_ITEMS];
    int32_t kinds = 0, i, j, s;
    for (i = 0; i < BOX_WORLD_PATH_ITEMS; i ++) {
        float l = c->items[i].length;
        bool seen = false;
        if (!c->items[i].prefab || !(l > 0) || !isfinite(l)) {
            continue;
        }

        for (j = 0; j < kinds; j ++) {
            seen |= lengths[j] == l;
        }

        if (!seen) {
            lengths[kinds ++] = l;
        }
    }

    for (i = 1; i < kinds; i ++) {
        for (j = i; j > 0 && lengths[j] > lengths[j - 1]; j --) {
            float t = lengths[j];
            lengths[j] = lengths[j - 1];
            lengths[j - 1] = t;
        }
    }

    for (s = 0; s < arc->count && kinds; s ++) {
        float from = arc->anchors[s], to = arc->anchors[s + 1];
        float seq[BOX_PCG_ALONG_MAX / 16];
        int32_t count = 0, cap = BOX_PCG_ALONG_MAX / 16 - 1;
        float sum = 0;
        if (box_pcg_along_point_taken(ctx, s)) {
            from += c->clearance;
        }

        if (box_pcg_along_point_taken(ctx, s + 1)) {
            to -= c->clearance;
        }

        float avail = to - from;
        if (!(avail > 1e-4f)) {
            continue;
        }

        for (i = 0; i < kinds; i ++) {
            while (avail - sum >= lengths[i] - 1e-4f && count < cap) {
                seq[count ++] = lengths[i];
                sum += lengths[i];
            }
        }

        float shortest = lengths[kinds - 1];
        bool more = c->stretch && (count == 0 || fabsf(avail / sum - 1.0f) >
            fabsf(avail / (sum + shortest) - 1.0f));
        if (more && count < cap) {
            seq[count ++] = shortest;
            sum += shortest;
        }

        if (!count) {
            continue;
        }

        float stretch = c->stretch ? avail / sum : 1.0f;
        float cursor = from + (c->stretch ? 0 : (avail - sum) * 0.5f);
        for (j = 0; j < count; j ++) {
            float d0 = cursor, d1 = cursor + seq[j] * stretch;
            vec3 a, b, mid, dir;
            char name[32];
            cursor = d1;
            snprintf(name, ECS_SIZEOF(name), "item_%d_%d", s, j);
            int32_t item = box_pcg_along_pick(ctx, name, seq[j]);
            if (item < 0) {
                continue;
            }

            box_pcg_along_eval(ctx, d0, a, NULL);
            box_pcg_along_eval(ctx, d1, b, NULL);
            glm_vec3_center(a, b, mid);
            glm_vec3_sub(b, a, dir);
            float chord = glm_vec3_norm(dir);
            if (chord < 1e-6f) {
                box_pcg_along_eval(ctx, (d0 + d1) * 0.5f, NULL, dir);
            }

            box_pcg_along_add(ctx, BoxAlongItem, name, c->items[item].prefab, mid, dir,
                seq[j], c->stretch && chord > 1e-6f ? chord / seq[j] : stretch);
        }
    }
}

/** Twice the signed area in XZ of the polygon of the points of a closed path.
 *
 * @param ctx The PathPlace
 * @return The area, positive when the path turns from +X toward +Z
 */
static float box_pcg_along_area(
    const box_pcg_along_ctx_t *ctx)
{
    const box_path_arc_t *arc = ctx->arc;
    double result = 0;
    int32_t i, n = arc->samples;
    vec3 a, b;
    box_pcg_along_eval(ctx, 0, a, NULL);
    for (i = 1; i <= n; i ++) {
        box_pcg_along_eval(ctx, i < n ? arc->lengths[i] : 0, b, NULL);
        result += (double)a[0] * b[2] - (double)b[0] * a[2];
        glm_vec3_copy(b, a);
    }

    return (float)result;
}

/** Check whether the heights of the ground are resident under the path, asking the terrain
 * for them when not, unless the evaluation is a refresh.
 *
 * @param ctx The PathPlace
 * @return Whether they are, always without a terrain
 */
static bool box_pcg_along_ground_ready(
    const box_pcg_along_ctx_t *ctx)
{
    const PathPlace *c = ctx->config;
    double lo[2] = {1e300, 1e300}, hi[2] = {-1e300, -1e300}, margin = 2.0;
    int32_t i;
    bool result = true;
    if (!ctx->terrain || c->ground_mode == PathGroundNone) {
        goto done;
    }

    for (i = 0; i < BOX_WORLD_PATH_ITEMS; i ++) {
        double l = (double)c->items[i].length;
        margin = l > margin ? l : margin;
    }

    margin += fabs((double)c->offset[0]) + fabs((double)c->offset[2]) +
        (double)c->jitter_offset;
    for (i = 0; i < ctx->arc->samples; i ++) {
        vec3 p, turned;
        box_pcg_along_eval(ctx, ctx->arc->lengths[i], p, NULL);
        glm_mat3_mulv(ECS_CONST_CAST(vec3*, ctx->basis), p, turned);
        double x = ctx->origin[0] + turned[0] - ctx->frame[0];
        double z = ctx->origin[2] + turned[2] - ctx->frame[2];
        lo[0] = x < lo[0] ? x : lo[0];
        lo[1] = z < lo[1] ? z : lo[1];
        hi[0] = x > hi[0] ? x : hi[0];
        hi[1] = z > hi[1] ? z : hi[1];
    }

    lo[0] -= margin;
    lo[1] -= margin;
    hi[0] += margin;
    hi[1] += margin;
    result = box_terrain_resident(ctx->world, ctx->terrain, lo[0], lo[1], hi[0], hi[1]);
    if (!result && !ctx->refresh) {
        box_terrain_request(ctx->world, ctx->terrain, lo[0], lo[1], hi[0], hi[1]);
    }

done:
    return result;
}

/** Evaluate a PathPlace: its instances on the ground, or its stations for the GPU to ground.
 *
 * @param world The world
 * @param e The PathPlace entity
 * @param config The PathPlace
 * @param refresh Whether the evaluation is a refresh for a change of the terrains only
 * @param stations Whether it finds stations
 * @param out Receives box_pcg_placement_t
 * @param status Receives the counts
 * @return Whether it finished, false while it waits for the ground
 */
static bool box_pcg_along_run(
    ecs_world_t *world,
    ecs_entity_t e,
    const PathPlace *config,
    bool refresh,
    bool stations,
    ecs_vec_t *out,
    PathPlaceStatus *status)
{
    box_pcg_along_ctx_t ctx = {
        .world = world, .entity = e, .config = config, .refresh = refresh,
        .stations = stations, .out = out };
    ecs_entity_t pe = box_pcg_along_path(e, config);
    bool result = true;
    ctx.arc = box_path_arc_get(world, pe);
    if (!ctx.arc || !ctx.arc->valid) {
        ctx.status.invalid = true;
        goto done;
    }

    ctx.flat = !ecs_has(world, pe, Path3D);
    ctx.points = ctx.arc->count + (ctx.arc->closed ? 0 : 1);
    ctx.status.length = ctx.arc->total;
    bool outward = ctx.arc->closed && box_pcg_along_area(&ctx) > 0;
    switch (config->side) {
    case PathSideOutside: ctx.flip = outward; break;
    case PathSideInside: ctx.flip = ctx.arc->closed ? !outward : true; break;
    case PathSideLeft: ctx.flip = true; break;
    default: ctx.flip = false; break;
    }

    glm_mat3_identity(ctx.basis);
    if (config->ground_mode != PathGroundNone) {
        WorldTransform buf;
        const WorldTransform *wt = box_transform_world(world, e, &buf);
        if (wt && fabsf(glm_mat3_det(ECS_CONST_CAST(vec3*, wt->basis))) > 1e-12f) {
            glm_mat3_copy(ECS_CONST_CAST(vec3*, wt->basis), ctx.basis);
        }

        box_world_position(world, e, ctx.origin);
        ctx.scene = box_view_scene_of(world, e);
        ctx.terrain = box_pcg_terrain(world, config->ground);
        if (ctx.terrain) {
            box_terrain_origin(world, ctx.terrain, ctx.frame);
        }

        result = stations || box_pcg_along_ground_ready(&ctx);
    }

    if (result) {
        box_pcg_along_points(&ctx);
        if (config->mode == PathPlaceSpacing) {
            box_pcg_along_spacing(&ctx);
        } else if (config->mode == PathPlaceFit) {
            box_pcg_along_fit(&ctx);
        }
    }

done:
    if (result) {
        *status = ctx.status;
    }

    return result;
}

bool box_pcg_along(
    ecs_world_t *world,
    ecs_entity_t e,
    const PathPlace *config,
    bool refresh,
    ecs_vec_t *out,
    PathPlaceStatus *status)
{
    return box_pcg_along_run(world, e, config, refresh, false, out, status);
}

bool box_pcg_along_stations(
    ecs_world_t *world,
    ecs_entity_t e,
    const PathPlace *config,
    ecs_vec_t *out,
    PathPlaceStatus *status)
{
    bool result = box_pcg_along_run(world, e, config, false, true, out, status);

    return result && !status->invalid;
}
