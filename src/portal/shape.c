/**
 * @file portal/shape.c
 * @brief Gives a sector without an outline the outline of its floor, and a sector without a height
 * the height of its walls.
 *
 * The floor of a sector is the quads among its children that face up at their lowest level, so a
 * sill above the floor is not part of it. The outline is their union in the sector's own frame.
 *
 * Holes of the floor, such as a hatch, are filled. Floor quads not along x and z, and a floor in
 * parts that do not join or that touch only at a corner, give no outline. A sector without one is
 * looked at again every frame, as a script may add the children of a sector after the sector.
 */

#include "portal.h"

/** Least y of the unit normal of a quad that faces up */
#define BOX_PORTAL_SHAPE_FACING (0.99f)

/** Greatest y of the unit normal of a quad that stands upright */
#define BOX_PORTAL_SHAPE_UPRIGHT (0.01f)

/** Distance above the lowest floor quad at which a quad is no longer floor */
#define BOX_PORTAL_SHAPE_LEVEL (0.01f)

/** Distance under which two coordinates of the outline are the same */
#define BOX_PORTAL_SHAPE_EPSILON (1e-3f)

/** The rectangle a floor quad covers in x and z */
typedef struct box_portal_rect_t {
    float level;      /**< Height of the quad */
    float min[2];     /**< Least x and z */
    float max[2];     /**< Greatest x and z */
    bool straight;    /**< Its edges are along x and z */
} box_portal_rect_t;

/** The grid of cells between the distinct coordinates of the floor quads */
typedef struct box_portal_grid_t {
    float *xs;        /**< Distinct x, sorted */
    float *zs;        /**< Distinct z, sorted */
    int32_t nx;       /**< Count of xs */
    int32_t nz;       /**< Count of zs */
    uint8_t *cells;   /**< (nx + 1) * (nz + 1) cells with a border of one cell around the
                       *   (nx - 1) * (nz - 1) cells of the floor */
} box_portal_grid_t;

/** What a cell of the grid is */
typedef enum box_portal_cell_t {
    BoxPortalCellEmpty = 0,   /**< Not covered, not yet known to be outside */
    BoxPortalCellInside,      /**< Covered by the floor or in one of its holes */
    BoxPortalCellOutside      /**< Reached from the border */
} box_portal_cell_t;

/** Sectors whose floor gave no outline, warned about once */
typedef struct box_portal_shapes_t {
    ecs_map_t warned;         /**< Sectors warned about */
} box_portal_shapes_t;

/** Compute the local matrix of an entity from its Position, Rotation and Scale.
 *
 * @param world The world
 * @param e The entity
 * @param out Receives the matrix
 */
static void box_portal_shape_local(
    const ecs_world_t *world,
    ecs_entity_t e,
    mat4 out)
{
    const Position *p = ecs_get(world, e, Position);
    const Position zero = { 0, 0, 0 };
    WorldTransform t;

    box_transform_local(
        p ? p : &zero,
        ecs_get(world, e, Rotation),
        ecs_get(world, e, Scale),
        &t);
    box_transform_mat4(&t, NULL, out);
}

/** Add the rectangle of a child quad that faces up.
 *
 * @param m The transform of the quad into the frame of the sector
 * @param quad The quad
 * @param rects Receives the rectangle
 */
static void box_portal_shape_rect(
    mat4 m,
    const Quad *quad,
    ecs_vec_t *rects)
{
    static const float signs[4][2] = { {-1, -1}, {1, -1}, {1, 1}, {-1, 1} };
    vec3 corners[4];
    box_portal_rect_t *r = ecs_vec_append_t(NULL, rects, box_portal_rect_t);
    int32_t k;

    r->level = 0;
    r->min[0] = r->min[1] = FLT_MAX;
    r->max[0] = r->max[1] = -FLT_MAX;

    for (k = 0; k < 4; k ++) {
        vec3 local = { signs[k][0] * quad->x * 0.5f, signs[k][1] * quad->y * 0.5f, 0 };

        glm_mat4_mulv3(m, local, 1.0f, corners[k]);
        r->level += corners[k][1] * 0.25f;
        r->min[0] = glm_min(r->min[0], corners[k][0]);
        r->min[1] = glm_min(r->min[1], corners[k][2]);
        r->max[0] = glm_max(r->max[0], corners[k][0]);
        r->max[1] = glm_max(r->max[1], corners[k][2]);
    }

    r->straight = true;

    for (k = 0; k < 4; k ++) {
        bool on_x = fabsf(corners[k][0] - r->min[0]) < BOX_PORTAL_SHAPE_EPSILON ||
            fabsf(corners[k][0] - r->max[0]) < BOX_PORTAL_SHAPE_EPSILON;
        bool on_z = fabsf(corners[k][2] - r->min[1]) < BOX_PORTAL_SHAPE_EPSILON ||
            fabsf(corners[k][2] - r->max[1]) < BOX_PORTAL_SHAPE_EPSILON;

        r->straight = r->straight && on_x && on_z;
    }
}

/** Find the floor quads of a sector: the children with a Quad that face up, at the lowest level
 * of those.
 *
 * @param world The world
 * @param sector The sector
 * @param rects Receives the rectangles of the floor quads
 */
static void box_portal_shape_floor(
    const ecs_world_t *world,
    ecs_entity_t sector,
    ecs_vec_t *rects)
{
    float lowest = FLT_MAX;
    int32_t i, kept = 0;

    ecs_iter_t it = ecs_children(world, sector);
    while (ecs_children_next(&it)) {
        for (i = 0; i < it.count; i ++) {
            const Quad *quad = ecs_get(world, it.entities[i], Quad);
            vec3 normal, up = { 0, 0, 1 };
            mat4 m;

            if (!quad || quad->x <= 0 || quad->y <= 0) {
                continue;
            }

            box_portal_shape_local(world, it.entities[i], m);
            glm_mat4_mulv3(m, up, 0.0f, normal);

            if (glm_vec3_norm(normal) < 1e-6f) {
                continue;
            }

            glm_vec3_normalize(normal);

            if (normal[1] < BOX_PORTAL_SHAPE_FACING) {
                continue;
            }

            box_portal_shape_rect(m, quad, rects);
        }
    }

    box_portal_rect_t *r = ecs_vec_first_t(rects, box_portal_rect_t);
    int32_t count = ecs_vec_count(rects);

    for (i = 0; i < count; i ++) {
        lowest = glm_min(lowest, r[i].level);
    }

    for (i = 0; i < count; i ++) {
        if (r[i].level <= lowest + BOX_PORTAL_SHAPE_LEVEL) {
            r[kept ++] = r[i];
        }
    }

    ecs_vec_set_count_t(NULL, rects, box_portal_rect_t, kept);
}

/** Find the highest top of the upright quads among the descendants of an entity, other sectors
 * and their descendants left out.
 *
 * @param world The world
 * @param parent The entity
 * @param m The transform of the entity into the frame of the sector
 * @param top The highest top so far, raised by the walls found
 */
static void box_portal_shape_walls(
    const ecs_world_t *world,
    ecs_entity_t parent,
    mat4 m,
    float *top)
{
    static const float signs[4][2] = { {-1, -1}, {1, -1}, {1, 1}, {-1, 1} };
    int32_t i, k;

    ecs_iter_t it = ecs_children(world, parent);
    while (ecs_children_next(&it)) {
        for (i = 0; i < it.count; i ++) {
            ecs_entity_t e = it.entities[i];
            mat4 local, child;

            if (ecs_has_id(world, e, Sector)) {
                continue;
            }

            box_portal_shape_local(world, e, local);
            glm_mat4_mul(m, local, child);

            const Quad *quad = ecs_get(world, e, Quad);

            if (quad && quad->x > 0 && quad->y > 0) {
                vec3 normal, up = { 0, 0, 1 };

                glm_mat4_mulv3(child, up, 0.0f, normal);

                if (glm_vec3_norm(normal) > 1e-6f) {
                    glm_vec3_normalize(normal);

                    if (fabsf(normal[1]) < BOX_PORTAL_SHAPE_UPRIGHT) {
                        for (k = 0; k < 4; k ++) {
                            vec3 corner = {
                                signs[k][0] * quad->x * 0.5f, signs[k][1] * quad->y * 0.5f, 0
                            };
                            vec3 at;

                            glm_mat4_mulv3(child, corner, 1.0f, at);
                            *top = glm_max(*top, at[1]);
                        }
                    }
                }
            }

            box_portal_shape_walls(world, e, child, top);
        }
    }
}

/** Compare two floats for qsort.
 *
 * @param a The first
 * @param b The second
 * @return Their order
 */
static int box_portal_shape_compare(
    const void *a,
    const void *b)
{
    float x = *(const float*)a;
    float y = *(const float*)b;

    return (x > y) - (x < y);
}

/** Sort values and keep one of the values that are within BOX_PORTAL_SHAPE_EPSILON.
 *
 * @param values The values, sorted and merged in place
 * @param count Their count
 * @return The count of the values kept
 */
static int32_t box_portal_shape_axis(
    float *values,
    int32_t count)
{
    int32_t i, kept = 0;

    qsort(values, (size_t)count, sizeof(float), box_portal_shape_compare);

    for (i = 0; i < count; i ++) {
        if (!kept || values[i] - values[kept - 1] >= BOX_PORTAL_SHAPE_EPSILON) {
            values[kept ++] = values[i];
        }
    }

    return kept;
}

/** Get a cell of the grid, the floor's cells from 0, the border at -1 and at the count.
 *
 * @param g The grid
 * @param i Column along x
 * @param j Row along z
 * @return The cell
 */
static uint8_t* box_portal_shape_cell(
    const box_portal_grid_t *g,
    int32_t i,
    int32_t j)
{
    return &g->cells[(i + 1) * (g->nz + 1) + (j + 1)];
}

/** Test whether a cell, the border included, is inside the floor.
 *
 * @param g The grid
 * @param i Column along x
 * @param j Row along z
 * @return Whether it is inside
 */
static bool box_portal_shape_inside(
    const box_portal_grid_t *g,
    int32_t i,
    int32_t j)
{
    return *box_portal_shape_cell(g, i, j) == BoxPortalCellInside;
}

/** Set the cells of the grid that the floor quads cover.
 *
 * @param g The grid
 * @param rects The floor quads
 * @param count Their count
 */
static void box_portal_shape_cover(
    box_portal_grid_t *g,
    const box_portal_rect_t *rects,
    int32_t count)
{
    int32_t i, j, k;

    for (i = 0; i + 1 < g->nx; i ++) {
        float x = (g->xs[i] + g->xs[i + 1]) * 0.5f;

        for (j = 0; j + 1 < g->nz; j ++) {
            float z = (g->zs[j] + g->zs[j + 1]) * 0.5f;

            for (k = 0; k < count; k ++) {
                const box_portal_rect_t *r = &rects[k];

                if (x > r->min[0] && x < r->max[0] && z > r->min[1] && z < r->max[1]) {
                    *box_portal_shape_cell(g, i, j) = BoxPortalCellInside;
                }
            }
        }
    }
}

/** Mark the cells reached from the border outside, through cells that share an edge, and fill
 * the cells that remain empty, the holes of the floor.
 *
 * @param g The grid
 */
static void box_portal_shape_fill(
    box_portal_grid_t *g)
{
    static const int32_t steps[4][2] = { {1, 0}, {-1, 0}, {0, 1}, {0, -1} };
    int32_t total = (g->nx + 1) * (g->nz + 1);
    int32_t *stack = ecs_os_malloc_n(int32_t, total);
    int32_t top = 0, i, k;

    g->cells[0] = BoxPortalCellOutside;
    stack[top ++] = 0;

    while (top) {
        int32_t at = stack[-- top];
        int32_t ci = at / (g->nz + 1) - 1;
        int32_t cj = at % (g->nz + 1) - 1;

        for (k = 0; k < 4; k ++) {
            int32_t ni = ci + steps[k][0];
            int32_t nj = cj + steps[k][1];

            if (ni < -1 || ni >= g->nx || nj < -1 || nj >= g->nz) {
                continue;
            }

            uint8_t *cell = box_portal_shape_cell(g, ni, nj);

            if (*cell == BoxPortalCellEmpty) {
                *cell = BoxPortalCellOutside;
                stack[top ++] = (ni + 1) * (g->nz + 1) + (nj + 1);
            }
        }
    }

    for (i = 0; i < total; i ++) {
        if (g->cells[i] == BoxPortalCellEmpty) {
            g->cells[i] = BoxPortalCellInside;
        }
    }

    ecs_os_free(stack);
}

/** Test whether two inside cells meet only at a corner, so the outline would pass through that
 * corner twice.
 *
 * @param g The grid
 * @return Whether some corner is pinched
 */
static bool box_portal_shape_pinched(
    const box_portal_grid_t *g)
{
    int32_t i, j;
    bool result = false;

    for (i = 0; i < g->nx && !result; i ++) {
        for (j = 0; j < g->nz && !result; j ++) {
            bool a = box_portal_shape_inside(g, i - 1, j - 1);
            bool b = box_portal_shape_inside(g, i, j - 1);
            bool c = box_portal_shape_inside(g, i - 1, j);
            bool d = box_portal_shape_inside(g, i, j);

            result = a == d && b == c && a != b;
        }
    }

    return result;
}

/** Link the corners of the outline: each edge of an inside cell next to a cell that is not
 * inside goes from a corner to the next, with the inside on its left.
 *
 * @param g The grid
 * @param next Receives for each corner (i * nz + j) the next corner, -1 for none
 * @return The count of edges
 */
static int32_t box_portal_shape_edges(
    const box_portal_grid_t *g,
    int32_t *next)
{
    int32_t i, j, count = 0;

    for (i = 0; i < g->nx * g->nz; i ++) {
        next[i] = -1;
    }

    for (i = 0; i + 1 < g->nx; i ++) {
        for (j = 0; j + 1 < g->nz; j ++) {
            int32_t c00 = i * g->nz + j;
            int32_t c10 = (i + 1) * g->nz + j;
            int32_t c11 = (i + 1) * g->nz + j + 1;
            int32_t c01 = i * g->nz + j + 1;

            if (!box_portal_shape_inside(g, i, j)) {
                continue;
            }

            if (!box_portal_shape_inside(g, i, j - 1)) {
                next[c00] = c10;
                count ++;
            }

            if (!box_portal_shape_inside(g, i + 1, j)) {
                next[c10] = c11;
                count ++;
            }

            if (!box_portal_shape_inside(g, i, j + 1)) {
                next[c11] = c01;
                count ++;
            }

            if (!box_portal_shape_inside(g, i - 1, j)) {
                next[c01] = c00;
                count ++;
            }
        }
    }

    return count;
}

/** Walk the outline from its corners and keep the corners where it turns.
 *
 * @param g The grid
 * @param next The next corner of each corner
 * @param edges The count of edges
 * @param out Receives the corners where the outline turns
 * @return Whether every edge is on the one outline walked
 */
static bool box_portal_shape_walk(
    const box_portal_grid_t *g,
    const int32_t *next,
    int32_t edges,
    ecs_vec_t *out)
{
    int32_t *loop = ecs_os_malloc_n(int32_t, edges + 1);
    int32_t start = -1, at, walked = 0, i;
    bool result;

    for (i = 0; i < g->nx * g->nz && start < 0; i ++) {
        if (next[i] >= 0) {
            start = i;
        }
    }

    at = start;

    while (at >= 0 && walked < edges) {
        loop[walked ++] = at;
        at = next[at];

        if (at == start) {
            break;
        }
    }

    result = start >= 0 && at == start && walked == edges;

    for (i = 0; i < walked && result; i ++) {
        int32_t prev = loop[(i + walked - 1) % walked];
        int32_t corner = loop[i];
        int32_t to = loop[(i + 1) % walked];
        bool same_x = prev / g->nz == corner / g->nz && corner / g->nz == to / g->nz;
        bool same_z = prev % g->nz == corner % g->nz && corner % g->nz == to % g->nz;

        if (!same_x && !same_z) {
            float *p = *ecs_vec_append_t(NULL, out, vec2);
            p[0] = g->xs[corner / g->nz];
            p[1] = g->zs[corner % g->nz];
        }
    }

    ecs_os_free(loop);

    return result;
}

/** Compute the outline of the union of the floor quads, its holes filled.
 *
 * @param rects The floor quads
 * @param count Their count
 * @param out Receives the outline
 * @return Whether the floor is in one part that gives one outline
 */
static bool box_portal_shape_outline(
    const box_portal_rect_t *rects,
    int32_t count,
    ecs_vec_t *out)
{
    box_portal_grid_t g;
    int32_t i, edges;
    bool result;

    g.xs = ecs_os_malloc_n(float, count * 2);
    g.zs = ecs_os_malloc_n(float, count * 2);

    for (i = 0; i < count; i ++) {
        g.xs[i * 2] = rects[i].min[0];
        g.xs[i * 2 + 1] = rects[i].max[0];
        g.zs[i * 2] = rects[i].min[1];
        g.zs[i * 2 + 1] = rects[i].max[1];
    }

    g.nx = box_portal_shape_axis(g.xs, count * 2);
    g.nz = box_portal_shape_axis(g.zs, count * 2);
    g.cells = ecs_os_calloc_n(uint8_t, (g.nx + 1) * (g.nz + 1));

    box_portal_shape_cover(&g, rects, count);
    box_portal_shape_fill(&g);

    int32_t *next = ecs_os_malloc_n(int32_t, g.nx * g.nz);
    edges = box_portal_shape_edges(&g, next);
    result = !box_portal_shape_pinched(&g) && box_portal_shape_walk(&g, next, edges, out);

    if (!result) {
        ecs_vec_clear(out);
    }

    ecs_os_free(next);
    ecs_os_free(g.cells);
    ecs_os_free(g.xs);
    ecs_os_free(g.zs);

    return result;
}

/** Warn once that the floor of a sector gives no outline.
 *
 * @param world The world
 * @param shapes The sectors warned about
 * @param sector The sector
 * @param why What is wrong with the floor
 */
static void box_portal_shape_warn(
    const ecs_world_t *world,
    box_portal_shapes_t *shapes,
    ecs_entity_t sector,
    const char *why)
{
    if (!ecs_map_get(&shapes->warned, sector)) {
        char *path = ecs_get_path(world, sector);

        ecs_map_insert(&shapes->warned, sector, 1);
        ecs_warn("sector '%s' has no shape and its floor %s, so it has none", path, why);
        ecs_os_free(path);
    }
}

/** Give a sector without a height the height of its walls.
 *
 * @param world The world
 * @param e The sector
 * @param volume Its AreaVolume
 * @return Whether it got a height
 */
static bool box_portal_shape_height(
    const ecs_world_t *world,
    ecs_entity_t e,
    AreaVolume *volume)
{
    float top = 0;
    mat4 m = GLM_MAT4_IDENTITY_INIT;

    box_portal_shape_walls(world, e, m, &top);

    if (top > 0) {
        volume->height = top;
    }

    return top > 0;
}

/** Give each sector without an outline the outline of its floor, and each sector without a height
 * the height of its walls.
 *
 * @param it The system iterator
 */
static void BoxPortalSectorShapes(
    ecs_iter_t *it)
{
    box_portal_shapes_t *shapes = it->ctx;
    AreaVolume *volumes = ecs_field(it, AreaVolume, 0);
    ecs_vec_t rects;
    int32_t i, k;

    ecs_vec_init_t(NULL, &rects, box_portal_rect_t, 0);

    for (i = 0; i < it->count; i ++) {
        AreaVolume *volume = &volumes[i];
        ecs_entity_t e = it->entities[i];
        bool straight = true;

        if (volume->height <= 0 && box_portal_shape_height(it->world, e, volume)) {
            ecs_modified(it->world, e, AreaVolume);
        }

        if (ecs_vec_count(&volume->shape)) {
            continue;
        }

        ecs_vec_clear(&rects);
        box_portal_shape_floor(it->world, e, &rects);

        const box_portal_rect_t *r = ecs_vec_first_t(&rects, box_portal_rect_t);
        int32_t count = ecs_vec_count(&rects);

        if (!count) {
            continue;
        }

        for (k = 0; k < count; k ++) {
            straight = straight && r[k].straight;
        }

        if (!straight) {
            box_portal_shape_warn(it->world, shapes, e, "has quads not along x and z");
        } else if (!box_portal_shape_outline(r, count, &volume->shape)) {
            box_portal_shape_warn(it->world, shapes, e, "is in parts that do not join");
        } else {
            ecs_modified(it->world, e, AreaVolume);
        }
    }

    ecs_vec_fini_t(NULL, &rects, box_portal_rect_t);
}

/** Free the sectors warned about.
 *
 * @param ctx The box_portal_shapes_t
 */
static void box_portal_shapes_free(
    void *ctx)
{
    box_portal_shapes_t *shapes = ctx;
    ecs_map_fini(&shapes->warned);
    ecs_os_free(shapes);
}

void box_portal_shapes_import(
    ecs_world_t *world)
{
    box_portal_shapes_t *shapes = ecs_os_calloc_t(box_portal_shapes_t);

    ecs_map_init(&shapes->warned, NULL);

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "SectorShapes" }),
        .phase = EcsPostLoad,
        .query.terms = {
            { .id = ecs_id(AreaVolume), .inout = EcsInOut },
            { .id = Sector }
        },
        .callback = BoxPortalSectorShapes,
        .ctx = shapes,
        .ctx_free = box_portal_shapes_free
    });
}
