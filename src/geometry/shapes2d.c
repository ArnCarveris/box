/**
 * @file geometry/shapes2d.c
 * @brief Resolves Rect, Circle, Line and Polygon2D with their Border and Image into Shape2D and
 * ShapeMesh.
 *
 * Every 2D shape shares one cached unit quad; the renderer shades it with a signed distance.
 * The nine parts of an ImageSlice are resolved here too, for the renderer and picking, and the
 * edges of a Polygon2D, sampled from its path as the profiles sample theirs.
 */

#include "shape2d.h"
#include "paths.h"
#include <math.h>

ECS_COMPONENT_DECLARE(Shape2D);
ECS_COMPONENT_DECLARE(Polygon2DEdges);

/** Key of the 2D quad, which has one mesh for every shape.
 *
 * @param value The shape value
 * @param key The key
 */
static void box_shape2d_key(
    const void *value,
    box_shape_key_t *key)
{
    (void)value;
    (void)key;
}

/** Generate a unit quad in the XY plane facing +Z, v 0 at the top.
 *
 * @param value The shape value
 * @param key The key
 * @param mesh The mesh
 */
static void box_shape2d_generate(
    const void *value,
    const box_shape_key_t *key,
    box_mesh_t *mesh)
{
    vec3 normal = { 0.0f, 0.0f, 1.0f };
    (void)value;
    (void)key;
    int32_t a = box_mesh_vertex(mesh, (vec3){ -0.5f, -0.5f, 0.0f }, normal, 0.0f, 1.0f);
    int32_t b = box_mesh_vertex(mesh, (vec3){ 0.5f, -0.5f, 0.0f }, normal, 1.0f, 1.0f);
    int32_t c = box_mesh_vertex(mesh, (vec3){ 0.5f, 0.5f, 0.0f }, normal, 1.0f, 0.0f);
    int32_t d = box_mesh_vertex(mesh, (vec3){ -0.5f, 0.5f, 0.0f }, normal, 0.0f, 0.0f);
    box_mesh_triangle(mesh, a, b, c);
    box_mesh_triangle(mesh, a, c, d);
}

/** The 2D components of an entity and the components its shape resolves to: values of one
 * entity, or the columns of a table */
typedef struct box_shape2d_row_t {
    const Rect *rect;          /**< Rect, NULL for none */
    const Circle *circle;      /**< Circle, NULL for none */
    const Line *line;          /**< Line, NULL for none */
    const Polygon2D *polygon;  /**< Polygon2D, NULL for none */
    const Border *border;      /**< Border, NULL for none */
    const Image *image;        /**< Image, NULL for none */
    const ImageSlice *slice;   /**< ImageSlice, NULL for none */
    ShapeMesh *mesh;           /**< ShapeMesh, NULL for none */
    Shape2D *shape;            /**< Shape2D, NULL for none */
    Polygon2DEdges *edges;     /**< Polygon2DEdges, NULL for none */
} box_shape2d_row_t;

/** Get a column of the table of an observer event from its first entity, unless the entities
 * lose the component.
 *
 * @param it The observer iterator
 * @param id The component
 * @param remaining The table the entities move to as they lose components, NULL when they keep
 * them
 * @return The values, NULL when the table has none or the entities lose them
 */
static void* box_shape2d_column(
    const ecs_iter_t *it,
    ecs_id_t id,
    const ecs_table_t *remaining)
{
    void *result = NULL;
    if (!remaining || ecs_table_has_id(it->world, remaining, id)) {
        result = ecs_table_get_id(it->world, it->table, id, it->offset);
    }

    return result;
}

/** Append the edges of one closed or open ring of points, scaled and offset.
 *
 * @param points The points
 * @param count Number of points
 * @param closed Whether the ring closes back to its first point
 * @param polygon The polygon, its scale and offset
 * @param edges Receives the edges
 */
static void box_shape2d_ring(
    const vec2 *points,
    int32_t count,
    bool closed,
    const Polygon2D *polygon,
    ecs_vec_t *edges)
{
    int32_t i, last = closed ? count : count - 1;
    for (i = 0; i < last; i ++) {
        const float *a = points[i], *b = points[(i + 1) % count];
        float *out = *ecs_vec_append_t(NULL, edges, vec4);
        out[0] = a[0] * polygon->scale[0] + polygon->offset[0];
        out[1] = a[1] * polygon->scale[1] + polygon->offset[1];
        out[2] = b[0] * polygon->scale[0] + polygon->offset[0];
        out[3] = b[1] * polygon->scale[1] + polygon->offset[1];
    }
}

/** Append the edges of a Path3D seen from above, its x and z as the x and y of the polygon.
 *
 * @param world The world
 * @param asset The entity with the Path3D
 * @param polygon The polygon, its scale and offset
 * @param edges Receives the edges
 * @return Whether the path has enough points
 */
static bool box_shape2d_path3(
    const ecs_world_t *world,
    ecs_entity_t asset,
    const Polygon2D *polygon,
    ecs_vec_t *edges)
{
    const Path3D *path = ecs_get(world, asset, Path3D);
    ecs_vec_t samples = {0};
    bool result = box_path3_sample(world, asset, &samples);
    int32_t i, count = ecs_vec_count(&samples);
    result = result && count >= (path->closed ? 3 : 2);
    if (result) {
        vec2 *points = ecs_os_malloc_n(vec2, count);
        const vec3 *p = ecs_vec_first(&samples);
        for (i = 0; i < count; i ++) {
            points[i][0] = p[i][0];
            points[i][1] = p[i][2];
        }

        box_shape2d_ring(points, count, path->closed, polygon, edges);
        ecs_os_free(points);
    }

    ecs_vec_fini_t(NULL, &samples, vec3);

    return result;
}

/** Sample the edges of a Polygon2D: its outline and holes, scaled and offset, as
 * Polygon2DEdges holds them.
 *
 * @param world The world
 * @param polygon The polygon
 * @param edges Receives the edges, appended as vec4
 * @param open Receives whether the path is open, a stroke
 * @return Whether the polygon has a valid path, false leaves edges as they were
 */
static bool box_shape2d_polygon_edges(
    const ecs_world_t *world,
    const Polygon2D *polygon,
    ecs_vec_t *edges,
    bool *open)
{
    ecs_entity_t asset = polygon->path;
    bool alive = asset && ecs_is_alive(world, asset);
    const Profile2D *profile = alive ? ecs_get(world, asset, Profile2D) : NULL;
    const Path2D *path = alive && !profile ? ecs_get(world, asset, Path2D) : NULL;
    const Path3D *path3 = alive && !profile && !path ? ecs_get(world, asset, Path3D) : NULL;
    int32_t holes = profile ? ecs_vec_count(&profile->holes) : 0;
    const ecs_entity_t *hole = profile ? ecs_vec_first(&profile->holes) : NULL;
    int32_t ring, first = ecs_vec_count(edges);
    ecs_vec_t samples = {0};
    bool result = (profile || path) && (!holes || hole);
    *open = (path && !path->closed) || (path3 && !path3->closed);
    if (path3) {
        result = box_shape2d_path3(world, asset, polygon, edges);
        holes = -1;
    }

    for (ring = 0; result && ring <= holes; ring ++) {
        ecs_entity_t e = profile ? (ring ? hole[ring - 1] : profile->outer) : asset;
        const Path2D *p = e && ecs_is_alive(world, e) ? ecs_get(world, e, Path2D) : NULL;
        result = p && (p->closed || (!profile && *open));
        ecs_vec_clear(&samples);
        result = result && box_path2_sample(world, e, &samples);
        int32_t count = ecs_vec_count(&samples);
        result = result && count >= (*open ? 2 : 3);
        if (result) {
            box_shape2d_ring(ecs_vec_first(&samples), count, !*open, polygon, edges);
        }
    }

    if (!result) {
        ecs_vec_set_count_t(NULL, edges, vec4, first);
    }

    ecs_vec_fini_t(NULL, &samples, vec2);

    return result;
}

float box_shape2d_polygon_distance(
    const vec4 *edges,
    int32_t count,
    float stroke,
    float x,
    float y)
{
    float best = INFINITY;
    bool inside = false;
    int32_t i;
    for (i = 0; i < count; i ++) {
        float ax = edges[i][0], ay = edges[i][1], ex = edges[i][2] - ax, ey = edges[i][3] - ay;
        float wx = x - ax, wy = y - ay, len = ex * ex + ey * ey;
        float t = len > 0.0f ? glm_clamp((wx * ex + wy * ey) / len, 0.0f, 1.0f) : 0.0f;
        float dx = wx - ex * t, dy = wy - ey * t;
        best = glm_min(best, dx * dx + dy * dy);
        if ((ay > y) != (edges[i][3] > y) && x < ax + (y - ay) * ex / ey) {
            inside = !inside;
        }
    }

    float d = sqrtf(best);

    return stroke > 0.0f ? d - stroke : (inside ? -d : d);
}

bool box_shape2d_polygon_contains(
    const ecs_world_t *world,
    ecs_entity_t e,
    float x,
    float y)
{
    const Shape2D *shape = ecs_get(world, e, Shape2D);
    const Polygon2DEdges *polygon = shape && shape->kind == BOX_SHAPE2D_POLYGON
        ? ecs_get(world, e, Polygon2DEdges) : NULL;
    bool result = false;
    if (polygon && ecs_vec_count(&polygon->edges)) {
        result = box_shape2d_polygon_distance(ecs_vec_first(&polygon->edges),
            ecs_vec_count(&polygon->edges), polygon->open ? shape->width * 0.5f : 0.0f,
            x, y) <= 0.0f;
    }

    return result;
}

/** Resolve the edges of a polygon and its bounds: of its edges, grown by half the width of a
 * stroke.
 *
 * @param world The world
 * @param polygon The polygon
 * @param edges Receives the edges, empty when the path is not valid
 * @param out The resolved shape
 * @return Whether the polygon has an outline of at most BOX_POLYGON2D_MAX_EDGES edges with an
 * area, or a stroke of a width
 */
static bool box_shape2d_polygon_bounds(
    const ecs_world_t *world,
    const Polygon2D *polygon,
    Polygon2DEdges *edges,
    Shape2D *out)
{
    float lo[2] = { INFINITY, INFINITY }, hi[2] = { -INFINITY, -INFINITY };
    int32_t i, count = 0;
    bool open = false;
    ecs_vec_clear(&edges->edges);
    bool result = box_shape2d_polygon_edges(world, polygon, &edges->edges, &open);
    edges->open = open;
    const vec4 *e = ecs_vec_first(&edges->edges);
    count = ecs_vec_count(&edges->edges);
    for (i = 0; i < count; i ++) {
        lo[0] = glm_min(lo[0], glm_min(e[i][0], e[i][2]));
        lo[1] = glm_min(lo[1], glm_min(e[i][1], e[i][3]));
        hi[0] = glm_max(hi[0], glm_max(e[i][0], e[i][2]));
        hi[1] = glm_max(hi[1], glm_max(e[i][1], e[i][3]));
    }

    float grow = 0.0f;
    if (open) {
        out->width = isfinite(polygon->width) ? glm_max(polygon->width, 0.0f) : 0.0f;
        grow = out->width * 0.5f;
        result = result && out->width > 0.0f;
    }

    if (count && result) {
        out->center[0] = (lo[0] + hi[0]) * 0.5f;
        out->center[1] = (lo[1] + hi[1]) * 0.5f;
        out->size[0] = hi[0] - lo[0] + 2.0f * grow;
        out->size[1] = hi[1] - lo[1] + 2.0f * grow;
    }

    out->edges = count;
    result = result && count > 0 && count <= BOX_POLYGON2D_MAX_EDGES &&
        isfinite(out->size[0]) && isfinite(out->size[1]) && isfinite(out->center[0]) &&
        isfinite(out->center[1]) && out->size[0] > 0.0f && out->size[1] > 0.0f;
    if (count > BOX_POLYGON2D_MAX_EDGES) {
        ecs_warn("Polygon2D: %d edges, more than the %d drawn", count,
            BOX_POLYGON2D_MAX_EDGES);
    }

    return result;
}

/** Resolve the geometry of an entity: a Rect, else a Circle, else a Line, else a Polygon2D,
 * and the edges of a Polygon2D into its Polygon2DEdges.
 *
 * @param world The world
 * @param row The components of the entity
 * @param out The resolved shape
 * @param scale Receives the instance scale of the unit quad
 * @return Whether the shape has an area to draw
 */
static bool box_shape2d_geometry(
    const ecs_world_t *world,
    const box_shape2d_row_t *row,
    Shape2D *out,
    vec3 scale)
{
    const Rect *rect = row->rect;
    const Circle *circle = row->circle;
    const Line *line = row->line;
    const Polygon2D *polygon = row->polygon;
    Polygon2DEdges *edges = row->edges;
    bool result = false;
    glm_vec3_one(scale);
    if (rect) {
        out->kind = BOX_SHAPE2D_RECT;
        out->size[0] = rect->width;
        out->size[1] = rect->height;
        result = rect->width > 0.0f && rect->height > 0.0f;
    } else if (circle) {
        out->kind = BOX_SHAPE2D_RECT;
        out->size[0] = circle->radius * 2.0f;
        out->size[1] = circle->radius * 2.0f;
        out->radius = circle->radius;
        result = circle->radius > 0.0f;
    } else if (line) {
        out->kind = BOX_SHAPE2D_LINE;
        out->line[0] = line->x1;
        out->line[1] = line->y1;
        out->line[2] = line->x2;
        out->line[3] = line->y2;
        out->width = glm_max(line->width, 0.0f);
        result = out->width > 0.0f && (line->x1 != line->x2 || line->y1 != line->y2);
    } else if (polygon) {
        out->kind = BOX_SHAPE2D_POLYGON;
        result = edges && box_shape2d_polygon_bounds(world, polygon, edges, out);
    }

    if (edges && out->kind != BOX_SHAPE2D_POLYGON) {
        ecs_vec_clear(&edges->edges);
        edges->open = false;
    }

    if (out->kind == BOX_SHAPE2D_RECT) {
        scale[0] = out->size[0];
        scale[1] = out->size[1];
    } else if (out->kind == BOX_SHAPE2D_LINE) {
        scale[0] = 2.0f * glm_max(fabsf(out->line[0]), fabsf(out->line[2])) + out->width;
        scale[1] = 2.0f * glm_max(fabsf(out->line[1]), fabsf(out->line[3])) + out->width;
    } else if (out->kind == BOX_SHAPE2D_POLYGON) {
        scale[0] = 2.0f * (fabsf(out->center[0]) + out->size[0] * 0.5f);
        scale[1] = 2.0f * (fabsf(out->center[1]) + out->size[1] * 0.5f);
    }

    return result;
}

void box_shape2d_border(
    Shape2D *shape,
    const Border *border)
{
    shape->border = border->width > 0.0f ? border->width : 0.0f;
    shape->border_color = border->color;
    if (shape->kind == BOX_SHAPE2D_RECT && shape->radius == 0.0f) {
        shape->radius = border->radius > 0.0f ? border->radius : 0.0f;
    }
}

/** Resolve the Border and Image of an entity into its shape.
 *
 * @param row The components of the entity
 * @param out The resolved shape
 */
static void box_shape2d_fill(
    const box_shape2d_row_t *row,
    Shape2D *out)
{
    const Border *border = row->border;
    const Image *image = row->image;
    const ImageSlice *slice = row->slice;
    out->uv[0] = 1.0f;
    out->uv[1] = 1.0f;
    if (border) {
        box_shape2d_border(out, border);
    }

    if (image) {
        out->texture = image->texture;
        out->uv[0] = image->u1 - image->u0;
        out->uv[1] = image->v1 - image->v0;
        out->uv[2] = image->u0;
        out->uv[3] = image->v0;
        out->sliced = slice && out->kind == BOX_SHAPE2D_RECT && row->rect != NULL;
    }
}

/** Bring the ShapeMesh and Shape2D of an entity up to date with its 2D components.
 *
 * Both come with the shape through the With trait, so they are written in place; ShapeMesh
 * only when its mesh or scale changes. An entity that lost its last 2D shape loses them through
 * the stage. A line scales the quad to bounds centered on the origin that hold both ends.
 *
 * @param it The observer iterator
 * @param shape The registered quad
 * @param e The entity
 * @param row The components of the entity
 * @param removed Whether the entity loses components
 */
static void box_shape2d_resolve(
    ecs_iter_t *it,
    const box_shape_t *shape,
    ecs_entity_t e,
    const box_shape2d_row_t *row,
    bool removed)
{
    Shape2D resolved = {0};
    vec3 scale;
    bool drawn = box_shape2d_geometry(it->world, row, &resolved, scale);
    ShapeMesh *mesh = row->mesh;
    Shape2D *dst = row->shape;
    if (row->edges && !row->polygon) {
        ecs_remove(it->stage, e, Polygon2DEdges);
    }

    if (!resolved.kind) {
        if (dst && removed) {
            ecs_remove(it->stage, e, ShapeMesh);
            ecs_remove(it->stage, e, Shape2D);
        }

        goto done;
    }

    box_shape2d_fill(row, &resolved);
    if (dst) {
        *dst = resolved;
        ecs_modified(it->stage, e, Shape2D);
    }

    if (mesh && (!mesh->mesh != !drawn || ecs_os_memcmp(mesh->scale, scale, ECS_SIZEOF(vec3)))) {
        uint32_t handle = drawn ? box_mesh_cache_acquire(shape->cache, shape, NULL) : 0;
        box_shape_mesh_release(shape->cache, mesh);
        mesh->mesh = handle;
        mesh->render_mesh = 0;
        glm_vec3_copy(scale, mesh->scale);
        ecs_modified(it->stage, e, ShapeMesh);
    }

done:
    return;
}

/** Resolve the entities of an observer event from the columns of their table.
 *
 * @param it The observer iterator
 * @param remaining The table the entities move to as they lose components, NULL when they keep
 * them
 */
static void box_shape2d_resolve_all(
    ecs_iter_t *it,
    const ecs_table_t *remaining)
{
    box_shape2d_row_t c = {
        .rect = box_shape2d_column(it, ecs_id(Rect), remaining),
        .circle = box_shape2d_column(it, ecs_id(Circle), remaining),
        .line = box_shape2d_column(it, ecs_id(Line), remaining),
        .polygon = box_shape2d_column(it, ecs_id(Polygon2D), remaining),
        .border = box_shape2d_column(it, ecs_id(Border), remaining),
        .image = box_shape2d_column(it, ecs_id(Image), remaining),
        .slice = box_shape2d_column(it, ecs_id(ImageSlice), remaining),
        .mesh = box_shape2d_column(it, ecs_id(ShapeMesh), NULL),
        .shape = box_shape2d_column(it, ecs_id(Shape2D), NULL),
        .edges = box_shape2d_column(it, ecs_id(Polygon2DEdges), NULL)
    };

    for (int32_t i = 0; i < it->count; i ++) {
        box_shape2d_row_t row = {
            .rect = c.rect ? &c.rect[i] : NULL,
            .circle = c.circle ? &c.circle[i] : NULL,
            .line = c.line ? &c.line[i] : NULL,
            .polygon = c.polygon ? &c.polygon[i] : NULL,
            .border = c.border ? &c.border[i] : NULL,
            .image = c.image ? &c.image[i] : NULL,
            .slice = c.slice ? &c.slice[i] : NULL,
            .mesh = c.mesh ? &c.mesh[i] : NULL,
            .shape = c.shape ? &c.shape[i] : NULL,
            .edges = c.edges ? &c.edges[i] : NULL
        };
        box_shape2d_resolve(it, it->ctx, it->entities[i], &row, remaining != NULL);
    }
}

/** Resolve the slices of one axis of a sliced Image: the edges of the three parts before the
 * corners are fit and the texture coordinates at them.
 *
 * @param lo Inset at the start in texels
 * @param hi Inset at the end in texels
 * @param texels Texels of the area along the axis
 * @param c0 Texture coordinate of the start of the area
 * @param c1 Texture coordinate of the end of the area
 * @param coords Receives the texture coordinates at the four edges
 * @param insets Receives the clamped insets in texels
 */
static void box_image_slice_axis(
    float lo,
    float hi,
    float texels,
    float c0,
    float c1,
    float coords[4],
    float insets[2])
{
    lo = isfinite(lo) ? glm_clamp(lo, 0.0f, texels) : 0.0f;
    hi = isfinite(hi) ? glm_clamp(hi, 0.0f, texels - lo) : 0.0f;
    insets[0] = lo;
    insets[1] = hi;
    coords[0] = c0;
    coords[1] = c0 + (c1 - c0) * (lo / texels);
    coords[2] = c1 - (c1 - c0) * (hi / texels);
    coords[3] = c1;
}

bool box_image_slice_resolve(
    const Image *image,
    const ImageSlice *slice,
    float texture_width,
    float texture_height,
    float width,
    float height,
    box_image_slice_t *out)
{
    float tw = fabsf(image->u1 - image->u0) * texture_width;
    float th = fabsf(image->v1 - image->v0) * texture_height;
    float ix[2], iy[2];
    bool result = isfinite(tw) && isfinite(th) && tw > 0.0f && th > 0.0f &&
        isfinite(width) && isfinite(height) && width > 0.0f && height > 0.0f;
    ecs_os_zeromem(out);
    out->x[2] = out->x[3] = width;
    out->y[2] = out->y[3] = height;
    out->u[0] = out->u[1] = image->u0;
    out->u[2] = out->u[3] = image->u1;
    out->v[0] = out->v[1] = image->v0;
    out->v[2] = out->v[3] = image->v1;
    out->scale = 1.0f;
    if (!result) {
        goto done;
    }

    float scale = isfinite(slice->scale) && slice->scale > 0.0f ? slice->scale : 1.0f;
    box_image_slice_axis(slice->left, slice->right, tw, image->u0, image->u1, out->u, ix);
    box_image_slice_axis(slice->top, slice->bottom, th, image->v0, image->v1, out->v, iy);
    float fit = 1.0f, across = (ix[0] + ix[1]) * scale, down = (iy[0] + iy[1]) * scale;
    if (across > width) {
        fit = width / across;
    }

    if (down > height) {
        fit = glm_min(fit, height / down);
    }

    scale *= fit;
    out->scale = scale;
    out->x[1] = ix[0] * scale;
    out->x[2] = glm_max(width - ix[1] * scale, out->x[1]);
    out->y[1] = iy[0] * scale;
    out->y[2] = glm_max(height - iy[1] * scale, out->y[1]);
    float mid_x = (tw - ix[0] - ix[1]) * scale, mid_y = (th - iy[0] - iy[1]) * scale;
    if (slice->edges == SliceTile) {
        out->period[0] = mid_x;
        out->period[1] = mid_y;
    }

    if (slice->center == SliceTile) {
        out->period[2] = mid_x;
        out->period[3] = mid_y;
    }

    out->hollow = slice->hollow;
done:
    return result;
}

/** Map a position along one axis of a sliced Image to its texture coordinate.
 *
 * @param p The position
 * @param edges The edges of the parts
 * @param coords The texture coordinates at the edges
 * @param period Length the middle part repeats at, 0 when it stretches
 * @return The texture coordinate
 */
static float box_image_slice_axis_map(
    float p,
    const float edges[4],
    const float coords[4],
    float period)
{
    float t, result;
    if (p < edges[1]) {
        t = (p - edges[0]) / glm_max(edges[1] - edges[0], 1e-9f);
        result = coords[0] + (coords[1] - coords[0]) * t;
    } else if (p > edges[2]) {
        t = (p - edges[2]) / glm_max(edges[3] - edges[2], 1e-9f);
        result = coords[2] + (coords[3] - coords[2]) * t;
    } else {
        if (period > 0.0f) {
            t = (p - edges[1]) / period;
            t -= floorf(t);
        } else {
            t = (p - edges[1]) / glm_max(edges[2] - edges[1], 1e-9f);
        }

        result = coords[1] + (coords[2] - coords[1]) * t;
    }

    return result;
}

bool box_image_slice_map(
    const box_image_slice_t *slice,
    float x,
    float y,
    float uv[2])
{
    bool mid_x = x >= slice->x[1] && x <= slice->x[2];
    bool mid_y = y >= slice->y[1] && y <= slice->y[2];
    uv[0] = box_image_slice_axis_map(x, slice->x, slice->u,
        slice->period[mid_y ? 2 : 0]);
    uv[1] = box_image_slice_axis_map(y, slice->y, slice->v,
        slice->period[mid_x ? 3 : 1]);

    return !(slice->hollow && mid_x && mid_y);
}

/** Resolve the entities whose 2D shape, Border or Image was set.
 *
 * @param it The iterator
 */
static void box_shape2d_on_set(
    ecs_iter_t *it)
{
    box_shape2d_resolve_all(it, NULL);
}

/** Resolve the entities that lose a 2D shape, Border or Image, unless they are deleted.
 *
 * @param it The iterator
 */
static void box_shape2d_on_remove(
    ecs_iter_t *it)
{
    if (it->other_table && ecs_table_get_type(it->other_table)->count) {
        box_shape2d_resolve_all(it, it->other_table);
    }
}

/** Observer that records the path or profile a polygon draws, and the paths of the profile, as
 * GeometryUses pairs of the entity that owns the Polygon2D.
 *
 * @param it The observer iterator
 */
static void box_polygon2d_uses_set(
    ecs_iter_t *it)
{
    int32_t count = ecs_field_is_self(it, 0) ? it->count : 0;
    const Polygon2D *polygons = ecs_field(it, Polygon2D, 0);
    ecs_vec_t uses;
    ecs_vec_init_t(NULL, &uses, ecs_entity_t, 0);
    for (int32_t i = 0; i < count; i ++) {
        ecs_vec_clear(&uses);
        box_geometry_uses_add(it->world, &uses, polygons[i].path);
        box_geometry_uses(it->world, it->stage, it->entities[i], &uses);
    }

    ecs_vec_fini_t(NULL, &uses, ecs_entity_t);
}

/** Resolve the polygons again whose Path2D, Path3D or Profile2D changed.
 *
 * @param it The observer iterator
 */
static void box_polygon2d_asset_changed(
    ecs_iter_t *it)
{
    for (int32_t j = 0; j < it->count; j ++) {
        ecs_iter_t users = ecs_each_id(it->world, ecs_pair(GeometryUses, it->entities[j]));
        while (ecs_each_next(&users)) {
            for (int32_t i = 0; i < users.count; i ++) {
                if (ecs_owns(it->world, users.entities[i], Polygon2D)) {
                    ecs_modified(it->stage, users.entities[i], Polygon2D);
                }
            }
        }
    }
}

void box_geometry_shapes2d_init(
    ecs_world_t *world)
{
    ecs_entity_t shapes[4] = { ecs_id(Rect), ecs_id(Circle), ecs_id(Line), ecs_id(Polygon2D) };
    ecs_entity_t assets[3] = { ecs_id(Path2D), ecs_id(Path3D), ecs_id(Profile2D) };
    int32_t i;
    ECS_COMPONENT_DEFINE(world, Shape2D);
    ecs_set_hooks(world, Shape2D, { .ctor = flecs_default_ctor });
    ECS_COMPONENT_DEFINE(world, Polygon2DEdges);
    box_owned_hooks(world, Polygon2DEdges, BOX_OWNED_VEC(Polygon2DEdges, edges, vec4));
    ecs_add_pair(world, ecs_id(Polygon2D), EcsWith, ecs_id(Polygon2DEdges));
    box_types_default(world, Border, { .color = { 0, 0, 0, 255 } });
    box_types_default(world, BoxShadow, { .color = { 0, 0, 0, 255 } });
    box_types_default(world, Line, { .width = 1.0f });
    box_types_default(world, Polygon2D, { .scale = { 1.0f, 1.0f }, .width = 1.0f });
    box_types_default(world, Image, { .u1 = 1.0f, .v1 = 1.0f });
    box_types_default(world, ImageSlice, { .scale = 1.0f });
    box_shape_t *quad = box_mesh_cache_add_shape(box_mesh_cache_of(world),
        &(box_shape_desc_t){
            .component = ecs_id(Rect),
            .key = box_shape2d_key,
            .generate = box_shape2d_generate
        });
    for (i = 0; i < 4; i ++) {
        ecs_add_pair(world, shapes[i], EcsWith, ecs_id(ShapeMesh));
        ecs_add_pair(world, shapes[i], EcsWith, ecs_id(Shape2D));
    }

    ecs_term_t terms[7] = {
        { .id = ecs_id(Rect), .src.id = EcsSelf, .oper = EcsOr },
        { .id = ecs_id(Circle), .src.id = EcsSelf, .oper = EcsOr },
        { .id = ecs_id(Line), .src.id = EcsSelf, .oper = EcsOr },
        { .id = ecs_id(Polygon2D), .src.id = EcsSelf },
        { .id = ecs_id(Border), .src.id = EcsSelf, .oper = EcsOptional },
        { .id = ecs_id(Image), .src.id = EcsSelf, .oper = EcsOptional },
        { .id = ecs_id(ImageSlice), .src.id = EcsSelf, .oper = EcsOptional }
    };
    ecs_observer_desc_t on_set = {
        .events = { EcsOnSet },
        .callback = box_shape2d_on_set,
        .ctx = quad
    };
    ecs_observer_desc_t on_remove = {
        .events = { EcsOnRemove },
        .callback = box_shape2d_on_remove,
        .ctx = quad
    };
    ecs_os_memcpy(on_set.query.terms, terms, ECS_SIZEOF(terms));
    ecs_os_memcpy(on_remove.query.terms, terms, ECS_SIZEOF(terms));
    ecs_observer_init(world, &on_set);
    ecs_observer_init(world, &on_remove);

    ecs_observer(world, {
        .query.terms = {{ .id = ecs_id(Polygon2D) }},
        .query.flags = EcsQueryMatchPrefab | EcsQueryMatchDisabled,
        .events = { EcsOnSet },
        .callback = box_polygon2d_uses_set
    });

    for (i = 0; i < 3; i ++) {
        ecs_observer(world, {
            .query.terms = {{ .id = assets[i] }},
            .query.flags = EcsQueryMatchPrefab | EcsQueryMatchDisabled,
            .events = { EcsOnSet },
            .callback = box_polygon2d_asset_changed
        });
    }
}
