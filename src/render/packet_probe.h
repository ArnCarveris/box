/**
 * @file render/packet_probe.h
 * @brief Packet records of the probe captures: the light bake volumes and batches, the reflection
 * probes and their batches, and the impostor reads.
 */

#ifndef BOX_RENDER_PACKET_PROBE_H
#define BOX_RENDER_PACKET_PROBE_H

#include "render_packet.h"

/** Probes of a kind (light or reflection) the debug pass of a view draws at most; the bake
 * warns once about a volume with more for the first view that shows it */
#define BOX_RENDER_DEBUG_PROBES_MAX (65536)

/** First buffer handle of the reflection probe buffers of scenes */
#define BOX_RENDER_BUFFER_REFLECT_FIRST (0x30000000u)

/** First target handle of the impostor frames, see render/impostor.c */
#define BOX_RENDER_IMPOSTOR_TARGET_FIRST (0x70000000u)

/** First texture handle of the impostor atlases, see render/impostor.c */
#define BOX_RENDER_IMPOSTOR_TEXTURE_FIRST (0x70000000u)

/** Features of the mesh shaders (the lighting members of Scene and the members of MeshShader),
 * each a define of them (box_render_feature_define); the lighting ones also gate the uniforms
 * of the views of the scene */
#define BOX_RENDER_FEATURE_BAKED (1u << 0)

/** Channels of an impostor frame (box_render_view_t.impostor), each its own view and atlas.
 * The shaders see the channel plus one in view.lights.z, above the 0 and 1 of an unlit and a
 * lit view (impostor_channel in mesh_direct.wgsl). */
#define BOX_RENDER_IMPOSTOR_ALBEDO (1u)

/** Channels of an impostor */
#define BOX_RENDER_IMPOSTOR_CHANNELS (3)

/** An impostor frame the targets of a packet rendered, copied into a cell of its atlas.
 *
 * The backend creates the atlas texture of the handle on its first blit, RGBA8 with mips, and
 * generates its mips after the last blit of a bake (last). */
typedef struct box_render_impostor_blit_t {
    uint32_t target;        /**< Target the frame rendered into, the size of a cell */
    uint32_t atlas;         /**< Texture handle of the atlas */
    uint32_t channel;       /**< BOX_RENDER_IMPOSTOR_* channel, the albedo is sRGB encoded */
    uint32_t atlas_size;    /**< Width and height of the atlas in pixels */
    uint32_t x;             /**< Left column of the cell in the atlas */
    uint32_t y;             /**< Top row of the cell in the atlas */
    uint32_t dilate;        /**< Texels an empty texel looks for a covered one, 0 for none */
    bool last;              /**< The last blit of the bake into this atlas */
} box_render_impostor_blit_t;

/** An impostor atlas written to a PNG file, for tests and tools */
typedef struct box_render_impostor_read_t {
    uint32_t atlas;         /**< Texture handle of the atlas */
    uint32_t path;          /**< Offset of the path in the packet data, with its terminator */
} box_render_impostor_read_t;

/** Coefficients of an L2 spherical harmonic: one for band 0, three for 1 and five for 2 */
#define BOX_RENDER_SH_COEFFICIENTS (9)

/** What an update of a BOX_RENDER_VOLUME does */
typedef enum box_render_volume_op_t {
    BOX_RENDER_VOLUME_FILL = 0, /**< Fill every probe of both buffers with sh, write the mask */
    BOX_RENDER_VOLUME_MASK = 1, /**< Write the mask only, the probes keep their values */
    BOX_RENDER_VOLUME_COPY = 2, /**< Copy probe buffer from into the other one, then the mask */
    BOX_RENDER_VOLUME_RESIZE = 3, /**< Take the new grid, fill it with sh, keep the probes of both
                                  *   buffers it shares with the old grid, then the mask */
    BOX_RENDER_VOLUME_FRAME = 4 /**< Write the frame of a sector grid only: rows, sector and
                                 *   portals, without a mask */
} box_render_volume_op_t;

/** Portals of a sector grid whose openings blend it with what lies beyond them at most */
#define BOX_RENDER_SECTOR_PORTALS (4)

/** vec4 of a portal of a sector grid: center and the sector beyond, half width along the width,
 * half height along the height, unit normal into the sector */
#define BOX_RENDER_SECTOR_PORTAL (4)

/** Description of a BOX_RENDER_VOLUME create or update, followed by the validity mask.
 *
 * Probe (x, y, z) is at origin + (x, y, z) * spacing, stored x fastest, then y, then z. A
 * probe is L2 SH irradiance E_lm = A_l * L_lm (Ramamoorthi and Hanrahan) in Sloan's real basis,
 * evaluated as E(n) / pi in place of the hemisphere ambient.
 *
 * It has two probe buffers, so a pass reads the one the previous pass wrote. The mask has one
 * bit per probe, (probes + 31) / 32 words, set where views sample the probe. A create fills
 * every probe of both buffers with sh and writes the mask; an update does what its op says.
 */
typedef struct box_render_volume_desc_t {
    double origin[3];       /**< World position of the first probe, relative to the origin of
                             *   the world: the backend writes it relative to the render origin
                             *   of each packet */
    float spacing;          /**< World units between neighbouring probes */
    uint32_t size[3];       /**< Probes per axis, at least 1 */
    uint32_t probes;        /**< Probes of the grid, the product of size */
    float sh[BOX_RENDER_SH_COEFFICIENTS][4]; /**< Linear rgb irradiance coefficients, w unused */
    uint32_t op;            /**< box_render_volume_op_t of an update */
    uint32_t from;          /**< Probe buffer a BOX_RENDER_VOLUME_COPY reads, 0 or 1 */
    int32_t shift[3];       /**< Old grid index of probe 0 of a resize per axis, new + shift */
    uint32_t old_size[3];   /**< Probes per axis of the grid before a resize */
    uint32_t environment;   /**< BOX_RENDER_ENVIRONMENT whose SH a create, fill or resize fills
                             *   the probes with in place of sh once it was processed, 0 for
                             *   sh */
    uint32_t turned;        /**< 1 for a sector grid, whose origin, probes and portals lie in the
                             *   frame of its mover, 0 for the grid of a scene */
    float rows[3][4];       /**< World to grid frame rows of a sector grid in this frame */
    float sector[4];        /**< Of a sector grid: index of its sector in the shading block, its
                             *   portals and the distance they blend over */
    float portals[BOX_RENDER_SECTOR_PORTALS * BOX_RENDER_SECTOR_PORTAL][4]; /**< Its portals in the
                             *   grid frame, BOX_RENDER_SECTOR_PORTAL vec4 each */
} box_render_volume_desc_t;

/** A probe the backend captures: six faces around its position, projected onto its SH */
typedef struct box_render_probe_capture_t {
    float position[3];      /**< World position of the probe */
    uint32_t index;         /**< Index of the probe in its volume */
    bool turned;            /**< The faces look along axes, not the world axes */
    float axes[3][3];       /**< World directions of the x, y and z axes of the probe when
                             *   turned; its SH and visibility are in that frame */
} box_render_probe_capture_t;

/** No probe buffer: the captures of the first pass shade with a black ambient term */
#define BOX_RENDER_BAKE_BLACK (-1)

/** The probe captures of one pass of the volume of one scene in a packet.
 *
 * Each probe renders six faces of the batches of the scene with bake set, lit by the lights
 * of the batch, the first directional one shadowed by one cascade over the bounds, the ambient
 * term from the source buffer (black for the first pass), and is written into the target.
 *
 * The direct light of the Baked lights at the probe is added, occluded by its faces' depth;
 * texels no shape covers see the hemisphere ambient. Captures run before the targets, in packet
 * order, so a pass may read the buffer an earlier batch of the packet wrote.
 */
typedef struct box_render_bake_batch_t {
    uint32_t volume;        /**< Handle of the volume the probes are written into */
    uint32_t generation;    /**< Bake of the volume the probes belong to, reported back */
    int32_t pass;           /**< Pass of the bake, 0 bakes direct light and emission */
    int32_t source;         /**< Probe buffer the faces shade with, or BOX_RENDER_BAKE_BLACK */
    int32_t target;         /**< Probe buffer the probes are written into, 0 or 1 */
    ecs_entity_t scene;     /**< Scene root of the batches the faces draw */
    int32_t size;           /**< Edge of a face in texels */
    box_render_view_lights_t lights; /**< Lights the faces are shaded with, enabled: the Mixed
                                      *   and Baked lights of the scene over a black source, the
                                      *   Mixed ones over a source that holds the Baked ones */
    uint32_t baked;         /**< Light buffer of the Baked lights of the scene, 0 for none */
    uint32_t baked_count;   /**< Baked lights in that buffer */
    uint32_t baked_directional; /**< Directional lights at the start of that buffer */
    uint32_t environment;   /**< BOX_RENDER_ENVIRONMENT whose SH texels nothing covers see, 0
                             *   or one not processed yet for the hemisphere ambient */
    float bounds_min[3];    /**< Minimum corner of the static bounds of the scene */
    float bounds_max[3];    /**< Maximum corner of the static bounds of the scene */
    bool sector;            /**< The captures of a sector grid: the faces draw the carried
                             *   batches of the scene, not the static ones, and sample the
                             *   source as a sector grid that covers every fragment */
    int32_t sector_index;   /**< Index of the sector of a sector grid in the portal index, -1
                             *   for none: the faces draw only the carried batches it holds
                             *   (box_sector_owner_admits) */
    box_render_place_t place; /**< The sectors the captures of the grid of a scene show */
    int32_t first;          /**< First probe of the batch in the probes of the packet */
    int32_t count;          /**< Probes of the batch */
} box_render_bake_batch_t;

/** Description of a BOX_RENDER_REFLECTION create: a cubemap array of a scene, 6 layers per slot,
 * with mips down to 4 texels and the SH irradiance of each slot. Recreating a handle at the same
 * resolution keeps the slots both textures have; at another resolution nothing is kept.
 */
typedef struct box_render_reflection_desc_t {
    uint32_t resolution;    /**< Face edge of a cubemap in texels */
    uint32_t cubes;         /**< Cubemap slots of the array */
} box_render_reflection_desc_t;

/** The reflection probe captures of one scene in a packet, which run after its bake batches.
 *
 * Each probe renders six 90 degree faces from its capture point as the bake captures do: the
 * batches of the scene with bake set, lit by the lights of the views, the sun shadowed by one
 * cascade over the bounds, the ambient term of the volume buffer the views show or the hemisphere.
 *
 * Faces go to mip 0 of the slot, texels nothing covered the sky radiance of the bake; mip k of
 * N gets the GGX prefiltered radiance for the perceptual roughness k / (N - 1) and the SH of the
 * slot the projection, in the same command buffer, before the probe is reported captured.
 */
typedef struct box_render_reflect_batch_t {
    uint32_t texture;       /**< Handle of the BOX_RENDER_REFLECTION the probes are written into */
    uint32_t ticket;        /**< Ticket of the first probe, the next probes count up from it */
    ecs_entity_t scene;     /**< Scene root of the batches the faces draw */
    int32_t size;           /**< Edge of a face in texels, the resolution of the texture */
    box_render_view_lights_t lights; /**< Lights and ambient light of the views of the scene */
    uint32_t volume;        /**< Probe volume the faces shade their ambient term with, 0 for the
                             *   hemisphere ambient */
    uint32_t volume_buffer; /**< Probe buffer of that volume, 0 or 1 */
    uint32_t environment;   /**< BOX_RENDER_ENVIRONMENT texels nothing covers see, its cube in
                             *   the stored faces and its SH in the projection, 0 or one not
                             *   processed yet for the hemisphere ambient */
    float bounds_min[3];    /**< Minimum corner of the static bounds of the scene */
    float bounds_max[3];    /**< Maximum corner of the static bounds of the scene */
    bool carried;           /**< The captures of probes a mover carries: the faces draw the
                             *   carried batches, look along the axes of the probes and shade
                             *   with volume as a sector grid that covers every fragment */
    box_render_place_t place; /**< The sectors the captures show, those of the sector of the
                             *   probes */
    int32_t first;          /**< First probe of the batch in the probes of the packet, whose
                             *   index is the slot */
    int32_t count;          /**< Probes of the batch */
} box_render_reflect_batch_t;

#endif
