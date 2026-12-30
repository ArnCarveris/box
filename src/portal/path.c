/**
 * @file portal/path.c
 * @brief The best ways from a sector through its portals, such as those a sound takes to a
 * listener: how long they are, the opening they are heard from and what their covers let through.
 *
 * A way runs from center to center of its openings. It is found once per place it starts from, for
 * every portal; where it ends then only looks at the portals of its sector.
 *
 * shortcut: the next portal is found by a scan of all of them, which is quadratic in the portals of
 * a world; use a heap when a world has thousands in one connected part.
 */

#include "portal.h"
#include <float.h>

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
    const int32_t *links = ecs_vec_first_t(&index->links, int32_t);
    box_portal_links_t near = box_portal_sector_links(index, paths->sector);
    int32_t i, count = ecs_vec_count(&index->portals);

    ecs_vec_set_count_t(NULL, &paths->steps, box_portal_step_t, count);
    box_portal_step_t *steps = ecs_vec_first_t(&paths->steps, box_portal_step_t);

    for (i = 0; i < count; i ++) {
        steps[i] = (box_portal_step_t){
            .distance = FLT_MAX, .cost = FLT_MAX, .open = 1, .pass = 1, .first = -1, .second = -1
        };
    }

    for (i = 0; i < near.count; i ++) {
        int32_t portal = links[near.first + i];

        if (portals[portal].scene == paths->scene) {
            steps[portal].distance = glm_vec3_distance(paths->from,
                ECS_CONST_CAST(float*, portals[portal].center));
            steps[portal].cost = steps[portal].distance;
            box_portal_path_cover(&portals[portal], &steps[portal]);
            steps[portal].first = portal;
        }
    }
}

/** Lengthen the way to a portal to the other portals of its two sectors, where that is better than
 * the way they have.
 *
 * @param index The index
 * @param paths The ways
 * @param at The portal
 */
static void box_portal_paths_extend(
    const box_portal_index_t *index,
    box_portal_paths_t *paths,
    int32_t at)
{
    const box_portal_portal_t *portals = ecs_vec_first_t(&index->portals, box_portal_portal_t);
    const int32_t *links = ecs_vec_first_t(&index->links, int32_t);
    box_portal_step_t *steps = ecs_vec_first_t(&paths->steps, box_portal_step_t);
    const box_portal_portal_t *p = &portals[at];
    int32_t side, k;

    for (side = 0; side < 2; side ++) {
        box_portal_links_t near = box_portal_sector_links(index, side ? p->back : p->front);

        for (k = 0; k < near.count; k ++) {
            int32_t next = links[near.first + k];
            const box_portal_portal_t *q = &portals[next];
            float length = glm_vec3_distance(
                ECS_CONST_CAST(float*, p->center), ECS_CONST_CAST(float*, q->center));
            box_portal_step_t step = steps[at];
            step.distance += length;
            step.cost += length;
            step.second = step.second >= 0 ? step.second : next;
            box_portal_path_cover(q, &step);

            if (q->scene == paths->scene && step.cost < steps[next].cost) {
                steps[next] = step;
            }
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
            box_portal_paths_extend(index, out, at);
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
    const int32_t *links = ecs_vec_first_t(&index->links, int32_t);
    box_portal_links_t near = box_portal_sector_links(index, sector);
    float straight = glm_vec3_distance(ECS_CONST_CAST(float*, paths->from),
        ECS_CONST_CAST(float*, to));
    const box_portal_step_t *best = NULL;
    float least = FLT_MAX;
    int32_t i;

    *out = (box_portal_heard_t){ .distance = straight, .open = 1.0f, .pass = 1.0f };
    glm_vec3_copy(ECS_CONST_CAST(float*, to), out->at);

    if (sector == paths->sector) {
        goto done;
    }

    for (i = 0; i < near.count; i ++) {
        int32_t portal = links[near.first + i];
        float length = glm_vec3_distance(
            ECS_CONST_CAST(float*, portals[portal].center), ECS_CONST_CAST(float*, to));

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
            float *next = ECS_CONST_CAST(float*, portals[best->second].center);
            straight = out->distance - glm_vec3_distance(from, center) -
                glm_vec3_distance(center, next) + glm_vec3_distance(from, next);
            glm_vec3_copy(next, out->at);
        }

        glm_vec3_lerp(out->at, center, blend, out->at);
        out->distance = glm_lerp(straight, out->distance, blend);
    }

done:
    return best || sector == paths->sector;
}
