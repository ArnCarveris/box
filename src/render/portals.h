/**
 * @file render/portals.h
 * @brief Portal visibility of the views (portals.c): their visibility blocks, the owner codes of
 * the batches and the portal view of a capture.
 */

#ifndef BOX_RENDER_PORTALS_H
#define BOX_RENDER_PORTALS_H

#include "render.h"

/** Give every view that culls by portals (CullSettings.portals, a perspective camera, a scene
 * with sectors) the visibility block of what its camera sees, write its PortalStatus and
 * PortalTree, and the lines of its portal world (PortalDebug). A view that only draws lines or
 * keeps a frozen traversal gets no block.
 *
 * @param world The world
 * @param stage The stage of the extract system, which the statuses are set through
 * @param p The packet
 */
void box_render_portals(
    ecs_world_t *world,
    ecs_world_t *stage,
    box_render_packet_t *p);

/** Write the owner code of the sector or portal that owns the instances of every batch of the
 * packet (box_render_batch_t.sector), which the cull tests them against the visibility blocks of
 * the views with.
 *
 * @param world The world
 * @param p The packet, with its batches
 */
void box_render_portals_owners(
    ecs_world_t *world,
    box_render_packet_t *p);

/** Give the view of a capture whose camera no view renders the visibility block and the
 * stencil marks of what its camera sees, as a view of that camera that culls by portals has
 * them: water then draws only where the capture looks outdoors.
 *
 * @param world The world
 * @param p The packet
 * @param v The view of the capture, with its scene, camera data and view matrix
 * @param aspect The aspect ratio of the capture
 */
void box_render_portals_capture(
    ecs_world_t *world,
    box_render_packet_t *p,
    box_render_view_t *v,
    float aspect);


#endif
