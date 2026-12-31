/**
 * @file portal/light.c
 * @brief Light through portals: openings, the lights that shine into a sector through them, the
 * sun through portals to the outdoors, and whether a light reaches a seen sector.
 *
 * A light reaches through a run of openings when it is on the far side of each of them and
 * within its range of each; the shader then lets it reach a point only along rays through all.
 */

#include "light.h"
#include <math.h>

/** Part of its opening a door has to leave clear for light to pass */
#define BOX_PORTAL_LIGHT_CLEAR (0.01f)

/** Smallest cosine between the sun and the normal of an opening the sun passes */
#define BOX_PORTAL_SUN_GRAZE (0.02f)

/** Smallest weight of a light that shines into a sector */
#define BOX_PORTAL_LIGHT_FAINT (1e-4f)

/** How far past the plane of an opening a light still counts as before it, and beside it as in it:
 * one that passes through it shines both ways (sector_aperture in sectors.wgsl) */
#define BOX_PORTAL_LIGHT_EDGE (0.01f)

/** A walk from a sector out through its portals: what it looks for and what it found */
typedef struct box_portal_walk_t {
    const box_portal_index_t *index;          /**< The index */
    const box_portal_aperture_t *apertures;   /**< The openings of its portals */
    const box_portal_light_t *lights;         /**< The lights of the scene */
    int32_t light_count;                      /**< Lights */
    int32_t *first;                           /**< Per sector its first light, -1 for none */
    int32_t *next;                            /**< Per light the next of its sector, -1 for none */
    float *range;                             /**< Per sector the longest range of its lights */
    const float *sun;                         /**< Unit direction toward the sun, NULL for none */
    const float *eye;                         /**< World position of the eye */
    int32_t sector;                           /**< Sector the light shines into */
    box_portal_through_t *out;                /**< Receives the lights */
    int32_t count;                            /**< Lights found */
    int32_t max;                              /**< Lights to keep at most */
} box_portal_walk_t;

/** A run of openings from the side a light comes from, the one into the sector last */
typedef struct box_portal_path_t {
    int32_t count;                            /**< Openings */
    int32_t via;                              /**< Index plus one of the warp end among them, 0
                                               *   for none */
    int32_t portals[BOX_PORTAL_LIGHT_DEPTH];  /**< Indices of their portals */
    float far[BOX_PORTAL_LIGHT_DEPTH];        /**< Side of each plane the light comes from: 1
                                               *   along the normal, -1 against it */
    box_portal_aperture_t apertures[BOX_PORTAL_LIGHT_DEPTH]; /**< The openings, those before the
                                               *   warp taken through it */
} box_portal_path_t;

/** Shrink the opening of a portal to the part its cover left clear: a partly open portal is
 * clear on the side away from where its cover slid.
 *
 * @param out The opening, updated
 * @param p Its portal
 */
static void box_portal_aperture_clear(
    box_portal_aperture_t *out,
    const box_portal_portal_t *p)
{
    float clear = glm_clamp(p->open, 0.0f, 1.0f);
    float *axis = p->slide == PortalSlideSide ? out->right : out->up;
    float sign = p->slide == PortalSlideDown ? -1.0f : 1.0f;

    if (p->open < BOX_PORTAL_SHUT || clear < BOX_PORTAL_LIGHT_CLEAR) {
        out->open = false;
    } else if (clear < 1.0f) {
        glm_vec3_muladds(axis, -sign * (1.0f - clear), out->center);
        glm_vec3_scale(axis, clear, axis);
    }
}

void box_portal_apertures(
    const ecs_world_t *world,
    const box_portal_index_t *index,
    ecs_vec_t *out)
{
    int32_t i, count = ecs_vec_count(&index->portals);

    ecs_vec_set_count_t(NULL, out, box_portal_aperture_t, count);

    for (i = 0; i < count; i ++) {
        const box_portal_portal_t *p = ecs_vec_get_t(&index->portals, box_portal_portal_t, i);
        box_portal_aperture_t *a = ecs_vec_get_t(out, box_portal_aperture_t, i);
        const PortalGlass *pane = ecs_is_alive(world, p->entity)
            ? ecs_get(world, p->entity, PortalGlass)
            : NULL;
        vec4 glass;
        int32_t k;

        glm_vec3_copy(ECS_CONST_CAST(float*, p->center), a->center);
        glm_vec3_scale(ECS_CONST_CAST(float*, p->right), p->width * 0.5f, a->right);
        glm_vec3_scale(ECS_CONST_CAST(float*, p->up), p->height * 0.5f, a->up);
        glm_vec3_copy(ECS_CONST_CAST(float*, p->normal), a->normal);
        glm_vec3_one(a->pass);
        a->open = true;
        box_portal_aperture_clear(a, p);

        if (pane) {
            glm_vec4_copy(ECS_CONST_CAST(float*, pane->tint), glass);
            if (glass[3] <= 0) {
                glm_vec4_copy(BOX_PORTAL_GLASS_DEFAULT, glass);
            }

            for (k = 0; k < 3; k ++) {
                a->pass[k] = 1.0f - glass[3] + glass[3] * glass[k];
            }
        }
    }
}

int32_t box_portal_light_sector(
    const box_portal_index_t *index,
    ecs_entity_t scene,
    const float *p)
{
    int32_t result = box_sector_index_at(index->sector, scene, p);

    if (!result) {
        vec3 below = { p[0], p[1] - BOX_PORTAL_LIGHT_SIZE * 3.0f, p[2] };
        result = box_sector_index_at(index->sector, scene, below);
    }

    return result;
}

/** Get the distance from a point to the rectangle of an opening.
 *
 * @param p The point
 * @param a The opening
 * @return The distance
 */
static float box_portal_light_reach(
    const float *p,
    const box_portal_aperture_t *a)
{
    vec3 d;
    float rl = glm_max(glm_vec3_norm(ECS_CONST_CAST(float*, a->right)), 1e-6f);
    float ul = glm_max(glm_vec3_norm(ECS_CONST_CAST(float*, a->up)), 1e-6f);
    float x, y, z;

    glm_vec3_sub(ECS_CONST_CAST(float*, p), ECS_CONST_CAST(float*, a->center), d);
    x = glm_max(0.0f, fabsf(glm_vec3_dot(d, ECS_CONST_CAST(float*, a->right)) / rl) - rl);
    y = glm_max(0.0f, fabsf(glm_vec3_dot(d, ECS_CONST_CAST(float*, a->up)) / ul) - ul);
    z = glm_vec3_dot(d, ECS_CONST_CAST(float*, a->normal));

    return sqrtf(x * x + y * y + z * z);
}

int32_t box_portal_light_carried(
    const box_portal_index_t *index,
    const ecs_vec_t *apertures,
    int32_t sector,
    const float *p)
{
    bool known = sector >= 0 && sector < ecs_vec_count(&index->sector->sectors) &&
        ecs_vec_count(apertures) == ecs_vec_count(&index->portals);
    box_portal_links_t a = known ? box_portal_sector_links(index, sector) : (box_portal_links_t){0};
    const int32_t *links = ecs_vec_first_t(&index->links, int32_t);
    int32_t i, result = sector;

    for (i = 0; i < a.count && result == sector; i ++) {
        int32_t portal = links[a.first + i];
        const box_portal_portal_t *t = ecs_vec_get_t(&index->portals, box_portal_portal_t,
            portal);
        const box_portal_aperture_t *x = ecs_vec_get_t(apertures, box_portal_aperture_t, portal);
        float side = t->front == sector ? 1.0f : -1.0f, past;
        vec3 d;

        glm_vec3_sub(ECS_CONST_CAST(float*, p), ECS_CONST_CAST(float*, x->center), d);
        past = glm_vec3_dot(d, ECS_CONST_CAST(float*, x->normal)) * side;
        if (x->open && past > 0 && past < BOX_PORTAL_LIGHT_PAST &&
            box_portal_light_reach(p, x) <= past + BOX_PORTAL_LIGHT_EDGE)
        {
            result = t->front == sector ? t->back : t->front;
        }
    }

    return result;
}

/** Check whether sun rays through one opening reach the rectangle of another: the corners of
 * the first, cast along the rays onto the plane of the second, overlap it.
 *
 * @param a The opening the rays come through
 * @param s Unit direction toward the sun
 * @param b The opening they have to reach
 * @return Whether they reach it
 */
static bool box_portal_light_beam(
    const box_portal_aperture_t *a,
    const float *s,
    const box_portal_aperture_t *b)
{
    float sn = glm_vec3_dot(ECS_CONST_CAST(float*, s), ECS_CONST_CAST(float*, b->normal));
    float rl = glm_vec3_norm(ECS_CONST_CAST(float*, b->right));
    float ul = glm_vec3_norm(ECS_CONST_CAST(float*, b->up));
    float x0 = INFINITY, x1 = -INFINITY, y0 = INFINITY, y1 = -INFINITY;
    bool result = fabsf(sn) >= 1e-4f;
    int32_t k;

    for (k = 0; k < 4 && result; k ++) {
        float sx = (k == 1 || k == 2) ? 1.0f : -1.0f;
        float sy = k >= 2 ? 1.0f : -1.0f;
        vec3 q, d, h;

        glm_vec3_copy(ECS_CONST_CAST(float*, a->center), q);
        glm_vec3_muladds(ECS_CONST_CAST(float*, a->right), sx, q);
        glm_vec3_muladds(ECS_CONST_CAST(float*, a->up), sy, q);
        glm_vec3_sub(q, ECS_CONST_CAST(float*, b->center), d);
        glm_vec3_copy(q, h);
        glm_vec3_muladds(ECS_CONST_CAST(float*, s),
            -glm_vec3_dot(d, ECS_CONST_CAST(float*, b->normal)) / sn, h);
        glm_vec3_sub(h, ECS_CONST_CAST(float*, b->center), h);

        float x = glm_vec3_dot(h, ECS_CONST_CAST(float*, b->right)) / rl;
        float y = glm_vec3_dot(h, ECS_CONST_CAST(float*, b->up)) / ul;
        x0 = glm_min(x0, x);
        x1 = glm_max(x1, x);
        y0 = glm_min(y0, y);
        y1 = glm_max(y1, y);
    }

    return result && x1 >= -rl && x0 <= rl && y1 >= -ul && y0 <= ul;
}

/** Get how much more an opening counts the nearer it is to the eye.
 *
 * @param w The walk
 * @param a The opening
 * @return 1 at the eye, falling off with the distance
 */
static float box_portal_light_near(
    const box_portal_walk_t *w,
    const box_portal_aperture_t *a)
{
    float d = glm_vec3_distance(ECS_CONST_CAST(float*, w->eye),
        ECS_CONST_CAST(float*, a->center)) / BOX_PORTAL_LIGHT_NEAR;

    return 1.0f / (1.0f + d * d);
}

/** Keep a light of a walk: append it, or replace the faintest kept one when the walk is full.
 *
 * @param w The walk
 * @param path The openings it comes through
 * @param light Index of the light, -1 for the sun
 * @param weight How bright it is
 */
static void box_portal_light_keep(
    box_portal_walk_t *w,
    const box_portal_path_t *path,
    int32_t light,
    float weight)
{
    box_portal_through_t *t = NULL;
    int32_t i, k;

    if (w->count < w->max) {
        t = &w->out[w->count ++];
    } else {
        for (i = 0; i < w->count; i ++) {
            if (w->out[i].weight < weight && (!t || w->out[i].weight < t->weight)) {
                t = &w->out[i];
            }
        }
    }

    if (t) {
        t->light = light;
        t->weight = weight;
        t->count = path->count;
        glm_vec3_one(t->pass);

        for (k = 0; k < path->count; k ++) {
            t->portals[k] = path->portals[k];
            t->apertures[k] = path->apertures[k];
            glm_vec3_mul(t->pass, t->apertures[k].pass, t->pass);
        }
    }
}

/** List the lights of each sector, in the order of the lights.
 *
 * @param w The walk, whose first, next and range are allocated here
 */
static void box_portal_light_group(
    box_portal_walk_t *w)
{
    int32_t i, sectors = ecs_vec_count(&w->index->sector->sectors);

    w->first = ecs_os_malloc_n(int32_t, sectors + w->light_count);
    w->next = &w->first[sectors];
    w->range = ecs_os_calloc_n(float, sectors);
    for (i = 0; i < sectors; i ++) {
        w->first[i] = -1;
    }

    for (i = w->light_count - 1; i >= 0; i --) {
        int32_t sector = w->lights[i].sector;
        if (sector >= 0 && sector < sectors) {
            w->next[i] = w->first[sector];
            w->first[sector] = i;
            w->range[sector] = glm_max(w->range[sector], w->lights[i].range);
        }
    }
}

/** Keep the lights of a sector that shine through a run of openings: those on the far side of
 * each opening and within their range of it.
 *
 * @param w The walk
 * @param sector The sector of the lights
 * @param path The openings, the one into the sector of the walk last
 */
static void box_portal_light_lights(
    box_portal_walk_t *w,
    int32_t sector,
    const box_portal_path_t *path)
{
    int32_t i = w->first[sector], k;
    float near = i >= 0 ? box_portal_light_near(w, &path->apertures[path->count - 1]) : 0;

    for (; i >= 0; i = w->next[i]) {
        const box_portal_light_t *l = &w->lights[i];
        float weight = l->intensity * near;

        if (l->via != path->via || l->range <= 0) {
            continue;
        }

        for (k = 0; k < path->count && weight > 0; k ++) {
            const box_portal_aperture_t *a = &path->apertures[k];
            vec3 d;

            glm_vec3_sub(ECS_CONST_CAST(float*, l->position), ECS_CONST_CAST(float*, a->center),
                d);

            float ahead = glm_vec3_dot(d, ECS_CONST_CAST(float*, a->normal)) * path->far[k];
            bool near_plane = ahead > -BOX_PORTAL_LIGHT_EDGE && ahead < l->range;
            float reach = near_plane ? box_portal_light_reach(l->position, a) : l->range;
            weight *= reach < l->range
                ? (1.0f - reach / l->range) * (1.0f - reach / l->range)
                : 0;
        }

        if (weight > BOX_PORTAL_LIGHT_FAINT) {
            box_portal_light_keep(w, path, i, weight);
        }
    }
}

/** Keep the sun when it shines from the outdoors through a run of openings.
 *
 * @param w The walk
 * @param path The openings, the first one to the outdoors
 */
static void box_portal_light_sun(
    box_portal_walk_t *w,
    const box_portal_path_t *path)
{
    bool shines = w->sun != NULL;
    int32_t k;

    for (k = 0; k < path->count && shines; k ++) {
        const box_portal_aperture_t *a = &path->apertures[k];
        shines = glm_vec3_dot(ECS_CONST_CAST(float*, w->sun),
            ECS_CONST_CAST(float*, a->normal)) * path->far[k] > BOX_PORTAL_SUN_GRAZE;
    }

    if (shines && path->count > 1) {
        shines = box_portal_light_beam(&path->apertures[0], w->sun, &path->apertures[1]);
    }

    if (shines) {
        box_portal_light_keep(w, path, -1, BOX_PORTAL_SUN_WEIGHT *
            box_portal_light_near(w, &path->apertures[path->count - 1]));
    }
}

/** Take an opening through a warp.
 *
 * @param warp The transform of the warp
 * @param a The opening, updated
 */
static void box_portal_aperture_warp(
    const box_portal_warp_t *warp,
    box_portal_aperture_t *a)
{
    dvec3 center = { a->center[0], a->center[1], a->center[2] };
    int32_t i;

    box_portal_warp_point(warp, center, center);
    for (i = 0; i < 3; i ++) {
        a->center[i] = (float)center[i];
    }

    box_portal_warp_vector(warp, a->right, a->right);
    box_portal_warp_vector(warp, a->up, a->up);
    box_portal_warp_vector(warp, a->normal, a->normal);
}

box_portal_aperture_t box_portal_light_opening(
    const box_portal_index_t *index,
    const box_portal_aperture_t *apertures,
    int32_t portal)
{
    const box_portal_portal_t *portals = ecs_vec_first_t(&index->portals, box_portal_portal_t);
    int32_t link = portals[portal].link;
    box_portal_aperture_t result = apertures[portal];

    if (portals[link].open < portals[portal].open) {
        result = apertures[link];
        box_portal_aperture_warp(&portals[link].warp, &result);
        glm_vec3_negate(result.normal);
    }

    result.open = apertures[portal].open && apertures[link].open;

    return result;
}

static void box_portal_light_walk(
    box_portal_walk_t *w,
    int32_t sector,
    const box_portal_path_t *path,
    int32_t from);

/** Check whether a step out through a portal can find nothing: it is the last one, the sector
 * behind the portal has no sun, and none of its lights can be in range of both the portal and the
 * opening before it, which are more than two ranges apart.
 *
 * @param w The walk
 * @param across The sector behind the portal
 * @param opening The opening of the portal
 * @param path The openings that led to it
 * @param via The via of the lights from there
 * @return Whether the step can be skipped
 */
static bool box_portal_light_dark(
    const box_portal_walk_t *w,
    int32_t across,
    const box_portal_aperture_t *opening,
    const box_portal_path_t *path,
    int32_t via)
{
    bool result = false;

    if (path->count && path->count + 1 == BOX_PORTAL_LIGHT_DEPTH &&
        !(w->sun && across == 0 && !via))
    {
        const box_portal_aperture_t *a = &path->apertures[0];
        float size = glm_vec3_norm(ECS_CONST_CAST(float*, opening->right)) +
            glm_vec3_norm(ECS_CONST_CAST(float*, opening->up));

        result = box_portal_light_reach(opening->center, a) - size >= 2 * w->range[across];
    }

    return result;
}

/** Step from a sector out through an open portal: keep the lights behind it and the sun, and walk
 * on from there.
 *
 * @param w The walk
 * @param across The sector behind the portal
 * @param portal The portal
 * @param opening Its opening
 * @param far Side of its plane the light comes from
 * @param path The openings that led to it
 * @param via The via of the lights from there
 */
static void box_portal_light_step(
    box_portal_walk_t *w,
    int32_t across,
    int32_t portal,
    const box_portal_aperture_t *opening,
    float far,
    const box_portal_path_t *path,
    int32_t via)
{
    box_portal_path_t next;
    int32_t k;

    next.count = path->count + 1;
    next.via = via;
    next.portals[0] = portal;
    next.far[0] = far;
    next.apertures[0] = *opening;

    for (k = 0; k < path->count; k ++) {
        next.portals[k + 1] = path->portals[k];
        next.far[k + 1] = path->far[k];
        next.apertures[k + 1] = path->apertures[k];
    }

    if (across == 0 && !via) {
        box_portal_light_sun(w, &next);
    }

    box_portal_light_lights(w, across, &next);

    if (next.count < BOX_PORTAL_LIGHT_DEPTH) {
        box_portal_light_walk(w, across, &next, portal);
    }
}

/** Walk out from a sector through its open portals and warps, keeping the lights of the sectors
 * behind them and the sun.
 *
 * shortcut: a light passes one warp, walk on past a second when places in a row need it.
 *
 * @param w The walk
 * @param sector The sector to walk out of
 * @param path The openings that led to it, empty for the sector of the walk
 * @param from The portal it was entered by, -1 for none
 */
static void box_portal_light_walk(
    box_portal_walk_t *w,
    int32_t sector,
    const box_portal_path_t *path,
    int32_t from)
{
    const box_portal_portal_t *portals = ecs_vec_first_t(&w->index->portals, box_portal_portal_t);
    box_portal_links_t a = box_portal_sector_links(w->index, sector);
    const int32_t *links = ecs_vec_first_t(&w->index->links, int32_t);
    const int32_t *warps = ecs_vec_first_t(&w->index->warps, int32_t);
    int32_t i, count = path->via ? 0 : ecs_vec_count(&w->index->warps);

    for (i = 0; i < a.count; i ++) {
        int32_t portal = links[a.first + i];
        const box_portal_portal_t *p = &portals[portal];
        int32_t across = p->front == sector ? p->back : p->front;

        if ((across == w->sector && !path->via) || across == sector || portal == from ||
            !w->apertures[portal].open)
        {
            continue;
        }

        box_portal_aperture_t opening = w->apertures[portal];
        if (path->via) {
            box_portal_aperture_warp(box_portal_light_warp(w->index, path->via), &opening);
        }

        if (box_portal_light_dark(w, across, &opening, path, path->via)) {
            continue;
        }

        box_portal_light_step(w, across, portal, &opening, p->back == across ? 1.0f : -1.0f,
            path, path->via);
    }

    for (i = 0; i < count; i ++) {
        int32_t warp = warps[i];
        const box_portal_portal_t *p = &portals[warp];
        box_portal_aperture_t opening;

        if (p->front != sector) {
            continue;
        }

        opening = box_portal_light_opening(w->index, w->apertures, warp);
        if (opening.open && !box_portal_light_dark(w, p->back, &opening, path, warp + 1)) {
            box_portal_light_step(w, p->back, warp, &opening, 1.0f, path, warp + 1);
        }
    }
}

/** Order lights brightest first.
 *
 * @param a The first light
 * @param b The second light
 * @return Negative when the first is brighter
 */
static int box_portal_through_compare(
    const void *a,
    const void *b)
{
    float wa = ((const box_portal_through_t*)a)->weight;
    float wb = ((const box_portal_through_t*)b)->weight;

    return (wa < wb) - (wa > wb);
}

int32_t box_portal_through(
    const box_portal_index_t *index,
    const ecs_vec_t *apertures,
    int32_t sector,
    const box_portal_light_t *lights,
    int32_t light_count,
    const float *sun,
    const float *eye,
    box_portal_through_t *out,
    int32_t max)
{
    box_portal_walk_t w = {
        .index = index,
        .apertures = ecs_vec_first_t(apertures, box_portal_aperture_t),
        .lights = lights,
        .light_count = light_count,
        .sun = sun,
        .eye = eye,
        .sector = sector,
        .out = out,
        .max = max
    };
    box_portal_path_t path = { 0 };

    if (max > 0 && sector >= 0 && sector < ecs_vec_count(&index->sector->sectors) &&
        ecs_vec_count(apertures) == ecs_vec_count(&index->portals))
    {
        box_portal_light_group(&w);
        box_portal_light_walk(&w, sector, &path, -1);
        ecs_os_free(w.first);
        ecs_os_free(w.range);
        qsort(out, (size_t)w.count, sizeof(box_portal_through_t), box_portal_through_compare);
    }

    return w.count;
}

/** Check whether a light reaches an opening within its range from one side.
 *
 * @param light The light
 * @param a The opening
 * @param side Side the light passes it to: 1 along its normal, -1 against it
 * @return Whether it reaches it
 */
static bool box_portal_light_enters(
    const box_portal_light_t *light,
    const box_portal_aperture_t *a,
    float side)
{
    vec3 d;

    glm_vec3_sub(ECS_CONST_CAST(float*, light->position), ECS_CONST_CAST(float*, a->center), d);

    return glm_vec3_dot(d, ECS_CONST_CAST(float*, a->normal)) * side <= BOX_PORTAL_LIGHT_EDGE &&
        box_portal_light_reach(light->position, a) < light->range;
}

/** Find the sector a light shines into through a portal of the sector it is in.
 *
 * @param index The index
 * @param apertures The openings of its portals
 * @param light The light
 * @param sector The sector it is in
 * @param from The portal it came by, -1 for none
 * @param portal The portal
 * @return The sector behind the portal when the light passes its open opening within its range
 * from the side of its sector, else -1
 */
static int32_t box_portal_light_passes(
    const box_portal_index_t *index,
    const box_portal_aperture_t *apertures,
    const box_portal_light_t *light,
    int32_t sector,
    int32_t from,
    int32_t portal)
{
    const box_portal_portal_t *p = ecs_vec_get_t(&index->portals, box_portal_portal_t, portal);
    const box_portal_aperture_t *x = &apertures[portal];
    int32_t across = p->front == sector ? p->back : p->front;
    bool passes = portal != from && across != sector && x->open &&
        box_portal_light_enters(light, x, p->back == across ? 1.0f : -1.0f);

    return passes ? across : -1;
}

const box_portal_warp_t* box_portal_light_warp(
    const box_portal_index_t *index,
    int32_t via)
{
    const box_portal_portal_t *portals = ecs_vec_first_t(&index->portals, box_portal_portal_t);

    return &portals[portals[via - 1].link].warp;
}

/** Check whether a light reaches an end of a warp that is open at both, from its own sector or
 * through one open portal of it.
 *
 * @param index The index
 * @param openings The openings of its portals
 * @param light The light
 * @param warp The end
 * @return Whether it reaches it
 */
static bool box_portal_light_reaches_warp(
    const box_portal_index_t *index,
    const box_portal_aperture_t *openings,
    const box_portal_light_t *light,
    int32_t warp)
{
    const box_portal_portal_t *p = ecs_vec_get_t(&index->portals, box_portal_portal_t, warp);
    const int32_t *links = ecs_vec_first_t(&index->links, int32_t);
    box_portal_links_t a = box_portal_sector_links(index, light->sector);
    bool lit = p->link >= 0 && openings[warp].open && openings[p->link].open &&
        box_portal_light_enters(light, &openings[warp], 1.0f);
    bool result = lit && p->front == light->sector;
    int32_t k;

    for (k = 0; k < a.count && lit && !result; k ++) {
        result = box_portal_light_passes(index, openings, light, light->sector, -1,
            links[a.first + k]) == p->front;
    }

    return result;
}

/** Take a light through a warp.
 *
 * @param p The end it shines into
 * @param light The light
 * @param out Receives the light behind the other end
 */
static void box_portal_light_take(
    const box_portal_portal_t *p,
    const box_portal_light_t *light,
    box_portal_light_t *out)
{
    dvec3 at = { light->position[0], light->position[1], light->position[2] };
    int32_t k;

    box_portal_warp_point(&p->warp, at, at);
    *out = *light;
    out->via = p->link + 1;
    for (k = 0; k < 3; k ++) {
        out->position[k] = (float)at[k];
    }
}

bool box_portal_sun_warped(
    const box_portal_index_t *index,
    const ecs_vec_t *apertures,
    int32_t warp,
    int32_t sector,
    const float *sun,
    box_portal_light_t *out)
{
    const box_portal_portal_t *p = ecs_vec_get_t(&index->portals, box_portal_portal_t, warp);
    const box_portal_aperture_t *openings = ecs_vec_first_t(apertures, box_portal_aperture_t);
    box_portal_light_t light = { .range = BOX_PORTAL_SUN_RANGE, .sector = sector,
        .sun = true };
    bool result;

    glm_vec3_copy(ECS_CONST_CAST(float*, openings[warp].center), light.position);
    glm_vec3_muladds(ECS_CONST_CAST(float*, sun), BOX_PORTAL_SUN_FAR, light.position);
    result = box_portal_light_reaches_warp(index, openings, &light, warp);
    if (result) {
        box_portal_light_take(p, &light, out);
    }

    return result;
}

int32_t box_portal_light_warped(
    const box_portal_index_t *index,
    const ecs_vec_t *apertures,
    const box_portal_light_t *light,
    box_portal_light_t *out,
    int32_t max)
{
    const box_portal_portal_t *portals = ecs_vec_first_t(&index->portals, box_portal_portal_t);
    const box_portal_aperture_t *openings = ecs_vec_first_t(apertures, box_portal_aperture_t);
    bool known = light->sector >= 0 && light->sector < ecs_vec_count(&index->sector->sectors) &&
        ecs_vec_count(apertures) == ecs_vec_count(&index->portals);
    const int32_t *warps = ecs_vec_first_t(&index->warps, int32_t);
    int32_t i, result = 0, count = known ? ecs_vec_count(&index->warps) : 0;

    for (i = 0; i < count && result < max; i ++) {
        if (box_portal_light_reaches_warp(index, openings, light, warps[i])) {
            box_portal_light_take(&portals[warps[i]], light, &out[result]);
            result ++;
        }
    }

    return result;
}

/** Check whether a light reaches a seen sector through the portals of a sector it shines into,
 * and mark the sectors it reaches.
 *
 * @param index The index
 * @param apertures The openings of its portals
 * @param light The light
 * @param seen Per sector, whether it is seen; NULL to look on through every portal
 * @param lit Per sector, set where the light reaches it; NULL for none
 * @param sector The sector it shines into
 * @param from The portal it came by, -1 for none
 * @param depth Portals it passed
 * @return Whether it reaches a seen sector
 */
static bool box_portal_light_spreads(
    const box_portal_index_t *index,
    const box_portal_aperture_t *apertures,
    const box_portal_light_t *light,
    const bool *seen,
    bool *lit,
    int32_t sector,
    int32_t from,
    int32_t depth)
{
    box_portal_links_t a = box_portal_sector_links(index, sector);
    const int32_t *links = ecs_vec_first_t(&index->links, int32_t);
    bool result = false;
    int32_t i;

    for (i = 0; i < a.count && !result; i ++) {
        int32_t portal = links[a.first + i];
        int32_t across = box_portal_light_passes(index, apertures, light, sector, from, portal);

        if (across < 0) {
            continue;
        }

        if (lit) {
            lit[across] = true;
        }

        result = (seen && seen[across]) || (depth + 1 < BOX_PORTAL_LIGHT_DEPTH &&
            box_portal_light_spreads(index, apertures, light, seen, lit, across, portal,
                depth + 1));
    }

    return result;
}

void box_portal_light_lit(
    const box_portal_index_t *index,
    const ecs_vec_t *apertures,
    const box_portal_light_t *light,
    bool *lit)
{
    int32_t count = ecs_vec_count(&index->sector->sectors);

    ecs_os_memset_n(lit, 0, bool, count);

    if (light->sector < 0 || light->sector >= count) {
        ecs_os_memset_n(lit, 1, bool, count);
    } else {
        lit[light->sector] = true;

        if (ecs_vec_count(apertures) == ecs_vec_count(&index->portals)) {
            box_portal_light_spreads(index, ecs_vec_first_t(apertures, box_portal_aperture_t),
                light, NULL, lit, light->sector, -1, 0);
        }
    }
}

bool box_portal_light_reaches(
    const box_portal_index_t *index,
    const ecs_vec_t *apertures,
    const box_portal_light_t *light,
    const bool *seen)
{
    bool result = light->sector < 0 || light->sector >= ecs_vec_count(&index->sector->sectors) ||
        seen[light->sector];

    if (!result && ecs_vec_count(apertures) == ecs_vec_count(&index->portals)) {
        result = box_portal_light_spreads(index, ecs_vec_first_t(apertures,
            box_portal_aperture_t), light, seen, NULL, light->sector, -1, 0);
    }

    return result;
}

bool box_portal_light_owner_reaches(
    const box_portal_index_t *index,
    const ecs_vec_t *apertures,
    const box_portal_light_t *light,
    uint32_t owner,
    const bool *seen)
{
    int32_t count = ecs_vec_count(&index->sector->sectors);
    int32_t sectors[2] = {
        (int32_t)(owner % BOX_SECTOR_OWNER_SECOND) - 1,
        (int32_t)(owner / BOX_SECTOR_OWNER_SECOND) - 1
    };
    bool result = box_portal_owner_seen(owner, seen, count);
    box_portal_light_t from = *light;
    int32_t i;

    for (i = 0; i < 2 && !result; i ++) {
        if (sectors[i] >= 0 && sectors[i] < count) {
            from.sector = box_portal_light_carried(index, apertures, sectors[i], light->position);
            result = box_portal_light_reaches(index, apertures, &from, seen);
        }
    }

    return result;
}
