/**
 * @file render/packet_material.h
 * @brief Packet records of the materials: the material table, the mesh shading and the shader
 * features and overrides.
 */

#ifndef BOX_RENDER_PACKET_MATERIAL_H
#define BOX_RENDER_PACKET_MATERIAL_H

#include "render_packet.h"
#include "packet_light.h"
#include "packet_water.h"

/** Buffer handle of the material table: box_render_material_t by MaterialId slot, which the mesh
 * instances reference by the id of their shading (box_render_mesh_shading_t). Bound with the
 * instance streams of every pass that draws meshes. */
#define BOX_RENDER_BUFFER_MATERIALS (3)

/** Records the material table holds at least, doubling from there */
#define BOX_RENDER_MATERIALS_MIN (64)

/** Records the material table holds at most, the 128 MiB storage binding every WebGPU device
 * supports; an id past it renders with slot 0 */
#define BOX_RENDER_MATERIALS_MAX ((uint32_t)((128u << 20) / sizeof(box_render_material_t)))

/** Stream of the shading constants of an instance page: box_render_mesh_shading_t per slot of
 * a mesh page, box_render_shading_t per slot of a 2D page */
#define BOX_RENDER_STREAM_SHADING (1)

/** A view draws a depth prepass before its forward pass (LightSettings.depth_prepass), in the
 * features of a view only */
#define BOX_RENDER_FEATURE_DEPTH_PREPASS (1u << 16)

/** Planar reflections (Scene.planar_reflections): the views render the images of the
 * PlanarReflections of the scene, and their shapes draw with the extended mesh shader, whose
 * scene_planar override samples them */
#define BOX_RENDER_FEATURE_PLANAR (1u << 18)

/** TextureScroll (Scene.texture_scroll): the materials pack the scroll offsets, and both mesh
 * shaders sample the normal map at the offset of its normal_velocity (material_texture_scroll
 * override); without it a shape with a TextureScroll draws as without one */
#define BOX_RENDER_FEATURE_TEXTURE_SCROLL (1u << 19)

/** Distortion (Scene.distortion): its shapes draw transmissive, and the transmissive pipelines
 * of the extended mesh shader offset the snapshot by its noise (material_distortion override) */
#define BOX_RENDER_FEATURE_DISTORTION (1u << 21)

/** Wind (Scene.wind): the materials pack their WindSway with the Wind of the frame.
 *
 * The batches of the shapes with one (box_render_batch_t.wind) draw with the material_wind
 * override of every vertex stage, which moves their vertices; the other batches keep the
 * pipelines of a scene without it */
#define BOX_RENDER_FEATURE_WIND (1u << 22)

/** The scene features that draw with the extended mesh shader */
#define BOX_RENDER_FEATURE_MATERIALS (0x3FC0u | BOX_RENDER_FEATURE_WATER | \
    BOX_RENDER_FEATURE_PLANAR | BOX_RENDER_FEATURE_DISTORTION)

/** The scene features that are overrides in the order of their bits, which key the pipelines
 * of the mesh shaders with the TEXTURE_SCROLL, PLANET_LIGHT and PLANAR features; the
 * transmission override follows the transmissive pipelines instead */
#define BOX_RENDER_FEATURE_OVERRIDES (0xFFFu)

/** Overrides of the extended mesh shader, bit i the override box_render_mesh_override_key(i).
 *
 * In order: the lighting ones, material_texture_scroll, scene_planet_light, the material ones,
 * scene_planar, transmissive, water and material_distortion; the mesh shader has the first
 * PLAIN ones. */
#define BOX_RENDER_MESH_OVERRIDES (18)

/** Overrides of the mesh shader: the lighting ones, material_texture_scroll and
 * scene_planet_light */
#define BOX_RENDER_MESH_OVERRIDES_PLAIN (8)

/** Bit of the material_texture_scroll override */
#define BOX_RENDER_OVERRIDE_TEXTURE_SCROLL (1u << 6)

/** Bit of the material_triplanar override */
#define BOX_RENDER_OVERRIDE_TRIPLANAR (1u << 12)

/** Bit of the material_fresnel override */
#define BOX_RENDER_OVERRIDE_FRESNEL (1u << 13)

/** Bit of the scene_planar override */
#define BOX_RENDER_OVERRIDE_PLANAR (1u << 14)

/** Bit of the transmissive override */
#define BOX_RENDER_OVERRIDE_TRANSMISSIVE (1u << 15)

/** Bit of the material_distortion override */
#define BOX_RENDER_OVERRIDE_DISTORTION (1u << 17)

/** The overrides that come from the scene features, without transmissive, water and
 * material_distortion */
#define BOX_RENDER_OVERRIDE_SCENE (0x7FFFu)

/** Get the name of an override of the mesh shaders.
 *
 * @param index Index of the override, below BOX_RENDER_MESH_OVERRIDES
 * @return Its name in the mesh shaders
 */
static inline const char* box_render_mesh_override_key(
    int32_t index)
{
    static const char *keys[BOX_RENDER_MESH_OVERRIDES] = {
        "scene_baked", "scene_reflections", "scene_punctual_shadows", "scene_cookies",
        "scene_environment", "scene_aerial", "material_texture_scroll", "scene_planet_light",
        "material_sheen", "material_clear_coat", "material_anisotropy",
        "material_diffuse_transmission", "material_triplanar", "material_fresnel",
        "scene_planar", "transmissive", "water", "material_distortion"
    };

    return keys[index];
}

/** Compute the override values of a pipeline of a mesh shader, a scene feature that is off
 * compiles out its code.
 *
 * The mesh shader takes the lighting features, the TextureScroll and the planet light ones,
 * the terrain shader those and material_triplanar (box_render_terrain_override_count), the
 * extended mesh shader all of them.
 *
 * Transmissive is on for the pipelines of transmissive shapes, water for those of transmissive
 * Water shapes and material_distortion for the transmissive ones of a scene with
 * Scene.distortion.
 *
 * @param shader The shader handle, 0 overrides for one that is not a mesh shader
 * @param features BOX_RENDER_FEATURE_* features of the scene the pipeline draws
 * @param transmissive Whether the pipeline draws transmissive shapes
 * @param water Whether the pipeline draws Water shapes, with transmissive
 * @return The overrides that are true, bit i the override box_render_mesh_override_key(i)
 */
static inline uint32_t box_render_mesh_overrides(
    uint32_t shader,
    uint32_t features,
    bool transmissive,
    bool water)
{
    uint32_t result = 0;
    if (!box_render_is_mesh(shader)) {
        goto done;
    }

    result = (features & BOX_RENDER_FEATURE_LIGHTING) |
        (features & BOX_RENDER_FEATURE_TEXTURE_SCROLL ? BOX_RENDER_OVERRIDE_TEXTURE_SCROLL : 0u) |
        (features & BOX_RENDER_FEATURE_PLANET_LIGHT ? BOX_RENDER_OVERRIDE_PLANET_LIGHT : 0u);
    if (shader == BOX_RENDER_SHADER_TERRAIN) {
        result |= features & BOX_RENDER_FEATURE_TRIPLANAR ? BOX_RENDER_OVERRIDE_TRIPLANAR : 0u;
    }

    if (shader != BOX_RENDER_SHADER_MESH_EXTENDED) {
        goto done;
    }

    result |= (features & BOX_RENDER_FEATURE_OVERRIDES & ~BOX_RENDER_FEATURE_LIGHTING) << 2;
    result |= features & BOX_RENDER_FEATURE_PLANAR ? BOX_RENDER_OVERRIDE_PLANAR : 0u;
    result |= transmissive ? BOX_RENDER_OVERRIDE_TRANSMISSIVE : 0u;
    result |= transmissive && water ? BOX_RENDER_OVERRIDE_WATER : 0u;
    result |= transmissive && (features & BOX_RENDER_FEATURE_DISTORTION)
        ? BOX_RENDER_OVERRIDE_DISTORTION : 0u;
done:
    return result;
}

/** Shading constants of a 2D shape or glyph, the shading stream of a 2D instance page, which
 * changes with its material, Shape2DShading of shape2d.wgsl.
 *
 * emissive.w, material and uv depend on what the instance draws (box_draws_shape2d,
 * box_draws_glyph), see the members. A shape without a 2D shape holds metallic and roughness in
 * material.xy and 0 in emissive.w and material.zw.
 *
 * A shadow (BoxShadow, box_shadow.c) is a rectangle whose quad is the box of its shape, moved and
 * spread for a polygon, plus 3 standard deviations per side, cut out by the shape.
 */
typedef struct box_render_shading_t {
    vec4 emissive;          /**< Linear emitted color times its strength, xyz unused by a
                             *   rectangle shadow.
                             *
                             *   w: width over height of a rectangle, negated width of a line,
                             *   index of the box_render_polygon_t in the clip buffer of a
                             *   polygon as a float, 0 for a glyph */
    vec4 material;          /**< Rectangle: x corner radius, y border width, in half its
                             *   smaller side, zw linear border color as half floats (r | g <<
                             *   16, b | a << 16). Line: xy start, zw end.
                             *
                             *   Polygon: x 0, y border width (f32 bits, local units), zw border
                             *   color. Glyph: xy distance range of its atlas page, z (f32 bits)
                             *   BOX_TEXT_BOLD_FIELD when bold, else 0, w 0.
                             *
                             *   Shadow: y negated standard deviation, w alpha its shape covers
                             *   it with; xz shadow and cutout corner radius, or polygon record
                             *   index (f32) and spread (f32 bits, local units). */
    vec4 uv;                /**< TextureTransform: u scale, v scale, u offset, v offset.
                             *
                             *   Sliced Rect: x index of its slice record (float), yzw 0.
                             *   Polygon: area of its image over its bounds. Glyph: its area on
                             *   its atlas page.
                             *
                             *   Shadow: xy center of the cutout box (rectangle) or bounds
                             *   (polygon) relative to the shadow, zw half extents of that box,
                             *   or z half the smaller side of the quad in local units. */
    uint32_t color[2];      /**< Linear base color and alpha (the opacity with its ancestors) as
                             *   unorm16x4: r | g << 16, b | a << 16 (box_draws_color_pack) */
    uint32_t ids[2];        /**< Clip index of a 2D instance (0 for none), its rank in the draw
                             *   order of its tree */
} box_render_shading_t;

/** box_render_material_t.mapping of a MappingFit material that projects the bounds of its
 * shape: no blend, and mapping_size is the size of the mapping */
#define BOX_RENDER_MAPPING_FIT (4u)

/** Mode of a MappingFit material with a TextureFit, which scales the UVs of its mesh. Its caps
 * start at BOX_RENDER_MAPPING_CAPS_SHIFT, the repeats across them are mapping_size along u and
 * the half float from bit 16 along v, and uv holds the repeats of the wall. */
#define BOX_RENDER_MAPPING_FIT_UV (5u)

/** First bit of the box_texture_fit_cap_t of a BOX_RENDER_MAPPING_FIT_UV material */
#define BOX_RENDER_MAPPING_CAPS_SHIFT (8)

/** A record of the material table (BOX_RENDER_BUFFER_MATERIALS), Material of material.wgsl: the
 * material of a prefab or of a shape that owns material components, slot 0 the default one */
typedef struct box_render_material_t {
    uint32_t color;         /**< Rgb, display encoded bytes: r | g << 8 | b << 16 */
    float metallic;         /**< PbrMaterial.metallic, clamped to 0..1 */
    float roughness;        /**< PbrMaterial.roughness, clamped to 0..1 */
    float cutoff;           /**< AlphaCutoff clamped to 0..1, 0 without one */
    float emissive[3];      /**< Linear emitted color times its strength */
    uint32_t attenuation_color; /**< Transmission.attenuation_color, display encoded bytes:
                             *   r | g << 8 | b << 16, white without Transmission */
    float uv[4];            /**< TextureTransform: u scale, v scale, u offset, v offset; the
                             *   offset plus the wrapped TextureScroll.velocity offset */
    float transmission_factor; /**< Transmission.transmission_factor, 0 without one */
    float ior;              /**< Transmission.ior, BOX_MATERIAL_IOR without one */
    float thickness_factor; /**< Transmission.thickness_factor, 0 without one or when negative */
    float attenuation_distance; /**< Transmission.attenuation_distance,
                             *   BOX_MATERIAL_ATTENUATION_DISTANCE without one */
    uint32_t clear_coat;    /**< ClearCoat strength | roughness << 16, two unorm16 clamped to
                             *   0..1, 0 without one or with a strength of 0 */
    uint32_t anisotropy;    /**< SpecularAnisotropy strength | rotation << 16, two unorm16, the
                             *   strength clamped to 0..1 and the rotation wrapped to 0..2 pi
                             *   over 2 pi, 0 without one or with a strength of 0 */
    union {                 /**< The Sheen and DiffuseTransmission of a record without Water,
                             *   the scatter of one with Water */
        struct {            /**< The Sheen and DiffuseTransmission of a record without Water */
            uint32_t sheen; /**< Sheen r | g << 8 | b << 16 | roughness << 24, the color
                             *   display encoded and the roughness a unorm8 clamped to 0..1, 0
                             *   without one or with a black color */
            uint32_t diffuse_transmission; /**< DiffuseTransmission r | g << 8 | b << 16 |
                             *   factor << 24, the color display encoded and the factor a
                             *   unorm8 clamped to 0..1, 0 without one */
        };

        struct {            /**< The scatter of a record with Water, which ignores Sheen and
                             *   DiffuseTransmission */
            uint32_t water_scatter_color; /**< Water.scatter_color, display encoded bytes:
                             *   r | g << 8 | b << 16, 0 without a scatter */
            float water_scatter; /**< Water.scatter, 0 without one or when negative or not
                             *   finite, which tells a record without scatter */
        };
    };
    union {                 /**< The DiffuseTransmission of a record without Water, the shore
                             *   waves of one with Water */
        struct {            /**< The DiffuseTransmission of a record without Water */
            float thickness; /**< DiffuseTransmission.thickness, 0 without one */
            float diffuse_blur; /**< DiffuseTransmission.blur, 0 without one or with a negative
                             *   or non finite blur */
        };

        struct {            /**< The shore waves of a record with Water, which ignores
                             *   DiffuseTransmission */
            float water_shore_phase; /**< Total render time over Water.shore_period wrapped to
                             *   0..1 (box_draws_water_shore_phase), 0 without shore waves */
            float water_shore_reach; /**< Water.shore_reach of a Water with a shore_period
                             *   above 0, 0 without shore waves or when negative or not finite,
                             *   which tells a record without them */
        };
    };
    uint32_t mapping;       /**< TextureMapping.mode in the low byte | blend << 16, a unorm16
                             *   clamped to 0..1; MappingUv (0) without one. For a MappingFit
                             *   see BOX_RENDER_MAPPING_FIT and BOX_RENDER_MAPPING_FIT_UV */
    float mapping_size;     /**< TextureMapping.size of a projected mapping, 1 when it is
                             *   not positive and finite; 0 for MappingUv. For a MappingFit see
                             *   BOX_RENDER_MAPPING_FIT and BOX_RENDER_MAPPING_FIT_UV */
    float normal_offset[2]; /**< Wrapped TextureScroll.normal_velocity offset the normal map
                             *   adds to uv, 0 without one */
    union {                 /**< The Fresnel of a record without Water, the WaterCaustics of
                             *   one with Water */
        struct {            /**< The Fresnel of a record without Water */
            uint32_t fresnel_color[2]; /**< Fresnel.color in linear light as unorm16:
                                     *   r | g << 16, b | 0 << 16; 0 without one */
            float fresnel_strength; /**< Fresnel.strength, 0 without one or when negative or
                                     *   not finite */
            float fresnel_power;    /**< Fresnel.power, 0 without one or when negative or not
                                     *   finite */
            float fresnel_bias;     /**< Fresnel.bias, 0 without one or when not finite */
            float fresnel_opacity;  /**< Fresnel.opacity clamped to 0..1, 0 without one or when
                                     *   not finite */
        };

        struct {            /**< The WaterCaustics of a record with Water, which ignores
                             *   Fresnel */
            float caustics_offset[2]; /**< Offset of the water frame of the WaterCaustics in
                                     *   cells: integral of WaterFlow velocity over 1 / scale,
                                     *   wrapped to 0..BOX_RENDER_CAUSTICS_PERIOD, 0 without one */
            float caustics_strength; /**< WaterCaustics.strength, 0 without one or when
                                     *   negative or not finite, which tells a record without
                                     *   caustics */
            float caustics_frequency; /**< 1 over WaterCaustics.scale, which is at least
                                     *   BOX_RENDER_CAUSTICS_MIN; 0 without one */
            float caustics_depth;   /**< WaterCaustics.depth, at least BOX_RENDER_CAUSTICS_MIN;
                                     *   0 without one */
            float caustics_phase;   /**< WaterCaustics.speed times the total render time over
                                     *   BOX_RENDER_CAUSTICS_LOOP, wrapped to 0..1
                                     *   (box_draws_water_caustics_phase); 0 without one */
        };
    };
    float water_ripple_offset[2]; /**< Wrapped Water.ripple_velocity offset of the second normal
                             *   sample, 0 without one */
    uint32_t water_shallow; /**< Water.shallow_color, display encoded bytes: r | g << 8 | b << 16,
                             *   0 without one */
    uint32_t water_deep;    /**< Water.deep_color, display encoded bytes, 0 without one */
    uint32_t water_foam;    /**< Water.foam_color, display encoded bytes, 0 without one */
    float water_depth;      /**< Water.depth, at least BOX_RENDER_WATER_MIN (the depth of a
                             *   Water that is not positive and finite); 0 without one, which
                             *   tells a record without Water */
    float water_visibility; /**< Water.visibility, at least BOX_RENDER_WATER_MIN, 0 without one */
    float water_refraction; /**< Water.refraction, 0 without one or when not finite */
    float water_foam_width; /**< Water.foam_width, 0 without one or when negative or not
                             *   finite */
    float water_foam_scale; /**< Water.foam_scale, 0 without one or when not finite */
    float water_ripple_scale; /**< Water.ripple_scale, 0 without one, when negative or not
                             *   finite */
    uint32_t water_flags;   /**< BOX_RENDER_WATER_* flags in bit 0, the set of its waves in
                             *   bits 1..7 (0 without WaterWaves), display encoded Water.absorption
                             *   as r << 8 | g << 16 | b << 24; 0 without one */
    union {                 /**< The Distortion of a record without Water, the flow mapping of
                             *   the textures of one with Water */
        struct {            /**< The Distortion of a record without Water */
            float distortion_strength; /**< Distortion.strength, 0 without one or when
                                     *   negative or not finite */
            float distortion_frequency; /**< 1 over Distortion.scale, which is at least
                                     *   BOX_RENDER_DISTORTION_MIN; 0 without one */
            float distortion_phase; /**< Distortion.speed times the total render time wrapped
                                     *   to 0..1 (box_draws_distortion_phase), 0 without one */
            uint32_t distortion_flags; /**< BOX_RENDER_DISTORTION_* flags, 0 without one */
        };

        struct {            /**< The WaterFlow.textures of a record with Water, which ignores
                             *   Distortion */
            float water_flow[2]; /**< WaterFlow.velocity, world X and Z, of a Water whose
                                     *   textures flow (0 when not finite); 0 without */
            float water_flow_phase; /**< Total render time over BOX_RENDER_WATER_FLOW_PERIOD
                                     *   wrapped to 0..1 (box_draws_water_flow_phase), 0
                                     *   without */
            uint32_t water_flow_flags; /**< BOX_RENDER_WATER_FLOW_TEXTURES when the textures
                                     *   flow, 0 without */
        };
    };
    float wind_bend;        /**< WindSway.bend, 0 without one or when not finite */
    float wind_height;      /**< WindSway.height, at least BOX_RENDER_WIND_MIN, 0 without one */
    float wind_base;        /**< WindSway.base relative to the render origin, or as it is
                             *   with BOX_RENDER_WIND_LOCAL; 0 without one or when not finite */
    float wind_flutter;     /**< WindSway.flutter, 0 without one, when negative or not finite */
    float wind_reach;       /**< WindSway.flutter_reach, at least BOX_RENDER_WIND_MIN, 0
                             *   without one */
    float wind_flutter_phase; /**< WindSway.flutter_frequency times the wind clock wrapped
                             *   to 0..1, 0 without one */
    uint32_t flags;         /**< BOX_RENDER_WIND_* of a WindSway, BOX_RENDER_REVEAL_* of a
                             *   VertexReveal with channel 0..7 (softness 0 when negative or not
                             *   finite), BOX_RENDER_OCCLUSION_* of a VertexOcclusion; 0 without */
    float reveal_threshold; /**< VertexReveal.threshold, 0 without one or when not finite */
    float wind_branch;      /**< WindSway.branch of a record with BOX_RENDER_WIND_PIVOTS, 0
                             *   without pivots or when not finite */
    float wind_branch_phase; /**< WindSway.branch_frequency times the wind clock wrapped
                             *   to 0..1 with BOX_RENDER_WIND_PIVOTS, 0 without */
    float occlusion_strength; /**< VertexOcclusion.strength clamped to 0..1 of a record with
                             *   BOX_RENDER_OCCLUSION_PRESENT, 0 without one */
    float wind_pad;         /**< 0, pads the record to a multiple of 16 bytes */
    float motion_uv[2];     /**< TextureScroll.velocity, texture widths per second the shader
                             *   moves uv[2] and uv[3] by (material_fetch of material.wgsl), 0
                             *   without one or when not finite */
    float motion_normal[2]; /**< TextureScroll.normal_velocity, which moves normal_offset */
    float motion_ripple[2]; /**< Water.ripple_velocity of a Water with a ripple scale, which
                             *   moves water_ripple_offset, 0 without */
    float motion_caustics[2]; /**< Cells per second the water frame of the WaterCaustics moves:
                             *   the WaterFlow velocity over the scale, which moves
                             *   caustics_offset, 0 without */
    float motion_caustics_phase; /**< WaterCaustics.speed over BOX_RENDER_CAUSTICS_LOOP, loops
                             *   per second of caustics_phase, 0 without */
    float motion_shore;     /**< 1 over Water.shore_period, waves per second of
                             *   water_shore_phase, 0 without shore waves */
    float motion_phase;     /**< Distortion.speed, cycles per second of distortion_phase; for a
                             *   Water whose textures flow 1 over BOX_RENDER_WATER_FLOW_PERIOD,
                             *   which moves water_flow_phase; 0 without */
    float motion_flutter;   /**< WindSway.flutter_frequency, cycles per second of the wind clock
                             *   of wind_flutter_phase, 0 without one or when not finite */
    float motion_branch;    /**< WindSway.branch_frequency with BOX_RENDER_WIND_PIVOTS, cycles
                             *   per second of the wind clock of wind_branch_phase, 0 without */
    float motion_pad[3];    /**< 0, pads the record to a multiple of 16 bytes */
} box_render_material_t;

/** The clock of a frame, which the 16 motion words of record 0 of the material table hold on
 * the GPU (the default material never moves).
 *
 * The words of a record that change with the time are packed for the epoch of the table, and
 * material_fetch of material.wgsl moves them on by their motion words times the seconds since.
 * It is uploaded in each frame it changed, so a frame in which no material changed uploads no
 * record. */
typedef struct box_render_material_clock_t {
    float time;             /**< Seconds of render time since the epoch of the table */
    float clock;            /**< Seconds of the wind clock (WindStatus.clock) since the epoch */
    float wind_offset[2];   /**< box_render_wind_t.offset of the frame */
    float wind_direction[2]; /**< box_render_wind_t.direction of the frame */
    float wind_speed;       /**< box_render_wind_t.speed of the frame */
    float wind_gust;        /**< box_render_wind_t.gust of the frame */
    float wind_frequency;   /**< box_render_wind_t.frequency of the frame */
    float wind_sway;        /**< box_render_wind_t.sway of the frame */
    float skin_clock[2];    /**< Game time (box_game_time) the clips of the Skin instances
                             *   play by, as box_render_skin_clock splits it */
    float skin_world_clock[2]; /**< Time of the world the clips of the Skin instances with
                                *   UnscaledTime play by, split the same way */
    float pad[2];           /**< 0 */
} box_render_material_clock_t;

/** Seconds after which the material table starts a new epoch and packs its moving records for
 * it, so the seconds since stay exact enough in a float */
#define BOX_RENDER_MATERIAL_EPOCH (256.0)

/** Flag of a record with a VertexReveal (box_render_material_t.flags) */
#define BOX_RENDER_REVEAL_PRESENT (1u << 1)

/** Flag of a VertexReveal record that hides above the threshold (VertexReveal.invert) */
#define BOX_RENDER_REVEAL_INVERT (1u << 2)

/** Bit of the flags at which the data channel of a VertexReveal record starts, 3 bits */
#define BOX_RENDER_REVEAL_CHANNEL_SHIFT (3)

/** Bit of the flags at which the softness of a VertexReveal record starts, a half float */
#define BOX_RENDER_REVEAL_SOFTNESS_SHIFT (16)

/** Smallest Distortion.scale of a record */
#define BOX_RENDER_DISTORTION_MIN (1e-3f)

/** Flag of a Distortion record: the material has a Distortion */
#define BOX_RENDER_DISTORTION_PRESENT (1u << 0)

/** Flag of a Distortion record without Transmission: the transmission words are those of a
 * factor of 1 without refraction or absorption, and the snapshot is sampled at its sharp
 * level */
#define BOX_RENDER_DISTORTION_SHARP (1u << 1)

/** Bits of box_render_mesh_shading_t.material that hold the slot of the material table, the
 * planet light slot is above them */
#define BOX_RENDER_MESH_MATERIAL_BITS (24)

/** Mask of the slot of the material table in box_render_mesh_shading_t.material */
#define BOX_RENDER_MESH_MATERIAL_MASK ((1u << BOX_RENDER_MESH_MATERIAL_BITS) - 1u)

/** Shading of a mesh instance, the shading stream of a mesh instance page, MeshShading of
 * instance.wgsl.
 *
 * The tint is the composed mix of the tints of the ancestors and of the instance's own Tint
 * (box_draw_tint_t): a display encoded color becomes color * keep + add, as four unorm16.
 */
typedef struct box_render_mesh_shading_t {
    uint32_t material;      /**< Slot of the material table the instance renders with, or
                             *   with the planet light slot of the instance shifted by
                             *   BOX_RENDER_MESH_MATERIAL_BITS (box_draws_planet_material) */
    uint32_t tint[2];       /**< Tint add red | add green << 16, add blue | keep << 16 */
    float alpha;            /**< The opacity of the instance times that of its ancestors */
} box_render_mesh_shading_t;

#endif
