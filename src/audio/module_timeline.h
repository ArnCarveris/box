/**
 * @file audio/module_timeline.h
 * @brief Functions of box.audio for the timeline, plays, sidechains, instruments, emitters, the
 * sequencer and automation.
 */

#ifndef BOX_AUDIO_MODULE_TIMELINE_H
#define BOX_AUDIO_MODULE_TIMELINE_H

#include "module.h"

/** Set up the timeline of the module.
 *
 * @param state The state
 */
void box_audio_timeline_init(
    box_audio_module_t *state);

/** Free the timeline of the module.
 *
 * @param state The state
 */
void box_audio_timeline_fini(
    box_audio_module_t *state);

/** Once per frame, into the batch of the frame: follow the Transport (start, stop, seek,
 * tempo and loop changes), compute the lookahead window, schedule the metronome, call the
 * hooks and write the position from the clock.
 *
 * While a song swaps or loads the timeline stays stopped, whatever Transport.playing says.
 *
 * @param world The world
 * @param state The state
 * @param t The transport
 * @param waiting Whether the page waits for a gesture, which schedules nothing
 */
void box_audio_timeline_update(
    ecs_world_t *world,
    box_audio_module_t *state,
    box_audio_transport_t *t,
    bool waiting);

/** Largest beat of the position, the loop and a placement, so beats times frames per beat
 * stays well inside int64 and below 2^53, where doubles still count whole beats */
#define BOX_AUDIO_BEAT_MAX 2147483648.0

/** Beats two segments may differ by at their seam and still follow each other */
#define BOX_AUDIO_SEAM 1e-9

/** Get a beat of a component as a finite value in -2^31..2^31.
 *
 * @param beat The beat
 * @return The clamped beat, 0 when it is NaN
 */
double box_audio_beat_finite(
    double beat);

/** Check whether a segment jumps: it does not start where the one before ended.
 *
 * @param expect Beat the segment before ended at, NAN after a reset
 * @param start Beat the segment starts at
 * @return Whether it jumps
 */
bool box_audio_seam_jump(
    double expect,
    double start);

/** Get the beat of the timeline at which the first pass of a looping placement starts its
 * clip, at or before the start of the placement; pass k starts length * k later.
 *
 * @param start First beat of the placement
 * @param offset Beats into the clip at which the placement starts, at least 0
 * @param length Beats of a pass, more than 0
 * @return The beat
 */
double box_audio_pass_origin(
    double start,
    double offset,
    double length);

/** Add a user of the timeline.
 *
 * @param state The state
 * @param hook The callbacks, copied
 * @return Whether there was room, BOX_AUDIO_TIMELINE_HOOKS
 */
bool box_audio_timeline_hook(
    box_audio_module_t *state,
    const box_audio_timeline_hook_t *hook);

/** Get the lookahead window of the last frame.
 *
 * @param world The world
 * @param count Receives the number of segments
 * @return The segments, NULL when there are none
 */
const box_audio_segment_t* box_audio_timeline_window(
    const ecs_world_t *world,
    int32_t *count);

/** Get the frame of a beat on the line of a piece: anchor frame + round((beat - anchor beat)
 * * frames_per_beat).
 *
 * @param anchor The piece
 * @param beat The beat
 * @return The frame, negative before the clock started
 */
int64_t box_audio_anchor_frame(
    const box_audio_anchor_t *anchor,
    double beat);

/** Get the beat at a frame on the line of a piece.
 *
 * @param anchor The piece
 * @param frame The frame
 * @return The beat
 */
double box_audio_anchor_beat(
    const box_audio_anchor_t *anchor,
    uint64_t frame);

/** Convert a frame of the core clock to a beat of the timeline, through the pieces up to the
 * end of the window, loop wraps included; a later frame goes on along the last piece.
 *
 * @param world The world
 * @param frame The frame
 * @return The beat, the position while the transport is stopped
 */
double box_audio_timeline_beat(
    const ecs_world_t *world,
    uint64_t frame);

/** Get the beat and the tempo of a play at a frame, which synced synth LFOs lock to: through
 * the pieces of the timeline while the Transport plays, its position and tempo while it is
 * stopped, beat 0 at 120 bpm without one.
 *
 * @param world The world
 * @param state The state
 * @param when Frame of the play, 0 or a past one for the clock
 * @param beat Receives the beat, wrapped into 0..BOX_AUDIO_BEAT_WRAP
 * @param tempo Receives the beats per second
 */
void box_audio_timeline_grid(
    const ecs_world_t *world,
    const box_audio_module_t *state,
    uint64_t when,
    float *beat,
    float *tempo);

/** Convert a beat of the timeline to a frame of the core clock: the first piece that plays the
 * beat at or after the clock, else the first that played it, else the line of the last piece.
 *
 * @param world The world
 * @param beat The beat
 * @return The frame, -1 while the transport is stopped
 */
int64_t box_audio_timeline_frame(
    const ecs_world_t *world,
    double beat);

/** Send the plays of box_audio_play_quantized, after the timeline followed the Transport of
 * the frame, each with the frame of its boundary as its when, then clear the plays. The
 * timeline does not remember them, so a stop or a seek of the transport leaves them be.
 *
 * A play starts on the first beat or bar boundary at or after the clock, through the pieces of
 * the window and the loop wraps after it; a loop without a boundary starts it at its first
 * wrap. Without a transport, or a stopped one, it starts at once.
 *
 * @param world The world
 * @param state The state
 * @param waiting Whether the page waits for a gesture
 */
void box_audio_timeline_quantized(
    ecs_world_t *world,
    box_audio_module_t *state,
    bool waiting);

/** Send a play of box_audio_play, box_audio_play_at, box_audio_play_quantized or an
 * AudioEmitter as a one shot.
 *
 * @param world The world
 * @param state The state
 * @param play The play
 * @param waiting Whether the page waits for a gesture, which drops it
 * @param when Frame of its first sample, 0 for now; a later play does not glide a legato voice
 * @return The handle of the voice, 0 when the play was dropped: a sound that is not ready, a
 * gesture that is awaited, a spatial play beyond max_distance
 */
uint32_t box_audio_play_send(
    ecs_world_t *world,
    box_audio_module_t *state,
    const box_audio_play_t *play,
    bool waiting,
    uint64_t when);

/** Mark the order dirty when the sidechain of a Compressor, or the modulator of a Vocoder, in
 * an insert slot changed since the last compile. Costs nothing while no Compressor and no
 * Vocoder exists and none had a sidechain.
 *
 * @param world The world
 * @param state The state
 */
void box_audio_sidechains_check(
    ecs_world_t *world,
    box_audio_module_t *state);

/** Find the sidechains of the compressors and the modulators of the vocoders in the insert
 * slots, after the routes of the compile are known: an edge from each key to the bus it ducks
 * or vocodes, so the key runs first.
 *
 * A sidechain that would form a cycle, or that is the master, logs one error and keys on the own
 * input; so does such a modulator, or one that is the bus of its vocoder, and the vocoder passes
 * its input.
 *
 * @param world The world
 * @param state The state, with route_out and route_sends of this compile
 * @param keyed Receives the buses each bus index is the sidechain of, a bit each
 */
void box_audio_sidechains_compile(
    ecs_world_t *world,
    box_audio_module_t *state,
    uint64_t *keyed);

/** Get the bus index of a bus entity.
 *
 * @param world The world
 * @param state The state
 * @param bus The entity
 * @return The index, 0 when the entity is not a live bus with an index
 */
uint8_t box_audio_bus_of(
    const ecs_world_t *world,
    const box_audio_module_t *state,
    ecs_entity_t bus);

/** Get the bus index of the target of a modulator or a macro map: a bus or the master.
 *
 * @param world The world
 * @param state The state
 * @param bus The entity
 * @return The index, 0 for the master, -1 when the entity is no bus with an index
 */
int32_t box_audio_target_bus(
    const ecs_world_t *world,
    const box_audio_module_t *state,
    ecs_entity_t bus);

/** Get the sound id of a sound entity in the current output.
 *
 * @param world The world
 * @param state The state
 * @param sound The sound entity
 * @return The id, 0 when the output does not have the sound
 */
uint32_t box_audio_sound_of(
    ecs_world_t *world,
    const box_audio_module_t *state,
    ecs_entity_t sound);

/** Check whether the SoundFile of a sound still decodes.
 *
 * @param world The world
 * @param sound The sound entity
 * @return Whether its sample is loading
 */
bool box_audio_sound_loading(
    ecs_world_t *world,
    ecs_entity_t sound);

/** Get the bus a sound plays on by default: the bus of its AudioOutput.
 *
 * @param world The world
 * @param state The state
 * @param sound The sound entity
 * @return The bus index, 0 for the master
 */
uint8_t box_audio_sound_bus(
    ecs_world_t *world,
    const box_audio_module_t *state,
    ecs_entity_t sound);

/** Check whether a sound is a legato synth sound.
 *
 * @param world The world
 * @param sound The sound entity
 * @param channel Receives its SynthGlide.channel, may be NULL
 * @return Whether it has SynthSound and a SynthGlide with legato
 */
bool box_audio_legato_of(
    ecs_world_t *world,
    ecs_entity_t sound,
    int32_t *channel);

/** An Instrument resolved once for the notes it plays within a frame */
typedef struct box_audio_player_t {
    ecs_entity_t entity;    /**< The entity with Instrument */
    const Instrument *inst; /**< Its Instrument */
    AudioInstrumentState *state; /**< Its AudioInstrumentState, NULL for none */
    uint32_t sound;         /**< Id of its sound on the output, 0 when it is not ready */
    int32_t channel;        /**< SynthGlide.channel of a legato synth */
    bool synth;             /**< Its sound is a SynthSound */
    bool legato;            /**< Its sound is a synth with a SynthGlide with legato */
} box_audio_player_t;

/** Resolve an instrument for box_audio_player_note, in instrument.c.
 *
 * @param world The world
 * @param state The state
 * @param instrument The entity with Instrument
 * @param out Receives the resolved instrument
 * @return Whether it can play: it has an Instrument whose sound the output has
 */
bool box_audio_player_init(
    ecs_world_t *world,
    box_audio_module_t *state,
    ecs_entity_t instrument,
    box_audio_player_t *out);

/** Write a note of a resolved instrument, as box_audio_instrument_voice does.
 *
 * @param world The world
 * @param state The state
 * @param player The instrument, from box_audio_player_init
 * @param pitch MIDI note number, fractions for microtones
 * @param velocity Velocity, 0..1
 * @param gain Linear gain times the gain of the velocity
 * @param pan Pan of the voice, -1..1
 * @param start Frame of the core clock the note starts at
 * @param end Frame its release starts at, ignored without a gate or a release
 * @param bus Bus index of the voice
 * @param handle Handle of the voice, 0 to pick a new one
 * @param release Whether a gated note writes its RELEASE at end
 * @param priority Priority of the voice
 * @return The handle, 0 when the note did not go out
 */
uint32_t box_audio_player_note(
    ecs_world_t *world,
    box_audio_module_t *state,
    const box_audio_player_t *player,
    float pitch,
    float velocity,
    float gain,
    float pan,
    uint64_t start,
    uint64_t end,
    uint8_t bus,
    uint32_t handle,
    bool release,
    uint8_t priority);

/** Write a note of an Instrument, in instrument.c: the PLAY of its sound at the pitch ratio
 * 2^((pitch - root) / 12) and the gain velocity^velocity_curve times gain from the start
 * frame, and with a gate and release its RELEASE at the end frame. When release is false the
 * caller sends the RELEASE.
 *
 * A synth plays with BOX_AUDIO_PLAY_GATE when gated, a sampler with BOX_AUDIO_PLAY_ATTACK. A
 * note of a legato synth sound follows the voice of its channel with a LEGATO at the start
 * frame, which glides that voice on when it holds.
 *
 * A note of priority 0 is a one shot of the module, so a deleted bus reroutes it and its end is
 * read. The transport does not cancel it.
 *
 * @param world The world
 * @param state The state
 * @param instrument The entity with Instrument
 * @param pitch MIDI note number, fractions for microtones
 * @param velocity Velocity, 0..1
 * @param gain Linear gain times the gain of the velocity
 * @param pan Pan of the voice, -1..1
 * @param start Frame of the core clock the note starts at
 * @param end Frame its release starts at, ignored without a gate or a release
 * @param bus Bus index of the voice
 * @param handle Handle of the voice, 0 to pick a new one
 * @param release Whether a gated note writes its RELEASE at end
 * @param priority Priority of the voice, 0 for a one shot, the priority of a Track for its
 *     notes
 * @return The handle, 0 when the note did not go out: no instrument, a sound the output does
 *     not have or a full batch
 */
uint32_t box_audio_instrument_voice(
    ecs_world_t *world,
    box_audio_module_t *state,
    ecs_entity_t instrument,
    float pitch,
    float velocity,
    float gain,
    float pan,
    uint64_t start,
    uint64_t end,
    uint8_t bus,
    uint32_t handle,
    bool release,
    uint8_t priority);

/** Seconds between the plays of an AudioEmitter at least */
#define BOX_AUDIO_EMITTER_INTERVAL_MIN (0.01)

/** Seconds a native or web output schedules the plays of emitters ahead of the frame, so a
 * batch arrives before their frame */
#define BOX_AUDIO_EMITTER_LOOKAHEAD (0.05)

/** Seconds a play of an emitter may be late, after a stall of the frame, before it is skipped
 * instead of sent at once */
#define BOX_AUDIO_EMITTER_LATE_MAX (0.1)

/** Register the query of the emitters.
 *
 * @param world The world
 * @param state The state
 */
void box_audio_emitter_init(
    ecs_world_t *world,
    box_audio_module_t *state);

/** Send the plays of the emitters that fall before the end of the next frame, each at its
 * frame of the core clock. An emitter that is not due costs one comparison.
 *
 * @param world The world
 * @param state The state
 * @param t The transport
 * @param waiting Whether the page waits for a gesture
 * @param delta Seconds of the frame, which the output renders next
 */
void box_audio_emitters_update(
    ecs_world_t *world,
    box_audio_module_t *state,
    box_audio_transport_t *t,
    bool waiting,
    float delta);

/** Forget a one shot that ended or is no longer tracked: its emitter has one play fewer that
 * sounds.
 *
 * @param world The world
 * @param state The state
 * @param shot The one shot
 */
void box_audio_oneshot_forget(
    ecs_world_t *world,
    const box_audio_module_t *state,
    const box_audio_oneshot_t *shot);

/** Find the one shot of a voice.
 *
 * @param state The state
 * @param handle Handle of the voice
 * @return Index of the one shot in oneshots, -1 when it has none
 */
int32_t box_audio_oneshot_find(
    const box_audio_module_t *state,
    uint32_t handle);

/** Find the newest legato one shot of a channel.
 *
 * @param state The state
 * @param channel SynthGlide.channel
 * @return Index of the one shot in oneshots, -1 when it has none
 */
int32_t box_audio_oneshot_legato(
    const box_audio_module_t *state,
    int32_t channel);

/** Track a new one shot, forgetting the oldest one when BOX_AUDIO_ONESHOT_MAX are tracked.
 *
 * @param world The world
 * @param state The state
 * @param shot The one shot
 * @return The tracked one shot, valid until the next add or remove
 */
box_audio_oneshot_t* box_audio_oneshot_add(
    ecs_world_t *world,
    box_audio_module_t *state,
    const box_audio_oneshot_t *shot);

/** Put a one shot in the place of another, as the newest: the voice of a legato note that
 * takes over the held voice.
 *
 * @param state The state
 * @param index Index of the one shot it replaces
 * @param shot The one shot
 */
void box_audio_oneshot_replace(
    box_audio_module_t *state,
    int32_t index,
    const box_audio_oneshot_t *shot);

/** Forget a one shot and stop tracking it. The last one shot moves into its index, so a loop
 * that removes while it iterates goes from the last index down.
 *
 * @param world The world
 * @param state The state
 * @param index Index of the one shot
 */
void box_audio_oneshot_remove(
    ecs_world_t *world,
    box_audio_module_t *state,
    int32_t index);

/** Point of an emitter shape in the space of the emitter, from three uniform numbers in [0, 1):
 * uniform over the area of a disc and the volume of the other shapes.
 *
 * @param shape The shape
 * @param radius Radius of disc, sphere and hemisphere, its absolute value is used
 * @param extents Half size of the box, their absolute values are used
 * @param u Three uniform numbers
 * @param out Receives the point
 */
void box_audio_emitter_point(
    AudioEmitterShape shape,
    float radius,
    const vec3 extents,
    const double u[3],
    vec3 out);

/** Seconds of the longest ramp of a curved span of the expression of a note */
#define BOX_AUDIO_EXPRESS_STEP (0.01)

/** Give the curves of a note copies of their keys of its own, after a copy bit for bit.
 *
 * @param note The note
 */
void box_audio_note_dup(
    Note *note);

/** Free the keys of the curves of a note.
 *
 * @param note The note
 */
void box_audio_note_fini(
    Note *note);

/** Ticks of a beat of the time signature in a bar.beat.tick position */
#define BOX_AUDIO_POS_TICKS (480)

/** The time signature of the loaded song, else of the Transport */
typedef struct box_audio_signature_t {
    int32_t beats;          /**< Beats per bar, 1..64 */
    int32_t unit;           /**< Bottom of the time signature, 1..64 */
    double beat;            /**< Quarter notes of a beat */
    double bar;             /**< Quarter notes of a bar */
    float tempo;            /**< Quarter notes per minute */
    double length;          /**< Song.beats of the loaded song, 0 for none or unknown */
    bool song;              /**< A song is loaded */
} box_audio_signature_t;

/** How a position of a beat shows its ticks */
typedef enum box_audio_pos_ticks_t {
    BOX_AUDIO_POS_BEAT = 0,     /**< bar.beat */
    BOX_AUDIO_POS_TICK = 1,     /**< bar.beat.tick */
    BOX_AUDIO_POS_OFF_BEAT = 2  /**< bar.beat.tick when off the beat, else bar.beat */
} box_audio_pos_ticks_t;

/** Get the time signature of the loaded song, else of the Transport, else 4/4 at 120. A top
 * or bottom outside 1..64 is 4.
 *
 * @param world The world
 * @return The time signature
 */
box_audio_signature_t box_audio_signature_get(
    const ecs_world_t *world);

/** Get the bar of a beat of the timeline, from 1, the bar of its bar.beat.tick position.
 *
 * @param sig The time signature
 * @param beat Beats on the timeline
 * @return The bar
 */
int64_t box_audio_signature_bar(
    const box_audio_signature_t *sig,
    double beat);

/** Write the position of a beat of the timeline: bar.beat.tick from 1, with
 * BOX_AUDIO_POS_TICKS ticks per beat of the time signature.
 *
 * @param sig The time signature
 * @param beat Beats on the timeline
 * @param ticks How it shows the ticks
 * @param out Receives the text
 * @param size Size of out
 */
void box_audio_signature_pos(
    const box_audio_signature_t *sig,
    double beat,
    box_audio_pos_ticks_t ticks,
    char *out,
    size_t size);

/** A note of a NoteClip placed on the timeline */
typedef struct box_audio_placed_note_t {
    double start;           /**< Beats on the timeline */
    double end;             /**< Beats on the timeline, cut at the end of its pass */
    float pitch;            /**< MIDI note, with the transpose of the placement */
    float velocity;         /**< 0..1 */
    ecs_entity_t placement; /**< The entity with ClipPlacement */
    ecs_entity_t clip;      /**< Its clip */
    int32_t index;          /**< Index of the note in its clip */
} box_audio_placed_note_t;

/** Rebuild the index of the placements when a placement, a track or a clip changed: every
 * ClipPlacement on a child of a Track whose clip plays something, disabled ones included,
 * sorted by start, each with the largest end up to it and the beat up to which it was scanned
 * before the rebuild. The sequencer and the automation both read it, in sequencer.c.
 *
 * @param world The world
 * @param state The state
 * @return Whether the index was rebuilt
 */
bool box_audio_placements_update(
    ecs_world_t *world,
    box_audio_module_t *state);

/** Find the first placement of the index that may cover a beat or come after it.
 *
 * @param state The state
 * @param beat The beat
 * @return Index of the first placement whose reach is past the beat
 */
int32_t box_audio_placements_first(
    const box_audio_module_t *state,
    double beat);

/** Get the beats a placement covers: from its start for its duration, or with 0 for the
 * length of its clip minus its offset, as the sequencer plays it.
 *
 * @param p The placement
 * @param length Length of its clip, 0 when unknown
 * @param start Receives its first beat
 * @param end Receives the beat after its last one
 * @return Whether it covers a beat
 */
bool box_audio_placement_bounds(
    const ClipPlacement *p,
    double length,
    double *start,
    double *end);

/** Append the notes a placement of a NoteClip plays, every pass of a loop, by their programmed
 * beat, before swing and humanize.
 *
 * @param placement The entity with ClipPlacement
 * @param p Its placement
 * @param clip Its clip
 * @param out The notes, box_audio_placed_note_t
 * @param max Notes out holds at most
 */
void box_audio_placement_notes(
    ecs_entity_t placement,
    const ClipPlacement *p,
    const NoteClip *clip,
    ecs_vec_t *out,
    int32_t max);

/** Append the notes of every enabled placement of a NoteClip on a track, as
 * box_audio_placement_notes.
 *
 * @param world The world
 * @param track The track
 * @param out The notes, box_audio_placed_note_t
 * @param max Notes out holds at most
 */
void box_audio_track_notes(
    const ecs_world_t *world,
    ecs_entity_t track,
    ecs_vec_t *out,
    int32_t max);

/** Register the observers and the timeline hook of the clips and tracks.
 *
 * @param world The world
 * @param state The state
 */
void box_audio_sequencer_init(
    ecs_world_t *world,
    box_audio_module_t *state);

/** Free the clips and tracks of the module.
 *
 * @param state The state
 */
void box_audio_sequencer_fini(
    box_audio_module_t *state);

/** Register the observers and the timeline hook of the automation clips. After
 * box_audio_sequencer_init, whose query of the placements it shares.
 *
 * @param world The world
 * @param state The state
 */
void box_audio_automation_init(
    ecs_world_t *world,
    box_audio_module_t *state);

/** Free the automation lanes of the module.
 *
 * @param state The state
 */
void box_audio_automation_fini(
    box_audio_module_t *state);

/** Send the notes of box_audio_play_note, each at the clock of the output with its release
 * its duration later, on the bus of the AudioOutput of the instrument, else of its sound,
 * then clear them. Before a gesture and while the sound loads a note is dropped.
 *
 * @param world The world
 * @param state The state
 * @param waiting Whether the page waits for a gesture
 */
void box_audio_notes_send(
    ecs_world_t *world,
    box_audio_module_t *state,
    bool waiting);

/** Write a PLAY at a frame and remember its handle, so that a stop, a seek or a new output
 * cancels it while it has not started.
 *
 * @param state The state
 * @param sound Id of the sound
 * @param bus Bus of the voice
 * @param volume Volume
 * @param pitch Pitch ratio
 * @param when Frame of its first sample
 * @return The handle, 0 when the batch had no room
 */
uint32_t box_audio_timeline_play(
    box_audio_module_t *state,
    uint32_t sound,
    uint32_t bus,
    float volume,
    float pitch,
    uint64_t when);

#endif
