/**
 * @file render/packet_light.h
 * @brief Packet records of the lights: the light list, the shadow records and tiles and the shadow
 * atlas.
 */

#ifndef BOX_RENDER_PACKET_LIGHT_H
#define BOX_RENDER_PACKET_LIGHT_H

#include "render_packet.h"

/** Widest tent filter of a shadow lookup in texels, odd */
#define BOX_RENDER_SHADOW_FILTER_MAX (7)

/** Tiles of the shadow atlas of a scene at most, the tile records of its uniform buffer */
#define BOX_RENDER_SHADOW_TILES (64)

/** Lights taken through a warp that get tiles at most in an atlas, two each */
#define BOX_RENDER_SHADOW_WARPED (8)

/** Tile record index of a light without a tile */
#define BOX_RENDER_SHADOW_NONE (0xFFFFFFFFu)

/** Smallest edge of a shadow atlas in texels */
#define BOX_RENDER_SHADOW_ATLAS_MIN (256)

/** Largest edge of a shadow atlas in texels, the 2D texture limit webgpu guarantees */
#define BOX_RENDER_SHADOW_ATLAS_MAX (8192)

/** Widest half angle of the projection of a spot light tile in degrees; a wider cone is
 * unshadowed outside it */
#define BOX_RENDER_SHADOW_SPOT_ANGLE_MAX (80.0f)

/** Near plane of a spot light tile as a fraction of the range of the light */
#define BOX_RENDER_SHADOW_NEAR_FRACTION (0.005f)

/** Smallest near plane of a spot light tile */
#define BOX_RENDER_SHADOW_NEAR_MIN (0.001f)

/** First buffer handle of the light buffers of scenes */
#define BOX_RENDER_BUFFER_LIGHT_FIRST (0x20000000u)

/** First handle of the shadow atlases of scenes: a BOX_RENDER_SHADOW_ATLAS and the uniform
 * BOX_RENDER_BUFFER of its tile records share the handle. The range must not overlap the
 * particle buffers at 0x50000000-0x5FFFFFFF, or the tile buffer replaces a particle page. */
#define BOX_RENDER_BUFFER_SHADOW_FIRST (0x60000000u)

/** A light of a scene as the forward pass reads it from the light buffer of the scene.
 *
 * The directional lights of a scene come first in its buffer, then its point and spot lights.
 * A light without a cone has a spot_scale of 0 and a spot_offset of 1.
 *
 * shadow is the only member that is not the light itself: the bake and the reflection
 * invalidation compare the members before it (BOX_RENDER_LIGHT_SHADING bytes).
 */
typedef struct box_render_light_t {
    float position[3];  /**< World position, the direction toward a directional light */
    float range;        /**< Distance at which the light reaches zero, 0 for directional */
    float color[3];     /**< Linear color times intensity, the irradiance of the light */
    float spot_scale;   /**< Cone falloff scale, 1 / (cos inner - cos outer) */
    float direction[3]; /**< Direction a spot light shines in */
    float spot_offset;  /**< Cone falloff offset, -cos outer times spot_scale */
    uint32_t shadow;    /**< Index of the tile record of the light in the shadow atlas of its
                         *   scene, BOX_RENDER_SHADOW_NONE for none */
    uint32_t sector;    /**< Index plus one of the sector of a portal-room scene that holds a
                         *   point or spot light, 0 for none (box_render_portal_lights_tag) */
    uint32_t via;       /**< Of a light taken through a warp: index plus one of the portal it shines
                         *   out of, 0 for any other (box_render_portal_lights_warp) */
    uint32_t sun;       /**< 1 for the sun taken through a warp, else 0 */
} box_render_light_t;

/** Bytes of a light record that describe the light, its tile index excluded */
#define BOX_RENDER_LIGHT_SHADING (offsetof(box_render_light_t, shadow))

/** Projection of a shadow atlas tile: the perspective of a spot light, its record matrix */
#define BOX_RENDER_SHADOW_PERSPECTIVE (0)

/** Projection of a shadow atlas tile: the 8 octants of a point light unfolded into the tile */
#define BOX_RENDER_SHADOW_OCTAHEDRAL (1)

/** Octants of the octahedral projection of a point light tile */
#define BOX_RENDER_SHADOW_OCTANTS (8)

/** A tile of a shadow atlas as the forward pass reads it from the tile records of the scene,
 * ShadowTile of etc/shaders/include/spot_shadow.wgsl.
 *
 * A spot light tile has a reversed Z perspective along the light in its matrix: clip depth
 * near * (far - z) / (z * (far - near)) at the distance z along its axis, 1 at the near plane.
 *
 * A point light tile has a zero matrix; each octant of its octahedron is a perspective of the
 * same depth with z the distance along the axis (+-1, +-1, +-1) / sqrt(3) of the octant.
 */
typedef struct box_render_shadow_record_t {
    mat4 matrix;        /**< World to shadow clip space of a spot light, zero for a point light */
    float rect[4];      /**< Left and top of the tile in atlas uv, its edge in uv, a texel of
                         *   the atlas in uv */
    float params[4];    /**< Near and far plane, world size of a texel per unit of distance
                         *   along the light axis (the octant axis of a point light), edge of
                         *   the tile in texels */
    float light[4];     /**< World position of the light, the projection of the tile in w:
                         *   BOX_RENDER_SHADOW_PERSPECTIVE or BOX_RENDER_SHADOW_OCTAHEDRAL */
} box_render_shadow_record_t;

/** Side of a warp whose casters a shadow tile holds. The light of a lamp taken through a warp has
 * two tiles at one place, aimed square at the opening: one of what stands on the lamp's side, up to
 * the opening, and one of what stands beyond, from the opening on. Each draws into its part of the
 * depth of the one record, on either side of the depth of the opening */
typedef enum box_render_shadow_side_t {
    BOX_RENDER_SHADOW_WHOLE,    /**< No warp: every caster */
    BOX_RENDER_SHADOW_BEFORE,   /**< The lamp's side; the tile is cleared before it */
    BOX_RENDER_SHADOW_BEYOND    /**< The side the light comes out on, drawn over the other */
} box_render_shadow_side_t;

/** A tile the renderer draws the shadow casters of its light into */
typedef struct box_render_shadow_tile_t {
    ecs_entity_t light;     /**< Entity of the light */
    int32_t x;              /**< Left column of the tile in the atlas */
    int32_t y;              /**< Top row of the tile in the atlas */
    int32_t size;           /**< Edge of the tile in texels */
    int32_t projection;     /**< BOX_RENDER_SHADOW_PERSPECTIVE or BOX_RENDER_SHADOW_OCTAHEDRAL */
    mat4 matrix;            /**< World to shadow clip space of the light, as its record */
    float position[3];      /**< World position of the light */
    float near_;            /**< Near plane */
    float far_;             /**< Far plane, the radius of the sphere an octahedral tile culls its
                             *   casters by */
    bool render;            /**< The tile renders in this packet: it is new, moved or resized, or
                             *   its light or a caster within its range changed since it last
                             *   rendered; else the atlas keeps what it holds */
    int32_t lit_first;      /**< First of its flags in the sunlit flags of the packet: per sector
                             *   of the portal index whether its light lights the sector, whose
                             *   casters alone it takes (box_render_portal_lights_lit) */
    int32_t lit_count;      /**< Sectors of those flags, 0 to take the casters of every sector */
    uint32_t via;           /**< Of the light it shades (box_render_light_t) */
    box_render_shadow_side_t side; /**< Casters it holds */
    float split;            /**< Depth of the opening of the warp in the tile */
} box_render_shadow_tile_t;

/** The shadow atlas of a scene in a packet: its tiles that render, once per packet before the
 * targets, in one render pass that clears only those tiles or the atlas when every tile renders.
 * An atlas that cannot keep its tiles (new, shadow pipelines changed) renders every tile */
typedef struct box_render_shadow_atlas_t {
    ecs_entity_t scene;     /**< Scene root of the lights and their casters, 0 for the default */
    uint32_t handle;        /**< Handle of the BOX_RENDER_SHADOW_ATLAS and of its tile buffer */
    int32_t resolution;     /**< Edge of the atlas in texels */
    float min_texels;       /**< Projected size in texels of a tile below which a caster is not
                             *   drawn into it, 0 for none */
    int32_t first;          /**< First of its tiles in the shadow tiles of the packet */
    int32_t count;          /**< Its tiles, in the order of their records */
} box_render_shadow_atlas_t;

/** Description of a BOX_RENDER_SHADOW_ATLAS create; a create of an existing handle replaces it */
typedef struct box_render_shadow_atlas_desc_t {
    int32_t resolution;     /**< Edge of the atlas in texels, a power of two */
} box_render_shadow_atlas_desc_t;

/** Planet surface light (Scene.planet_light): the mesh shaders attenuate the sun of the
 * PlanetAtmosphere of an instance by its transmittance (BOX_PLANET_LIGHT) */
#define BOX_RENDER_FEATURE_PLANET_LIGHT (1u << 20)

/** The lighting features of a Scene, without the planet light */
#define BOX_RENDER_FEATURE_LIGHTING (0x3Fu)

/** Planet light slots, slot 0 is none: a mesh shape whose nearest PlanetAtmosphere at or above
 * it has a slot from 1 to BOX_RENDER_PLANET_LIGHT_MAX - 1 attenuates the light of its sun */
#define BOX_RENDER_PLANET_LIGHT_MAX (64)

/** The sun of a PlanetAtmosphere as the meshes at or below its entity are lit by it, resolved
 * by the atmosphere extract (atmosphere.c) for every valid PlanetAtmosphere with a planet light
 * slot; its first members are the layout of PlanetLight in planet_light.wgsl. */
typedef struct box_render_planet_light_t {
    float center[4];        /**< World position of the entity, w km per world unit */
    float radii[4];         /**< Bottom and top radius in km, z unused, w the scale of its
                             *   sky light, PlanetAtmosphere.intensity */
    float sun[4];           /**< Direction toward its sun, (0, -1, 0) without a sun; w the
                             *   angular radius of the sun disk in radians */
    uint32_t slot;          /**< Planet light slot the mesh instances reference, 1 to
                             *   BOX_RENDER_PLANET_LIGHT_MAX - 1 */
    uint32_t atmosphere;    /**< Handle of its BOX_RENDER_ATMOSPHERE, the LUTs */
    ecs_entity_t entity;    /**< Entity with the PlanetAtmosphere */
} box_render_planet_light_t;

#endif
