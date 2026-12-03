/**
 * @file spatial/mover.c
 * @brief Movers: the entities that own DynamicTransform, each one leaf of the dynamic tree.
 *
 * A mover is keyed by its index in the mover registry, whose pose places it. Its shapes keep
 * their bounds in its frame, so it places its leaf again only when the registry moved it. A
 * change of a shape or of its place in that frame bounds the shapes of the mover again.
 *
 * The dynamic UI elements under a mover are UI items that follow it: the mover places them when
 * it moves or a local transform above them changes, and in no other frame.
 */

#include "index.h"

/** Members from which a mover keeps a tree over them, fewer are tested one by one */
#define BOX_SPATIAL_MOVER_TREE (8)

/** Share of the members, one in this many, past which a refit builds the tree of a mover again
 * instead of moving the members that changed */
#define BOX_SPATIAL_MOVER_REBUILD (4)

box_spatial_mover_t* box_spatial_mover(
    const box_spatial_t *index,
    int32_t mover)
{
    ecs_assert(mover >= 0 && mover < ecs_vec_count(&index->movers), ECS_INVALID_PARAMETER, NULL);

    return &((box_spatial_mover_t*)index->movers.array)[mover];
}

int32_t box_spatial_mover_slot(
    const box_spatial_t *index,
    ecs_entity_t e)
{
    uint32_t slot = e ? box_transform_mover_find(index->registry, e) : 0;
    bool held = slot && slot < (uint32_t)ecs_vec_count(&index->movers) &&
        box_spatial_mover(index, (int32_t)slot)->entity == e;

    return held ? (int32_t)slot : -1;
}

void box_spatial_movers_init(
    box_spatial_t *index,
    box_transform_movers_t *registry)
{
    ecs_vec_init_t(NULL, &index->movers, box_spatial_mover_t, 0);
    ecs_vec_init_t(NULL, &index->posed, int32_t, 0);
    ecs_vec_init_t(NULL, &index->changed, int32_t, 0);
    ecs_vec_init_t(NULL, &index->found, int32_t, 0);
    index->registry = registry;
    index->mover_watch = box_transform_movers_watch(registry);
}

void box_spatial_movers_fini(
    box_spatial_t *index)
{
    int32_t i;
    for (i = 0; i < ecs_vec_count(&index->movers); i ++) {
        ecs_vec_fini_t(NULL, &box_spatial_mover(index, i)->members, box_spatial_member_t);
        ecs_vec_fini_t(NULL, &box_spatial_mover(index, i)->followers, ecs_entity_t);
        ecs_vec_fini_t(NULL, &box_spatial_mover(index, i)->touched, ecs_entity_t);
        box_bvh_fini(&box_spatial_mover(index, i)->tree);
    }

    ecs_vec_fini_t(NULL, &index->movers, box_spatial_mover_t);
    ecs_vec_fini_t(NULL, &index->posed, int32_t);
    ecs_vec_fini_t(NULL, &index->changed, int32_t);
    ecs_vec_fini_t(NULL, &index->found, int32_t);
}

/** Add a mover to the movers whose members are bounded again in the next refit.
 *
 * @param index The index
 * @param mover The slot of the mover
 */
static void box_spatial_mover_mark(
    box_spatial_t *index,
    int32_t mover)
{
    box_spatial_mover_t *m = box_spatial_mover(index, mover);
    if (!m->dirty) {
        m->dirty = true;
        *ecs_vec_append_t(NULL, &index->changed, int32_t) = mover;
    }
}

/** Get the slot of a mover, its index in the mover registry, taking a reference to it when the
 * index holds none.
 *
 * @param world The world
 * @param index The index
 * @param e The mover entity
 * @return The slot
 */
static int32_t box_spatial_mover_ensure(
    const ecs_world_t *world,
    box_spatial_t *index,
    ecs_entity_t e)
{
    int32_t result = box_spatial_mover_slot(index, e);
    box_spatial_mover_t *m;
    if (result >= 0) {
        goto done;
    }

    result = (int32_t)box_transform_mover_ref(world, index->registry, e);
    while (ecs_vec_count(&index->movers) <= result) {
        m = ecs_vec_append_t(NULL, &index->movers, box_spatial_mover_t);
        ecs_os_memset_t(m, 0, box_spatial_mover_t);
        ecs_vec_init_t(NULL, &m->members, box_spatial_member_t, 0);
        ecs_vec_init_t(NULL, &m->followers, ecs_entity_t, 0);
        ecs_vec_init_t(NULL, &m->touched, ecs_entity_t, 0);
    }

    m = box_spatial_mover(index, result);
    index->live_movers ++;
    m->entity = e;
    m->frame = 0;
    m->scene = 0;
    m->item = -1;
    m->live = 0;
    m->dirty = false;
    m->built = false;
    m->full = true;
    m->left = false;
    box_bvh_init(&m->tree);
    ecs_vec_clear(&m->members);
    ecs_vec_clear(&m->followers);
    ecs_vec_clear(&m->touched);
done:
    return result;
}

void box_spatial_mover_join(
    const ecs_world_t *world,
    box_spatial_t *index,
    SpatialProxy *p,
    ecs_entity_t e,
    ecs_entity_t mover,
    const vec3 shape_min,
    const vec3 shape_max,
    box_spatial_solid_t solid,
    ecs_entity_t owner,
    bool disabled)
{
    int32_t slot = box_spatial_mover_ensure(world, index, mover);
    box_spatial_mover_t *m = box_spatial_mover(index, slot);
    box_spatial_member_t *member;
    if (p->mover == slot) {
        member = ecs_vec_get_t(&m->members, box_spatial_member_t, p->member);
    } else {
        p->mover = slot;
        p->member = ecs_vec_count(&m->members);
        member = ecs_vec_append_t(NULL, &m->members, box_spatial_member_t);
        ecs_os_memset_t(member, 0, box_spatial_member_t);
        member->entity = e;
        m->live ++;
    }

    glm_vec3_copy(ECS_CONST_CAST(float*, shape_min), member->shape_min);
    glm_vec3_copy(ECS_CONST_CAST(float*, shape_max), member->shape_max);
    member->solid = solid;
    member->owner = owner;
    member->disabled = disabled;
    *ecs_vec_append_t(NULL, &m->touched, ecs_entity_t) = e;
    box_spatial_mover_mark(index, slot);
}

/** Take a mover out of its scene and drop the reference of the index to it.
 *
 * @param index The index
 * @param mover The slot of the mover
 */
static void box_spatial_mover_free(
    box_spatial_t *index,
    int32_t mover)
{
    box_spatial_mover_t *m = box_spatial_mover(index, mover);
    box_spatial_scene_t *s = m->item >= 0 ? box_spatial_scene(index, m->scene) : NULL;
    if (s) {
        box_spatial_item_remove(index, s, m->item);
    }

    ecs_vec_clear(&m->members);
    ecs_vec_clear(&m->followers);
    box_bvh_fini(&m->tree);
    m->built = false;
    m->entity = 0;
    m->item = -1;
    index->live_movers --;
    box_transform_mover_unref(index->registry, (uint32_t)mover);
}

/** Flag the leaf of a mover as disabled when all the shapes under it are, so queries skip it
 * right away.
 *
 * @param index The index
 * @param m The mover
 */
static void box_spatial_mover_enabled(
    box_spatial_t *index,
    const box_spatial_mover_t *m)
{
    const box_spatial_member_t *members = ecs_vec_first(&m->members);
    int32_t i, count = ecs_vec_count(&m->members);
    bool enabled = false;
    for (i = 0; i < count && !enabled; i ++) {
        enabled = members[i].entity && !members[i].disabled;
    }

    box_spatial_scene_t *s = m->item >= 0 ? box_spatial_scene(index, m->scene) : NULL;
    if (s) {
        box_spatial_item(s, m->item)->disabled = !enabled;
    }
}

void box_spatial_mover_leave(
    box_spatial_t *index,
    SpatialProxy *p)
{
    box_spatial_mover_t *m = p->mover >= 0 ? box_spatial_mover(index, p->mover) : NULL;
    if (m && m->entity && p->member < ecs_vec_count(&m->members)) {
        box_spatial_member_t *member = ecs_vec_get_t(
            &m->members, box_spatial_member_t, p->member);
        if (member->entity) {
            member->entity = 0;
            m->live --;
            m->left = true;
        }

        if (m->live || ecs_vec_count(&m->followers)) {
            box_spatial_mover_mark(index, p->mover);
            box_spatial_mover_enabled(index, m);
        } else {
            box_spatial_mover_free(index, p->mover);
        }
    }

    p->mover = -1;
    p->member = -1;
}

void box_spatial_mover_follow(
    const ecs_world_t *world,
    box_spatial_t *index,
    SpatialProxy *p,
    ecs_entity_t e,
    ecs_entity_t mover)
{
    int32_t slot = box_spatial_mover_ensure(world, index, mover);
    box_spatial_mover_t *m = box_spatial_mover(index, slot);
    p->follow = slot;
    p->follower = ecs_vec_count(&m->followers);
    *ecs_vec_append_t(NULL, &m->followers, ecs_entity_t) = e;
    if (m->full) {
        box_spatial_mover_mark(index, slot);
    }
}

void box_spatial_mover_unfollow(
    ecs_world_t *world,
    box_spatial_t *index,
    SpatialProxy *p,
    ecs_entity_t e)
{
    box_spatial_mover_t *m = p->follow >= 0 && p->follow < ecs_vec_count(&index->movers) ?
        box_spatial_mover(index, p->follow) : NULL;
    ecs_entity_t *followers = m ? ecs_vec_first(&m->followers) : NULL;
    int32_t last = m ? ecs_vec_count(&m->followers) - 1 : -1;
    if (m && m->entity && p->follower >= 0 && p->follower <= last && followers[p->follower] == e) {
        if (p->follower != last) {
            SpatialProxy *moved = ecs_get_mut(world, followers[last], SpatialProxy);
            followers[p->follower] = followers[last];
            if (moved) {
                moved->follower = p->follower;
            }
        }

        ecs_vec_remove_last(&m->followers);
        if (!m->live && last == 0) {
            box_spatial_mover_free(index, p->follow);
        }
    }

    p->follow = -1;
    p->follower = -1;
}

void box_spatial_mover_disable(
    box_spatial_t *index,
    const SpatialProxy *p,
    bool disabled)
{
    box_spatial_mover_t *m = box_spatial_mover(index, p->mover);
    ecs_vec_get_t(&m->members, box_spatial_member_t, p->member)->disabled = disabled;
    box_spatial_mover_enabled(index, m);
}

void box_spatial_mover_touch(
    const ecs_world_t *world,
    box_spatial_t *index,
    ecs_entity_t e)
{
    int32_t slot = box_spatial_mover_slot(index, box_transform_mover_of(world, e));
    if (slot >= 0) {
        box_spatial_mover_t *m = box_spatial_mover(index, slot);
        *ecs_vec_append_t(NULL, &m->touched, ecs_entity_t) = e;
        box_spatial_mover_mark(index, slot);
    }
}

/** Find the frame of a mover: the mover or its nearest ancestor with a Position, whose world
 * transform places the local transforms below it.
 *
 * @param world The world
 * @param e The mover
 * @return The frame, 0 when neither has a Position
 */
static ecs_entity_t box_spatial_mover_frame(
    const ecs_world_t *world,
    ecs_entity_t e)
{
    ecs_entity_t result = 0;
    for (; e && !result; e = ecs_get_parent(world, e)) {
        if (ecs_has(world, e, Position) || ecs_has_id(world, e, ManualTransform)) {
            result = e;
        }
    }

    return result;
}

/** Compute the transform of a shape in the frame of its mover from the local transforms between
 * them, or from the world transforms when a ManualTransform sits between them.
 *
 * @param world The world
 * @param frame The frame of the mover
 * @param inv The inverse of the world transform of the frame
 * @param e The shape
 * @param out Receives the transform
 */
static void box_spatial_member_frame(
    const ecs_world_t *world,
    ecs_entity_t frame,
    const WorldTransform *inv,
    ecs_entity_t e,
    WorldTransform *out)
{
    WorldTransform acc = { .basis = GLM_MAT3_IDENTITY_INIT };
    ecs_entity_t a = e;
    bool manual = false;
    for (; a && a != frame && !manual; a = ecs_get_parent(world, a)) {
        const Position *p = ecs_get(world, a, Position);
        manual = ecs_has_id(world, a, ManualTransform);
        if (p && !manual) {
            WorldTransform local;
            box_transform_local(p, ecs_get(world, a, Rotation), ecs_get(world, a, Scale),
                &local);
            box_transform_mul(&local, &acc, &acc);
        }
    }

    WorldTransform t_buf;
    const WorldTransform *t = manual || a != frame ? box_transform_world(world, e, &t_buf) : NULL;
    if (t) {
        box_transform_mul(inv, t, out);
    } else {
        *out = acc;
    }
}

/** Drop the members that left a mover, updating the slots in the proxies of the others.
 *
 * Members that left from the end leave the tree of the mover; when others took new slots the
 * tree no longer matches them and is built again on the next query.
 *
 * @param world The world
 * @param m The mover
 * @param mover The slot of the mover
 */
static void box_spatial_mover_compact(
    ecs_world_t *world,
    box_spatial_mover_t *m,
    int32_t mover)
{
    int32_t i, kept = 0, count = ecs_vec_count(&m->members);
    box_spatial_member_t *members = ecs_vec_first(&m->members);
    bool shifted = false;
    for (i = 0; i < count; i ++) {
        SpatialProxy *p = members[i].entity && ecs_is_alive(world, members[i].entity) ?
            ecs_get_mut(world, members[i].entity, SpatialProxy) : NULL;
        if (p && p->mover == mover) {
            p->member = kept;
            shifted |= kept != i;
            members[kept ++] = members[i];
        }
    }

    m->built &= !shifted;
    for (i = kept; i < count && m->built; i ++) {
        if (box_bvh_has(&m->tree, i)) {
            box_bvh_remove(&m->tree, i);
        }
    }

    ecs_vec_set_count_t(NULL, &m->members, box_spatial_member_t, kept);
    m->live = kept;
}

/** Give a member of a mover its new bounds in the frame, moving it in the tree of the mover
 * while few members changed; past that the tree is built again on the next query.
 *
 * @param m The mover
 * @param member The index of the member
 * @param min Minimum corner of the new bounds
 * @param max Maximum corner of the new bounds
 * @param changed Members that changed in this refit so far, counted here
 */
static void box_spatial_member_fit(
    box_spatial_mover_t *m,
    int32_t member,
    const vec3 min,
    const vec3 max,
    int32_t *changed)
{
    box_spatial_member_t *mb = ecs_vec_get_t(&m->members, box_spatial_member_t, member);
    bool in = m->built && box_bvh_has(&m->tree, member);
    if (m->built && (!in || !glm_vec3_eqv(mb->min, ECS_CONST_CAST(float*, min)) ||
        !glm_vec3_eqv(mb->max, ECS_CONST_CAST(float*, max))))
    {
        if (++ (*changed) > m->live / BOX_SPATIAL_MOVER_REBUILD) {
            m->built = false;
        } else if (in) {
            box_bvh_move(&m->tree, member, min, max);
        } else {
            box_bvh_insert(&m->tree, min, max, member);
        }
    }

    glm_vec3_copy(ECS_CONST_CAST(float*, min), mb->min);
    glm_vec3_copy(ECS_CONST_CAST(float*, max), mb->max);
}

/** Give a mover the leaf of its bounds in the world, in the scene of the mover.
 *
 * @param index The index
 * @param m The mover
 * @param mover The slot of the mover
 * @param scene The scene of the mover
 * @return true when the leaf changed
 */
static bool box_spatial_mover_leaf(
    box_spatial_t *index,
    box_spatial_mover_t *m,
    int32_t mover,
    ecs_entity_t scene)
{
    vec3 min, max;
    bool result = true;
    box_transform_bounds(&m->pose, m->min, m->max, min, max);
    if (m->item >= 0 && scene != m->scene) {
        box_spatial_scene_t *old = box_spatial_scene(index, m->scene);
        if (old) {
            box_spatial_item_remove(index, old, m->item);
        }

        m->item = -1;
    }

    box_spatial_scene_t *s = box_spatial_scene_ensure(index, scene);
    m->scene = scene;
    if (m->item < 0) {
        m->item = box_spatial_item_add(s, m->entity, BOX_SPATIAL_DYNAMIC, min, max, index->frame);
        box_spatial_item(s, m->item)->mover = mover;
    } else {
        result = box_spatial_item_set(s, m->item, BOX_SPATIAL_DYNAMIC, min, max, index->frame);
    }

    return result;
}

/** Bound a member of a mover in the frame of the mover.
 *
 * @param world The world
 * @param m The mover
 * @param inv The inverse of the world transform of the frame
 * @param member The index of the member
 * @param changed Members that changed in this refit so far, counted here
 */
static void box_spatial_member_bound(
    const ecs_world_t *world,
    box_spatial_mover_t *m,
    const WorldTransform *inv,
    int32_t member,
    int32_t *changed)
{
    const box_spatial_member_t *mb = ecs_vec_get_t(&m->members, box_spatial_member_t, member);
    WorldTransform rel;
    vec3 min, max;
    box_spatial_member_frame(world, m->frame, inv, mb->entity, &rel);
    box_transform_bounds(&rel, mb->shape_min, mb->shape_max, min, max);
    box_spatial_member_fit(m, member, min, max, changed);
}

/** Place a follower of a mover: bound its item again from its world transform.
 *
 * A follower that waits for the next update is left to it.
 *
 * @param world The world
 * @param index The index
 * @param e The follower
 */
static void box_spatial_follower_place(
    const ecs_world_t *world,
    box_spatial_t *index,
    ecs_entity_t e)
{
    const SpatialProxy *p = ecs_get(world, e, SpatialProxy);
    box_spatial_scene_t *s = p && p->item >= 0 && !p->dirty ?
        box_spatial_scene(index, p->scene) : NULL;
    box_spatial_item_t *item = s ? box_spatial_item(s, p->item) : NULL;
    WorldTransform buf;
    const WorldTransform *t = item ? box_transform_world(world, e, &buf) : NULL;
    vec3 min, max;
    if (!t) {
        goto done;
    }

    index->stats.rebound ++;
    box_transform_bounds(t, item->shape_min, item->shape_max, min, max);
    if (!glm_vec3_eqv(min, item->min) || !glm_vec3_eqv(max, item->max)) {
        index->stats.moved += box_spatial_item_set(s, p->item, item->tree, min, max,
            index->frame);
    }
done:
    return;
}

/** Place every follower of a mover.
 *
 * @param world The world
 * @param index The index
 * @param m The mover
 */
static void box_spatial_followers_place(
    const ecs_world_t *world,
    box_spatial_t *index,
    const box_spatial_mover_t *m)
{
    const ecs_entity_t *followers = ecs_vec_first(&m->followers);
    int32_t i, count = ecs_vec_count(&m->followers);
    for (i = 0; i < count; i ++) {
        box_spatial_follower_place(world, index, followers[i]);
    }
}

/** Bound the members of a mover and place its followers in the subtrees whose local transforms
 * or shapes changed.
 *
 * @param world The world
 * @param index The index, its walk stack empty
 * @param m The mover
 * @param mover The slot of the mover
 * @param inv The inverse of the world transform of the frame
 * @param changed Members that changed in this refit so far, counted here
 * @param follow Place the followers in the subtrees
 */
static void box_spatial_mover_touched(
    const ecs_world_t *world,
    box_spatial_t *index,
    box_spatial_mover_t *m,
    int32_t mover,
    const WorldTransform *inv,
    int32_t *changed,
    bool follow)
{
    int32_t i;
    for (i = 0; i < ecs_vec_count(&m->touched); i ++) {
        ecs_entity_t root = *ecs_vec_get_t(&m->touched, ecs_entity_t, i);
        if (ecs_is_alive(world, root)) {
            *ecs_vec_append_t(NULL, &index->walk, ecs_entity_t) = root;
        }

        while (ecs_vec_count(&index->walk)) {
            ecs_entity_t e = *ecs_vec_last_t(&index->walk, ecs_entity_t);
            ecs_vec_remove_last(&index->walk);
            const SpatialProxy *p = ecs_get(world, e, SpatialProxy);
            if (p && p->mover == mover && p->member >= 0 && p->member < m->live &&
                ecs_vec_get_t(&m->members, box_spatial_member_t, p->member)->entity == e)
            {
                box_spatial_member_bound(world, m, inv, p->member, changed);
            }

            if (follow && p && p->follow == mover && p->follower >= 0 &&
                p->follower < ecs_vec_count(&m->followers) &&
                *ecs_vec_get_t(&m->followers, ecs_entity_t, p->follower) == e)
            {
                box_spatial_follower_place(world, index, e);
            }

            ecs_iter_t it = ecs_children(world, e);
            while (ecs_children_next(&it)) {
                int32_t c;
                for (c = 0; c < it.count; c ++) {
                    *ecs_vec_append_t(NULL, &index->walk, ecs_entity_t) = it.entities[c];
                }
            }
        }
    }
}

/** Bound the members of a mover in its frame that changed, or all of them when the frame or
 * the mover changed, and give the mover its leaf over the bounds of its members. The followers
 * in the changed subtrees are placed, or all of them when the mover moved.
 *
 * @param world The world
 * @param index The index
 * @param mover The slot of the mover
 */
static void box_spatial_mover_refit(
    ecs_world_t *world,
    box_spatial_t *index,
    int32_t mover)
{
    box_spatial_mover_t *m = box_spatial_mover(index, mover);
    int32_t i, enabled = 0, changed = 0;
    WorldTransform inv;
    m->dirty = false;
    if (!m->entity) {
        goto done;
    }

    if (m->left || m->full) {
        box_spatial_mover_compact(world, m, mover);
        m->left = false;
    }

    if ((!m->live && !ecs_vec_count(&m->followers)) || !ecs_is_alive(world, m->entity)) {
        box_spatial_mover_free(index, mover);
        goto done;
    }

    ecs_entity_t frame = box_spatial_mover_frame(world, m->entity);
    m->full |= frame != m->frame;
    m->frame = frame;

    if (m->live < BOX_SPATIAL_MOVER_TREE) {
        box_bvh_fini(&m->tree);
        m->built = false;
    }

    const WorldTransform *pose = box_transform_mover_pose(index->registry, (uint32_t)mover);
    bool moved = m->full || !box_transform_equal(&m->pose, pose);
    m->pose = *pose;
    box_transform_inverse(pose, &inv);
    if (m->full) {
        for (i = 0; i < m->live; i ++) {
            box_spatial_member_bound(world, m, &inv, i, &changed);
        }
    } else {
        box_spatial_mover_touched(world, index, m, mover, &inv, &changed, !moved);
    }

    if (moved) {
        box_spatial_followers_place(world, index, m);
    }

    m->full = false;
    ecs_vec_clear(&m->touched);
    if (!m->live) {
        box_spatial_scene_t *s = m->item >= 0 ? box_spatial_scene(index, m->scene) : NULL;
        if (s) {
            box_spatial_item_remove(index, s, m->item);
        }

        m->item = -1;
        goto done;
    }

    glm_vec3_fill(m->min, FLT_MAX);
    glm_vec3_fill(m->max, -FLT_MAX);
    const box_spatial_member_t *members = ecs_vec_first(&m->members);
    for (i = 0; i < m->live; i ++) {
        glm_vec3_minv(m->min, ECS_CONST_CAST(float*, members[i].min), m->min);
        glm_vec3_maxv(m->max, ECS_CONST_CAST(float*, members[i].max), m->max);
        enabled += !members[i].disabled;
    }

    box_spatial_mover_leaf(index, m, mover, box_view_scene_of(world, m->entity));
    box_spatial_item(box_spatial_scene(index, m->scene), m->item)->disabled = !enabled;
done:
    return;
}

void box_spatial_movers_refit(
    ecs_world_t *world,
    box_spatial_t *index)
{
    int32_t i;
    for (i = 0; i < ecs_vec_count(&index->changed); i ++) {
        box_spatial_mover_refit(world, index, *ecs_vec_get_t(&index->changed, int32_t, i));
    }

    ecs_vec_clear(&index->changed);
}

void box_spatial_movers_drain(
    box_spatial_t *index)
{
    int32_t i, count;
    const uint32_t *moved = box_transform_movers_moved(index->registry, index->mover_watch,
        &count);
    for (i = 0; i < count; i ++) {
        box_spatial_mover_t *m = moved[i] < (uint32_t)ecs_vec_count(&index->movers)
            ? box_spatial_mover(index, (int32_t)moved[i]) : NULL;
        if (m && m->entity && !m->posed) {
            m->posed = true;
            *ecs_vec_append_t(NULL, &index->posed, int32_t) = (int32_t)moved[i];
        }
    }
}

int32_t box_spatial_movers_place(
    const ecs_world_t *world,
    box_spatial_t *index)
{
    int32_t i, result = 0;
    box_spatial_movers_drain(index);
    for (i = 0; i < ecs_vec_count(&index->posed); i ++) {
        int32_t slot = *ecs_vec_get_t(&index->posed, int32_t, i);
        box_spatial_mover_t *m = box_spatial_mover(index, slot);
        const WorldTransform *t = m->entity && (m->item >= 0 || ecs_vec_count(&m->followers)) ?
            box_transform_mover_pose(index->registry, (uint32_t)slot) : NULL;
        m->posed = false;
        if (t && !box_transform_equal(&m->pose, t)) {
            m->pose = *t;
            if (m->item >= 0) {
                index->stats.moved += box_spatial_mover_leaf(index, m, slot, m->scene);
            }

            box_spatial_followers_place(world, index, m);
            result ++;
        }
    }

    ecs_vec_clear(&index->posed);

    return result;
}

const box_bvh_t* box_spatial_mover_tree(
    box_spatial_t *index,
    int32_t mover)
{
    box_spatial_mover_t *m = box_spatial_mover(index, mover);
    const box_bvh_t *result = NULL;
    int32_t i, count = ecs_vec_count(&m->members);
    if (m->dirty || m->live < BOX_SPATIAL_MOVER_TREE) {
        goto done;
    }

    if (!m->built) {
        const box_spatial_member_t *members = ecs_vec_first(&m->members);
        ecs_vec_set_count_t(NULL, &index->leaves, box_bvh_leaf_t, count);
        box_bvh_leaf_t *leaves = ecs_vec_first(&index->leaves);
        int32_t n = 0;
        for (i = 0; i < count; i ++) {
            if (members[i].entity) {
                glm_vec3_copy(ECS_CONST_CAST(float*, members[i].min), leaves[n].min);
                glm_vec3_copy(ECS_CONST_CAST(float*, members[i].max), leaves[n].max);
                leaves[n ++].item = i;
            }
        }

        box_bvh_build(&m->tree, leaves, n);
        m->built = true;
    }

    result = &m->tree;
done:
    return result;
}

void box_spatial_member_bounds(
    const ecs_world_t *world,
    const box_spatial_member_t *m,
    vec3 min,
    vec3 max)
{
    static const WorldTransform identity = { .basis = GLM_MAT3_IDENTITY_INIT };
    WorldTransform t_buf;
    const WorldTransform *t = box_transform_world(world, m->entity, &t_buf);
    box_transform_bounds(t ? t : &identity, m->shape_min, m->shape_max, min, max);
}
