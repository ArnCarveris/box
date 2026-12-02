/**
 * @file audio/transport.c
 * @brief The main thread side shared by the transports and the web transport.
 *
 * The core transport, with a device (native) or without (null), is in native.c, the only file
 * that includes miniaudio.
 */

#include "host.h"
#include "platform.h"
#include <flecs.h>
#include <math.h>
#include <string.h>

box_audio_buffer_t* box_audio_buffer_take(
    float *data,
    int32_t count)
{
    box_audio_buffer_t *result = data ? ecs_os_malloc_t(box_audio_buffer_t) : NULL;
    if (!result) {
        ecs_os_free(data);
        goto done;
    }

    result->data = data;
    result->count = count;
    result->refs = 1;
done:
    return result;
}

box_audio_buffer_t* box_audio_buffer_copy(
    const float *data,
    int32_t count)
{
    float *copy = NULL;
    if (!data || count <= 0) {
        goto done;
    }

    copy = ecs_os_malloc_n(float, count);
    if (copy) {
        memcpy(copy, data, (size_t)count * sizeof(float));
    }

done:
    return box_audio_buffer_take(copy, count);
}

box_audio_buffer_t* box_audio_buffer_keep(
    box_audio_buffer_t *buffer)
{
    buffer->refs ++;

    return buffer;
}

void box_audio_buffer_release(
    box_audio_buffer_t *buffer)
{
    if (buffer && !-- buffer->refs) {
        ecs_os_free(buffer->data);
        ecs_os_free(buffer);
    }
}

/** Free the oldest chunks of a stream.
 *
 * @param host The host
 * @param stream Index of the stream
 * @param count Number of chunks, at most the chunks held
 */
static void box_audio_host_chunks_free(
    box_audio_host_t *host,
    uint32_t stream,
    int32_t count)
{
    box_audio_host_stream_t *s = &host->streams[stream];
    int32_t i;
    for (i = 0; i < count && s->count; i ++) {
        ecs_os_free(s->chunks[s->first]);
        s->chunks[s->first] = NULL;
        s->first = (s->first + 1) % BOX_AUDIO_HOST_CHUNKS;
        s->count --;
        host->chunks --;
    }
}

bool box_audio_host_chunk(
    box_audio_host_t *host,
    uint32_t stream,
    uint32_t voice,
    float *data,
    int32_t count)
{
    box_audio_host_stream_t *s;
    bool result = false;
    if (stream >= BOX_AUDIO_STREAM_MAX || !data || count <= 0 ||
        count > BOX_AUDIO_STREAM_CHUNK * 2)
    {
        goto done;
    }

    s = &host->streams[stream];
    if (s->voice != voice) {
        box_audio_host_chunks_free(host, stream, s->count);
        s->voice = voice;
        s->freed = 0;
    }

    if (s->count >= BOX_AUDIO_HOST_CHUNKS) {
        goto done;
    }

    s->chunks[(s->first + s->count) % BOX_AUDIO_HOST_CHUNKS] = data;
    s->count ++;
    host->chunks ++;
    result = true;
done:
    return result;
}

void box_audio_host_chunk_drop(
    box_audio_host_t *host,
    uint32_t stream)
{
    box_audio_host_stream_t *s;
    int32_t at;
    if (stream >= BOX_AUDIO_STREAM_MAX || !host->streams[stream].count) {
        goto done;
    }

    s = &host->streams[stream];
    at = (s->first + s->count - 1) % BOX_AUDIO_HOST_CHUNKS;
    s->chunks[at] = NULL;
    s->count --;
    host->chunks --;
done:
    return;
}

void box_audio_host_stream_sync(
    box_audio_host_t *host,
    uint32_t stream,
    const box_audio_stream_status_t *status)
{
    box_audio_host_stream_t *s;
    if (stream >= BOX_AUDIO_STREAM_MAX) {
        goto done;
    }

    s = &host->streams[stream];
    if (!s->count || status->voice != s->voice) {
        goto done;
    }

    if (!status->open) {
        box_audio_host_chunks_free(host, stream, s->count);
        s->freed = 0;
    } else if (status->consumed > s->freed) {
        int32_t count = (int32_t)(status->consumed - s->freed);
        count = count < s->count ? count : s->count;
        box_audio_host_chunks_free(host, stream, count);
        s->freed += (uint32_t)count;
    }

done:
    return;
}

void box_audio_host_fini(
    box_audio_host_t *host)
{
    uint32_t i;
    for (i = 0; i < BOX_AUDIO_SOUND_MAX; i ++) {
        box_audio_host_sound_free(host, i);
    }

    for (i = 0; i < BOX_AUDIO_STREAM_MAX; i ++) {
        box_audio_host_chunks_free(host, i, host->streams[i].count);
    }

    for (i = 0; i < BOX_AUDIO_EFFECT_MAX; i ++) {
        ecs_os_free(host->effects[i]);
        host->effects[i] = NULL;
        host->effect_floats[i] = 0;
    }

    for (i = 0; i < (uint32_t)host->retired_count; i ++) {
        ecs_os_free(host->retired[i]);
    }

    ecs_os_free(host->retired);
    host->retired = NULL;
    host->retired_count = 0;
}

bool box_audio_host_sound(
    box_audio_host_t *host,
    uint32_t id,
    box_audio_buffer_t *buffer,
    int32_t frames,
    int32_t channels)
{
    bool result = false;
    if (id >= BOX_AUDIO_SOUND_MAX || host->sounds[id] || !buffer || frames <= 0 ||
        (channels != 1 && channels != 2) || frames > buffer->count / channels)
    {
        goto done;
    }

    host->sounds[id] = box_audio_buffer_keep(buffer);
    result = true;
done:
    return result;
}

float* box_audio_host_effect(
    box_audio_host_t *host,
    uint32_t slot,
    int32_t floats)
{
    float *result = NULL;
    if (slot >= BOX_AUDIO_EFFECT_MAX || floats <= 0 || host->effect_floats[slot] >= floats) {
        goto done;
    }

    if (host->effects[slot]) {
        float **retired = ecs_os_realloc_n(host->retired, float*, host->retired_count + 1);
        if (!retired) {
            goto done;
        }

        host->retired = retired;
    }

    result = ecs_os_calloc_n(float, floats);
    if (!result) {
        goto done;
    }

    if (host->effects[slot]) {
        host->retired[host->retired_count ++] = host->effects[slot];
    }

    host->effects[slot] = result;
    host->effect_floats[slot] = floats;
done:
    return result;
}

void box_audio_host_effect_drop(
    box_audio_host_t *host,
    uint32_t slot)
{
    if (slot < BOX_AUDIO_EFFECT_MAX) {
        ecs_os_free(host->effects[slot]);
        host->effects[slot] = NULL;
        host->effect_floats[slot] = 0;
    }
}

void box_audio_host_sound_free(
    box_audio_host_t *host,
    uint32_t id)
{
    if (id < BOX_AUDIO_SOUND_MAX && host->sounds[id]) {
        box_audio_buffer_release(host->sounds[id]);
        host->sounds[id] = NULL;
    }
}

int32_t box_audio_host_frames(
    box_audio_host_t *host,
    float delta,
    float sample_rate)
{
    int64_t target, result = 0;
    if (!(delta > 0) || !(sample_rate > 0)) {
        goto done;
    }

    host->clock += (double)delta;
    target = (int64_t)floor(host->clock * (double)sample_rate);
    result = target - host->rendered;
    if (result > (int64_t)sample_rate) {
        result = (int64_t)sample_rate;
    }

    host->rendered = target;
    if (result < 0) {
        result = 0;
    }

done:
    return (int32_t)result;
}

bool box_audio_capture_write(
    box_audio_capture_t *capture,
    const float *left,
    const float *right,
    int32_t frames)
{
    int32_t i, count;
    bool result = false;
    if (!capture->data) {
        goto done;
    }

    count = capture->frames - capture->at;
    count = frames < count ? frames : count;
    for (i = 0; i < count; i ++) {
        capture->data[(capture->at + i) * 2] = left[i];
        capture->data[(capture->at + i) * 2 + 1] = right[i];
    }

    capture->at += count;
    result = capture->at >= capture->frames;
done:
    return result;
}

float box_audio_load_update(
    float load,
    double seconds,
    int32_t frames,
    float sample_rate)
{
    float result = load;
    if (frames > 0 && sample_rate > 0 && seconds >= 0) {
        float now = (float)(seconds * (double)sample_rate / (double)frames);
        result = load + (now - load) * BOX_AUDIO_LOAD_SMOOTHING;
    }

    return result;
}

void box_audio_transport_free(
    box_audio_transport_t *t)
{
    if (t) {
        t->free(t);
    }
}

/* -- The web transport ------------------------------------------------------------------ */

#ifdef __EMSCRIPTEN__

#include <emscripten/emscripten.h>

/** Read the state of the audio of the page.
 *
 * @return A box_audio_state_t
 */
EM_JS(int, box_audio_web_state, (void), {
    var audio = Module.boxAudio;
    if (!audio) {
        return 2;
    }
    if (audio.failed) {
        return 5;
    }
    if (audio.hidden && audio.wasRunning) {
        return 7;
    }
    if (audio.ctx.state !== 'running') {
        return 6;
    }
    return audio.node ? 3 : 2;
});

/** Read the sample rate of the AudioContext of the page.
 *
 * @return Frames per second, 0 when the page has no audio
 */
EM_JS(float, box_audio_web_rate, (void), {
    var audio = Module.boxAudio;
    return audio && !audio.failed ? audio.ctx.sampleRate : 0;
});

/** Read the voices the worklet reported last.
 *
 * @return Number of voices
 */
EM_JS(int, box_audio_web_voices, (void), {
    var audio = Module.boxAudio;
    return audio && audio.voices ? audio.voices : 0;
});

/** Read the clock of the core of the worklet, extrapolated from the last report.
 *
 * @return Frames of the core clock, 0 when the page has no audio
 */
EM_JS(double, box_audio_web_clock, (void), {
    var audio = Module.boxAudio;
    return audio && audio.clock ? audio.clock() : 0;
});

/** Ask the worklet to record the frames of its next quanta.
 *
 * @param frames Frames to record
 * @return Whether the request was posted
 */
EM_JS(int, box_audio_web_capture_start, (int frames), {
    var audio = Module.boxAudio;
    if (!audio || audio.failed || audio.capturing) {
        return 0;
    }
    audio.capturing = true;
    audio.captured = null;
    audio.post({ type: 'capture', frames: frames });
    return 1;
});

/** Copy a capture the worklet completed into the heap of the main module.
 *
 * @param dst Receives frames * 2 floats
 * @param frames Frames of the capture
 * @return Whether a complete capture was copied
 */
EM_JS(int, box_audio_web_capture_take, (float *dst, int frames), {
    var audio = Module.boxAudio;
    var data = audio && audio.captured;
    if (!data || data.length !== frames * 2) {
        return 0;
    }
    HEAPF32.set(data, dst >> 2);
    audio.captured = null;
    audio.capturing = false;
    return 1;
});

/** Read the status of a stream the worklet reported last.
 *
 * @param stream Index of the stream
 * @param out Receives voice, open, ended, consumed, at, underruns and starved
 */
EM_JS(void, box_audio_web_stream_status, (int stream, int32_t *out), {
    var audio = Module.boxAudio;
    var s = audio && audio.streams && audio.streams[stream];
    var fields = ['voice', 'open', 'ended', 'consumed', 'at', 'underruns', 'starved'];
    for (var i = 0; i < fields.length; i++) {
        HEAP32[(out >> 2) + i] = s ? (s[fields[i]] | 0) : 0;
    }
});

/** Take the events the worklet reported since the last call.
 *
 * @param events Receives type, id and value per event
 * @param max Room in events, in events
 * @return Number of events written
 */
EM_JS(int, box_audio_web_events, (int32_t *events, int max), {
    var audio = Module.boxAudio;
    var queue = audio && audio.queue;
    var n = 0;
    if (!queue) {
        return 0;
    }
    while (n < max && queue.length) {
        var e = queue.shift();
        HEAP32[(events >> 2) + n * 3] = e.type;
        HEAP32[(events >> 2) + n * 3 + 1] = e.id;
        HEAP32[(events >> 2) + n * 3 + 2] = e.value;
        n++;
    }
    return n;
});

_Static_assert(sizeof(box_audio_meter_t) == 32, "the page writes meters of 32 bytes");

/** Take the meters the worklet posted since the last call, accumulated by the page.
 *
 * @param buses Receives BOX_AUDIO_BUS_MAX box_audio_meter_t of 32 bytes each
 * @param effects Receives BOX_AUDIO_EFFECT_MAX floats of reduction
 * @param bus_max BOX_AUDIO_BUS_MAX
 * @param effect_max BOX_AUDIO_EFFECT_MAX
 */
EM_JS(void, box_audio_web_meters, (box_audio_meter_t *buses, float *effects, int bus_max,
    int effect_max), {
    var audio = Module.boxAudio;
    var m = audio && audio.meters;
    for (var i = 0; i < bus_max; i++) {
        var w = (buses >> 2) + i * 8, d = (buses >> 3) + i * 4;
        HEAPF32[w] = m ? m.peaks[i * 2] : 0;
        HEAPF32[w + 1] = m ? m.peaks[i * 2 + 1] : 0;
        HEAPF64[d + 1] = m ? m.squares[i * 2] : 0;
        HEAPF64[d + 2] = m ? m.squares[i * 2 + 1] : 0;
        HEAPU32[w + 6] = m ? m.frames[i] : 0;
        HEAPF32[w + 7] = m ? m.loudness[i] : 0;
    }
    for (var k = 0; k < effect_max; k++) {
        HEAPF32[(effects >> 2) + k] = m ? m.reduction[k] : 0;
    }
    if (m) {
        m.peaks.fill(0);
        m.squares.fill(0);
        m.loudness.fill(0);
        m.frames.fill(0);
        m.reduction.fill(0);
    }
});

/** The web transport: the worklet renders, the main module waits for its captures */
typedef struct box_audio_webt_t {
    box_audio_transport_t base;  /**< The interface, first */
    int32_t capture;             /**< Frames of the capture that records, 0 for none */
    int32_t effects[BOX_AUDIO_EFFECT_MAX]; /**< Floats of memory asked for each effect slot */
} box_audio_webt_t;

/** Post a batch to the worklet.
 *
 * @param t The transport
 * @param data The bytes
 * @param size Number of bytes
 * @return Whether the batch was posted
 */
static bool box_audio_webt_commands(
    box_audio_transport_t *t,
    const void *data,
    int32_t size)
{
    (void)t;
    box_audio_web_apply(data, size);

    return data && size > 0;
}

/** Post a sound to the worklet, which replies whether its core took it.
 *
 * @param t The transport
 * @param id Id of the sound
 * @param buffer Frames, interleaved when stereo, copied
 * @param frames Number of frames
 * @param channels 1 or 2
 * @param sample_rate Frames per second of the sound
 * @return Whether the sound was posted
 */
static bool box_audio_webt_sound(
    box_audio_transport_t *t,
    uint32_t id,
    box_audio_buffer_t *buffer,
    int32_t frames,
    int32_t channels,
    float sample_rate)
{
    (void)t;
    bool result = buffer && frames > 0 && (channels == 1 || channels == 2) &&
        frames <= buffer->count / channels;
    if (result) {
        box_audio_web_sound(id, buffer->data, frames, channels, sample_rate);
    }

    return result;
}

/** Post a chunk of a stream to the worklet, which copies it into the heap of its core and frees
 * it there once the core consumed it; the frames are freed once posted.
 *
 * @param t The transport
 * @param stream Index of the stream
 * @param voice Voice that reads the stream
 * @param data Frames, interleaved when stereo
 * @param frames Number of frames
 * @param channels 1 or 2
 * @param last Whether the stream ends with it
 * @return Whether the chunk was posted
 */
static bool box_audio_webt_stream_chunk(
    box_audio_transport_t *t,
    uint32_t stream,
    uint32_t voice,
    float *data,
    int32_t frames,
    int32_t channels,
    bool last)
{
    (void)t;
    (void)voice;
    bool result = data && frames > 0 && frames <= BOX_AUDIO_STREAM_CHUNK &&
        (channels == 1 || channels == 2) && stream < BOX_AUDIO_STREAM_MAX;
    if (result) {
        box_audio_web_chunk(stream, data, frames, channels, last);
        ecs_os_free(data);
    }

    return result;
}

/** Ask the worklet to allocate the memory of an effect slot in the heap of its core.
 *
 * @param t The transport
 * @param slot Slot of the effect
 * @param floats Floats it needs
 * @return Whether the request was posted
 */
static bool box_audio_webt_effect_memory(
    box_audio_transport_t *t,
    uint32_t slot,
    int32_t floats)
{
    box_audio_webt_t *w = (box_audio_webt_t*)t;
    bool result = slot < BOX_AUDIO_EFFECT_MAX && floats > 0;
    if (result && w->effects[slot] < floats) {
        box_audio_web_effect(slot, floats);
        w->effects[slot] = floats;
    }

    return result;
}

/** Report the status of a stream the worklet posted last; the worklet frees its chunks.
 *
 * @param t The transport
 * @param stream Index of the stream
 * @param status Receives the status
 */
static void box_audio_webt_stream_status(
    box_audio_transport_t *t,
    uint32_t stream,
    box_audio_stream_status_t *status)
{
    (void)t;
    box_audio_web_stream_status((int)stream, (int32_t*)status);
}

/** Take the events the worklet reported.
 *
 * @param t The transport
 * @param events Receives the events
 * @param max Room in events
 * @return Number of events written
 */
static int32_t box_audio_webt_read_events(
    box_audio_transport_t *t,
    box_audio_event_t *events,
    int32_t max)
{
    (void)t;

    return max > 0 ? box_audio_web_events((int32_t*)events, max) : 0;
}

/** Take the meters the worklet posted since the last call.
 *
 * @param t The transport
 * @param buses Receives BOX_AUDIO_BUS_MAX meters
 * @param effects Receives BOX_AUDIO_EFFECT_MAX meters
 */
static void box_audio_webt_meters(
    box_audio_transport_t *t,
    box_audio_meter_t *buses,
    box_audio_effect_meter_t *effects)
{
    (void)t;
    box_audio_web_meters(buses, (float*)effects, BOX_AUDIO_BUS_MAX, BOX_AUDIO_EFFECT_MAX);
}

/** Report the state of the audio of the page.
 *
 * @param t The transport
 * @return The state
 */
static box_audio_state_t box_audio_webt_state(
    box_audio_transport_t *t)
{
    (void)t;

    return (box_audio_state_t)box_audio_web_state();
}

/** Nothing per frame: the worklet renders on its own.
 *
 * @param t The transport
 * @param delta Seconds of the frame
 */
static void box_audio_webt_update(
    box_audio_transport_t *t,
    float delta)
{
    (void)t;
    (void)delta;
}

/** Free the transport; the audio of the page stays.
 *
 * @param t The transport
 */
static void box_audio_webt_free(
    box_audio_transport_t *t)
{
    ecs_os_free(t);
}

/** Report the voices the worklet reported last; the worklet does not measure its load.
 *
 * @param t The transport
 * @param stats Receives the stats
 */
static void box_audio_webt_stats(
    box_audio_transport_t *t,
    box_audio_transport_stats_t *stats)
{
    t->sample_rate = box_audio_web_rate();
    stats->voices = box_audio_web_voices();
    stats->load = 0;
}

/** Report the clock of the core of the worklet, as the page extrapolates it.
 *
 * @param t The transport
 * @return Frames of the core clock
 */
static uint64_t box_audio_webt_clock(
    box_audio_transport_t *t)
{
    double clock = box_audio_web_clock();
    (void)t;

    return clock > 0 ? (uint64_t)clock : 0;
}

/** Ask the worklet to record its next frames.
 *
 * @param t The transport
 * @param frames Frames to record
 * @return Whether the request was posted
 */
static bool box_audio_webt_capture(
    box_audio_transport_t *t,
    int32_t frames)
{
    box_audio_webt_t *w = (box_audio_webt_t*)t;
    bool result = false;
    if (!w->capture && frames > 0 && box_audio_web_capture_start(frames)) {
        w->capture = frames;
        result = true;
    }

    return result;
}

/** Take a capture the worklet completed.
 *
 * @param t The transport
 * @param frames Receives the number of frames
 * @return The frames, owned by the caller, NULL while the capture records
 */
static float* box_audio_webt_capture_take(
    box_audio_transport_t *t,
    int32_t *frames)
{
    box_audio_webt_t *w = (box_audio_webt_t*)t;
    float *result = NULL;
    if (!w->capture) {
        goto done;
    }

    result = ecs_os_malloc_n(float, w->capture * 2);
    if (result && box_audio_web_capture_take(result, w->capture)) {
        *frames = w->capture;
        w->capture = 0;
    } else {
        ecs_os_free(result);
        result = NULL;
    }

done:
    return result;
}

box_audio_transport_t* box_audio_transport_web_new(void)
{
    box_audio_webt_t *w = ecs_os_calloc_t(box_audio_webt_t);
    box_audio_transport_t *result = NULL;
    box_audio_web_start();
    if (w) {
        w->base = (box_audio_transport_t){
            .kind = BOX_AUDIO_TRANSPORT_WEB,
            .commands = box_audio_webt_commands,
            .sound = box_audio_webt_sound,
            .stream_chunk = box_audio_webt_stream_chunk,
            .stream_status = box_audio_webt_stream_status,
            .effect_memory = box_audio_webt_effect_memory,
            .read_events = box_audio_webt_read_events,
            .meters = box_audio_webt_meters,
            .state = box_audio_webt_state,
            .update = box_audio_webt_update,
            .free = box_audio_webt_free,
            .stats = box_audio_webt_stats,
            .clock = box_audio_webt_clock,
            .capture = box_audio_webt_capture,
            .capture_take = box_audio_webt_capture_take
        };
        result = &w->base;
    }

    return result;
}

#else

box_audio_transport_t* box_audio_transport_web_new(void)
{
    return NULL;
}

#endif
