/**
 * @file geometry/primitives.c
 * @brief Generate shells, rocks, foliage, cloth and masonry courses.
 */

#include "shape2d.h"
#include "paths.h"
#include <math.h>

/** Append a colored triangle or quad with a flat normal.
 *
 * @param m Mesh data
 * @param a First vertex
 * @param b Second vertex
 * @param c Third vertex
 * @param d Fourth vertex
 * @param color Face color
 */
static void primitive_face(
    box_mesh_t *m,
    vec3 a,
    vec3 b,
    vec3 c,
    vec3 d,
    rgb color)
{
    vec3 u, v, n;
    glm_vec3_sub(b, a, u);
    glm_vec3_sub(c, a, v);
    glm_vec3_cross(u, v, n);
    if (glm_vec3_norm2(n) < 1e-15f) {
        goto done;
    }

    glm_vec3_normalize(n);
    int capacity = m->vertex_capacity;
    int start = m->vertex_count;
    box_mesh_vertex(m, a, n, 0, 0);
    box_mesh_vertex(m, b, n, 1, 0);
    box_mesh_vertex(m, c, n, 1, 1);
    if (d) {
        box_mesh_vertex(m, d, n, 0, 1);
    }

    if (color.r || color.g || color.b) {
        if (!m->colors || capacity != m->vertex_capacity) {
            m->colors = ecs_os_realloc_n(m->colors, rgba, m->vertex_capacity);
        }

        for (int i = start; i < m->vertex_count; i++) {
            m->colors[i] = (rgba){ color.r, color.g, color.b, 255 };
            box_mesh_vertex_data(m, i,
                (vec4){ color.r / 255.f, color.g / 255.f, color.b / 255.f, 1 }, GLM_VEC4_ZERO);
        }
    }

    box_mesh_triangle(m, start, start + 1, start + 2);
    if (d) {
        box_mesh_triangle(m, start, start + 2, start + 3);
    }
done:
    return;
}

/** Compute a cache key for a procedural primitive.
 *
 * @param in Input shape and generation settings
 * @param key Mesh key
 */
static void primitive_key(
    const box_shape_input_t *in,
    box_shape_key_t *key)
{
    ecs_entity_t t = *(ecs_entity_t *)in->ctx;
    uint64_t h = BOX_HASH_SEED;
    if (t == ecs_id(Shell)) {
        const Shell *s = in->value;
        h = box_hash_bytes(
            h, ecs_vec_first(&s->footprint), ecs_vec_count(&s->footprint) * sizeof(PlanPoint));
        h = box_hash_bytes(h, &s->round, offsetof(Shell, roof) - offsetof(Shell, round));
        const Roof *r =
            s->roof && ecs_is_alive(in->world, s->roof) ? ecs_get(in->world, s->roof, Roof) : NULL;
        if (r) {
            h = box_hash_bytes(h, &r->round, sizeof(*r) - offsetof(Roof, round));
            h = box_hash_bytes(
                h, ecs_vec_first(&r->footprint), ecs_vec_count(&r->footprint) * sizeof(PlanPoint));
        }
    } else {
        h = box_hash_bytes(h, in->value, ecs_get_type_info(in->world, t)->size);
    }

    memcpy(key->i, &h, sizeof(h));
    if (t == ecs_id(Cloth)) {
        const Cloth *c = in->value;
        int columns = c->columns > 0 ? glm_min(c->columns, 256) : 10;
        int rows = c->rows > 0 ? glm_min(c->rows, 256) : 8;
        key->i[2] = box_shape_lod_count(columns, 4, in->level);
        key->i[3] = box_shape_lod_count(rows, 2, in->level);
        if (c->point && !(columns & 1)) {
            key->i[2] += key->i[2] & 1;
        }
    }
}

/** Generate the walls and rim of a shell.
 *
 * @param in Input shape and generation settings
 * @param key Mesh key
 * @param m Mesh data
 */
static void primitive_shell(
    const box_shape_input_t *in,
    const box_shape_key_t *key,
    box_mesh_t *m)
{
    const Shell *s = in->value;
    const PlanPoint *fp = ecs_vec_first(&s->footprint);
    int count = ecs_vec_count(&s->footprint);
    (void)key;
    if (count < 3 || !s->height) {
        goto done;
    }

    const Roof *roof =
        s->roof && ecs_is_alive(in->world, s->roof) ? ecs_get(in->world, s->roof, Roof) : NULL;
    float rx = 0, rz = 0;
    for (int i = 0; i < count; i++) {
        rx = fmaxf(rx, fabsf(fp[i].x));
        rz = fmaxf(rz, fabsf(fp[i].z));
    }

    int n = s->round ? (s->segments >= 3 ? glm_min(s->segments, 512) : 24) : count;
    vec4 *ring = ecs_os_malloc_n(vec4, n);
    float area = 0;
    for (int i = 0; i < n; i++) {
        float a = i * 2 * GLM_PI / n;
        ring[i][0] = s->round ? rx * sinf(a) : fp[i].x;
        ring[i][1] = s->round ? rz * cosf(a) : fp[i].z;
        ring[i][2] = ring[i][3] = 0;
    }

    for (int i = 0; i < n; i++) {
        int j = (i + 1) % n;
        area += ring[i][0] * ring[j][1] - ring[j][0] * ring[i][1];
    }

    bool solid = s->thickness >= fminf(rx, rz);
    for (int i = 0; i < n; i++) {
        int j = (i + 1) % n;
        float *a = ring[area > 0 ? j : i], *b = ring[area > 0 ? i : j];
        float dx = b[0] - a[0], dz = b[1] - a[1], len = hypotf(dx, dz);
        if (len < 1e-6f) {
            continue;
        }

        float ox = dz * s->thickness / len, oz = -dx * s->thickness / len;
        RoofEdge edge = { 0 };
        if (roof && !s->round) {
            box_roof_edge(roof, i, &edge);
        }

        float cuts[] = { 0, edge.peak_from / len, edge.peak_to / len, 1 };
        int steps = roof && !s->round && (roof->sag || roof->flare) ? 8 : 1;
        for (int k = 0; k < 3 * steps; k++) {
            int part = k / steps;
            float interval = (cuts[part + 1] - cuts[part]) / steps;
            float u = cuts[part] + (k % steps) * interval, v = u + interval;
            if (v - u < 1e-6f) {
                continue;
            }

            float x = a[0] + u * dx, z = a[1] + u * dz, X = a[0] + v * dx, Z = a[1] + v * dz;
            float y = s->height + (roof && !s->round ? box_roof_height(roof, x, z) : 0);
            float Y = s->height + (roof && !s->round ? box_roof_height(roof, X, Z) : 0);
            primitive_face(m, (vec3){ x, 0, z }, (vec3){ X, 0, Z }, (vec3){ X, Y, Z },
                (vec3){ x, y, z }, (rgb){ 0 });
            if (s->thickness > 0 && !solid) {
                primitive_face(m, (vec3){ X + ox, 0, Z + oz }, (vec3){ x + ox, 0, z + oz },
                    (vec3){ x + ox, y, z + oz }, (vec3){ X + ox, Y, Z + oz }, (rgb){ 0 });
                primitive_face(m, (vec3){ x, y, z }, (vec3){ X, Y, Z }, (vec3){ X + ox, Y, Z + oz },
                    (vec3){ x + ox, y, z + oz }, (rgb){ 0 });
            }
        }
    }

    if (solid) {
        if (area < 0) {
            for (int i = 0; i < n / 2; i++) {
                vec4 tmp;
                glm_vec4_copy(ring[i], tmp);
                glm_vec4_copy(ring[n - i - 1], ring[i]);
                glm_vec4_copy(tmp, ring[n - i - 1]);
            }
        }

        ecs_vec_t tris;
        ecs_vec_init_t(NULL, &tris, int, 0);
        if (box_triangulate(ring, n, n, &tris)) {
            const int *ix = ecs_vec_first(&tris);
            for (int side = 0; side < 2; side++) {
                int start = m->vertex_count;
                for (int k = 0; k < n; k++) {
                    box_mesh_vertex(m, (vec3){ ring[k][0], side * s->height, ring[k][1] },
                        (vec3){ 0, side ? 1 : -1, 0 }, ring[k][0], ring[k][1]);
                }

                for (int k = 0; k < ecs_vec_count(&tris); k += 3) {
                    box_mesh_triangle(
                        m, start + ix[k], start + ix[k + 1 + side], start + ix[k + 2 - side]);
                }
            }
        }

        ecs_vec_fini_t(NULL, &tris, int);
    }

    ecs_os_free(ring);
done:
    return;
}

float box_primitive_rand(
    int seed,
    int i)
{
    uint32_t h = (uint32_t)seed * 747796405u + (uint32_t)i * 2891336453u;
    h = ((h >> ((h >> 28) + 4)) ^ h) * 277803737u;

    return (float)((h >> 22) ^ h) / 4294967296.f;
}

/** Generate a seeded ring of stone faces.
 *
 * @param in Input shape and generation settings
 * @param key Mesh key
 * @param m Mesh data
 */
static void primitive_rock(
    const box_shape_input_t *in,
    const box_shape_key_t *key,
    box_mesh_t *m)
{
    const Rock *r = in->value;
    int n = r->sides > 2 ? glm_min(128, r->sides) : 7;
    (void)key;
    vec3 a = { 0 }, b = { 0 };
    for (int i = 0; i <= n; i++) {
        int j = i % n;
        float angle = (j + box_primitive_rand(r->seed, j) * 0.35f) * 2 * GLM_PI / n;
        float rad = r->radius * (0.8f + 0.3f * box_primitive_rand(r->seed, j + n));
        float h = r->height * (1 - r->drop * box_primitive_rand(r->seed, j + 2 * n));
        vec3 c = { rad * sinf(angle), -r->height * r->drop, rad * cosf(angle) };
        vec3 d = { c[0] * 0.73f, h, c[2] * 0.73f };
        if (i) {
            primitive_face(m, a, c, d, b, r->color);
            primitive_face(m, b, d, (vec3){ 0, r->height, 0 }, NULL, r->color);
            primitive_face(m, c, a, (vec3){ 0, c[1], 0 }, NULL, r->color);
        }

        glm_vec3_copy(c, a);
        glm_vec3_copy(d, b);
    }
}

/** Build a branch between two points.
 *
 * @param m Mesh data
 * @param a Start of the branch
 * @param b End of the branch
 * @param r Branch radius
 * @param color Face color
 */
static void primitive_branch(
    box_mesh_t *m,
    vec3 a,
    vec3 b,
    float r,
    rgb color)
{
    for (int j = 0; j < 7; j++) {
        float t = j * 2 * GLM_PI / 7, u = (j + 1) * 2 * GLM_PI / 7;
        vec3 p = { r * sinf(t), 0, r * cosf(t) }, q = { r * sinf(u), 0, r * cosf(u) };
        vec3 x, y, z, v;
        glm_vec3_add(a, p, x);
        glm_vec3_add(a, q, y);
        glm_vec3_scale(p, 0.46f, p);
        glm_vec3_scale(q, 0.46f, q);
        glm_vec3_add(b, p, v);
        glm_vec3_add(b, q, z);
        primitive_face(m, x, y, z, v, color);
    }
}

/** Sample the deterministic sequence used for leaf placement.
 *
 * @param i Sample index
 * @param j Second sample index
 * @return Pseudorandom fraction
 */
static float primitive_leaf_rand(
    int i,
    int j)
{
    double v = sin(i * 127.1 + j * 311.7) * 43758.5453123;

    return (float)(v - floor(v));
}

/** Build a trunk, branches and clusters of leaves.
 *
 * @param in Input shape and generation settings
 * @param key Mesh key
 * @param m Mesh data
 */
static void primitive_foliage(
    const box_shape_input_t *in,
    const box_shape_key_t *key,
    box_mesh_t *m)
{
    const Foliage *f = in->value;
    int n = glm_clamp(f->lobes, 1, 64);
    float r = f->radius, h = f->trunk;
    vec3 crown = { 0, h, 0 };
    (void)key;
    if (r <= 0) {
        goto done;
    }

    if (h > 0) {
        primitive_branch(m, (vec3){ 0 }, crown, f->trunk_radius, f->wood);
    }

    for (int i = 0; i < n; i++) {
        float a = i * 2.39996f + f->seed, level = (float)i / n;
        float radius = r * (0.49f + 0.27f * primitive_leaf_rand(f->seed, i));
        float reach = (0.6f - 0.42f * level) * r;
        vec3 center = { reach * cosf(a), h + r * (level - 0.51f) * 1.08f, reach * sinf(a) };
        if (h > 0) {
            primitive_branch(m, (vec3){ 0, h * 0.6f, 0 }, center, radius * 0.06f, f->wood);
        }

        int count = glm_clamp(radius * radius * f->density, 40, 560);
        for (int j = 0; j < count; j++) {
            int k = (int)((uint32_t)f->seed + i * 31 + j);
            float y = 2 * (j + 0.5f) / count - 1, xz = sqrtf(1 - y * y);
            float angle = j * 2.39996f + i, c = cosf(angle), s = sinf(angle);
            vec3 normal = { c * xz, y, s * xz }, p, smooth;
            glm_vec3_scale(normal, radius * (0.78f + 0.22f * primitive_leaf_rand(j, k)), p);
            glm_vec3_add(p, center, p);
            float tilt = primitive_leaf_rand(f->seed, k);
            float bend = primitive_leaf_rand(k, f->seed) - 0.5f;
            vec3 u = { -s, tilt - 0.5f, c };
            vec3 v = { normal[0] - s * bend, y + 0.58f, normal[2] + c * bend };
            glm_vec3_scale_as(u, radius * f->leaf[0] * (0.7f + 0.5f * tilt), u);
            glm_vec3_scale_as(v, radius * f->leaf[1], v);
            vec3 start, end, left, right, a1, a2, b1, b2;
            glm_vec3_scale(v, -0.54f, start);
            glm_vec3_add(start, p, start);
            glm_vec3_add(p, v, end);
            glm_vec3_sub(p, u, left);
            glm_vec3_add(p, u, right);
            glm_vec3_lerp(right, start, 0.24f, a1);
            glm_vec3_lerp(right, end, 0.42f, a2);
            glm_vec3_lerp(left, start, 0.24f, b1);
            glm_vec3_lerp(left, end, 0.42f, b2);
            rgb color = primitive_leaf_rand(k, 1) < f->accent_chance ? f->accent : f->leaves;
            float shade = 0.78f + 0.29f * level + 0.24f * primitive_leaf_rand(k, i);
            color.r = glm_min(255, color.r * shade);
            color.g = glm_min(255, color.g * shade);
            color.b = glm_min(255, color.b * shade);
            int first = m->vertex_count;
            primitive_face(m, start, a1, a2, end, color);
            primitive_face(m, start, end, b2, b1, color);
            glm_vec3_sub(p, crown, smooth);
            glm_vec3_scale(smooth, 0.75f / r, smooth);
            glm_vec3_add(smooth, normal, smooth);
            smooth[1] += 0.35f;
            glm_vec3_normalize(smooth);
            for (int t = first; t < m->vertex_count; t++) {
                glm_vec3_copy(smooth, m->vertices[t].normal);
            }
        }
    }
done:
    return;
}

/** Generate the tessellated cloth surface.
 *
 * @param in Input shape and generation settings
 * @param key Mesh key
 * @param m Mesh data
 */
static void primitive_cloth(
    const box_shape_input_t *in,
    const box_shape_key_t *key,
    box_mesh_t *m)
{
    const Cloth *c = in->value;
    int n = key->i[2];
    int rows = key->i[3];
    for (int side = 0; side < 2; side++) {
        int start = m->vertex_count;
        for (int j = 0; j <= rows; j++) {
            float v = (float)j / rows;
            for (int i = 0; i <= n; i++) {
                float u = (float)i / n;
                float hem = c->height + c->point * (1 - fabsf(2 * u - 1));
                float phase = 7 * u + 4 * v + c->seed;
                vec3 point = {(u - 0.5f) * c->width, -v * hem,
                    c->fold * sinf(GLM_PI * u) + c->wave * v * sinf(phase)};
                vec3 du = {c->width, -2 * v * c->point * ((u < 0.5f) - (u > 0.5f)),
                    c->fold * GLM_PI * cosf(GLM_PI * u) + 7 * c->wave * v * cosf(phase)};
                vec3 dv = {0, -hem, c->wave * (sinf(phase) + 4 * v * cosf(phase))};
                vec3 normal;
                glm_vec3_crossn(dv, du, normal);
                if (side) {
                    glm_vec3_negate(normal);
                }

                int index = box_mesh_vertex(m, point, normal, u, v);
                if (c->wind) {
                    vec4 data, parent, ancestors;
                    box_wind_sway_vertex(data, parent, ancestors, (vec3){0}, 0, v, NULL, NULL);
                    box_mesh_vertex_data(m, index, data, GLM_VEC4_ZERO);
                }

                if (i && j) {
                    int d = start + j * (n + 1) + i;
                    int a = d - n - 2;
                    int b = side ? a + 1 : d - 1;
                    int cidx = side ? d - 1 : a + 1;
                    box_mesh_triangle(m, a, b, d);
                    box_mesh_triangle(m, a, d, cidx);
                }
            }
        }
    }
}

void box_primitive_import(
    ecs_world_t *w)
{
#define PRIMITIVE(T, fn) box_shape_register(w,&(box_shape_desc_t){.component=ecs_id(T), \
    .key=primitive_key,.generate=fn,.ctx=&ecs_id(T)})
    PRIMITIVE(Shell, primitive_shell);
    PRIMITIVE(Rock, primitive_rock);
    box_shape_register(w, &(box_shape_desc_t){.component = ecs_id(Cloth),
        .key = primitive_key, .generate = primitive_cloth, .ctx = &ecs_id(Cloth),
        .lod = true, .lod_pixels = 64.0f});
    PRIMITIVE(Foliage, primitive_foliage);
#undef PRIMITIVE
}

/** Section of a wall or curved surface covered by masonry */
typedef struct course_span_t {
    const Courses *c;           /**< Masonry settings */
    const box_surface_data_t *sweep; /**< Surface followed by swept courses */
    const Roof *roof;           /**< Roof that limits the gable, if any */
    float corner[3];            /**< Coordinates of the reference corner */
    float length, height, rx, rz; /**< Face dimensions and radii of a curved span */
    vec3 start, along;          /**< Start and direction of the course */
    int side;                   /**< Side of the supporting shape */
    bool reversed;              /**< Whether the span runs backwards */
} course_span_t;

/** Local frame of a masonry course at a point on its span */
typedef struct course_section_t {
    vec3 foot, up, normal;      /**< Base point, vertical axis and outward normal */
    float height, depth;        /**< Local height and depth */
} course_section_t;

/** Blend masonry colors and apply the shade of a stone.
 *
 * @param a Stone color
 * @param b Infill color
 * @param mix Interpolation factor
 * @param shade Brightness multiplier
 * @return Shaded color
 */
static rgb course_tint(
    rgb a,
    rgb b,
    float mix,
    float shade)
{
    return (rgb){glm_clamp((a.r + (b.r - a.r) * mix) * shade, 1, 255),
                 glm_clamp((a.g + (b.g - a.g) * mix) * shade, 1, 255),
                 glm_clamp((a.b + (b.b - a.b) * mix) * shade, 1, 255)};
}

/** Sample the wall frame along a course.
 *
 * @param span Span of the supporting surface
 * @param at Distance along the course
 * @return Cross section at the requested distance
 */
static course_section_t course_section(
    const course_span_t *span,
    float at)
{
    course_section_t s = {.height = span->height, .up = {0, 1, 0}};
    if (span->sweep) {
        const box_surface_data_t *d = span->sweep;
        float distance = glm_clamp(at, 0, span->length);
        float v = box_surface_sweep_parameter(d, distance / span->length);
        vec3 corners[3], n;
        for (int i = 0; i < 3; i++) {
            box_surface_point(d, 0, span->corner[i], v, corners[i], n);
        }

        glm_vec3_center(corners[0], corners[1], s.foot);
        glm_vec3_sub(corners[0], corners[1], s.normal);
        glm_vec3_sub(corners[2], corners[0], s.up);
        s.depth = glm_vec3_norm(s.normal) * 0.5f;
        s.height = glm_vec3_norm(s.up);
        glm_vec3_normalize(s.normal);
        glm_vec3_normalize(s.up);
        if (at != distance) {
            vec3 along;
            glm_vec3_cross(s.up, s.normal, along);
            glm_vec3_muladds(along, at - distance, s.foot);
        }
    } else if (span->rx) {
        float angle = at * 2 * GLM_PI / span->length;
        float x = sinf(angle), z = cosf(angle);
        s.foot[0] = span->rx * x;
        s.foot[2] = span->rz * z;
        s.normal[0] = span->rz * x;
        s.normal[2] = span->rx * z;
        glm_vec3_normalize(s.normal);
    } else {
        for (int i = 0; i < 3; i++) {
            s.foot[i] = span->start[i] + span->along[i] * at;
        }

        s.normal[0] = -span->along[2];
        s.normal[2] = span->along[0];
    }

    return s;
}

/** Project a point in the local wall section into mesh coordinates.
 *
 * @param s Local frame of the course
 * @param y Vertical coordinate
 * @param depth Distance along the surface normal
 * @param p Receives the point on the course
 */
static void course_point(
    course_section_t *s,
    float y,
    float depth,
    vec3 p)
{
    glm_vec3_copy(s->foot, p);
    glm_vec3_muladds(s->up, y, p);
    glm_vec3_muladds(s->normal, depth, p);
}

/** Emit one block with its beveled rim.
 *
 * @param m Mesh data
 * @param span Span of the supporting surface
 * @param left Start of the stone along the course
 * @param right End of the stone along the course
 * @param bottom Bottom of the stone
 * @param top Top of the stone
 * @param seed Random seed
 * @param color Face color
 */
static void course_block(
    box_mesh_t *m,
    const course_span_t *span,
    float left,
    float right,
    float bottom,
    float top,
    int seed,
    rgb color)
{
    const Courses *c = span->c;
    float relief = fmaxf(c->relief, c->bevel);
    float offset = relief * (0.37f + box_primitive_rand(seed, 1) * (span->sweep ? 0.45f : 0.81f));
    float bevel = c->bevel * (span->sweep ? 1 : 0.5f + 0.6f * box_primitive_rand(seed, 2));
    float half_gap = c->joint * 0.5f;
    left += half_gap;
    right -= half_gap;
    if (right - left < 0.01f) {
        goto done;
    }

    course_section_t end[] = {course_section(span, left), course_section(span, right)};
    if (span->rx) {
        course_section_t mid = course_section(span, (left + right) * 0.5f);
        for (int i = 0; i < 2; i++) {
            vec3 delta;
            glm_vec3_sub(mid.foot, end[i].foot, delta);
            float lift = glm_vec3_dot(delta, mid.normal);
            glm_vec3_muladds(mid.normal, lift, end[i].foot);
            glm_vec3_copy(mid.normal, end[i].normal);
            end[i].depth = -lift;
        }
    }

    float low = bottom + half_gap;
    float high[2];
    float b = fminf(bevel, fminf((right - left) * 0.23f, offset * 0.75f));
    for (int i = 0; i < 2; i++) {
        float h = end[i].height;
        if (span->roof && top >= span->height - fabsf(span->roof->sag) -
                                     (offset + c->length) * fabsf(tanf(span->roof->pitch))) {
            vec3 p;
            course_point(&end[i], 0, offset, p);
            h += box_roof_height(span->roof, p[0], p[2]);
        }

        high[i] = fminf(top, h) - half_gap;
        if (span->sweep && top == span->height) {
            high[i] = h + (bottom == 0 ? offset : -half_gap);
        }
    }

    for (int i = 0; i < 2; i++) {
        if (high[i] < low + 0.005f) {
            if (!span->sweep || high[1 - i] <= low + 0.01f) {
                goto done;
            }

            float fraction = (low + 0.005f - high[i]) / (high[1 - i] - high[i]);
            float at = i ? right - fraction * (right - left) : left + fraction * (right - left);
            end[i] = course_section(span, at);
            high[i] = low + 0.005f;
        }

        b = fminf(b, 0.4f * (high[i] - low));
    }

    vec3 rim[2][4], face[4];
    rgb edge = course_tint(color, color, 0, span->sweep ? 1 : 1.04f);
    rgb side = course_tint(color, color, 0, 0.92f);
    for (int k = 0; k < 2; k++) {
        int sign = k ? -1 : 1;
        for (int j = 0; j < 4; j++) {
            int i = j == 1 || j == 2;
            float y = j < 2 ? low : high[i];
            float d = (span->sweep ? end[i].depth : 0) + offset;
            if (k && !span->sweep) {
                course_point(&end[i], y, end[i].depth - 0.002f, rim[k][j]);
                continue;
            }

            course_point(&end[i], y, sign * (d - b), rim[k][j]);
            course_point(&end[i], y + (j < 2 ? b : -b), sign * d, face[j]);
        }

        if (k && !span->sweep) {
            break;
        }

        if (b > 0) {
            float f = b / (right - left);
            for (int i = 0; i < 4; i += 2) {
                vec3 delta;
                glm_vec3_sub(face[i + 1], face[i], delta);
                glm_vec3_muladds(delta, f, face[i]);
                glm_vec3_muladds(delta, -f, face[i + 1]);
            }

            for (int i = 0; i < 4; i++) {
                int j = (i + sign + 4) % 4;
                primitive_face(m, face[i], rim[k][i], rim[k][j], face[j], edge);
            }
        }

        primitive_face(m, face[0], face[2 - sign], face[2], face[2 + sign], color);
    }

    for (int i = 0; i < 4; i++) {
        int j = (i + 1) % 4;
        primitive_face(m, rim[0][i], rim[1][i], rim[1][j], rim[0][j], side);
    }
done:
    return;
}

/** Build the irregular outline and faces of a fieldstone.
 *
 * @param m Mesh data
 * @param span Span of the supporting surface
 * @param left Start of the stone along the course
 * @param right End of the stone along the course
 * @param bottom Bottom of the stone
 * @param top Top of the stone
 * @param seed Random seed
 * @param color Face color
 */
static void course_fieldstone(
    box_mesh_t *m,
    const course_span_t *span,
    float left,
    float right,
    float bottom,
    float top,
    int seed,
    rgb color)
{
    const Courses *c = span->c;
    float cap = top == span->height && !span->roof
                    ? c->relief * (0.55f + 1.4f * box_primitive_rand(seed, 1))
                    : 0;
    float relief = fmaxf(c->bevel, c->relief) * (0.5f + 0.82f * box_primitive_rand(seed, 2));
    float width = right - left - c->joint;
    vec3 ring[3][8];
    for (int i = 0; i < 4; i++) {
        int x = i == 0 || i == 3 ? 1 : -1;
        int z = i < 2 ? 1 : -1;
        float cut = glm_clamp(c->bevel / (top - bottom) *
                                  (1 + c->jitter * (box_primitive_rand(seed, i + 3) * 2 - 1)),
                              0.02f, 0.35f);
        for (int j = 0; j < 2; j++) {
            bool side = (x == z) == (j == 0);
            float u = x * width * (side ? 0.5f : 0.5f - cut);
            course_section_t s = course_section(span, (left + right) * 0.5f + u);
            float d = z * (s.depth + relief) * (side ? 1 - cut * 2 : 1);
            float scale = s.height / span->height;
            float y = bottom * scale + c->joint * 0.5f;
            float h = (top - bottom) * scale - c->joint + cap;
            if (!span->sweep && z < 0) {
                d = -0.002f;
            }

            if (span->roof) {
                vec3 p;
                course_point(&s, 0, d, p);
                h = fminf(h, span->height + box_roof_height(span->roof, p[0], p[2]) - y);
            }

            if (h < 0.005f) {
                goto done;
            }

            int k = i * 2 + j;
            course_point(&s, y, d * 0.95f, ring[0][k]);
            course_point(&s, y + h - fminf(h * 0.35f, c->bevel * 1.35f), d, ring[1][k]);
            course_point(&s, y + h, d * 0.86f, ring[2][k]);
        }
    }

    rgb bevel = course_tint(color, color, 0, 1.06f);
    for (int i = 0; i < 8; i++) {
        int j = (i + 1) % 8;
        primitive_face(m, ring[0][j], ring[0][i], ring[1][i], ring[1][j], color);
        primitive_face(m, ring[1][j], ring[1][i], ring[2][i], ring[2][j], bevel);
        if (i > 0 && i < 7) {
            primitive_face(m, ring[2][0], ring[2][j], ring[2][i], NULL, color);
            primitive_face(m, ring[0][0], ring[0][i], ring[0][j], NULL, color);
        }
    }
done:
    return;
}

/** Clip a masonry course to a gable.
 *
 * @param span Span of the supporting surface
 * @param outside Outer limit of the span
 * @param peak Position of the roof peak
 * @param rise Height above the spring line
 * @return Height limit at the edge
 */
static float course_gable_limit(
    const course_span_t *span,
    float outside,
    float peak,
    float rise)
{
    for (int i = 0; i < 10; i++) {
        float at = (outside + peak) * 0.5f;
        float x = span->start[0] + span->along[0] * at;
        float z = span->start[2] + span->along[2] * at;
        if (box_roof_height(span->roof, x, z) > rise) {
            peak = at;
        } else {
            outside = at;
        }
    }

    return peak;
}

/** Fill a wall span with staggered rows of masonry.
 *
 * @param m Mesh data
 * @param span Span of the supporting surface
 */
static void course_rows(
    box_mesh_t *m,
    course_span_t *span)
{
    const Courses *c = span->c;
    bool rubble = c->pattern == CoursesRubble;
    bool brick = c->pattern == CoursesBrick;
    float jitter = glm_clamp(c->jitter, 0, rubble ? 0.9f : 0.6f);
    float course_jitter = brick ? 0 : jitter;
    float h = span->height;
    if (span->length < 0.01f || h < 0.01f) {
        goto done;
    }

    int rows = glm_clamp(rubble ? ceilf(h / c->height) : roundf(h / c->height), 1, 256);
    RoofEdge edge = {0};
    if (span->roof && !span->rx && span->roof->form == RoofGable) {
        box_roof_edge(span->roof, span->side, &edge);
    }

    int extra = edge.gable ? glm_clamp(ceilf(edge.peak / c->height), 0, 256) : 0;
    float peak = (edge.peak_from + edge.peak_to) * 0.5f;
    if (span->reversed) {
        peak = span->length - peak;
    }

    float bottom = 0;
    for (int i = 0; i < rows + extra; i++) {
        int seed = (int)((uint32_t)c->seed * 31u + i * 37u);
        float top = h;
        float limits[] = {-FLT_MAX, FLT_MAX};
        if (i >= rows) {
            float rise = bottom - h + c->joint + 0.02f;
            limits[0] = course_gable_limit(span, 0, peak, rise);
            limits[1] = course_gable_limit(span, span->length, peak, rise);
            top = bottom + c->height;
        } else if (i < rows - 1) {
            float shift = (box_primitive_rand(seed, 0) - 0.5f) * course_jitter;
            top = h * (i + 1 + shift * (rubble ? 0.32f : 1.5f)) / rows;
        }

        seed = (int)((uint32_t)seed + span->side * 1009u);
        float scale = course_jitter * (box_primitive_rand(seed, 14) - 0.5f);
        float length = c->length * (1 + scale * (rubble ? 0.3f : 2));
        int count = glm_clamp(roundf(span->length / length), span->rx ? 5 : 1, 2048);
        float step = span->length / count;
        bool stagger = (i % 2) && !rubble;
        float origin = span->rx && stagger ? -0.5f * step : 0;
        float left = origin;
        int n = count + (stagger && !span->rx);
        for (int j = 0; j < n; j++) {
            int stone = (int)((uint32_t)seed * 4099u + j);
            float shift = (box_primitive_rand(stone, 0) - 0.5f) *
                (brick ? fminf(jitter, 0.1f) : jitter);
            float right =
                j == n - 1 ? span->length + origin
                           : (j + 1 - (stagger ? 0.5f : 0) + shift * (rubble ? 1.0f : 1.5f)) * step;
            bool corner = !span->rx && !span->sweep && (!j || j == n - 1);
            if (m->vertex_count >= 2000000) {
                goto done;
            }

            if (right - left > c->joint &&
                (corner || c->keep <= 0 || box_primitive_rand(stone, 7) <= c->keep)) {
                float mix = box_primitive_rand(stone, 8) * 0.48f;
                float shade = 1 + (box_primitive_rand(stone, 9) - 0.5f) *
                    c->shade * (span->sweep ? 1 : 1.35f);
                if (rubble) {
                    shade *= 0.92f;
                }

                rgb color = course_tint(c->stone, c->infill, mix, shade);
                float overhang = corner ? c->relief * 0.45f : 0;
                if (span->sweep && (!j || j == n - 1)) {
                    overhang = c->joint * 0.5f +
                        c->relief * (0.18f + 0.32f * box_primitive_rand(stone, 10));
                }

                float a = fmaxf(left - (!j ? overhang : 0), limits[0]);
                float b = fminf(right + (j == n - 1 ? overhang : 0), limits[1]);
                if (b - a <= c->joint) {
                    left = right;
                    continue;
                }

                if (rubble) {
                    course_fieldstone(m, span, a, b, bottom, top, stone, color);
                } else {
                    course_block(m, span, a, b, bottom, top, stone, color);
                }
            }

            left = right;
        }

        bottom = top;
    }
done:
    return;
}

/** Initialize a course span from a resolved sweep.
 *
 * @param span Span of the supporting surface
 * @param d Surface parameters
 * @return Whether the sweep can carry courses
 */
static bool course_sweep(
    course_span_t *span,
    const box_surface_data_t *d)
{
    bool result = false;
    if (d->p[5][1] != 4 || d->p[5][2] != 4 || !d->p[4][3]) {
        goto done;
    }

    const vec4 *profile = d->assets + (int)d->p[5][0] - 24;
    const float *bounds = d->p[6];
    int found = 0;
    for (int i = 0; i < 4; i++) {
        int corner = (profile[i][0] == bounds[1]) + (profile[i][1] == bounds[2]) * 2;
        if (profile[i][0] != bounds[corner & 1] || profile[i][1] != bounds[3 - (corner >> 1)]) {
            goto done;
        }

        found |= 1 << corner;
        if (corner < 3) {
            span->corner[corner] = 0.25f * i;
        }
    }

    if (found != 15) {
        goto done;
    }

    span->sweep = d;
    span->length = d->p[9][2];
    int sections = (int)d->p[8][2];
    float h = d->p[2][1];
    if (sections) {
        h = 0;
        for (int i = 0; i <= (int)d->p[4][1]; i++) {
            h = fmaxf(h, d->assets[sections - 24 + i][1]);
        }
    }

    span->height = h * (bounds[3] - bounds[2]);
    result = true;
done:
    return result;
}

void box_mesh_courses(
    const box_shape_input_t *in,
    ecs_entity_t component,
    const Courses *courses,
    box_mesh_t *m)
{
    Courses c = *courses;
    if (!c.stone.r && !c.stone.g && !c.stone.b) {
        goto done;
    }

    if (!c.infill.r && !c.infill.g && !c.infill.b) {
        c.infill = c.stone;
    }

    c.bevel = fmaxf(0, c.bevel);
    c.joint = fmaxf(0, c.joint);
    course_span_t span = {.c = &c};
    const Shell *shell = component == ecs_id(Shell) ? in->value : NULL;
    const Box *box = component == ecs_id(Box) ? in->value : NULL;
    if (component == ecs_id(Sweep) && !course_sweep(&span, in->surface)) {
        goto done;
    }

    if (box && (box->x <= 0 || box->y <= 0 || box->z <= 0)) {
        goto done;
    }

    int base = m->vertex_count;
    if (span.sweep) {
        course_rows(m, &span);
    } else {
        span.height = shell ? shell->height : box->y;
        if (shell && shell->roof && ecs_is_alive(in->world, shell->roof)) {
            span.roof = ecs_get(in->world, shell->roof, Roof);
        }

        float x = box ? box->x * 0.5f : 0, z = box ? box->z * 0.5f : 0;
        PlanPoint rect[] = {{-x, z}, {x, z}, {x, -z}, {-x, -z}};
        const PlanPoint *p = shell ? ecs_vec_first(&shell->footprint) : rect;
        int n = shell ? ecs_vec_count(&shell->footprint) : 4;
        float area = 0;
        for (int i = 0; i < n; i++) {
            int j = (i + 1) % n;
            area += p[i].x * p[j].z - p[j].x * p[i].z;
        }

        if (shell && shell->round) {
            for (int i = 0; i < n; i++) {
                span.rx = fmaxf(span.rx, fabsf(p[i].x));
                span.rz = fmaxf(span.rz, fabsf(p[i].z));
            }

            span.length = GLM_PI * (span.rx + span.rz);
            course_rows(m, &span);
        } else {
            for (int i = 0; i < n; i++) {
                int j = (i + 1) % n;
                PlanPoint a = p[area > 0 ? j : i], b = p[area > 0 ? i : j];
                span.side = i;
                span.reversed = area > 0;
                glm_vec3_copy((vec3){a.x, box ? -box->y * 0.5f : 0, a.z}, span.start);
                glm_vec3_copy((vec3){b.x - a.x, 0, b.z - a.z}, span.along);
                span.length = glm_vec3_norm(span.along);
                glm_vec3_normalize(span.along);
                course_rows(m, &span);
            }
        }

        if (box) {
            vec3 size = {box->x, box->y, box->z};
            for (int i = base; i < m->vertex_count; i++) {
                box_vertex_t *v = &m->vertices[i];
                glm_vec3_div(v->position, size, v->position);
                glm_vec3_mul(v->normal, size, v->normal);
                glm_vec3_normalize(v->normal);
            }
        }
    }

    if (m->vertex_count > base || (c.keep > 0 && c.keep < 1)) {
        if (!m->colors) {
            m->colors = ecs_os_malloc_n(rgba, m->vertex_capacity);
        }

        rgb mortar = c.keep > 0 && c.keep < 1 ? c.infill : course_tint(c.stone, c.infill, 0, 0.76f);
        for (int i = 0; i < base; i++) {
            m->colors[i] = (rgba){mortar.r, mortar.g, mortar.b, 255};
            box_mesh_vertex_data(m, i,
                                 (vec4){mortar.r / 255.f, mortar.g / 255.f, mortar.b / 255.f, 1},
                                 GLM_VEC4_ZERO);
        }
    }
done:
    return;
}
