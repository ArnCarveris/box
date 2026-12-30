/**
 * @file animation/skin_bake.c
 * @brief Bake of a Skin: the shapes below its rig merged into one mesh in the bind pose, each
 * vertex bound to its bones, and the clips sampled into the poses of the bones.
 */

#include "skin_fuse.h"
#include "skin_reduce.h"
#include "../geometry/mesh_cache.h"
#include <float.h>
#include <math.h>

/** An entity of the hierarchy of a rig */
typedef struct skin_node_t {
    ecs_entity_t entity;    /**< The entity */
    int32_t parent;         /**< Node of its parent, -1 for the root */
    int32_t bone;           /**< Bone of the node: its own or that of the nearest bone above */
    bool is_bone;           /**< A track writes its pose, or it is the root */
    bool fused;             /**< Its shape is a part of the fused surface */
    vec3 pose[3];           /**< Its position, rotation and scale in the bind pose */
    mat4 local;             /**< Its transform relative to its parent in the bind pose */
    mat4 model;             /**< Its transform relative to the root in the bind pose */
} skin_node_t;

/** A bone of a rig */
typedef struct skin_bone_t {
    int32_t node;           /**< Its node */
    int32_t parent;         /**< Bone above it, -1 for the root */
    mat4 rel;               /**< Transform of the parent of its node relative to the bone above */
    mat4 inverse;           /**< Inverse of its transform in the bind pose */
    vec3 pivot;             /**< Its origin in the bind pose */
    vec3 min;               /**< Minimum of the bind vertices it moves */
    vec3 max;               /**< Maximum of the bind vertices it moves */
    bool used;              /**< It moves a vertex */
} skin_bone_t;

/** A track of a clip that writes one number of the pose of a bone */
typedef struct skin_channel_t {
    int32_t clip;           /**< Index of its clip in the Skin */
    int32_t node;           /**< Node it writes */
    int32_t part;           /**< 0 position, 1 rotation, 2 scale */
    int32_t axis;           /**< 0 x, 1 y, 2 z */
    ecs_entity_t track;     /**< The track */
} skin_channel_t;

/** The hierarchy of a rig being baked and the mesh merged so far */
typedef struct skin_rig_t {
    ecs_vec_t nodes;        /**< skin_node_t, parents before their children */
    ecs_vec_t bones;        /**< skin_bone_t, parents before their children */
    ecs_vec_t channels;     /**< skin_channel_t */
    ecs_vec_t vertices;     /**< box_vertex_t */
    ecs_vec_t data;         /**< vec4, BOX_SKIN_DATA per vertex */
    ecs_vec_t indices;      /**< uint32_t */
    float blend;            /**< Skin.blend */
    ecs_vec_t parts;        /**< box_skin_part_t, the shapes of the fused surface */
    ecs_vec_t parents;      /**< int32_t, the bone above each bone, -1 for the root */
    ecs_vec_t pivots;       /**< vec3, the origin of each bone in the bind pose */
    float cell;             /**< Size of the cells of the fused surface at level 0 */
    int32_t level;          /**< Level of detail being merged */
    bool reduced;           /**< A shape has a mesh of its own at the level being merged */
} skin_rig_t;

/** Compose the transform of a pose as the transform systems do.
 *
 * @param pose The position, rotation and scale
 * @param out Receives the transform
 */
static void box_skin_local(
    vec3 pose[3],
    mat4 out)
{
    Position p = { pose[0][0], pose[0][1], pose[0][2] };
    Rotation r = { pose[1][0], pose[1][1], pose[1][2] };
    Scale s = { pose[2][0], pose[2][1], pose[2][2] };
    WorldTransform t;
    int32_t i;
    box_transform_local(&p, &r, &s, &t);
    glm_mat4_identity(out);
    for (i = 0; i < 3; i ++) {
        glm_vec3_copy(t.basis[i], out[i]);
        out[3][i] = (float)t.position[i];
    }
}

/** Add an entity and its descendants to the nodes of a rig.
 *
 * @param world The world
 * @param rig The rig
 * @param e The entity
 * @param parent Node of its parent, -1 for the root, whose own pose is not part of the rig
 */
static void box_skin_collect(
    const ecs_world_t *world,
    skin_rig_t *rig,
    ecs_entity_t e,
    int32_t parent)
{
    int32_t index = ecs_vec_count(&rig->nodes), i;
    skin_node_t *n = ecs_vec_append_t(NULL, &rig->nodes, skin_node_t);
    const Position *p = parent >= 0 ? ecs_get(world, e, Position) : NULL;
    const Rotation *r = p ? ecs_get(world, e, Rotation) : NULL;
    const Scale *s = p ? ecs_get(world, e, Scale) : NULL;
    ecs_os_zeromem(n);
    n->entity = e;
    n->parent = parent;
    n->is_bone = parent < 0;
    glm_vec3_one(n->pose[2]);
    if (p) {
        glm_vec3_copy((vec3){ (float)p->x, (float)p->y, (float)p->z }, n->pose[0]);
    }

    if (r) {
        glm_vec3_copy((vec3){ r->x, r->y, r->z }, n->pose[1]);
    }

    if (s) {
        glm_vec3_copy((vec3){ s->x, s->y, s->z }, n->pose[2]);
    }

    box_skin_local(n->pose, n->local);
    if (parent >= 0) {
        glm_mat4_mul(ecs_vec_get_t(&rig->nodes, skin_node_t, parent)->model, n->local, n->model);
    } else {
        glm_mat4_identity(n->model);
    }

    ecs_iter_t it = ecs_children(world, e);
    while (ecs_children_next(&it)) {
        for (i = 0; i < it.count; i ++) {
            box_skin_collect(world, rig, it.entities[i], index);
        }
    }
}

/** Find the node of an entity of a rig.
 *
 * @param rig The rig
 * @param e The entity
 * @return The node, -1 when the entity is not part of the rig
 */
static int32_t box_skin_node(
    const skin_rig_t *rig,
    ecs_entity_t e)
{
    const skin_node_t *nodes = ecs_vec_first(&rig->nodes);
    int32_t i, count = ecs_vec_count(&rig->nodes), result = -1;
    for (i = 0; i < count && result < 0; i ++) {
        result = nodes[i].entity == e ? i : -1;
    }

    return result;
}

/** Add a track of a clip to the channels of a rig when it writes the pose of one of its nodes,
 * which makes that node a bone.
 *
 * @param world The world
 * @param rig The rig
 * @param clip Index of the clip in the Skin
 * @param track The track
 */
static void box_skin_channel(
    const ecs_world_t *world,
    skin_rig_t *rig,
    int32_t clip,
    ecs_entity_t track)
{
    skin_node_t *nodes = ecs_vec_first(&rig->nodes);
    const AnimationTrackState *state = ecs_get(world, track, AnimationTrackState);
    const AnimationTrack *t = state && state->kind ? ecs_get(world, track, AnimationTrack) : NULL;
    int32_t part = -1, node = 0, axis;
    if (!t) {
        goto done;
    }

    part = state->component == ecs_id(Position) ? 0
        : state->component == ecs_id(Rotation) ? 1
        : state->component == ecs_id(Scale) ? 2 : -1;
    axis = state->offset / (part ? ECS_SIZEOF(float) : ECS_SIZEOF(double));
    if (t->target && t->target[0]) {
        node = box_skin_node(rig, box_animation_lookup(world, nodes[0].entity, t->target));
    }

    if (part < 0 || node < 0 || axis < 0 || axis > 2) {
        goto done;
    }

    nodes[node].is_bone = true;
    *ecs_vec_append_t(NULL, &rig->channels, skin_channel_t) = (skin_channel_t){
        .clip = clip, .node = node, .part = part, .axis = axis, .track = track
    };
done:
    return;
}

/** Collect the channels of the clips of a Skin, then make a bone of every node they write or that
 * has a RigidBody, which a Ragdoll moves.
 *
 * @param world The world
 * @param rig The rig
 * @param skin The skin
 */
static void box_skin_bones(
    const ecs_world_t *world,
    skin_rig_t *rig,
    const Skin *skin)
{
    const ecs_entity_t *clips = ecs_vec_first(&skin->clips);
    int32_t c, i, count = ecs_vec_count(&skin->clips);
    for (c = 0; c < count; c ++) {
        if (!clips[c] || !ecs_is_alive(world, clips[c])) {
            continue;
        }

        ecs_iter_t it = ecs_children(world, clips[c]);
        while (ecs_children_next(&it)) {
            for (i = 0; i < it.count; i ++) {
                box_skin_channel(world, rig, c, it.entities[i]);
            }
        }
    }

    skin_node_t *nodes = ecs_vec_first(&rig->nodes);
    count = ecs_vec_count(&rig->nodes);
    for (i = 0; i < count; i ++) {
        skin_node_t *n = &nodes[i];
        n->is_bone |= ecs_id(RigidBody) && ecs_has(world, n->entity, RigidBody);
        if (!n->is_bone) {
            n->bone = nodes[n->parent].bone;
            continue;
        }

        n->bone = ecs_vec_count(&rig->bones);
        skin_bone_t *b = ecs_vec_append_t(NULL, &rig->bones, skin_bone_t);
        ecs_os_zeromem(b);
        b->node = i;
        b->parent = n->parent >= 0 ? nodes[n->parent].bone : -1;
        glm_mat4_identity(b->rel);
        if (n->parent >= 0) {
            const skin_bone_t *above = ecs_vec_get_t(&rig->bones, skin_bone_t, b->parent);
            mat4 inverse;
            glm_mat4_inv(nodes[above->node].model, inverse);
            glm_mat4_mul(inverse, nodes[n->parent].model, b->rel);
        }

        glm_mat4_inv(n->model, b->inverse);
        glm_vec3_copy(n->model[3], b->pivot);
        glm_vec3_fill(b->min, FLT_MAX);
        glm_vec3_fill(b->max, -FLT_MAX);
    }
}

/** Add a bone to the bones of a vertex with a weight, in place of its lightest when the vertex
 * has all it can hold.
 *
 * @param bones The bones of the vertex
 * @param weights Their weights, 0 for an unused one
 * @param bone The bone
 * @param weight Its weight
 */
static void box_skin_influence(
    vec4 bones,
    vec4 weights,
    int32_t bone,
    float weight)
{
    int32_t i, least = 1;
    for (i = 1; i < BOX_SKIN_INFLUENCES; i ++) {
        least = weights[i] < weights[least] ? i : least;
    }

    if (weight > weights[least]) {
        bones[least] = (float)bone;
        weights[least] = weight;
    }
}

/** Grow the bounds of the bind vertices of the bones of a vertex by the vertex, at level 0.
 *
 * @param rig The rig
 * @param p The vertex in the bind pose
 * @param bones Its bones
 * @param weights Their weights
 */
static void box_skin_track(
    skin_rig_t *rig,
    const vec3 p,
    const vec4 bones,
    const vec4 weights)
{
    skin_bone_t *all = ecs_vec_first(&rig->bones);
    int32_t i;
    for (i = 0; i < BOX_SKIN_INFLUENCES && !rig->level; i ++) {
        skin_bone_t *b = &all[(int32_t)bones[i]];
        if (weights[i] > 0.0f) {
            glm_vec3_minv(b->min, ECS_CONST_CAST(float*, p), b->min);
            glm_vec3_maxv(b->max, ECS_CONST_CAST(float*, p), b->max);
            b->used = true;
        }
    }
}

/** Bind a vertex to its bones: the bone of its shape, and within the blend distance of a joint
 * the bone on the other side of it, half each at the joint.
 *
 * @param rig The rig
 * @param bone The bone of its shape
 * @param p The vertex in the bind pose
 * @param bones Receives its bones
 * @param weights Receives their weights, which add up to 1
 */
static void box_skin_weigh(
    skin_rig_t *rig,
    int32_t bone,
    vec3 p,
    vec4 bones,
    vec4 weights)
{
    skin_bone_t *all = ecs_vec_first(&rig->bones);
    int32_t i, count = ecs_vec_count(&rig->bones);
    float rest = 0.0f;
    glm_vec4_zero(bones);
    glm_vec4_zero(weights);
    bones[0] = (float)bone;
    for (i = 1; i < count && rig->blend > 0.0f; i ++) {
        bool joint = i == bone || all[i].parent == bone;
        float d = joint ? glm_vec3_distance(p, all[i].pivot) : rig->blend;
        if (d < rig->blend) {
            box_skin_influence(bones, weights, i == bone ? all[i].parent : i,
                0.5f * (1.0f - d / rig->blend));
        }
    }

    for (i = 1; i < BOX_SKIN_INFLUENCES; i ++) {
        rest += weights[i];
    }

    if (rest > 0.5f) {
        glm_vec4_scale(weights, 0.5f / rest, weights);
        rest = 0.5f;
    }

    weights[0] = 1.0f - rest;
    box_skin_track(rig, p, bones, weights);
}

/** Append the triangles of a shape to the mesh of a rig, reversed for the back of a shape that
 * shows its back faces.
 *
 * @param rig The rig
 * @param mesh The mesh of the shape
 * @param base Index of the first of its vertices in the mesh of the rig
 * @param reverse Whether to reverse the winding
 */
static void box_skin_triangles(
    skin_rig_t *rig,
    const box_mesh_t *mesh,
    uint32_t base,
    bool reverse)
{
    int32_t i, first = ecs_vec_count(&rig->indices);
    ecs_vec_set_count_t(NULL, &rig->indices, uint32_t, first + mesh->index_count);
    uint32_t *out = ecs_vec_get_t(&rig->indices, uint32_t, first);
    for (i = 0; i + 2 < mesh->index_count; i += 3) {
        out[i] = base + mesh->indices[i];
        out[i + 1] = base + mesh->indices[i + (reverse ? 2 : 1)];
        out[i + 2] = base + mesh->indices[i + (reverse ? 1 : 2)];
    }
}

/** Append the vertices of a shape to the mesh of a rig, in the bind pose and bound to their
 * bones, with the material of the shape as their data: its linear color and roughness, its
 * metallic, and whether it has textures, so it shows those of the instance.
 *
 * @param world The world
 * @param rig The rig
 * @param n The node of the shape
 * @param mesh The mesh of the shape
 * @param scale The instance scale of the shape
 * @param side 1 for its front faces, -1 for its back faces, whose normals are reversed
 */
static void box_skin_vertices(
    const ecs_world_t *world,
    skin_rig_t *rig,
    const skin_node_t *n,
    const box_mesh_t *mesh,
    const vec3 scale,
    float side)
{
    const Rgb *rgb = ecs_get(world, n->entity, Rgb);
    const PbrMaterial *pbr = ecs_get(world, n->entity, PbrMaterial);
    Rgb color = rgb ? *rgb : (Rgb){ 204, 204, 204 };
    vec4 shade = {
        box_srgb8_to_linear(color.r), box_srgb8_to_linear(color.g), box_srgb8_to_linear(color.b),
        pbr ? pbr->roughness : 1.0f
    };
    const PbrTextures *maps = ecs_get(world, n->entity, PbrTextures);
    bool textured = maps && (maps->albedo || maps->emissive || maps->orm || maps->normal);
    vec4 extra = { pbr ? pbr->metallic : 0.0f, textured ? 1.0f : 0.0f, 0.0f, 0.0f };
    int32_t i, first = ecs_vec_count(&rig->vertices);
    mat4 model;
    mat3 basis, normal;
    glm_mat4_copy(ECS_CONST_CAST(vec4*, n->model), model);
    for (i = 0; i < 3; i ++) {
        glm_vec4_scale(model[i], scale[i], model[i]);
    }

    glm_mat4_pick3(model, basis);
    glm_mat3_copy(basis, normal);
    if (fabsf(glm_mat3_det(basis)) > FLT_MIN) {
        glm_mat3_inv(basis, normal);
        glm_mat3_transpose(normal);
    }

    ecs_vec_set_count_t(NULL, &rig->vertices, box_vertex_t, first + mesh->vertex_count);
    ecs_vec_set_count_t(NULL, &rig->data, vec4, (first + mesh->vertex_count) * BOX_SKIN_DATA);
    for (i = 0; i < mesh->vertex_count; i ++) {
        const box_vertex_t *v = &mesh->vertices[i];
        box_vertex_t *out = ecs_vec_get_t(&rig->vertices, box_vertex_t, first + i);
        vec4 *data = ecs_vec_get_t(&rig->data, vec4, (first + i) * BOX_SKIN_DATA);
        glm_mat4_mulv3(model, ECS_CONST_CAST(float*, v->position), 1.0f, out->position);
        glm_mat3_mulv(normal, ECS_CONST_CAST(float*, v->normal), out->normal);
        glm_vec3_normalize(out->normal);
        glm_vec3_scale(out->normal, side, out->normal);
        glm_vec2_copy(ECS_CONST_CAST(float*, v->uv), out->uv);
        box_skin_weigh(rig, n->bone, out->position, data[0], data[1]);
        glm_vec4_copy(shade, data[2]);
        glm_vec4_copy(extra, data[3]);
    }
}

/** Append the shape of a node to the mesh of a rig, at the level of detail being merged.
 *
 * @param world The world
 * @param rig The rig
 * @param n The node
 */
static void box_skin_shape(
    const ecs_world_t *world,
    skin_rig_t *rig,
    const skin_node_t *n)
{
    const ShapeMesh *sm = ecs_get(world, n->entity, ShapeMesh);
    uint32_t handle = sm ? sm->mesh : 0;
    box_mesh_cache_t *cache = box_mesh_cache_of(world);
    uint32_t level = handle && rig->level ? box_mesh_cache_lod(cache, handle, rig->level) : 0;
    const box_mesh_t *reduced = level ? box_mesh_cache_get(cache, level) : NULL;
    const box_mesh_t *mesh = handle ? box_mesh_cache_get(cache, handle) : NULL;
    if (n->fused || !mesh || !mesh->vertex_count || !mesh->index_count ||
        ecs_has_id(world, n->entity, EcsDisabled))
    {
        goto done;
    }

    if (reduced && reduced->vertex_count && reduced->index_count) {
        uint32_t before = box_mesh_cache_lod(cache, handle, rig->level - 1);
        rig->reduced = rig->reduced || level != before;
        mesh = reduced;
    }

    const BackFaceMode *back = ecs_get(world, n->entity, BackFaceMode);
    mat3 basis;
    glm_mat4_pick3(ECS_CONST_CAST(vec4*, n->model), basis);
    bool mirrored = glm_mat3_det(basis) * sm->scale[0] * sm->scale[1] * sm->scale[2] < 0.0f;
    uint32_t base = (uint32_t)ecs_vec_count(&rig->vertices);
    box_skin_vertices(world, rig, n, mesh, sm->scale, 1.0f);
    box_skin_triangles(rig, mesh, base, mirrored);
    if (back && *back == BackFacePlain) {
        base = (uint32_t)ecs_vec_count(&rig->vertices);
        box_skin_vertices(world, rig, n, mesh, sm->scale, -1.0f);
        box_skin_triangles(rig, mesh, base, !mirrored);
    }

done:
    return;
}

/** Grow bounds by the box of the bind vertices of every bone of a rig moved by a palette.
 *
 * @param rig The rig
 * @param rows The palette, BOX_SKIN_ROWS vectors per bone
 * @param min The minimum of the bounds
 * @param max The maximum of the bounds
 */
static void box_skin_grow(
    const skin_rig_t *rig,
    const vec4 *rows,
    vec3 min,
    vec3 max)
{
    const skin_bone_t *bones = ecs_vec_first(&rig->bones);
    int32_t i, k, r, count = ecs_vec_count(&rig->bones);
    for (i = 0; i < count; i ++) {
        const skin_bone_t *b = &bones[i];
        const vec4 *m = &rows[i * BOX_SKIN_ROWS];
        for (k = 0; k < 8 && b->used; k ++) {
            vec4 corner = {
                (k & 1) ? b->max[0] : b->min[0], (k & 2) ? b->max[1] : b->min[1],
                (k & 4) ? b->max[2] : b->min[2], 1.0f
            };
            vec3 moved;
            for (r = 0; r < BOX_SKIN_ROWS; r ++) {
                moved[r] = glm_vec4_dot(ECS_CONST_CAST(float*, m[r]), corner);
            }

            glm_vec3_minv(min, moved, min);
            glm_vec3_maxv(max, moved, max);
        }
    }
}

/** Poses a clip of a Skin is baked into.
 *
 * @param duration The duration of the clip
 * @param rate Poses per second
 * @return The poses, 1 for a clip without a duration
 */
static int32_t box_skin_frames(
    float duration,
    float rate)
{
    int32_t result = 1;
    if (duration > 0.0f && isfinite(duration)) {
        float frames = ceilf(duration * rate) + 1.0f;
        result = frames < 2.0f ? 2
            : frames > (float)BOX_SKIN_FRAMES_MAX ? BOX_SKIN_FRAMES_MAX : (int32_t)frames;
    }

    return result;
}

/** Get the name of a node of a rig as box_animation_lookup finds it: its own, or for the child of
 * an instance that of the child of the prefab it was made from.
 *
 * @param world The world
 * @param parent The parent of the node
 * @param e The node
 * @return The name, NULL for none
 */
static const char* box_skin_node_name(
    const ecs_world_t *world,
    ecs_entity_t parent,
    ecs_entity_t e)
{
    const char *result = ecs_get_name(world, e);
    ecs_entity_t base;
    for (int32_t i = 0; !result && (base = ecs_get_target(world, e, EcsIsA, i)); i ++) {
        ecs_entity_t above = ecs_get_parent(world, base);
        result = above && ecs_has_pair(world, parent, EcsIsA, above) ? ecs_get_name(world, base) :
            NULL;
    }

    return result;
}

/** Get the path of a node from the root of its rig.
 *
 * @param world The world
 * @param nodes The nodes of the rig
 * @param node The node
 * @return The path, to be freed, NULL for the root or when a node on the way has no name
 */
static char* box_skin_node_path(
    const ecs_world_t *world,
    const skin_node_t *nodes,
    int32_t node)
{
    char *result = NULL;
    bool named = true;
    while (named && nodes[node].parent >= 0) {
        ecs_entity_t parent = nodes[nodes[node].parent].entity;
        const char *name = box_skin_node_name(world, parent, nodes[node].entity);
        char *below = result;
        named = name != NULL;
        result = named ? flecs_asprintf("%s%s%s", name, below ? "." : "", below ? below : "") :
            NULL;
        ecs_os_free(below);
        node = nodes[node].parent;
    }

    return result;
}

/** Copy the bones of a rig into a bake.
 *
 * @param world The world
 * @param rig The rig
 * @param out The bake
 */
static void box_skin_export_bones(
    const ecs_world_t *world,
    const skin_rig_t *rig,
    box_skin_bake_t *out)
{
    const skin_node_t *nodes = ecs_vec_first(&rig->nodes);
    const skin_bone_t *bones = ecs_vec_first(&rig->bones);
    int32_t i, count = ecs_vec_count(&rig->bones);
    out->bones = ecs_os_calloc_n(box_skin_bone_t, count);
    out->bone_count = count;
    for (i = 0; i < count; i ++) {
        const skin_node_t *n = &nodes[bones[i].node];
        box_skin_bone_t *b = &out->bones[i];
        mat4 local;
        b->parent = bones[i].parent;
        ecs_os_memcpy(b->pose, n->pose, ECS_SIZEOF(b->pose));
        glm_mat4_copy(ECS_CONST_CAST(vec4*, bones[i].rel), b->rel);
        glm_mat4_copy(ECS_CONST_CAST(vec4*, bones[i].inverse), b->inverse);
        glm_mat4_copy(ECS_CONST_CAST(vec4*, n->local), local);
        glm_mat4_mul(b->rel, local, b->rest);
        glm_vec3_copy(ECS_CONST_CAST(float*, bones[i].min), b->min);
        glm_vec3_copy(ECS_CONST_CAST(float*, bones[i].max), b->max);
        b->path = box_skin_node_path(world, nodes, bones[i].node);
    }
}

/** Copy the channels of the clips of a Skin into a bake, with a record per clip.
 *
 * @param world The world
 * @param rig The rig, its channels by clip
 * @param skin The skin
 * @param out The bake
 */
static void box_skin_export_clips(
    const ecs_world_t *world,
    const skin_rig_t *rig,
    const Skin *skin,
    box_skin_bake_t *out)
{
    const ecs_entity_t *clips = ecs_vec_first(&skin->clips);
    const skin_node_t *nodes = ecs_vec_first(&rig->nodes);
    const skin_channel_t *channels = ecs_vec_first(&rig->channels);
    int32_t c, i, at = 0, count = ecs_vec_count(&skin->clips);
    int32_t channel_count = ecs_vec_count(&rig->channels);
    out->clips = ecs_os_calloc_n(box_skin_clip_t, count ? count : 1);
    out->clip_count = count;
    out->channels = ecs_os_calloc_n(box_skin_channel_t, channel_count ? channel_count : 1);
    for (c = 0; c < count; c ++) {
        box_skin_clip_t *clip = &out->clips[c];
        clip->first = at;
        clip->duration = box_animation_clip_duration(world, clips[c]);
        for (i = 0; i < channel_count; i ++) {
            const skin_channel_t *ch = &channels[i];
            const AnimationTrack *t = ch->clip == c
                ? ecs_get(world, ch->track, AnimationTrack) : NULL;
            if (!t || !ecs_vec_count(&t->curve.keys)) {
                continue;
            }

            box_skin_channel_t *o = &out->channels[at ++];
            o->bone = nodes[ch->node].bone;
            o->part = ch->part;
            o->axis = ch->axis;
            o->curve.kind = t->curve.kind;
            o->curve.keys = ecs_vec_copy_t(NULL, &t->curve.keys, CurveKey);
        }

        clip->count = at - clip->first;
    }

    out->channel_count = at;
}

/** Sample the pose of the bones of a bake at a time of one of its clips: the bind pose with
 * the values of the channels of the clip.
 *
 * @param bake The bake
 * @param clip Index of the clip, -1 for the bind pose
 * @param time Seconds from the start of the clip
 * @param pose Receives the position, rotation and scale of each bone
 */
static void box_skin_sample(
    const box_skin_bake_t *bake,
    int32_t clip,
    float time,
    vec3 *pose)
{
    static const box_skin_clip_t none = {0};
    const box_skin_clip_t *c = clip < 0 ? &none : &bake->clips[clip];
    int32_t i;
    for (i = 0; i < bake->bone_count; i ++) {
        ecs_os_memcpy(&pose[i * 3], bake->bones[i].pose, ECS_SIZEOF(vec3) * 3);
    }

    for (i = c->first; i < c->first + c->count; i ++) {
        const box_skin_channel_t *ch = &bake->channels[i];
        pose[ch->bone * 3 + ch->part][ch->axis] = box_curve_value(&ch->curve, time, 0.0f);
    }
}

/** Compose a pose of the bones of a bake into their transforms relative to the root.
 *
 * @param bake The bake
 * @param pose The position, rotation and scale of each bone
 * @param model Receives the transform of each bone
 */
static void box_skin_place(
    const box_skin_bake_t *bake,
    vec3 *pose,
    mat4 *model)
{
    for (int32_t i = 0; i < bake->bone_count; i ++) {
        const box_skin_bone_t *b = &bake->bones[i];
        mat4 local, rel;
        box_skin_local(&pose[i * 3], local);
        glm_mat4_mul(ECS_CONST_CAST(vec4*, b->rel), local, rel);
        if (b->parent >= 0) {
            glm_mat4_mul(model[b->parent], rel, model[i]);
        } else {
            glm_mat4_copy(rel, model[i]);
        }
    }
}

void box_skin_models(
    const box_skin_bake_t *bake,
    int32_t clip,
    float time,
    mat4 *model)
{
    vec3 *pose = ecs_os_malloc_n(vec3, bake->bone_count * 3);
    box_skin_sample(bake, clip, time, pose);
    box_skin_place(bake, pose, model);
    ecs_os_free(pose);
}

/** Compose a pose of the bones of a bake into the matrices that move a bind vertex of each
 * bone to the pose.
 *
 * @param bake The bake
 * @param pose The position, rotation and scale of each bone
 * @param model Scratch with a matrix per bone, receives the transform of each bone
 * @param out Receives BOX_SKIN_ROWS vectors per bone, the rows of each matrix
 */
static void box_skin_compose(
    const box_skin_bake_t *bake,
    vec3 *pose,
    mat4 *model,
    vec4 *out)
{
    int32_t i, r;
    box_skin_place(bake, pose, model);
    for (i = 0; i < bake->bone_count; i ++) {
        const box_skin_bone_t *b = &bake->bones[i];
        mat4 skin;
        glm_mat4_mul(model[i], ECS_CONST_CAST(vec4*, b->inverse), skin);
        for (r = 0; r < BOX_SKIN_ROWS; r ++) {
            glm_vec4_copy((vec4){ skin[0][r], skin[1][r], skin[2][r], skin[3][r] },
                out[i * BOX_SKIN_ROWS + r]);
        }
    }
}

/** Bake the clips of a Skin into the surface assets of its mesh, and grow the bounds of the
 * bake by every pose.
 *
 * The assets are a header with the clips and the bones, a record per clip with its first
 * vector, its poses and its duration, then per pose the rows of the matrix of each bone.
 *
 * @param rig The rig, the bones of the bake
 * @param skin The skin
 * @param out The bake, its bones and clips exported
 */
static void box_skin_poses(
    const skin_rig_t *rig,
    const Skin *skin,
    box_skin_bake_t *out)
{
    int32_t c, f, count = out->bone_count, stride = count * BOX_SKIN_ROWS;
    int32_t at = 1 + out->clip_count, total = at;
    float rate = skin->rate > 0.0f ? skin->rate : BOX_SKIN_RATE;
    vec3 *pose = ecs_os_malloc_n(vec3, count * 3);
    mat4 *model = ecs_os_malloc_n(mat4, count);
    for (c = 0; c < out->clip_count; c ++) {
        total += box_skin_frames(out->clips[c].duration, rate) * stride;
    }

    out->assets = ecs_os_calloc_n(vec4, total);
    out->asset_count = total;
    out->assets[0][0] = (float)out->clip_count;
    out->assets[0][1] = (float)count;
    for (c = 0; c < out->clip_count; c ++) {
        float duration = out->clips[c].duration;
        int32_t frames = box_skin_frames(duration, rate);
        out->assets[1 + c][0] = (float)at;
        out->assets[1 + c][1] = (float)frames;
        out->assets[1 + c][2] = frames > 1 ? duration : 0.0f;
        for (f = 0; f < frames; f ++, at += stride) {
            box_skin_sample(out, c,
                frames > 1 ? duration * (float)f / (float)(frames - 1) : 0.0f, pose);
            box_skin_compose(out, pose, model, &out->assets[at]);
            box_skin_grow(rig, &out->assets[at], out->min, out->max);
        }
    }

    ecs_os_free(pose);
    ecs_os_free(model);
}

void box_skin_bake_fini(
    box_skin_bake_t *bake)
{
    int32_t i;
    for (i = 0; i < BOX_LOD_LEVELS_MAX; i ++) {
        ecs_os_free(bake->levels[i].vertices);
        ecs_os_free(bake->levels[i].data);
        ecs_os_free(bake->levels[i].indices);
        bake->levels[i] = (box_skin_level_t){0};
    }

    for (i = 0; i < bake->channel_count; i ++) {
        ecs_vec_fini_t(NULL, &bake->channels[i].curve.keys, CurveKey);
    }

    for (i = 0; i < bake->bone_count; i ++) {
        ecs_os_free(bake->bones[i].path);
    }

    ecs_os_free(bake->bones);
    ecs_os_free(bake->channels);
    ecs_os_free(bake->clips);
    ecs_os_free(bake->assets);
    bake->bones = NULL;
    bake->channels = NULL;
    bake->clips = NULL;
    bake->assets = NULL;
    bake->asset_count = 0;
    bake->bone_count = 0;
    bake->channel_count = 0;
    bake->clip_count = 0;
}

/** Append the fused surface of a rig to its mesh, meshed with cells twice as large for each
 * level of detail.
 *
 * @param rig The rig
 */
static void box_skin_merge_fused(
    skin_rig_t *rig)
{
    int32_t i, first = ecs_vec_count(&rig->vertices), start = ecs_vec_count(&rig->indices);
    float cell = rig->cell * (float)(1 << rig->level);
    if (!ecs_vec_count(&rig->parts)) {
        goto done;
    }

    box_skin_fuse(ecs_vec_first(&rig->parts), ecs_vec_count(&rig->parts),
        ecs_vec_first(&rig->parents), ecs_vec_first(&rig->pivots), ecs_vec_count(&rig->parents),
        cell, &rig->vertices, &rig->data, &rig->indices);
    box_skin_reduce(&rig->vertices, &rig->data, &rig->indices, first, start,
        BOX_SKIN_REDUCE_ERROR * cell, BOX_SKIN_REDUCE_EDGE * cell);
    box_skin_seams(&rig->vertices, &rig->data, &rig->indices, start);
    rig->reduced = rig->reduced || rig->level > 0;
    for (i = first; i < ecs_vec_count(&rig->vertices); i ++) {
        const vec4 *d = ecs_vec_get_t(&rig->data, vec4, i * BOX_SKIN_DATA);
        box_skin_track(rig, ecs_vec_get_t(&rig->vertices, box_vertex_t, i)->position, d[0],
            d[1]);
    }

done:
    return;
}

/** Collect the shapes of a rig with SkinFuse into the parts of its fused surface, and the bone
 * above each bone that weighs its vertices.
 *
 * @param world The world
 * @param rig The rig, its bones made
 */
static void box_skin_parts(
    const ecs_world_t *world,
    skin_rig_t *rig)
{
    skin_node_t *nodes = ecs_vec_first(&rig->nodes);
    const skin_bone_t *bones = ecs_vec_first(&rig->bones);
    int32_t i, count = ecs_vec_count(&rig->nodes);
    for (i = 0; i < ecs_vec_count(&rig->bones); i ++) {
        *ecs_vec_append_t(NULL, &rig->parents, int32_t) = bones[i].parent;
        glm_vec3_copy(ECS_CONST_CAST(float*, bones[i].pivot),
            *ecs_vec_append_t(NULL, &rig->pivots, vec3));
    }

    for (i = 0; i < count; i ++) {
        box_skin_part_t part;
        if (!ecs_has(world, nodes[i].entity, SkinFuse) ||
            ecs_has_id(world, nodes[i].entity, EcsDisabled))
        {
            continue;
        }

        if (box_skin_part_init(world, nodes[i].entity, nodes[i].model, nodes[i].bone, &part)) {
            *ecs_vec_append_t(NULL, &rig->parts, box_skin_part_t) = part;
            nodes[i].fused = true;
        }
    }
}

/** Merge the shapes of a rig at a level of detail into the mesh of that level of a bake.
 *
 * @param world The world
 * @param rig The rig
 * @param level The level of detail
 * @param out The mesh of the level
 */
static void box_skin_merge(
    const ecs_world_t *world,
    skin_rig_t *rig,
    int32_t level,
    box_skin_level_t *out)
{
    int32_t i;
    rig->level = level;
    rig->reduced = false;
    ecs_vec_clear(&rig->vertices);
    ecs_vec_clear(&rig->data);
    ecs_vec_clear(&rig->indices);
    for (i = 0; i < ecs_vec_count(&rig->nodes); i ++) {
        box_skin_shape(world, rig, ecs_vec_get_t(&rig->nodes, skin_node_t, i));
    }

    box_skin_merge_fused(rig);
    out->same = level && !rig->reduced;
    if (!out->same && ecs_vec_count(&rig->vertices) && ecs_vec_count(&rig->indices)) {
        out->vertex_count = ecs_vec_count(&rig->vertices);
        out->index_count = ecs_vec_count(&rig->indices);
        out->vertices = ecs_os_memdup_n(ecs_vec_first(&rig->vertices), box_vertex_t,
            out->vertex_count);
        out->data = ecs_os_memdup_n(ecs_vec_first(&rig->data), vec4,
            out->vertex_count * BOX_SKIN_DATA);
        out->indices = ecs_os_memdup_n(ecs_vec_first(&rig->indices), uint32_t, out->index_count);
    }
}

void box_skin_bake(
    ecs_world_t *world,
    const Skin *skin,
    box_skin_bake_t *out)
{
    skin_rig_t rig = {
        .blend = skin->blend, .cell = skin->cell > 0.0f ? skin->cell : BOX_SKIN_CELL
    };
    ecs_entity_t root = skin->rig, instance = 0;
    int32_t i;
    box_skin_bake_fini(out);
    glm_vec3_zero(out->min);
    glm_vec3_zero(out->max);
    if (!root || !ecs_is_alive(world, root)) {
        goto done;
    }

    if (ecs_has_id(world, root, EcsPrefab)) {
        instance = ecs_new_w_pair(world, EcsIsA, root);
        root = instance;
    }

    ecs_vec_init_t(NULL, &rig.nodes, skin_node_t, 0);
    ecs_vec_init_t(NULL, &rig.bones, skin_bone_t, 0);
    ecs_vec_init_t(NULL, &rig.channels, skin_channel_t, 0);
    ecs_vec_init_t(NULL, &rig.vertices, box_vertex_t, 0);
    ecs_vec_init_t(NULL, &rig.data, vec4, 0);
    ecs_vec_init_t(NULL, &rig.indices, uint32_t, 0);
    ecs_vec_init_t(NULL, &rig.parts, box_skin_part_t, 0);
    ecs_vec_init_t(NULL, &rig.parents, int32_t, 0);
    ecs_vec_init_t(NULL, &rig.pivots, vec3, 0);
    box_skin_collect(world, &rig, root, -1);
    box_skin_bones(world, &rig, skin);
    box_skin_parts(world, &rig);
    box_skin_merge(world, &rig, 0, &out->levels[0]);
    if (out->levels[0].vertex_count) {
        const box_skin_level_t *base = &out->levels[0];
        glm_vec3_fill(out->min, FLT_MAX);
        glm_vec3_fill(out->max, -FLT_MAX);
        for (i = 0; i < base->vertex_count; i ++) {
            glm_vec3_minv(out->min, base->vertices[i].position, out->min);
            glm_vec3_maxv(out->max, base->vertices[i].position, out->max);
        }

        box_skin_export_bones(world, &rig, out);
        box_skin_export_clips(world, &rig, skin, out);
        box_skin_poses(&rig, skin, out);
        for (i = 1; i < BOX_LOD_LEVELS_MAX; i ++) {
            box_skin_merge(world, &rig, i, &out->levels[i]);
        }
    }

    ecs_vec_fini_t(NULL, &rig.nodes, skin_node_t);
    ecs_vec_fini_t(NULL, &rig.bones, skin_bone_t);
    ecs_vec_fini_t(NULL, &rig.channels, skin_channel_t);
    ecs_vec_fini_t(NULL, &rig.vertices, box_vertex_t);
    ecs_vec_fini_t(NULL, &rig.data, vec4);
    ecs_vec_fini_t(NULL, &rig.indices, uint32_t);
    for (i = 0; i < ecs_vec_count(&rig.parts); i ++) {
        box_skin_part_fini(ecs_vec_get_t(&rig.parts, box_skin_part_t, i));
    }

    ecs_vec_fini_t(NULL, &rig.parts, box_skin_part_t);
    ecs_vec_fini_t(NULL, &rig.parents, int32_t);
    ecs_vec_fini_t(NULL, &rig.pivots, vec3);
    if (instance) {
        ecs_delete(world, instance);
    }

done:
    return;
}
