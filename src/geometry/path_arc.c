/**
 * @file geometry/path_arc.c
 * @brief Arc length tables of Path3D and Path2D components, cached per path owner, and the
 * script functions that sample a path by the distance along it.
 */

#include "paths.h"
#include <float.h>
#include <math.h>

/** Samples of a curved segment in an arc length table, a line needs one */
#define BOX_PATH_ARC_STEPS (64)

/** Private component added with Path3D and Path2D: the arc length table of the path, built when
 * first needed and dropped when the path changes. Instances share the table of their prefab.
 */
typedef struct PathArcCache {
    box_path_arc_t *arc; /**< The table, NULL until built */
} PathArcCache;

static ECS_COMPONENT_DECLARE(PathArcCache);

/** Fill an arc length table from the cubics of a valid path.
 *
 * @param count Segments of the path
 * @param closed Whether the path is closed
 * @param path The path, a Path3D when three, else a Path2D
 * @param three Whether the path is a Path3D
 * @param out The table
 * @return Whether the length is finite
 */
static bool box_path_arc_fill(
    int32_t count,
    bool closed,
    const void *path,
    bool three,
    box_path_arc_t *out)
{
    int32_t samples = 1, i, j, n = 1;
    double length = 0;
    out->count = count;
    out->closed = closed;
    out->cubics = ecs_os_malloc(ECS_SIZEOF(vec3[4]) * count);
    for (i = 0; i < count; i ++) {
        PathSegmentKind kind = three ? box_path3_cubic(path, i, out->cubics[i]) :
            box_path2_cubic(path, i, out->cubics[i]);
        samples += kind == PathLine ? 1 : BOX_PATH_ARC_STEPS;
    }

    out->samples = samples;
    out->lengths = ecs_os_malloc_n(float, samples);
    out->params = ecs_os_malloc_n(float, samples);
    out->anchors = ecs_os_malloc_n(float, count + 1);
    out->lengths[0] = 0;
    out->params[0] = 0;
    out->anchors[0] = 0;
    for (i = 0; i < count; i ++) {
        vec3 *c = out->cubics[i];
        bool line = (three ? box_path3_cubic(path, i, c) : box_path2_cubic(path, i, c)) ==
            PathLine;
        int32_t steps = line ? 1 : BOX_PATH_ARC_STEPS;
        vec3 previous;
        glm_vec3_copy(c[0], previous);
        for (j = 1; j <= steps; j ++) {
            vec3 point;
            if (j == steps) {
                glm_vec3_copy(c[3], point);
            } else {
                box_curve_cubic3(c[0], c[1], c[2], c[3], (float)j / (float)steps, point);
            }

            length += glm_vec3_distance(previous, point);
            glm_vec3_copy(point, previous);
            out->lengths[n] = (float)length;
            out->params[n] = (float)i + (float)j / (float)steps;
            n ++;
        }

        out->anchors[i + 1] = (float)length;
    }

    out->total = (float)length;

    return isfinite(length) && length < FLT_MAX;
}

bool box_path_arc_init3(
    const Path3D *path,
    box_path_arc_t *out)
{
    ecs_os_memset_t(out, 0, box_path_arc_t);
    if (path && box_path3_valid(path)) {
        out->valid = box_path_arc_fill(box_path3_count(path), path->closed, path, true, out);
    }

    return out->valid;
}

bool box_path_arc_init2(
    const Path2D *path,
    box_path_arc_t *out)
{
    ecs_os_memset_t(out, 0, box_path_arc_t);
    if (path && box_path2_valid(path)) {
        out->valid = box_path_arc_fill(box_path2_count(path), path->closed, path, false, out);
    }

    return out->valid;
}

void box_path_arc_fini(
    box_path_arc_t *arc)
{
    ecs_os_free(arc->cubics);
    ecs_os_free(arc->lengths);
    ecs_os_free(arc->params);
    ecs_os_free(arc->anchors);
    ecs_os_memset_t(arc, 0, box_path_arc_t);
}

/** Free a table allocated by the cache.
 *
 * @param arc The table, may be NULL
 */
static void box_path_arc_free(
    box_path_arc_t *arc)
{
    if (arc) {
        box_path_arc_fini(arc);
        ecs_os_free(arc);
    }
}

/** Destruct PathArcCache values, freeing their tables.
 *
 * @param ptr The values
 * @param count Number of values
 * @param ti Type info
 */
static void box_path_arc_cache_dtor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    PathArcCache *c = ptr;
    int32_t i;
    (void)ti;
    for (i = 0; i < count; i ++) {
        box_path_arc_free(c[i].arc);
        c[i].arc = NULL;
    }
}

/** Move PathArcCache values, leaving the sources empty.
 *
 * @param dst The destination values
 * @param src The source values
 * @param count Number of values
 * @param ti Type info
 */
static void box_path_arc_cache_move(
    void *dst,
    void *src,
    int32_t count,
    const ecs_type_info_t *ti)
{
    box_path_arc_cache_dtor(dst, count, ti);
    ecs_os_memcpy(dst, src, ti->size * count);
    ecs_os_memset(src, 0, ti->size * count);
}

/** Copy PathArcCache values: a copy starts empty and builds its own table.
 *
 * @param dst The destination values
 * @param src The source values
 * @param count Number of values
 * @param ti Type info
 */
static void box_path_arc_cache_copy(
    void *dst,
    const void *src,
    int32_t count,
    const ecs_type_info_t *ti)
{
    (void)src;
    box_path_arc_cache_dtor(dst, count, ti);
}

const box_path_arc_t* box_path_arc_get(
    const ecs_world_t *world,
    ecs_entity_t entity)
{
    const box_path_arc_t *result = NULL;
    ecs_entity_t owner = 0;
    bool three = false;
    if (!entity || !ecs_is_alive(world, entity)) {
        goto done;
    }

    if (ecs_has(world, entity, Path3D)) {
        owner = ecs_get_target_for_id(world, entity, EcsIsA, ecs_id(Path3D));
        three = true;
    } else if (ecs_has(world, entity, Path2D)) {
        owner = ecs_get_target_for_id(world, entity, EcsIsA, ecs_id(Path2D));
    }

    owner = owner ? owner : (three || ecs_has(world, entity, Path2D) ? entity : 0);
    if (!owner) {
        goto done;
    }

    PathArcCache *cache = ecs_get_mut(world, owner, PathArcCache);
    if (cache && cache->arc) {
        result = cache->arc;
        goto done;
    }

    box_path_arc_t *arc = ecs_os_calloc_t(box_path_arc_t);
    if (three) {
        box_path_arc_init3(ecs_get(world, owner, Path3D), arc);
    } else {
        box_path_arc_init2(ecs_get(world, owner, Path2D), arc);
    }

    if (cache) {
        cache->arc = arc;
        result = arc;
    } else {
        ecs_err("path of '%s' has no PathArcCache", ecs_get_name(world, owner));
        box_path_arc_free(arc);
    }

done:
    return result;
}

void box_path_arc_eval(
    const box_path_arc_t *arc,
    float distance,
    vec3 point,
    vec3 tangent)
{
    const float *lengths = arc->lengths;
    float total = arc->total, d = isfinite(distance) ? distance : 0;
    int32_t lo = 0, hi = arc->samples - 1;
    if (arc->closed && total > 0 && (d < 0 || d > total)) {
        d = fmodf(d, total);
        d = d < 0 ? d + total : d;
    }

    d = glm_clamp(d, 0, total);
    while (hi - lo > 1) {
        int32_t mid = (lo + hi) / 2;
        if (lengths[mid] <= d) {
            lo = mid;
        } else {
            hi = mid;
        }
    }

    float span = lengths[hi] - lengths[lo];
    float f = span > 0 ? glm_clamp((d - lengths[lo]) / span, 0, 1) : 0;
    float param = arc->params[lo] + (arc->params[hi] - arc->params[lo]) * f;
    int32_t index = (int32_t)floorf(param);
    index = index > arc->count - 1 ? arc->count - 1 : index < 0 ? 0 : index;
    float t = glm_clamp(param - (float)index, 0, 1);
    vec3 *c = arc->cubics[index];
    if (point) {
        box_curve_cubic3(c[0], c[1], c[2], c[3], t, point);
    }

    if (tangent) {
        float u = 1 - t;
        int32_t i;
        for (i = 0; i < 3; i ++) {
            tangent[i] = 3 * u * u * (c[1][i] - c[0][i]) + 6 * u * t * (c[2][i] - c[1][i]) +
                3 * t * t * (c[3][i] - c[2][i]);
        }

        if (glm_vec3_norm2(tangent) <= 1e-12f) {
            glm_vec3_sub(c[3], c[0], tangent);
        }

        if (glm_vec3_norm2(tangent) > 1e-12f) {
            glm_vec3_normalize(tangent);
        } else {
            glm_vec3_copy((vec3){1, 0, 0}, tangent);
        }
    }
}

float box_path_arc_closest(
    const box_path_arc_t *arc,
    const vec3 p,
    vec3 point)
{
    float best = FLT_MAX, result = 0;
    vec3 a, b, found = {0, 0, 0};
    int32_t i;
    box_path_arc_eval(arc, 0, a, NULL);
    glm_vec3_copy(a, found);
    best = glm_vec3_distance2(a, ECS_CONST_CAST(float*, p));
    for (i = 1; i < arc->samples; i ++) {
        float d0 = arc->lengths[i - 1], d1 = arc->lengths[i];
        vec3 ab, ap, q;
        box_path_arc_eval(arc, d1, b, NULL);
        glm_vec3_sub(b, a, ab);
        glm_vec3_sub(ECS_CONST_CAST(float*, p), a, ap);
        float len2 = glm_vec3_norm2(ab);
        float f = len2 > 0 ? glm_clamp(glm_vec3_dot(ap, ab) / len2, 0, 1) : 0;
        glm_vec3_scale(ab, f, q);
        glm_vec3_add(a, q, q);
        float dist = glm_vec3_distance2(q, ECS_CONST_CAST(float*, p));
        if (dist < best) {
            best = dist;
            result = d0 + (d1 - d0) * f;
            glm_vec3_copy(q, found);
        }

        glm_vec3_copy(b, a);
    }

    if (point) {
        glm_vec3_copy(found, point);
    }

    return result;
}

/** Drop the arc length table of a path owner when its path is set or removed.
 *
 * @param it Iterator over the path owners
 */
static void BoxPathArcInvalidate(
    ecs_iter_t *it)
{
    int32_t i;
    for (i = 0; i < it->count; i ++) {
        PathArcCache *c = ecs_get_mut(it->world, it->entities[i], PathArcCache);
        if (c) {
            box_path_arc_free(c->arc);
            c->arc = NULL;
        }
    }
}

/** Get the arc length table of the entity argument of a path function and report its path as
 * read.
 *
 * @param ctx The call context
 * @param argv The arguments, the entity first
 * @return The table of a valid path, NULL otherwise
 */
static const box_path_arc_t* box_path_fn_arc(
    const ecs_function_ctx_t *ctx,
    const ecs_value_t *argv)
{
    ecs_entity_t e = *(const ecs_entity_t*)argv[0].ptr;
    const box_path_arc_t *arc = NULL;
    if (e && ecs_is_alive(ctx->world, e)) {
        ecs_function_read(ctx, e, ecs_id(Path3D));
        ecs_function_read(ctx, e, ecs_id(Path2D));
        ecs_function_read_has(ctx, e, ecs_id(Path3D));
        ecs_function_read_has(ctx, e, ecs_id(Path2D));
        arc = box_path_arc_get(ctx->world, e);
    }

    return arc && arc->valid ? arc : NULL;
}

/** path_length(e): the length of the path, 0 without a valid one.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The arguments
 * @param result Receives the length
 */
static void box_path_length_fn(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    const box_path_arc_t *arc = box_path_fn_arc(ctx, argv);
    (void)argc;
    *(float*)result->ptr = arc ? arc->total : 0.0f;
}

/** path_point(e, distance) and path_tangent(e, distance): the point or the unit tangent at a
 * distance along the path, 0 0 0 without a valid path.
 *
 * @param ctx The call context, its ctx non-NULL for the tangent
 * @param argc Number of arguments
 * @param argv The arguments
 * @param result Receives the vector
 */
static void box_path_eval_fn(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    const box_path_arc_t *arc = box_path_fn_arc(ctx, argv);
    float *out = result->ptr;
    (void)argc;
    glm_vec3_zero(out);
    if (arc) {
        box_path_arc_eval(arc, *(const float*)argv[1].ptr, ctx->ctx ? NULL : out,
            ctx->ctx ? out : NULL);
    }
}

/** path_closest(e, point): the distance along the path of its point nearest to a point.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The arguments
 * @param result Receives the distance
 */
static void box_path_closest_fn(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    const box_path_arc_t *arc = box_path_fn_arc(ctx, argv);
    (void)argc;
    *(float*)result->ptr = arc ? box_path_arc_closest(arc, argv[1].ptr, NULL) : 0.0f;
}

/** path_points(e): the number of points of the path, the start and the end of every segment,
 * the start once for a closed path; 0 without a valid path.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The arguments
 * @param result Receives the count
 */
static void box_path_points_fn(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    const box_path_arc_t *arc = box_path_fn_arc(ctx, argv);
    (void)argc;
    *(int32_t*)result->ptr = arc ? arc->count + (arc->closed ? 0 : 1) : 0;
}

/** path_anchor(e, index): the distance along the path of a point, the index clamped to the
 * points; 0 without a valid path.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The arguments
 * @param result Receives the distance
 */
static void box_path_anchor_fn(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    const box_path_arc_t *arc = box_path_fn_arc(ctx, argv);
    int32_t i = *(const int32_t*)argv[1].ptr;
    (void)argc;
    if (arc) {
        i = i < 0 ? 0 : i > arc->count ? arc->count : i;
    }

    *(float*)result->ptr = arc ? arc->anchors[i] : 0.0f;
}

void box_geometry_path_arc_init(
    ecs_world_t *world)
{
    ecs_entity_t entity_t = ecs_id(ecs_entity_t), f32_t = ecs_id(ecs_f32_t);
    ecs_entity_t i32_t = ecs_id(ecs_i32_t);
    ECS_COMPONENT_DEFINE(world, PathArcCache);
    ecs_set_hooks(world, PathArcCache, {
        .ctor = flecs_default_ctor,
        .dtor = box_path_arc_cache_dtor,
        .move = box_path_arc_cache_move,
        .copy = box_path_arc_cache_copy
    });
    ecs_add_pair(world, ecs_id(PathArcCache), EcsOnInstantiate, EcsInherit);
    ecs_add_pair(world, ecs_id(Path3D), EcsWith, ecs_id(PathArcCache));
    ecs_add_pair(world, ecs_id(Path2D), EcsWith, ecs_id(PathArcCache));

    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "PathArcInvalidate" }),
        .query.terms = {{ .id = ecs_id(Path3D), .src.id = EcsSelf }},
        .query.flags = EcsQueryMatchPrefab | EcsQueryMatchDisabled,
        .events = { EcsOnSet, EcsOnRemove },
        .callback = BoxPathArcInvalidate
    });
    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "PathArcInvalidate2D" }),
        .query.terms = {{ .id = ecs_id(Path2D), .src.id = EcsSelf }},
        .query.flags = EcsQueryMatchPrefab | EcsQueryMatchDisabled,
        .events = { EcsOnSet, EcsOnRemove },
        .callback = BoxPathArcInvalidate
    });

    ecs_function(world, {
        .name = "path_length", .return_type = f32_t,
        .params = {{ .name = "entity", .type = entity_t }},
        .callback = box_path_length_fn, .reactive = true
    });
    ecs_function(world, {
        .name = "path_point", .return_type = ecs_id(vec3),
        .params = {{ .name = "entity", .type = entity_t }, { .name = "distance", .type = f32_t }},
        .callback = box_path_eval_fn, .reactive = true
    });
    ecs_function(world, {
        .name = "path_tangent", .return_type = ecs_id(vec3),
        .params = {{ .name = "entity", .type = entity_t }, { .name = "distance", .type = f32_t }},
        .callback = box_path_eval_fn, .ctx = (void*)(intptr_t)1, .reactive = true
    });
    ecs_function(world, {
        .name = "path_closest", .return_type = f32_t,
        .params = {{ .name = "entity", .type = entity_t },
            { .name = "point", .type = ecs_id(vec3) }},
        .callback = box_path_closest_fn, .reactive = true
    });
    ecs_function(world, {
        .name = "path_points", .return_type = i32_t,
        .params = {{ .name = "entity", .type = entity_t }},
        .callback = box_path_points_fn, .reactive = true
    });
    ecs_function(world, {
        .name = "path_anchor", .return_type = f32_t,
        .params = {{ .name = "entity", .type = entity_t }, { .name = "index", .type = i32_t }},
        .callback = box_path_anchor_fn, .reactive = true
    });
}
