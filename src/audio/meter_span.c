/**
 * @file audio/meter_span.c
 * @brief The levels of a bus over a span: the peak and the RMS of its meters, and the
 * loudness of BS.1770 from the K-weighted squares the core sums per bus, through a loudness
 * accumulator.
 */

#include "meter_span.h"
#include <math.h>
#include <string.h>

void box_audio_span_level_add(
    box_audio_span_level_t *l,
    const box_audio_meter_t *m,
    double sample_rate)
{
    if (!m->frames) {
        goto done;
    }

    if (!l->acc.hop) {
        box_audio_loudness_acc_init(&l->acc, 2, sample_rate > 0 ? (float)sample_rate : 48000.0f);
    }

    l->peak = m->peak_left > l->peak ? m->peak_left : l->peak;
    l->peak = m->peak_right > l->peak ? m->peak_right : l->peak;
    l->square += m->square_left + m->square_right;
    l->frames += (double)m->frames;
    l->loudness = l->loudness || m->loudness > 0;
    box_audio_loudness_acc_power(&l->acc, (double)m->loudness, (double)m->frames);

done:
    return;
}

void box_audio_span_level_get(
    const box_audio_span_level_t *l,
    box_audio_span_result_t *out)
{
    double mean = l->frames > 0 ? l->square / (2.0 * l->frames) : 0;
    box_audio_loudness_result_t r;
    memset(out, 0, sizeof(*out));
    out->peak = l->peak > 0 ? (float)(20.0 * log10((double)l->peak)) : BOX_AUDIO_ANALYZE_FLOOR;
    out->rms = mean > 0 ? (float)(10.0 * log10(mean)) : BOX_AUDIO_ANALYZE_FLOOR;
    out->peak = out->peak > BOX_AUDIO_ANALYZE_FLOOR ? out->peak : BOX_AUDIO_ANALYZE_FLOOR;
    out->rms = out->rms > BOX_AUDIO_ANALYZE_FLOOR ? out->rms : BOX_AUDIO_ANALYZE_FLOOR;
    out->loudness = l->loudness;
    out->integrated = BOX_AUDIO_ANALYZE_FLOOR;
    out->short_term_max = BOX_AUDIO_ANALYZE_FLOOR;
    if (l->acc.frames > 0) {
        box_audio_loudness_acc_get(&l->acc, &r);
        out->integrated = r.integrated;
        out->short_term_max = r.short_term_max;
    }
}

void box_audio_span_level_fini(
    box_audio_span_level_t *l)
{
    box_audio_loudness_acc_fini(&l->acc);
    memset(l, 0, sizeof(*l));
}

void box_audio_span_reduction_add(
    box_audio_span_reduction_t *r,
    float db,
    uint32_t frames)
{
    db = db > 0 && db < 1e30f ? db : 0;
    r->sum += (double)db * (double)frames;
    r->frames += (double)frames;
    r->max = db > r->max ? db : r->max;
}

float box_audio_span_reduction_mean(
    const box_audio_span_reduction_t *r)
{
    return r->frames > 0 ? (float)(r->sum / r->frames) : 0.0f;
}
