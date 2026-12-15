/**
 * @file animation/skin_fuse.c
 * @brief The fused surface of a Skin: the shapes of its rig with SkinFuse as signed distance
 * fields, smoothly unioned and meshed with surface nets, each vertex weighted to the bones of
 * the shapes that shape it.
 */

#include "skin_fuse.h"
#include "../geometry/paths.h"
#include <float.h>
#include <math.h>

/** Kinds of the shapes a part can be */
typedef enum skin_part_kind_t {
    SkinPartNone = 0,       /**< Not a shape a part can be */
    SkinPartSphere,         /**< Sphere or IcoSphere: radius */
    SkinPartCapsule,        /**< Capsule: radius, length */
    SkinPartCylinder,       /**< Cylinder: radius, length */
    SkinPartCone,           /**< Cone: radius, length */
    SkinPartBox,            /**< Box or RoundedBox: half extents, radius */
    SkinPartTorus,          /**< Torus: radius, tube */
    SkinPartLathe           /**< Lathe: its profile */
} skin_part_kind_t;

/** Steps per curve segment of the profile of a Lathe part */
#define BOX_SKIN_PROFILE_STEPS (8)

/** Grid points of a fused surface at most; a larger surface is meshed with larger cells */
#define BOX_SKIN_GRID_MAX (4000000)

/** Grid cells a part reaches beyond its bounds and smooth distance */
#define BOX_SKIN_GRID_MARGIN (3.0f)

/** A fused surface being meshed: the parts, the grid and the mesh it appends to */
typedef struct skin_fuse_t {
    const box_skin_part_t *parts; /**< The parts */
    int32_t part_count;     /**< Parts */
    const int32_t *parents; /**< Parent of each bone, -1 for the root */
    const vec3 *pivots;     /**< Origin of each bone */
    bool *within;           /**< Per part with a reach and bone whether the bone is the bone of
                             *   the part or passes through it */
    int32_t bone_count;     /**< Bones */
    float reach;            /**< Largest reach of a part */
    float cell;             /**< Size of a cell */
    vec3 origin;            /**< Position of grid point 0 */
    int32_t n[3];           /**< Grid points along each axis */
    float *values;          /**< The field at each grid point */
    int32_t *cells;         /**< Vertex of each cell, -1 for none */
    float *d;               /**< Scratch with a distance per part */
    int32_t first;          /**< First vertex of the surface in vertices */
    ecs_vec_t owners;       /**< int32_t, the part whose material each vertex from first has */
    ecs_map_t splits;       /**< Edge of two vertices to the first of the two vertices made
                             *   where the border of their parts crosses it */
    ecs_vec_t *vertices;    /**< box_vertex_t the mesh is appended to */
    ecs_vec_t *data;        /**< vec4, BOX_SKIN_DATA per vertex */
    ecs_vec_t *indices;     /**< uint32_t */
} skin_fuse_t;

/** Get the local bounds of a part.
 *
 * @param p The part
 * @param min Receives the minimum
 * @param max Receives the maximum
 */
static void box_skin_part_local_bounds(
    const box_skin_part_t *p,
    vec3 min,
    vec3 max)
{
    float r = p->params[0], h = p->params[1] * 0.5f;
    switch (p->kind) {
    case SkinPartSphere:
        glm_vec3_fill(max, r);
        break;
    case SkinPartCapsule:
        glm_vec3_copy((vec3){ r, h + r, r }, max);
        break;
    case SkinPartCylinder:
    case SkinPartCone:
        glm_vec3_copy((vec3){ r, h, r }, max);
        break;
    case SkinPartBox:
        glm_vec3_copy((vec3){ p->params[0], p->params[1], p->params[2] }, max);
        break;
    case SkinPartTorus:
        glm_vec3_copy((vec3){ r + p->params[1], p->params[1], r + p->params[1] }, max);
        break;
    case SkinPartLathe:
        glm_vec3_copy((vec3){ p->params[0], p->vmax, p->params[0] }, max);
        break;
    default:
        glm_vec3_zero(max);
        break;
    }

    glm_vec3_negate_to(max, min);
    if (p->kind == SkinPartLathe) {
        min[1] = p->vmin;
    }
}

/** Sample the profile of a Lathe into a part: its points, its largest radius and its heights.
 *
 * @param world The world
 * @param lathe The Lathe
 * @param p The part
 * @return False when the profile has no points
 */
static bool box_skin_part_profile(
    const ecs_world_t *world,
    const Lathe *lathe,
    box_skin_part_t *p)
{
    int32_t i, count;
    ecs_vec_init_t(NULL, &p->profile, vec2, 0);
    if (!lathe->profile || !box_path2_sample_steps(world, lathe->profile,
        BOX_SKIN_PROFILE_STEPS, &p->profile))
    {
        count = 0;
    } else {
        count = ecs_vec_count(&p->profile);
    }

    const vec2 *pts = ecs_vec_first(&p->profile);
    p->params[0] = 0.0f;
    p->vmin = FLT_MAX;
    p->vmax = -FLT_MAX;
    for (i = 0; i < count; i ++) {
        p->params[0] = glm_max(p->params[0], fabsf(pts[i][0]));
        p->vmin = glm_min(p->vmin, pts[i][1]);
        p->vmax = glm_max(p->vmax, pts[i][1]);
    }

    return count >= 2;
}

/** Read the shape of an entity into a part.
 *
 * @param world The world
 * @param e The entity
 * @param p The part
 * @return False when the entity has no shape a part can be
 */
static bool box_skin_part_shape(
    const ecs_world_t *world,
    ecs_entity_t e,
    box_skin_part_t *p)
{
    const Sphere *sphere = ecs_get(world, e, Sphere);
    const IcoSphere *ico = ecs_get(world, e, IcoSphere);
    const Capsule *capsule = ecs_get(world, e, Capsule);
    const Cylinder *cylinder = ecs_get(world, e, Cylinder);
    const Cone *cone = ecs_get(world, e, Cone);
    const Box *box = ecs_get(world, e, Box);
    const RoundedBox *rbox = ecs_get(world, e, RoundedBox);
    const Torus *torus = ecs_get(world, e, Torus);
    const Lathe *lathe = ecs_get(world, e, Lathe);
    bool result = true;
    if (sphere || ico) {
        p->kind = SkinPartSphere;
        p->params[0] = sphere ? sphere->radius : ico->radius;
    } else if (capsule) {
        p->kind = SkinPartCapsule;
        glm_vec2_copy((vec2){ capsule->radius, capsule->length }, p->params);
    } else if (cylinder) {
        p->kind = SkinPartCylinder;
        glm_vec2_copy((vec2){ cylinder->radius, cylinder->length }, p->params);
    } else if (cone) {
        p->kind = SkinPartCone;
        glm_vec2_copy((vec2){ cone->radius, cone->length }, p->params);
    } else if (box || rbox) {
        p->kind = SkinPartBox;
        glm_vec4_copy(box ? (vec4){ box->x * 0.5f, box->y * 0.5f, box->z * 0.5f, 0.0f }
            : (vec4){ rbox->x * 0.5f, rbox->y * 0.5f, rbox->z * 0.5f, rbox->radius }, p->params);
    } else if (torus) {
        p->kind = SkinPartTorus;
        glm_vec2_copy((vec2){ torus->radius, torus->tube }, p->params);
    } else if (lathe) {
        p->kind = SkinPartLathe;
        result = box_skin_part_profile(world, lathe, p);
    } else {
        result = false;
    }

    return result;
}

/** Make the bounds of a part in the space of the rig from its local bounds.
 *
 * @param p The part, with its model
 * @param model Its transform relative to the root of the rig
 */
static void box_skin_part_bounds(
    box_skin_part_t *p,
    const mat4 model)
{
    vec3 lmin, lmax;
    int32_t k;
    box_skin_part_local_bounds(p, lmin, lmax);
    if (p->kind != SkinPartLathe) {
        p->vmin = lmin[1];
        p->vmax = lmax[1];
    }

    glm_vec3_fill(p->min, FLT_MAX);
    glm_vec3_fill(p->max, -FLT_MAX);
    for (k = 0; k < 8; k ++) {
        vec3 corner = {
            (k & 1) ? lmax[0] : lmin[0], (k & 2) ? lmax[1] : lmin[1], (k & 4) ? lmax[2] : lmin[2]
        };
        vec3 at;
        glm_mat4_mulv3(ECS_CONST_CAST(vec4*, model), corner, 1.0f, at);
        glm_vec3_minv(p->min, at, p->min);
        glm_vec3_maxv(p->max, at, p->max);
    }
}

bool box_skin_part_init(
    const ecs_world_t *world,
    ecs_entity_t e,
    const mat4 model,
    int32_t bone,
    box_skin_part_t *out)
{
    const SkinFuse *fuse = ecs_get(world, e, SkinFuse);
    const Rgb *rgb = ecs_get(world, e, Rgb);
    const PbrMaterial *pbr = ecs_get(world, e, PbrMaterial);
    const PbrTextures *maps = ecs_get(world, e, PbrTextures);
    Rgb color = rgb ? *rgb : (Rgb){ 204, 204, 204 };
    bool textured = maps && (maps->albedo || maps->emissive || maps->orm || maps->normal);
    bool result = false;
    ecs_os_zeromem(out);
    if (fuse && box_skin_part_shape(world, e, out)) {
        mat3 basis;
        glm_mat4_pick3(ECS_CONST_CAST(vec4*, model), basis);
        out->scale = glm_min(glm_vec3_norm(basis[0]),
            glm_min(glm_vec3_norm(basis[1]), glm_vec3_norm(basis[2])));
        result = out->scale > FLT_EPSILON && fabsf(glm_mat3_det(basis)) > FLT_EPSILON;
    }

    if (result) {
        out->bone = bone;
        out->smooth = glm_max(fuse->smooth, 0.0f);
        out->reach = glm_max(fuse->reach, 0.0f);
        glm_mat4_inv(ECS_CONST_CAST(vec4*, model), out->inverse);
        glm_vec4_copy((vec4){ box_srgb8_to_linear(color.r), box_srgb8_to_linear(color.g),
            box_srgb8_to_linear(color.b), pbr ? pbr->roughness : 1.0f }, out->shade);
        glm_vec4_copy((vec4){ pbr ? pbr->metallic : 0.0f, textured ? 1.0f : 0.0f, 0.0f, 0.0f },
            out->extra);
        box_skin_part_bounds(out, model);
    } else {
        box_skin_part_fini(out);
    }

    return result;
}

void box_skin_part_fini(
    box_skin_part_t *part)
{
    if (part->kind == SkinPartLathe) {
        ecs_vec_fini_t(NULL, &part->profile, vec2);
    }

    part->kind = SkinPartNone;
}

/** Signed distance from a point in the (radius, height) plane to the solid a Lathe profile
 * turns: the distance to its segments off the axis, negative inside the profile closed along
 * the axis.
 *
 * @param p The part
 * @param q The point, its radius in x
 * @return The distance
 */
static float box_skin_lathe_sdf(
    const box_skin_part_t *p,
    const vec2 q)
{
    const vec2 *pts = ecs_vec_first(&p->profile);
    int32_t i, count = ecs_vec_count(&p->profile);
    float best = FLT_MAX;
    bool inside = false;
    for (i = 0; i < count; i ++) {
        const float *a = pts[i];
        const float *b = pts[(i + 1) % count];
        if ((a[1] > q[1]) != (b[1] > q[1]) &&
            q[0] < (b[0] - a[0]) * (q[1] - a[1]) / (b[1] - a[1]) + a[0])
        {
            inside = !inside;
        }

        bool axis = fabsf(a[0]) < 1e-5f && fabsf(b[0]) < 1e-5f;
        if (i + 1 < count && !axis) {
            vec2 ab = { b[0] - a[0], b[1] - a[1] }, aq = { q[0] - a[0], q[1] - a[1] };
            float t = glm_clamp(glm_vec2_dot(aq, ab) / glm_max(glm_vec2_dot(ab, ab), 1e-12f),
                0.0f, 1.0f);
            vec2 d = { aq[0] - ab[0] * t, aq[1] - ab[1] * t };
            best = glm_min(best, glm_vec2_dot(d, d));
        }
    }

    best = sqrtf(best);

    return inside ? -best : best;
}

/** Signed distance from a point in the local space of a part to its shape.
 *
 * @param p The part
 * @param q The point
 * @return The distance in local units
 */
static float box_skin_part_local_sdf(
    const box_skin_part_t *p,
    const vec3 q)
{
    float r = p->params[0], h = p->params[1] * 0.5f, result = FLT_MAX;
    float rho = sqrtf(q[0] * q[0] + q[2] * q[2]);
    switch (p->kind) {
    case SkinPartSphere:
        result = glm_vec3_norm(ECS_CONST_CAST(float*, q)) - r;
        break;
    case SkinPartCapsule: {
        float y = q[1] - glm_clamp(q[1], -h, h);
        result = sqrtf(rho * rho + y * y) - r;
        break;
    }
    case SkinPartCylinder:
    case SkinPartCone: {
        float radius = p->kind == SkinPartCone ? r * glm_clamp(0.5f - q[1] / (2.0f * h), 0, 1) : r;
        float slope = p->kind == SkinPartCone ? 2.0f * h / sqrtf(r * r + 4.0f * h * h) : 1.0f;
        vec2 d = { (rho - radius) * slope, fabsf(q[1]) - h };
        result = glm_min(glm_max(d[0], d[1]), 0.0f) +
            sqrtf(glm_max(d[0], 0.0f) * glm_max(d[0], 0.0f) + glm_max(d[1], 0.0f) *
            glm_max(d[1], 0.0f));
        break;
    }
    case SkinPartBox: {
        float rr = glm_min(p->params[3], glm_min(p->params[0], glm_min(p->params[1],
            p->params[2])));
        vec3 d = { fabsf(q[0]) - p->params[0] + rr, fabsf(q[1]) - p->params[1] + rr,
            fabsf(q[2]) - p->params[2] + rr };
        vec3 o = { glm_max(d[0], 0.0f), glm_max(d[1], 0.0f), glm_max(d[2], 0.0f) };
        result = glm_vec3_norm(o) + glm_min(glm_max(d[0], glm_max(d[1], d[2])), 0.0f) - rr;
        break;
    }
    case SkinPartTorus: {
        float x = rho - r;
        result = sqrtf(x * x + q[1] * q[1]) - p->params[1];
        break;
    }
    case SkinPartLathe:
        result = box_skin_lathe_sdf(p, (vec2){ rho, q[1] });
        break;
    default:
        break;
    }

    return result;
}

/** Signed distance from a point of the rig to the shape of a part.
 *
 * @param p The part
 * @param at The point
 * @param local Receives the point in the local space of the part, NULL to not receive it
 * @return The distance
 */
static float box_skin_part_sdf(
    const box_skin_part_t *p,
    const vec3 at,
    vec3 local)
{
    vec3 q;
    glm_mat4_mulv3(ECS_CONST_CAST(vec4*, p->inverse), ECS_CONST_CAST(float*, at), 1.0f, q);
    if (local) {
        glm_vec3_copy(q, local);
    }

    return box_skin_part_local_sdf(p, q) * p->scale;
}

/** Whether a point is within the reach of a part, beyond which it does not change the field.
 *
 * @param p The part
 * @param at The point
 * @param reach Distance beyond its bounds
 * @return True when the point is within its reach
 */
static bool box_skin_part_reaches(
    const box_skin_part_t *p,
    const vec3 at,
    float reach)
{
    return at[0] >= p->min[0] - reach && at[0] <= p->max[0] + reach &&
        at[1] >= p->min[1] - reach && at[1] <= p->max[1] + reach &&
        at[2] >= p->min[2] - reach && at[2] <= p->max[2] + reach;
}

/** The fused field at a point: the parts unioned in order, each blended over its smooth
 * distance into the parts before it.
 *
 * @param f The fused surface
 * @param at The point
 * @return The signed distance, positive outside, at least the reach of the parts far away
 */
static float box_skin_field(
    const skin_fuse_t *f,
    const vec3 at)
{
    float reach = BOX_SKIN_GRID_MARGIN * f->cell, result = reach;
    int32_t i;
    for (i = 0; i < f->part_count; i ++) {
        const box_skin_part_t *p = &f->parts[i];
        if (!box_skin_part_reaches(p, at, p->smooth + reach)) {
            continue;
        }

        float d = box_skin_part_sdf(p, at, NULL), k = p->smooth;
        if (k > 0.0f) {
            float h = glm_max(k - fabsf(result - d), 0.0f) / k;
            result = glm_min(result, d) - h * h * k * 0.25f;
        } else {
            result = glm_min(result, d);
        }
    }

    return result;
}

/** The gradient of the fused field at a point, by central differences.
 *
 * @param f The fused surface
 * @param at The point
 * @param out Receives the gradient
 */
static void box_skin_gradient(
    const skin_fuse_t *f,
    const vec3 at,
    vec3 out)
{
    float e = f->cell * 0.1f;
    int32_t a;
    for (a = 0; a < 3; a ++) {
        vec3 lo, hi;
        glm_vec3_copy(ECS_CONST_CAST(float*, at), lo);
        glm_vec3_copy(ECS_CONST_CAST(float*, at), hi);
        lo[a] -= e;
        hi[a] += e;
        out[a] = (box_skin_field(f, hi) - box_skin_field(f, lo)) / (2.0f * e);
    }
}

/** Size the grid of a fused surface around its parts, with larger cells when it would hold
 * more than BOX_SKIN_GRID_MAX points.
 *
 * @param f The fused surface, with its parts and cell size
 * @return False when the parts have no extent
 */
static bool box_skin_grid(
    skin_fuse_t *f)
{
    vec3 min, max, size;
    int32_t i, a;
    bool result = false;
    glm_vec3_fill(min, FLT_MAX);
    glm_vec3_fill(max, -FLT_MAX);
    for (i = 0; i < f->part_count; i ++) {
        vec3 lo, hi;
        glm_vec3_subs(ECS_CONST_CAST(float*, f->parts[i].min), f->parts[i].smooth, lo);
        glm_vec3_adds(ECS_CONST_CAST(float*, f->parts[i].max), f->parts[i].smooth, hi);
        glm_vec3_minv(min, lo, min);
        glm_vec3_maxv(max, hi, max);
    }

    glm_vec3_sub(max, min, size);
    if (!(size[0] > 0.0f && size[1] > 0.0f && size[2] > 0.0f)) {
        goto done;
    }

    while ((size[0] / f->cell + 8.0f) * (size[1] / f->cell + 8.0f) *
        (size[2] / f->cell + 8.0f) > (float)BOX_SKIN_GRID_MAX)
    {
        f->cell *= 1.25f;
    }

    for (a = 0; a < 3; a ++) {
        f->n[a] = (int32_t)ceilf(size[a] / f->cell) + 7;
        f->origin[a] = min[a] - 3.0f * f->cell;
    }

    result = true;
done:
    return result;
}

/** Index of a grid point.
 *
 * @param f The fused surface
 * @param x The x of the point
 * @param y The y of the point
 * @param z The z of the point
 * @return The index
 */
static int32_t box_skin_at(
    const skin_fuse_t *f,
    int32_t x,
    int32_t y,
    int32_t z)
{
    return (z * f->n[1] + y) * f->n[0] + x;
}

/** Evaluate the field at every point of the grid.
 *
 * @param f The fused surface
 */
static void box_skin_sample_grid(
    skin_fuse_t *f)
{
    int32_t x, y, z;
    f->values = ecs_os_malloc_n(float, f->n[0] * f->n[1] * f->n[2]);
    for (z = 0; z < f->n[2]; z ++) {
        for (y = 0; y < f->n[1]; y ++) {
            for (x = 0; x < f->n[0]; x ++) {
                vec3 at = { f->origin[0] + (float)x * f->cell, f->origin[1] + (float)y * f->cell,
                    f->origin[2] + (float)z * f->cell };
                f->values[box_skin_at(f, x, y, z)] = box_skin_field(f, at);
            }
        }
    }
}

/** Distance from a point to the nearest segment of a bone: from its origin to the origin of
 * each bone below it, or to its origin without one.
 *
 * @param f The fused surface
 * @param bone The bone
 * @param at The point
 * @return The distance
 */
static float box_skin_bone_distance(
    const skin_fuse_t *f,
    int32_t bone,
    const vec3 at)
{
    float result = glm_vec3_distance(ECS_CONST_CAST(float*, f->pivots[bone]),
        ECS_CONST_CAST(float*, at));
    int32_t i;
    for (i = 0; i < f->bone_count; i ++) {
        if (f->parents[i] != bone) {
            continue;
        }

        vec3 ab, ap, q;
        glm_vec3_sub(ECS_CONST_CAST(float*, f->pivots[i]),
            ECS_CONST_CAST(float*, f->pivots[bone]), ab);
        glm_vec3_sub(ECS_CONST_CAST(float*, at), ECS_CONST_CAST(float*, f->pivots[bone]), ap);
        float t = glm_clamp(glm_vec3_dot(ap, ab) / glm_max(glm_vec3_dot(ab, ab), 1e-12f),
            0.0f, 1.0f);
        glm_vec3_scale(ab, t, q);
        result = glm_min(result, glm_vec3_distance(ap, q));
    }

    return result;
}

/** Find for each part with a reach the bones it follows: its own bone, and the bones whose
 * segments pass through it, such as the legs in a skirt.
 *
 * @param f The fused surface
 */
static void box_skin_fuse_within(
    skin_fuse_t *f)
{
    int32_t i, b, c, k, count = f->bone_count;
    f->within = ecs_os_calloc_n(bool, f->part_count * count);
    for (i = 0; i < f->part_count; i ++) {
        const box_skin_part_t *p = &f->parts[i];
        for (b = 0; b < count && p->reach > 0.0f; b ++) {
            bool *in = &f->within[i * count + b];
            *in = b == p->bone ||
                box_skin_part_sdf(p, f->pivots[b], NULL) < 0.0f;
            for (c = 0; c < count && !*in; c ++) {
                for (k = 1; k <= 16 && f->parents[c] == b && !*in; k ++) {
                    vec3 at;
                    glm_vec3_lerp(ECS_CONST_CAST(float*, f->pivots[b]),
                        ECS_CONST_CAST(float*, f->pivots[c]), (float)k / 16.0f, at);
                    *in = box_skin_part_sdf(p, at, NULL) < 0.0f;
                }
            }
        }
    }
}

/** Add a bone to the bones of a vertex with a weight: the larger of its weights when the
 * vertex has the bone, in place of the lightest bone when the bone weighs more.
 *
 * @param bones The bones of the vertex
 * @param weights Their weights, 0 for an unused one
 * @param bone The bone
 * @param w Its weight
 */
static void box_skin_fuse_influence(
    vec4 bones,
    vec4 weights,
    int32_t bone,
    float w)
{
    int32_t k, least = 0;
    for (k = 0; k < BOX_SKIN_INFLUENCES; k ++) {
        if (weights[k] > 0.0f && (int32_t)bones[k] == bone) {
            weights[k] = glm_max(weights[k], w);
            goto done;
        }

        least = weights[k] < weights[least] ? k : least;
    }

    if (w > weights[least]) {
        bones[least] = (float)bone;
        weights[least] = w;
    }

done:
    return;
}

/** Weigh a vertex of a part with a reach to the bones it follows within the reach, by the
 * distance to their segments.
 *
 * @param f The fused surface
 * @param nearest Index of the nearest part
 * @param at The vertex
 * @param bones Receives the bones
 * @param weights Receives their weights
 */
static void box_skin_fuse_reach(
    const skin_fuse_t *f,
    int32_t nearest,
    const vec3 at,
    vec4 bones,
    vec4 weights)
{
    const box_skin_part_t *n = &f->parts[nearest];
    const bool *within = &f->within[nearest * f->bone_count];
    int32_t b;
    for (b = 0; b < f->bone_count; b ++) {
        float d = within[b] ? box_skin_bone_distance(f, b, at) : n->reach;
        if (d < n->reach) {
            float t = 1.0f - d / n->reach;
            box_skin_fuse_influence(bones, weights, b, t * t);
        }
    }
}

/** Weigh a vertex of a fused surface to the bones of the parts that shape it: each part near
 * as close as the nearest, of its bone, the bone above it or a bone below it, by how close;
 * for a nearest part with a reach, the bones of the parts within its reach.
 *
 * @param f The fused surface
 * @param nearest Index of the nearest part
 * @param at The vertex
 * @param d The distance to each part, FLT_MAX for a part out of reach
 * @param bones Receives the bones
 * @param weights Receives their weights, which add up to 1
 */
static void box_skin_fuse_weigh(
    const skin_fuse_t *f,
    int32_t nearest,
    const vec3 at,
    const float *d,
    vec4 bones,
    vec4 weights)
{
    const box_skin_part_t *n = &f->parts[nearest];
    int32_t i, k;
    float total = 0.0f;
    glm_vec4_zero(bones);
    glm_vec4_zero(weights);
    if (n->reach > 0.0f) {
        box_skin_fuse_reach(f, nearest, at, bones, weights);
    }

    for (i = 0; i < f->part_count && n->reach <= 0.0f; i ++) {
        const box_skin_part_t *p = &f->parts[i];
        int32_t b = p->bone;
        bool near = b == n->bone || b == f->parents[n->bone] || f->parents[b] == n->bone;
        float k2 = glm_max(glm_max(p->smooth, n->smooth), f->cell);
        float t = d[i] == FLT_MAX ? 1.0f : glm_clamp((d[i] - d[nearest]) / k2, 0.0f, 1.0f);
        float w = (1.0f - t) * (1.0f - t);
        if (near && w > 0.0f) {
            box_skin_fuse_influence(bones, weights, b, w);
        }
    }

    for (k = 0; k < BOX_SKIN_INFLUENCES; k ++) {
        total += weights[k];
    }

    if (total > 0.0f) {
        glm_vec4_scale(weights, 1.0f / total, weights);
    } else {
        bones[0] = (float)n->bone;
        weights[0] = 1.0f;
    }
}

/** Move a point onto the fused field with Newton steps along its gradient.
 *
 * @param f The fused surface
 * @param at The point, receives the point on the field
 */
static void box_skin_project(
    const skin_fuse_t *f,
    vec3 at)
{
    vec3 g, step;
    int32_t i;
    for (i = 0; i < 2; i ++) {
        float value = box_skin_field(f, at), len;
        box_skin_gradient(f, at, g);
        len = glm_vec3_norm2(g);
        if (len > 1e-8f) {
            glm_vec3_scale(g, glm_clamp(value / len, -f->cell, f->cell), step);
            glm_vec3_sub(at, step, at);
        }
    }
}

/** Give a vertex the uv and the material of a part: the uv around the axis of the part and
 * along its height, its linear color, roughness, metallic and whether it shows textures.
 *
 * @param f The fused surface
 * @param part The part
 * @param out The vertex
 * @param data The data of the vertex
 */
static void box_skin_material(
    const skin_fuse_t *f,
    int32_t part,
    box_vertex_t *out,
    vec4 *data)
{
    const box_skin_part_t *p = &f->parts[part];
    vec3 local;
    box_skin_part_sdf(p, out->position, local);
    out->uv[0] = atan2f(-local[0], -local[2]) / (2.0f * GLM_PIf) + 0.5f;
    out->uv[1] = p->vmax > p->vmin ? (p->vmax - local[1]) / (p->vmax - p->vmin) : 0.0f;
    glm_vec4_copy(ECS_CONST_CAST(float*, p->shade), data[2]);
    glm_vec4_copy(ECS_CONST_CAST(float*, p->extra), data[3]);
}

/** Append a vertex of the surface at a point on it, with its normal, its bones, and the uv and
 * material of a part.
 *
 * @param f The fused surface
 * @param at The point
 * @param part The part whose material it gets, -1 for its nearest part
 * @return The vertex
 */
static int32_t box_skin_emit(
    skin_fuse_t *f,
    const vec3 at,
    int32_t part)
{
    int32_t i, nearest = 0, result = ecs_vec_count(f->vertices);
    for (i = 0; i < f->part_count; i ++) {
        const box_skin_part_t *p = &f->parts[i];
        f->d[i] = box_skin_part_reaches(p, at, p->smooth + f->cell + f->reach)
            ? box_skin_part_sdf(p, at, NULL) : FLT_MAX;
        nearest = f->d[i] < f->d[nearest] ? i : nearest;
    }

    box_vertex_t *out = ecs_vec_append_t(NULL, f->vertices, box_vertex_t);
    vec4 *data = ecs_vec_grow_t(NULL, f->data, vec4, BOX_SKIN_DATA);
    ecs_os_zeromem(out);
    glm_vec3_copy(ECS_CONST_CAST(float*, at), out->position);
    box_skin_gradient(f, at, out->normal);
    glm_vec3_normalize(out->normal);
    box_skin_fuse_weigh(f, nearest, at, f->d, data[0], data[1]);
    part = part < 0 ? nearest : part;
    box_skin_material(f, part, out, data);
    *ecs_vec_append_t(NULL, &f->owners, int32_t) = part;

    return result;
}

/** Make the vertex of a cell of the grid the field crosses: the mean of the crossings of its
 * edges, projected onto the field, with the material of its nearest part.
 *
 * @param f The fused surface
 * @param x The x of the cell
 * @param y The y of the cell
 * @param z The z of the cell
 * @return The vertex, -1 when the field does not cross the cell
 */
static int32_t box_skin_cell_vertex(
    skin_fuse_t *f,
    int32_t x,
    int32_t y,
    int32_t z)
{
    static const int32_t edges[12][2] = {
        {0, 1}, {2, 3}, {4, 5}, {6, 7}, {0, 2}, {1, 3}, {4, 6}, {5, 7}, {0, 4}, {1, 5},
        {2, 6}, {3, 7}
    };
    float v[8];
    vec3 sum = {0}, at;
    int32_t i, crossings = 0, result = -1;
    for (i = 0; i < 8; i ++) {
        v[i] = f->values[box_skin_at(f, x + (i & 1), y + ((i >> 1) & 1), z + ((i >> 2) & 1))];
    }

    for (i = 0; i < 12; i ++) {
        int32_t a = edges[i][0], b = edges[i][1];
        if ((v[a] < 0.0f) == (v[b] < 0.0f)) {
            continue;
        }

        float t = v[a] / (v[a] - v[b]);
        vec3 pa = { (float)(a & 1), (float)((a >> 1) & 1), (float)((a >> 2) & 1) };
        vec3 pb = { (float)(b & 1), (float)((b >> 1) & 1), (float)((b >> 2) & 1) };
        vec3 p;
        glm_vec3_lerp(pa, pb, t, p);
        glm_vec3_add(sum, p, sum);
        crossings ++;
    }

    if (crossings) {
        glm_vec3_scale(sum, f->cell / (float)crossings, sum);
        glm_vec3_add(sum, (vec3){ f->origin[0] + (float)x * f->cell,
            f->origin[1] + (float)y * f->cell, f->origin[2] + (float)z * f->cell }, at);
        box_skin_project(f, at);
        result = box_skin_emit(f, at, -1);
    }

    return result;
}

/** Make the vertices of the cells of the grid the field crosses.
 *
 * @param f The fused surface
 */
static void box_skin_cell_vertices(
    skin_fuse_t *f)
{
    int32_t x, y, z, cx = f->n[0] - 1, cy = f->n[1] - 1, cz = f->n[2] - 1;
    f->cells = ecs_os_malloc_n(int32_t, cx * cy * cz);
    for (z = 0; z < cz; z ++) {
        for (y = 0; y < cy; y ++) {
            for (x = 0; x < cx; x ++) {
                f->cells[(z * cy + y) * cx + x] = box_skin_cell_vertex(f, x, y, z);
            }
        }
    }
}

/** Append the two triangles of a quad of four vertices, split along its shorter diagonal.
 *
 * @param f The fused surface
 * @param q The vertices in counter-clockwise order seen from outside
 */
static void box_skin_quad(
    skin_fuse_t *f,
    const int32_t q[4])
{
    const box_vertex_t *v = ecs_vec_first(f->vertices);
    uint32_t *out;
    if (q[0] < 0 || q[1] < 0 || q[2] < 0 || q[3] < 0) {
        goto done;
    }

    out = ecs_vec_grow_t(NULL, f->indices, uint32_t, 6);
    if (glm_vec3_distance2(ECS_CONST_CAST(float*, v[q[0]].position),
        ECS_CONST_CAST(float*, v[q[2]].position)) <=
        glm_vec3_distance2(ECS_CONST_CAST(float*, v[q[1]].position),
        ECS_CONST_CAST(float*, v[q[3]].position)))
    {
        uint32_t t[6] = { q[0], q[1], q[2], q[0], q[2], q[3] };
        ecs_os_memcpy_n(out, t, uint32_t, 6);
    } else {
        uint32_t t[6] = { q[0], q[1], q[3], q[1], q[2], q[3] };
        ecs_os_memcpy_n(out, t, uint32_t, 6);
    }

done:
    return;
}

/** Append the quads around the edges of the grid the field crosses, along one axis: the four
 * cells around each such edge, facing away from its inside end.
 *
 * @param f The fused surface
 * @param axis The axis of the edges
 */
static void box_skin_quads(
    skin_fuse_t *f,
    int32_t axis)
{
    int32_t u = (axis + 1) % 3, w = (axis + 2) % 3, p[3], k;
    int32_t cx = f->n[0] - 1, cy = f->n[1] - 1;
    for (p[2] = 1; p[2] < f->n[2] - 1; p[2] ++) {
        for (p[1] = 1; p[1] < f->n[1] - 1; p[1] ++) {
            for (p[0] = 1; p[0] < f->n[0] - 1; p[0] ++) {
                int32_t e[3] = { p[0], p[1], p[2] };
                e[axis] ++;
                if (e[axis] >= f->n[axis] - 1) {
                    continue;
                }

                float a = f->values[box_skin_at(f, p[0], p[1], p[2])];
                float b = f->values[box_skin_at(f, e[0], e[1], e[2])];
                if ((a < 0.0f) == (b < 0.0f)) {
                    continue;
                }

                int32_t q[4], c[4][3];
                static const int32_t du[4] = { -1, 0, 0, -1 }, dw[4] = { -1, -1, 0, 0 };
                for (k = 0; k < 4; k ++) {
                    c[k][0] = p[0];
                    c[k][1] = p[1];
                    c[k][2] = p[2];
                    c[k][u] += du[k];
                    c[k][w] += dw[k];
                    q[k] = f->cells[(c[k][2] * cy + c[k][1]) * cx + c[k][0]];
                }

                if (b < 0.0f) {
                    int32_t t = q[1];
                    q[1] = q[3];
                    q[3] = t;
                }

                box_skin_quad(f, q);
            }
        }
    }
}

/** Get the two vertices where the border between two parts crosses an edge, made on first use:
 * at the point where the two parts are equally near, one with the material of each part, the
 * one of the part with the lower index first.
 *
 * @param f The fused surface
 * @param a A vertex of the edge
 * @param b The other vertex of the edge
 * @param pa The part of a
 * @param pb The part of b
 * @return The vertex with the material of pa
 */
static int32_t box_skin_crossing(
    skin_fuse_t *f,
    int32_t a,
    int32_t b,
    int32_t pa,
    int32_t pb)
{
    uint64_t key = a < b ? ((uint64_t)a << 32) | (uint32_t)b : ((uint64_t)b << 32) | (uint32_t)a;
    ecs_map_val_t *val = ecs_map_get(&f->splits, key);
    int32_t first;
    if (val) {
        first = (int32_t)*val;
    } else {
        const box_skin_part_t *p0 = &f->parts[pa], *p1 = &f->parts[pb];
        vec3 va, vb, at;
        glm_vec3_copy(ecs_vec_get_t(f->vertices, box_vertex_t, a)->position, va);
        glm_vec3_copy(ecs_vec_get_t(f->vertices, box_vertex_t, b)->position, vb);
        float ga = box_skin_part_sdf(p0, va, NULL) - box_skin_part_sdf(p1, va, NULL);
        float gb = box_skin_part_sdf(p0, vb, NULL) - box_skin_part_sdf(p1, vb, NULL);
        float t = ga != gb ? glm_clamp(ga / (ga - gb), 0.0f, 1.0f) : 0.5f;
        glm_vec3_lerp(va, vb, t, at);
        box_skin_project(f, at);
        first = box_skin_emit(f, at, pa < pb ? pa : pb);
        box_vertex_t copy = *ecs_vec_get_t(f->vertices, box_vertex_t, first);
        vec4 data[BOX_SKIN_DATA];
        ecs_os_memcpy_n(data, ecs_vec_get_t(f->data, vec4, first * BOX_SKIN_DATA), vec4,
            BOX_SKIN_DATA);
        box_skin_material(f, pa < pb ? pb : pa, &copy, data);
        *ecs_vec_append_t(NULL, f->vertices, box_vertex_t) = copy;
        ecs_os_memcpy_n(ecs_vec_grow_t(NULL, f->data, vec4, BOX_SKIN_DATA), data, vec4,
            BOX_SKIN_DATA);
        *ecs_vec_append_t(NULL, &f->owners, int32_t) = pa < pb ? pb : pa;
        ecs_map_insert(&f->splits, key, (ecs_map_val_t)first);
    }

    return first + (pa < pb ? 0 : 1);
}

/** Split the triangles of the surface whose vertices have two materials along the border
 * between them, so it follows the parts rather than the grid. A triangle with three materials
 * keeps its vertices.
 *
 * @param f The fused surface
 * @param start The first index of the surface
 */
static void box_skin_split(
    skin_fuse_t *f,
    int32_t start)
{
    int32_t i, count = ecs_vec_count(f->indices) - start;
    uint32_t *tris = NULL;
    if (count <= 0) {
        goto done;
    }

    tris = ecs_os_memdup_n(ecs_vec_get_t(f->indices, uint32_t, start), uint32_t, count);
    ecs_vec_set_count_t(NULL, f->indices, uint32_t, start);
    ecs_map_init(&f->splits, NULL);
    for (i = 0; i + 2 < count; i += 3) {
        int32_t v[3] = { (int32_t)tris[i], (int32_t)tris[i + 1], (int32_t)tris[i + 2] }, o[3];
        int32_t k, r = 0;
        for (k = 0; k < 3; k ++) {
            o[k] = *ecs_vec_get_t(&f->owners, int32_t, v[k] - f->first);
        }

        uint32_t *out;
        if ((o[0] == o[1] && o[1] == o[2]) ||
            (o[0] != o[1] && o[1] != o[2] && o[0] != o[2]))
        {
            out = ecs_vec_grow_t(NULL, f->indices, uint32_t, 3);
            ecs_os_memcpy_n(out, v, uint32_t, 3);
            continue;
        }

        r = o[0] != o[1] && o[0] != o[2] ? 0 : (o[1] != o[0] && o[1] != o[2] ? 1 : 2);
        int32_t a = v[r], b = v[(r + 1) % 3], c = v[(r + 2) % 3];
        int32_t pa = o[r], pb = o[(r + 1) % 3];
        int32_t ab = box_skin_crossing(f, a, b, pa, pb);
        int32_t ac = box_skin_crossing(f, a, c, pa, pb);
        int32_t ba = box_skin_crossing(f, a, b, pb, pa);
        int32_t ca = box_skin_crossing(f, a, c, pb, pa);
        out = ecs_vec_grow_t(NULL, f->indices, uint32_t, 9);
        uint32_t t[9] = {
            (uint32_t)a, (uint32_t)ab, (uint32_t)ac,
            (uint32_t)ba, (uint32_t)b, (uint32_t)c,
            (uint32_t)ba, (uint32_t)c, (uint32_t)ca
        };
        ecs_os_memcpy_n(out, t, uint32_t, 9);
    }

    ecs_map_fini(&f->splits);
    ecs_os_free(tris);
done:
    return;
}

void box_skin_fuse(
    const box_skin_part_t *parts,
    int32_t part_count,
    const int32_t *parents,
    const vec3 *pivots,
    int32_t bone_count,
    float cell,
    ecs_vec_t *vertices,
    ecs_vec_t *data,
    ecs_vec_t *indices)
{
    skin_fuse_t f = {
        .parts = parts, .part_count = part_count, .parents = parents, .pivots = pivots,
        .bone_count = bone_count, .cell = cell, .vertices = vertices, .data = data,
        .indices = indices, .first = ecs_vec_count(vertices)
    };
    int32_t axis, i, start = ecs_vec_count(indices);
    if (!part_count || !(cell > 0.0f) || !box_skin_grid(&f)) {
        goto done;
    }

    f.d = ecs_os_malloc_n(float, part_count);
    ecs_vec_init_t(NULL, &f.owners, int32_t, 0);
    for (i = 0; i < part_count; i ++) {
        f.reach = glm_max(f.reach, parts[i].reach);
    }

    box_skin_fuse_within(&f);
    box_skin_sample_grid(&f);
    box_skin_cell_vertices(&f);
    for (axis = 0; axis < 3; axis ++) {
        box_skin_quads(&f, axis);
    }

    box_skin_split(&f, start);
    ecs_os_free(f.values);
    ecs_os_free(f.cells);
    ecs_os_free(f.within);
    ecs_os_free(f.d);
    ecs_vec_fini_t(NULL, &f.owners, int32_t);
done:
    return;
}
