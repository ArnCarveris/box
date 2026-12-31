/**
 * @file portal/index.c
 * @brief Builds the sectors, portals and occluders of a world from their components, in world
 * space, and answers which sector holds a point, through a tree over the boxes of the sectors.
 * Every sector keeps its slot, its index in the sectors, across builds (portal.h).
 *
 * The first query after a Sector, Portal or Occluder was added, changed or removed, or a static
 * transform that placed one moved, builds the index again; what a mover carries is only placed
 * where the mover is (portal/mover.c).
 *
 * A PortalCover updates its portal in place, so doors that move do not build the index again; nor
 * does a component of a portal set to the value it had.
 */

#include "portal.h"
#include <float.h>
#include <math.h>
#include <stdlib.h>

/** Distance from the center of a portal at which the sectors on its two sides are probed */
#define BOX_PORTAL_PROBE (0.25f)

ECS_COMPONENT_DECLARE(PortalIndex);

/** What the observers and the transform callback of the index share */
typedef struct box_portal_index_ref_t {
    box_portal_index_t *index; /**< The index */
    int32_t refs;              /**< Observers and callbacks that hold it */
} box_portal_index_ref_t;

/** An observer of the index */
typedef struct box_portal_watched_t {
    const char *name;           /**< Name of the observer */
    ecs_id_t id;                /**< What it watches */
    ecs_iter_action_t callback; /**< What it does */
    ecs_entity_t event;         /**< Its event beside OnRemove */
} box_portal_watched_t;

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
        ecs_vec_fini_t(NULL, &index->skipped, box_portal_portal_t);
        ecs_vec_fini_t(NULL, &index->links, int32_t);
        ecs_vec_fini_t(NULL, &index->occluders, box_portal_occluder_t);
        ecs_vec_fini_t(NULL, &index->rest_portals, box_portal_portal_t);
        ecs_vec_fini_t(NULL, &index->rest_occluders, box_portal_occluder_t);
        ecs_map_fini(&index->frames);
        ecs_map_fini(&index->seen);
        ecs_vec_fini_t(NULL, &index->sector_links, box_portal_links_t);
        ecs_vec_fini_t(NULL, &index->warps, int32_t);
        ecs_vec_fini_t(NULL, &index->shared, box_portal_shared_t);
        ecs_vec_fini_t(NULL, &index->placed, bool);
        box_portal_freeze_fini(index);
        ecs_os_free(index);
        ecs_os_free(ref);
    }
}

/** Get how far open a portal counts: shut while a sector on one of its sides is not Loaded, so
 * no view, actor or light passes into a sector whose content is not there.
 *
 * @param index The index, its sectors built
 * @param p The portal, its sides found
 * @param open How far its cover is open
 * @return How far it counts as open
 */
static float box_portal_index_open(
    const box_portal_index_t *index,
    const box_portal_portal_t *p,
    float open)
{
    const box_sector_t *sectors = ecs_vec_first_t(&index->sector->sectors, box_sector_t);

    return sectors[p->front].closed || sectors[p->back].closed ? 0.0f : open;
}

/** Find the sector on one side of a portal: the sector its PortalSides names, else the sector that
 * holds the point BOX_PORTAL_PROBE from its center toward that side.
 *
 * @param world The world
 * @param index The index
 * @param p The portal
 * @param named Sector the PortalSides names for the side, 0 for none
 * @param side -1 for the front, 1 for the back
 * @return Index of the sector, 0 for the outdoors
 */
static int32_t box_portal_index_side(
    ecs_world_t *world,
    const box_portal_index_t *index,
    const box_portal_portal_t *p,
    ecs_entity_t named,
    float side)
{
    int32_t result = box_sector_index_of(index->sector, named);
    vec3 probe;

    if (result < 0) {
        char *path = ecs_get_path(world, p->entity);
        ecs_warn("portal '%s' names a side that is not a sector, probed it instead", path);
        ecs_os_free(path);
    }

    if (!named || result < 0) {
        glm_vec3_copy(ECS_CONST_CAST(float*, p->center), probe);
        glm_vec3_muladds(ECS_CONST_CAST(float*, p->normal), side * BOX_PORTAL_PROBE, probe);
        result = box_sector_index_at(index->sector, p->scene, probe);
    }

    return result;
}

/** Check whether a PortalLink of the world links to a portal.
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
        const PortalLink *links = ecs_field(&it, PortalLink, 3);
        int32_t i;

        for (i = 0; i < it.count && !result; i ++) {
            result = links[i].portal == portal;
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

/** Pair the ends of the warps (PortalLink): an end whose link is not set links back to the
 * portal that links to it. The back of a warp becomes the front of its link, the sector it leads
 * to, so the warp is shut while that sector is not Loaded.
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
        ecs_entity_t named = portals[i].other;
        int32_t j = named ? box_portal_index_find(index, named) : -1;

        if (!named) {
            continue;
        } else if (j < 0 || j == i || portals[j].scene != portals[i].scene) {
            box_portal_index_bad_link(world, portals[i].entity,
                "links to no other portal of its scene");
        } else if (portals[j].other && portals[j].other != portals[i].entity) {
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
            p->open = box_portal_index_open(index, p, p->cover);
        }
    }
}

/** Add the portals of the world with the sectors on their two sides. A portal with the same
 * sector on both sides is no opening and only owns what stands in it, for that sector.
 *
 * It warns unless it names that sector as its back: that is a dormant warp end, which becomes a
 * warp once a portal links to it.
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
        const AreaRect *rects = ecs_field(&it, AreaRect, 1);
        const PortalSides *sides = ecs_field(&it, PortalSides, 2);
        const PortalLink *links = ecs_field(&it, PortalLink, 3);
        const PortalCover *covers = ecs_field(&it, PortalCover, 4);
        bool pass_through = ecs_table_has_id(ecs_get_world(world), it.table, PortalPassThrough);
        bool sky_only = ecs_table_has_id(ecs_get_world(world), it.table, PortalSkyOnly);
        bool glazed = ecs_table_has_id(ecs_get_world(world), it.table, ecs_id(PortalGlass));
        int32_t i, k;

        for (i = 0; i < it.count; i ++) {
            const AreaRect *src = &rects[i];
            box_portal_portal_t p;
            vec3 x_axis = {1, 0, 0}, y_axis = {0, 1, 0};
            mat4 frame;

            ecs_os_memset_t(&p, 0, box_portal_portal_t);
            p.entity = it.entities[i];
            p.scene = box_view_scene_of(world, it.entities[i]);
            p.mover = box_sector_mover_slot(world, index->sector, it.entities[i]);
            box_sector_frame(world, &index->frames, it.entities[i], frame);
            glm_vec3_copy(frame[3], p.center);
            box_sector_mover_frame(index->sector, p.mover, frame);
            glm_mat4_mulv3(frame, ECS_CONST_CAST(float*, src->normal), 0.0f, p.normal);

            if (glm_vec3_norm(p.normal) < 1e-6f || src->size[0] <= 0 || src->size[1] <= 0) {
                glm_vec3_zero(p.normal);
                p.front = box_portal_index_side(world, index, &p, sides[i].front, -1.0f);
                *ecs_vec_append_t(NULL, &index->skipped, box_portal_portal_t) = p;
                continue;
            }

            glm_vec3_normalize(p.normal);
            if (fabsf(p.normal[1]) > BOX_PORTAL_LEVEL) {
                glm_mat4_mulv3(frame, x_axis, 0.0f, p.right);
                glm_vec3_normalize(p.right);
                glm_vec3_cross(p.normal, p.right, p.up);
                glm_vec3_normalize(p.up);
            } else {
                glm_vec3_cross(y_axis, p.normal, p.right);
                glm_vec3_normalize(p.right);
                glm_vec3_copy(y_axis, p.up);
            }

            glm_vec3_copy(frame[3], p.center);
            p.d = -glm_vec3_dot(p.normal, p.center);
            p.width = src->size[0];
            p.height = src->size[1];
            p.slide = covers[i].slide;
            p.rect = *src;
            p.sides = sides[i];
            p.other = links[i].portal;
            p.cover = covers[i].open;
            p.sound = covers[i].sound;
            p.glazed = glazed;
            p.pass_through = pass_through;
            p.sky_only = sky_only;
            glm_vec3_fill(p.min, FLT_MAX);
            glm_vec3_fill(p.max, -FLT_MAX);

            for (k = 0; k < 4; k ++) {
                glm_vec3_copy(p.center, p.verts[k]);
                glm_vec3_muladds(p.right, corners[k][0] * p.width * 0.5f, p.verts[k]);
                glm_vec3_muladds(p.up, corners[k][1] * p.height * 0.5f, p.verts[k]);
                glm_vec3_minv(p.min, p.verts[k], p.min);
                glm_vec3_maxv(p.max, p.verts[k], p.max);
            }

            if (p.mover >= 0) {
                box_portal_portal_t rest = p;
                const box_sector_mover_t *m = ecs_vec_get_t(&index->sector->movers,
                    box_sector_mover_t, p.mover);
                box_portal_mover_portal(ECS_CONST_CAST(vec4*, m->delta), &rest, &p);
            }

            p.front = box_portal_index_side(world, index, &p, sides[i].front, -1.0f);
            p.back = box_portal_index_side(world, index, &p, sides[i].back, 1.0f);
            p.open = box_portal_index_open(index, &p, p.cover);
            p.link = -1;

            if (p.front == p.back && !p.other &&
                !box_portal_index_link_target(world, index, p.entity))
            {
                if (!p.sides.back) {
                    char *path = ecs_get_path(world, p.entity);
                    ecs_warn("portal '%s' has the same sector on both sides, skipped", path);
                    ecs_os_free(path);
                }

                *ecs_vec_append_t(NULL, &index->skipped, box_portal_portal_t) = p;
                continue;
            }

            *ecs_vec_append_t(NULL, &index->portals, box_portal_portal_t) = p;
        }
    }
}

/** List the portals of every sector: each portal is listed by the two sectors on its sides. A
 * warp is listed by none, but in the warps of the index.
 *
 * @param index The index
 */
static void box_portal_index_links(
    box_portal_index_t *index)
{
    const box_portal_portal_t *portals = ecs_vec_first_t(&index->portals, box_portal_portal_t);
    int32_t sector_count = ecs_vec_count(&index->sector->sectors);
    int32_t portal_count = ecs_vec_count(&index->portals);
    int32_t i, first = 0;

    ecs_vec_set_count_t(NULL, &index->sector_links, box_portal_links_t, sector_count);
    box_portal_links_t *sectors = ecs_vec_first_t(&index->sector_links, box_portal_links_t);
    ecs_os_memset_n(sectors, 0, box_portal_links_t, sector_count);
    ecs_vec_clear(&index->warps);

    for (i = 0; i < portal_count; i ++) {
        if (portals[i].link < 0) {
            sectors[portals[i].front].count ++;
            sectors[portals[i].back].count ++;
        } else {
            *ecs_vec_append_t(NULL, &index->warps, int32_t) = i;
        }
    }

    for (i = 0; i < sector_count; i ++) {
        sectors[i].first = first;
        first += sectors[i].count;
        sectors[i].count = 0;
    }

    ecs_vec_set_count_t(NULL, &index->links, int32_t, first);
    int32_t *links = ecs_vec_first_t(&index->links, int32_t);

    for (i = 0; i < portal_count; i ++) {
        if (portals[i].link < 0) {
            box_portal_links_t *front = &sectors[portals[i].front];
            box_portal_links_t *back = &sectors[portals[i].back];

            links[front->first + front->count ++] = i;
            links[back->first + back->count ++] = i;
        }
    }
}

box_portal_links_t box_portal_sector_links(
    const box_portal_index_t *index,
    int32_t sector)
{
    box_portal_links_t result = { 0, 0 };

    if (sector >= 0 && sector < ecs_vec_count(&index->sector_links)) {
        result = *ecs_vec_get_t(&index->sector_links, box_portal_links_t, sector);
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
        const AreaRect *rects = ecs_field(&it, AreaRect, 1);
        bool face_viewer = ecs_table_has_id(ecs_get_world(world), it.table, OccluderFaceViewer);
        int32_t i;

        for (i = 0; i < it.count; i ++) {
            const AreaRect *src = &rects[i];
            box_portal_occluder_t o;
            mat4 frame;

            ecs_os_memset_t(&o, 0, box_portal_occluder_t);
            box_sector_frame(world, &index->frames, it.entities[i], frame);
            glm_mat4_mulv3(frame, ECS_CONST_CAST(float*, src->normal), 0.0f, o.normal);

            if (glm_vec3_norm(o.normal) < 1e-6f || src->size[0] <= 0 || src->size[1] <= 0) {
                continue;
            }

            glm_vec3_normalize(o.normal);
            o.entity = it.entities[i];
            o.scene = box_view_scene_of(world, it.entities[i]);
            o.mover = box_sector_mover_slot(world, index->sector, it.entities[i]);
            glm_vec3_copy(frame[3], o.center);
            glm_vec2_copy(ECS_CONST_CAST(float*, src->size), o.size);
            o.face_viewer = face_viewer;
            o.sector = box_portal_sector_owned(world, index, it.entities[i], o.center);

            if (o.sector < 0) {
                o.sector = box_sector_index_at(index->sector, o.scene, o.center);
            }

            *ecs_vec_append_t(NULL, &index->occluders, box_portal_occluder_t) = o;
        }
    }
}

/** Build the index again from the portals and occluders of the world, between the sectors of the
 * sector index, which is built.
 *
 * @param world The world
 * @param index The index
 */
static void box_portal_index_build(
    ecs_world_t *world,
    box_portal_index_t *index)
{
    ecs_vec_clear(&index->portals);
    ecs_vec_clear(&index->skipped);
    ecs_vec_clear(&index->links);
    ecs_vec_clear(&index->occluders);
    ecs_map_clear(&index->frames);

    box_portal_index_portals(world, index);
    box_portal_index_pair(world, index);
    box_portal_index_links(index);
    box_portal_places_index(index);
    box_portal_index_warps(world, index);
    box_portal_index_occluders(world, index);
    box_portal_movers_rest(index);
    box_portal_owners_index(index);

    index->dirty = false;
    index->builds ++;
    index->sector_builds = index->sector->builds;
    index->sector_placements = index->sector->placements;
    index->sector_statuses = index->sector->statuses;
}
/** Shut or open every portal again by the sectors on its two sides, after a sector turned Loaded
 * or stopped being Loaded (StreamingStatus).
 *
 * @param index The index
 */
static void box_portal_index_reopen(
    box_portal_index_t *index)
{
    box_portal_portal_t *portals = ecs_vec_first_t(&index->portals, box_portal_portal_t);
    int32_t i, count = ecs_vec_count(&index->portals);

    for (i = 0; i < count; i ++) {
        portals[i].open = box_portal_index_open(index, &portals[i], portals[i].cover);
    }
}
const box_portal_index_t* box_portal_index(
    ecs_world_t *world)
{
    const PortalIndex *singleton = ecs_id(PortalIndex)
        ? ecs_singleton_get(world, PortalIndex)
        : NULL;
    box_portal_index_t *result = singleton ? singleton->index : NULL;
    box_sector_index_t *sector = result ? box_sector_index(world) : NULL;

    if (result && result->dirty && sector->builds == result->sector_builds) {
        sector->dirty = true;
        sector = box_sector_index(world);
    }

    if (result) {
        result->sector = sector;
    }

    if (result && (result->dirty || result->sector_builds != sector->builds)) {
        box_portal_index_build(world, result);
    }

    if (result && result->sector_placements != sector->placements) {
        box_portal_movers_place(world, result);
        result->sector_placements = sector->placements;
    }

    if (result && result->sector_statuses != sector->statuses) {
        box_portal_index_reopen(result);
        result->sector_statuses = sector->statuses;
    }

    return result;
}
/** Find the sector a point passes into when it moves past a portal of its sector.
 *
 * @param portal The portal
 * @param scene Scene of the point
 * @param sector Sector of the point, a side of the portal
 * @param from Where the point was
 * @param to Where it is now
 * @param t Receives where along the segment it passed the portal, 0 at from and 1 at to
 * @return The sector on the other side when the point passed the open portal from the side of
 * its sector, -1 when it did not
 */
static int32_t box_portal_index_crossed(
    const box_portal_portal_t *portal,
    ecs_entity_t scene,
    int32_t sector,
    const float *from,
    const float *to,
    float *t)
{
    float d0 = glm_vec3_dot(ECS_CONST_CAST(float*, portal->normal), ECS_CONST_CAST(float*, from));
    float d1 = glm_vec3_dot(ECS_CONST_CAST(float*, portal->normal), ECS_CONST_CAST(float*, to));
    int32_t result = -1;

    d0 += portal->d;
    d1 += portal->d;

    bool forward = sector == portal->front && d0 < 0 && d1 >= 0;
    bool backward = sector == portal->back && d0 >= 0 && d1 < 0;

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

int32_t box_portal_index_sector_walk(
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
        box_portal_links_t a = box_portal_sector_links(index, result);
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

int32_t box_portal_index_sector_follow(
    const box_portal_index_t *index,
    ecs_entity_t scene,
    const float *from,
    const float *to,
    int32_t current)
{
    return box_sector_index_kept(index->sector, scene, to,
        box_portal_index_sector_walk(index, scene, from, to, current));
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

/** Mark the index changed when a sector, a portal or an occluder is set or removed.
 *
 * @param it The observer iterator
 */
static void BoxPortalIndexChanged(
    ecs_iter_t *it)
{
    box_portal_index_ref_t *ref = it->ctx;
    ref->index->dirty = true;
}

/** Mark the index changed when the rectangle, the sides or the link of a portal or an occluder was
 * removed or now differs from what the index was built from.
 *
 * @param it The observer iterator
 */
static void BoxPortalIndexOpeningChanged(
    ecs_iter_t *it)
{
    box_portal_index_ref_t *ref = it->ctx;
    box_portal_index_t *index = ref->index;
    bool portal = ecs_table_has_id(it->world, it->table, Portal);
    size_t size = ecs_field_size(it, 0);
    const char *values = ecs_field_w_size(it, size, 0);
    int32_t i;

    if (!portal && !ecs_table_has_id(it->world, it->table, Occluder)) {
        goto done;
    }

    for (i = 0; i < it->count && !index->dirty; i ++) {
        ecs_entity_t e = it->entities[i];
        int32_t at = portal && it->event == EcsOnSet ? box_portal_index_portal(index, e) : -1;
        const box_portal_portal_t *p = at >= 0
            ? ecs_vec_get_t(&index->portals, box_portal_portal_t, at)
            : NULL;
        const void *was = NULL;

        if (p && ecs_field_id(it, 0) == ecs_id(AreaRect)) {
            was = &p->rect;
        } else if (p && ecs_field_id(it, 0) == ecs_id(PortalSides)) {
            was = &p->sides;
        } else if (p) {
            was = &p->other;
        }

        if (!was || ecs_os_memcmp(was, values + size * (size_t)i, size)) {
            index->dirty = true;
        }
    }

done:
    return;
}

/** Open or shut a portal of the index as far as its cover, open when that was removed.
 *
 * @param it The observer iterator
 */
static void BoxPortalIndexCoverChanged(
    ecs_iter_t *it)
{
    box_portal_index_ref_t *ref = it->ctx;
    box_portal_index_t *index = ref->index;
    const PortalCover *covers = ecs_field(it, PortalCover, 0);
    int32_t i;

    for (i = 0; i < it->count && !index->dirty; i ++) {
        int32_t at = box_portal_index_portal(index, it->entities[i]);

        if (at >= 0) {
            box_portal_portal_t *p = ecs_vec_get_t(&index->portals, box_portal_portal_t, at);
            p->cover = it->event == EcsOnSet ? covers[i].open : 1.0f;
            p->slide = covers[i].slide;
            p->sound = covers[i].sound;
            p->open = box_portal_index_open(index, p, p->cover);
        }
    }
}

void box_portal_index_seen(
    const box_portal_index_t *index,
    const box_portal_vis_t *vis)
{
    box_portal_index_t *writable = ECS_CONST_CAST(box_portal_index_t*, index);
    const box_sector_t *sectors = ecs_vec_first_t(&index->sector->sectors, box_sector_t);
    int32_t i, count = ecs_vec_count(&vis->entries);

    for (i = 0; i < count; i ++) {
        const box_portal_entry_t *e = ecs_vec_get_t(&vis->entries, box_portal_entry_t, i);

        if (sectors[e->sector].entity) {
            ecs_map_ensure(&writable->seen, sectors[e->sector].entity);
        }
    }

    count = ecs_vec_count(&vis->wanted);
    for (i = 0; i < count; i ++) {
        int32_t sector = *ecs_vec_get_t(&vis->wanted, int32_t, i);
        ecs_map_ensure(&writable->seen, sectors[sector].entity);
    }
}

/** Mark the index changed when an entity whose world transform placed part of it moved, or a
 * sector, portal or occluder got its transform.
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
            (ecs_has_id(world, e, Portal) || ecs_has_id(world, e, Occluder)))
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
    const box_portal_watched_t watched[] = {
        { "PortalChanged", Portal, BoxPortalIndexChanged, EcsOnAdd },
        { "PassThroughChanged", PortalPassThrough, BoxPortalIndexChanged, EcsOnAdd },
        { "SkyOnlyChanged", PortalSkyOnly, BoxPortalIndexChanged, EcsOnAdd },
        { "GlassChanged", ecs_id(PortalGlass), BoxPortalIndexChanged, EcsOnAdd },
        { "OccluderChanged", Occluder, BoxPortalIndexChanged, EcsOnAdd },
        { "FaceViewerChanged", OccluderFaceViewer, BoxPortalIndexChanged, EcsOnAdd },
        { "RectChanged", ecs_id(AreaRect), BoxPortalIndexOpeningChanged, EcsOnSet },
        { "SidesChanged", ecs_id(PortalSides), BoxPortalIndexOpeningChanged, EcsOnSet },
        { "LinkChanged", ecs_id(PortalLink), BoxPortalIndexOpeningChanged, EcsOnSet },
        { "CoverChanged", ecs_id(PortalCover), BoxPortalIndexCoverChanged, EcsOnSet }
    };
    int32_t i, count = (int32_t)(sizeof(watched) / sizeof(watched[0]));

    ecs_vec_init_t(NULL, &index->portals, box_portal_portal_t, 0);
    ecs_vec_init_t(NULL, &index->skipped, box_portal_portal_t, 0);
    ecs_vec_init_t(NULL, &index->links, int32_t, 0);
    ecs_vec_init_t(NULL, &index->occluders, box_portal_occluder_t, 0);
    ecs_vec_init_t(NULL, &index->rest_portals, box_portal_portal_t, 0);
    ecs_vec_init_t(NULL, &index->rest_occluders, box_portal_occluder_t, 0);
    ecs_map_init(&index->frames, NULL);
    ecs_map_init(&index->frozen, NULL);
    ecs_map_init(&index->seen, NULL);
    ecs_vec_init_t(NULL, &index->sector_links, box_portal_links_t, 0);
    ecs_vec_init_t(NULL, &index->warps, int32_t, 0);
    ecs_vec_init_t(NULL, &index->shared, box_portal_shared_t, 0);
    ecs_vec_init_t(NULL, &index->placed, bool, 0);
    index->dirty = true;
    ref->index = index;

    ECS_COMPONENT_DEFINE(world, PortalIndex);
    ecs_set_hooks(world, PortalIndex, { .ctor = flecs_default_ctor });
    ecs_singleton_set(world, PortalIndex, { .index = index });

    index->portal_query = ecs_query(world, {
        .entity = ecs_entity(world, { .name = "Portals" }),
        .terms = {
            { .id = Portal },
            { .id = ecs_id(AreaRect), .inout = EcsIn },
            { .id = ecs_id(PortalSides), .inout = EcsIn },
            { .id = ecs_id(PortalLink), .inout = EcsIn },
            { .id = ecs_id(PortalCover), .inout = EcsIn }
        }
    });
    index->occluder_query = ecs_query(world, {
        .entity = ecs_entity(world, { .name = "Occluders" }),
        .terms = {
            { .id = Occluder },
            { .id = ecs_id(AreaRect), .inout = EcsIn }
        }
    });

    ref->refs = count + 1;
    for (i = 0; i < count; i ++) {
        ecs_observer(world, {
            .entity = ecs_entity(world, { .name = watched[i].name }),
            .query.terms = {{ .id = watched[i].id }},
            .events = { watched[i].event, EcsOnRemove },
            .callback = watched[i].callback,
            .ctx = ref,
            .ctx_free = box_portal_index_release
        });
    }

    box_transform_on_moved(world, box_portal_index_moved, ref, box_portal_index_release);
}
