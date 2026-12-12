/**
 * @file render/batch_material.c
 * @brief Shading, material, transform and surface records of batch instances.
 *
 * Converts display encoded colors to linear light, applies tints and packs the material, mesh
 * shading, transform and surface records that batches upload per instance.
 */

#include "draw.h"
#include "draw_material.h"
#include "draw_store.h"
#include "draw_text.h"
#include "draw_water.h"
#include "transitions.h"
#include "captures.h"
#include "textures.h"
#include "water.h"
#include "packet_material.h"
#include "packet_texture_graph.h"
#include "packet_transition.h"
#include "packet_water.h"
#include "wind.h"
#include "../terrain/terrain.h"
#include <math.h>
#include <float.h>

/** Color of a shape without Rgb, display encoded */
static const uint8_t box_draws_default_color[3] = { 204, 204, 204 };

/** Color of a 2D shape with an Image and without Rgb, which shows the texture as is */
static const uint8_t box_draws_image_color[3] = { 255, 255, 255 };

/** Keep a function out of line where the compiler supports it */
#if defined(__GNUC__) || defined(__clang__)
#define BOX_DRAWS_NOINLINE __attribute__((noinline))
#else
#define BOX_DRAWS_NOINLINE
#endif

/** Linear light of every display encoded channel value */
static float box_draws_srgb[256];

void box_draws_tables_init(void)
{
    int32_t i;
    for (i = 0; i < 256; i ++) {
        box_draws_srgb[i] = box_srgb8_to_linear((uint8_t)i);
    }
}

/** Convert a display encoded channel to linear light.
 *
 * @param value The channel
 * @return The linear value
 */
static float box_draws_linear(
    uint8_t value)
{
    return box_draws_srgb[value];
}

/** Convert a display encoded channel from 0 to 1 to linear light.
 *
 * Interpolates the table of the byte values, which stays within 1e-5 of the exact curve.
 *
 * @param value The channel
 * @return The linear value
 */
static float box_draws_linear_f(
    float value)
{
    float x = glm_clamp(value, 0.0f, 1.0f) * 255.0f;
    int32_t i = (int32_t)x;
    if (i > 254) {
        i = 254;
    }

    float f = x - (float)i;

    return box_draws_srgb[i] + (box_draws_srgb[i + 1] - box_draws_srgb[i]) * f;
}

void box_draws_tinted(
    float *out,
    const uint8_t *color,
    const box_draw_material_t *material)
{
    const box_draw_tint_t *inherited = material->inherited;
    const Tint *tint = material->tint;
    const uint8_t *own = tint ? &tint->r : NULL;
    float a = tint ? (float)tint->a / 255.0f : 0.0f;
    int32_t i;
    for (i = 0; i < 3; i ++) {
        float c = (float)color[i] / 255.0f;
        if (inherited) {
            c = c * inherited->keep + inherited->add[i];
        }

        if (own) {
            c += ((float)own[i] / 255.0f - c) * a;
        }

        out[i] = box_draws_linear_f(c);
    }
}

float box_draws_alpha(
    const box_draw_material_t *material)
{
    float alpha = material->opacity ? material->opacity->value : 1.0f;

    return glm_clamp(alpha, 0.0f, 1.0f) * material->fade;
}

bool box_draws_cutout(
    const AlphaCutoff *cutoff,
    const Shape2D *shape2d)
{
    return cutoff != NULL && shape2d == NULL;
}

uint8_t box_draws_blend(
    const BlendMode *mode,
    float alpha,
    bool cutout)
{
    uint8_t result = mode ? (uint8_t)*mode : (uint8_t)Opaque;
    if (result == Opaque && alpha < 1.0f && !cutout) {
        result = AlphaBlend;
    }

    return result;
}

bool box_draws_scene_cutout(
    const AlphaCutoff *cutoff,
    const VertexReveal *reveal,
    const Shape2D *shape2d,
    uint32_t features)
{
    return (box_draws_cutout(cutoff, shape2d) || (reveal && !shape2d)) &&
        (features & BOX_RENDER_FEATURE_ALPHA_CUTOUT);
}

uint8_t box_draws_scene_blend(
    const BlendMode *mode,
    float alpha,
    bool cutout,
    const Shape2D *shape2d,
    uint32_t features)
{
    uint8_t result = box_draws_blend(mode, alpha, cutout);
    if (!shape2d && !(features & BOX_RENDER_FEATURE_BLEND_MODES)) {
        result = Opaque;
    }

    return result;
}

/** Convert a value from 0 to 1 to unorm16.
 *
 * @param value The value
 * @return The unorm16 bits
 */
static uint32_t box_draws_unorm16(
    float value)
{
    return (uint32_t)(glm_clamp(value, 0.0f, 1.0f) * 65535.0f + 0.5f);
}

/** A value as a half float holds it (pack2x16float of the shaders): rounded to 11 significant
 * bits, for a normal half float.
 *
 * @param value The value
 * @return The rounded value
 */
static double box_draws_half_round(
    float value)
{
    int exponent;
    double m = frexp((double)value, &exponent);

    return ldexp(round(m * 2048.0) / 2048.0, exponent);
}

void box_draws_color_pack(
    uint32_t *out,
    const float *color)
{
    out[0] = box_draws_unorm16(color[0]) | (box_draws_unorm16(color[1]) << 16);
    out[1] = box_draws_unorm16(color[2]) | (box_draws_unorm16(color[3]) << 16);
}

/** Mix the color of a shape toward its tints and write the shape of a 2D shape.
 *
 * Kept out of line so the plain material path does not pay for the registers it needs.
 *
 * @param out The shading, with the plain material written
 * @param color The linear base color, receives the tinted one
 * @param material Material components of the entity
 * @param base The base color, display encoded
 */
static BOX_DRAWS_NOINLINE void box_draws_material_mixed(
    box_render_shading_t *out,
    float *color,
    const box_draw_material_t *material,
    const uint8_t *base)
{
    float border[3];
    bool tinted = material->inherited || material->tint;
    if (tinted) {
        box_draws_tinted(color, base, material);
    }

    if (material->shape2d && tinted) {
        box_draws_tinted(border, &material->shape2d->border_color.r, material);
    }

    if (material->shape2d) {
        box_draws_shape2d(out, material, tinted ? border : NULL);
    }
}

void box_draws_material(
    box_render_shading_t *out,
    const box_draw_material_t *material)
{
    const Rgb *color = material->color;
    const Emissive *emissive = material->emissive;
    const PbrMaterial *pbr = material->pbr;
    const TextureTransform *uv = material->uv;
    const uint8_t *base = color ? &color->r : box_draws_default_color;
    if (!color && material->shape2d && material->shape2d->texture) {
        base = box_draws_image_color;
    }

    float linear[4] = {
        box_draws_linear(base[0]),
        box_draws_linear(base[1]),
        box_draws_linear(base[2]),
        box_draws_alpha(material)
    };
    float strength = emissive && emissive->strength > 0.0f ? emissive->strength : 0.0f;
    out->emissive[0] = emissive ? box_draws_linear(emissive->color.r) * strength : 0.0f;
    out->emissive[1] = emissive ? box_draws_linear(emissive->color.g) * strength : 0.0f;
    out->emissive[2] = emissive ? box_draws_linear(emissive->color.b) * strength : 0.0f;
    out->emissive[3] = 0.0f;
    out->material[0] = pbr ? glm_clamp(pbr->metallic, 0.0f, 1.0f) : BOX_MATERIAL_METALLIC;
    out->material[1] = pbr ? glm_clamp(pbr->roughness, 0.0f, 1.0f) : BOX_MATERIAL_ROUGHNESS;
    out->material[2] = 0.0f;
    out->material[3] = 0.0f;
    out->uv[0] = uv ? uv->scale_x : 1.0f;
    out->uv[1] = uv ? uv->scale_y : 1.0f;
    out->uv[2] = uv ? uv->offset_x : 0.0f;
    out->uv[3] = uv ? uv->offset_y : 0.0f;
    out->ids[0] = material->clip > 0 ? (uint32_t)material->clip : 0u;
    out->ids[1] = material->rank;
    if (material->inherited || material->tint || material->shape2d) {
        box_draws_material_mixed(out, linear, material, base);
    }

    box_draws_color_pack(out->color, linear);
}

/** Pack a SpecularAnisotropy into the anisotropy word of a material record: the strength clamped
 * to 0..1 and the rotation wrapped to 0..2 pi over 2 pi, as two unorm16.
 *
 * @param anisotropy The component, NULL for none
 * @return strength | rotation << 16, 0 without one or with a strength of 0
 */
static uint32_t box_draws_anisotropy_pack(
    const SpecularAnisotropy *anisotropy)
{
    uint32_t result = 0u;
    if (anisotropy && box_draws_unorm16(anisotropy->strength)) {
        float turn = 2.0f * GLM_PIf;
        float rotation = anisotropy->rotation;
        rotation = isfinite(rotation) ? fmodf(rotation, turn) : 0.0f;
        if (rotation < 0.0f) {
            rotation += turn;
        }

        result = box_draws_unorm16(anisotropy->strength) |
            (box_draws_unorm16(rotation / turn) << 16);
    }

    return result;
}

/** Pack a Sheen into the sheen word of a material record: the display encoded color and the
 * roughness clamped to 0..1 as a unorm8.
 *
 * @param sheen The component, NULL for none
 * @return r | g << 8 | b << 16 | roughness << 24, 0 without one or with a black color
 */
static uint32_t box_draws_sheen_pack(
    const Sheen *sheen)
{
    uint32_t result = 0u;
    if (sheen && (sheen->color.r || sheen->color.g || sheen->color.b)) {
        float roughness = isfinite(sheen->roughness) ? sheen->roughness : 0.0f;
        uint32_t r = (uint32_t)(glm_clamp(roughness, 0.0f, 1.0f) * 255.0f + 0.5f);
        result = (uint32_t)sheen->color.r | ((uint32_t)sheen->color.g << 8) |
            ((uint32_t)sheen->color.b << 16) | (r << 24);
    }

    return result;
}

/** Pack a DiffuseTransmission into the diffuse_transmission word of a material record: the
 * display encoded color and the factor clamped to 0..1 as a unorm8.
 *
 * @param diffuse The component, NULL for none
 * @return r | g << 8 | b << 16 | factor << 24, 0 without one
 */
static uint32_t box_draws_diffuse_transmission_pack(
    const DiffuseTransmission *diffuse)
{
    uint32_t result = 0u;
    if (diffuse) {
        float factor = isfinite(diffuse->factor) ? diffuse->factor : 0.0f;
        uint32_t f = (uint32_t)(glm_clamp(factor, 0.0f, 1.0f) * 255.0f + 0.5f);
        result = (uint32_t)diffuse->color.r | ((uint32_t)diffuse->color.g << 8) |
            ((uint32_t)diffuse->color.b << 16) | (f << 24);
    }

    return result;
}

/** Pack a Fresnel into the fresnel words of a material record: the color in linear light as
 * unorm16, the strength and power when positive and finite, the bias when finite and the
 * opacity clamped to 0..1; all 0 without one.
 *
 * @param out The record
 * @param fresnel The component, NULL for none
 */
static void box_draws_fresnel_pack(
    box_render_material_t *out,
    const Fresnel *fresnel)
{
    out->fresnel_color[0] = 0u;
    out->fresnel_color[1] = 0u;
    out->fresnel_strength = 0.0f;
    out->fresnel_power = 0.0f;
    out->fresnel_bias = 0.0f;
    out->fresnel_opacity = 0.0f;
    if (fresnel) {
        out->fresnel_color[0] = box_draws_unorm16(box_draws_linear(fresnel->color.r)) |
            (box_draws_unorm16(box_draws_linear(fresnel->color.g)) << 16);
        out->fresnel_color[1] = box_draws_unorm16(box_draws_linear(fresnel->color.b));
        out->fresnel_strength = isfinite(fresnel->strength) && fresnel->strength > 0.0f
            ? fresnel->strength : 0.0f;
        out->fresnel_power = isfinite(fresnel->power) && fresnel->power > 0.0f
            ? fresnel->power : 0.0f;
        out->fresnel_bias = isfinite(fresnel->bias) ? fresnel->bias : 0.0f;
        out->fresnel_opacity = isfinite(fresnel->opacity)
            ? glm_clamp(fresnel->opacity, 0.0f, 1.0f) : 0.0f;
    }
}

/** Pack a Water into the water words of a material record: the colors display encoded, the
 * depth and visibility at least BOX_RENDER_WATER_MIN, the other floats when finite (foam width
 * and ripple scale when positive), the ripple offset wrapped at the time; 0 without one.
 *
 * The set of its WaterWaves in the wave table goes into the flags.
 *
 * @param out The record
 * @param water The component, NULL for none
 * @param waves Set of its WaterWaves in the wave table, 0 for none
 * @param time Total render time the ripple offset is computed at
 */
static void box_draws_water_pack(
    box_render_material_t *out,
    const Water *water,
    uint32_t waves,
    double time)
{
    out->water_ripple_offset[0] = 0.0f;
    out->water_ripple_offset[1] = 0.0f;
    out->water_shallow = 0u;
    out->water_deep = 0u;
    out->water_foam = 0u;
    out->water_depth = 0.0f;
    out->water_visibility = 0.0f;
    out->water_refraction = 0.0f;
    out->water_foam_width = 0.0f;
    out->water_foam_scale = 0.0f;
    out->water_ripple_scale = 0.0f;
    out->water_flags = 0u;
    if (!water) {
        goto done;
    }

    out->water_shallow = (uint32_t)water->shallow_color.r |
        ((uint32_t)water->shallow_color.g << 8) | ((uint32_t)water->shallow_color.b << 16);
    out->water_deep = (uint32_t)water->deep_color.r | ((uint32_t)water->deep_color.g << 8) |
        ((uint32_t)water->deep_color.b << 16);
    out->water_foam = (uint32_t)water->foam_color.r | ((uint32_t)water->foam_color.g << 8) |
        ((uint32_t)water->foam_color.b << 16);
    out->water_depth = isfinite(water->depth) && water->depth > BOX_RENDER_WATER_MIN
        ? water->depth : BOX_RENDER_WATER_MIN;
    out->water_visibility = isfinite(water->visibility) &&
        water->visibility > BOX_RENDER_WATER_MIN ? water->visibility : BOX_RENDER_WATER_MIN;
    out->water_refraction = isfinite(water->refraction) ? water->refraction : 0.0f;
    out->water_foam_width = isfinite(water->foam_width) && water->foam_width > 0.0f
        ? water->foam_width : 0.0f;
    out->water_foam_scale = isfinite(water->foam_scale) ? water->foam_scale : 0.0f;
    out->water_ripple_scale = isfinite(water->ripple_scale) && water->ripple_scale > 0.0f
        ? water->ripple_scale : 0.0f;
    out->water_flags = water->foam_texture ? BOX_RENDER_WATER_FOAM_TEXTURE : 0u;
    out->water_flags |= ((uint32_t)water->absorption.r | ((uint32_t)water->absorption.g << 8) |
        ((uint32_t)water->absorption.b << 16)) << BOX_RENDER_WATER_ABSORPTION_SHIFT;
    out->water_flags |= (waves & BOX_RENDER_WATER_WAVES_MASK) << BOX_RENDER_WATER_WAVES_SHIFT;
    if (out->water_ripple_scale > 0.0f) {
        TextureScroll ripple = {
            .velocity = { water->ripple_velocity[0], water->ripple_velocity[1] }
        };
        float offsets[4];
        box_draws_texture_scroll(&ripple, time, offsets);
        out->water_ripple_offset[0] = offsets[0];
        out->water_ripple_offset[1] = offsets[1];
        out->motion_ripple[0] = isfinite(water->ripple_velocity[0])
            ? water->ripple_velocity[0] : 0.0f;
        out->motion_ripple[1] = isfinite(water->ripple_velocity[1])
            ? water->ripple_velocity[1] : 0.0f;
    }

done:
    return;
}

/** Pack the scatter of a Water into the scatter words of its record, which hold the Sheen and
 * DiffuseTransmission of a record without Water: its strength when positive and finite and its
 * color display encoded; both 0 without a strength, which draws as without scatter.
 *
 * @param out The record
 * @param water The component
 */
static void box_draws_water_scatter_pack(
    box_render_material_t *out,
    const Water *water)
{
    out->water_scatter_color = 0u;
    out->water_scatter = 0.0f;
    if (isfinite(water->scatter) && water->scatter > 0.0f) {
        out->water_scatter = water->scatter;
        out->water_scatter_color = (uint32_t)water->scatter_color.r |
            ((uint32_t)water->scatter_color.g << 8) | ((uint32_t)water->scatter_color.b << 16);
    }
}

float box_draws_water_shore_phase(
    float period,
    double time)
{
    return isfinite(period) && period > 0.0f ? box_wrapf(time / (double)period, 1.0) : 0.0f;
}

/** Pack the shore waves of a Water into the shore words of its record, which hold the
 * DiffuseTransmission thickness and blur of a record without Water.
 *
 * With a finite shore_period above 0 and a positive, finite shore_reach they are its phase at
 * the time and the reach; both 0 otherwise, which draws as without shore waves.
 *
 * @param out The record
 * @param water The component
 * @param time Total render time the phase is computed at
 */
static void box_draws_water_shore_pack(
    box_render_material_t *out,
    const Water *water,
    double time)
{
    out->water_shore_phase = 0.0f;
    out->water_shore_reach = 0.0f;
    if (isfinite(water->shore_period) && water->shore_period > 0.0f &&
        isfinite(water->shore_reach) && water->shore_reach > 0.0f)
    {
        out->water_shore_reach = water->shore_reach;
        out->water_shore_phase = box_draws_water_shore_phase(water->shore_period, time);
        out->motion_shore = 1.0f / water->shore_period;
    }
}

float box_draws_water_flow_phase(
    double time)
{
    return box_wrapf(time / BOX_RENDER_WATER_FLOW_PERIOD, 1.0);
}

/** Pack the WaterFlow of a Water into the flow words of its record, which hold the Distortion of
 * a record without Water.
 *
 * With WaterFlow.textures they are its velocity (0 when not finite), the phase of the flow
 * mapping at the time and BOX_RENDER_WATER_FLOW_TEXTURES; 0 without one or without textures.
 *
 * @param out The record
 * @param flow The WaterFlow of the Water, NULL for none
 * @param time Total render time the phase is computed at
 */
static void box_draws_water_flow_pack(
    box_render_material_t *out,
    const WaterFlow *flow,
    double time)
{
    out->water_flow[0] = 0.0f;
    out->water_flow[1] = 0.0f;
    out->water_flow_phase = 0.0f;
    out->water_flow_flags = 0u;
    if (!flow || !flow->textures) {
        goto done;
    }

    out->water_flow[0] = isfinite(flow->velocity[0]) ? flow->velocity[0] : 0.0f;
    out->water_flow[1] = isfinite(flow->velocity[1]) ? flow->velocity[1] : 0.0f;
    out->water_flow_phase = box_draws_water_flow_phase(time);
    out->motion_phase = (float)(1.0 / BOX_RENDER_WATER_FLOW_PERIOD);
    out->water_flow_flags = BOX_RENDER_WATER_FLOW_TEXTURES;
done:
    return;
}

/** Pack a WaterCaustics into the caustics words of a Water record, which hold the Fresnel of a
 * record without Water: its strength when positive and finite, the inverse of its scale and its
 * depth (at least BOX_RENDER_CAUSTICS_MIN), its water frame and its phase at the time.
 *
 * Without one or without a strength the words are 0, which draws as without one.
 *
 * @param out The record
 * @param caustics The component, NULL for none
 * @param flow The WaterFlow of the Water its frame moves with, NULL for none
 * @param frame Offset of its water frame in cells, wrapped
 * @param origin Render origin, which the frame moves back by
 * @param time Total render time the phase is computed at
 */
static void box_draws_water_caustics_pack(
    box_render_material_t *out,
    const WaterCaustics *caustics,
    const WaterFlow *flow,
    const float *frame,
    const double *origin,
    double time)
{
    out->caustics_offset[0] = 0.0f;
    out->caustics_offset[1] = 0.0f;
    out->caustics_strength = 0.0f;
    out->caustics_frequency = 0.0f;
    out->caustics_depth = 0.0f;
    out->caustics_phase = 0.0f;
    if (!caustics || !isfinite(caustics->strength) || caustics->strength <= 0.0f) {
        goto done;
    }

    out->caustics_strength = caustics->strength;
    out->caustics_frequency = box_draws_water_caustics_frequency(caustics);
    out->caustics_depth = isfinite(caustics->depth) && caustics->depth > BOX_RENDER_CAUSTICS_MIN
        ? caustics->depth : BOX_RENDER_CAUSTICS_MIN;
    out->caustics_offset[0] = isfinite(frame[0]) ? frame[0] : 0.0f;
    out->caustics_offset[1] = isfinite(frame[1]) ? frame[1] : 0.0f;
    if (origin[0] != 0.0 || origin[2] != 0.0) {
        double frequency = (double)out->caustics_frequency;
        out->caustics_offset[0] = box_wrapf(
            (double)out->caustics_offset[0] - origin[0] * frequency,
            BOX_RENDER_CAUSTICS_PERIOD);
        out->caustics_offset[1] = box_wrapf(
            (double)out->caustics_offset[1] - origin[2] * frequency,
            BOX_RENDER_CAUSTICS_PERIOD);
    }

    out->caustics_phase = box_draws_water_caustics_phase(caustics->speed, time);
    out->motion_caustics_phase = isfinite(caustics->speed)
        ? (float)((double)caustics->speed / BOX_RENDER_CAUSTICS_LOOP) : 0.0f;
    if (flow) {
        out->motion_caustics[0] = isfinite(flow->velocity[0])
            ? flow->velocity[0] * out->caustics_frequency : 0.0f;
        out->motion_caustics[1] = isfinite(flow->velocity[1])
            ? flow->velocity[1] * out->caustics_frequency : 0.0f;
    }
done:
    return;
}

float box_draws_distortion_phase(
    float speed,
    double time)
{
    return box_wrapf((double)speed * time, 1.0);
}

/** Pack a Distortion into the distortion words of a material record: its strength when
 * positive and finite, the inverse of its scale and its phase at the time; 0 without one, and
 * 0 with Transmission and no strength, which then looks as without one.
 *
 * A shape with a Distortion and no Transmission shows the scene behind as a transmission
 * factor of 1 without refraction or absorption does, and samples the sharp snapshot
 * (BOX_RENDER_DISTORTION_SHARP).
 *
 * @param out The record, its transmission words already packed
 * @param distortion The component, NULL for none
 * @param transmission The Transmission of the material, NULL for none
 * @param time Total render time the phase is computed at
 */
static void box_draws_distortion_pack(
    box_render_material_t *out,
    const Distortion *distortion,
    const Transmission *transmission,
    double time)
{
    out->distortion_strength = 0.0f;
    out->distortion_frequency = 0.0f;
    out->distortion_phase = 0.0f;
    out->distortion_flags = 0u;
    if (!distortion) {
        goto done;
    }

    float strength = isfinite(distortion->strength) && distortion->strength > 0.0f
        ? distortion->strength : 0.0f;
    if (transmission && strength == 0.0f) {
        goto done;
    }

    float scale = isfinite(distortion->scale) && distortion->scale > BOX_RENDER_DISTORTION_MIN
        ? distortion->scale : BOX_RENDER_DISTORTION_MIN;
    out->distortion_strength = strength;
    out->distortion_frequency = 1.0f / scale;
    out->distortion_phase = box_draws_distortion_phase(distortion->speed, time);
    out->motion_phase = isfinite(distortion->speed) ? distortion->speed : 0.0f;
    out->distortion_flags = BOX_RENDER_DISTORTION_PRESENT;
    if (!transmission) {
        out->distortion_flags |= BOX_RENDER_DISTORTION_SHARP;
        out->transmission_factor = 1.0f;
        out->ior = 1.0f;
        out->thickness_factor = 0.0f;
        out->attenuation_distance = BOX_MATERIAL_ATTENUATION_DISTANCE;
        out->attenuation_color = 0xFFFFFFu;
    }

done:
    return;
}

/** Wrap one axis of a scroll offset to 0..2.
 *
 * @param velocity Texture widths per second
 * @param time Total render time
 * @return The offset, 0 for a velocity that is not finite
 */
static float box_draws_scroll_axis(
    float velocity,
    double time)
{
    return box_wrapf((double)velocity * time, 2.0);
}

void box_draws_texture_scroll(
    const TextureScroll *scroll,
    double time,
    float *out)
{
    out[0] = scroll ? box_draws_scroll_axis(scroll->velocity[0], time) : 0.0f;
    out[1] = scroll ? box_draws_scroll_axis(scroll->velocity[1], time) : 0.0f;
    out[2] = scroll ? box_draws_scroll_axis(scroll->normal_velocity[0], time) : 0.0f;
    out[3] = scroll ? box_draws_scroll_axis(scroll->normal_velocity[1], time) : 0.0f;
}

/** Convert a positive float to a half float, rounded toward zero, the largest half for one
 * above its range and 0 for one below it.
 *
 * @param value The value, positive and finite
 * @return The bits of the half float
 */
static uint32_t box_draws_half(
    float value)
{
    uint32_t bits, result = 0u;
    ecs_os_memcpy(&bits, &value, ECS_SIZEOF(bits));
    int32_t exponent = (int32_t)((bits >> 23) & 0xFFu) - 127 + 15;
    uint32_t mantissa = (bits & 0x7FFFFFu) | 0x800000u;
    if (exponent >= 31) {
        result = 0x7BFFu;
    } else if (exponent > 0) {
        result = ((uint32_t)exponent << 10) | ((bits >> 13) & 0x3FFu);
    } else if (exponent > -10) {
        result = mantissa >> (14 - exponent);
    }

    return result;
}

/** Pack a VertexReveal into the reveal bits of the flags and the threshold of a material record,
 * after the wind fields, which set the flags.
 *
 * @param out The record
 * @param reveal The VertexReveal, NULL for none
 */
static void box_draws_reveal_pack(
    box_render_material_t *out,
    const VertexReveal *reveal)
{
    out->reveal_threshold = 0.0f;
    if (!reveal || reveal->channel < 0 || reveal->channel > 7) {
        goto done;
    }

    float softness = isfinite(reveal->softness) && reveal->softness > 0.0f
        ? reveal->softness : 0.0f;
    out->reveal_threshold = isfinite(reveal->threshold) ? reveal->threshold : 0.0f;
    out->flags |= BOX_RENDER_REVEAL_PRESENT |
        ((uint32_t)reveal->channel << BOX_RENDER_REVEAL_CHANNEL_SHIFT) |
        (reveal->invert ? BOX_RENDER_REVEAL_INVERT : 0u) |
        (box_draws_half(softness) << BOX_RENDER_REVEAL_SOFTNESS_SHIFT);
done:
    return;
}

/** Pack a VertexOcclusion into the occlusion bits of the flags and the strength of a material
 * record, after the wind fields, which set the flags.
 *
 * @param out The record
 * @param occlusion The VertexOcclusion, NULL for none
 */
static void box_draws_occlusion_pack(
    box_render_material_t *out,
    const VertexOcclusion *occlusion)
{
    out->occlusion_strength = 0.0f;
    if (!occlusion || occlusion->channel < 0 || occlusion->channel > 7) {
        goto done;
    }

    out->occlusion_strength = isfinite(occlusion->strength)
        ? glm_clamp(occlusion->strength, 0.0f, 1.0f) : 0.0f;
    out->flags |= BOX_RENDER_OCCLUSION_PRESENT |
        ((uint32_t)occlusion->channel << BOX_RENDER_OCCLUSION_CHANNEL_SHIFT);
done:
    return;
}

/** Pack a ParallaxOcclusion into the parallax words of a material record.
 *
 * @param out The record
 * @param parallax The ParallaxOcclusion, NULL for none
 */
static void box_draws_parallax_pack(
    box_render_material_t *out,
    const ParallaxOcclusion *parallax)
{
    out->parallax_depth = 0.0f;
    out->parallax_steps = 0.0f;
    out->parallax_distance = 0.0f;
    out->parallax_pad = 0.0f;
    if (!parallax || !isfinite(parallax->depth) || parallax->depth <= 0.0f) {
        goto done;
    }

    out->parallax_depth = parallax->depth;
    out->parallax_steps = (float)(parallax->steps < BOX_RENDER_PARALLAX_STEPS_MIN
        ? BOX_RENDER_PARALLAX_STEPS_MIN : parallax->steps > BOX_RENDER_PARALLAX_STEPS_MAX
        ? BOX_RENDER_PARALLAX_STEPS_MAX : parallax->steps);
    out->parallax_distance = isfinite(parallax->distance) && parallax->distance > 0.0f
        ? parallax->distance : 0.0f;
done:
    return;
}

uint32_t box_draws_parallax_request(
    const ecs_world_t *world,
    ecs_entity_t e,
    uint32_t request)
{
    const PbrTextures *textures = NULL;
    if (!(request & (BOX_RENDER_FEATURE_TRANSMISSIVE | BOX_RENDER_FEATURE_TEXTURE_BLEND)) &&
        ecs_get(world, e, ParallaxOcclusion))
    {
        textures = ecs_get(world, e, PbrTextures);
    }

    return textures && textures->height ? BOX_RENDER_FEATURE_PARALLAX : 0u;
}

/** Get a rate of the motion words of a record.
 *
 * @param rate The rate
 * @return The rate, 0 when it is not finite
 */
static float box_draws_rate(
    float rate)
{
    return isfinite(rate) ? rate : 0.0f;
}

/** Pack the WindSway words of a record again, with its VertexReveal and VertexOcclusion, which
 * share its flags, as box_draws_material_pack packs them.
 *
 * @param out The record
 * @param material The material
 */
static void box_draws_material_pack_wind(
    box_render_material_t *out,
    const box_draw_material_t *material)
{
    box_render_wind_pack(out, material->sway, material->wind_clock, material->origin[1]);
    box_draws_reveal_pack(out, material->shape2d ? NULL : material->reveal);
    box_draws_occlusion_pack(out, material->shape2d ? NULL : material->occlusion);
}

void box_draws_material_pack(
    box_render_material_t *out,
    const box_draw_material_t *material)
{
    float scroll[4];
    const Rgb *color = material->color;
    const Emissive *emissive = material->emissive;
    const PbrMaterial *pbr = material->pbr;
    const TextureTransform *uv = material->uv;
    const Transmission *transmission = material->transmission;
    const ClearCoat *coat = material->clear_coat;
    const uint8_t *base = color ? &color->r : box_draws_default_color;
    float strength = emissive && emissive->strength > 0.0f ? emissive->strength : 0.0f;
    out->color = (uint32_t)base[0] | ((uint32_t)base[1] << 8) | ((uint32_t)base[2] << 16);
    out->metallic = pbr ? glm_clamp(pbr->metallic, 0.0f, 1.0f) : BOX_MATERIAL_METALLIC;
    out->roughness = pbr ? glm_clamp(pbr->roughness, 0.0f, 1.0f) : BOX_MATERIAL_ROUGHNESS;
    out->cutoff = material->cutoff ? glm_clamp(material->cutoff->value, 0.0f, 1.0f) : 0.0f;
    out->emissive[0] = emissive ? box_draws_linear(emissive->color.r) * strength : 0.0f;
    out->emissive[1] = emissive ? box_draws_linear(emissive->color.g) * strength : 0.0f;
    out->emissive[2] = emissive ? box_draws_linear(emissive->color.b) * strength : 0.0f;
    out->attenuation_color = transmission
        ? (uint32_t)transmission->attenuation_color.r |
            ((uint32_t)transmission->attenuation_color.g << 8) |
            ((uint32_t)transmission->attenuation_color.b << 16)
        : 0xFFFFFFu;
    out->uv[0] = uv ? uv->scale_x : 1.0f;
    out->uv[1] = uv ? uv->scale_y : 1.0f;
    out->uv[2] = uv ? uv->offset_x : 0.0f;
    out->uv[3] = uv ? uv->offset_y : 0.0f;
    ecs_os_memset(out->motion_uv, 0, ECS_SIZEOF(float) * 16);
    if (material->scroll) {
        box_draws_texture_scroll(material->scroll, material->time, scroll);
        out->uv[2] += scroll[0];
        out->uv[3] += scroll[1];
        out->normal_offset[0] = scroll[2];
        out->normal_offset[1] = scroll[3];
        out->motion_uv[0] = box_draws_rate(material->scroll->velocity[0]);
        out->motion_uv[1] = box_draws_rate(material->scroll->velocity[1]);
        out->motion_normal[0] = box_draws_rate(material->scroll->normal_velocity[0]);
        out->motion_normal[1] = box_draws_rate(material->scroll->normal_velocity[1]);
    } else {
        out->normal_offset[0] = 0.0f;
        out->normal_offset[1] = 0.0f;
    }

    box_draws_water_pack(out, material->water, material->water_waves, material->time);
    if (material->water) {
        box_draws_water_caustics_pack(out, material->caustics, material->flow,
            material->caustics_frame,
            material->origin, material->time);
    } else {
        box_draws_fresnel_pack(out, material->fresnel);
    }

    box_draws_material_pack_wind(out, material);
    box_draws_parallax_pack(out, material->parallax);
    out->transmission_factor = transmission ? transmission->transmission_factor : 0.0f;
    out->ior = transmission ? transmission->ior : BOX_MATERIAL_IOR;
    out->thickness_factor = transmission ? glm_max(transmission->thickness_factor, 0.0f) : 0.0f;
    out->attenuation_distance = transmission
        ? transmission->attenuation_distance : BOX_MATERIAL_ATTENUATION_DISTANCE;
    out->clear_coat = coat && box_draws_unorm16(coat->strength)
        ? box_draws_unorm16(coat->strength) | (box_draws_unorm16(coat->roughness) << 16) : 0u;
    out->anisotropy = box_draws_anisotropy_pack(material->anisotropy);
    if (material->water) {
        box_draws_water_scatter_pack(out, material->water);
    } else {
        out->sheen = box_draws_sheen_pack(material->sheen);
        out->diffuse_transmission = box_draws_diffuse_transmission_pack(
            material->diffuse_transmission);
    }

    if (material->water) {
        box_draws_water_flow_pack(out, material->flow, material->time);
        if (material->spectrum) {
            out->water_flow_flags |= BOX_RENDER_WATER_FLOW_SPECTRUM;
        }
    } else {
        box_draws_distortion_pack(out, material->distortion, transmission, material->time);
    }

    if (material->water) {
        box_draws_water_shore_pack(out, material->water, material->time);
    } else {
        out->thickness = material->diffuse_transmission &&
            isfinite(material->diffuse_transmission->thickness) &&
            material->diffuse_transmission->thickness > 0.0f
            ? material->diffuse_transmission->thickness : 0.0f;
        out->diffuse_blur = material->diffuse_transmission &&
            isfinite(material->diffuse_transmission->blur) &&
            material->diffuse_transmission->blur > 0.0f
            ? material->diffuse_transmission->blur : 0.0f;
    }

    out->mapping = (uint32_t)MappingUv;
    out->mapping_size = 0.0f;
    if (material->mapping && (material->mapping->mode == MappingObject ||
        material->mapping->mode == MappingWorld || material->mapping->mode == MappingFrame))
    {
        float size = material->mapping->size;
        float blend = material->mapping->blend;
        out->mapping = (uint32_t)material->mapping->mode |
            (box_draws_unorm16(isfinite(blend) ? blend : 0.0f) << 16);
        out->mapping_size = isfinite(size) && size > 0.0f ? size : 1.0f;
        if (material->lengths) {
            out->mapping = (uint32_t)MappingUv;
            out->uv[0] /= out->mapping_size;
            out->uv[1] /= out->mapping_size;
            out->mapping_size = 0.0f;
        }
    }

    if (material->mapping && material->mapping->mode == MappingFit) {
        float size = material->mapping->size;
        const TextureFit *fit = material->fit;
        out->mapping = BOX_RENDER_MAPPING_FIT;
        out->mapping_size = isfinite(size) && size > 0.0f ? size : 1.0f;
        if (fit && fit->bounds) {
            out->mapping = BOX_RENDER_MAPPING_FIT_FACES |
                ((uint32_t)(fit->bounds & 63u) << BOX_RENDER_MAPPING_SIDES_SHIFT) |
                (box_draws_half(fit->wall_v * out->uv[1]) << 16);
        } else if (fit) {
            out->mapping = BOX_RENDER_MAPPING_FIT_UV |
                ((uint32_t)(fit->caps & 3u) << BOX_RENDER_MAPPING_CAPS_SHIFT) |
                (box_draws_half(fit->cap_v * out->uv[1]) << 16);
            out->mapping_size = fit->cap_u * out->uv[0];
            out->uv[0] *= fit->wall_u;
            out->uv[1] *= fit->wall_v;
        }
    }

    if (material->water && material->mapping && out->water_ripple_scale > 0.0f &&
        (material->mapping->mode == MappingWorld || material->mapping->mode == MappingFrame) &&
        (material->origin[0] != 0.0 || material->origin[2] != 0.0))
    {
        double s = (double)out->mapping_size, rs = box_draws_half_round(out->water_ripple_scale);
        double u = material->origin[2] / s * (double)out->uv[0];
        double v = material->origin[0] / s * (double)out->uv[1];
        u -= box_wrap(u, BOX_RENDER_WATER_ORIGIN_PERIOD);
        v -= box_wrap(v, BOX_RENDER_WATER_ORIGIN_PERIOD);
        out->water_ripple_offset[0] = box_wrapf(
            (double)out->water_ripple_offset[0] + rs * u, 1.0);
        out->water_ripple_offset[1] = box_wrapf(
            (double)out->water_ripple_offset[1] - rs * v, 1.0);
    }
}

void box_draws_mesh_shading(
    box_render_mesh_shading_t *out,
    uint32_t id,
    const box_draw_material_t *material)
{
    const box_draw_tint_t *inherited = material->inherited;
    const Tint *tint = material->tint;
    float keep = inherited ? inherited->keep : 1.0f;
    float add[3] = { 0.0f, 0.0f, 0.0f };
    int32_t i;
    if (inherited) {
        glm_vec3_copy(ECS_CONST_CAST(float*, inherited->add), add);
    }

    if (tint) {
        float a = (float)tint->a / 255.0f;
        const uint8_t *own = &tint->r;
        for (i = 0; i < 3; i ++) {
            add[i] = add[i] * (1.0f - a) + (float)own[i] / 255.0f * a;
        }

        keep *= 1.0f - a;
    }

    out->material = id;
    out->tint[0] = box_draws_unorm16(add[0]) | (box_draws_unorm16(add[1]) << 16);
    out->tint[1] = box_draws_unorm16(add[2]) | (box_draws_unorm16(keep) << 16);
    out->alpha = box_draws_alpha(material);
}

void box_draws_transform(
    box_render_transform_t *out,
    const WorldTransform *transform,
    const ShapeMesh *shape)
{
    box_render_transform_world(out, transform, shape->scale);
}

box_render_transform_t* box_draws_slot_frame(
    box_draw_batch_t *b,
    int32_t slot)
{
    return b->key.frame
        ? ecs_vec_get_t(&b->streams[BOX_RENDER_STREAM_FRAME], box_render_transform_t, slot)
        : NULL;
}

ecs_entity_t box_render_texture_frame(
    const ecs_world_t *world,
    ecs_entity_t e)
{
    ecs_entity_t result = 0;
    if (!ecs_id_in_use(world, TextureFrame)) {
        goto done;
    }

    for (; e && !result; e = ecs_get_parent(world, e)) {
        if (ecs_has_id(world, e, TextureFrame)) {
            result = e;
        }
    }

done:
    return result;
}

/** Write a record relative to a texture frame from its matrix: not a world record.
 *
 * @param out The record
 * @param m The matrix relative to the frame
 */
static void box_draws_frame_relative(
    box_render_transform_t *out,
    const mat4 m)
{
    int32_t r, c;
    for (r = 0; r < 3; r ++) {
        for (c = 0; c < 4; c ++) {
            out->rows[r][c] = m[c][r];
        }

        out->cell[r] = 0;
    }

    out->cell[3] = 0;
}

void box_draws_frame_src(
    const ecs_world_t *world,
    ecs_entity_t e,
    box_draw_frame_src_t *out)
{
    const TextureMapping *mapping = ecs_get(world, e, TextureMapping);
    out->frame = box_render_texture_frame(world, e);
    out->mode = mapping ? (uint8_t)mapping->mode : (uint8_t)MappingUv;
    out->live = false;
}

const box_draw_frame_pose_t* box_draws_frame_pose(
    const ecs_world_t *world,
    box_render_draws_t *d,
    ecs_entity_t frame)
{
    ecs_map_val_t *v = ecs_map_get(&d->frame_poses, frame);
    box_draw_frame_pose_t *result;
    if (v) {
        result = ecs_vec_get_t(&d->frame_cache, box_draw_frame_pose_t, (int32_t)*v - 1);
    } else {
        result = ecs_vec_append_t(NULL, &d->frame_cache, box_draw_frame_pose_t);
        ecs_os_memset_t(result, 0, box_draw_frame_pose_t);
        result->frame = frame;
        result->tick = d->tick - 1;
        ecs_map_insert(&d->frame_poses, frame, (ecs_map_val_t)ecs_vec_count(&d->frame_cache));
    }

    if (result->tick == d->tick) {
        goto done;
    }

    result->tick = d->tick;
    result->valid = false;
    result->scale = 1.0f;
    WorldTransform t_buf;
    const WorldTransform *t = ecs_is_alive(world, frame)
        ? box_transform_world(world, frame, &t_buf) : NULL;
    if (!t) {
        goto done;
    }

    result->scale = box_transform_world_scale(t);
    if (fabsf(glm_mat3_det(ECS_CONST_CAST(vec3*, t->basis))) > 1e-30f) {
        mat4 m;
        box_transform_mat4(t, t->position, m);
        glm_mat4_inv(m, result->inv);
        box_dvec3_copy(t->position, result->position);
        result->valid = true;
    }

done:
    return result;
}

void box_draws_frame_record(
    const ecs_world_t *world,
    box_render_draws_t *d,
    const box_draw_frame_src_t *src,
    box_render_transform_t *out,
    const box_render_transform_t *model)
{
    const box_draw_frame_pose_t *pose = src->frame
        ? box_draws_frame_pose(world, d, src->frame) : NULL;
    int32_t r, c;
    if (src->mode == MappingObject) {
        float scale = pose ? pose->scale : 1.0f;
        float inv = scale > 1e-20f ? 1.0f / scale : 1.0f;
        *out = *model;
        for (r = 0; r < 3; r ++) {
            for (c = 0; c < 3; c ++) {
                out->rows[r][c] *= inv;
            }
        }

        goto done;
    }

    if (!pose || !pose->valid) {
        *out = *model;
        goto done;
    }

    mat4 m, rel;
    box_render_transform_mat4(model, pose->position, m);
    glm_mat4_mul(ECS_CONST_CAST(vec4*, pose->inv), m, rel);
    box_draws_frame_relative(out, rel);

done:
    return;
}

box_draw_frame_src_t* box_draws_slot_frame_src(
    box_draw_batch_t *b,
    int32_t slot)
{
    return b->key.frame ? ecs_vec_get_t(&b->frame_srcs, box_draw_frame_src_t, slot) : NULL;
}

void box_draws_surface(
    box_render_surface_t *out,
    const ShapeSurface *shape)
{
    if (!shape) {
        ecs_os_memset(out->p, 0, ECS_SIZEOF(out->p));
    } else {
        ecs_os_memcpy(out->p, shape->surface.p, ECS_SIZEOF(out->p));
    }

    if (shape && shape->surface.p[0][0]) {
        for (int j = 0; j < 3; j ++) {
            out->p[22][j] = (shape->min[j] + shape->max[j]) * 0.5f;
            out->p[23][j] = (shape->max[j] - shape->min[j]) * 0.5f;
        }
    }
}

uint32_t box_draws_texture_handle(
    const box_render_draws_t *d,
    ecs_entity_t e)
{
    uint32_t result = e ? box_textures_handle(d->textures, e) : 0;
    if (e && !result && d->world) {
        result = box_render_texture_target_handle(d->world, e);
    }

    return result;
}

/** Clamp a float to a range, a value that is not finite to a fallback.
 *
 * @param v The value
 * @param lo Lower bound
 * @param hi Upper bound
 * @param fallback Value of a v that is not finite
 * @return The clamped value
 */
static float box_draws_layer_clamp(
    float v,
    float lo,
    float hi,
    float fallback)
{
    return isfinite(v) ? glm_clamp(v, lo, hi) : fallback;
}

/** The TextureVariation of an entity, the defaults without one.
 *
 * @param world The world
 * @param e The entity, 0 for the defaults
 * @param fallback What an entity without one takes, NULL for the defaults
 * @return The variation
 */
static TextureVariation box_draws_variation(
    const ecs_world_t *world,
    ecs_entity_t e,
    const TextureVariation *fallback)
{
    const TextureVariation *v = e ? ecs_get(world, e, TextureVariation) : NULL;
    TextureVariation result = {
        .tiling = BOX_MATERIAL_VARIATION_TILING,
        .rotation = BOX_MATERIAL_VARIATION_ROTATION,
        .macro = BOX_MATERIAL_VARIATION_MACRO,
        .macro_scale = BOX_MATERIAL_VARIATION_MACRO_SCALE
    };
    if (v) {
        result = *v;
    } else if (fallback) {
        result = *fallback;
    }

    return result;
}

void box_draws_batch_tiles(
    const box_render_draws_t *d,
    ecs_entity_t e,
    const TileTerrain *terrain,
    box_render_texture_blend_t *r)
{
    const TileTerrainGrid *grid = ecs_get(d->world, e, TileTerrainGrid);
    const TileKind *kinds = ecs_vec_first(&terrain->kinds);
    int32_t k, count = ecs_vec_count(&terrain->kinds);
    bool varied = box_draws_terrain(d->world, e);
    TextureVariation own = box_draws_variation(d->world, e, NULL);
    count = count < BOX_TERRAIN_KINDS ? count : BOX_TERRAIN_KINDS;
    r->tiles = 1;
    r->mask = grid ? box_draws_texture_handle(d, grid->texture) : 0;
    r->count = count > 0 ? (uint32_t)count : 1;
    if (varied) {
        float size = isfinite(terrain->size) && terrain->size > 0.0f ? terrain->size : 1.0f;
        float scale = isfinite(own.macro_scale) && own.macro_scale > 0.0f
            ? own.macro_scale : BOX_MATERIAL_VARIATION_MACRO_SCALE;
        r->macro[0] = box_draws_layer_clamp(own.macro, 0.0f, 1.0f, 0.0f);
        r->macro[1] = r->macro[0] > 0.0f ? size / scale : 0.0f;
    }

    for (k = 0; k < count; k ++) {
        ecs_entity_t kind = kinds[k].textures;
        bool alive = kind && ecs_is_alive(d->world, kind);
        const PbrTextures *textures = alive ? ecs_get(d->world, kind, PbrTextures) : NULL;
        if (varied) {
            TextureVariation v = box_draws_variation(d->world, alive ? kind : 0, &own);
            r->tiling[k][0] = box_draws_layer_clamp(v.tiling, 0.0f, 1.0f, 0.0f);
            r->tiling[k][1] = r->tiling[k][0] > 0.0f
                ? box_draws_layer_clamp(v.rotation, 0.0f, 1.0f, 0.0f) : 0.0f;
        }

        if (textures) {
            r->layers[k][BOX_RENDER_BLEND_ALBEDO] = box_draws_texture_handle(d, textures->albedo);
            r->layers[k][BOX_RENDER_BLEND_ORM] = box_draws_texture_handle(d, textures->orm);
            r->layers[k][BOX_RENDER_BLEND_NORMAL] = box_draws_texture_handle(d, textures->normal);
        }
    }
}

/** Clamp a value of a material to a range, a value that is not finite to a fallback.
 *
 * @param v The value
 * @param lo The lowest value
 * @param hi The highest value
 * @param fallback The value of a value that is not finite
 * @return The value
 */
static float box_render_material_clamp(
    float v,
    float lo,
    float hi,
    float fallback)
{
    float result = isfinite(v) ? v : fallback;
    result = result < lo ? lo : result > hi ? hi : result;

    return result;
}

void box_render_terrain_material_pack(
    const TerrainMaterial *material,
    const PbrTextures *textures,
    box_render_terrain_material_t *out)
{
    TerrainMaterial m = {
        .size = 2.0f,
        .sharpness = 4.0f,
        .variation = {
            .tiling = BOX_MATERIAL_VARIATION_TILING,
            .rotation = BOX_MATERIAL_VARIATION_ROTATION,
            .macro = BOX_MATERIAL_VARIATION_MACRO,
            .macro_scale = BOX_MATERIAL_VARIATION_MACRO_SCALE
        }
    };
    if (material) {
        m = *material;
    }

    float size = isfinite(m.size) && m.size > 0.0f ? m.size : 2.0f;
    float scale = isfinite(m.variation.macro_scale) && m.variation.macro_scale > 0.0f
        ? m.variation.macro_scale : BOX_MATERIAL_VARIATION_MACRO_SCALE;
    float tiling = box_render_material_clamp(m.variation.tiling, 0.0f, 1.0f, 0.0f);
    float rotation = box_render_material_clamp(m.variation.rotation, 0.0f, 1.0f, 0.0f);
    float macro = box_render_material_clamp(m.variation.macro, 0.0f, 1.0f, 0.0f);
    ecs_os_memset_t(out, 0, box_render_terrain_material_t);
    out->scale = 1.0f / size;
    out->sharpness = box_render_material_clamp(m.sharpness, 0.0f, FLT_MAX, 0.0f);
    out->height_bias = box_render_material_clamp(m.height_bias, -1.0f, 1.0f, 0.0f);
    out->macro = 1.0f / scale;
    out->flags = (m.triplanar ? BOX_RENDER_MATERIAL_TRIPLANAR : 0u) |
        (textures && textures->orm ? BOX_RENDER_MATERIAL_ORM : 0u) |
        (textures && textures->normal ? BOX_RENDER_MATERIAL_NORMAL : 0u) |
        (textures && textures->height ? BOX_RENDER_MATERIAL_HEIGHT : 0u);
    out->variation = (uint32_t)(tiling * 255.0f + 0.5f) |
        ((uint32_t)(rotation * 255.0f + 0.5f) << 8) |
        ((uint32_t)(macro * 255.0f + 0.5f) << 16);
}

void box_draws_batch_palette(
    const box_render_draws_t *d,
    ecs_entity_t e,
    box_render_texture_blend_t *r)
{
    const TerrainPalette *palette = ecs_get(d->world, e, TerrainPalette);
    int32_t s, count = palette ? palette->count : 0;
    r->palette = 1;
    r->count = count > 0 ? (uint32_t)count : 1;
    for (s = 0; s < count; s ++) {
        ecs_entity_t m = palette->materials[s];
        bool alive = m && ecs_is_alive(d->world, m);
        const PbrTextures *textures = alive ? ecs_get(d->world, m, PbrTextures) : NULL;
        box_render_terrain_material_pack(alive ? ecs_get(d->world, m, TerrainMaterial) : NULL,
            textures, &r->materials[s]);
        if (textures) {
            r->layers[s][BOX_RENDER_BLEND_ALBEDO] = box_draws_texture_handle(d, textures->albedo);
            r->layers[s][BOX_RENDER_BLEND_ORM] = box_draws_texture_handle(d, textures->orm);
            r->layers[s][BOX_RENDER_BLEND_NORMAL] = box_draws_texture_handle(d, textures->normal);
            r->layers[s][BOX_RENDER_BLEND_HEIGHT] = box_draws_texture_handle(d, textures->height);
        }
    }
}

bool box_draws_distorted(
    const ecs_world_t *world,
    ecs_entity_t e,
    uint32_t features)
{
    bool result = false;
    if (!(features & BOX_RENDER_FEATURE_DISTORTION)) {
        goto done;
    }

    result = ecs_get(world, e, Distortion) != NULL;
    if (!result) {
        const box_render_transitions_t *s = box_render_transitions_get(world);
        result = s && box_render_transitions_leaving(world, s, e,
            BOX_RENDER_TRANSITION_DISTORTION);
    }
done:
    return result;
}

uint32_t box_draws_shading_request(
    const ecs_world_t *world,
    const box_render_draws_t *d,
    ecs_entity_t e)
{
    static const struct {
        uint32_t feature;
        box_render_transition_component_t component;
    } leaving[] = {
        { BOX_RENDER_FEATURE_SHEEN, BOX_RENDER_TRANSITION_SHEEN },
        { BOX_RENDER_FEATURE_CLEAR_COAT, BOX_RENDER_TRANSITION_CLEAR_COAT },
        { BOX_RENDER_FEATURE_ANISOTROPY, BOX_RENDER_TRANSITION_ANISOTROPY },
        { BOX_RENDER_FEATURE_DIFFUSE_TRANSMISSION, BOX_RENDER_TRANSITION_DIFFUSE_TRANSMISSION },
        { BOX_RENDER_FEATURE_FRESNEL, BOX_RENDER_TRANSITION_FRESNEL }
    };
    const box_render_transitions_t *s = box_render_transitions_get(world);
    const TextureMapping *mapping = ecs_get(world, e, TextureMapping);
    uint32_t result = ecs_get(world, e, PlanarReflection) ? BOX_RENDER_FEATURE_PLANAR : 0u;
    ecs_iter_t it;
    int32_t i;
    if (mapping && mapping->mode != MappingUv && mapping->mode != MappingFit &&
        isfinite(mapping->blend) &&
        mapping->blend >= 0.5f / 65535.0f)
    {
        result |= BOX_RENDER_FEATURE_TRIPLANAR;
    }

    if (ecs_query_has_table(d->extended, ecs_get_table(world, e), &it)) {
        ecs_iter_fini(&it);
        result |= ecs_get(world, e, Sheen) ? BOX_RENDER_FEATURE_SHEEN : 0u;
        result |= ecs_get(world, e, ClearCoat) ? BOX_RENDER_FEATURE_CLEAR_COAT : 0u;
        result |= ecs_get(world, e, SpecularAnisotropy) ? BOX_RENDER_FEATURE_ANISOTROPY : 0u;
        result |= ecs_get(world, e, DiffuseTransmission)
            ? BOX_RENDER_FEATURE_DIFFUSE_TRANSMISSION : 0u;
        result |= ecs_get(world, e, Fresnel) ? BOX_RENDER_FEATURE_FRESNEL : 0u;
    }

    for (i = 0; s && i < (int32_t)(sizeof(leaving) / sizeof(leaving[0])); i ++) {
        if (!(result & leaving[i].feature) &&
            box_render_transitions_leaving(world, s, e, leaving[i].component))
        {
            result |= leaving[i].feature;
        }
    }

    return result;
}

bool box_draws_terrain(
    const ecs_world_t *world,
    ecs_entity_t e)
{
    return ecs_id(Terrain) && ecs_has(world, e, Terrain);
}

void box_draws_blend_world(
    const TextureBlend *blend,
    box_render_texture_blend_t *out)
{
    out->variation = box_draws_layer_clamp(blend->variation, 0.0f, 1.0f, 0.0f);
    out->strata = blend->strata > 0 && blend->strata <= BOX_RENDER_BLEND_LAYERS
        ? (uint32_t)blend->strata : 0u;
    out->strata_fold = out->strata
        ? box_draws_layer_clamp(blend->strata_fold, 0.0f, FLT_MAX, 0.0f) : 0.0f;
    out->strata_tint = out->strata
        ? box_draws_layer_clamp(blend->strata_tint, 0.0f, 1.0f, 0.0f) : 0.0f;
}

/** Pack the window of the mask of a layer that is a TextureGraph on DomainWorld: the factors and
 * offsets that turn a local x and z into its UVs, at texel centers.
 *
 * @param world The world
 * @param mask The mask texture entity
 * @param origin The render origin
 * @param out The values of the layer
 */
static void box_draws_layer_window(
    const ecs_world_t *world,
    ecs_entity_t mask,
    const double *origin,
    box_render_texture_layer_t *out)
{
    const TextureGraph *g = mask ? ecs_get(world, mask, TextureGraph) : NULL;
    if (!g || g->domain != DomainWorld) {
        goto done;
    }

    double w = g->width > 1 ? g->width : 512;
    double h = g->height > 1 ? g->height : w;
    double width = isfinite(g->window.width) && g->window.width > 0
        ? g->window.width : w - 1;
    double depth = isfinite(g->window.depth) && g->window.depth > 0
        ? g->window.depth : width / (w - 1) * (h - 1);
    double su = (w - 1) / (width * w), sv = (h - 1) / (depth * h);
    out->flags[0] |= BOX_RENDER_LAYER_WINDOW;
    out->window[0] = (float)su;
    out->window[1] = (float)sv;
    out->window[2] = (float)((origin[0] - g->window.x) * su + 0.5 / w);
    out->window[3] = (float)((origin[2] - g->window.z) * sv + 0.5 / h);
done:
    return;
}

void box_draws_layer_pack(
    const ecs_world_t *world,
    ecs_entity_t e,
    double time,
    const double *origin,
    box_render_texture_layer_t *out)
{
    const TextureLayer *l = ecs_get(world, e, TextureLayer);
    const Rgb *rgb = ecs_get(world, e, Rgb);
    const PbrMaterial *pbr = ecs_get(world, e, PbrMaterial);
    const PbrTextures *textures = ecs_get(world, e, PbrTextures);
    const TextureMapping *mapping = ecs_get(world, e, TextureMapping);
    const TextureTransform *uv = ecs_get(world, e, TextureTransform);
    const TextureScroll *scroll = ecs_get(world, e, TextureScroll);
    float scrolled[4];
    ecs_os_memset_t(out, 0, box_render_texture_layer_t);
    if (!l) {
        goto done;
    }

    out->color[0] = rgb ? box_draws_linear(rgb->r) : 1.0f;
    out->color[1] = rgb ? box_draws_linear(rgb->g) : 1.0f;
    out->color[2] = rgb ? box_draws_linear(rgb->b) : 1.0f;
    out->color[3] = box_draws_layer_clamp(l->amount, 0.0f, 1.0f, 0.0f);

    vec3 dir = { l->direction[0], l->direction[1], l->direction[2] };
    float len = glm_vec3_norm(dir);
    if (!isfinite(len) || len < 1e-6f) {
        glm_vec3_copy((vec3){ 0.0f, 1.0f, 0.0f }, dir);
    } else {
        glm_vec3_scale(dir, 1.0f / len, dir);
    }

    out->direction[0] = dir[0];
    out->direction[1] = dir[1];
    out->direction[2] = dir[2];
    out->direction[3] = box_draws_layer_clamp(l->facing, 0.0f, 1.0f, 0.0f);

    float contrast = isfinite(l->contrast) && l->contrast > 0.0f
        ? l->contrast : BOX_MATERIAL_LAYER_CONTRAST;
    out->coverage[0] = box_draws_layer_clamp(l->cavity, -1.0f, 1.0f, 0.0f);
    out->coverage[1] = 1.0f / contrast;
    out->coverage[2] = box_draws_layer_clamp(l->normal, 0.0f, 1.0f, 0.0f);
    out->coverage[3] = box_draws_layer_clamp(l->porosity, 0.0f, 1.0f, 0.0f);

    out->material[0] = pbr
        ? box_draws_layer_clamp(pbr->roughness, 0.0f, 1.0f, BOX_MATERIAL_ROUGHNESS)
        : BOX_MATERIAL_ROUGHNESS;
    out->material[1] = pbr
        ? box_draws_layer_clamp(pbr->metallic, 0.0f, 1.0f, BOX_MATERIAL_METALLIC)
        : BOX_MATERIAL_METALLIC;
    out->material[2] = mapping && isfinite(mapping->size) && mapping->size > 0.0f
        ? mapping->size : 1.0f;
    out->material[3] = mapping ? box_draws_layer_clamp(mapping->blend, 0.0f, 1.0f, 0.0f) : 0.0f;

    box_draws_texture_scroll(scroll, time, scrolled);
    out->transform[0] = uv ? uv->scale_x : 1.0f;
    out->transform[1] = uv ? uv->scale_y : 1.0f;
    out->transform[2] = (uv ? uv->offset_x : 0.0f) + scrolled[0];
    out->transform[3] = (uv ? uv->offset_y : 0.0f) + scrolled[1];

    out->modes[0] = (uint32_t)l->albedo <= LayerMultiply ? (uint32_t)l->albedo : LayerKeep;
    out->modes[1] = (uint32_t)l->roughness <= LayerMultiply ? (uint32_t)l->roughness : LayerKeep;
    out->modes[2] = (uint32_t)l->metallic <= LayerMultiply ? (uint32_t)l->metallic : LayerKeep;
    out->modes[3] = (uint32_t)l->occlusion <= LayerMultiply ? (uint32_t)l->occlusion : LayerKeep;

    out->flags[0] = (textures && textures->albedo ? BOX_RENDER_LAYER_HAS_ALBEDO : 0u) |
        (textures && textures->orm ? BOX_RENDER_LAYER_HAS_ORM : 0u) |
        (textures && textures->normal ? BOX_RENDER_LAYER_HAS_NORMAL : 0u) |
        (l->mask ? BOX_RENDER_LAYER_HAS_MASK : 0u) |
        (mapping && mapping->mode == MappingUv ? BOX_RENDER_LAYER_UV : 0u) |
        (l->repeat ? BOX_RENDER_LAYER_REPEAT : 0u) |
        (l->above_ground ? BOX_RENDER_LAYER_GROUND : 0u);
    if (!(out->flags[0] & BOX_RENDER_LAYER_UV)) {
        box_render_origin_mapping(origin, out->material[2], out->transform[0],
            out->transform[1], out->origin);
        out->flags[3] = box_render_origin_repeats(origin, out->material[2], out->transform[0],
            out->transform[1], BOX_RENDER_LAYER_PERIOD);
    }

    if (isfinite(l->altitude) && isfinite(l->altitude_fade) && l->altitude_fade != 0.0f) {
        float altitude = l->above_ground
            ? l->altitude : (float)((double)l->altitude - origin[1]);
        ecs_os_memcpy(&out->flags[1], &altitude, ECS_SIZEOF(float));
        ecs_os_memcpy(&out->flags[2], &l->altitude_fade, ECS_SIZEOF(float));
    }

    box_draws_layer_window(world, l->mask, origin, out);
done:
    return;
}

bool box_draws_key_layered(
    const box_draw_key_t *key)
{
    bool result = false;
    int32_t k;
    for (k = 0; k < BOX_RENDER_LAYERS; k ++) {
        result |= key->layers[k] != 0;
    }

    return result;
}

void box_draws_layers_pack(
    const box_render_draws_t *d,
    const ecs_entity_t *layers,
    box_render_texture_layers_t *r)
{
    int32_t k;
    ecs_os_memset_t(r, 0, box_render_texture_layers_t);
    r->count = 1;
    r->quality = d->textures && d->textures->quality
        ? (uint32_t)d->textures->quality : BOX_TEXTURE_QUALITY_DEFAULT;
    for (k = 0; k < BOX_RENDER_LAYERS; k ++) {
        ecs_entity_t layer = layers[k];
        if (!layer || !ecs_is_alive(d->world, layer) || !ecs_has(d->world, layer, TextureLayer)) {
            continue;
        }

        const PbrTextures *textures = ecs_get(d->world, layer, PbrTextures);
        const TextureLayer *l = ecs_get(d->world, layer, TextureLayer);
        r->entities[k] = layer;
        r->count = (uint32_t)k + 1;
        box_draws_layer_pack(d->world, layer, d->materials.time, d->origin,
            &r->values[k]);
        if (textures) {
            r->maps[k][BOX_RENDER_LAYER_ALBEDO] = box_draws_texture_handle(d, textures->albedo);
            r->maps[k][BOX_RENDER_LAYER_ORM] = box_draws_texture_handle(d, textures->orm);
            r->maps[k][BOX_RENDER_LAYER_NORMAL] = box_draws_texture_handle(d, textures->normal);
        }

        r->maps[k][BOX_RENDER_LAYER_MASK] = box_draws_texture_handle(d, l->mask);
    }
}

void box_draws_batch_record(
    const box_render_draws_t *d,
    const box_draw_batch_t *b,
    box_render_batch_t *out)
{
    out->scene = b->key.scene;
    out->pipeline = b->key.pipeline;
    out->depth = b->key.depth;
    out->features = b->key.features;
    out->blend = b->key.blend;
    out->back_face = b->key.back_face;
    out->cutout = b->key.cutout;
    out->transmissive = b->key.transmissive;
    out->water = b->key.water;
    out->shadow = b->key.shadow;
    out->fixture = b->key.fixture;
    out->bake = b->key.bake;
    out->surface = b->key.surface;
    out->box_shadow = b->key.box_shadow;
    out->slice = b->key.slice;
    out->polygon = b->key.polygon;
    out->wind = b->key.wind || b->key.skin;
    out->wind_reach = b->key.wind ? b->wind_reach : 0.0f;
    ecs_os_memcpy_n(out->range, b->key.range, float, 3);
    out->mesh = b->key.mesh;
    box_draws_batch_textures(d, b, out);
}

void box_draws_batch_textures(
    const box_render_draws_t *d,
    const box_draw_batch_t *b,
    box_render_batch_t *out)
{
    int32_t i;
    for (i = 0; i < BOX_RENDER_TEXTURE_SLOTS; i ++) {
        out->textures[i] = box_draws_texture_handle(d, b->key.textures[i]);
    }

    if (b->key.atlas) {
        out->textures[2] = b->key.atlas;
    }

    if (b->key.impostor && d->world) {
        out->textures[0] = box_render_impostor_atlas(d->world, b->key.impostor, ImpostorAlbedo);
        out->textures[1] = 0;
        out->textures[2] = box_render_impostor_atlas(d->world, b->key.impostor, ImpostorDepth);
        out->textures[3] = box_render_impostor_atlas(d->world, b->key.impostor, ImpostorNormal);
    }

    out->foam = box_draws_texture_handle(d, b->key.foam);
    out->height = box_draws_texture_handle(d, b->key.height);

    out->wrap = b->key.wrap;
}

bool box_draws_range(
    const ecs_world_t *world,
    const box_render_draws_t *d,
    ecs_entity_t e,
    float *out)
{
    const DrawRange *range = NULL;
    DrawRange card;
    ecs_entity_t cur = e;
    out[0] = out[1] = out[2] = 0.0f;
    while (cur && !range) {
        range = box_draws_card_range(d, cur, ecs_get(world, cur, DrawRange), &card);
        cur = ecs_get_parent(world, cur);
    }

    if (range) {
        out[0] = isfinite(range->near_) && range->near_ > 0.0f ? range->near_ : 0.0f;
        out[1] = isfinite(range->far_) && range->far_ > 0.0f ? range->far_ : 0.0f;
        out[2] = isfinite(range->fade) && range->fade > 0.0f ? range->fade : 0.0f;
        if (out[0] == 0.0f && out[1] == 0.0f) {
            out[2] = 0.0f;
        }
    }

    return out[0] > 0.0f || out[1] > 0.0f;
}
