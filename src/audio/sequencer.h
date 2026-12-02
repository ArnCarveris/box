/**
 * @file audio/sequencer.h
 * @brief The sequencer of box.audio: instruments, tracks, clips and their placements, and the
 * notes they sound.
 */

#ifndef BOX_AUDIO_SEQUENCER_H
#define BOX_AUDIO_SEQUENCER_H

#include <box.h>
#include "output.h"

typedef struct box_audio_module_t box_audio_module_t;

/** Priority of the voices of a Track by default, above the one shots at 0 */
#define BOX_AUDIO_TRACK_PRIORITY (1)

/** What box.audio did with an Instrument */
typedef struct AudioInstrumentState {
    bool clamped;           /**< The warning of a pitch past the limits of the core was logged */
    uint64_t notes;         /**< Notes it played, for the random and alternate spread */
} AudioInstrumentState;

/** What box.audio did with a Track */
typedef struct AudioTrackState {
    bool warned;            /**< The warning of an instrument that cannot play was logged */
    bool audio_warned;      /**< The warning of an audio clip whose sound is not ready was
                             *   logged */
} AudioTrackState;

extern ECS_COMPONENT_DECLARE(AudioTrackState);
extern ECS_COMPONENT_DECLARE(AudioClipState);
extern ECS_COMPONENT_DECLARE(AudioInstrumentState);

/** Shortest pass of a looping placement in beats; a shorter clip loops at this length */
#define BOX_AUDIO_CLIP_LENGTH_MIN (1.0 / 64.0)

/** A note of a NoteClip in the order the sequencer plays them */
typedef struct box_audio_clip_note_t {
    float start;            /**< Its start */
    int32_t index;          /**< Its index in NoteClip.notes */
} box_audio_clip_note_t;

/** What the sequencer plays of a clip: the order of the notes of its NoteClip and the sound of
 * its AudioClip, built when one of them is set or removed */
typedef struct AudioClipState {
    double length;          /**< NoteClip.length, else AudioClip.length, else
                             *   AutomationClip.length, 0 when not finite or not positive */
    ecs_vec_t order;        /**< box_audio_clip_note_t, the notes of NoteClip with a finite
                             *   start of at least 0 and a finite pitch, by start, then index */
    ecs_entity_t sound;     /**< AudioClip.sound, 0 for a clip without AudioClip */
    double offset;          /**< AudioClip.offset in seconds, at least 0 */
    bool automation;        /**< It has an AutomationClip */
} AudioClipState;

/** What the clip of a placement plays */
typedef enum box_audio_placement_kind_t {
    BOX_AUDIO_PLACEMENT_NOTES = 1,      /**< Notes of a NoteClip */
    BOX_AUDIO_PLACEMENT_AUDIO = 2,      /**< The sound of an AudioClip */
    BOX_AUDIO_PLACEMENT_AUTOMATION = 4  /**< The curve of an AutomationClip */
} box_audio_placement_kind_t;

/** A placement in the index of the timeline, which the sequencer and the automation share */
typedef struct box_audio_placement_t {
    ecs_entity_t entity;    /**< The entity with ClipPlacement */
    ecs_entity_t track;     /**< Its parent with Track */
    ecs_entity_t clip;      /**< Its clip */
    double start;           /**< First beat on the timeline */
    double end;             /**< Beat after its last one */
    double reach;           /**< Largest end of this and the placements before it */
    double offset;          /**< Beats into the clip at which it starts, at least 0 */
    double length;          /**< Beats of a pass when it loops, 0 when it does not */
    double scanned;         /**< Beat of the timeline up to which its notes were picked,
                             *   -INFINITY when none since the last jump */
    double timing;          /**< Seconds a note start of its track moves at most either way */
    int32_t lane;           /**< Its automation lane, -1 for none */
    uint8_t kind;           /**< box_audio_placement_kind_t flags of its clip */
    bool on;                /**< Its track and it are not disabled */
} box_audio_placement_t;

/** A note that the sequencer scheduled and that has not ended */
typedef struct box_audio_sounding_t {
    uint32_t handle;        /**< Voice handle */
    uint32_t serial;        /**< Serial of the output it plays on */
    uint64_t start;         /**< Frame it starts at */
    uint64_t release;       /**< Frame of the RELEASE sent, 0 while none was sent */
    double end;             /**< Beat at which its release starts */
    float fade;             /**< Seconds of the fade of a sampler */
    float pitch;            /**< MIDI note number played, the transpose included */
    ecs_entity_t track;     /**< The track */
    ecs_entity_t placement; /**< The placement */
} box_audio_sounding_t;

/** A ramp of the expression of a note that the sequencer scheduled, which it sends once the
 * beat at which it starts falls in a window */
typedef struct box_audio_seq_ramp_t {
    uint32_t handle;        /**< Voice handle of the note */
    uint32_t serial;        /**< Serial of the output it plays on */
    uint32_t param;         /**< BOX_AUDIO_PARAM_BEND, _MOD or _PRESSURE */
    float value;            /**< Value at its end */
    double beat;            /**< Beat of the timeline at which it starts */
    double end;             /**< Beat at which it ends */
    uint64_t first;         /**< Frame of the start of the note, the earliest of the ramp */
    ecs_entity_t track;     /**< The track */
    ecs_entity_t placement; /**< The placement */
} box_audio_seq_ramp_t;

/** A note with expression whose ramps the sequencer sent ahead, which a stop, a seek or the
 * end of its placement cancels in the core */
typedef struct box_audio_seq_expressed_t {
    uint32_t handle;        /**< Voice handle of the note */
    uint32_t serial;        /**< Serial of the output it plays on */
    uint64_t last;          /**< Frame of the last ramp sent */
    ecs_entity_t track;     /**< The track */
    ecs_entity_t placement; /**< The placement */
} box_audio_seq_expressed_t;

/** A voice of an audio clip that the sequencer scheduled and that has not stopped */
typedef struct box_audio_clip_voice_t {
    uint32_t handle;        /**< Voice handle */
    uint32_t serial;        /**< Serial of the output it plays on */
    uint64_t start;         /**< Frame it starts at */
    uint64_t sound_end;     /**< Frame at which its sound ends */
    uint64_t stop;          /**< Frame of the STOP sent, 0 while none was sent */
    double end;             /**< Beat at which it stops: the end of its pass, of the placement
                             *   or loop_end */
    ecs_entity_t track;     /**< The track */
    ecs_entity_t placement; /**< The placement */
} box_audio_clip_voice_t;

/** Counters of the sequencer, for the tests */
typedef struct box_audio_sequencer_stats_t {
    int64_t notes;          /**< Notes scheduled */
    int64_t releases;       /**< RELEASE commands written */
    int64_t dropped;        /**< Notes dropped: an instrument that cannot play or a full batch */
    int64_t visits;         /**< Placements visited by the windows */
    int64_t rebuilds;       /**< Rebuilds of the index of the placements */
    int64_t clips;          /**< Rebuilds of the sorted notes of a clip */
    int64_t passes;         /**< Passes of audio clips started */
    int64_t seeks;          /**< Passes among them that started in the middle, with a
                             *   POSITION */
    int64_t stops;          /**< STOP commands of audio clip voices written */
    int64_t skipped;        /**< Passes of audio clips skipped: a sound that is not ready or a
                             *   full batch */
    int64_t ramps;          /**< VOICE_RAMP commands of the expression of notes written, the
                             *   initial values included */
    int64_t ramps_dropped;  /**< Ramps dropped before they were sent: a stop, a seek, a jump
                             *   or the end of their placement */
    int64_t ramp_cancels;   /**< CANCEL commands of the ramps of a voice written */
} box_audio_sequencer_stats_t;

/** The clips, tracks and placements of the timeline, in sequencer.c */
typedef struct box_audio_sequencer_t {
    ecs_query_t *placements; /**< ClipPlacement, disabled ones included, uncached */
    ecs_vec_t index;        /**< box_audio_placement_t, sorted by start */
    int32_t revision;       /**< Rebuilds of the index */
    ecs_vec_t scans;        /**< box_audio_placement_t, the index before a rebuild sorted by
                             *   entity, which carries scanned over */
    bool dirty;             /**< The index needs a rebuild */
    ecs_vec_t sounding;     /**< box_audio_sounding_t */
    ecs_vec_t voices;       /**< box_audio_clip_voice_t, the voices of audio clips */
    ecs_vec_t ramps;        /**< box_audio_seq_ramp_t, the ramps of the expression of notes
                             *   still to send */
    ecs_vec_t expressed;    /**< box_audio_seq_expressed_t, the notes whose ramps were sent */
    double expect;          /**< Beat the next segment starts at, NAN after a reset */
    box_audio_sequencer_stats_t stats; /**< Counters */
} box_audio_sequencer_t;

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

/** Seconds of the longest ramp of a curved span of the expression of a note */
#define BOX_AUDIO_EXPRESS_STEP (0.01)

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

#endif
