/**
 * @file physics/ragdoll.c
 * @brief Switches an instance of a Skin between its clip and bodies made of its rig.
 *
 * A limp instance has an undrawn instance of its rig, placed in the pose it had. Its bodies fall,
 * and where they are is written to the SkinPose of the instance. To get up the rig is deleted and
 * the pose is blended into that of the clip.
 */

#include "physics.h"
#include "../animation/skin.h"
#include <float.h>
#include <math.h>

/** Distance below the hips within which there must be ground to get up on */
#define BOX_RAGDOLL_GROUND (1.5f)

/** Seconds it takes to get up by default */
#define BOX_RAGDOLL_RISE (0.7f)

/** Seconds it lies still after a hit by default */
#define BOX_RAGDOLL_REST (2.0f)

/** Speed of the hips below which it lies still */
#define BOX_RAGDOLL_STILL (0.5f)

/** Bones a Ragdoll has at most */
#define BOX_RAGDOLL_BONES BOX_SKIN_POSE_BONES

/** State of a Ragdoll */
typedef struct RagdollState {
    ecs_entity_t rig;       /**< Instance of the rig with its bodies, 0 while it is not limp */
    b3WorldTransform at;    /**< Pose of the rig */
    ecs_entity_t nodes[BOX_RAGDOLL_BONES]; /**< Nodes of its bones */
    b3Transform bones[BOX_RAGDOLL_BONES];  /**< Its bones relative to the instance, while it is
                             *   limp or gets up */
    b3Transform from[BOX_RAGDOLL_BONES];   /**< Bones it gets up from */
    bool carried[BOX_RAGDOLL_BONES]; /**< Bones that a body moves */
    int32_t first;          /**< Bone with the first body, the hips */
    float left;             /**< Seconds left to get up, 0 when it stands */
    bool knocked;           /**< It was hit and did not get up yet */
    float still;            /**< Seconds it lay still since it was hit */
    uint32_t serial;        /**< Serial of the bake it was made with */
    uint32_t refused;       /**< Serial of a bake it cannot be made with */
} RagdollState;

static ECS_COMPONENT_DECLARE(RagdollState);

/** What a ray to the ground passes through, and what it hit */
typedef struct box_ragdoll_ray_t {
    const ecs_world_t *world;  /**< The world */
    const RagdollState *state; /**< The ragdoll, which it passes through */
    bool hit;                  /**< Whether it hit something */
    b3Pos point;               /**< Where */
} box_ragdoll_ray_t;

/** Construct ragdolls with the default time to get up.
 *
 * @param ptr The ragdolls
 * @param count Number of ragdolls
 * @param ti The type info
 */
static void box_ragdoll_ctor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    (void)ti;
    Ragdoll *ragdolls = ptr;
    for (int32_t i = 0; i < count; i ++) {
        ragdolls[i] = (Ragdoll){ .rise = BOX_RAGDOLL_RISE, .rest = BOX_RAGDOLL_REST };
    }
}

/** Convert a matrix without scale.
 *
 * @param m The matrix
 * @return The transform
 */
static b3Transform box_ragdoll_transform(
    const mat4 m)
{
    versor q;
    glm_mat4_quat(ECS_CONST_CAST(vec4*, m), q);
    glm_quat_normalize(q);

    return (b3Transform){ { m[3][0], m[3][1], m[3][2] }, { { q[0], q[1], q[2] }, q[3] } };
}

/** Get where a bone is relative to the bone above it.
 *
 * @param bones Where the bones are
 * @param bake The bake
 * @param i The bone
 * @return The transform
 */
static b3Transform box_ragdoll_local(
    const b3Transform *bones,
    const box_skin_bake_t *bake,
    int32_t i)
{
    int32_t parent = bake->bones[i].parent;

    return parent < 0 ? bones[i] : b3InvMulTransforms(bones[parent], bones[i]);
}

/** Get the bones of an instance in the pose of its Animator, or its bind pose.
 *
 * shortcut: a fade between two clips is taken as over, blend them here when a character that goes
 * limp in a fade jumps.
 *
 * @param world The world
 * @param e The instance
 * @param bake The bake of its Skin
 * @param out Receives the bones relative to the instance
 */
static void box_ragdoll_clip(
    const ecs_world_t *world,
    ecs_entity_t e,
    const box_skin_bake_t *bake,
    b3Transform *out)
{
    const Animator *animator = ecs_get(world, e, Animator);
    const Skin *skin = ecs_get(world, e, Skin);
    const ecs_entity_t *clips = ecs_vec_first(&skin->clips);
    int32_t clip = -1;
    mat4 models[BOX_RAGDOLL_BONES];
    for (int32_t i = 0; animator && animator->clip && i < bake->clip_count; i ++) {
        clip = clips[i] == animator->clip ? i : clip;
    }

    box_skin_models(bake, clip, animator ? animator->time : 0, models);
    for (int32_t i = 0; i < bake->bone_count; i ++) {
        out[i] = box_ragdoll_transform(models[i]);
    }
}

/** Get the bounds of the bones of an instance.
 *
 * @param bake The bake of its Skin
 * @param bones Its bones relative to it
 * @param min Receives the minimum
 * @param max Receives the maximum
 */
static void box_ragdoll_bounds(
    const box_skin_bake_t *bake,
    const b3Transform *bones,
    vec3 min,
    vec3 max)
{
    glm_vec3_fill(min, FLT_MAX);
    glm_vec3_fill(max, -FLT_MAX);
    for (int32_t i = 0; i < bake->bone_count; i ++) {
        const box_skin_bone_t *b = &bake->bones[i];
        b3Transform m = b3MulTransforms(bones[i], box_ragdoll_transform(b->inverse));
        for (int32_t k = 0; b->min[0] <= b->max[0] && k < 8; k ++) {
            b3Vec3 corner = b3TransformPoint(m, (b3Vec3){ (k & 1 ? b->max : b->min)[0],
                (k & 2 ? b->max : b->min)[1], (k & 4 ? b->max : b->min)[2] });
            glm_vec3_minv(min, &corner.x, min);
            glm_vec3_maxv(max, &corner.x, max);
        }
    }
}

/** Write the SkinPose of an instance from its bones.
 *
 * @param world The world
 * @param e The instance
 * @param bake The bake of its Skin
 * @param bones Its bones relative to it
 */
static void box_ragdoll_show(
    ecs_world_t *world,
    ecs_entity_t e,
    const box_skin_bake_t *bake,
    const b3Transform *bones)
{
    SkinPose pose = {0};
    box_ragdoll_bounds(bake, bones, pose.min, pose.max);
    for (int32_t i = 0; i < bake->bone_count; i ++) {
        b3Transform m = b3MulTransforms(bones[i], box_ragdoll_transform(bake->bones[i].inverse));
        const float turn[4] = { m.q.v.x, m.q.v.y, m.q.v.z, m.q.s };
        box_skin_pose_pack(turn, &m.p.x, pose.bones[i]);
    }

    ecs_set_ptr(world, e, SkinPose, &pose);
}

/** Move an instance.
 *
 * @param world The world
 * @param e The instance
 * @param pose Its pose in the world
 */
static void box_ragdoll_move(
    ecs_world_t *world,
    ecs_entity_t e,
    const b3WorldTransform *pose)
{
    Position p;
    Rotation r;
    if (box_physics_local(world, e, pose, &p, &r)) {
        ecs_add(world, e, DynamicTransform);
        ecs_set_ptr(world, e, Position, &p);
        ecs_set_ptr(world, e, Rotation, &r);
    }
}

/** Keep an entity and its descendants from being drawn.
 *
 * @param world The world
 * @param e The entity
 */
static void box_ragdoll_hide(
    ecs_world_t *world,
    ecs_entity_t e)
{
    ecs_vec_t children;
    ecs_vec_init_t(NULL, &children, ecs_entity_t, 0);
    ecs_add_id(world, e, NoDraw);
    ecs_iter_t it = ecs_children(world, e);
    while (ecs_children_next(&it)) {
        for (int32_t i = 0; i < it.count; i ++) {
            ecs_vec_append_t(NULL, &children, ecs_entity_t)[0] = it.entities[i];
        }
    }

    for (int32_t i = 0; i < ecs_vec_count(&children); i ++) {
        box_ragdoll_hide(world, ecs_vec_get_t(&children, ecs_entity_t, i)[0]);
    }

    ecs_vec_fini_t(NULL, &children, ecs_entity_t);
}

/** Make an instance of the rig of an instance and find the nodes of its bones.
 *
 * @param world The world
 * @param e The instance
 * @param bake The bake of its Skin
 * @param state Its state, whose rig stays 0 when a node has no name or none has a RigidBody
 */
static void box_ragdoll_make(
    ecs_world_t *world,
    ecs_entity_t e,
    const box_skin_bake_t *bake,
    RagdollState *state)
{
    bool found = true;
    state->first = 0;
    state->serial = bake->serial;
    state->rig = ecs_new_w_pair(world, EcsIsA, ecs_get(world, e, Skin)->rig);
    state->nodes[0] = state->rig;
    for (int32_t i = 1; found && i < bake->bone_count; i ++) {
        const box_skin_bone_t *b = &bake->bones[i];
        ecs_entity_t node = b->path ? box_animation_lookup(world, state->rig, b->path) : 0;
        bool body = node && ecs_has(world, node, RigidBody);
        found = node != 0;
        state->nodes[i] = node;
        state->carried[i] = body || state->carried[b->parent];
        state->first = body && !state->first ? i : state->first;
    }

    if (!found || !state->first) {
        ecs_err("Ragdoll: the rig of '%s' %s", ecs_get_name(world, e), found ?
            "has no node with a RigidBody" : "has a bone without a name");
        ecs_delete(world, state->rig);
        state->rig = 0;
        state->refused = bake->serial;
    } else {
        box_ragdoll_hide(world, state->rig);
    }
}

/** Put an entity at a transform relative to its parent.
 *
 * @param world The world
 * @param e The entity
 * @param pose The transform
 */
static void box_ragdoll_put(
    ecs_world_t *world,
    ecs_entity_t e,
    const b3WorldTransform *pose)
{
    mat3 basis;
    Rotation r;
    glm_quat_mat3((versor){ pose->q.v.x, pose->q.v.y, pose->q.v.z, pose->q.s }, basis);
    box_transform_rotation(basis, &r);
    ecs_set(world, e, Position, { pose->p.x, pose->p.y, pose->p.z });
    ecs_set_ptr(world, e, Rotation, &r);
}

/** Let an instance fall in the pose it has and with its Velocity.
 *
 * @param world The world
 * @param e The instance
 * @param bake The bake of its Skin
 * @param state Its state, written
 */
static void box_ragdoll_fall(
    ecs_world_t *world,
    ecs_entity_t e,
    const box_skin_bake_t *bake,
    RagdollState *state)
{
    const Velocity *moving = ecs_get(world, e, Velocity);
    Velocity velocity = moving ? *moving : (Velocity){0};
    if (!ecs_has(world, e, SkinPose)) {
        box_ragdoll_clip(world, e, bake, state->bones);
    }

    if (box_physics_pose(world, e, &state->at)) {
        box_ragdoll_make(world, e, bake, state);
    }

    if (state->rig) {
        box_ragdoll_put(world, state->rig, &state->at);
    }

    for (int32_t i = 1; state->rig && i < bake->bone_count; i ++) {
        b3Transform local = b3InvMulTransforms(box_ragdoll_transform(bake->bones[i].rel),
            box_ragdoll_local(state->bones, bake, i));
        box_ragdoll_put(world, state->nodes[i], &(b3WorldTransform){
            { local.p.x, local.p.y, local.p.z }, local.q
        });

        RigidBody *body = ecs_get_mut(world, state->nodes[i], RigidBody);
        if (body) {
            glm_vec3_copy((vec3){ velocity.x, velocity.y, velocity.z }, body->velocity);
            ecs_modified(world, state->nodes[i], RigidBody);
        }
    }
}

/** Read the bones of a limp instance from its bodies. The instance is at the first of them.
 *
 * Bones above the first body keep their bind pose relative to the instance.
 *
 * @param world The world
 * @param bake The bake of its Skin
 * @param state The state, whose bones are written
 * @param out Receives the pose of the instance
 */
static void box_ragdoll_read(
    const ecs_world_t *world,
    const box_skin_bake_t *bake,
    RagdollState *state,
    b3WorldTransform *out)
{
    state->bones[0] = b3Transform_identity;
    for (int32_t i = 1; i < bake->bone_count; i ++) {
        const box_skin_bone_t *b = &bake->bones[i];
        WorldTransform t;
        mat4 m;
        box_transform_local(ecs_get(world, state->nodes[i], Position),
            ecs_get(world, state->nodes[i], Rotation), NULL, &t);
        glm_mat4_identity(m);
        glm_mat4_ins3(t.basis, m);
        glm_vec3_copy((vec3){ (float)t.position[0], (float)t.position[1],
            (float)t.position[2] }, m[3]);
        state->bones[i] = b3MulTransforms(state->bones[b->parent],
            b3MulTransforms(box_ragdoll_transform(b->rel), box_ragdoll_transform(m)));
    }

    b3Vec3 origin = state->bones[state->first].p;
    for (int32_t i = 0; i < bake->bone_count; i ++) {
        if (state->carried[i]) {
            state->bones[i].p = b3Sub(state->bones[i].p, origin);
        } else {
            mat4 bind;
            glm_mat4_inv(ECS_CONST_CAST(vec4*, bake->bones[i].inverse), bind);
            state->bones[i] = box_ragdoll_transform(bind);
        }
    }

    *out = (b3WorldTransform){
        b3OffsetPos(state->at.p, b3RotateVector(state->at.q, origin)), state->at.q
    };
}

/** Take the nearest hit of a ray that is not a body of the ragdoll.
 *
 * @param shape The shape it hits
 * @param point Where
 * @param normal The normal there
 * @param fraction Share of the ray before it
 * @param material Material of the shape
 * @param triangle Triangle of the shape
 * @param child Child of the shape
 * @param context box_ragdoll_ray_t
 * @return Share of the ray to go on with, -1 to pass through
 */
static float box_ragdoll_hit(
    b3ShapeId shape,
    b3Pos point,
    b3Vec3 normal,
    float fraction,
    uint64_t material,
    int triangle,
    int child,
    void *context)
{
    (void)normal; (void)material; (void)triangle; (void)child;
    box_ragdoll_ray_t *ray = context;
    b3BodyId hit = b3Shape_GetBody(shape);
    bool own = false;
    for (int32_t i = 0; i < BOX_RAGDOLL_BONES && !own; i ++) {
        ecs_entity_t node = ray->state->nodes[i];
        const PhysicsBody *body = node ? ecs_get(ray->world, node, PhysicsBody) : NULL;
        own = body && B3_ID_EQUALS(body->id, hit);
    }

    if (!own) {
        ray->hit = true;
        ray->point = point;
    }

    return own ? -1 : fraction;
}

/** Begin to get up on the ground below, facing where the hips face once they are upright.
 *
 * @param world The world
 * @param e The instance, limp
 * @param bake The bake of its Skin
 * @param state Its state, written
 * @param pose Its pose
 */
static void box_ragdoll_rise(
    ecs_world_t *world,
    ecs_entity_t e,
    const box_skin_bake_t *bake,
    RagdollState *state,
    const b3WorldTransform *pose)
{
    box_ragdoll_ray_t ray = { .world = world, .state = state };
    b3World_CastRay(ecs_singleton_get(world, PhysicsState)->world, pose->p,
        (b3Vec3){ 0, -BOX_RAGDOLL_GROUND, 0 }, b3DefaultQueryFilter(), box_ragdoll_hit, &ray);
    if (ray.hit) {
        b3Quat turn = b3MulQuat(state->bones[state->first].q,
            box_ragdoll_transform(bake->bones[state->first].inverse).q);
        b3Quat facing = b3MulQuat(pose->q, turn);
        b3Vec3 up = b3RotateVector(facing, b3Vec3_axisY);
        facing = b3MulQuat(b3ComputeQuatBetweenUnitVectors(up, b3Vec3_axisY), facing);
        b3WorldTransform target = { ray.point, b3NormalizeQuat(facing) };
        b3Transform back = b3InvMulWorldTransforms(target, *pose);
        for (int32_t i = 0; i < bake->bone_count; i ++) {
            state->from[i] = state->carried[i] ? b3MulTransforms(back, state->bones[i]) :
                state->bones[i];
        }

        ecs_delete(world, state->rig);
        state->rig = 0;
        state->left = fmaxf(ecs_get(world, e, Ragdoll)->rise, 0);
        box_ragdoll_move(world, e, &target);
    }
}

/** Blend the bones of an instance that gets up into those of its clip, and keep the lowest of them
 * on the ground.
 *
 * @param world The world
 * @param e The instance
 * @param bake The bake of its Skin
 * @param state Its state, whose bones are written
 */
static void box_ragdoll_blend(
    const ecs_world_t *world,
    ecs_entity_t e,
    const box_skin_bake_t *bake,
    RagdollState *state)
{
    b3Transform clip[BOX_RAGDOLL_BONES];
    float rise = ecs_get(world, e, Ragdoll)->rise;
    float share = glm_smoothstep(0, 1, 1 - state->left / fmaxf(rise, state->left));
    box_ragdoll_clip(world, e, bake, clip);
    for (int32_t i = 0; i < bake->bone_count; i ++) {
        int32_t parent = bake->bones[i].parent;
        b3Transform a = box_ragdoll_local(state->from, bake, i);
        b3Transform b = box_ragdoll_local(clip, bake, i);
        versor q, qa = { a.q.v.x, a.q.v.y, a.q.v.z, a.q.s };
        glm_quat_slerp(qa, (versor){ b.q.v.x, b.q.v.y, b.q.v.z, b.q.s }, share, q);
        b3Transform mixed = {
            b3Add(a.p, b3MulSV(share, b3Sub(b.p, a.p))), { { q[0], q[1], q[2] }, q[3] }
        };
        state->bones[i] = parent < 0 ? mixed : b3MulTransforms(state->bones[parent], mixed);
    }

    vec3 from, to, now, max;
    box_ragdoll_bounds(bake, state->from, from, max);
    box_ragdoll_bounds(bake, clip, to, max);
    box_ragdoll_bounds(bake, state->bones, now, max);
    for (int32_t i = 0; i < bake->bone_count; i ++) {
        state->bones[i].p.y += glm_lerp(from[1], to[1], share) - now[1];
    }
}

/** Get whether an animated instance is about to be hit by a body.
 *
 * @param world The world
 * @param e The instance
 * @param bake The bake of its Skin
 * @param state Its state
 * @param dt Seconds since the last frame
 * @return Whether it is
 */
static bool box_ragdoll_struck(
    const ecs_world_t *world,
    ecs_entity_t e,
    const box_skin_bake_t *bake,
    const RagdollState *state,
    float dt)
{
    const PhysicsState *physics = ecs_singleton_get(world, PhysicsState);
    float speed = ecs_get(world, e, Ragdoll)->hit;
    b3Transform clip[BOX_RAGDOLL_BONES];
    const b3Transform *bones = clip;
    b3Vec3 corners[BOX_RAGDOLL_BONES * 8];
    b3WorldTransform pose;
    int32_t count = 0;
    bool result = speed > 0 && dt > 0 && physics && b3World_IsValid(physics->world) &&
        box_physics_pose(world, e, &pose);
    if (result && ecs_has(world, e, SkinPose)) {
        bones = state->bones;
    } else if (result) {
        box_ragdoll_clip(world, e, bake, clip);
    }

    for (int32_t i = 0; result && i < bake->bone_count; i ++) {
        const box_skin_bone_t *b = &bake->bones[i];
        b3Transform m = b3MulTransforms(bones[i], box_ragdoll_transform(b->inverse));
        for (int32_t k = 0; b->min[0] <= b->max[0] && k < 8; k ++) {
            corners[count ++] = b3RotateVector(pose.q, b3TransformPoint(m, (b3Vec3){
                (k & 1 ? b->max : b->min)[0], (k & 2 ? b->max : b->min)[1],
                (k & 4 ? b->max : b->min)[2]
            }));
        }
    }

    return result && count > 0 &&
        box_physics_hit(physics->world, pose.p, corners, count / 8, speed, dt);
}

/** Get whether a limp instance that was hit stays down, until it lay still for its rest.
 *
 * @param world The world
 * @param e The instance
 * @param state Its state, written
 * @param dt Seconds since the last frame
 * @return Whether it does
 */
static bool box_ragdoll_stays(
    const ecs_world_t *world,
    ecs_entity_t e,
    RagdollState *state,
    float dt)
{
    const RigidBody *hips = ecs_get(world, state->nodes[state->first], RigidBody);
    bool still = glm_vec3_norm(ECS_CONST_CAST(float*, hips->velocity)) < BOX_RAGDOLL_STILL;
    state->still = still ? state->still + dt : 0;

    return state->still < ecs_get(world, e, Ragdoll)->rest;
}

/** Update one ragdoll.
 *
 * @param world The world
 * @param e The instance
 * @param dt Seconds since the last frame
 */
static void box_ragdoll_update(
    ecs_world_t *world,
    ecs_entity_t e,
    float dt)
{
    bool limp = ecs_get(world, e, Ragdoll)->limp;
    RagdollState state = *ecs_get(world, e, RagdollState);
    const box_skin_bake_t *bake = box_skin_bake_of(world, ecs_get(world, e, Skin));
    bool active = state.rig || ecs_has(world, e, SkinPose);
    b3WorldTransform pose;
    if (active && (!bake || bake->serial != state.serial || (state.rig &&
        !ecs_is_alive(world, state.rig))))
    {
        ecs_delete(world, state.rig);
        ecs_remove(world, e, SkinPose);
        state.rig = 0;
    }

    if (bake && bake->bone_count > BOX_RAGDOLL_BONES && state.refused != bake->serial) {
        ecs_err("Ragdoll: the Skin of '%s' has %d bones, more than %d", ecs_get_name(world, e),
            bake->bone_count, BOX_RAGDOLL_BONES);
        state.refused = bake->serial;
    }

    if (limp) {
        state.knocked = false;
    } else if (bake && !state.rig && state.refused != bake->serial) {
        state.knocked = box_ragdoll_struck(world, e, bake, &state, dt);
        state.still = 0;
    }

    if ((limp || state.knocked) && bake && !state.rig && state.refused != bake->serial) {
        box_ragdoll_fall(world, e, bake, &state);
    }

    if (state.rig) {
        box_ragdoll_read(world, bake, &state, &pose);
        state.knocked = state.knocked && box_ragdoll_stays(world, e, &state, dt);
        if (!limp && !state.knocked) {
            box_ragdoll_rise(world, e, bake, &state, &pose);
        }
    }

    if (state.rig) {
        box_ragdoll_move(world, e, &pose);
        box_ragdoll_show(world, e, bake, state.bones);
    } else if (ecs_has(world, e, SkinPose)) {
        state.left -= dt;
        if (state.left > 0) {
            box_ragdoll_blend(world, e, bake, &state);
            box_ragdoll_show(world, e, bake, state.bones);
        } else {
            ecs_remove(world, e, SkinPose);
        }
    }

    ecs_set_ptr(world, e, RagdollState, &state);
}

/** Update the ragdolls, after the animators and before the transforms of the frame, and clean up
 * after those that are none any more.
 *
 * @param it The iterator
 */
static void BoxRagdollUpdate(
    ecs_iter_t *it)
{
    ecs_world_t *world = it->world;
    float dt = box_game_delta(world);
    ecs_vec_t found;
    ecs_vec_init_t(NULL, &found, ecs_entity_t, 0);
    while (ecs_query_next(it)) {
        for (int32_t i = 0; i < it->count; i ++) {
            ecs_vec_append_t(NULL, &found, ecs_entity_t)[0] = it->entities[i];
        }
    }

    for (int32_t i = 0; i < ecs_vec_count(&found); i ++) {
        ecs_entity_t e = ecs_vec_get_t(&found, ecs_entity_t, i)[0];
        if (ecs_has(world, e, Ragdoll) && ecs_has(world, e, Skin)) {
            box_ragdoll_update(world, e, dt);
        } else {
            ecs_remove(world, e, SkinPose);
            ecs_remove(world, e, RagdollState);
        }
    }

    ecs_vec_fini_t(NULL, &found, ecs_entity_t);
}

/** Delete the bodies of an instance with its state.
 *
 * @param it The iterator
 */
static void box_ragdoll_on_remove(
    ecs_iter_t *it)
{
    const RagdollState *state = ecs_field(it, RagdollState, 0);
    for (int32_t i = 0; i < it->count; i ++) {
        if (state[i].rig && ecs_is_alive(it->world, state[i].rig)) {
            ecs_delete(it->world, state[i].rig);
        }
    }
}

void box_ragdoll_import(
    ecs_world_t *world)
{
    ecs_set_hooks(world, Ragdoll, { .ctor = box_ragdoll_ctor });
    ECS_COMPONENT_DEFINE(world, RagdollState);
    ecs_set_hooks(world, RagdollState, {
        .ctor = flecs_default_ctor, .on_remove = box_ragdoll_on_remove
    });
    ecs_add_pair(world, ecs_id(Ragdoll), EcsWith, ecs_id(RagdollState));

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "PhysicsRagdoll" }),
        .phase = EcsPostUpdate,
        .query.terms = {
            { .id = ecs_id(RagdollState), .inout = EcsIn }
        },
        .run = BoxRagdollUpdate,
        .immediate = true
    });
}
