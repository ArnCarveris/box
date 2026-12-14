/**
 * @file audio/commands/commands.h
 * @brief The commands of box.audio: the audio command, its subcommands such as audio.render,
 * audio.check and audio.plot, and the helpers they share.
 */

#ifndef BOX_AUDIO_COMMANDS_H
#define BOX_AUDIO_COMMANDS_H

#include <box.h>
#include "../../command/command.h"

/** Register the audio command that prints the status of the audio and its subcommands, such
 * as audio.volume, audio.capture and audio.plot.
 *
 * @param world The world
 */
void box_cmd_audio_init(
    ecs_world_t *world);

/** State of the renders of audio.render in a world */
typedef struct box_cmd_audio_render_state_t box_cmd_audio_render_state_t;

/** Register the system that advances the renders of audio.render.
 *
 * @param world The world
 * @return The state of the renders, owned by the system
 */
box_cmd_audio_render_state_t* box_cmd_audio_render_init(
    ecs_world_t *world);

/** Start audio.render: render a sound, an instrument, a bus stem or a section of the song on
 * its own, faster than real time, in an offline world, to a WAV resource that is filled once
 * the frames are in.
 *
 * @param world The world
 * @param state The state of the renders, from box_cmd_audio_render_init
 * @param subject song, or the path of a sound, an instrument or a bus
 * @param argc Number of options
 * @param options The key=value options
 * @param resource Receives the WAV resource, NULL in the browser
 * @return The name of the resource, or the file in the browser, which the caller frees, NULL
 * with an error logged when the subject cannot be rendered
 */
char* box_cmd_audio_render(
    ecs_world_t *world,
    box_cmd_audio_render_state_t *state,
    const char *subject,
    int32_t argc,
    const char **options,
    ecs_shell_resource_t *resource);

/** Receives the frames of the master of a render of the song, after the limiter, as they
 * render */
typedef void (*box_cmd_audio_probe_frames_t)(
    const float *left,
    const float *right,
    int32_t count,
    void *ctx);

/** Called after each frame of the offline world of a render of the song once the timeline
 * plays, with the beat at the start of the frames its meters measured, those of the frame
 * before; the module of the offline world holds its meters, its counters and its AudioStatus */
typedef void (*box_cmd_audio_probe_frame_t)(
    ecs_world_t *world,
    double beat,
    void *ctx);

/** What a render of the song hands to its caller instead of writing a file, for audio.check */
typedef struct box_cmd_audio_probe_t {
    box_cmd_audio_probe_frames_t frames; /**< Gets the frames of the master, may be NULL */
    box_cmd_audio_probe_frame_t frame;   /**< Gets the frames of the offline world, may be
                                          *   NULL */
    void *ctx;                           /**< Context of the callbacks */
} box_cmd_audio_probe_t;

/** Play a section of the song, or of the tracks of the scene, through once at once: the
 * offline world of audio.render, run to its end within the call, without a file. The section
 * may last up to 600 s.
 *
 * @param world The live world
 * @param argc Number of options
 * @param options The key=value options of audio.render song: bars or beats, solo, mute, tail
 * @param probe Gets the frames and the frames of the offline world
 * @param failed Receives, owned, why the offline world did not play, such as a sound file that
 * did not load; NULL when it played or the options are invalid
 * @return 0 on success, nonzero when the options are invalid, with an error logged, or with
 * failed set
 */
int box_cmd_audio_render_probe(
    ecs_world_t *world,
    int32_t argc,
    const char **options,
    const box_cmd_audio_probe_t *probe,
    char **failed);

/** Lint the loaded song, or the tracks of the scene: audio.check [static] [bars=a..b]. One
 * line per finding with its severity, check, place and a hint, and a summary line.
 *
 * @param world The world
 * @param argc Number of arguments
 * @param argv static and bars=a..b in any order
 * @return The text, which the caller frees, NULL with an error logged
 */
char* box_cmd_audio_check(
    ecs_world_t *world,
    int32_t argc,
    const char **argv);

/** Set or toggle the solo of a bus, or clear every solo with none, as a script writes
 * AudioBus.
 *
 * @param world The world
 * @param name The path of the bus, or none
 * @param state On, off or toggle
 * @return The text, which the caller frees, NULL with an error logged
 */
char* box_cmd_audio_solo(
    ecs_world_t *world,
    const char *name,
    box_cmd_switch_t state);

/** Set or toggle the mute of a bus, as a script writes AudioBus.
 *
 * @param world The world
 * @param name The path of the bus, master for the master bus
 * @param state On, off or toggle
 * @return The text, which the caller frees, NULL with an error logged
 */
char* box_cmd_audio_bus_mute(
    ecs_world_t *world,
    const char *name,
    box_cmd_switch_t state);

/** Bypass an effect, or stop bypassing it: add or remove Disabled.
 *
 * @param world The world
 * @param name The path of the effect entity
 * @param state On, off or toggle
 * @return The text, which the caller frees, NULL with an error logged, also for an entity
 * that is no effect
 */
char* box_cmd_audio_bypass(
    ecs_world_t *world,
    const char *name,
    box_cmd_switch_t state);

/** Find an entity that a command names: master for the master, else a path from the scope of
 * the session, else the name of an entity with the component.
 *
 * @param world The world
 * @param name The name
 * @param component The component the entity has, 0 for any entity found by path
 * @return The entity, 0 when there is none
 */
ecs_entity_t box_cmd_audio_find(
    ecs_world_t *world,
    const char *name,
    ecs_id_t component);

/** Parse a note: a name such as C4, F#3 or Bb2, with C4 at 60, or a MIDI number 0 to 127.
 *
 * @param name The note
 * @param pitch Receives the MIDI note number
 * @return Whether the note is valid
 */
bool box_cmd_audio_note_parse(
    const char *name,
    float *pitch);

/** Play one note of a sound or an instrument now on the live output, through the bus of the
 * instrument, and release it after a number of seconds.
 *
 * @param world The world
 * @param name The path of the sound or the instrument
 * @param note The note, as box_cmd_audio_note_parse
 * @param velocity Velocity 0 to 1
 * @param seconds Seconds the note lasts
 * @return The text, which the caller frees, NULL with an error logged
 */
char* box_cmd_audio_note(
    ecs_world_t *world,
    const char *name,
    const char *note,
    double velocity,
    double seconds);

/** Analyze a WAV for the audio.analyze action: loudness, peaks, bands, stereo, onsets, tail,
 * silence, clicks, discontinuities, pitch and, for a capture of a song, a table per bar.
 *
 * @param world The world
 * @param wav A resource of the session, else a WAV file
 * @param from First second of the span
 * @param to Last second of the span, negative for the end
 * @return The report, which the caller frees, NULL with an error logged
 */
char* box_cmd_audio_analyze(
    ecs_world_t *world,
    const char *wav,
    double from,
    double to);

/** Draw a PNG of a WAV for the audio.plot action: audio.plot <wav> [kind] [size=WxH]
 * [from=s] [to=s] [min_db=dB], a spectrogram, waveform, spectrum or loudness.
 *
 * @param world The world
 * @param argc Number of arguments
 * @param argv The WAV, then the kind and the options
 * @param resource Receives the PNG resource, NULL in the browser
 * @return The name of the PNG resource, the file in the browser, which the caller frees,
 * NULL on an error
 */
char* box_cmd_audio_plot(
    ecs_world_t *world,
    int32_t argc,
    const char **argv,
    ecs_shell_resource_t *resource);

struct box_audio_wav_t;

/** Lowest band level compared between two analyses, in dB against the total: a change of a
 * band below it does not matter to the mix */
#define BOX_CMD_AUDIO_BAND_FLOOR (-40.0f)

/** Load and decode a WAV for an action of the audio command: a resource of the session,
 * else a file as written, else a file found from the working directory or the executable.
 *
 * @param world The world
 * @param wav A resource of the session, else a WAV file
 * @param action The action for the errors, such as "analyze"
 * @param out Receives the frames, freed with box_audio_wav_fini
 * @return 0 on success, -1 with an error logged
 */
int box_cmd_audio_wav_decode(
    ecs_world_t *world,
    const char *wav,
    const char *action,
    struct box_audio_wav_t *out);

/** Round a value to a number of decimals so that it never prints as -0.
 *
 * @param value The value
 * @param decimals Decimals printed
 * @return The value, 0 when it prints as 0
 */
double box_cmd_audio_round(
    double value,
    int decimals);

/** Whether a level of an analysis is at its floor, silence.
 *
 * @param value The level in dB
 * @return Whether it is silence
 */
bool box_cmd_audio_silent(
    float value);

/** Append a level, -inf at the floor of the analysis.
 *
 * @param buf The output
 * @param value The level
 * @param decimals Decimals printed
 * @param unit The unit, such as "dBFS"
 */
void box_cmd_audio_level(
    ecs_strbuf_t *buf,
    float value,
    int decimals,
    const char *unit);

/** Find the band whose level against the total changed most from one analysis to another,
 * with both levels raised to BOX_CMD_AUDIO_BAND_FLOOR.
 *
 * @param from The band levels before, in dB against the total
 * @param to The band levels after
 * @param change Receives the change of the band, to - from
 * @return The band
 */
int32_t box_cmd_audio_band_change(
    const float *from,
    const float *to,
    float *change);

/** Compare two WAVs for the audio.diff action: bit identity, length, loudness, true peak,
 * bands, stereo, the null test residual after alignment, its loudest spans and the bars that
 * differ most.
 *
 * @param world The world
 * @param a The first WAV, a resource of the session or a file
 * @param b The second WAV, a resource of the session or a file
 * @param from First second of the span
 * @param to Last second of the span, negative for the end
 * @return The report, which the caller frees, NULL with an error logged
 */
char* box_cmd_audio_diff(
    ecs_world_t *world,
    const char *a,
    const char *b,
    double from,
    double to);

/** Print the notes of a track per bar, or as a text piano roll: audio.notes <track>
 * [bars=a..b] [roll].
 *
 * @param world The world
 * @param argc Number of arguments
 * @param argv The track, then bars=a..b and roll in any order
 * @return The text, which the caller frees, NULL with an error logged
 */
char* box_cmd_audio_notes(
    ecs_world_t *world,
    int32_t argc,
    const char **argv);

/** Append the kind and the parameters of an effect, as the audio command prints an insert slot.
 *
 * @param world The world
 * @param buf The output
 * @param e The effect entity
 * @return Whether the entity has an effect the command knows
 */
bool box_cmd_audio_effect_params(
    ecs_world_t *world,
    ecs_strbuf_t *buf,
    ecs_entity_t e);

/** Measure the levels of buses over a span of the live output: audio.meter [bus...]
 * [seconds|bars=a..b] starts a measurement, audio.meter without arguments prints its progress
 * and, once it is measured, the table of the buses, their effects and the headroom.
 *
 * @param world The world
 * @param argc Number of arguments
 * @param argv The buses, none for every bus and the master, the seconds and bars=a..b
 * @return The text, which the caller frees, NULL with an error logged
 */
char* box_cmd_audio_meter_span(
    ecs_world_t *world,
    int32_t argc,
    const char **argv);

/** Print the chords of a section per beat or per bar, its key, the key of the song and the
 * notes outside the key: audio.chords [track...] [bars=a..b].
 *
 * @param world The world
 * @param argc Number of arguments
 * @param argv The tracks, none for every track, and bars=a..b
 * @return The text, which the caller frees, NULL with an error logged
 */
char* box_cmd_audio_chords(
    ecs_world_t *world,
    int32_t argc,
    const char **argv);

#endif
