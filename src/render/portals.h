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

/** Give the view of a capture what its camera sees through portals, as a view of that camera that
 * culls by portals has it: the views through its warps and, when no view renders the camera, the
 * visibility block and the stencil marks, so water draws only where the capture looks outdoors.
 *
 * @param world The world
 * @param p The packet, whose views the ones through warps are appended to
 * @param at Index of the view of the capture, with its scene, camera data and view matrix
 * @param aspect The aspect ratio of the capture
 */
void box_render_portals_capture(
    ecs_world_t *world,
    box_render_packet_t *p,
    int32_t at,
    float aspect);

#endif
