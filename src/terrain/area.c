/**
 * @file terrain/area.c
 * @brief The areas of a Terrain: their shapes measured as TexAreaDistance nodes, their place in
 * the stack, the nodes of their coverage and layers, the stacks of the tiles they touch and the
 * rectangles an edit of an area dirties.
 */

#include "tileset.h"
#include "../texture/texture.h"
#include "path_edits.inl"
#include "../geometry/paths.h"
#include <float.h>
#include <math.h>

/** Ancestors of an area below its terrain it is ordered by at most */
#define BOX_TERRAIN_AREA_DEPTH (16)

/** Meters a curve of a shape strays from the segments it is measured as at first */
#define BOX_TERRAIN_AREA_TOLERANCE (0.02)

/** Steps of a curve of a shape at most */
#define BOX_TERRAIN_AREA_STEPS (256)

/** Least falloff of an area in meters, a step over a texel or so */
#define BOX_TERRAIN_AREA_FALLOFF (0.01f)

/** Meters across a bump of the edge noise of an area without a scale */
#define BOX_TERRAIN_AREA_NOISE_SCALE (8.0f)

/** Meters the distance of an area is exact beyond what its coverage and edges read */
#define BOX_TERRAIN_AREA_RANGE (2.0f)

/** An area found for a terrain, with the keys of its place in the stack */
typedef struct box_terrain_area_src_t {
    ecs_entity_t entity;    /**< The area */
    const TerrainArea *value; /**< Its TerrainArea */
    int32_t depth;          /**< Entities in chain */
    ecs_entity_t chain[BOX_TERRAIN_AREA_DEPTH]; /**< From the child of the terrain to the area */
    int32_t priorities[BOX_TERRAIN_AREA_DEPTH]; /**< Priority of each, 0 without TerrainArea */
    const char *names[BOX_TERRAIN_AREA_DEPTH]; /**< Name of each, "" without */
} box_terrain_area_src_t;

/** Order two areas in the stack: depth first, a child above its parent, siblings by priority,
 * then by name, then by id.
 *
 * @param a The first area
 * @param b The second area
 * @return Negative when a is below b
 */
static int box_terrain_area_compare(
    const void *a,
    const void *b)
{
    const box_terrain_area_src_t *x = a, *y = b;
    int32_t i, n = x->depth < y->depth ? x->depth : y->depth;
    int result = 0;
    for (i = 0; i < n && !result; i ++) {
        if (x->chain[i] == y->chain[i]) {
            continue;
        }

        result = x->priorities[i] < y->priorities[i] ? -1 :
            x->priorities[i] > y->priorities[i] ? 1 : strcmp(x->names[i], y->names[i]);
        result = result ? result : (x->chain[i] < y->chain[i] ? -1 : 1);
    }

    return result ? result : x->depth - y->depth;
}

/** Find the chain of an area up to its terrain.
 *
 * @param world The world
 * @param e The area
 * @param terrain The terrain it must belong to
 * @param out Receives the chain and its keys
 * @return Whether the area is a descendant of the terrain within BOX_TERRAIN_AREA_DEPTH
 */
static bool box_terrain_area_chain(
    const ecs_world_t *world,
    ecs_entity_t e,
    ecs_entity_t terrain,
    box_terrain_area_src_t *out)
{
    ecs_entity_t list[BOX_TERRAIN_AREA_DEPTH];
    ecs_entity_t cur = e;
    int32_t n = 0, i;
    bool result = false;
    while (cur && n < BOX_TERRAIN_AREA_DEPTH && cur != terrain) {
        list[n ++] = cur;
        cur = ecs_get_parent(world, cur);
    }

    result = cur == terrain && n > 0;
    out->depth = n;
    for (i = 0; result && i < n; i ++) {
        ecs_entity_t c = list[n - 1 - i];
        const TerrainArea *a = ecs_get(world, c, TerrainArea);
        const char *name = ecs_get_name(world, c);
        out->chain[i] = c;
        out->priorities[i] = a ? a->priority : 0;
        out->names[i] = name ? name : "";
    }

    return result;
}

/** Collect the areas of a terrain in stack order.
 *
 * @param world The world
 * @param terrain The terrain
 * @param out Receives box_terrain_area_src_t, cleared first
 */
static void box_terrain_areas_gather(
    const ecs_world_t *world,
    ecs_entity_t terrain,
    ecs_vec_t *out)
{
    box_terrain_watch_t *watch = box_terrain_derived_watch(world);
    ecs_vec_clear(out);
    ecs_iter_t it = ecs_each_id(world, ecs_id(TerrainArea));
    while (ecs_each_next(&it)) {
        const TerrainArea *values = ecs_field(&it, TerrainArea, 0);
        int32_t i;
        bool skip = ecs_table_has_id(world, it.table, EcsPrefab) ||
            ecs_table_has_id(world, it.table, EcsDisabled);
        for (i = 0; watch && i < it.count; i ++) {
            box_terrain_watch_add(world, watch, it.entities[i]);
        }

        for (i = 0; !skip && i < it.count; i ++) {
            box_terrain_area_src_t src = { .entity = it.entities[i], .value = &values[i] };
            if (box_terrain_area_chain(world, it.entities[i], terrain, &src)) {
                *ecs_vec_append_t(NULL, out, box_terrain_area_src_t) = src;
                if (watch) {
                    box_terrain_watch_add(world, watch, values[i].shape);
                    box_terrain_watch_add(world, watch, values[i].mask);
                    box_terrain_watch_add(world, watch, values[i].biome);
                }
            }
        }
    }

    if (ecs_vec_count(out) > 1) {
        qsort(ecs_vec_first(out), (size_t)ecs_vec_count(out), sizeof(box_terrain_area_src_t),
            box_terrain_area_compare);
    }
}

void box_terrain_transform(
    const ecs_world_t *world,
    ecs_entity_t e,
    WorldTransform *out)
{
    static const Position zero = {0, 0, 0};
    ecs_entity_t cur = e;
    int32_t depth = 0;
    box_transform_local(&zero, NULL, NULL, out);
    while (cur && depth < 64) {
        const Position *p = ecs_get(world, cur, Position);
        WorldTransform local;
        box_transform_local(p ? p : &zero, ecs_get(world, cur, Rotation),
            ecs_get(world, cur, Scale), &local);
        box_transform_mul(&local, out, out);
        cur = ecs_get_parent(world, cur);
        depth ++;
    }
}

/** Grow bounds to hold a point.
 *
 * @param bounds The bounds
 * @param x X of the point
 * @param z Z of the point
 */
static void box_terrain_bounds_add(
    double bounds[4],
    double x,
    double z)
{
    bounds[0] = glm_min(bounds[0], x);
    bounds[1] = glm_min(bounds[1], z);
    bounds[2] = glm_max(bounds[2], x);
    bounds[3] = glm_max(bounds[3], z);
}

/** Append a point of a path, placed by a transform, in the frame of a terrain.
 *
 * @param t The transform of the shape
 * @param origin The position of the frame of the terrain
 * @param flat The point is of a Path2D, whose y is z
 * @param p The point
 * @param stride Doubles per point: 2 for x and z, 3 for x, z and y
 * @param out Receives the point
 */
static void box_terrain_shape_point(
    const WorldTransform *t,
    const double origin[3],
    bool flat,
    const vec3 p,
    int32_t stride,
    ecs_vec_t *out)
{
    vec3 local = { p[0], flat ? 0.0f : p[1], flat ? p[1] : p[2] };
    dvec3 w;
    box_transform_point(t, local, w);
    double *v = ecs_vec_grow_t(NULL, out, double, stride);
    v[0] = w[0] - origin[0];
    v[1] = w[2] - origin[2];
    if (stride > 2) {
        v[2] = w[1] - origin[1];
    }
}

/** Measure a path as points, each curve in as many steps as keep it within a tolerance.
 *
 * @param p2 The Path2D, NULL for p3
 * @param p3 The Path3D, NULL for p2
 * @param t The transform of the shape
 * @param origin The position of the frame of the terrain
 * @param tolerance Meters a curve may stray from its steps, before the transform
 * @param stride Doubles per point: 2 for x and z, 3 for x, z and y
 * @param out Receives each point, cleared first
 */
static void box_terrain_shape_path(
    const Path2D *p2,
    const Path3D *p3,
    const WorldTransform *t,
    const double origin[3],
    double tolerance,
    int32_t stride,
    ecs_vec_t *out)
{
    int32_t i, k, n = p2 ? box_path2_count(p2) : box_path3_count(p3);
    ecs_vec_clear(out);
    for (i = 0; i < n; i ++) {
        vec3 c[4];
        PathSegmentKind kind = p2 ? box_path2_cubic(p2, i, c) : box_path3_cubic(p3, i, c);
        int32_t steps = 1;

        if (kind != PathLine) {
            vec3 d0, d1;
            glm_vec3_sub(c[2], c[1], d0);
            glm_vec3_sub(d0, c[1], d0);
            glm_vec3_add(d0, c[0], d0);
            glm_vec3_sub(c[3], c[2], d1);
            glm_vec3_sub(d1, c[2], d1);
            glm_vec3_add(d1, c[1], d1);
            double dd = glm_max(glm_vec3_norm(d0), glm_vec3_norm(d1));
            steps = (int32_t)ceil(sqrt(0.75 * dd / tolerance));
            steps = steps < 1 ? 1 : steps > BOX_TERRAIN_AREA_STEPS ? BOX_TERRAIN_AREA_STEPS : steps;
        }

        for (k = i ? 1 : 0; k <= steps; k ++) {
            float s = (float)k / (float)steps, r = 1.0f - s;
            vec3 q;
            int32_t j;
            for (j = 0; j < 3; j ++) {
                q[j] = r * r * r * c[0][j] + 3.0f * r * r * s * c[1][j] +
                    3.0f * r * s * s * c[2][j] + s * s * s * c[3][j];
            }

            box_terrain_shape_point(t, origin, p2 != NULL, q, stride, out);
            if (stride == 4) {
                *ecs_vec_last_t(out, double) = i + s;
            }
        }
    }
}

/** Measure the outline of a path as at most max points, coarser until they fit, every k-th
 * point of a polyline that is still too long.
 *
 * @param p2 The Path2D, NULL for p3
 * @param p3 The Path3D, NULL for p2
 * @param t The transform of the shape
 * @param origin The position of the frame of the terrain
 * @param closed The path is closed, its last point the first
 * @param max Most points
 * @param stride Doubles per point: 2 for x and z, 3 for x, z and y
 * @param out Receives the points
 * @return Points
 */
static int32_t box_terrain_shape_outline(
    const Path2D *p2,
    const Path3D *p3,
    const WorldTransform *t,
    const double origin[3],
    bool closed,
    int32_t max,
    int32_t stride,
    ecs_vec_t *out)
{
    double tolerance = BOX_TERRAIN_AREA_TOLERANCE;
    int32_t n = 0, i, k, tries;
    for (tries = 0; tries < 16; tries ++) {
        box_terrain_shape_path(p2, p3, t, origin, tolerance, stride, out);
        n = ecs_vec_count(out) / stride;
        n -= closed && n > 1 ? 1 : 0;
        if (n <= max) {
            break;
        }

        tolerance *= 2.0;
    }

    double *v = ecs_vec_first(out);
    if (n > max) {
        int32_t step = (n + max - 1) / max, m = 0;
        for (i = 0; i < n; i += step) {
            for (k = 0; k < stride; k ++) {
                v[m * stride + k] = v[i * stride + k];
            }

            m ++;
        }

        if (!closed && (n - 1) % step) {
            for (k = 0; k < stride; k ++) {
                v[m * stride + k] = v[(n - 1) * stride + k];
            }

            m ++;
        }

        n = m < max ? m : max;
    }

    return n;
}

int32_t box_terrain_shape_profile(
    const ecs_world_t *world,
    ecs_entity_t shape,
    const double origin[3],
    int32_t max,
    ecs_vec_t *out)
{
    const Path2D *p2 = ecs_get(world, shape, Path2D);
    const Path3D *p3 = p2 ? NULL : ecs_get(world, shape, Path3D);
    WorldTransform t;
    int32_t result = 0;
    ecs_vec_clear(out);
    p2 = p2 && box_path2_valid(p2) ? p2 : NULL;
    p3 = p3 && box_path3_valid(p3) ? p3 : NULL;
    if (p2 || p3) {
        bool closed = p2 ? p2->closed : p3->closed;
        box_terrain_transform(world, shape, &t);
        result = box_terrain_shape_outline(p2, p3, &t, origin, closed, closed ? max - 1 : max,
            3, out);
        ecs_vec_set_count_t(NULL, out, double, result * 3);
        if (closed && result > 1) {
            double *v = ecs_vec_grow_t(NULL, out, double, 3);
            const double *first = ecs_vec_first(out);
            v[0] = first[0];
            v[1] = first[1];
            v[2] = first[2];
            result ++;
        }
    }

    return result;
}

bool box_terrain_shape_distance(
    const ecs_world_t *world,
    ecs_entity_t shape,
    const double origin[3],
    float width,
    PathSection section,
    TexAreaDistance *out,
    double bounds[4])
{
    const Path2D *p2 = ecs_get(world, shape, Path2D);
    const Path3D *p3 = p2 ? NULL : ecs_get(world, shape, Path3D);
    const Ellipse *ellipse = ecs_get(world, shape, Ellipse);
    const Rectangle *rect = ellipse ? NULL : ecs_get(world, shape, Rectangle);
    float band = isfinite(width) && width > 0.0f ? width : 0.0f;
    WorldTransform t;
    int32_t i, n = 0;
    bool result = false;
    ecs_os_memset_t(out, 0, TexAreaDistance);
    ecs_vec_init_t(NULL, &out->scales, float, 0);
    bounds[0] = bounds[1] = DBL_MAX;
    bounds[2] = bounds[3] = -DBL_MAX;
    p2 = p2 && box_path2_valid(p2) ? p2 : NULL;
    p3 = p3 && box_path3_valid(p3) ? p3 : NULL;
    box_terrain_transform(world, shape, &t);
    out->width = band;
    if (p2 || p3) {
        bool closed = (p2 ? p2->closed : p3->closed) && !(p3 && band > 0);
        const PathPoints *points = p3 ? ecs_get(world, shape, PathPoints) : NULL;
        bool sections = !closed && points && ecs_vec_count(&points->points) &&
            section != SectionUniform;
        int stride = sections ? 4 : 2;
        ecs_vec_t pts;
        ecs_vec_init_t(NULL, &pts, double, 0);
        n = box_terrain_shape_outline(p2, p3, &t, origin, closed, BOX_TEX_AREA_SEGMENTS, stride,
            &pts);
        const double *v = ecs_vec_first(&pts);
        for (i = 0; i < n; i ++) {
            box_terrain_bounds_add(bounds, v[i * stride], v[i * stride + 1]);
        }

        const TerrainPathScale *scale = ecs_get(world, shape, TerrainPathScale);
        if (sections && n > 1) {
            const box_path_arc_t *arc = box_path_arc_get(world, shape);
            if (arc && arc->valid) {
                float base = box_pcg_section((ecs_world_t*)world, shape, 0).width;
                int sample = 1;
                for (i = 0; i < n; i ++) {
                    float param = (float)v[i * stride + 3];
                    while (sample + 1 < arc->samples && arc->params[sample] < param) {
                        sample ++;
                    }

                    float start = arc->params[sample - 1];
                    float fraction = (param - start) / (arc->params[sample] - start);
                    float d = glm_lerp(arc->lengths[sample - 1], arc->lengths[sample], fraction);
                    float w = box_pcg_section((ecs_world_t*)world, shape, d).width;
                    w = w > 0 ? w + (section == SectionOffset ? width - base : 0) : width;
                    band = fmaxf(band, w);
                    *ecs_vec_append_t(NULL, &out->scales, float) = w;
                }

                out->width = band;
                for (i = 0; i < n; i ++) {
                    float *s = ecs_vec_get_t(&out->scales, float, i);
                    *s = glm_clamp(*s / fmaxf(band, 1e-5f), 1e-5f, 1);
                }
            }
        } else if (!closed && scale && n > 1) {
            int32_t count = ecs_vec_count(&scale->values);
            int32_t step = (count + BOX_TEX_AREA_SEGMENTS - 1) / BOX_TEX_AREA_SEGMENTS;
            if (count == ecs_vec_count(&pts) / 2) {
                const float *values = ecs_vec_first(&scale->values);
                for (i = 0; i < n; i ++) {
                    float value = values[i * step < count ? i * step : count - 1];
                    *ecs_vec_append_t(NULL, &out->scales, float) = glm_clamp(value, 1e-5f, 1.0f);
                }
            }
        }

        out->kind = closed ? ShapePolygon : ShapePolyline;
        out->x = n ? bounds[0] : 0.0;
        out->z = n ? bounds[1] : 0.0;
        if (n && !closed) {
            double x = t.position[0] - origin[0], z = t.position[2] - origin[2];
            double span = fmax(bounds[2] - bounds[0], bounds[3] - bounds[1]);
            if (x >= bounds[0] - span && x <= bounds[2] + span) {
                out->x = x;
            }

            if (z >= bounds[1] - span && z <= bounds[3] + span) {
                out->z = z;
            }
        }

        ecs_vec_init_t(NULL, &out->points, vec2, n);
        for (i = 0; i < n; i ++) {
            float *p = *ecs_vec_append_t(NULL, &out->points, vec2);
            p[0] = (float)(v[i * stride] - out->x);
            p[1] = (float)(v[i * stride + 1] - out->z);
        }

        ecs_vec_fini_t(NULL, &pts, double);
        result = n > 1;
    } else if (ellipse || rect) {
        float ax = t.basis[0][0], az = t.basis[0][2], cx = t.basis[2][0], cz = t.basis[2][2];
        float sx = sqrtf(ax * ax + az * az), sz = sqrtf(cx * cx + cz * cz);
        float a = (ellipse ? ellipse->radius[0] : 0.5f * rect->size[0]) * sx;
        float b = (ellipse ? ellipse->radius[1] : 0.5f * rect->size[1]) * sz;
        double angle = atan2((double)az, (double)ax), c = cos(angle), s = sin(angle);
        double hx = ellipse ? sqrt(a * a * c * c + b * b * s * s) : fabs(a * c) + fabs(b * s);
        double hz = ellipse ? sqrt(a * a * s * s + b * b * c * c) : fabs(a * s) + fabs(b * c);
        out->kind = ellipse ? ShapeEllipse : ShapeRectangle;
        out->x = t.position[0] - origin[0];
        out->z = t.position[2] - origin[2];
        out->half[0] = fabsf(a);
        out->half[1] = fabsf(b);
        out->angle = (float)(angle * 180.0 / GLM_PI);
        box_terrain_bounds_add(bounds, out->x - hx, out->z - hz);
        box_terrain_bounds_add(bounds, out->x + hx, out->z + hz);
        result = isfinite(hx) && isfinite(hz) && (a > 0.0f || b > 0.0f || band > 0.0f);
    }

    if (result) {
        bounds[0] -= 0.5 * band;
        bounds[1] -= 0.5 * band;
        bounds[2] += 0.5 * band;
        bounds[3] += 0.5 * band;
    }

    return result;
}

uint64_t box_terrain_shape_hash(
    const ecs_world_t *world,
    ecs_entity_t shape,
    uint64_t h)
{
    const Path2D *p2 = ecs_get(world, shape, Path2D);
    const Path3D *p3 = ecs_get(world, shape, Path3D);
    const Ellipse *ellipse = ecs_get(world, shape, Ellipse);
    const Rectangle *rect = ecs_get(world, shape, Rectangle);
    WorldTransform t;
    box_terrain_transform(world, shape, &t);
    h = box_hash_bytes(h, &t.position, ECS_SIZEOF(dvec3));
    h = box_hash_bytes(h, &t.basis, ECS_SIZEOF(mat3));
    if (p2) {
        h = box_hash_bytes(h, p2->start, ECS_SIZEOF(vec2));
        h = box_hash_bytes(h, &p2->closed, ECS_SIZEOF(bool));
        h = box_hash_bytes(h, &p2->closing, ECS_SIZEOF(PathClosure));
        h = box_hash_bytes(h, &p2->quadratic_ends, ECS_SIZEOF(bool));
        h = box_hash_bytes(h, ecs_vec_first(&p2->segments),
            ecs_vec_count(&p2->segments) * ECS_SIZEOF(PathSegment2D));
    } else if (p3) {
        h = box_hash_bytes(h, p3->start, ECS_SIZEOF(vec3));
        h = box_hash_bytes(h, &p3->closed, ECS_SIZEOF(bool));
        h = box_hash_bytes(h, &p3->closing, ECS_SIZEOF(PathClosure));
        h = box_hash_bytes(h, &p3->quadratic_ends, ECS_SIZEOF(bool));
        h = box_hash_bytes(h, ecs_vec_first(&p3->segments),
            ecs_vec_count(&p3->segments) * ECS_SIZEOF(PathSegment3D));
    }

    const TerrainPathScale *scale = ecs_get(world, shape, TerrainPathScale);
    const PathPoints *points = ecs_get(world, shape, PathPoints);
    if (points) {
        h = box_hash_bytes(h, ecs_vec_first(&points->points),
            ecs_vec_count(&points->points) * ECS_SIZEOF(PathPoint));
    }

    if (scale) {
        h = box_hash_bytes(h, ecs_vec_first(&scale->values),
            ecs_vec_count(&scale->values) * ECS_SIZEOF(float));
    }

    uint8_t kind = (uint8_t)(p2 ? 1 : p3 ? 2 : ellipse ? 3 : rect ? 4 : 0);
    h = box_hash_bytes(h, &kind, ECS_SIZEOF(uint8_t));
    if (ellipse) {
        h = box_hash_bytes(h, ellipse, ECS_SIZEOF(Ellipse));
    } else if (rect) {
        h = box_hash_bytes(h, rect, ECS_SIZEOF(Rectangle));
    }

    return h;
}

/** Get the layers of the biome of an area it draws: those with a material of the palette, at
 * most BOX_TERRAIN_AREA_LAYERS, and the slice of each.
 *
 * @param world The world
 * @param p The palette
 * @param biome The biome
 * @param out Receives the layers
 * @param slices Receives the slice of each
 * @return Layers
 */
static int32_t box_terrain_area_layers(
    const ecs_world_t *world,
    const TerrainPalette *p,
    ecs_entity_t biome,
    BiomeLayer *out,
    uint8_t *slices)
{
    const Biome *b = biome && ecs_is_alive(world, biome) ? ecs_get(world, biome, Biome) : NULL;
    const BiomeLayer *list = b ? ecs_vec_first(&b->layers) : NULL;
    int32_t i, s, count = 0, total = b ? ecs_vec_count(&b->layers) : 0;
    box_terrain_watch_t *watch = box_terrain_derived_watch(world);
    for (i = 0; i < total && count < BOX_TERRAIN_AREA_LAYERS; i ++) {
        ecs_entity_t m = list[i].material;
        if (watch) {
            box_terrain_watch_add(world, watch, m);
            box_terrain_watch_add(world, watch, list[i].weight);
        }

        for (s = 0; m && s < p->count && p->materials[s] != m; s ++) { }
        if (!m || s >= p->count) {
            continue;
        }

        out[count] = list[i];
        out[count].weight = list[i].weight && ecs_is_alive(world, list[i].weight)
            ? list[i].weight : 0;
        slices[count ++] = (uint8_t)s;
    }

    return count;
}

void box_terrain_areas_materials(
    const ecs_world_t *world,
    TerrainPalette *p,
    ecs_entity_t terrain,
    ecs_entity_t *out,
    int32_t *count,
    int32_t max)
{
    int32_t i, k, j;
    if (!p->areas && !ecs_count_id(world, ecs_id(TerrainArea))) {
        goto done;
    }

    if (!p->areas) {
        p->areas = ecs_os_calloc_t(box_terrain_areas_t);
        ecs_vec_init_t(NULL, &p->areas->list, box_terrain_area_t*, 0);
        ecs_vec_init_t(NULL, &p->areas->dirty, double, 0);
        ecs_vec_init_t(NULL, &p->areas->sources, box_terrain_area_src_t, 0);
    }

    ecs_vec_t *sources = &p->areas->sources;

    box_terrain_areas_gather(world, terrain, sources);
    const box_terrain_area_src_t *src = ecs_vec_first(sources);
    for (i = 0; i < ecs_vec_count(sources); i ++) {
        ecs_entity_t biome = src[i].value->biome;
        const Biome *b = biome && ecs_is_alive(world, biome) ? ecs_get(world, biome, Biome) : NULL;
        const BiomeLayer *list = b ? ecs_vec_first(&b->layers) : NULL;
        int32_t total = b ? ecs_vec_count(&b->layers) : 0;
        for (k = 0; k < total && k < BOX_TERRAIN_AREA_LAYERS; k ++) {
            ecs_entity_t m = list[k].material;
            bool seen = !m || !ecs_is_alive(world, m);
            for (j = 0; j < *count && !seen; j ++) {
                seen = out[j] == m;
            }

            if (!seen && *count < max) {
                out[(*count) ++] = m;
            }
        }
    }

done:
    return;
}

/** Lower the coverage and the layers of an area into its outputs: the distance to its shape
 * shifted by the edge noise, a smoothstep of it over the falloff times the mask and the opacity in
 * the first channel, then the weight of each layer, whose edge range reads the distance.
 *
 * @param world The world
 * @param frame The terrain in this frame
 * @param a The area, with its container and distance node
 * @param v Its TerrainArea
 * @param painted The node of the masks of a TerrainPaint shape, 0 for a measured shape
 * @param layers The layers of its biome it draws
 * @param count Layers
 */
static void box_terrain_area_lower(
    ecs_world_t *world,
    const box_terrain_frame_t *frame,
    box_terrain_area_t *a,
    const TerrainArea *v,
    ecs_entity_t painted,
    const BiomeLayer *layers,
    int32_t count)
{
    ecs_entity_t nodes[4 * BOX_TERRAIN_STACK_IMAGES] = {0};
    float falloff = isfinite(v->falloff) && v->falloff > BOX_TERRAIN_AREA_FALLOFF
        ? v->falloff : BOX_TERRAIN_AREA_FALLOFF;
    float amp = isfinite(v->edge_noise.amplitude) ? fabsf(v->edge_noise.amplitude) : 0.0f;
    float scale = isfinite(v->edge_noise.scale) && v->edge_noise.scale > 0.0f
        ? v->edge_noise.scale : BOX_TERRAIN_AREA_NOISE_SCALE;
    int32_t i;
    bool edges = false;
    if (a->lowered && ecs_is_alive(world, a->lowered)) {
        ecs_delete(world, a->lowered);
    }

    a->lowered = ecs_new_w_pair(world, EcsChildOf, a->container);
    box_terrain_lowering_t l = { .world = world, .parent = a->lowered,
        .height = frame->value.height };
    ecs_entity_t noisy = a->distance;
    if (painted) {
        amp = 0.0f;
    }

    if (amp > 0.0f) {
        ecs_entity_t noise = box_terrain_lower_node(&l), scaled = box_terrain_lower_node(&l);
        ecs_entity_t sum = box_terrain_lower_node(&l);
        noisy = box_terrain_lower_node(&l);
        ecs_set(world, noise, TexNoise, { .frequency = 1.0f / scale, .octaves = 2,
            .lacunarity = 2.0f, .gain = 0.5f, .seed = v->edge_noise.seed, .offset = 1.0f,
            .channels = 1 });
        ecs_set(world, scaled, TexMultiply, { .a = noise,
            .b_value = { 2 * amp, 2 * amp, 2 * amp, 2 * amp } });
        ecs_set(world, sum, TexAdd, { .a = a->distance, .b = scaled });
        ecs_set(world, noisy, TexSubtract, { .a = sum, .b_value = { amp, amp, amp, amp } });
    }

    ecs_entity_t coverage = box_terrain_lower_node(&l);
    float h = 0.5f * falloff;
    if (painted) {
        int32_t channel = v->channel >= 0 && v->channel < 4 ? v->channel : 0;
        ecs_set(world, coverage, TexSplit, { .input = painted,
            .channel = (TextureChannel)channel });
    } else {
        ecs_entity_t step = box_terrain_lower_node(&l);
        ecs_set(world, step, TexSmoothstep, { .input = noisy,
            .edge0_value = { -h, -h, -h, -h }, .edge1_value = { h, h, h, h } });
        ecs_set(world, coverage, TexSubtract, { .a_value = { 1, 1, 1, 1 }, .b = step });
    }

    if (v->mask && ecs_is_alive(world, v->mask)) {
        coverage = box_terrain_lower_product(&l, coverage, v->mask);
    }

    a->opacity = box_terrain_lower_node(&l);
    ecs_set(world, a->opacity, TexMultiply, { .a = coverage, .b_value = { 1, 1, 1, 1 } });

    for (i = 0; !painted && i < count; i ++) {
        edges |= box_terrain_range_set(&layers[i].edge);
    }

    if (edges) {
        l.edge = box_terrain_lower_node(&l);
        ecs_set(world, l.edge, TexMultiply, { .a = noisy, .b_value = { -1, -1, -1, -1 } });
    }

    nodes[0] = a->opacity;
    for (i = 0; i < count; i ++) {
        nodes[i + 1] = box_terrain_lower_layer(&l, &layers[i]);
    }

    a->images = (count + 4) / 4;
    for (i = 0; i < a->images; i ++) {
        if (!a->outputs[i] || !ecs_is_alive(world, a->outputs[i])) {
            a->outputs[i] = ecs_new_w_pair(world, EcsChildOf, a->container);
        }

        ecs_set(world, a->outputs[i], TexCombine, {
            .r = nodes[4 * i], .g = nodes[4 * i + 1], .b = nodes[4 * i + 2],
            .a = nodes[4 * i + 3] });
    }
}

/** Get the meters of the distance of an area its coverage and the edge ranges of its layers read.
 *
 * @param v The TerrainArea
 * @param layers The layers it draws
 * @param count Layers
 * @return The range of its distance node
 */
static float box_terrain_area_range(
    const TerrainArea *v,
    const BiomeLayer *layers,
    int32_t count)
{
    float falloff = isfinite(v->falloff) && v->falloff > BOX_TERRAIN_AREA_FALLOFF
        ? v->falloff : BOX_TERRAIN_AREA_FALLOFF;
    float amp = isfinite(v->edge_noise.amplitude) ? fabsf(v->edge_noise.amplitude) : 0.0f;
    float edge = 0.0f;
    int32_t i;
    for (i = 0; i < count; i ++) {
        const BiomeRange *r = &layers[i].edge;
        float reach = r->max + (isfinite(r->fade) && r->fade > 0.0f ? r->fade : 0.0f);
        edge = box_terrain_range_set(r) && isfinite(reach) ? glm_max(edge, reach) : edge;
    }

    return 0.5f * falloff + amp + glm_min(edge, 1024.0f);
}

uint64_t box_terrain_distance_hash(
    const TexAreaDistance *d,
    uint64_t h)
{
    h = box_hash_bytes(h, &d->kind, ECS_SIZEOF(TextureShapeKind));
    h = box_hash_bytes(h, &d->width, ECS_SIZEOF(float) * 3);
    h = box_hash_bytes(h, d->half, ECS_SIZEOF(vec2));
    h = box_hash_bytes(h, d->center, ECS_SIZEOF(vec2));
    h = box_hash_bytes(h, &d->x, ECS_SIZEOF(double) * 2);

    if (ecs_vec_count(&d->scales)) {
        h = box_hash_bytes(h, ecs_vec_first(&d->scales),
            ecs_vec_count(&d->scales) * ECS_SIZEOF(float));
    }

    return box_hash_bytes(h, ecs_vec_first(&d->points),
        ecs_vec_count(&d->points) * ECS_SIZEOF(vec2));
}

/** Set the TexAreaDistance of an area when it differs from the one it has.
 *
 * @param world The world
 * @param a The area, with its distance node
 * @param d The node measured, whose points are moved into the area's node when it is set
 */
static void box_terrain_area_distance_set(
    ecs_world_t *world,
    box_terrain_area_t *a,
    TexAreaDistance *d)
{
    const TexAreaDistance *cur = ecs_get(world, a->distance, TexAreaDistance);
    if (cur && box_terrain_distance_hash(cur, BOX_HASH_SEED) ==
        box_terrain_distance_hash(d, BOX_HASH_SEED))
    {
        goto done;
    }

    TexAreaDistance *dst = ecs_ensure(world, a->distance, TexAreaDistance);
    ecs_vec_t points = dst->points, scales = dst->scales;
    *dst = *d;
    d->points = points;
    d->scales = scales;
    ecs_modified(world, a->distance, TexAreaDistance);
done:
    return;
}

/** Hash what an area is measured from: its TerrainArea, its shape, the frame of its terrain, the
 * layers of its biome with their slices, the height node and its place in the hierarchy.
 *
 * @param world The world
 * @param frame The terrain in this frame
 * @param src The area found
 * @param layers The layers it draws
 * @param slices Their slices
 * @param count Layers
 * @return The hash
 */
static uint64_t box_terrain_area_inputs(
    const ecs_world_t *world,
    const box_terrain_frame_t *frame,
    const box_terrain_area_src_t *src,
    const BiomeLayer *layers,
    const uint8_t *slices,
    int32_t count)
{
    const TerrainArea *v = src->value;
    ecs_entity_t shape = v->shape && ecs_is_alive(world, v->shape) ? v->shape : src->entity;
    uint64_t h = box_terrain_biome_hash(frame->value.height, layers, count);
    int32_t i;
    h = box_hash_bytes(h, slices, count);
    h = box_hash_bytes(h, &shape, ECS_SIZEOF(ecs_entity_t));
    h = box_hash_bytes(h, &v->width, ECS_SIZEOF(float));
    h = box_hash_bytes(h, &v->channel, ECS_SIZEOF(int32_t));
    h = box_hash_bytes(h, &v->mask, ECS_SIZEOF(ecs_entity_t) * 2);
    h = box_hash_bytes(h, &v->falloff, ECS_SIZEOF(float));
    h = box_hash_bytes(h, &v->edge_noise, ECS_SIZEOF(AreaNoise));
    h = box_hash_bytes(h, &v->opacity, ECS_SIZEOF(float));
    h = box_hash_bytes(h, &v->mode, ECS_SIZEOF(AreaMode));
    h = box_hash_bytes(h, &v->keep_all, ECS_SIZEOF(bool));
    h = box_hash_bytes(h, ecs_vec_first(&v->keep),
        ecs_vec_count(&v->keep) * ECS_SIZEOF(ecs_entity_t));
    h = box_hash_bytes(h, frame->local, ECS_SIZEOF(double) * 3);
    for (i = 0; i < src->depth; i ++) {
        h = box_hash_bytes(h, &src->chain[i], ECS_SIZEOF(ecs_entity_t));
        h = box_hash_bytes(h, &src->priorities[i], ECS_SIZEOF(int32_t));
        h = box_hash_bytes(h, src->names[i], ecs_os_strlen(src->names[i]));
    }

    return h;
}

/** Write the ops, the keep mask and the highest slice of an area.
 *
 * @param p The palette
 * @param a The area
 * @param v Its TerrainArea
 * @param layers The layers it draws
 * @param slices Their slices
 * @param count Layers
 */
static void box_terrain_area_ops(
    const TerrainPalette *p,
    box_terrain_area_t *a,
    const TerrainArea *v,
    const BiomeLayer *layers,
    const uint8_t *slices,
    int32_t count)
{
    const ecs_entity_t *keep = ecs_vec_first(&v->keep);
    uint32_t mode = v->mode >= AreaOver && v->mode <= AreaMultiply ? (uint32_t)v->mode : 0u;
    int32_t i, s;
    a->count = 0;
    a->top = 0;
    for (i = 0; i < count; i ++) {
        uint32_t blend = layers[i].blend >= BlendOver && layers[i].blend <= BlendMax
            ? (uint32_t)layers[i].blend : (uint32_t)BlendOver;
        a->ops[a->count ++] = box_terrain_op_ex((uint32_t)(i + 1), slices[i], blend,
            BOX_TERRAIN_OP_AREA_LAYER, 0);
        a->top = slices[i] > a->top ? slices[i] : a->top;
    }

    a->ops[a->count ++] = box_terrain_op_ex(0, count ? slices[0] : 0, mode,
        BOX_TERRAIN_OP_COMPOSITE, 0);
    a->keep[0] = a->keep[1] = v->keep_all ? 0xFFFFFFFFu : 0u;
    for (i = 0; !v->keep_all && i < ecs_vec_count(&v->keep); i ++) {
        for (s = 0; keep[i] && s < p->count; s ++) {
            if (p->materials[s] == keep[i]) {
                a->keep[s / 32] |= 1u << (s % 32);
            }
        }
    }
}

/** Add a rectangle to the rectangles the update of the areas dirties.
 *
 * @param areas The areas
 * @param bounds The rectangle
 */
static void box_terrain_areas_dirty_add(
    box_terrain_areas_t *areas,
    const double bounds[4])
{
    ecs_os_memcpy_n(ecs_vec_grow_t(NULL, &areas->dirty, double, 4), bounds, double, 4);
}

/** Update an area found in this frame: measure its shape and lower its nodes when what they are
 * made from changed, write its ops, and dirty its bounds before and after when its state changed.
 *
 * @param world The world
 * @param frame The terrain in this frame
 * @param p The palette
 * @param a The area
 * @param src The area found
 */
static void box_terrain_area_update(
    ecs_world_t *world,
    const box_terrain_frame_t *frame,
    TerrainPalette *p,
    box_terrain_area_t *a,
    const box_terrain_area_src_t *src)
{
    const TerrainArea *v = src->value;
    BiomeLayer layers[BOX_TERRAIN_AREA_LAYERS];
    uint8_t slices[BOX_TERRAIN_AREA_LAYERS] = {0};
    int32_t count = box_terrain_area_layers(world, p, v->biome, layers, slices);
    uint64_t layout = box_terrain_area_inputs(world, frame, src, layers, slices, count);
    if (!a->container || !ecs_is_alive(world, a->container)) {
        a->container = ecs_new_w_pair(world, EcsChildOf, p->container);
        a->distance = ecs_new_w_pair(world, EcsChildOf, a->container);
        a->lowered = 0;
        a->inputs = a->lowering = 0;
        ecs_os_memset_n(a->outputs, 0, ecs_entity_t, BOX_TERRAIN_STACK_IMAGES);
        ecs_os_memset(a->filters, 0, ECS_SIZEOF(a->filters));
    }

    ecs_entity_t shape = v->shape && ecs_is_alive(world, v->shape) ? v->shape : src->entity;
    uint64_t inputs = box_terrain_shape_hash(world, shape, layout);
    box_terrain_paint_t *paint = box_terrain_paint_get(world, shape);
    ecs_entity_t painted = 0;
    double bounds[4];
    bool shaped = false;
    if (paint) {
        painted = box_terrain_paint_flush(world, paint, frame->scene, &p->areas->dirty);
        shaped = box_terrain_paint_bounds(paint, bounds);
        inputs = box_hash_bytes(inputs, &painted, ECS_SIZEOF(ecs_entity_t));
        inputs = box_hash_bytes(inputs, bounds, ECS_SIZEOF(bounds));
    }

    if (inputs == a->inputs) {
        goto done;
    }

    TexAreaDistance d = {0};
    if (!paint) {
        shaped = box_terrain_shape_distance(world, shape, frame->local, v->width,
            v->section, &d, bounds);
    }

    float range = box_terrain_area_range(v, layers, count);
    d.range = range + BOX_TERRAIN_AREA_RANGE;
    const TexAreaDistance *prev = ecs_get(world, a->distance, TexAreaDistance);
    bool local = a->drawn && shaped && count && !paint && prev && a->layout == layout &&
        d.kind == ShapePolyline && prev->kind == ShapePolyline && d.width == prev->width;
    ecs_vec_clear(&a->segments);
    double reach = 0.5 * d.width + range;
    if (d.kind == ShapePolyline && shaped && !paint) {
        const vec2 *points = ecs_vec_first(&d.points);
        for (int32_t i = 1; i < ecs_vec_count(&d.points); i ++) {
            box_terrain_segment_edit(&a->segments, points[i - 1], points[i], d.x, d.z, reach);
        }
    }

    int32_t start = ecs_vec_count(&p->areas->dirty);
    box_textures_t *textures = local ? box_textures_get(world) : NULL;
    if (local) {
        box_terrain_path_edits(&p->areas->dirty, prev, &d, reach);
    }

    if (textures) {
        textures->changed_node = a->distance;
        textures->changed_count = (ecs_vec_count(&p->areas->dirty) - start) / 4;
        textures->changed_rects = textures->changed_count ?
            ecs_vec_first_t(&p->areas->dirty, double) + start : NULL;
    }

    uint64_t distance = box_terrain_distance_hash(&d, BOX_HASH_SEED);
    box_terrain_area_distance_set(world, a, &d);
    if (textures) {
        textures->changed_node = 0;
        textures->changed_count = 0;
        textures->changed_rects = NULL;
    }

    uint64_t lowering = box_terrain_biome_hash(frame->value.height, layers, count);
    lowering = box_hash_bytes(lowering, &painted, ECS_SIZEOF(ecs_entity_t));
    lowering = box_hash_bytes(lowering, &v->channel, ECS_SIZEOF(int32_t));
    lowering = box_hash_bytes(lowering, &v->mask, ECS_SIZEOF(ecs_entity_t));
    lowering = box_hash_bytes(lowering, &v->falloff, ECS_SIZEOF(float));
    lowering = box_hash_bytes(lowering, &v->edge_noise, ECS_SIZEOF(AreaNoise));
    if (lowering != a->lowering || !a->lowered || !ecs_is_alive(world, a->lowered)) {
        box_terrain_area_lower(world, frame, a, v, painted, layers, count);
        p->areas->prepare |= painted && !shaped && count > 0;
        a->lowering = lowering;
    }

    float opacity = isfinite(v->opacity) && v->opacity > 0.0f ? v->opacity : 0.0f;
    TexMultiply *scale = ecs_get_mut(world, a->opacity, TexMultiply);
    if (scale->b_value[0] != opacity) {
        for (int32_t i = 0; i < 4; i ++) {
            scale->b_value[i] = opacity;
        }

        ecs_modified(world, a->opacity, TexMultiply);
    }

    box_terrain_area_ops(p, a, v, layers, slices, count);
    float grow = painted ? (float)BOX_TERRAIN_PAINT_SIZE / (float)BOX_TERRAIN_PAINT_TEXELS :
        0.5f * (isfinite(v->falloff) && v->falloff > 0.0f ? v->falloff : 0.0f) +
        (isfinite(v->edge_noise.amplitude) ? fabsf(v->edge_noise.amplitude) : 0.0f);
    bounds[0] -= grow;
    bounds[1] -= grow;
    bounds[2] += grow;
    bounds[3] += grow;
    bool drawn = shaped && count > 0;
    uint64_t state = box_hash_bytes(lowering, &distance, ECS_SIZEOF(uint64_t));
    state = box_hash_bytes(state, a->ops, a->count * ECS_SIZEOF(uint32_t));
    state = box_hash_bytes(state, a->keep, ECS_SIZEOF(a->keep));
    state = box_hash_bytes(state, bounds, ECS_SIZEOF(bounds));
    state = box_hash_bytes(state, &drawn, ECS_SIZEOF(bool));
    state = box_hash_bytes(state, &inputs, ECS_SIZEOF(uint64_t));
    if (state != a->state && !local) {
        if (a->drawn) {
            box_terrain_areas_dirty_add(p->areas, a->bounds);
        }

        if (drawn) {
            box_terrain_areas_dirty_add(p->areas, bounds);
        }
    }

    ecs_os_memcpy_n(a->bounds, bounds, double, 4);
    a->drawn = drawn;
    a->layout = layout;
    a->state = state;
    a->inputs = inputs;
    ecs_vec_fini_t(NULL, &d.points, vec2);
    ecs_vec_fini_t(NULL, &d.scales, float);
done:
    return;
}

/** Free an area and delete its nodes.
 *
 * @param world The world or a stage
 * @param a The area
 */
static void box_terrain_area_free(
    ecs_world_t *world,
    box_terrain_area_t *a)
{
    if (a->container && ecs_is_alive(world, a->container) && !ecs_is_fini(world)) {
        ecs_delete(world, a->container);
    }

    ecs_vec_fini_t(NULL, &a->segments, double);
    ecs_os_free(a);
}

void box_terrain_areas_update(
    ecs_world_t *world,
    const box_terrain_frame_t *frame,
    TerrainPalette *p)
{
    box_terrain_areas_t *areas = p->areas;
    ecs_vec_t list;
    int32_t i, k;
    if (!areas) {
        goto done;
    }

    ecs_vec_init_t(NULL, &list, box_terrain_area_t*, 0);
    ecs_vec_clear(&areas->dirty);
    areas->removed = false;
    box_terrain_area_t **prev = ecs_vec_first(&areas->list);
    int32_t prev_count = ecs_vec_count(&areas->list);
    const box_terrain_area_src_t *src = ecs_vec_first(&areas->sources);
    for (i = 0; i < ecs_vec_count(&areas->sources); i ++) {
        box_terrain_area_t *a = NULL;
        for (k = 0; k < prev_count && !a; k ++) {
            if (prev[k] && prev[k]->entity == src[i].entity) {
                a = prev[k];
                prev[k] = NULL;
            }
        }

        if (!a) {
            a = ecs_os_calloc_t(box_terrain_area_t);
            a->entity = src[i].entity;
        }

        box_terrain_area_update(world, frame, p, a, &src[i]);
        *ecs_vec_append_t(NULL, &list, box_terrain_area_t*) = a;
    }

    for (k = 0; k < prev_count; k ++) {
        if (prev[k]) {
            if (prev[k]->drawn) {
                box_terrain_areas_dirty_add(areas, prev[k]->bounds);
            }

            areas->removed = true;
            box_terrain_area_free(world, prev[k]);
        }
    }

    ecs_vec_fini_t(NULL, &areas->list, box_terrain_area_t*);
    areas->list = list;
done:
    return;
}

int32_t box_terrain_tile_compose(
    const TerrainPalette *p,
    const double window[4],
    box_terrain_stack_t *stack,
    box_terrain_area_t **areas)
{
    int32_t units[BOX_TERRAIN_TILE_RULES], unit_count = 0, i, k, n = 0;
    box_terrain_area_t **list = p->areas ? ecs_vec_first(&p->areas->list) : NULL;
    int32_t count = p->areas ? ecs_vec_count(&p->areas->list) : 0;
    ecs_os_memset_t(stack, 0, box_terrain_stack_t);
    stack->count = p->layers < BOX_TERRAIN_STACK_OPS ? p->layers : BOX_TERRAIN_STACK_OPS;
    ecs_os_memcpy_n(stack->ops, p->ops, uint32_t, stack->count);
    stack->images = p->rules;
    stack->fallback = p->fallback;
    for (i = 0; i < p->rules; i ++) {
        units[unit_count ++] = 1;
    }

    for (i = 0; i < count; i ++) {
        box_terrain_area_t *a = list[i];
        if (!a->drawn || n >= BOX_TERRAIN_TILE_AREAS ||
            stack->images + a->images > BOX_TERRAIN_TILE_RULES ||
            stack->count + a->count > BOX_TERRAIN_STACK_OPS ||
            (!ecs_vec_count(&a->segments) && (a->bounds[0] > window[2] ||
                a->bounds[2] < window[0] || a->bounds[1] > window[3] ||
                a->bounds[3] < window[1])))
        {
            continue;
        }

        const double *segments = ecs_vec_first(&a->segments);
        int32_t length = ecs_vec_count(&a->segments);
        bool hit = !length;
        for (k = 0; k < length && !hit; k += 4) {
            hit = segments[k] <= window[2] && segments[k + 2] >= window[0] &&
                segments[k + 1] <= window[3] && segments[k + 3] >= window[1];
        }

        if (!hit) {
            continue;
        }

        uint32_t base = (uint32_t)stack->images * 4u;
        for (k = 0; k < a->count; k ++) {
            uint32_t op = a->ops[k], input = (op & BOX_TERRAIN_OP_INPUT) + base;
            op = (op & ~(BOX_TERRAIN_OP_INPUT | (0xFu << BOX_TERRAIN_OP_AREA))) |
                (input & BOX_TERRAIN_OP_INPUT) | ((uint32_t)n << BOX_TERRAIN_OP_AREA);
            stack->ops[stack->count ++] = op;
        }

        stack->keep[n][0] = a->keep[0];
        stack->keep[n][1] = a->keep[1];
        stack->images += a->images;
        units[unit_count ++] = a->images;
        areas[n ++] = a;
    }

    box_terrain_stack_plan(stack, units, unit_count);

    return n;
}

bool box_terrain_areas_touch(
    const TerrainPalette *p,
    const double window[4])
{
    const double *r = p->areas ? ecs_vec_first(&p->areas->dirty) : NULL;
    int32_t i, n = p->areas ? ecs_vec_count(&p->areas->dirty) / 4 : 0;
    bool result = false;
    for (i = 0; i < n && !result; i ++) {
        const double *b = &r[i * 4];
        result = !(b[0] > window[2] || b[2] < window[0] || b[1] > window[3] || b[3] < window[1]);
    }

    return result;
}

void box_terrain_areas_free(
    box_terrain_areas_t *areas)
{
    int32_t i;
    if (!areas) {
        goto done;
    }

    for (i = 0; i < ecs_vec_count(&areas->list); i ++) {
        box_terrain_area_t *a = ecs_vec_get_t(&areas->list, box_terrain_area_t*, i)[0];
        ecs_vec_fini_t(NULL, &a->segments, double);
        ecs_os_free(a);
    }

    ecs_vec_fini_t(NULL, &areas->list, box_terrain_area_t*);
    ecs_vec_fini_t(NULL, &areas->dirty, double);
    ecs_vec_fini(NULL, &areas->sources, ECS_SIZEOF(box_terrain_area_src_t));
    ecs_os_free(areas);
done:
    return;
}

void box_terrain_areas_release(
    ecs_world_t *world,
    TerrainPalette *p)
{
    box_terrain_areas_t *areas = p->areas;
    int32_t i;
    for (i = 0; areas && i < ecs_vec_count(&areas->list); i ++) {
        box_terrain_area_t *a = ecs_vec_get_t(&areas->list, box_terrain_area_t*, i)[0];
        if (a->container && ecs_is_alive(world, a->container) && !ecs_is_fini(world)) {
            ecs_delete(world, a->container);
        }
    }

    box_terrain_areas_free(areas);
    p->areas = NULL;
}

const double* box_terrain_area_dirty(
    const ecs_world_t *world,
    ecs_entity_t terrain,
    int32_t *count)
{
    const TerrainPalette *p = ecs_get(world, terrain, TerrainPalette);
    const box_terrain_areas_t *areas = p ? p->areas : NULL;
    *count = areas ? ecs_vec_count(&areas->dirty) / 4 : 0;

    return *count ? ecs_vec_first(&areas->dirty) : NULL;
}
