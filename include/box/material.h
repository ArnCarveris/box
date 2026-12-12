/**
 * @file box/material.h
 * @brief Material components: color, opacity, tint, PBR parameters, clear coat, anisotropy, sheen,
 * diffuse transmission, emission, Fresnel rim, transmission, distortion, water, water ripples and
 * wind sway.
 *
 * The box.material module resolves tints through the hierarchy and registers
 * the material layers a scene applies on top of the sampled surface.
 */

#ifndef BOX_MATERIAL_H
#define BOX_MATERIAL_H

#include "types.h"

#ifdef BOX_MATERIAL_IMPL
#define ECS_META_IMPL IMPL
#else
#define ECS_META_IMPL EXTERN
#endif

#ifdef __cplusplus
extern "C" {
#endif

/** Slot of the material table a shape renders with, set by the engine and read only for
 * applications, inherited by instances.
 *
 * The material components, such as Rgb, PbrMaterial, Transmission, Water, TextureScroll and
 * Fresnel, bring it along. A prefab that owns one gets a slot its instances share, a 3D shape
 * that owns one a slot of its own.
 *
 * Slot 0 is the default material, of a shape without any material component. An owned id that
 * was never handed a slot (a light, a 2D shape, a text) is UINT32_MAX.
 */
ECS_STRUCT(MaterialId, {
    uint32_t value; /**< Slot of the material table */
});

/** Base color, display encoded bytes, inherited by instances.
 *
 * An instance of a prefab reads the color of the prefab until it sets its own, and a change of
 * the color of the prefab reaches every instance that does not set its own.
 */
ECS_STRUCT(Rgb, {
    uint8_t r; /**< Red */
    uint8_t g; /**< Green */
    uint8_t b; /**< Blue */
});

/** Opacity from 0 (invisible) to 1 (opaque), default 1.
 *
 * Outside a UI tree it multiplies into the alpha of every shape below the entity, which needs
 * no shape of its own, so one Opacity on a node fades a hierarchy. In a UI tree an element with
 * children composites its subtree with the opacity instead.
 *
 * A shape whose resulting alpha is under 1 is drawn by the sorted blended pass and casts no
 * shadow; at 1 it stays in its opaque batch. A shape with AlphaCutoff tests the alpha against
 * its cutoff in the opaque pass instead. A shape with Transmission or Water ignores it.
 */
ECS_STRUCT(Opacity, {
    float value; /**< Opacity */
});

/** Cutoff a constructed AlphaCutoff tests against */
#define BOX_MATERIAL_CUTOFF (0.5f)

/** Alpha test of a shape, default 0.5: its fragments are kept or discarded, not blended.
 * Inherited by instances, like Rgb. Only 3D meshes are alpha tested, 2D shapes and text ignore
 * it; picking does not read textures, so a shape is picked by its whole geometry, holes included.
 *
 * A fragment is tested with the alpha the shape draws with without it (its Opacity times that of
 * its ancestors) times the alpha of its albedo texture (PbrTextures). Below value, clamped to
 * 0..1, it is discarded; otherwise it is written as opaque.
 *
 * With an Opaque or missing BlendMode it draws in the opaque pass whatever its Opacity, with its
 * holes in depth, shadows, captures and BackFacePlain back faces; otherwise it discards in the
 * sorted blended pass and casts no shadow. A shape with Transmission or Water ignores it.
 */
ECS_STRUCT(AlphaCutoff, {
    float value; /**< Alpha below which a fragment is discarded */
});

/** Color the display encoded base color (Rgb) mixes toward by the strength in a, before lighting.
 *
 * It is not transparency (Opacity) and applies to every shape below it through ChildOf and
 * Parent, composed from the root down: a child's tint mixes the result of its ancestors'. An
 * albedo texture multiplies the tinted color; emission is not tinted.
 *
 * Light and reflection bakes ignore it: they capture the color without the tint, and changing a
 * tint rebakes nothing.
 */
ECS_STRUCT(Tint, {
    uint8_t r;  /**< Red of the tint color */
    uint8_t g;  /**< Green of the tint color */
    uint8_t b;  /**< Blue of the tint color */
    uint8_t a;  /**< Tint strength, 0 leaves the color and 255 replaces it */
});

/** Metallic of a surface without PbrMaterial and of a constructed PbrMaterial: a dielectric */
#define BOX_MATERIAL_METALLIC (0.0f)

/** Roughness of a surface without PbrMaterial and of a constructed PbrMaterial: matte, as in
 * glTF. A smooth or glossy surface sets it explicitly. */
#define BOX_MATERIAL_ROUGHNESS (1.0f)

/** Physically based surface parameters, default metallic 0 and roughness 1 (matte), inherited
 * by instances, like Rgb.
 *
 * A field a scene does not set keeps its default, so a PbrMaterial that only sets metallic is as
 * rough as a shape without PbrMaterial.
 */
ECS_STRUCT(PbrMaterial, {
    float metallic;  /**< 0 dielectric to 1 metal */
    float roughness; /**< 0 mirror to 1 fully diffuse */
});

/** Strength of a constructed ClearCoat: a full coat */
#define BOX_MATERIAL_CLEAR_COAT_STRENGTH (1.0f)

/** Roughness of a constructed ClearCoat: a mirror like lacquer */
#define BOX_MATERIAL_CLEAR_COAT_ROUGHNESS (0.0f)

/** Thin dielectric layer over a 3D mesh (car paint, lacquer), glTF's KHR_materials_clearcoat,
 * default strength 1 and roughness 0, inherited like Rgb; a field a scene does not set keeps its
 * default, both clamp to 0..1. Only 3D meshes have a coat, 2D shapes and text ignore it.
 *
 * A dielectric of f0 0.04 on the geometric normal, not the normal map: direct light adds its GGX
 * lobe times Fc = F(l.h) * strength over 1 - Fc of the base, indirect light its reflection by its
 * split sum albedo over the rest. Emission is not attenuated; an unlit view ignores the coat.
 *
 * Transitionable (Transition): strength and roughness interpolate linearly by the timing
 * function, through a strength of 0 too; adding or removing ClearCoat animates from and to a
 * strength of 0 with on_add and on_remove of TransitionSpec, else it snaps.
 */
ECS_STRUCT(ClearCoat, {
    float strength;  /**< 0 no coat to 1 full coat */
    float roughness; /**< Roughness of the coat, 0 mirror to 1 fully diffuse */
});

/** Strength of a constructed SpecularAnisotropy: a fully stretched highlight */
#define BOX_MATERIAL_ANISOTROPY_STRENGTH (1.0f)

/** Rotation of a constructed SpecularAnisotropy: along the +U direction of the texture */
#define BOX_MATERIAL_ANISOTROPY_ROTATION (0.0f)

/** Highlight of a 3D mesh stretched along a direction in its surface (brushed metal, satin),
 * glTF's KHR_materials_anisotropy, default strength 1 and rotation 0, inherited like Rgb.
 *
 * Applies to the base lobe in direct and indirect light, not the clear coat. The direction is
 * +U of the cotangent frame of the UVs turned by rotation, so a continuous highlight needs a
 * continuous UV mapping. 2D shapes, text and unlit views ignore it.
 *
 * Transitionable: strength and rotation interpolate linearly; adding or removing it animates
 * from and to a strength of 0 with on_add and on_remove of TransitionSpec, else it snaps.
 */
ECS_STRUCT(SpecularAnisotropy, {
    float strength; /**< 0 isotropic to 1 fully stretched, clamped to 0..1 */
    float rotation; /**< Radians counter clockwise from the +U direction of the texture, around
                     *   the normal, wrapped to 0..2 pi */
});

/** Roughness of a constructed Sheen: a rim halfway between tight and broad */
#define BOX_MATERIAL_SHEEN_ROUGHNESS (0.5f)

/** Soft bright rim at grazing angles of a 3D mesh (velvet, cloth, dust), glTF's
 * KHR_materials_sheen, default a white color and roughness 0.5, inherited like Rgb; a field a
 * scene does not set keeps its default. Only 3D meshes have it, 2D shapes and text ignore it.
 *
 * As three.js: direct light adds a Charlie lobe with the Neubelt visibility, indirect light the
 * diffuse light by a fit of the sheen albedo, and the base keeps 1 - 0.157 * max(color), with no
 * lookup table. It lies under the clear coat; emission is not scaled, an unlit view ignores it.
 *
 * Transitionable (Transition): color interpolates per channel like Rgb and roughness linearly by
 * the timing function, through a black color too; adding or removing Sheen animates from and to
 * a black color with on_add and on_remove of TransitionSpec, else it snaps.
 */
ECS_STRUCT(Sheen, {
    Rgb color;       /**< Color of the sheen, display encoded, black for none */
    float roughness; /**< 0 tight rim to 1 broad, clamped to 0..1 */
});

/** Factor of a constructed DiffuseTransmission: half of the diffuse light passes through */
#define BOX_MATERIAL_DIFFUSE_TRANSMISSION_FACTOR (0.5f)

/** Diffuse light passing through a thin 3D surface (leaf, paper, lampshade), glTF's
 * KHR_materials_diffuse_transmission, default factor 0.5, white, thickness 0 and blur 0.
 *
 * A Lambert lobe on the inverted normal, none on metals; the shape stays opaque and its shadow
 * is not tinted. The blur applies only with Transmission (frosted glass): what shows through is
 * blurred by its distance behind the surface, so a touching object stays sharp.
 *
 * Transitionable: factor, thickness and blur interpolate linearly and color like Rgb; adding or
 * removing it animates from and to a factor of 0 with on_add and on_remove, else it snaps.
 */
ECS_STRUCT(DiffuseTransmission, {
    float factor;    /**< 0 all diffuse light is reflected to 1 all of it passes through,
                      *   clamped to 0..1 */
    Rgb color;       /**< Tint of the light that passes through, display encoded */
    float thickness; /**< World units a ray travels through the surface for its shadow lookup,
                      *   0 for a thin sheet */
    float blur;      /**< World units of blur radius per world unit of distance behind the
                      *   surface (the tangent of the cone light spreads into) of a shape with
                      *   Transmission, 0 for none */
});

/** Emitted light, inherited by instances, like Rgb. Tints do not apply to it. */
ECS_STRUCT(Emissive, {
    float strength; /**< Emission intensity */
    Rgb color;      /**< Emission color */
});

/** Strength of a constructed Fresnel: the emission of an Emissive of strength 1 at a grazing
 * angle */
#define BOX_MATERIAL_FRESNEL_STRENGTH (1.0f)

/** Power of a constructed Fresnel: a thin rim, as the Schlick term */
#define BOX_MATERIAL_FRESNEL_POWER (5.0f)

/** Bias of a constructed Fresnel: nothing where the surface faces the viewer */
#define BOX_MATERIAL_FRESNEL_BIAS (0.0f)

/** Opacity of a constructed Fresnel: the rim adds no alpha */
#define BOX_MATERIAL_FRESNEL_OPACITY (0.0f)

/** Artistic rim of a 3D mesh where its surface turns away from the viewer (force fields,
 * holograms, ghost and selection glows, the rim light of stylized characters), default a white
 * color, strength 1, power 5, bias 0 and opacity 0, inherited like Emissive.
 *
 * The factor is f = saturate(bias + pow(1 - saturate(dot(n, v)), power)), n the normal mapped
 * shading normal (flipped on back faces), v toward the camera. color * strength * f adds to the
 * emission, which Tint does not change and captures include.
 *
 * opacity * f adds to the alpha (up to 1) of a blended shape (Opacity under 1 or a BlendMode).
 * The specular Fresnel is unchanged. Needs a MeshShader with fresnel, else it is
 * ignored; 2D shapes and text ignore it.
 */
ECS_STRUCT(Fresnel, {
    Rgb color;      /**< Color of the rim, display encoded */
    float strength; /**< Emission intensity at a grazing angle, in the units of
                     *   Emissive.strength, 0 emits nothing */
    float power;    /**< Exponent of the falloff, higher for a thinner rim */
    float bias;     /**< Added to the factor before it is clamped, so a surface facing the viewer
                     *   can glow too */
    float opacity;  /**< Alpha added at the rim of a blended shape, 0..1 */
});

/** Index of refraction of a constructed Transmission and of a surface without one */
#define BOX_MATERIAL_IOR (1.5f)

/** Attenuation distance of a constructed Transmission and of a surface without one: light is
 * not absorbed */
#define BOX_MATERIAL_ATTENUATION_DISTANCE (1e10f)

/** Light passing through a 3D shape (glass), inherited by instances like Rgb, default factor 0,
 * ior 1.5, thickness 0, attenuation distance 1e10 and a white attenuation color.
 *
 * It draws in the sorted blended pass without depth writes, casts no shadow, is not captured and
 * ignores Opacity, BlendMode and AlphaCutoff. It shows a refracted, blurred and absorbed snapshot
 * of what its view drew before it, taken again at most 4 times a frame.
 *
 * A FogVolume in front fogs the surface, the snapshot holds the fog behind it. Transitionable: the
 * four floats interpolate linearly and attenuation_color like Rgb; adding or removing
 * Transmission changes the batch at once.
 */
ECS_STRUCT(Transmission, {
    float transmission_factor;  /**< 0 opaque to 1 fully transmissive */
    float ior;                  /**< Index of refraction */
    float thickness_factor;     /**< World units a ray travels through the volume, times the
                                 *   scale */
    float attenuation_distance; /**< Distance at which light has the attenuation color */
    Rgb attenuation_color;      /**< Color of the light after attenuation_distance, display
                                 *   encoded */
});

/** Strength of a constructed Distortion: a fraction of the image height */
#define BOX_MATERIAL_DISTORTION_STRENGTH (0.004f)

/** Scale of a constructed Distortion: world units of one feature of the noise */
#define BOX_MATERIAL_DISTORTION_SCALE (1.0f)

/** Speed of a constructed Distortion: features per second */
#define BOX_MATERIAL_DISTORTION_SPEED (0.5f)

/** Moving shimmer of the scene behind a 3D mesh (heat haze, shield bubbles), inherited by
 * instances like Rgb, default strength 0.004, scale 1 and speed 0.5. It draws like Transmission,
 * showing the snapshot of its view offset in screen space by noise that moves with the shape.
 *
 * The noise is sampled at the object position (in its TextureFrame with MappingFrame) and evolves
 * with the render time. The scene replaces the diffuse light; specular, Emissive and Fresnel add on
 * top. With Transmission it adds to the refraction, alone it is sharp. Water ignores it.
 *
 * Packed every frame while speed is not 0. Transitionable: the floats interpolate linearly, on_add
 * and on_remove from and to a strength of 0. Needs a MeshShader with distortion, else
 * it is ignored; 2D shapes and text ignore it.
 */
ECS_STRUCT(Distortion, {
    float strength; /**< Largest screen space offset of the scene behind, a fraction of the
                     *   image height */
    float scale;    /**< World units of one feature of the noise */
    float speed;    /**< How fast the pattern changes, in features per second */
});

/** Shallow color of a constructed Water, display encoded */
#define BOX_MATERIAL_WATER_SHALLOW_R (60)
#define BOX_MATERIAL_WATER_SHALLOW_G (170)
#define BOX_MATERIAL_WATER_SHALLOW_B (160)

/** Deep color of a constructed Water, display encoded */
#define BOX_MATERIAL_WATER_DEEP_R (8)
#define BOX_MATERIAL_WATER_DEEP_G (40)
#define BOX_MATERIAL_WATER_DEEP_B (64)

/** Depth of a constructed Water at which its body is about 95% deep_color, world units */
#define BOX_MATERIAL_WATER_DEPTH (3.0f)

/** Visibility of a constructed Water: world units along the view ray the scene behind shows
 * through */
#define BOX_MATERIAL_WATER_VISIBILITY (2.0f)

/** Absorption of a constructed Water, display encoded: white, the scene behind keeps its colors */
#define BOX_MATERIAL_WATER_ABSORPTION_R (255)
#define BOX_MATERIAL_WATER_ABSORPTION_G (255)
#define BOX_MATERIAL_WATER_ABSORPTION_B (255)

/** Refraction of a constructed Water, a fraction of the image height */
#define BOX_MATERIAL_WATER_REFRACTION (0.02f)

/** Foam color of a constructed Water, display encoded */
#define BOX_MATERIAL_WATER_FOAM_R (240)
#define BOX_MATERIAL_WATER_FOAM_G (245)
#define BOX_MATERIAL_WATER_FOAM_B (245)

/** Foam width of a constructed Water: the water depth below which foam appears, world units */
#define BOX_MATERIAL_WATER_FOAM_WIDTH (0.3f)

/** Foam scale of a constructed Water: the foam texture repeats as the UVs */
#define BOX_MATERIAL_WATER_FOAM_SCALE (1.0f)

/** Ripple scale of a constructed Water: no second normal sample */
#define BOX_MATERIAL_WATER_RIPPLE_SCALE (0.0f)

/** Scatter color of a constructed Water, display encoded: a turquoise */
#define BOX_MATERIAL_WATER_SCATTER_R (40)
#define BOX_MATERIAL_WATER_SCATTER_G (200)
#define BOX_MATERIAL_WATER_SCATTER_B (170)

/** Scatter of a constructed Water: no subsurface glow */
#define BOX_MATERIAL_WATER_SCATTER (0.0f)

/** Shore period of a constructed Water: no waves rolling in at the shore */
#define BOX_MATERIAL_WATER_SHORE_PERIOD (0.0f)

/** Shore reach of a constructed Water: the water depth at which a wave line forms, world units */
#define BOX_MATERIAL_WATER_SHORE_REACH (0.3f)

/** Surface of a body of water seen from above (ponds, lakes, the sea) on a 3D mesh, inherited by
 * instances like Rgb, default the BOX_MATERIAL_WATER_ constants. It draws like Transmission and
 * ignores Transmission, Opacity, BlendMode, AlphaCutoff, TextureBlend and back faces.
 *
 * The body mixes shallow_color to deep_color by 1 - exp(-3 d / depth), d the depth to the floor,
 * and covers the refracted scene behind by 1 - exp(-3 ray / visibility), tinting it by absorption
 * to the power ray / visibility. Foam covers below foam_width; specular uses roughness and F0 0.02.
 *
 * Waves are its PbrTextures.normal (TextureScroll, ripple_scale), under WaterWaves, WaterSpectrum
 * and WaterRipples; distant water widens its roughness to keep glints. Needs
 * a MeshShader with water, else it is ignored; 2D shapes and text ignore it.
 */
ECS_STRUCT(Water, {
    Rgb shallow_color;      /**< Color of the body where it is shallow, display encoded */
    Rgb deep_color;         /**< Color of the body where it is deep, display encoded */
    float depth;            /**< Water depth at which the body is about 95% deep_color, world
                             *   units */
    float visibility;       /**< World units of water along the view ray through which the scene
                             *   behind still shows */
    Rgb absorption;         /**< Color the scene behind takes on through `visibility` world
                             *   units of water along the view ray, display encoded; white for
                             *   no tint */
    float refraction;       /**< Screen space distortion of the scene behind by the normal, a
                             *   fraction of the image height */
    Rgb foam_color;         /**< Color of the foam, display encoded */
    float foam_width;       /**< Water depth below which foam appears, world units, 0 for none */
    ecs_entity_t foam_texture; /**< Texture whose red breaks up the foam, sampled with the UVs of
                             *   the shape times foam_scale and again rotated at a coarser
                             *   scale; 0 for a smooth band */
    float foam_scale;       /**< Repeats of the foam texture per repeat of the UVs */
    float ripple_scale;     /**< Scale of the UVs of a second sample of the normal map, 0 for
                             *   none */
    vec2 ripple_velocity;   /**< Texture widths per second the second sample moves, wrapped
                             *   in double precision like TextureScroll */
    Rgb scatter_color;      /**< Color of the sunlight scattered inside the body, display
                             *   encoded */
    float scatter;          /**< Strength of the sunlight scattered inside the body, glowing
                             *   through the crests of WaterWaves against the sun, 0 for none */
    float shore_period;     /**< Seconds between two foam lines rolling from shore_reach in to
                             *   the waterline, 0 for none */
    float shore_reach;      /**< Water depth at which a wave line forms, world units */
});

/** Waves a WaterWaves holds at most */
#define BOX_MATERIAL_WATER_WAVES (4)

/** Detail of a constructed WaterWaves: the normal map at its full weight */
#define BOX_MATERIAL_WATER_WAVES_DETAIL (1.0f)

/** Gravity of the deep water dispersion of a WaterWave without a speed, world units per second
 * squared */
#define BOX_MATERIAL_WATER_GRAVITY (9.81f)

/** One travelling Gerstner wave of a WaterWaves, all 0 when constructed: a disabled wave.
 *
 * The height of the wave at a world XZ point x is amplitude * sin(k dot(direction, x) - phase),
 * with k = 2 pi / wavelength; the phase grows with the time by k times the speed, plus k times
 * the WaterFlow velocity along the direction.
 */
ECS_STRUCT(WaterWave, {
    vec2 direction;   /**< Direction of travel in world XZ, normalized by the engine; zero (or not
                       *   finite) is +X */
    float wavelength; /**< World units between crests; at most 0 (or not finite) disables the
                       *   wave */
    float amplitude;  /**< World units, height of a crest above the mean surface */
    float steepness;  /**< 0..1, the Gerstner Q: 0 is a sine, 1 sharp crests and flat troughs;
                       *   clamped */
    float speed;      /**< World units per second the crests travel; 0 uses the deep water
                       *   dispersion sqrt(g wavelength / 2 pi) with g BOX_MATERIAL_WATER_GRAVITY */
});

/** Travelling waves of a Water (ponds, lakes, the sea): up to BOX_MATERIAL_WATER_WAVES Gerstner
 * waves whose analytic normal shades the surface, default no waves and a detail of 1. Inherited
 * by instances like Water; a field a scene does not set keeps its default.
 *
 * Only the shading normal changes (vertices, bounds and culling stay flat), in the frame the
 * WaterFlow of the shape moves, with the Water normal map blended over by detail. A wave shorter
 * than 4 pixels fades out and widens the roughness instead (see Water).
 *
 * Phases integrate in double precision on the CPU, so changing speed or flow moves on smoothly.
 * At most BOX_RENDER_WATER_WAVE_SETS - 1 materials show waves, later ones are flat. Needs Water
 * and a MeshShader with water, else it does nothing. Its fields have no transition.
 */
ECS_STRUCT(WaterWaves, {
    WaterWave waves[4]; /**< The waves, BOX_MATERIAL_WATER_WAVES; a wavelength of 0 skips one */
    float detail;       /**< Weight of the normal map relative to the waves, 0 for the waves
                         *   alone; negative or not finite is 0 */
});

/** Wind speed of a constructed WaterSpectrum, meters per second at 10 meters above the water */
#define BOX_MATERIAL_SPECTRUM_WIND_SPEED (4.0f)

/** World units of the tile of the largest cascade of a constructed WaterSpectrum */
#define BOX_MATERIAL_SPECTRUM_SIZE (32.0f)

/** Cascades of a constructed WaterSpectrum */
#define BOX_MATERIAL_SPECTRUM_CASCADES (2)

/** Most cascades of a WaterSpectrum */
#define BOX_MATERIAL_SPECTRUM_CASCADES_MAX (3)

/** Texels per side of a cascade of a constructed WaterSpectrum */
#define BOX_MATERIAL_SPECTRUM_RESOLUTION (128)

/** Fewest texels per side of a cascade of a WaterSpectrum */
#define BOX_MATERIAL_SPECTRUM_RESOLUTION_MIN (64)

/** Most texels per side of a cascade of a WaterSpectrum */
#define BOX_MATERIAL_SPECTRUM_RESOLUTION_MAX (256)

/** Directionality of a constructed WaterSpectrum: most waves follow the wind */
#define BOX_MATERIAL_SPECTRUM_DIRECTIONALITY (0.8f)

/** Amplitude of a constructed WaterSpectrum: the spectrum of the wind as is */
#define BOX_MATERIAL_SPECTRUM_AMPLITUDE (1.0f)

/** Detail of a constructed WaterSpectrum: the normal map at a quarter of its weight */
#define BOX_MATERIAL_SPECTRUM_DETAIL (0.25f)

/** Wind driven waves of a Water from an ocean spectrum: many waves that each travel at their own
 * speed, so the surface keeps changing shape. Inherited by instances like Water, default the
 * BOX_MATERIAL_SPECTRUM_ constants (a 4 m/s breeze along +X); world units are meters.
 *
 * A JONSWAP spectrum spread around the wind by directionality is drawn from seed and inverse FFTd
 * every frame into a tiling slope and height texture per cascade, each tile a fifth of the one
 * before. The time wraps at BOX_RENDER_SPECTRUM_PERIOD, so the waves repeat seamlessly.
 *
 * Like WaterWaves it changes only the shading normal, adding to them in the WaterFlow frame. A view
 * uses the first WaterSpectrum of its scene, more log an error. Needs Water and
 * a MeshShader with water. A disabled entity costs nothing. No transition.
 */
ECS_STRUCT(WaterSpectrum, {
    float wind_speed;       /**< Wind speed at 10 m above the water, m/s; 0 or less (or not
                             *   finite) for no waves */
    vec2 wind_direction;    /**< Direction the wind blows toward in world XZ, normalized by the
                             *   engine; zero (or not finite) is +X */
    float size;             /**< World units of the tile of the largest cascade; 0 or less (or
                             *   not finite) is the default */
    int32_t cascades;       /**< Cascades, clamped to 1..BOX_MATERIAL_SPECTRUM_CASCADES_MAX */
    int32_t resolution;     /**< Texels per side of a cascade, rounded to the nearest power of
                             *   two from BOX_MATERIAL_SPECTRUM_RESOLUTION_MIN to
                             *   BOX_MATERIAL_SPECTRUM_RESOLUTION_MAX */
    float directionality;   /**< 0..1, how much the waves follow the wind: 0 the same in every
                             *   direction, 1 none against the wind; clamped */
    float amplitude;        /**< Scale of the heights of the whole spectrum, 0 for flat water */
    uint32_t seed;          /**< Seed of the random amplitudes and phases of the waves */
    float detail;           /**< Weight of the normal map relative to the spectrum, 0 for the
                             *   spectrum alone; negative or not finite is 0 */
});

/** Velocity a Water surface moves with (a river, the water around a paddling boat), default
 * still, inherited by instances like Water. The WaterWaves of the shape travel in the frame
 * that moves with it: their phases integrate the velocity over the time.
 *
 * The field of a WaterRipples drifts with the WaterFlow of the Water shapes under it, blended
 * across seams; a RippleSource pushes relative to that flow. Without WaterWaves, a field or
 * textures it only stores the velocity; without Water it does nothing.
 *
 * With textures the normal map and foam_texture of the Water move with the local flow (two phase
 * flow mapping, BOX_RENDER_WATER_FLOW_PERIOD): the WaterRipples field velocity inside its window,
 * this velocity elsewhere. A TextureScroll still applies; the record is packed every frame.
 */
ECS_STRUCT(WaterFlow, {
    vec2 velocity; /**< World units per second (X, Z) the surface moves with */
    bool textures; /**< Whether the normal map and foam texture of the Water move with the flow */
});

/** Strength of a constructed WaterCaustics: the pattern at its full contrast */
#define BOX_MATERIAL_WATER_CAUSTICS_STRENGTH (1.0f)

/** Scale of a constructed WaterCaustics: world units of one cell of the pattern */
#define BOX_MATERIAL_WATER_CAUSTICS_SCALE (1.0f)

/** Speed of a constructed WaterCaustics, cells per second */
#define BOX_MATERIAL_WATER_CAUSTICS_SPEED (0.5f)

/** Depth of a constructed WaterCaustics: water depth at which they are gone, world units */
#define BOX_MATERIAL_WATER_CAUSTICS_DEPTH (2.0f)

/** Caustics of a Water: the bright, moving web of sunlight that the waves focus onto the floor,
 * default a strength of 1, cells of 1 world unit, a speed of 0.5 and a depth of 2. Inherited by
 * instances like Water; a field a scene does not set keeps its default.
 *
 * They light the floor seen through the water where the refracted sunlight entered: the color is
 * multiplied by 1 + strength (c - 1) k, c the pattern and k the light of the first directional
 * light there (shadow, cookie, elevation). They fade out with depth and foam covers them.
 *
 * The pattern drifts with the WaterFlow and changes with the render time times speed, packing the
 * record every frame. Needs Water and a MeshShader with water; a strength of 0 or
 * less draws as without one. Its fields have no transition.
 */
ECS_STRUCT(WaterCaustics, {
    float strength;   /**< How strongly the pattern brightens and darkens the floor, 0 for none */
    float scale;      /**< World units of one cell of the pattern; at most 0 or not finite is
                       *   the default */
    float speed;      /**< How fast the pattern changes, about cells per second, 0 for a still
                       *   pattern */
    float depth;      /**< Water depth over which the caustics blur and fade out, world units */
});

/** World units of the field of a constructed WaterRipples */
#define BOX_MATERIAL_RIPPLES_SIZE (32.0f)

/** Cells per side of the field of a constructed WaterRipples */
#define BOX_MATERIAL_RIPPLES_RESOLUTION (256)

/** Fewest cells per side of a field of WaterRipples */
#define BOX_MATERIAL_RIPPLES_RESOLUTION_MIN (64)

/** Most cells per side of a field of WaterRipples */
#define BOX_MATERIAL_RIPPLES_RESOLUTION_MAX (1024)

/** Wave speed of a constructed WaterRipples, world units per second */
#define BOX_MATERIAL_RIPPLES_WAVE_SPEED (2.0f)

/** Damping of a constructed WaterRipples: half the ripple energy is lost per second */
#define BOX_MATERIAL_RIPPLES_DAMPING (0.5f)

/** Strength of a constructed WaterRipples: the ripple normals at their full weight */
#define BOX_MATERIAL_RIPPLES_STRENGTH (1.0f)

/** Foam decay of a constructed WaterRipples: 40% of the foam fades per second */
#define BOX_MATERIAL_RIPPLES_FOAM_DECAY (0.4f)

/** Foam spread of a constructed WaterRipples, world units squared per second */
#define BOX_MATERIAL_RIPPLES_FOAM_SPREAD (0.02f)

/** Half size of a constructed RippleSource in its own X and Z, world units */
#define BOX_MATERIAL_RIPPLE_SOURCE_EXTENT (0.5f)

/** Strength of a constructed RippleSource */
#define BOX_MATERIAL_RIPPLE_SOURCE_STRENGTH (1.0f)

/** Interactive ripples of a Water, on the Water shape entity: a square height field simulated on
 * the GPU around follow, in which RippleSource entities leave wakes and box_material_ripple_at
 * makes rings, default the BOX_MATERIAL_RIPPLES_ constants and no crest foam.
 *
 * It steps the damped wave equation every BOX_RENDER_RIPPLE_STEP seconds, the same for a fixed
 * delta time, advecting heights and foam by the WaterFlow of the Water shapes it overlaps. The
 * window recenters by whole cells and fades to flat at its border, so waves do not reflect.
 *
 * A foam channel takes RippleSource.foam, box_material_foam_at and crest_foam, spreads, fades and
 * draws like shore foam. Water fragments in the window add the field normal. A view uses the first
 * field of its scene, more log an error. Needs Water and a MeshShader with water.
 */
ECS_STRUCT(WaterRipples, {
    float size;             /**< World units of the side of the square field, 0 or less (or
                             *   not finite) for no field */
    int32_t resolution;     /**< Cells per side, rounded to the nearest power of two from
                             *   BOX_MATERIAL_RIPPLES_RESOLUTION_MIN to
                             *   BOX_MATERIAL_RIPPLES_RESOLUTION_MAX */
    ecs_entity_t follow;    /**< Entity the field stays centered on, 0 for the Water entity */
    float wave_speed;       /**< World units per second the ripples spread */
    float damping;          /**< Share of the ripple energy lost per second, 0..1 */
    float strength;         /**< Scale of the ripple normals in the shading */
    float foam_decay;       /**< Share of the foam that fades per second, 0..1 */
    float foam_spread;      /**< World units squared per second the foam diffuses to its
                             *   neighbours, 0 for none; clamped so the steps stay stable */
    float crest_foam;       /**< Foam formed per second per unit of slope of the heights above
                             *   BOX_RENDER_RIPPLE_CREST_SLOPE, 0 for none */
});

/** Something that moves through the water (a boat, a swimmer, a paddle), default an ellipse of
 * half size 0.5 by 0.5 and a strength of 1. On any entity with a world transform.
 *
 * Every step it sinks the WaterRipples field under its ellipse (world position, yaw and scale) by
 * its speed relative to the local flow, so a still boat on a river leaves a wake and a drifting
 * rock none; foam lays a trail likewise. A field takes BOX_RENDER_RIPPLE_SOURCES at most.
 */
ECS_STRUCT(RippleSource, {
    vec2 extents;           /**< Half size in its own X and Z, world units, an ellipse */
    float strength;         /**< Height pushed per unit of speed through the water: the water at
                             *   the center sinks by 0.05 strength world units per world unit
                             *   the source travels through it */
    float foam;             /**< Foam laid down per unit of speed through the water: the foam
                             *   at the center grows by 2 foam per world unit the source travels
                             *   through it (1 is solid foam), 0 for none */
});

/** A disturbance of the field of a Water that box_material_ripple_at queued */
typedef struct box_material_ripple_t {
    ecs_entity_t water;     /**< Entity with the Water and WaterRipples */
    double position[3];     /**< World position of the center */
    float radius;           /**< World units of the radius */
    float strength;         /**< World units the water at the center sinks */
    float foam;             /**< Foam added at the center, 0..1 is a share of solid foam */
} box_material_ripple_t;

/** Disturb the field of the WaterRipples of a Water once (splashes, paddle strokes): on its next
 * step the water within radius sinks by strength at the center, less toward the edge, and a ring
 * spreads. Scripts call it as box.material.ripple_at(water, position, radius, strength).
 *
 * @param world The world
 * @param water Entity with Water and WaterRipples
 * @param position World position of the center, XZ is used
 * @param radius World units of the radius, above 0
 * @param strength World units the water sinks at the center, negative raises it
 * @return Whether it was queued; an error is logged for a water without WaterRipples or an
 * argument that is not finite or a radius of 0 or less
 */
bool box_material_ripple_at(
    ecs_world_t *world,
    ecs_entity_t water,
    const dvec3 position,
    float radius,
    float strength);

/** Splash foam onto the WaterRipples field of a Water once (spray, breaking waves): next step the
 * foam within radius grows by amount at the center, less toward the edge, and drifts and fades
 * like wake foam. Scripts call box.material.foam_at(water, position, radius, amount).
 *
 * @param world The world
 * @param water Entity with Water and WaterRipples
 * @param position World position of the center, XZ is used
 * @param radius World units of the radius, above 0
 * @param amount Foam added at the center, 1 is solid foam, negative clears it
 * @return Whether it was queued; an error is logged like for box_material_ripple_at
 */
bool box_material_foam_at(
    ecs_world_t *world,
    ecs_entity_t water,
    const dvec3 position,
    float radius,
    float amount);

/** Get the disturbances box_material_ripple_at and box_material_foam_at queued and the fields
 * did not apply yet, in call order, which the render extract removes once it applied them.
 *
 * @param world The world
 * @return The box_material_ripple_t, NULL before box.material was imported
 */
ecs_vec_t* box_material_ripples_queue(
    const ecs_world_t *world);

/** Equation the fragments of a material are combined with, default Opaque. A shape with
 * Transmission or Water ignores it. */
ECS_ENUM(BlendMode, {
    Opaque = 0,             /**< No blending, the fragment replaces the target */
    AlphaBlend = 1,         /**< Source over, the fragment is weighted by its alpha */
    PremultipliedAlpha = 2, /**< Source over with a color that already holds its alpha */
    Additive = 3,           /**< The fragment is added to the target */
    Multiply = 4,           /**< The fragment multiplies the target */
    Screen = 5,             /**< Inverse multiply, the target is brightened */
    Subtractive = 6,        /**< The fragment is subtracted from the target */
    Min = 7,                /**< The darker of the fragment and the target */
    Max = 8                 /**< The brighter of the fragment and the target */
});

/** One mesh shader of a scene (the nearest ancestor with Scene, else the default scene), with
 * the lighting features of its Scene. The engine compiles no others; a scene without one has
 * the implicit {surfaces: true}. Terrain tiles draw with Scene.terrain instead.
 *
 * A shape draws with the shader that has what it needs and the fewest other features, else
 * with the one that loses the fewest, with an error. The blend, a transmissive member, water,
 * texture_blend, texture_layers, vertex_data and impostors have to match exactly.
 */
ECS_STRUCT(MeshShader, {
    bool alpha_cutout;      /**< AlphaCutoff and VertexReveal, else the shapes are not tested */
    BlendMode blend;        /**< The blend mode of its shapes: a shape with a BlendMode or an
                             *   alpha below 1 needs a shader with its mode, Opaque for the
                             *   others */
    bool transmission;      /**< Transmission */
    bool texture_blend;     /**< TextureBlend, else the shapes draw with their PbrTextures */
    bool triplanar;         /**< A TextureMapping blend above 0, else the hard projection */
    bool sheen;             /**< Sheen */
    bool clear_coat;        /**< ClearCoat */
    bool anisotropy;        /**< SpecularAnisotropy */
    bool diffuse_transmission; /**< DiffuseTransmission */
    bool fresnel;           /**< Fresnel */
    bool water;             /**< Water */
    bool distortion;        /**< Distortion */
    bool texture_scroll;    /**< The normal map offset of a TextureScroll */
    bool wind;              /**< WindSway moved by the Wind, and the shapes of a Skin */
    bool texture_layers;    /**< TextureLayers */
    bool planar_reflection; /**< PlanarReflection: the shape of the plane shows the mirrored
                             *   image */
    bool double_sided;      /**< The back faces draw (BackFacePlain), else they are culled */
    bool surfaces;          /**< Parametric surfaces: extrusions, sweeps, lathes, lofts, shells,
                             *   beveled prisms and skins */
    bool vertex_data;       /**< Meshes with per vertex data (Mesh3.data0 to data3) */
    bool draw_range;        /**< Shapes with a DrawRange, which dither their fades */
    bool impostors;         /**< The cards of an Impostor, nothing else */
    bool parallax;          /**< ParallaxOcclusion with a PbrTextures.height map */
});

/** What the faces pointing away from the camera show, default BackFaceCull */
ECS_ENUM(BackFaceMode, {
    BackFaceCull = 0,     /**< Nothing, the faces are culled */
    BackFacePlain = 1     /**< The material constants without any texture */
});

/** What the samplers of a shape's PbrTextures do with UVs outside the 0..1 range */
ECS_ENUM(TextureWrap, {
    WrapRepeat = 0, /**< The texture tiles */
    WrapClamp = 1,  /**< The edge texel is held */
    WrapMirror = 2  /**< Every other tile is mirrored */
});

/** Scale and offset applied to the UVs of a material, defaults to 1, 1, 0, 0, inherited by
 * instances, like Rgb.
 *
 * A scale of 4 tiles the texture four times across the shape (with WrapRepeat); the offset
 * shifts the texture after the scale, in texture widths. UV 0, 0 is the top left of an image.
 */
ECS_STRUCT(TextureTransform, {
    float scale_x;  /**< U multiplier */
    float scale_y;  /**< V multiplier */
    float offset_x; /**< U addend, applied after the scale */
    float offset_y; /**< V addend, applied after the scale */
});

/** Velocity of a constructed TextureScroll, in texture widths per second: still */
#define BOX_MATERIAL_SCROLL_VELOCITY (0.0f)

/** Endless scrolling of the UVs of a 3D mesh (water, lava, conveyor belts, force fields),
 * default velocities of 0, inherited by instances like TextureTransform. Only 3D meshes scroll,
 * 2D shapes and text ignore it.
 *
 * Every PbrTextures layer moves by velocity times the total render time (that of LightCookie),
 * after TextureMapping and TextureTransform, whose offset and transitions it adds to; the normal
 * map moves by normal_velocity on top. Offsets wrap in double precision to 0..2 (WrapMirror).
 *
 * Its record is packed every frame; a capture sees the offset of its frame. TextureBlend layers
 * scroll by the velocity of the shape, not normal_velocity. normal_velocity needs
 * a MeshShader with texture_scroll, else it is ignored.
 */
ECS_STRUCT(TextureScroll, {
    vec2 velocity;        /**< Texture widths per second added to the UV offset of every layer */
    vec2 normal_velocity; /**< Texture widths per second added to the UV offset of the normal map
                           *   only, on top of velocity */
});

/** Hides the parts of a 3D mesh whose per vertex data channel is below a threshold, a material
 * component inherited by instances like Rgb, default channel 0, threshold 0, softness 0, not
 * inverted.
 *
 * channel picks one of the 8 per vertex data floats (Mesh3.data0 0..3, data1 4..7), interpolated
 * over each triangle: fragments below threshold (above with invert) are discarded, with a dithered
 * edge softness channel units wide. A part with all vertices below it is not drawn.
 *
 * It draws alpha tested in every pass, needing a MeshShader with alpha_cutout. The
 * threshold is in the material record: writing it animates every shape of the material at once.
 * Meshes without per vertex data, 2D shapes and text ignore it.
 */
ECS_STRUCT(VertexReveal, {
    int32_t channel;        /**< Data channel 0 to 7: data0.x to data0.w, then data1.x to
                             *   data1.w; out of range reveals everything */
    float threshold;        /**< Value below which the mesh is hidden */
    float softness;         /**< Width in channel units of the dithered edge above the threshold,
                             *   0 for a hard edge */
    bool invert;            /**< Hide above the threshold instead, the edge below it */
});

/** Default data channel of a constructed VertexOcclusion, the occlusion channel of foliage
 * (BOX_MESH_DATA_OCCLUSION) */
#define BOX_MATERIAL_OCCLUSION_CHANNEL (7)

/** Occlusion of the indirect light of a 3D mesh by one of its per vertex data channels, a
 * material component inherited by instances like Rgb, default channel 7 and strength 1.
 *
 * channel picks one of the 8 per vertex data floats (Mesh3.data0 0..3, data1 4..7) as an
 * occlusion, 1 open to 0 occluded, as the Crown node of a mesh graph writes it. The material
 * occlusion is multiplied by 1 - strength (1 - value), darkening only the indirect light.
 *
 * Only materials with MappingUv (foliage cards) apply it; projected mappings, meshes without per
 * vertex data, 2D shapes and text ignore it. Writing it reshades every shape of the material.
 */
ECS_STRUCT(VertexOcclusion, {
    int32_t channel;        /**< Data channel 0 to 7: data0.x to data0.w, then data1.x to
                             *   data1.w; out of range for none */
    float strength;         /**< How much of the occlusion applies, clamped to 0..1 */
});

/** Height of a constructed WindSway: world units above base at which the bend is full */
#define BOX_MATERIAL_SWAY_HEIGHT (1.0f)

/** Flutter frequency of a constructed WindSway, in Hz */
#define BOX_MATERIAL_SWAY_FLUTTER_FREQUENCY (2.0f)

/** Flutter reach of a constructed WindSway: world distance from the origin of the shape over
 * which the flutter rises from 0 to full */
#define BOX_MATERIAL_SWAY_FLUTTER_REACH (0.3f)

/** Branch frequency of a constructed WindSway, in Hz: the sway of the branches of level 1 */
#define BOX_MATERIAL_SWAY_BRANCH_FREQUENCY (0.5f)

/** Deepest branch level a WindSway with pivots tells apart; deeper levels sway as this one */
#define BOX_MATERIAL_SWAY_LEVELS (4)

/** Cells per object space unit of the grid the pivots of a WindSway with pivots snap down to */
#define BOX_MATERIAL_SWAY_GRID (256.0f)

/** Bias of the offsets of the ancestor pivots of a WindSway with pivots in grid cells: an
 * ancestor lies at most this many cells, 128 units, from the parent along each axis */
#define BOX_MATERIAL_SWAY_BIAS (32768)

/** Bending and fluttering of the vertices of a 3D mesh in the Wind (trees, bushes, grass), a
 * material component inherited by instances like Rgb, default bend 0, height 1, base 0, flutter
 * 0, flutter_frequency 2, flutter_reach 0.3, no pivots, branch 0 and branch_frequency 0.5.
 *
 * A vertex bends by bend times the wind strength at its world XZ times ((y - base) / height)^2,
 * clamped, so all shapes of a plant move together; flutter adds a fast motion weighted by its
 * distance from the shape origin over flutter_reach. Every pass and the culling bounds agree.
 *
 * With pivots, branches of a merged mesh turn rigidly about their pivots by branch, swinging at
 * level times branch_frequency, with each of their ancestors. Packed every frame. Needs
 * a MeshShader with wind, else it is ignored; 2D shapes and text ignore it.
 */
ECS_STRUCT(WindSway, {
    float bend;             /**< World units a vertex at height moves per unit of wind speed,
                             *   0 for a rigid shape */
    float height;           /**< World height above base at which the bend reaches its full
                             *   amount; at least 0.001 */
    float base;             /**< World Y at which the displacement is 0, the ground; with
                             *   local_base the height above the origin of the shape */
    float flutter;          /**< World units of the fast local flutter at full wind, 0 for
                             *   none */
    float flutter_frequency; /**< Hz of the flutter at full wind, slower in a light wind */
    float flutter_reach;    /**< World distance from the origin of the shape over which the
                             *   flutter rises from 0 to full; at least 0.001; unused with pivots
                             *   on a mesh with data, whose flutter is weighted by data0.w */
    bool pivots;            /**< Read the pivot, level, phase, stiffness and flutter weight of
                             *   every vertex from data0, data2 and data3 of the mesh as
                             *   box_wind_sway_vertex packs them; data1 stays free
                             *
                             *   A mesh without data sways as without pivots */
    float branch;           /**< Radians a branch with pivots and a stiffness of 0 turns about
                             *   its pivot at full wind, 0 for rigid branches */
    float branch_frequency; /**< Hz of the swing of the branches of level 1 at full wind,
                             *   slower in a light wind; level n swings n times as fast */
    bool foliage;           /**< With pivots, read only data0, as MeshGraph foliage (Cards)
                             *   holds it: every vertex turns about the pivot of its twig with a
                             *   stiffness of 0, so the stems stay on it */
    bool local_base;        /**< Measure base from the world Y of the origin of the shape
                             *   instead of from world Y 0, so a plant bends from its own foot
                             *   wherever it stands */
});

/** Pack the per vertex data a WindSway with pivots reads for a vertex of a branch. The pivots
 * are stored snapped down to the grid of BOX_MATERIAL_SWAY_GRID, so box_wind_sway_ancestors
 * unpacks the pivot of an ancestor as the same floats the ancestor's own data0 holds.
 *
 * @param data0 Receives the snapped pivot in xyz, in w the level plus 0.5 times the flutter weight
 * @param data2 Receives the snapped parent pivot in xyz, in w the stiffnesses of the branch and its
 *   three ancestors, round(63 stiffness) in 6 bits each, the branch lowest
 * @param data3 Receives the grandparent and great grandparent pivots as offsets from the parent
 *   pivot in cells of 1 / BOX_MATERIAL_SWAY_GRID plus BOX_MATERIAL_SWAY_BIAS, 16 bits each
 * @param pivot Object space pivot of the branch of the vertex
 * @param level Level of the branch, 0 for the trunk, clamped to 0..BOX_MATERIAL_SWAY_LEVELS
 * @param weight Flutter weight of the vertex, 0..1
 * @param ancestors Object space pivots of the parent, grandparent and great grandparent, the
 *   first level - 1 of them (at most 3) read; NULL below level 2
 * @param stiffness Stiffnesses of the branch, its parent, grandparent and great grandparent,
 *   0..1 (1 does not swing), the first level of them (at most 4) read; NULL for 0
 */
void box_wind_sway_vertex(
    vec4 data0,
    vec4 data2,
    vec4 data3,
    const vec3 pivot,
    int32_t level,
    float weight,
    const vec3 *ancestors,
    const float *stiffness);

/** Unpack the pivots of the ancestors of a vertex from the data box_wind_sway_vertex packs, as
 * a WindSway with pivots does: snapped to the grid of BOX_MATERIAL_SWAY_GRID.
 *
 * @param data2 The parent pivot and the stiffnesses
 * @param data3 The grandparent and great grandparent pivots
 * @param ancestors Receives the pivots of the parent, grandparent and great grandparent
 */
void box_wind_sway_ancestors(
    const vec4 data2,
    const vec4 data3,
    vec3 ancestors[3]);

/** Where the texture coordinates of a material come from */
ECS_ENUM(TextureMappingMode, {
    MappingUv = 0,      /**< The UVs of the mesh, the default */
    MappingObject = 1,  /**< Projected from the object space position times the instance scale,
                         *   relative to the scale of the nearest TextureFrame if any */
    MappingWorld = 2,   /**< Projected from the world position, fixed in the world */
    MappingFrame = 3,   /**< Projected from the position in the space of the nearest
                         *   TextureFrame, the shape or an ancestor; moves and scales with
                         *   that frame */
    MappingFit = 4      /**< Whole repeats of about size on every face of the shape, starting
                         *   at its edges (see TextureMapping) */
});

/** How the texture coordinates of a material are made, default MappingUv with a size of 1 and a
 * blend of 0, inherited by instances, like TextureTransform, which applies after the mapping.
 * Parametric surfaces other than a BeveledPrism keep their own UVs, except as Sweep describes.
 *
 * MappingObject projects the object position times the instance scale (over the TextureFrame
 * scale), MappingWorld the world position, MappingFrame the position in the nearest TextureFrame
 * (else the world), over size onto the dominant axis plane like a Box; blend mixes all three.
 *
 * MappingFit fits whole repeats of about size to every face from edge to edge (under half of
 * size: the start of one), on the bounds of flat shapes and the UVs of round ones, Arch and
 * ArchPanel (see TextureFit); other shapes, whose UVs follow their parameters, a Lathe, Sweep
 * or Loft, keep their own UVs, and blend is ignored.
 */
ECS_STRUCT(TextureMapping, {
    TextureMappingMode mode; /**< Source of the texture coordinates */
    float size;         /**< World units one repeat of the texture covers with MappingObject
                         *   and MappingWorld, default 1; a size that is not positive and finite
                         *   is 1 */
    float blend;        /**< Width of the triplanar blend, 0..1, default 0 for the hard
                         *   projection on the dominant axis; clamped to 0..1, not finite is 0 */
});

/** Flat caps of a round shape for TextureFit.caps */
typedef enum box_texture_fit_cap_t {
    BOX_TEXTURE_FIT_TOP = 1,    /**< The faces with the normal +y are a cap */
    BOX_TEXTURE_FIT_BOTTOM = 2  /**< The faces with the normal -y are a cap */
} box_texture_fit_cap_t;

/** Sides of the bounds of a shape for TextureFit.bounds */
typedef enum box_texture_fit_side_t {
    BOX_TEXTURE_FIT_POS_X = 1,  /**< The side at x 0.5 of the unit mesh */
    BOX_TEXTURE_FIT_NEG_X = 2,  /**< The side at x -0.5 */
    BOX_TEXTURE_FIT_POS_Y = 4,  /**< The side at y 0.5 */
    BOX_TEXTURE_FIT_NEG_Y = 8,  /**< The side at y -0.5 */
    BOX_TEXTURE_FIT_POS_Z = 16, /**< The side at z 0.5 */
    BOX_TEXTURE_FIT_NEG_Z = 32  /**< The side at z -0.5 */
} box_texture_fit_side_t;

/** Repeats of the texture of a round shape, an Arch with an opening or an ArchPanel with a
 * MappingFit TextureMapping. The renderer writes it from the shape, its world scale and its
 * mapping: not for scenes to set. It gives the shape a material record of its own.
 *
 * The faces of an Arch and an ArchPanel that lie on a side of the bounds in bounds fit the bounds
 * as a Box does; the others, around the opening of an Arch and along the edge of an ArchPanel,
 * run the wall repeats across the depth and along their length.
 */
ECS_STRUCT(TextureFit, {
    float wall_u;       /**< Repeats around the axis, a whole number of at least 1; across the
                         *   depth of an Arch or ArchPanel, as wall_v */
    float wall_v;       /**< Repeats along the wall, whole, or the part of one a short wall
                         *   shows */
    float cap_u;        /**< Repeats across the caps along x, as wall_v */
    float cap_v;        /**< Repeats across the caps along z, as wall_v */
    uint8_t caps;       /**< box_texture_fit_cap_t of the flat caps of the shape */
    uint8_t bounds;     /**< box_texture_fit_side_t of the sides of the bounds whose faces fit
                         *   the bounds, 0 for a round shape */
});

/** Texture entities for each PBR layer, 0 for none, inherited by instances like Rgb, part of the
 * batch of a shape, not the material table, so PbrTextures brings no MaterialId. Minified color
 * layers average linear light, ORM and normal stored values, a texture shared by both as color.
 *
 * A texture entity has a TexturePath (box/texture.h) or is a Surface's texture, sampling its
 * image of the same frame; until loaded or when missing the layer has no effect. BackFacePlain
 * back faces sample no textures, except the albedo alpha of a shape with AlphaCutoff.
 *
 * The ORM layer packs glTF's occlusion and metallic roughness textures, stored, not display
 * encoded: green multiplies PbrMaterial.roughness, blue PbrMaterial.metallic, red is the
 * indirect light occlusion (1 for unoccluded). A missing layer is white, a no-op.
 */
ECS_STRUCT(PbrTextures, {
    ecs_entity_t albedo;    /**< Multiplied with the base color and opacity, display encoded;
                             *   its alpha only shows with a blend mode or AlphaCutoff. Any layer
                             *   samples a TexturePath.single_channel one as (r, 0, 0, 1), stored */
    ecs_entity_t emissive;  /**< Multiplied with the Emissive color times its strength */
    ecs_entity_t orm;       /**< Occlusion (red), roughness (green) and metallic (blue), stored */
    ecs_entity_t normal;    /**< Tangent space normal map, green points up the image */
    ecs_entity_t height;    /**< Height map whose red is the height, stored, 1 at the surface
                             *   and 0 ParallaxOcclusion.depth below it; only a
                             *   ParallaxOcclusion and a TerrainMaterial sample it */
});

/** Depth of a constructed ParallaxOcclusion: world units between heights 1 and 0 */
#define BOX_MATERIAL_PARALLAX_DEPTH (0.05f)

/** Most steps of a constructed ParallaxOcclusion */
#define BOX_MATERIAL_PARALLAX_STEPS (32)

/** Distance of a constructed ParallaxOcclusion: world units from the camera at which it has
 * faded out */
#define BOX_MATERIAL_PARALLAX_DISTANCE (40.0f)

/** Parallax occlusion mapping of the PbrTextures.height map of a 3D shape: every layer is
 * sampled where the view ray meets the height field below the surface, so joints and pits look
 * deep on a flat face. A material component inherited by instances like Rgb, default depth 0.05,
 * steps 32 and distance 40.
 *
 * The ray is marched in steps over the pixels it crosses, at most steps of them, then refined
 * by a binary search. The effect fades out at grazing angles and over the last quarter of
 * distance. The silhouette, depth and shadows keep the surface. Works with every TextureMapping;
 * a triplanar blend marches the dominant projection and moves the others by the same offset.
 *
 * Needs a MeshShader with parallax, else it is ignored; transmissive shapes, Water, TextureBlend,
 * terrain, 2D shapes and text ignore it. A shape without a height map draws without it.
 */
ECS_STRUCT(ParallaxOcclusion, {
    float depth;            /**< World units from height 1, the surface, down to height 0; 0
                             *   (or not finite) for no effect */
    int32_t steps;          /**< Most steps of the march, clamped to 4..64 */
    float distance;         /**< World distance from the camera at which the effect has faded
                             *   out, over the last quarter of it; 0 for no fade */
});

/** Blend of up to four texture layers weighed by a mask (terrain, a path worn into turf), for
 * 3D shapes, inherited by instances and part of the batch of a shape like PbrTextures.
 *
 * The red, green, blue and alpha of the mask, normalized, weigh the PbrTextures of layers 0..3,
 * each with its own TextureTransform; where the sum is 0 layer 0 shows. The PbrTextures of the
 * shape are ignored except emissive; its Rgb, PbrMaterial, Tint and Emissive still apply.
 *
 * With a contrast above 0 layers meet at their heights, sharper with more contrast; 0 cross
 * fades. The alpha is the weighted alpha of the layers, which AlphaCutoff tests. 2D shapes ignore
 * it. A Terrain with a variation above 0 varies the brightness of its layers over the world.
 */
ECS_STRUCT(TextureBlend, {
    ecs_entity_t mask;      /**< Texture entity whose red, green, blue and alpha weigh layers
                             *   0..3, 0 for layer 0 alone */
    ecs_entity_t layers[4]; /**< Entities with PbrTextures and an optional TextureTransform, 0
                             *   for an unused layer */
    ecs_entity_t heights[4]; /**< Texture entity whose red is the height of each layer, stored,
                             *   0 for a flat height of 0.5; unused with a contrast of 0 */
    float contrast;         /**< Sharpness of the height based transitions, 0 (the default)
                             *   for the linear blend; not finite or negative is 0 */
    float variation;        /**< On a Terrain, how far the albedo of the layers varies in
                             *   brightness over patches of meters to tens of meters, from the
                             *   height of layer 0: 0 (the default) for none, clamped to 0..1 */
    int32_t strata;         /**< On a triplanar Terrain, one plus the layer whose beds follow the
                             *   folds of the world strata, tinted by their formation, so a rock
                             *   face does not repeat; 0 (the default) for none */
    float strata_fold;      /**< Meters the strata rise and fall over hundreds of meters, and
                             *   their beds thicken and thin over the height, 0 for none */
    float strata_tint;      /**< How far the brightness and hue of the formations of the strata
                             *   layer vary over the height, 0 for none, clamped to 0..1 */
});

/** Tiling of a constructed TextureVariation: the patches move and turn in full */
#define BOX_MATERIAL_VARIATION_TILING (1.0f)

/** Rotation of a constructed TextureVariation: the patches turn by any angle */
#define BOX_MATERIAL_VARIATION_ROTATION (1.0f)

/** Macro variation of a constructed TextureVariation */
#define BOX_MATERIAL_VARIATION_MACRO (0.5f)

/** Meters across the patches of the macro variation of a constructed TextureVariation */
#define BOX_MATERIAL_VARIATION_MACRO_SCALE (40.0f)

/** Breaks up the repeats of the kinds of a TileTerrain on a Terrain: stochastic tiling moves and
 * turns the whole tile of a kind in patches half a tile across, its normals with it, keeping its
 * contrast, and the macro variation varies brightness, hue and roughness over macro_scale meters.
 *
 * On the PbrTextures entity of a kind it sets the tiling and rotation of the kind, on the terrain
 * those of the other kinds and the macro variation; without one the defaults apply. A kind with
 * slabs or bricks on its tile grid takes tiling 0, one with rows rotation 0. Inherited like Rgb.
 *
 * @code
 * paving { PbrTextures: {albedo: slabs_atlas}, texture.Variation: {tiling: 0} }
 * @endcode
 */
ECS_STRUCT(TextureVariation, {
    float tiling;           /**< How far the stochastic tiling moves and turns the patches, 0
                             *   for the plain repeat, clamped to 0..1, default 1 */
    float rotation;         /**< Largest turn of a patch as a share of half a turn, 0 for a
                             *   texture with a direction such as rows or planks, clamped to
                             *   0..1, default 1 */
    float macro;            /**< How far the brightness, hue and roughness vary over the world,
                             *   0 for none, clamped to 0..1, default 0.5 */
    float macro_scale;      /**< Meters across the patches of the macro variation, not positive
                             *   or not finite for the default, 40 */
});

/** How a TextureLayer changes one property of the surface beneath it where it covers it */
ECS_ENUM(TextureLayerBlend, {
    LayerKeep = 0,      /**< The property is left as it is */
    LayerMix = 1,       /**< The property is replaced by the value of the layer */
    LayerMultiply = 2   /**< The property is multiplied by the value of the layer */
});

/** Amount of a constructed TextureLayer: it covers everything its rules allow */
#define BOX_MATERIAL_LAYER_AMOUNT (1.0f)

/** Contrast of a constructed TextureLayer: a coverage edge over an eighth of the score */
#define BOX_MATERIAL_LAYER_CONTRAST (8.0f)

/** Layers a TextureLayers applies */
#define BOX_MATERIAL_TEXTURE_LAYERS (4)

/** A layer that paints over or modifies the resolved surface of the shapes whose TextureLayers
 * list it (snow, wetness, puddles, moss, frost, dust), default amount 1, direction up, contrast 8,
 * albedo and roughness LayerMix, metallic and occlusion LayerKeep, the other fields 0.
 *
 * Its Rgb, PbrMaterial and PbrTextures give its look, placed by its TextureMapping (MappingWorld by
 * default), TextureTransform and TextureScroll. Coverage scores how well the normal faces
 * direction (see facing) times the mask, raised in cavities by cavity; amount thresholds it.
 *
 * Each property keeps, mixes or multiplies by the coverage; fields are read every frame, so they
 * animate without rebatching. Needs a MeshShader with texture_layers; Transmission,
 * Distortion, 2D shapes and text ignore it, a Water shape uses only its normal.
 */
ECS_STRUCT(TextureLayer, {
    float amount;           /**< Coverage, 0 none to 1 everything the rules allow */
    vec3 direction;         /**< World direction the covered surfaces face, normalized; zero
                             *   is up */
    float facing;           /**< 0 ignores the orientation, 1 only covers surfaces that face
                             *   direction fully; clamped to 0..1 */
    ecs_entity_t mask;      /**< Texture entity whose red is a coverage pattern, 0 for none: by
                             *   the mapping of the layer, or a TextureGraph on DomainWorld from
                             *   above in its window, covering nothing outside it */
    float cavity;           /**< -1..1: positive covers the occluded crevices first (puddles,
                             *   dust), negative the open ridges first (worn edges), 0 ignores
                             *   the occlusion */
    float contrast;         /**< Sharpness of the coverage edge, larger is harder; not positive
                             *   or not finite is the default */
    TextureLayerBlend albedo;    /**< How the albedo changes */
    TextureLayerBlend roughness; /**< How the roughness changes */
    TextureLayerBlend metallic;  /**< How the metallic changes */
    TextureLayerBlend occlusion; /**< How the occlusion changes */
    float normal;           /**< 0..1, how much the layer normal replaces the shading normal
                             *   where covered */
    float porosity;         /**< 0..1, how much the change of albedo and roughness follows the
                             *   porosity, (1 - metallic) roughness, of the surface beneath */
    float altitude;         /**< Absolute world height in meters below which the layer covers
                             *   nothing with altitude_fade above 0, above which it covers
                             *   nothing with altitude_fade below 0 */
    float altitude_fade;    /**< Meters past altitude over which the score rises from 0 to 1:
                             *   positive above it, negative below, so a smaller amount covers
                             *   only the higher or lower places; 0 (the default) ignores it */
    bool above_ground;      /**< altitude is the height above the ground under the surface
                             *   instead of world height: the TerrainSampled terrain of its scene
                             *   within 128 m of the render origin, else world height 0 */
    bool repeat;            /**< Sample the projected maps once, so they repeat every mapping
                             *   size; false (the default) hides the repetition with three
                             *   samples per map. A MappingUv layer always samples once */
});

/** Up to BOX_MATERIAL_TEXTURE_LAYERS TextureLayer entities applied in order over the resolved
 * surface of a 3D shape, after its PbrTextures, TextureBlend or TileTerrain and before lighting,
 * inherited by instances and part of the batch of a shape like PbrTextures.
 *
 * Shapes with the same layers share a batch and draw with a MeshShader with texture_layers. A
 * shape without TextureLayers or in a scene without such a MeshShader draws as without the
 * feature. A layer entity of 0, deleted or without TextureLayer does nothing.
 */
ECS_STRUCT(TextureLayers, {
    ecs_entity_t layers[4]; /**< Entities with TextureLayer, 0 for an unused slot */
});

/** Material properties change every frame, applies to descendants */
extern ECS_TAG_DECLARE(DynamicMaterial);

/** Marks an entity as the frame of the projected textures of its subtree: a MappingFrame
 * material of the entity or of a descendant projects from the position relative to the nearest
 * one, so shapes under one frame show one continuous texture that moves with it */
extern ECS_TAG_DECLARE(TextureFrame);

/** Marks a shape whose UVs are lengths in its units, a Roof, with a MappingObject TextureMapping:
 * its texture coordinates are its UVs over the mapping size, as those of a Sweep are. The
 * renderer adds it: not for scenes to set. It gives the shape a material record of its own. */
extern ECS_TAG_DECLARE(TextureLengths);

/** Keeps an entity and its descendants out of the shadow pass of every view */
extern ECS_TAG_DECLARE(NoShadow);

/** Marks the fixture of a light, such as a lamp bulb or a lantern glass, applies to descendants.
 *
 * A 3D shape with it casts shadows as usual for the directional light and every spot and point
 * light, except into the tile of a light whose world position is inside the world bounds of the
 * shape: the local bounds of its mesh or surface moved by its model matrix, inclusive.
 *
 * The box is conservative: a large fixture also skips other lights inside its box. The shape
 * still receives light and shadows and is drawn as before. NoShadow wins, 2D shapes ignore it. */
extern ECS_TAG_DECLARE(LightFixture);

/** Register the box.material module.
 *
 * @param world The world
 */
void BoxMaterialImport(
    ecs_world_t *world);

#ifdef __cplusplus
}
#endif

#undef ECS_META_IMPL

#endif
