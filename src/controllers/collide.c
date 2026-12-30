/**
 * @file controllers/collide.c
 * @brief Narrow phase of controller collision: a capsule and a ray against one shape.
 *
 * A box, ball, cylinder or capsule is solved in the frame of the shape, where it is centered and
 * axis aligned: the distance between the capsule segment and the shape closes in by projecting
 * onto each in turn.
 *
 * Every other shape is the convex faces of its unit mesh, kept once per mesh in a hierarchy and
 * placed by the pose of the shape, so any rotation, scale or shear is exact; a query only tests
 * the faces whose placed boxes it reaches.
 */

#include "controllers.h"
#include "../geometry/mesh_cache.h"
#include <math.h>

/** Iterations that close in on the nearest points of a segment and a shape */
#define BOX_COLLIDE_STEPS (8)

/** Relative difference below which two extents count as equal */
#define BOX_COLLIDE_ROUND (0.02f)

/** Distance below which the nearest points of a segment and a shape coincide */
#define BOX_COLLIDE_TOUCH (1e-5f)

/** Cosine between two axes of a transform below which they count as perpendicular */
#define BOX_COLLIDE_SHEAR (1e-4f)

/** Distance within which the contacts of the faces of a mesh touch the same point */
#define BOX_COLLIDE_SHARE (1e-4f)

/** Cosine between a hint and the normal of a face below which the hint does not pick the side a
 * segment through the face is pushed to */
#define BOX_COLLIDE_HINT (0.05f)

/** Cosine between the normals of two contacts of a mesh above which they push the same way */
#define BOX_COLLIDE_ALIGN (0.9999f)

/** Test whether two extents are equal within the tolerance of a round shape.
 *
 * @param a The first extent
 * @param b The second extent
 * @return true when they are equal enough
 */
static bool box_collide_same(
    float a,
    float b)
{
    float big = fabsf(a) > fabsf(b) ? fabsf(a) : fabsf(b);

    return fabsf(a - b) <= big * BOX_COLLIDE_ROUND;
}

/** Test whether a transform keeps the axes of a shape perpendicular, so that it maps a box to
 * a box and a circle around the second axis to an ellipse along the others.
 *
 * @param t The world transform, NULL for none
 * @return true when no two axes shear
 */
static bool box_collide_upright(
    const WorldTransform *t)
{
    bool result = true;
    float len[3];
    int32_t i, j;
    for (i = 0; t && i < 3; i ++) {
        len[i] = glm_vec3_norm(ECS_CONST_CAST(float*, t->basis[i]));
    }

    for (i = 0; t && i < 3; i ++) {
        for (j = i + 1; j < 3; j ++) {
            float d = glm_vec3_dot(ECS_CONST_CAST(float*, t->basis[i]),
                ECS_CONST_CAST(float*, t->basis[j]));
            result = result && fabsf(d) <= BOX_COLLIDE_SHEAR * len[i] * len[j];
        }
    }

    return result;
}

/** Pick the shape of a collider from the solid of its shape and its transform: a box, ball,
 * cylinder or capsule only where that is the exact shape, else its mesh.
 *
 * @param solid The solid
 * @param upright The transform does not shear the shape
 * @param half Half extents along the axes, the round extents are averaged
 * @return The shape
 */
static box_collider_kind_t box_collide_kind(
    box_spatial_solid_t solid,
    bool upright,
    vec3 half)
{
    box_collider_kind_t result = BoxColliderMesh;
    bool flat_round = box_collide_same(half[0], half[2]);
    if (!upright) {
        result = BoxColliderMesh;
    } else if (solid == BoxSpatialSolidBox) {
        result = BoxColliderBox;
    } else if (solid == BoxSpatialSolidSphere) {
        if (flat_round && box_collide_same(half[0], half[1])) {
            result = BoxColliderSphere;
            half[0] = half[1] = half[2] = (half[0] + half[1] + half[2]) / 3.0f;
        }
    } else if (flat_round && solid == BoxSpatialSolidCylinder) {
        result = BoxColliderCylinder;
    } else if (flat_round && solid == BoxSpatialSolidCapsule) {
        result = BoxColliderCapsule;
    }

    if (result == BoxColliderCylinder || result == BoxColliderCapsule) {
        half[0] = half[2] = (half[0] + half[2]) * 0.5f;
    }

    return result;
}

/** Place the faces of the mesh of a shape: its world transform times the scale of its unit
 * mesh, and the depth of a ProfileExtrusion, whose mesh spans a unit depth.
 *
 * @param world The world
 * @param scratch The scratch that keeps the faces of the meshes
 * @param e The shape
 * @param t The world transform, NULL for none
 * @param origin World position the pose is relative to
 * @param out The collider, its mesh and pose are written
 * @return false when the shape has no faces
 */
static bool box_collide_place(
    const ecs_world_t *world,
    ControllerScratch *scratch,
    ecs_entity_t e,
    const WorldTransform *t,
    const dvec3 origin,
    box_collider_t *out)
{
    const ShapeMesh *shape = ecs_get(world, e, ShapeMesh);
    const ShapeSurface *surface = shape ? ecs_get(world, e, ShapeSurface) : NULL;
    box_mesh_cache_t *cache = shape && shape->mesh ? box_mesh_cache_of(world) : NULL;
    const box_collide_mesh_t *mesh = cache ? box_collider_mesh(scratch, cache, shape->mesh) :
        NULL;
    vec3 scale;
    int32_t i, j;
    if (!mesh || !mesh->count) {
        goto done;
    }

    glm_vec3_copy(ECS_CONST_CAST(float*, shape->scale), scale);
    if (surface && surface->surface.p[0][0] == 7) {
        scale[1] *= surface->surface.p[1][1];
    }

    for (j = 0; j < 3; j ++) {
        out->pose.position[j] = (t ? t->position[j] : 0.0) - origin[j];
        for (i = 0; i < 3; i ++) {
            out->pose.basis[j][i] = (t ? t->basis[j][i] : (float)(i == j)) * scale[j];
        }
    }

    glm_mat3_zero(out->local);
    if (fabsf(glm_mat3_det(out->pose.basis)) > FLT_MIN) {
        glm_mat3_inv(out->pose.basis, out->local);
    }

done:
    out->mesh = mesh && mesh->count ? mesh : NULL;

    return out->mesh != NULL;
}

/** Remove from a vector its part along a unit axis and normalize what is left.
 *
 * @param v The vector, written in place
 * @param axis The unit axis, NULL for none
 * @return false when nothing is left
 */
static bool box_collide_orthogonal(
    vec3 v,
    const vec3 axis)
{
    float len;
    if (axis) {
        glm_vec3_muladds(ECS_CONST_CAST(float*, axis), -glm_vec3_dot(v, ECS_CONST_CAST(float*,
            axis)), v);
    }

    len = glm_vec3_norm(v);
    if (len > 1e-6f) {
        glm_vec3_scale(v, 1.0f / len, v);
    }

    return len > 1e-6f;
}

/** Fit the orthonormal frame of a collider around its transformed extents.
 *
 * A transform with non-uniform scale above a rotation shears the shape. The frame keeps the
 * direction of the second axis, the axis of round shapes, makes the first axis perpendicular
 * to it, and the half extents bound the sheared box along the new axes.
 *
 * The frame contains the sheared shape but adds empty space near the faces it does not line up
 * with: a body stops short of those faces, by up to 0.76 for Scale {2, 1, 1} over 45 degrees.
 *
 * @param t The world transform, NULL for none
 * @param e3 Half extents of the shape in its own frame
 * @param out The collider, its axes and half extents are written
 */
static void box_collide_frame(
    const WorldTransform *t,
    const vec3 e3,
    box_collider_t *out)
{
    vec3 h[3];
    int32_t i, j;
    for (j = 0; j < 3; j ++) {
        for (i = 0; i < 3; i ++) {
            out->axis[j][i] = t ? t->basis[j][i] : (float)(i == j);
            h[j][i] = out->axis[j][i] * e3[j];
        }
    }

    if (!box_collide_orthogonal(out->axis[1], NULL)) {
        glm_vec3_copy((vec3){ 0, 1, 0 }, out->axis[1]);
    }

    if (!box_collide_orthogonal(out->axis[0], out->axis[1])) {
        glm_vec3_copy((vec3){ 1, 0, 0 }, out->axis[0]);
        if (!box_collide_orthogonal(out->axis[0], out->axis[1])) {
            glm_vec3_copy((vec3){ 0, 0, 1 }, out->axis[0]);
            box_collide_orthogonal(out->axis[0], out->axis[1]);
        }
    }

    glm_vec3_cross(out->axis[0], out->axis[1], out->axis[2]);
    for (j = 0; j < 3; j ++) {
        out->half[j] = 0;
        for (i = 0; i < 3; i ++) {
            out->half[j] += fabsf(glm_vec3_dot(h[i], out->axis[j]));
        }
    }
}

void box_collider_resolve(
    const ecs_world_t *world,
    ControllerScratch *scratch,
    const box_spatial_shape_t *shape,
    const dvec3 origin,
    box_collider_t *out)
{
    WorldTransform t_buf;
    const WorldTransform *t = box_transform_world(world, shape->entity, &t_buf);
    vec3 c, e3;
    int32_t i, j;
    const ShapeMesh *mesh = ecs_get(world, shape->entity, ShapeMesh);
    out->cuts = mesh && !ecs_has(world, shape->entity, Water) ? mesh->cuts : 0;
    out->world = world;
    for (i = 0; i < 3; i ++) {
        out->origin[i] = origin[i];
    }

    out->entity = shape->entity;
    out->mesh = NULL;
    out->contacts = &scratch->contacts;
    for (i = 0; i < 3; i ++) {
        c[i] = (shape->min[i] + shape->max[i]) * 0.5f;
        e3[i] = (shape->max[i] - shape->min[i]) * 0.5f;
    }

    box_collide_frame(t, e3, out);
    for (i = 0; i < 3; i ++) {
        out->center[i] = (float)((t ? t->position[i] : (double)c[i]) - origin[i]);
        for (j = 0; t && j < 3; j ++) {
            out->center[i] += t->basis[j][i] * c[j];
        }
    }

    out->kind = out->cuts ? BoxColliderMesh :
        box_collide_kind(shape->solid, box_collide_upright(t), out->half);
    if (out->kind == BoxColliderMesh &&
        !box_collide_place(world, scratch, shape->entity, t, origin, out))
    {
        out->kind = BoxColliderBox;
    }

    for (i = 0; i < 3; i ++) {
        float ext = 0;
        for (j = 0; j < 3; j ++) {
            ext += out->kind == BoxColliderMesh
                ? fabsf(t ? t->basis[j][i] : (float)(i == j)) * e3[j]
                : fabsf(out->axis[j][i]) * out->half[j];
        }

        out->min[i] = out->center[i] - ext;
        out->max[i] = out->center[i] + ext;
    }
}

/** Move a world point into the frame of a collider.
 *
 * @param c The collider
 * @param p The point
 * @param out The point in the frame of the collider
 */
static void box_collide_local(
    const box_collider_t *c,
    const vec3 p,
    vec3 out)
{
    vec3 d = { p[0] - c->center[0], p[1] - c->center[1], p[2] - c->center[2] };
    int32_t i;
    for (i = 0; i < 3; i ++) {
        out[i] = d[0] * c->axis[i][0] + d[1] * c->axis[i][1] + d[2] * c->axis[i][2];
    }
}

/** Move a world direction into the frame of a collider.
 *
 * @param c The collider
 * @param d The direction
 * @param out The direction in the frame of the collider
 */
static void box_collide_local_dir(
    const box_collider_t *c,
    const vec3 d,
    vec3 out)
{
    int32_t i;
    for (i = 0; i < 3; i ++) {
        out[i] = d[0] * c->axis[i][0] + d[1] * c->axis[i][1] + d[2] * c->axis[i][2];
    }
}

/** Find the point of a segment nearest to a point.
 *
 * @param a First end of the segment
 * @param b Second end of the segment
 * @param p The point
 * @param out The nearest point of the segment
 */
static void box_collide_on_segment(
    const vec3 a,
    const vec3 b,
    const vec3 p,
    vec3 out)
{
    vec3 ab = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
    float len = ab[0] * ab[0] + ab[1] * ab[1] + ab[2] * ab[2];
    float t = 0;
    int32_t i;
    if (len > 1e-12f) {
        t = ((p[0] - a[0]) * ab[0] + (p[1] - a[1]) * ab[1] + (p[2] - a[2]) * ab[2]) / len;
        t = t < 0 ? 0 : (t > 1 ? 1 : t);
    }

    for (i = 0; i < 3; i ++) {
        out[i] = a[i] + ab[i] * t;
    }
}

/** Find the point of a collider nearest to a point, both in the frame of the collider.
 *
 * Balls and capsules answer with the nearest point of their core, a point or a segment.
 *
 * @param c The collider
 * @param p The point
 * @param out The nearest point
 */
static void box_collide_clamp(
    const box_collider_t *c,
    const vec3 p,
    vec3 out)
{
    const float *h = c->half;
    int32_t i;
    if (c->kind == BoxColliderSphere) {
        out[0] = out[1] = out[2] = 0;
    } else if (c->kind == BoxColliderCapsule) {
        float core = h[1] - h[0] > 0 ? h[1] - h[0] : 0;
        out[0] = out[2] = 0;
        out[1] = p[1] < -core ? -core : (p[1] > core ? core : p[1]);
    } else if (c->kind == BoxColliderCylinder) {
        float r = sqrtf(p[0] * p[0] + p[2] * p[2]);
        float s = r > h[0] ? h[0] / r : 1.0f;
        out[0] = p[0] * s;
        out[2] = p[2] * s;
        out[1] = p[1] < -h[1] ? -h[1] : (p[1] > h[1] ? h[1] : p[1]);
    } else {
        for (i = 0; i < 3; i ++) {
            out[i] = p[i] < -h[i] ? -h[i] : (p[i] > h[i] ? h[i] : p[i]);
        }
    }
}

/** Find the shortest way out of a collider for a point inside its core.
 *
 * @param c The collider
 * @param p The point in the frame of the collider
 * @param n Receives the way out in the frame of the collider
 * @return Distance from the point to the surface along the way out
 */
static float box_collide_inside(
    const box_collider_t *c,
    const vec3 p,
    vec3 n)
{
    float result = 0;
    int32_t i, best = 1;
    n[0] = n[2] = 0;
    n[1] = 1;
    if (c->kind == BoxColliderCylinder) {
        float r = sqrtf(p[0] * p[0] + p[2] * p[2]);
        float side = c->half[0] - r;
        result = c->half[1] - fabsf(p[1]);
        n[1] = p[1] < 0 ? -1.0f : 1.0f;
        if (side < result) {
            result = side;
            n[0] = r > 1e-6f ? p[0] / r : 1.0f;
            n[1] = 0;
            n[2] = r > 1e-6f ? p[2] / r : 0;
        }
    } else if (c->kind == BoxColliderBox) {
        result = c->half[1] - fabsf(p[1]);
        for (i = 0; i < 3; i ++) {
            float gap = c->half[i] - fabsf(p[i]);
            if (gap < result) {
                result = gap;
                best = i;
            }
        }

        n[1] = 0;
        n[best] = p[best] < 0 ? -1.0f : 1.0f;
    }

    return result;
}

/** Move a direction in the frame of a collider into world space.
 *
 * @param c The collider
 * @param d The direction in the frame of the collider
 * @param out The direction in world space
 */
static void box_collide_world_dir(
    const box_collider_t *c,
    const vec3 d,
    vec3 out)
{
    int32_t i;
    for (i = 0; i < 3; i ++) {
        out[i] = c->axis[0][i] * d[0] + c->axis[1][i] * d[1] + c->axis[2][i] * d[2];
    }
}

/** Pick the way out for a capsule segment that runs through the core of a ball or capsule.
 *
 * The nearest points coincide, so their difference has no direction. The way out is
 * perpendicular to both segments (to the capsule segment for a ball), on the side of a hint.
 *
 * @param c The collider
 * @param p0 First end of the capsule segment in the frame of the collider
 * @param p1 Second end of the capsule segment in the frame of the collider
 * @param hint Preferred direction in the frame of the collider, may be zero
 * @param n Receives the way out in the frame of the collider
 */
static void box_collide_coincident(
    const box_collider_t *c,
    const vec3 p0,
    const vec3 p1,
    const vec3 hint,
    vec3 n)
{
    vec3 axis = { p1[0] - p0[0], p1[1] - p0[1], p1[2] - p0[2] };
    vec3 core = { 0, 1, 0 };
    bool segment = box_collide_orthogonal(axis, NULL);
    const float *along = segment ? axis : (c->kind == BoxColliderCapsule ? core : NULL);
    glm_vec3_cross(axis, core, n);
    if (c->kind == BoxColliderCapsule && segment && box_collide_orthogonal(n, NULL)) {
        glm_vec3_scale(n, glm_vec3_dot(n, ECS_CONST_CAST(float*, hint)) < 0 ? -1.0f : 1.0f, n);
        goto done;
    }

    glm_vec3_copy(ECS_CONST_CAST(float*, hint), n);
    if (box_collide_orthogonal(n, along)) {
        goto done;
    }

    glm_vec3_copy((vec3){ 1, 0, 0 }, n);
    if (!box_collide_orthogonal(n, along)) {
        glm_vec3_copy((vec3){ 0, 0, 1 }, n);
        box_collide_orthogonal(n, along);
    }

done:
    return;
}

/** Find the flat face of a box or the cap of a cylinder a point of its surface lies on.
 *
 * @param c The collider
 * @param q The point in the frame of the collider
 * @param n Receives the normal of the face in the frame of the collider
 * @return false when the point lies on an edge, a corner, a round surface or inside
 */
static bool box_collide_face(
    const box_collider_t *c,
    const vec3 q,
    vec3 n)
{
    const float *h = c->half;
    int32_t i, count = 0;
    glm_vec3_zero(n);
    if (c->kind == BoxColliderBox) {
        for (i = 0; i < 3; i ++) {
            if (fabsf(q[i]) >= h[i] * (1.0f - BOX_COLLIDE_TOUCH)) {
                n[i] = q[i] < 0 ? -1.0f : 1.0f;
                count ++;
            }
        }
    } else if (c->kind == BoxColliderCylinder) {
        float r = sqrtf(q[0] * q[0] + q[2] * q[2]);
        if (fabsf(q[1]) >= h[1] * (1.0f - BOX_COLLIDE_TOUCH) &&
            r < h[0] * (1.0f - BOX_COLLIDE_TOUCH))
        {
            n[1] = q[1] < 0 ? -1.0f : 1.0f;
            count = 1;
        }
    }

    return count == 1;
}

/** Test whether a point of the surface of a collider lies on an edge between flat faces.
 *
 * @param c The collider
 * @param q The point in the frame of the collider
 * @return true for an edge or corner of a box or the rim of a cylinder
 */
static bool box_collide_edge(
    const box_collider_t *c,
    const vec3 q)
{
    const float *h = c->half;
    float r = sqrtf(q[0] * q[0] + q[2] * q[2]);
    bool result = c->kind == BoxColliderBox;
    if (c->kind == BoxColliderCylinder) {
        result = fabsf(q[1]) >= h[1] * (1.0f - BOX_COLLIDE_TOUCH) &&
            r >= h[0] * (1.0f - BOX_COLLIDE_TOUCH);
    }

    return result;
}

/** Find the nearest points of two segments in closed form (Ericson, Real-Time Collision
 * Detection, 5.1.9).
 *
 * @param p1 First end of the first segment
 * @param q1 Second end of the first segment
 * @param p2 First end of the second segment
 * @param q2 Second end of the second segment
 * @param c1 Receives the nearest point of the first segment
 * @param c2 Receives the nearest point of the second segment
 */
static void box_collide_segments(
    const vec3 p1,
    const vec3 q1,
    const vec3 p2,
    const vec3 q2,
    vec3 c1,
    vec3 c2)
{
    vec3 d1 = { q1[0] - p1[0], q1[1] - p1[1], q1[2] - p1[2] };
    vec3 d2 = { q2[0] - p2[0], q2[1] - p2[1], q2[2] - p2[2] };
    vec3 r = { p1[0] - p2[0], p1[1] - p2[1], p1[2] - p2[2] };
    float a = glm_vec3_dot(d1, d1), e = glm_vec3_dot(d2, d2), f = glm_vec3_dot(d2, r);
    float s = 0, t = 0;
    if (a <= 1e-12f && e > 1e-12f) {
        t = glm_clamp(f / e, 0, 1);
    } else if (a > 1e-12f && e <= 1e-12f) {
        s = glm_clamp(-glm_vec3_dot(d1, r) / a, 0, 1);
    } else if (a > 1e-12f) {
        float c = glm_vec3_dot(d1, r), b = glm_vec3_dot(d1, d2);
        float denom = a * e - b * b;
        s = denom > 1e-12f ? glm_clamp((b * f - c * e) / denom, 0, 1) : 0;
        t = (b * s + f) / e;
        if (t < 0) {
            t = 0;
            s = glm_clamp(-c / a, 0, 1);
        } else if (t > 1) {
            t = 1;
            s = glm_clamp((b - c) / a, 0, 1);
        }
    }

    glm_vec3_copy(ECS_CONST_CAST(float*, p1), c1);
    glm_vec3_muladds(d1, s, c1);
    glm_vec3_copy(ECS_CONST_CAST(float*, p2), c2);
    glm_vec3_muladds(d2, t, c2);
}

/** Find the nearest points of a capsule segment and a collider.
 *
 * @param c The collider
 * @param a Center of the lower cap of the capsule
 * @param b Center of the upper cap of the capsule
 * @param radius Radius of the capsule
 * @param p_out Receives the nearest point of the segment, in the frame of the collider
 * @param q_out Receives the nearest point of the collider or its core, in its frame
 * @return The gap between their surfaces, negative when they overlap
 */
static float box_collide_nearest(
    const box_collider_t *c,
    const vec3 a,
    const vec3 b,
    float radius,
    vec3 p_out,
    vec3 q_out)
{
    vec3 p0, p1, p, q;
    vec3 zero = { 0, 0, 0 };
    float reach = radius;
    int32_t i;
    box_collide_local(c, a, p0);
    box_collide_local(c, b, p1);
    box_collide_on_segment(p0, p1, zero, p);
    box_collide_clamp(c, p, q);
    if (c->kind == BoxColliderCapsule) {
        vec3 top = { 0, c->half[1] - c->half[0] > 0 ? c->half[1] - c->half[0] : 0, 0 };
        vec3 bottom = { 0, -top[1], 0 };
        box_collide_segments(p0, p1, bottom, top, p, q);
    }

    for (i = 0; i < BOX_COLLIDE_STEPS && c->kind != BoxColliderSphere &&
        c->kind != BoxColliderCapsule; i ++)
    {
        box_collide_on_segment(p0, p1, q, p);
        box_collide_clamp(c, p, q);
    }

    if (c->kind == BoxColliderSphere || c->kind == BoxColliderCapsule) {
        reach += c->half[0];
    }

    glm_vec3_copy(p, p_out);
    glm_vec3_copy(q, q_out);

    return glm_vec3_distance(p, q) - reach;
}

/** Find the direction from a collider towards the nearest point of a capsule segment.
 *
 * @param c The collider
 * @param a Center of the lower cap of the capsule
 * @param b Center of the upper cap of the capsule
 * @param hint Way out preferred when the segment runs through a core, may be NULL
 * @param p The nearest point of the segment, in the frame of the collider
 * @param q The nearest point of the collider or its core, in its frame
 * @param n Receives the direction in the frame of the collider
 * @return How much deeper the capsule is than the gap says, for a segment inside the core
 */
static float box_collide_normal(
    const box_collider_t *c,
    const vec3 a,
    const vec3 b,
    const vec3 hint,
    const vec3 p,
    const vec3 q,
    vec3 n)
{
    vec3 d = { p[0] - q[0], p[1] - q[1], p[2] - q[2] };
    vec3 p0, p1, h = { 0, 0, 0 };
    float dist = glm_vec3_norm(d), result = 0;
    if (dist > BOX_COLLIDE_TOUCH) {
        glm_vec3_scale(d, 1.0f / dist, n);
    } else if (c->kind == BoxColliderSphere || c->kind == BoxColliderCapsule) {
        box_collide_local(c, a, p0);
        box_collide_local(c, b, p1);
        if (hint) {
            box_collide_local_dir(c, hint, h);
        }

        box_collide_coincident(c, p0, p1, h, n);
    } else {
        result = box_collide_inside(c, p, n);
    }

    return result;
}

/** A query of a capsule against the faces of a mesh */
typedef struct box_collide_query_t {
    const box_collider_t *c; /**< The collider */
    vec3 offset;             /**< Position of the pose of the mesh */
    vec3 a;                  /**< Center of the lower cap of the capsule */
    vec3 b;                  /**< Center of the upper cap of the capsule */
    float radius;            /**< Radius of the capsule */
    vec3 hint;               /**< Way out for a segment through a face, zero for none */
    vec3 dir;                /**< Unit direction of a motion */
    float limit;             /**< Depth a push can always undo */
    float result;            /**< Distance the motion is clear for */
    float stretch;           /**< Most the pose of the mesh stretches a distance by */
    vec3 la;                 /**< Center of the lower cap in the frame of the mesh */
    vec3 lb;                 /**< Center of the upper cap in the frame of the mesh */
    bool flat;               /**< The pose of the mesh has no inverse */
    vec3 min;                /**< Lower corner of the box the query covers */
    vec3 max;                /**< Upper corner of the box the query covers */
} box_collide_query_t;

/** Get the most a basis stretches a distance by: the length of its longest axis when its axes
 * are perpendicular, else a bound from the lengths of all of them.
 *
 * @param basis The basis
 * @return The stretch
 */
static float box_collide_stretch(
    const mat3 basis)
{
    float len[3], frobenius = 0, result = 0;
    bool square = true;
    int32_t i;
    for (i = 0; i < 3; i ++) {
        len[i] = glm_vec3_norm(ECS_CONST_CAST(float*, basis[i]));
        frobenius += len[i] * len[i];
        result = fmaxf(result, len[i]);
    }

    for (i = 0; i < 3; i ++) {
        float cosine = fabsf(glm_vec3_dot(ECS_CONST_CAST(float*, basis[i]),
            ECS_CONST_CAST(float*, basis[(i + 1) % 3])));
        square = square && cosine <= BOX_COLLIDE_SHEAR * len[i] * len[(i + 1) % 3];
    }

    return square ? result : sqrtf(frobenius);
}

/** Set up a query of a capsule against the faces of a mesh.
 *
 * @param c The collider
 * @param a Center of the lower cap of the capsule
 * @param b Center of the upper cap of the capsule
 * @param radius Radius of the capsule
 * @param hint Way out for a segment through a face, may be NULL
 * @param out The query, written
 */
static void box_collide_query_init(
    const box_collider_t *c,
    const vec3 a,
    const vec3 b,
    float radius,
    const vec3 hint,
    box_collide_query_t *out)
{
    int32_t i;
    ecs_os_zeromem(out);
    out->c = c;
    out->radius = radius;
    out->result = FLT_MAX;
    for (i = 0; i < 3; i ++) {
        out->offset[i] = (float)c->pose.position[i];
        out->a[i] = a[i];
        out->b[i] = b[i];
        out->hint[i] = hint ? hint[i] : 0;
    }

    out->stretch = box_collide_stretch(c->pose.basis);
    out->flat = glm_mat3_det(ECS_CONST_CAST(vec3*, c->local)) == 0;
    glm_vec3_sub(out->a, out->offset, out->la);
    glm_vec3_sub(out->b, out->offset, out->lb);
    glm_mat3_mulv(ECS_CONST_CAST(vec3*, c->local), out->la, out->la);
    glm_mat3_mulv(ECS_CONST_CAST(vec3*, c->local), out->lb, out->lb);
}

/** A face of a mesh placed by the pose of a collider */
typedef struct box_collide_poly_t {
    vec3 v[BOX_COLLIDE_CORNERS]; /**< Corners, in order around the normal */
    vec3 n;                      /**< Unit normal, the way the mesh winds the face */
    int32_t count;               /**< Corners */
} box_collide_poly_t;

/** Test whether a capsule can reach the plane of a face of a mesh within a distance along the
 * direction of the query, from the plane in the frame of the mesh, before the corners of the
 * face are placed.
 *
 * @param q The query
 * @param face The face
 * @param distance How far the capsule moves along the direction of the query
 * @return false when the capsule stays on one side of the plane, clear of it
 */
static bool box_collide_reach(
    const box_collide_query_t *q,
    int32_t face,
    float distance)
{
    const float *plane = q->c->mesh->planes[face];
    vec3 n;
    float len, sa, sb, gap, approach;
    bool result = true;
    int32_t i;
    if (q->flat) {
        goto done;
    }

    for (i = 0; i < 3; i ++) {
        n[i] = glm_vec3_dot(ECS_CONST_CAST(float*, q->c->local[i]), ECS_CONST_CAST(float*, plane));
    }

    len = glm_vec3_norm(n);
    if (len == 0) {
        result = false;
        goto done;
    }

    sa = (glm_vec3_dot(ECS_CONST_CAST(float*, plane), ECS_CONST_CAST(float*, q->la)) -
        plane[3]) / len;
    sb = (glm_vec3_dot(ECS_CONST_CAST(float*, plane), ECS_CONST_CAST(float*, q->lb)) -
        plane[3]) / len;
    if ((sa > 0) == (sb > 0)) {
        gap = fminf(fabsf(sa), fabsf(sb)) - q->radius - BOX_COLLIDE_SHARE;
        approach = -glm_vec3_dot(ECS_CONST_CAST(float*, q->dir), n) / len *
            (sa > 0 ? 1.0f : -1.0f);
        result = gap < 0 || (approach > 0 && gap < distance * approach);
    }

done:
    return result;
}

/** Get a face of a mesh placed by the pose of a collider.
 *
 * @param q The query
 * @param face The face
 * @param out Receives the placed face
 * @return false when the placed face has no area
 */
static bool box_collide_poly(
    const box_collide_query_t *q,
    int32_t face,
    box_collide_poly_t *out)
{
    const box_collide_mesh_t *mesh = q->c->mesh;
    const vec3 *src = &mesh->points[mesh->starts[face]];
    const vec3 *basis = q->c->pose.basis;
    float len;
    int32_t i, k;
    out->count = mesh->starts[face + 1] - mesh->starts[face];
    for (k = 0; k < out->count; k ++) {
        for (i = 0; i < 3; i ++) {
            out->v[k][i] = q->offset[i] + basis[0][i] * src[k][0] + basis[1][i] * src[k][1] +
                basis[2][i] * src[k][2];
        }
    }

    glm_vec3_zero(out->n);
    for (k = 0; k < out->count; k ++) {
        const float *a = out->v[k], *b = out->v[(k + 1) % out->count];
        out->n[0] += (a[1] - b[1]) * (a[2] + b[2]);
        out->n[1] += (a[2] - b[2]) * (a[0] + b[0]);
        out->n[2] += (a[0] - b[0]) * (a[1] + b[1]);
    }

    len = glm_vec3_norm(out->n);
    if (len > 0) {
        glm_vec3_scale(out->n, 1.0f / len, out->n);
    }

    return len > 0;
}

/** Test whether the capsule of a query can reach the ball around a face of a mesh before it
 * moves a distance along the direction of the query.
 *
 * @param q The query
 * @param face The face
 * @param distance Distance along the direction of the query
 * @return false when it cannot
 */
static bool box_collide_near(
    const box_collide_query_t *q,
    int32_t face,
    float distance)
{
    const float *sphere = q->c->mesh->spheres[face];
    const vec3 *basis = q->c->pose.basis;
    vec3 center, p;
    int32_t i;
    for (i = 0; i < 3; i ++) {
        center[i] = q->offset[i] + basis[0][i] * sphere[0] + basis[1][i] * sphere[1] +
            basis[2][i] * sphere[2];
    }

    box_collide_on_segment(q->a, q->b, center, p);

    return glm_vec3_distance(p, center) <= sphere[3] * q->stretch + q->radius + distance +
        BOX_COLLIDE_SHARE;
}

/** Test whether a point of the plane of a face lies inside it.
 *
 * @param x The point
 * @param f The face
 * @return true when the point is inside or on an edge
 */
static bool box_collide_in_poly(
    const vec3 x,
    const box_collide_poly_t *f)
{
    bool result = true;
    int32_t k;
    for (k = 0; k < f->count && result; k ++) {
        vec3 e, d, cross;
        glm_vec3_sub(ECS_CONST_CAST(float*, f->v[(k + 1) % f->count]),
            ECS_CONST_CAST(float*, f->v[k]), e);
        glm_vec3_sub(ECS_CONST_CAST(float*, x), ECS_CONST_CAST(float*, f->v[k]), d);
        glm_vec3_cross(e, d, cross);
        result = glm_vec3_dot(cross, ECS_CONST_CAST(float*, f->n)) >= 0;
    }

    return result;
}

/** Find the nearest points of a segment and a face: where the segment runs through the face,
 * else the end nearest the plane when it lies over the face, else the nearest points of the
 * segment and the edges it reaches past, as only those can hold the nearest point.
 *
 * @param p0 First end of the segment
 * @param p1 Second end of the segment
 * @param f The face
 * @param p Receives the nearest point of the segment
 * @param q Receives the nearest point of the face
 * @return true when the nearest point of the face is inside it, false when it is on an edge
 */
static bool box_collide_segment_poly(
    const vec3 p0,
    const vec3 p1,
    const box_collide_poly_t *f,
    vec3 p,
    vec3 q)
{
    vec3 d0, d1, cp, cq;
    float s0, s1, best = FLT_MAX;
    int32_t k;
    bool result = true;
    glm_vec3_sub(ECS_CONST_CAST(float*, p0), ECS_CONST_CAST(float*, f->v[0]), d0);
    glm_vec3_sub(ECS_CONST_CAST(float*, p1), ECS_CONST_CAST(float*, f->v[0]), d1);
    s0 = glm_vec3_dot(d0, ECS_CONST_CAST(float*, f->n));
    s1 = glm_vec3_dot(d1, ECS_CONST_CAST(float*, f->n));
    if (((s0 <= 0 && s1 >= 0) || (s0 >= 0 && s1 <= 0)) && s0 != s1) {
        glm_vec3_lerp(ECS_CONST_CAST(float*, p0), ECS_CONST_CAST(float*, p1), s0 / (s0 - s1), p);
        glm_vec3_copy(p, q);
    } else {
        float s = fabsf(s0) <= fabsf(s1) ? s0 : s1;
        glm_vec3_copy(ECS_CONST_CAST(float*, fabsf(s0) <= fabsf(s1) ? p0 : p1), p);
        glm_vec3_copy(p, q);
        glm_vec3_muladds(ECS_CONST_CAST(float*, f->n), -s, q);
    }

    if (box_collide_in_poly(q, f)) {
        goto done;
    }

    result = false;
    for (k = 0; k < f->count; k ++) {
        const float *v = f->v[k], *w = f->v[(k + 1) % f->count];
        vec3 e, c0, c1;
        glm_vec3_sub(ECS_CONST_CAST(float*, w), ECS_CONST_CAST(float*, v), e);
        glm_vec3_sub(ECS_CONST_CAST(float*, p0), ECS_CONST_CAST(float*, v), d0);
        glm_vec3_sub(ECS_CONST_CAST(float*, p1), ECS_CONST_CAST(float*, v), d1);
        glm_vec3_cross(e, d0, c0);
        glm_vec3_cross(e, d1, c1);
        if (glm_vec3_dot(c0, ECS_CONST_CAST(float*, f->n)) > 0 &&
            glm_vec3_dot(c1, ECS_CONST_CAST(float*, f->n)) > 0)
        {
            continue;
        }

        box_collide_segments(p0, p1, v, w, cp, cq);
        if (glm_vec3_distance2(cp, cq) < best) {
            best = glm_vec3_distance2(cp, cq);
            glm_vec3_copy(cp, p);
            glm_vec3_copy(cq, q);
        }
    }

done:
    return result;
}

/** Find where the capsule of a query touches a face of a mesh.
 *
 * A segment on one side of the plane of the face, at least the radius from it, that reaches the
 * plane no sooner than a distance along the direction of the query is skipped. A segment through
 * the face is pushed out along its normal, to the side of the hint or of most of it.
 *
 * @param q The query
 * @param face The face
 * @param distance Distance along the direction of the query, 0 to skip only what is apart
 * @param out Receives the contact
 * @return false when the face was skipped
 */
static bool box_collide_mesh_face(
    const box_collide_query_t *q,
    int32_t face,
    float distance,
    box_collide_face_t *out)
{
    box_collide_poly_t f;
    vec3 p, d, da, db;
    float dist, sa, sb, gap, approach;
    bool result = false, interior;
    if (!box_collide_near(q, face, distance) || !box_collide_reach(q, face, distance) ||
        !box_collide_poly(q, face, &f))
    {
        goto done;
    }

    glm_vec3_sub(ECS_CONST_CAST(float*, q->a), f.v[0], da);
    glm_vec3_sub(ECS_CONST_CAST(float*, q->b), f.v[0], db);
    sa = glm_vec3_dot(da, f.n);
    sb = glm_vec3_dot(db, f.n);
    if ((sa > 0) == (sb > 0)) {
        gap = fminf(fabsf(sa), fabsf(sb)) - q->radius;
        approach = -glm_vec3_dot(ECS_CONST_CAST(float*, q->dir), f.n) * (sa > 0 ? 1.0f : -1.0f);
        if (gap >= 0 && (approach <= 0 || gap >= distance * approach)) {
            goto done;
        }
    }

    interior = box_collide_segment_poly(q->a, q->b, &f, p, out->point);
    if (q->c->cuts && box_cut_contains(q->c->world, q->c->cuts, (vec3){
        q->c->origin[0] + out->point[0], q->c->origin[1] + out->point[1],
        q->c->origin[2] + out->point[2]}))
    {
        goto done;
    }

    glm_vec3_sub(p, out->point, d);
    dist = glm_vec3_norm(d);
    if (dist > BOX_COLLIDE_TOUCH) {
        glm_vec3_scale(d, 1.0f / dist, out->normal);
        out->gap = dist - q->radius;
    } else {
        float side = glm_vec3_dot(f.n, ECS_CONST_CAST(float*, q->hint));
        side = fabsf(side) > BOX_COLLIDE_HINT ? side : sa + sb;
        glm_vec3_scale(f.n, side < 0 ? -1.0f : 1.0f, out->normal);
        out->gap = -q->radius - fmaxf(fmaxf(-glm_vec3_dot(out->normal, da),
            -glm_vec3_dot(out->normal, db)), 0);
    }

    out->through = dist <= BOX_COLLIDE_TOUCH;
    out->back = out->through || (interior && glm_vec3_dot(d, f.n) < 0);
    out->exit = q->radius + fmaxf(-fminf(sa, sb), 0);
    glm_vec3_copy(f.n, out->out);
    glm_vec3_scale(f.n, glm_vec3_dot(f.n, out->normal) < 0 ? -1.0f : 1.0f, out->face);
    result = true;

done:
    return result;
}

/** Keep the contact of a face the capsule of a query reaches into.
 *
 * @param face The face
 * @param ctx The query
 * @return true to keep walking
 */
static bool box_collide_face_push(
    int32_t face,
    void *ctx)
{
    const box_collide_query_t *q = ctx;
    box_collide_face_t contact;
    if (box_collide_mesh_face(q, face, 0, &contact) && contact.gap < 0) {
        *ecs_vec_append_t(NULL, q->c->contacts, box_collide_face_t) = contact;
    }

    return true;
}

/** Visit the faces of the mesh of a collider whose boxes overlap the capsule of a query swept
 * along a motion, bounded in the frame of the mesh so that no box of the mesh moves out of it.
 *
 * @param q The query, its box bounds the swept capsule
 * @param motion The motion, NULL for none
 * @param visit Receives each face
 * @param ctx Context passed to visit
 */
static void box_collide_overlap(
    const box_collide_query_t *q,
    const vec3 motion,
    box_bvh_visit_t visit,
    void *ctx)
{
    const box_collider_t *c = q->c;
    vec3 m = {0}, lo, hi;
    int32_t i;
    if (q->flat) {
        box_bvh_overlap_placed(&c->mesh->tree, &c->pose, q->min, q->max, visit, ctx);
        goto done;
    }

    if (motion) {
        glm_mat3_mulv(ECS_CONST_CAST(vec3*, c->local), ECS_CONST_CAST(float*, motion), m);
    }

    for (i = 0; i < 3; i ++) {
        float ext = (q->radius + BOX_COLLIDE_SHARE) * sqrtf(c->local[0][i] * c->local[0][i] +
            c->local[1][i] * c->local[1][i] + c->local[2][i] * c->local[2][i]);
        lo[i] = fminf(fminf(q->la[i], q->lb[i]), fminf(q->la[i], q->lb[i]) + m[i]) - ext;
        hi[i] = fmaxf(fmaxf(q->la[i], q->lb[i]), fmaxf(q->la[i], q->lb[i]) + m[i]) + ext;
    }

    box_bvh_overlap(&c->mesh->tree, lo, hi, visit, ctx);

done:
    return;
}

/** Get the box a capsule covers over a motion, grown by a margin.
 *
 * @param a Center of the lower cap of the capsule
 * @param b Center of the upper cap of the capsule
 * @param motion The motion, NULL for none
 * @param pad Radius of the capsule and the margin
 * @param min Receives the minimum corner
 * @param max Receives the maximum corner
 */
static void box_collide_sweep(
    const vec3 a,
    const vec3 b,
    const vec3 motion,
    float pad,
    vec3 min,
    vec3 max)
{
    int32_t i;
    for (i = 0; i < 3; i ++) {
        float lo = fminf(a[i], b[i]), hi = fmaxf(a[i], b[i]);
        float m = motion ? motion[i] : 0;
        min[i] = lo + fminf(m, 0) - pad;
        max[i] = hi + fmaxf(m, 0) + pad;
    }
}

/** Find where a capsule reaches into the faces of a mesh, see box_collider_push.
 *
 * Of contacts that push the same way only the deepest counts. A capsule through a face of a
 * closed mesh, or behind faces and in front of none, is inside it: it leaves the nearest way.
 *
 * @param c The collider
 * @param a Center of the lower cap of the capsule
 * @param b Center of the upper cap of the capsule
 * @param radius Radius of the capsule
 * @param hint Way out for a segment through a face, may be NULL
 * @param surface Find the surface of the contacts
 * @param visit Receives each contact
 * @param ctx Context passed to visit
 * @return The number of contacts
 */
static int32_t box_collide_mesh_push(
    const box_collider_t *c,
    const vec3 a,
    const vec3 b,
    float radius,
    const vec3 hint,
    bool surface,
    box_collider_visit_t visit,
    void *ctx)
{
    box_collide_query_t q;
    box_collide_face_t *t;
    int32_t i, j, count, exit = -1, result = 0;
    bool front = false, through = false, inside;
    box_collide_query_init(c, a, b, radius, hint, &q);
    box_collide_sweep(a, b, NULL, radius + BOX_COLLIDE_SHARE, q.min, q.max);
    ecs_vec_clear(c->contacts);
    box_collide_overlap(&q, NULL, box_collide_face_push, &q);
    t = ecs_vec_first_t(c->contacts, box_collide_face_t);
    count = ecs_vec_count(c->contacts);
    for (i = 0; i < count; i ++) {
        front = front || !t[i].back;
        through = through || t[i].through;
        if (t[i].back && (exit < 0 || t[i].exit < t[exit].exit)) {
            exit = i;
        }
    }

    inside = c->mesh->closed && (through || !front);
    for (i = 0; i < count; i ++) {
        box_collider_contact_t contact = { .depth = -t[i].gap };
        bool skip = c->mesh->closed && (inside ? i != exit : t[i].back);
        for (j = 0; j < count && !skip && !inside; j ++) {
            skip = j != i && !(c->mesh->closed && t[j].back) &&
                glm_vec3_dot(t[i].normal, t[j].normal) >= BOX_COLLIDE_ALIGN &&
                (t[j].gap < t[i].gap || (t[j].gap == t[i].gap && j < i));
        }

        if (skip) {
            continue;
        }

        glm_vec3_copy(t[i].normal, contact.normal);
        if (inside) {
            glm_vec3_copy(t[i].out, contact.normal);
            contact.depth = t[i].exit;
        }

        glm_vec3_copy(contact.normal, contact.surface);
        if (surface && contact.normal[1] >= BOX_CONTROLLER_SUPPORT) {
            glm_vec3_copy(inside ? t[i].out : t[i].face, contact.surface);
            for (j = 0; j < count && !inside; j ++) {
                if (t[j].face[1] > contact.surface[1] &&
                    glm_vec3_distance2(t[i].point, t[j].point) <=
                    BOX_COLLIDE_SHARE * BOX_COLLIDE_SHARE)
                {
                    glm_vec3_copy(t[j].face, contact.surface);
                }
            }
        }

        visit(&contact, ctx);
        result ++;
    }

    return result;
}

/** Narrow the distance the capsule of a query is clear for by a face of a mesh.
 *
 * @param face The face
 * @param ctx The query
 * @return false once the capsule cannot move at all
 */
static bool box_collide_face_clear(
    int32_t face,
    void *ctx)
{
    box_collide_query_t *q = ctx;
    box_collide_face_t contact;
    float approach, gap;
    if (!box_collide_mesh_face(q, face, q->result, &contact)) {
        goto done;
    }

    approach = -glm_vec3_dot(q->dir, contact.normal);
    gap = contact.gap > 0 ? contact.gap : fmaxf(contact.gap + q->limit, 0);
    if (approach > 0 && gap < q->result * approach) {
        q->result = gap / approach;
    }

done:
    return q->result > 0;
}

float box_collider_clearance(
    const box_collider_t *c,
    const vec3 a,
    const vec3 b,
    float radius,
    const vec3 hint,
    const vec3 dir,
    float limit,
    float reach)
{
    box_collider_t bounds = *c;
    vec3 p, q, n, normal, motion;
    float result = FLT_MAX, gap, approach;
    bounds.kind = c->kind == BoxColliderMesh ? BoxColliderBox : c->kind;
    gap = box_collide_nearest(&bounds, a, b, radius, p, q);
    gap -= box_collide_normal(&bounds, a, b, hint, p, q, n);
    box_collide_world_dir(&bounds, n, normal);
    approach = -glm_vec3_dot(ECS_CONST_CAST(float*, dir), normal);
    if (c->kind == BoxColliderMesh && gap <= 0) {
        box_collide_query_t query;
        box_collide_query_init(c, a, b, radius, hint, &query);
        glm_vec3_copy(ECS_CONST_CAST(float*, dir), query.dir);
        query.limit = limit;
        query.result = reach;
        glm_vec3_scale(ECS_CONST_CAST(float*, dir), reach, motion);
        box_collide_sweep(a, b, motion, radius + BOX_COLLIDE_SHARE, query.min, query.max);
        box_collide_overlap(&query, motion, box_collide_face_clear, &query);
        result = query.result;
        goto done;
    }

    gap = gap > 0 ? gap : fmaxf(gap + limit, 0);
    if (approach > 0) {
        result = gap / approach;
    }

done:
    return result;
}

int32_t box_collider_push(
    const box_collider_t *c,
    const vec3 a,
    const vec3 b,
    float radius,
    const vec3 hint,
    bool surface,
    box_collider_visit_t visit,
    void *ctx)
{
    box_collider_contact_t contact;
    box_collider_contact_t *out = &contact;
    vec3 p, q, n, f;
    vec3 down = { 0, -1, 0 };
    float separation, t = 0;
    bool hit = false;
    int32_t result = 0;
    if (c->kind == BoxColliderMesh) {
        result = box_collide_mesh_push(c, a, b, radius, hint, surface, visit, ctx);
        goto done;
    }

    separation = box_collide_nearest(c, a, b, radius, p, q);
    if (separation >= 0) {
        goto done;
    }

    result = 1;

    separation -= box_collide_normal(c, a, b, hint, p, q, n);
    box_collide_world_dir(c, n, out->normal);
    out->depth = -separation;
    out->round = false;
    glm_vec3_copy(out->normal, out->surface);
    if (!surface || out->normal[1] < BOX_CONTROLLER_SUPPORT) {
        goto found;
    }

    if (box_collide_face(c, q, f)) {
        box_collide_world_dir(c, f, out->surface);
        goto found;
    }

    hit = box_collider_ray(c, a, down, FLT_MAX, &t, f);
    if (hit && t > 0) {
        glm_vec3_copy(f, out->surface);
    } else if (!hit) {
        glm_vec3_copy((vec3){ 0, 1, 0 }, out->surface);
        out->round = !box_collide_edge(c, q);
    }

found:
    visit(out, ctx);

done:
    return result;
}

/** The nearest hit of a ray in the frame of a collider */
typedef struct box_collide_hit_t {
    float t;   /**< Distance of the hit in lengths of the direction */
    float max; /**< Longest distance that counts */
    vec3 n;    /**< Normal of the surface at the hit, in the frame of the collider */
    bool hit;  /**< The ray hits */
} box_collide_hit_t;

/** Keep a hit of a ray when it is the nearest so far.
 *
 * @param h The nearest hit, written
 * @param t Distance of the hit
 * @param n Normal of the surface at the hit
 */
static void box_collide_hit(
    box_collide_hit_t *h,
    float t,
    const vec3 n)
{
    if (t >= 0 && t <= h->max && (!h->hit || t < h->t)) {
        h->hit = true;
        h->t = t;
        glm_vec3_copy(ECS_CONST_CAST(float*, n), h->n);
    }
}

/** Intersect a ray with the outside of a ball.
 *
 * @param o Origin of the ray
 * @param d Direction of the ray
 * @param y Height of the center of the ball on the axis
 * @param radius Radius of the ball
 * @param h The nearest hit, written
 */
static void box_collide_ray_ball(
    const vec3 o,
    const vec3 d,
    float y,
    float radius,
    box_collide_hit_t *h)
{
    vec3 oc = { o[0], o[1] - y, o[2] };
    vec3 n;
    float a = glm_vec3_dot(ECS_CONST_CAST(float*, d), ECS_CONST_CAST(float*, d));
    float b = glm_vec3_dot(oc, ECS_CONST_CAST(float*, d));
    float c = glm_vec3_dot(oc, oc) - radius * radius;
    float disc = b * b - a * c, t = 0;
    if (a > 1e-12f && disc >= 0 && radius > 0) {
        t = (-b - sqrtf(disc)) / a;
        glm_vec3_muladds(ECS_CONST_CAST(float*, d), t, oc);
        glm_vec3_scale(oc, 1.0f / radius, n);
        box_collide_hit(h, t, n);
    }
}

/** Intersect a ray with the outside of the side of a cylinder along the axis.
 *
 * @param o Origin of the ray
 * @param d Direction of the ray
 * @param radius Radius of the cylinder
 * @param height Half height of the side
 * @param h The nearest hit, written
 */
static void box_collide_ray_side(
    const vec3 o,
    const vec3 d,
    float radius,
    float height,
    box_collide_hit_t *h)
{
    float a = d[0] * d[0] + d[2] * d[2];
    float b = o[0] * d[0] + o[2] * d[2];
    float c = o[0] * o[0] + o[2] * o[2] - radius * radius;
    float disc = b * b - a * c, t = 0;
    vec3 n = { 0, 0, 0 };
    if (a > 1e-12f && disc >= 0 && radius > 0) {
        t = (-b - sqrtf(disc)) / a;
        n[0] = (o[0] + d[0] * t) / radius;
        n[2] = (o[2] + d[2] * t) / radius;
        if (fabsf(o[1] + d[1] * t) <= height) {
            box_collide_hit(h, t, n);
        }
    }
}

/** Intersect a ray with the outside of a collider in its own frame.
 *
 * @param c The collider
 * @param o Origin of the ray
 * @param d Direction of the ray
 * @param h The nearest hit, written; a ray that starts inside hits at 0 with a zero normal
 */
static void box_collide_ray_local(
    const box_collider_t *c,
    const vec3 o,
    const vec3 d,
    box_collide_hit_t *h)
{
    const float *e = c->half;
    float core = e[1] - e[0] > 0 ? e[1] - e[0] : 0;
    float flat = o[0] * o[0] + o[2] * o[2];
    vec3 zero = { 0, 0, 0 }, n = { 0, 0, 0 };
    int32_t i;
    if (c->kind == BoxColliderSphere) {
        if (glm_vec3_norm2(ECS_CONST_CAST(float*, o)) <= e[0] * e[0]) {
            box_collide_hit(h, 0, zero);
        }

        box_collide_ray_ball(o, d, 0, e[0], h);
    } else if (c->kind == BoxColliderCapsule) {
        float y = fminf(fmaxf(o[1], -core), core);
        if (flat + (o[1] - y) * (o[1] - y) <= e[0] * e[0]) {
            box_collide_hit(h, 0, zero);
        }

        box_collide_ray_side(o, d, e[0], core, h);
        box_collide_ray_ball(o, d, core, e[0], h);
        box_collide_ray_ball(o, d, -core, e[0], h);
    } else if (c->kind == BoxColliderCylinder) {
        if (flat <= e[0] * e[0] && fabsf(o[1]) <= e[1]) {
            box_collide_hit(h, 0, zero);
        }

        box_collide_ray_side(o, d, e[0], e[1], h);
        for (i = -1; i <= 1 && fabsf(d[1]) > 1e-12f; i += 2) {
            float t = ((float)i * e[1] - o[1]) / d[1];
            float x = o[0] + d[0] * t, z = o[2] + d[2] * t;
            n[1] = (float)i;
            if ((float)i * d[1] < 0 && x * x + z * z <= e[0] * e[0]) {
                box_collide_hit(h, t, n);
            }
        }
    } else {
        float lo = 0, hi = h->max;
        int32_t entry = -1;
        bool result = true;
        for (i = 0; i < 3 && result; i ++) {
            if (fabsf(d[i]) < 1e-12f) {
                result = o[i] >= -e[i] && o[i] <= e[i];
            } else {
                float t0 = (-e[i] - o[i]) / d[i];
                float t1 = (e[i] - o[i]) / d[i];
                if (fminf(t0, t1) > lo) {
                    lo = fminf(t0, t1);
                    entry = i;
                }

                hi = fminf(hi, fmaxf(t0, t1));
                result = lo <= hi;
            }
        }

        if (result && entry >= 0) {
            n[entry] = d[entry] < 0 ? 1.0f : -1.0f;
        }

        if (result) {
            box_collide_hit(h, lo, n);
        }
    }
}

/** A ray against the faces of a mesh */
typedef struct box_collide_ray_t {
    box_collide_query_t q;  /**< The collider and the position of its pose */
    box_bvh_ray_t ray;      /**< The ray, relative to the origin of the collider */
    float reach;            /**< Distance of the nearest hit so far, the longest that counts */
    vec3 n;                 /**< Normal of the nearest hit, facing the origin of the ray */
    bool hit;               /**< The ray hit a face */
} box_collide_ray_t;

/** Keep the hit of a ray with either side of a face when it is the nearest so far.
 *
 * @param face The face
 * @param ctx The ray
 * @return true to keep walking
 */
static bool box_collide_face_ray(
    int32_t face,
    void *ctx)
{
    box_collide_ray_t *r = ctx;
    box_collide_poly_t f;
    vec3 d, x;
    float denom, t;
    if (!box_collide_poly(&r->q, face, &f)) {
        goto done;
    }

    denom = glm_vec3_dot(r->ray.dir, f.n);
    if (denom == 0) {
        goto done;
    }

    glm_vec3_sub(f.v[0], r->ray.origin, d);
    t = glm_vec3_dot(d, f.n) / denom;
    if (t < 0 || t > r->reach) {
        goto done;
    }

    glm_vec3_copy(r->ray.origin, x);
    glm_vec3_muladds(r->ray.dir, t, x);
    const box_collider_t *c = r->q.c;
    if (c->cuts && box_cut_contains(c->world, c->cuts, (vec3){
        c->origin[0] + x[0], c->origin[1] + x[1], c->origin[2] + x[2]}))
    {
        goto done;
    }

    if (box_collide_in_poly(x, &f)) {
        glm_vec3_scale(f.n, denom > 0 ? -1.0f : 1.0f, r->n);
        r->reach = t;
        r->hit = true;
    }

done:
    return true;
}

bool box_collider_ray(
    const box_collider_t *c,
    const vec3 origin,
    const vec3 dir,
    float max,
    float *t,
    vec3 normal)
{
    vec3 o, d;
    box_collide_hit_t h = { .max = max };
    if (c->kind == BoxColliderMesh) {
        box_collide_ray_t r = { .hit = false };
        float len = glm_vec3_norm(ECS_CONST_CAST(float*, dir));
        box_collide_query_init(c, origin, origin, 0, NULL, &r.q);
        r.reach = max < FLT_MAX / fmaxf(len, 1.0f) ? max * len : FLT_MAX;
        if (box_bvh_ray_init(&r.ray, origin, dir)) {
            box_bvh_ray_placed(&c->mesh->tree, &c->pose, &r.ray, &r.reach, box_collide_face_ray,
                &r);
        }

        h.hit = r.hit;
        h.t = r.hit ? r.reach / len : 0;
        if (r.hit && normal) {
            glm_vec3_copy(r.n, normal);
        }

        goto done;
    }

    box_collide_local(c, origin, o);
    box_collide_local_dir(c, dir, d);
    box_collide_ray_local(c, o, d, &h);
    if (h.hit && normal) {
        box_collide_world_dir(c, h.n, normal);
    }

done:
    if (h.hit) {
        *t = h.t;
    }

    return h.hit;
}
