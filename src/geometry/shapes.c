/**
 * @file geometry/shapes.c
 * @brief Key, generator and scale functions of the built-in 3D shapes.
 */

#include "mesh_cache.h"
#include "mesh_gen.h"
#include "../types/hash.h"
#include <math.h>
#include <stddef.h>

/** Largest number of segments around an axis */
#define BOX_MAX_SEGMENTS (512)

/** Segments around the axis of a constructed round shape */
#define BOX_SEGMENTS (24)

/** Sides of a constructed NGon */
#define BOX_NGON_SIDES (6)

/** Subdivisions around the tube of a constructed Torus */
#define BOX_TORUS_RINGS (12)

/** Subdivisions per corner of a constructed RoundedBox */
#define BOX_ROUNDED_BOX_SEGMENTS (4)

/** Apply the limits to a segment count.
 *
 * @param value The authored count
 * @return The count to generate with, from 3 to BOX_MAX_SEGMENTS
 */
static int32_t box_segments(
    int32_t value)
{
    int32_t result = value < 3 ? 3 : value;

    return result > BOX_MAX_SEGMENTS ? BOX_MAX_SEGMENTS : result;
}

int32_t box_shape_lod_count(
    int32_t count,
    int32_t floor,
    int32_t level)
{
    for (int32_t i = 0; i < level; i ++) {
        int32_t half = count / 2;
        count = half > floor ? half : (count < floor ? count : floor);
    }

    return count;
}

/** Get the subdivisions of a level of detail of a count that the generator rounds up to even:
 * the even count of level 0 halved per level and rounded up to even, at least 2.
 *
 * @param segments The count of level 0, from 1 to 64
 * @param level The level
 * @return The count of the level, segments itself while it generates the mesh of level 0
 */
static int32_t box_shape_lod_even(
    int32_t segments,
    int32_t level)
{
    int32_t even = 2 * ((segments + 1) / 2 < 1 ? 1 : (segments + 1) / 2);
    int32_t count = even;
    for (int32_t i = 0; i < level; i ++) {
        count = box_shape_lod_count(count, 2, 1);
        count += count & 1;
    }

    return count == even ? segments : count;
}

/** Construct shape values whose first member is a count, set to the count in the context.
 *
 * @param ptr The components
 * @param count Number of components
 * @param ti Type info, whose context is the count
 */
static void box_shape_count_ctor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    int32_t i;
    ecs_os_memset(ptr, 0, ti->size * count);
    for (i = 0; i < count; i ++) {
        *(int32_t*)ECS_ELEM(ptr, ti->size, i) = (int32_t)(intptr_t)ti->hooks.ctx;
    }
}

/** Give a shape whose first member is a count a constructor that sets it.
 *
 * @param world The world
 * @param component The shape component
 * @param value The count
 */
static void box_shape_count_hooks(
    ecs_world_t *world,
    ecs_entity_t component,
    int32_t value)
{
    ecs_set_hooks_id(world, component, &(ecs_type_hooks_t){
        .ctor = box_shape_count_ctor,
        .ctx = (void*)(intptr_t)value
    });
}

/** Divide two sizes, returning a fallback for a divisor of zero or less.
 *
 * @param num The numerator
 * @param den The denominator
 * @param fallback The result for a divisor of zero or less
 * @return The ratio
 */
static float box_ratio(
    float num,
    float den,
    float fallback)
{
    return den > 0.0f ? num / den : fallback;
}

/** Clamp the subdivisions per rounded edge to 1..64.
 *
 * @param segments The requested subdivisions
 * @return The subdivisions
 */
static int32_t box_round_segments(
    int32_t segments)
{
    return segments < 1 ? 1 : (segments > 64 ? 64 : segments);
}

/** Quantize the proportions of a size relative to its largest dimension, at least 1 / 4096.
 *
 * @param size The size
 * @param out Receives the proportions
 * @return The largest dimension
 */
static float box_proportions(
    const vec3 size,
    vec3 out)
{
    float max = glm_max(glm_max(size[0], size[1]), size[2]);
    for (int32_t i = 0; i < 3; i ++) {
        out[i] = glm_max(box_shape_quantize(box_ratio(size[i], max, 1.0f)), 1.0f / 4096.0f);
    }

    return max;
}

/** Get the segments around the axis of a level of detail of a round shape: the segments of a
 * smooth shape halve per level down to 3, a faceted shape keeps its facets.
 *
 * @param segments The authored segments
 * @param smooth Whether the shape is smooth
 * @param level The level
 * @return The segments of the level
 */
static int32_t box_lod_segments(
    int32_t segments,
    bool smooth,
    int32_t level)
{
    int32_t result = box_segments(segments);

    return smooth ? box_shape_lod_count(result, 3, level) : result;
}

/** Scale of a shape with the layout of Box.
 *
 * @param in The shape value
 * @param scale The scale
 */
static void box_scale_xyz(
    const box_shape_input_t *in,
    vec3 scale)
{
    const Box *v = in->value;
    glm_vec3_copy((vec3){ v->x, v->y, v->z }, scale);
}

/** Scale of a flat shape with the layout of Quad.
 *
 * @param in The shape value
 * @param scale The scale
 */
static void box_scale_xy(
    const box_shape_input_t *in,
    vec3 scale)
{
    const Quad *v = in->value;
    glm_vec3_copy((vec3){ v->x, v->y, 1.0f }, scale);
}

/** Mesh of a shape without mesh parameters, the context of box_gen_fixed */
typedef enum box_fixed_mesh_t {
    BoxFixedBox,           /**< Box */
    BoxFixedQuad,          /**< Quad */
    BoxFixedTriangle,      /**< Triangle */
    BoxFixedRightTriangle, /**< RightTriangle */
    BoxFixedPrism,         /**< TrianglePrism */
    BoxFixedRightPrism,    /**< RightTrianglePrism */
    BoxFixedCount          /**< Number of fixed meshes */
} box_fixed_mesh_t;

/** Generate the mesh of a shape without mesh parameters.
 *
 * @param in The shape, whose context is its box_fixed_mesh_t
 * @param key The key
 * @param mesh The mesh
 */
static void box_gen_fixed(
    const box_shape_input_t *in,
    const box_shape_key_t *key,
    box_mesh_t *mesh)
{
    box_fixed_mesh_t kind = (box_fixed_mesh_t)(intptr_t)in->ctx;
    (void)key;
    if (kind == BoxFixedBox) {
        box_mesh_gen_box(mesh);
    } else if (kind == BoxFixedQuad) {
        box_mesh_gen_quad(mesh);
    } else if (kind == BoxFixedTriangle || kind == BoxFixedRightTriangle) {
        box_mesh_gen_triangle(mesh, kind == BoxFixedRightTriangle);
    } else {
        box_mesh_gen_triangle_prism(mesh, kind == BoxFixedRightPrism);
    }
}

/** Key of an NGon.
 *
 * @param in The shape value
 * @param key The key
 */
static void box_key_ngon(
    const box_shape_input_t *in,
    box_shape_key_t *key)
{
    key->i[0] = box_segments(((const NGon*)in->value)->sides);
}

/** Scale of an NGon.
 *
 * @param in The shape value
 * @param scale The scale
 */
static void box_scale_ngon(
    const box_shape_input_t *in,
    vec3 scale)
{
    float r = ((const NGon*)in->value)->radius;
    glm_vec3_copy((vec3){ r, r, 1.0f }, scale);
}

/** Generate an NGon mesh.
 *
 * @param in The shape value
 * @param key The key
 * @param mesh The mesh
 */
static void box_gen_ngon(
    const box_shape_input_t *in,
    const box_shape_key_t *key,
    box_mesh_t *mesh)
{
    (void)in;
    box_mesh_gen_ngon(mesh, key->i[0]);
}

/** Key of a level of a shape with the layout of Sphere.
 *
 * @param in The shape value and level
 * @param key The key
 */
static void box_key_sphere(
    const box_shape_input_t *in,
    box_shape_key_t *key)
{
    const Sphere *v = in->value;
    key->i[0] = box_lod_segments(v->segments, v->smooth, in->level);
    key->i[1] = v->smooth;
}

/** Scale of a shape with the layout of Sphere.
 *
 * @param in The shape value
 * @param scale The scale
 */
static void box_scale_sphere(
    const box_shape_input_t *in,
    vec3 scale)
{
    glm_vec3_broadcast(((const Sphere*)in->value)->radius, scale);
}

/** Generate a Sphere mesh.
 *
 * @param in The shape value
 * @param key The key
 * @param mesh The mesh
 */
static void box_gen_sphere(
    const box_shape_input_t *in,
    const box_shape_key_t *key,
    box_mesh_t *mesh)
{
    (void)in;
    box_mesh_gen_sphere(mesh, key->i[0], key->i[1]);
}

/** Generate a HemiSphere mesh.
 *
 * @param in The shape value
 * @param key The key
 * @param mesh The mesh
 */
static void box_gen_hemisphere(
    const box_shape_input_t *in,
    const box_shape_key_t *key,
    box_mesh_t *mesh)
{
    (void)in;
    box_mesh_gen_hemisphere(mesh, key->i[0], key->i[1]);
}

/** Key of a level of an IcoSphere: a smooth IcoSphere has one subdivision level less per level.
 *
 * @param in The shape value and level
 * @param key The key
 */
static void box_key_icosphere(
    const box_shape_input_t *in,
    box_shape_key_t *key)
{
    const IcoSphere *v = in->value;
    int32_t segments = v->segments < 0 ? 0 : (v->segments > 6 ? 6 : v->segments);
    key->i[0] = segments > in->level ? segments - in->level : 0;
    key->i[1] = v->smooth;
}

/** Generate an IcoSphere mesh.
 *
 * @param in The shape value
 * @param key The key
 * @param mesh The mesh
 */
static void box_gen_icosphere(
    const box_shape_input_t *in,
    const box_shape_key_t *key,
    box_mesh_t *mesh)
{
    (void)in;
    box_mesh_gen_icosphere(mesh, key->i[0], key->i[1]);
}

/** Key of a level of a shape with the layout of Cylinder.
 *
 * @param in The shape value and level
 * @param key The key
 */
static void box_key_cylinder(
    const box_shape_input_t *in,
    box_shape_key_t *key)
{
    const Cylinder *v = in->value;
    key->i[0] = box_lod_segments(v->segments, v->smooth, in->level);
    key->i[1] = v->smooth;
}

/** Scale of a shape with the layout of Cylinder.
 *
 * @param in The shape value
 * @param scale The scale
 */
static void box_scale_cylinder(
    const box_shape_input_t *in,
    vec3 scale)
{
    const Cylinder *v = in->value;
    glm_vec3_copy((vec3){ v->radius, v->length, v->radius }, scale);
}

/** Generate a Cone mesh.
 *
 * @param in The shape value
 * @param key The key
 * @param mesh The mesh
 */
static void box_gen_cone(
    const box_shape_input_t *in,
    const box_shape_key_t *key,
    box_mesh_t *mesh)
{
    (void)in;
    box_mesh_gen_frustum(mesh, key->i[0], key->i[1], 1.0f, 0.0f);
}

/** Generate a Cylinder mesh.
 *
 * @param in The shape value
 * @param key The key
 * @param mesh The mesh
 */
static void box_gen_cylinder(
    const box_shape_input_t *in,
    const box_shape_key_t *key,
    box_mesh_t *mesh)
{
    (void)in;
    box_mesh_gen_frustum(mesh, key->i[0], key->i[1], 1.0f, 1.0f);
}

/** Key of a level of a Torus.
 *
 * @param in The shape value and level
 * @param key The key
 */
static void box_key_torus(
    const box_shape_input_t *in,
    box_shape_key_t *key)
{
    const Torus *v = in->value;
    key->i[0] = box_lod_segments(v->segments, v->smooth, in->level);
    key->i[1] = box_lod_segments(v->rings, v->smooth, in->level);
    key->i[2] = v->smooth;
    key->f[0] = box_shape_quantize(box_ratio(v->tube, v->radius, 0.0f));
}

/** Scale of a Torus.
 *
 * @param in The shape value
 * @param scale The scale
 */
static void box_scale_torus(
    const box_shape_input_t *in,
    vec3 scale)
{
    glm_vec3_broadcast(((const Torus*)in->value)->radius, scale);
}

/** Generate a Torus mesh.
 *
 * @param in The shape value
 * @param key The key
 * @param mesh The mesh
 */
static void box_gen_torus(
    const box_shape_input_t *in,
    const box_shape_key_t *key,
    box_mesh_t *mesh)
{
    (void)in;
    box_mesh_gen_torus(mesh, key->i[0], key->i[1], key->i[2], key->f[0]);
}

/** Key of a level of a Capsule.
 *
 * @param in The shape value and level
 * @param key The key
 */
static void box_key_capsule(
    const box_shape_input_t *in,
    box_shape_key_t *key)
{
    const Capsule *v = in->value;
    float length = box_ratio(v->length, v->radius, 0.0f);
    key->i[0] = box_lod_segments(v->segments, v->smooth, in->level);
    key->i[1] = v->smooth;
    key->f[0] = box_shape_quantize(length > 0.0f ? length : 0.0f);
}

/** Scale of a Capsule.
 *
 * @param in The shape value
 * @param scale The scale
 */
static void box_scale_capsule(
    const box_shape_input_t *in,
    vec3 scale)
{
    glm_vec3_broadcast(((const Capsule*)in->value)->radius, scale);
}

/** Generate a Capsule mesh.
 *
 * @param in The shape value
 * @param key The key
 * @param mesh The mesh
 */
static void box_gen_capsule(
    const box_shape_input_t *in,
    const box_shape_key_t *key,
    box_mesh_t *mesh)
{
    (void)in;
    box_mesh_gen_capsule(mesh, key->i[0], key->i[1], key->f[0]);
}

/** Key of a level of a Tube.
 *
 * @param in The shape value and level
 * @param key The key
 */
static void box_key_tube(
    const box_shape_input_t *in,
    box_shape_key_t *key)
{
    const Tube *v = in->value;
    float wall = glm_clamp(box_ratio(v->thickness, v->radius, 1.0f), 0.0f, 1.0f);
    bool full = v->arc <= 0.0f || v->arc >= 2.0f * BOX_PI - 1e-4f;
    key->i[0] = box_lod_segments(v->segments, v->smooth, in->level);
    key->i[1] = v->smooth;
    key->f[0] = box_shape_quantize(wall);
    key->f[1] = full ? 0.0f : box_shape_quantize(v->arc);
}

/** Generate a Tube mesh.
 *
 * @param in The shape value
 * @param key The key
 * @param mesh The mesh
 */
static void box_gen_tube(
    const box_shape_input_t *in,
    const box_shape_key_t *key,
    box_mesh_t *mesh)
{
    (void)in;
    box_mesh_gen_tube(mesh, key->i[0], key->i[1], 1.0f - key->f[0], key->f[1]);
}

/** Key of a level of a Frustum.
 *
 * @param in The shape value and level
 * @param key The key
 */
static void box_key_frustum(
    const box_shape_input_t *in,
    box_shape_key_t *key)
{
    const Frustum *v = in->value;
    float max = glm_max(v->radius_bottom, v->radius_top);
    key->i[0] = box_lod_segments(v->segments, v->smooth, in->level);
    key->i[1] = v->smooth;
    key->f[0] = box_shape_quantize(glm_max(box_ratio(v->radius_bottom, max, 1.0f), 0.0f));
    key->f[1] = box_shape_quantize(glm_max(box_ratio(v->radius_top, max, 1.0f), 0.0f));
}

/** Scale of a Frustum.
 *
 * @param in The shape value
 * @param scale The scale
 */
static void box_scale_frustum(
    const box_shape_input_t *in,
    vec3 scale)
{
    const Frustum *v = in->value;
    float max = glm_max(glm_max(v->radius_bottom, v->radius_top), 0.0f);
    glm_vec3_copy((vec3){ max, v->length, max }, scale);
}

/** Generate a Frustum mesh.
 *
 * @param in The shape value
 * @param key The key
 * @param mesh The mesh
 */
static void box_gen_frustum(
    const box_shape_input_t *in,
    const box_shape_key_t *key,
    box_mesh_t *mesh)
{
    (void)in;
    box_mesh_gen_frustum(mesh, key->i[0], key->i[1], key->f[0], key->f[1]);
}

/** Marker in i[1] of the key of a Bevel whose edges share one radius */
#define BOX_BEVEL_UNIFORM (1)

/** Marker in i[1] of the key of a Bevel with a radius per edge */
#define BOX_BEVEL_PER_EDGE (2)

/** Key of a Bevel of a Box */
typedef struct box_bevel_key_t {
    box_shape_key_t base;          /**< Segments, marker and quantized proportions */
    float radii[BOX_BEVEL_EDGES];  /**< Quantized edge radii, zero for a shared radius */
} box_bevel_key_t;

/** Reduce a rounded edge to an even number of segments.
 *
 * @param segments Number of curve segments
 * @param level Level of detail
 * @return Segments or zero for a flat edge
 */
static int32_t box_rounded_lod_segments(
    int32_t segments,
    int32_t level)
{
    int32_t result = 0;
    if (segments > 2 && level && box_shape_lod_even(segments, level - 1) <= 2) {
        goto done;
    }

    result = box_shape_lod_even(segments, level);
done:
    return result;
}

/** Compute the projected size threshold of a rounded edge.
 *
 * @param key Mesh key
 * @return Pixel limit for switching detail
 */
static float box_rounded_lod_limit(
    const box_shape_key_t *key)
{
    float radius = key->f[3];
    if (key->i[1] == BOX_BEVEL_PER_EDGE) {
        const box_bevel_key_t *k = (const box_bevel_key_t*)key;
        for (int32_t i = 0; i < BOX_BEVEL_EDGES; i ++) {
            radius = glm_max(radius, k->radii[i]);
        }
    }

    int32_t steps = (key->i[0] + 1) / 2;
    float diameter = sqrtf(key->f[0] * key->f[0] + key->f[1] * key->f[1] + key->f[2] * key->f[2]);

    return steps > 1 && radius > 0 ? 0.5f * diameter * steps / radius : 0;
}

/** Check whether a round shape uses distance for detail selection.
 *
 * @param key Mesh key
 * @return True for distance selection
 */
static bool box_round_distance_lod(
    const box_shape_key_t *key)
{
    return key->i[1] != 0;
}

/** Compute the projected subdivision threshold of an icosphere.
 *
 * @param key Mesh key
 * @return Pixel limit for the next level
 */
static float box_icosphere_lod_limit(
    const box_shape_key_t *key)
{
    float result = 0;
    if (!key->i[0]) {
        goto done;
    }

    result = key->i[1] ? 16.0f : 6.0f * (float)(1 << (key->i[0] - 1));
done:
    return result;
}

/** Key of a box with rounded edges of one radius, as a RoundedBox and a uniform Bevel have.
 *
 * @param size The size of the box
 * @param radius The edge radius
 * @param segments The subdivisions per rounded edge
 * @param key The key
 */
static void box_key_rounded(
    const vec3 size,
    float radius,
    int32_t segments,
    box_shape_key_t *key)
{
    float smallest = 1.0f;
    vec3 proportions;
    float max = box_proportions(size, proportions);
    for (int32_t i = 0; i < 3; i ++) {
        key->f[i] = proportions[i];
        smallest = glm_min(smallest, key->f[i]);
    }

    radius = glm_clamp(box_ratio(radius, max, 0.0f), 0.0f, 0.5f * smallest);
    key->f[3] = segments ? glm_min(box_shape_quantize(radius), 0.5f * smallest) : 0.0f;
    key->i[0] = segments;
}

/** Key of a level of a RoundedBox.
 *
 * @param in The shape value and level
 * @param key The key
 */
static void box_key_rounded_box(
    const box_shape_input_t *in,
    box_shape_key_t *key)
{
    const RoundedBox *v = in->value;
    box_key_rounded((vec3){ v->x, v->y, v->z }, v->radius,
        box_rounded_lod_segments(box_round_segments(v->segments), in->level), key);
}

/** Scale of a RoundedBox.
 *
 * @param in The shape value
 * @param scale The scale
 */
static void box_scale_rounded_box(
    const box_shape_input_t *in,
    vec3 scale)
{
    const RoundedBox *v = in->value;
    glm_vec3_broadcast(glm_max(glm_max(glm_max(v->x, v->y), v->z), 0.0f), scale);
}

/** Generate a RoundedBox mesh.
 *
 * @param in The shape value
 * @param key The key
 * @param mesh The mesh
 */
static void box_gen_rounded_box(
    const box_shape_input_t *in,
    const box_shape_key_t *key,
    box_mesh_t *mesh)
{
    (void)in;
    box_mesh_gen_rounded_box(mesh, key->f, key->f[3], key->i[0]);
}

/** Get a radius that applies, with negative and non-finite radii as 0.
 *
 * @param radius The authored radius
 * @return The radius, at least 0
 */
static float box_bevel_radius(
    float radius)
{
    return isfinite(radius) && radius > 0.0f ? radius : 0.0f;
}

/** Get the edge radii of a Bevel in the order of its members, with top and bottom for the top
 * and bottom edges whose own radius is 0.
 *
 * @param bevel The bevel
 * @param radii The radii to fill, negative and non-finite radii as 0
 */
static void box_bevel_edges(
    const Bevel *bevel,
    float radii[BOX_BEVEL_EDGES])
{
    const float edges[BOX_BEVEL_EDGES] = {
        bevel->top_front, bevel->top_back, bevel->top_left, bevel->top_right,
        bevel->bottom_front, bevel->bottom_back, bevel->bottom_left, bevel->bottom_right,
        bevel->front_left, bevel->front_right, bevel->back_left, bevel->back_right
    };
    float top = box_bevel_radius(bevel->top), bottom = box_bevel_radius(bevel->bottom);
    for (int32_t i = 0; i < BOX_BEVEL_EDGES; i ++) {
        radii[i] = box_bevel_radius(edges[i]);
        if (radii[i] == 0.0f && i < 4) {
            radii[i] = top;
        } else if (radii[i] == 0.0f && i < 8) {
            radii[i] = bottom;
        }
    }
}

/** Check whether every edge of a Bevel has the same radius.
 *
 * @param bevel The bevel
 * @param radius Receives the radius of every edge
 * @return True when radius applies or the 12 edge radii are equal
 */
static bool box_bevel_uniform(
    const Bevel *bevel,
    float *radius)
{
    bool result = true;
    if (bevel->radius != 0.0f) {
        *radius = box_bevel_radius(bevel->radius);
    } else {
        float radii[BOX_BEVEL_EDGES];
        box_bevel_edges(bevel, radii);
        *radius = radii[0];
        for (int32_t i = 1; i < BOX_BEVEL_EDGES; i ++) {
            result &= radii[i] == radii[0];
        }
    }

    return result;
}

bool box_bevel_flat(
    const Bevel *bevel)
{
    float radius = 0.0f;

    return box_bevel_uniform(bevel, &radius) && radius == 0.0f;
}

/** Get the quantized proportions and edge radii of a Bevel relative to the largest size.
 *
 * @param value The Box and the Bevel
 * @param size The proportions to fill, as in the key of a RoundedBox
 * @param radii The edge radii to fill
 */
static void box_bevel_quantize(
    const box_bevel_value_t *value,
    vec3 size,
    float radii[BOX_BEVEL_EDGES])
{
    const Box *box = &value->box;
    float max = box_proportions((vec3){ box->x, box->y, box->z }, size);

    box_bevel_edges(&value->bevel, radii);
    for (int32_t i = 0; i < BOX_BEVEL_EDGES; i ++) {
        radii[i] = glm_max(box_shape_quantize(box_ratio(radii[i], max, 0.0f)), 0.0f);
    }
}

int32_t box_bevel_segments(
    const Bevel *bevel)
{
    return box_round_segments(bevel->segments);
}

float box_bevel_rim(
    const Bevel *bevel,
    float rim)
{
    return box_bevel_radius(bevel->radius != 0.0f ? bevel->radius : rim);
}

/** Key of a level of a Bevel: the key of a RoundedBox when the edges share a radius, else the
 * quantized proportions and edge radii.
 *
 * @param in The Box and the Bevel, and the level
 * @param key The key, a box_bevel_key_t
 */
static void box_key_bevel(
    const box_shape_input_t *in,
    box_shape_key_t *key)
{
    const box_bevel_value_t *v = in->value;
    int32_t segments = box_rounded_lod_segments(box_bevel_segments(&v->bevel), in->level);
    float radius = 0.0f;
    if (!segments || box_bevel_uniform(&v->bevel, &radius)) {
        box_key_rounded((vec3){ v->box.x, v->box.y, v->box.z }, radius, segments, key);
        key->i[1] = BOX_BEVEL_UNIFORM;
    } else {
        box_bevel_key_t *k = (box_bevel_key_t*)key;
        box_bevel_quantize(v, k->base.f, k->radii);
        k->base.i[0] = segments;
        k->base.i[1] = BOX_BEVEL_PER_EDGE;
    }
}

/** Scale of a Bevel, the largest size of its Box as for a RoundedBox.
 *
 * @param in The Box and the Bevel
 * @param scale The scale
 */
static void box_scale_bevel(
    const box_shape_input_t *in,
    vec3 scale)
{
    const Box *v = &((const box_bevel_value_t*)in->value)->box;
    glm_vec3_broadcast(glm_max(glm_max(glm_max(v->x, v->y), v->z), 0.0f), scale);
}

/** Generate a Bevel mesh.
 *
 * @param in The Box and the Bevel that produced the key
 * @param key The key
 * @param mesh The mesh
 */
static void box_gen_bevel(
    const box_shape_input_t *in,
    const box_shape_key_t *key,
    box_mesh_t *mesh)
{
    (void)in;
    if (key->i[1] == BOX_BEVEL_UNIFORM) {
        box_mesh_gen_rounded_box(mesh, key->f, key->f[3], key->i[0]);
    } else {
        const box_bevel_key_t *k = (const box_bevel_key_t*)key;
        box_mesh_gen_bevel(mesh, k->base.f, k->radii, key->i[0]);
    }
}

/** Check whether the Bevel of a Box rounds no edge.
 *
 * @param value The Box and the Bevel
 * @param ctx Unused
 * @return True when the Box resolves as a plain Box
 */
static bool box_bevel_box_flat(
    const void *value,
    void *ctx)
{
    (void)ctx;

    return box_bevel_flat(&((const box_bevel_value_t*)value)->bevel);
}

/** Marker in i[1] of the key of a beveled round shape */
#define BOX_BEVEL_ROUND (3)

/** Marker in i[1] of the key of a beveled prism */
#define BOX_BEVEL_PRISM (4)

/** Fill the cross section, the segments around the axis and smooth of a beveled round shape
 * from the value of its host.
 *
 * @param value The host value followed by the Bevel
 * @param out The shape, without its rims and steps
 * @return The scale radius, which the rim radii are relative to
 */
typedef float (*box_bevel_section_fn)(
    const void *value,
    box_bevel_round_t *out);

/** Host of a beveled round shape, the context of the callbacks of its Bevel variant */
typedef struct box_bevel_round_host_t {
    box_bevel_section_fn section; /**< Cross section of a value */
    ecs_size_t bevel;             /**< Offset of the Bevel in the value */
} box_bevel_round_host_t;

/** Get the cross section of a Cylinder or a Cone, which share a layout.
 *
 * @param value The Cylinder and the Bevel
 * @param cone True for a Cone
 * @param out The shape
 * @return The scale radius
 */
static float box_bevel_cylinder(
    const box_bevel_cylinder_t *value,
    bool cone,
    box_bevel_round_t *out)
{
    const Cylinder *v = &value->host;
    *out = (box_bevel_round_t){
        .segments = box_segments(v->segments),
        .smooth = v->smooth,
        .length = box_shape_quantize(box_ratio(v->length, v->radius, 0.0f)),
        .bottom = 1.0f,
        .top = cone ? 0.0f : 1.0f
    };

    return v->radius;
}

/** Get the cross section of a beveled Cylinder.
 *
 * @param value The Cylinder and the Bevel
 * @param out The shape
 * @return The scale radius
 */
static float box_bevel_cylinder_section(
    const void *value,
    box_bevel_round_t *out)
{
    return box_bevel_cylinder(value, false, out);
}

/** Get the cross section of a beveled Cone.
 *
 * @param value The Cone and the Bevel
 * @param out The shape
 * @return The scale radius
 */
static float box_bevel_cone_section(
    const void *value,
    box_bevel_round_t *out)
{
    return box_bevel_cylinder(value, true, out);
}

/** Get the cross section of a beveled Frustum.
 *
 * @param value The Frustum and the Bevel
 * @param out The shape
 * @return The scale radius
 */
static float box_bevel_frustum_section(
    const void *value,
    box_bevel_round_t *out)
{
    const Frustum *v = &((const box_bevel_frustum_t*)value)->host;
    float max = glm_max(v->radius_bottom, v->radius_top);
    *out = (box_bevel_round_t){
        .segments = box_segments(v->segments),
        .smooth = v->smooth,
        .length = box_shape_quantize(box_ratio(v->length, max, 0.0f)),
        .bottom = box_shape_quantize(glm_max(box_ratio(v->radius_bottom, max, 1.0f), 0.0f)),
        .top = box_shape_quantize(glm_max(box_ratio(v->radius_top, max, 1.0f), 0.0f))
    };

    return max;
}

/** Get the cross section of a beveled Tube.
 *
 * @param value The Tube and the Bevel
 * @param out The shape
 * @return The scale radius
 */
static float box_bevel_tube_section(
    const void *value,
    box_bevel_round_t *out)
{
    const Tube *v = &((const box_bevel_tube_t*)value)->host;
    float wall = glm_clamp(box_ratio(v->thickness, v->radius, 1.0f), 0.0f, 1.0f);
    bool full = v->arc <= 0.0f || v->arc >= 2.0f * BOX_PI - 1e-4f;
    *out = (box_bevel_round_t){
        .segments = box_segments(v->segments),
        .smooth = v->smooth,
        .length = box_shape_quantize(box_ratio(v->length, v->radius, 0.0f)),
        .bottom = 1.0f,
        .top = 1.0f,
        .inner = glm_max(1.0f - box_shape_quantize(wall), 0.0f),
        .arc = full ? 0.0f : box_shape_quantize(v->arc)
    };

    return v->radius;
}

/** Host of a beveled Cylinder */
static const box_bevel_round_host_t box_bevel_cylinder_host = {
    box_bevel_cylinder_section, (ecs_size_t)offsetof(box_bevel_cylinder_t, bevel)
};

/** Host of a beveled Cone */
static const box_bevel_round_host_t box_bevel_cone_host = {
    box_bevel_cone_section, (ecs_size_t)offsetof(box_bevel_cylinder_t, bevel)
};

/** Host of a beveled Frustum */
static const box_bevel_round_host_t box_bevel_frustum_host = {
    box_bevel_frustum_section, (ecs_size_t)offsetof(box_bevel_frustum_t, bevel)
};

/** Host of a beveled Tube */
static const box_bevel_round_host_t box_bevel_tube_host = {
    box_bevel_tube_section, (ecs_size_t)offsetof(box_bevel_tube_t, bevel)
};

/** Get the beveled round shape of a host value and its Bevel at a level of detail, or with the
 * counts of a key: the segments around the axis of a smooth shape halve per level, the steps
 * per rim halve down to 2.
 *
 * Rim radii are quantized relative to the scale radius before they are fitted to the cross
 * section, the same way for the key and the generator.
 *
 * @param in The host value followed by the Bevel, the level, and the host as context
 * @param key The key whose counts to use, NULL for the counts of the level
 * @param out The shape
 */
static void box_bevel_round_of(
    const box_shape_input_t *in,
    const box_shape_key_t *key,
    box_bevel_round_t *out)
{
    const box_bevel_round_host_t *host = in->ctx;
    const Bevel *bevel = (const Bevel*)((const char*)in->value + host->bevel);
    float radius = host->section(in->value, out);
    if (key) {
        out->segments = key->i[0];
        out->steps = key->i[1] >> 8;
    } else {
        out->segments = out->smooth ?
            box_shape_lod_count(out->segments, 3, in->level) : out->segments;
        out->steps = box_shape_lod_count(box_bevel_segments(bevel), 2, in->level);
    }

    float bottom = box_shape_quantize(box_ratio(box_bevel_rim(bevel, bevel->bottom), radius, 0));
    float top = box_shape_quantize(box_ratio(box_bevel_rim(bevel, bevel->top), radius, 0));
    out->rims[BoxRimBottomOuter] = out->rims[BoxRimBottomInner] = glm_max(bottom, 0.0f);
    out->rims[BoxRimTopOuter] = out->rims[BoxRimTopInner] = glm_max(top, 0.0f);
    if (!(radius > 0.0f) || !(out->length > 0.0f)) {
        for (int32_t r = 0; r < BoxRimCount; r ++) {
            out->rims[r] = 0.0f;
        }
    } else {
        box_bevel_round_fit(out);
    }
}

/** Key of a beveled round shape */
typedef struct box_bevel_round_key_t {
    box_shape_key_t base;  /**< Segments in i[0], steps per rim above the marker in i[1] */
    float values[5 + 2 * BoxRimCount + 1]; /**< Cross section, rims relative to the scale
                                            *   radius and to the length, and smooth */
} box_bevel_round_key_t;

/** Key of a level of a beveled round shape: its cross section, its rim radii relative to the
 * scale radius and to the length and smooth, with the segments in i[0] and the steps per rim
 * in i[1] above the marker, which the generator reads.
 *
 * @param in The host value followed by the Bevel, the level, and the host as context
 * @param key The key, a box_bevel_round_key_t
 */
static void box_key_bevel_round(
    const box_shape_input_t *in,
    box_shape_key_t *key)
{
    box_bevel_round_t shape;
    box_bevel_round_key_t *k = (box_bevel_round_key_t*)key;
    box_bevel_round_of(in, NULL, &shape);
    k->values[0] = shape.length;
    k->values[1] = shape.bottom;
    k->values[2] = shape.top;
    k->values[3] = shape.inner;
    k->values[4] = shape.arc;
    for (int32_t r = 0; r < BoxRimCount; r ++) {
        k->values[5 + 2 * r] = shape.rims[r];
        k->values[6 + 2 * r] =
            box_shape_quantize(box_ratio(shape.rims[r], shape.length, 0.0f));
    }

    k->values[5 + 2 * BoxRimCount] = shape.smooth ? 1.0f : 0.0f;
    key->i[0] = shape.segments;
    key->i[1] = BOX_BEVEL_ROUND | (shape.steps << 8);
}

/** Generate a beveled round shape mesh.
 *
 * @param in The host value followed by the Bevel that produced the key, and the host as
 * context
 * @param key The key
 * @param mesh The mesh
 */
static void box_gen_bevel_round(
    const box_shape_input_t *in,
    const box_shape_key_t *key,
    box_mesh_t *mesh)
{
    box_bevel_round_t shape;
    box_bevel_round_of(in, key, &shape);
    box_mesh_gen_bevel_round(mesh, &shape);
}

/** Check whether the Bevel of a round shape rounds no rim; a rim of radius 0 is no edge.
 *
 * @param value The host value followed by the Bevel
 * @param ctx The host
 * @return True when the host resolves as a plain host
 */
static bool box_bevel_round_flat(
    const void *value,
    void *ctx)
{
    box_bevel_round_t shape;
    bool result = true;
    box_bevel_round_of(&(box_shape_input_t){ .value = value, .ctx = ctx }, NULL, &shape);
    for (int32_t r = 0; r < BoxRimCount; r ++) {
        result &= shape.rims[r] == 0.0f;
    }

    return result;
}

/** Key of a level of a beveled TrianglePrism or RightTrianglePrism: the quantized proportions
 * and radius relative to the largest size, with a marker.
 *
 * @param in The prism and the Bevel, and the level
 * @param key The key
 */
static void box_key_bevel_prism(
    const box_shape_input_t *in,
    box_shape_key_t *key)
{
    const box_bevel_prism_t *v = in->value;
    const TrianglePrism *prism = &v->host;
    vec3 proportions;
    float max = box_proportions((vec3){ prism->x, prism->y, prism->z }, proportions);
    glm_vec3_copy(proportions, key->f);

    key->f[3] = glm_max(box_shape_quantize(box_ratio(box_bevel_radius(v->bevel.radius),
        max, 0.0f)), 0.0f);
    key->i[0] = box_shape_lod_even(box_bevel_segments(&v->bevel), in->level);
    key->i[1] = BOX_BEVEL_PRISM;
}

/** Generate a beveled TrianglePrism or RightTrianglePrism mesh.
 *
 * @param in The prism and the Bevel, with the context nonzero for a RightTrianglePrism
 * @param key The key
 * @param mesh The mesh
 */
static void box_gen_bevel_prism(
    const box_shape_input_t *in,
    const box_shape_key_t *key,
    box_mesh_t *mesh)
{
    box_mesh_gen_bevel_prism(mesh, in->ctx != NULL, key->f, key->f[3], key->i[0]);
}

/** Check whether the Bevel of a prism rounds nothing: only radius applies.
 *
 * @param value The prism and the Bevel
 * @param ctx Unused
 * @return True when the prism resolves as a plain prism
 */
static bool box_bevel_prism_flat(
    const void *value,
    void *ctx)
{
    const box_bevel_prism_t *v = value;
    box_shape_key_t key = {0};
    (void)ctx;
    box_key_bevel_prism(&(box_shape_input_t){ .value = value }, &key);

    return key.f[3] == 0.0f || !(v->host.x > 0.0f) || !(v->host.y > 0.0f) ||
        !(v->host.z > 0.0f);
}

/** Hash the count and elements of a vector into a running hash.
 *
 * @param hash The running hash
 * @param vec The vector to hash
 * @param size Size of one element
 * @return The new hash
 */
static uint64_t box_hash_vec(
    uint64_t hash,
    const ecs_vec_t *vec,
    ecs_size_t size)
{
    int32_t count = ecs_vec_count(vec);
    hash = box_hash_bytes(hash, &count, ECS_SIZEOF(count));

    return box_xxh64(hash, ecs_vec_first(vec), (size_t)count * size);
}

/** Key of a Mesh3, a hash of its contents.
 *
 * @param in The shape value
 * @param key The key
 */
static void box_key_mesh3(
    const box_shape_input_t *in,
    box_shape_key_t *key)
{
    const Mesh3 *v = in->value;
    uint64_t hash = BOX_HASH_SEED;
    hash = box_hash_vec(hash, &v->vertices, ECS_SIZEOF(vec3));
    hash = box_hash_vec(hash, &v->normals, ECS_SIZEOF(vec3));
    hash = box_hash_vec(hash, &v->uvs, ECS_SIZEOF(vec2));
    hash = box_hash_vec(hash, &v->indices, ECS_SIZEOF(uint32_t));
    hash = box_hash_vec(hash, &v->colors, ECS_SIZEOF(rgba));
    hash = box_hash_vec(hash, &v->data0, ECS_SIZEOF(vec4));
    hash = box_hash_vec(hash, &v->data1, ECS_SIZEOF(vec4));
    hash = box_hash_vec(hash, &v->data2, ECS_SIZEOF(vec4));
    hash = box_hash_vec(hash, &v->data3, ECS_SIZEOF(vec4));
    key->i[0] = (int32_t)(uint32_t)hash;
    key->i[1] = (int32_t)(uint32_t)(hash >> 32);
    key->i[2] = ecs_vec_count(&v->vertices);
    key->i[3] = ecs_vec_count(&v->indices);
    key->f[0] = (float)in->level;
}

/** Generate the mesh of a Mesh3.
 *
 * @param in The shape value
 * @param key The key
 * @param mesh The mesh
 */
static void box_gen_mesh3(
    const box_shape_input_t *in,
    const box_shape_key_t *key,
    box_mesh_t *mesh)
{
    box_mesh_gen_mesh3(mesh, in->value, (int32_t)key->f[0]);
}

/** Check whether a Mesh3 provides lower detail geometry.
 *
 * @param value Component value
 * @return Whether the mesh has detail levels
 */
static bool box_mesh3_has_lod(
    const void *value)
{
    const Mesh3 *m = value;

    return ecs_vec_count(&m->vertices) >= 4 && ecs_vec_count(&m->indices) >= 12 &&
        !ecs_vec_count(&m->normals) && !ecs_vec_count(&m->uvs) && !ecs_vec_count(&m->colors) &&
        !ecs_vec_count(&m->data0) && !ecs_vec_count(&m->data1) &&
        !ecs_vec_count(&m->data2) && !ecs_vec_count(&m->data3);
}

/** Copy the owned arrays of a mesh used to generate detail levels.
 *
 * @param dst Destination storage
 * @param src Source data
 */
static void box_mesh3_copy(
    void *dst,
    const void *src)
{
    const Mesh3 *from = src;
    Mesh3 *to = dst;
    *to = (Mesh3){
        .vertices = ecs_vec_copy_t(NULL, &from->vertices, vec3),
        .indices = ecs_vec_copy_t(NULL, &from->indices, uint32_t)
    };
}

/** Release the owned arrays of a cached mesh value.
 *
 * @param value Component value
 */
static void box_mesh3_fini(
    void *value)
{
    Mesh3 *m = value;
    ecs_vec_fini_t(NULL, &m->vertices, vec3);
    ecs_vec_fini_t(NULL, &m->indices, uint32_t);
}

/** Register mesh generation and ownership callbacks for Mesh3.
 *
 * @param world The world
 */
static void box_mesh3_register(
    ecs_world_t *world)
{
    box_shape_register(world, &(box_shape_desc_t){
        .component = ecs_id(Mesh3), .key = box_key_mesh3, .generate = box_gen_mesh3,
        .lod = true, .lod_pixels = 64.0f
    });
    box_shape_t *shape = box_mesh_cache_shape(box_mesh_cache_of(world), ecs_id(Mesh3));
    shape->has_lod = box_mesh3_has_lod;
    shape->value_copy = box_mesh3_copy;
    shape->value_fini = box_mesh3_fini;
}

/** Register one built-in shape.
 *
 * @param world The world
 * @param component The shape component
 * @param key The key function
 * @param generate The generator
 * @param scale The scale function
 * @param lod Whether the key function computes levels of detail
 */
static void box_shape_builtin(
    ecs_world_t *world,
    ecs_entity_t component,
    box_shape_key_fn key,
    box_shape_generate_fn generate,
    box_shape_scale_fn scale,
    bool lod)
{
    box_shape_register(world, &(box_shape_desc_t){
        .component = component,
        .key = key,
        .generate = generate,
        .scale = scale,
        .lod = lod,
        .lod_pixels = lod ? 16.0f : 0.0f
    });
}

/** Register the Bevel variant of a round host shape.
 *
 * @param world The world
 * @param component The host shape component
 * @param host The host
 * @param host_size Size of the host value
 * @param size Size of the variant value
 * @param scale The scale function of the host
 */
static void box_bevel_round_variant(
    ecs_world_t *world,
    ecs_entity_t component,
    const box_bevel_round_host_t *host,
    ecs_size_t host_size,
    ecs_size_t size,
    box_shape_scale_fn scale)
{
    box_geometry_bevel_host(world, &(box_shape_desc_t){
        .key = box_key_bevel_round, .generate = box_gen_bevel_round, .scale = scale,
        .ctx = ECS_CONST_CAST(box_bevel_round_host_t*, host), .lod = true,
        .key_size = ECS_SIZEOF(box_bevel_round_key_t) },
        component, host_size, host->bevel, size, box_bevel_round_flat);
}

void box_geometry_shapes_init(
    ecs_world_t *world)
{
    const struct {
        ecs_entity_t component;
        box_shape_scale_fn scale;
    } fixed[BoxFixedCount] = {
        [BoxFixedBox] = { ecs_id(Box), box_scale_xyz },
        [BoxFixedQuad] = { ecs_id(Quad), box_scale_xy },
        [BoxFixedTriangle] = { ecs_id(Triangle), box_scale_xy },
        [BoxFixedRightTriangle] = { ecs_id(RightTriangle), box_scale_xy },
        [BoxFixedPrism] = { ecs_id(TrianglePrism), box_scale_xyz },
        [BoxFixedRightPrism] = { ecs_id(RightTrianglePrism), box_scale_xyz }
    };
    for (int32_t i = 0; i < BoxFixedCount; i ++) {
        box_shape_register(world, &(box_shape_desc_t){
            .component = fixed[i].component,
            .generate = box_gen_fixed,
            .scale = fixed[i].scale,
            .ctx = (void*)(intptr_t)i
        });
    }

    box_mesh3_register(world);
    box_shape_builtin(world, ecs_id(NGon), box_key_ngon, box_gen_ngon, box_scale_ngon, false);
    box_shape_builtin(world, ecs_id(Sphere), box_key_sphere, box_gen_sphere,
        box_scale_sphere, true);
    box_shape_builtin(world, ecs_id(HemiSphere), box_key_sphere,
        box_gen_hemisphere, box_scale_sphere, true);
    box_shape_builtin(world, ecs_id(IcoSphere), box_key_icosphere,
        box_gen_icosphere, box_scale_sphere, true);
    box_shape_builtin(world, ecs_id(Cone), box_key_cylinder, box_gen_cone,
        box_scale_cylinder, true);
    box_shape_builtin(world, ecs_id(Cylinder), box_key_cylinder,
        box_gen_cylinder, box_scale_cylinder, true);
    box_shape_builtin(world, ecs_id(Torus), box_key_torus, box_gen_torus, box_scale_torus,
        true);
    box_shape_builtin(world, ecs_id(Capsule), box_key_capsule,
        box_gen_capsule, box_scale_capsule, true);
    box_shape_builtin(world, ecs_id(Tube), box_key_tube, box_gen_tube,
        box_scale_cylinder, true);
    box_shape_builtin(world, ecs_id(Frustum), box_key_frustum,
        box_gen_frustum, box_scale_frustum, true);
    box_shape_builtin(world, ecs_id(RoundedBox), box_key_rounded_box,
        box_gen_rounded_box, box_scale_rounded_box, true);

    box_shape_count_hooks(world, ecs_id(NGon), BOX_NGON_SIDES);
    box_shape_count_hooks(world, ecs_id(Sphere), BOX_SEGMENTS);
    box_shape_count_hooks(world, ecs_id(HemiSphere), BOX_SEGMENTS);
    box_shape_count_hooks(world, ecs_id(Cone), BOX_SEGMENTS);
    box_shape_count_hooks(world, ecs_id(Cylinder), BOX_SEGMENTS);
    box_shape_count_hooks(world, ecs_id(Capsule), BOX_SEGMENTS);
    box_shape_count_hooks(world, ecs_id(Tube), BOX_SEGMENTS);
    box_shape_count_hooks(world, ecs_id(Frustum), BOX_SEGMENTS);
    box_types_default(world, Torus, { .segments = BOX_SEGMENTS, .rings = BOX_TORUS_RINGS });
    box_types_default(world, RoundedBox, { .segments = BOX_ROUNDED_BOX_SEGMENTS });
    box_types_default(world, Bevel, { .segments = BOX_ROUNDED_BOX_SEGMENTS });

    box_shape_t *bevel = box_geometry_bevel_host(world, &(box_shape_desc_t){
        .key = box_key_bevel, .generate = box_gen_bevel, .scale = box_scale_bevel,
        .lod = true, .key_size = ECS_SIZEOF(box_bevel_key_t) },
        ecs_id(Box), ECS_SIZEOF(Box), (ecs_size_t)offsetof(box_bevel_value_t, bevel),
        ECS_SIZEOF(box_bevel_value_t), box_bevel_box_flat);
    bevel->lod_limit = box_rounded_lod_limit;
    box_mesh_cache_t *cache = box_mesh_cache_of(world);
    box_mesh_cache_shape(cache, ecs_id(RoundedBox))->lod_limit = box_rounded_lod_limit;
    box_shape_t *ico = box_mesh_cache_shape(cache, ecs_id(IcoSphere));
    ico->lod_limit = box_icosphere_lod_limit;
    ico->distance_lod = box_round_distance_lod;
    box_bevel_round_variant(world, ecs_id(Cylinder), &box_bevel_cylinder_host,
        ECS_SIZEOF(Cylinder), ECS_SIZEOF(box_bevel_cylinder_t), box_scale_cylinder);
    box_bevel_round_variant(world, ecs_id(Cone), &box_bevel_cone_host,
        ECS_SIZEOF(Cone), ECS_SIZEOF(box_bevel_cylinder_t), box_scale_cylinder);
    box_bevel_round_variant(world, ecs_id(Frustum), &box_bevel_frustum_host,
        ECS_SIZEOF(Frustum), ECS_SIZEOF(box_bevel_frustum_t), box_scale_frustum);
    box_bevel_round_variant(world, ecs_id(Tube), &box_bevel_tube_host,
        ECS_SIZEOF(Tube), ECS_SIZEOF(box_bevel_tube_t), box_scale_cylinder);
    for (int32_t right = 0; right < 2; right ++) {
        box_geometry_bevel_host(world, &(box_shape_desc_t){
            .key = box_key_bevel_prism, .generate = box_gen_bevel_prism,
            .scale = box_scale_xyz, .ctx = (void*)(intptr_t)right, .lod = true },
            right ? ecs_id(RightTrianglePrism) : ecs_id(TrianglePrism),
            ECS_SIZEOF(TrianglePrism), (ecs_size_t)offsetof(box_bevel_prism_t, bevel),
            ECS_SIZEOF(box_bevel_prism_t), box_bevel_prism_flat);
    }
}
