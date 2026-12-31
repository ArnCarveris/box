/**
 * @file spatial/mover.c
 * @brief Movers: the entities that own DynamicTransform, each one leaf of the dynamic tree over
 * its shapes and one of the UI tree over its UI elements.
 *
 * A mover is keyed by its index in the mover registry, whose pose places it. Its members keep
 * their bounds in its frame, so when the registry moved it, it only places its leaves again. A
 * change of a member or of its place in that frame bounds that member again.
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
    int32_t i, k;
    for (i = 0; i < ecs_vec_count(&index->movers); i ++) {
        box_spatial_mover_t *m = box_spatial_mover(index, i);
        ecs_vec_fini_t(NULL, &m->touched, ecs_entity_t);
        for (k = 0; k < BOX_SPATIAL_GROUPS; k ++) {
            ecs_vec_fini_t(NULL, &m->groups[k].members, box_spatial_member_t);
            box_bvh_fini(&m->groups[k].tree);
        }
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
    int32_t result = box_spatial_mover_slot(index, e), k;
    box_spatial_mover_t *m;
    if (result >= 0) {
        goto done;
    }

    result = (int32_t)box_transform_mover_ref(world, index->registry, e);
    while (ecs_vec_count(&index->movers) <= result) {
        m = ecs_vec_append_t(NULL, &index->movers, box_spatial_mover_t);
        ecs_os_memset_t(m, 0, box_spatial_mover_t);
        ecs_vec_init_t(NULL, &m->touched, ecs_entity_t, 0);
        for (k = 0; k < BOX_SPATIAL_GROUPS; k ++) {
            ecs_vec_init_t(NULL, &m->groups[k].members, box_spatial_member_t, 0);
        }
    }

    m = box_spatial_mover(index, result);
    index->live_movers ++;
    m->entity = e;
    m->frame = 0;
    m->scene = 0;
    m->dirty = false;
    m->full = true;
    m->left = false;
    ecs_vec_clear(&m->touched);
    for (k = 0; k < BOX_SPATIAL_GROUPS; k ++) {
        m->groups[k].item = -1;
        m->groups[k].live = 0;
        m->groups[k].built = false;
        box_bvh_init(&m->groups[k].tree);
        ecs_vec_clear(&m->groups[k].members);
    }

done:
    return result;
}

void box_spatial_mover_join(
    const ecs_world_t *world,
    box_spatial_t *index,
    SpatialProxy *p,
    ecs_entity_t e,
    ecs_entity_t mover,
    bool ui,
    const vec3 shape_min,
    const vec3 shape_max,
    box_spatial_solid_t solid,
    ecs_entity_t owner,
    bool disabled)
{
    int32_t slot = box_spatial_mover_ensure(world, index, mover);
    box_spatial_mover_t *m = box_spatial_mover(index, slot);
    box_spatial_group_t *g = &m->groups[ui];
    box_spatial_member_t *member;
    ecs_assert(p->mover != slot || p->ui == ui, ECS_INVALID_PARAMETER, NULL);
    if (p->mover == slot) {
        member = ecs_vec_get_t(&g->members, box_spatial_member_t, p->member);
    } else {
        p->mover = slot;
        p->member = ecs_vec_count(&g->members);
        p->ui = ui;
        member = ecs_vec_append_t(NULL, &g->members, box_spatial_member_t);
        ecs_os_memset_t(member, 0, box_spatial_member_t);
        member->entity = e;
        g->live ++;
    }

    glm_vec3_copy(ECS_CONST_CAST(float*, shape_min), member->shape_min);
    glm_vec3_copy(ECS_CONST_CAST(float*, shape_max), member->shape_max);
    member->solid = solid;
    member->owner = owner;
    member->disabled = disabled;
    *ecs_vec_append_t(NULL, &m->touched, ecs_entity_t) = e;
    box_spatial_mover_mark(index, slot);
}

/** Take the leaf of a group of a mover out of its scene.
 *
 * @param index The index
 * @param m The mover
 * @param g The group
 */
static void box_spatial_group_unplace(
    box_spatial_t *index,
    const box_spatial_mover_t *m,
    box_spatial_group_t *g)
{
    box_spatial_scene_t *s = g->item >= 0 ? box_spatial_scene(index, m->scene) : NULL;
    if (s) {
        box_spatial_item_remove(index, s, g->item);
    }

    g->item = -1;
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
    int32_t k;
    for (k = 0; k < BOX_SPATIAL_GROUPS; k ++) {
        box_spatial_group_unplace(index, m, &m->groups[k]);
        ecs_vec_clear(&m->groups[k].members);
        box_bvh_fini(&m->groups[k].tree);
        m->groups[k].built = false;
    }

    m->entity = 0;
    index->live_movers --;
    box_transform_mover_unref(index->registry, (uint32_t)mover);
}

/** Flag the leaf of a group of a mover as disabled when all its members are, so queries skip it
 * right away.
 *
 * @param index The index
 * @param m The mover
 * @param g The group
 */
static void box_spatial_group_enabled(
    box_spatial_t *index,
    const box_spatial_mover_t *m,
    const box_spatial_group_t *g)
{
    const box_spatial_member_t *members = ecs_vec_first(&g->members);
    int32_t i, count = ecs_vec_count(&g->members);
    bool enabled = false;
    for (i = 0; i < count && !enabled; i ++) {
        enabled = members[i].entity && !members[i].disabled;
    }

    box_spatial_scene_t *s = g->item >= 0 ? box_spatial_scene(index, m->scene) : NULL;
    if (s) {
        box_spatial_item(s, g->item)->disabled = !enabled;
    }
}

void box_spatial_mover_leave(
    box_spatial_t *index,
    SpatialProxy *p)
{
    box_spatial_mover_t *m = p->mover >= 0 ? box_spatial_mover(index, p->mover) : NULL;
    box_spatial_group_t *g = m ? &m->groups[p->ui] : NULL;
    if (m && m->entity && p->member < ecs_vec_count(&g->members)) {
        box_spatial_member_t *member = ecs_vec_get_t(
            &g->members, box_spatial_member_t, p->member);
        if (member->entity) {
            member->entity = 0;
            g->live --;
            m->left = true;
        }

        if (m->groups[BOX_SPATIAL_SHAPES].live || m->groups[BOX_SPATIAL_ELEMENTS].live) {
            box_spatial_mover_mark(index, p->mover);
            box_spatial_group_enabled(index, m, g);
        } else {
            box_spatial_mover_free(index, p->mover);
        }
    }

    p->mover = -1;
    p->member = -1;
}

void box_spatial_mover_disable(
    box_spatial_t *index,
    const SpatialProxy *p,
    bool disabled)
{
    box_spatial_mover_t *m = box_spatial_mover(index, p->mover);
    box_spatial_group_t *g = &m->groups[p->ui];
    ecs_vec_get_t(&g->members, box_spatial_member_t, p->member)->disabled = disabled;
    box_spatial_group_enabled(index, m, g);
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

/** Compute the transform of a member in the frame of its mover from the local transforms between
 * them, or from the world transforms when a ManualTransform sits between them.
 *
 * @param world The world
 * @param frame The frame of the mover
 * @param inv The inverse of the world transform of the frame
 * @param e The member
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

/** Drop the members that left a group, updating the slots in the proxies of the others.
 *
 * Members that left from the end leave the tree of the group; when others took new slots the
 * tree no longer matches them and is built again on the next query.
 *
 * @param world The world
 * @param g The group
 * @param mover The slot of the mover
 */
static void box_spatial_group_compact(
    ecs_world_t *world,
    box_spatial_group_t *g,
    int32_t mover)
{
    int32_t i, kept = 0, count = ecs_vec_count(&g->members);
    box_spatial_member_t *members = ecs_vec_first(&g->members);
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

    g->built &= !shifted;
    for (i = kept; i < count && g->built; i ++) {
        if (box_bvh_has(&g->tree, i)) {
            box_bvh_remove(&g->tree, i);
        }
    }

    ecs_vec_set_count_t(NULL, &g->members, box_spatial_member_t, kept);
    g->live = kept;
}

/** Give a member of a group its new bounds in the frame, moving it in the tree of the group
 * while few members changed; past that the tree is built again on the next query.
 *
 * @param g The group
 * @param member The index of the member
 * @param min Minimum corner of the new bounds
 * @param max Maximum corner of the new bounds
 * @param changed Members of the group that changed in this refit so far, counted here
 */
static void box_spatial_member_fit(
    box_spatial_group_t *g,
    int32_t member,
    const vec3 min,
    const vec3 max,
    int32_t *changed)
{
    box_spatial_member_t *mb = ecs_vec_get_t(&g->members, box_spatial_member_t, member);
    bool in = g->built && box_bvh_has(&g->tree, member);
    if (g->built && (!in || !glm_vec3_eqv(mb->min, ECS_CONST_CAST(float*, min)) ||
        !glm_vec3_eqv(mb->max, ECS_CONST_CAST(float*, max))))
    {
        if (++ (*changed) > g->live / BOX_SPATIAL_MOVER_REBUILD) {
            g->built = false;
        } else if (in) {
            box_bvh_move(&g->tree, member, min, max);
        } else {
            box_bvh_insert(&g->tree, min, max, member);
        }
    }

    glm_vec3_copy(ECS_CONST_CAST(float*, min), mb->min);
    glm_vec3_copy(ECS_CONST_CAST(float*, max), mb->max);
}

/** Give a group of a mover the leaf of its bounds in the world, in the scene of the mover.
 *
 * @param index The index
 * @param m The mover
 * @param mover The slot of the mover
 * @param group The group
 * @return true when the leaf changed
 */
static bool box_spatial_group_leaf(
    box_spatial_t *index,
    box_spatial_mover_t *m,
    int32_t mover,
    int32_t group)
{
    box_spatial_group_t *g = &m->groups[group];
    int32_t tree = group == BOX_SPATIAL_ELEMENTS ? BOX_SPATIAL_UI : BOX_SPATIAL_DYNAMIC;
    box_spatial_scene_t *s = box_spatial_scene_ensure(index, m->scene);
    vec3 min, max;
    bool result = true;
    box_transform_bounds(&m->pose, g->min, g->max, min, max);
    if (g->item < 0) {
        g->item = box_spatial_item_add(s, m->entity, tree, min, max, index->frame);
        box_spatial_item(s, g->item)->mover = mover;
    } else {
        result = box_spatial_item_set(s, g->item, tree, min, max, index->frame);
    }

    return result;
}

/** Bound a member of a mover in the frame of the mover.
 *
 * @param world The world
 * @param m The mover
 * @param group The group of the member
 * @param inv The inverse of the world transform of the frame
 * @param member The index of the member
 * @param changed Members per group that changed in this refit so far, counted here
 */
static void box_spatial_member_bound(
    const ecs_world_t *world,
    box_spatial_mover_t *m,
    int32_t group,
    const WorldTransform *inv,
    int32_t member,
    int32_t *changed)
{
    box_spatial_group_t *g = &m->groups[group];
    const box_spatial_member_t *mb = ecs_vec_get_t(&g->members, box_spatial_member_t, member);
    WorldTransform rel;
    vec3 min, max;
    box_spatial_member_frame(world, m->frame, inv, mb->entity, &rel);
    box_transform_bounds(&rel, mb->shape_min, mb->shape_max, min, max);
    box_spatial_member_fit(g, member, min, max, &changed[group]);
}

/** Bound the members of a mover in the subtrees whose local transforms or shapes changed.
 *
 * @param world The world
 * @param index The index, its walk stack empty
 * @param m The mover
 * @param mover The slot of the mover
 * @param inv The inverse of the world transform of the frame
 * @param changed Members per group that changed in this refit so far, counted here
 */
static void box_spatial_mover_touched(
    const ecs_world_t *world,
    box_spatial_t *index,
    box_spatial_mover_t *m,
    int32_t mover,
    const WorldTransform *inv,
    int32_t *changed)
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
            const box_spatial_group_t *g = p ? &m->groups[p->ui] : NULL;
            if (g && p->mover == mover && p->member >= 0 && p->member < g->live &&
                ecs_vec_get_t(&g->members, box_spatial_member_t, p->member)->entity == e)
            {
                box_spatial_member_bound(world, m, p->ui, inv, p->member, changed);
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

/** Give a group of a mover its leaf over the bounds of its members, or none when it is empty.
 *
 * @param index The index
 * @param m The mover, its members bounded
 * @param mover The slot of the mover
 * @param group The group
 */
static void box_spatial_group_place(
    box_spatial_t *index,
    box_spatial_mover_t *m,
    int32_t mover,
    int32_t group)
{
    box_spatial_group_t *g = &m->groups[group];
    const box_spatial_member_t *members = ecs_vec_first(&g->members);
    int32_t i;
    if (!g->live) {
        box_spatial_group_unplace(index, m, g);
        goto done;
    }

    glm_vec3_fill(g->min, FLT_MAX);
    glm_vec3_fill(g->max, -FLT_MAX);
    for (i = 0; i < g->live; i ++) {
        glm_vec3_minv(g->min, ECS_CONST_CAST(float*, members[i].min), g->min);
        glm_vec3_maxv(g->max, ECS_CONST_CAST(float*, members[i].max), g->max);
    }

    box_spatial_group_leaf(index, m, mover, group);
    box_spatial_group_enabled(index, m, g);
done:
    return;
}

/** Bound the members of a mover in its frame that changed, or all of them when the frame or
 * the mover changed, and give its groups their leaves.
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
    int32_t i, k, changed[BOX_SPATIAL_GROUPS] = { 0 };
    WorldTransform inv;
    m->dirty = false;
    if (!m->entity) {
        goto done;
    }

    for (k = 0; k < BOX_SPATIAL_GROUPS && (m->left || m->full); k ++) {
        box_spatial_group_compact(world, &m->groups[k], mover);
    }

    m->left = false;
    if ((!m->groups[BOX_SPATIAL_SHAPES].live && !m->groups[BOX_SPATIAL_ELEMENTS].live) ||
        !ecs_is_alive(world, m->entity))
    {
        box_spatial_mover_free(index, mover);
        goto done;
    }

    ecs_entity_t frame = box_transform_mover_frame(world, m->entity);
    m->full |= frame != m->frame;
    m->frame = frame;

    ecs_entity_t scene = box_view_scene_of(world, m->entity);
    for (k = 0; k < BOX_SPATIAL_GROUPS; k ++) {
        box_spatial_group_t *g = &m->groups[k];
        if (g->live < BOX_SPATIAL_MOVER_TREE) {
            box_bvh_fini(&g->tree);
            g->built = false;
        }

        if (scene != m->scene) {
            box_spatial_group_unplace(index, m, g);
        }
    }

    m->scene = scene;
    m->pose = *box_transform_mover_pose(index->registry, (uint32_t)mover);
    box_transform_inverse(&m->pose, &inv);
    for (k = 0; k < BOX_SPATIAL_GROUPS && m->full; k ++) {
        for (i = 0; i < m->groups[k].live; i ++) {
            box_spatial_member_bound(world, m, k, &inv, i, changed);
        }
    }

    if (!m->full) {
        box_spatial_mover_touched(world, index, m, mover, &inv, changed);
    }

    m->full = false;
    ecs_vec_clear(&m->touched);
    for (k = 0; k < BOX_SPATIAL_GROUPS; k ++) {
        box_spatial_group_place(index, m, mover, k);
    }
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
    int32_t i, k, result = 0;
    box_spatial_movers_drain(index);
    for (i = 0; i < ecs_vec_count(&index->posed); i ++) {
        int32_t slot = *ecs_vec_get_t(&index->posed, int32_t, i);
        box_spatial_mover_t *m = box_spatial_mover(index, slot);
        const WorldTransform *t = m->entity ?
            box_transform_mover_pose(index->registry, (uint32_t)slot) : NULL;
        m->posed = false;
        if (t && !box_transform_equal(&m->pose, t)) {
            m->pose = *t;
            for (k = 0; k < BOX_SPATIAL_GROUPS; k ++) {
                index->stats.moved += m->groups[k].item >= 0 &&
                    box_spatial_group_leaf(index, m, slot, k);
            }

            result ++;
        }
    }

    ecs_vec_clear(&index->posed);

    return result;
}

const box_bvh_t* box_spatial_mover_tree(
    box_spatial_t *index,
    int32_t mover,
    int32_t group)
{
    const box_spatial_mover_t *m = box_spatial_mover(index, mover);
    box_spatial_group_t *g = &box_spatial_mover(index, mover)->groups[group];
    const box_bvh_t *result = NULL;
    int32_t i, count = ecs_vec_count(&g->members);
    if ((m->dirty && !g->built) || g->live < BOX_SPATIAL_MOVER_TREE) {
        goto done;
    }

    if (!g->built) {
        const box_spatial_member_t *members = ecs_vec_first(&g->members);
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

        box_bvh_build(&g->tree, leaves, n);
        g->built = true;
    }

    result = &g->tree;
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
