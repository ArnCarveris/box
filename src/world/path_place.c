/**
 * @file world/path_place.c
 * @brief PathPlace: instances of prefabs along a path, at a spacing, fitted end to end between
 * its points or at its points, on the ground or at the height of the path. The instances are
 * named children of the PathPlace entity, one per slot, so that they can be selected and keep
 * what is set on them across evaluations.
 */

#include "world.h"
#include "../terrain/terrain.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

/** Instances an evaluation places at most */
#define BOX_PATH_PLACE_MAX (4096)

/** Meters above the path that the ray into the meshes below starts */
#define BOX_PATH_PLACE_PROBE (10.0f)

/** Salts of the random values of a slot */
#define BOX_PATH_PLACE_SALT_ITEM (1u)
#define BOX_PATH_PLACE_SALT_YAW (2u)
#define BOX_PATH_PLACE_SALT_X (3u)
#define BOX_PATH_PLACE_SALT_Z (4u)
#define BOX_PATH_PLACE_SALT_SCALE (5u)

ECS_TAG_DECLARE(PathPlaced);

/** The hash of a value of a prefab when the instances got it */
typedef struct box_path_place_value_t {
    ecs_entity_t entity;       /**< The prefab or a descendant */
    ecs_id_t id;               /**< The component or tag */
    uint64_t hash;             /**< Hash of the value */
} box_path_place_value_t;

/** Engine state of a PathPlace, added with it */
typedef struct PathPlaceState {
    uint64_t hash;             /**< Hash of the inputs of the last finished evaluation */
    bool done;                 /**< Whether hash belongs to a finished evaluation */
    uint64_t terrain;          /**< box_terrain_revision at the last finished evaluation */
    uint64_t placed;           /**< Hash of the instances of the last finished evaluation */
    int32_t evaluations;       /**< Finished evaluations */
    ecs_vec_t instances;       /**< ecs_entity_t of the instances it placed */
    ecs_vec_t values;          /**< box_path_place_value_t of the prefabs of the instances, by
                                *   entity and id */
    uint64_t prefabs;          /**< Revision of the prefabs the values are of */
} PathPlaceState;

static ECS_COMPONENT_DECLARE(PathPlaceState);

/** What an instance is */
typedef enum box_path_place_kind_t {
    BoxPathPlaceItem,          /**< An item between the points */
    BoxPathPlacePoint,         /**< A joint or an at prefab at a point */
    BoxPathPlaceSkirt          /**< A skirt under a stepped item */
} box_path_place_kind_t;

/** An instance waiting for creation */
typedef struct box_path_place_inst_t {
    char name[32];             /**< Name of the slot */
    box_path_place_kind_t kind; /**< What it is */
    ecs_entity_t prefab;       /**< The prefab */
    Position p;                /**< Position in the space of the PathPlace entity */
    Rotation r;                /**< Rotation */
    Scale s;                   /**< Scale */
} box_path_place_inst_t;

/** A PathPlace prepared for an evaluation */
typedef struct box_path_place_ctx_t {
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
                                *   not asked for, and a missing ground keeps the instances */
    ecs_vec_t out;             /**< box_path_place_inst_t */
    PathPlaceStatus status;    /**< Counts */
} box_path_place_ctx_t;

/** Construct PathPlace values with the defaults, their padding zero so that the system can
 * hash a value by its bytes.
 *
 * @param ptr The components
 * @param count Number of components
 * @param ti Type info
 */
static void box_path_place_ctor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    PathPlace *values = ptr;
    int32_t i;
    (void)ti;
    ecs_os_memset(values, 0, ECS_SIZEOF(PathPlace) * count);
    for (i = 0; i < count; i ++) {
        values[i].spacing = 1;
        values[i].stretch = true;
        values[i].scale_min = 1;
        values[i].scale_max = 1;
        values[i].level = true;
    }
}

/** Construct PathPlaceState values without instances.
 *
 * @param ptr The components
 * @param count Number of components
 * @param ti Type info
 */
static void box_path_place_state_ctor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    PathPlaceState *values = ptr;
    int32_t i;
    (void)ti;
    ecs_os_memset(values, 0, ECS_SIZEOF(PathPlaceState) * count);
    for (i = 0; i < count; i ++) {
        ecs_vec_init_t(NULL, &values[i].instances, ecs_entity_t, 0);
        ecs_vec_init_t(NULL, &values[i].values, box_path_place_value_t, 0);
    }
}

/** Free the instance lists of PathPlaceState values, without deleting the instances.
 *
 * @param ptr The components
 * @param count Number of components
 * @param ti Type info
 */
static void box_path_place_state_dtor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    PathPlaceState *values = ptr;
    int32_t i;
    (void)ti;
    for (i = 0; i < count; i ++) {
        ecs_vec_fini_t(NULL, &values[i].instances, ecs_entity_t);
        ecs_vec_fini_t(NULL, &values[i].values, box_path_place_value_t);
    }
}

/** Move PathPlaceState values, the instances and the values of their prefabs with them.
 *
 * @param dst_ptr The destination components, constructed
 * @param src_ptr The source components, left without instances
 * @param count Number of components
 * @param ti Type info
 */
static void box_path_place_state_move(
    void *dst_ptr,
    void *src_ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    PathPlaceState *dst = dst_ptr, *src = src_ptr;
    int32_t i;
    (void)ti;
    for (i = 0; i < count; i ++) {
        ecs_vec_fini_t(NULL, &dst[i].instances, ecs_entity_t);
        ecs_vec_fini_t(NULL, &dst[i].values, box_path_place_value_t);
        dst[i] = src[i];
        ecs_vec_init_t(NULL, &src[i].instances, ecs_entity_t, 0);
        ecs_vec_init_t(NULL, &src[i].values, box_path_place_value_t, 0);
    }
}

/** Copy PathPlaceState values as new ones: the instances belong to the source, so the copy owns
 * none and evaluates again.
 *
 * @param dst_ptr The destination components, constructed
 * @param src_ptr The source components
 * @param count Number of components
 * @param ti Type info
 */
static void box_path_place_state_copy(
    void *dst_ptr,
    const void *src_ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    (void)src_ptr;
    box_path_place_state_dtor(dst_ptr, count, ti);
    box_path_place_state_ctor(dst_ptr, count, ti);
}

/** Whether a script declares an entity.
 *
 * @param world The world
 * @param e The entity
 * @return Whether it does
 */
static bool box_path_place_declared(
    const ecs_world_t *world,
    ecs_entity_t e)
{
    return ecs_id(EcsScript) && ecs_has_pair(world, e, ecs_id(EcsScript), EcsWildcard);
}

/** Take an instance out of its slot: delete it, or when a script declares it, which keeps its
 * overrides for when the slot comes back, take away what the engine gave it.
 *
 * @param world The world
 * @param e The instance
 */
static void box_path_place_release(
    ecs_world_t *world,
    ecs_entity_t e)
{
    if (!ecs_is_alive(world, e)) {
        goto done;
    }

    if (!box_path_place_declared(world, e)) {
        ecs_delete(world, e);
        goto done;
    }

    ecs_entity_t children[64];
    int32_t n = 0, i;
    ecs_iter_t it = ecs_children(world, e);
    while (ecs_children_next(&it)) {
        for (i = 0; i < it.count && n < 64; i ++) {
            if (!box_path_place_declared(world, it.entities[i])) {
                children[n ++] = it.entities[i];
            }
        }
    }

    for (i = 0; i < n; i ++) {
        ecs_delete(world, children[i]);
    }

    ecs_remove_pair(world, e, EcsIsA, EcsWildcard);
    ecs_remove(world, e, PathPlaced);

done:
    return;
}

/** Release a list of instances.
 *
 * @param world The world
 * @param instances The ecs_entity_t
 */
static void box_path_place_release_all(
    ecs_world_t *world,
    const ecs_vec_t *instances)
{
    const ecs_entity_t *entities = ecs_vec_first_t(instances, ecs_entity_t);
    int32_t i, count = ecs_vec_count(instances);
    for (i = 0; i < count; i ++) {
        box_path_place_release(world, entities[i]);
    }
}

/** Release the instances of PathPlace entities whose PathPlace is removed.
 *
 * @param it The iterator
 */
static void box_path_place_on_remove(
    ecs_iter_t *it)
{
    int32_t i;
    if (ecs_is_fini(it->world)) {
        goto done;
    }

    for (i = 0; i < it->count; i ++) {
        PathPlaceState *state = ecs_get_mut(it->world, it->entities[i], PathPlaceState);
        if (state) {
            box_path_place_release_all(it->world, &state->instances);
            ecs_vec_clear(&state->instances);
            state->done = false;
        }
    }

done:
    return;
}

/** Add bytes to a FNV-1a hash.
 *
 * @param h The hash
 * @param data The bytes
 * @param size Number of bytes
 * @return The hash
 */
static uint64_t box_path_place_hash(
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
static double box_path_place_random(
    int32_t seed,
    const char *name,
    uint32_t salt)
{
    uint64_t h = box_path_place_hash(0xCBF29CE484222325ull, name, ecs_os_strlen(name));
    h = box_random_mix(h ^ ((uint64_t)(uint32_t)seed << 32) ^ salt);

    return box_random_double(box_random_mix(h));
}

/** Get the path entity of a PathPlace.
 *
 * @param e The PathPlace entity
 * @param config The PathPlace
 * @return The entity with the path
 */
static ecs_entity_t box_path_place_path(
    ecs_entity_t e,
    const PathPlace *config)
{
    return config->path ? config->path : e;
}

/** Hash what an evaluation of a PathPlace depends on: the PathPlace, its path and, when it
 * places on the ground, the place of the entity in the world.
 *
 * @param world The world
 * @param e The PathPlace entity
 * @param config The PathPlace
 * @return The hash
 */
static uint64_t box_path_place_inputs(
    const ecs_world_t *world,
    ecs_entity_t e,
    const PathPlace *config)
{
    uint64_t h = box_path_place_hash(0xCBF29CE484222325ull, config, ECS_SIZEOF(PathPlace));
    ecs_entity_t pe = box_path_place_path(e, config);
    const Path3D *p3 = ecs_is_alive(world, pe) ? ecs_get(world, pe, Path3D) : NULL;
    const Path2D *p2 = !p3 && ecs_is_alive(world, pe) ? ecs_get(world, pe, Path2D) : NULL;
    h = box_path_place_hash(h, &pe, ECS_SIZEOF(ecs_entity_t));
    if (p3) {
        h = box_path_place_hash(h, p3->start, ECS_SIZEOF(vec3));
        h = box_path_place_hash(h, &p3->closed, ECS_SIZEOF(bool));
        h = box_path_place_hash(h, ecs_vec_first(&p3->segments),
            ecs_vec_count(&p3->segments) * ECS_SIZEOF(PathSegment3D));
    } else if (p2) {
        h = box_path_place_hash(h, p2->start, ECS_SIZEOF(vec2));
        h = box_path_place_hash(h, &p2->closed, ECS_SIZEOF(bool));
        h = box_path_place_hash(h, ecs_vec_first(&p2->segments),
            ecs_vec_count(&p2->segments) * ECS_SIZEOF(PathSegment2D));
    }

    if (config->ground_mode != PathGroundNone) {
        WorldTransform buf;
        const WorldTransform *wt = box_transform_world(world, e, &buf);
        dvec3 position = {0, 0, 0};
        box_world_position(world, e, position);
        h = box_path_place_hash(h, position, ECS_SIZEOF(dvec3));
        if (wt) {
            h = box_path_place_hash(h, wt->basis, ECS_SIZEOF(mat3));
        }
    }

    return h;
}

/** Map a point of the path to the space of the PathPlace entity: a Path2D lies in XZ.
 *
 * @param ctx The PathPlace
 * @param in The point of the path
 * @param out Receives the point, may alias in
 */
static void box_path_place_map(
    const box_path_place_ctx_t *ctx,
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
static void box_path_place_eval(
    const box_path_place_ctx_t *ctx,
    float distance,
    vec3 point,
    vec3 tangent)
{
    box_path_arc_eval(ctx->arc, distance, point, tangent);
    if (point) {
        box_path_place_map(ctx, point, point);
    }

    if (tangent) {
        box_path_place_map(ctx, tangent, tangent);
    }
}

/** Get a point of the path.
 *
 * @param ctx The PathPlace
 * @param i Index of the point, 0 to points - 1
 * @param out Receives the point
 */
static void box_path_place_point(
    const box_path_place_ctx_t *ctx,
    int32_t i,
    vec3 out)
{
    const box_path_arc_t *arc = ctx->arc;
    if (i < arc->count) {
        glm_vec3_copy(arc->cubics[i][0], out);
    } else {
        glm_vec3_copy(arc->cubics[arc->count - 1][3], out);
    }

    box_path_place_map(ctx, out, out);
}

/** Get the direction of a segment where it leaves its start or reaches its end.
 *
 * @param ctx The PathPlace
 * @param segment The segment
 * @param end Whether at its end
 * @param out Receives the unit direction
 */
static void box_path_place_segment_dir(
    const box_path_place_ctx_t *ctx,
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

    box_path_place_map(ctx, out, out);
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
static ecs_entity_t box_path_place_point_prefab(
    const box_path_place_ctx_t *ctx,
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
static bool box_path_place_ground(
    const box_path_place_ctx_t *ctx,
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
        vec3 from = {(float)wx, (float)(wy + BOX_PATH_PLACE_PROBE), (float)wz};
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
static void box_path_place_add(
    box_path_place_ctx_t *ctx,
    box_path_place_kind_t kind,
    const char *name,
    ecs_entity_t prefab,
    const vec3 p,
    const vec3 dir,
    float length,
    float stretch)
{
    const PathPlace *c = ctx->config;
    int32_t seed = c->seed;
    if (ecs_vec_count(&ctx->out) >= BOX_PATH_PLACE_MAX) {
        goto done;
    }

    float yaw = atan2f(-dir[2], dir[0]) + (ctx->flip ? GLM_PIf : 0.0f) +
        glm_rad(c->yaw);
    if (c->jitter_yaw != 0) {
        yaw += glm_rad(c->jitter_yaw) *
            (float)(box_path_place_random(seed, name, BOX_PATH_PLACE_SALT_YAW) * 2.0 - 1.0);
    }

    float ox = c->offset[0], oz = c->offset[2];
    if (c->jitter_offset != 0) {
        ox += c->jitter_offset *
            (float)(box_path_place_random(seed, name, BOX_PATH_PLACE_SALT_X) * 2.0 - 1.0);
        oz += c->jitter_offset *
            (float)(box_path_place_random(seed, name, BOX_PATH_PLACE_SALT_Z) * 2.0 - 1.0);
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
    bool stepped = c->ground_mode == PathGroundStepped && kind == BoxPathPlaceItem;
    if (c->ground_mode != PathGroundNone) {
        float g = at[1], ga = at[1], gb = at[1], lo = 0, hi = 0;
        int32_t k;
        bool known = box_path_place_ground(ctx, at, &g);
        if (stepped) {
            lo = hi = g;
            for (k = 0; k <= 4; k ++) {
                vec3 q;
                float gq = g;
                glm_vec3_lerp(a, b, (float)k / 4.0f, q);
                if (box_path_place_ground(ctx, q, &gq)) {
                    known = true;
                    lo = gq < lo ? gq : lo;
                    hi = gq > hi ? gq : hi;
                }
            }

            g = hi;
            depth = hi - lo + c->sink;
        }

        if (!c->level && !stepped) {
            box_path_place_ground(ctx, a, &ga);
            box_path_place_ground(ctx, b, &gb);
            roll = atan2f(gb - ga, half * 2.0f);
        }

        if (known) {
            at[1] = g - c->sink;
        }
    } else if (!c->level) {
        roll = atan2f(dir[1], hl);
    }

    at[1] += c->offset[1];
    float scale = c->scale_min + (c->scale_max - c->scale_min) *
        (float)box_path_place_random(seed, name, BOX_PATH_PLACE_SALT_SCALE);
    box_path_place_inst_t *inst = ecs_vec_append_t(NULL, &ctx->out, box_path_place_inst_t);
    ecs_os_strncpy(inst->name, name, ECS_SIZEOF(inst->name) - 1);
    inst->name[ECS_SIZEOF(inst->name) - 1] = '\0';
    inst->kind = kind;
    inst->prefab = prefab;
    inst->p = (Position){ at[0], at[1], at[2] };
    inst->r = (Rotation){ 0, yaw, ctx->flip ? -roll : roll };
    inst->s = (Scale){ scale * stretch, scale, scale };
    if (kind == BoxPathPlaceItem) {
        ctx->status.items ++;
    } else if (kind == BoxPathPlacePoint) {
        ctx->status.points ++;
    }

    if (stepped && c->skirt && depth > 0.01f &&
        ecs_vec_count(&ctx->out) < BOX_PATH_PLACE_MAX)
    {
        box_path_place_inst_t *skirt = ecs_vec_append_t(NULL, &ctx->out,
            box_path_place_inst_t);
        *skirt = ecs_vec_last_t(&ctx->out, box_path_place_inst_t)[-1];
        snprintf(skirt->name, ECS_SIZEOF(skirt->name), "skirt%s", name + 4);
        skirt->kind = BoxPathPlaceSkirt;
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
static int32_t box_path_place_pick(
    const box_path_place_ctx_t *ctx,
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

    r = (float)box_path_place_random(c->seed, name, BOX_PATH_PLACE_SALT_ITEM) * total;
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
static bool box_path_place_point_taken(
    const box_path_place_ctx_t *ctx,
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
static void box_path_place_points(
    box_path_place_ctx_t *ctx)
{
    const box_path_arc_t *arc = ctx->arc;
    int32_t i;
    for (i = 0; i < ctx->points; i ++) {
        ecs_entity_t prefab = box_path_place_point_prefab(ctx, i);
        vec3 p, din, dout, dir;
        char name[32];
        if (!prefab) {
            continue;
        }

        box_path_place_point(ctx, i, p);
        bool has_in = arc->closed || i > 0, has_out = arc->closed || i < arc->count;
        if (has_in) {
            box_path_place_segment_dir(ctx, (i + arc->count - 1) % arc->count, true, din);
        }

        if (has_out) {
            box_path_place_segment_dir(ctx, i % arc->count, false, dout);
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
        box_path_place_add(ctx, BoxPathPlacePoint, name, prefab, p, dir, 0, 1);
    }
}

/** Distance along the path to the nearest point with a prefab of the at list.
 *
 * @param ctx The PathPlace
 * @param d The distance along the path
 * @return The distance to the point, a large value without one
 */
static float box_path_place_point_gap(
    const box_path_place_ctx_t *ctx,
    float d)
{
    float result = 1e30f;
    int32_t i;
    for (i = 0; i < ctx->points; i ++) {
        if (!box_path_place_point_taken(ctx, i)) {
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
static void box_path_place_spacing(
    box_path_place_ctx_t *ctx)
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

    if (n > BOX_PATH_PLACE_MAX) {
        ecs_warn("PathPlace: more than %d items, spacing too small for the path",
            BOX_PATH_PLACE_MAX);
        goto done;
    }

    for (k = 0; k < n; k ++) {
        float d = first + step * (float)k;
        char name[32];
        vec3 p, t;
        if (c->clearance > 0 && box_path_place_point_gap(ctx, d) < c->clearance) {
            continue;
        }

        snprintf(name, ECS_SIZEOF(name), "item_%d", k);
        int32_t item = box_path_place_pick(ctx, name, -1.0f);
        if (item < 0) {
            break;
        }

        box_path_place_eval(ctx, d, p, t);
        box_path_place_add(ctx, BoxPathPlaceItem, name, c->items[item].prefab, p, t,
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
static void box_path_place_fit(
    box_path_place_ctx_t *ctx)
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
        float seq[BOX_PATH_PLACE_MAX / 16];
        int32_t count = 0, cap = BOX_PATH_PLACE_MAX / 16 - 1;
        float sum = 0;
        if (box_path_place_point_taken(ctx, s)) {
            from += c->clearance;
        }

        if (box_path_place_point_taken(ctx, s + 1)) {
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
            int32_t item = box_path_place_pick(ctx, name, seq[j]);
            if (item < 0) {
                continue;
            }

            box_path_place_eval(ctx, d0, a, NULL);
            box_path_place_eval(ctx, d1, b, NULL);
            glm_vec3_center(a, b, mid);
            glm_vec3_sub(b, a, dir);
            float chord = glm_vec3_norm(dir);
            if (chord < 1e-6f) {
                box_path_place_eval(ctx, (d0 + d1) * 0.5f, NULL, dir);
            }

            box_path_place_add(ctx, BoxPathPlaceItem, name, c->items[item].prefab, mid, dir,
                seq[j], c->stretch && chord > 1e-6f ? chord / seq[j] : stretch);
        }
    }
}

/** Twice the signed area in XZ of the polygon of the points of a closed path.
 *
 * @param ctx The PathPlace
 * @return The area, positive when the path turns from +X toward +Z
 */
static float box_path_place_area(
    const box_path_place_ctx_t *ctx)
{
    const box_path_arc_t *arc = ctx->arc;
    double result = 0;
    int32_t i, n = arc->samples;
    vec3 a, b;
    box_path_place_eval(ctx, 0, a, NULL);
    for (i = 1; i <= n; i ++) {
        box_path_place_eval(ctx, i < n ? arc->lengths[i] : 0, b, NULL);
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
static bool box_path_place_ground_ready(
    const box_path_place_ctx_t *ctx)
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
        box_path_place_eval(ctx, ctx->arc->lengths[i], p, NULL);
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

/** Hash the instances an evaluation found.
 *
 * @param ctx The PathPlace
 * @return The hash
 */
static uint64_t box_path_place_hash_out(
    const box_path_place_ctx_t *ctx)
{
    const box_path_place_inst_t *insts = ecs_vec_first_t(&ctx->out, box_path_place_inst_t);
    int32_t i, count = ecs_vec_count(&ctx->out);
    uint64_t h = box_path_place_hash(0xCBF29CE484222325ull, &count, ECS_SIZEOF(int32_t));
    for (i = 0; i < count; i ++) {
        const box_path_place_inst_t *inst = &insts[i];
        h = box_path_place_hash(h, inst->name, ecs_os_strlen(inst->name));
        h = box_path_place_hash(h, &inst->prefab, ECS_SIZEOF(ecs_entity_t));
        h = box_path_place_hash(h, &inst->p, ECS_SIZEOF(Position));
        h = box_path_place_hash(h, &inst->r, ECS_SIZEOF(Rotation));
        h = box_path_place_hash(h, &inst->s, ECS_SIZEOF(Scale));
    }

    return h;
}

/** Check that the instances of an evaluation are all still alive.
 *
 * @param world The world
 * @param owned The ecs_entity_t
 * @return Whether they are
 */
static bool box_path_place_intact(
    const ecs_world_t *world,
    const ecs_vec_t *owned)
{
    const ecs_entity_t *entities = ecs_vec_first_t(owned, ecs_entity_t);
    int32_t i, count = ecs_vec_count(owned);
    bool result = true;
    for (i = 0; i < count && result; i ++) {
        result = ecs_is_alive(world, entities[i]);
    }

    return result;
}

/** Create or update the instances of an evaluation and release those it no longer has.
 *
 * @param ctx The PathPlace
 * @param owned The ecs_entity_t of its instances, replaced
 */
static void box_path_place_apply(
    box_path_place_ctx_t *ctx,
    ecs_vec_t *owned)
{
    ecs_world_t *world = ctx->world;
    ecs_entity_t e = ctx->entity;
    const box_path_place_inst_t *insts = ecs_vec_first_t(&ctx->out, box_path_place_inst_t);
    int32_t i, j, count = ecs_vec_count(&ctx->out);
    ecs_vec_t next;
    ecs_vec_init_t(NULL, &next, ecs_entity_t, count);
    for (i = 0; i < count; i ++) {
        const box_path_place_inst_t *inst = &insts[i];
        if (!ecs_is_alive(world, inst->prefab)) {
            continue;
        }

        ecs_entity_t child = ecs_lookup_child(world, e, inst->name);
        if (child && !ecs_has_pair(world, child, EcsIsA, inst->prefab)) {
            if (box_path_place_declared(world, child)) {
                box_path_place_release(world, child);
            } else {
                ecs_delete(world, child);
                child = 0;
            }
        }

        if (!child) {
            child = ecs_entity(world, { .parent = e, .name = inst->name });
        }

        if (!ecs_has_pair(world, child, EcsIsA, inst->prefab)) {
            ecs_add_pair(world, child, EcsIsA, inst->prefab);
        }

        ecs_add(world, child, PathPlaced);
        ecs_set_ptr(world, child, Position, &inst->p);
        ecs_set_ptr(world, child, Rotation, &inst->r);
        ecs_set_ptr(world, child, Scale, &inst->s);
        *ecs_vec_append_t(NULL, &next, ecs_entity_t) = child;
    }

    const ecs_entity_t *old = ecs_vec_first_t(owned, ecs_entity_t);
    const ecs_entity_t *kept = ecs_vec_first_t(&next, ecs_entity_t);
    int32_t old_count = ecs_vec_count(owned), kept_count = ecs_vec_count(&next);
    for (i = 0; i < old_count; i ++) {
        bool keep = false;
        for (j = 0; j < kept_count && !keep; j ++) {
            keep = kept[j] == old[i];
        }

        if (!keep) {
            box_path_place_release(world, old[i]);
        }
    }

    ecs_vec_fini_t(NULL, owned, ecs_entity_t);
    *owned = next;
    ctx->status.instances = kept_count;
}

/** Whether an instance keeps a value of its prefab in step with the prefab: what instantiation
 * copies, without the place a PathPlace gives an instance and what an instance inherits.
 *
 * @param world The world
 * @param id The component or tag
 * @param root Whether the value is of the prefab, not of a descendant
 * @return Whether it does
 */
static bool box_path_place_synced(
    const ecs_world_t *world,
    ecs_id_t id,
    bool root)
{
    ecs_id_t flags = id & ECS_ID_FLAGS_MASK;
    ecs_entity_t c = ECS_IS_PAIR(id) ? ecs_pair_first(world, id) : id;
    bool result = (!flags || flags == ECS_PAIR) && id != EcsPrefab &&
        id != EcsOrderedChildren && c && c != EcsChildOf && c != EcsIsA &&
        c != ecs_id(EcsIdentifier) && c != ecs_id(EcsParent) && c != ecs_id(EcsTreeSpawner) &&
        (!ecs_id(EcsScript) || c != ecs_id(EcsScript)) &&
        !ecs_has_pair(world, c, EcsOnInstantiate, EcsDontInherit);

    return result && (!root || (c != ecs_id(Position) && c != ecs_id(Rotation) &&
        c != ecs_id(Scale) && !ecs_has_pair(world, c, EcsOnInstantiate, EcsInherit)));
}

/** Hash a value of an entity: the bytes of a value without hooks, else the text of its value.
 *
 * @param world The world
 * @param e The entity
 * @param id The component or tag, which the entity has
 * @param out Receives the hash
 * @return Whether the value has a hash
 */
static bool box_path_place_value_hash(
    const ecs_world_t *world,
    ecs_entity_t e,
    ecs_id_t id,
    uint64_t *out)
{
    const ecs_type_info_t *ti = ecs_get_type_info(world, id);
    uint64_t h = box_path_place_hash(0xCBF29CE484222325ull, &id, ECS_SIZEOF(ecs_id_t));
    bool result = true;
    if (ti && ti->size) {
        const void *ptr = ecs_get_id(world, e, id);
        if (!ptr) {
            result = false;
        } else if (!ti->hooks.copy && !ti->hooks.dtor) {
            h = box_path_place_hash(h, ptr, ti->size);
        } else if (ecs_has(world, ti->component, EcsTypeSerializer)) {
            char *text = ecs_ptr_to_expr(world, ti->component, ptr);
            result = text != NULL;
            if (text) {
                h = box_path_place_hash(h, text, ecs_os_strlen(text));
                ecs_os_free(text);
            }
        } else {
            result = false;
        }
    }

    *out = h;

    return result;
}

/** Order values by entity, then by id.
 *
 * @param a A box_path_place_value_t
 * @param b A box_path_place_value_t
 * @return Their order
 */
static int box_path_place_value_cmp(
    const void *a,
    const void *b)
{
    const box_path_place_value_t *va = a, *vb = b;
    int result = (va->entity > vb->entity) - (va->entity < vb->entity);

    return result ? result : (va->id > vb->id) - (va->id < vb->id);
}

/** Find the value of an entity of a prefab.
 *
 * @param values The box_path_place_value_t, ordered
 * @param e The entity
 * @param id The component or tag
 * @return The value, NULL for none
 */
static const box_path_place_value_t* box_path_place_value_find(
    const ecs_vec_t *values,
    ecs_entity_t e,
    ecs_id_t id)
{
    box_path_place_value_t key = { .entity = e, .id = id };

    return bsearch(&key, ecs_vec_first(values), (size_t)ecs_vec_count(values),
        sizeof(box_path_place_value_t), box_path_place_value_cmp);
}

/** Get the children of an entity.
 *
 * @param world The world
 * @param e The entity
 * @param out Receives the ecs_entity_t, initialized
 */
static void box_path_place_children(
    const ecs_world_t *world,
    ecs_entity_t e,
    ecs_vec_t *out)
{
    ecs_vec_init_t(NULL, out, ecs_entity_t, 0);
    ecs_iter_t it = ecs_children(world, e);
    while (ecs_children_next(&it)) {
        int32_t i;
        for (i = 0; i < it.count; i ++) {
            *ecs_vec_append_t(NULL, out, ecs_entity_t) = it.entities[i];
        }
    }
}

/** Add the values of a prefab and its descendants.
 *
 * @param world The world
 * @param e The prefab or a descendant
 * @param root Whether e is the prefab
 * @param depth Depth of e below the prefab
 * @param values The box_path_place_value_t, appended to
 */
static void box_path_place_values_add(
    const ecs_world_t *world,
    ecs_entity_t e,
    bool root,
    int32_t depth,
    ecs_vec_t *values)
{
    const ecs_type_t *type = ecs_get_type(world, e);
    int32_t i, count = type ? type->count : 0;
    for (i = 0; i < count; i ++) {
        box_path_place_value_t v = { .entity = e, .id = type->array[i] };
        if (box_path_place_synced(world, v.id, root) &&
            box_path_place_value_hash(world, e, v.id, &v.hash))
        {
            *ecs_vec_append_t(NULL, values, box_path_place_value_t) = v;
        }
    }

    if (depth < 32) {
        ecs_vec_t children;
        box_path_place_children(world, e, &children);
        const ecs_entity_t *c = ecs_vec_first_t(&children, ecs_entity_t);
        for (i = 0; i < ecs_vec_count(&children); i ++) {
            box_path_place_values_add(world, c[i], false, depth + 1, values);
        }

        ecs_vec_fini_t(NULL, &children, ecs_entity_t);
    }
}

/** Take the values of the prefabs of instances.
 *
 * @param world The world
 * @param instances The ecs_entity_t of the instances
 * @param values Receives the box_path_place_value_t, ordered, initialized
 */
static void box_path_place_values_take(
    const ecs_world_t *world,
    const ecs_vec_t *instances,
    ecs_vec_t *values)
{
    ecs_vec_t prefabs;
    ecs_vec_init_t(NULL, &prefabs, ecs_entity_t, 0);
    ecs_vec_init_t(NULL, values, box_path_place_value_t, 0);
    const ecs_entity_t *insts = ecs_vec_first_t(instances, ecs_entity_t);
    int32_t i, j, count = ecs_vec_count(instances);
    for (i = 0; i < count; i ++) {
        ecs_entity_t prefab = ecs_is_alive(world, insts[i]) ?
            ecs_get_target(world, insts[i], EcsIsA, 0) : 0;
        const ecs_entity_t *seen = ecs_vec_first_t(&prefabs, ecs_entity_t);
        bool found = !prefab;
        for (j = 0; j < ecs_vec_count(&prefabs) && !found; j ++) {
            found = seen[j] == prefab;
        }

        if (!found) {
            *ecs_vec_append_t(NULL, &prefabs, ecs_entity_t) = prefab;
            box_path_place_values_add(world, prefab, true, 0, values);
        }
    }

    ecs_vec_fini_t(NULL, &prefabs, ecs_entity_t);
    if (ecs_vec_count(values) > 1) {
        qsort(ecs_vec_first(values), (size_t)ecs_vec_count(values),
            sizeof(box_path_place_value_t), box_path_place_value_cmp);
    }
}

/** Check whether two lists of values are the same.
 *
 * @param a The box_path_place_value_t
 * @param b The box_path_place_value_t
 * @return Whether they are
 */
static bool box_path_place_values_eq(
    const ecs_vec_t *a,
    const ecs_vec_t *b)
{
    int32_t count = ecs_vec_count(a);

    return count == ecs_vec_count(b) && (!count || !ecs_os_memcmp(ecs_vec_first(a),
        ecs_vec_first(b), count * ECS_SIZEOF(box_path_place_value_t)));
}

/** Give an instance and its descendants the values of its prefab that changed since the values
 * were taken, unless the instance overrides them: an instance overrides a value when it has
 * another value than the one the prefab had.
 *
 * @param world The world
 * @param inst The instance or a descendant
 * @param prefab The prefab or the descendant of the same name
 * @param root Whether inst is the instance
 * @param depth Depth of inst below the instance
 * @param values The box_path_place_value_t taken before the change, ordered
 */
static void box_path_place_sync(
    ecs_world_t *world,
    ecs_entity_t inst,
    ecs_entity_t prefab,
    bool root,
    int32_t depth,
    const ecs_vec_t *values)
{
    const ecs_type_t *type = ecs_get_type(world, prefab);
    int32_t i, count = type ? type->count : 0;
    ecs_id_t *ids = count ? ecs_os_malloc_n(ecs_id_t, count) : NULL;
    if (count) {
        ecs_os_memcpy_n(ids, type->array, ecs_id_t, count);
    }

    for (i = 0; i < count; i ++) {
        ecs_id_t id = ids[i];
        uint64_t h, cur;
        if (!box_path_place_synced(world, id, root) ||
            !box_path_place_value_hash(world, prefab, id, &h))
        {
            continue;
        }

        const box_path_place_value_t *old = box_path_place_value_find(values, prefab, id);
        bool owns = ecs_owns_id(world, inst, id);
        if (old ? (old->hash == h || !owns ||
            !box_path_place_value_hash(world, inst, id, &cur) || cur != old->hash) : owns)
        {
            continue;
        }

        const ecs_type_info_t *ti = ecs_get_type_info(world, id);
        if (ti && ti->size) {
            ecs_set_id(world, inst, id, ti->size, ecs_get_id(world, prefab, id));
        } else {
            ecs_add_id(world, inst, id);
        }
    }

    ecs_os_free(ids);

    box_path_place_value_t key = { .entity = prefab };
    const box_path_place_value_t *v = ecs_vec_first_t(values, box_path_place_value_t);
    int32_t n = ecs_vec_count(values), lo = 0, hi = n;
    while (lo < hi) {
        int32_t mid = (lo + hi) / 2;
        if (box_path_place_value_cmp(&v[mid], &key) < 0) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }

    for (i = lo; i < n && v[i].entity == prefab; i ++) {
        uint64_t cur;
        if (!ecs_owns_id(world, prefab, v[i].id) && ecs_owns_id(world, inst, v[i].id) &&
            box_path_place_value_hash(world, inst, v[i].id, &cur) && cur == v[i].hash)
        {
            ecs_remove_id(world, inst, v[i].id);
        }
    }

    if (depth < 32) {
        ecs_vec_t children;
        box_path_place_children(world, prefab, &children);
        const ecs_entity_t *c = ecs_vec_first_t(&children, ecs_entity_t);
        for (i = 0; i < ecs_vec_count(&children); i ++) {
            const char *name = ecs_get_name(world, c[i]);
            ecs_entity_t child = name ? ecs_lookup_child(world, inst, name) : 0;
            if (child) {
                box_path_place_sync(world, child, c[i], false, depth + 1, values);
            }
        }

        ecs_vec_fini_t(NULL, &children, ecs_entity_t);
    }
}

/** Give the instances of a PathPlace what their prefabs changed since it took their values, and
 * take the values again.
 *
 * @param world The world
 * @param e The PathPlace entity
 * @param revision Revision of the prefabs
 */
static void box_path_place_follow(
    ecs_world_t *world,
    ecs_entity_t e,
    uint64_t revision)
{
    PathPlaceState *state = ecs_get_mut(world, e, PathPlaceState);
    ecs_vec_t instances = state->instances, values = state->values, next;
    ecs_vec_init_t(NULL, &state->instances, ecs_entity_t, 0);
    ecs_vec_init_t(NULL, &state->values, box_path_place_value_t, 0);
    box_path_place_values_take(world, &instances, &next);
    if (!box_path_place_values_eq(&values, &next)) {
        const ecs_entity_t *insts = ecs_vec_first_t(&instances, ecs_entity_t);
        int32_t i, count = ecs_vec_count(&instances);
        for (i = 0; i < count; i ++) {
            ecs_entity_t prefab = ecs_is_alive(world, insts[i]) ?
                ecs_get_target(world, insts[i], EcsIsA, 0) : 0;
            if (prefab) {
                box_path_place_sync(world, insts[i], prefab, true, 0, &values);
            }
        }
    }

    ecs_vec_fini_t(NULL, &values, box_path_place_value_t);
    state = ecs_ensure(world, e, PathPlaceState);
    ecs_vec_fini_t(NULL, &state->instances, ecs_entity_t);
    ecs_vec_fini_t(NULL, &state->values, box_path_place_value_t);
    state->instances = instances;
    state->values = next;
    state->prefabs = revision;
}

/** Raise the revision of the prefabs for a change to a prefab.
 *
 * @param it The iterator of the observer
 */
static void box_path_place_prefab_changed(
    ecs_iter_t *it)
{
    uint64_t *revision = it->ctx;
    (*revision) ++;
}

/** Free the revision of the prefabs.
 *
 * @param ctx The revision
 */
static void box_path_place_revision_free(
    void *ctx)
{
    ecs_os_free(ctx);
}

/** Evaluate a PathPlace: wait for its ground, then place its instances unless they are the
 * instances it placed last.
 *
 * A refresh, for a change of the terrains only, does not ask for the ground and keeps the
 * instances where the ground is not resident.
 *
 * @param world The world
 * @param e The PathPlace entity
 * @param config The PathPlace
 * @param refresh Whether the evaluation is a refresh
 * @param owned The ecs_entity_t of its instances, replaced when it finishes
 * @param placed The hash of its last instances, updated
 * @param status Receives the counts, unchanged by a refresh that keeps the instances
 * @return Whether it finished, false while it waits for the ground
 */
static bool box_path_place_evaluate(
    ecs_world_t *world,
    ecs_entity_t e,
    const PathPlace *config,
    bool refresh,
    ecs_vec_t *owned,
    uint64_t *placed,
    PathPlaceStatus *status)
{
    box_path_place_ctx_t ctx = {
        .world = world, .entity = e, .config = config, .refresh = refresh };
    ecs_entity_t pe = box_path_place_path(e, config);
    bool result = true;
    uint64_t h;
    ecs_vec_init_t(NULL, &ctx.out, box_path_place_inst_t, 0);
    ctx.arc = box_path_arc_get(world, pe);
    if (!ctx.arc || !ctx.arc->valid) {
        ctx.status.invalid = true;
        goto apply;
    }

    ctx.flat = !ecs_has(world, pe, Path3D);
    ctx.points = ctx.arc->count + (ctx.arc->closed ? 0 : 1);
    ctx.status.length = ctx.arc->total;
    bool outward = ctx.arc->closed && box_path_place_area(&ctx) > 0;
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
        if (config->ground && ecs_id(Terrain) && ecs_is_alive(world, config->ground) &&
            ecs_has(world, config->ground, Terrain))
        {
            ctx.terrain = config->ground;
            box_terrain_origin(world, ctx.terrain, ctx.frame);
        }

        if (!box_path_place_ground_ready(&ctx)) {
            status->waiting = !refresh;
            result = refresh;
            goto done;
        }
    }

    box_path_place_points(&ctx);
    if (config->mode == PathPlaceSpacing) {
        box_path_place_spacing(&ctx);
    } else if (config->mode == PathPlaceFit) {
        box_path_place_fit(&ctx);
    }

apply:
    h = box_path_place_hash_out(&ctx);
    if (h != *placed || ctx.status.invalid || !box_path_place_intact(world, owned)) {
        box_path_place_apply(&ctx, owned);
        *placed = h;
    }

    ctx.status.instances = ecs_vec_count(owned);
    *status = ctx.status;
done:
    ecs_vec_fini_t(NULL, &ctx.out, box_path_place_inst_t);

    return result;
}

/** Evaluate the PathPlaces whose inputs changed since their last evaluation, and those that
 * wait for their ground.
 *
 * @param it The iterator of the system
 */
static void BoxWorldPathPlace(
    ecs_iter_t *it)
{
    ecs_world_t *world = it->world;
    uint64_t revision = ecs_id(Terrain) ? box_terrain_revision(world) : 0;
    uint64_t prefabs = *(const uint64_t*)it->ctx;
    ecs_vec_t pending, stale;
    ecs_vec_init_t(NULL, &pending, ecs_entity_t, 0);
    ecs_vec_init_t(NULL, &stale, ecs_entity_t, 0);
    while (ecs_query_next(it)) {
        const PathPlace *c = ecs_field(it, PathPlace, 0);
        const PathPlaceState *s = ecs_field(it, PathPlaceState, 1);
        int32_t i;
        for (i = 0; i < it->count; i ++) {
            bool ground = c[i].ground_mode != PathGroundNone && c[i].ground;
            if (!s[i].done || (ground && s[i].terrain != revision) ||
                s[i].hash != box_path_place_inputs(world, it->entities[i], &c[i]))
            {
                *ecs_vec_append_t(NULL, &pending, ecs_entity_t) = it->entities[i];
            }

            if (s[i].prefabs != prefabs) {
                *ecs_vec_append_t(NULL, &stale, ecs_entity_t) = it->entities[i];
            }
        }
    }

    const ecs_entity_t *entities = ecs_vec_first_t(&stale, ecs_entity_t);
    int32_t i, count = ecs_vec_count(&stale);
    for (i = 0; i < count; i ++) {
        if (ecs_is_alive(world, entities[i]) && ecs_has(world, entities[i], PathPlaceState)) {
            box_path_place_follow(world, entities[i], prefabs);
        }
    }

    ecs_vec_fini_t(NULL, &stale, ecs_entity_t);

    entities = ecs_vec_first_t(&pending, ecs_entity_t);
    count = ecs_vec_count(&pending);
    for (i = 0; i < count; i ++) {
        ecs_entity_t e = entities[i];
        const PathPlace *ptr = ecs_is_alive(world, e) ? ecs_get(world, e, PathPlace) : NULL;
        if (!ptr) {
            continue;
        }

        PathPlace config;
        PathPlaceStatus status = {0};
        ecs_os_memcpy_t(&config, ptr, PathPlace);
        uint64_t hash = box_path_place_inputs(world, e, &config);
        PathPlaceState *state = ecs_ensure(world, e, PathPlaceState);
        bool refresh = state->done && state->hash == hash;
        uint64_t placed = state->placed;
        ecs_vec_t owned = state->instances;
        ecs_vec_init_t(NULL, &state->instances, ecs_entity_t, 0);
        const PathPlaceStatus *last = ecs_get(world, e, PathPlaceStatus);
        if (refresh && last) {
            status = *last;
        }

        bool done = box_path_place_evaluate(world, e, &config, refresh, &owned, &placed,
            &status);
        state = ecs_ensure(world, e, PathPlaceState);
        if (state->placed != placed) {
            ecs_vec_fini_t(NULL, &state->values, box_path_place_value_t);
            box_path_place_values_take(world, &owned, &state->values);
            state->prefabs = prefabs;
        }

        state->placed = placed;
        state->terrain = revision;
        ecs_vec_fini_t(NULL, &state->instances, ecs_entity_t);
        state->instances = owned;
        state->hash = hash;
        state->done = done;
        state->evaluations += done;
        status.evaluations = state->evaluations;
        ecs_set_ptr(world, e, PathPlaceStatus, &status);
    }

    ecs_vec_fini_t(NULL, &pending, ecs_entity_t);
}

const ecs_entity_t* box_path_place_instances(
    const ecs_world_t *world,
    ecs_entity_t e,
    int32_t *count)
{
    const PathPlaceState *state = ecs_get(world, e, PathPlaceState);
    *count = state ? ecs_vec_count(&state->instances) : 0;

    return state ? ecs_vec_first_t(&state->instances, ecs_entity_t) : NULL;
}

void box_world_path_place_import(
    ecs_world_t *world)
{
    ECS_TAG_DEFINE(world, PathPlaced);
    ECS_COMPONENT_DEFINE(world, PathPlaceState);
    ecs_add_pair(world, PathPlaced, EcsOnInstantiate, EcsDontInherit);

    ecs_set_hooks(world, PathPlace, {
        .ctor = box_path_place_ctor,
        .on_remove = box_path_place_on_remove
    });
    ecs_set_hooks(world, PathPlaceState, {
        .ctor = box_path_place_state_ctor,
        .dtor = box_path_place_state_dtor,
        .move = box_path_place_state_move,
        .copy = box_path_place_state_copy
    });
    ecs_add_pair(world, ecs_id(PathPlace), EcsWith, ecs_id(PathPlaceState));
    ecs_add_pair(world, ecs_id(PathPlace), EcsWith, ecs_id(PathPlaceStatus));

    uint64_t *prefabs = ecs_os_calloc_t(uint64_t);
    ecs_observer(world, {
        .query.terms = {
            { .id = EcsWildcard },
            { .id = EcsPrefab, .inout = EcsInOutFilter }
        },
        .events = { EcsOnAdd, EcsOnRemove, EcsOnSet },
        .callback = box_path_place_prefab_changed,
        .ctx = prefabs,
        .ctx_free = box_path_place_revision_free
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "PathPlaceUpdate" }),
        .query.terms = {
            { .id = ecs_id(PathPlace), .src.id = EcsSelf, .inout = EcsIn },
            { .id = ecs_id(PathPlaceState), .src.id = EcsSelf, .inout = EcsIn }
        },
        .phase = EcsPostUpdate,
        .run = BoxWorldPathPlace,
        .ctx = prefabs,
        .immediate = true
    });
}
