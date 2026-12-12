/**
 * @file audio/decode.c
 * @brief Decodes WAV and FLAC files into float frames with the decoders of miniaudio.
 *
 * miniaudio.c compiles the decoders with the device part (miniaudio_config.h). The web compiles
 * this file too, with -std=c11 (docs/audio.md).
 */

#include "module.h"
#include "../app/watch.h"
#include "miniaudio_config.h"
#include <stdio.h>

/** Frames read from the decoder at once */
#define BOX_AUDIO_DECODE_CHUNK (4096)

/** Channels of a file the decoder reads at most */
#define BOX_AUDIO_DECODE_CHANNELS (MA_MAX_CHANNELS)

/** Get the side a channel of a file mixes to when it has more than two.
 *
 * @param position The position of the channel
 * @return -1 for the left, 1 for the right, 0 for both, 2 for none (the LFE)
 */
static int8_t box_audio_side(
    ma_channel position)
{
    int8_t result = 0;
    switch (position) {
    case MA_CHANNEL_FRONT_LEFT:
    case MA_CHANNEL_BACK_LEFT:
    case MA_CHANNEL_SIDE_LEFT:
    case MA_CHANNEL_FRONT_LEFT_CENTER:
    case MA_CHANNEL_TOP_FRONT_LEFT:
    case MA_CHANNEL_TOP_BACK_LEFT:
        result = -1;
        break;
    case MA_CHANNEL_FRONT_RIGHT:
    case MA_CHANNEL_BACK_RIGHT:
    case MA_CHANNEL_SIDE_RIGHT:
    case MA_CHANNEL_FRONT_RIGHT_CENTER:
    case MA_CHANNEL_TOP_FRONT_RIGHT:
    case MA_CHANNEL_TOP_BACK_RIGHT:
        result = 1;
        break;
    case MA_CHANNEL_LFE:
        result = 2;
        break;
    default:
        break;
    }

    return result;
}

void box_audio_mix_down(
    const float *const *in,
    int32_t step,
    const int8_t *sides,
    int32_t channels,
    int64_t frames,
    float *out)
{
    int32_t c, left = 0, right = 0;
    int64_t i;
    for (c = 0; c < channels; c ++) {
        left += sides[c] <= 0;
        right += sides[c] == 0 || sides[c] == 1;
    }

    for (i = 0; i < frames; i ++) {
        float l = 0, r = 0;
        for (c = 0; c < channels; c ++) {
            float v = in[c][i * step];
            if (sides[c] <= 0) {
                l += v;
            }

            if (sides[c] == 0 || sides[c] == 1) {
                r += v;
            }
        }

        out[i * 2] = left ? l / (float)left : 0.0f;
        out[i * 2 + 1] = right ? r / (float)right : 0.0f;
    }
}

/** Decode a file of a supported format in memory.
 *
 * @param job The job, receives the frames or an error
 * @param bytes The file
 * @param size Bytes of the file
 */
static void box_audio_decode_memory(
    box_audio_sample_job_t *job,
    const uint8_t *bytes,
    int64_t size)
{
    ma_decoder_config config = ma_decoder_config_init(ma_format_f32, 0, 0);
    ma_channel map[BOX_AUDIO_DECODE_CHANNELS];
    ma_decoder decoder;
    ma_uint32 channels = 0, rate = 0;
    ma_format format;
    float *data = NULL;
    int64_t frames = 0, capacity = 0;
    config.encodingFormat = ma_encoding_format_unknown;
    if (ma_decoder_init_memory(bytes, (size_t)size, &config, &decoder) != MA_SUCCESS) {
        job->error = flecs_asprintf("cannot decode sound '%s': not a WAV or FLAC file",
            job->path);
        goto done;
    }

    if (ma_decoder_get_data_format(&decoder, &format, &channels, &rate, map,
        BOX_AUDIO_DECODE_CHANNELS) != MA_SUCCESS || !channels || !rate ||
        channels > BOX_AUDIO_DECODE_CHANNELS)
    {
        job->error = flecs_asprintf("cannot decode sound '%s': unsupported format", job->path);
        goto uninit;
    }

    for (;;) {
        ma_uint64 read = 0;
        if (frames + BOX_AUDIO_DECODE_CHUNK > capacity) {
            int64_t grown = capacity ? capacity * 2 : BOX_AUDIO_DECODE_CHUNK * 4;
            if (grown * channels * (int64_t)sizeof(float) > BOX_AUDIO_SAMPLE_MAX_BYTES) {
                job->error = flecs_asprintf("sound '%s' is longer than the %d MB of a sound",
                    job->path, BOX_AUDIO_SAMPLE_MAX_BYTES / (1024 * 1024));
                goto uninit;
            }

            float *next = ecs_os_realloc(data,
                (ecs_size_t)(grown * channels * (int64_t)sizeof(float)));
            if (!next) {
                job->error = flecs_asprintf("out of memory decoding sound '%s'", job->path);
                goto uninit;
            }

            data = next;
            capacity = grown;
        }

        ma_result res = ma_decoder_read_pcm_frames(&decoder, data + frames * channels,
            BOX_AUDIO_DECODE_CHUNK, &read);
        frames += (int64_t)read;
        if (res != MA_SUCCESS || read < BOX_AUDIO_DECODE_CHUNK) {
            break;
        }
    }

    if (frames <= 0) {
        job->error = flecs_asprintf("sound '%s' has no samples", job->path);
        goto uninit;
    }

    if (channels > 2) {
        const float *in[BOX_AUDIO_DECODE_CHANNELS];
        int8_t sides[BOX_AUDIO_DECODE_CHANNELS];
        ma_uint32 c;
        for (c = 0; c < channels; c ++) {
            in[c] = data + c;
            sides[c] = box_audio_side(map[c]);
        }

        box_audio_mix_down(in, (int32_t)channels, sides, (int32_t)channels, frames, data);
        job->source_channels = (int32_t)channels;
        channels = 2;
    } else {
        job->source_channels = (int32_t)channels;
    }

    job->data = ecs_os_realloc(data, (ecs_size_t)(frames * channels * (int64_t)sizeof(float)));
    job->data = job->data ? job->data : data;
    data = NULL;
    job->frames = (int32_t)frames;
    job->channels = (int32_t)channels;
    job->sample_rate = (float)rate;
uninit:
    ma_decoder_uninit(&decoder);
done:
    ecs_os_free(data);
}

void box_audio_decode(
    box_audio_sample_job_t *job)
{
    int64_t size = 0;
    char *file = job->path ? box_file_locate(job->path) : NULL;
    uint8_t *bytes = NULL;
    if (!file) {
        job->error = flecs_asprintf("cannot find sound file '%s'", job->path ? job->path : "");
        goto done;
    }

    bytes = box_file_read(file, BOX_AUDIO_SAMPLE_MAX_FILE, &size);
    if (!size) {
        job->error = flecs_asprintf("sound file '%s' is empty", job->path);
        goto done;
    }

    if (!bytes) {
        job->error = size > BOX_AUDIO_SAMPLE_MAX_FILE
            ? flecs_asprintf("sound file '%s' is larger than %d MB", job->path,
                BOX_AUDIO_SAMPLE_MAX_FILE / (1024 * 1024))
            : flecs_asprintf("cannot read sound file '%s'", job->path);
        goto done;
    }

    box_audio_decode_memory(job, bytes, size);
done:
    ecs_os_free(bytes);
    ecs_os_free(file);
}
