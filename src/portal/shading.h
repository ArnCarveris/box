/**
 * @file portal/shading.h
 * @brief Packs how the sectors of a scene light and fog what lies in them, as one view sees them,
 * into the block the mesh shaders read (sectors.wgsl).
 *
 * A fragment takes the sector whose box holds it. The sector sets its ambient, its sun (unshadowed
 * but for the own sun of an apart sector), which lights reach it through portals and the fog of the
 * air between it and the eye.
 */

#ifndef BOX_PORTAL_SHADING_H
#define BOX_PORTAL_SHADING_H

#include "light.h"

#ifdef __cplusplus
extern "C" {
#endif

/** vec4 of a shading block at most, the size the mesh shaders bind */
#define BOX_PORTAL_SHADE_MAX (4096)

/** vec4 of the record of a sector: ambient from above and sun, fog, where its entries and lights
 * are, ambient from below */
#define BOX_PORTAL_SHADE_RECORD (4)

/** vec4 of a light that shines into a sector: light, pass, and three per opening */
#define BOX_PORTAL_SHADE_THROUGH (2 + 3 * BOX_PORTAL_LIGHT_DEPTH)

/** Portals of the chain an entry is seen through whose air fogs the view ray at most */
#define BOX_PORTAL_SHADE_LINKS (4)

/** Entries of a sector in a shading block at most */
#define BOX_PORTAL_SHADE_SECTOR_ENTRIES (4)

/** Entries of the outdoors in a shading block at most */
#define BOX_PORTAL_SHADE_OUTDOOR_ENTRIES (8)

/** Distance along its normal within which an outdoor point that faces an open portal of the
 * outdoors takes the sector behind it: the underside of a cover lifting off a hatch is lit as the
 * hold below it */
#define BOX_PORTAL_SHADE_FACING (4.0f)

/** Least cosine between the normal of such a point and the direction into the sector: a surface
 * that only grazes the opening, such as a cover folded up beside it, stays outdoors whole */
#define BOX_PORTAL_SHADE_FACING_COS (0.7071f)

/** Openings of the outdoors in a block that one sphere bounds: a point outside it skips them */
#define BOX_PORTAL_SHADE_FACING_GROUP (8)

/** Sectors whose lights through portals a block holds at most when no traversal says which are
 * seen; the nearest to the eye */
#define BOX_PORTAL_SHADE_NEAR_SECTORS (24)

/** What a view sees of the sectors of its scene, for its shading block */
typedef struct box_portal_shade_desc_t {
    const box_portal_index_t *index;     /**< The index */
    ecs_entity_t scene;                  /**< Scene of the view, 0 for the default scene */
    const box_portal_vis_t *vis;         /**< What its camera saw, NULL when no traversal ran */
    const ecs_vec_t *apertures;          /**< The openings of the portals (box_portal_apertures) */
    const box_portal_light_t *lights;    /**< The lights of the scene, in the order of its light
                                          *   buffer */
    int32_t light_count;                 /**< Lights */
    const float *sun;                    /**< Unit direction toward the sun, NULL for none */
    int32_t own;                         /**< Apart sector whose own sun that is, so it is
                                          *   shadowed there, 0 for none */
    const float *eye;                    /**< World position of the eye */
    bool *sunlit;                        /**< Receives per sector of the index whether the sun
                                          *   lights it, through its portals or on the way
                                          *   through them to another, or by SectorLight.sun;
                                          *   NULL for none, cleared by the caller */
} box_portal_shade_desc_t;

/** Get the ambient light of a sector: its AmbientLight, black without one.
 *
 * @param world The world
 * @param sector Entity with the Sector
 * @param sky Receives the linear light from above
 * @param ground Receives the linear light from below
 */
void box_portal_shade_ambient(
    const ecs_world_t *world,
    ecs_entity_t sector,
    vec3 sky,
    vec3 ground);

/** Pack the shading block of a view.
 *
 * The block is a run of vec4, laid out as shading.c describes, with indices relative to its
 * first vec4. Entries and lights that do not fit are left out.
 *
 * @param world The world, which holds the Sector of each sector
 * @param desc What the view sees
 * @param out Receives the block (vec4), appended
 * @param max vec4 the block may take at most
 * @return Whether a block was written: false for a scene without sectors or when the boxes and
 * the records of the sectors do not fit
 */
bool box_portal_shade_pack(
    const ecs_world_t *world,
    const box_portal_shade_desc_t *desc,
    ecs_vec_t *out,
    int32_t max);

/** Find the sector a shading block puts a point in, as the mesh shaders do.
 *
 * The sector whose box holds it, else the sector behind an open portal of the outdoors that it
 * faces within BOX_PORTAL_SHADE_FACING.
 *
 * @param block The block box_portal_shade_pack wrote
 * @param p The point, in world space
 * @param normal Unit direction the point faces, NULL to leave out the portals it faces
 * @return Index of the sector, 0 for the outdoors
 */
int32_t box_portal_shade_sector(
    const vec4 *block,
    const float *p,
    const float *normal);

#ifdef __cplusplus
}
#endif

#endif
