/**
 * @file material/material.c
 * @brief Registers the components of the box.material module.
 */

#define BOX_MATERIAL_IMPL
#include <box.h>
#include <math.h>

ECS_TAG_DECLARE(DynamicMaterial);
ECS_TAG_DECLARE(TextureFrame);
ECS_TAG_DECLARE(TextureLengths);
ECS_TAG_DECLARE(Architectural);
ECS_TAG_DECLARE(NoShadow);
ECS_TAG_DECLARE(LightFixture);

/** Singleton that owns the queue box_material_ripple_at adds to */
typedef struct MaterialRippleQueue {
    ecs_vec_t *ripples;     /**< box_material_ripple_t */
} MaterialRippleQueue;

static ECS_COMPONENT_DECLARE(MaterialRippleQueue);

ecs_vec_t* box_material_ripples_queue(
    const ecs_world_t *world)
{
    return box_state(ecs_get_world(world), MaterialRippleQueue);
}

/** Queue a disturbance of the field of a Water after checking its arguments.
 *
 * @param world The world
 * @param what Name of the function for the errors
 * @param water Entity with Water and WaterRipples
 * @param position World position of the center
 * @param radius World units of the radius
 * @param strength World units the water at the center sinks
 * @param foam Foam added at the center
 * @return Whether it was queued
 */
static bool box_material_disturb(
    ecs_world_t *world,
    const char *what,
    ecs_entity_t water,
    const double *position,
    float radius,
    float strength,
    float foam)
{
    const ecs_world_t *real = ecs_get_world(world);
    ecs_vec_t *queue = box_material_ripples_queue(real);
    bool result = false;
    if (!queue) {
        goto done;
    }

    if (!water || !ecs_is_alive(real, water) || !ecs_has(real, water, WaterRipples) ||
        !ecs_has(real, water, Water))
    {
        char *name = water && ecs_is_alive(real, water) ? ecs_get_path(real, water) : NULL;
        ecs_err("%s: '%s' is not a Water with WaterRipples", what, name ? name : "0");
        ecs_os_free(name);
        goto done;
    }

    if (!position || !isfinite(position[0]) || !isfinite(position[1]) ||
        !isfinite(position[2]))
    {
        ecs_err("%s: the position is not finite", what);
        goto done;
    }

    if (!isfinite(radius) || radius <= 0.0f) {
        ecs_err("%s: the radius %g is not above 0", what, (double)radius);
        goto done;
    }

    if (!isfinite(strength) || !isfinite(foam)) {
        ecs_err("%s: the %s is not finite", what, isfinite(strength) ? "amount" : "strength");
        goto done;
    }

    box_material_ripple_t *r = ecs_vec_append_t(NULL, queue, box_material_ripple_t);
    r->water = water;
    r->position[0] = position[0];
    r->position[1] = position[1];
    r->position[2] = position[2];
    r->radius = radius;
    r->strength = strength;
    r->foam = foam;
    result = true;
done:
    return result;
}

bool box_material_ripple_at(
    ecs_world_t *world,
    ecs_entity_t water,
    const double *position,
    float radius,
    float strength)
{
    return box_material_disturb(world, "ripple_at", water, position, radius, strength, 0.0f);
}

bool box_material_foam_at(
    ecs_world_t *world,
    ecs_entity_t water,
    const double *position,
    float radius,
    float amount)
{
    return box_material_disturb(world, "foam_at", water, position, radius, 0.0f, amount);
}

/** The box.material.ripple_at script function.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The water, the position, the radius and the strength
 * @param result Receives whether the disturbance was queued
 */
static void box_material_ripple_at_function(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    ecs_entity_t water = *(ecs_entity_t*)argv[0].ptr;
    const double *position = argv[1].ptr;
    float radius = *(float*)argv[2].ptr;
    float strength = *(float*)argv[3].ptr;
    (void)argc;
    *(bool*)result->ptr = box_material_ripple_at(ctx->world, water, position, radius,
        strength);
}

/** The box.material.foam_at script function.
 *
 * @param ctx The call context
 * @param argc Number of arguments
 * @param argv The water, the position, the radius and the amount
 * @param result Receives whether the splash was queued
 */
static void box_material_foam_at_function(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    ecs_entity_t water = *(ecs_entity_t*)argv[0].ptr;
    const double *position = argv[1].ptr;
    float radius = *(float*)argv[2].ptr;
    float amount = *(float*)argv[3].ptr;
    (void)argc;
    *(bool*)result->ptr = box_material_foam_at(ctx->world, water, position, radius, amount);
}

/** Free the ripple queue of a world.
 *
 * @param ctx The queue
 */
static void box_material_ripples_free(
    void *ctx)
{
    ecs_vec_t *queue = ctx;
    ecs_vec_fini_t(NULL, queue, box_material_ripple_t);
    ecs_os_free(queue);
}

/** Quantize a stiffness to 0..63, 0 when not finite.
 *
 * @param stiffness The stiffness, 0..1
 * @return The quantized stiffness
 */
static uint32_t box_wind_sway_stiffness(
    float stiffness)
{
    return isfinite(stiffness)
        ? (uint32_t)roundf(glm_clamp(stiffness, 0.0f, 1.0f) * 63.0f) : 0u;
}

/** Grid cell of an object space coordinate of a pivot, as wind.wgsl snaps it: floor of the
 * coordinate times BOX_MATERIAL_SWAY_GRID, exact in single precision.
 *
 * @param value The coordinate
 * @return The cell, 0 when not finite
 */
static float box_wind_sway_cell(
    float value)
{
    return isfinite(value) ? floorf(value * BOX_MATERIAL_SWAY_GRID) : 0.0f;
}

void box_wind_sway_vertex(
    vec4 data0,
    vec4 data2,
    vec4 data3,
    const vec3 pivot,
    int32_t level,
    float weight,
    const vec3 *ancestors,
    const float *stiffness)
{
    float w = isfinite(weight) ? glm_clamp(weight, 0.0f, 1.0f) : 0.0f;
    uint32_t offsets[6] = {0}, packed = 0, c[3];
    int32_t i, k;
    if (level < 0) {
        level = 0;
    } else if (level > BOX_MATERIAL_SWAY_LEVELS) {
        level = BOX_MATERIAL_SWAY_LEVELS;
    }

    glm_vec3_zero(data2);
    for (k = 0; k < 3; k ++) {
        data0[k] = box_wind_sway_cell(pivot[k]) / BOX_MATERIAL_SWAY_GRID;
        if (ancestors && level >= 2) {
            data2[k] = box_wind_sway_cell(ancestors[0][k]) / BOX_MATERIAL_SWAY_GRID;
        }
    }

    data0[3] = (float)level + 0.5f * w;

    for (i = 0; stiffness && i < level; i ++) {
        packed |= box_wind_sway_stiffness(stiffness[i]) << (6 * i);
    }

    data2[3] = (float)packed;

    for (i = 0; i < 2; i ++) {
        for (k = 0; k < 3; k ++) {
            float offset = 0.0f;
            if (ancestors && level >= 3 + i) {
                offset = box_wind_sway_cell(ancestors[1 + i][k]) -
                    box_wind_sway_cell(ancestors[0][k]);
            }

            offset = glm_clamp(offset + (float)BOX_MATERIAL_SWAY_BIAS, 0.0f, 65535.0f);
            offsets[i * 3 + k] = (uint32_t)offset;
        }
    }

    c[0] = offsets[0] | (offsets[1] << 16);
    c[1] = offsets[2] | (offsets[3] << 16);
    c[2] = offsets[4] | (offsets[5] << 16);
    data3[0] = (float)(c[0] & 0xFFFFFFu);
    data3[1] = (float)((c[0] >> 24) | ((c[1] & 0xFFFFu) << 8));
    data3[2] = (float)((c[1] >> 16) | ((c[2] & 0xFFu) << 16));
    data3[3] = (float)(c[2] >> 8);
}

void box_wind_sway_ancestors(
    const vec4 data2,
    const vec4 data3,
    vec3 ancestors[3])
{
    uint32_t w[4], c[3], offsets[6];
    int32_t i, k;
    for (i = 0; i < 4; i ++) {
        float v = isfinite(data3[i]) ? roundf(glm_clamp(data3[i], 0.0f, 16777215.0f)) : 0.0f;
        w[i] = (uint32_t)v;
    }

    c[0] = w[0] | (w[1] << 24);
    c[1] = (w[1] >> 8) | (w[2] << 16);
    c[2] = (w[2] >> 16) | (w[3] << 8);
    for (i = 0; i < 3; i ++) {
        offsets[i * 2] = c[i] & 0xFFFFu;
        offsets[i * 2 + 1] = c[i] >> 16;
    }

    for (k = 0; k < 3; k ++) {
        float parent = box_wind_sway_cell(data2[k]);
        ancestors[0][k] = parent / BOX_MATERIAL_SWAY_GRID;
        for (i = 0; i < 2; i ++) {
            ancestors[1 + i][k] = (parent + (float)offsets[i * 3 + k] -
                (float)BOX_MATERIAL_SWAY_BIAS) / BOX_MATERIAL_SWAY_GRID;
        }
    }
}

/** Install the constructors of the material components.
 *
 * @param world The world
 */
static void box_material_hooks(
    ecs_world_t *world)
{
    box_types_default(world, Opacity, {
        .value = 1.0f
    });
    box_types_default(world, AlphaCutoff, {
        .value = BOX_MATERIAL_CUTOFF
    });
    box_types_default(world, PbrMaterial, {
        .metallic = BOX_MATERIAL_METALLIC, .roughness = BOX_MATERIAL_ROUGHNESS });
    box_types_default(world, ClearCoat, {
        .strength = BOX_MATERIAL_CLEAR_COAT_STRENGTH,
        .roughness = BOX_MATERIAL_CLEAR_COAT_ROUGHNESS });
    box_types_default(world, SpecularAnisotropy, {
        .strength = BOX_MATERIAL_ANISOTROPY_STRENGTH,
        .rotation = BOX_MATERIAL_ANISOTROPY_ROTATION });
    box_types_default(world, Sheen, {
        .color = { 255, 255, 255 },
        .roughness = BOX_MATERIAL_SHEEN_ROUGHNESS });
    box_types_default(world, DiffuseTransmission, {
        .factor = BOX_MATERIAL_DIFFUSE_TRANSMISSION_FACTOR,
        .color = { 255, 255, 255 },
        .thickness = 0.0f,
        .blur = 0.0f });
    box_types_default(world, TextureTransform, { .scale_x = 1.0f, .scale_y = 1.0f });
    box_types_default(world, TextureMapping, { .mode = MappingUv, .size = 1.0f, .blend = 0.0f });
    box_types_default(world, TextureScroll, {
        .velocity = { BOX_MATERIAL_SCROLL_VELOCITY, BOX_MATERIAL_SCROLL_VELOCITY },
        .normal_velocity = { BOX_MATERIAL_SCROLL_VELOCITY, BOX_MATERIAL_SCROLL_VELOCITY } });
    box_types_default(world, Transmission, {
        .ior = BOX_MATERIAL_IOR,
        .attenuation_distance = BOX_MATERIAL_ATTENUATION_DISTANCE,
        .attenuation_color = { 255, 255, 255 }
    });
    box_types_default(world, Fresnel, {
        .color = { 255, 255, 255 },
        .strength = BOX_MATERIAL_FRESNEL_STRENGTH,
        .power = BOX_MATERIAL_FRESNEL_POWER,
        .bias = BOX_MATERIAL_FRESNEL_BIAS,
        .opacity = BOX_MATERIAL_FRESNEL_OPACITY });
    box_types_default(world, Distortion, {
        .strength = BOX_MATERIAL_DISTORTION_STRENGTH,
        .scale = BOX_MATERIAL_DISTORTION_SCALE,
        .speed = BOX_MATERIAL_DISTORTION_SPEED });
    box_types_default(world, Water, {
        .shallow_color = { BOX_MATERIAL_WATER_SHALLOW_R, BOX_MATERIAL_WATER_SHALLOW_G,
            BOX_MATERIAL_WATER_SHALLOW_B },
        .deep_color = { BOX_MATERIAL_WATER_DEEP_R, BOX_MATERIAL_WATER_DEEP_G,
            BOX_MATERIAL_WATER_DEEP_B },
        .depth = BOX_MATERIAL_WATER_DEPTH,
        .visibility = BOX_MATERIAL_WATER_VISIBILITY,
        .absorption = { BOX_MATERIAL_WATER_ABSORPTION_R, BOX_MATERIAL_WATER_ABSORPTION_G,
            BOX_MATERIAL_WATER_ABSORPTION_B },
        .refraction = BOX_MATERIAL_WATER_REFRACTION,
        .foam_color = { BOX_MATERIAL_WATER_FOAM_R, BOX_MATERIAL_WATER_FOAM_G,
            BOX_MATERIAL_WATER_FOAM_B },
        .foam_width = BOX_MATERIAL_WATER_FOAM_WIDTH,
        .foam_texture = 0,
        .foam_scale = BOX_MATERIAL_WATER_FOAM_SCALE,
        .ripple_scale = BOX_MATERIAL_WATER_RIPPLE_SCALE,
        .ripple_velocity = { 0.0f, 0.0f },
        .scatter_color = { BOX_MATERIAL_WATER_SCATTER_R, BOX_MATERIAL_WATER_SCATTER_G,
            BOX_MATERIAL_WATER_SCATTER_B },
        .scatter = BOX_MATERIAL_WATER_SCATTER,
        .shore_period = BOX_MATERIAL_WATER_SHORE_PERIOD,
        .shore_reach = BOX_MATERIAL_WATER_SHORE_REACH });
    box_types_default(world, WaterWaves, { .detail = BOX_MATERIAL_WATER_WAVES_DETAIL });
    box_types_default(world, WaterCaustics, {
        .strength = BOX_MATERIAL_WATER_CAUSTICS_STRENGTH,
        .scale = BOX_MATERIAL_WATER_CAUSTICS_SCALE,
        .speed = BOX_MATERIAL_WATER_CAUSTICS_SPEED,
        .depth = BOX_MATERIAL_WATER_CAUSTICS_DEPTH });
    box_types_default(world, WaterSpectrum, {
        .wind_speed = BOX_MATERIAL_SPECTRUM_WIND_SPEED,
        .wind_direction = {1.0f, 0.0f},
        .size = BOX_MATERIAL_SPECTRUM_SIZE,
        .cascades = BOX_MATERIAL_SPECTRUM_CASCADES,
        .resolution = BOX_MATERIAL_SPECTRUM_RESOLUTION,
        .directionality = BOX_MATERIAL_SPECTRUM_DIRECTIONALITY,
        .amplitude = BOX_MATERIAL_SPECTRUM_AMPLITUDE,
        .seed = 0,
        .detail = BOX_MATERIAL_SPECTRUM_DETAIL });
    box_types_default(world, WaterRipples, {
        .size = BOX_MATERIAL_RIPPLES_SIZE,
        .resolution = BOX_MATERIAL_RIPPLES_RESOLUTION,
        .follow = 0,
        .wave_speed = BOX_MATERIAL_RIPPLES_WAVE_SPEED,
        .damping = BOX_MATERIAL_RIPPLES_DAMPING,
        .strength = BOX_MATERIAL_RIPPLES_STRENGTH,
        .foam_decay = BOX_MATERIAL_RIPPLES_FOAM_DECAY,
        .foam_spread = BOX_MATERIAL_RIPPLES_FOAM_SPREAD,
        .crest_foam = 0.0f });
    box_types_default(world, RippleSource, {
        .extents = { BOX_MATERIAL_RIPPLE_SOURCE_EXTENT, BOX_MATERIAL_RIPPLE_SOURCE_EXTENT },
        .strength = BOX_MATERIAL_RIPPLE_SOURCE_STRENGTH,
        .foam = 0.0f });
    box_types_default(world, WindSway, {
        .height = BOX_MATERIAL_SWAY_HEIGHT,
        .flutter_frequency = BOX_MATERIAL_SWAY_FLUTTER_FREQUENCY,
        .flutter_reach = BOX_MATERIAL_SWAY_FLUTTER_REACH,
        .branch_frequency = BOX_MATERIAL_SWAY_BRANCH_FREQUENCY });
    box_types_default(world, VertexOcclusion, { .channel = BOX_MATERIAL_OCCLUSION_CHANNEL,
        .strength = 1.0f });
    box_types_default(world, ParallaxOcclusion, { .depth = BOX_MATERIAL_PARALLAX_DEPTH,
        .steps = BOX_MATERIAL_PARALLAX_STEPS, .distance = BOX_MATERIAL_PARALLAX_DISTANCE });
    box_types_default(world, TextureLayer, {
        .amount = BOX_MATERIAL_LAYER_AMOUNT,
        .direction = { 0.0f, 1.0f, 0.0f },
        .contrast = BOX_MATERIAL_LAYER_CONTRAST,
        .albedo = LayerMix,
        .roughness = LayerMix,
        .metallic = LayerKeep,
        .occlusion = LayerKeep });
    box_types_default(world, MaterialId, {
        .value = UINT32_MAX
    });
    box_types_default(world, TextureVariation, {
        .tiling = BOX_MATERIAL_VARIATION_TILING,
        .rotation = BOX_MATERIAL_VARIATION_ROTATION,
        .macro = BOX_MATERIAL_VARIATION_MACRO,
        .macro_scale = BOX_MATERIAL_VARIATION_MACRO_SCALE });
}

void BoxMaterialImport(
    ecs_world_t *world)
{
    ECS_MODULE(world, BoxMaterial);
    ECS_IMPORT(world, BoxTypes);

    ecs_set_name_prefix(world, "Material");
    ECS_META_COMPONENT(world, MaterialId);
    ecs_add_id(world, ecs_id(MaterialId), RuntimeState);
    ecs_set_name_prefix(world, NULL);
    ECS_META_COMPONENT(world, Rgb);
    ECS_META_COMPONENT(world, Opacity);
    ECS_META_COMPONENT(world, AlphaCutoff);
    ECS_META_COMPONENT(world, Tint);
    ECS_META_COMPONENT(world, PbrMaterial);
    ECS_META_COMPONENT(world, ClearCoat);
    ECS_META_COMPONENT(world, SpecularAnisotropy);
    ECS_META_COMPONENT(world, Sheen);
    ECS_META_COMPONENT(world, DiffuseTransmission);
    ECS_META_COMPONENT(world, Emissive);
    ECS_META_COMPONENT(world, Fresnel);
    ECS_META_COMPONENT(world, Transmission);
    ECS_META_COMPONENT(world, Distortion);
    ECS_META_COMPONENT(world, Water);
    ECS_META_COMPONENT(world, WaterWave);
    ECS_META_COMPONENT(world, WaterWaves);
    ECS_META_COMPONENT(world, WaterFlow);
    ECS_META_COMPONENT(world, WaterCaustics);
    ECS_META_COMPONENT(world, WaterSpectrum);
    ECS_META_COMPONENT(world, WaterRipples);
    ECS_META_COMPONENT(world, RippleSource);
    ECS_META_COMPONENT(world, WindSway);
    ECS_META_COMPONENT(world, VertexReveal);
    ECS_META_COMPONENT(world, VertexOcclusion);
    ECS_META_COMPONENT(world, ParallaxOcclusion);
    ECS_META_COMPONENT(world, BlendMode);
    ECS_META_COMPONENT(world, MeshShader);
    ECS_META_COMPONENT(world, BackFaceMode);
    ECS_META_COMPONENT(world, PbrTextures);

    ecs_entity_t module = ecs_get_scope(world);
    ecs_entity_t texture = ecs_entity(world, { .name = "texture" });
    ecs_add_id(world, texture, EcsModule);
    ecs_set_scope(world, texture);
    ecs_set_name_prefix(world, "Texture");
    ECS_META_COMPONENT(world, TextureWrap);
    ECS_META_COMPONENT(world, TextureTransform);
    ECS_META_COMPONENT(world, TextureScroll);
    ECS_META_COMPONENT(world, TextureMappingMode);
    ECS_META_COMPONENT(world, TextureMapping);
    ECS_META_COMPONENT(world, TextureFit);
    ecs_add_id(world, ecs_id(TextureFit), RuntimeState);
    ECS_META_COMPONENT(world, TextureBlend);
    ECS_META_COMPONENT(world, TextureVariation);
    ECS_META_COMPONENT(world, TextureLayerBlend);
    ECS_META_COMPONENT(world, TextureLayer);
    ECS_META_COMPONENT(world, TextureLayers);
    ECS_TAG_DEFINE(world, TextureFrame);
    ECS_TAG_DEFINE(world, TextureLengths);
    ECS_TAG_DEFINE(world, Architectural);
    ecs_add_id(world, TextureLengths, RuntimeState);
    ecs_set_name_prefix(world, NULL);
    ecs_set_scope(world, module);

    box_material_hooks(world);
    ecs_add_pair(world, ecs_id(WaterWaves), EcsOnInstantiate, EcsInherit);
    ecs_add_pair(world, ecs_id(WaterFlow), EcsOnInstantiate, EcsInherit);
    ecs_add_pair(world, ecs_id(WaterFlow), EcsWith, ecs_id(MaterialId));
    ecs_add_pair(world, ecs_id(WaterCaustics), EcsOnInstantiate, EcsInherit);
    ecs_add_pair(world, ecs_id(WaterSpectrum), EcsOnInstantiate, EcsInherit);
    ecs_add_pair(world, ecs_id(TextureFit), EcsWith, ecs_id(MaterialId));
    ecs_add_pair(world, TextureLengths, EcsWith, ecs_id(MaterialId));
    ecs_add_pair(world, ecs_id(MaterialId), EcsOnInstantiate, EcsInherit);
    ecs_add_pair(world, ecs_id(PbrTextures), EcsOnInstantiate, EcsInherit);
    ecs_add_pair(world, ecs_id(TextureBlend), EcsOnInstantiate, EcsInherit);
    ecs_add_pair(world, ecs_id(TextureVariation), EcsOnInstantiate, EcsInherit);
    ecs_add_pair(world, ecs_id(TextureLayers), EcsOnInstantiate, EcsInherit);

    ecs_entity_t materials[19] = {
        ecs_id(Rgb), ecs_id(PbrMaterial), ecs_id(Emissive), ecs_id(TextureTransform),
        ecs_id(AlphaCutoff), ecs_id(Transmission), ecs_id(ClearCoat), ecs_id(SpecularAnisotropy),
        ecs_id(Sheen), ecs_id(DiffuseTransmission), ecs_id(TextureMapping), ecs_id(TextureScroll),
        ecs_id(Fresnel), ecs_id(Water), ecs_id(Distortion), ecs_id(WindSway),
        ecs_id(VertexReveal), ecs_id(VertexOcclusion), ecs_id(ParallaxOcclusion)
    };
    int32_t i;
    for (i = 0; i < 19; i ++) {
        ecs_add_pair(world, materials[i], EcsOnInstantiate, EcsInherit);
        ecs_add_pair(world, materials[i], EcsWith, ecs_id(MaterialId));
    }

    ECS_TAG_DEFINE(world, DynamicMaterial);
    ECS_TAG_DEFINE(world, NoShadow);
    ECS_TAG_DEFINE(world, LightFixture);

    ecs_vec_t *queue = ecs_os_calloc_t(ecs_vec_t);
    ecs_vec_init_t(NULL, queue, box_material_ripple_t, 0);
    ECS_COMPONENT_DEFINE(world, MaterialRippleQueue);
    box_state_hooks(world, MaterialRippleQueue, box_material_ripples_free);
    ecs_singleton_set(world, MaterialRippleQueue, { .ripples = queue });

    ecs_function(world, {
        .name = "ripple_at",
        .parent = ecs_get_scope(world),
        .return_type = ecs_id(ecs_bool_t),
        .params = {
            { .name = "water", .type = ecs_id(ecs_entity_t) },
            { .name = "position", .type = ecs_id(dvec3) },
            { .name = "radius", .type = ecs_id(ecs_f32_t) },
            { .name = "strength", .type = ecs_id(ecs_f32_t) }
        },
        .callback = box_material_ripple_at_function
    });

    ecs_function(world, {
        .name = "foam_at",
        .parent = ecs_get_scope(world),
        .return_type = ecs_id(ecs_bool_t),
        .params = {
            { .name = "water", .type = ecs_id(ecs_entity_t) },
            { .name = "position", .type = ecs_id(dvec3) },
            { .name = "radius", .type = ecs_id(ecs_f32_t) },
            { .name = "amount", .type = ecs_id(ecs_f32_t) }
        },
        .callback = box_material_foam_at_function
    });
}
