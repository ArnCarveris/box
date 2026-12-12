/**
 * @file Song.c
 * @brief The song of the guide, test/assets/audio/song.flecs, through the null transport at a
 * fixed delta: 4 bars play on every channel, the stinger ducks the music group, and a second
 * run of 2 bars renders bit identical audio. Also the first sound of the guide,
 * test/assets/audio/first_sound.flecs.
 */

#include "world.h"
#include "../../../../src/jobs/jobs.h"
#include <stdio.h>

/** Frames of 4 bars of 4/4 at 120 bpm, 8 seconds: the start, the shaker, the stinger and the
 * duck */
#define SONG_FRAMES 480

/** Frames of the second run, 2 bars, whose output matches the start of the first */
#define SONG_REPEAT_FRAMES 120

/** The channels of the song, each with an AudioMeter */
static const char *song_channels[] = {
    "sfx", "music", "hall", "echo", "bass", "keys", "drums", "perc", "box.audio.master"
};

#define SONG_CHANNELS ((int32_t)(sizeof(song_channels) / sizeof(song_channels[0])))

/** Create a world and run test/assets/audio/song.flecs in it. The sound files decode inline at
 * the end of the first frame, so the music that starts at frame 3 never waits on a worker. The
 * world is also headless, so every frame waits for the decodes of kick.wav and shaker.wav.
 *
 * @return The world
 */
static ecs_world_t* song_world(void)
{
    ecs_world_t *world = audio_world();
    test_int(box_jobs_set_workers(world, 0), 0);
    char *code = audio_read("test/assets/audio/song.flecs");
    App *app = ecs_singleton_ensure(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    test_assert(ecs_script_run(world, "song", code, NULL) == 0);
    ecs_os_free(code);

    return world;
}

/** The script sets up the timeline and the mixer the guide describes. */
void Song_script(void) {
    // audio/song
    ecs_world_t *world = song_world();
    const Transport *t = ecs_singleton_get(world, Transport);
    ecs_entity_t music = ecs_lookup(world, "music");
    ecs_entity_t keys = ecs_lookup(world, "keys");
    ecs_entity_t five = ecs_lookup(world, "keys.five");
    ecs_entity_t duck = ecs_lookup(world, "music_duck");
    ecs_entity_t echo = ecs_lookup(world, "echo");
    test_assert(t != NULL);
    test_flt(t->tempo, 120.0f);
    test_bool(t->loop, true);
    test_flt(t->loop_end, 16.0);
    test_assert(music != 0 && keys != 0 && five != 0 && duck != 0 && echo != 0);
    test_uint(ecs_get(world, keys, AudioBus)->output, music);
    test_int(ecs_vec_count(&ecs_get(world, keys, AudioBus)->sends), 2);
    test_flt(ecs_get(world, five, ClipPlacement)->transpose, 7.0f);
    test_uint(ecs_get(world, duck, Compressor)->sidechain, ecs_lookup(world, "sfx"));
    test_flt(ecs_get(world, echo, Delay)->sync, 0.75f);
    ecs_fini(world);
}

/** 4 bars play: every channel reads signal on its meter, the stinger plays on sfx and ducks
 * the music group, and a second run of 2 bars renders the same audio as the first. */
void Song_play(void) {
    // audio/song
    ecs_world_t *world = song_world();
    float peak[SONG_CHANNELS] = {0};
    float reduction = 0;
    ecs_entity_t duck = ecs_lookup(world, "music_duck");
    int32_t f, c, loud = 0, repeat = SONG_REPEAT_FRAMES * AUDIO_FRAME;
    uint64_t hash_l, hash_r;
    for (f = 0; f < SONG_FRAMES; f ++) {
        audio_run(world, 1);
        for (c = 0; c < SONG_CHANNELS; c ++) {
            ecs_entity_t e = ecs_lookup(world, song_channels[c]);
            const AudioMeter *m;
            test_assert(e != 0);
            m = ecs_get(world, e, AudioMeter);
            test_assert(m != NULL);
            if (m->peak_left > peak[c]) {
                peak[c] = m->peak_left;
            }

            if (m->peak_right > peak[c]) {
                peak[c] = m->peak_right;
            }
        }

        if (ecs_get(world, duck, AudioMeter)->reduction > reduction) {
            reduction = ecs_get(world, duck, AudioMeter)->reduction;
        }
    }

    for (c = 0; c < SONG_CHANNELS; c ++) {
        if (peak[c] < 0.01f) {
            printf("%s peaks at %f\n", song_channels[c], (double)peak[c]);
        }

        test_assert(peak[c] >= 0.01f);
    }

    test_assert(reduction > 1.0f);
    test_int(ecs_singleton_get(world, AudioStatus)->voices_refused, 0);
    test_int(audio_tap_count, SONG_FRAMES * AUDIO_FRAME);
    for (f = 0; f < audio_tap_count; f ++) {
        loud += fabsf(audio_tap_l[f]) > 0.09f;
        loud += fabsf(audio_tap_r[f]) > 0.09f;
    }

    test_assert(loud > 48000);
    hash_l = audio_hash(audio_tap_l, repeat);
    hash_r = audio_hash(audio_tap_r, repeat);
    ecs_fini(world);

    world = song_world();
    audio_run(world, SONG_REPEAT_FRAMES);
    test_int(audio_tap_count, repeat);
    test_assert(audio_hash(audio_tap_l, repeat) == hash_l);
    test_assert(audio_hash(audio_tap_r, repeat) == hash_r);
    ecs_fini(world);
}

/** The first sound of the guide plays its beep once on sfx. */
void Song_first_sound(void) {
    // audio/song
    ecs_world_t *world = audio_world();
    char *code = audio_read("test/assets/audio/first_sound.flecs");
    test_assert(ecs_script_run(world, "first_sound", code, NULL) == 0);
    ecs_os_free(code);
    audio_run(world, 30);
    test_assert(audio_peak(audio_tap_l, 0, audio_tap_count) > 0.3f);
    test_assert(audio_peak(audio_tap_l, AUDIO_FRAME * 25, audio_tap_count) < 0.001f);
    ecs_fini(world);
}
