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
        ecs_vec_fini_t(NULL, &index->portals, box_portal_portal_t);
        ecs_vec_fini_t(NULL, &index->dormant, box_portal_portal_t);
        ecs_vec_fini_t(NULL, &index->links, int32_t);
        ecs_vec_fini_t(NULL, &index->occluders, box_portal_occluder_t);
        ecs_vec_fini_t(NULL, &index->rest_portals, box_portal_portal_t);
        ecs_vec_fini_t(NULL, &index->rest_occluders, box_portal_occluder_t);
        ecs_map_fini(&index->frames);
        ecs_map_fini(&index->seen);
        ecs_vec_fini_t(NULL, &index->space_links, box_portal_links_t);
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
    const box_space_t *spaces = ecs_vec_first_t(&index->space->spaces, box_space_t);

    return spaces[p->front].closed || spaces[p->back].closed ? 0.0f : open;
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
    int32_t result = box_space_index_of(index->space, named);
    vec3 probe;

    if (result < 0) {
        char *path = ecs_get_path(world, p->entity);
        ecs_warn("portal '%s' names a side that is not a space, probed it instead", path);
        ecs_os_free(path);
    }

    if (!named || result < 0) {
        glm_vec3_copy(ECS_CONST_CAST(float*, p->center), probe);
        glm_vec3_muladds(ECS_CONST_CAST(float*, p->normal), side * BOX_PORTAL_PROBE, probe);
        result = box_space_index_at(index->space, p->scene, probe);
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

/** Add the portals of the world with the spaces on their two sides. A portal with the same
 * space on both sides is skipped, with a warning unless it names that space as its back: that
 * is a dormant warp end, which becomes a warp once a portal links to it.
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
            box_space_frame(world, &index->frames, it.entities[i], frame);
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
            p.scene = box_space_scene_of(world, it.entities[i]);
            p.mover = box_space_mover_slot(world, index->space, it.entities[i]);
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
                if (!src->back) {
                    char *path = ecs_get_path(world, p.entity);
                    ecs_warn("portal '%s' has the same space on both sides, skipped", path);
                    ecs_os_free(path);
                } else {
                    *ecs_vec_append_t(NULL, &index->dormant, box_portal_portal_t) = p;
                }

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
    const box_portal_portal_t *portals = ecs_vec_first_t(&index->portals, box_portal_portal_t);
    int32_t space_count = ecs_vec_count(&index->space->spaces);
    int32_t portal_count = ecs_vec_count(&index->portals);
    int32_t i, first = 0;

    ecs_vec_set_count_t(NULL, &index->space_links, box_portal_links_t, space_count);
    box_portal_links_t *spaces = ecs_vec_first_t(&index->space_links, box_portal_links_t);
    ecs_os_memset_n(spaces, 0, box_portal_links_t, space_count);

    for (i = 0; i < portal_count; i ++) {
        if (portals[i].link < 0) {
            spaces[portals[i].front].count ++;
            spaces[portals[i].back].count ++;
        }
    }

    for (i = 0; i < space_count; i ++) {
        spaces[i].first = first;
        first += spaces[i].count;
        spaces[i].count = 0;
    }

    ecs_vec_set_count_t(NULL, &index->links, int32_t, first);
    int32_t *links = ecs_vec_first_t(&index->links, int32_t);

    for (i = 0; i < portal_count; i ++) {
        if (portals[i].link < 0) {
            box_portal_links_t *front = &spaces[portals[i].front];
            box_portal_links_t *back = &spaces[portals[i].back];

            links[front->first + front->count ++] = i;
            links[back->first + back->count ++] = i;
        }
    }
}

box_portal_links_t box_portal_space_links(
    const box_portal_index_t *index,
    int32_t space)
{
    box_portal_links_t result = { 0, 0 };

    if (space >= 0 && space < ecs_vec_count(&index->space_links)) {
        result = *ecs_vec_get_t(&index->space_links, box_portal_links_t, space);
    }

    return result;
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
            box_space_frame(world, &index->frames, it.entities[i], frame);
            glm_mat4_mulv3(frame, ECS_CONST_CAST(float*, src->normal), 0.0f, o.normal);

            if (glm_vec3_norm(o.normal) < 1e-6f || src->size[0] <= 0 || src->size[1] <= 0) {
                continue;
            }

            glm_vec3_normalize(o.normal);
            o.entity = it.entities[i];
            o.scene = box_space_scene_of(world, it.entities[i]);
            o.mover = box_space_mover_slot(world, index->space, it.entities[i]);
            glm_vec3_copy(frame[3], o.center);
            glm_vec2_copy(ECS_CONST_CAST(float*, src->size), o.size);
            o.auto_orient_y = src->auto_orient_y;
            o.space = box_portal_space_owned(world, index, it.entities[i], o.center);

            if (o.space < 0) {
                o.space = box_space_index_at(index->space, o.scene, o.center);
            }

            *ecs_vec_append_t(NULL, &index->occluders, box_portal_occluder_t) = o;
        }
    }
}

/** Build the index again from the portals and occluders of the world, between the spaces of the
 * space index, which is built.
 *
 * @param world The world
 * @param index The index
 */
static void box_portal_index_build(
    ecs_world_t *world,
    box_portal_index_t *index)
{
    ecs_vec_clear(&index->portals);
    ecs_vec_clear(&index->dormant);
    ecs_vec_clear(&index->links);
    ecs_vec_clear(&index->occluders);
    ecs_map_clear(&index->frames);

    box_portal_index_portals(world, index);
    box_portal_index_pair(world, index);
    box_portal_index_links(index);
    box_portal_index_warps(world, index);
    box_portal_index_occluders(world, index);
    box_portal_movers_rest(index);
    box_portal_owners_index(index);

    index->dirty = false;
    index->builds ++;
    index->space_builds = index->space->builds;
    index->space_placements = index->space->placements;
    index->space_statuses = index->space->statuses;
}
/** Shut or open every portal again by the spaces on its two sides, after a space turned Loaded
 * or stopped being Loaded (SpaceStatus).
 *
 * @param index The index
 */
static void box_portal_index_reopen(
    box_portal_index_t *index)
{
    box_portal_portal_t *portals = ecs_vec_first_t(&index->portals, box_portal_portal_t);
    int32_t i, count = ecs_vec_count(&index->portals);

    for (i = 0; i < count; i ++) {
        portals[i].open = box_portal_index_open(index, &portals[i], portals[i].source.open);
    }
}
const box_portal_index_t* box_portal_index(
    ecs_world_t *world)
{
    const PortalIndex *singleton = ecs_id(PortalIndex)
        ? ecs_singleton_get(world, PortalIndex)
        : NULL;
    box_portal_index_t *result = singleton ? singleton->index : NULL;
    box_space_index_t *space = result ? box_space_index(world) : NULL;

    if (result && result->dirty && space->builds == result->space_builds) {
        space->dirty = true;
        space = box_space_index(world);
    }

    if (result) {
        result->space = space;
    }

    if (result && (result->dirty || result->space_builds != space->builds)) {
        box_portal_index_build(world, result);
    }

    if (result && result->space_placements != space->placements) {
        box_portal_movers_place(world, result);
        result->space_placements = space->placements;
    }

    if (result && result->space_statuses != space->statuses) {
        box_portal_index_reopen(result);
        result->space_statuses = space->statuses;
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
        box_portal_links_t a = box_portal_space_links(index, result);
        int32_t next = -1;
        float nearest = 2.0f;

        for (i = 0; i < a.count; i ++) {
            float t = 2.0f;
            int32_t other = box_portal_index_crossed(&portals[links[a.first + i]], scene,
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
    return box_space_index_kept(index->space, scene, to,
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

void box_portal_index_seen(
    const box_portal_index_t *index,
    const box_portal_vis_t *vis)
{
    box_portal_index_t *writable = ECS_CONST_CAST(box_portal_index_t*, index);
    const box_space_t *spaces = ecs_vec_first_t(&index->space->spaces, box_space_t);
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
            (ecs_has(world, e, VisPortal) || ecs_has(world, e, VisOccluder)))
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
    const char *names[2] = { "PortalChanged", "OccluderChanged" };
    ecs_id_t ids[2];
    int32_t i;

    ecs_vec_init_t(NULL, &index->portals, box_portal_portal_t, 0);
    ecs_vec_init_t(NULL, &index->dormant, box_portal_portal_t, 0);
    ecs_vec_init_t(NULL, &index->links, int32_t, 0);
    ecs_vec_init_t(NULL, &index->occluders, box_portal_occluder_t, 0);
    ecs_vec_init_t(NULL, &index->rest_portals, box_portal_portal_t, 0);
    ecs_vec_init_t(NULL, &index->rest_occluders, box_portal_occluder_t, 0);
    ecs_map_init(&index->frames, NULL);
    ecs_map_init(&index->frozen, NULL);
    ecs_map_init(&index->seen, NULL);
    ecs_vec_init_t(NULL, &index->space_links, box_portal_links_t, 0);
    index->dirty = true;
    ref->index = index;
    ref->refs = 3;
    ids[0] = ecs_id(VisPortal);
    ids[1] = ecs_id(VisOccluder);

    ECS_COMPONENT_DEFINE(world, PortalIndex);
    ecs_set_hooks(world, PortalIndex, { .ctor = flecs_default_ctor });
    ecs_singleton_set(world, PortalIndex, { .index = index });

    index->portal_query = ecs_query(world, {
        .entity = ecs_entity(world, { .name = "Portals" }),
        .terms = {{ .id = ecs_id(VisPortal), .inout = EcsIn }}
    });
    index->occluder_query = ecs_query(world, {
        .entity = ecs_entity(world, { .name = "Occluders" }),
        .terms = {{ .id = ecs_id(VisOccluder), .inout = EcsIn }}
    });

    for (i = 0; i < 2; i ++) {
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

    box_transform_on_moved(world, box_portal_index_moved, ref, box_portal_index_release);
}
