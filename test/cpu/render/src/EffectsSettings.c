/**
 * @file EffectsSettings.c
 * @brief Tests for the settings resolvers of the effects, which clamp the components a pass
 * reads, and for the defaults of an effect entry of a view in a script.
 */

#include <box.h>
#include <bake_test.h>
#include "render.h"
#include <box_render_null.h>
#include "effects.h"

void EffectsSettings_gtao_settings_clamped(void) {
    // lighting/effects
    Gtao out;
    box_render_gtao_settings(&(Gtao){.radius = -1, .falloff_range = -0.5f,
        .final_value_power = -2, .quality = (GtaoQuality)-1, .denoise_passes = -4,
        .half_resolution = false}, &out);
    test_flt(out.radius, 0);
    test_flt(out.falloff_range, 0);
    test_flt(out.final_value_power, 0);
    test_int(out.quality, GtaoHigh);
    test_int(out.denoise_passes, 0);
    test_bool(out.half_resolution, false);

    box_render_gtao_settings(&(Gtao){.radius = 20, .falloff_range = 3,
        .final_value_power = 8, .quality = (GtaoQuality)12, .denoise_passes = 9,
        .half_resolution = true}, &out);
    test_flt(out.radius, 20);
    test_flt(out.falloff_range, 1);
    test_flt(out.final_value_power, 8);
    test_int(out.quality, GtaoHigh);
    test_int(out.denoise_passes, 3);
    test_bool(out.half_resolution, true);

    box_render_gtao_settings(&(Gtao){.radius = 0.75f, .falloff_range = 0.3f,
        .final_value_power = 1.5f, .quality = GtaoUltra, .denoise_passes = 2,
        .half_resolution = true}, &out);
    test_flt(out.radius, 0.75f);
    test_flt(out.falloff_range, 0.3f);
    test_flt(out.final_value_power, 1.5f);
    test_int(out.quality, GtaoUltra);
    test_int(out.denoise_passes, 2);
}

void EffectsSettings_smaa_settings_clamped(void) {
    // lighting/effects
    Smaa out;
    box_render_smaa_settings(&(Smaa){.threshold = 0, .max_search_steps = 0,
        .max_search_steps_diag = -3, .corner_rounding = -5}, &out);
    test_flt(out.threshold, 0.01f);
    test_int(out.max_search_steps, 1);
    test_int(out.max_search_steps_diag, 0);
    test_int(out.corner_rounding, 0);

    box_render_smaa_settings(&(Smaa){.threshold = 2, .max_search_steps = 500,
        .max_search_steps_diag = 50, .corner_rounding = 200}, &out);
    test_flt(out.threshold, 0.5f);
    test_int(out.max_search_steps, 112);
    test_int(out.max_search_steps_diag, 20);
    test_int(out.corner_rounding, 100);

    box_render_smaa_settings(&(Smaa){.threshold = 0.2f, .max_search_steps = 32,
        .max_search_steps_diag = 0, .corner_rounding = 50}, &out);
    test_flt(out.threshold, 0.2f);
    test_int(out.max_search_steps, 32);
    test_int(out.max_search_steps_diag, 0);
    test_int(out.corner_rounding, 50);
}

void EffectsSettings_color_grading_settings_clamped(void) {
    // lighting/effects
    ColorGrading out;
    box_render_grading_settings(&(ColorGrading){.contrast = -1, .saturation = -2,
        .vibrance = -3, .gamma = {0, -1, 0.5f}, .lut_strength = 2}, &out);
    test_flt(out.contrast, 0);
    test_flt(out.saturation, 0);
    test_flt(out.vibrance, -1);
    test_flt(out.gamma[0], 0.01f);
    test_flt(out.gamma[1], 0.01f);
    test_flt(out.gamma[2], 0.5f);
    test_flt(out.lut_strength, 1);

    box_render_grading_settings(&(ColorGrading){.contrast = 1.5f, .saturation = 3,
        .vibrance = 2, .temperature = 4, .gamma = {2, 2, 2}, .lut_strength = -1}, &out);
    test_flt(out.contrast, 1.5f);
    test_flt(out.saturation, 3);
    test_flt(out.vibrance, 2);
    test_flt(out.temperature, 4);
    test_flt(out.lut_strength, 0);
}

void EffectsSettings_vignette_settings_clamped(void) {
    // lighting/effects
    Vignette out;
    box_render_vignette_settings(&(Vignette){.intensity = 2, .radius = -1, .smoothness = -1,
        .roundness = 3, .center = {-0.5f, 2}, .color = {10, 20, 30}}, &out);
    test_flt(out.intensity, 1);
    test_flt(out.radius, 0);
    test_flt(out.smoothness, 0);
    test_flt(out.roundness, 1);
    test_flt(out.center[0], -0.5f);
    test_flt(out.center[1], 2);
    test_int(out.color.g, 20);

    box_render_vignette_settings(&(Vignette){.intensity = -1, .radius = 1.5f,
        .smoothness = 0.2f, .roundness = -1}, &out);
    test_flt(out.intensity, 0);
    test_flt(out.radius, 1.5f);
    test_flt(out.smoothness, 0.2f);
    test_flt(out.roundness, 0);
}

void EffectsSettings_chromatic_aberration_settings_clamped(void) {
    // lighting/effects
    ChromaticAberration out;
    box_render_chromatic_aberration_settings(&(ChromaticAberration){.intensity = -1,
        .samples = 1, .center = {-0.5f, 2}, .falloff = -1}, &out);
    test_flt(out.intensity, 0);
    test_int(out.samples, 3);
    test_flt(out.center[0], -0.5f);
    test_flt(out.center[1], 2);
    test_flt(out.falloff, 0);

    box_render_chromatic_aberration_settings(&(ChromaticAberration){.intensity = 0.5f,
        .samples = 40, .falloff = 3}, &out);
    test_flt(out.intensity, 0.5f);
    test_int(out.samples, 16);
    test_flt(out.falloff, 3);
}

void EffectsSettings_script_entry_enabled_by_default(void) {
    // lighting/effects
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);

    test_assert(ecs_script_run(world, "effects", "using box.view\nusing box.effects\n"
        "glow { Bloom: {} }\nmain { View: {effects: [{effect: glow}]} }\n", NULL) == 0);
    ecs_entity_t view = ecs_lookup(world, "main");
    ecs_entity_t glow = ecs_lookup(world, "glow");
    test_assert(view != 0);
    const View *v = ecs_get(world, view, View);
    test_int(ecs_vec_count(&v->effects), 1);
    test_bool(ecs_vec_first_t(&v->effects, ViewEffect)->enabled, true);
    test_uint(ecs_vec_first_t(&v->effects, ViewEffect)->effect, glow);
    test_bool(v->lighting.enabled, true);

    ecs_fini(world);
    box_render_null_free(null);
}
