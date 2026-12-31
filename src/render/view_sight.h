/**
 * @file render/view_sight.h
 * @brief What the views of a frame see of an entity, and which texture surface renders a view.
 *
 * A window view is a perspective view of the packet that no target and no texture surface
 * renders. The surface schedule renders a texture surface only while a window view sees what
 * the schedule names, and the light extract leaves out the views of a surface that skips.
 */

#ifndef BOX_RENDER_VIEW_SIGHT_H
#define BOX_RENDER_VIEW_SIGHT_H

#include "render.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Find the texture surface that renders a view: its view_root is the parent of the view.
 *
 * @param world The world
 * @param v The view
 * @return The surface entity, 0 when no texture surface renders the view
 */
ecs_entity_t box_render_view_texture_surface(
    const ecs_world_t *world,
    const box_render_view_t *v);

/** Check whether a window view of the frame sees a sphere around an entity: in the frustum of
 * its camera, within range of its eye, and in a space its portal traversal saw.
 *
 * Runs after the views of the frame were extracted and traversed their portals.
 *
 * @param world The world
 * @param p The packet of the frame
 * @param e The entity at the center of the sphere
 * @param radius Radius of the sphere
 * @param range Farthest distance of an eye from the center, 0 for any
 * @return Whether a window view sees the sphere
 */
bool box_render_window_views_see(
    const ecs_world_t *world,
    const box_render_packet_t *p,
    ecs_entity_t e,
    float radius,
    float range);

/** Check whether a view sees anything of the sectors that own something.
 *
 * Runs after the views of the frame were extracted and traversed their portals.
 *
 * @param p The packet of the frame
 * @param v The view
 * @param owner Owner code (box_sector_owner_code)
 * @return Whether it does, true for a view that does not cull by portals
 */
bool box_render_view_sees_owner(
    const box_render_packet_t *p,
    const box_render_view_t *v,
    uint32_t owner);

#ifdef __cplusplus
}
#endif

#endif
