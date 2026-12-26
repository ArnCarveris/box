/**
 * @file render/portal_marks.c
 * @brief Portal marks of a view, see portal_marks.h.
 */

#include "portal_marks.h"
#include <float.h>
#include <math.h>

/** Near distances the opening of a warp stands behind the warp while the eye is that near it, so
 * the near plane does not cut it away as the eye crosses */
#define BOX_RENDER_OPENING_BEHIND (2.0f)

/** Near distances it stands in front of the warp, or of where BOX_RENDER_OPENING_BEHIND puts it,
 * so it covers what the scene put on the warp itself */
#define BOX_RENDER_OPENING_BEFORE (0.25f)

/** How far past an opening the depth of what it shows starts (box_render_view_t.window_depth) */
#define BOX_RENDER_WINDOW_PAST (0.05f)

/** What the marks of one view are built from */
typedef struct box_render_portal_marks_t {
    const box_portal_portal_t *portals; /**< The portals of the index */
    const box_portal_entry_t *entries;  /**< The entries of the traversal */
    int32_t count;          /**< Entries */
    const float *eye;       /**< World position of the eye */
    int32_t *region;        /**< Per entry, its region */
    int32_t *level;         /**< Per entry, the marks between the eye and its pixels */
    bool *own;              /**< Per entry, whether it marks a region of its own */
    bool *seen;             /**< Per entry, whether its pixels show it: the sector of the eye,
                             *   an opening the eye stands in or one left on screen */
    float *distance;        /**< Per entry, how far the eye is from its clipped portal */
    bool *visited;          /**< Per entry, whether its marks were written */
    int32_t *ids;           /**< Per sector of the index, the region its first own entry
                             *   marked, -1 for none */
    int32_t sector_count;   /**< Sectors of the index */
    int32_t base;           /**< Region of the eye */
    int32_t regions;        /**< Region after the last one given */
    uint32_t values[BOX_RENDER_PORTAL_REGIONS]; /**< Per region, its stencil value */
    box_render_packet_t *p; /**< The packet the marks are appended to */
} box_render_portal_marks_t;

/** Clip the portal an entry was reached through to what its parent sees, as the traversal did.
 *
 * @param m The marks
 * @param at Index of the entry, not one of the eye
 * @param out Receives the corners, BOX_PORTAL_POLY_MAX at most
 * @return Corners, fewer than 3 when nothing is left
 */
static int32_t box_render_portal_marks_clip(
    const box_render_portal_marks_t *m,
    int32_t at,
    vec3 *out)
{
    const box_portal_entry_t *e = &m->entries[at];
    const box_portal_entry_t *parent = &m->entries[e->parent];
    const box_portal_portal_t *portal = &m->portals[e->via];

    return box_portal_clip(portal->verts, 4, parent->planes, parent->plane_count, out);
}

/** Get the distance of a point to a segment.
 *
 * @param p The point
 * @param a Start of the segment
 * @param b End of the segment
 * @return The distance
 */
static float box_render_portal_marks_segment(
    const float *p,
    const float *a,
    const float *b)
{
    vec3 edge, to, nearest;
    glm_vec3_sub(ECS_CONST_CAST(float*, b), ECS_CONST_CAST(float*, a), edge);
    glm_vec3_sub(ECS_CONST_CAST(float*, p), ECS_CONST_CAST(float*, a), to);

    float length = glm_vec3_norm2(edge);
    float t = length > 0 ? glm_clamp(glm_vec3_dot(to, edge) / length, 0.0f, 1.0f) : 0.0f;

    glm_vec3_scale(edge, t, nearest);
    glm_vec3_add(nearest, ECS_CONST_CAST(float*, a), nearest);

    return glm_vec3_distance(ECS_CONST_CAST(float*, p), nearest);
}

/** Get the distance of the eye to the nearest point of a convex polygon.
 *
 * @param eye The eye
 * @param poly Corners of the polygon, in order
 * @param count Corners, at least 3
 * @return The distance
 */
static float box_render_portal_marks_nearest(
    const float *eye,
    const vec3 *poly,
    int32_t count)
{
    vec3 normal = {0, 0, 0}, to, edge, side;
    bool inside = true;
    float result = FLT_MAX;
    int32_t i;

    for (i = 0; i < count; i ++) {
        const float *a = poly[i];
        const float *b = poly[(i + 1) % count];

        normal[0] += (a[1] - b[1]) * (a[2] + b[2]);
        normal[1] += (a[2] - b[2]) * (a[0] + b[0]);
        normal[2] += (a[0] - b[0]) * (a[1] + b[1]);
    }

    for (i = 0; i < count; i ++) {
        const float *a = poly[i];
        const float *b = poly[(i + 1) % count];

        glm_vec3_sub(ECS_CONST_CAST(float*, b), ECS_CONST_CAST(float*, a), edge);
        glm_vec3_sub(ECS_CONST_CAST(float*, eye), ECS_CONST_CAST(float*, a), to);
        glm_vec3_cross(edge, to, side);
        inside = inside && glm_vec3_dot(side, normal) >= 0;
        result = glm_min(result, box_render_portal_marks_segment(eye, a, b));
    }

    float length = glm_vec3_norm(normal);
    if (inside && length > 0) {
        glm_vec3_sub(ECS_CONST_CAST(float*, eye), ECS_CONST_CAST(float*, poly[0]), to);
        result = fabsf(glm_vec3_dot(to, normal)) / length;
    }

    return result;
}

/** Check whether an entry shares the region of the eye: the sector of the eye, or one reached
 * only through openings the eye stands in.
 *
 * @param m The marks
 * @param at Index of the entry
 * @return Whether its pixels are in the region of the eye
 */
static bool box_render_portal_marks_at_eye(
    const box_render_portal_marks_t *m,
    int32_t at)
{
    bool result = true;

    while (result && m->entries[at].parent >= 0) {
        const box_portal_entry_t *e = &m->entries[at];

        result = e->standing;
        at = e->parent;
    }

    return result;
}

/** Give every entry its region and level and every region its stencil value.
 *
 * A sector gets a region the first time an entry of it can mark one, its later entries reuse it;
 * an entry the eye stands in, one without a visible opening or one past the last region keeps
 * the region of its parent. Only an entry that marks a region is one level behind its parent.
 *
 * An outdoor entry makes its region wet only when it is seen: one without a visible opening
 * shows no pixels, so it leaves the region of its parent dry.
 *
 * @param m The marks
 */
static void box_render_portal_marks_regions(
    box_render_portal_marks_t *m)
{
    bool wet[BOX_RENDER_PORTAL_REGIONS] = {0};
    int32_t i, regions = m->base + 1;
    vec3 clipped[BOX_PORTAL_POLY_MAX];

    for (i = 0; i < m->sector_count; i ++) {
        m->ids[i] = -1;
    }

    for (i = 0; i < m->count; i ++) {
        const box_portal_entry_t *e = &m->entries[i];
        bool known = e->sector >= 0 && e->sector < m->sector_count;

        if (known && box_render_portal_marks_at_eye(m, i)) {
            m->ids[e->sector] = m->base;
        }
    }

    for (i = 0; i < m->count; i ++) {
        const box_portal_entry_t *e = &m->entries[i];
        bool known = e->sector >= 0 && e->sector < m->sector_count;
        bool own = false;
        bool seen = true;

        m->region[i] = m->base;
        m->level[i] = 0;
        m->distance[i] = 0;
        m->visited[i] = false;

        if (e->parent < 0) {
            if (known && m->ids[e->sector] < 0) {
                m->ids[e->sector] = m->base;
            }
        } else {
            int32_t corners = box_render_portal_marks_clip(m, i, clipped);
            int32_t parent = m->region[e->parent];
            int32_t region = parent;

            if (!e->standing && corners >= 3) {
                if (known && m->ids[e->sector] >= 0) {
                    region = m->ids[e->sector];
                } else if (regions < BOX_RENDER_PORTAL_REGIONS) {
                    region = regions ++;

                    if (known) {
                        m->ids[e->sector] = region;
                    }
                }
            }

            own = region != parent;
            seen = e->standing || corners >= 3;
            m->region[i] = region;
            m->level[i] = m->level[e->parent] + (own ? 1 : 0);

            if (own) {
                m->distance[i] = box_render_portal_marks_nearest(m->eye, clipped, corners);
            }
        }

        m->own[i] = own;
        m->seen[i] = seen;
        if (e->sector == 0 && !e->sky_only && seen) {
            wet[m->region[i]] = true;
        }
    }

    m->regions = regions;
    for (i = 0; i < BOX_RENDER_PORTAL_REGIONS; i ++) {
        m->values[i] = (uint32_t)i | (wet[i] ? 0u : BOX_RENDER_STENCIL_DRY);
    }
}

/** Write per sector of the index what the view sees of it: the stencil value of its region and
 * the levels of its entries. A sector whose entries do not all share one region draws untested
 * in the nearest of their levels.
 *
 * @param m The marks
 * @param out Per sector of the index, receives what the view sees of it
 */
static void box_render_portal_marks_sectors(
    const box_render_portal_marks_t *m,
    box_render_portal_region_t *out)
{
    int32_t i;

    for (i = 0; i < m->sector_count; i ++) {
        out[i] = (box_render_portal_region_t){
            .value = 0,
            .tested = true,
            .levels = 0
        };
    }

    for (i = 0; i < m->count; i ++) {
        const box_portal_entry_t *e = &m->entries[i];
        uint8_t value = (uint8_t)m->values[m->region[i]];
        int32_t level = glm_min(m->level[i], BOX_RENDER_PORTAL_LEVELS - 1);
        box_render_portal_region_t *r;

        if (e->sector < 0 || e->sector >= m->sector_count) {
            continue;
        }

        r = &out[e->sector];
        if (!r->levels) {
            r->value = value;
        } else if (r->value != value) {
            r->tested = false;
        }

        r->levels |= (uint16_t)(1u << level);
    }
}

/** Append the mark of an entry: its clipped portal as a triangle fan.
 *
 * @param m The marks
 * @param at Index of the entry, which has a region of its own
 */
static void box_render_portal_marks_add(
    box_render_portal_marks_t *m,
    int32_t at)
{
    const box_portal_entry_t *e = &m->entries[at];
    vec3 clipped[BOX_PORTAL_POLY_MAX];
    int32_t i, corners = box_render_portal_marks_clip(m, at, clipped);
    box_render_portal_mark_t *mark = ecs_vec_append_t(NULL, &m->p->portal_marks,
        box_render_portal_mark_t);

    mark->first = ecs_vec_count(&m->p->portal_mark_verts);
    mark->count = (corners - 2) * 3;
    mark->parent = m->values[m->region[e->parent]];
    mark->child = m->values[m->region[at]];
    mark->level = glm_min(m->level[at], BOX_RENDER_PORTAL_LEVELS - 1);

    vec4 *verts = ecs_vec_grow_t(NULL, &m->p->portal_mark_verts, vec4, mark->count);

    for (i = 0; i < corners; i ++) {
        dvec3 world = { clipped[i][0], clipped[i][1], clipped[i][2] };
        box_dvec3_rel(world, m->p->origin, clipped[i]);
    }

    for (i = 1; i + 1 < corners; i ++) {
        glm_vec4(clipped[0], 1.0f, verts[0]);
        glm_vec4(clipped[i], 1.0f, verts[1]);
        glm_vec4(clipped[i + 1], 1.0f, verts[2]);
        verts += 3;
    }
}

/** Append the marks of the children of an entry, nearest first, each followed by the marks of
 * its own children.
 *
 * @param m The marks
 * @param at Index of the entry
 */
static void box_render_portal_marks_visit(
    box_render_portal_marks_t *m,
    int32_t at)
{
    int32_t i;

    for (;;) {
        int32_t next = -1;

        for (i = at + 1; i < m->count; i ++) {
            bool child = m->entries[i].parent == at && !m->visited[i];

            if (child && (next < 0 || m->distance[i] < m->distance[next])) {
                next = i;
            }
        }

        if (next < 0) {
            break;
        }

        m->visited[next] = true;
        if (m->own[next]) {
            box_render_portal_marks_add(m, next);
        }

        box_render_portal_marks_visit(m, next);
    }
}

/** Find the plane the water of a view is clipped by: when the eye stands in an opening
 * between an indoor sector and the outdoors, both share its region, so the stencil cannot keep the
 * water out of the indoor sector. Behind that opening the shader drops what lies in a sector.
 *
 * @param m The marks, whose regions are given
 * @param v The view, whose water_clip is set, all zero when the water is not clipped
 */
static void box_render_portal_marks_water_clip(
    const box_render_portal_marks_t *m,
    box_render_view_t *v)
{
    int32_t i;

    for (i = 0; i < m->count; i ++) {
        const box_portal_entry_t *e = &m->entries[i];

        if (e->parent < 0 || m->region[i] != m->base) {
            continue;
        }

        const box_portal_entry_t *parent = &m->entries[e->parent];
        const box_portal_portal_t *portal = &m->portals[e->via];
        bool outdoors = e->sector == 0;

        if (!e->standing || outdoors == (parent->sector == 0)) {
            continue;
        }

        float side = portal->back == 0 ? 1.0f : -1.0f;

        if (portal->front != 0 && portal->back != 0) {
            continue;
        }

        v->water_clip[0] = portal->normal[0] * side;
        v->water_clip[1] = portal->normal[1] * side;
        v->water_clip[2] = portal->normal[2] * side;
        v->water_clip[3] = (float)(((double)portal->d + (double)portal->normal[0] *
            m->p->origin[0] + (double)portal->normal[1] * m->p->origin[1] +
            (double)portal->normal[2] * m->p->origin[2]) * side);
        break;
    }
}

/** Get whether an entry is the first outdoors its chain of portals reaches, from an eye in a
 * sector: past it the chain may lead on through the rooms of another ship.
 *
 * @param m The marks
 * @param at Index of the entry, which shows the outdoors
 * @return Whether it is
 */
static bool box_render_portal_marks_window(
    const box_render_portal_marks_t *m,
    int32_t at)
{
    int32_t i = m->entries[at].parent;
    bool result = i >= 0;

    for (; i >= 0 && result; i = m->entries[i].parent) {
        result = m->entries[i].sector != 0;
    }

    return result;
}

/** Get the view z of the farthest corner of the portal an entry was reached through.
 *
 * @param m The marks
 * @param at Index of the entry, not one of the eye
 * @param v The view
 * @return The view z, smaller is farther
 */
static float box_render_portal_marks_depth(
    const box_render_portal_marks_t *m,
    int32_t at,
    const box_render_view_t *v)
{
    const box_portal_portal_t *portal = &m->portals[m->entries[at].via];
    const vec4 *view = v->view_matrix;
    float result = 0.0f;
    int32_t i;

    for (i = 0; i < 4; i ++) {
        dvec3 world = { portal->verts[i][0], portal->verts[i][1], portal->verts[i][2] };
        vec3 p;

        box_dvec3_rel(world, m->p->origin, p);
        result = glm_min(result, view[0][2] * p[0] + view[1][2] * p[1] + view[2][2] * p[2] +
            view[3][2]);
    }

    return result;
}

void box_render_portal_marks(
    const box_portal_index_t *index,
    const box_portal_vis_t *vis,
    const float *eye,
    box_render_packet_t *p,
    box_render_view_t *v)
{
    int32_t i, count = ecs_vec_count(&vis->entries);
    box_render_portal_marks_t m = {
        .portals = ecs_vec_first_t(&index->portals, box_portal_portal_t),
        .entries = ecs_vec_first_t(&vis->entries, box_portal_entry_t),
        .count = count,
        .eye = eye,
        .sector_count = ecs_vec_count(&index->sector->sectors),
        .base = v->region_base,
        .p = p
    };

    v->mark_first = ecs_vec_count(&p->portal_marks);
    v->mark_count = 0;
    v->region_first = ecs_vec_count(&p->portal_regions);
    v->region_count = 0;
    v->region_end = v->region_base + 1;
    v->outdoor_regions = 0;
    v->window_depth = 0.0f;
    v->stencil_clear = (uint32_t)v->region_base;
    glm_vec4_zero(v->water_clip);
    if (!count) {
        goto done;
    }

    m.region = ecs_os_malloc_n(int32_t, count);
    m.level = ecs_os_malloc_n(int32_t, count);
    m.own = ecs_os_malloc_n(bool, count);
    m.seen = ecs_os_malloc_n(bool, count);
    m.distance = ecs_os_malloc_n(float, count);
    m.visited = ecs_os_malloc_n(bool, count);
    m.ids = ecs_os_malloc_n(int32_t, m.sector_count + 1);

    box_render_portal_marks_regions(&m);
    box_render_portal_marks_water_clip(&m, v);
    v->region_end = m.regions;
    v->stencil_clear = m.values[m.base];

    for (i = 0; i < count; i ++) {
        if (m.entries[i].parent < 0) {
            box_render_portal_marks_visit(&m, i);
        }
    }

    v->mark_count = ecs_vec_count(&p->portal_marks) - v->mark_first;

    if ((v->mark_count || v->outer) && m.sector_count) {
        box_render_portal_region_t *regions = ecs_vec_grow_t(NULL, &p->portal_regions,
            box_render_portal_region_t, m.sector_count);

        box_render_portal_marks_sectors(&m, regions);
        v->region_count = m.sector_count;

        for (i = 0; i < count; i ++) {
            const box_sector_t *a = ecs_vec_get_t(&index->sector->sectors, box_sector_t,
                m.entries[i].sector);

            if ((m.entries[i].sector == 0 || a->apart) && m.seen[i]) {
                v->outdoor_regions |= 1ull << m.region[i];
                regions[m.entries[i].sector].sky |= 1ull << m.region[i];
                if (box_render_portal_marks_window(&m, i)) {
                    v->window_depth = glm_min(v->window_depth,
                        box_render_portal_marks_depth(&m, i, v) - BOX_RENDER_WINDOW_PAST);
                }
            }
        }
    }

    ecs_os_free(m.region);
    ecs_os_free(m.level);
    ecs_os_free(m.own);
    ecs_os_free(m.seen);
    ecs_os_free(m.distance);
    ecs_os_free(m.visited);
    ecs_os_free(m.ids);
done:
    return;
}

bool box_render_portal_marks_opening(
    const box_portal_portal_t *warp,
    const float *eye,
    box_render_packet_t *p,
    const box_render_view_t *outer,
    box_render_view_t *v)
{
    static const int32_t corners[BOX_RENDER_OPENING_VERTS] = { 0, 1, 2, 0, 2, 3 };
    const box_render_portal_region_t *around = outer->region_count
        ? ecs_vec_get_t(&p->portal_regions, box_render_portal_region_t,
            outer->region_first + warp->front)
        : NULL;
    float side = glm_vec3_dot(ECS_CONST_CAST(float*, warp->normal),
        ECS_CONST_CAST(float*, eye)) + warp->d;
    float near_ = outer->camera_data.near_;
    float behind = fabsf(side) < BOX_RENDER_OPENING_BEHIND * near_
        ? BOX_RENDER_OPENING_BEHIND * near_ : 0.0f;
    bool result = !around || around->levels;
    int32_t i, k;

    if (!result) {
        goto done;
    }

    behind -= BOX_RENDER_OPENING_BEFORE * near_;
    v->opening_parent = around ? around->value : outer->stencil_clear;
    v->opening_first = ecs_vec_count(&p->portal_mark_verts);
    vec4 *verts = ecs_vec_grow_t(NULL, &p->portal_mark_verts, vec4, BOX_RENDER_OPENING_VERTS);
    for (i = 0; i < BOX_RENDER_OPENING_VERTS; i ++) {
        dvec3 at;
        vec3 vert;

        for (k = 0; k < 3; k ++) {
            at[k] = (double)warp->verts[corners[i]][k] + (double)(warp->normal[k] * behind);
        }

        box_portal_warp_point(&warp->warp, at, at);
        box_dvec3_rel(at, p->origin, vert);
        glm_vec4(vert, 1.0f, verts[i]);
    }
done:
    return result;
}

bool box_render_portal_outdoors(
    const box_render_view_t *v)
{
    return !v->sealed && (v->region_count <= 0 || v->outdoor_regions != 0);
}
