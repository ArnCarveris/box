/**
 * @file effects/effects.c
 * @brief Registers the components of the box.effects module with their documented defaults.
 */

#define BOX_EFFECTS_IMPL
#include <box.h>

void BoxEffectsImport(
    ecs_world_t *world)
{
    ECS_MODULE(world, BoxEffects);
    ECS_IMPORT(world, BoxTypes);

    ECS_META_COMPONENT(world, Bloom);
    ECS_META_COMPONENT(world, DepthOfFieldMode);
    ECS_META_COMPONENT(world, DepthOfField);
    ECS_META_COMPONENT(world, GtaoQuality);
    ECS_META_COMPONENT(world, Gtao);
    ECS_META_COMPONENT(world, HeightFog);
    ECS_META_COMPONENT(world, AutoExposure);
    ECS_META_COMPONENT(world, TonemapOperator);
    ECS_META_COMPONENT(world, Tonemap);
    ECS_META_COMPONENT(world, ColorGrading);
    ECS_META_COMPONENT(world, Smaa);
    ECS_META_COMPONENT(world, Fxaa);
    ECS_META_COMPONENT(world, ChromaticAberration);
    ECS_META_COMPONENT(world, Vignette);

    box_types_default(world, Bloom, {
        .intensity = 0.3f,
        .low_frequency_boost = 0.7f,
        .low_frequency_boost_curvature = 0.95f,
        .high_pass_frequency = 1.0f,
        .threshold = 1.0f,
        .firefly_clamp = 12.0f,
        .max_mip_dimension = 512
    });
    box_types_default(world, DepthOfField, {
        .focus_distance = 10.0f,
        .focus_range = 2.0f,
        .near_transition = 4.0f,
        .far_transition = 20.0f,
        .max_radius = 0.01f,
        .near_blur = true,
        .mode = DofCamera,
        .tilt_center = 0.55f,
        .tilt_band = 0.08f,
        .tilt_transition = 0.3f
    });
    box_types_default(world, Gtao, {
        .radius = 0.5f,
        .falloff_range = 0.615f,
        .final_value_power = 2.2f,
        .quality = GtaoHigh,
        .denoise_passes = 1,
        .half_resolution = true
    });
    box_types_default(world, HeightFog, {
        .density = 0.1f,
        .falloff = 0.3f,
        .max_opacity = 1.0f,
        .color = {191, 158, 140},
        .sun_inscatter = 1.0f,
        .ambient_inscatter = 1.0f
    });
    box_types_default(world, AutoExposure, {
        .min_brightness = 0.1f,
        .max_brightness = 0.3f,
        .min_log_luma = -8.0f,
        .max_log_luma = 4.0f,
        .speed_up = 3.0f,
        .speed_down = 1.0f,
        .low_percentile = 0.5f,
        .high_percentile = 0.95f
    });
    ecs_set_hooks(world, Tonemap, { .ctor = flecs_default_ctor });
    box_types_default(world, ColorGrading, {
        .contrast = 1.0f,
        .saturation = 1.0f,
        .gamma = {1.0f, 1.0f, 1.0f},
        .gain = {1.0f, 1.0f, 1.0f},
        .lut_strength = 1.0f
    });
    box_types_default(world, Smaa, {
        .threshold = 0.1f,
        .max_search_steps = 16,
        .max_search_steps_diag = 8,
        .corner_rounding = 25
    });
    box_types_default(world, Fxaa, {
        .threshold = 0.125f,
        .threshold_min = 0.05f,
        .subpixel = 0.5f
    });
    box_types_default(world, ChromaticAberration, {
        .intensity = 0.005f,
        .samples = 8,
        .center = {0.5f, 0.5f},
        .falloff = 2.0f
    });
    box_types_default(world, Vignette, {
        .intensity = 0.3f,
        .radius = 0.75f,
        .smoothness = 0.45f,
        .roundness = 1.0f,
        .center = {0.5f, 0.5f}
    });
}
