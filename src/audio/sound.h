/**
 * @file audio/sound.h
 * @brief Sounds of box.audio: sound files and ids, decoding, music streams, voices, plays, one
 * shots and emitters.
 */

#ifndef BOX_AUDIO_SOUND_H
#define BOX_AUDIO_SOUND_H

#include <box.h>
#include "output.h"
#include "analyze.h"

typedef struct box_audio_module_t box_audio_module_t;

/** One shot voices the module keeps track of at most, the oldest are forgotten beyond this */
#define BOX_AUDIO_ONESHOT_MAX (1024)

/** Priority of the voice of an AudioStream, the highest, so a play never steals the music */
#define BOX_AUDIO_STREAM_PRIORITY (255)

/** The sound id of a sound entity in the core of the current output */
typedef struct AudioSoundId {
    uint32_t id;      /**< Id of the sound in the core, 0 when not sent */
    uint32_t serial;  /**< Serial of the output it was sent to */
} AudioSoundId;

/** What box.audio sent for a source */
typedef struct AudioVoice {
    uint32_t handle;        /**< Voice handle, 0 when the source has no voice */
    uint32_t serial;        /**< Serial of the output the voice plays on */
    uint32_t sound;         /**< Sound id the voice plays */
    bool loop;              /**< Whether the voice loops */
    float volume;           /**< Volume sent, 0 for a Disabled source */
    float pan;              /**< Pan sent */
    float cutoff;           /**< Cutoff of the distance filter sent, 0 open */
    float pitch;            /**< Pitch sent */
    uint8_t bus;            /**< Bus index sent */
    bool parked;            /**< A looping spatial source out of range: no voice, its time
                             *   runs on from origin */
    double origin;          /**< Module time at which the sound was at its start, at pitch */
} AudioVoice;

/** The timer and counters of an AudioEmitter */
typedef struct AudioEmitterState {
    uint64_t next;          /**< Frame of the core clock of the next play */
    uint32_t serial;        /**< Serial of the output the timer and active belong to */
    bool running;           /**< The timer runs: the emitter was enabled and playing in the
                             *   last frame */
    uint32_t restarts;      /**< Starts of the timer, which seed its first interval */
    int64_t count;          /**< Plays that were due, played or skipped, which seed the next */
    int64_t plays;          /**< Plays that were sent */
    int64_t skipped;        /**< Plays that were due and skipped: out of range, over
                             *   max_active, a sound that is not ready, too late */
    int32_t active;         /**< Plays sent that did not end */
} AudioEmitterState;

extern ECS_COMPONENT_DECLARE(AudioEmitterState);
extern ECS_COMPONENT_DECLARE(AudioSoundId);
extern ECS_COMPONENT_DECLARE(AudioVoice);

/** Largest sound file read, in bytes */
#define BOX_AUDIO_SAMPLE_MAX_FILE (256 * 1024 * 1024)

/** Largest decoded sound, in bytes of float frames */
#define BOX_AUDIO_SAMPLE_MAX_BYTES (512 * 1024 * 1024)

/** Seconds a headless frame waits at most for the sounds that decode */
#define BOX_AUDIO_SAMPLE_HEADLESS_WAIT (10.0)

/** One decoded copy of a sound file, shared by every SoundFile with the same path */
typedef struct box_audio_sample_t {
    uint64_t key;           /**< Serial of the sample, which its decode job finds it by */
    char *path;             /**< SoundFile.path as written */
    LoadState state;        /**< Progress of the decode */
    char *error;            /**< Why the decode failed, NULL unless it failed */
    box_audio_buffer_t *buffer; /**< Frames, interleaved when stereo, shared with the output,
                             *   NULL until ready */
    int32_t frames;         /**< Number of frames */
    int32_t channels;       /**< 1 or 2 */
    float sample_rate;      /**< Frames per second of the file */
    int32_t refs;           /**< Sound entities that use it */
    uint32_t id;            /**< Id of the sound in the core, 0 when not sent */
    uint32_t serial;        /**< Serial of the output it was sent to */
} box_audio_sample_t;

/** The decode of a sound file on the job system */
typedef struct box_audio_sample_job_t {
    uint64_t key;           /**< Key of the sample */
    char *path;             /**< The file as written */
    float *data;            /**< Decoded frames, NULL on failure */
    int32_t frames;         /**< Number of frames */
    int32_t channels;       /**< 1 or 2, after the mix down */
    int32_t source_channels;/**< Channels of the file */
    float sample_rate;      /**< Frames per second of the file */
    char *error;            /**< Why the decode failed */
} box_audio_sample_job_t;

/** The sample of a SoundFile entity */
typedef struct AudioSample {
    box_audio_sample_t *sample; /**< The shared sample, NULL before a SoundFile is set */
} AudioSample;

extern ECS_COMPONENT_DECLARE(AudioSample);

/** Seconds of music decoded ahead of what plays */
#define BOX_AUDIO_MUSIC_AHEAD (2.0)

/** Seconds decoded ahead below which a native stream decodes again; the web decodes every frame
 * it has less than BOX_AUDIO_MUSIC_AHEAD */
#define BOX_AUDIO_MUSIC_REFILL (1.5)

/** Seconds decoded before a stream starts, unless the file is shorter */
#define BOX_AUDIO_MUSIC_START (0.5)

/** Seconds the main thread of the web decodes at most per frame */
#define BOX_AUDIO_MUSIC_WEB_BUDGET (0.002)

/** Frames decoded at once, between two checks of the budget */
#define BOX_AUDIO_MUSIC_STEP (1024)

/** Largest music file read, in bytes */
#define BOX_AUDIO_MUSIC_MAX_FILE (256 * 1024 * 1024)

/** An open Ogg Vorbis file, in vorbis.c */
typedef struct box_audio_vorbis_t box_audio_vorbis_t;

/** The decoder of a stream and the chunk it fills. Owned by its stream, or by the job that
 * decodes while one runs */
typedef struct box_audio_music_decoder_t {
    box_audio_vorbis_t *vorbis; /**< The file */
    float *partial;         /**< The chunk being filled, NULL for none */
    int32_t filled;         /**< Frames in partial */
    int64_t partial_pos;    /**< Frame of the file partial starts at */
    bool ended;             /**< A stream that does not loop decoded its last frame */
} box_audio_music_decoder_t;

/** A decoded chunk of a stream */
typedef struct box_audio_music_chunk_t {
    float *data;            /**< Frames, interleaved when stereo; NULL once sent */
    int32_t frames;         /**< Number of frames */
    int64_t pos;            /**< Frame of the file it starts at */
    bool last;              /**< Whether the stream ends with it */
} box_audio_music_chunk_t;

/** A music stream: the file, its decoder, the chunks decoded and sent, and its voice */
typedef struct box_audio_music_t {
    uint64_t key;           /**< Serial of the stream, which its jobs find it by */
    ecs_entity_t entity;    /**< The entity, 0 once it retired after a change or a delete */
    char *path;             /**< AudioStream.path as written */
    AudioStreamState state; /**< What it does */
    char *error;            /**< Why it failed */
    box_audio_music_decoder_t *decoder; /**< NULL before the file opened and while a job runs */
    bool job;               /**< A decode job runs */
    int32_t generation;     /**< Changes when decoded chunks no longer fit, after a stop */
    int64_t seek;           /**< Frame the next job seeks to first, -1 for none */
    int32_t fetch;          /**< Fetch of the file on the web, 0 for none */
    int32_t frames;         /**< Frames of the file */
    int32_t channels;       /**< 1 or 2 */
    float sample_rate;      /**< Frames per second of the file */
    box_audio_music_chunk_t ready[BOX_AUDIO_STREAM_CHUNKS]; /**< Decoded, not sent, oldest
                                                              * first */
    int32_t ready_count;    /**< Chunks in ready */
    box_audio_music_chunk_t sent[BOX_AUDIO_STREAM_CHUNKS];  /**< Sent and not consumed, a
                                                              * ring */
    int32_t sent_first;     /**< Oldest of sent */
    int32_t sent_count;     /**< Chunks in sent */
    int32_t slot;           /**< Stream of the core it plays on, -1 for none */
    uint32_t voice;         /**< Handle of the voice, 0 for none */
    uint32_t serial;        /**< Serial of the output of the voice */
    uint32_t consumed;      /**< Consumed chunks seen in the status of the stream */
    int32_t at;             /**< Frames of the oldest sent chunk that played */
    int64_t position;       /**< Frame of the file that plays */
    bool stopping;          /**< A stop was sent, the stream waits for the core to close it */
    bool ended;             /**< It played to its end */
    float volume;           /**< Volume sent */
    uint8_t bus;            /**< Bus index sent */
    int32_t underruns;      /**< Underruns of the earlier voices of the stream */
    int32_t voice_underruns; /**< Underruns of the voice that plays */
    float decode_ms;        /**< Milliseconds of the last decode */
    float decode_max_ms;    /**< Largest decode_ms */
} box_audio_music_t;

/** The decode of a part of a stream on the job system */
typedef struct box_audio_music_job_t {
    uint64_t key;           /**< Key of the stream */
    int32_t generation;     /**< Generation of the stream at the submit */
    char *path;             /**< The file to open, NULL when the decoder is open */
    uint8_t *bytes;         /**< The file the web fetched, NULL to read path */
    int32_t size;           /**< Bytes of bytes */
    box_audio_music_decoder_t *decoder; /**< The decoder, NULL until the file opened */
    bool loop;              /**< Whether the end goes on with the start */
    int64_t seek;           /**< Frame to seek to first, -1 for none */
    int64_t want;           /**< Frames to decode at most */
    int32_t max_chunks;     /**< Chunks it may complete at most */
    double budget;          /**< Seconds it may take, 0 for no limit */
    box_audio_music_chunk_t chunks[BOX_AUDIO_STREAM_CHUNKS]; /**< Completed chunks */
    int32_t count;          /**< Chunks in chunks */
    double seconds;         /**< Seconds it took */
    char *error;            /**< Why the file did not open */
} box_audio_music_job_t;

/** The stream of an entity with AudioStream */
typedef struct AudioMusic {
    box_audio_music_t *music; /**< The stream, NULL when none plays for the entity */
    bool refused;           /**< The entity is a second stream, whose error was logged */
} AudioMusic;

extern ECS_COMPONENT_DECLARE(AudioMusic);

/** A voice of box_audio_play, kept until it ends so a deleted bus can reroute it */
typedef struct box_audio_oneshot_t {
    uint32_t handle;        /**< Voice handle */
    uint32_t sound;         /**< Sound id it plays, so a deleted sound fades it */
    uint8_t bus;            /**< Bus index */
    bool spatial;           /**< A play of box_audio_play_at */
    double position[3];     /**< World position of a spatial play */
    AudioSpatial distances; /**< Distances of a spatial play */
    float volume;           /**< Volume of the play, before the distance */
    float sent_volume;      /**< Volume sent */
    float sent_pan;         /**< Pan sent */
    float sent_cutoff;      /**< Cutoff of the distance filter sent, 0 open */
    bool legato;            /**< The mono voice of a legato synth sound */
    int32_t channel;        /**< SynthGlide.channel of a legato voice */
    ecs_entity_t emitter;   /**< AudioEmitter that played it, 0 for none */
    float pitch;            /**< Pitch ratio of the play */
    uint64_t when;          /**< Frame of the core clock it starts at, 0 for at once */
    uint64_t age;           /**< Stamp of when it was added, larger is newer */
} box_audio_oneshot_t;

/** A play of box_audio_play, sent with the next batch */
typedef struct box_audio_play_t {
    ecs_entity_t sound;     /**< The sound */
    float volume;           /**< The volume */
    bool spatial;           /**< A play of box_audio_play_at */
    double position[3];     /**< World position of a spatial play */
    AudioQuantize quantize; /**< Grid of a play of box_audio_play_quantized */
    float pitch;            /**< Pitch ratio, 0 for 1 */
    bool routed;            /**< The play has a bus of its own: output instead of the
                             *   AudioOutput of the sound */
    ecs_entity_t output;    /**< Bus of a routed play, 0 for the master */
    bool has_distances;     /**< distances apply instead of the AudioSpatial of the sound */
    AudioSpatial distances; /**< Distances of a spatial play that has them */
    ecs_entity_t emitter;   /**< AudioEmitter of the play, 0 for none */
} box_audio_play_t;

/** A note of box_audio_play_note, sent with the next batch */
typedef struct box_audio_note_t {
    ecs_entity_t instrument; /**< The instrument */
    float pitch;            /**< MIDI note number */
    float velocity;         /**< Velocity, 0..1 */
    float duration;         /**< Beats at the tempo of the Transport */
} box_audio_note_t;

/** Where a spatial source is heard from the listener */
typedef struct box_audio_place_t {
    float gain;             /**< Gain of the distance, 0 out of range */
    float pan;              /**< Pan, -1 left to 1 right */
    float cutoff;           /**< Cutoff of the distance filter in Hz, 0 open */
} box_audio_place_t;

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

/** Register the sound file components' observers and the headless wait of their decodes.
 *
 * @param world The world
 * @param state The state
 */
void box_audio_sample_init(
    ecs_world_t *world,
    box_audio_module_t *state);

/** Free the samples of the module and drop its reference to the decodes in flight.
 *
 * @param state The state
 */
void box_audio_sample_fini(
    box_audio_module_t *state);

/** Get the sample of a sound entity with a SoundFile.
 *
 * @param world The world
 * @param sound The sound entity
 * @return The sample, NULL when the entity has no SoundFile
 */
box_audio_sample_t* box_audio_sample_of(
    const ecs_world_t *world,
    ecs_entity_t sound);

/** Get the decoded frames of a sound file, for the tests.
 *
 * @param world The world
 * @param sound The sound entity
 * @param frames Receives the number of frames
 * @param channels Receives 1 or 2
 * @param sample_rate Receives the rate of the file
 * @return The frames, NULL while the sound is not ready
 */
const float* box_audio_sample_frames(
    const ecs_world_t *world,
    ecs_entity_t sound,
    int32_t *frames,
    int32_t *channels,
    float *sample_rate);

/** Count the decoded copies of sound files the module holds, loading or not.
 *
 * @param world The world
 * @return Number of samples
 */
int32_t box_audio_sample_count(
    const ecs_world_t *world);

/** Count the sound ids in use in the core of the current output.
 *
 * @param world The world
 * @return Number of sounds sent and not yet freed
 */
int32_t box_audio_module_sounds(
    const ecs_world_t *world);

/** Make room in the batch of the frame for one more command.
 *
 * @param state The state
 * @return Whether the batch has room
 */
bool box_audio_reserve(
    box_audio_module_t *state);

/** Pick a free sound id of the core, or log once that every id is taken. The caller marks
 * it in sound_used.
 *
 * @param state The state
 * @return The id, 0 when every id is taken
 */
uint32_t box_audio_sound_id(
    box_audio_module_t *state);

/** Write a command that sets a parameter of a voice into the batch of the frame, when the
 * batch has room.
 *
 * @param state The state
 * @param voice Handle of the voice
 * @param param The parameter
 * @param value The value
 */
void box_audio_voice_set(
    box_audio_module_t *state,
    uint32_t voice,
    box_audio_param_t param,
    float value);

/** Write a stop command into the batch of the frame, when the batch has room.
 *
 * @param state The state
 * @param voice Handle of the voice
 */
void box_audio_stop(
    box_audio_module_t *state,
    uint32_t voice);

/** Pick the handle of a new voice.
 *
 * @param state The state
 * @return The handle, never 0
 */
uint32_t box_audio_new_voice(
    box_audio_module_t *state);

/** Register the observers of AudioStream.
 *
 * @param world The world
 * @param state The state
 */
void box_audio_music_init(
    ecs_world_t *world,
    box_audio_module_t *state);

/** Free the streams of the module; the jobs in flight free what they hold.
 *
 * @param state The state
 */
void box_audio_music_fini(
    box_audio_module_t *state);

/** Forget the voices of the streams after the output changed; they start again from where
 * they were.
 *
 * @param state The state
 */
void box_audio_music_reset(
    box_audio_module_t *state);

/** Start, stop and update the voices of the streams, into the batch of the frame.
 *
 * @param world The world
 * @param state The state
 * @param t The transport, NULL for none
 * @param waiting Whether the page waits for a gesture
 */
void box_audio_music_update(
    ecs_world_t *world,
    box_audio_module_t *state,
    box_audio_transport_t *t,
    bool waiting);

/** After the batch went out: send the decoded chunks, submit decodes and write the status.
 *
 * @param world The world
 * @param state The state
 * @param t The transport, NULL for none
 */
void box_audio_music_send(
    ecs_world_t *world,
    box_audio_module_t *state,
    box_audio_transport_t *t);

/** Count the streams the module holds, retired ones that fade out included.
 *
 * @param world The world
 * @return Number of streams
 */
int32_t box_audio_music_count(
    const ecs_world_t *world);

/** Open an Ogg Vorbis file in memory, which the decoder takes.
 *
 * @param bytes The file, freed with ecs_os_free by the decoder, also on failure
 * @param size Bytes of the file
 * @param error Receives the error code of stb_vorbis on failure
 * @return The decoder, NULL when the bytes are no Ogg Vorbis stream
 */
box_audio_vorbis_t* box_audio_vorbis_open(
    uint8_t *bytes,
    int32_t size,
    int32_t *error);

/** Close a decoder and free its file.
 *
 * @param v The decoder, may be NULL
 */
void box_audio_vorbis_close(
    box_audio_vorbis_t *v);

/** Get the frames of the file of a decoder.
 *
 * @param v The decoder
 * @return Number of frames
 */
int32_t box_audio_vorbis_frames(
    const box_audio_vorbis_t *v);

/** Get the channels a decoder writes: 1 or 2, more mixed down to 2.
 *
 * @param v The decoder
 * @return Number of channels
 */
int32_t box_audio_vorbis_channels(
    const box_audio_vorbis_t *v);

/** Get the sample rate of the file of a decoder.
 *
 * @param v The decoder
 * @return Frames per second
 */
float box_audio_vorbis_rate(
    const box_audio_vorbis_t *v);

/** Get the frame of the file the next read starts at.
 *
 * @param v The decoder
 * @return The frame
 */
int64_t box_audio_vorbis_position(
    const box_audio_vorbis_t *v);

/** Seek a decoder to a frame of the file.
 *
 * @param v The decoder
 * @param frame The frame, wrapped into the file
 * @return Whether the seek succeeded
 */
bool box_audio_vorbis_seek(
    box_audio_vorbis_t *v,
    int64_t frame);

/** Decode frames with the pull API of stb_vorbis. A loop goes on with the first frame after the
 * last, without a gap.
 *
 * @param v The decoder
 * @param out Receives frames times channels floats, interleaved
 * @param frames Frames to decode
 * @param loop Whether the end goes on with the start
 * @return Frames decoded, fewer than frames only at the end of a file that does not loop
 */
int32_t box_audio_vorbis_read(
    box_audio_vorbis_t *v,
    float *out,
    int32_t frames,
    bool loop);

/** Mix frames of more than two channels down to stereo: each side is the mean of the channels
 * on it, a channel of both sides (a center) counts on both and the LFE on none. May write over
 * interleaved input, whose frames it reads before it writes them.
 *
 * @param in The first sample of each channel
 * @param step Floats from one sample of a channel to the next: the channels when interleaved
 * @param sides Side of each channel: -1 left, 1 right, 0 both, 2 none
 * @param channels Number of channels
 * @param frames Number of frames
 * @param out Receives interleaved stereo frames
 */
void box_audio_mix_down(
    const float *const *in,
    int32_t step,
    const int8_t *sides,
    int32_t channels,
    int64_t frames,
    float *out);

/** Decode the file of a job on a worker: WAV or FLAC to float frames, more than two channels
 * mixed down to stereo, at the sample rate of the file.
 *
 * @param job The job, receives the frames or an error naming the file
 */
void box_audio_decode(
    box_audio_sample_job_t *job);

/** Write a capture as a 16 bit stereo WAV file, through a temporary file and one rename.
 * A capture of a song gets a BOX_AUDIO_WAV_SONG_CHUNK after its data.
 *
 * @param path The file
 * @param data Interleaved stereo frames
 * @param frames Number of frames
 * @param sample_rate Frames per second
 * @param song The beat and tempo the capture started at, NULL when no song played
 * @return 0 on success
 */
int box_audio_wav_write(
    const char *path,
    const float *data,
    int32_t frames,
    int32_t sample_rate,
    const box_audio_wav_song_t *song);

#endif
