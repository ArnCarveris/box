/**
 * @file audio/core/pitch_shifter.c
 * @brief The pitch shifter kind of effect: a delay line pitch shifter per channel (shift.h),
 * the right channel detuned the other way by the stereo, its output fed back into its line.
 *
 * The lines live on the memory of the slot. The pitch ratios, the window, the feedback and the
 * mix move linearly frame by frame over BOX_AUDIO_PITCH_SHIFTER_RAMP, so a render is the same
 * whatever its sizes. Its params are a box_audio_pitch_shifter_params_t.
 *
 * The feedback is soft clipped (box_audio_shift_clip), so no setting makes it grow without
 * bound. The wet signal comes up to a window late and the dry signal is not delayed.
 */

#include "internal.h"

/** A wet signal whose channels sum to less than this, -140 dB, is silent */
#define BOX_AUDIO_PITCH_SHIFTER_SILENCE 1e-7f

/** Get the frames of the line of each channel at a sample rate.
 *
 * @param sample_rate Frames per second
 * @return Frames of a line
 */
static int32_t box_audio_pitch_shifter_length(
    float sample_rate)
{
    return box_audio_shift_length(
        (int32_t)(BOX_AUDIO_PITCH_SHIFTER_WINDOW_MAX * 0.001f * sample_rate) + 1);
}

int32_t box_audio_pitch_shifter_floats(
    float sample_rate)
{
    return box_audio_pitch_shifter_length(sample_rate) * 2;
}

/** Decode the params of an effect into the target of its pitch shifter.
 *
 * @param core The core
 * @param fx The effect
 */
static void box_audio_pitch_shifter_target(
    const box_audio_core_t *core,
    box_audio_effect_t *fx)
{
    box_audio_effect_decode(core, fx, BOX_AUDIO_EFFECT_PITCH_SHIFTER,
        (float*)&fx->data.pitch_shifter.target);
}

/** Get the pitch ratio of a channel at the target.
 *
 * @param ps The pitch shifter
 * @param channel 0 for left, 1 for right
 * @return The ratio
 */
static float box_audio_pitch_shifter_ratio(
    const box_audio_pitch_shifter_t *ps,
    int32_t channel)
{
    float cents = ps->target.cents;
    if (channel) {
        cents *= 1 - 2 * ps->target.stereo;
    }

    return (float)box_audio_exp2(
        ((double)ps->target.semitones * 100.0 + (double)cents) / 1200.0);
}

/** Set every ramp to the target at once.
 *
 * @param core The core
 * @param ps The pitch shifter
 */
static void box_audio_pitch_shifter_settle(
    const box_audio_core_t *core,
    box_audio_pitch_shifter_t *ps)
{
    box_audio_ramp_set(&ps->ratio[0], box_audio_pitch_shifter_ratio(ps, 0));
    box_audio_ramp_set(&ps->ratio[1], box_audio_pitch_shifter_ratio(ps, 1));
    box_audio_ramp_set(&ps->window, ps->target.window * 0.001f * core->sample_rate);
    box_audio_ramp_set(&ps->feedback, ps->target.feedback);
}

void box_audio_pitch_shifter_start(
    box_audio_core_t *core,
    box_audio_effect_t *fx)
{
    box_audio_pitch_shifter_t *ps = &fx->data.pitch_shifter;
    int32_t length = box_audio_pitch_shifter_length(core->sample_rate);
    box_audio_pitch_shifter_target(core, fx);
    box_audio_shift_init(&ps->shift[0], fx->memory, length);
    box_audio_shift_init(&ps->shift[1], fx->memory + length, length);
    ps->back[0] = 0;
    ps->back[1] = 0;
    ps->still = 0;
    box_audio_pitch_shifter_settle(core, ps);
}

void box_audio_pitch_shifter_command(
    box_audio_core_t *core,
    box_audio_effect_t *fx)
{
    box_audio_pitch_shifter_t *ps = &fx->data.pitch_shifter;
    int32_t ramp = (int32_t)(BOX_AUDIO_PITCH_SHIFTER_RAMP * core->sample_rate);
    box_audio_pitch_shifter_target(core, fx);
    if (fx->idle) {
        box_audio_pitch_shifter_settle(core, ps);
    } else {
        box_audio_ramp_to(&ps->ratio[0], box_audio_pitch_shifter_ratio(ps, 0), ramp);
        box_audio_ramp_to(&ps->ratio[1], box_audio_pitch_shifter_ratio(ps, 1), ramp);
        box_audio_ramp_to(&ps->window, ps->target.window * 0.001f * core->sample_rate, ramp);
        box_audio_ramp_to(&ps->feedback, ps->target.feedback, ramp);
    }
}

/** Run the pitch shifter over a block.
 *
 * @param ps The pitch shifter
 * @param l Left samples, the input and the output
 * @param r Right samples
 * @param frames Frames of the block
 * @return Frames at the end of the block in which the wet signal was silent
 */
static int32_t box_audio_pitch_shifter_block(
    box_audio_pitch_shifter_t *ps,
    float *l,
    float *r,
    int32_t frames)
{
    int32_t i, still = 0, run = box_audio_ramp_run(&ps->feedback, frames);
    run = box_audio_ramp_join(&ps->window, run, frames);
    run = box_audio_ramp_join(&ps->ratio[0], run, frames);
    run = box_audio_ramp_join(&ps->ratio[1], run, frames);
    for (i = 0; i < frames; i ++) {
        float fb = box_audio_ramp_at(&ps->feedback, i, run);
        double window = (double)box_audio_ramp_at(&ps->window, i, run);
        double rl = (double)box_audio_ramp_at(&ps->ratio[0], i, run);
        double rr = (double)box_audio_ramp_at(&ps->ratio[1], i, run);
        float wl = box_audio_shift_next(&ps->shift[0], l[i] + fb * ps->back[0], rl,
            window);
        float wr = box_audio_shift_next(&ps->shift[1], r[i] + fb * ps->back[1], rr,
            window);
        float sum = (wl < 0 ? -wl : wl) + (wr < 0 ? -wr : wr);
        ps->back[0] = box_audio_clean(box_audio_shift_clip(wl));
        ps->back[1] = box_audio_clean(box_audio_shift_clip(wr));
        still = sum < BOX_AUDIO_PITCH_SHIFTER_SILENCE ? still + 1 : 0;
        l[i] = wl;
        r[i] = wr;
    }

    return still;
}

void box_audio_pitch_shifter_render(
    box_audio_core_t *core,
    box_audio_effect_t *fx,
    float *l,
    float *r,
    int32_t frames)
{
    box_audio_pitch_shifter_t *ps = &fx->data.pitch_shifter;
    int32_t still = box_audio_pitch_shifter_block(ps, l, r, frames);
    (void)core;
    ps->still = still < frames ? still : (ps->still < (1 << 30) ? ps->still + frames : ps->still);
}

int32_t box_audio_pitch_shifter_tail(
    const box_audio_core_t *core,
    const box_audio_effect_t *fx)
{
    (void)core;

    return fx->data.pitch_shifter.shift[0].head.length;
}

bool box_audio_pitch_shifter_decay(
    box_audio_core_t *core,
    box_audio_effect_t *fx)
{
    box_audio_pitch_shifter_t *ps = &fx->data.pitch_shifter;
    bool result = ps->still >= ps->shift[0].head.length;
    (void)core;
    if (result) {
        box_audio_shift_clear(&ps->shift[0]);
        box_audio_shift_clear(&ps->shift[1]);
        ps->back[0] = 0;
        ps->back[1] = 0;
        ps->still = 0;
    }

    return result;
}

void box_audio_pitch_shifter_rest(
    box_audio_core_t *core,
    box_audio_effect_t *fx,
    int32_t frames)
{
    box_audio_pitch_shifter_t *ps = &fx->data.pitch_shifter;
    (void)core;
    (void)frames;
    box_audio_ramp_set(&ps->ratio[0], ps->ratio[0].target);
    box_audio_ramp_set(&ps->ratio[1], ps->ratio[1].target);
    box_audio_ramp_set(&ps->window, ps->window.target);
    box_audio_ramp_set(&ps->feedback, ps->feedback.target);
}
