/**
 * @file geometry/architecture.c
 * @brief The Arch, ArchPanel and Stairs shapes: unit blocks extruded from a profile, scaled by
 * their size.
 */

#include "mesh_cache.h"
#include "mesh_gen.h"
#include "arch_frame.h"
#include <math.h>

/** Subdivisions of the curve of a constructed Arch */
#define BOX_ARCH_SEGMENTS (16)

/** Largest number of subdivisions of the curve of an Arch */
#define BOX_ARCH_SEGMENTS_MAX (256)

/** Thinnest wall around the opening of an Arch, relative to the size */
#define BOX_ARCH_MARGIN (1.0f / 256.0f)

/** Multiple of the aspect ratio of an Arch that its key stores as an integer */
#define BOX_ARCH_ASPECT_SCALE (4096.0f)

/** Distance along X below which a point of the curve of an ArchPanel is at the edge of a slice,
 * past the distance at which points weld */
#define BOX_ARCH_PANEL_EDGE (1.0f / 4096.0f)

/** Squared distance below which two profile points are at the same position */
#define BOX_EXTRUDE_EPSILON2 (1e-12f)

/** Steps of a constructed Stairs */
#define BOX_STAIRS_STEPS (6)

/** Largest number of steps of a Stairs */
#define BOX_STAIRS_STEPS_MAX (256)

/** A shape extruded from -0.5 to 0.5 along one axis from a profile in the plane of the others */
typedef struct box_extrude_t {
    box_mesh_t *mesh; /**< The mesh */
    int32_t a;        /**< Axis of the first profile coordinate */
    int32_t b;        /**< Axis of the second profile coordinate */
    int32_t e;        /**< Axis of the extrusion */
    float aspect;     /**< Length of a unit along a over a unit along b in the shape, which
                       *   spaces the texture coordinates along a curved strip */
} box_extrude_t;

/** Point of a profile with the normal of the surface through it */
typedef struct box_profile_point_t {
    vec2 p; /**< Position in the profile plane */
    vec2 n; /**< Unit normal in the profile plane */
} box_profile_point_t;

/** Get the position of a profile point at a depth of the extrusion.
 *
 * @param ex The extrusion
 * @param p The point in the profile plane
 * @param depth The coordinate along the extrusion axis
 * @param out Receives the position
 */
static void box_extrude_position(
    const box_extrude_t *ex,
    const vec2 p,
    float depth,
    vec3 out)
{
    out[ex->a] = p[0];
    out[ex->b] = p[1];
    out[ex->e] = depth;
}

/** Add the two flat caps of an extrusion, at -0.5 and 0.5 along its axis.
 *
 * @param ex The extrusion
 * @param points The points of the profile
 * @param count Number of points
 * @param triangles Three point indices per triangle of the profile
 * @param triangle_count Number of triangles
 */
static void box_extrude_caps(
    const box_extrude_t *ex,
    const vec2 *points,
    int32_t count,
    const int32_t *triangles,
    int32_t triangle_count)
{
    for (int32_t side = 0; side < 2; side ++) {
        float sign = side ? -1.0f : 1.0f;
        vec3 normal = {0}, pos;
        vec2 uv;
        normal[ex->e] = sign;
        int32_t first = ex->mesh->vertex_count;
        for (int32_t i = 0; i < count; i ++) {
            box_extrude_position(ex, points[i], 0.5f * sign, pos);
            box_mesh_box_face_uv(ex->e, sign, pos, (vec3){ 0.5f, 0.5f, 0.5f }, uv);
            box_mesh_vertex(ex->mesh, pos, normal, uv[0], uv[1]);
        }

        for (int32_t t = 0; t < triangle_count; t ++) {
            box_mesh_triangle(ex->mesh, first + triangles[t * 3],
                first + triangles[t * 3 + 1], first + triangles[t * 3 + 2]);
        }
    }
}

/** Get whether texture coordinates whose v grows along a curved strip are mirrored seen from
 * outside, with u growing toward -0.5 along the extrusion.
 *
 * @param ex The extrusion
 * @param points The points of the line
 * @param count Number of points
 * @return True when v must shrink along the line instead
 */
static bool box_extrude_mirrored(
    const box_extrude_t *ex,
    const box_profile_point_t *points,
    int32_t count)
{
    bool result = false;
    for (int32_t i = 1; i < count; i ++) {
        vec3 along = {0}, axis = {0}, normal = {0}, side;
        along[ex->a] = points[i].p[0] - points[i - 1].p[0];
        along[ex->b] = points[i].p[1] - points[i - 1].p[1];
        if (glm_vec3_norm2(along) >= BOX_EXTRUDE_EPSILON2) {
            axis[ex->e] = 1.0f;
            normal[ex->a] = points[i].n[0];
            normal[ex->b] = points[i].n[1];
            glm_vec3_cross(axis, along, side);
            result = glm_vec3_dot(side, normal) < 0.0f;
            break;
        }
    }

    return result;
}

/** Add the surface swept by a line of the profile along the extrusion axis.
 *
 * Consecutive points at the same position make a crease: the strip has no quad between them.
 * A flat strip projects its texture coordinates onto its face as a Box does; a curved one runs u
 * along the extrusion and v along its length in the units of the shape, not mirrored.
 *
 * @param ex The extrusion
 * @param points The points of the line
 * @param count Number of points
 * @param curved True for texture coordinates along the length, else the normals of the points
 *   must lie along the a or b axis
 */
static void box_extrude_strip(
    const box_extrude_t *ex,
    const box_profile_point_t *points,
    int32_t count,
    bool curved)
{
    float total = 0.0f, length = 0.0f;
    float *lengths = ecs_os_malloc_n(float, count);
    for (int32_t i = 0; i < count; i ++) {
        float da = i ? (points[i].p[0] - points[i - 1].p[0]) * ex->aspect : 0.0f;
        float db = i ? points[i].p[1] - points[i - 1].p[1] : 0.0f;
        total += sqrtf(da * da + db * db);
        lengths[i] = total;
    }

    bool mirrored = box_extrude_mirrored(ex, points, count);
    int32_t first = ex->mesh->vertex_count;
    for (int32_t i = 0; i < count; i ++) {
        vec3 normal = {0};
        normal[ex->a] = points[i].n[0];
        normal[ex->b] = points[i].n[1];
        length = total > 0.0f ? lengths[i] / total : 0.0f;
        for (int32_t side = 0; side < 2; side ++) {
            vec3 pos;
            vec2 uv;
            box_extrude_position(ex, points[i].p, side ? -0.5f : 0.5f, pos);
            if (curved) {
                uv[0] = (float)side;
                uv[1] = mirrored ? 1.0f - length : length;
            } else {
                bool along_a = fabsf(points[i].n[0]) > 0.5f;
                box_mesh_box_face_uv(along_a ? ex->a : ex->b,
                    along_a ? points[i].n[0] : points[i].n[1], pos,
                    (vec3){ 0.5f, 0.5f, 0.5f }, uv);
            }

            box_mesh_vertex(ex->mesh, pos, normal, uv[0], uv[1]);
        }
    }

    for (int32_t i = 0; i + 1 < count; i ++) {
        if (glm_vec2_distance2(ECS_CONST_CAST(float*, points[i].p),
            ECS_CONST_CAST(float*, points[i + 1].p)) < BOX_EXTRUDE_EPSILON2)
        {
            continue;
        }

        int32_t f0 = first + i * 2, b0 = f0 + 1, f1 = f0 + 2, b1 = f0 + 3;
        box_mesh_triangle(ex->mesh, f0, f1, b1);
        box_mesh_triangle(ex->mesh, f0, b1, b0);
    }

    ecs_os_free(lengths);
}

/** Add a flat quad swept by a profile line between two points with one normal.
 *
 * @param ex The extrusion
 * @param p0 First point
 * @param p1 Second point
 * @param na Normal along a
 * @param nb Normal along b
 */
static void box_extrude_face(
    const box_extrude_t *ex,
    const vec2 p0,
    const vec2 p1,
    float na,
    float nb)
{
    box_profile_point_t points[2] = {
        { { p0[0], p0[1] }, { na, nb } }, { { p1[0], p1[1] }, { na, nb } }
    };
    box_extrude_strip(ex, points, 2, false);
}

/** Clamp a fraction of a size, with values that are not finite at the lower limit.
 *
 * @param value The fraction
 * @param lo Lower limit
 * @param hi Upper limit
 * @return The clamped fraction
 */
static float box_arch_fraction(
    float value,
    float lo,
    float hi)
{
    return isfinite(value) ? glm_clamp(value, lo, hi) : lo;
}

/** Height of the curve of each ArchStyle over the width of its opening */
static const float box_arch_rises[3] = { 0.5f, 0.8660254f, 0.0f };

/** Get a style, with values that are not an ArchStyle as ArchRound.
 *
 * @param style The style
 * @return The style
 */
static ArchStyle box_arch_style(
    ArchStyle style)
{
    return style == ArchPointed || style == ArchFlat ? style : ArchRound;
}

/** Get the subdivisions of a curve at a level of detail.
 *
 * @param style The style
 * @param segments Subdivisions the shape asks for
 * @param level Level of detail
 * @return Subdivisions of the curve, even for a pointed arch and 1 for a flat one
 */
static int32_t box_arch_segments(
    ArchStyle style,
    int32_t segments,
    int32_t level)
{
    int32_t n = segments < 2 ? 2 :
        (segments > BOX_ARCH_SEGMENTS_MAX ? BOX_ARCH_SEGMENTS_MAX : segments);
    int32_t result = 1;
    if (style == ArchRound) {
        result = box_shape_lod_count(n, 4, level);
    } else if (style == ArchPointed) {
        result = 2 * box_shape_lod_count((n + 1) / 2, 2, level);
    }

    return result;
}

/** Get the aspect ratio x / y of a shape.
 *
 * @param x Width
 * @param y Height
 * @return The ratio, 1 for a size without one
 */
static float box_arch_aspect(
    float x,
    float y)
{
    float ratio = y > 0.0f ? x / y : 0.0f;

    return isfinite(ratio) && ratio > 0.0f ? ratio : 1.0f;
}

/** Get an aspect ratio as the integer a key stores.
 *
 * @param aspect The ratio
 * @return The ratio times BOX_ARCH_ASPECT_SCALE
 */
static float box_arch_aspect_scaled(
    float aspect)
{
    return glm_clamp(roundf(aspect * BOX_ARCH_ASPECT_SCALE), 1.0f, 1073741824.0f);
}

/** Fit an Arch in its block: the segments of the curve, the style, the aspect ratio x / y and
 * the opening width, springing line, sill and rise relative to the size.
 *
 * @param v The Arch
 * @param level Level of detail
 * @param key The key, all zero for an Arch without an opening
 */
static void box_arch_fit(
    const Arch *v,
    int32_t level,
    box_shape_key_t *key)
{
    ArchStyle style = box_arch_style(v->style);
    float m = BOX_ARCH_MARGIN;
    float aspect = box_arch_aspect(v->x, v->y);
    float scaled = box_arch_aspect_scaled(aspect);
    float w = box_arch_fraction(v->opening, 0.0f, 1.0f - 2.0f * m);
    float s = box_arch_fraction(v->sill, 0.0f, 1.0f - 2.0f * m);
    float p = box_arch_fraction(v->spring, s + m, 1.0f - m);
    float rise = w * aspect * box_arch_rises[style];
    if (p + rise > 1.0f - m) {
        p = glm_max(1.0f - m - rise, s + m);
    }

    if (p + rise > 1.0f - m) {
        w *= (1.0f - m - p) / rise;
    }

    w = box_shape_quantize(w);
    key->i[0] = box_arch_segments(style, v->segments, level);
    key->i[1] = style;
    key->i[2] = (int32_t)scaled;
    key->f[0] = w;
    key->f[1] = box_shape_quantize(p);
    key->f[2] = box_shape_quantize(s);
    rise = w * (scaled / BOX_ARCH_ASPECT_SCALE) * box_arch_rises[style];
    rise = glm_min(rise, 1.0f - 0.5f * m - key->f[1]);
    key->f[3] = style == ArchFlat ? 0.0f : glm_max(box_shape_quantize(rise), 1.0f / 4096.0f);
    if (w <= 0.0f) {
        ecs_os_memset_t(key, 0, box_shape_key_t);
    }
}

/** Key of a level of an Arch, see box_arch_fit.
 *
 * @param in The Arch and the level
 * @param key The key, all zero for an Arch without an opening
 */
static void box_arch_key(
    const box_shape_input_t *in,
    box_shape_key_t *key)
{
    box_arch_fit(in->value, in->level, key);
}

bool box_arch_opening(
    const Arch *arch,
    ArchOpening *out)
{
    box_shape_key_t key = {0};
    box_arch_fit(arch, 0, &key);
    float y0 = key.f[2], y1 = key.f[1] + key.f[3];
    ecs_os_memset_t(out, 0, ArchOpening);
    out->valid = key.f[0] > 0.0f;
    if (out->valid) {
        out->position[1] = (0.5f * (y0 + y1) - 0.5f) * arch->y;
        out->x = key.f[0] * arch->x;
        out->y = (y1 - y0) * arch->y;
    }

    return out->valid;
}

/** Scale of a shape with a size x, y, z.
 *
 * @param in The shape value, an Arch, an ArchPanel or a Stairs
 * @param scale The scale
 */
static void box_architecture_scale(
    const box_shape_input_t *in,
    vec3 scale)
{
    const float *size = in->value;
    glm_vec3_copy((vec3){ size[0], size[1], size[2] }, scale);
}

/** Get the curve over the opening of an Arch, from the left springing point to the right one,
 * with normals into the opening; the jambs below continue it with a normal along X.
 *
 * @param style The style
 * @param segments Subdivisions of the curve, even for a pointed arch
 * @param hw Half the width of the opening
 * @param yp Height of the springing line
 * @param rise Height of the crown above the springing line
 * @param out Receives the points, room for segments + 4
 * @return Number of points, with two at each crease
 */
static int32_t box_arch_curve(
    ArchStyle style,
    int32_t segments,
    float hw,
    float yp,
    float rise,
    box_profile_point_t *out)
{
    int32_t count = 0;
    if (style == ArchFlat) {
        out[count ++] = (box_profile_point_t){ { -hw, yp }, { 1.0f, 0.0f } };
        out[count ++] = (box_profile_point_t){ { -hw, yp }, { 0.0f, -1.0f } };
        out[count ++] = (box_profile_point_t){ { hw, yp }, { 0.0f, -1.0f } };
        out[count ++] = (box_profile_point_t){ { hw, yp }, { -1.0f, 0.0f } };
    } else if (style == ArchPointed) {
        int32_t half = segments / 2;
        float ry = 2.0f * rise / sqrtf(3.0f);
        for (int32_t side = 0; side < 2; side ++) {
            for (int32_t j = 0; j <= half; j ++) {
                int32_t k = side ? half - j : j;
                float psi = BOX_PI - (BOX_PI / 3.0f) * (float)k / (float)half;
                float mirror = side ? -1.0f : 1.0f;
                box_profile_point_t *pt = &out[count ++];
                pt->p[0] = k == half ? 0.0f : mirror * (hw + 2.0f * hw * cosf(psi));
                pt->p[1] = yp + ry * sinf(psi);
                pt->n[0] = -mirror * ry * cosf(psi);
                pt->n[1] = -2.0f * hw * sinf(psi);
                glm_vec2_normalize(pt->n);
            }
        }
    } else {
        for (int32_t j = 0; j <= segments; j ++) {
            float phi = BOX_PI * (float)j / (float)segments;
            box_profile_point_t *pt = &out[count ++];
            pt->p[0] = -hw * cosf(phi);
            pt->p[1] = yp + rise * sinf(phi);
            pt->n[0] = rise * cosf(phi);
            pt->n[1] = -hw * sinf(phi);
            glm_vec2_normalize(pt->n);
        }
    }

    return count;
}

int32_t box_arch_outline(
    ArchStyle style,
    int32_t segments,
    float width,
    float spring,
    float rise,
    vec2 *out)
{
    box_profile_point_t curve[BOX_ARCH_SEGMENTS_MAX + 4];
    int32_t count = box_arch_curve(style, segments, width * .5f, spring, rise, curve);
    int32_t n = 0;
    for (int32_t i = 0; i < count; i++) {
        if ((style == ArchFlat && (i == 1 || i == 3)) || (style == ArchPointed && i == count / 2)) {
            continue;
        }

        glm_vec2_copy(curve[i].p, out[n++]);
    }

    out[0][1] = out[n - 1][1] = spring;

    return n;
}

/** Key an arch by its style, normalized dimensions and subdivision level.
 *
 * @param in Input shape and generation settings
 * @param key Mesh key
 */
static void box_arch_frame_key(
    const box_shape_input_t *in,
    box_shape_key_t *key)
{
    const ArchFrame *v = in->value;
    ArchStyle style = box_arch_style(v->style);
    float w = glm_max(.0001f, v->x), h = glm_max(.0001f, v->y);
    float border = glm_clamp(v->thickness, .001f, glm_min(w * .49f, h * .99f));
    float rise = v->rise > 0 ? v->rise : (w - 2 * border) * box_arch_rises[style];
    key->i[0] = box_arch_segments(style, v->segments, in->level);
    key->i[1] = style;
    key->f[0] = border / w;
    key->f[1] = border / h;
    key->f[3] = glm_clamp(v->ridge / glm_max(v->z, .0001f), 0, .99f);
    key->f[2] = style == ArchFlat ? 0 : glm_min(1 - key->f[1], rise / h);
}

/** Build the inner and outer faces and connect their rims.
 *
 * @param key Mesh key
 * @param x Horizontal X coordinate
 * @param y Vertical coordinate
 * @param z Horizontal Z coordinate
 * @param emit Callback for each face
 * @param ctx Callback context
 */
static void box_arch_frame_build(
    const box_shape_key_t *key,
    float x,
    float y,
    float z,
    box_arch_quad_t emit,
    void *ctx)
{
    vec2 inner[BOX_ARCH_SEGMENTS_MAX + 3], outer[BOX_ARCH_SEGMENTS_MAX + 3];
    float w = x * (1 - 2 * key->f[0]), rise = key->f[2] * y;
    float spring = y * (.5f - key->f[1]) - rise;
    ArchStyle style = key->i[1];
    int32_t n = box_arch_outline(style, key->i[0], w, spring, rise, inner + 1);
    box_arch_outline(style, key->i[0], x, spring + (style == ArchFlat ? key->f[1] * y : 0),
                     rise + key->f[1] * y, outer + 1);
    int32_t start = 1, end = n;
    if (spring > -.5f * y + 1e-6f) {
        start = 0;
        end = n + 1;
        for (int i = 0; i < 2; i++) {
            float sign = i ? .5f : -.5f;
            int32_t at = i ? end : start;
            inner[at][0] = w * sign;
            outer[at][0] = x * sign;
            inner[at][1] = outer[at][1] = -.5f * y;
        }
    }

    float d = z * .5f, face = d - key->f[3] * z;
    for (int32_t i = start; i < end; i++) {
        vec3 a = {inner[i][0], inner[i][1], face}, b = {inner[i + 1][0], inner[i + 1][1], face};
        vec3 c = {outer[i + 1][0], outer[i + 1][1], face}, e = {outer[i][0], outer[i][1], face};
        vec3 A = {a[0], a[1], -d}, B = {b[0], b[1], -d};
        vec3 C = {c[0], c[1], -d}, E = {e[0], e[1], -d};
        if (key->f[3] > 0) {
            vec3 p = {(a[0] + e[0]) * .5f, (a[1] + e[1]) * .5f, d};
            vec3 q = {(b[0] + c[0]) * .5f, (b[1] + c[1]) * .5f, d};
            emit(ctx, a, b, q, p);
            emit(ctx, p, q, c, e);
            if (i == start) {
                emit(ctx, a, p, e, e);
            }

            if (i == end - 1) {
                emit(ctx, c, q, b, b);
            }
        } else {
            emit(ctx, a, b, c, e);
        }

        emit(ctx, E, C, B, A);
        emit(ctx, A, B, b, a);
        emit(ctx, e, c, C, E);
        if (i == start) {
            emit(ctx, A, a, e, E);
        }

        if (i == end - 1) {
            emit(ctx, b, B, C, c);
        }
    }
}

void box_arch_frame_emit(
    const ArchFrame *frame,
    box_arch_quad_t emit,
    void *ctx)
{
    box_shape_key_t key = {0};
    box_arch_frame_key(&(box_shape_input_t){.value = frame}, &key);
    box_arch_frame_build(&key, frame->x, frame->y, frame->z, emit, ctx);
}

/** Append an arch quad to the destination mesh.
 *
 * @param ctx Callback context
 * @param a First vertex
 * @param b Second vertex
 * @param c Third vertex
 * @param d Fourth vertex
 */
static void box_arch_frame_quad(
    void *ctx,
    vec3 a,
    vec3 b,
    vec3 c,
    vec3 d)
{
    box_mesh_t *mesh = ctx;
    vec3 normal, x, y;
    glm_vec3_sub(b, a, x);
    glm_vec3_sub(d, a, y);
    glm_vec3_crossn(x, y, normal);
    int32_t base = box_mesh_vertex(mesh, a, normal, 0, 0);
    box_mesh_vertex(mesh, b, normal, 1, 0);
    box_mesh_vertex(mesh, c, normal, 1, 1);
    box_mesh_triangle(mesh, base, base + 1, base + 2);
    if (c != d) {
        box_mesh_vertex(mesh, d, normal, 0, 1);
        box_mesh_triangle(mesh, base, base + 2, base + 3);
    }
}

/** Generate the unit mesh of a keyed arch frame.
 *
 * @param in Input shape and generation settings
 * @param key Mesh key
 * @param mesh Mesh data
 */
static void box_arch_frame_generate(
    const box_shape_input_t *in,
    const box_shape_key_t *key,
    box_mesh_t *mesh)
{
    (void)in;
    box_arch_frame_build(key, 1, 1, 1, box_arch_frame_quad, mesh);
}

/** Add the front and back faces of an Arch: piers, sill, and the strips between the curve and
 * the top, so that every edge of a face meets one edge of the faces around it.
 *
 * @param ex The extrusion
 * @param curve The points of the curve over the opening, one per position
 * @param count Number of points of the curve
 * @param hw Half the width of the opening
 * @param yp Height of the springing line
 * @param y0 Height of the bottom of the opening, -0.5 without a sill
 */
static void box_arch_caps(
    const box_extrude_t *ex,
    const vec2 *curve,
    int32_t count,
    float hw,
    float yp,
    float y0)
{
    bool sill = y0 > -0.5f;
    int32_t k0 = sill ? 10 : 8, kn = k0 + count - 1, t0 = k0 + count, tn = t0 + count - 1;
    vec2 *pts = ecs_os_malloc_n(vec2, 2 * count + 10);
    int32_t *tris = ecs_os_malloc_n(int32_t, 3 * (2 * count + 10));
    const vec2 fixed[10] = {
        { -0.5f, -0.5f }, { 0.5f, -0.5f }, { 0.5f, 0.5f }, { -0.5f, 0.5f },
        { -0.5f, yp }, { 0.5f, yp }, { -hw, -0.5f }, { hw, -0.5f }, { -hw, y0 }, { hw, y0 }
    };
    ecs_os_memcpy_n(pts, fixed, vec2, k0);
    for (int32_t i = 0; i < count; i ++) {
        glm_vec2_copy(ECS_CONST_CAST(float*, curve[i]), pts[k0 + i]);
        glm_vec2_copy((vec2){ curve[i][0], 0.5f }, pts[t0 + i]);
    }

    const int32_t common[6][3] = {
        { 0, k0, 4 }, { 1, 5, kn }, { 4, k0, t0 }, { 4, t0, 3 }, { kn, 5, 2 }, { kn, 2, tn }
    };
    const int32_t piers[6][3] = {
        { 0, 6, 8 }, { 0, 8, k0 }, { 1, kn, 9 }, { 1, 9, 7 }, { 6, 7, 9 }, { 6, 9, 8 }
    };
    const int32_t open[2][3] = { { 0, 6, k0 }, { 1, kn, 7 } };
    int32_t t = 0;
    ecs_os_memcpy_n(tris, common, int32_t, 18);
    t += 6;
    ecs_os_memcpy_n(&tris[t * 3], sill ? &piers[0][0] : &open[0][0], int32_t, sill ? 18 : 6);
    t += sill ? 6 : 2;
    for (int32_t i = 0; i + 1 < count; i ++) {
        const int32_t strip[2][3] = {
            { k0 + i, k0 + i + 1, t0 + i + 1 }, { k0 + i, t0 + i + 1, t0 + i }
        };
        ecs_os_memcpy_n(&tris[t * 3], strip, int32_t, 6);
        t += 2;
    }

    box_extrude_caps(ex, pts, t0 + count, tris, t);
    ecs_os_free(pts);
    ecs_os_free(tris);
}

/** Get the points of the faces of an Arch inside its block, around its opening: up the left
 * jamb, along the curve, down the right jamb and, when it has a sill, back along the sill, which
 * closes the loop.
 *
 * @param key The key, with an opening width above 0
 * @param out Receives the points, room for the segments of the key + 8
 * @param curve Receives the number of points of the curve, which starts at out + 1
 * @return Number of points
 */
static int32_t box_arch_inner(
    const box_shape_key_t *key,
    box_profile_point_t *out,
    int32_t *curve)
{
    float hw = 0.5f * key->f[0], yp = key->f[1] - 0.5f;
    float y0 = key->f[2] > 0.0f ? key->f[2] - 0.5f : -0.5f;
    int32_t count = box_arch_curve((ArchStyle)key->i[1], key->i[0], hw, yp, key->f[3], out + 1);
    *curve = count;
    out[0] = (box_profile_point_t){ { -hw, y0 }, { 1.0f, 0.0f } };
    out[count + 1] = (box_profile_point_t){ { hw, y0 }, { -1.0f, 0.0f } };
    count += 2;
    if (y0 > -0.5f) {
        out[count ++] = (box_profile_point_t){ { hw, y0 }, { 0.0f, 1.0f } };
        out[count ++] = (box_profile_point_t){ { -hw, y0 }, { 0.0f, 1.0f } };
    }

    return count;
}

/** Get the length of a line of profile points in a block of a size.
 *
 * @param points The points
 * @param count Number of points
 * @param sx Size of the block along the first profile coordinate
 * @param sy Size of the block along the second profile coordinate
 * @return The length
 */
static float box_profile_length(
    const box_profile_point_t *points,
    int32_t count,
    float sx,
    float sy)
{
    float result = 0.0f;
    for (int32_t i = 1; i < count; i ++) {
        result += hypotf((points[i].p[0] - points[i - 1].p[0]) * sx,
            (points[i].p[1] - points[i - 1].p[1]) * sy);
    }

    return result;
}

float box_arch_inner_length(
    const Arch *arch,
    const vec3 scale,
    bool *loop)
{
    box_shape_key_t key = {0};
    float result = 0.0f;
    int32_t curve;
    box_arch_fit(arch, 0, &key);
    *loop = false;
    if (key.f[0] > 0.0f) {
        box_profile_point_t *inner = ecs_os_malloc_n(box_profile_point_t, key.i[0] + 8);
        int32_t count = box_arch_inner(&key, inner, &curve);
        result = box_profile_length(inner, count, arch->x * scale[0], arch->y * scale[1]);
        *loop = count > curve + 2;
        ecs_os_free(inner);
    }

    return result;
}

/** Generate the unit mesh of an Arch with an opening, the block from -0.5 to 0.5 with the
 * opening along Z.
 *
 * @param key The key, with an opening width above 0
 * @param mesh The mesh
 */
static void box_arch_generate_opening(
    const box_shape_key_t *key,
    box_mesh_t *mesh)
{
    float hw = 0.5f * key->f[0], yp = key->f[1] - 0.5f;
    float y0 = key->f[2] > 0.0f ? key->f[2] - 0.5f : -0.5f;
    box_extrude_t ex = { .mesh = mesh, .a = 0, .b = 1, .e = 2,
        .aspect = (float)key->i[2] / BOX_ARCH_ASPECT_SCALE };
    box_profile_point_t *inner = ecs_os_malloc_n(box_profile_point_t, key->i[0] + 8);
    int32_t count;
    int32_t points = box_arch_inner(key, inner, &count);

    vec2 *curve = ecs_os_malloc_n(vec2, count);
    box_profile_point_t *top = ecs_os_malloc_n(box_profile_point_t, count + 2);
    int32_t k = 0;
    top[k ++] = (box_profile_point_t){ { -0.5f, 0.5f }, { 0.0f, 1.0f } };
    for (int32_t i = 1; i <= count; i ++) {
        if (i > 1 && glm_vec2_distance2(inner[i].p, inner[i - 1].p) < BOX_EXTRUDE_EPSILON2) {
            continue;
        }

        glm_vec2_copy(inner[i].p, curve[k - 1]);
        top[k ++] = (box_profile_point_t){ { inner[i].p[0], 0.5f }, { 0.0f, 1.0f } };
    }

    top[k ++] = (box_profile_point_t){ { 0.5f, 0.5f }, { 0.0f, 1.0f } };
    box_arch_caps(&ex, curve, k - 2, hw, yp, y0);
    box_extrude_strip(&ex, top, k, false);
    box_extrude_strip(&ex, inner, points, true);
    for (int32_t side = 0; side < 2; side ++) {
        float sx = side ? 1.0f : -1.0f;
        box_profile_point_t wall[3] = {
            { { 0.5f * sx, -0.5f }, { sx, 0.0f } }, { { 0.5f * sx, yp }, { sx, 0.0f } },
            { { 0.5f * sx, 0.5f }, { sx, 0.0f } }
        };
        box_extrude_strip(&ex, wall, 3, false);
    }

    if (y0 > -0.5f) {
        box_profile_point_t bottom[4] = {
            { { -0.5f, -0.5f }, { 0.0f, -1.0f } }, { { -hw, -0.5f }, { 0.0f, -1.0f } },
            { { hw, -0.5f }, { 0.0f, -1.0f } }, { { 0.5f, -0.5f }, { 0.0f, -1.0f } }
        };
        box_extrude_strip(&ex, bottom, 4, false);
    } else {
        box_extrude_face(&ex, (vec2){ -0.5f, -0.5f }, (vec2){ -hw, -0.5f }, 0.0f, -1.0f);
        box_extrude_face(&ex, (vec2){ hw, -0.5f }, (vec2){ 0.5f, -0.5f }, 0.0f, -1.0f);
    }

    ecs_os_free(top);
    ecs_os_free(curve);
    ecs_os_free(inner);
}

/** Generate the unit mesh of an Arch: the block with its opening, or a plain block for an
 * opening of 0.
 *
 * @param in The Arch
 * @param key The key
 * @param mesh The mesh
 */
static void box_arch_generate(
    const box_shape_input_t *in,
    const box_shape_key_t *key,
    box_mesh_t *mesh)
{
    (void)in;
    if (key->f[0] > 0.0f) {
        box_arch_generate_opening(key, mesh);
    } else {
        box_mesh_gen_box(mesh);
    }
}

/** Key of a level of an ArchPanel: the segments of the curve over the whole panel, the style,
 * the aspect ratio x / y for the texture coordinates along the edge, the slice relative to the
 * width and the rise of the curve relative to the height, at most the whole height.
 *
 * @param in The ArchPanel and the level
 * @param key The key
 */
static void box_arch_panel_key(
    const box_shape_input_t *in,
    box_shape_key_t *key)
{
    const ArchPanel *v = in->value;
    ArchStyle style = box_arch_style(v->style);
    float q = 1.0f / 4096.0f;
    float scaled = box_arch_aspect_scaled(box_arch_aspect(v->x, v->y));
    float start = box_shape_quantize(box_arch_fraction(v->start, 0.0f, 1.0f - q));
    float end = isfinite(v->end) && v->end > start ?
        box_shape_quantize(glm_min(v->end, 1.0f)) : 1.0f;
    key->i[0] = box_arch_segments(style, v->segments, in->level);
    key->i[1] = style;
    key->f[0] = start;
    key->f[1] = glm_max(end, start + q);
    key->i[2] = (int32_t)scaled;
    if (style != ArchFlat) {
        float rise = v->rise > 0 && v->y > 0 ? v->rise / v->y :
            (scaled / BOX_ARCH_ASPECT_SCALE) * box_arch_rises[style];
        key->f[2] = glm_clamp(box_shape_quantize(rise), q, 1.0f);
    }
}

/** Get the point of the curve over an ArchPanel at a position along X, on the line between the
 * points of the curve around it, so that slices meet where the whole curve has its edge.
 *
 * @param curve The points of the curve from left to right, two at each crease
 * @param count Number of points
 * @param x The position
 * @param right True for the point that starts the part of the curve to the right of x, false for
 *   the one that ends the part to its left
 * @return The point
 */
static box_profile_point_t box_arch_panel_point(
    const box_profile_point_t *curve,
    int32_t count,
    float x,
    bool right)
{
    box_profile_point_t result = x <= curve[0].p[0] ? curve[0] : curve[count - 1];
    for (int32_t i = 0; i + 1 < count; i ++) {
        const box_profile_point_t *a = &curve[i], *b = &curve[i + 1];
        float span = b->p[0] - a->p[0];
        bool in = right ? a->p[0] <= x && x < b->p[0] : a->p[0] < x && x <= b->p[0];
        if (span > 0.0f && in) {
            float t = (x - a->p[0]) / span;
            result.p[0] = x;
            result.p[1] = glm_lerp(a->p[1], b->p[1], t);
            glm_vec2_lerp(ECS_CONST_CAST(float*, a->n), ECS_CONST_CAST(float*, b->n), t,
                result.n);
            glm_vec2_normalize(result.n);
            break;
        }
    }

    return result;
}

/** Add the front and back faces of an ArchPanel, a convex outline that fans out from its first
 * point.
 *
 * @param ex The extrusion
 * @param top The points of the curve over the slice from left to right
 * @param count Number of points of the curve
 * @param xs Left edge of the slice
 * @param xe Right edge of the slice
 */
static void box_arch_panel_caps(
    const box_extrude_t *ex,
    const box_profile_point_t *top,
    int32_t count,
    float xs,
    float xe)
{
    vec2 *ring = ecs_os_malloc_n(vec2, count + 2);
    int32_t *tris = ecs_os_malloc_n(int32_t, 3 * count);
    int32_t n = 0, t = 0;
    glm_vec2_copy((vec2){ xs, -0.5f }, ring[n ++]);
    glm_vec2_copy((vec2){ xe, -0.5f }, ring[n ++]);
    for (int32_t i = count - 1; i >= 0; i --) {
        if (glm_vec2_distance2(ECS_CONST_CAST(float*, top[i].p), ring[n - 1]) >=
            BOX_EXTRUDE_EPSILON2)
        {
            glm_vec2_copy(ECS_CONST_CAST(float*, top[i].p), ring[n ++]);
        }
    }

    if (glm_vec2_distance2(ring[n - 1], ring[0]) < BOX_EXTRUDE_EPSILON2) {
        n --;
    }

    for (int32_t i = 1; i + 1 < n; i ++) {
        tris[t ++] = 0;
        tris[t ++] = i;
        tris[t ++] = i + 1;
    }

    box_extrude_caps(ex, ring, n, tris, t / 3);
    ecs_os_free(tris);
    ecs_os_free(ring);
}

/** Get the points of the curve over the slice of an ArchPanel, from left to right.
 *
 * @param key The key
 * @param out Receives the points, room for the segments of the key + 6
 * @return Number of points
 */
static int32_t box_arch_panel_top(
    const box_shape_key_t *key,
    box_profile_point_t *out)
{
    ArchStyle style = (ArchStyle)key->i[1];
    float xs = key->f[0] - 0.5f, xe = key->f[1] - 0.5f, rise = key->f[2];
    box_profile_point_t *curve = ecs_os_malloc_n(box_profile_point_t, key->i[0] + 4);
    int32_t count = 2, k = 0;
    if (style == ArchFlat) {
        curve[0] = (box_profile_point_t){ { -0.5f, 0.5f }, { 0.0f, 1.0f } };
        curve[1] = (box_profile_point_t){ { 0.5f, 0.5f }, { 0.0f, 1.0f } };
    } else {
        count = box_arch_curve(style, key->i[0], 0.5f, 0.5f - rise, rise, curve);
        for (int32_t i = 0; i < count; i ++) {
            glm_vec2_negate(curve[i].n);
        }
    }

    out[k ++] = box_arch_panel_point(curve, count, xs, true);
    for (int32_t i = 0; i < count; i ++) {
        float x = curve[i].p[0];
        if (x > xs + BOX_ARCH_PANEL_EDGE && x < xe - BOX_ARCH_PANEL_EDGE) {
            out[k ++] = curve[i];
        }
    }

    out[k ++] = box_arch_panel_point(curve, count, xe, false);
    ecs_os_free(curve);

    return k;
}

/** Add the top of a side of an ArchPanel to its edge, unless the curve continues the side there
 * with the normal of the side.
 *
 * @param out The points of the edge
 * @param count Number of points, incremented
 * @param nx The normal of the side along X
 * @param top The point of the curve at the top of the side
 */
static void box_arch_panel_side(
    box_profile_point_t *out,
    int32_t *count,
    float nx,
    const box_profile_point_t *top)
{
    vec2 n = { nx, 0.0f };
    if (glm_vec2_distance2(n, ECS_CONST_CAST(float*, top->n)) >= 1e-8f) {
        out[(*count) ++] = (box_profile_point_t){ { top->p[0], top->p[1] }, { nx, 0.0f } };
    }
}

/** Get the points of the edge of an ArchPanel: up its left side, along the curve over the slice
 * and down its right side.
 *
 * @param key The key
 * @param out Receives the points, room for the segments of the key + 10
 * @param top Receives the number of points of the curve, which starts at out + first
 * @param first Receives the index of the first point of the curve
 * @return Number of points
 */
static int32_t box_arch_panel_edge(
    const box_shape_key_t *key,
    box_profile_point_t *out,
    int32_t *top,
    int32_t *first)
{
    float xs = key->f[0] - 0.5f, xe = key->f[1] - 0.5f;
    box_profile_point_t *curve = ecs_os_malloc_n(box_profile_point_t, key->i[0] + 6);
    int32_t k = box_arch_panel_top(key, curve), count = 0;
    bool left = curve[0].p[1] > -0.5f, right = curve[k - 1].p[1] > -0.5f;
    if (left) {
        out[count ++] = (box_profile_point_t){ { xs, -0.5f }, { -1.0f, 0.0f } };
        box_arch_panel_side(out, &count, -1.0f, &curve[0]);
    }

    *first = count;
    *top = k;
    ecs_os_memcpy_n(&out[count], curve, box_profile_point_t, k);
    count += k;
    if (right) {
        box_arch_panel_side(out, &count, 1.0f, &curve[k - 1]);
        out[count ++] = (box_profile_point_t){ { xe, -0.5f }, { 1.0f, 0.0f } };
    }

    ecs_os_free(curve);

    return count;
}

float box_arch_panel_edge_length(
    const ArchPanel *panel,
    const vec3 scale)
{
    box_shape_key_t key = {0};
    int32_t top, first;
    box_arch_panel_key(&(box_shape_input_t){ .value = panel }, &key);
    box_profile_point_t *edge = ecs_os_malloc_n(box_profile_point_t, key.i[0] + 10);
    int32_t count = box_arch_panel_edge(&key, edge, &top, &first);
    float result = box_profile_length(edge, count, panel->x * scale[0], panel->y * scale[1]);
    ecs_os_free(edge);

    return result;
}

/** Generate the unit mesh of an ArchPanel: the slice of the whole panel from -0.5 to 0.5 under
 * its curve, extruded along Z.
 *
 * @param in The ArchPanel
 * @param key The key
 * @param mesh The mesh
 */
static void box_arch_panel_generate(
    const box_shape_input_t *in,
    const box_shape_key_t *key,
    box_mesh_t *mesh)
{
    (void)in;
    float xs = key->f[0] - 0.5f, xe = key->f[1] - 0.5f;
    box_extrude_t ex = { .mesh = mesh, .a = 0, .b = 1, .e = 2,
        .aspect = (float)key->i[2] / BOX_ARCH_ASPECT_SCALE };
    box_profile_point_t *edge = ecs_os_malloc_n(box_profile_point_t, key->i[0] + 10);
    int32_t top, first;
    int32_t count = box_arch_panel_edge(key, edge, &top, &first);
    box_arch_panel_caps(&ex, &edge[first], top, xs, xe);
    box_extrude_strip(&ex, edge, count, true);
    box_extrude_face(&ex, (vec2){ xs, -0.5f }, (vec2){ xe, -0.5f }, 0.0f, -1.0f);
    ecs_os_free(edge);
}

/** Key of a Stairs: the number of steps and whether it has a sloped soffit. One step with a
 * soffit is a plain block, as without.
 *
 * @param in The Stairs
 * @param key The key
 */
static void box_stairs_key(
    const box_shape_input_t *in,
    box_shape_key_t *key)
{
    const Stairs *v = in->value;
    key->i[0] = v->steps < 1 ? 1 :
        (v->steps > BOX_STAIRS_STEPS_MAX ? BOX_STAIRS_STEPS_MAX : v->steps);
    key->i[1] = v->soffit && key->i[0] > 1;
}

/** Generate the unit mesh of a Stairs, the steps rising from the front (+Z) at the bottom to
 * the back at the top, extruded along X.
 *
 * @param in The Stairs
 * @param key The key
 * @param mesh The mesh
 */
static void box_stairs_generate(
    const box_shape_input_t *in,
    const box_shape_key_t *key,
    box_mesh_t *mesh)
{
    (void)in;
    int32_t n = key->i[0];
    bool soffit = key->i[1] != 0;
    float step = 1.0f / (float)n;
    box_extrude_t ex = { .mesh = mesh, .a = 2, .b = 1, .e = 0, .aspect = 1.0f };
    vec2 *pts = ecs_os_malloc_n(vec2, 3 * n + 1);
    int32_t *tris = ecs_os_malloc_n(int32_t, 9 * n);
    box_profile_point_t *line = ecs_os_malloc_n(box_profile_point_t, n + 1);
    for (int32_t i = 0; i <= n; i ++) {
        float z = 0.5f - (float)i * step, y = -0.5f + (float)i * step;
        glm_vec2_copy((vec2){ z, y }, pts[i]);
        if (i < n) {
            glm_vec2_copy((vec2){ z, y + step }, pts[n + 1 + i]);
        }

        if (i) {
            glm_vec2_copy((vec2){ z, soffit ? y - step : -0.5f }, pts[2 * n + i]);
        }
    }

    int32_t t = 0;
    for (int32_t i = 0; i < n; i ++) {
        int32_t c0 = i, c1 = i + 1, nose = n + 1 + i, q0 = 2 * n + i, q1 = 2 * n + i + 1;
        int32_t tri[3][3] = { { c0, nose, c1 }, { c0, c1, q1 }, { q0, c0, q1 } };
        ecs_os_memcpy_n(&tris[t * 3], tri, int32_t, i ? 9 : 6);
        t += i ? 3 : 2;
        box_extrude_face(&ex, pts[c0], pts[nose], 1.0f, 0.0f);
        box_extrude_face(&ex, pts[nose], pts[c1], 0.0f, 1.0f);
    }

    box_extrude_caps(&ex, pts, 3 * n + 1, tris, t);
    box_extrude_face(&ex, pts[n], pts[3 * n], -1.0f, 0.0f);
    if (soffit) {
        box_extrude_face(&ex, pts[2 * n + 1], pts[0], 0.0f, -1.0f);
        for (int32_t i = 0; i < n; i ++) {
            line[i] = (box_profile_point_t){ { pts[3 * n - i][0], pts[3 * n - i][1] },
                { -0.70710678f, -0.70710678f } };
        }

        box_extrude_strip(&ex, line, n, true);
    } else {
        for (int32_t i = 0; i <= n; i ++) {
            const float *p = i < n ? pts[3 * n - i] : pts[0];
            line[i] = (box_profile_point_t){ { p[0], p[1] }, { 0.0f, -1.0f } };
        }

        box_extrude_strip(&ex, line, n + 1, false);
    }

    ecs_os_free(line);
    ecs_os_free(tris);
    ecs_os_free(pts);
}

/** The arch_opening function: the opening of the Arch of an entity as it is drawn.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The entity
 * @param result Receives the ArchOpening, not valid without an Arch or an opening
 */
static void box_arch_opening_fn(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    ecs_entity_t e = *(ecs_entity_t*)argv[0].ptr;
    bool alive = e && ecs_is_alive(ctx->world, e);
    const Arch *arch = alive ? ecs_get(ctx->world, e, Arch) : NULL;
    ArchOpening *out = result->ptr;
    (void)argc;
    if (alive) {
        ecs_function_read(ctx, e, ecs_id(Arch));
    }

    if (arch) {
        box_arch_opening(arch, out);
    } else {
        ecs_os_memset_t(out, 0, ArchOpening);
    }
}

void box_geometry_architecture_init(
    ecs_world_t *world)
{
    box_types_default(world, Arch, {
        .opening = 0.5f, .spring = 0.5f, .segments = BOX_ARCH_SEGMENTS });
    box_types_default(world, ArchFrame, {
        .x = 1, .y = 1, .z = .15f, .thickness = .1f, .segments = BOX_ARCH_SEGMENTS });
    box_shape_register(world, &(box_shape_desc_t){
        .component = ecs_id(ArchFrame),
        .key = box_arch_frame_key,
        .generate = box_arch_frame_generate,
        .scale = box_architecture_scale,
        .lod = true
    });
    box_types_default(world, ArchPanel, { .end = 1.0f, .segments = BOX_ARCH_SEGMENTS });
    box_types_default(world, Stairs, { .steps = BOX_STAIRS_STEPS });
    box_shape_register(world, &(box_shape_desc_t){
        .component = ecs_id(Arch),
        .key = box_arch_key,
        .generate = box_arch_generate,
        .scale = box_architecture_scale,
        .lod = true
    });
    box_shape_register(world, &(box_shape_desc_t){
        .component = ecs_id(ArchPanel),
        .key = box_arch_panel_key,
        .generate = box_arch_panel_generate,
        .scale = box_architecture_scale,
        .lod = true
    });
    box_shape_register(world, &(box_shape_desc_t){
        .component = ecs_id(Stairs),
        .key = box_stairs_key,
        .generate = box_stairs_generate,
        .scale = box_architecture_scale
    });
    ecs_function(world, {
        .name = "arch_opening",
        .return_type = ecs_id(ArchOpening),
        .params = {{ .name = "entity", .type = ecs_id(ecs_entity_t) }},
        .callback = box_arch_opening_fn,
        .reactive = true
    });
}
