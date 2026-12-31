/**
 * @file portal/path.c
 * @brief The best ways from a sector through its portals, such as those a sound takes to a
 * listener: how long they are, the opening they are heard from and what their covers let through.
 *
 * A way runs from center to center of its openings, and through a warp on from its other end. It
 * is found once per place it starts from, for every portal; where it ends then only looks at the
 * portals of its sector.
 *
 * shortcut: the next portal is found by a scan of all of them, which is quadratic in the portals of
 * a world; use a heap when a world has thousands in one connected part.
 */

#include "portal.h"
#include <float.h>

/** Go over the openings of a sector: its portals, then the ends of warps in it.
 *
 * @param index The index
 * @param sector The sector
 * @param k Where it is, 0 to start, moved on
 * @return The portal, -1 after the last one
 */
static int32_t box_portal_path_opening(
    const box_portal_index_t *index,
    int32_t sector,
    int32_t *k)
{
    const box_portal_portal_t *portals = ecs_vec_first_t(&index->portals, box_portal_portal_t);
    const int32_t *links = ecs_vec_first_t(&index->links, int32_t);
    const int32_t *warps = ecs_vec_first_t(&index->warps, int32_t);
    box_portal_links_t near = box_portal_sector_links(index, sector);
    int32_t count = near.count + ecs_vec_count(&index->warps), result = -1;

    while (*k < count && result < 0) {
        int32_t i = *k < near.count ? links[near.first + *k] : warps[*k - near.count];

        result = *k < near.count || portals[i].front == sector ? i : -1;
        (*k) ++;
    }

    return result;
}

/** Lead a way through the cover of a portal.
 *
 * @param portal The portal
 * @param step The way to it, its cost, open and pass are written
 */
static void box_portal_path_cover(
    const box_portal_portal_t *portal,
    box_portal_step_t *step)
{
    float open = portal->glazed ? 0 : glm_clamp(portal->cover, 0, 1);
    float pass = glm_lerp(glm_clamp(portal->sound, 0, 1), 1, open);

    step->open = glm_min(step->open, open);
    step->pass *= pass;
    step->cost += BOX_PORTAL_PATH_SHUT * (1 / glm_max(pass, 1e-3f) - 1);
}

/** Lead a way through a portal, and through the other end of a warp.
 *
 * @param portals The portals of the index
 * @param portal The portal
 * @param step The way to it, its cost, open and pass are written
 */
static void box_portal_path_pass(
    const box_portal_portal_t *portals,
    const box_portal_portal_t *portal,
    box_portal_step_t *step)
{
    box_portal_path_cover(portal, step);

    if (portal->link >= 0) {
        box_portal_path_cover(&portals[portal->link], step);
    }
}

/** Start the ways at the portals of the sector they start in, and make every other portal unknown.
 *
 * @param index The index
 * @param paths The ways, with the place they start from
 */
static void box_portal_paths_start(
    const box_portal_index_t *index,
    box_portal_paths_t *paths)
{
    const box_portal_portal_t *portals = ecs_vec_first_t(&index->portals, box_portal_portal_t);
    int32_t i, k = 0, portal, count = ecs_vec_count(&index->portals);

    ecs_vec_set_count_t(NULL, &paths->steps, box_portal_step_t, count);
    box_portal_step_t *steps = ecs_vec_first_t(&paths->steps, box_portal_step_t);

    for (i = 0; i < count; i ++) {
        steps[i] = (box_portal_step_t){
            .distance = FLT_MAX, .cost = FLT_MAX, .open = 1, .pass = 1, .first = -1, .second = -1
        };
    }

    while ((portal = box_portal_path_opening(index, paths->sector, &k)) >= 0) {
        if (portals[portal].scene == paths->scene) {
            steps[portal].distance = glm_vec3_distance(paths->from,
                ECS_CONST_CAST(float*, portals[portal].center));
            steps[portal].cost = steps[portal].distance;
            box_portal_path_pass(portals, &portals[portal], &steps[portal]);
            steps[portal].first = portal;
            steps[portal].sector = paths->sector;
        }
    }
}

/** Lengthen the way to a portal to the other portals of the sector behind it, or of the one a warp
 * leads to, where that is better than the way they have. Back in the sector it came through, no way
 * gets shorter by the portal.
 *
 * @param index The index
 * @param paths The ways
 * @param done Per portal, whether its way is the best one already
 * @param at The portal
 */
static void box_portal_paths_extend(
    const box_portal_index_t *index,
    box_portal_paths_t *paths,
    const bool *done,
    int32_t at)
{
    const box_portal_portal_t *portals = ecs_vec_first_t(&index->portals, box_portal_portal_t);
    box_portal_step_t *steps = ecs_vec_first_t(&paths->steps, box_portal_step_t);
    const box_portal_portal_t *p = &portals[at];
    const float *out = p->link >= 0 ? portals[p->link].center : p->center;
    int32_t sector = p->link >= 0 || steps[at].sector == p->front ? p->back : p->front;
    int32_t k = 0, next;

    while ((next = box_portal_path_opening(index, sector, &k)) >= 0) {
        const box_portal_portal_t *q = &portals[next];

        if (done[next] || q->scene != paths->scene) {
            continue;
        }

        float length = glm_vec3_distance(
            ECS_CONST_CAST(float*, out), ECS_CONST_CAST(float*, q->center));
        box_portal_step_t step = steps[at];
        step.distance += length;
        step.cost += length;
        step.second = step.second >= 0 ? step.second : next;
        step.sector = sector;
        box_portal_path_pass(portals, q, &step);

        if (step.cost < steps[next].cost) {
            steps[next] = step;
        }
    }
}

void box_portal_paths_find(
    const box_portal_index_t *index,
    ecs_entity_t scene,
    int32_t sector,
    const float *from,
    box_portal_paths_t *out)
{
    int32_t i, at, count = ecs_vec_count(&index->portals);
    bool *done = ecs_os_calloc_n(bool, count + 1);

    out->scene = scene;
    out->sector = sector;
    glm_vec3_copy(ECS_CONST_CAST(float*, from), out->from);
    box_portal_paths_start(index, out);

    do {
        const box_portal_step_t *steps = ecs_vec_first_t(&out->steps, box_portal_step_t);

        for (i = 0, at = -1; i < count; i ++) {
            if (!done[i] && steps[i].first >= 0 &&
                (at < 0 || steps[i].cost < steps[at].cost))
            {
                at = i;
            }
        }

        if (at >= 0) {
            done[at] = true;
            box_portal_paths_extend(index, out, done, at);
        }
    } while (at >= 0);

    ecs_os_free(done);
}

/** Get the distance from a point to the box around a portal.
 *
 * @param portal The portal
 * @param p The point
 * @return The distance, 0 in the opening
 */
static float box_portal_path_reach(
    const box_portal_portal_t *portal,
    const float *p)
{
    vec3 off;
    int32_t k;

    for (k = 0; k < 3; k ++) {
        off[k] = glm_max(0.0f, glm_max(portal->min[k] - p[k], p[k] - portal->max[k]));
    }

    return glm_vec3_norm(off);
}

bool box_portal_paths_to(
    const box_portal_index_t *index,
    const box_portal_paths_t *paths,
    int32_t sector,
    const float *to,
    box_portal_heard_t *out)
{
    const box_portal_portal_t *portals = ecs_vec_first_t(&index->portals, box_portal_portal_t);
    const box_portal_step_t *steps = ecs_vec_first_t(&paths->steps, box_portal_step_t);
    float straight = glm_vec3_distance(ECS_CONST_CAST(float*, paths->from),
        ECS_CONST_CAST(float*, to));
    const box_portal_step_t *best = NULL;
    float least = FLT_MAX;
    int32_t k = 0, portal;

    *out = (box_portal_heard_t){ .distance = straight, .open = 1.0f, .pass = 1.0f };
    glm_vec3_copy(ECS_CONST_CAST(float*, to), out->at);

    if (sector == paths->sector) {
        goto done;
    }

    while ((portal = box_portal_path_opening(index, sector, &k)) >= 0) {
        float length = glm_vec3_distance(
            ECS_CONST_CAST(float*, portals[portal].center), ECS_CONST_CAST(float*, to));

        portal = portals[portal].link >= 0 ? portals[portal].link : portal;

        if (steps[portal].first >= 0 && steps[portal].cost + length < least) {
            best = &steps[portal];
            least = best->cost + length;
            out->distance = best->distance + length;
            out->open = best->open;
            out->pass = best->pass;
        }
    }

    if (best) {
        const box_portal_portal_t *first = &portals[best->first];
        float *center = ECS_CONST_CAST(float*, first->center);
        float *from = ECS_CONST_CAST(float*, paths->from);
        float blend = glm_min(1.0f,
            box_portal_path_reach(first, from) / BOX_PORTAL_PATH_BLEND);

        if (best->second >= 0) {
            glm_vec3_copy(ECS_CONST_CAST(float*, portals[best->second].center), out->at);
        }

        if (first->link >= 0) {
            dvec3 beyond = { out->at[0], out->at[1], out->at[2] };
            box_portal_warp_point(&portals[first->link].warp, beyond, beyond);
            glm_vec3_copy((vec3){ (float)beyond[0], (float)beyond[1], (float)beyond[2] },
                out->at);
        }

        straight = out->distance - glm_vec3_distance(from, center) -
            glm_vec3_distance(center, out->at) + glm_vec3_distance(from, out->at);

        glm_vec3_lerp(out->at, center, blend, out->at);
        out->distance = glm_lerp(straight, out->distance, blend);
    }

done:
    return best || sector == paths->sector;
}
