/**
 * @file audio/voices.h
 * @brief The voice table of box.audio: one record per voice handle that the module still
 * tracks, the voices of the sources, the plays the timeline scheduled ahead and the notes and
 * audio clip voices of the sequencer, tagged with what plays them and what is left to track.
 */

#ifndef BOX_AUDIO_VOICES_H
#define BOX_AUDIO_VOICES_H

#include <box.h>

/** What plays a voice */
typedef enum box_audio_voice_kind_t {
    BOX_AUDIO_VOICE_SOURCE = 1, /**< The voice of an AudioSource */
    BOX_AUDIO_VOICE_PLAY = 2,   /**< A click of the metronome the timeline scheduled ahead */
    BOX_AUDIO_VOICE_NOTE = 3,   /**< A note the sequencer scheduled */
    BOX_AUDIO_VOICE_CLIP = 4    /**< A voice of an audio clip the sequencer scheduled */
} box_audio_voice_kind_t;

/** What the module still tracks of a voice, the table forgets a voice with none */
typedef enum box_audio_voice_flag_t {
    BOX_AUDIO_VOICE_PLAYING = 1,   /**< A source plays it */
    BOX_AUDIO_VOICE_SCHEDULED = 2, /**< It may not have started, a stop or a seek cancels it */
    BOX_AUDIO_VOICE_SOUNDING = 4,  /**< A gated note before its release passed, a voice of an
                                    *   audio clip before its stop passed */
    BOX_AUDIO_VOICE_EXPRESSED = 8  /**< Ramps of its expression were sent ahead */
} box_audio_voice_flag_t;

/** Flags of the voice table */
#define BOX_AUDIO_VOICE_FLAGS (4)

/** A voice handle that the module tracks */
typedef struct box_audio_voice_t {
    uint32_t handle;        /**< Voice handle */
    uint8_t kind;           /**< box_audio_voice_kind_t */
    uint8_t flags;          /**< box_audio_voice_flag_t bits, never 0 */
    uint64_t start;         /**< Frame it starts at, 0 for now */
    uint64_t ended;         /**< Frame of the RELEASE of a note or the STOP of a clip voice
                             *   sent, 0 while none was sent */
    uint64_t sound_end;     /**< Frame at which the sound of a clip voice ends */
    uint64_t last;          /**< Frame of the last ramp of its expression sent */
    double end;             /**< Beat at which a note releases or a clip voice stops */
    float fade;             /**< Seconds of the fade of the release of a sampler note */
    float pitch;            /**< MIDI note number of a note, the transpose included */
    ecs_entity_t entity;    /**< The source, or the track of a note or a clip voice */
    ecs_entity_t placement; /**< The placement of a note or a clip voice */
} box_audio_voice_t;

/** The voice table */
typedef struct box_audio_voices_t {
    ecs_vec_t records;      /**< box_audio_voice_t, in no order */
    ecs_map_t index;        /**< Voice handle to its index in records */
    int32_t counts[BOX_AUDIO_VOICE_FLAGS]; /**< Records with each flag */
} box_audio_voices_t;

/** Initialize a voice table.
 *
 * @param v The table
 */
void box_audio_voices_init(
    box_audio_voices_t *v);

/** Free a voice table.
 *
 * @param v The table
 */
void box_audio_voices_fini(
    box_audio_voices_t *v);

/** Forget every voice, as for a new output.
 *
 * @param v The table
 */
void box_audio_voices_clear(
    box_audio_voices_t *v);

/** Get the record of a handle.
 *
 * @param v The table
 * @param handle The handle
 * @return The record, NULL when the table does not track the handle; valid until a record is
 * added or removed
 */
box_audio_voice_t* box_audio_voices_get(
    box_audio_voices_t *v,
    uint32_t handle);

/** Track a handle with flags, a new record of the kind when the table does not track it yet.
 *
 * @param v The table
 * @param handle The handle
 * @param kind The box_audio_voice_kind_t of a new record
 * @param flags The box_audio_voice_flag_t bits to add
 * @return The record, valid until a record is added or removed
 */
box_audio_voice_t* box_audio_voices_add(
    box_audio_voices_t *v,
    uint32_t handle,
    box_audio_voice_kind_t kind,
    uint8_t flags);

/** Stop tracking flags of the record at an index, and forget it when it has none left: the
 * last record moves to the index, so a loop that removes goes from the last record down.
 *
 * @param v The table
 * @param index The index of the record
 * @param flags The box_audio_voice_flag_t bits to remove
 */
void box_audio_voices_unset_at(
    box_audio_voices_t *v,
    int32_t index,
    uint8_t flags);

/** Stop tracking flags of a handle, and forget it when it has none left.
 *
 * @param v The table
 * @param handle The handle, one the table does not track is ignored
 * @param flags The box_audio_voice_flag_t bits to remove
 */
void box_audio_voices_unset(
    box_audio_voices_t *v,
    uint32_t handle,
    uint8_t flags);

/** Count the records with a flag.
 *
 * @param v The table
 * @param flag One box_audio_voice_flag_t
 * @return The number of records with the flag
 */
int32_t box_audio_voices_count(
    const box_audio_voices_t *v,
    box_audio_voice_flag_t flag);

#endif
