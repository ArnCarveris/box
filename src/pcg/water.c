/**
 * @file pcg/water.c
 * @brief Generate water meshes along paths and stream the visible tiles.
 */

#include "model.h"
#include "../terrain/tileset.h"
#include <math.h>
#include <float.h>
#include <string.h>

ECS_COMPONENT_DECLARE(PcgWaterMesh);

bool pcg_entity_rules(
    const ecs_world_t *w,
    const box_pcg_area_t *a)
{
    bool result;
    const box_pcg_prod_t *p = ecs_vec_first(&a->program.prods);
    if (a->stations_revision) {
        result = false;
        goto done;
    }

    const PcgArea *config = ecs_get(w, a->entity, PcgArea);
    if (a->program.variants || (config && config->exclusive)) {
        result = true;
        goto done;
    }

    if (!ecs_vec_count(&a->program.prods) || ecs_has(w, a->entity, Path3D)) {
        result = true;
        goto done;
    }

    for (int i = 0; i < ecs_vec_count(&a->program.prods); i++) {
        if (p[i].when.claims || p[i].when.within ||
            (p[i].when.check_water && ecs_count_id(w, ecs_id(TerrainWater))) ||
            p[i].placement.water || p[i].mode == ScatterRandom) {
            result = true;
            goto done;
        }

        for (int j = 0; j < p[i].when.relation_count; j++) {
            ecs_entity_t type = p[i].when.relations[j].kind;
            if (type && ecs_is_alive(w, type) && ecs_has(w, type, EcsScript)) {
                result = true;
                goto done;
            }
        }

        if (p[i].emit.prefab && ecs_has(w, p[i].emit.prefab, EcsScript)) {
            result = true;
            goto done;
        }

        for (int j = 0; j < BOX_PCG_ITEMS && p[i].place.items[j].prefab; j++) {
            if (ecs_has(w, p[i].place.items[j].prefab, EcsScript)) {
                result = true;
                goto done;
            }
        }
    }

    result = false;
done:
    return result;
}

/** Append a water surface vertex.
 *
 * @param m Water mesh
 * @param x Horizontal X coordinate
 * @param y Vertical coordinate
 * @param z Horizontal Z coordinate
 */
static void pcg_water_point(
    Mesh3 *m,
    float x,
    float y,
    float z)
{
    glm_vec3_copy((vec3){ x, y, z }, *ecs_vec_append_t(NULL, &m->vertices, vec3));
    glm_vec3_copy((vec3){ 0, 1, 0 }, *ecs_vec_append_t(NULL, &m->normals, vec3));
    glm_vec2_copy((vec2){ x, z }, *ecs_vec_append_t(NULL, &m->uvs, vec2));
}

/** Append a triangle to a water mesh.
 *
 * @param m Water mesh
 * @param a First vertex index
 * @param b Second vertex index
 * @param c Third vertex index
 */
static void pcg_water_face(
    Mesh3 *m,
    int a,
    int b,
    int c)
{
    const vec3 *v = ecs_vec_first(&m->vertices);
    bool flip =
        (v[b][0] - v[a][0]) * (v[c][2] - v[a][2]) > (v[b][2] - v[a][2]) * (v[c][0] - v[a][0]);
    *ecs_vec_append_t(NULL, &m->indices, uint32_t) = a;
    *ecs_vec_append_t(NULL, &m->indices, uint32_t) = flip ? c : b;
    *ecs_vec_append_t(NULL, &m->indices, uint32_t) = flip ? b : c;
}

/** Choose the water level for a shape.
 *
 * @param w The world
 * @param e Entity to inspect
 * @param shape Entity defining the shape
 * @param t Water settings
 * @return Surface height
 */
static float pcg_water_height(
    ecs_world_t *w,
    ecs_entity_t e,
    ecs_entity_t shape,
    const TerrainWater *t)
{
    pcg_pose_t p = pcg_pose(w, shape);
    float y = t->height + pcg_pose(w, e).y - p.y;
    if (t->target == TargetGround) {
        for (ecs_entity_t a = e; a; a = ecs_get_parent(w, a)) {
            float h;
            if (ecs_has(w, a, Terrain) && pcg_height(w, a, p.x, p.z, &h)) {
                y = h + t->height - p.y;
                break;
            }
        }
    }

    return y;
}

/** Cross section of a water strip */
typedef struct pcg_water_row_t {
    vec2 edge[2];               /**< Positions at either bank */
    float height;               /**< Surface elevation */
    bool dense;                 /**< Whether the row needs dense sampling */
} pcg_water_row_t;

/** Check if successive water rows can share a flat strip.
 *
 * @param a Cross section of the water surface
 * @param b Cross section of the water surface
 * @return Whether the rows align
 */
static bool pcg_water_flat(
    const pcg_water_row_t *a,
    const pcg_water_row_t *b)
{
    bool result = false;
    if (a->height != b->height) {
        goto done;
    }

    for (int side = 0; side < 2; side++) {
        float x = b->edge[side][0] - a->edge[side][0];
        float z = b->edge[side][1] - a->edge[side][1];
        if (x * (a->edge[1][1] - a->edge[0][1]) <= z * (a->edge[1][0] - a->edge[0][0]) ||
            x * (b->edge[1][1] - b->edge[0][1]) <= z * (b->edge[1][0] - b->edge[0][0])) {
            goto done;
        }
    }

    result = true;
done:
    return result;
}

/** Connect sampled rows of water into a triangle strip.
 *
 * @param mesh Water mesh
 * @param rows Cross sections of the water mesh
 * @param count Number of cross sections
 * @param columns Subdivisions across the strip
 */
static void pcg_water_strip(
    Mesh3 *mesh,
    const pcg_water_row_t *rows,
    int count,
    int columns)
{
    int last = 0, previous = 0;
    for (int i = 0; i < count; i++) {
        const pcg_water_row_t *row = rows + i;
        int n = row->dense ? columns : 1;
        int at = ecs_vec_count(&mesh->vertices);
        const float *a = row->edge[0], *b = row->edge[1];
        pcg_water_point(mesh, a[0], row->height, a[1]);
        for (int j = 1; j < n; j++) {
            float t = (float)j / n;
            pcg_water_point(mesh, glm_lerp(a[0], b[0], t), row->height, glm_lerp(a[1], b[1], t));
        }

        pcg_water_point(mesh, b[0], row->height, b[1]);
        if (i) {
            int u = 0, v = 0;
            while (u < previous || v < n) {
                if ((u + 1) * n <= (v + 1) * previous) {
                    pcg_water_face(mesh, last + u, last + u + 1, at + v);
                    u++;
                } else {
                    pcg_water_face(mesh, at + v, last + u, at + v + 1);
                    v++;
                }
            }
        }

        last = at;
        previous = n;
    }
}

/** Find the last row of a straight water section.
 *
 * @param sections Path sections to sample
 * @param water Water settings
 * @param knot Index of the ending knot
 * @param steps Number of subdivisions
 * @return Ending sample index
 */
static int pcg_water_linear_end(
    const pcg_sections_t *sections,
    const TerrainWater *water,
    int knot,
    int steps)
{
    int result = 0;
    const box_path_arc_t *arc = sections->arc;
    const vec3 *c = arc->cubics[knot - 1];
    if (!(arc->total > 0) || (sections->count && water->section != SectionUniform) ||
        (water->target == TargetPath && c[0][1] != c[3][1]) || !pcg_linear_segment(c)) {
        goto done;
    }

    float end = arc->anchors[knot];
    int next = (int)ceilf((end / arc->total) * steps);
    while (next > 0 && arc->total * (next - 1) / steps >= end) {
        next--;
    }

    if (knot < arc->count) {
        const vec3 *b = arc->cubics[knot];
        float x = c[3][0] - c[0][0], z = c[3][2] - c[0][2];
        float dx = b[1][0] - b[0][0], dz = b[1][2] - b[0][2];
        if (x * dz != z * dx || x * dx + z * dz <= 0) {
            next--;
        }
    }

    result = next;
done:
    return result;
}

/** Generate the water surface for a path or region.
 *
 * @param w The world
 * @param shape Entity defining the shape
 * @param t Water settings
 * @param m Water mesh
 * @param stride Number of elements between samples
 * @param y Vertical coordinate
 */
static void pcg_water_mesh(
    ecs_world_t *w,
    ecs_entity_t shape,
    const TerrainWater *t,
    Mesh3 *m,
    int stride,
    float y)
{
    const Ellipse *oval = ecs_get(w, shape, Ellipse);
    const Rectangle *rect = ecs_get(w, shape, Rectangle);
    const box_path_arc_t *arc = box_path_arc_get(w, shape);
    if (arc && arc->valid && (!arc->closed || t->width > 0)) {
        int steps = glm_clamp(ceilf(arc->total * 5 / stride), 1, 16384);
        pcg_sections_t sections = pcg_sections(w, shape, arc,
        pcg_component(w, shape, ecs_id(PcgSpan)));
        float width = sections.width;
        int columns = glm_clamp(ceilf(fmaxf(width, t->width) * 4 / stride), 2, 32);
        pcg_water_row_t *rows = ecs_os_malloc_n(pcg_water_row_t, steps + arc->count + 1);
        int sample = 0, knot = 1, count = 0;
        while (sample <= steps) {
            float station = arc->total * sample / steps;
            if (knot < arc->count && arc->anchors[knot] < station) {
                station = arc->anchors[knot++];
            } else {
                if (knot < arc->count && arc->anchors[knot] == station) {
                    knot++;
                }

                sample++;
            }

            if (station == arc->anchors[knot - 1]) {
                int end = pcg_water_linear_end(&sections, t, knot, steps);
                sample = sample > end ? sample : end;
            }

            PcgSection s = pcg_section_at(&sections, station);
            float size = pcg_water_width(t, width, s.width);
            float h = t->target == TargetPath ? s.position[1] + t->height : y;
            float dx = sinf(s.yaw), dz = cosf(s.yaw);
            float half = size * 0.5f;
            pcg_water_row_t *row = &rows[count++];
            *row = (pcg_water_row_t){
                .edge = { { s.position[0] - half * dx, s.position[2] - half * dz },
                          { s.position[0] + half * dx, s.position[2] + half * dz } },
                .height = h
            };
            if (row != rows && !pcg_water_flat(row - 1, row)) {
                row[-1].dense = row->dense = true;
            }
        }

        pcg_water_strip(m, rows, count, columns);
        ecs_os_free(rows);
        for (int i = 0; !arc->closed && i < 2; i++) {
            PcgSection s = pcg_section_at(&sections, i * arc->total);
            float radius = pcg_water_width(t, width, s.width) / 2;
            float h = t->target == TargetPath ? s.position[1] + t->height : y;
            int start = ecs_vec_count(&m->vertices);
            pcg_water_point(m, s.position[0], h, s.position[2]);
            int n = glm_max(8, 2 * columns);
            for (int j = 0; j <= n; j++) {
                float angle = s.yaw + (i ? 1 : -1) * GLM_PI * j / n;
                pcg_water_point(m, s.position[0] + radius * sinf(angle), h,
                    s.position[2] + radius * cosf(angle));
                if (j) {
                    pcg_water_face(m, start, start + j, start + j + 1);
                }
            }
        }
    } else if (oval || rect || (arc && arc->valid)) {
        int n = oval   ? glm_max(8, 64 / stride)
                : rect ? 4
                       : glm_clamp(ceilf(arc->total * 3 / stride), 3, 2048);
        vec4 *points = ecs_os_calloc_n(vec4, n);
        float sum = 0;
        for (int i = 0; i < n; i++) {
            float angle = 2 * GLM_PI * i / n;
            if (oval) {
                points[i][0] = oval->radius[0] * cosf(angle);
                points[i][1] = oval->radius[1] * sinf(angle);
            } else if (rect) {
                points[i][0] = rect->size[0] * (i == 1 || i == 2 ? 0.5f : -0.5f);
                points[i][1] = rect->size[1] * (i >= 2 ? 0.5f : -0.5f);
            } else {
                vec3 v, d;
                box_path_arc_eval(arc, arc->total * i / n, v, d);
                points[i][0] = v[0];
                points[i][1] = v[2];
            }
        }

        for (int i = 0; i < n; i++) {
            int j = (i + 1) % n;
            sum += points[i][0] * points[j][1] - points[i][1] * points[j][0];
        }

        for (int i = 0; i < n; i++) {
            if (sum < 0 && i < n / 2) {
                vec4 v;
                glm_vec4_copy(points[i], v);
                glm_vec4_copy(points[n - 1 - i], points[i]);
                glm_vec4_copy(v, points[n - 1 - i]);
            }

            pcg_water_point(m, points[i][0], y, points[i][1]);
        }

        ecs_vec_t indices;
        ecs_vec_init_t(NULL, &indices, int, 0);
        if (box_triangulate(points, n, n, &indices)) {
            const int *v = ecs_vec_first(&indices);
            for (int i = 0; i < ecs_vec_count(&indices); i += 3) {
                pcg_water_face(m, v[i], v[i + 1], v[i + 2]);
            }
        }

        ecs_vec_fini_t(NULL, &indices, int);
        ecs_os_free(points);
    }
}

/** Initialize the arrays of a water mesh.
 *
 * @param mesh Water mesh
 */
static void pcg_water_init(
    Mesh3 *mesh)
{
    ecs_vec_init_t(NULL, &mesh->vertices, vec3, 0);
    ecs_vec_init_t(NULL, &mesh->normals, vec3, 0);
    ecs_vec_init_t(NULL, &mesh->uvs, vec2, 0);
    ecs_vec_init_t(NULL, &mesh->indices, uint32_t, 0);
}

/** Release the arrays of a water mesh.
 *
 * @param mesh Water mesh
 */
static void pcg_water_free(
    Mesh3 *mesh)
{
    ecs_vec_fini_t(NULL, &mesh->vertices, vec3);
    ecs_vec_fini_t(NULL, &mesh->normals, vec3);
    ecs_vec_fini_t(NULL, &mesh->uvs, vec2);
    ecs_vec_fini_t(NULL, &mesh->indices, uint32_t);
}

/** Clip a water polygon against an edge.
 *
 * @param input Polygon to clip
 * @param count Number of input vertices
 * @param output Receives the clipped polygon
 * @param axis Projection axis
 * @param edge Coordinate of the clipping edge
 * @param sign Side of the edge to retain
 * @return Number of vertices kept
 */
static int pcg_water_clip(
    vec3 *input,
    int count,
    vec3 *output,
    int axis,
    float edge,
    int sign)
{
    int n = 0;
    for (int i = 0; i < count; i++) {
        float *p = input[i], *q = input[(i + 1) % count];
        float a = (p[axis] - edge) * sign, b = (q[axis] - edge) * sign;
        if (a >= 0) {
            glm_vec3_copy(p, output[n++]);
        }

        if ((a > 0 && b < 0) || (a < 0 && b > 0)) {
            glm_vec3_lerp(p, q, a / (a - b), output[n++]);
        }
    }

    return n;
}

/** Transform water mesh vertices into world space.
 *
 * @param mesh Water mesh
 * @param frame Pose of the water surface
 */
static void pcg_water_world_vertices(
    Mesh3 *mesh,
    pcg_pose_t frame)
{
    vec3 *v = ecs_vec_first(&mesh->vertices);
    for (int i = 0; i < ecs_vec_count(&mesh->vertices); i++) {
        pcg_pose_t p = pcg_transform(frame, (pcg_pose_t){ v[i][0], v[i][1], v[i][2], 0 });
        glm_vec3_copy((vec3){ p.x, p.y, p.z }, v[i]);
    }
}

/** Bounded range of rows in a water mesh */
typedef struct pcg_water_node_t {
    float bounds[4];            /**< Horizontal bounds */
    int begin, end;             /**< First row and exclusive end */
} pcg_water_node_t;

/** Index water triangles by their horizontal bounds.
 *
 * @param mesh Water mesh
 * @param tree Spatial index of the water mesh
 * @param at Node index
 * @param begin First triangle of the range
 * @param end Exclusive end of the triangle range
 */
static void pcg_water_index(
    const Mesh3 *mesh,
    pcg_water_node_t *tree,
    int at,
    int begin,
    int end)
{
    pcg_water_node_t *node = &tree[at];
    node->begin = begin;
    node->end = end;
    float *b = node->bounds;
    if (end - begin <= 48) {
        const vec3 *v = ecs_vec_first(&mesh->vertices);
        const uint32_t *indices = ecs_vec_first(&mesh->indices);
        b[0] = b[1] = FLT_MAX;
        b[2] = b[3] = -FLT_MAX;
        for (int i = begin; i < end; i ++) {
            const float *p = v[indices[i]];
            b[0] = fminf(b[0], p[0]);
            b[1] = fminf(b[1], p[2]);
            b[2] = fmaxf(b[2], p[0]);
            b[3] = fmaxf(b[3], p[2]);
        }
    } else {
        int mid = begin + (end - begin) / 6 * 3;
        pcg_water_index(mesh, tree, at * 2, begin, mid);
        pcg_water_index(mesh, tree, at * 2 + 1, mid, end);
        const float *l = tree[at * 2].bounds, *r = tree[at * 2 + 1].bounds;
        b[0] = fminf(l[0], r[0]);
        b[1] = fminf(l[1], r[1]);
        b[2] = fmaxf(l[2], r[2]);
        b[3] = fmaxf(l[3], r[3]);
    }
}

/** Collect and clip water triangles to the visible tile window.
 *
 * @param mesh Water mesh
 * @param tree Spatial index of the water mesh
 * @param at Node index
 * @param vertices Vertex indices for the clipped mesh
 * @param frame Pose of the water surface
 * @param rect Horizontal rectangle
 * @param result Destination water mesh
 */
static void pcg_water_window(
    const Mesh3 *mesh,
    const pcg_water_node_t *tree,
    int at,
    int *vertices,
    pcg_pose_t frame,
    const float *rect,
    Mesh3 *result)
{
    const vec3 *v = ecs_vec_first(&mesh->vertices);
    const uint32_t *indices = ecs_vec_first(&mesh->indices);
    if (rect[0] >= rect[2] || rect[1] >= rect[3]) {
        goto done;
    }

    int begin = 0, end = ecs_vec_count(&mesh->indices);
    if (tree) {
        const float *b = tree[at].bounds;
        if (b[2] < rect[0] || b[3] < rect[1] || b[0] > rect[2] || b[1] > rect[3]) {
            goto done;
        }

        begin = tree[at].begin;
        end = tree[at].end;
        if (end - begin > 48) {
            pcg_water_window(mesh, tree, at * 2, vertices, frame, rect, result);
            pcg_water_window(mesh, tree, at * 2 + 1, vertices, frame, rect, result);
            goto done;
        }
    }

    for (int j = begin; j < end; j += 3) {
        const float *p = v[indices[j]], *q = v[indices[j + 1]], *r = v[indices[j + 2]];
        if ((p[0] < rect[0] && q[0] < rect[0] && r[0] < rect[0]) ||
            (p[2] < rect[1] && q[2] < rect[1] && r[2] < rect[1]) ||
            (p[0] > rect[2] && q[0] > rect[2] && r[0] > rect[2]) ||
            (p[2] > rect[3] && q[2] > rect[3] && r[2] > rect[3])) {
            continue;
        }

        if (vertices && p[0] >= rect[0] && p[0] <= rect[2] && p[2] >= rect[1] && p[2] <= rect[3] &&
            q[0] >= rect[0] && q[0] <= rect[2] && q[2] >= rect[1] && q[2] <= rect[3] &&
            r[0] >= rect[0] && r[0] <= rect[2] && r[2] >= rect[1] && r[2] <= rect[3])
        {
            int face[3];
            for (int k = 0; k < 3; k ++) {
                uint32_t index = indices[j + k];
                if (vertices[index] < 0) {
                    const float *a = v[index];
                    pcg_pose_t local = pcg_local(frame, (pcg_pose_t){ a[0], a[1], a[2], 0 });
                    vertices[index] = ecs_vec_count(&result->vertices);
                    pcg_water_point(result, local.x, local.y, local.z);
                }

                face[k] = vertices[index];
            }

            pcg_water_face(result, face[0], face[1], face[2]);
            continue;
        }

        vec3 a[8], b[8];
        for (int k = 0; k < 3; k++) {
            ecs_os_memcpy(a[k], v[indices[j + k]], sizeof(vec3));
        }

        int n = pcg_water_clip(a, 3, b, 0, rect[0], 1);
        n = pcg_water_clip(b, n, a, 2, rect[1], 1);
        n = pcg_water_clip(a, n, b, 0, rect[2], -1);
        n = pcg_water_clip(b, n, a, 2, rect[3], -1);
        int at = ecs_vec_count(&result->vertices);
        for (int k = 0; k < n && n >= 3; k++) {
            pcg_pose_t p = pcg_local(frame, (pcg_pose_t){ a[k][0], a[k][1], a[k][2], 0 });
            pcg_water_point(result, p.x, p.y, p.z);
            if (k > 1) {
                pcg_water_face(result, at, at + k - 1, at + k);
            }
        }
    }
done:
    return;
}

ecs_entity_t pcg_water_ground(
    const ecs_world_t *w,
    ecs_entity_t e)
{
    ecs_entity_t result;
    for (; e; e = ecs_get_parent(w, e)) {
        if (ecs_has(w, e, Terrain)) {
            result = e;
            goto done;
        }
    }

    result = 0;
done:
    return result;
}

/** Hash the positions and sizes of visible terrain tiles.
 *
 * @param w The world
 * @param ground Terrain entity
 * @param hash Running hash
 * @return Updated hash
 */
static uint64_t pcg_water_tiles(
    const ecs_world_t *w,
    ecs_entity_t ground,
    uint64_t hash)
{
    if (!ground) {
        goto done;
    }

    int n;
    box_terrain_tile_t *const *tiles = box_terrain_tiles(w, ground, &n);
    for (int i = 0; i < n; i++) {
        const box_terrain_tile_t *tile = tiles[i];
        if (tile->drawn) {
            hash = box_hash_bytes(hash, tile->position, sizeof(tile->position));
            hash = box_hash_bytes(hash, &tile->shape.size, sizeof(float));
        }
    }
done:
    return hash;
}

/** Update the portion of a water mesh covered by loaded terrain.
 *
 * @param w The world
 * @param shape Entity defining the shape
 * @param ground Terrain entity
 * @param water Water settings
 * @param mesh Water mesh
 * @param height Height
 */
static void pcg_water_stream(
    ecs_world_t *w,
    ecs_entity_t shape,
    ecs_entity_t ground,
    const TerrainWater *water,
    Mesh3 *mesh,
    float height)
{
    int n = 0;
    box_terrain_tile_t *const *tiles = ground ? box_terrain_tiles(w, ground, &n) : NULL;
    const Terrain *terrain = ground ? ecs_get(w, ground, Terrain) : NULL;
    if (!terrain || (!n && terrain->extent <= 0 && terrain->extent_z <= 0)) {
        pcg_water_mesh(w, shape, water, mesh, 1, height);
        goto done;
    }

    pcg_pose_t pose = pcg_pose(w, ground), frame = pcg_pose(w, shape);
    float dx = terrain->extent > 0 ? terrain->extent : FLT_MAX;
    float dz = terrain->extent_z > 0 ? terrain->extent_z : dx;
    float bounds[] = { pose.x - dx, pose.z - dz, pose.x + dx, pose.z + dz };
    if (!n) {
        Mesh3 source = { 0 };
        pcg_water_init(&source);
        pcg_water_mesh(w, shape, water, &source, 1, height);
        pcg_water_world_vertices(&source, frame);
        pcg_water_window(&source, NULL, 0, NULL, frame, bounds, mesh);
        pcg_water_free(&source);
        goto done;
    }

    for (int level = 0; level < BOX_TERRAIN_LEVELS; level++) {
        Mesh3 source = { 0 };
        pcg_water_init(&source);
        pcg_water_node_t *tree = NULL;
        int *vertices = NULL;
        bool ready = false;
        for (int i = 0; i < n; i++) {
            const box_terrain_tile_t *tile = tiles[i];
            if (!tile->drawn || tile->shape.level != level) {
                continue;
            }

            if (!ready) {
                pcg_water_mesh(w, shape, water, &source, 1 << level, height);
                pcg_water_world_vertices(&source, frame);
                int count = ecs_vec_count(&source.indices);
                if (count > 48) {
                    int size = ecs_vec_count(&source.vertices);
                    vertices = ecs_os_malloc_n(int, size);
                    ecs_os_memset_n(vertices, 0xff, int, size);
                    int leaves = 1;
                    while (leaves * 48 < count) {
                        leaves *= 2;
                    }

                    tree = ecs_os_malloc_n(pcg_water_node_t, 2 * leaves);
                    pcg_water_index(&source, tree, 1, 0, count);
                }

                ready = true;
            }

            float half = tile->shape.size * 0.5f;
            float x = tile->position[0], z = tile->position[2];
            float rect[] = { fmaxf(bounds[0], x - half), fmaxf(bounds[1], z - half),
                fminf(bounds[2], x + half), fminf(bounds[3], z + half) };
            pcg_water_window(&source, tree, 1, vertices, frame, rect, mesh);
        }

        ecs_os_free(vertices);
        ecs_os_free(tree);
        pcg_water_free(&source);
    }
done:
    return;
}

void pcg_water_update(
    ecs_world_t *w)
{
    ecs_vec_t v = pcg_entities(w, ecs_id(TerrainWater));
    for (int i = 0; i < ecs_vec_count(&v); i++) {
        ecs_entity_t e = *ecs_vec_get_t(&v, ecs_entity_t, i);
        TerrainWater t = *ecs_get(w, e, TerrainWater);
        ecs_entity_t shape = t.shape ? t.shape : e;
        if (!ecs_is_alive(w, shape) || !t.material || !ecs_is_alive(w, t.material)) {
            continue;
        }

        uint64_t hash =
            box_terrain_shape_hash(w, shape, box_hash_bytes(BOX_HASH_SEED, &t, sizeof(t)));
        ecs_entity_t ground = pcg_water_ground(w, e);
        float height = pcg_water_height(w, e, shape, &t);
        hash = box_hash_bytes(hash, &height, sizeof(height));
        hash = pcg_water_tiles(w, ground, hash);
        ecs_entity_t child = pcg_output(w, e, ecs_id(TerrainWater), ecs_id(Mesh3),
        ecs_id(TerrainWater), 0);
        const PcgWaterMesh *old = ecs_get(w, child, PcgWaterMesh);
        bool changed = !old || old->hash != hash;
        ecs_id_t kinds[] = { ecs_id(Rgb), ecs_id(PbrMaterial), ecs_id(Water), ecs_id(WaterWaves),
            ecs_id(WaterCaustics), ecs_id(PbrTextures) };
        for (size_t k = 0; k < sizeof(kinds) / sizeof(*kinds); k++) {
            const void *src = ecs_get_id(w, t.material, kinds[k]);
            const void *dst = ecs_get_id(w, child, kinds[k]);
            int size = ecs_get_type_info(w, kinds[k])->size;
            if (src && (!dst || memcmp(src, dst, size))) {
                ecs_set_id(w, child, kinds[k], size, src);
            } else if (!src && dst) {
                ecs_remove_id(w, child, kinds[k]);
            }
        }

        pcg_position(w, child, pcg_local(pcg_pose(w, e), pcg_pose(w, shape)));
        if (changed) {
            Mesh3 mesh = { 0 };
            pcg_water_init(&mesh);
            pcg_water_stream(w, shape, ground, &t, &mesh, height);
            if (ecs_vec_count(&mesh.indices)) {
                ecs_set_ptr(w, child, Mesh3, &mesh);
            } else {
                ecs_remove(w, child, Mesh3);
            }

            pcg_water_free(&mesh);
            ecs_set(w, child, PcgWaterMesh, { hash });
        }
    }

    ecs_vec_fini_t(NULL, &v, ecs_entity_t);
}
