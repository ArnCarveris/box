/**
 * @file audio/host.h
 * @brief The main thread side of a transport: the frames of sounds and the events it keeps.
 */

#ifndef BOX_AUDIO_HOST_H
#define BOX_AUDIO_HOST_H

#include "transport.h"

/** Chunks of a stream the main thread holds for the core, oldest first */
#define BOX_AUDIO_HOST_CHUNKS (BOX_AUDIO_STREAM_CHUNKS * 2)

/** The chunks of a stream that the main thread holds for the core, in the order it sent them */
typedef struct box_audio_host_stream_t {
    uint32_t voice;                        /**< Voice the chunks were sent for */
    float *chunks[BOX_AUDIO_HOST_CHUNKS];  /**< A ring of the chunks */
    int32_t first;                         /**< Index of the oldest */
    int32_t count;                         /**< Chunks held */
    uint32_t freed;                        /**< Chunks of the voice freed as consumed */
} box_audio_host_stream_t;

/** What the main thread owns for a core that may run elsewhere */
typedef struct box_audio_host_t {
    box_audio_buffer_t *sounds[BOX_AUDIO_SOUND_MAX]; /**< Frames of the sounds, released on
                                          *   SOUND_FREE */
    box_audio_host_stream_t streams[BOX_AUDIO_STREAM_MAX]; /**< Chunks of the streams */
    int32_t chunks;                      /**< Chunks held by all streams */
    float *effects[BOX_AUDIO_EFFECT_MAX]; /**< Memory of the effect slots, freed at the end */
    int32_t effect_floats[BOX_AUDIO_EFFECT_MAX]; /**< Floats of the memory of each slot */
    float **retired;                     /**< Memory of effect slots that got larger memory,
                                          *   which the core may still use; freed at the end */
    int32_t retired_count;               /**< Memories in retired */
    box_audio_event_t *events;           /**< Events not read yet, a ring */
    int32_t event_first;                 /**< Oldest event */
    int32_t event_count;                 /**< Events kept */
    double clock;                        /**< Seconds of the frame deltas so far */
    int64_t rendered;                    /**< Frames the main thread rendered for the deltas */
} box_audio_host_t;

/** A capture of the frames a core renders, written on the thread that renders */
typedef struct box_audio_capture_t {
    float *data;     /**< Interleaved stereo frames, NULL when no capture records */
    int32_t frames;  /**< Frames to record */
    int32_t at;      /**< Frames recorded */
} box_audio_capture_t;

/** Weight of a new measurement in the smoothed load */
#define BOX_AUDIO_LOAD_SMOOTHING (0.1f)

/** Copy rendered frames into a capture, as far as it has room. Does not allocate.
 *
 * @param capture The capture
 * @param left Left channel
 * @param right Right channel
 * @param frames Number of frames
 * @return Whether the capture is complete
 */
bool box_audio_capture_write(
    box_audio_capture_t *capture,
    const float *left,
    const float *right,
    int32_t frames);

/** Smooth the load of a render: the seconds it took over the seconds it rendered.
 *
 * @param load The smoothed load so far
 * @param seconds Seconds the render took
 * @param frames Frames it rendered
 * @param sample_rate Frames per second
 * @return The new smoothed load
 */
float box_audio_load_update(
    float load,
    double seconds,
    int32_t frames,
    float sample_rate);

/** Allocate the event queue of a host.
 *
 * @param host The host, zeroed
 * @return 0 on success, nonzero when the allocation failed
 */
int box_audio_host_init(
    box_audio_host_t *host);

/** Free the sounds, the effect memory and the events of a host, once no core uses them.
 *
 * @param host The host
 */
void box_audio_host_fini(
    box_audio_host_t *host);

/** Take a reference to the frames of a sound that is not in use.
 *
 * @param host The host
 * @param id Id of the sound
 * @param buffer The frames
 * @param frames Number of frames
 * @param channels 1 or 2
 * @return Whether the host keeps the buffer, false when the sound is in use or invalid
 */
bool box_audio_host_sound(
    box_audio_host_t *host,
    uint32_t id,
    box_audio_buffer_t *buffer,
    int32_t frames,
    int32_t channels);

/** Allocate the cleared memory of an effect slot that has less than floats. Its old memory is
 * kept until the end, the core may still use it.
 *
 * @param host The host
 * @param slot Slot of the effect
 * @param floats Floats it needs
 * @return The memory, owned by the host, NULL when the slot has as much memory, is invalid or
 *     the allocation failed
 */
float* box_audio_host_effect(
    box_audio_host_t *host,
    uint32_t slot,
    int32_t floats);

/** Undo box_audio_host_effect after the memory could not go out: free it, the slot has none.
 *
 * @param host The host
 * @param slot Slot of the effect
 */
void box_audio_host_effect_drop(
    box_audio_host_t *host,
    uint32_t slot);

/** Release the frames of a sound.
 *
 * @param host The host
 * @param id Id of the sound
 */
void box_audio_host_sound_free(
    box_audio_host_t *host,
    uint32_t id);

/** Keep a chunk of a stream after the chunks sent before it, and own its frames. The chunks
 * of an earlier voice of the stream, which the core no longer reads, are freed.
 *
 * @param host The host
 * @param stream Index of the stream
 * @param voice Voice that reads the stream
 * @param data The frames, allocated with ecs_os_malloc
 * @param count Number of floats, frames times channels
 * @return Whether the host keeps the chunk, false when it holds too many or it is invalid
 */
bool box_audio_host_chunk(
    box_audio_host_t *host,
    uint32_t stream,
    uint32_t voice,
    float *data,
    int32_t count);

/** Give back the chunk that box_audio_host_chunk kept last, which the core refused; the
 * caller owns its frames again.
 *
 * @param host The host
 * @param stream Index of the stream
 */
void box_audio_host_chunk_drop(
    box_audio_host_t *host,
    uint32_t stream);

/** Free the chunks the core is done with by the status of their stream: the consumed ones while
 * the voice reads it, all of them once it closed.
 *
 * @param host The host
 * @param stream Index of the stream
 * @param status The status, read once from the side that renders
 */
void box_audio_host_stream_sync(
    box_audio_host_t *host,
    uint32_t stream,
    const box_audio_stream_status_t *status);

/** Take an event of the core: free the frames a SOUND_FREE or a refusal names and keep the
 * events the transport reports.
 *
 * @param host The host
 * @param event The event
 */
void box_audio_host_event(
    box_audio_host_t *host,
    const box_audio_event_t *event);

/** Take the kept events, oldest first.
 *
 * @param host The host
 * @param events Receives the events
 * @param max Room in events
 * @return Number of events written
 */
int32_t box_audio_host_read(
    box_audio_host_t *host,
    box_audio_event_t *events,
    int32_t max);

/** Advance the clock of the host by a frame delta.
 *
 * @param host The host
 * @param delta Seconds of the frame
 * @param sample_rate Frames per second
 * @return Frames to render for the delta, at most one second
 */
int32_t box_audio_host_frames(
    box_audio_host_t *host,
    float delta,
    float sample_rate);

#endif
