/**
 * @file render/packet_atmosphere.h
 * @brief Packet records of the sky: the atmosphere LUTs and environment, the star field and the fog
 * volumes.
 */

#ifndef BOX_RENDER_PACKET_ATMOSPHERE_H
#define BOX_RENDER_PACKET_ATMOSPHERE_H

#include "render_packet.h"

/** Fog volumes a view draws at most, the nearest ones */
#define BOX_RENDER_FOG_VOLUMES_MAX (32)

/** A FogVolume a view draws through its froxel grid, resolved; the layout of FogVolume in
 * fog_volume.wgsl.
 *
 * The box is centered on center and spans extent along each of its axes, the world rotation of
 * the entity; the values are clamped to their ranges.
 */
typedef struct box_render_fog_volume_t {
    float center[3];        /**< World position of the entity */
    float density;          /**< FogVolume.density, at least 0 */
    float axes[3][4];       /**< World direction of the local X, Y and Z of the box, w of the first
                             *   the owner code of the volume (box_sector_owner_code), whose sector
                             *   lights it, 0 else */
    float extent[3];        /**< FogVolume.extent, each at least 0 */
    float absorption;       /**< FogVolume.absorption, 0 to 1 */
    float color[3];         /**< Linear FogVolume.color */
    float asymmetry;        /**< FogVolume.asymmetry, -0.9 to 0.9 */
    float edge_fade;        /**< FogVolume.edge_fade, at least 0 */
    float sun_inscatter;    /**< FogVolume.sun_inscatter, at least 0 */
    float ambient_inscatter; /**< FogVolume.ambient_inscatter, at least 0 */
    float light_inscatter;  /**< FogVolume.light_inscatter, at least 0 */
    float offset[3];        /**< World offset the noise moves by: FogVolume.wind times the world
                             *   time, in double precision and wrapped to [0, 10 noise_scale),
                             *   the period of the noise, see box_render_fog_offset */
    float noise_strength;   /**< FogVolume.noise_strength, 0 to 1 */
    float noise_scale;      /**< FogVolume.noise_scale, at least BOX_RENDER_FOG_NOISE_SCALE_MIN */
    uint32_t shape;         /**< FogVolume.shape, FogVolumeBox for an unknown shape */
    float height_falloff;   /**< FogVolume.height_falloff, at least 0 */
    float edge_noise;       /**< FogVolume.edge_noise, 0 to 1 */
} box_render_fog_volume_t;

/** Noise scales over which the noise of a fog volume repeats: the coarse sample repeats every
 * scale and the detail sample, at 3.1 times it, every 10 */
#define BOX_RENDER_FOG_NOISE_PERIOD (10.0)

/** Smallest FogVolume.noise_scale a record keeps */
#define BOX_RENDER_FOG_NOISE_SCALE_MIN (0.01f)

/** Width of the transmittance LUT of an atmosphere in texels */
#define BOX_RENDER_ATMOS_TRANSMITTANCE_WIDTH (256)

/** Height of the transmittance LUT of an atmosphere in texels */
#define BOX_RENDER_ATMOS_TRANSMITTANCE_HEIGHT (64)

/** Width of the multi scattering LUT of an atmosphere in texels, over the cosine of the sun.
 * Finer than its height so the bilinear kinks do not band the twilight of planet shells */
#define BOX_RENDER_ATMOS_MULTI_WIDTH (128)

/** Height of the multi scattering LUT of an atmosphere in texels, over the altitude */
#define BOX_RENDER_ATMOS_MULTI_HEIGHT (32)

/** Width of the sky view LUT of a view in texels */
#define BOX_RENDER_ATMOS_SKY_WIDTH (192)

/** Height of the sky view LUT of a view in texels */
#define BOX_RENDER_ATMOS_SKY_HEIGHT (108)

/** Edge of the aerial perspective volume of a view in texels, its slices included */
#define BOX_RENDER_ATMOS_AERIAL_SIZE (32)

/** Width of the fog in scatter color of a view in texels: the ambient and the glow */
#define BOX_RENDER_ATMOS_FOG_WIDTH (2)

/** Width of the sky irradiance LUT of an atmosphere in texels, over the cosine of the sun */
#define BOX_RENDER_ATMOS_IRRADIANCE_WIDTH (64)

/** Height of the sky irradiance LUT of an atmosphere in texels, over the altitude */
#define BOX_RENDER_ATMOS_IRRADIANCE_HEIGHT (16)

/** Passes of the atmosphere, the order of their GPU times in box_render_gpu_stats_t */
typedef enum box_render_atmos_pass_t {
    BOX_RENDER_ATMOS_TRANSMITTANCE, /**< Transmittance LUT of a scene */
    BOX_RENDER_ATMOS_MULTI,         /**< Multi scattering LUT of a scene */
    BOX_RENDER_ATMOS_SKY,           /**< Sky view LUT of a view */
    BOX_RENDER_ATMOS_AERIAL,        /**< Aerial perspective volume of a view */
    BOX_RENDER_ATMOS_FOG,           /**< In scatter color of the HeightFog of a view */
    BOX_RENDER_ATMOS_SCENE_SKY,     /**< Sky view LUT of a scene at its ground altitude, which
                                     *   its environment is rendered from */
    BOX_RENDER_ATMOS_ENVIRONMENT,   /**< Mip 0 of the environment cubemap of a scene */
    BOX_RENDER_ATMOS_IRRADIANCE,    /**< Sky irradiance LUT of a scene, which lights the meshes
                                     *   of a PlanetAtmosphere */
    BOX_RENDER_ATMOS_CLOUDS,        /**< Cloud layers of a view at half resolution */
    BOX_RENDER_ATMOS_CLOUD_BAKE,    /**< Shape and sun transmittance of a cloud layer */
    BOX_RENDER_ATMOS_CLOUD_MIP,     /**< A mip of the baked cloud layer */
    BOX_RENDER_ATMOS_PASSES         /**< Number of passes */
} box_render_atmos_pass_t;

/** Description of a BOX_RENDER_ATMOSPHERE create or update: the medium of the atmosphere of a
 * scene, which its transmittance and multi scattering LUTs are built from, as the first members
 * of Atmosphere in etc/shaders/atmosphere.wgsl.
 *
 * A create makes the LUTs, an update builds them again; either builds before the targets of the
 * first packet whose atmosphere shader exists. The bytes are the key the LUTs were built with.
 */
typedef struct box_render_atmosphere_desc_t {
    float radii[4];         /**< Bottom and top radius, Rayleigh and Mie scale height in km */
    float rayleigh[4];      /**< Rayleigh scattering in km^-1 at density 1, w unused */
    float mie_scattering[4]; /**< Tinted Mie scattering in km^-1 at density 1, w unused */
    float mie_extinction[4]; /**< Tinted Mie extinction in km^-1 at density 1, w unused */
    float ozone[4];         /**< Ozone absorption in km^-1 at the peak of its tent, w unused */
    float ground_albedo[4]; /**< Linear albedo of the ground, w unused */
} box_render_atmosphere_desc_t;

/** The atmosphere shell of a PlanetAtmosphere a view draws, resolved by the atmosphere extract
 * (atmosphere.c); its first members are the layout of Planet in planet_atmosphere.wgsl. */
typedef struct box_render_planet_atmos_t {
    box_render_atmosphere_desc_t medium; /**< The medium its LUTs were built from */
    float center[4];        /**< World position of the entity, w km per world unit */
    float sun[4];           /**< Direction toward its sun, w the Mie anisotropy; (0, -1, 0)
                             *   without a sun */
    float sun_color[4];     /**< Top of atmosphere irradiance of its sun, 0 without one, w
                             *   PlanetAtmosphere.intensity */
    uint32_t atmosphere;    /**< Handle of its BOX_RENDER_ATMOSPHERE, the LUTs */
    ecs_entity_t entity;    /**< Entity with the PlanetAtmosphere */
} box_render_planet_atmos_t;

/** The stars of a StarField a view draws, resolved by the star field extract (stars.c): its
 * values clamped to their ranges and the rotation of its entity. */
typedef struct box_render_star_field_t {
    float rotation[3][4];   /**< Unit X, Y and Z axes of the world rotation of the entity, w
                             *   unused; the band is the plane of X and Z */
    int32_t count;          /**< Stars, 0 to BOX_STAR_FIELD_MAX */
    uint32_t seed;          /**< Seed of the hash */
    float brightness;       /**< Emission of the brightest stars, at least 0 */
    float falloff;          /**< Exponent of the relative brightness, at least 0 */
    float size;             /**< Radius of the brightest star in pixels, at least 0 */
    float temperature_min;  /**< Coolest star in kelvin, 1000 to 40000 */
    float temperature_max;  /**< Hottest star in kelvin, temperature_min to 40000 */
    float saturation;       /**< Saturation of the colors, 0 to 1 */
    float band;             /**< Share of the stars in the band, 0 to 1 */
    float band_width;       /**< Standard deviation of the latitude of the band in radians, at
                             *   least 0 */
    ecs_entity_t entity;    /**< Entity with the StarField */
} box_render_star_field_t;

/** Description of a BOX_RENDER_ATMOSPHERE_ENVIRONMENT update: the sky of the atmosphere of a
 * scene, rendered into mip 0 of the cubemap of the BOX_RENDER_ENVIRONMENT of the handle.
 *
 * The backend renders a sky view LUT of the scene at its ground altitude, then the cubemap
 * from it with the cloud layers before the environments are processed, and reports the cubemap
 * written with version.
 *
 * The request waits while the LUTs, the atmosphere shader or the processing are not ready; a
 * newer one for the handle replaces it, one whose cubemap is gone is dropped.
 */
typedef struct box_render_atmosphere_env_t {
    uint32_t atmosphere;    /**< Handle of the BOX_RENDER_ATMOSPHERE of the scene */
    int32_t version;        /**< EnvironmentStatus.version of the content */
    float altitude;         /**< Altitude of the ground in km, at least 1 m */
    float mie_anisotropy;   /**< Mie phase asymmetry g */
    float sun[4];           /**< Direction toward the sun, w unused; (0, -1, 0) without one */
    float sun_color[4];     /**< Top of atmosphere irradiance of the sun, 0 without one */
    float moon[4];          /**< Direction toward the moon, in w its illumination;
                             *   (0, -1, 0) without one */
    float moon_color[4];    /**< Top of atmosphere irradiance of the moon, 0 without one */
    float night[4];         /**< Linear night_tint times night_intensity */
    float aerial_intensity; /**< Scale of the aerial perspective of the cloud layers */
    float km_per_unit;      /**< Kilometers in a world unit, the inverse of units_per_km */
    int32_t cloud_count;    /**< Layers in clouds */
    box_render_cloud_layer_t clouds[BOX_CLOUD_LAYER_MAX]; /**< The cloud layers with a loaded
                             *   texture by ascending altitude, seen from the capture point of
                             *   the cubemap: world X and Z 0 at the sea_level of the Atmosphere */
} box_render_atmosphere_env_t;

#endif
