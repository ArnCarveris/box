/**
 * @file render/packet_portal.h
 * @brief Packet records of the portal marks: the stencil bits of the portal regions, the marks a
 * view draws into its stencil and what it sees of each sector (portal_marks.c).
 */

#ifndef BOX_RENDER_PACKET_PORTAL_H
#define BOX_RENDER_PACKET_PORTAL_H

#include "render_packet.h"

/** Stencil bits of the region a pixel of a view sees through its portals */
#define BOX_RENDER_STENCIL_REGION (0x3Fu)

/** Stencil bit of a pixel whose innermost portal entry is not outdoors, so no water of the
 * outdoors draws in it. Clear and reference 0 let it draw */
#define BOX_RENDER_STENCIL_DRY (0x40u)

/** Stencil bit the draws of a portal mark set and clear again */
#define BOX_RENDER_STENCIL_MARK (0x80u)

/** A portal a view marks in its stencil, so the pixels seen through it get the region behind
 * it (box_render_portal_marks) */
typedef struct box_render_portal_mark_t {
    int32_t first;          /**< Index of its first vertex in the portal mark vertices of the
                             *   packet */
    int32_t count;          /**< Vertices, a triangle list of the portal clipped to what the
                             *   region in front of it sees */
    uint32_t parent;        /**< Stencil value of the region in front of it */
    uint32_t child;         /**< Stencil value of the region behind it */
    int32_t level;          /**< Level of the sector behind it: the passes draw it right before
                             *   the batches of that level */
} box_render_portal_mark_t;

/** Levels a view draws its sectors in, at most: the bits of box_render_portal_region_t.levels */
#define BOX_RENDER_PORTAL_LEVELS (16)

/** Regions a view and the views through its warps have, the region bits of its stencil */
#define BOX_RENDER_PORTAL_REGIONS ((int32_t)BOX_RENDER_STENCIL_REGION + 1)

/** Vertices of the opening of a warp, two triangles */
#define BOX_RENDER_OPENING_VERTS (6)

/** What a view sees of a sector through its portals (box_render_portal_marks): the stencil value
 * of its pixels and the levels its batches draw in.
 *
 * The passes draw the sectors level by level, the sector of the eye first; the marks of a level
 * come right before its batches, so each sees the depth of the nearer levels. A sector seen
 * behind marks of several levels draws in each, filling the pixels its marks gave it so far.
 */
typedef struct box_render_portal_region_t {
    uint8_t value;          /**< Stencil value of the pixels of the sector */
    bool tested;            /**< Its batches draw only where the stencil holds its region; a
                             *   sector whose entries are seen in more than one region draws
                             *   untested, once, in the nearest of its levels */
    uint16_t levels;        /**< Bit per level its batches draw in, 0 when the view does not
                             *   see it */
    uint64_t sky;           /**< Bit per region of the view whose pixels see the sky of the
                             *   sector: the outdoors or a sector apart */
} box_render_portal_region_t;

#endif
