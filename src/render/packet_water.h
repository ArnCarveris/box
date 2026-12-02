/**
 * @file render/packet_water.h
 * @brief Packet records of the water: the wave sets, the ripple fields and the wave spectra.
 */

#ifndef BOX_RENDER_PACKET_WATER_H
#define BOX_RENDER_PACKET_WATER_H

#include "render_packet.h"

/** Buffer handle of the wave table: BOX_RENDER_WATER_WAVE_SETS box_render_water_waves_t, the
 * travelling waves of the Water materials with WaterWaves by the set their record names
 * (BOX_RENDER_WATER_WAVES_SHIFT), set 0 unused. Bound as uniforms by the view group of the
 * forward pass, which the Water fragments read it from. */
#define BOX_RENDER_BUFFER_WATER_WAVES (5)

/** Water (Scene.water): its shapes draw transmissive with the water override of the extended
 * mesh shader, which follows the water pipelines like the transmission override */
#define BOX_RENDER_FEATURE_WATER (1u << 17)

/** Bit of the water override */
#define BOX_RENDER_OVERRIDE_WATER (1u << 16)

/** Smallest WaterCaustics.scale and depth of a record */
#define BOX_RENDER_CAUSTICS_MIN (1e-3f)

/** Cells after which the pattern of WaterCaustics repeats, which the offset of its water frame
 * wraps at: its first layer repeats every BOX_RENDER_CAUSTICS_PERIOD cells, its second, 11 / 8
 * as fine, every 88 */
#define BOX_RENDER_CAUSTICS_PERIOD (64.0)

/** Cells (speed times seconds) after which the animation of WaterCaustics repeats: the phase is
 * that over this loop, 0..1 */
#define BOX_RENDER_CAUSTICS_LOOP (8.0)

/** Smallest depth and visibility of a Water record */
#define BOX_RENDER_WATER_MIN (1e-3f)

/** Flag of a Water record: it has a foam_texture, which the foam samples */
#define BOX_RENDER_WATER_FOAM_TEXTURE (1u << 0)

/** Flag of the water_flow_flags of a Water record: WaterFlow.textures, its normal map and foam
 * texture move with the flow (two phase flow mapping) */
#define BOX_RENDER_WATER_FLOW_TEXTURES (1u << 0)

/** Flag of the water_flow_flags of a Water record: the shape has or inherits a WaterSpectrum, so
 * its fragments take the slopes of the spectrum the view binds. Above the Distortion flags, which
 * share the word with records without Water. */
#define BOX_RENDER_WATER_FLOW_SPECTRUM (1u << 2)

/** Seconds of a cycle of the two phase flow mapping of WaterFlow.textures: each of the two
 * samples moves with the flow for this long, then resets while its weight is 0 */
#define BOX_RENDER_WATER_FLOW_PERIOD (1.0)

/** Bit of the Water record flags word at which the display encoded Water.absorption starts */
#define BOX_RENDER_WATER_ABSORPTION_SHIFT (8)

/** Bit of the Water record flags word at which the set of its waves in the wave table starts
 * (BOX_RENDER_BUFFER_WATER_WAVES), 0 for a Water without WaterWaves */
#define BOX_RENDER_WATER_WAVES_SHIFT (1)

/** Mask of the set of the waves of a Water record, after the shift */
#define BOX_RENDER_WATER_WAVES_MASK (0x7Fu)

/** Sets of the wave table, set 0 included, which means no waves: BOX_RENDER_WATER_WAVES_MASK + 1 */
#define BOX_RENDER_WATER_WAVE_SETS (128)

/** One wave of a set of the wave table, WaterWave of mesh_extended.wgsl */
typedef struct box_render_water_wave_t {
    float direction[2];     /**< Normalized direction of travel in world XZ */
    float k;                /**< Wave number 2 pi / wavelength, 0 for a disabled wave */
    float phase;            /**< Phase wrapped to 0..2 pi: the height is amplitude *
                             *   sin(k dot(direction, xz) - phase) */
    float slope;            /**< Amplitude times k, the largest slope of the wave; 0 for a
                             *   disabled wave */
    float steepness;        /**< Gerstner Q, 0..1 */
    float pad[2];           /**< Unused */
} box_render_water_wave_t;

/** A set of the wave table, the WaterWaves of one Water material, WaterWaveSet of
 * mesh_extended.wgsl */
typedef struct box_render_water_waves_t {
    box_render_water_wave_t waves[4]; /**< The waves, BOX_MATERIAL_WATER_WAVES */
    float detail;           /**< WaterWaves.detail, at least 0 */
    uint32_t count;         /**< Waves that are enabled */
    float pad[2];           /**< Unused */
} box_render_water_waves_t;

/** Seconds of a step of the field of WaterRipples */
#define BOX_RENDER_RIPPLE_STEP (1.0 / 120.0)

/** Steps of a field of WaterRipples a frame at most; a longer frame drops the rest of its time */
#define BOX_RENDER_RIPPLE_SUBSTEPS (8)

/** RippleSource entities a field of WaterRipples takes a frame at most */
#define BOX_RENDER_RIPPLE_SOURCES (64)

/** box_material_ripple_at disturbances a field of WaterRipples applies a frame at most, the
 * others wait for the next frame */
#define BOX_RENDER_RIPPLE_IMPULSES (64)

/** Largest Courant number c dt / dx of a field of WaterRipples, below the 1 / sqrt(2) bound of
 * the explicit 2D wave equation; the wave speed is clamped to it */
#define BOX_RENDER_RIPPLE_COURANT (0.5f)

/** World units the water under a RippleSource sinks per world unit it travels through the water,
 * times RippleSource.strength */
#define BOX_RENDER_RIPPLE_PUSH (0.05f)

/** Foam a RippleSource lays down at its center per world unit it travels through the water, times
 * RippleSource.foam */
#define BOX_RENDER_RIPPLE_FOAM_PUSH (2.0f)

/** Slope of the heights of a field of WaterRipples (world units per world unit) above which
 * WaterRipples.crest_foam forms foam, CREST_SLOPE of water_ripples.wgsl */
#define BOX_RENDER_RIPPLE_CREST_SLOPE (0.1f)

/** Largest share of the difference to its neighbours the foam of a cell takes per step, below the
 * 1 / 4 bound of the explicit 2D diffusion; WaterRipples.foam_spread is clamped to it */
#define BOX_RENDER_RIPPLE_FOAM_SPREAD_MAX (0.2f)

/** Relative speeds of a RippleSource below this push nothing, world units per second */
#define BOX_RENDER_RIPPLE_SPEED_MIN (1e-3f)

/** World units above or below the height of the Water entity within which a Water fragment takes
 * the normals of the field */
#define BOX_RENDER_RIPPLE_PLANE_TOLERANCE (0.5f)

/** Water shapes with a WaterFlow a field of WaterRipples takes a frame at most, the nearest to
 * the center of its window first; the others are ignored */
#define BOX_RENDER_RIPPLE_FLOWS (64)

/** World units inside the edges of the rectangle of a flowing Water over which its weight in the
 * velocity of a field of WaterRipples fades from 1 to 0 */
#define BOX_RENDER_RIPPLE_FLOW_FADE (1.0f)

/** Cells a step of a field of WaterRipples looks back along its velocity relative to the water
 * frame at most, REACH of water_ripples.wgsl */
#define BOX_RENDER_RIPPLE_FLOW_REACH (2.0f)

/** The oriented XZ rectangle of a Water shape with a WaterFlow over a field of WaterRipples,
 * FlowRect of water_ripples.wgsl. Positions and sizes are in cells from the corner of the window of
 * the frame (or in world units, for box_render_ripples_flow_at, as long as all are in the same
 * units). */
typedef struct box_render_ripple_flow_t {
    float center[2];        /**< Center of the rectangle */
    float axis[2];          /**< Its first axis in world XZ, normalized; the second is
                             *   (-axis[1], axis[0]) */
    float extents[2];       /**< Half size along its two axes */
    float velocity[2];      /**< WaterFlow velocity, world units per second (X, Z) */
} box_render_ripple_flow_t;

/** A source of a field of WaterRipples for the steps of a frame, RippleSource of
 * water_ripples.wgsl: a RippleSource (pushed every step) or a box_material_ripple_at disturbance
 * (once, on the first step). Positions are in cells from the corner of the window of the frame. */
typedef struct box_render_ripple_source_t {
    float from[2];          /**< Center at the start of the frame */
    float to[2];            /**< Center at the end of the frame; a step at time fraction t of
                             *   the frame is at mix(from, to, t) */
    float extents[2];       /**< Half size along its own X and Z, cells */
    float axis[2];          /**< Its own X axis in world XZ, normalized */
    float amount;           /**< Height added at the center per step, world units, negative
                             *   sinks the water */
    uint32_t once;          /**< 1 for a disturbance applied on the first step only */
    float foam;             /**< Foam added at the center per step, negative clears it */
    float pad;              /**< Unused */
} box_render_ripple_source_t;

/** A field of WaterRipples of a frame, simulated by the backend before the views draw.
 *
 * The window covers the cells origin .. origin + resolution - 1 of the water frame; the texel of
 * cell c is c mod resolution, so a window that moves keeps the heights of the cells it still
 * covers. */
typedef struct box_render_water_ripples_t {
    ecs_entity_t water;     /**< Entity with the Water and WaterRipples, the key of the field */
    ecs_entity_t scene;     /**< Scene root of the Water, 0 for the default scene */
    uint32_t resolution;    /**< Cells per side, a power of two */
    uint32_t steps;         /**< Steps of the frame, 0..BOX_RENDER_RIPPLE_SUBSTEPS */
    int32_t origin[2];      /**< Window origin modulo the resolution: the texel of its corner */
    int32_t shift[2];       /**< Cells the window moved since the previous frame, clamped to
                             *   -resolution..resolution; the cells that entered start flat */
    bool reset;             /**< The field starts flat: new, or a resolution that changed */
    float cell;             /**< World units of a cell */
    float courant2;         /**< (c dt / dx)^2 of the clamped wave speed */
    float keep;             /**< Factor of the vertical velocity a step keeps, from damping */
    float corner[2];        /**< World XZ of the corner of the window at the end of the frame */
    float height;           /**< Y of the Water entity relative to the render origin */
    float strength;         /**< WaterRipples.strength, 0 when not finite */
    float foam_spread;      /**< Share of the difference to its neighbours the foam of a cell
                             *   takes per step, from WaterRipples.foam_spread */
    float foam_keep;        /**< Factor of the foam a step keeps, from WaterRipples.foam_decay */
    float crest;            /**< Foam formed per step per unit of slope above
                             *   BOX_RENDER_RIPPLE_CREST_SLOPE, from WaterRipples.crest_foam */
    int32_t source_first;   /**< First of its sources in the ripple_sources of the packet */
    int32_t source_count;   /**< Its sources */
    float velocity[2];      /**< WaterFlow velocity of its Water that the window frame moves
                             *   with, world units per second, 0 for still water */
    int32_t flow_first;     /**< First of its flowing Water rectangles in the ripple_flows of
                             *   the packet */
    int32_t flow_count;     /**< Its flowing Water rectangles, the nearest to the center of the
                             *   window first */
    bool flowing;           /**< One of its rectangles flows relative to the frame, so the
                             *   steps advect the heights and the foam */
} box_render_water_ripples_t;

/** Cascades of a spectrum of WaterSpectrum at most, BOX_MATERIAL_SPECTRUM_CASCADES_MAX */
#define BOX_RENDER_SPECTRUM_CASCADES (3)

/** Seconds after which the waves of a WaterSpectrum repeat: their angular frequencies are
 * multiples of 2 pi over it, and the time is wrapped to it in double precision */
#define BOX_RENDER_SPECTRUM_PERIOD (256.0)

/** Ratio of the tile of a cascade of a WaterSpectrum to the tile of the next */
#define BOX_RENDER_SPECTRUM_RATIO (5.0f)

/** Cycles per its tile from which a cascade of a WaterSpectrum takes over the waves from the
 * previous one: the cut between cascade c - 1 and c is at the wave number 2 pi CUT / size of c */
#define BOX_RENDER_SPECTRUM_CUT (4.0f)

/** Wavelength in world units below which the waves of a WaterSpectrum are damped by
 * exp(-(k SHORTEST)^2) */
#define BOX_RENDER_SPECTRUM_SHORTEST (0.01f)

/** Share of the Nyquist wave number (pi resolution / size) of the last cascade of a WaterSpectrum
 * at which its waves end: shorter waves, down to two texels per wave and to the corners of the
 * grid, would show as a plaid of texels where the texture is magnified */
#define BOX_RENDER_SPECTRUM_NYQUIST (2.0f / 3.0f)

/** Wave number above all waves, the upper cut of the spectrum box_render_gpu_spectrum_fft
 * transforms */
#define BOX_RENDER_SPECTRUM_K_MAX (1e30f)

/** A spectrum of WaterSpectrum of a frame, evolved and inverse FFT'd by the backend before the
 * views draw, in a texture array of a layer per cascade. A view binds the one of its scene. */
typedef struct box_render_water_spectrum_t {
    ecs_entity_t water;     /**< Entity that owns the WaterSpectrum (the prefab of the shapes
                             *   that inherit it), the key of the spectrum */
    ecs_entity_t scene;     /**< Scene root of the shapes, 0 for the default scene */
    uint32_t resolution;    /**< Texels per side of a cascade, a power of two */
    uint32_t cascades;      /**< Cascades, 1..BOX_RENDER_SPECTRUM_CASCADES */
    uint32_t revision;      /**< Changes whenever the parameters of the initial spectrum do, so
                             *   the backend generates it again */
    uint32_t seed;          /**< WaterSpectrum.seed */
    float sizes[BOX_RENDER_SPECTRUM_CASCADES]; /**< World units of the tile of each cascade, 0
                             *   for the ones it lacks */
    float cuts[BOX_RENDER_SPECTRUM_CASCADES + 1]; /**< Wave numbers between the cascades:
                             *   cascade c holds cuts[c] <= |k| < cuts[c + 1], cuts[0] is 0 and
                             *   cuts[cascades] BOX_RENDER_SPECTRUM_NYQUIST times the Nyquist
                             *   wave number of the last cascade */
    float wind[2];          /**< Normalized direction the wind blows toward, world XZ */
    float wind_speed;       /**< Wind speed, 0 for no waves */
    float directionality;   /**< WaterSpectrum.directionality clamped to 0..1 */
    float amplitude;        /**< WaterSpectrum.amplitude, 0 when negative or not finite */
    float detail;           /**< WaterSpectrum.detail, 0 when negative or not finite */
    float time;             /**< Render time wrapped to 0..BOX_RENDER_SPECTRUM_PERIOD */
    float offset[2];        /**< World XZ the fragments add to their local world XZ to sample
                             *   the tiles: the render origin minus the
                             *   water frame, wrapped to 0..sizes[0] */
    float height_scale;     /**< One over twice the standard deviation of the height of the
                             *   spectrum, which brings its heights to about -1..1; 0 for flat
                             *   water */
} box_render_water_spectrum_t;

#endif
