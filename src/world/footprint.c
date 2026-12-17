/**
 * @file world/footprint.c
 * @brief The shapes of the TexFootprint nodes with a filter: the outlines and heights of the
 * shape entities of the objects that have the filter tag, rewritten when they change.
 */

#include "world.h"
#include "../geometry/mesh_cache.h"
#include <math.h>

/** Least y of the unit up axis of a round shape for it to stand upright */
#define BOX_FOOTPRINT_UPRIGHT (0.985f)

/** State of a TexFootprint node with a filter, on the node entity */
typedef struct TerrainFootprint {
    ecs_query_t *query;    /**< Shape entities of the objects of the filter */
    ecs_entity_t filter;   /**< Filter the query is for */
    ecs_entity_t observer; /**< Observer of the filter coming to or leaving an entity */
    bool dirty;            /**< An object changed or moved: the shapes are computed again */
    int32_t dropped;     /**< Shapes over BOX_TEX_FOOTPRINT_SHAPES last warned about, 0 for
                          *   none */
} TerrainFootprint;

/** Component id of TerrainFootprint */
static ECS_COMPONENT_DECLARE(TerrainFootprint);

/** How the outline of a shape narrows where a ground cuts it */
typedef enum box_footprint_cut_t {
    BoxFootprintCutKeep = 0,     /**< It keeps its outline, as a box or a cylinder */
    BoxFootprintCutEllipsoid = 1, /**< An ellipsoid around a middle at mid */
    BoxFootprintCutTaper = 2     /**< Its radius goes from lo at the bottom to hi at the top,
                                  *   of the radius of the outline */
} box_footprint_cut_t;

/** A shape before its object is known: its world middle and top and bottom */
typedef struct box_footprint_shape_t {
    TexFootprintShape shape; /**< Shape with height, rim and base as world y */
    double x;                /**< World x of the middle */
    double z;                /**< World z of the middle */
    float bottom;            /**< World y of the lowest point */
    box_footprint_cut_t cut; /**< How the outline narrows at a ground */
    float mid;               /**< World y of the middle of an ellipsoid */
    float lo;                /**< Radius of a taper at the bottom, of the outline */
    float hi;                /**< Radius of a taper at the top, of the outline */
    ecs_entity_t object;     /**< Object of the shape */
} box_footprint_shape_t;

/** Free the query of a TerrainFootprint.
 *
 * @param state The state
 */
static void box_footprint_fini(
    TerrainFootprint *state)
{
    if (state->query) {
        ecs_query_fini(state->query);
    }

    state->query = NULL;
    state->filter = 0;
}

/** Destruct TerrainFootprint components.
 *
 * @param ptr The components
 * @param count Number of components
 * @param type_info The type info
 */
static void box_footprint_dtor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *type_info)
{
    TerrainFootprint *states = ptr;
    int32_t i;
    (void)type_info;
    for (i = 0; i < count; i ++) {
        box_footprint_fini(&states[i]);
    }
}

/** Move TerrainFootprint components, leaving the sources empty.
 *
 * @param dst The destination components
 * @param src The source components
 * @param count Number of components
 * @param type_info The type info
 */
static void box_footprint_move(
    void *dst,
    void *src,
    int32_t count,
    const ecs_type_info_t *type_info)
{
    TerrainFootprint *d = dst, *s = src;
    int32_t i;
    (void)type_info;
    for (i = 0; i < count; i ++) {
        box_footprint_fini(&d[i]);
        d[i] = s[i];
        ecs_os_memset_t(&s[i], 0, TerrainFootprint);
    }
}

/** Stop watching the filter of a node: delete its observer and free its query.
 *
 * @param world The world
 * @param state The state of the node
 */
static void box_footprint_unwatch(
    ecs_world_t *world,
    TerrainFootprint *state)
{
    if (state->observer && ecs_is_alive(world, state->observer)) {
        ecs_delete(world, state->observer);
    }

    state->observer = 0;
    box_footprint_fini(state);
}

/** Delete the observers of TerrainFootprint components that are removed.
 *
 * @param it The iterator
 */
static void box_footprint_on_remove(
    ecs_iter_t *it)
{
    TerrainFootprint *state = ecs_field(it, TerrainFootprint, 0);
    ecs_world_t *world = ECS_CONST_CAST(ecs_world_t*, ecs_get_world(it->world));
    int32_t i;
    for (i = 0; !ecs_is_fini(world) && i < it->count; i ++) {
        if (state[i].observer && ecs_is_alive(world, state[i].observer)) {
            ecs_delete(it->world, state[i].observer);
        }

        state[i].observer = 0;
    }
}

/** Mark the nodes whose filter an entity has, itself or on an ancestor, to compute their shapes
 * again.
 *
 * @param world The world
 * @param entities The entities
 * @param count Number of entities
 */
static void box_footprint_touch(
    ecs_world_t *world,
    const ecs_entity_t *entities,
    int32_t count)
{
    int32_t i, j;
    if (ecs_is_fini(world) || !ecs_id_in_use(world, ecs_id(TerrainFootprint))) {
        goto done;
    }

    ecs_iter_t it = ecs_each(world, TerrainFootprint);
    while (ecs_each_next(&it)) {
        TerrainFootprint *state = ecs_field(&it, TerrainFootprint, 0);
        for (i = 0; i < it.count; i ++) {
            for (j = 0; state[i].filter && !state[i].dirty && j < count; j ++) {
                state[i].dirty = ecs_get_target_for_id(world, entities[j], EcsChildOf,
                    state[i].filter) != 0;
            }
        }
    }

done:
    return;
}

/** Get the local bounds of a shape entity: the bounds of its surface or its unit mesh times the
 * instance scale.
 *
 * @param world The world
 * @param e The shape entity
 * @param sm Its ShapeMesh
 * @param min Receives the minimum corner
 * @param max Receives the maximum corner
 * @return Whether the shape has bounds
 */
static bool box_footprint_local(
    const ecs_world_t *world,
    ecs_entity_t e,
    const ShapeMesh *sm,
    vec3 min,
    vec3 max)
{
    const ShapeSurface *surface = ecs_get(world, e, ShapeSurface);
    const box_mesh_t *mesh = sm->mesh ?
        box_mesh_cache_get(box_mesh_cache_of(world), sm->mesh) : NULL;
    bool bounded = surface && surface->surface.p[0][0] != 0;
    const float *lo = bounded ? surface->min : mesh && mesh->vertex_count ? mesh->min : NULL;
    const float *hi = bounded ? surface->max : mesh && mesh->vertex_count ? mesh->max : NULL;
    int32_t i;
    for (i = 0; lo && i < 3; i ++) {
        float a = lo[i] * sm->scale[i];
        float b = hi[i] * sm->scale[i];
        min[i] = glm_min(a, b);
        max[i] = glm_max(a, b);
    }

    return lo != NULL;
}

/** Get the world y of a local point of a shape.
 *
 * @param t The world transform of the shape
 * @param p The local point
 * @return The world y
 */
static float box_footprint_y(
    const WorldTransform *t,
    const vec3 p)
{
    return (float)(t->position[1] + (double)(t->basis[0][1] * p[0] + t->basis[1][1] * p[1] +
        t->basis[2][1] * p[2]));
}

/** Describe an upright round shape: an ellipse whose top follows the shape.
 *
 * @param world The world
 * @param e The shape entity
 * @param t Its world transform
 * @param min Minimum corner of its local bounds
 * @param max Maximum corner of its local bounds
 * @param out Receives the shape
 */
static void box_footprint_round(
    const ecs_world_t *world,
    ecs_entity_t e,
    const WorldTransform *t,
    const vec3 min,
    const vec3 max,
    box_footprint_shape_t *out)
{
    vec3 mid, top, bottom;
    glm_vec3_center(ECS_CONST_CAST(float*, min), ECS_CONST_CAST(float*, max), mid);
    glm_vec3_copy(mid, top);
    glm_vec3_copy(mid, bottom);
    top[1] = max[1];
    bottom[1] = min[1];
    TexFootprintShape *s = &out->shape;
    float rx = 0.5f * (max[0] - min[0]) * glm_vec3_norm(ECS_CONST_CAST(float*, t->basis[0]));
    s->kind = FootprintEllipse;
    s->half[0] = rx;
    s->half[1] = 0.5f * (max[2] - min[2]) * glm_vec3_norm(ECS_CONST_CAST(float*, t->basis[2]));
    s->height = box_footprint_y(t, top);
    out->bottom = box_footprint_y(t, bottom);
    if (ecs_has(world, e, Sphere) || ecs_has(world, e, IcoSphere)) {
        s->profile = FootprintDome;
        s->rim = box_footprint_y(t, mid);
        out->cut = BoxFootprintCutEllipsoid;
        out->mid = s->rim;
    } else if (ecs_has(world, e, HemiSphere)) {
        s->profile = FootprintDome;
        s->rim = out->bottom;
        out->cut = BoxFootprintCutEllipsoid;
        out->mid = out->bottom;
    } else if (ecs_has(world, e, Capsule)) {
        s->profile = FootprintDome;
        s->rim = s->height - rx;
    } else if (ecs_has(world, e, Cone)) {
        s->profile = FootprintCone;
        s->rim = out->bottom;
        out->cut = BoxFootprintCutTaper;
        out->lo = 1;
    } else if (ecs_has(world, e, Frustum)) {
        const Frustum *f = ecs_get(world, e, Frustum);
        float widest = glm_max(f->radius_top, f->radius_bottom);
        bool narrows = f->radius_top < f->radius_bottom && f->radius_bottom > 0;
        s->profile = narrows ? FootprintCone : FootprintFlat;
        s->plateau = narrows ? f->radius_top / f->radius_bottom : 0;
        s->rim = out->bottom;
        out->cut = widest > 0 ? BoxFootprintCutTaper : BoxFootprintCutKeep;
        out->lo = widest > 0 ? f->radius_bottom / widest : 1;
        out->hi = widest > 0 ? f->radius_top / widest : 1;
    }
}

/** Describe a shape by the rectangle around its bounds on the ground, along the most level of
 * its axes, with a flat top at its highest point.
 *
 * @param t Its world transform
 * @param min Minimum corner of its local bounds
 * @param max Maximum corner of its local bounds
 * @param out Receives the shape
 */
static void box_footprint_box(
    const WorldTransform *t,
    const vec3 min,
    const vec3 max,
    box_footprint_shape_t *out)
{
    int32_t i, best = 0;
    float level = -1, lo[2] = { FLT_MAX, FLT_MAX }, hi[2] = { -FLT_MAX, -FLT_MAX };
    float top = -FLT_MAX, bottom = FLT_MAX;
    for (i = 0; i < 3; i ++) {
        float flat = sqrtf(t->basis[i][0] * t->basis[i][0] + t->basis[i][2] * t->basis[i][2]);
        float len = glm_vec3_norm(ECS_CONST_CAST(float*, t->basis[i]));
        float l = len > 0 ? flat / len : 0;
        if (l > level + 1e-4f) {
            level = l;
            best = i;
        }
    }

    float ax = t->basis[best][0], az = t->basis[best][2];
    float len = sqrtf(ax * ax + az * az);
    ax = len > 0 ? ax / len : 1;
    az = len > 0 ? az / len : 0;
    for (i = 0; i < 8; i ++) {
        vec3 p = { i & 1 ? max[0] : min[0], i & 2 ? max[1] : min[1], i & 4 ? max[2] : min[2] };
        vec3 w;
        glm_mat3_mulv(ECS_CONST_CAST(vec3*, t->basis), p, w);
        float u = w[0] * ax + w[2] * az, v = w[2] * ax - w[0] * az;
        lo[0] = glm_min(lo[0], u);
        hi[0] = glm_max(hi[0], u);
        lo[1] = glm_min(lo[1], v);
        hi[1] = glm_max(hi[1], v);
        top = glm_max(top, w[1]);
        bottom = glm_min(bottom, w[1]);
    }

    float cu = 0.5f * (lo[0] + hi[0]), cv = 0.5f * (lo[1] + hi[1]);
    out->x = t->position[0] + (double)(cu * ax - cv * az);
    out->z = t->position[2] + (double)(cu * az + cv * ax);
    out->shape.kind = FootprintBox;
    out->shape.half[0] = 0.5f * (hi[0] - lo[0]);
    out->shape.half[1] = 0.5f * (hi[1] - lo[1]);
    out->shape.angle = glm_deg(atan2f(az, ax));
    out->shape.height = (float)t->position[1] + top;
    out->bottom = (float)t->position[1] + bottom;
}

/** Whether a shape entity is a round shape: an ellipse on the ground when it stands upright.
 *
 * @param world The world
 * @param e The shape entity
 * @return Whether it is round
 */
static bool box_footprint_is_round(
    const ecs_world_t *world,
    ecs_entity_t e)
{
    return ecs_has(world, e, Cylinder) || ecs_has(world, e, Tube) || ecs_has(world, e, Torus) ||
        ecs_has(world, e, Cone) || ecs_has(world, e, Frustum) || ecs_has(world, e, Sphere) ||
        ecs_has(world, e, IcoSphere) || ecs_has(world, e, HemiSphere) ||
        ecs_has(world, e, Capsule);
}

/** Describe a shape entity in world space.
 *
 * @param world The world
 * @param e The shape entity
 * @param sm Its ShapeMesh
 * @param object Its object
 * @param out Receives the shape
 * @return Whether it has a shape
 */
static bool box_footprint_describe(
    const ecs_world_t *world,
    ecs_entity_t e,
    const ShapeMesh *sm,
    ecs_entity_t object,
    box_footprint_shape_t *out)
{
    WorldTransform buf;
    const WorldTransform *t = box_transform_world(world, e, &buf);
    vec3 min, max;
    bool result = t && box_footprint_local(world, e, sm, min, max);
    ecs_os_memset_t(out, 0, box_footprint_shape_t);
    out->object = object;
    if (!result) {
        goto done;
    }

    float up = glm_vec3_norm(ECS_CONST_CAST(float*, t->basis[1]));
    bool upright = up > 0 && t->basis[1][1] / up >= BOX_FOOTPRINT_UPRIGHT;
    if (upright && box_footprint_is_round(world, e)) {
        vec3 mid, w;
        glm_vec3_center(min, max, mid);
        glm_mat3_mulv(ECS_CONST_CAST(vec3*, t->basis), mid, w);
        out->x = t->position[0] + (double)w[0];
        out->z = t->position[2] + (double)w[2];
        out->shape.angle = glm_deg(atan2f(t->basis[0][2], t->basis[0][0]));
        box_footprint_round(world, e, t, min, max, out);
    } else {
        box_footprint_box(t, min, max, out);
    }

    result = isfinite(out->x) && isfinite(out->z) && isfinite(out->shape.height);

done:
    return result;
}

/** Cut a shape at a ground: it ends at the ground and its outline is where the ground cuts it.
 *
 * @param s The shape, with world heights
 * @param ground World y of the ground
 * @return Whether a part of the shape is above the ground
 */
static bool box_footprint_cut(
    box_footprint_shape_t *s,
    float ground)
{
    bool result = s->shape.height > ground;
    float scale = 1;
    if (!result || s->bottom >= ground) {
        goto done;
    }

    if (s->cut == BoxFootprintCutEllipsoid && ground > s->mid && s->shape.height > s->mid) {
        float d = (ground - s->mid) / (s->shape.height - s->mid);
        scale = sqrtf(glm_max(1 - d * d, 0));
        s->shape.rim = ground;
    } else if (s->cut == BoxFootprintCutTaper) {
        float f = (ground - s->bottom) / glm_max(s->shape.height - s->bottom, 1e-6f);
        float r = s->lo + (s->hi - s->lo) * f;
        scale = glm_max(r, s->hi);
        s->shape.plateau = s->shape.profile == FootprintCone && scale > 0
            ? glm_min(s->hi / scale, 1) : s->shape.plateau;
        s->shape.rim = ground;
    } else if (s->shape.profile != FootprintFlat) {
        s->shape.rim = glm_max(s->shape.rim, ground);
    }

    s->shape.half[0] *= scale;
    s->shape.half[1] *= scale;
    s->bottom = ground;

done:
    return result;
}

/** Order shapes by the area of their outline, the widest first, then by object.
 *
 * @param a The first shape
 * @param b The second shape
 * @return Their order
 */
static int box_footprint_compare(
    const void *a,
    const void *b)
{
    const box_footprint_shape_t *sa = a, *sb = b;
    float aa = sa->shape.half[0] * sa->shape.half[1];
    float ab = sb->shape.half[0] * sb->shape.half[1];
    int result = aa > ab ? -1 : aa < ab ? 1 : 0;
    if (!result) {
        result = sa->object < sb->object ? -1 : sa->object > sb->object ? 1 : 0;
    }

    return result;
}

/** Order shapes by their object.
 *
 * @param a The first shape
 * @param b The second shape
 * @return Their order
 */
static int box_footprint_compare_object(
    const void *a,
    const void *b)
{
    ecs_entity_t oa = ((const box_footprint_shape_t*)a)->object;
    ecs_entity_t ob = ((const box_footprint_shape_t*)b)->object;

    return oa < ob ? -1 : oa > ob ? 1 : 0;
}

/** Gather the shapes of the objects of a filter in world space, but those of dynamic entities
 * (DynamicTransform), the moving parts of objects, which the ground does not keep a trace of.
 *
 * @param world The world
 * @param state The state of the node
 * @param shapes Receives the shapes
 */
static void box_footprint_gather(
    ecs_world_t *world,
    TerrainFootprint *state,
    ecs_vec_t *shapes)
{
    int32_t i;
    ecs_iter_t it = ecs_query_iter(world, state->query);
    while (ecs_query_next(&it)) {
        const ShapeMesh *sm = ecs_field(&it, ShapeMesh, 0);
        ecs_entity_t src = ecs_field_src(&it, 1);
        if (box_transform_dynamic(world, it.table)) {
            continue;
        }

        for (i = 0; i < it.count; i ++) {
            ecs_entity_t object = src ? ecs_get_target_for_id(world, src, EcsChildOf,
                state->filter) : it.entities[i];
            box_footprint_shape_t *s = ecs_vec_append_t(NULL, shapes, box_footprint_shape_t);
            if (!box_footprint_describe(world, it.entities[i], &sm[i], object, s)) {
                ecs_vec_remove_last(shapes);
            }
        }
    }
}

/** Compute the shapes of a TexFootprint from the objects of its filter: the base of an object
 * is its lowest point, above the ground with cut, and of its shapes those at least min_size
 * wide are kept, widest first, without a range the widest BOX_TEX_FOOTPRINT_SHAPES of all.
 *
 * @param world The world
 * @param fp The node
 * @param state Its state
 * @param out Receives the shapes relative to origin
 * @param origin Receives the origin of the shapes
 */
static void box_footprint_compute(
    ecs_world_t *world,
    const TexFootprint *fp,
    TerrainFootprint *state,
    ecs_vec_t *out,
    double origin[2])
{
    ecs_vec_t shapes;
    int32_t i, j, k, count, kept = 0;
    double lo[2] = { DBL_MAX, DBL_MAX }, hi[2] = { -DBL_MAX, -DBL_MAX };
    ecs_vec_init_t(NULL, &shapes, box_footprint_shape_t, 0);
    box_footprint_gather(world, state, &shapes);
    box_footprint_shape_t *s = ecs_vec_first(&shapes);
    count = ecs_vec_count(&shapes);
    for (i = 0; fp->cut && i < count; i ++) {
        if (box_footprint_cut(&s[i], fp->ground)) {
            s[kept ++] = s[i];
        }
    }

    count = fp->cut ? kept : count;
    kept = 0;
    if (count > 1) {
        qsort(s, (size_t)count, sizeof(box_footprint_shape_t), box_footprint_compare_object);
    }

    for (i = 0; i < count; i = j) {
        float base = s[i].bottom;
        for (j = i; j < count && s[j].object == s[i].object; j ++) {
            base = glm_min(base, s[j].bottom);
        }

        for (k = i; k < j; k ++) {
            s[k].shape.base = base;
        }
    }

    for (i = 0; i < count; i ++) {
        float base = s[i].shape.base;
        s[i].shape.contact = s[i].bottom - base <= fp->slice;
        s[i].shape.height -= base;
        s[i].shape.rim = s[i].shape.profile ? s[i].shape.rim - base : 0;
        if (2 * glm_max(s[i].shape.half[0], s[i].shape.half[1]) >= fp->min_size) {
            s[kept ++] = s[i];
        }
    }

    if (kept > 1) {
        qsort(s, (size_t)kept, sizeof(box_footprint_shape_t), box_footprint_compare);
    }

    int32_t most = fp->range > 0 ? INT32_MAX : BOX_TEX_FOOTPRINT_SHAPES;
    if (kept > most && kept != state->dropped) {
        char *filter = ecs_get_path(world, state->filter);
        ecs_warn("footprint of %s: %d shapes, the widest %d kept", filter, kept,
            BOX_TEX_FOOTPRINT_SHAPES);
        ecs_os_free(filter);
    }

    state->dropped = kept > most ? kept : 0;
    kept = kept > most ? most : kept;

    for (i = 0; i < kept; i ++) {
        lo[0] = glm_min(lo[0], s[i].x);
        lo[1] = glm_min(lo[1], s[i].z);
        hi[0] = glm_max(hi[0], s[i].x);
        hi[1] = glm_max(hi[1], s[i].z);
    }

    origin[0] = kept ? round(0.5 * (lo[0] + hi[0])) : 0;
    origin[1] = kept ? round(0.5 * (lo[1] + hi[1])) : 0;
    ecs_vec_set_count_t(NULL, out, TexFootprintShape, kept);
    TexFootprintShape *dst = ecs_vec_first(out);
    for (i = 0; i < kept; i ++) {
        dst[i] = s[i].shape;
        dst[i].center[0] = (float)(s[i].x - origin[0]);
        dst[i].center[1] = (float)(s[i].z - origin[1]);
    }

    ecs_vec_fini_t(NULL, &shapes, box_footprint_shape_t);
}

/** Mark the node of an observer of a filter to compute its shapes again, as an entity got or
 * lost the filter.
 *
 * @param it The iterator
 */
static void BoxTerrainFootprintFilter(
    ecs_iter_t *it)
{
    const ecs_entity_t *node = it->ctx;
    ecs_world_t *world = ECS_CONST_CAST(ecs_world_t*, ecs_get_world(it->world));
    TerrainFootprint *state = !ecs_is_fini(world) && ecs_is_alive(world, *node) ?
        ecs_get_mut(world, *node, TerrainFootprint) : NULL;
    if (state) {
        state->dirty = true;
    }
}

/** Watch the filter of a node: make the query of the shapes of the objects of the filter and
 * the observer of the entities that get or lose the filter.
 *
 * @param world The world
 * @param node The node
 * @param state The state of the node
 * @param filter The filter
 */
static void box_footprint_watch(
    ecs_world_t *world,
    ecs_entity_t node,
    TerrainFootprint *state,
    ecs_entity_t filter)
{
    box_footprint_unwatch(world, state);
    state->query = ecs_query(world, {
        .terms = {
            { .id = ecs_id(ShapeMesh), .inout = EcsIn, .src.id = EcsSelf },
            { .id = filter, .inout = EcsInOutFilter, .src.id = EcsSelf | EcsUp,
                .trav = EcsChildOf }
        },
        .cache_kind = EcsQueryCacheAuto
    });
    ecs_entity_t *ctx = ecs_os_malloc_t(ecs_entity_t);
    *ctx = node;
    state->observer = ecs_observer(world, {
        .query.terms = {{ .id = filter, .inout = EcsInOutNone, .src.id = EcsSelf }},
        .events = { EcsOnAdd, EcsOnRemove },
        .callback = BoxTerrainFootprintFilter,
        .ctx = ctx,
        .ctx_free = ecs_os_api.free_
    });
    state->filter = filter;
    state->dirty = true;
}

/** Whether the shapes and origin of a node differ from computed ones.
 *
 * @param fp The node
 * @param shapes The computed shapes
 * @param origin The computed origin
 * @return Whether they differ
 */
static bool box_footprint_differs(
    const TexFootprint *fp,
    const ecs_vec_t *shapes,
    const double origin[2])
{
    int32_t count = ecs_vec_count(shapes);

    return count != ecs_vec_count(&fp->shapes) || fp->x != origin[0] || fp->z != origin[1] ||
        (count && ecs_os_memcmp(ecs_vec_first(&fp->shapes), ecs_vec_first(shapes),
            count * ECS_SIZEOF(TexFootprintShape)));
}

/** Keep the shapes of the TexFootprint nodes with a filter: compute them again when the
 * observers or the moved callback marked them, and set the node when they differ.
 *
 * @param it The iterator
 */
static void BoxTerrainFootprints(
    ecs_iter_t *it)
{
    TexFootprint *fp = ecs_field(it, TexFootprint, 0);
    TerrainFootprint *state = ecs_field(it, TerrainFootprint, 1);
    ecs_world_t *world = it->world;
    int32_t i;
    for (i = 0; i < it->count; i ++) {
        ecs_vec_t shapes;
        double origin[2];
        if (!fp[i].filter) {
            box_footprint_unwatch(world, &state[i]);
            continue;
        }

        if (fp[i].filter != state[i].filter || !state[i].query) {
            box_footprint_watch(world, it->entities[i], &state[i], fp[i].filter);
        }

        if (!state[i].dirty) {
            continue;
        }

        state[i].dirty = false;
        ecs_vec_init_t(NULL, &shapes, TexFootprintShape, 0);
        box_footprint_compute(world, &fp[i], &state[i], &shapes, origin);
        if (box_footprint_differs(&fp[i], &shapes, origin)) {
            ecs_vec_fini_t(NULL, &fp[i].shapes, TexFootprintShape);
            fp[i].shapes = shapes;
            fp[i].x = origin[0];
            fp[i].z = origin[1];
            ecs_modified(it->world, it->entities[i], TexFootprint);
            state[i].dirty = false;
        } else {
            ecs_vec_fini_t(NULL, &shapes, TexFootprintShape);
        }
    }
}

/** Compute the shapes of a TexFootprint again when it is set, so shapes set over those the
 * engine wrote are replaced.
 *
 * @param it The iterator
 */
static void BoxTerrainFootprintSet(
    ecs_iter_t *it)
{
    TerrainFootprint *state = ecs_field(it, TerrainFootprint, 1);
    int32_t i;
    for (i = 0; i < it->count; i ++) {
        state[i].dirty = true;
    }
}

/** Mark the nodes whose objects contain an entity whose static transform changed.
 *
 * @param world The world
 * @param entities The entities that moved
 * @param count Number of entities
 * @param ctx Unused
 */
static void box_footprint_moved(
    ecs_world_t *world,
    const ecs_entity_t *entities,
    int32_t count,
    void *ctx)
{
    (void)ctx;
    box_footprint_touch(world, entities, count);
}

/** Mark the nodes whose objects contain an entity whose static shape was set or removed. The
 * shapes of dynamic entities are not in a footprint.
 *
 * @param it The iterator
 */
static void BoxTerrainFootprintShape(
    ecs_iter_t *it)
{
    ecs_world_t *world = ECS_CONST_CAST(ecs_world_t*, ecs_get_world(it->world));
    if (!box_transform_dynamic(world, it->table)) {
        box_footprint_touch(world, it->entities, it->count);
    }
}

/** Mark the nodes whose objects contain an entity that got or lost a parent, or got or lost
 * DynamicTransform.
 *
 * @param it The iterator
 */
static void BoxTerrainFootprintTouch(
    ecs_iter_t *it)
{
    ecs_world_t *world = ECS_CONST_CAST(ecs_world_t*, ecs_get_world(it->world));
    box_footprint_touch(world, it->entities, it->count);
}

void box_world_footprints_import(
    ecs_world_t *world)
{
    ECS_COMPONENT_DEFINE(world, TerrainFootprint);
    ecs_add_pair(world, ecs_id(TerrainFootprint), EcsOnInstantiate, EcsDontInherit);
    ecs_set_hooks(world, TerrainFootprint, {
        .ctor = flecs_default_ctor,
        .dtor = box_footprint_dtor,
        .move = box_footprint_move,
        .move_ctor = box_footprint_move,
        .on_remove = box_footprint_on_remove
    });
    ecs_add_pair(world, ecs_id(TexFootprint), EcsWith, ecs_id(TerrainFootprint));

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "Footprints" }),
        .phase = EcsPreStore,
        .immediate = true,
        .query.terms = {
            { .id = ecs_id(TexFootprint), .src.id = EcsSelf },
            { .id = ecs_id(TerrainFootprint), .src.id = EcsSelf }
        },
        .callback = BoxTerrainFootprints
    });

    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "FootprintSet" }),
        .query.terms = {
            { .id = ecs_id(TexFootprint), .src.id = EcsSelf },
            { .id = ecs_id(TerrainFootprint), .src.id = EcsSelf, .inout = EcsInOutFilter }
        },
        .events = { EcsOnSet },
        .callback = BoxTerrainFootprintSet
    });

    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "FootprintShape" }),
        .query.terms = {{ .id = ecs_id(ShapeMesh), .inout = EcsInOutNone, .src.id = EcsSelf }},
        .events = { EcsOnSet, EcsOnRemove },
        .callback = BoxTerrainFootprintShape
    });

    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "FootprintChildOf" }),
        .query.terms = {{ .id = ecs_pair(EcsChildOf, EcsWildcard), .inout = EcsInOutNone }},
        .events = { EcsOnAdd, EcsOnRemove },
        .callback = BoxTerrainFootprintTouch
    });

    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "FootprintParent" }),
        .query.terms = {{ .id = ecs_id(EcsParent), .inout = EcsInOutNone }},
        .events = { EcsOnSet, EcsOnRemove },
        .callback = BoxTerrainFootprintTouch
    });

    box_transform_on_dynamic(world, BoxTerrainFootprintTouch, NULL, NULL);
    box_transform_on_moved(world, box_footprint_moved, NULL, NULL);
}
