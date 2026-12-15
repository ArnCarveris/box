/**
 * @file animation/skin_pose.c
 * @brief Poses of the instances of a Skin: the clip of the Animator of each instance sampled on
 * the CPU every frame, faded from the clip before, and composed into a bone palette per instance
 * that the vertex stages move its vertices by.
 */

#include "skin.h"
#include <math.h>

ECS_COMPONENT_DECLARE(SkinPose);

/** A free palette of the palettes of a world */
typedef struct skin_free_t {
    int32_t offset;         /**< Its first vector */
    int32_t size;           /**< Its vectors */
} skin_free_t;

/** The bone palettes of the Skin instances of a world and the scratch of the system */
typedef struct box_skin_poses_t {
    ecs_vec_t palettes;     /**< vec4, BOX_SKIN_ROWS per bone of each instance */
    ecs_vec_t free;         /**< skin_free_t, palettes of instances that are gone */
    bool changed;           /**< A palette was written since box_skin_palettes reported it */
    ecs_vec_t pose;         /**< vec3, scratch: position, rotation and scale per bone */
    ecs_vec_t keyed;        /**< bool, scratch: per bone whether it differs from the bind pose */
    ecs_vec_t model;        /**< mat4, scratch: the transform of each bone */
} box_skin_poses_t;

/** Singleton that holds the palettes of the world */
typedef struct SkinPoses {
    box_skin_poses_t *state; /**< The palettes, owned */
} SkinPoses;

static ECS_COMPONENT_DECLARE(SkinPoses);

/** Free the palettes of a world.
 *
 * @param ptr The palettes
 */
static void box_skin_poses_free(
    void *ptr)
{
    box_skin_poses_t *s = ptr;
    ecs_vec_fini_t(NULL, &s->palettes, vec4);
    ecs_vec_fini_t(NULL, &s->free, skin_free_t);
    ecs_vec_fini_t(NULL, &s->pose, vec3);
    ecs_vec_fini_t(NULL, &s->keyed, bool);
    ecs_vec_fini_t(NULL, &s->model, mat4);
    ecs_os_free(s);
}

/** Get the palettes of a world.
 *
 * @param world The world
 * @return The palettes, NULL before the module is imported
 */
static box_skin_poses_t* box_skin_poses(
    const ecs_world_t *world)
{
    const SkinPoses *p = ecs_singleton_get(world, SkinPoses);

    return p ? p->state : NULL;
}

/** Construct poses without a palette.
 *
 * @param ptr The poses
 * @param count Number of poses
 * @param ti The type info
 */
static void box_skin_pose_ctor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    SkinPose *p = ptr;
    int32_t i;
    (void)ti;
    for (i = 0; i < count; i ++) {
        p[i] = (SkinPose){ .offset = -1, .clip = -1 };
    }
}

/** Free the fade pose of poses.
 *
 * @param ptr The poses
 * @param count Number of poses
 * @param ti The type info
 */
static void box_skin_pose_dtor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    SkinPose *p = ptr;
    int32_t i;
    (void)ti;
    for (i = 0; i < count; i ++) {
        ecs_os_free(p[i].from);
        p[i].from = NULL;
    }
}

/** Move poses, with their palettes and fade poses.
 *
 * @param dst The destination, constructed
 * @param src The source, left without a palette or a fade pose
 * @param count Number of poses
 * @param ti The type info
 */
static void box_skin_pose_move(
    void *dst,
    void *src,
    int32_t count,
    const ecs_type_info_t *ti)
{
    SkinPose *d = dst, *s = src;
    int32_t i;
    (void)ti;
    for (i = 0; i < count; i ++) {
        ecs_os_free(d[i].from);
        d[i] = s[i];
        s[i] = (SkinPose){ .offset = -1, .clip = -1 };
    }
}

/** Copy poses without their palettes, which belong to the source: a copy gets its own.
 *
 * @param dst The destination, constructed
 * @param src The source
 * @param count Number of poses
 * @param ti The type info
 */
static void box_skin_pose_copy(
    void *dst,
    const void *src,
    int32_t count,
    const ecs_type_info_t *ti)
{
    SkinPose *d = dst;
    const SkinPose *s = src;
    int32_t i;
    (void)ti;
    for (i = 0; i < count; i ++) {
        ecs_os_free(d[i].from);
        d[i] = (SkinPose){ .offset = -1, .clip = -1 };
    }
}

/** Compose the transform of a pose of a bone: its rotation in the order of the transform
 * systems, scaled, then moved to its position.
 *
 * @param pose The position, rotation and scale
 * @param out Receives the transform
 */
static void box_skin_local(
    const vec3 *pose,
    mat4 out)
{
    glm_euler_yxz(ECS_CONST_CAST(float*, pose[1]), out);
    glm_vec4_scale(out[0], pose[2][0], out[0]);
    glm_vec4_scale(out[1], pose[2][1], out[1]);
    glm_vec4_scale(out[2], pose[2][2], out[2]);
    glm_vec4_copy((vec4){ pose[0][0], pose[0][1], pose[0][2], 1.0f }, out[3]);
}

void box_skin_sample(
    const box_skin_bake_t *bake,
    int32_t clip,
    float time,
    vec3 *pose,
    bool *keyed)
{
    int32_t i, count = bake->bone_count;
    for (i = 0; i < count; i ++) {
        ecs_os_memcpy(&pose[i * 3], bake->bones[i].pose, ECS_SIZEOF(vec3) * 3);
    }

    if (keyed) {
        ecs_os_memset_n(keyed, 0, bool, count);
    }

    if (clip >= 0 && clip < bake->clip_count) {
        const box_skin_clip_t *c = &bake->clips[clip];
        for (i = c->first; i < c->first + c->count; i ++) {
            const box_skin_channel_t *ch = &bake->channels[i];
            pose[ch->bone * 3 + ch->part][ch->axis] = box_curve_value(&ch->curve, time, 0.0f);
            if (keyed) {
                keyed[ch->bone] = true;
            }
        }
    }
}

void box_skin_compose(
    const box_skin_bake_t *bake,
    const vec3 *pose,
    const bool *keyed,
    mat4 *model,
    vec4 *out)
{
    int32_t i, r, count = bake->bone_count;
    for (i = 0; i < count; i ++) {
        const box_skin_bone_t *b = &bake->bones[i];
        mat4 local, rel, skin;
        if (keyed && !keyed[i]) {
            glm_mat4_copy(ECS_CONST_CAST(vec4*, b->rest), rel);
        } else {
            box_skin_local(&pose[i * 3], local);
            glm_mat4_mul(ECS_CONST_CAST(vec4*, b->rel), local, rel);
        }

        if (b->parent >= 0) {
            glm_mat4_mul(model[b->parent], rel, model[i]);
        } else {
            glm_mat4_copy(rel, model[i]);
        }

        glm_mat4_mul(model[i], ECS_CONST_CAST(vec4*, b->inverse), skin);
        for (r = 0; r < BOX_SKIN_ROWS; r ++) {
            glm_vec4_copy((vec4){ skin[0][r], skin[1][r], skin[2][r], skin[3][r] },
                out[i * BOX_SKIN_ROWS + r]);
        }
    }
}

/** Allocate a palette, reusing a free one of the same size.
 *
 * @param s The palettes
 * @param size Vectors of the palette
 * @return Its first vector
 */
static int32_t box_skin_palette_alloc(
    box_skin_poses_t *s,
    int32_t size)
{
    skin_free_t *free = ecs_vec_first(&s->free);
    int32_t i, count = ecs_vec_count(&s->free), result = -1;
    for (i = count - 1; i >= 0 && result < 0; i --) {
        if (free[i].size == size) {
            result = free[i].offset;
            free[i] = free[count - 1];
            ecs_vec_remove_last(&s->free);
        }
    }

    if (result < 0) {
        result = ecs_vec_count(&s->palettes);
        ecs_vec_grow_t(NULL, &s->palettes, vec4, size);
    }

    return result;
}

/** Return the palette of a pose to the free palettes.
 *
 * @param s The palettes
 * @param p The pose, left without a palette
 */
static void box_skin_palette_release(
    box_skin_poses_t *s,
    SkinPose *p)
{
    if (p->offset >= 0 && p->bones > 0) {
        *ecs_vec_append_t(NULL, &s->free, skin_free_t) = (skin_free_t){
            .offset = p->offset, .size = p->bones * BOX_SKIN_ROWS
        };
    }

    p->offset = -1;
}

/** Make the scratch of the system hold the bones of a bake.
 *
 * @param s The palettes
 * @param bones The bones
 */
static void box_skin_scratch(
    box_skin_poses_t *s,
    int32_t bones)
{
    ecs_vec_set_min_count_t(NULL, &s->pose, vec3, bones * 3);
    ecs_vec_set_min_count_t(NULL, &s->keyed, bool, bones);
    ecs_vec_set_min_count_t(NULL, &s->model, mat4, bones);
}

/** Sample the pose an instance shows: its clip at its time, faded from the pose it started a
 * fade from.
 *
 * @param bake The bake of its Skin
 * @param p Its pose
 * @param clip Index of its clip, -1 for none
 * @param time The time of its clip
 * @param pose Receives the pose of each bone
 * @param keyed Receives per bone whether it differs from the bind pose
 */
static void box_skin_shown(
    const box_skin_bake_t *bake,
    const SkinPose *p,
    int32_t clip,
    float time,
    vec3 *pose,
    bool *keyed)
{
    int32_t i, count = bake->bone_count * 3;
    box_skin_sample(bake, clip, time, pose, keyed);
    if (p->from && p->fade_total > 0.0f) {
        float w = glm_smoothstep(0.0f, 1.0f, glm_clamp(p->fade / p->fade_total, 0.0f, 1.0f));
        for (i = 0; i < count; i ++) {
            glm_vec3_lerp(pose[i], p->from[i], w, pose[i]);
        }

        ecs_os_memset_n(keyed, 1, bool, bake->bone_count);
    }
}

/** Start a fade of an instance from the pose it shows to a new clip.
 *
 * @param s The palettes, their scratch holding the bones of the bake
 * @param bake The bake of its Skin
 * @param p Its pose, with the clip and time it showed last
 * @param fade Seconds of the fade
 */
static void box_skin_fade(
    box_skin_poses_t *s,
    const box_skin_bake_t *bake,
    SkinPose *p,
    float fade)
{
    vec3 *from = ecs_os_malloc_n(vec3, bake->bone_count * 3);
    box_skin_shown(bake, p, p->clip, p->time, from, ecs_vec_first(&s->keyed));
    ecs_os_free(p->from);
    p->from = from;
    p->fade = p->fade_total = fade;
}

/** Play one frame of the pose of an instance and write its palette when it changed.
 *
 * @param s The palettes
 * @param stage The stage, to signal a new palette through
 * @param e The instance
 * @param skin Its Skin
 * @param bake The bake of its Skin
 * @param a Its Animator
 * @param p Its pose
 * @param dt Seconds since the last frame on its clock
 */
static void box_skin_animate(
    box_skin_poses_t *s,
    ecs_world_t *stage,
    ecs_entity_t e,
    const Skin *skin,
    const box_skin_bake_t *bake,
    const Animator *a,
    SkinPose *p,
    float dt)
{
    int32_t size = bake->bone_count * BOX_SKIN_ROWS;
    int32_t clip = box_skin_clip(skin, a->clip);
    bool fresh = p->offset < 0 || p->bones != bake->bone_count;
    if (fresh) {
        box_skin_palette_release(s, p);
        p->bones = bake->bone_count;
        p->offset = box_skin_palette_alloc(s, size);
        ecs_os_free(p->from);
        p->from = NULL;
        ecs_modified(stage, e, SkinPose);
    } else if (clip != p->clip && skin->fade > 0.0f) {
        box_skin_fade(s, bake, p, skin->fade);
    }

    if (fresh || p->from || clip != p->clip || a->time != p->time) {
        vec3 *pose = ecs_vec_first(&s->pose);
        bool *keyed = ecs_vec_first(&s->keyed);
        box_skin_shown(bake, p, clip, a->time, pose, keyed);
        box_skin_compose(bake, pose, keyed, ecs_vec_first(&s->model),
            ecs_vec_get_t(&s->palettes, vec4, p->offset));
        s->changed = true;
    }

    p->clip = clip;
    p->time = a->time;
    if (p->from) {
        p->fade -= dt;
        if (p->fade <= 0.0f) {
            ecs_os_free(p->from);
            p->from = NULL;
        }
    }
}

/** Sample the pose of every instance of a Skin with an Animator, and give the instances that
 * have no pose yet one.
 *
 * @param it The iterator
 */
static void BoxSkinAnimate(
    ecs_iter_t *it)
{
    box_skin_poses_t *s = box_skin_poses(it->world);
    const Skin *skins = ecs_field(it, Skin, 0);
    const Animator *a = ecs_field(it, Animator, 1);
    SkinPose *p = ecs_field(it, SkinPose, 2);
    bool unscaled = ecs_field_is_set(it, 3);
    bool shared = !ecs_field_is_self(it, 0);
    float dt = unscaled ? it->delta_time : box_game_delta(it->world);
    int32_t i;
    for (i = 0; i < it->count && !p; i ++) {
        ecs_add(it->stage, it->entities[i], SkinPose);
    }

    for (i = 0; i < it->count && p && s; i ++) {
        const Skin *skin = shared ? skins : &skins[i];
        const box_skin_bake_t *bake = box_skin_bake_of(it->world, skin);
        if (bake && bake->bone_count) {
            box_skin_scratch(s, bake->bone_count);
            box_skin_animate(s, it->stage, it->entities[i], skin, bake, &a[i], &p[i], dt);
        }
    }
}

/** Give the instances of a Skin with an Animator and no pose their pose before the frame
 * updates, so SkinAnimate samples them in the frame they get their Animator.
 *
 * @param it The iterator
 */
static void BoxSkinPoseAdd(
    ecs_iter_t *it)
{
    int32_t i;
    for (i = 0; i < it->count; i ++) {
        ecs_add(it->stage, it->entities[i], SkinPose);
    }
}

/** Free the palettes of instances that lose their pose, and remove the pose of an instance that
 * loses its Animator.
 *
 * @param it The iterator
 */
static void BoxSkinPoseRemove(
    ecs_iter_t *it)
{
    box_skin_poses_t *s = box_skin_poses(it->world);
    bool deleted = !it->other_table || !ecs_table_get_type(it->other_table)->count;
    int32_t i;
    for (i = 0; i < it->count; i ++) {
        if (it->event_id == ecs_id(Animator)) {
            if (!deleted) {
                ecs_remove(it->stage, it->entities[i], SkinPose);
            }
        } else if (s) {
            SkinPose *p = ecs_field(it, SkinPose, 0);
            box_skin_palette_release(s, &p[i]);
        }
    }
}

const vec4* box_skin_palettes(
    const ecs_world_t *world,
    int32_t *count,
    bool *changed)
{
    box_skin_poses_t *s = box_skin_poses(world);
    const vec4* result = s ? ecs_vec_first(&s->palettes) : NULL;
    *count = s ? ecs_vec_count(&s->palettes) : 0;
    if (changed) {
        *changed = s && s->changed;
        if (s) {
            s->changed = false;
        }
    }

    return result;
}

void box_skin_pose_import(
    ecs_world_t *world)
{
    box_skin_poses_t *s = ecs_os_calloc_t(box_skin_poses_t);
    ecs_vec_init_t(NULL, &s->palettes, vec4, 0);
    ecs_vec_init_t(NULL, &s->free, skin_free_t, 0);
    ecs_vec_init_t(NULL, &s->pose, vec3, 0);
    ecs_vec_init_t(NULL, &s->keyed, bool, 0);
    ecs_vec_init_t(NULL, &s->model, mat4, 0);

    ECS_COMPONENT_DEFINE(world, SkinPoses);
    box_state_hooks(world, SkinPoses, box_skin_poses_free);
    ecs_singleton_set(world, SkinPoses, { .state = s });

    ECS_COMPONENT_DEFINE(world, SkinPose);
    ecs_set_hooks(world, SkinPose, {
        .ctor = box_skin_pose_ctor,
        .dtor = box_skin_pose_dtor,
        .move = box_skin_pose_move,
        .copy = box_skin_pose_copy
    });
    ecs_add_pair(world, ecs_id(SkinPose), EcsOnInstantiate, EcsDontInherit);

    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "SkinPoseRemove" }),
        .query.terms = {{ .id = ecs_id(SkinPose), .src.id = EcsSelf }},
        .query.flags = EcsQueryMatchDisabled,
        .events = { EcsOnRemove },
        .callback = BoxSkinPoseRemove
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "SkinPoseAdd" }),
        .query.terms = {
            { .id = ecs_id(Skin), .src.id = EcsSelf | EcsUp, .trav = EcsIsA,
              .inout = EcsInOutFilter },
            { .id = ecs_id(Animator), .src.id = EcsSelf, .inout = EcsInOutFilter },
            { .id = ecs_id(SkinPose), .src.id = EcsSelf, .oper = EcsNot,
              .inout = EcsInOutFilter },
            { .id = ecs_id(SkinPose), .src.id = EcsIsEntity, .inout = EcsOut }
        },
        .phase = EcsPreUpdate,
        .callback = BoxSkinPoseAdd
    });

    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "SkinAnimatorRemove" }),
        .query.terms = {
            { .id = ecs_id(Animator), .src.id = EcsSelf },
            { .id = ecs_id(SkinPose), .src.id = EcsSelf, .inout = EcsInOutFilter }
        },
        .query.flags = EcsQueryMatchDisabled,
        .events = { EcsOnRemove },
        .callback = BoxSkinPoseRemove
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "SkinAnimate" }),
        .query.terms = {
            { .id = ecs_id(Skin), .src.id = EcsSelf | EcsUp, .trav = EcsIsA, .inout = EcsIn },
            { .id = ecs_id(Animator), .src.id = EcsSelf, .inout = EcsIn },
            { .id = ecs_id(SkinPose), .src.id = EcsSelf, .inout = EcsInOut,
              .oper = EcsOptional },
            { .id = UnscaledTime, .src.id = EcsSelf, .oper = EcsOptional,
              .inout = EcsInOutNone },
            { .id = ecs_id(SkinPose), .src.id = EcsIsEntity, .inout = EcsOut }
        },
        .phase = EcsPostUpdate,
        .callback = BoxSkinAnimate
    });
}
