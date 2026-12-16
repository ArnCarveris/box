/**
 * @file render/debug_portals.c
 * @brief Lines of the portal world of a view (PortalDebug).
 */

#include "debug_portals.h"
#include <math.h>

/** Distance along the view of a frozen camera its frustum is drawn to */
#define BOX_RENDER_DEBUG_FROZEN_REACH (40.0f)

/** Length the rays of a frozen camera are drawn past the corners of a portal */
#define BOX_RENDER_DEBUG_FROZEN_PAST (6.0f)

/** Add a line from a world point to another to the lines of a view, drawn relative to the
 * render origin.
 *
 * @param p The packet
 * @param v The view
 * @param a Start of the line
 * @param b End of the line
 * @param style BOX_RENDER_DEBUG_STYLE_* of the line
 */
static void box_render_debug_segment(
    box_render_packet_t *p,
    box_render_view_t *v,
    const float *a,
    const float *b,
    uint32_t style)
{
    vec3 along;
    glm_vec3_sub(ECS_CONST_CAST(float*, b), ECS_CONST_CAST(float*, a), along);

    if (glm_vec3_norm2(along) > 1e-12f && v->portal_debug_count < BOX_VIEW_DEBUG_BOXES_MAX) {
        mat4 pose;
        glm_mat4_identity(pose);
        glm_vec3_copy(along, pose[0]);
        dvec3 world = { a[0], a[1], a[2] };
        box_dvec3_rel(world, p->origin, pose[3]);
        ecs_os_memcpy(ecs_vec_append_t(NULL, &p->portal_debug_poses, mat4), pose,
            ECS_SIZEOF(mat4));

        box_render_debug_box_t *box = ecs_vec_append_t(NULL, &p->portal_debug_boxes,
            box_render_debug_box_t);
        ecs_os_memset_t(box, 0, box_render_debug_box_t);
        glm_vec3_copy((vec3){1, 0, 0}, box->max);
        box->style = style;
        box->pose = (uint32_t)v->portal_pose_count;
        v->portal_pose_count ++;
        v->portal_debug_count ++;
    }
}

/** Add the outline of a polygon to the lines of a view.
 *
 * @param p The packet
 * @param v The view
 * @param verts Corners of the polygon, in order
 * @param count Corners
 * @param style BOX_RENDER_DEBUG_STYLE_* of the lines
 */
static void box_render_debug_loop(
    box_render_packet_t *p,
    box_render_view_t *v,
    const vec3 *verts,
    int32_t count,
    uint32_t style)
{
    int32_t i;

    for (i = 0; i < count; i ++) {
        box_render_debug_segment(p, v, verts[i], verts[(i + 1) % count], style);
    }
}

/** Get a corner of the volume of a space where it is now. The outline of a space a mover
 * carries stays at the rest of the mover, so the corner is placed with the mover's transform.
 *
 * @param mover The mover of the space, NULL when it does not move
 * @param point Corner of the outline, x and z
 * @param y Height of the corner
 * @param out Receives the corner
 */
static void box_render_debug_space_corner(
    const box_portal_mover_t *mover,
    const float *point,
    float y,
    vec3 out)
{
    vec3 at = { point[0], y, point[1] };

    if (mover) {
        glm_mat4_mulv3(ECS_CONST_CAST(vec4*, mover->delta), at, 1.0f, out);
    } else {
        glm_vec3_copy(at, out);
    }
}

/** Add the volume of a space to the lines of a view: its outline at the floor and at the
 * ceiling and an edge at each corner. The volume of a space a mover carries goes where the
 * mover is.
 *
 * @param index The index
 * @param at Index of the space in the index
 * @param p The packet
 * @param v The view
 * @param style BOX_RENDER_DEBUG_STYLE_* of the lines
 */
static void box_render_debug_space(
    const box_portal_index_t *index,
    int32_t at,
    box_render_packet_t *p,
    box_render_view_t *v,
    uint32_t style)
{
    const box_portal_space_t *space = ecs_vec_get_t(&index->spaces, box_portal_space_t, at);
    const box_portal_mover_t *mover = NULL;

    if (space->mover >= 0) {
        mover = ecs_vec_get_t(&index->movers, box_portal_mover_t, space->mover);
    }

    if (mover && mover->moved) {
        space = ecs_vec_get_t(&index->rest_spaces, box_portal_space_t, at);
    } else {
        mover = NULL;
    }

    const vec2 *points = ecs_vec_get_t(&index->points, vec2, space->point_first);
    int32_t i, count = space->point_count;

    for (i = 0; i < count; i ++) {
        const float *a = points[i];
        const float *b = points[(i + 1) % count];
        vec3 floor_a, floor_b, top_a, top_b;

        box_render_debug_space_corner(mover, a, space->y, floor_a);
        box_render_debug_space_corner(mover, b, space->y, floor_b);
        box_render_debug_space_corner(mover, a, space->top, top_a);
        box_render_debug_space_corner(mover, b, space->top, top_b);

        box_render_debug_segment(p, v, floor_a, floor_b, style);
        box_render_debug_segment(p, v, top_a, top_b, style);
        box_render_debug_segment(p, v, floor_a, top_a, style);
    }
}

/** Check whether an entry before another one holds the same space.
 *
 * @param entries The entries of the traversal
 * @param at Index of the entry
 * @return Whether an earlier entry has its space
 */
static bool box_render_debug_repeats(
    const box_portal_entry_t *entries,
    int32_t at)
{
    bool result = false;
    int32_t i;

    for (i = 0; i < at && !result; i ++) {
        result = entries[i].space == entries[at].space;
    }

    return result;
}

/** Get the style of a portal on the side of a space the traversal reached.
 *
 * @param p The portal
 * @param entries The entries of the traversal
 * @param count Entries
 * @param index Index of the portal in the index
 * @return BOX_RENDER_DEBUG_STYLE_* of its outline
 */
static uint32_t box_render_debug_portal_style(
    const box_portal_portal_t *p,
    const box_portal_entry_t *entries,
    int32_t count,
    int32_t index)
{
    uint32_t result = p->open < BOX_PORTAL_SHUT ? BOX_RENDER_DEBUG_STYLE_PORTAL_SHUT :
        BOX_RENDER_DEBUG_STYLE_PORTAL_LEFT_OUT;
    bool passed = false;
    int32_t i;

    for (i = 0; i < count; i ++) {
        if (entries[i].via == index && !passed) {
            passed = !entries[i].sky_only;
            result = passed ? BOX_RENDER_DEBUG_STYLE_PORTAL_PASSED :
                BOX_RENDER_DEBUG_STYLE_PORTAL_SKY;
        }
    }

    return result;
}

/** Add the outlines of the portals on the sides of the spaces a traversal reached, each once.
 *
 * @param index The index
 * @param vis What the camera saw
 * @param p The packet
 * @param v The view
 */
static void box_render_debug_portal_outlines(
    const box_portal_index_t *index,
    const box_portal_vis_t *vis,
    box_render_packet_t *p,
    box_render_view_t *v)
{
    const box_portal_entry_t *entries = ecs_vec_first_t(&vis->entries, box_portal_entry_t);
    const box_portal_portal_t *portals = ecs_vec_first_t(&index->portals, box_portal_portal_t);
    const int32_t *links = ecs_vec_first_t(&index->links, int32_t);
    int32_t i, k, count = ecs_vec_count(&vis->entries);
    int32_t total = ecs_vec_count(&index->portals);
    bool *drawn = total ? ecs_os_calloc_n(bool, total) : NULL;

    for (i = 0; i < count; i ++) {
        const box_portal_space_t *space = ecs_vec_get_t(&index->spaces, box_portal_space_t,
            entries[i].space);

        if (box_render_debug_repeats(entries, i)) {
            continue;
        }

        for (k = 0; k < space->link_count; k ++) {
            int32_t at = links[space->link_first + k];

            if (!drawn[at]) {
                drawn[at] = true;
                box_render_debug_loop(p, v, portals[at].verts, 4,
                    box_render_debug_portal_style(&portals[at], entries, count, at));
            }
        }
    }

    ecs_os_free(drawn);
}

/** Add the outlines of every portal of the scene of a view, in the style of what a traversal
 * did with each: also the ones of the spaces it did not reach.
 *
 * @param index The index
 * @param vis What the camera saw
 * @param p The packet
 * @param v The view, whose scene the portals are of
 */
static void box_render_debug_portal_outlines_all(
    const box_portal_index_t *index,
    const box_portal_vis_t *vis,
    box_render_packet_t *p,
    box_render_view_t *v)
{
    const box_portal_entry_t *entries = ecs_vec_first_t(&vis->entries, box_portal_entry_t);
    const box_portal_portal_t *portals = ecs_vec_first_t(&index->portals, box_portal_portal_t);
    int32_t i, count = ecs_vec_count(&vis->entries);
    int32_t total = ecs_vec_count(&index->portals);

    for (i = 0; i < total; i ++) {
        if (portals[i].scene == v->scene) {
            box_render_debug_loop(p, v, portals[i].verts, 4,
                box_render_debug_portal_style(&portals[i], entries, count, i));
        }
    }
}

/** Check whether a traversal reached a space.
 *
 * @param vis What the camera saw
 * @param space Index of the space in the index
 * @return Whether an entry holds the space
 */
static bool box_render_debug_reached(
    const box_portal_vis_t *vis,
    int32_t space)
{
    const box_portal_entry_t *entries = ecs_vec_first_t(&vis->entries, box_portal_entry_t);
    int32_t i, count = ecs_vec_count(&vis->entries);
    bool result = false;

    for (i = 0; i < count && !result; i ++) {
        result = entries[i].space == space;
    }

    return result;
}

/** Add the volumes of the spaces of the scene of a view a traversal did not reach. The outdoors
 * has no volume.
 *
 * @param index The index
 * @param vis What the camera saw
 * @param p The packet
 * @param v The view, whose scene the spaces are of
 */
static void box_render_debug_unseen_spaces(
    const box_portal_index_t *index,
    const box_portal_vis_t *vis,
    box_render_packet_t *p,
    box_render_view_t *v)
{
    int32_t i, total = ecs_vec_count(&index->spaces);

    for (i = 1; i < total; i ++) {
        const box_portal_space_t *space = ecs_vec_get_t(&index->spaces, box_portal_space_t, i);

        if (space->scene == v->scene && !box_render_debug_reached(vis, i)) {
            box_render_debug_space(index, i, p, v, BOX_RENDER_DEBUG_STYLE_SPACE_UNSEEN);
        }
    }
}

/** Add the part of each portal the traversal looked through that the frustum of its entry
 * left.
 *
 * @param index The index
 * @param vis What the camera saw
 * @param p The packet
 * @param v The view
 */
static void box_render_debug_clipped(
    const box_portal_index_t *index,
    const box_portal_vis_t *vis,
    box_render_packet_t *p,
    box_render_view_t *v)
{
    const box_portal_entry_t *entries = ecs_vec_first_t(&vis->entries, box_portal_entry_t);
    int32_t i, count = ecs_vec_count(&vis->entries);

    for (i = 0; i < count; i ++) {
        vec3 clipped[BOX_PORTAL_POLY_MAX];
        int32_t corners = 0;

        if (entries[i].parent >= 0 && entries[i].via >= 0) {
            const box_portal_entry_t *parent = &entries[entries[i].parent];
            const box_portal_portal_t *portal = ecs_vec_get_t(&index->portals,
                box_portal_portal_t, entries[i].via);

            corners = box_portal_clip(portal->verts, 4, parent->planes, parent->plane_count,
                clipped);
        }

        if (corners >= 3) {
            box_render_debug_loop(p, v, clipped, corners, BOX_RENDER_DEBUG_STYLE_CLIPPED);
        }
    }
}

/** Add the occluders of the spaces a traversal reached.
 *
 * @param index The index
 * @param vis What the camera saw
 * @param eye The eye, which the occluders that face it turn to
 * @param p The packet
 * @param v The view
 */
static void box_render_debug_occluders(
    const box_portal_index_t *index,
    const box_portal_vis_t *vis,
    const float *eye,
    box_render_packet_t *p,
    box_render_view_t *v)
{
    const box_portal_entry_t *entries = ecs_vec_first_t(&vis->entries, box_portal_entry_t);
    const box_portal_occluder_t *occluders = ecs_vec_first_t(&index->occluders,
        box_portal_occluder_t);
    int32_t i, k, count = ecs_vec_count(&vis->entries);
    int32_t total = ecs_vec_count(&index->occluders);

    for (k = 0; k < total; k ++) {
        bool reached = false;

        for (i = 0; i < count && !reached; i ++) {
            reached = entries[i].space == occluders[k].space;
        }

        if (reached) {
            vec3 verts[4], min, max, normal;

            box_portal_occluder_corners(&occluders[k], eye, normal, verts, min, max);
            box_render_debug_loop(p, v, verts, 4, BOX_RENDER_DEBUG_STYLE_OCCLUDER);
        }
    }
}

/** Get the corner of a frustum where two of its side planes meet, at a distance along its view.
 *
 * @param camera The camera
 * @param a One side plane
 * @param b The side plane next to it
 * @param forward Direction the camera looks in
 * @param out Receives the corner
 */
static void box_render_debug_frozen_corner(
    const box_portal_camera_t *camera,
    int32_t a,
    int32_t b,
    const vec3 forward,
    vec3 out)
{
    vec3 along;
    float ahead;

    glm_vec3_cross(ECS_CONST_CAST(float*, camera->planes[a]),
        ECS_CONST_CAST(float*, camera->planes[b]), along);
    ahead = glm_vec3_dot(along, ECS_CONST_CAST(float*, forward));

    if (fabsf(ahead) < 1e-6f) {
        glm_vec3_copy(ECS_CONST_CAST(float*, forward), along);
        ahead = 1;
    }

    glm_vec3_scale(along, BOX_RENDER_DEBUG_FROZEN_REACH / ahead, along);
    glm_vec3_add(ECS_CONST_CAST(float*, camera->eye), along, out);
}

/** Add the frustum of a frozen traversal and the cones its eye looks through the portals with:
 * each clipped portal, the rays from the eye through its corners and on past it.
 *
 * @param index The index
 * @param vis What the frozen camera saw
 * @param camera The frozen camera
 * @param p The packet
 * @param v The view
 */
static void box_render_debug_frozen(
    const box_portal_index_t *index,
    const box_portal_vis_t *vis,
    const box_portal_camera_t *camera,
    box_render_packet_t *p,
    box_render_view_t *v)
{
    const box_portal_entry_t *entries = ecs_vec_first_t(&vis->entries, box_portal_entry_t);
    int32_t i, k, count = ecs_vec_count(&vis->entries);
    vec3 forward = {0, 0, 0}, corners[4];

    for (i = 0; i < 4; i ++) {
        glm_vec3_add(forward, ECS_CONST_CAST(float*, camera->planes[i]), forward);
    }

    glm_vec3_normalize(forward);

    box_render_debug_frozen_corner(camera, 0, 2, forward, corners[0]);
    box_render_debug_frozen_corner(camera, 2, 1, forward, corners[1]);
    box_render_debug_frozen_corner(camera, 1, 3, forward, corners[2]);
    box_render_debug_frozen_corner(camera, 3, 0, forward, corners[3]);

    for (i = 0; i < 4; i ++) {
        box_render_debug_segment(p, v, camera->eye, corners[i], BOX_RENDER_DEBUG_STYLE_FROZEN);
    }

    box_render_debug_loop(p, v, corners, 4, BOX_RENDER_DEBUG_STYLE_FROZEN);

    for (i = 0; i < count; i ++) {
        vec3 clipped[BOX_PORTAL_POLY_MAX];
        int32_t corner_count = 0;

        if (entries[i].parent >= 0 && entries[i].via >= 0) {
            const box_portal_entry_t *parent = &entries[entries[i].parent];
            const box_portal_portal_t *portal = ecs_vec_get_t(&index->portals,
                box_portal_portal_t, entries[i].via);

            corner_count = box_portal_clip(portal->verts, 4, parent->planes,
                parent->plane_count, clipped);
        }

        if (corner_count >= 3) {
            box_render_debug_loop(p, v, clipped, corner_count, BOX_RENDER_DEBUG_STYLE_CLIPPED);
        }

        for (k = 0; k < corner_count; k ++) {
            vec3 ray, past;

            glm_vec3_sub(clipped[k], ECS_CONST_CAST(float*, camera->eye), ray);
            glm_vec3_normalize(ray);
            glm_vec3_scale(ray, BOX_RENDER_DEBUG_FROZEN_PAST, ray);
            glm_vec3_add(clipped[k], ray, past);

            box_render_debug_segment(p, v, camera->eye, clipped[k],
                BOX_RENDER_DEBUG_STYLE_FROZEN);
            box_render_debug_segment(p, v, clipped[k], past, BOX_RENDER_DEBUG_STYLE_FROZEN);
        }
    }
}

void box_render_debug_portals(
    const box_portal_index_t *index,
    const box_portal_vis_t *vis,
    const float *eye,
    const PortalDebug *settings,
    const box_portal_camera_t *frozen,
    box_render_packet_t *p,
    box_render_view_t *v)
{
    int32_t i, count = ecs_vec_count(&vis->entries);
    const box_portal_entry_t *entries = ecs_vec_first_t(&vis->entries, box_portal_entry_t);

    v->portal_debug_first = ecs_vec_count(&p->portal_debug_boxes);
    v->portal_debug_count = 0;
    v->portal_pose_first = ecs_vec_count(&p->portal_debug_poses);
    v->portal_pose_count = 0;

    if (settings->spaces) {
        for (i = 0; i < count; i ++) {
            if (!box_render_debug_repeats(entries, i)) {
                box_render_debug_space(index, entries[i].space, p, v,
                    entries[i].space == vis->root ? BOX_RENDER_DEBUG_STYLE_SPACE_HERE :
                        BOX_RENDER_DEBUG_STYLE_SPACE_SEEN);
            }
        }

        if (frozen) {
            box_render_debug_unseen_spaces(index, vis, p, v);
        }
    }

    if (settings->lines) {
        if (frozen) {
            box_render_debug_portal_outlines_all(index, vis, p, v);
        } else {
            box_render_debug_portal_outlines(index, vis, p, v);
        }

        box_render_debug_clipped(index, vis, p, v);
    }

    if (settings->occluders) {
        box_render_debug_occluders(index, vis, eye, p, v);
    }

    if (frozen) {
        box_render_debug_frozen(index, vis, frozen, p, v);
    }
}

void box_render_debug_portals_append(
    box_render_packet_t *p,
    const box_render_view_t *v,
    int32_t *count,
    int32_t *poses)
{
    int32_t i, room = BOX_VIEW_DEBUG_BOXES_MAX - *count;
    int32_t n = v->portal_debug_count < room ? v->portal_debug_count : room;

    for (i = 0; i < n; i ++) {
        box_render_debug_box_t *box = ecs_vec_append_t(NULL, &p->debug_boxes,
            box_render_debug_box_t);
        *box = *ecs_vec_get_t(&p->portal_debug_boxes, box_render_debug_box_t,
            v->portal_debug_first + i);
        box->pose += (uint32_t)*poses;
    }

    for (i = 0; i < n; i ++) {
        ecs_os_memcpy(ecs_vec_append_t(NULL, &p->debug_poses, mat4), ecs_vec_get_t(
            &p->portal_debug_poses, mat4, v->portal_pose_first + i), ECS_SIZEOF(mat4));
    }

    *count += n;
    *poses += n;
}
