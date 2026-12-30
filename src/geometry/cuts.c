/**
 * @file geometry/cuts.c
 * @brief Build and update cutout records and masks for intersecting shapes.
 */

#include "shape2d.h"
#include "paths.h"
#include <math.h>

ECS_COMPONENT_DECLARE(BoxCutTable);

/** Test a world point against one packed cutout.
 *
 * @param data Packed cutout table
 * @param v First vector of this shape
 * @param world Point in world space
 * @return True inside the cutout
 */
static bool box_cut_inside(
    const vec4 *data,
    const vec4 *v,
    const vec3 world)
{
    bool result = false;
    const float *lo = v[3], *hi = v[4], *s = v[5], *center = v[6], *extra = v[7];
    int kind = (int)lo[3], axis = (int)hi[3] - 1;
    vec3 p, a;
    for (int i = 0; i < 3; i++) {
        if (world[i] < lo[i] || world[i] > hi[i]) {
            goto done;
        }

        p[i] = v[i][3] - center[i];
        for (int j = 0; j < 3; j++) {
            p[i] += v[i][j] * world[j];
        }

        if (i == axis) {
            if (extra[0] > 0 && fabsf(p[i]) > extra[0] * 0.5f) {
                goto done;
            }

            p[i] = 0;
        }

        if (fabsf(p[i]) > s[i]) {
            goto done;
        }

        a[i] = p[i] / fmaxf(s[i], 1e-6f);
    }

    if (kind == 1 || kind == 2) {
        float h = (p[1] - s[1] + s[3]) / fmaxf(1e-6f, s[3]), x = fabsf(a[0]);
        result = h <= 0 || (kind == 1 ? h * h + x * x <= 1 : 3 * h * h + (1 + x) * (1 + x) <= 4);
        goto done;
    }

    if (kind == 3) {
        result = a[0] * a[0] + a[2] * a[2] <= 1;
        goto done;
    }

    if (kind == 4) {
        result = glm_vec3_norm2(a) <= 1;
        goto done;
    }

    if (kind == 5) {
        result = hypotf(a[0], a[2]) <= (1 - a[1]) * 0.5f;
        goto done;
    }

    if (kind == 6) {
        result = (1 + a[1]) * s[3] <= 2 * ceilf((1 - a[2]) * 0.5f * s[3]);
        goto done;
    }

    if (kind == 9) {
        int u = (axis + 1) % 3, b = (axis + 2) % 3;
        float x = glm_clamp(31.5f + p[u] * 32 / fmaxf(1e-6f, s[u] - extra[1]), 0, 63);
        float y = glm_clamp(31.5f + p[b] * 32 / fmaxf(1e-6f, s[b] - extra[1]), 0, 63);
        int ix = glm_min((int)x, 62), iy = glm_min((int)y, 62);
        const float *d = (const float *)(data + (int)extra[2]) + iy * 64 + ix;
        float inside =
            glm_lerp(glm_lerp(d[0], d[1], x - ix), glm_lerp(d[64], d[65], x - ix), y - iy);
        result = inside <= extra[1];
        goto done;
    }

    if (kind == 10) {
        float radial = fmaxf(0, hypotf(p[0], p[2]) - s[3]);
        result = radial * radial + p[1] * p[1] <= s[1] * s[1];
        goto done;
    }

    if (kind == 7 || kind == 8) {
        float x = p[0] + center[0], z = p[2] + center[2];
        float d = FLT_MAX;
        bool inside = false;
        if (kind == 8) {
            d = (1 - hypotf(a[0], a[2])) * fminf(s[0], s[2]);
            inside = d >= 0;
        } else {
            for (int i = 0; i < (int)extra[3]; i++) {
                const float *e = v[8 + i];
                float dx = e[2] - e[0], dz = e[3] - e[1], bx = x - e[0], bz = z - e[1];
                if ((e[1] > z) != (e[3] > z) && bx < dx * bz / dz) {
                    inside = !inside;
                }

                if (extra[2] != 1 || fabsf(dx) >= fabsf(dz)) {
                    float f =
                        glm_clamp((bx * dx + bz * dz) / fmaxf(1e-6f, dx * dx + dz * dz), 0, 1);
                    d = fminf(d, hypotf(bx - dx * f, bz - dz * f));
                }
            }
        }

        result = (inside || (kind == 7 && d <= extra[1])) &&
            p[1] + center[1] <= s[3] + center[3] * d + extra[1];
        goto done;
    }

    result = true;
done:
    return result;
}

bool box_cut_contains(
    const ecs_world_t *w,
    uint32_t offset,
    const vec3 world)
{
    return box_cut_contains_except(w, offset, world, 0);
}

bool box_cut_contains_except(
    const ecs_world_t *w,
    uint32_t offset,
    const vec3 world,
    ecs_entity_t ignore)
{
    bool result = false;
    const BoxCutTable *table = offset ? ecs_singleton_get(w, BoxCutTable) : NULL;
    if (!table || offset >= (uint32_t)ecs_vec_count(&table->data)) {
        goto done;
    }

    const vec4 *data = ecs_vec_first(&table->data);
    if (data[offset][3]) {
        result = true;
        goto done;
    }

    const vec4 *v = data + (int)data[offset + 7][3];
    for (int i = 0; i < (int)data[offset][0]; i++) {
        if (box_cut_inside(data, data + (int)v[0][3], world)) {
            if (ignore) {
                ecs_entity_t source = *ecs_vec_get_t(&table->sources, ecs_entity_t, (int)v[1][3]);
                while (source && source != ignore && ecs_is_alive(w, source)) {
                    source = ecs_get_parent(w, source);
                }

                if (source == ignore) {
                    v += 2;
                    continue;
                }
            }

            result = true;
            goto done;
        }

        v += 2;
    }

    result = false;
done:
    return result;
}

/** Distance mask of a mesh projected onto a cutting plane */
typedef struct box_cut_mask_t {
    uint64_t key;               /**< Hash of the geometry, dimensions and projection axis */
    int layer, refs;            /**< Texture layer and number of live references */
    float distance[64 * 64];    /**< Signed distance samples on the projection grid */
} box_cut_mask_t;

/** Rasterize or reuse the projected distance mask of a mesh.
 *
 * @param table Shared cutout table
 * @param shape Resolved mesh of the shape
 * @param m Mesh data
 * @param axis Projection axis
 * @param size Dimensions of the shape
 * @return Index of the retained mask
 */
static int box_cut_project(
    BoxCutTable *table,
    const ShapeMesh *shape,
    const box_mesh_t *m,
    int axis,
    vec3 size)
{
    int result;
    uint64_t key = box_hash_bytes(BOX_HASH_SEED, &axis, sizeof(axis));
    key = box_hash_bytes(key, size, sizeof(vec3));
    key = box_hash_bytes(key, m->vertices, m->vertex_count * sizeof(box_vertex_t));
    key = box_hash_bytes(key, m->indices, m->index_count * sizeof(uint32_t));
    for (int i = 0; i < ecs_vec_count(&table->masks); i++) {
        box_cut_mask_t *mask = ecs_vec_get_t(&table->masks, box_cut_mask_t, i);
        if (mask->key == key) {
            mask->refs++;
            result = i;
            goto done;
        }
    }

    bool inside[64 * 64] = { 0 };
    int n = m->index_count ? m->index_count : m->vertex_count;
    int u = (axis + 1) % 3, v = (axis + 2) % 3;
    for (int i = 0; i + 2 < n; i += 3) {
        vec2 p[3], lo = { 64, 64 }, hi = { 0, 0 };
        for (int j = 0; j < 3; j++) {
            const float *pos = m->vertices[m->index_count ? m->indices[i + j] : i + j].position;
            for (int k = 0; k < 2; k++) {
                int a = k ? v : u;
                p[j][k] = 64 * (pos[a] - m->min[a]) / fmaxf(1e-7f, m->max[a] - m->min[a]);
                if (shape->scale[a] < 0) {
                    p[j][k] = 64 - p[j][k];
                }

                lo[k] = fminf(lo[k], p[j][k]);
                hi[k] = fmaxf(hi[k], p[j][k]);
            }
        }

        vec2 ab, ac;
        glm_vec2_sub(p[1], p[0], ab);
        glm_vec2_sub(p[2], p[0], ac);
        float det = glm_vec2_cross(ab, ac);
        if (fabsf(det) < 1e-7f) {
            continue;
        }

        for (int y = (int)fmaxf(0, lo[1]); y < fminf(64, hi[1]); y++) {
            for (int x = (int)fmaxf(0, lo[0]); x < fminf(64, hi[0]); x++) {
                vec2 d = { x + 0.5f - p[0][0], y + 0.5f - p[0][1] };
                float s = glm_vec2_cross(d, ac) / det, t = glm_vec2_cross(ab, d) / det;
                if (s >= 0 && t >= 0 && s + t <= 1) {
                    inside[y * 64 + x] = true;
                }
            }
        }
    }

    box_cut_mask_t *mask = NULL;
    for (int i = 0; i < ecs_vec_count(&table->masks); i++) {
        box_cut_mask_t *previous = ecs_vec_get_t(&table->masks, box_cut_mask_t, i);
        if (!previous->layer && !previous->refs) {
            mask = previous;
            break;
        }
    }

    if (!mask) {
        mask = ecs_vec_append_t(NULL, &table->masks, box_cut_mask_t);
    }

    mask->refs = 1;
    mask->key = key;
    mask->layer = 0;
    float dx = size[u] / 32, dy = size[v] / 32;
    float *d = mask->distance;
    for (int i = 0; i < 4096; i++) {
        int x = i % 64, y = i / 64;
        bool edge_x = (x ? inside[i - 1] : false) != inside[i] ||
                      (x < 63 ? inside[i + 1] : false) != inside[i];
        bool edge_y = (y ? inside[i - 64] : false) != inside[i] ||
                      (y < 63 ? inside[i + 64] : false) != inside[i];
        d[i] = fminf(edge_x ? dx * 0.5f : 1e6f, edge_y ? dy * 0.5f : 1e6f);
    }

    float diagonal = hypotf(dx, dy);
    for (int step = 1; step >= -1; step -= 2) {
        for (int j = 0; j < 4096; j++) {
            int i = step == 1 ? j : 4095 - j;
            int x = j % 64;
            if (x) {
                d[i] = fminf(d[i], d[i - step] + dx);
            }

            if (j >= 64) {
                d[i] = fminf(d[i], d[i - step * 64] + dy);
                if (x) {
                    d[i] = fminf(d[i], d[i - step * 65] + diagonal);
                }

                if (x < 63) {
                    d[i] = fminf(d[i], d[i - step * 63] + diagonal);
                }
            }
        }
    }

    for (int i = 0; i < 4096; i++) {
        if (inside[i]) {
            d[i] = -d[i];
        }
    }

    result = ecs_vec_count(&table->masks) - 1;
done:
    return result;
}

/** Find the nearest transform on the cutout or its ancestors.
 *
 * @param w The world
 * @param e Entity to inspect
 * @return World transform or the identity
 */
static WorldTransform box_cut_transform(
    const ecs_world_t *w,
    ecs_entity_t e)
{
    WorldTransform result;
    for (; e; e = ecs_get_parent(w, e)) {
        WorldTransform buf;
        const WorldTransform *tr = box_transform_world(w, e, &buf);
        if (tr) {
            result = *tr;
            goto done;
        }
    }

    result = (WorldTransform){ .basis = GLM_MAT3_IDENTITY_INIT };
done:
    return result;
}

/** Pack the transform used to map a test point into cutout space.
 *
 * @param t World transform
 * @param v Receives the packed matrix
 */
static void box_cut_matrix(
    const WorldTransform *t,
    vec4 *v)
{
    WorldTransform inv;
    box_transform_inverse(t, &inv);
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) {
            v[i][j] = inv.basis[j][i];
        }

        v[i][3] = inv.position[i];
    }
}

/** Compute the world bounds of a transformed cutout.
 *
 * @param t World transform
 * @param center Center of the bounds
 * @param size Dimensions of the shape
 * @param lo Lower bounds
 * @param hi Upper bounds
 */
static void box_cut_bounds(
    const WorldTransform *t,
    vec3 center,
    vec3 size,
    float *lo,
    float *hi)
{
    for (int i = 0; i < 3; i++) {
        float p = t->position[i], r = 0;
        for (int j = 0; j < 3; j++) {
            p += t->basis[j][i] * center[j];
            r += fabsf(t->basis[j][i]) * size[j];
        }

        lo[i] = p - r;
        hi[i] = p + r;
    }
}

/** Look up the cutting mesh and measure its local bounds.
 *
 * @param w The world
 * @param e Entity to inspect
 * @param center Center of the bounds
 * @param size Dimensions of the shape
 * @return Mesh or NULL if unavailable
 */
static const box_mesh_t *box_cut_mesh(
    const ecs_world_t *w,
    ecs_entity_t e,
    vec3 center,
    vec3 size)
{
    const ShapeMesh *s = ecs_get(w, e, ShapeMesh);
    const box_mesh_t *m = s && s->mesh ? box_mesh_cache_get(box_mesh_cache_of(w), s->mesh) : NULL;
    if (m) {
        for (int i = 0; i < 3; i++) {
            center[i] = (m->max[i] + m->min[i]) * s->scale[i] * 0.5f;
            size[i] = (m->max[i] - m->min[i]) * fabsf(s->scale[i]) * 0.5f;
        }
    }

    return m;
}

/** Extend the buffer of packed cutout vectors.
 *
 * @param data Packed cutout vectors
 * @param n Number of vectors to append
 * @return First vector of the new range
 */
static vec4 *box_cut_append(
    ecs_vec_t *data,
    int n)
{
    int at = ecs_vec_count(data);
    ecs_vec_set_count_t(NULL, data, vec4, at + n);
    vec4 *v = (vec4 *)ecs_vec_first(data) + at;
    memset(v, 0, n * sizeof(vec4));

    return v;
}

/** Encode one cutting shape and its bounds.
 *
 * @param w The world
 * @param shape Entity supplying the cutting shape
 * @param cut Cutting parameters
 * @param data Packed cutout vectors
 * @return Number of vectors written
 */
static int box_cut_record(
    ecs_world_t *w,
    ecs_entity_t shape,
    const Cutout *cut,
    ecs_vec_t *data)
{
    int result = 0;
    vec3 center, size;
    const box_mesh_t *mesh = box_cut_mesh(w, shape, center, size);
    if (!mesh) {
        goto done;
    }

    WorldTransform tr = box_cut_transform(w, shape);
    const ArchFrame *frame = ecs_get(w, shape, ArchFrame);
    const ArchPanel *panel = ecs_get(w, shape, ArchPanel);
    const Arch *arch = ecs_get(w, shape, Arch);
    const Stairs *steps = ecs_get(w, shape, Stairs);
    const Foliage *foliage = ecs_get(w, shape, Foliage);
    const Shell *shell = ecs_get(w, shape, Shell);
    const Roof *roof = ecs_get(w, shape, Roof);
    if (shell && shell->roof && ecs_is_alive(w, shell->roof)) {
        roof = ecs_get(w, shell->roof, Roof);
    }

    const ecs_vec_t *fp = shell ? &shell->footprint : roof ? &roof->footprint : NULL;
    int n = fp ? ecs_vec_count(fp) : 0;
    const Rock *rock = ecs_get(w, shape, Rock);
    if (rock) {
        n = rock->sides > 2 ? glm_min(128, rock->sides) : 7;
    }

    vec4 *v = box_cut_append(data, 8 + n);
    box_cut_matrix(&tr, v);
    int kind = 0;
    if (frame || panel || arch) {
        int style = frame ? frame->style : panel ? panel->style : arch->style;
        float border = frame ? frame->thickness : 0;
        bool inner = cut->fill == CutInner;
        if (frame || panel) {
            size[0] = (frame ? frame->x : panel->x) * 0.5f;
            size[1] = (frame ? frame->y : panel->y) * 0.5f;
            center[0] = center[1] = 0;
        }

        float rise = frame && frame->rise > 0
                         ? frame->rise
                         : panel && panel->rise > 0 ? panel->rise
                         : (size[0] - border) * (style == ArchPointed ? 1.73205f : 1);
        if (inner && frame) {
            size[0] -= border;
            size[1] -= border * 0.5f;
            center[1] -= border * 0.5f;
        } else if (inner && arch) {
            size[0] *= arch->opening;
            float bottom = (arch->sill - 0.5f) * arch->y;
            float top = fminf(arch->y * 0.5f,
                (arch->spring - 0.5f) * arch->y +
                    (style == ArchFlat ? 0 : size[0] * (style == ArchPointed ? 1.73205f : 1)));
            size[1] = (top - bottom) * 0.5f;
            center[1] = (top + bottom) * 0.5f;
            rise = top - (arch->spring - 0.5f) * arch->y;
        }

        if (style != ArchFlat && (!arch || inner)) {
            kind = style == ArchPointed ? 2 : 1;
            v[5][3] = fminf(size[1] * 2, rise + (inner ? 0 : border));
        }
    } else if (ecs_has(w, shape, Cylinder)) {
        kind = 3;
    } else if (ecs_has(w, shape, Torus)) {
        kind = 10;
        v[5][3] = fmaxf(0, size[0] - size[1]);
    } else if (ecs_has(w, shape, IcoSphere) || ecs_has(w, shape, Sphere) || foliage) {
        kind = 4;
        if (foliage) {
            glm_vec3_copy((vec3){ 0, foliage->trunk, 0 }, center);
            glm_vec3_fill(size, foliage->radius);
        }
    } else if (ecs_has(w, shape, Cone)) {
        kind = 5;
    } else if (steps) {
        kind = 6;
        v[5][3] = steps->steps ? steps->steps : 6;
    } else if (rock) {
        kind = 7;
        v[5][3] = rock->height;
        v[7][3] = n;
        for (int i = 0; i < n; i++) {
            for (int k = 0; k < 2; k++) {
                int j = (i + k) % n;
                float a = (j + box_primitive_rand(rock->seed, j) * 0.35f) * 2 * GLM_PI / n;
                float r = rock->radius * (0.8f + 0.3f * box_primitive_rand(rock->seed, j + n));
                v[8 + i][k * 2] = r * sinf(a);
                v[8 + i][k * 2 + 1] = r * cosf(a);
            }
        }
    } else if (fp) {
        kind = (shell ? shell->round : roof->round) ? 8 : 7;
        v[5][3] = shell ? shell->height : 0;
        v[6][3] = roof ? tanf(roof->pitch) : 0;
        v[7][2] = roof ? roof->form : 0;
        v[7][3] = n;
        const PlanPoint *p = ecs_vec_first(fp);
        if (kind == 8 && shell && mesh->colors) {
            glm_vec3_zero(center);
            glm_vec3_zero(size);
            for (int i = 0; i < n; i++) {
                size[0] = fmaxf(size[0], fabsf(p[i].x));
                size[2] = fmaxf(size[2], fabsf(p[i].z));
            }
        }

        for (int i = 0; i < n; i++) {
            int j = (i + 1) % n;
            glm_vec4_copy((vec4){ p[i].x, p[i].z, p[j].x, p[j].z }, v[i + 8]);
        }

        float h = v[5][3] + v[6][3] * fmaxf(size[0], size[2]);
        size[1] = h * 0.5f;
        center[1] = size[1];
    } else if (mesh->colors && ecs_has(w, shape, Box)) {
        const Box *box = ecs_get(w, shape, Box);
        glm_vec3_zero(center);
        glm_vec3_copy((vec3){box->x * 0.5f, box->y * 0.5f, box->z * 0.5f}, size);
    }

    if (!kind && !frame && !arch && !panel && !ecs_has(w, shape, Box)) {
        kind = 9;
        int axis = cut->axis == CutX ? 0 : cut->axis == CutY ? 1 : 2;
        v[7][2] = box_cut_project(
            ecs_singleton_get_mut(w, BoxCutTable), ecs_get(w, shape, ShapeMesh), mesh, axis, size);
    }

    v[3][3] = kind;
    v[4][3] = cut->mode == CutProjected || kind == 9 ? (cut->axis == CutX      ? 1
                                                           : cut->axis == CutY ? 2
                                                                               : 3)
                                                     : 0;
    for (int i = 0; i < 3; i++) {
        v[5][i] = size[i] = fmaxf(0, size[i] + cut->grow);
        v[6][i] = center[i];
    }

    v[7][0] = cut->depth;
    v[7][1] = cut->grow;
    if (v[4][3]) {
        size[(int)v[4][3] - 1] = cut->depth > 0 ? cut->depth * 0.5f : 1e12f;
    }

    box_cut_bounds(&tr, center, size, v[3], v[4]);
    result = 8 + n;
done:
    return result;
}

/** Contiguous allocation in the cutout table */
typedef struct box_cut_span_t {
    int at, count;              /**< First vector and number of vectors used */
} box_cut_span_t;

/** One source record applied to a target */
typedef struct box_cut_pair_t {
    ecs_entity_t source;        /**< Cutting entity */
    int record;                 /**< Index in the source records */
} box_cut_pair_t;

/** Cutouts collected for a target mesh */
typedef struct box_cut_output_t {
    ecs_vec_t pairs;            /**< Source records that affect the mesh */
    box_cut_span_t header, bounds; /**< Table spans for the header and bounds */
} box_cut_output_t;

/** Dependencies and output of a cutting entity */
typedef struct box_cut_input_t {
    ecs_entity_t entity, root;  /**< Cutting entity and root of its target hierarchy */
    ecs_vec_t watches, targets, masks; /**< Observed entities, affected meshes and retained masks */
    box_cut_span_t records;     /**< Table span of the packed shapes */
} box_cut_input_t;

/** One node of a hierarchy searched for affected meshes */
typedef struct box_cut_target_t {
    ecs_entity_t entity;        /**< Node entity */
    vec3 lo, hi;                /**< Lower and upper bounds in world space */
    int next;                   /**< Index past the subtree */
    bool mesh;                  /**< Whether the node has a mesh */
} box_cut_target_t;

/** Cached hierarchy of potential cutout targets */
typedef struct box_cut_tree_t {
    ecs_vec_t targets;          /**< Nodes in traversal order */
    int refs;                   /**< Number of inputs sharing this hierarchy */
    uint64_t checked;           /**< Revision of the last scan */
    bool dirty;                 /**< Whether to rebuild the hierarchy */
} box_cut_tree_t;

enum { BoxCutBins = 31 };

/** Incremental state of cutout collection and publication */
typedef struct box_cut_scan_t {
    ecs_map_t roots, members, retired; /**< Target trees, their members and retired entries */
    ecs_map_t inputs, outputs, watched; /**< Sources, target meshes and dependency watches */
    ecs_map_t changed, pending, publish; /**< Changes, inputs to rescan and targets to publish */
    ecs_vec_t free[BoxCutBins], records; /**< Free spans by size class and temporary records */
    uint64_t revision;          /**< Current scan revision */
    bool updating;              /**< Whether an update is in progress */
} box_cut_scan_t;

/** Choose a size class for a cutout allocation.
 *
 * @param count Requested size of the allocation
 * @return Bin index
 */
static int box_cut_bin(
    int count)
{
    int bin = 0;
    while ((1 << bin) < count) {
        bin++;
    }

    return bin;
}

/** Reserve a span of the cutout table, reusing free storage where possible.
 *
 * @param table Shared cutout table
 * @param scan Cutout update state
 * @param span Allocation to resize
 * @param count Number of vectors required
 * @return Start of the span
 */
static int box_cut_reserve(
    BoxCutTable *table,
    box_cut_scan_t *scan,
    box_cut_span_t *span,
    int count)
{
    int prev = box_cut_bin(span->count);
    int bin = box_cut_bin(count);
    if (span->count && (!count || prev != bin)) {
        *ecs_vec_append_t(NULL, &scan->free[prev], int) = span->at;
        span->at = 0;
    }

    if (count && !span->at) {
        ecs_vec_t *slots = &scan->free[bin];
        int n = ecs_vec_count(slots);
        if (n) {
            span->at = *ecs_vec_get_t(slots, int, n - 1);
            ecs_vec_remove_last(slots);
        } else {
            span->at = ecs_vec_count(&table->data);
            box_cut_append(&table->data, 1 << bin);
            int pages = (ecs_vec_count(&table->data) + BoxCutPage - 1) / BoxCutPage;
            while (ecs_vec_count(&table->pages) < pages) {
                *ecs_vec_append_t(NULL, &table->pages, uint64_t) = scan->revision;
            }
        }
    }

    if (count) {
        int last = (span->at + count - 1) / BoxCutPage;
        for (int i = span->at / BoxCutPage; i <= last; i++) {
            *ecs_vec_get_t(&table->pages, uint64_t, i) = scan->revision;
        }
    }

    span->count = count;

    return span->at;
}

/** Publish the records of a cutting input to its reserved span.
 *
 * @param table Shared cutout table
 * @param scan Cutout update state
 * @param input Cutting entity and its dependencies
 */
static void box_cut_store(
    BoxCutTable *table,
    box_cut_scan_t *scan,
    box_cut_input_t *input)
{
    int count = ecs_vec_count(&scan->records);
    int start = box_cut_reserve(table, scan, &input->records, count);
    if (!count) {
        goto done;
    }

    int index = start / 8;
    if (index >= ecs_vec_count(&table->sources)) {
        ecs_vec_set_count_t(NULL, &table->sources, ecs_entity_t, index + 1);
    }

    *ecs_vec_get_t(&table->sources, ecs_entity_t, index) = input->entity;
    vec4 *records = ecs_vec_first(&scan->records);
    for (int i = 0; i < count; i += 8 + (int)records[i + 7][3]) {
        if (records[i + 3][3] != 9) {
            continue;
        }

        int id = (int)records[i + 7][2];
        box_cut_mask_t *mask = ecs_vec_get_t(&table->masks, box_cut_mask_t, id);
        if (!mask->layer) {
            box_cut_span_t span = {0};
            mask->layer = box_cut_reserve(table, scan, &span, 1024);
            memcpy((vec4 *)ecs_vec_first(&table->data) + mask->layer, mask->distance,
                sizeof(mask->distance));
        }

        *ecs_vec_append_t(NULL, &input->masks, int) = id;
        records[i + 7][2] = mask->layer;
    }

    memcpy((vec4 *)ecs_vec_first(&table->data) + start, records, count * sizeof(vec4));
done:
    return;
}

/** Release projection masks that no longer have users.
 *
 * @param table Shared cutout table
 * @param scan Cutout update state
 */
static void box_cut_prune_masks(
    BoxCutTable *table,
    box_cut_scan_t *scan)
{
    for (int i = ecs_vec_count(&table->masks) - 1; i >= 0; i--) {
        box_cut_mask_t *mask = ecs_vec_get_t(&table->masks, box_cut_mask_t, i);
        if (!mask->refs) {
            if (mask->layer) {
                box_cut_span_t span = {mask->layer, 1024};
                box_cut_reserve(table, scan, &span, 0);
                mask->layer = 0;
            }

            if (i == ecs_vec_count(&table->masks) - 1) {
                ecs_vec_remove_last(&table->masks);
            }
        }
    }
}

/** Associate a target with an input record and mark the target for publication.
 *
 * @param scan Cutout update state
 * @param input Cutting entity and its dependencies
 * @param e Entity to inspect
 * @param record Index of the cutting record
 */
static void box_cut_pair(
    box_cut_scan_t *scan,
    box_cut_input_t *input,
    ecs_entity_t e,
    int record)
{
    box_cut_output_t *out = ecs_map_get_deref(&scan->outputs, box_cut_output_t, e);
    if (!out) {
        out = ecs_map_ensure_alloc_t(&scan->outputs, box_cut_output_t, e);
        *out = (box_cut_output_t){0};
        ecs_vec_init_t(NULL, &out->pairs, box_cut_pair_t, 0);
    }

    *ecs_vec_append_t(NULL, &out->pairs, box_cut_pair_t) =
        (box_cut_pair_t){input->entity, record};
    *ecs_vec_append_t(NULL, &input->targets, ecs_entity_t) = e;
    ecs_map_ensure(&scan->publish, e);
}

/** Disconnect a cutting input from its targets and release its storage.
 *
 * @param table Shared cutout table
 * @param scan Cutout update state
 * @param input Cutting entity and its dependencies
 */
static void box_cut_detach(
    BoxCutTable *table,
    box_cut_scan_t *scan,
    box_cut_input_t *input)
{
    for (int i = 0; i < ecs_vec_count(&input->targets); i++) {
        ecs_entity_t e = *ecs_vec_get_t(&input->targets, ecs_entity_t, i);
        box_cut_output_t *out = ecs_map_get_deref(&scan->outputs, box_cut_output_t, e);
        box_cut_pair_t *pairs = ecs_vec_first(&out->pairs);
        for (int j = ecs_vec_count(&out->pairs) - 1; j >= 0; j--) {
            if (pairs[j].source == input->entity) {
                ecs_vec_remove_t(&out->pairs, box_cut_pair_t, j);
                break;
            }
        }

        ecs_map_ensure(&scan->publish, e);
    }

    ecs_vec_clear(&input->targets);
    for (int i = 0; i < ecs_vec_count(&input->masks); i++) {
        int id = *ecs_vec_get_t(&input->masks, int, i);
        ecs_vec_get_t(&table->masks, box_cut_mask_t, id)->refs--;
    }

    ecs_vec_clear(&input->masks);
    if (input->root) {
        box_cut_tree_t *tree = ecs_map_get_deref(&scan->roots, box_cut_tree_t, input->root);
        if (!--tree->refs) {
            ecs_map_ensure(&scan->retired, input->root);
        }

        input->root = 0;
    }
}
enum {
    BoxCutValue = 1,
    BoxCutChildren = 2
};

/** Track changes to a dependency of a cutting input.
 *
 * @param scan Cutout update state
 * @param input Cutting entity and its dependencies
 * @param e Entity to inspect
 * @param flags Change flags to test
 */
static void box_cut_watch(
    box_cut_scan_t *scan,
    box_cut_input_t *input,
    ecs_entity_t e,
    int flags)
{
    ecs_map_t *users = ecs_map_get_deref(&scan->watched, ecs_map_t, e);
    if (!users) {
        users = ecs_map_ensure_alloc_t(&scan->watched, ecs_map_t, e);
        ecs_map_init(users, NULL);
    }

    ecs_map_val_t *mask = ecs_map_ensure(users, input->entity);
    if (!*mask) {
        *ecs_vec_append_t(NULL, &input->watches, ecs_entity_t) = e;
    }

    *mask |= flags;
}

/** Watch the transforms between a cutout and the root of its hierarchy.
 *
 * @param w The world
 * @param scan Cutout update state
 * @param input Cutting entity and its dependencies
 * @param e Entity to inspect
 */
static void box_cut_watch_path(
    const ecs_world_t *w,
    box_cut_scan_t *scan,
    box_cut_input_t *input,
    ecs_entity_t e)
{
    for (; e; e = ecs_get_parent(w, e)) {
        box_cut_watch(scan, input, e, BoxCutValue);
    }
}

/** Remove an input from the watch lists of its dependencies.
 *
 * @param scan Cutout update state
 * @param input Cutting entity and its dependencies
 */
static void box_cut_unwatch(
    box_cut_scan_t *scan,
    box_cut_input_t *input)
{
    for (int i = 0; i < ecs_vec_count(&input->watches); i++) {
        ecs_entity_t e = *ecs_vec_get_t(&input->watches, ecs_entity_t, i);
        ecs_map_t *users = ecs_map_get_deref(&scan->watched, ecs_map_t, e);
        ecs_map_remove(users, input->entity);
        if (!ecs_map_count(users)) {
            ecs_map_fini(users);
            ecs_map_remove_free(&scan->watched, e);
        }
    }

    ecs_vec_clear(&input->watches);
}

/** Release the storage owned by one cutting input.
 *
 * @param input Cutting entity and its dependencies
 */
static void box_cut_free_input(
    box_cut_input_t *input)
{
    ecs_vec_fini_t(NULL, &input->watches, ecs_entity_t);
    ecs_vec_fini_t(NULL, &input->targets, ecs_entity_t);
    ecs_vec_fini_t(NULL, &input->masks, int);
}

/** Queue the cutouts affected by a change to an entity.
 *
 * @param w The world
 * @param scan Cutout update state
 * @param e Entity to inspect
 * @param flags Change flags to test
 */
static void box_cut_mark(
    const ecs_world_t *w,
    box_cut_scan_t *scan,
    ecs_entity_t e,
    int flags)
{
    if (ecs_map_get(&scan->watched, e)) {
        *ecs_map_ensure(&scan->changed, e) |= flags;
    }

    if (ecs_map_get(&scan->members, e)) {
        for (ecs_entity_t p = e; p; p = ecs_get_parent(w, p)) {
            box_cut_tree_t *tree = ecs_map_get_deref(&scan->roots, box_cut_tree_t, p);
            if (tree) {
                tree->dirty = true;
                *ecs_map_ensure(&scan->changed, p) |= BoxCutValue;
            }
        }
    }
}

void box_cut_moved(
    const ecs_world_t *w,
    ecs_entity_t e)
{
    box_cut_mark(w, ecs_singleton_get(w, BoxCutTable)->scan, e, BoxCutValue);
}

/** Collect edits to cutouts, targets and their hierarchies.
 *
 * @param it System or observer iterator
 */
static void box_cuts_changed(
    ecs_iter_t *it)
{
    box_cut_scan_t *scan = it->ctx;
    if (scan->updating || ecs_is_fini(it->world)) {
        goto done;
    }

    ecs_id_t id = it->event_id;
    bool input = id == ecs_id(Cutout) || id == ecs_id(Courses) || id == ecs_id(Tiles);
    bool enabled = id == EcsDisabled || id == EcsPrefab;
    if (ECS_IS_PAIR(id)) {
        box_cut_mark(it->world, scan, ecs_pair_second(it->world, id), BoxCutChildren);
    }

    if (!input && !enabled && !ecs_map_count(&scan->watched)) {
        goto done;
    }

    for (int i = 0; i < it->count; i++) {
        ecs_entity_t e = it->entities[i];
        if (input || (enabled && (ecs_has(it->world, e, Cutout) ||
                ecs_has(it->world, e, Courses) || ecs_has(it->world, e, Tiles)))) {
            ecs_map_ensure(&scan->pending, e);
        }

        if (!input) {
            box_cut_mark(it->world, scan, e, BoxCutValue);
        }
    }
done:
    return;
}

/** Queue the inputs affected by pending changes.
 *
 * @param scan Cutout update state
 */
static void box_cut_enqueue(
    box_cut_scan_t *scan)
{
    ecs_map_iter_t changes = ecs_map_iter(&scan->changed);
    while (ecs_map_next(&changes)) {
        ecs_map_t *users = ecs_map_get_deref(&scan->watched, ecs_map_t, ecs_map_key(&changes));
        if (!users) {
            continue;
        }

        ecs_map_iter_t it = ecs_map_iter(users);
        while (ecs_map_next(&it)) {
            if (ecs_map_value(&it) & ecs_map_value(&changes)) {
                ecs_map_ensure(&scan->pending, ecs_map_key(&it));
            }
        }
    }
}

/** Release the cutout dependency graph and its cached storage.
 *
 * @param ctx Callback context
 */
static void box_cut_watch_free(
    void *ctx)
{
    box_cut_scan_t *scan = ctx;
    ecs_map_iter_t it = ecs_map_iter(&scan->watched);
    while (ecs_map_next(&it)) {
        ecs_map_fini(ecs_map_ptr(&it));
        ecs_os_free(ecs_map_ptr(&it));
    }

    it = ecs_map_iter(&scan->inputs);
    while (ecs_map_next(&it)) {
        box_cut_free_input(ecs_map_ptr(&it));
        ecs_os_free(ecs_map_ptr(&it));
    }

    it = ecs_map_iter(&scan->outputs);
    while (ecs_map_next(&it)) {
        box_cut_output_t *out = ecs_map_ptr(&it);
        ecs_vec_fini_t(NULL, &out->pairs, box_cut_pair_t);
        ecs_os_free(out);
    }

    it = ecs_map_iter(&scan->roots);
    while (ecs_map_next(&it)) {
        box_cut_tree_t *tree = ecs_map_ptr(&it);
        ecs_vec_fini_t(NULL, &tree->targets, box_cut_target_t);
        ecs_os_free(tree);
    }

    for (int i = 0; i < BoxCutBins; i++) {
        ecs_vec_fini_t(NULL, &scan->free[i], int);
    }

    ecs_vec_fini_t(NULL, &scan->records, vec4);
    ecs_map_fini(&scan->inputs);
    ecs_map_fini(&scan->outputs);
    ecs_map_fini(&scan->pending);
    ecs_map_fini(&scan->publish);
    ecs_map_fini(&scan->retired);
    ecs_map_fini(&scan->members);
    ecs_map_fini(&scan->watched);
    ecs_map_fini(&scan->changed);
    ecs_map_fini(&scan->roots);
    ecs_os_free(ctx);
}

/** Remove the dependencies of a cached target hierarchy.
 *
 * @param scan Cutout update state
 * @param tree Hierarchy of potential targets
 */
static void box_cut_clear_tree(
    box_cut_scan_t *scan,
    box_cut_tree_t *tree)
{
    const box_cut_target_t *targets = ecs_vec_first(&tree->targets);
    for (int i = 0; i < ecs_vec_count(&tree->targets); i++) {
        ecs_map_val_t *refs = ecs_map_get(&scan->members, targets[i].entity);
        if (!--*refs) {
            ecs_map_remove(&scan->members, targets[i].entity);
        }
    }

    ecs_vec_clear(&tree->targets);
}

/** Collect the meshes below a potential cutout target.
 *
 * @param w The world
 * @param e Entity to inspect
 * @param scan Cutout update state
 * @param targets List of target nodes to populate
 */
static void box_cut_scan(
    const ecs_world_t *w,
    ecs_entity_t e,
    box_cut_scan_t *scan,
    ecs_vec_t *targets)
{
    int index = ecs_vec_count(targets);
    box_cut_target_t *t = ecs_vec_append_t(NULL, targets, box_cut_target_t);
    t->entity = e;
    (*ecs_map_ensure(&scan->members, e))++;
    vec3 center, size;
    t->mesh = box_cut_mesh(w, e, center, size) != NULL;
    if (t->mesh) {
        WorldTransform tr = box_cut_transform(w, e);
        box_cut_bounds(&tr, center, size, t->lo, t->hi);
    }

    ecs_iter_t it = ecs_children(w, e);
    while (ecs_children_next(&it)) {
        for (int i = 0; i < it.count; i++) {
            box_cut_scan(w, it.entities[i], scan, targets);
        }
    }

    ecs_vec_get_t(targets, box_cut_target_t, index)->next = ecs_vec_count(targets);
}

/** Retire unused target trees after processing changes.
 *
 * @param scan Cutout update state
 */
static void box_cut_prune(
    box_cut_scan_t *scan)
{
    ecs_map_iter_t it = ecs_map_iter(&scan->retired);
    while (ecs_map_next(&it)) {
        ecs_entity_t root = ecs_map_key(&it);
        box_cut_tree_t *tree = ecs_map_get_deref(&scan->roots, box_cut_tree_t, root);
        if (!tree->refs) {
            box_cut_clear_tree(scan, tree);
            ecs_vec_fini_t(NULL, &tree->targets, box_cut_target_t);
            ecs_map_remove_free(&scan->roots, root);
        }
    }

    ecs_map_clear(&scan->retired);
    ecs_map_clear(&scan->changed);
}

/** Acquire the target hierarchy and rescan it if dirty.
 *
 * @param w The world
 * @param scan Cutout update state
 * @param input Cutting entity and its dependencies
 * @param root Root of the hierarchy
 * @return Retained target tree
 */
static box_cut_tree_t *box_cut_tree(
    const ecs_world_t *w,
    box_cut_scan_t *scan,
    box_cut_input_t *input,
    ecs_entity_t root)
{
    box_cut_tree_t *tree = ecs_map_get_deref(&scan->roots, box_cut_tree_t, root);
    if (!tree) {
        tree = ecs_map_ensure_alloc_t(&scan->roots, box_cut_tree_t, root);
        *tree = (box_cut_tree_t){ .dirty = true };
        ecs_vec_init_t(NULL, &tree->targets, box_cut_target_t, 0);
    }

    tree->refs++;
    input->root = root;
    box_cut_watch_path(w, scan, input, root);
    if (tree->checked != scan->revision) {
        tree->checked = scan->revision;
        for (ecs_entity_t p = root; !tree->dirty && p; p = ecs_get_parent(w, p)) {
            tree->dirty = ecs_map_get(&scan->changed, p) != NULL;
        }

        if (tree->dirty) {
            box_cut_clear_tree(scan, tree);
            box_cut_scan(w, root, scan, &tree->targets);
            tree->dirty = false;
        }
    }

    return tree;
}

/** Match a cutting record against the bounds of the targets.
 *
 * @param scan Cutout update state
 * @param input Cutting entity and its dependencies
 * @param tree Hierarchy of potential targets
 * @param record Index of the cutting record
 */
static void box_cut_collect(
    box_cut_scan_t *scan,
    box_cut_input_t *input,
    const box_cut_tree_t *tree,
    int record)
{
    const vec4 *v = (const vec4 *)ecs_vec_first(&scan->records) + record;
    const box_cut_target_t *targets = ecs_vec_first(&tree->targets);
    for (int i = 0; i < ecs_vec_count(&tree->targets);) {
        const box_cut_target_t *t = &targets[i];
        if (t->entity == input->entity) {
            i = t->next;
            continue;
        }

        i++;
        if (t->mesh && t->hi[0] >= v[3][0] && t->lo[0] <= v[4][0] &&
            t->hi[1] >= v[3][1] && t->lo[1] <= v[4][1] &&
            t->hi[2] >= v[3][2] && t->lo[2] <= v[4][2]) {
            box_cut_pair(scan, input, t->entity, record);
        }
    }
}

/** Convert a byte color to normalized cutout material channels.
 *
 * @param out Receives the color channels
 * @param c Color to pack
 */
static void box_cut_color(
    float *out,
    rgb c)
{
    out[0] = c.r / 255.f;
    out[1] = c.g / 255.f;
    out[2] = c.b / 255.f;
}

/** Pack the detail parameters used by the cutout shader.
 *
 * @param w The world
 * @param e Entity to inspect
 * @param v Destination vectors
 */
static void box_cut_detail(
    const ecs_world_t *w,
    ecs_entity_t e,
    vec4 *v)
{
    const Courses *c = ecs_get(w, e, Courses);
    const Tiles *t = ecs_get(w, e, Tiles);
    if (c && box_courses_baked(w, e)) {
        c = NULL;
    }

    const Cutout *cut = ecs_get(w, e, Cutout);
    v[0][3] = cut && cut->hidden;
    if (c || t) {
        WorldTransform tr = box_cut_transform(w, e);
        box_cut_matrix(&tr, v + 1);
    }

    if (c) {
        v[0][1] = 1 + c->pattern;
        v[0][2] = (uint32_t)c->seed % 65521u;
        box_cut_color(v[4], c->stone);
        box_cut_color(v[5], c->infill);
        box_cut_color(v[6], c->frame);
        box_cut_color(v[7], c->accent);
        glm_vec4_copy((vec4){ c->height, c->length, c->jitter, c->relief }, v[8]);
        glm_vec4_copy((vec4){ c->bevel, c->joint, c->shade, c->keep }, v[9]);
        glm_vec4_copy((vec4){ c->spacing, c->brace, c->floors, c->margin }, v[10]);
        const Shell *shell = ecs_get(w, e, Shell);
        if (shell) {
            v[4][3] = shell->height;
            const PlanPoint *points = ecs_vec_first(&shell->footprint);
            for (int i = 0; i < ecs_vec_count(&shell->footprint); i++) {
                v[5][3] = fmaxf(v[5][3], fabsf(points[i].x));
                v[6][3] = fmaxf(v[6][3], fabsf(points[i].z));
            }
        }
    } else if (t) {
        v[0][1] = 7 + t->pattern;
        v[0][2] = (uint32_t)t->seed % 65521u;
        const Roof *roof = ecs_get(w, e, Roof);
        if (roof && roof->round) {
            v[10][0] = cosf(roof->pitch);
        }

        box_cut_color(v[4], t->color);
        box_cut_color(v[7], t->accent);
        glm_vec4_copy((vec4){ t->size[0], t->size[1], t->jitter, t->lift }, v[8]);
        glm_vec4_copy((vec4){ t->gap, t->shade, t->accent_chance, t->base_shade }, v[9]);
    }
}

/** Build the cutting record and gather its intersecting targets.
 *
 * @param w The world
 * @param scan Cutout update state
 * @param input Cutting entity and its dependencies
 * @param tree Hierarchy of potential targets
 * @param shape Entity defining the shape
 * @param cut Cutting parameters
 */
static void box_cut_source(
    ecs_world_t *w,
    box_cut_scan_t *scan,
    box_cut_input_t *input,
    const box_cut_tree_t *tree,
    ecs_entity_t shape,
    const Cutout *cut)
{
    int record = ecs_vec_count(&scan->records);
    box_cut_watch(scan, input, shape, BoxCutValue);
    const Shell *shell = ecs_get(w, shape, Shell);
    if (shell && shell->roof) {
        box_cut_watch(scan, input, shell->roof, BoxCutValue);
    }

    if (box_cut_record(w, shape, cut, &scan->records)) {
        box_cut_collect(scan, input, tree, record);
        goto done;
    }

    box_cut_watch(scan, input, shape, BoxCutChildren);
    ecs_iter_t children = ecs_children(w, shape);
    while (ecs_children_next(&children)) {
        for (int i = 0; i < children.count; i++) {
            ecs_entity_t child = children.entities[i];
            if (child != input->entity) {
                if (ecs_has_id(w, child, EcsDisabled)) {
                    box_cut_watch(scan, input, child, BoxCutValue);
                } else {
                    box_cut_source(w, scan, input, tree, child, cut);
                }
            }
        }
    }
done:
    return;
}

/** Collect geometry that contributes to a cutout.
 *
 * @param w The world
 * @param scan Cutout update state
 * @param input Cutting entity and its dependencies
 * @param e Entity to inspect
 * @return Whether the entity supplied geometry
 */
static bool box_cut_geometry(
    const ecs_world_t *w,
    box_cut_scan_t *scan,
    box_cut_input_t *input,
    ecs_entity_t e)
{
    bool result = false;
    if (e == input->entity) {
        goto done;
    }

    box_cut_watch(scan, input, e, BoxCutValue | BoxCutChildren);
    if (ecs_has(w, e, ShapeMesh)) {
        result = true;
        goto done;
    }

    ecs_iter_t it = ecs_children(w, e);
    while (ecs_children_next(&it)) {
        for (int i = 0; i < it.count; i++) {
            if (box_cut_geometry(w, scan, input, it.entities[i])) {
                ecs_iter_fini(&it);
                result = true;
                goto done;
            }
        }
    }

    result = false;
done:
    return result;
}

/** Find the hierarchy a cutting input affects.
 *
 * @param w The world
 * @param scan Cutout update state
 * @param input Cutting entity and its dependencies
 * @return Root entity or zero
 */
static ecs_entity_t box_cut_root(
    const ecs_world_t *w,
    box_cut_scan_t *scan,
    box_cut_input_t *input)
{
    ecs_entity_t result;
    ecs_entity_t parent = ecs_get_parent(w, input->entity);
    for (ecs_entity_t p = parent; p; p = ecs_get_parent(w, p)) {
        if (ecs_has(w, p, ShapeMesh) || ecs_has(w, p, Path3D)) {
            result = p;
            goto done;
        }
    }

    for (ecs_entity_t p = parent; p; p = ecs_get_parent(w, p)) {
        if (box_cut_geometry(w, scan, input, p)) {
            result = p;
            goto done;
        }
    }

    result = 0;
done:
    return result;
}

/** Rebuild one input and refresh its target associations.
 *
 * @param w The world
 * @param table Shared cutout table
 * @param scan Cutout update state
 * @param e Entity to inspect
 */
static void box_cut_update_input(
    ecs_world_t *w,
    BoxCutTable *table,
    box_cut_scan_t *scan,
    ecs_entity_t e)
{
    box_cut_input_t *input = ecs_map_get_deref(&scan->inputs, box_cut_input_t, e);
    if (input) {
        box_cut_detach(table, scan, input);
        box_cut_unwatch(scan, input);
    }

    bool active = ecs_is_alive(w, e) && !ecs_has_id(w, e, EcsPrefab) &&
        !ecs_has_id(w, e, EcsDisabled);
    const Cutout *cut = active ? ecs_get(w, e, Cutout) : NULL;
    bool tiles = active && ecs_has(w, e, Tiles);
    bool courses = active && ecs_has(w, e, Courses);
    if (!cut && !tiles && !courses) {
        if (input) {
            box_cut_reserve(table, scan, &input->records, 0);
            box_cut_free_input(input);
            ecs_map_remove_free(&scan->inputs, e);
        }

        goto done;
    }

    if (!input) {
        input = ecs_map_ensure_alloc_t(&scan->inputs, box_cut_input_t, e);
        *input = (box_cut_input_t){ .entity = e };
        ecs_vec_init_t(NULL, &input->targets, ecs_entity_t, 0);
        ecs_vec_init_t(NULL, &input->watches, ecs_entity_t, 0);
        ecs_vec_init_t(NULL, &input->masks, int, 0);
    }

    box_cut_watch_path(w, scan, input, e);
    if (tiles || (courses && !box_courses_baked(w, e)) || (cut && cut->hidden)) {
        box_cut_pair(scan, input, e, -1);
    }

    ecs_vec_clear(&scan->records);
    if (cut) {
        ecs_entity_t shape = cut->shape ? cut->shape : e;
        ecs_entity_t root = cut->target ? cut->target : box_cut_root(w, scan, input);
        if (root && ecs_is_alive(w, root) && ecs_is_alive(w, shape)) {
            if (shape != e) {
                box_cut_watch_path(w, scan, input, shape);
            }

            box_cut_tree_t *tree = box_cut_tree(w, scan, input, root);
            box_cut_source(w, scan, input, tree, shape, cut);
        }
    }

    box_cut_store(table, scan, input);
done:
    return;
}

/** Index a range of cutting records for spatial lookup.
 *
 * @param data Packed cutout vectors
 * @param at First vector of the range
 * @param count Number of cutout records in the range
 */
static void box_cut_bins(
    ecs_vec_t *data,
    int at,
    int count)
{
    if (count < 5) {
        goto done;
    }

    vec4 *bins = (vec4 *)ecs_vec_first(data) + at + count * 2;
    const vec4 *bounds = (const vec4 *)ecs_vec_first(data) + at;
    for (int axis = 0; axis < 3; axis++) {
        float lo = bounds[0][axis], hi = bounds[1][axis];
        for (int i = 1; i < count; i++) {
            lo = fminf(lo, bounds[i * 2][axis]);
            hi = fmaxf(hi, bounds[i * 2 + 1][axis]);
        }

        float scale = 16 / fmaxf(0.001f, hi - lo);
        bins[0][axis] = lo;
        bins[1][axis] = scale;
        for (int i = 0; i < count; i++) {
            float a = (bounds[i * 2][axis] - lo) * scale;
            float b = (bounds[i * 2 + 1][axis] - lo) * scale;
            int first = glm_clamp(a - 0.001f, 0, 15);
            int last = glm_clamp(b + 0.001f, 0, 15);
            for (int k = first; k <= last; k++) {
                bins[2 + i / 24 * 16 + k][axis] += 1u << (i % 24);
            }
        }
    }
done:
    return;
}

enum { BoxCutHeader = 11 };

/** Publish the current cutout records for a target mesh.
 *
 * @param w The world
 * @param table Shared cutout table
 * @param scan Cutout update state
 * @param e Entity to inspect
 */
static void box_cut_publish(
    ecs_world_t *w,
    BoxCutTable *table,
    box_cut_scan_t *scan,
    ecs_entity_t e)
{
    box_cut_output_t *out = ecs_map_get_deref(&scan->outputs, box_cut_output_t, e);
    ShapeMesh *shape = ecs_is_alive(w, e) ? ecs_get_mut(w, e, ShapeMesh) : NULL;
    int n = ecs_vec_count(&out->pairs);
    if (!n || !shape) {
        box_cut_reserve(table, scan, &out->header, 0);
        box_cut_reserve(table, scan, &out->bounds, 0);
        if (!n) {
            ecs_vec_fini_t(NULL, &out->pairs, box_cut_pair_t);
            ecs_map_remove_free(&scan->outputs, e);
        }

        if (shape && shape->cuts) {
            shape->cuts = 0;
            ecs_modified(w, e, ShapeMesh);
        }

        goto done;
    }

    const box_cut_pair_t *pairs = ecs_vec_first(&out->pairs);
    int count = 0;
    for (int i = 0; i < n; i++) {
        count += pairs[i].record >= 0;
    }

    int size = count * 2 + (count < 5 ? 0 : 2 + (count + 23) / 24 * 16);
    uint32_t at = box_cut_reserve(table, scan, &out->header, BoxCutHeader);
    int offset = box_cut_reserve(table, scan, &out->bounds, size);
    vec4 *data = ecs_vec_first(&table->data);
    vec4 *header = data + at;
    memset(header, 0, sizeof(vec4) * BoxCutHeader);
    box_cut_detail(w, e, header);
    header[0][0] = count;
    header[7][3] = offset;
    vec4 *bounds = data + offset;
    memset(bounds, 0, size * sizeof(vec4));
    for (int i = 0; i < n; i++) {
        if (pairs[i].record < 0) {
            continue;
        }

        const box_cut_input_t *input = ecs_map_get_deref(
            &scan->inputs, box_cut_input_t, pairs[i].source);
        int first = input->records.at + pairs[i].record;
        glm_vec3_copy(data[first + 3], bounds[0]);
        glm_vec3_copy(data[first + 4], bounds[1]);
        bounds[0][3] = first;
        bounds[1][3] = input->records.at / 8;
        bounds += 2;
    }

    box_cut_bins(&table->data, offset, count);
    if (shape->cuts != at) {
        shape->cuts = at;
        ecs_modified(w, e, ShapeMesh);
    }
done:
    return;
}

/** Update changed inputs and publish affected targets.
 *
 * @param it System or observer iterator
 */
static void box_cuts_update(
    ecs_iter_t *it)
{
    box_cut_scan_t *scan = it->ctx;
    if (!ecs_map_count(&scan->changed) && !ecs_map_count(&scan->pending)) {
        goto done;
    }

    ecs_world_t *w = it->world;
    BoxCutTable *table = ecs_singleton_get_mut(w, BoxCutTable);
    scan->updating = true;
    table->revision = ++scan->revision;
    if (!ecs_vec_count(&table->data)) {
        box_cut_append(&table->data, 1);
    }

    box_cut_enqueue(scan);
    ecs_map_iter_t changes = ecs_map_iter(&scan->pending);
    while (ecs_map_next(&changes)) {
        box_cut_update_input(w, table, scan, ecs_map_key(&changes));
    }

    ecs_map_clear(&scan->pending);
    box_cut_prune(scan);
    box_cut_prune_masks(table, scan);
    ecs_map_iter_t outputs = ecs_map_iter(&scan->publish);
    while (ecs_map_next(&outputs)) {
        box_cut_publish(w, table, scan, ecs_map_key(&outputs));
    }

    ecs_map_clear(&scan->publish);
    scan->updating = false;
done:
    return;
}

void box_cut_import(
    ecs_world_t *w)
{
    box_cut_scan_t *scan = ecs_os_calloc_t(box_cut_scan_t);
    ecs_map_init(&scan->inputs, NULL);
    ecs_map_init(&scan->outputs, NULL);
    ecs_map_init(&scan->pending, NULL);
    ecs_map_init(&scan->publish, NULL);
    ecs_map_init(&scan->retired, NULL);
    ecs_vec_init_t(NULL, &scan->records, vec4, 0);
    for (int i = 0; i < BoxCutBins; i++) {
        ecs_vec_init_t(NULL, &scan->free[i], int, 0);
    }

    ecs_map_init(&scan->members, NULL);
    ecs_map_init(&scan->watched, NULL);
    ecs_map_init(&scan->changed, NULL);
    ecs_map_init(&scan->roots, NULL);
    ECS_COMPONENT_DEFINE(w, BoxCutTable);
    box_owned_hooks(w, BoxCutTable, BOX_OWNED_VEC(BoxCutTable, data, vec4),
        BOX_OWNED_VEC(BoxCutTable, sources, ecs_entity_t),
        BOX_OWNED_VEC(BoxCutTable, masks, box_cut_mask_t),
        BOX_OWNED_VEC(BoxCutTable, pages, uint64_t));
    ecs_singleton_set(w, BoxCutTable, {.scan = scan});
    ecs_id_t inputs[] = { ecs_id(Cutout), ecs_id(Courses), ecs_id(Tiles), ecs_id(ShapeMesh),
        ecs_id(Position), ecs_id(Rotation), ecs_id(Scale), ecs_pair(EcsChildOf, EcsWildcard),
        ecs_id(WorldTransform), ecs_id(Path3D), ecs_id(Roof), EcsDisabled, EcsPrefab };
    for (size_t i = 0; i < sizeof(inputs) / sizeof(*inputs); i++) {
        ecs_observer(w, { .query.terms = { { .id = inputs[i] } },
                            .query.flags = EcsQueryMatchDisabled | EcsQueryMatchPrefab,
                            .events = { EcsOnAdd, EcsOnRemove, EcsOnSet },
                            .ctx = scan,
                            .callback = box_cuts_changed });
    }

    ecs_system(w, { .entity = ecs_entity(w, { .name = "CollectCuts" }),
                      .phase = EcsPreStore,
                      .ctx = scan,
                      .ctx_free = box_cut_watch_free,
                      .callback = box_cuts_update,
                      .immediate = true });
}
