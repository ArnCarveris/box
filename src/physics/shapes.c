/**
 * @file physics/shapes.c
 * @brief Collision shapes of a body, from the meshes its entity and its descendants resolved to.
 */

#include "compound.h"
#include "room.h"
#include "../geometry/mesh_cache.h"
#include <box/controllers.h>
#include <float.h>
#include <math.h>

/** Relative difference below which the extents of a round shape count as equal */
#define BOX_PHYSICS_ROUND (0.01f)

/** Vertices of a simplified hull: any hull of so many stays below the edge limit of Box3D */
#define BOX_PHYSICS_HULL_VERTICES (44)

/** Distance below which the corners of triangles are welded, to find the edges they share */
#define BOX_PHYSICS_WELD (1e-4f)

/** What the shapes of a body are added to */
typedef struct box_physics_shapes_t {
    const ecs_world_t *world; /**< The world */
    ecs_entity_t root;        /**< Entity with the RigidBody */
    const RigidBody *rb;      /**< The RigidBody */
    box_physics_compound_t *compound; /**< Takes the shapes instead of a body, NULL for a body */
    b3BodyId id;              /**< The Box3D body */
    PhysicsBody *body;        /**< Its body, which keeps the triangles */
    ecs_vec_t *points;        /**< b3Vec3, gathers the corners of the triangles of a body that
                               *   moves, which become one shape; NULL to add those of each mesh */
    ecs_vec_t *indices;       /**< int32_t, gathers three corners for each triangle */
    b3WorldTransform pose;    /**< Pose of the body in world space */
    b3ShapeDef def;           /**< Surface and density of its shapes */
    bool dynamic;             /**< Has a mass: convex, but for a TriangleCollider */
} box_physics_shapes_t;

/** A mesh placed in the frame of a body */
typedef struct box_physics_mesh_t {
    const box_mesh_t *mesh;      /**< The mesh of the shape */
    const ShapeSurface *surface; /**< Its surface, NULL for none */
    ecs_entity_t component;      /**< The shape component the mesh was generated for */
    mat3 basis;                  /**< Axes of the mesh in the frame of the body, with scale */
    vec3 offset;                 /**< Origin of the mesh in the frame of the body */
} box_physics_mesh_t;

/** Convert a vector to Box3D.
 *
 * @param v The vector
 * @return The Box3D vector
 */
static b3Vec3 box_physics_vec(
    const vec3 v)
{
    return (b3Vec3){ v[0], v[1], v[2] };
}

/** Add a ball or capsule that is still round once placed.
 *
 * @param s The shapes of the body
 * @param m The placed mesh
 * @return false when the mesh is no ball or capsule, or is stretched
 */
static bool box_physics_round_add(
    const box_physics_shapes_t *s,
    const box_physics_mesh_t *m)
{
    bool ball = m->component == ecs_id(Sphere) || m->component == ecs_id(IcoSphere);
    bool capsule = m->component == ecs_id(Capsule);
    vec3 mid, center, axis, a, b;
    float half[3];
    for (int32_t i = 0; i < 3; i ++) {
        half[i] = glm_vec3_norm(ECS_CONST_CAST(float*, m->basis[i])) *
            (m->mesh->max[i] - m->mesh->min[i]) * 0.5f;
        mid[i] = (m->mesh->max[i] + m->mesh->min[i]) * 0.5f;
    }

    ball = ball && fabsf(half[1] - half[0]) <= half[0] * BOX_PHYSICS_ROUND;
    capsule = capsule && half[1] >= half[0];
    bool result = (ball || capsule) && fabsf(half[2] - half[0]) <= half[0] * BOX_PHYSICS_ROUND;
    if (result) {
        glm_mat3_mulv(ECS_CONST_CAST(vec3*, m->basis), mid, center);
        glm_vec3_add(center, ECS_CONST_CAST(float*, m->offset), center);
        glm_vec3_normalize_to(ECS_CONST_CAST(float*, m->basis[1]), axis);
        glm_vec3_scale(axis, ball ? 0 : half[1] - half[0], axis);
        glm_vec3_sub(center, axis, a);
        glm_vec3_add(center, axis, b);
        b3Capsule shape = { box_physics_vec(a), box_physics_vec(b), half[0] };
        if (s->compound) {
            box_physics_compound_capsule(s->compound, &shape, &s->def.baseMaterial);
        } else {
            b3CreateCapsuleShape(s->id, &s->def, &shape);
        }
    }

    return result;
}

/** Add the convex hull of a mesh, simplified when it has more edges than Box3D takes.
 *
 * @param s The shapes of the body
 * @param points The vertices of the mesh in the frame of the body
 * @param count The number of vertices
 * @return false when the points have no hull, as those of a flat shape
 */
static bool box_physics_hull_add(
    const box_physics_shapes_t *s,
    const b3Vec3 *points,
    int32_t count)
{
    b3HullData *hull = b3CreateHull(points, count, B3_MAX_HULL_VERTICES);
    if (!hull) {
        hull = b3CreateHull(points, count, BOX_PHYSICS_HULL_VERTICES);
    }

    if (hull && s->compound) {
        box_physics_compound_hull(s->compound, hull, &s->def.baseMaterial);
    } else if (hull) {
        b3CreateHullShape(s->id, &s->def, hull);
        b3DestroyHull(hull);
    }

    return hull != NULL;
}

/** Make a shape of triangles. They have no mass and do not touch other triangles.
 *
 * @param s The shapes of the body
 * @param points The corners in the frame of the body
 * @param count The number of corners
 * @param indices Three corners for each triangle, counter-clockwise
 * @param index_count The number of indices
 * @return false when no triangle has an area
 */
static bool box_physics_mesh_add(
    const box_physics_shapes_t *s,
    b3Vec3 *points,
    int32_t count,
    int32_t *indices,
    int32_t index_count)
{
    b3MeshData *data = b3CreateMesh(&(b3MeshDef){
        .vertices = points,
        .indices = indices,
        .vertexCount = count,
        .triangleCount = index_count / 3,
        .weldVertices = true,
        .weldTolerance = BOX_PHYSICS_WELD,
        .identifyEdges = true
    }, NULL, 0);
    if (data && s->compound) {
        box_physics_compound_mesh(s->compound, data, &s->def.baseMaterial);
    } else if (data) {
        b3ShapeDef def = s->def;
        def.density = 0;
        *ecs_vec_append_t(NULL, &s->body->meshes, b3MeshData*) = data;
        b3CreateMeshShape(s->id, &def, data, b3Vec3_one);
    }

    return data != NULL;
}

/** Add the triangles of a mesh. Those of a body that moves are gathered: each shape costs time
 * in every step.
 *
 * @param s The shapes of the body
 * @param m The placed mesh
 * @param points The vertices of the mesh in the frame of the body
 * @return false when no triangle has an area
 */
static bool box_physics_triangles_add(
    const box_physics_shapes_t *s,
    const box_physics_mesh_t *m,
    b3Vec3 *points)
{
    int32_t vertex_count = m->mesh->vertex_count;
    int32_t count = m->mesh->index_count ? m->mesh->index_count : vertex_count;
    int32_t first = s->points ? ecs_vec_count(s->points) : 0;
    int32_t last = glm_mat3_det(ECS_CONST_CAST(vec3*, m->basis)) < 0 ? 1 : 2;
    int32_t *indices = ecs_os_malloc_n(int32_t, count);
    float area = 0;
    for (int32_t i = 0; i + 2 < count; i += 3) {
        int32_t corners[3];
        for (int32_t k = 0; k < 3; k ++) {
            corners[k] = m->mesh->index_count ? (int32_t)m->mesh->indices[i + k] : i + k;
        }

        const b3Vec3 *a = &points[corners[0]];
        area = fmaxf(area, b3Length(b3Cross(b3Sub(points[corners[1]], *a),
            b3Sub(points[corners[2]], *a))));
        indices[i] = first + corners[0];
        indices[i + 3 - last] = first + corners[1];
        indices[i + last] = first + corners[2];
    }

    bool result = area > FLT_MIN;
    if (result && s->points) {
        ecs_os_memcpy_n(ecs_vec_grow_t(NULL, s->points, b3Vec3, vertex_count), points, b3Vec3,
            vertex_count);
        ecs_os_memcpy_n(ecs_vec_grow_t(NULL, s->indices, int32_t, count / 3 * 3), indices, int32_t,
            count / 3 * 3);
    } else if (result) {
        result = box_physics_mesh_add(s, points, vertex_count, indices, count);
    }

    ecs_os_free(indices);

    return result;
}

/** Place the mesh of a shape in the frame of the body.
 *
 * @param s The shapes of the body
 * @param e The shape
 * @param out Receives the placed mesh
 * @return false when the entity has no mesh or no world transform
 */
static bool box_physics_place(
    const box_physics_shapes_t *s,
    ecs_entity_t e,
    box_physics_mesh_t *out)
{
    WorldTransform buf;
    const ShapeMesh *shape = ecs_get(s->world, e, ShapeMesh);
    const WorldTransform *t = shape && shape->mesh ? box_transform_world(s->world, e, &buf) : NULL;
    const box_mesh_cache_t *cache = box_mesh_cache_of(s->world);
    versor q = { s->pose.q.v.x, s->pose.q.v.y, s->pose.q.v.z, s->pose.q.s };
    mat3 inverse;
    vec3 offset;
    out->mesh = t && cache ? box_mesh_cache_get(cache, shape->mesh) : NULL;
    if (out->mesh) {
        out->surface = ecs_get(s->world, e, ShapeSurface);
        out->component = box_mesh_cache_component(cache, shape->mesh);
        glm_quat_mat3t(q, inverse);
        glm_mat3_mul(inverse, ECS_CONST_CAST(vec3*, t->basis), out->basis);
        for (int32_t i = 0; i < 3; i ++) {
            glm_vec3_scale(out->basis[i], shape->scale[i], out->basis[i]);
        }

        offset[0] = (float)(t->position[0] - s->pose.p.x);
        offset[1] = (float)(t->position[1] - s->pose.p.y);
        offset[2] = (float)(t->position[2] - s->pose.p.z);
        glm_mat3_mulv(inverse, offset, out->offset);
    }

    return out->mesh != NULL;
}

/** Add the shape of an entity to the body. Water is not solid.
 *
 * @param s The shapes of the body
 * @param e The shape
 */
static void box_physics_shape_add(
    const box_physics_shapes_t *s,
    ecs_entity_t e)
{
    box_physics_mesh_t m;
    bool placed = !(ecs_id(Water) && ecs_has(s->world, e, Water)) && box_physics_place(s, e, &m);
    uint32_t check = placed ? box_mesh_cache_check(box_mesh_cache_of(s->world),
        ecs_get(s->world, e, ShapeMesh)->mesh) : 0;
    bool valid = !(check & (BoxMeshIndexOutOfRange | BoxMeshNotFinite));
    if (placed && valid && !box_physics_round_add(s, &m)) {
        int32_t count = m.mesh->vertex_count;
        b3Vec3 *points = ecs_os_malloc_n(b3Vec3, count);
        for (int32_t i = 0; i < count; i ++) {
            vec3 v;
            box_surface_vertex(m.surface, &m.mesh->vertices[i], v);
            glm_mat3_mulv(m.basis, v, v);
            glm_vec3_add(v, m.offset, v);
            points[i] = box_physics_vec(v);
        }

        bool triangles = m.component != ecs_id(Box) && (!s->dynamic ||
            (ecs_id(TriangleCollider) && ecs_has(s->world, e, TriangleCollider)));
        valid = (!triangles && box_physics_hull_add(s, points, count)) ||
            box_physics_triangles_add(s, &m, points);
        ecs_os_free(points);
    }

    if (!valid) {
        char *path = ecs_get_path(s->world, e);
        ecs_err("RigidBody: shape '%s' is flat or invalid and does not collide", path);
        ecs_os_free(path);
    }
}

/** Add the shapes of an entity and its descendants, down to the next RigidBody.
 *
 * @param s The shapes of the body
 * @param e The entity
 */
static void box_physics_tree_add(
    const box_physics_shapes_t *s,
    ecs_entity_t e)
{
    if (e == s->root || !ecs_has(s->world, e, RigidBody)) {
        if (!ecs_has_id(s->world, e, EcsDisabled) && ecs_has(s->world, e, ShapeMesh) &&
            box_physics_room_leaves(s->world, s->root, s->rb, e))
        {
            box_physics_shape_add(s, e);
        }

        ecs_iter_t it = ecs_children(s->world, e);
        while (ecs_children_next(&it)) {
            for (int32_t i = 0; i < it.count; i ++) {
                box_physics_tree_add(s, it.entities[i]);
            }
        }
    }
}

/** Get what the shapes of a body do not collide with: a kinematic body, such as a door, passes
 * through the bodies above it and what else moves on them.
 *
 * @param world The world
 * @param e The entity with the RigidBody
 * @return The group of its shapes, below 0
 */
static int box_physics_group(
    const ecs_world_t *world,
    ecs_entity_t e)
{
    ecs_entity_t above = e;
    ecs_entity_t body = e;
    while (above && ecs_get(world, body, RigidBody)->kind == RigidBodyKinematic) {
        above = box_physics_body_above(world, above);
        bool none = above && ecs_get(world, above, RigidBody)->kind == RigidBodyNone;
        body = above && !none ? above : body;
    }

    return -(int)((uint32_t)body & INT32_MAX);
}

/** Get the surface and density of the shapes of a body.
 *
 * @param rb The RigidBody
 * @return The definition of a shape
 */
static b3ShapeDef box_physics_surface(
    const RigidBody *rb)
{
    b3ShapeDef result = b3DefaultShapeDef();
    result.density = rb->density > 0 ? rb->density : result.density;
    result.baseMaterial.friction = rb->friction;
    result.baseMaterial.restitution = rb->restitution;

    return result;
}

void box_physics_shape_collect(
    const ecs_world_t *world,
    ecs_entity_t e,
    const RigidBody *rb,
    b3WorldTransform pose,
    box_physics_compound_t *compound)
{
    box_physics_shape_add(&(box_physics_shapes_t){
        .world = world, .rb = rb, .compound = compound, .pose = pose,
        .def = box_physics_surface(rb)
    }, e);
}

void box_physics_shapes_add(
    const ecs_world_t *world,
    ecs_entity_t e,
    const RigidBody *rb,
    int32_t space,
    b3BodyId id,
    PhysicsBody *body)
{
    ecs_vec_t points, indices;
    ecs_vec_init_t(NULL, &points, b3Vec3, 0);
    ecs_vec_init_t(NULL, &indices, int32_t, 0);
    bool moves = rb->kind != RigidBodyStatic;
    box_physics_shapes_t s = {
        .world = world,
        .points = moves ? &points : NULL,
        .indices = &indices,
        .root = e,
        .rb = rb,
        .id = id,
        .body = body,
        .pose = box_physics_pose_world(world, space, false, b3Body_GetTransform(id)),
        .def = box_physics_surface(rb),
        .dynamic = rb->kind == RigidBodyDynamic
    };
    s.def.filter.groupIndex = box_physics_group(world, e);
    if (box_physics_terrain_is(world, e, rb)) {
        box_physics_terrain_add(world, e, &s.def, id, body);
    } else {
        if (ecs_id(Terrain) && ecs_has(world, e, Terrain)) {
            ecs_err("RigidBody: a Terrain collides when static, with an extent below %d query "
                "tiles", BOX_PHYSICS_TERRAIN_TILES);
        }

        box_physics_tree_add(&s, e);
    }

    if (ecs_vec_count(&indices)) {
        box_physics_mesh_add(&s, ecs_vec_first_t(&points, b3Vec3), ecs_vec_count(&points),
            ecs_vec_first_t(&indices, int32_t), ecs_vec_count(&indices));
    }

    ecs_vec_fini_t(NULL, &points, b3Vec3);
    ecs_vec_fini_t(NULL, &indices, int32_t);
}
