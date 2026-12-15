/**
 * @file Module.c
 * @brief The box.audio module: defaults from C and script, the processing order of buses,
 * cycles, deleted buses, frames without changes and an import without a device.
 */

#include "world.h"

void Module_order_tree(void) {
    // audio/module
    ecs_world_t *world = audio_world();
    ecs_entity_t a = audio_bus(world, "a", 0, 1.0f);
    ecs_entity_t b = audio_bus(world, "b", a, 1.0f);
    ecs_entity_t c = audio_bus(world, "c", a, 1.0f);
    ecs_entity_t d = audio_bus(world, "d", b, 1.0f);
    audio_run(world, 1);

    int32_t pa = audio_position(world, a), pb = audio_position(world, b);
    int32_t pc = audio_position(world, c), pd = audio_position(world, d);
    test_assert(pa >= 0 && pb >= 0 && pc >= 0 && pd >= 0);
    test_assert(pd < pb);
    test_assert(pb < pa);
    test_assert(pc < pa);
    test_int(ecs_singleton_get(world, AudioStatus)->buses, 5);
    ecs_fini(world);
}

void Module_order_chain_send(void) {
    // audio/module
    ecs_world_t *world = audio_world();
    ecs_entity_t a = audio_bus(world, "a", 0, 1.0f);
    ecs_entity_t b = audio_bus(world, "b", a, 1.0f);
    ecs_entity_t c = audio_bus(world, "c", 0, 1.0f);
    audio_send(world, c, b, 0.5f, false);
    audio_run(world, 1);

    int32_t pa = audio_position(world, a), pb = audio_position(world, b);
    int32_t pc = audio_position(world, c);
    test_assert(pa >= 0 && pb >= 0 && pc >= 0);
    test_assert(pc < pb);
    test_assert(pb < pa);
    ecs_fini(world);
}

void Module_cycle_keeps_order(void) {
    // audio/module
    ecs_world_t *world = audio_world();
    ecs_entity_t a = audio_bus(world, "a", 0, 1.0f);
    ecs_entity_t b = audio_bus(world, "b", a, 1.0f);
    audio_run(world, 1);
    test_assert(audio_position(world, b) < audio_position(world, a));
    box_audio_module_stats_t before = box_audio_module_stats(world);

    audio_log_start();
    ecs_ensure(world, a, AudioBus)->output = b;
    ecs_modified(world, a, AudioBus);
    audio_run(world, 3);
    audio_log_stop();

    box_audio_module_stats_t after = box_audio_module_stats(world);
    test_int(audio_log_errors, 1);
    test_assert(strstr(audio_log_last, "cycle") != NULL);
    test_assert(strstr(audio_log_last, "a") != NULL);
    test_assert(strstr(audio_log_last, "b") != NULL);
    test_int(after.cycles, before.cycles + 1);
    test_int(after.orders, before.orders);
    test_assert(audio_position(world, b) < audio_position(world, a));

    ecs_ensure(world, a, AudioBus)->output = 0;
    ecs_modified(world, a, AudioBus);
    audio_run(world, 1);
    test_int(box_audio_module_stats(world).orders, before.orders + 1);
    ecs_fini(world);
}

void Module_deleted_bus_reroutes(void) {
    // audio/module
    ecs_world_t *world = audio_world();
    ecs_entity_t a = audio_bus(world, "a", 0, 0.5f);
    ecs_entity_t b = audio_bus(world, "b", a, 1.0f);
    ecs_entity_t dc = audio_dc(world, "dc", 0.5f, AUDIO_RATE);
    audio_source(world, dc, 1.0f, true, b);
    audio_run(world, 10);
    test_flt(audio_level(AUDIO_FRAME), 0.25f);

    ecs_delete(world, a);
    audio_run(world, 10);
    test_flt(audio_level(AUDIO_FRAME), 0.5f);
    test_int(audio_position(world, b), 0);

    ecs_delete(world, b);
    audio_run(world, 10);
    test_flt(audio_level(AUDIO_FRAME), 0.5f);
    ecs_fini(world);
}

void Module_bus_volume_pan_mute(void) {
    // audio/module
    ecs_world_t *world = audio_world();
    ecs_entity_t a = audio_bus(world, "a", 0, 0.5f);
    ecs_entity_t dc = audio_dc(world, "dc", 0.5f, AUDIO_RATE);
    audio_source(world, dc, 1.0f, true, a);
    audio_run(world, 10);
    test_flt(audio_level(AUDIO_FRAME), 0.25f);

    ecs_ensure(world, a, AudioBus)->mute = true;
    ecs_modified(world, a, AudioBus);
    audio_run(world, 5);
    test_flt(audio_level(AUDIO_FRAME), 0.0f);

    ecs_ensure(world, a, AudioBus)->mute = false;
    ecs_ensure(world, a, AudioBus)->pan = 1.0f;
    ecs_modified(world, a, AudioBus);
    audio_run(world, 5);
    test_assert(fabsf(audio_level(AUDIO_FRAME)) < 1e-4f);
    test_assert(audio_tap_r[audio_tap_count - 1] > 0.3f);
    ecs_fini(world);
}

void Module_master_settings(void) {
    // audio/module
    ecs_world_t *world = audio_world();
    ecs_entity_t dc = audio_dc(world, "dc", 0.5f, AUDIO_RATE);
    audio_source(world, dc, 1.0f, true, 0);
    audio_run(world, 10);
    test_flt(audio_level(AUDIO_FRAME), 0.5f);

    ecs_singleton_ensure(world, AudioSettings)->master_volume = 0.5f;
    ecs_singleton_modified(world, AudioSettings);
    audio_run(world, 5);
    test_flt(audio_level(AUDIO_FRAME), 0.25f);

    ecs_singleton_ensure(world, AudioSettings)->mute = true;
    ecs_singleton_modified(world, AudioSettings);
    audio_run(world, 5);
    test_flt(audio_level(AUDIO_FRAME), 0.0f);
    ecs_fini(world);
}

void Module_no_commands_unchanged(void) {
    // audio/module
    ecs_world_t *world = audio_world();
    ecs_entity_t a = audio_bus(world, "a", 0, 0.5f);
    ecs_entity_t dc = audio_dc(world, "dc", 0.5f, AUDIO_RATE);
    ecs_entity_t src = audio_source(world, dc, 1.0f, true, a);
    audio_run(world, 2);
    box_audio_module_stats_t before = box_audio_module_stats(world);
    test_assert(before.batches > 0);

    audio_run(world, 10);
    box_audio_module_stats_t after = box_audio_module_stats(world);
    test_int(after.batches, before.batches);
    test_int(after.commands, before.commands);

    ecs_ensure(world, src, AudioSource)->volume = 0.5f;
    ecs_modified(world, src, AudioSource);
    audio_run(world, 1);
    after = box_audio_module_stats(world);
    test_int(after.batches, before.batches + 1);
    test_int(after.commands, before.commands + 1);

    audio_run(world, 5);
    test_int(box_audio_module_stats(world).batches, before.batches + 1);
    ecs_fini(world);
}

void Module_import_opens_no_device(void) {
    // audio/module
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t dc = audio_dc(world, "dc", 0.5f, 100);
    audio_source(world, dc, 1.0f, true, 0);
    audio_bus(world, "a", 0, 1.0f);

    audio_log_start();
    audio_run(world, 5);
    audio_log_stop();

    test_int(audio_log_errors, 0);
    test_assert(box_audio_output_transport(world) == NULL);
    test_int(ecs_singleton_get(world, AudioStatus)->state, AudioOff);
    test_int(box_audio_module_stats(world).batches, 0);
    ecs_fini(world);
}

void Module_new_output_resends(void) {
    // audio/module
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_entity_t a = audio_bus(world, "a", 0, 0.5f);
    ecs_entity_t dc = audio_dc(world, "dc", 0.5f, AUDIO_RATE);
    audio_source(world, dc, 1.0f, true, a);
    audio_run(world, 2);
    test_int(box_audio_module_stats(world).batches, 0);

    box_audio_output_open(world, &(box_audio_output_desc_t){ .headless = true });
    audio_run(world, 10);
    test_int(ecs_singleton_get(world, AudioStatus)->state, AudioNoDevice);
    test_int(ecs_singleton_get(world, AudioStatus)->voices, 1);
    test_int(ecs_singleton_get(world, AudioStatus)->sample_rate, 48000);
    ecs_fini(world);
}

/** Count the descendants of an entity whose name starts with the prefix followed by an
 * uppercase letter or an underscore, and print their paths.
 *
 * @param world The world
 * @param parent The entity whose descendants to check
 * @param prefix The prefix that no name may start with
 * @return Number of offending names
 */
static int32_t audio_names_with_prefix(
    ecs_world_t *world,
    ecs_entity_t parent,
    const char *prefix)
{
    int32_t result = 0, len = ecs_os_strlen(prefix);
    ecs_iter_t it = ecs_children(world, parent);
    while (ecs_children_next(&it)) {
        int32_t i;
        for (i = 0; i < it.count; i ++) {
            ecs_entity_t e = it.entities[i];
            const char *name = ecs_get_name(world, e);
            if (name && !ecs_os_strncmp(name, prefix, len) &&
                ((name[len] >= 'A' && name[len] <= 'Z') || name[len] == '_'))
            {
                char *path = ecs_get_path(world, e);
                printf("name with prefix %s: %s\n", prefix, path);
                ecs_os_free(path);
                result ++;
            }
            result += audio_names_with_prefix(world, e, prefix);
        }
    }
    return result;
}

/** The defaults of the components of box.audio, in C and from a script, and a partial value in
 * a script that keeps the other defaults. */
void Module_component_defaults(void) {
    // audio/module
    ecs_world_t *world = audio_world();
    {
        const Transport *tr = ecs_singleton_get(world, Transport);
        test_assert(tr != NULL);
        test_flt(tr->tempo, 120.0f);
        test_int(tr->beats_per_bar, 4);
        test_int(tr->beat_unit, 4);
        test_flt(tr->position, 0.0);
        test_bool(tr->playing, false);
        test_bool(tr->loop, false);
        test_flt(tr->lookahead, 0.15f);
        test_bool(tr->metronome, false);
        audio_run(world, 10);
        test_flt(ecs_singleton_get(world, Transport)->position, 0.0);
        audio_run(world, 10);
        int32_t count = 0;
        test_assert(box_audio_timeline_window(world, &count) == NULL);
        test_int(count, 0);
    }

    {
        ecs_entity_t e = ecs_new(world);
        ecs_add(world, e, AudioBus);
        ecs_add(world, e, AudioSource);
        ecs_add(world, e, AudioOutput);

        const AudioBus *bus = ecs_get(world, e, AudioBus);
        test_flt(bus->volume, 1.0f);
        test_flt(bus->pan, 0.0f);
        test_bool(bus->mute, false);
        test_uint(bus->output, 0);
        test_flt(bus->width, 1.0f);
        test_bool(bus->solo, false);
        test_int(bus->kind, AudioChannelGroup);
        test_int(ecs_vec_count(&bus->sends), 0);

        const AudioSource *src = ecs_get(world, e, AudioSource);
        test_flt(src->volume, 1.0f);
        test_flt(src->pitch, 1.0f);
        test_bool(src->loop, false);
        test_bool(src->playing, true);
        test_uint(src->sound, 0);

        test_uint(ecs_get(world, e, AudioOutput)->bus, 0);

        const AudioSettings *settings = ecs_singleton_get(world, AudioSettings);
        test_assert(settings != NULL);
        test_flt(settings->master_volume, 1.0f);
        test_bool(settings->mute, false);
        test_assert(ecs_singleton_get(world, AudioStatus) != NULL);
    }

    {
        test_assert(ecs_script_run(world, "defaults",
            "using box.audio\n"
            "bus { Bus: {} }\n"
            "src { Source: {} }\n", NULL) == 0);

        ecs_entity_t bus = ecs_lookup(world, "bus");
        ecs_entity_t src = ecs_lookup(world, "src");
        test_assert(bus != 0);
        test_assert(src != 0);
        test_flt(ecs_get(world, bus, AudioBus)->volume, 1.0f);
        test_flt(ecs_get(world, bus, AudioBus)->pan, 0.0f);
        test_flt(ecs_get(world, src, AudioSource)->volume, 1.0f);
        test_flt(ecs_get(world, src, AudioSource)->pitch, 1.0f);
        test_bool(ecs_get(world, src, AudioSource)->playing, true);
    }

    {
        test_assert(ecs_script_run(world, "partial",
            "using box.audio\n"
            "partial_bus { Bus: {pan: 0.5} }\n"
            "partial_src { Source: {loop: true} }\n", NULL) == 0);

        const AudioBus *bus = ecs_get(world, ecs_lookup(world, "partial_bus"), AudioBus);
        test_flt(bus->pan, 0.5f);
        test_flt(bus->volume, 1.0f);
        const AudioSource *src = ecs_get(world, ecs_lookup(world, "partial_src"), AudioSource);
        test_bool(src->loop, true);
        test_flt(src->volume, 1.0f);
        test_flt(src->pitch, 1.0f);
        test_bool(src->playing, true);
    }

    {
        ecs_entity_t e = ecs_new(world);
        const SynthFilter *f;
        ecs_add(world, e, SynthFilter);
        f = ecs_get(world, e, SynthFilter);
        test_assert(f != NULL);
        test_flt(f->drive, 0);
        test_flt(f->cutoff, 1000);
    }

    {
        ecs_entity_t e = ecs_new(world);
        const Instrument *inst;
        ecs_add(world, e, Instrument);
        inst = ecs_get(world, e, Instrument);
        test_assert(inst != NULL);
        test_uint(inst->sound, 0);
        test_flt(inst->root, 69);
        test_flt(inst->velocity_curve, 2);
        test_bool(inst->gate, true);
        test_flt(inst->release, 0.05f);
        test_bool(box_audio_play_note(world, e, 60, 1, 1), false);
    }

    {
        ecs_entity_t e = ecs_new(world);
        const Instrument *inst;
        ecs_add(world, e, Instrument);
        inst = ecs_get(world, e, Instrument);
        test_assert(inst != NULL);
        test_flt(inst->spread, 0);
        test_int(inst->spread_mode, InstrumentSpreadPitch);
    }

    {
        ecs_entity_t e = ecs_new(world);
        const NoteClip *clip;
        const ClipPlacement *p;
        ecs_add(world, e, NoteClip);
        clip = ecs_get(world, e, NoteClip);
        test_flt(clip->length, 4.0f);
        test_int(ecs_vec_count(&clip->notes), 0);
        ecs_add(world, e, ClipPlacement);
        p = ecs_get(world, e, ClipPlacement);
        test_flt(p->gain, 1.0f);
        test_flt(p->transpose, 0.0f);
        test_flt(p->duration, 0.0);
        test_bool(p->loop, false);
        ecs_add(world, e, Track);
        test_assert(ecs_has(world, e, AudioBus));
        test_flt(ecs_get(world, e, AudioBus)->volume, 1.0f);
        test_assert(ecs_script_run(world, "note",
            "using box.audio\n"
            "clip { NoteClip: {notes: [{start: 1, duration: 2, pitch: 64}]} }\n", NULL) == 0);
        clip = ecs_get(world, ecs_lookup(world, "clip"), NoteClip);
        test_assert(clip != NULL);
        test_int(ecs_vec_count(&clip->notes), 1);
        test_flt(ecs_vec_first_t(&clip->notes, Note)->velocity, 1.0f);
        test_flt(ecs_vec_first_t(&clip->notes, Note)->pitch, 64.0f);
        test_flt(clip->length, 4.0f);
    }

    {
        ecs_entity_t e = ecs_new(world);
        const AudioClip *clip;
        ecs_add(world, e, AudioClip);
        clip = ecs_get(world, e, AudioClip);
        test_uint(clip->sound, 0);
        test_flt(clip->offset, 0.0f);
        test_flt(clip->length, 4.0f);
    }

    {
        ecs_entity_t e = ecs_new(world);
        float params[BOX_AUDIO_EFFECT_PARAMS];
        const BeatRepeat *b;
        ecs_add(world, e, BeatRepeat);
        b = ecs_get(world, e, BeatRepeat);
        test_flt(b->active, 0);
        test_flt(b->slice, 0.25f);
        test_flt(b->grid, -1);
        test_flt(b->decay, 1);
        test_flt(b->pitch, 0);
        test_flt(b->reverse, 0);
        test_flt(b->gate, 1);
        test_flt(b->mix, 1);
        test_assert(ecs_has(world, e, AudioEffectState));
        ecs_set(world, e, BeatRepeat, { .active = 1, .slice = 0.5f, .grid = 1, .decay = 0.5f,
            .pitch = -12, .reverse = 1, .gate = 0.5f, .mix = 0.75f });
        test_int(box_audio_module_effect_kind(world, e, params), BOX_AUDIO_EFFECT_BEAT_REPEAT);
    }

    {
        ecs_entity_t e = ecs_new(world);
        const Delay *d;
        float params[BOX_AUDIO_EFFECT_PARAMS];
        ecs_add(world, e, Delay);
        d = ecs_get(world, e, Delay);
        test_flt(d->time, 0.25f);
        test_flt(d->sync, 0);
        test_flt(d->feedback, 0.35f);
        test_flt(d->mix, 0.3f);
        test_bool(d->ping_pong, false);
        test_flt(d->damping, 6000);
        test_assert(ecs_has(world, e, AudioEffectState));
        test_int(box_audio_module_effect_kind(world, e, params), BOX_AUDIO_EFFECT_DELAY);
    }

    {
        ecs_entity_t comp = ecs_new(world), gate = ecs_new(world);
        const Compressor *c;
        const Gate *g;
        ecs_add(world, comp, Compressor);
        ecs_add(world, gate, Gate);
        c = ecs_get(world, comp, Compressor);
        test_flt(c->threshold, -18);
        test_flt(c->ratio, 4);
        test_flt(c->attack, 0.01f);
        test_flt(c->release, 0.15f);
        test_flt(c->knee, 6);
        test_flt(c->makeup, 0);
        test_flt(c->mix, 1);
        test_assert(c->sidechain == 0);
        g = ecs_get(world, gate, Gate);
        test_flt(g->threshold, -50);
        test_flt(g->attack, 0.001f);
        test_flt(g->hold, 0.05f);
        test_flt(g->release, 0.1f);
        test_flt(g->range, -80);
        test_assert(ecs_has(world, comp, AudioEffectState));
        test_assert(ecs_has(world, gate, AudioEffectState));
        test_int(box_audio_module_effect_kind(world, comp, NULL), BOX_AUDIO_EFFECT_COMPRESSOR);
        test_int(box_audio_module_effect_kind(world, gate, NULL), BOX_AUDIO_EFFECT_GATE);
    }

    {
        ecs_entity_t e = ecs_new(world);
        float params[BOX_AUDIO_EFFECT_PARAMS];
        const TransientShaper *t;
        ecs_add(world, e, TransientShaper);
        t = ecs_get(world, e, TransientShaper);
        test_flt(t->attack, 0);
        test_flt(t->sustain, 0);
        test_assert(ecs_has(world, e, AudioEffectState));
        ecs_set(world, e, TransientShaper, { .attack = 0.4f, .sustain = -0.7f });
        test_int(box_audio_module_effect_kind(world, e, params),
            BOX_AUDIO_EFFECT_TRANSIENT_SHAPER);
    }

    {
        ecs_entity_t music = audio_bus(world, "music", 0, 1);
        ecs_entity_t filter = ecs_entity(world, { .name = "music_filter" });
        ecs_entity_t tone = audio_tone(world, "high", 3000, 0.2f, AUDIO_RATE);
        const AudioFilter *values;
        double dry = 0, wet = 0;
        int32_t i, start;
        audio_source(world, tone, 1, true, music);
        audio_run(world, 30);
        start = audio_tap_count - AUDIO_RATE / 4;
        for (i = start; i < audio_tap_count; i ++) {
            dry += (double)audio_tap_l[i] * audio_tap_l[i];
        }

        ecs_add(world, filter, AudioFilter);
        values = ecs_get(world, filter, AudioFilter);
        test_int(values->kind, SynthLowPass);
        test_flt(values->cutoff, 1000);
        test_flt(values->resonance, 0);
        test_int(values->slope, SynthSlope12);
        test_flt(values->mix, 1);
        test_flt(values->drive, 0);
        ecs_set(world, filter, AudioFilter, { .kind = SynthLowPass, .cutoff = 375,
            .slope = SynthSlope24, .mix = 1 });
        audio_insert(world, music, 0, filter);
        audio_run(world, 30);
        test_assert(box_audio_module_effect_slot(world, filter) >= 0);
        start = audio_tap_count - AUDIO_RATE / 4;
        for (i = start; i < audio_tap_count; i ++) {
            wet += (double)audio_tap_l[i] * audio_tap_l[i];
        }

        printf("a 3 kHz tone through a 24 dB lowpass at 375 Hz: %.2f dB\n",
            10 * log10(wet / dry));
        test_assert(dry > 0);
        test_assert(10 * log10(wet / dry) < -60);
    }

    {
        ecs_entity_t vocals = audio_bus(world, "vocals", 0, 1);
        ecs_entity_t eq = ecs_entity(world, { .name = "vocals_eq" });
        ecs_entity_t tone = audio_tone(world, "low", 60, 0.2f, AUDIO_RATE);
        Equalizer *values;
        double dry = 0, cut = 0;
        int32_t i, start;
        audio_source(world, tone, 1, true, vocals);
        audio_run(world, 30);
        start = audio_tap_count - AUDIO_RATE / 4;
        for (i = start; i < audio_tap_count; i ++) {
            dry += (double)audio_tap_l[i] * audio_tap_l[i];
        }

        values = ecs_ensure(world, eq, Equalizer);
        test_int(values->bands[0].kind, AudioEqOff);
        test_flt(values->bands[0].frequency, 100);
        test_flt(values->bands[3].frequency, 8000);
        test_flt(values->bands[2].q, 0.7071f);
        values->bands[0].kind = AudioEqLowCut;
        values->bands[0].frequency = 240;
        ecs_modified(world, eq, Equalizer);
        audio_insert(world, vocals, 0, eq);
        audio_run(world, 30);
        test_assert(box_audio_module_effect_slot(world, eq) >= 0);
        start = audio_tap_count - AUDIO_RATE / 4;
        for (i = start; i < audio_tap_count; i ++) {
            cut += (double)audio_tap_l[i] * audio_tap_l[i];
        }

        printf("a 60 Hz tone through a low cut at 240 Hz: %.2f dB\n", 10 * log10(cut / dry));
        test_assert(dry > 0);
        test_assert(10 * log10(cut / dry) < -20);
    }

    {
        ecs_entity_t e = ecs_new(world);
        float params[BOX_AUDIO_EFFECT_PARAMS];
        const FrequencyShifter *s;
        ecs_add(world, e, FrequencyShifter);
        s = ecs_get(world, e, FrequencyShifter);
        test_flt(s->shift, 0);
        test_int(s->mode, FrequencyShift);
        test_flt(s->stereo, 0);
        test_flt(s->feedback, 0);
        test_flt(s->mix, 1);
        test_assert(ecs_has(world, e, AudioEffectState));
        ecs_set(world, e, FrequencyShifter, { .shift = -120, .mode = FrequencyRing, .stereo = 0.4f,
            .feedback = 0.6f, .mix = 0.5f });
        test_int(box_audio_module_effect_kind(world, e, params),
            BOX_AUDIO_EFFECT_FREQUENCY_SHIFTER);
    }

    {
        ecs_entity_t e = ecs_new(world), f = ecs_new(world);
        const Phaser *ph;
        const Chorus *ch;
        float params[BOX_AUDIO_EFFECT_PARAMS];
        ecs_add(world, e, Phaser);
        ph = ecs_get(world, e, Phaser);
        test_int(ph->stages, 4);
        test_flt(ph->rate, 0.5f);
        test_flt(ph->depth, 0.7f);
        test_flt(ph->center, 800);
        test_flt(ph->feedback, 0);
        test_flt(ph->mix, 0.5f);
        test_flt(ph->stereo, 0.5f);
        test_assert(ecs_has(world, e, AudioEffectState));
        test_int(box_audio_module_effect_kind(world, e, params), BOX_AUDIO_EFFECT_PHASER);

        ecs_add(world, f, Chorus);
        ch = ecs_get(world, f, Chorus);
        test_int(ch->voices, 2);
        test_flt(ch->rate, 0.8f);
        test_flt(ch->depth, 3);
        test_flt(ch->delay, 12);
        test_flt(ch->mix, 0.5f);
        test_flt(ch->spread, 0.5f);
        test_flt(ch->feedback, 0);
        test_assert(ecs_has(world, f, AudioEffectState));
        test_int(box_audio_module_effect_kind(world, f, params), BOX_AUDIO_EFFECT_CHORUS);
        ecs_set(world, f, Chorus, { .voices = 1, .rate = 0.2f, .depth = 1.8f, .delay = 2,
            .mix = 0.5f, .feedback = -0.7f });
        test_int(box_audio_module_effect_kind(world, f, params), BOX_AUDIO_EFFECT_CHORUS);
    }

    {
        ecs_entity_t e = ecs_new(world);
        float params[BOX_AUDIO_EFFECT_PARAMS];
        const PatternGate *g;
        PatternGate *m;
        int32_t i;
        ecs_add(world, e, PatternGate);
        g = ecs_get(world, e, PatternGate);
        for (i = 0; i < 16; i ++) {
            test_flt(g->steps[i], 1);
        }

        test_int(g->length, 16);
        test_flt(g->rate, 0.25f);
        test_flt(g->swing, 0);
        test_flt(g->attack, 0.002f);
        test_flt(g->release, 0.03f);
        test_flt(g->gate, 0.5f);
        test_flt(g->floor, -80);
        test_flt(g->mix, 1);
        test_assert(ecs_has(world, e, AudioEffectState));
        m = ecs_ensure(world, e, PatternGate);
        m->steps[3] = 0.25f;
        m->length = 8;
        m->swing = 0.2f;
        ecs_modified(world, e, PatternGate);
        test_int(box_audio_module_effect_kind(world, e, params), BOX_AUDIO_EFFECT_PATTERN_GATE);
        for (i = BOX_AUDIO_PATTERN_GATE_STEPS + 8; i < BOX_AUDIO_EFFECT_PARAMS; i ++) {
        }
    }

    {
        ecs_entity_t e = ecs_new(world), f = ecs_new(world);
        const PitchShifter *ps;
        const Reverb *rv;
        float params[BOX_AUDIO_EFFECT_PARAMS];
        int32_t length;
        ecs_add(world, e, PitchShifter);
        ps = ecs_get(world, e, PitchShifter);
        test_flt(ps->semitones, 0);
        test_flt(ps->cents, 0);
        test_flt(ps->stereo, 0);
        test_flt(ps->window, 40);
        test_flt(ps->feedback, 0);
        test_flt(ps->mix, 0.5f);
        test_assert(ecs_has(world, e, AudioEffectState));
        ecs_set(world, e, PitchShifter, { .semitones = 12, .cents = -8, .stereo = 1, .window = 30,
            .feedback = 0.25f, .mix = 0.4f });
        test_int(box_audio_module_effect_kind(world, e, params), BOX_AUDIO_EFFECT_PITCH_SHIFTER);
        length = (int32_t)(BOX_AUDIO_PITCH_SHIFTER_WINDOW_MAX * 0.001f * AUDIO_RATE) + 4;

        ecs_add(world, f, Reverb);
        rv = ecs_get(world, f, Reverb);
        test_flt(rv->shimmer, 0);
        test_flt(rv->shimmer_pitch, 12);
        ecs_set(world, f, Reverb, { .decay = 4, .damping = 0.3f, .predelay = 0.01f, .size = 0.7f,
            .mix = 1, .shimmer = 0.6f, .shimmer_pitch = 7 });
        test_int(box_audio_module_effect_kind(world, f, params), BOX_AUDIO_EFFECT_REVERB);
    }

    {
        ecs_entity_t e = ecs_new(world);
        const Rotary *rt;
        float params[BOX_AUDIO_EFFECT_PARAMS];
        ecs_add(world, e, Rotary);
        rt = ecs_get(world, e, Rotary);
        test_flt(rt->speed, 0);
        test_flt(rt->horn_slow, 0.8f);
        test_flt(rt->horn_fast, 6.7f);
        test_flt(rt->drum_slow, 0.7f);
        test_flt(rt->drum_fast, 5.9f);
        test_flt(rt->acceleration, 1);
        test_flt(rt->balance, 0);
        test_flt(rt->spread, 1);
        test_flt(rt->drive, 0);
        test_flt(rt->mix, 1);
        test_assert(ecs_has(world, e, AudioEffectState));
        test_int(box_audio_module_effect_kind(world, e, params), BOX_AUDIO_EFFECT_ROTARY);
    }

    {
        ecs_entity_t e = ecs_new(world);
        float params[BOX_AUDIO_EFFECT_PARAMS];
        const Saturator *s;
        ecs_add(world, e, Saturator);
        s = ecs_get(world, e, Saturator);
        test_flt(s->drive, 0.3f);
        test_flt(s->asymmetry, 0);
        test_flt(s->bits, 16);
        test_flt(s->mix, 1);
        test_assert(ecs_has(world, e, AudioEffectState));
        ecs_set(world, e, Saturator, { .drive = 0.6f, .asymmetry = 0.2f, .bits = 8,
            .mix = 0.5f });
        test_int(box_audio_module_effect_kind(world, e, params), BOX_AUDIO_EFFECT_SATURATOR);
        test_int(s->mode, SaturatorTanh);
        test_flt(s->low_cut, 0);
        test_flt(s->high_cut, 0);
        test_flt(s->tone, 0);
        test_flt(s->rate, 0);

        ecs_set(world, e, Saturator, { .drive = 0.7f, .bits = 16, .mix = 1,
            .mode = SaturatorFold, .low_cut = 120, .high_cut = 7000, .tone = -0.5f, .rate = 9000 });
        test_int(box_audio_module_effect_kind(world, e, params), BOX_AUDIO_EFFECT_SATURATOR);
        test_assert(SaturatorTube == BOX_AUDIO_SATURATOR_TUBE);
        test_assert(SaturatorHard == BOX_AUDIO_SATURATOR_HARD);
        test_assert(SaturatorRectify == BOX_AUDIO_SATURATOR_RECTIFY);
    }

    {
        ecs_entity_t e = ecs_new(world);
        float params[BOX_AUDIO_EFFECT_PARAMS];
        const TapeStop *t;
        ecs_add(world, e, TapeStop);
        t = ecs_get(world, e, TapeStop);
        test_flt(t->active, 0);
        test_flt(t->stop_time, 0.5f);
        test_flt(t->start_time, 0.2f);
        test_flt(t->curve, 0);
        test_assert(ecs_has(world, e, AudioEffectState));
        ecs_set(world, e, TapeStop, { .active = 1, .stop_time = 2, .start_time = 0.1f,
            .curve = -0.5f });
        test_int(box_audio_module_effect_kind(world, e, params), BOX_AUDIO_EFFECT_TAPE_STOP);
    }

    {
        ecs_entity_t e = ecs_new(world), drums = audio_bus(world, "drums", 0, 1);
        float params[BOX_AUDIO_EFFECT_PARAMS];
        const Vocoder *v;
        ecs_add(world, e, Vocoder);
        v = ecs_get(world, e, Vocoder);
        test_assert(v->modulator == 0);
        test_int(v->bands, 16);
        test_flt(v->low, 100);
        test_flt(v->high, 8000);
        test_flt(v->q, 1);
        test_flt(v->attack, 0.005f);
        test_flt(v->release, 0.05f);
        test_flt(v->shift, 0);
        test_flt(v->unvoiced, 0);
        test_flt(v->mix, 1);
        test_assert(ecs_has(world, e, AudioEffectState));
        ecs_set(world, e, Vocoder, { .modulator = drums, .bands = 24, .low = 120, .high = 6000,
            .q = 2, .attack = 0.002f, .release = 0.1f, .shift = -0.3f, .unvoiced = 0.25f,
            .mix = 0.8f });
        test_int(box_audio_module_effect_kind(world, e, params), BOX_AUDIO_EFFECT_VOCODER);
    }

    ecs_fini(world);
}

void Module_member_ranges(void) {
    // audio/module
    ecs_world_t *world = audio_world();
    ecs_entity_t threshold = ecs_lookup_child(world, ecs_id(Compressor), "threshold");
    ecs_entity_t frequency = ecs_lookup_child(world, ecs_id(AudioEqBand), "frequency");
    ecs_entity_t depth = ecs_lookup_child(world, ecs_id(Chorus), "depth");
    ecs_entity_t stages = ecs_lookup_child(world, ecs_id(Phaser), "stages");
    ecs_entity_t steps = ecs_lookup_child(world, ecs_id(PatternGate), "steps");
    ecs_entity_t sync = ecs_lookup_child(world, ecs_id(Delay), "sync");
    ecs_entity_t ping_pong = ecs_lookup_child(world, ecs_id(Delay), "ping_pong");
    ecs_entity_t mode = ecs_lookup_child(world, ecs_id(Saturator), "mode");
    test_assert(threshold && frequency && depth && stages && steps && sync && ping_pong && mode);

    const EcsMemberRanges *r = ecs_get(world, threshold, EcsMemberRanges);
    test_assert(r != NULL);
    test_flt(r->value.min, BOX_AUDIO_COMPRESSOR_THRESHOLD_MIN);
    test_flt(r->value.max, 0);
    test_uint(ecs_get(world, threshold, EcsMember)->unit, EcsDeciBel);

    r = ecs_get(world, frequency, EcsMemberRanges);
    test_assert(r != NULL);
    test_flt(r->value.min, BOX_AUDIO_EQ_FREQUENCY_MIN);
    test_flt(r->value.max, BOX_AUDIO_EQ_NYQUIST * 48000.0f);
    test_uint(ecs_get(world, frequency, EcsMember)->unit, EcsHertz);

    r = ecs_get(world, depth, EcsMemberRanges);
    test_assert(r != NULL);
    test_flt(r->value.max, BOX_AUDIO_CHORUS_DEPTH_MAX);
    test_uint(ecs_get(world, depth, EcsMember)->unit, EcsMilliSeconds);

    r = ecs_get(world, stages, EcsMemberRanges);
    test_assert(r != NULL);
    test_flt(r->value.min, BOX_AUDIO_PHASER_STAGES_MIN);
    test_flt(r->value.max, BOX_AUDIO_PHASER_STAGES_MAX);
    test_uint(ecs_get(world, stages, EcsMember)->unit, 0);

    r = ecs_get(world, steps, EcsMemberRanges);
    test_assert(r != NULL);
    test_flt(r->value.min, 0);
    test_flt(r->value.max, 1);

    r = ecs_get(world, sync, EcsMemberRanges);
    test_assert(r != NULL);
    test_flt(r->value.max, BOX_AUDIO_DELAY_MAX * BOX_AUDIO_TEMPO_MAX / 60.0f);

    test_assert(!ecs_has(world, ping_pong, EcsMemberRanges));
    test_assert(!ecs_has(world, mode, EcsMemberRanges));

    ecs_entity_t attack = ecs_lookup_child(world, ecs_id(SynthEnvelope), "attack");
    ecs_entity_t voices = ecs_lookup_child(world, ecs_id(SynthUnison), "voices");
    ecs_entity_t channel = ecs_lookup_child(world, ecs_id(SynthGlide), "channel");
    test_assert(attack && voices && channel);

    r = ecs_get(world, attack, EcsMemberRanges);
    test_assert(r != NULL);
    test_flt(r->value.min, 0);
    test_flt(r->value.max, BOX_AUDIO_SYNTH_LENGTH_MAX);
    test_uint(ecs_get(world, attack, EcsMember)->unit, EcsSeconds);

    r = ecs_get(world, voices, EcsMemberRanges);
    test_assert(r != NULL);
    test_flt(r->value.min, 1);
    test_flt(r->value.max, BOX_AUDIO_SYNTH_UNISON_MAX);

    test_assert(!ecs_has(world, channel, EcsMemberRanges));

    ecs_entity_t follow = ecs_lookup_child(world, ecs_id(AudioModulator), "attack");
    ecs_entity_t depth_mod = ecs_lookup_child(world, ecs_id(AudioModulator), "depth");
    test_assert(follow && depth_mod);

    r = ecs_get(world, follow, EcsMemberRanges);
    test_assert(r != NULL);
    test_flt(r->value.min, BOX_AUDIO_MOD_FOLLOW_MIN);
    test_flt(r->value.max, BOX_AUDIO_MOD_FOLLOW_MAX);
    test_uint(ecs_get(world, follow, EcsMember)->unit, EcsSeconds);
    test_assert(!ecs_has(world, depth_mod, EcsMemberRanges));

    ecs_entity_t tempo = ecs_lookup_child(world, ecs_id(Transport), "tempo");
    ecs_entity_t timing = ecs_lookup_child(world, ecs_id(TrackHumanize), "timing");
    ecs_entity_t offset = ecs_lookup_child(world, ecs_id(AudioClip), "offset");
    test_assert(tempo && timing && offset);

    r = ecs_get(world, tempo, EcsMemberRanges);
    test_assert(r != NULL);
    test_flt(r->value.min, BOX_AUDIO_TEMPO_MIN);
    test_flt(r->value.max, BOX_AUDIO_TEMPO_MAX);

    r = ecs_get(world, timing, EcsMemberRanges);
    test_assert(r != NULL);
    test_flt(r->value.max, BOX_AUDIO_SEQ_TIMING_MAX);
    test_uint(ecs_get(world, timing, EcsMember)->unit, EcsMilliSeconds);

    test_assert(!ecs_has(world, offset, EcsMemberRanges));
    test_uint(ecs_get(world, offset, EcsMember)->unit, EcsSeconds);

    ecs_entity_t width = ecs_lookup_child(world, ecs_id(AudioBus), "width");
    ecs_entity_t interval = ecs_lookup_child(world, ecs_id(AudioEmitter), "interval_max");
    ecs_entity_t radius = ecs_lookup_child(world, ecs_id(AudioEmitter), "radius");
    test_assert(width && interval && radius);

    r = ecs_get(world, width, EcsMemberRanges);
    test_assert(r != NULL);
    test_flt(r->value.min, 0);
    test_flt(r->value.max, BOX_AUDIO_WIDTH_MAX);

    r = ecs_get(world, interval, EcsMemberRanges);
    test_assert(r != NULL);
    test_flt(r->value.min, BOX_AUDIO_EMITTER_INTERVAL_MIN);
    test_flt(r->value.max, BOX_AUDIO_EMITTER_INTERVAL_MAX);
    test_uint(ecs_get(world, interval, EcsMember)->unit, EcsSeconds);

    test_assert(!ecs_has(world, radius, EcsMemberRanges));
    test_uint(ecs_get(world, radius, EcsMember)->unit, EcsMeters);

    ecs_entity_t notes[2] = {
        ecs_lookup_child(world, ecs_id(Note), "pitch"),
        ecs_lookup_child(world, ecs_id(Instrument), "root")
    };
    for (int32_t n = 0; n < 2; n ++) {
        test_assert(notes[n] != 0);
        r = ecs_get(world, notes[n], EcsMemberRanges);
        test_assert(r != NULL);
        test_flt(r->value.min, 0);
        test_flt(r->value.max, BOX_AUDIO_MIDI_NOTE_MAX);
        test_uint(ecs_get(world, notes[n], EcsMember)->unit,
            ecs_lookup(world, "box.audio.units.MidiNote"));
    }

    const EcsStruct *st = ecs_get(world, ecs_id(Compressor), EcsStruct);
    const ecs_member_t *members = ecs_vec_first_t(&st->members, ecs_member_t);
    int32_t i, found = 0;
    for (i = 0; i < ecs_vec_count(&st->members); i ++) {
        if (members[i].member == threshold) {
            test_flt(members[i].range.min, BOX_AUDIO_COMPRESSOR_THRESHOLD_MIN);
            test_uint(members[i].unit, EcsDeciBel);
            found ++;
        }
    }
    test_int(found, 1);

    ecs_fini(world);
}

void Module_member_units(void) {
    // audio/module
    ecs_world_t *world = audio_world();
    ecs_entity_t beats = ecs_lookup(world, "box.audio.units.Beats");
    ecs_entity_t semitones = ecs_lookup(world, "box.audio.units.Semitones");
    ecs_entity_t cents = ecs_lookup(world, "box.audio.units.Cents");
    ecs_entity_t octaves = ecs_lookup(world, "box.audio.units.Octaves");
    ecs_entity_t note = ecs_lookup(world, "box.audio.units.MidiNote");
    ecs_entity_t gain = ecs_lookup(world, "box.audio.units.Gain");
    test_assert(beats && semitones && cents && octaves && note && gain);
    test_assert(ecs_has(world, gain, EcsUnit));
    test_str(ecs_get(world, semitones, EcsUnit)->symbol, "st");

    test_uint(ecs_get(world, ecs_lookup_child(world, ecs_id(Transport), "position"),
        EcsMember)->unit, beats);
    test_uint(ecs_get(world, ecs_lookup_child(world, ecs_id(BeatRepeat), "slice"),
        EcsMember)->unit, beats);
    test_uint(ecs_get(world, ecs_lookup_child(world, ecs_id(Delay), "sync"),
        EcsMember)->unit, beats);
    test_uint(ecs_get(world, ecs_lookup_child(world, ecs_id(PitchShifter), "semitones"),
        EcsMember)->unit, semitones);
    test_uint(ecs_get(world, ecs_lookup_child(world, ecs_id(SynthLfo), "pitch"),
        EcsMember)->unit, cents);
    test_uint(ecs_get(world, ecs_lookup_child(world, ecs_id(SynthFilter), "velocity"),
        EcsMember)->unit, octaves);
    test_uint(ecs_get(world, ecs_lookup_child(world, ecs_id(Note), "pitch"),
        EcsMember)->unit, note);
    test_uint(ecs_get(world, ecs_lookup_child(world, ecs_id(AudioBus), "volume"),
        EcsMember)->unit, gain);
    test_uint(ecs_get(world, ecs_lookup_child(world, ecs_id(AudioMeter), "peak_left"),
        EcsMember)->unit, gain);

    ecs_fini(world);
}
