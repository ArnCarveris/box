/**
 * @file space/index.c
 * @brief The space index of a world: each space's outline, boxes and slot, the tree that finds
 * the space that holds a point, and the observers that mark it changed.
 */

#include "space.h"
#include <float.h>
#include <math.h>
#include <stdlib.h>

#include <math.h>
#include <stdlib.h>

/** Difference below which two coordinates of an outline are the same */
#define BOX_SPACE_OUTLINE_EPSILON (1e-4f)

/** Edges of an outline that cross one slab of its box decomposition at most */
#define BOX_SPACE_SLAB_EDGES_MAX (32)


ECS_COMPONENT_DECLARE(SpaceIndex);

/** Order floats ascending.
 *
 * @param a The first float
 * @param b The second float
 * @return Negative when a is smaller, positive when b is smaller
 */
static int box_space_float_compare(
    const void *a,
    const void *b)
{
    float fa = *(const float*)a;
    float fb = *(const float*)b;

    return (fa > fb) - (fa < fb);
}

/** Append one box of a space.
 *
 * @param index The index
 * @param space Index of the space
 * @param exact Whether the boxes of the space cover it and nothing else
 * @param x0 Smallest x
 * @param z0 Smallest z
 * @param x1 Largest x
 * @param z1 Largest z
 */
static void box_space_index_box(
    box_space_index_t *index,
    int32_t space,
    bool exact,
    float x0,
    float z0,
    float x1,
    float z1)
{
    const box_space_t *a = ecs_vec_get_t(&index->spaces, box_space_t, space);
    box_space_box_t *b = ecs_vec_append_t(NULL, &index->boxes, box_space_box_t);

    b->min[0] = x0;
    b->min[1] = a->y;
    b->min[2] = z0;
    b->max[0] = x1;
    b->max[1] = a->top;
    b->max[2] = z1;
    b->space = space;
    b->exact = exact;
}

/** Cover a space whose outline has only edges along x and z with boxes: between every two
 * consecutive z of its corners, one box per stretch of x the outline holds there.
 *
 * @param index The index
 * @param space Index of the space
 * @return Whether the boxes were added, false when a slab has too many edges
 */
static bool box_space_index_slabs(
    box_space_index_t *index,
    int32_t space)
{
    const box_space_t *a = ecs_vec_get_t(&index->spaces, box_space_t, space);
    const vec2 *points = ecs_vec_get_t(&index->points, vec2, a->point_first);
    int32_t count = a->point_count, first = ecs_vec_count(&index->boxes);
    float *levels = ecs_os_malloc_n(float, count);
    bool result = true;
    int32_t i, k;

    for (i = 0; i < count; i ++) {
        levels[i] = points[i][1];
    }

    qsort(levels, (size_t)count, sizeof(float), box_space_float_compare);

    for (k = 0; k + 1 < count && result; k ++) {
        float z0 = levels[k], z1 = levels[k + 1];
        float xs[BOX_SPACE_SLAB_EDGES_MAX];
        int32_t found = 0;

        if (z1 - z0 < BOX_SPACE_OUTLINE_EPSILON) {
            continue;
        }

        float mid = (z0 + z1) * 0.5f;
        for (i = 0; i < count && result; i ++) {
            const float *p = points[i];
            const float *q = points[(i + 1) % count];
            bool crosses = (p[1] < mid) != (q[1] < mid);

            if (crosses && found == BOX_SPACE_SLAB_EDGES_MAX) {
                result = false;
            } else if (crosses) {
                xs[found ++] = p[0];
            }
        }

        qsort(xs, (size_t)found, sizeof(float), box_space_float_compare);

        for (i = 0; i + 1 < found && result; i += 2) {
            if (xs[i + 1] - xs[i] >= BOX_SPACE_OUTLINE_EPSILON) {
                box_space_index_box(index, space, true, xs[i], z0, xs[i + 1], z1);
            }
        }
    }

    if (!result) {
        ecs_vec_set_count_t(NULL, &index->boxes, box_space_box_t, first);
    }

    ecs_os_free(levels);

    return result;
}

/** Add the boxes that cover a space: exact ones for an outline with only edges along x and z,
 * else the one box around it, which also holds what is next to the space.
 *
 * @param index The index
 * @param space Index of the space
 */
static void box_space_index_boxes(
    box_space_index_t *index,
    int32_t space)
{
    box_space_t *a = ecs_vec_get_t(&index->spaces, box_space_t, space);
    const vec2 *points = ecs_vec_get_t(&index->points, vec2, a->point_first);
    bool straight = a->point_count >= 4;
    int32_t i;

    for (i = 0; i < a->point_count && straight; i ++) {
        const float *p = points[i];
        const float *q = points[(i + 1) % a->point_count];

        straight = fabsf(p[0] - q[0]) < BOX_SPACE_OUTLINE_EPSILON ||
            fabsf(p[1] - q[1]) < BOX_SPACE_OUTLINE_EPSILON;
    }

    a->box_first = ecs_vec_count(&index->boxes);
    a->exact = straight && box_space_index_slabs(index, space);

    if (!a->exact) {
        box_space_index_box(index, space, false, a->min[0], a->min[1], a->max[0], a->max[1]);
    }

    a = ecs_vec_get_t(&index->spaces, box_space_t, space);
    a->box_count = ecs_vec_count(&index->boxes) - a->box_first;
}

/** Make a space a hole: a slot that no space holds.
 *
 * @param a The space
 */
static void box_space_hole(
    box_space_t *a)
{
    ecs_os_memset_t(a, 0, box_space_t);
    a->scene = BOX_SPACE_HOLE_SCENE;
    a->mover = -1;
}

/** Get the slot of a space entity: the one it has, else a free one, else a new one.
 *
 * @param index The index
 * @param e Entity with the VisSpace
 * @return The slot, an index of the spaces of the index
 */
static int32_t box_space_slot(
    box_space_index_t *index,
    ecs_entity_t e)
{
    const uint64_t *kept = ecs_map_get(&index->slots, e);
    int32_t result = 0;

    if (kept) {
        result = (int32_t)*kept;
    } else if (ecs_vec_count(&index->free_slots)) {
        result = *ecs_vec_last_t(&index->free_slots, int32_t);
        ecs_vec_remove_last(&index->free_slots);
    } else {
        result = index->slot_count ++;
    }

    if (!kept) {
        ecs_map_insert(&index->slots, e, (uint64_t)result);
    }

    while (ecs_vec_count(&index->spaces) <= result) {
        box_space_hole(ecs_vec_append_t(NULL, &index->spaces, box_space_t));
    }

    return result;
}

/** Free the slots of the spaces that are gone, after the spaces took theirs: a slot freed now
 * is taken by a later build only.
 *
 * @param index The index
 */
static void box_space_slots_free(
    box_space_index_t *index)
{
    const box_space_t *spaces = ecs_vec_first_t(&index->spaces, box_space_t);
    ecs_map_iter_t it = ecs_map_iter(&index->slots);
    ecs_vec_t gone;
    int32_t i;

    ecs_vec_init_t(NULL, &gone, ecs_entity_t, 0);

    while (ecs_map_next(&it)) {
        if (spaces[ecs_map_value(&it)].entity != ecs_map_key(&it)) {
            *ecs_vec_append_t(NULL, &gone, ecs_entity_t) = ecs_map_key(&it);
        }
    }

    for (i = 0; i < ecs_vec_count(&gone); i ++) {
        ecs_entity_t e = *ecs_vec_get_t(&gone, ecs_entity_t, i);
        int32_t slot = (int32_t)ecs_map_remove(&index->slots, e);

        *ecs_vec_append_t(NULL, &index->free_slots, int32_t) = slot;
    }

    ecs_vec_fini_t(NULL, &gone, ecs_entity_t);
}

/** Add the spaces of the world at their slots, after the outdoors.
 *
 * @param world The world
 * @param index The index
 */
static void box_space_index_spaces(
    ecs_world_t *world,
    box_space_index_t *index)
{
    int32_t slot;

    for (slot = 0; slot < index->slot_count; slot ++) {
        box_space_hole(ecs_vec_append_t(NULL, &index->spaces, box_space_t));
    }

    ecs_vec_first_t(&index->spaces, box_space_t)->scene = 0;

    ecs_iter_t it = ecs_query_iter(world, index->space_query);
    while (ecs_query_next(&it)) {
        const VisSpace *spaces = ecs_field(&it, VisSpace, 0);
        int32_t i, k;

        for (i = 0; i < it.count; i ++) {
            const VisSpace *src = &spaces[i];
            int32_t count = ecs_vec_count(&src->shape);
            const vec2 *shape = ecs_vec_first_t(&src->shape, vec2);
            mat4 frame;

            if (count < 3 || src->height <= 0) {
                continue;
            }

            box_space_frame(world, &index->frames, it.entities[i], frame);

            int32_t space = box_space_slot(index, it.entities[i]);
            box_space_t *a = ecs_vec_get_t(&index->spaces, box_space_t, space);
            ecs_os_memset_t(a, 0, box_space_t);
            const SpaceStatus *status = ecs_get(world, it.entities[i], SpaceStatus);
            a->closed = status && status->state != SpaceStateLoaded;
            a->apart = src->apart;
            a->entity = it.entities[i];
            a->scene = box_space_scene_of(world, it.entities[i]);
            a->mover = box_space_mover_slot(world, index, it.entities[i]);
            a->point_first = ecs_vec_count(&index->points);
            a->point_count = count;
            a->min[0] = a->min[1] = FLT_MAX;
            a->max[0] = a->max[1] = -FLT_MAX;

            for (k = 0; k < count; k ++) {
                vec3 local = { shape[k][0], 0, shape[k][1] };
                vec3 at;
                glm_mat4_mulv3(frame, local, 1.0f, at);

                float *p = *ecs_vec_append_t(NULL, &index->points, vec2);
                p[0] = at[0];
                p[1] = at[2];
                a->y = at[1];
                a->min[0] = glm_min(a->min[0], at[0]);
                a->min[1] = glm_min(a->min[1], at[2]);
                a->max[0] = glm_max(a->max[0], at[0]);
                a->max[1] = glm_max(a->max[1], at[2]);
            }

            a->top = a->y + src->height * glm_vec3_norm(frame[1]);
            box_space_index_boxes(index, space);
        }
    }

    box_space_slots_free(index);
}

/** Build the tree over the boxes of the spaces no mover carries, and list the spaces a mover
 * carries, which a lookup tests one by one at their rest.
 *
 * @param index The index
 */
static void box_space_index_tree(
    box_space_index_t *index)
{
    const box_space_t *spaces = ecs_vec_first_t(&index->spaces, box_space_t);
    const box_space_box_t *boxes = ecs_vec_first_t(&index->boxes, box_space_box_t);
    int32_t i, count = 0, box_count = ecs_vec_count(&index->boxes);
    box_bvh_leaf_t *leaves = ecs_os_malloc_n(box_bvh_leaf_t, box_count + 1);

    ecs_vec_clear(&index->carried);

    for (i = 1; i < ecs_vec_count(&index->spaces); i ++) {
        if (spaces[i].entity && spaces[i].mover >= 0) {
            *ecs_vec_append_t(NULL, &index->carried, int32_t) = i;
        }
    }

    for (i = 0; i < box_count; i ++) {
        if (spaces[boxes[i].space].mover < 0) {
            glm_vec3_copy(ECS_CONST_CAST(float*, boxes[i].min), leaves[count].min);
            glm_vec3_copy(ECS_CONST_CAST(float*, boxes[i].max), leaves[count].max);
            leaves[count].item = i;
            count ++;
        }
    }

    box_bvh_build(&index->tree, leaves, count);
    ecs_os_free(leaves);
}

bool box_space_index_has(
    const box_space_index_t *index,
    ecs_entity_t scene)
{
    const box_space_t *spaces = ecs_vec_first_t(&index->spaces, box_space_t);
    int32_t i, count = ecs_vec_count(&index->spaces);
    bool result = false;

    for (i = 1; i < count && !result; i ++) {
        result = spaces[i].entity && spaces[i].scene == scene;
    }

    return result;
}

/** Check whether a space of a scene holds a point.
 *
 * @param index The index
 * @param space Index of the space
 * @param scene The scene, 0 for the default scene
 * @param p The point, in world space
 * @return Whether the space holds it
 */
static bool box_space_index_holds(
    const box_space_index_t *index,
    int32_t space,
    ecs_entity_t scene,
    const float *p)
{
    const box_space_t *a = ecs_vec_get_t(&index->spaces, box_space_t, space);
    bool inside = false;
    int32_t k;
    vec3 at;

    if (box_space_mover_to_rest(index, space, p, at)) {
        a = ecs_vec_get_t(&index->rest_spaces, box_space_t, space);
    }

    if (a->scene != scene || at[1] < a->y || at[1] >= a->top || at[0] < a->min[0] ||
        at[0] > a->max[0] || at[2] < a->min[1] || at[2] > a->max[1])
    {
        goto done;
    }

    const vec2 *points = ecs_vec_get_t(&index->points, vec2, a->point_first);
    for (k = 0; k < a->point_count; k ++) {
        const float *u = points[k];
        const float *v = points[(k + 1) % a->point_count];

        if ((u[1] > at[2]) != (v[1] > at[2]) &&
            at[0] < (v[0] - u[0]) * (at[2] - u[1]) / (v[1] - u[1]) + u[0])
        {
            inside = !inside;
        }
    }

done:
    return inside;
}

/** What a lookup of the space that holds a point walks the tree with */
typedef struct box_space_find_t {
    const box_space_index_t *index; /**< The index */
    ecs_entity_t scene;              /**< Scene of the point */
    const float *p;                  /**< The point */
    int32_t result;                  /**< Lowest space found that holds it, 0 for none */
} box_space_find_t;

/** Keep the space of a box when it holds the point and is lower than the one found; an apart
 * space never.
 *
 * @param space Index of the space
 * @param find The lookup
 */
static void box_space_index_test(
    int32_t space,
    box_space_find_t *find)
{
    const box_space_t *a = ecs_vec_get_t(&find->index->spaces, box_space_t, space);

    if (!a->apart && (!find->result || space < find->result) &&
        box_space_index_holds(find->index, space, find->scene, find->p))
    {
        find->result = space;
    }
}

/** Test the space of a box of the tree that holds the point.
 *
 * @param item Index of the box
 * @param ctx The box_space_find_t
 * @return true, to visit every box that holds the point
 */
static bool box_space_index_visit(
    int32_t item,
    void *ctx)
{
    box_space_find_t *find = ctx;
    const box_space_box_t *b = ecs_vec_get_t(&find->index->boxes, box_space_box_t, item);

    box_space_index_test(b->space, find);

    return true;
}

int32_t box_space_index_at(
    const box_space_index_t *index,
    ecs_entity_t scene,
    const float *p)
{
    const int32_t *carried = ecs_vec_first_t(&index->carried, int32_t);
    box_space_find_t find = { .index = index, .scene = scene, .p = p, .result = 0 };
    int32_t i;

    box_bvh_overlap(&index->tree, p, p, box_space_index_visit, &find);

    for (i = 0; i < ecs_vec_count(&index->carried); i ++) {
        box_space_index_test(carried[i], &find);
    }

    return find.result;
}

int32_t box_space_index_kept(
    const box_space_index_t *index,
    ecs_entity_t scene,
    const float *p,
    int32_t current)
{
    bool known = current >= 0 && current < ecs_vec_count(&index->spaces);
    const box_space_t *at = known ? ecs_vec_get_t(&index->spaces, box_space_t, current) : NULL;
    bool keep = known && current > 0 &&
        (at->apart || box_space_index_holds(index, current, scene, p));
    int32_t result = keep ? current : box_space_index_at(index, scene, p);

    if (known && ecs_vec_get_t(&index->spaces, box_space_t, result)->closed) {
        result = current;
    }

    return result;
}

int32_t box_space_index_of(
    const box_space_index_t *index,
    ecs_entity_t space)
{
    const uint64_t *slot = space ? ecs_map_get(&index->slots, space) : NULL;
    const box_space_t *a = slot
        ? ecs_vec_get_t(&index->spaces, box_space_t, (int32_t)*slot)
        : NULL;
    int32_t result = space ? -1 : 0;

    if (a && a->entity == space) {
        result = (int32_t)*slot;
    }

    return result;
}

ecs_entity_t box_space_at(
    ecs_world_t *world,
    ecs_entity_t scene,
    const float *p)
{
    const box_space_index_t *index = box_space_index(world);
    ecs_entity_t result = 0;

    if (index) {
        int32_t space = box_space_index_at(index, scene, p);
        result = ecs_vec_get_t(&index->spaces, box_space_t, space)->entity;
    }

    return result;
}


ecs_entity_t box_space_scene_of(
    const ecs_world_t *world,
    ecs_entity_t e)
{
    return ecs_get_target_for(world, e, EcsChildOf, Scene);
}

void box_space_frame(
    const ecs_world_t *world,
    ecs_map_t *frames,
    ecs_entity_t e,
    mat4 out)
{
    bool found = false;

    glm_mat4_identity(out);

    for (; e && !found; e = ecs_get_parent(world, e)) {
        WorldTransform buf;
        const WorldTransform *transform = box_transform_world(world, e, &buf);

        if (transform) {
            box_transform_mat4(transform, NULL, out);
            ecs_map_ensure(frames, e);
            found = true;
        }
    }
}

/** The index of a world and the observers and callbacks that hold it */
typedef struct box_space_index_ref_t {
    box_space_index_t *index; /**< The index */
    int32_t refs;             /**< Observers and callbacks that hold it */
} box_space_index_ref_t;

/** Release one hold of the index, freeing it with the last.
 *
 * @param ctx The box_space_index_ref_t
 */
static void box_space_index_release(
    void *ctx)
{
    box_space_index_ref_t *ref = ctx;
    ref->refs --;

    if (!ref->refs) {
        box_space_index_t *index = ref->index;
        ecs_vec_fini_t(NULL, &index->spaces, box_space_t);
        ecs_vec_fini_t(NULL, &index->points, vec2);
        ecs_vec_fini_t(NULL, &index->boxes, box_space_box_t);
        ecs_vec_fini_t(NULL, &index->movers, box_space_mover_t);
        ecs_vec_fini_t(NULL, &index->rest_spaces, box_space_t);
        ecs_vec_fini_t(NULL, &index->rest_boxes, box_space_box_t);
        ecs_map_fini(&index->frames);
        ecs_map_fini(&index->owners);
        ecs_map_fini(&index->slots);
        ecs_vec_fini_t(NULL, &index->free_slots, int32_t);
        ecs_vec_fini_t(NULL, &index->carried, int32_t);
        box_bvh_fini(&index->tree);
        ecs_os_free(index);
        ecs_os_free(ref);
    }
}

/** Build the index again from the spaces of the world.
 *
 * @param world The world
 * @param index The index
 */
static void box_space_index_build(
    ecs_world_t *world,
    box_space_index_t *index)
{
    ecs_vec_clear(&index->spaces);
    ecs_vec_clear(&index->points);
    ecs_vec_clear(&index->boxes);
    ecs_vec_clear(&index->movers);
    ecs_map_clear(&index->frames);

    box_space_index_spaces(world, index);
    box_space_index_tree(index);
    box_space_movers_rest(index);
    box_space_owners_index(index, true);

    index->dirty = false;
    index->builds ++;
}

box_space_index_t* box_space_index(
    ecs_world_t *world)
{
    const SpaceIndex *singleton = ecs_id(SpaceIndex)
        ? ecs_singleton_get(world, SpaceIndex)
        : NULL;
    box_space_index_t *result = singleton ? singleton->index : NULL;

    if (result && result->dirty) {
        box_space_index_build(world, result);
    }

    if (result && ecs_vec_count(&result->movers)) {
        box_space_movers_place(world, result);
    }

    return result;
}

/** Mark the index changed when a space is set or removed.
 *
 * @param it The observer iterator
 */
static void BoxSpaceIndexChanged(
    ecs_iter_t *it)
{
    box_space_index_ref_t *ref = it->ctx;
    ref->index->dirty = true;
}

/** Mark a space closed in place when its SpaceStatus turns Loaded or stops being Loaded, and
 * count it, so that indexes that shut openings by it notice. Its progress changes nothing here.
 *
 * @param it The observer iterator
 */
static void BoxSpaceIndexStatusChanged(
    ecs_iter_t *it)
{
    box_space_index_ref_t *ref = it->ctx;
    box_space_index_t *index = ref->index;
    const SpaceStatus *statuses = ecs_field(it, SpaceStatus, 0);
    int32_t i;

    for (i = 0; i < it->count && !index->dirty; i ++) {
        int32_t at = box_space_index_of(index, it->entities[i]);
        box_space_t *a = at > 0
            ? ecs_vec_get_t(&index->spaces, box_space_t, at)
            : NULL;
        bool closed = statuses[i].state != SpaceStateLoaded;

        if (a && a->closed != closed) {
            a->closed = closed;
            index->statuses ++;
        }
    }
}

/** Mark the index changed when an entity whose world transform placed a space moved, or a
 * space got its transform.
 *
 * @param world The world
 * @param entities The entities whose static transform changed
 * @param count Number of entities
 * @param ctx The box_space_index_ref_t
 */
static void box_space_index_moved(
    ecs_world_t *world,
    const ecs_entity_t *entities,
    int32_t count,
    void *ctx)
{
    box_space_index_ref_t *ref = ctx;
    box_space_index_t *index = ref->index;
    int32_t i;

    for (i = 0; i < count && !index->dirty; i ++) {
        ecs_entity_t e = entities[i];

        if (ecs_map_get(&index->frames, e)) {
            index->dirty = true;
        } else if (ecs_is_alive(world, e) && ecs_has(world, e, VisSpace)) {
            index->dirty = true;
        }
    }
}

void box_space_index_import(
    ecs_world_t *world)
{
    box_space_index_t *index = ecs_os_calloc_t(box_space_index_t);
    box_space_index_ref_t *ref = ecs_os_calloc_t(box_space_index_ref_t);

    ecs_vec_init_t(NULL, &index->spaces, box_space_t, 0);
    ecs_vec_init_t(NULL, &index->points, vec2, 0);
    ecs_vec_init_t(NULL, &index->boxes, box_space_box_t, 0);
    ecs_vec_init_t(NULL, &index->movers, box_space_mover_t, 0);
    ecs_vec_init_t(NULL, &index->rest_spaces, box_space_t, 0);
    ecs_vec_init_t(NULL, &index->rest_boxes, box_space_box_t, 0);
    ecs_map_init(&index->frames, NULL);
    ecs_map_init(&index->owners, NULL);
    ecs_map_init(&index->slots, NULL);
    ecs_vec_init_t(NULL, &index->free_slots, int32_t, 0);
    ecs_vec_init_t(NULL, &index->carried, int32_t, 0);
    box_bvh_init(&index->tree);
    index->slot_count = 1;
    index->dirty = true;
    ref->index = index;
    ref->refs = 3;

    ECS_COMPONENT_DEFINE(world, SpaceIndex);
    ecs_set_hooks(world, SpaceIndex, { .ctor = flecs_default_ctor });
    ecs_singleton_set(world, SpaceIndex, { .index = index });

    index->space_query = ecs_query(world, {
        .entity = ecs_entity(world, { .name = "Spaces" }),
        .terms = {{ .id = ecs_id(VisSpace), .inout = EcsIn }}
    });

    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "SpaceChanged" }),
        .query.terms = {{ .id = ecs_id(VisSpace) }},
        .events = { EcsOnSet, EcsOnRemove },
        .callback = BoxSpaceIndexChanged,
        .ctx = ref,
        .ctx_free = box_space_index_release
    });

    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "SpaceStatusChanged" }),
        .query.terms = {
            { .id = ecs_id(SpaceStatus), .inout = EcsIn },
            { .id = ecs_id(VisSpace), .inout = EcsInOutFilter }
        },
        .events = { EcsOnSet },
        .callback = BoxSpaceIndexStatusChanged,
        .ctx = ref,
        .ctx_free = box_space_index_release
    });

    box_transform_on_moved(world, box_space_index_moved, ref, box_space_index_release);
}
