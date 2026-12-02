/**
 * @file render/effects.h
 * @brief Post effects of the views: bloom, exposure and the LUTs (effects.c), depth of field,
 * tonemap, chromatic aberration and grading.
 */

#ifndef BOX_RENDER_EFFECTS_H
#define BOX_RENDER_EFFECTS_H

#include "render.h"

/** Texels along each edge of the Tony McMapface LUT */
#define BOX_RENDER_TONY_SIZE (48)

/** Texels of the Tony McMapface LUT */
#define BOX_RENDER_TONY_TEXELS (BOX_RENDER_TONY_SIZE * BOX_RENDER_TONY_SIZE * BOX_RENDER_TONY_SIZE)

/** File of the Tony McMapface LUT, found like a shader file */
#define BOX_RENDER_TONY_PATH "etc/luts/tony_mc_mapface.dds"

/** Register the system that adds the effect passes of every view to the packet.
 *
 * Runs after the light extract, because fog is lit by the lights of the scene of the view.
 *
 * @param world The world
 */
void box_render_effects_init(
    ecs_world_t *world);

/** Resolve settings of effects: clamp every field to its valid range, values apply as set.
 *
 * @param in The settings of an effect entity
 * @param out Receives the resolved settings
 */
void box_render_bloom_settings(
    const Bloom *in,
    Bloom *out);

/** Resolve the settings of the ambient occlusion of a view.
 *
 * @param in The settings of an effect entity
 * @param out Receives the resolved settings
 */
void box_render_gtao_settings(
    const Gtao *in,
    Gtao *out);

/** Resolve the settings of a fog pass.
 *
 * @param in The settings of an effect entity
 * @param out Receives the resolved settings
 */
void box_render_fog_settings(
    const HeightFog *in,
    HeightFog *out);

/** Resolve the settings of a depth of field pass.
 *
 * @param in The settings of an effect entity
 * @param out Receives the resolved settings
 */
void box_render_depth_of_field_settings(
    const DepthOfField *in,
    DepthOfField *out);

/** Get the constants that turn a reversed Z depth of a camera into view depth, as
 * etc/shaders/depth_of_field.wgsl does: z = (k[0] + k[1] * d) / (k[2] * d + k[3]). Depth is 1
 * at the near plane and 0 at the far plane, or at infinity for a perspective camera without one.
 *
 * @param camera The camera
 * @param out Receives the four constants
 */
void box_render_depth_of_field_linearize(
    const Camera *camera,
    float *out);

/** Get the signed circle of confusion of a view depth as etc/shaders/depth_of_field.wgsl
 * computes it: -1 in front of the focus at the largest blur, 0 sharp, +1 behind it at the
 * largest blur. The near side is 0 without near_blur.
 *
 * @param dof The resolved settings
 * @param z The view depth, INFINITY for a pixel without geometry
 * @return The circle of confusion
 */
float box_render_depth_of_field_coc(
    const DepthOfField *dof,
    float z);

/** Resolve the settings of an adapted exposure.
 *
 * @param in The settings of an effect entity
 * @param out Receives the resolved settings
 */
void box_render_exposure_settings(
    const AutoExposure *in,
    AutoExposure *out);

/** Resolve the settings of an anti aliasing pass.
 *
 * @param in The settings of an effect entity
 * @param out Receives the resolved settings
 */
void box_render_smaa_settings(
    const Smaa *in,
    Smaa *out);

/** Resolve the settings of a fast anti aliasing pass.
 *
 * @param in The settings of an effect entity
 * @param out Receives the resolved settings
 */
void box_render_fxaa_settings(
    const Fxaa *in,
    Fxaa *out);

/** Resolve the settings of a color grading pass.
 *
 * @param in The settings of an effect entity
 * @param out Receives the resolved settings
 */
void box_render_grading_settings(
    const ColorGrading *in,
    ColorGrading *out);

/** Resolve the settings of a vignette pass.
 *
 * @param in The settings of an effect entity
 * @param out Receives the resolved settings
 */
void box_render_vignette_settings(
    const Vignette *in,
    Vignette *out);

/** Resolve the settings of a chromatic aberration pass.
 *
 * @param in The settings of an effect entity
 * @param out Receives the resolved settings
 */
void box_render_chromatic_aberration_settings(
    const ChromaticAberration *in,
    ChromaticAberration *out);

/** Get the matrix of the white balance and exposure of a color grading: a chromatic adaptation
 * in LMS space as in Unity and Bevy, times the exposure; the identity times the exposure when
 * temperature and tint are 0.
 *
 * @param g The resolved settings
 * @param out Receives the rows of the matrix, which multiplies a linear color
 */
void box_render_grading_balance(
    const ColorGrading *g,
    float out[3][3]);

/** Grade a linear color as etc/shaders/grading.wgsl does.
 *
 * @param g The resolved settings
 * @param display The input is in display range, after a Tonemap
 * @param lut RGBA8 rows of a strip LUT of lut_size slices as stored, sRGB encoded, NULL for none
 * @param lut_size Slices of the LUT, its height
 * @param in The color
 * @param out Receives the graded color
 */
void box_render_grading_apply(
    const ColorGrading *g,
    bool display,
    const uint8_t *lut,
    int32_t lut_size,
    const float *in,
    float *out);

/** Load the Tony McMapface LUT from its DDS file: 48^3 RGB9E5 texels, x fastest, then y, then z.
 *
 * @param path The file, relative paths are found like shader files
 * @param error Receives why the file cannot be used, NULL when it loads
 * @return The texels, freed with ecs_os_free, NULL when the file cannot be used
 */
uint32_t* box_render_tony_load(
    const char *path,
    char **error);

/** Decode a texel of the shared exponent format RGB9E5.
 *
 * @param texel The texel: 9 bit mantissas of r, g and b from the low bits, 5 bit exponent on top
 * @param out Receives the linear color
 */
void box_render_rgb9e5_decode(
    uint32_t texel,
    float *out);

/** Map a linear color with Tony McMapface, as etc/shaders/tonemap.wgsl does without its dither:
 * the LUT sampled with trilinear filtering at c / (c + 1), with half texel insets.
 *
 * @param lut The texels of the LUT, as box_render_tony_load returns them
 * @param in The color, after the exposure
 * @param out Receives the mapped color
 */
void box_render_tonemap_tony(
    const uint32_t *lut,
    const float *in,
    float *out);

#endif
