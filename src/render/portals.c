/**
 * @file render/portals.c
 * @brief Gives every view that culls by portals the visibility block of what its camera sees
 * of the sectors of its scene, and writes its PortalStatus.
 *
 * The traversal runs with a frustum at least as wide as the view renders with. The cull pass
 * still tests the frustum of the view itself, so the wider one draws nothing more.
 *
 * A frozen traversal still culls, but has no portal marks: they only fit the eye it ran from.
 * It stays in the frame of the sector it froze in, which a mover may carry
 * (box_portal_frozen_placed).
 */

#include "portals.h"
#include "portal_marks.h"
#include "debug_portals.h"
#include "../portal/portal.h"

/** Aspect ratio of the traversal frustum when no surface knows its size */
#define BOX_RENDER_PORTALS_ASPECT (4.0f)

/** Factor the widest aspect ratio of the surfaces is widened by, for a surface that resizes */
#define BOX_RENDER_PORTALS_MARGIN (1.25f)

/** Get the aspect ratio the traversal frustums are built with: wider than every surface.
 *
 * @param world The world
 * @return The aspect ratio
 */
static float box_render_portals_aspect(
    const ecs_world_t *world)
{
    float result = 0;
    int32_t i;

    if (ecs_id(SurfaceStatus)) {
        ecs_iter_t it = ecs_each_id(world, ecs_id(SurfaceStatus));
        while (ecs_each_next(&it)) {
            const SurfaceStatus *status = ecs_field(&it, SurfaceStatus, 0);

            for (i = 0; i < it.count; i ++) {
                if (status[i].render_width > 0 && status[i].render_height > 0) {
                    result = glm_max(result, (float)status[i].render_width /
                        (float)status[i].render_height);
                }
            }
        }
    }

    result = result > 0 ? result * BOX_RENDER_PORTALS_MARGIN : BOX_RENDER_PORTALS_ASPECT;

    return result;
}

/** Count the sectors a traversal sees, the outdoors included.
 *
 * @param vis The traversal
 * @return Sectors with an entry
 */
static int32_t box_render_portals_sectors(
    const box_portal_vis_t *vis)
{
    const box_portal_entry_t *entries = ecs_vec_first_t(&vis->entries, box_portal_entry_t);
    int32_t i, k, count = ecs_vec_count(&vis->entries), result = 0;

    for (i = 0; i < count; i ++) {
        bool counted = false;

        for (k = 0; k < i && !counted; k ++) {
            counted = entries[k].sector == entries[i].sector;
        }

        result += counted ? 0 : 1;
    }

    return result;
}

/** Write the PortalStatus of a view when it changed.
 *
 * @param world The world
 * @param stage The stage of the system, which the status is set through
 * @param view The view entity
 * @param index The index
 * @param vis What its camera saw
 * @param current Index of the sector that holds the camera now
 * @param culling Whether the view culls by it
 * @param frozen Whether the traversal is from the camera as it was when it froze
 */
static void box_render_portals_status(
    const ecs_world_t *world,
    ecs_world_t *stage,
    ecs_entity_t view,
    const box_portal_index_t *index,
    const box_portal_vis_t *vis,
    int32_t current,
    bool culling,
    bool frozen)
{
    const PortalStatus *last = ecs_get(world, view, PortalStatus);
    PortalStatus status = {
        .sector = ecs_vec_get_t(&index->sector->sectors, box_sector_t, vis->root)->entity,
        .current_sector = ecs_vec_get_t(&index->sector->sectors, box_sector_t, current)->entity,
        .sectors = box_render_portals_sectors(vis),
        .entries = ecs_vec_count(&vis->entries),
        .portals_tested = vis->tested,
        .portals_passed = vis->passed,
        .portals_closed = vis->closed,
        .outdoors = vis->sky,
        .culling = culling,
        .frozen = frozen,
        .truncated = vis->truncated
    };

    bool same = last && last->sector == status.sector &&
        last->current_sector == status.current_sector && last->sectors == status.sectors &&
        last->entries == status.entries &&
        last->portals_tested == status.portals_tested &&
        last->portals_passed == status.portals_passed &&
        last->portals_closed == status.portals_closed &&
        last->outdoors == status.outdoors && last->culling == status.culling &&
        last->frozen == status.frozen && last->truncated == status.truncated;

    if (!same) {
        ecs_set_ptr(stage, view, PortalStatus, &status);
    }
}

/** Check whether the traversal of a view is wanted: to cull by it, to draw its lines or to
 * keep it.
 *
 * @param view The view
 * @return Whether the view needs what its camera sees of the portal world
 */
static bool box_render_portals_wanted(
    const View *view)
{
    const PortalDebug *debug = &view->debug.portal;

    return (view->culling.enabled && view->culling.portals) || view->culling.freeze_portals ||
        debug->lines || debug->sectors || debug->occluders;
}

/** Write the PortalTree of a view when it changed.
 *
 * @param world The world
 * @param stage The stage of the system, which the tree is set through
 * @param view The view entity
 * @param index The index
 * @param vis What its camera saw
 */
static void box_render_portals_tree(
    const ecs_world_t *world,
    ecs_world_t *stage,
    ecs_entity_t view,
    const box_portal_index_t *index,
    const box_portal_vis_t *vis)
{
    const box_portal_entry_t *entries = ecs_vec_first_t(&vis->entries, box_portal_entry_t);
    const box_sector_t *sectors = ecs_vec_first_t(&index->sector->sectors, box_sector_t);
    const box_portal_portal_t *portals = ecs_vec_first_t(&index->portals, box_portal_portal_t);
    const PortalTree *current = ecs_get(world, view, PortalTree);
    PortalTree tree;
    int32_t i, count = ecs_vec_count(&vis->entries);

    ecs_os_memset_t(&tree, 0, PortalTree);
    tree.count = count < BOX_PORTAL_TREE_MAX ? count : BOX_PORTAL_TREE_MAX;

    for (i = 0; i < tree.count; i ++) {
        tree.entries[i].sector = sectors[entries[i].sector].entity;
        tree.entries[i].via = entries[i].via >= 0 ? portals[entries[i].via].entity : 0;
        tree.entries[i].depth = entries[i].depth;
        tree.entries[i].sky_only = entries[i].sky_only;
    }

    if (!current || ecs_os_memcmp(current, &tree, ECS_SIZEOF(PortalTree))) {
        ecs_set_ptr(stage, view, PortalTree, &tree);
    }
}

/** Get the world position of the eye of a view, whose camera is relative to the render origin.
 *
 * @param p The packet
 * @param v The view
 * @param out Receives the eye
 */
static void box_render_portals_eye(
    const box_render_packet_t *p,
    const box_render_view_t *v,
    vec3 out)
{
    int32_t i;
    for (i = 0; i < 3; i ++) {
        out[i] = (float)(p->origin[i] + (double)v->camera_transform[3][i]);
    }
}

/** Build the traversal camera of a view: its frustum at an aspect ratio and its eye.
 *
 * The view is relative to the render origin of the packet, the camera to the world.
 *
 * @param p The packet
 * @param v The view, with its camera data, view matrix and camera transform
 * @param aspect The aspect ratio of the frustum, widened to the one of the camera
 * @param camera Receives the traversal camera
 */
static void box_render_portals_camera(
    const box_render_packet_t *p,
    const box_render_view_t *v,
    float aspect,
    box_portal_camera_t *camera)
{
    const Camera *c = &v->camera_data;
    mat4 proj, view, view_proj;
    vec3 eye;

    box_render_portals_eye(p, v, eye);
    box_camera_projection(c, glm_max(aspect, c->aspect_ratio), 1.0f, proj);
    glm_mat4_copy(ECS_CONST_CAST(vec4*, v->view_matrix), view);
    glm_translate(view, (vec3){ (float)-p->origin[0], (float)-p->origin[1],
        (float)-p->origin[2] });
    glm_mat4_mul(proj, view, view_proj);
    box_portal_camera_init(camera, view_proj, eye);
}

/** Set the near clip of a view from a plane, made relative to the render origin.
 *
 * @param p The packet
 * @param plane The plane in world space
 * @param v The view
 */
static void box_render_portals_clip(
    const box_render_packet_t *p,
    const double plane[4],
    box_render_view_t *v)
{
    double offset = plane[3];
    int32_t i;

    for (i = 0; i < 3; i ++) {
        v->near_clip[i] = (float)plane[i];
        offset += plane[i] * p->origin[i];
    }

    v->near_clip[3] = (float)offset;
}

/** Light a view as the sector its eye is in asks: the LightSettings of the sector, when it has
 * them, replace View.lighting, and an apart sector is the place of the view, whose own sun and
 * sky stand in for those of the scene.
 *
 * Runs before the extracts of the lights, the environment and the atmosphere, which read the
 * settings from the packet.
 *
 * @param world The world
 * @param index The portal index
 * @param sector Index of the sector of the eye, 0 for the outdoors
 * @param v The view
 */
static void box_render_portals_light(
    const ecs_world_t *world,
    const box_portal_index_t *index,
    int32_t sector,
    box_render_view_t *v)
{
    const box_sector_t *in = sector > 0
        ? ecs_vec_get_t(&index->sector->sectors, box_sector_t, sector)
        : NULL;
    ecs_entity_t e = in ? in->entity : 0;
    const LightSettings *lighting = e && ecs_is_alive(world, e)
        ? ecs_get(world, e, LightSettings)
        : NULL;

    if (lighting) {
        box_render_view_light(world, v, lighting);
    }

    if (in && in->apart) {
        v->place = e;
    }
}

/** Take the transform of a camera through a warp.
 *
 * @param p The packet, whose origin both transforms are relative to
 * @param warp The transform of the warp
 * @param m The columns of the camera transform
 * @param out Receives the columns of the transform on the other side
 */
static void box_render_portals_warped(
    const box_render_packet_t *p,
    const box_portal_warp_t *warp,
    const mat4 m,
    mat4 out)
{
    dvec3 at;
    int32_t i;

    glm_mat4_identity(out);
    for (i = 0; i < 3; i ++) {
        box_portal_warp_vector(warp, m[i], out[i]);
        at[i] = p->origin[i] + (double)m[3][i];
    }

    box_portal_warp_point(warp, at, at);
    box_dvec3_rel(at, p->origin, out[3]);
}

/** Fill a view through a warp but for what its regions are: the lens, the settings and the target
 * of the view it is seen in, from where the warp takes the eye.
 *
 * It draws no debug pass, whose lines the outer view draws, and is not the view of a camera
 * entity.
 *
 * @param world The world
 * @param index The portal index
 * @param p The packet
 * @param outer The view it is seen in
 * @param warp Portal of the warp
 * @param v The view, overwritten
 */
static void box_render_portals_through_init(
    ecs_world_t *world,
    const box_portal_index_t *index,
    const box_render_packet_t *p,
    const box_render_view_t *outer,
    int32_t warp,
    box_render_view_t *v)
{
    const box_portal_portal_t *portals = ecs_vec_first_t(&index->portals, box_portal_portal_t);
    const box_portal_portal_t *portal = &portals[warp];
    uint64_t path[2] = { outer->key, portal->entity };
    double plane[4];
    dvec3 eye;
    int32_t i;

    box_render_view_init(world, v, outer->view,
        outer->view ? ecs_get(world, outer->view, View) : NULL, outer->scene);
    ecs_os_memset_t(&v->debug, 0, ViewDebug);
    v->key = box_hash_bytes(BOX_HASH_SEED, path, ECS_SIZEOF(path));
    v->warp = warp;
    v->parent = outer->parent;
    v->target = outer->target;
    v->claimed = outer->claimed;
    v->camera_data = outer->camera_data;
    v->history_reset = outer->history_reset;
    box_render_portals_warped(p, &portal->warp, outer->camera_transform, v->camera_transform);
    glm_mat4_inv(v->camera_transform, v->view_matrix);

    v->freeze = outer->freeze;
    if (v->freeze.enabled) {
        box_render_portals_warped(p, &portal->warp, outer->freeze.camera_transform,
            v->freeze.camera_transform);
        glm_mat4_inv(v->freeze.camera_transform, v->freeze.view_matrix);
    }

    for (i = 0; i < 3; i ++) {
        eye[i] = p->origin[i] + (double)v->camera_transform[3][i];
    }

    if (box_portal_warp_clip(&portals[portal->link], eye, plane)) {
        box_render_portals_clip(p, plane, v);
        v->near_spill = box_portal_actors_spill(world, index, &portals[portal->link], v->spill_box);
        for (i = 0; i < 3; i ++) {
            v->spill_box[0][i] -= (float)p->origin[i];
            v->spill_box[1][i] -= (float)p->origin[i];
        }
    }

    box_render_view_frustum(v);
}

/** Check whether the opening of a warp stands before another as an eye sees them: the other lies
 * beyond its plane, or it lies on the eye's side of the plane of the other.
 *
 * @param a The warp
 * @param b The other warp
 * @param eye World position of the eye
 * @return Whether it does, also when they share a plane
 */
static bool box_render_portals_before(
    const box_portal_portal_t *a,
    const box_portal_portal_t *b,
    const float *eye)
{
    float eye_a = glm_vec3_dot(ECS_CONST_CAST(float*, a->normal),
        ECS_CONST_CAST(float*, eye)) + a->d;
    float eye_b = glm_vec3_dot(ECS_CONST_CAST(float*, b->normal),
        ECS_CONST_CAST(float*, eye)) + b->d;
    bool beyond = true, within = true;
    int32_t i;

    for (i = 0; i < 4; i ++) {
        float side_b = glm_vec3_dot(ECS_CONST_CAST(float*, a->normal),
            ECS_CONST_CAST(float*, b->verts[i])) + a->d;
        float side_a = glm_vec3_dot(ECS_CONST_CAST(float*, b->normal),
            ECS_CONST_CAST(float*, a->verts[i])) + b->d;
        beyond = beyond && side_b * eye_a <= 0.0f;
        within = within && side_a * eye_b >= 0.0f;
    }

    return beyond || within;
}

/** Find a warp no other one stands in front of, as the first to open keeps the pixels both cover.
 *
 * @param index The portal index
 * @param vis What the eye sees
 * @param eye World position of the eye
 * @param left Bit per warp of vis to choose from, not all zero
 * @return Index of the warp in vis
 */
static int32_t box_render_portals_nearest(
    const box_portal_index_t *index,
    const box_portal_vis_t *vis,
    const float *eye,
    uint64_t left)
{
    const box_portal_entry_t *warps = ecs_vec_first_t(&vis->warps, box_portal_entry_t);
    const box_portal_portal_t *portals = ecs_vec_first_t(&index->portals, box_portal_portal_t);
    int32_t i, k, first = -1, result = -1;

    for (i = 0; i < 64 && result < 0; i ++) {
        bool free = (left >> i) & 1u;
        first = free && first < 0 ? i : first;
        for (k = 0; free && k < 64; k ++) {
            if (k != i && ((left >> k) & 1u)) {
                const box_portal_portal_t *a = &portals[warps[i].via];
                const box_portal_portal_t *b = &portals[warps[k].via];
                free = box_render_portals_before(a, b, eye) ||
                    !box_render_portals_before(b, a, eye);
            }
        }

        result = free ? i : -1;
    }

    return result < 0 ? first : result;
}

/** Add a view for every warp a view sees, and for every warp seen in those, while the stencil has
 * regions for them. They come after the views of the packet, each after the one it is seen in.
 *
 * @param world The world
 * @param index The portal index
 * @param p The packet
 * @param at Index of the view, its regions marked
 * @param first Index of the view of its own they are all seen in, which counts the regions
 * @param camera The traversal camera of the view
 * @param vis What it saw
 * @param culling The culling of the view
 */
static void box_render_portals_through(
    ecs_world_t *world,
    const box_portal_index_t *index,
    box_render_packet_t *p,
    int32_t at,
    int32_t first,
    const box_portal_camera_t *camera,
    const box_portal_vis_t *vis,
    const CullSettings *culling)
{
    int32_t i, count = ECS_MIN(ecs_vec_count(&vis->warps), BOX_RENDER_PORTAL_REGIONS);
    bool culls = culling->enabled && culling->portals;
    uint64_t left = count ? UINT64_MAX >> (64 - count) : 0;
    box_portal_vis_t seen;

    if (!count) {
        goto done;
    }

    box_portal_vis_init(&seen);
    for (i = 0; i < count; i ++) {
        int32_t next = box_render_portals_nearest(index, vis, camera->eye, left);
        const box_portal_entry_t *warp = ecs_vec_get_t(&vis->warps, box_portal_entry_t, next);
        const box_portal_portal_t *portal = ecs_vec_get_t(&index->portals, box_portal_portal_t,
            warp->via);
        const box_render_view_t *outer = ecs_vec_get_t(&p->views, box_render_view_t, at);
        int32_t base = ecs_vec_get_t(&p->views, box_render_view_t, first)->region_end;
        box_portal_camera_t far;
        box_render_view_t v;

        left &= ~(1ull << next);
        if (base >= BOX_RENDER_PORTAL_REGIONS ||
            !box_portal_traverse_warp(index, outer->scene, camera, warp, &far, &seen))
        {
            continue;
        }

        box_render_portals_through_init(world, index, p, outer, warp->via, &v);
        v.outer = at + 1;
        v.region_base = base;
        v.region_end = base + 1;
        v.stencil_clear = (uint32_t)base;
        if (!box_render_portal_marks_opening(portal, camera->eye, p, outer, &v)) {
            continue;
        }

        box_portal_index_seen(index, &seen);
        box_render_portals_light(world, index, seen.root, &v);
        v.portal_first = ecs_vec_count(&p->portals);
        if (culls && box_portal_block_pack(index, &seen, p->origin, &p->portals,
            BOX_PORTAL_BLOCK_MAX))
        {
            v.portal_count = ecs_vec_count(&p->portals) - v.portal_first;
        }

        if (culls && !culling->freeze_portals) {
            box_render_portal_marks(index, &seen, far.eye, p, &v);
        }

        ecs_vec_get_t(&p->views, box_render_view_t, first)->region_end = v.region_end;
        *ecs_vec_append_t(NULL, &p->views, box_render_view_t) = v;
        box_render_portals_through(world, index, p, ecs_vec_count(&p->views) - 1, first, &far,
            &seen, culling);
    }

    box_portal_vis_fini(&seen);
done:
    return;
}

void box_render_portals(
    ecs_world_t *world,
    ecs_world_t *stage,
    box_render_packet_t *p)
{
    const box_portal_index_t *index = box_portal_index(world);
    int32_t i, count = index ? ecs_vec_count(&p->views) : 0;
    box_portal_vis_t vis;
    float aspect = 0;

    box_portal_vis_init(&vis);

    for (i = 0; i < count; i ++) {
        box_render_view_t *v = ecs_vec_get_t(&p->views, box_render_view_t, i);
        const View *view = v->view && ecs_is_alive(world, v->view)
            ? ecs_get(world, v->view, View)
            : NULL;
        const Camera *c = &v->camera_data;
        const box_portal_frozen_t *kept = NULL;
        const box_portal_vis_t *seen = &vis;
        box_portal_camera_t camera;
        int32_t current;
        bool frozen;

        v->portal_first = ecs_vec_count(&p->portals);
        v->portal_count = 0;
        v->mark_count = 0;
        v->region_count = 0;
        v->sealed = false;
        v->portal_debug_count = 0;
        v->portal_pose_count = 0;
        if (!view || c->ortho || !box_sector_index_has(index->sector, v->scene) ||
            !box_render_portals_wanted(view))
        {
            if (v->view && ecs_is_alive(world, v->view)) {
                box_portal_thaw(index, v->view);

                if (ecs_has(world, v->view, PortalStatus)) {
                    ecs_remove(stage, v->view, PortalStatus);
                    ecs_remove(stage, v->view, PortalTree);
                }
            }

            continue;
        }

        if (aspect <= 0) {
            aspect = box_render_portals_aspect(world);
        }

        frozen = view->culling.freeze_portals;

        if (frozen) {
            kept = box_portal_frozen(index, v->view);
        } else {
            box_portal_thaw(index, v->view);
        }

        if (kept) {
            box_portal_frozen_placed(index, kept, &camera, &vis);
            vec3 eye;
            box_render_portals_eye(p, v, eye);
            current = box_sector_index_kept(index->sector, v->scene, eye,
                box_sector_carried(world, index->sector, v->camera));
        } else {
            box_render_portals_camera(p, v, aspect, &camera);
            box_portal_camera_sector(world, index, v->camera, &camera);
            camera.warps = view->debug.wireframe != WireframeOnly
                ? BOX_PORTAL_WARPS_MAX : 0;
            box_portal_traverse(index, v->scene, &camera, &vis);
            box_portal_index_seen(index, &vis);
            current = vis.root;

            if (frozen) {
                box_portal_freeze(index, v->view, &camera, &vis);
            }
        }

        box_render_portals_light(world, index, current, v);

        if (view->culling.enabled && view->culling.portals) {
            if (box_portal_block_pack(index, seen, p->origin, &p->portals,
                BOX_PORTAL_BLOCK_MAX))
            {
                v->portal_count = ecs_vec_count(&p->portals) - v->portal_first;
            }

            v->sealed = frozen && v->portal_count > 0 && !seen->sky && !seen->truncated;

            if (!frozen) {
                box_render_portal_marks(index, seen, camera.eye, p, v);
            }
        }

        box_render_debug_portals(index, seen, camera.eye, &view->debug.portal,
            frozen ? &camera : NULL, p, v);
        box_render_portals_status(world, stage, v->view, index, seen, current,
            v->portal_count > 0, frozen);
        box_render_portals_tree(world, stage, v->view, index, seen);
        box_render_portals_through(world, index, p, i, i, &camera, seen, &view->culling);
    }

    box_portal_vis_fini(&vis);
}

/** Give what an actor carries the pair code of both sectors while it stands in the portal between
 * them, so both draw it: with its own alone, the part past the portal is missing in every view.
 *
 * @param world The world
 * @param index The index
 * @param p The packet, with the owner codes of its batches
 */
static void box_render_portals_actors(
    const ecs_world_t *world,
    const box_portal_index_t *index,
    box_render_packet_t *p)
{
    ecs_iter_t it = ecs_each_id(world, PortalActor);
    int32_t i, k, count = ecs_vec_count(&p->batches);

    while (ecs_each_next(&it)) {
        for (i = 0; i < it.count; i ++) {
            ecs_entity_t owner = box_sector_owner(world, it.entities[i]);
            uint32_t code = box_sector_owner_code(index->sector, owner);
            int32_t across = code && code < BOX_SECTOR_OWNER_SECOND
                ? box_portal_actor_across(world, index, it.entities[i], (int32_t)code - 1)
                : -1;

            for (k = 0; k < count && across >= 0; k ++) {
                box_render_batch_t *b = ecs_vec_get_t(&p->batches, box_render_batch_t, k);
                if (b->actor == it.entities[i] && b->sector == code) {
                    b->sector = box_sector_pair_code((int32_t)code - 1, across);
                }
            }
        }
    }
}

void box_render_portals_owners(
    ecs_world_t *world,
    box_render_packet_t *p)
{
    const box_portal_index_t *index = box_portal_index(world);
    int32_t i, count = ecs_vec_count(&p->batches);

    for (i = 0; i < count; i ++) {
        box_render_batch_t *b = ecs_vec_get_t(&p->batches, box_render_batch_t, i);
        b->sector = index ? box_sector_owner_code(index->sector, b->owner) : 0;
    }

    if (index) {
        box_render_portals_actors(world, index, p);
    }
}

void box_render_portals_capture(
    ecs_world_t *world,
    box_render_packet_t *p,
    int32_t at,
    float aspect)
{
    const box_portal_index_t *index = box_portal_index(world);
    box_render_view_t *v = ecs_vec_get_t(&p->views, box_render_view_t, at);
    const View *view = v->view ? ecs_get(world, v->view, View) : NULL;
    CullSettings culling = { .enabled = true, .portals = true };
    box_portal_camera_t camera;
    box_portal_vis_t vis;

    if (view) {
        culling = view->culling;
    }

    if (!index || v->camera_data.ortho || !box_sector_index_has(index->sector, v->scene) ||
        (view && !box_render_portals_wanted(view)))
    {
        goto done;
    }

    if (!(aspect > 0)) {
        aspect = BOX_RENDER_PORTALS_ASPECT;
    }

    box_portal_vis_init(&vis);
    box_render_portals_camera(p, v, aspect, &camera);
    box_portal_camera_sector(world, index, v->camera, &camera);
    camera.warps = v->debug.wireframe != WireframeOnly
        ? BOX_PORTAL_WARPS_MAX : 0;
    box_portal_traverse(index, v->scene, &camera, &vis);

    if (!view) {
        v->portal_first = ecs_vec_count(&p->portals);
        if (box_portal_block_pack(index, &vis, p->origin, &p->portals, BOX_PORTAL_BLOCK_MAX)) {
            v->portal_count = ecs_vec_count(&p->portals) - v->portal_first;
        }

        box_render_portal_marks(index, &vis, camera.eye, p, v);
    }

    box_render_portals_through(world, index, p, at, at, &camera, &vis, &culling);
    box_portal_vis_fini(&vis);
done:
    return;
}
