/**
 * @file render/portal_marks.h
 * @brief Portal marks of a view: the openings it draws into its stencil, so each pixel holds
 * the region of the innermost portal entry it is seen through, and the water of the
 * outdoors draws only in the pixels of outdoor entries.
 *
 * Every sector a traversal sees gets a region, the sector of the eye region 0: the first entry of
 * a sector that marks its opening gives it a region, its later entries reuse it. An entry whose
 * eye stands in its opening, or one past the last region, keeps the region of its parent; a sector
 * reached through openings the eye stands in keeps region 0 in all its entries. A region
 * is wet when an entry in it is the outdoors and sees more than the sky; every other region
 * carries BOX_RENDER_STENCIL_DRY. A view through a warp counts its regions from region_base.
 *
 * Marks come parents first and siblings nearest first, so a far portal never marks the pixels
 * of a near doorway; the passes draw the batches of a sector (box_render_portal_region_t) after
 * the marks of its level, only where the stencil holds its region.
 */

#ifndef BOX_RENDER_PORTAL_MARKS_H
#define BOX_RENDER_PORTAL_MARKS_H

#include "render.h"
#include "../portal/portal.h"
#include "packet_portal.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Write the portal marks of a view and the stencil value its passes clear to.
 *
 * @param index The index the traversal walked
 * @param vis What the camera of the view saw (box_portal_traverse)
 * @param eye World position of the eye
 * @param p The packet, whose portal marks and their vertices are appended to
 * @param v The view, whose mark_first, mark_count, region_first, region_count, region_end and
 * stencil_clear are set
 */
void box_render_portal_marks(
    const box_portal_index_t *index,
    const box_portal_vis_t *vis,
    const float *eye,
    box_render_packet_t *p,
    box_render_view_t *v);

/** Write the opening a view through a warp is seen in, at the far end of the warp.
 *
 * @param warp The end of the warp the outer view sees
 * @param eye World position of the eye of the outer view
 * @param p The packet, whose vertices of the portal marks are appended to
 * @param outer The outer view, its regions marked (box_render_portal_marks)
 * @param v The view through the warp, whose opening_first and opening_parent are set
 * @return Whether the outer view sees the sector the warp is in
 */
bool box_render_portal_marks_opening(
    const box_portal_portal_t *warp,
    const float *eye,
    box_render_packet_t *p,
    const box_render_view_t *outer,
    box_render_view_t *v);

/** Check whether a view may see the outdoors: false only for a view whose portal regions see
 * none or that is sealed (its frozen camera saw none), true for any other without regions.
 *
 * @param v The view, its regions marked (box_render_portal_marks)
 * @return Whether the view may see the outdoors
 */
bool box_render_portal_outdoors(
    const box_render_view_t *v);

#ifdef __cplusplus
}
#endif

#endif
