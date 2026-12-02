/**
 * @file audio/timeline.h
 * @brief The timeline of box.audio: the clock of the Transport, its anchors, segments and hooks,
 * the tempo map and the time signature.
 */

#ifndef BOX_AUDIO_TIMELINE_H
#define BOX_AUDIO_TIMELINE_H

#include <box.h>
#include "output.h"

typedef struct box_audio_module_t box_audio_module_t;

/** Hooks of the timeline at most */
#define BOX_AUDIO_TIMELINE_HOOKS 8

/** Why the timeline cancels what it scheduled ahead */
typedef enum box_audio_timeline_reset_t {
    BOX_AUDIO_TIMELINE_STOP = 1,    /**< The transport stopped */
    BOX_AUDIO_TIMELINE_SEEK = 2,    /**< The application wrote another position */
    BOX_AUDIO_TIMELINE_OUTPUT = 3   /**< A new output, whose core knows none of the handles */
} box_audio_timeline_reset_t;

/** A linear piece of the timeline: from its frame on, the beats advance at one tempo. The
 * timeline anchors one when it starts, on a seek, a new output, a tempo or loop change and at
 * every loop wrap */
typedef struct box_audio_anchor_t {
    uint64_t frame;         /**< Frame of the core clock the piece starts at */
    double beat;            /**< Beat at that frame */
    double frames_per_beat; /**< rate * 60 / tempo */
} box_audio_anchor_t;

/** A part of the lookahead window on one piece of the timeline. The window of a frame is a
 * list of them, split at a loop wrap and a change of tempo; consecutive segments and windows
 * follow each other without a gap or an overlap, in frames and in beats */
typedef struct box_audio_segment_t {
    double start;           /**< Beat at frame */
    double end;             /**< Beat at frame_end, loop_end for a segment that wraps */
    uint64_t frame;         /**< First frame of the segment */
    uint64_t frame_end;     /**< Frame after its last one */
    box_audio_anchor_t anchor; /**< The piece, which box_audio_anchor_frame maps its beats with */
} box_audio_segment_t;

/** Called every frame the transport plays with the segments of the window, after the
 * metronome; an event belongs to the segment whose beat range [start, end) holds it */
typedef void (*box_audio_timeline_window_t)(
    ecs_world_t *world,
    struct box_audio_module_t *state,
    const box_audio_segment_t *segments,
    int32_t count,
    void *ctx);

/** Called on a stop, a seek and a new output, after the module cancelled its plays */
typedef void (*box_audio_timeline_reset_cb_t)(
    ecs_world_t *world,
    struct box_audio_module_t *state,
    box_audio_timeline_reset_t why,
    void *ctx);

/** A user of the timeline, a later part of box.audio that schedules into its window */
typedef struct box_audio_timeline_hook_t {
    box_audio_timeline_window_t window;   /**< Gets the window, NULL for none */
    box_audio_timeline_reset_cb_t reset;  /**< Gets the stops, seeks and new outputs */
    void *ctx;              /**< Context of the callbacks */
} box_audio_timeline_hook_t;

/** A play the timeline scheduled ahead, which a stop or a seek cancels */
typedef struct box_audio_scheduled_t {
    uint32_t handle;        /**< Voice handle */
    uint64_t when;          /**< Frame it starts at */
} box_audio_scheduled_t;

/** Counters of the timeline, for the tests */
typedef struct box_audio_timeline_stats_t {
    int64_t clicks;         /**< Clicks of the metronome scheduled */
    int64_t accents;        /**< Accented clicks among them */
    int64_t cancels;        /**< Plays cancelled with a STOP */
    int64_t anchors;        /**< Anchors set, wraps included */
    int64_t beats;          /**< BEAT commands of the beat clock of the core written */
} box_audio_timeline_stats_t;

/** The timeline of the Transport singleton, in tempo.c */
typedef struct box_audio_timeline_t {
    bool playing;           /**< Whether it played in the last frame */
    double written;         /**< Position the module wrote last, a different one is a seek */
    float tempo;            /**< Tempo applied, clamped */
    bool loop;              /**< Loop applied */
    double loop_start;      /**< Loop start applied */
    double loop_end;        /**< Loop end applied */
    float rate;             /**< Frames per second of the output */
    uint64_t clock;         /**< Clock of the output in the last update */
    ecs_vec_t anchors;      /**< box_audio_anchor_t, oldest first: the one of the clock and
                             *   the later ones up to window_end */
    uint64_t window_end;    /**< Frame the next window starts at */
    ecs_vec_t segments;     /**< box_audio_segment_t, the window of the frame */
    ecs_vec_t scheduled;    /**< box_audio_scheduled_t, plays that may not have started */
    box_audio_timeline_hook_t hooks[BOX_AUDIO_TIMELINE_HOOKS]; /**< Users of the window */
    int32_t hook_count;     /**< Hooks in hooks */
    uint32_t click;         /**< Sound id of the click of the metronome, 0 before it is sent */
    bool beat_wanted;       /**< Something in the core reads its beat clock, which the timeline
                             *   keeps in step with BEAT commands; set each frame before the
                             *   update by the modulators and the effects that read it */
    bool beat_sent;         /**< The output has the beat clock, which the timeline keeps */
    box_audio_timeline_stats_t stats; /**< Counters */
} box_audio_timeline_t;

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

/** Forget the output that is gone: the hooks drop what they sent, a timeline that played
 * starts again on the next output from its position, and the click and the beat clock are
 * sent again.
 *
 * @param world The world
 * @param state The state
 */
void box_audio_timeline_forget(
    ecs_world_t *world,
    struct box_audio_module_t *state);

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

/** Shortest and longest lookahead in seconds */
#define BOX_AUDIO_LOOKAHEAD_MIN 0.05
#define BOX_AUDIO_LOOKAHEAD_MAX 0.5

/** Largest top and bottom of a time signature */
#define BOX_AUDIO_SIGNATURE_MAX 64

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
