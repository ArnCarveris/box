/**
 * @file spatial/index.c
 * @brief The index of every scene: items, their trees and the commit of waiting items.
 */

#include "index.h"
#include <math.h>

/** Margin of a dynamic leaf that does not depend on its size */
#define BOX_SPATIAL_MARGIN (0.1f)

/** Margin of a dynamic leaf relative to its largest extent */
#define BOX_SPATIAL_MARGIN_SCALE (0.1f)

/** Updates of its last displacement a dynamic leaf reaches ahead (b2_aabbMultiplier) */
#define BOX_SPATIAL_PREDICT (4.0f)

/** Margins a dynamic leaf reaches ahead at most; a larger prediction is a teleport */
#define BOX_SPATIAL_PREDICT_MAX (4.0f)

/** Distance of the bias of a scene along an axis beyond which a shift folds it into the stored
 * bounds, which keeps them within a few millimeters of precision near the local origin */
#define BOX_SPATIAL_FOLD (16384.0)

box_spatial_scene_t* box_spatial_scene(
    const box_spatial_t *index,
    ecs_entity_t scene)
{
    box_spatial_scene_t *result = NULL;
    if (!scene) {
        result = index->root;
    } else {
        result = ecs_map_get_deref(&index->scenes, box_spatial_scene_t, scene);
    }

    return result;
}

box_spatial_item_t* box_spatial_item(
    const box_spatial_scene_t *s,
    int32_t item)
{
    ecs_assert(item >= 0 && item < ecs_vec_count(&s->items), ECS_INVALID_PARAMETER, NULL);

    return &((box_spatial_item_t*)s->items.array)[item];
}

/** Create the empty index of a scene.
 *
 * @param scene The scene, 0 for the default scene
 * @return The index of the scene
 */
static box_spatial_scene_t* box_spatial_scene_new(
    ecs_entity_t scene)
{
    box_spatial_scene_t *s = ecs_os_calloc_t(box_spatial_scene_t);
    s->entity = scene;
    int32_t i;
    for (i = 0; i < BOX_SPATIAL_TREES; i ++) {
        box_bvh_init(&s->trees[i]);
    }

    ecs_vec_init_t(NULL, &s->items, box_spatial_item_t, 0);
    ecs_vec_init_t(NULL, &s->pending, int32_t, 0);
    ecs_vec_init_t(NULL, &s->moved, int32_t, 0);
    ecs_vec_init_t(NULL, &s->stretched, int32_t, 0);
    s->free_item = -1;

    return s;
}

/** Free the index of a scene.
 *
 * @param s The index of the scene
 */
static void box_spatial_scene_free(
    box_spatial_scene_t *s)
{
    int32_t i;
    for (i = 0; i < BOX_SPATIAL_TREES; i ++) {
        box_bvh_fini(&s->trees[i]);
    }

    ecs_vec_fini_t(NULL, &s->items, box_spatial_item_t);
    ecs_vec_fini_t(NULL, &s->pending, int32_t);
    ecs_vec_fini_t(NULL, &s->moved, int32_t);
    ecs_vec_fini_t(NULL, &s->stretched, int32_t);
    ecs_os_free(s);
}

box_spatial_t* box_spatial_new(void)
{
    box_spatial_t *index = ecs_os_calloc_t(box_spatial_t);
    index->root = box_spatial_scene_new(0);
    ecs_map_init(&index->scenes, NULL);
    ecs_vec_init_t(NULL, &index->dirty, ecs_entity_t, 0);
    ecs_vec_init_t(NULL, &index->rescoped, ecs_entity_t, 0);
    ecs_vec_init_t(NULL, &index->walk, ecs_entity_t, 0);
    ecs_vec_init_t(NULL, &index->leaves, box_bvh_leaf_t, 0);
    ecs_vec_init_t(NULL, &index->empty, ecs_entity_t, 0);
    box_spatial_movers_init(index);

    return index;
}

void box_spatial_free(
    box_spatial_t *index)
{
    box_spatial_movers_fini(index);
    ecs_map_iter_t it = ecs_map_iter(&index->scenes);
    while (ecs_map_next(&it)) {
        box_spatial_scene_free(ecs_map_ptr(&it));
    }

    box_spatial_scene_free(index->root);
    ecs_map_fini(&index->scenes);
    ecs_vec_fini_t(NULL, &index->dirty, ecs_entity_t);
    ecs_vec_fini_t(NULL, &index->rescoped, ecs_entity_t);
    ecs_vec_fini_t(NULL, &index->walk, ecs_entity_t);
    ecs_vec_fini_t(NULL, &index->leaves, box_bvh_leaf_t);
    ecs_vec_fini_t(NULL, &index->empty, ecs_entity_t);
    ecs_os_free(index);
}

box_spatial_scene_t* box_spatial_scene_ensure(
    box_spatial_t *index,
    ecs_entity_t scene)
{
    box_spatial_scene_t *result = box_spatial_scene(index, scene);
    if (!result) {
        result = box_spatial_scene_new(scene);
        result->revision = index->revision + 1;
        ecs_map_insert_ptr(&index->scenes, scene, result);
    }

    return result;
}

/** Get the margin of a dynamic leaf.
 *
 * @param min Minimum corner of the bounds
 * @param max Maximum corner of the bounds
 * @return The margin
 */
static float box_spatial_margin(
    const vec3 min,
    const vec3 max)
{
    float x = max[0] - min[0], y = max[1] - min[1], z = max[2] - min[2];
    float extent = x > y ? x : y;
    extent = extent > z ? extent : z;

    return BOX_SPATIAL_MARGIN + BOX_SPATIAL_MARGIN_SCALE * extent;
}

/** Put an item that has no leaf in its tree, or let it wait for the commit when static.
 *
 * @param s The scene
 * @param item The item
 */
static void box_spatial_item_place(
    box_spatial_scene_t *s,
    int32_t item)
{
    box_spatial_item_t *it = box_spatial_item(s, item);
    it->stretched = false;
    if (it->tree == BOX_SPATIAL_DYNAMIC) {
        vec3 min, max;
        float margin = box_spatial_margin(it->min, it->max);
        glm_vec3_subs(it->min, margin, min);
        glm_vec3_adds(it->max, margin, max);
        box_bvh_insert(&s->trees[BOX_SPATIAL_DYNAMIC], min, max, item);
    } else {
        *ecs_vec_append_t(NULL, &s->pending, int32_t) = item;
    }
}

int32_t box_spatial_item_add(
    box_spatial_scene_t *s,
    ecs_entity_t e,
    int32_t tree,
    const vec3 min,
    const vec3 max,
    uint32_t frame)
{
    int32_t result = s->free_item;
    box_spatial_item_t *it;
    if (result >= 0) {
        it = box_spatial_item(s, result);
        s->free_item = it->next;
    } else {
        result = ecs_vec_count(&s->items);
        it = ecs_vec_append_t(NULL, &s->items, box_spatial_item_t);
    }

    it->entity = e;
    it->tree = tree;
    it->frame = frame;
    it->moved = false;
    it->disabled = false;
    it->mover = -1;
    it->sig = 0;
    glm_vec3_copy(ECS_CONST_CAST(float*, min), it->min);
    glm_vec3_copy(ECS_CONST_CAST(float*, max), it->max);
    s->count ++;
    s->revision += tree != BOX_SPATIAL_DYNAMIC;
    box_spatial_item_place(s, result);

    return result;
}

/** Predict how far a dynamic leaf reaches ahead from the displacement per update of its item.
 *
 * @param it The item, which still has its previous bounds
 * @param min Minimum corner of the new bounds
 * @param max Maximum corner of the new bounds
 * @param frame The current update
 * @param margin Margin of the leaf
 * @param ahead Receives the prediction, zero for a displacement too large to predict
 * @return true when the prediction is not zero
 */
static bool box_spatial_ahead(
    const box_spatial_item_t *it,
    const vec3 min,
    const vec3 max,
    uint32_t frame,
    float margin,
    vec3 ahead)
{
    uint32_t frames = frame - it->frame;
    float scale = BOX_SPATIAL_PREDICT * 0.5f / (float)(frames ? frames : 1);
    float cap = BOX_SPATIAL_PREDICT_MAX * margin;
    bool teleport = false, result = false;
    int32_t i;
    for (i = 0; i < 3; i ++) {
        ahead[i] = scale * (min[i] + max[i] - it->min[i] - it->max[i]);
        teleport |= fabsf(ahead[i]) > cap;
        result |= ahead[i] != 0;
    }

    if (teleport) {
        glm_vec3_zero(ahead);
    }

    return result && !teleport;
}

bool box_spatial_item_set(
    box_spatial_scene_t *s,
    int32_t item,
    int32_t tree,
    const vec3 min,
    const vec3 max,
    uint32_t frame)
{
    box_spatial_item_t *it = box_spatial_item(s, item);
    bool placed = box_bvh_has(&s->trees[it->tree], item), changed = false;
    float margin = box_spatial_margin(min, max);
    vec3 ahead;
    bool stretch = box_spatial_ahead(it, min, max, frame, margin, ahead);
    bool same = it->tree == tree && glm_vec3_eqv(it->min, ECS_CONST_CAST(float*, min)) &&
        glm_vec3_eqv(it->max, ECS_CONST_CAST(float*, max));
    s->revision += !same && (it->tree != BOX_SPATIAL_DYNAMIC || tree != BOX_SPATIAL_DYNAMIC);
    glm_vec3_copy(ECS_CONST_CAST(float*, min), it->min);
    glm_vec3_copy(ECS_CONST_CAST(float*, max), it->max);
    it->frame = frame;
    if (it->tree != tree) {
        if (placed) {
            box_bvh_remove(&s->trees[it->tree], item);
        }

        it->tree = tree;
        it->moved = false;
        box_spatial_item_place(s, item);
        changed = true;
    } else if (placed && tree == BOX_SPATIAL_DYNAMIC) {
        changed = box_bvh_move_fat(&s->trees[tree], item, min, max, margin, ahead);
    } else if (placed && !it->moved && !same) {
        it->moved = true;
        *ecs_vec_append_t(NULL, &s->moved, int32_t) = item;
    }

    if (tree == BOX_SPATIAL_DYNAMIC && changed && stretch && !it->stretched) {
        *ecs_vec_append_t(NULL, &s->stretched, int32_t) = item;
    }

    if (tree == BOX_SPATIAL_DYNAMIC && changed) {
        it->stretched = stretch;
    }

    return changed;
}

void box_spatial_item_remove(
    box_spatial_t *index,
    box_spatial_scene_t *s,
    int32_t item)
{
    box_spatial_item_t *it = box_spatial_item(s, item);
    if (box_bvh_has(&s->trees[it->tree], item)) {
        box_bvh_remove(&s->trees[it->tree], item);
    }

    s->revision += it->tree != BOX_SPATIAL_DYNAMIC;
    it->entity = 0;
    it->moved = false;
    it->stretched = false;
    it->next = s->free_item;
    s->free_item = item;
    s->count --;
    if (!s->count && s->entity) {
        *ecs_vec_append_t(NULL, &index->empty, ecs_entity_t) = s->entity;
    }
}

/** Test whether an item waits for a leaf in the static tree.
 *
 * @param s The scene
 * @param item The item
 * @return true when the item is in use, static and has no leaf
 */
static bool box_spatial_item_waits(
    const box_spatial_scene_t *s,
    int32_t item)
{
    box_spatial_item_t *it = box_spatial_item(s, item);

    return it->entity && it->tree != BOX_SPATIAL_DYNAMIC &&
        !box_bvh_has(&s->trees[it->tree], item);
}

/** Build one exact tree of a scene again from all its items.
 *
 * @param index The index, which owns the scratch buffer of the build
 * @param s The scene
 * @param tree BOX_SPATIAL_STATIC or BOX_SPATIAL_UI
 */
static void box_spatial_tree_rebuild(
    box_spatial_t *index,
    box_spatial_scene_t *s,
    int32_t tree)
{
    int32_t i, count = ecs_vec_count(&s->items), leaves = 0;
    ecs_vec_set_count_t(NULL, &index->leaves, box_bvh_leaf_t, count);
    box_bvh_leaf_t *leaf = ecs_vec_first(&index->leaves);
    for (i = 0; i < count; i ++) {
        box_spatial_item_t *it = box_spatial_item(s, i);
        if (it->entity && it->tree == tree) {
            it->moved = false;
            glm_vec3_copy(it->min, leaf[leaves].min);
            glm_vec3_copy(it->max, leaf[leaves].max);
            leaf[leaves].item = i;
            leaves ++;
        }
    }

    box_bvh_build(&s->trees[tree], leaf, leaves);
}

void box_spatial_scene_rebuild(
    box_spatial_t *index,
    box_spatial_scene_t *s)
{
    box_spatial_tree_rebuild(index, s, BOX_SPATIAL_STATIC);
    box_spatial_tree_rebuild(index, s, BOX_SPATIAL_UI);
    ecs_vec_clear(&s->pending);
    ecs_vec_clear(&s->moved);
}

/** Give the moved static items of a scene their new bounds in its tree.
 *
 * @param s The scene
 */
static void box_spatial_scene_move(
    box_spatial_scene_t *s)
{
    int32_t i, count = ecs_vec_count(&s->moved);
    int32_t *moved = ecs_vec_first(&s->moved);
    for (i = 0; i < count; i ++) {
        box_spatial_item_t *it = box_spatial_item(s, moved[i]);
        if (it->moved) {
            it->moved = false;
            box_bvh_move(&s->trees[it->tree], moved[i], it->min, it->max);
        }
    }

    ecs_vec_clear(&s->moved);
}

/** Put the waiting static items of a scene in its tree.
 *
 * @param index The index
 * @param s The scene
 */
static void box_spatial_scene_commit(
    box_spatial_t *index,
    box_spatial_scene_t *s)
{
    int32_t i, waiting[BOX_SPATIAL_TREES] = {0}, count = ecs_vec_count(&s->pending);
    int32_t *pending = ecs_vec_first(&s->pending);
    if (!count) {
        goto done;
    }

    for (i = 0; i < count; i ++) {
        waiting[box_spatial_item(s, pending[i])->tree] += box_spatial_item_waits(s, pending[i]);
    }

    for (i = 0; i < BOX_SPATIAL_TREES; i ++) {
        if (i != BOX_SPATIAL_DYNAMIC && waiting[i] && waiting[i] >= s->trees[i].leaves) {
            box_spatial_tree_rebuild(index, s, i);
        }
    }

    for (i = 0; i < count; i ++) {
        if (box_spatial_item_waits(s, pending[i])) {
            box_spatial_item_t *it = box_spatial_item(s, pending[i]);
            box_bvh_insert(&s->trees[it->tree], it->min, it->max, pending[i]);
        }
    }

    ecs_vec_clear(&s->pending);
done:
    return;
}

/** Give the stretched leaves of the dynamic items of a scene that kept their bounds in this
 * update a leaf with only the margin.
 *
 * @param s The scene
 * @param frame The current update
 * @return Number of leaves inserted again
 */
static int32_t box_spatial_scene_settle(
    box_spatial_scene_t *s,
    uint32_t frame)
{
    int32_t i, kept = 0, result = 0, count = ecs_vec_count(&s->stretched);
    int32_t *items = ecs_vec_first(&s->stretched);
    for (i = 0; i < count; i ++) {
        box_spatial_item_t *it = box_spatial_item(s, items[i]);
        if (it->stretched && it->frame == frame) {
            items[kept ++] = items[i];
        } else if (it->stretched) {
            box_bvh_remove(&s->trees[BOX_SPATIAL_DYNAMIC], items[i]);
            box_spatial_item_place(s, items[i]);
            result ++;
        }
    }

    ecs_vec_set_count_t(NULL, &s->stretched, int32_t, kept);

    return result;
}

int32_t box_spatial_settle(
    box_spatial_t *index)
{
    int32_t result = box_spatial_scene_settle(index->root, index->frame);
    ecs_map_iter_t it = ecs_map_iter(&index->scenes);
    while (ecs_map_next(&it)) {
        result += box_spatial_scene_settle(ecs_map_ptr(&it), index->frame);
    }

    return result;
}

void box_spatial_move(
    box_spatial_t *index)
{
    box_spatial_scene_move(index->root);
    ecs_map_iter_t it = ecs_map_iter(&index->scenes);
    while (ecs_map_next(&it)) {
        box_spatial_scene_move(ecs_map_ptr(&it));
    }
}

void box_spatial_commit(
    box_spatial_t *index)
{
    int32_t i;
    box_spatial_scene_commit(index, index->root);
    ecs_map_iter_t it = ecs_map_iter(&index->scenes);
    while (ecs_map_next(&it)) {
        box_spatial_scene_commit(index, ecs_map_ptr(&it));
    }

    for (i = 0; i < ecs_vec_count(&index->empty); i ++) {
        ecs_entity_t scene = *ecs_vec_get_t(&index->empty, ecs_entity_t, i);
        box_spatial_scene_t *s = box_spatial_scene(index, scene);
        if (s && !s->count) {
            index->revision = index->revision > s->revision ? index->revision : s->revision;
            index->revision ++;
            ecs_map_remove(&index->scenes, scene);
            box_spatial_scene_free(s);
        }
    }

    ecs_vec_clear(&index->empty);
}

/** Insert the dynamic items of a scene into its dynamic tree again, after their bounds moved.
 *
 * @param s The scene
 */
static void box_spatial_scene_replace_dynamic(
    box_spatial_scene_t *s)
{
    int32_t i, count = ecs_vec_count(&s->items);
    for (i = 0; i < count; i ++) {
        box_spatial_item_t *it = box_spatial_item(s, i);
        if (it->entity && it->tree == BOX_SPATIAL_DYNAMIC &&
            box_bvh_has(&s->trees[BOX_SPATIAL_DYNAMIC], i))
        {
            box_bvh_remove(&s->trees[BOX_SPATIAL_DYNAMIC], i);
            box_spatial_item_place(s, i);
        }
    }
}

void box_spatial_scene_store_point(
    const box_spatial_scene_t *s,
    const vec3 p,
    vec3 out)
{
    int32_t i;
    for (i = 0; i < 3; i ++) {
        out[i] = s ? (float)((double)p[i] - s->bias[i]) : p[i];
    }
}

void box_spatial_scene_store(
    const box_spatial_scene_t *s,
    const vec3 min,
    const vec3 max,
    vec3 out_min,
    vec3 out_max)
{
    box_spatial_scene_store_point(s, min, out_min);
    box_spatial_scene_store_point(s, max, out_max);
}

void box_spatial_scene_world(
    const box_spatial_scene_t *s,
    const vec3 min,
    const vec3 max,
    vec3 out_min,
    vec3 out_max)
{
    int32_t i;
    for (i = 0; i < 3; i ++) {
        out_min[i] = s ? (float)((double)min[i] + s->bias[i]) : min[i];
        out_max[i] = s ? (float)((double)max[i] + s->bias[i]) : max[i];
    }
}

/** Fold the bias of a scene into its stored bounds, nodes and mover poses, so the stored
 * values of what is near the local origin stay small and precise in f32.
 *
 * @param index The index
 * @param s The scene
 */
static void box_spatial_scene_fold(
    box_spatial_t *index,
    box_spatial_scene_t *s)
{
    vec3 bias = { (float)s->bias[0], (float)s->bias[1], (float)s->bias[2] };
    int32_t i, count = ecs_vec_count(&s->items);

    for (i = 0; i < count; i ++) {
        box_spatial_item_t *it = box_spatial_item(s, i);
        if (it->entity) {
            glm_vec3_add(it->min, bias, it->min);
            glm_vec3_add(it->max, bias, it->max);
        }
    }

    for (i = 0; i < BOX_SPATIAL_TREES; i ++) {
        box_bvh_shift(&s->trees[i], bias);
    }

    for (i = 0; i < ecs_vec_count(&index->movers); i ++) {
        box_spatial_mover_t *m = box_spatial_mover(index, i);
        if (m->entity && m->scene == s->entity) {
            glm_vec3_add(m->pose[3], bias, m->pose[3]);
        }
    }

    s->bias[0] = 0;
    s->bias[1] = 0;
    s->bias[2] = 0;
    index->stats.folds ++;
}

void box_spatial_scene_shift(
    box_spatial_t *index,
    box_spatial_scene_t *s,
    const vec3 offset,
    box_spatial_shifts_t shifts,
    void *ctx)
{
    int32_t i, count = ecs_vec_count(&s->items);
    s->revision ++;
    if (!shifts) {
        bool far = false;
        for (i = 0; i < 3; i ++) {
            s->bias[i] += (double)offset[i];
            far = far || fabs(s->bias[i]) > BOX_SPATIAL_FOLD;
        }

        if (far) {
            box_spatial_scene_fold(index, s);
        }

        goto done;
    }

    bool all = true;
    for (i = 0; i < count; i ++) {
        box_spatial_item_t *it = box_spatial_item(s, i);
        if (!it->entity) {
            continue;
        }

        if (!shifts(ctx, it->entity)) {
            all = false;
            continue;
        }

        glm_vec3_add(it->min, ECS_CONST_CAST(float*, offset), it->min);
        glm_vec3_add(it->max, ECS_CONST_CAST(float*, offset), it->max);
    }

    for (i = 0; i < ecs_vec_count(&index->movers); i ++) {
        box_spatial_mover_t *m = box_spatial_mover(index, i);
        if (m->entity && m->scene == s->entity && shifts(ctx, m->entity)) {
            glm_vec3_add(m->pose[3], ECS_CONST_CAST(float*, offset), m->pose[3]);
        }
    }

    if (all) {
        for (i = 0; i < BOX_SPATIAL_TREES; i ++) {
            box_bvh_shift(&s->trees[i], offset);
        }
    } else {
        box_spatial_scene_rebuild(index, s);
        box_spatial_scene_replace_dynamic(s);
    }

done:
    return;
}
