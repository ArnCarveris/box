/**
 * @file Script.c
 * @brief A scene of buses, a source and box.audio.play from test/assets/audio, run with
 * ecs_script_run, renders the levels its comment gives, and the effect and synth scenes of
 * test/assets/audio load one after the other into one world and are heard.
 */

#include "world.h"
#include <stdio.h>
#include <stdlib.h>

/** Read a file of the repository.
 *
 * @param file Path from the root of the repository
 * @return The contents, which the caller frees
 */
static char* script_read(
    const char *file)
{
    char *path = box_app_locate(file);
    test_assert(path != NULL);
    FILE *f = fopen(path, "rb");
    test_assert(f != NULL);
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *result = ecs_os_malloc((ecs_size_t)size + 1);
    test_assert(fread(result, 1, (size_t)size, f) == (size_t)size);
    result[size] = '\0';
    fclose(f);
    ecs_os_free(path);

    return result;
}

void Script_mixer_levels(void) {
    // audio/script
    ecs_world_t *world = audio_world();
    char *code = script_read("test/assets/audio/mixer.flecs");
    test_assert(ecs_script_run(world, "mixer", code, NULL) == 0);
    ecs_os_free(code);

    ecs_entity_t music = ecs_lookup(world, "music");
    ecs_entity_t sfx = ecs_lookup(world, "sfx");
    test_assert(music != 0);
    test_assert(sfx != 0);
    test_flt(ecs_get(world, sfx, AudioBus)->volume, 0.5f);
    test_flt(ecs_get(world, sfx, AudioBus)->pan, 0.0f);

    audio_run(world, 9);
    test_assert(audio_position(world, sfx) < audio_position(world, music));
    test_flt(audio_level(AUDIO_FRAME), 0.525f);

    audio_run(world, 20);
    test_flt(audio_level(AUDIO_FRAME), 0.125f);
    test_int(ecs_singleton_get(world, AudioStatus)->voices, 1);
    ecs_fini(world);
}

void Script_level_change(void) {
    // audio/script
    ecs_world_t *world = audio_world();
    char *code = script_read("test/assets/audio/mixer.flecs");
    test_assert(ecs_script_run(world, "mixer", code, NULL) == 0);
    ecs_os_free(code);
    audio_run(world, 30);
    test_flt(audio_level(AUDIO_FRAME), 0.125f);

    test_assert(ecs_script_run(world, "louder",
        "using box.audio\n"
        "music { Bus: {volume: 1.0} }\n", NULL) == 0);
    audio_run(world, 5);
    test_flt(audio_level(AUDIO_FRAME), 0.25f);
    ecs_fini(world);
}

void Script_play_function(void) {
    // audio/script
    ecs_world_t *world = audio_world();
    test_assert(ecs_script_run(world, "play",
        "using box.audio\n"
        "dc { Pcm: {samples: [0.3, 0.3, 0.3, 0.3], sample_rate: 20} }\n"
        "const a: bool = box.audio.play(dc, 0.5)\n"
        "const b: bool = box.audio.play(dc, 0.5)\n", NULL) == 0);
    audio_run(world, 6);
    test_flt(audio_level(AUDIO_FRAME), 0.3f);
    test_int(ecs_count(world, AudioSource), 0);
    ecs_fini(world);
}

void Script_spatial_scene(void) {
    // audio/script
    ecs_world_t *world = audio_world();
    char *code = script_read("test/assets/audio/spatial.flecs");
    test_assert(ecs_script_run(world, "spatial", code, NULL) == 0);
    ecs_os_free(code);
    test_assert(ecs_lookup(world, "ears") != 0);
    test_flt(ecs_get(world, ecs_lookup(world, "click"), AudioSpatial)->max_distance, 50.0f);

    audio_run(world, 6);
    test_assert(fabsf(audio_level(AUDIO_FRAME / 2) - 0.5657f) < 1e-3f);
    test_assert(fabsf(audio_level_right(AUDIO_FRAME / 2) - 0.7071f) < 1e-3f);

    audio_run(world, 20);
    test_assert(fabsf(audio_level(AUDIO_FRAME / 2)) < 1e-4f);
    test_assert(fabsf(audio_level_right(AUDIO_FRAME / 2) - 0.7071f) < 1e-3f);
    test_int(ecs_singleton_get(world, AudioStatus)->voices, 1);
    ecs_fini(world);
}

void Script_spatial_cutoff_scene(void) {
    // audio/script
    ecs_world_t *world = audio_world();
    char *code = script_read("test/assets/audio/spatial_cutoff.flecs");
    test_assert(ecs_script_run(world, "spatial_cutoff", code, NULL) == 0);
    ecs_os_free(code);
    ecs_entity_t buzz = ecs_lookup(world, "buzz_source");
    test_assert(buzz != 0);
    test_flt(ecs_get(world, buzz, AudioSpatial)->cutoff, 400.0f);
    test_flt(ecs_get(world, ecs_lookup(world, "click"), AudioSpatial)->cutoff, 400.0f);
    test_flt(ecs_get(world, ecs_lookup(world, "click"), AudioSpatial)->max_distance, 50.0f);

    audio_run(world, 6);
    test_int(ecs_singleton_get(world, AudioStatus)->voices, 2);
    test_assert(fabsf(audio_level(AUDIO_FRAME / 2) - 0.4f) < 2e-3f);
    test_assert(fabsf(audio_level_right(AUDIO_FRAME / 2) - 0.4f) < 2e-3f);

    audio_run(world, 20);
    test_int(ecs_singleton_get(world, AudioStatus)->voices, 1);
    test_assert(audio_peak(audio_tap_l, audio_tap_count - AUDIO_FRAME, audio_tap_count) < 0.01f);
    test_assert(audio_peak(audio_tap_r, audio_tap_count - AUDIO_FRAME, audio_tap_count) < 0.01f);
    ecs_fini(world);
}

/** The effect scenes of test/assets/audio load one after the other into one world without
 * errors: each effect gets a slot and a tone through its bus is heard. */
void Script_effects(void) {
    // audio/script
    const struct {
        const char *file, *bus, *effect, *side;
    } scenes[] = {
        { "test/assets/audio/beat_repeat.flecs", "stutter", "stutter", NULL },
        { "test/assets/audio/delay.flecs", "world", "echo", NULL },
        { "test/assets/audio/dynamics.flecs", "music", "music_duck", "sfx" },
        { "test/assets/audio/transient_shaper.flecs", "drums", "drum_punch", NULL },
        { "test/assets/audio/frequency_shifter.flecs", "pad", "pad_bell", NULL },
        { "test/assets/audio/modulation.flecs", "keys", "keys", NULL },
        { "test/assets/audio/modulation.flecs", "pad", "pad", NULL },
        { "test/assets/audio/pattern_gate.flecs", "pad", "pad_gate", NULL },
        { "test/assets/audio/rotary.flecs", "organ", "organ", NULL },
        { "test/assets/audio/saturator.flecs", "drums", "drum_grit", NULL },
        { "test/assets/audio/vocoder.flecs", "pad", "pad_vocoder", "drums" },
        { "test/assets/audio/eq_filter.flecs", "vocals", "vocals", NULL },
        { "test/assets/audio/eq_filter.flecs", "music", "music", NULL },
        { "test/assets/audio/reverb.flecs", "world", "hall", NULL }
    };
    ecs_world_t *world = audio_world();
    ecs_entity_t tone = audio_tone(world, NULL, 440, 0.25f, AUDIO_RATE);
    int32_t s;
    for (s = 0; s < (int32_t)(sizeof(scenes) / sizeof(scenes[0])); s ++) {
        char *code = audio_read(scenes[s].file);
        ecs_entity_t script, bus, effect, source, side = 0;
        audio_tap_count = 0;
        audio_log_start();
        script = ecs_script(world, {
            .entity = ecs_new(world),
            .code = code
        });
        ecs_os_free(code);
        test_assert(script != 0);
        bus = ecs_lookup(world, scenes[s].bus);
        effect = ecs_lookup(world, scenes[s].effect);
        test_assert(bus != 0 && effect != 0);
        source = audio_source(world, tone, 1, true, bus);
        if (scenes[s].side) {
            side = audio_source(world, tone, 1, true, ecs_lookup(world, scenes[s].side));
        }

        audio_run(world, 30);
        audio_log_stop();
        test_int(audio_log_errors, 0);
        test_assert(box_audio_module_effect_slot(world, effect) >= 0);
        test_assert(audio_peak(audio_tap_l, audio_tap_count - AUDIO_FRAME * 10,
            audio_tap_count) > 1e-4f);
        ecs_delete(world, source);
        if (side) {
            ecs_delete(world, side);
        }

        ecs_script_clear(world, script, 0);
        ecs_delete(world, script);
        audio_run(world, 2);
    }

    ecs_fini(world);
}

/** The synth sounds and the transport scenes of test/assets/audio, and two scripts of an LFO
 * and a pluck, load one after the other into one world with the errors and warnings they
 * mean to log, and a sound of each is heard. */
void Script_sounds(void) {
    // audio/script
    const struct {
        const char *file, *code, *play;
        int32_t errors, warnings;
    } scenes[] = {
        { "test/assets/audio/synth_examples.flecs", NULL, "Pluck", 0, 0 },
        { "test/assets/audio/synth_fm.flecs", NULL, "FmBell", 1, 0 },
        { "test/assets/audio/synth_sub.flecs", NULL, "SubBass", 0, 0 },
        { "test/assets/audio/synth_unison.flecs", NULL, "WidePad", 0, 0 },
        { "test/assets/audio/synth_drift.flecs", NULL, "DriftPad", 0, 0 },
        { "test/assets/audio/synth_mod_matrix.flecs", NULL, "matrix_lead", 0, 0 },
        { "test/assets/audio/synth_mod_targets.flecs", NULL, "targets_lead", 0, 0 },
        { "test/assets/audio/synth_noise.flecs", NULL, "Wind", 0, 0 },
        { "test/assets/audio/synth_pitch.flecs", NULL, "Kick", 0, 0 },
        { "test/assets/audio/synth_sync.flecs", NULL, "SyncLead", 0, 0 },
        { "test/assets/audio/synth_velocity.flecs", NULL, "velocity_saw", 0, 0 },
        { "test/assets/audio/synth_wavetable.flecs", NULL, "Morph", 0, 0 },
        { "test/assets/audio/synth_comb.flecs", NULL, "Hollow", 0, 0 },
        { "test/assets/audio/synth_bowed.flecs", NULL, "Plain", 0, 0 },
        { "test/assets/audio/synth_drive.flecs", NULL, "Growl", 0, 0 },
        { "test/assets/audio/synth_ladder.flecs", NULL, "Acid", 0, 0 },
        { "test/assets/audio/synth_formant.flecs", NULL, "Talk", 0, 0 },
        { NULL,
            "using box.audio\n"
            "prefab Wobble {\n"
            "  synth.Sound: {seed: 4}\n"
            "  synth.Envelope: {attack: 0.01, decay: 0.1}\n"
            "  synth.Filter: {cutoff: 800}\n"
            "  tone {\n"
            "    synth.Oscillator: {wave: Square, frequency: 220, level: 0.3, pulse_width: 0.2}\n"
            "    synth.Lfo: {wave: LfoSquare, rate: 3, pulse_width: 0.1}\n"
            "  }\n"
            "  wah { synth.Lfo: {wave: LfoRandom, rate: 7, cutoff: 1.5} }\n"
            "  more { synth.Lfo: {rate: 1, pitch: 10} }\n"
            "}\n", "Wobble", 1, 0 },
        { NULL,
            "using box.audio\n"
            "prefab Low {\n"
            "  synth.Sound: {}\n"
            "  synth.Oscillator: {wave: Pluck, frequency: 30, level: 0.5}\n"
            "  synth.String: {decay: 0.2, brightness: 0.25, hardness: 0.3}\n"
            "}\n", "Low", 0, 1 },
        { "test/assets/audio/quantize.flecs", NULL, NULL, 0, 0 },
        { "test/assets/audio/transport.flecs", NULL, NULL, 0, 0 }
    };
    ecs_world_t *world = audio_world();
    int32_t s;
    for (s = 0; s < (int32_t)(sizeof(scenes) / sizeof(scenes[0])); s ++) {
        char *code = scenes[s].file ? audio_read(scenes[s].file) : NULL;
        ecs_entity_t script;
        audio_log_start();
        script = ecs_script(world, {
            .entity = ecs_new(world),
            .code = code ? code : scenes[s].code
        });
        ecs_os_free(code);
        test_assert(script != 0);
        audio_run(world, 1);
        audio_tap_count = 0;
        if (scenes[s].play) {
            ecs_entity_t sound = ecs_lookup(world, scenes[s].play);
            test_assert(sound != 0);
            test_assert(box_audio_play(world, sound, 1.0f));
        }

        audio_run(world, 30);
        audio_log_stop();
        test_int(audio_log_errors, scenes[s].errors);
        test_int(audio_log_warnings, scenes[s].warnings);
        test_assert(audio_peak(audio_tap_l, 0, audio_tap_count) > 0.01f);
        ecs_script_clear(world, script, 0);
        ecs_delete(world, script);
        audio_run(world, 10);
    }

    ecs_fini(world);
}
