/**
 * @file portal/index.c
 * @brief Builds the spaces, portals and occluders of a world from their components, in world
 * space, and answers which space holds a point, through a tree over the boxes of the spaces.
 * Every space keeps its slot, its index in the spaces, across builds (portal.h).
 *
 * The first query after a VisSpace, VisPortal or VisOccluder was set or removed, or a static
 * transform that placed one moved, builds the index again; what a mover carries is only placed
 * where the mover is (portal/mover.c).
 *
 * A VisPortal set with only its open state changed (open, slide, locked, glass) updates its portal
 * in place, so doors that move do not build the index again.
 */

#include "portal.h"
#include <float.h>
#include <math.h>
#include <stdlib.h>

/** Difference below which two coordinates of an outline are the same */
#define BOX_PORTAL_OUTLINE_EPSILON (1e-4f)

/** Edges of an outline that cross one slab of its box decomposition at most */
#define BOX_PORTAL_SLAB_EDGES_MAX (32)

/** Distance from the center of a portal at which the spaces on its two sides are probed */
#define BOX_PORTAL_PROBE (0.25f)

ECS_COMPONENT_DECLARE(PortalIndex);

/** What the observers and the transform callback of the index share */
typedef struct box_portal_index_ref_t {
    box_portal_index_t *index; /**< The index */
    int32_t refs;              /**< Observers and callbacks that hold it */
} box_portal_index_ref_t;

/** Free the index when the last observer or callback that holds it is deleted.
 *
 * @param ctx The box_portal_index_ref_t
 */
static void box_portal_index_release(
    void *ctx)
{
    box_portal_index_ref_t *ref = ctx;
    ref->refs --;

    if (!ref->refs) {
        box_portal_index_t *index = ref->index;
        ecs_vec_fini_t(NULL, &index->spaces, box_portal_space_t);
        ecs_vec_fini_t(NULL, &index->points, vec2);
        ecs_vec_fini_t(NULL, &index->boxes, box_portal_box_t);
        ecs_vec_fini_t(NULL, &index->portals, box_portal_portal_t);
        ecs_vec_fini_t(NULL, &index->links, int32_t);
        ecs_vec_fini_t(NULL, &index->occluders, box_portal_occluder_t);
        ecs_vec_fini_t(NULL, &index->movers, box_portal_mover_t);
        ecs_vec_fini_t(NULL, &index->rest_spaces, box_portal_space_t);
        ecs_vec_fini_t(NULL, &index->rest_boxes, box_portal_box_t);
        ecs_vec_fini_t(NULL, &index->rest_portals, box_portal_portal_t);
        ecs_vec_fini_t(NULL, &index->rest_occluders, box_portal_occluder_t);
        ecs_map_fini(&index->frames);
        ecs_map_fini(&index->owners);
        ecs_map_fini(&index->slots);
        ecs_map_fini(&index->seen);
        ecs_vec_fini_t(NULL, &index->free_slots, int32_t);
        ecs_vec_fini_t(NULL, &index->carried, int32_t);
        box_bvh_fini(&index->tree);
        box_portal_freeze_fini(index);
        ecs_os_free(index);
        ecs_os_free(ref);
    }
}

/** Get how far open a portal counts: shut while a space on one of its sides is not Loaded, so
 * no view, actor or light passes into a space whose content is not there.
 *
 * @param index The index, its spaces built
 * @param p The portal, its sides found
 * @param open How far its VisPortal is open
 * @return How far it counts as open
 */
static float box_portal_index_open(
    const box_portal_index_t *index,
    const box_portal_portal_t *p,
    float open)
{
    const box_portal_space_t *spaces = ecs_vec_first_t(&index->spaces, box_portal_space_t);

    return spaces[p->front].closed || spaces[p->back].closed ? 0.0f : open;
}

/** Get the scene of an entity: itself or its nearest ancestor with Scene.
 *
 * @param world The world
 * @param e The entity
 * @return The scene, 0 for the default scene
 */
static ecs_entity_t box_portal_scene_of(
    const ecs_world_t *world,
    ecs_entity_t e)
{
    return ecs_get_target_for(world, e, EcsChildOf, Scene);
}

/** Get the world transform that places an entity: its own, else that of its nearest ancestor
 * with one, else the identity. The entity whose transform is used is remembered, so the index
 * is built again when it moves.
 *
 * @param world The world
 * @param index The index
 * @param e The entity to start at
 * @param out Receives the transform
 */
static void box_portal_frame(
    const ecs_world_t *world,
    box_portal_index_t *index,
    ecs_entity_t e,
    mat4 out)
{
    glm_mat4_identity(out);

    while (e) {
        WorldTransform buf;
        const WorldTransform *transform = box_transform_world(world, e, &buf);

        if (transform) {
            box_transform_mat4(transform, NULL, out);
            ecs_map_ensure(&index->frames, e);
            break;
        }

        e = ecs_get_parent(world, e);
    }
}

/** Order floats ascending.
 *
 * @param a The first float
 * @param b The second float
 * @return Negative when a is smaller, positive when b is smaller
 */
static int box_portal_float_compare(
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
static void box_portal_index_box(
    box_portal_index_t *index,
    int32_t space,
    bool exact,
    float x0,
    float z0,
    float x1,
    float z1)
{
    const box_portal_space_t *a = ecs_vec_get_t(&index->spaces, box_portal_space_t, space);
    box_portal_box_t *b = ecs_vec_append_t(NULL, &index->boxes, box_portal_box_t);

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
static bool box_portal_index_slabs(
    box_portal_index_t *index,
    int32_t space)
{
    const box_portal_space_t *a = ecs_vec_get_t(&index->spaces, box_portal_space_t, space);
    const vec2 *points = ecs_vec_get_t(&index->points, vec2, a->point_first);
    int32_t count = a->point_count, first = ecs_vec_count(&index->boxes);
    float *levels = ecs_os_malloc_n(float, count);
    bool result = true;
    int32_t i, k;

    for (i = 0; i < count; i ++) {
        levels[i] = points[i][1];
    }

    qsort(levels, (size_t)count, sizeof(float), box_portal_float_compare);

    for (k = 0; k + 1 < count && result; k ++) {
        float z0 = levels[k], z1 = levels[k + 1];
        float xs[BOX_PORTAL_SLAB_EDGES_MAX];
        int32_t found = 0;

        if (z1 - z0 < BOX_PORTAL_OUTLINE_EPSILON) {
            continue;
        }

        float mid = (z0 + z1) * 0.5f;
        for (i = 0; i < count && result; i ++) {
            const float *p = points[i];
            const float *q = points[(i + 1) % count];
            bool crosses = (p[1] < mid) != (q[1] < mid);

            if (crosses && found == BOX_PORTAL_SLAB_EDGES_MAX) {
                result = false;
            } else if (crosses) {
                xs[found ++] = p[0];
            }
        }

        qsort(xs, (size_t)found, sizeof(float), box_portal_float_compare);

        for (i = 0; i + 1 < found && result; i += 2) {
            if (xs[i + 1] - xs[i] >= BOX_PORTAL_OUTLINE_EPSILON) {
                box_portal_index_box(index, space, true, xs[i], z0, xs[i + 1], z1);
            }
        }
    }

    if (!result) {
        ecs_vec_set_count_t(NULL, &index->boxes, box_portal_box_t, first);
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
static void box_portal_index_boxes(
    box_portal_index_t *index,
    int32_t space)
{
    box_portal_space_t *a = ecs_vec_get_t(&index->spaces, box_portal_space_t, space);
    const vec2 *points = ecs_vec_get_t(&index->points, vec2, a->point_first);
    bool straight = a->point_count >= 4;
    int32_t i;

    for (i = 0; i < a->point_count && straight; i ++) {
        const float *p = points[i];
        const float *q = points[(i + 1) % a->point_count];

        straight = fabsf(p[0] - q[0]) < BOX_PORTAL_OUTLINE_EPSILON ||
            fabsf(p[1] - q[1]) < BOX_PORTAL_OUTLINE_EPSILON;
    }

    a->box_first = ecs_vec_count(&index->boxes);
    a->exact = straight && box_portal_index_slabs(index, space);

    if (!a->exact) {
        box_portal_index_box(index, space, false, a->min[0], a->min[1], a->max[0], a->max[1]);
    }

    a = ecs_vec_get_t(&index->spaces, box_portal_space_t, space);
    a->box_count = ecs_vec_count(&index->boxes) - a->box_first;
}

/** Make a space a hole: a slot that no space holds.
 *
 * @param a The space
 */
static void box_portal_space_hole(
    box_portal_space_t *a)
{
    ecs_os_memset_t(a, 0, box_portal_space_t);
    a->scene = BOX_PORTAL_HOLE_SCENE;
    a->mover = -1;
}

/** Get the slot of a space entity: the one it has, else a free one, else a new one.
 *
 * @param index The index
 * @param e Entity with the VisSpace
 * @return The slot, an index of the spaces of the index
 */
static int32_t box_portal_space_slot(
    box_portal_index_t *index,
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
        box_portal_space_hole(ecs_vec_append_t(NULL, &index->spaces, box_portal_space_t));
    }

    return result;
}

/** Free the slots of the spaces that are gone, after the spaces took theirs: a slot freed now
 * is taken by a later build only.
 *
 * @param index The index
 */
static void box_portal_space_slots_free(
    box_portal_index_t *index)
{
    const box_portal_space_t *spaces = ecs_vec_first_t(&index->spaces, box_portal_space_t);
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
static void box_portal_index_spaces(
    ecs_world_t *world,
    box_portal_index_t *index)
{
    int32_t slot;

    for (slot = 0; slot < index->slot_count; slot ++) {
        box_portal_space_hole(ecs_vec_append_t(NULL, &index->spaces, box_portal_space_t));
    }

    ecs_vec_first_t(&index->spaces, box_portal_space_t)->scene = 0;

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

            box_portal_frame(world, index, it.entities[i], frame);

            int32_t space = box_portal_space_slot(index, it.entities[i]);
            box_portal_space_t *a = ecs_vec_get_t(&index->spaces, box_portal_space_t, space);
            ecs_os_memset_t(a, 0, box_portal_space_t);
            const SpaceStatus *status = ecs_get(world, it.entities[i], SpaceStatus);
            a->closed = status && status->state != SpaceStateLoaded;
            a->entity = it.entities[i];
            a->scene = box_portal_scene_of(world, it.entities[i]);
            a->mover = box_portal_mover_slot(world, index, it.entities[i]);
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
            box_portal_index_boxes(index, space);
        }
    }

    box_portal_space_slots_free(index);
}

/** Build the tree over the boxes of the spaces no mover carries, and list the spaces a mover
 * carries, which a lookup tests one by one at their rest.
 *
 * @param index The index
 */
static void box_portal_index_tree(
    box_portal_index_t *index)
{
    const box_portal_space_t *spaces = ecs_vec_first_t(&index->spaces, box_portal_space_t);
    const box_portal_box_t *boxes = ecs_vec_first_t(&index->boxes, box_portal_box_t);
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

/** Find the space on one side of a portal: the space its VisPortal names, else the space that
 * holds the point BOX_PORTAL_PROBE from its center toward that side.
 *
 * @param world The world
 * @param index The index
 * @param p The portal
 * @param named Space the VisPortal names for the side, 0 for none
 * @param side -1 for the front, 1 for the back
 * @return Index of the space, 0 for the outdoors
 */
static int32_t box_portal_index_side(
    ecs_world_t *world,
    const box_portal_index_t *index,
    const box_portal_portal_t *p,
    ecs_entity_t named,
    float side)
{
    int32_t result = box_portal_index_space(index, named);
    vec3 probe;

    if (result < 0) {
        char *path = ecs_get_path(world, p->entity);
        ecs_warn("portal '%s' names a side that is not a space, probed it instead", path);
        ecs_os_free(path);
    }

    if (!named || result < 0) {
        glm_vec3_copy(ECS_CONST_CAST(float*, p->center), probe);
        glm_vec3_muladds(ECS_CONST_CAST(float*, p->normal), side * BOX_PORTAL_PROBE, probe);
        result = box_portal_index_space_at(index, p->scene, probe);
    }

    return result;
}

/** Check whether a VisPortal of the world links to a portal.
 *
 * @param world The world
 * @param index The index
 * @param portal The portal entity
 * @return Whether one does
 */
static bool box_portal_index_link_target(
    ecs_world_t *world,
    const box_portal_index_t *index,
    ecs_entity_t portal)
{
    ecs_iter_t it = ecs_query_iter(world, index->portal_query);
    bool result = false;

    while (ecs_query_next(&it)) {
        const VisPortal *portals = ecs_field(&it, VisPortal, 0);
        int32_t i;

        for (i = 0; i < it.count && !result; i ++) {
            result = portals[i].link == portal;
        }
    }

    return result;
}

/** Find the portal of the index of an entity, before the owners of the index are known.
 *
 * @param index The index
 * @param e The portal entity
 * @return Index of the portal, -1 when it has none
 */
static int32_t box_portal_index_find(
    const box_portal_index_t *index,
    ecs_entity_t e)
{
    const box_portal_portal_t *portals = ecs_vec_first_t(&index->portals, box_portal_portal_t);
    int32_t i, count = ecs_vec_count(&index->portals), result = -1;

    for (i = 0; i < count && result < 0; i ++) {
        if (portals[i].entity == e) {
            result = i;
        }
    }

    return result;
}

/** Warn about a link that makes no warp.
 *
 * @param world The world
 * @param portal The portal entity
 * @param why What is wrong
 */
static void box_portal_index_bad_link(
    ecs_world_t *world,
    ecs_entity_t portal,
    const char *why)
{
    char *path = ecs_get_path(world, portal);
    ecs_warn("portal '%s' %s, it is no warp", path, why);
    ecs_os_free(path);
}

/** Pair the ends of the warps (VisPortal.link): an end whose link is not set links back to the
 * portal that links to it. The back of a warp becomes the front of its link, the space it leads
 * to, so the warp is shut while that space is not Loaded.
 *
 * @param world The world
 * @param index The index, its portals built
 */
static void box_portal_index_pair(
    ecs_world_t *world,
    box_portal_index_t *index)
{
    box_portal_portal_t *portals = ecs_vec_first_t(&index->portals, box_portal_portal_t);
    int32_t i, count = ecs_vec_count(&index->portals);

    for (i = 0; i < count; i ++) {
        ecs_entity_t named = portals[i].source.link;
        int32_t j = named ? box_portal_index_find(index, named) : -1;

        if (!named) {
            continue;
        } else if (j < 0 || j == i || portals[j].scene != portals[i].scene) {
            box_portal_index_bad_link(world, portals[i].entity,
                "links to no other portal of its scene");
        } else if (portals[j].source.link && portals[j].source.link != portals[i].entity) {
            box_portal_index_bad_link(world, portals[i].entity,
                "links to a portal that links to another");
        } else {
            portals[i].link = j;
            portals[j].link = i;
        }
    }

    for (i = 0; i < count; i ++) {
        box_portal_portal_t *p = &portals[i];

        if (p->link >= 0) {
            p->back = portals[p->link].front;
            p->open = box_portal_index_open(index, p, p->source.open);
        }
    }
}

/** Add the portals of the world with the spaces on their two sides.
 *
 * @param world The world
 * @param index The index
 */
static void box_portal_index_portals(
    ecs_world_t *world,
    box_portal_index_t *index)
{
    static const float corners[4][2] = { {-1, -1}, {1, -1}, {1, 1}, {-1, 1} };
    ecs_iter_t it = ecs_query_iter(world, index->portal_query);

    while (ecs_query_next(&it)) {
        const VisPortal *portals = ecs_field(&it, VisPortal, 0);
        int32_t i, k;

        for (i = 0; i < it.count; i ++) {
            const VisPortal *src = &portals[i];
            box_portal_portal_t p;
            vec3 x_axis = {1, 0, 0}, y_axis = {0, 1, 0};
            mat4 frame;

            ecs_os_memset_t(&p, 0, box_portal_portal_t);
            box_portal_frame(world, index, it.entities[i], frame);
            glm_mat4_mulv3(frame, ECS_CONST_CAST(float*, src->normal), 0.0f, p.normal);

            if (glm_vec3_norm(p.normal) < 1e-6f || src->size[0] <= 0 || src->size[1] <= 0) {
                continue;
            }

            glm_vec3_normalize(p.normal);
            if (fabsf(p.normal[1]) > 0.9f) {
                glm_mat4_mulv3(frame, x_axis, 0.0f, p.right);
                glm_vec3_normalize(p.right);
                glm_vec3_cross(p.normal, p.right, p.up);
                glm_vec3_normalize(p.up);
            } else {
                glm_vec3_cross(y_axis, p.normal, p.right);
                glm_vec3_normalize(p.right);
                glm_vec3_copy(y_axis, p.up);
            }

            p.entity = it.entities[i];
            p.scene = box_portal_scene_of(world, it.entities[i]);
            p.mover = box_portal_mover_slot(world, index, it.entities[i]);
            glm_vec3_copy(frame[3], p.center);
            p.d = -glm_vec3_dot(p.normal, p.center);
            p.width = src->size[0];
            p.height = src->size[1];
            p.open = src->open;
            p.slide = src->slide;
            p.source = *src;
            p.pass_through = src->pass_through;
            p.double_side = src->double_side;
            p.sky_only = src->sky_only;
            glm_vec3_fill(p.min, FLT_MAX);
            glm_vec3_fill(p.max, -FLT_MAX);

            for (k = 0; k < 4; k ++) {
                glm_vec3_copy(p.center, p.verts[k]);
                glm_vec3_muladds(p.right, corners[k][0] * p.width * 0.5f, p.verts[k]);
                glm_vec3_muladds(p.up, corners[k][1] * p.height * 0.5f, p.verts[k]);
                glm_vec3_minv(p.min, p.verts[k], p.min);
                glm_vec3_maxv(p.max, p.verts[k], p.max);
            }

            p.front = box_portal_index_side(world, index, &p, src->front, -1.0f);
            p.back = box_portal_index_side(world, index, &p, src->back, 1.0f);
            p.open = box_portal_index_open(index, &p, src->open);
            p.link = -1;

            if (p.front == p.back && !src->link &&
                !box_portal_index_link_target(world, index, p.entity))
            {
                char *path = ecs_get_path(world, p.entity);
                ecs_warn("portal '%s' has the same space on both sides, skipped", path);
                ecs_os_free(path);
                continue;
            }

            *ecs_vec_append_t(NULL, &index->portals, box_portal_portal_t) = p;
        }
    }
}

/** List the portals of every space: each portal is listed by the two spaces on its sides. A
 * warp is listed by none: nothing that walks the spaces goes through it, only crossing and
 * the warp feed (warp.c).
 *
 * @param index The index
 */
static void box_portal_index_links(
    box_portal_index_t *index)
{
    box_portal_space_t *spaces = ecs_vec_first_t(&index->spaces, box_portal_space_t);
    const box_portal_portal_t *portals = ecs_vec_first_t(&index->portals, box_portal_portal_t);
    int32_t space_count = ecs_vec_count(&index->spaces);
    int32_t portal_count = ecs_vec_count(&index->portals);
    int32_t i, first = 0;

    for (i = 0; i < portal_count; i ++) {
        if (portals[i].link >= 0) {
            continue;
        }

        spaces[portals[i].front].link_count ++;
        spaces[portals[i].back].link_count ++;
    }

    for (i = 0; i < space_count; i ++) {
        spaces[i].link_first = first;
        first += spaces[i].link_count;
        spaces[i].link_count = 0;
    }

    ecs_vec_set_count_t(NULL, &index->links, int32_t, first);
    int32_t *links = ecs_vec_first_t(&index->links, int32_t);

    for (i = 0; i < portal_count; i ++) {
        if (portals[i].link >= 0) {
            continue;
        }

        box_portal_space_t *front = &spaces[portals[i].front];
        box_portal_space_t *back = &spaces[portals[i].back];

        links[front->link_first + front->link_count ++] = i;
        links[back->link_first + back->link_count ++] = i;
    }
}

/** Add the occluders of the world.
 *
 * @param world The world
 * @param index The index
 */
static void box_portal_index_occluders(
    ecs_world_t *world,
    box_portal_index_t *index)
{
    ecs_iter_t it = ecs_query_iter(world, index->occluder_query);

    while (ecs_query_next(&it)) {
        const VisOccluder *occluders = ecs_field(&it, VisOccluder, 0);
        int32_t i;

        for (i = 0; i < it.count; i ++) {
            const VisOccluder *src = &occluders[i];
            box_portal_occluder_t o;
            mat4 frame;

            ecs_os_memset_t(&o, 0, box_portal_occluder_t);
            box_portal_frame(world, index, it.entities[i], frame);
            glm_mat4_mulv3(frame, ECS_CONST_CAST(float*, src->normal), 0.0f, o.normal);

            if (glm_vec3_norm(o.normal) < 1e-6f || src->size[0] <= 0 || src->size[1] <= 0) {
                continue;
            }

            glm_vec3_normalize(o.normal);
            o.entity = it.entities[i];
            o.scene = box_portal_scene_of(world, it.entities[i]);
            o.mover = box_portal_mover_slot(world, index, it.entities[i]);
            glm_vec3_copy(frame[3], o.center);
            glm_vec2_copy(ECS_CONST_CAST(float*, src->size), o.size);
            o.auto_orient_y = src->auto_orient_y;
            o.space = box_portal_space_owned(world, index, it.entities[i], o.center);

            if (o.space < 0) {
                o.space = box_portal_index_space_at(index, o.scene, o.center);
            }

            *ecs_vec_append_t(NULL, &index->occluders, box_portal_occluder_t) = o;
        }
    }
}

/** Build the index from the components of the world.
 *
 * @param world The world
 * @param index The index
 */
static void box_portal_index_build(
    ecs_world_t *world,
    box_portal_index_t *index)
{
    ecs_vec_clear(&index->spaces);
    ecs_vec_clear(&index->points);
    ecs_vec_clear(&index->boxes);
    ecs_vec_clear(&index->portals);
    ecs_vec_clear(&index->links);
    ecs_vec_clear(&index->occluders);
    ecs_vec_clear(&index->movers);
    ecs_map_clear(&index->frames);

    box_portal_index_spaces(world, index);
    box_portal_index_tree(index);
    box_portal_index_portals(world, index);
    box_portal_index_pair(world, index);
    box_portal_index_links(index);
    box_portal_index_warps(world, index);
    box_portal_index_occluders(world, index);
    box_portal_movers_rest(index);
    box_portal_owners_index(index);

    index->dirty = false;
    index->builds ++;
}

const box_portal_index_t* box_portal_index(
    ecs_world_t *world)
{
    const PortalIndex *singleton = ecs_id(PortalIndex)
        ? ecs_singleton_get(world, PortalIndex)
        : NULL;
    box_portal_index_t *result = singleton ? singleton->index : NULL;

    if (result && result->dirty) {
        box_portal_index_build(world, result);
    }

    if (result && ecs_vec_count(&result->movers)) {
        box_portal_movers_place(world, result);
    }

    return result;
}

bool box_portal_index_has(
    const box_portal_index_t *index,
    ecs_entity_t scene)
{
    const box_portal_space_t *spaces = ecs_vec_first_t(&index->spaces, box_portal_space_t);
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
static bool box_portal_index_holds(
    const box_portal_index_t *index,
    int32_t space,
    ecs_entity_t scene,
    const float *p)
{
    const box_portal_space_t *a = ecs_vec_get_t(&index->spaces, box_portal_space_t, space);
    bool inside = false;
    int32_t k;
    vec3 at;

    if (box_portal_mover_to_rest(index, space, p, at)) {
        a = ecs_vec_get_t(&index->rest_spaces, box_portal_space_t, space);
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
typedef struct box_portal_space_find_t {
    const box_portal_index_t *index; /**< The index */
    ecs_entity_t scene;              /**< Scene of the point */
    const float *p;                  /**< The point */
    int32_t result;                  /**< Lowest space found that holds it, 0 for none */
} box_portal_space_find_t;

/** Keep the space of a box when it holds the point and is lower than the one found.
 *
 * @param space Index of the space
 * @param find The lookup
 */
static void box_portal_index_space_test(
    int32_t space,
    box_portal_space_find_t *find)
{
    if ((!find->result || space < find->result) &&
        box_portal_index_holds(find->index, space, find->scene, find->p))
    {
        find->result = space;
    }
}

/** Test the space of a box of the tree that holds the point.
 *
 * @param item Index of the box
 * @param ctx The box_portal_space_find_t
 * @return true, to visit every box that holds the point
 */
static bool box_portal_index_space_visit(
    int32_t item,
    void *ctx)
{
    box_portal_space_find_t *find = ctx;
    const box_portal_box_t *b = ecs_vec_get_t(&find->index->boxes, box_portal_box_t, item);

    box_portal_index_space_test(b->space, find);

    return true;
}

int32_t box_portal_index_space_at(
    const box_portal_index_t *index,
    ecs_entity_t scene,
    const float *p)
{
    const int32_t *carried = ecs_vec_first_t(&index->carried, int32_t);
    box_portal_space_find_t find = { .index = index, .scene = scene, .p = p, .result = 0 };
    int32_t i;

    box_bvh_overlap(&index->tree, p, p, box_portal_index_space_visit, &find);

    for (i = 0; i < ecs_vec_count(&index->carried); i ++) {
        box_portal_index_space_test(carried[i], &find);
    }

    return find.result;
}

int32_t box_portal_index_space_kept(
    const box_portal_index_t *index,
    ecs_entity_t scene,
    const float *p,
    int32_t current)
{
    bool known = current >= 0 && current < ecs_vec_count(&index->spaces);
    bool keep = known && current > 0 && box_portal_index_holds(index, current, scene, p);
    int32_t result = keep ? current : box_portal_index_space_at(index, scene, p);

    if (known && ecs_vec_get_t(&index->spaces, box_portal_space_t, result)->closed) {
        result = current;
    }

    return result;
}

int32_t box_portal_index_space(
    const box_portal_index_t *index,
    ecs_entity_t space)
{
    const uint64_t *slot = space ? ecs_map_get(&index->slots, space) : NULL;
    const box_portal_space_t *a = slot
        ? ecs_vec_get_t(&index->spaces, box_portal_space_t, (int32_t)*slot)
        : NULL;
    int32_t result = space ? -1 : 0;

    if (a && a->entity == space) {
        result = (int32_t)*slot;
    }

    return result;
}

/** Find the space a point passes into when it moves past a portal of its space.
 *
 * @param portal The portal
 * @param scene Scene of the point
 * @param space Space of the point, a side of the portal
 * @param from Where the point was
 * @param to Where it is now
 * @param t Receives where along the segment it passed the portal, 0 at from and 1 at to
 * @return The space on the other side when the point passed the open portal from the side of
 * its space, -1 when it did not
 */
static int32_t box_portal_index_crossed(
    const box_portal_portal_t *portal,
    ecs_entity_t scene,
    int32_t space,
    const float *from,
    const float *to,
    float *t)
{
    float d0 = glm_vec3_dot(ECS_CONST_CAST(float*, portal->normal), ECS_CONST_CAST(float*, from));
    float d1 = glm_vec3_dot(ECS_CONST_CAST(float*, portal->normal), ECS_CONST_CAST(float*, to));
    int32_t result = -1;

    d0 += portal->d;
    d1 += portal->d;

    bool forward = space == portal->front && d0 < 0 && d1 >= 0;
    bool backward = space == portal->back && d0 >= 0 && d1 < 0;

    if (portal->scene == scene && portal->open > BOX_PORTAL_SHUT && (forward || backward)) {
        vec3 hit, offset;

        *t = d0 / (d0 - d1);
        glm_vec3_lerp(ECS_CONST_CAST(float*, from), ECS_CONST_CAST(float*, to), *t, hit);
        glm_vec3_sub(hit, ECS_CONST_CAST(float*, portal->center), offset);

        if (fabsf(glm_vec3_dot(offset, ECS_CONST_CAST(float*, portal->right))) <=
            portal->width * 0.5f &&
            fabsf(glm_vec3_dot(offset, ECS_CONST_CAST(float*, portal->up))) <=
            portal->height * 0.5f)
        {
            result = forward ? portal->back : portal->front;
        }
    }

    return result;
}

int32_t box_portal_index_space_walk(
    const box_portal_index_t *index,
    ecs_entity_t scene,
    const float *from,
    const float *to,
    int32_t current)
{
    const box_portal_portal_t *portals = ecs_vec_first_t(&index->portals, box_portal_portal_t);
    const int32_t *links = ecs_vec_first_t(&index->links, int32_t);
    int32_t i, step, result = current;
    vec3 at;

    glm_vec3_copy(ECS_CONST_CAST(float*, from), at);

    for (step = 0; step < BOX_PORTAL_WALK_MAX; step ++) {
        const box_portal_space_t *a = result >= 0 && result < ecs_vec_count(&index->spaces)
            ? ecs_vec_get_t(&index->spaces, box_portal_space_t, result)
            : NULL;
        int32_t next = -1;
        float nearest = 2.0f;

        for (i = 0; a && i < a->link_count; i ++) {
            float t = 2.0f;
            int32_t other = box_portal_index_crossed(&portals[links[a->link_first + i]], scene,
                result, at, to, &t);

            if (other >= 0 && t < nearest) {
                next = other;
                nearest = t;
            }
        }

        if (next < 0) {
            break;
        }

        glm_vec3_lerp(at, ECS_CONST_CAST(float*, to), nearest, at);
        result = next;
    }

    return result;
}

int32_t box_portal_index_space_follow(
    const box_portal_index_t *index,
    ecs_entity_t scene,
    const float *from,
    const float *to,
    int32_t current)
{
    return box_portal_index_space_kept(index, scene, to,
        box_portal_index_space_walk(index, scene, from, to, current));
}

int32_t box_portal_index_portal(
    const box_portal_index_t *index,
    ecs_entity_t portal)
{
    const box_portal_portal_t *portals = ecs_vec_first_t(&index->portals, box_portal_portal_t);
    int32_t i, count = ecs_vec_count(&index->portals), result = -1;

    for (i = 0; i < count && result < 0; i ++) {
        if (portals[i].entity == portal) {
            result = i;
        }
    }

    return result;
}

ecs_entity_t box_portal_space_at(
    ecs_world_t *world,
    ecs_entity_t scene,
    const float *p)
{
    const box_portal_index_t *index = box_portal_index(world);
    ecs_entity_t result = 0;

    if (index) {
        int32_t space = box_portal_index_space_at(index, scene, p);
        result = ecs_vec_get_t(&index->spaces, box_portal_space_t, space)->entity;
    }

    return result;
}

/** Mark the index changed when a space, a portal or an occluder is set or removed.
 *
 * @param it The observer iterator
 */
static void BoxPortalIndexChanged(
    ecs_iter_t *it)
{
    box_portal_index_ref_t *ref = it->ctx;
    ref->index->dirty = true;
}

/** Check whether two values of a VisPortal place the same opening: whether they differ at most
 * in their open state, which the index updates in place.
 *
 * @param a A value
 * @param b The other value
 * @return Whether they place the same opening
 */
static bool box_portal_same_opening(
    const VisPortal *a,
    const VisPortal *b)
{
    return a->kind == b->kind &&
        a->size[0] == b->size[0] &&
        a->size[1] == b->size[1] &&
        a->normal[0] == b->normal[0] &&
        a->normal[1] == b->normal[1] &&
        a->normal[2] == b->normal[2] &&
        a->pass_through == b->pass_through &&
        a->double_side == b->double_side &&
        a->sky_only == b->sky_only &&
        a->front == b->front &&
        a->back == b->back &&
        a->link == b->link;
}

/** Update the open state of the portals of the index when a VisPortal is set, and mark the
 * index changed when one was removed or now places a different opening.
 *
 * @param it The observer iterator
 */
static void BoxPortalIndexPortalChanged(
    ecs_iter_t *it)
{
    box_portal_index_ref_t *ref = it->ctx;
    box_portal_index_t *index = ref->index;
    const VisPortal *portals = ecs_field(it, VisPortal, 0);
    int32_t i;

    for (i = 0; i < it->count && !index->dirty; i ++) {
        int32_t at = it->event == EcsOnSet
            ? box_portal_index_portal(index, it->entities[i])
            : -1;
        box_portal_portal_t *p = at >= 0
            ? ecs_vec_get_t(&index->portals, box_portal_portal_t, at)
            : NULL;

        if (p && box_portal_same_opening(&p->source, &portals[i])) {
            p->open = box_portal_index_open(index, p, portals[i].open);
            p->slide = portals[i].slide;
            p->source = portals[i];
        } else {
            index->dirty = true;
        }
    }
}

/** Shut or open every warp by the spaces on its two ends again, as no space lists warps.
 *
 * @param index The index
 */
static void box_portal_index_warps_open(
    box_portal_index_t *index)
{
    box_portal_portal_t *portals = ecs_vec_first_t(&index->portals, box_portal_portal_t);
    int32_t i, count = ecs_vec_count(&index->portals);

    for (i = 0; i < count; i ++) {
        if (portals[i].link >= 0) {
            portals[i].open = box_portal_index_open(index, &portals[i], portals[i].source.open);
        }
    }
}

/** Shut or open the portals of a space in place when its SpaceStatus turns Loaded or stops being
 * Loaded. Its progress changes nothing here.
 *
 * @param it The observer iterator
 */
static void BoxPortalIndexStatusChanged(
    ecs_iter_t *it)
{
    box_portal_index_ref_t *ref = it->ctx;
    box_portal_index_t *index = ref->index;
    const SpaceStatus *statuses = ecs_field(it, SpaceStatus, 0);
    int32_t i, k;

    for (i = 0; i < it->count && !index->dirty; i ++) {
        int32_t at = box_portal_index_space(index, it->entities[i]);
        box_portal_space_t *a = at > 0
            ? ecs_vec_get_t(&index->spaces, box_portal_space_t, at)
            : NULL;
        bool closed = statuses[i].state != SpaceStateLoaded;

        if (!a || a->closed == closed) {
            continue;
        }

        a->closed = closed;

        for (k = 0; k < a->link_count; k ++) {
            int32_t portal = *ecs_vec_get_t(&index->links, int32_t, a->link_first + k);
            box_portal_portal_t *p = ecs_vec_get_t(&index->portals, box_portal_portal_t,
                portal);
            p->open = box_portal_index_open(index, p, p->source.open);
        }

        box_portal_index_warps_open(index);
    }
}

void box_portal_index_seen(
    const box_portal_index_t *index,
    const box_portal_vis_t *vis)
{
    box_portal_index_t *writable = ECS_CONST_CAST(box_portal_index_t*, index);
    const box_portal_space_t *spaces = ecs_vec_first_t(&index->spaces, box_portal_space_t);
    int32_t i, count = ecs_vec_count(&vis->entries);

    for (i = 0; i < count; i ++) {
        const box_portal_entry_t *e = ecs_vec_get_t(&vis->entries, box_portal_entry_t, i);

        if (spaces[e->space].entity) {
            ecs_map_ensure(&writable->seen, spaces[e->space].entity);
        }
    }

    count = ecs_vec_count(&vis->wanted);
    for (i = 0; i < count; i ++) {
        int32_t space = *ecs_vec_get_t(&vis->wanted, int32_t, i);
        ecs_map_ensure(&writable->seen, spaces[space].entity);
    }
}

/** Mark the index changed when an entity whose world transform placed part of it moved, or an
 * space, portal or occluder got its transform.
 *
 * @param world The world
 * @param entities The entities whose static transform changed
 * @param count Number of entities
 * @param ctx The box_portal_index_ref_t
 */
static void box_portal_index_moved(
    ecs_world_t *world,
    const ecs_entity_t *entities,
    int32_t count,
    void *ctx)
{
    box_portal_index_ref_t *ref = ctx;
    box_portal_index_t *index = ref->index;
    int32_t i;

    for (i = 0; i < count && !index->dirty; i ++) {
        ecs_entity_t e = entities[i];

        if (ecs_map_get(&index->frames, e)) {
            index->dirty = true;
        } else if (ecs_is_alive(world, e) &&
            (ecs_has(world, e, VisSpace) || ecs_has(world, e, VisPortal) ||
                ecs_has(world, e, VisOccluder)))
        {
            index->dirty = true;
        }
    }
}

void box_portal_index_import(
    ecs_world_t *world)
{
    box_portal_index_t *index = ecs_os_calloc_t(box_portal_index_t);
    box_portal_index_ref_t *ref = ecs_os_calloc_t(box_portal_index_ref_t);
    const char *names[3] = { "SpaceChanged", "PortalChanged", "OccluderChanged" };
    ecs_id_t ids[3];
    int32_t i;

    ecs_vec_init_t(NULL, &index->spaces, box_portal_space_t, 0);
    ecs_vec_init_t(NULL, &index->points, vec2, 0);
    ecs_vec_init_t(NULL, &index->boxes, box_portal_box_t, 0);
    ecs_vec_init_t(NULL, &index->portals, box_portal_portal_t, 0);
    ecs_vec_init_t(NULL, &index->links, int32_t, 0);
    ecs_vec_init_t(NULL, &index->occluders, box_portal_occluder_t, 0);
    ecs_vec_init_t(NULL, &index->movers, box_portal_mover_t, 0);
    ecs_vec_init_t(NULL, &index->rest_spaces, box_portal_space_t, 0);
    ecs_vec_init_t(NULL, &index->rest_boxes, box_portal_box_t, 0);
    ecs_vec_init_t(NULL, &index->rest_portals, box_portal_portal_t, 0);
    ecs_vec_init_t(NULL, &index->rest_occluders, box_portal_occluder_t, 0);
    ecs_map_init(&index->frames, NULL);
    ecs_map_init(&index->owners, NULL);
    ecs_map_init(&index->frozen, NULL);
    ecs_map_init(&index->slots, NULL);
    ecs_map_init(&index->seen, NULL);
    ecs_vec_init_t(NULL, &index->free_slots, int32_t, 0);
    ecs_vec_init_t(NULL, &index->carried, int32_t, 0);
    box_bvh_init(&index->tree);
    index->slot_count = 1;
    index->dirty = true;
    ref->index = index;
    ref->refs = 5;
    ids[0] = ecs_id(VisSpace);
    ids[1] = ecs_id(VisPortal);
    ids[2] = ecs_id(VisOccluder);

    ECS_COMPONENT_DEFINE(world, PortalIndex);
    ecs_set_hooks(world, PortalIndex, { .ctor = flecs_default_ctor });
    ecs_singleton_set(world, PortalIndex, { .index = index });

    index->space_query = ecs_query(world, {
        .entity = ecs_entity(world, { .name = "Spaces" }),
        .terms = {{ .id = ecs_id(VisSpace), .inout = EcsIn }}
    });
    index->portal_query = ecs_query(world, {
        .entity = ecs_entity(world, { .name = "Portals" }),
        .terms = {{ .id = ecs_id(VisPortal), .inout = EcsIn }}
    });
    index->occluder_query = ecs_query(world, {
        .entity = ecs_entity(world, { .name = "Occluders" }),
        .terms = {{ .id = ecs_id(VisOccluder), .inout = EcsIn }}
    });

    for (i = 0; i < 3; i ++) {
        ecs_observer(world, {
            .entity = ecs_entity(world, { .name = names[i] }),
            .query.terms = {{ .id = ids[i] }},
            .events = { EcsOnSet, EcsOnRemove },
            .callback = ids[i] == ecs_id(VisPortal)
                ? BoxPortalIndexPortalChanged
                : BoxPortalIndexChanged,
            .ctx = ref,
            .ctx_free = box_portal_index_release
        });
    }

    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "SpaceStatusChanged" }),
        .query.terms = {
            { .id = ecs_id(SpaceStatus), .inout = EcsIn },
            { .id = ecs_id(VisSpace), .inout = EcsInOutFilter }
        },
        .events = { EcsOnSet },
        .callback = BoxPortalIndexStatusChanged,
        .ctx = ref,
        .ctx_free = box_portal_index_release
    });

    box_transform_on_moved(world, box_portal_index_moved, ref, box_portal_index_release);
}
