/**
 * @file audio/core/effect.c
 * @brief The pool of effect instances of the core: their commands, their memory, their places
 * in the insert slots of the buses, their moves and their tails.
 *
 * A kind of effect is a row of the table below and a file of its own: it starts on the memory
 * of its slot, renders its wet signal in place and tells when it decayed. This file decodes its
 * params into its target by its param table and aims and settles the ramps of its ramp table.
 *
 * It fades the input of a kind with lines in and its wet signal around a reshape, mixes the dry
 * signal, delayed by the latency of a kind, at the wet level, blends a move of an effect out of
 * its bus and into its new place, and fades a tail into the master.
 */

#include "internal.h"

/** A ramp of a kind that aims at a param, a step per frame or per control block of frames */
#define BOX_AUDIO_EFFECT_RAMP(member, T, param, seconds, control, flags) \
    { BOX_AUDIO_EFFECT_RAMP_AT(member), BOX_AUDIO_EFFECT_PARAM(T, param), seconds, control, \
        flags }

/** A ramp of a kind that aims at the target its derive step gives it */
#define BOX_AUDIO_EFFECT_RAMP_DERIVED(member, seconds, control, flags) \
    { BOX_AUDIO_EFFECT_RAMP_AT(member), -1, seconds, control, flags }

/** Decodes to 0 or 1 at 0.5 */
#define BOX_AUDIO_EFFECT_SWITCH { 0, 1, 0, BOX_AUDIO_EFFECT_PARAM_SWITCH }

/** Params of a reverb */
static const box_audio_effect_param_t box_audio_reverb_param_table[
    BOX_AUDIO_EFFECT_PARAM_COUNT(box_audio_reverb_params_t)] =
{
    { BOX_AUDIO_REVERB_DECAY_MIN, BOX_AUDIO_REVERB_DECAY_MAX },
    { 0, 1 },
    { 0, BOX_AUDIO_REVERB_PREDELAY_MAX },
    { 0, 1 },
    { 0, 1 },
    { 0, 1 },
    { -BOX_AUDIO_PITCH_SHIFTER_SEMITONES, BOX_AUDIO_PITCH_SHIFTER_SEMITONES, 0,
        BOX_AUDIO_EFFECT_PARAM_NAN_ZERO }
};

/** Ramps of a reverb */
static const box_audio_effect_ramp_def_t box_audio_reverb_ramp_table[] = {
    BOX_AUDIO_EFFECT_RAMP(reverb.shimmer_amount, box_audio_reverb_params_t, shimmer,
        BOX_AUDIO_REVERB_SHIMMER_RAMP, 1, 0),
    BOX_AUDIO_EFFECT_RAMP_DERIVED(reverb.shimmer_ratio, BOX_AUDIO_REVERB_SHIMMER_RAMP, 1, 0)
};

/** Params of a band of an equalizer */
#define BOX_AUDIO_EQ_BAND_PARAMS \
    { 0, BOX_AUDIO_EQ_HIGH_CUT, 1, BOX_AUDIO_EFFECT_PARAM_ENUM }, \
    { BOX_AUDIO_EQ_FREQUENCY_MIN, BOX_AUDIO_EQ_NYQUIST, 0, BOX_AUDIO_EFFECT_PARAM_RATE }, \
    { -BOX_AUDIO_EQ_GAIN_MAX, BOX_AUDIO_EQ_GAIN_MAX }, \
    { BOX_AUDIO_EQ_Q_MIN, BOX_AUDIO_EQ_Q_MAX }

/** Params of an equalizer, band after band */
static const box_audio_effect_param_t box_audio_eq_param_table[
    BOX_AUDIO_EQ_BANDS * BOX_AUDIO_EFFECT_PARAM_COUNT(box_audio_eq_band_t)] =
{
    BOX_AUDIO_EQ_BAND_PARAMS,
    BOX_AUDIO_EQ_BAND_PARAMS,
    BOX_AUDIO_EQ_BAND_PARAMS,
    BOX_AUDIO_EQ_BAND_PARAMS
};

/** Params of a filter */
static const box_audio_effect_param_t box_audio_filter_param_table[
    BOX_AUDIO_EFFECT_PARAM_COUNT(box_audio_filter_params_t)] =
{
    { BOX_AUDIO_SYNTH_LOWPASS, BOX_AUDIO_SYNTH_NOTCH, 1 },
    { BOX_AUDIO_FILTER_CUTOFF_MIN, BOX_AUDIO_FILTER_NYQUIST, 0, BOX_AUDIO_EFFECT_PARAM_RATE },
    { 0, 1 },
    BOX_AUDIO_EFFECT_SWITCH,
    { 0, 1 },
    { 0, 1 }
};

/** Ramps of a filter */
static const box_audio_effect_ramp_def_t box_audio_filter_ramp_table[] = {
    BOX_AUDIO_EFFECT_RAMP(filter.drive, box_audio_filter_params_t, drive,
        BOX_AUDIO_FILTER_RAMP, 1, 0)
};

/** Params of a compressor */
static const box_audio_effect_param_t box_audio_compressor_param_table[
    BOX_AUDIO_EFFECT_PARAM_COUNT(box_audio_compressor_params_t)] =
{
    { BOX_AUDIO_COMPRESSOR_THRESHOLD_MIN, 0 },
    { 1, BOX_AUDIO_COMPRESSOR_RATIO_MAX },
    { BOX_AUDIO_DYNAMICS_ATTACK_MIN, BOX_AUDIO_DYNAMICS_ATTACK_MAX },
    { BOX_AUDIO_DYNAMICS_RELEASE_MIN, BOX_AUDIO_DYNAMICS_RELEASE_MAX },
    { 0, BOX_AUDIO_COMPRESSOR_KNEE_MAX },
    { 0, BOX_AUDIO_COMPRESSOR_MAKEUP_MAX },
    { 0, 1 }
};

/** Ramps of a compressor; its slope follows its ratio */
static const box_audio_effect_ramp_def_t box_audio_compressor_ramp_table[] = {
    BOX_AUDIO_EFFECT_RAMP(compressor.threshold, box_audio_compressor_params_t, threshold,
        BOX_AUDIO_COMPRESSOR_RAMP, 1, 0),
    BOX_AUDIO_EFFECT_RAMP(compressor.knee, box_audio_compressor_params_t, knee,
        BOX_AUDIO_COMPRESSOR_RAMP, 1, 0),
    BOX_AUDIO_EFFECT_RAMP_DERIVED(compressor.slope, BOX_AUDIO_COMPRESSOR_RAMP, 1, 0),
    BOX_AUDIO_EFFECT_RAMP(compressor.makeup, box_audio_compressor_params_t, makeup,
        BOX_AUDIO_COMPRESSOR_RAMP, 1, 0)
};

/** Params of a gate */
static const box_audio_effect_param_t box_audio_gate_param_table[
    BOX_AUDIO_EFFECT_PARAM_COUNT(box_audio_gate_params_t)] =
{
    { BOX_AUDIO_GATE_MIN, 0 },
    { BOX_AUDIO_DYNAMICS_ATTACK_MIN, BOX_AUDIO_DYNAMICS_ATTACK_MAX },
    { 0, BOX_AUDIO_GATE_HOLD_MAX },
    { BOX_AUDIO_DYNAMICS_RELEASE_MIN, BOX_AUDIO_DYNAMICS_RELEASE_MAX },
    { BOX_AUDIO_GATE_MIN, 0 }
};

/** Params of a delay */
static const box_audio_effect_param_t box_audio_delay_param_table[
    BOX_AUDIO_EFFECT_PARAM_COUNT(box_audio_delay_params_t)] =
{
    { 0, BOX_AUDIO_DELAY_MAX },
    { 0, BOX_AUDIO_DELAY_FEEDBACK_MAX },
    { BOX_AUDIO_DELAY_DAMPING_MIN, BOX_AUDIO_DELAY_DAMPING_HUGE },
    BOX_AUDIO_EFFECT_SWITCH,
    { 0, 1 }
};

/** Ramps of a delay */
static const box_audio_effect_ramp_def_t box_audio_delay_ramp_table[] = {
    BOX_AUDIO_EFFECT_RAMP(delay.feedback, box_audio_delay_params_t, feedback,
        BOX_AUDIO_DELAY_RAMP, 1, 0),
    BOX_AUDIO_EFFECT_RAMP(delay.pong, box_audio_delay_params_t, ping_pong,
        BOX_AUDIO_DELAY_RAMP, 1, 0)
};

/** Params of a phaser */
static const box_audio_effect_param_t box_audio_phaser_param_table[
    BOX_AUDIO_EFFECT_PARAM_COUNT(box_audio_phaser_params_t)] =
{
    { BOX_AUDIO_PHASER_STAGES_MIN, BOX_AUDIO_PHASER_STAGES_MAX, 2 },
    { 0, BOX_AUDIO_MODULATION_RATE_MAX },
    { 0, 1 },
    { BOX_AUDIO_PHASER_CENTER_MIN, BOX_AUDIO_PHASER_CENTER_MAX },
    { -BOX_AUDIO_PHASER_FEEDBACK_MAX, BOX_AUDIO_PHASER_FEEDBACK_MAX },
    { 0, 1 },
    { 0, 1 }
};

/** Ramps of a phaser; its octave follows its center */
static const box_audio_effect_ramp_def_t box_audio_phaser_ramp_table[] = {
    BOX_AUDIO_EFFECT_RAMP(phaser.depth, box_audio_phaser_params_t, depth,
        BOX_AUDIO_MODULATION_RAMP, BOX_AUDIO_MODULATION_CONTROL, 0),
    BOX_AUDIO_EFFECT_RAMP_DERIVED(phaser.octave, BOX_AUDIO_MODULATION_RAMP,
        BOX_AUDIO_MODULATION_CONTROL, 0),
    BOX_AUDIO_EFFECT_RAMP(phaser.stereo, box_audio_phaser_params_t, stereo,
        BOX_AUDIO_MODULATION_RAMP, BOX_AUDIO_MODULATION_CONTROL, 0),
    BOX_AUDIO_EFFECT_RAMP(phaser.feedback, box_audio_phaser_params_t, feedback,
        BOX_AUDIO_MODULATION_RAMP, 1, 0)
};

/** Params of a chorus */
static const box_audio_effect_param_t box_audio_chorus_param_table[
    BOX_AUDIO_EFFECT_PARAM_COUNT(box_audio_chorus_params_t)] =
{
    { 1, BOX_AUDIO_CHORUS_VOICES_MAX, 1 },
    { 0, BOX_AUDIO_MODULATION_RATE_MAX },
    { 0, BOX_AUDIO_CHORUS_DEPTH_MAX },
    { 0, BOX_AUDIO_CHORUS_MAX },
    { 0, 1 },
    { 0, 1 },
    { -BOX_AUDIO_CHORUS_FEEDBACK_MAX, BOX_AUDIO_CHORUS_FEEDBACK_MAX, 0,
        BOX_AUDIO_EFFECT_PARAM_NAN_ZERO }
};

/** Ramps of a chorus */
static const box_audio_effect_ramp_def_t box_audio_chorus_ramp_table[] = {
    BOX_AUDIO_EFFECT_RAMP(chorus.depth, box_audio_chorus_params_t, depth,
        BOX_AUDIO_MODULATION_RAMP, BOX_AUDIO_MODULATION_CONTROL, BOX_AUDIO_EFFECT_RAMP_MS),
    BOX_AUDIO_EFFECT_RAMP(chorus.delay, box_audio_chorus_params_t, delay,
        BOX_AUDIO_MODULATION_RAMP, BOX_AUDIO_MODULATION_CONTROL, BOX_AUDIO_EFFECT_RAMP_MS),
    BOX_AUDIO_EFFECT_RAMP(chorus.spread, box_audio_chorus_params_t, spread,
        BOX_AUDIO_MODULATION_RAMP, BOX_AUDIO_MODULATION_CONTROL, 0),
    BOX_AUDIO_EFFECT_RAMP(chorus.feedback, box_audio_chorus_params_t, feedback,
        BOX_AUDIO_MODULATION_RAMP, 1, 0)
};

/** Params of a saturator; a rate under BOX_AUDIO_SATURATOR_RATE_MIN other than 0 rises to it
 * in saturator.c */
static const box_audio_effect_param_t box_audio_saturator_param_table[
    BOX_AUDIO_EFFECT_PARAM_COUNT(box_audio_saturator_params_t)] =
{
    { 0, 1 },
    { 0, 1 },
    { BOX_AUDIO_SATURATOR_BITS_MIN, BOX_AUDIO_SATURATOR_BITS_MAX },
    { 0, 1 },
    { 0, BOX_AUDIO_SATURATOR_MODES - 1, 1, BOX_AUDIO_EFFECT_PARAM_ENUM },
    { 0, BOX_AUDIO_SATURATOR_CUT_MAX },
    { 0, BOX_AUDIO_SATURATOR_CUT_MAX },
    { -1, 1 },
    { 0, 1e6f }
};

/** Ramps of a saturator; its cuts and its rate follow their params and what counts as off */
static const box_audio_effect_ramp_def_t box_audio_saturator_ramp_table[] = {
    BOX_AUDIO_EFFECT_RAMP(saturator.drive, box_audio_saturator_params_t, drive,
        BOX_AUDIO_SATURATOR_RAMP, 1, 0),
    BOX_AUDIO_EFFECT_RAMP(saturator.asymmetry, box_audio_saturator_params_t, asymmetry,
        BOX_AUDIO_SATURATOR_RAMP, 1, 0),
    BOX_AUDIO_EFFECT_RAMP(saturator.bits, box_audio_saturator_params_t, bits,
        BOX_AUDIO_SATURATOR_RAMP, 1, 0),
    BOX_AUDIO_EFFECT_RAMP_DERIVED(saturator.low_cut, BOX_AUDIO_SATURATOR_RAMP, 1, 0),
    BOX_AUDIO_EFFECT_RAMP_DERIVED(saturator.high_cut, BOX_AUDIO_SATURATOR_RAMP, 1, 0),
    BOX_AUDIO_EFFECT_RAMP(saturator.tone, box_audio_saturator_params_t, tone,
        BOX_AUDIO_SATURATOR_RAMP, 1, 0),
    BOX_AUDIO_EFFECT_RAMP_DERIVED(saturator.rate, BOX_AUDIO_SATURATOR_RAMP, 1, 0)
};

/** Params of a transient shaper */
static const box_audio_effect_param_t box_audio_transient_shaper_param_table[
    BOX_AUDIO_EFFECT_PARAM_COUNT(box_audio_transient_shaper_params_t)] =
{
    { -1, 1 },
    { -1, 1 }
};

/** Ramps of a transient shaper */
static const box_audio_effect_ramp_def_t box_audio_transient_shaper_ramp_table[] = {
    BOX_AUDIO_EFFECT_RAMP(transient_shaper.attack, box_audio_transient_shaper_params_t, attack,
        BOX_AUDIO_TRANSIENT_RAMP, 1, 0),
    BOX_AUDIO_EFFECT_RAMP(transient_shaper.sustain, box_audio_transient_shaper_params_t,
        sustain, BOX_AUDIO_TRANSIENT_RAMP, 1, 0)
};

/** Params of a vocoder; vocoder.c keeps the low band an octave under the high one */
static const box_audio_effect_param_t box_audio_vocoder_param_table[
    BOX_AUDIO_EFFECT_PARAM_COUNT(box_audio_vocoder_params_t)] =
{
    { BOX_AUDIO_VOCODER_BANDS_MIN, BOX_AUDIO_VOCODER_BANDS_MAX, 1 },
    { BOX_AUDIO_VOCODER_FREQUENCY_MIN, BOX_AUDIO_VOCODER_TOP, 0, BOX_AUDIO_EFFECT_PARAM_RATE },
    { BOX_AUDIO_VOCODER_FREQUENCY_MIN, BOX_AUDIO_VOCODER_TOP, 0, BOX_AUDIO_EFFECT_PARAM_RATE },
    { BOX_AUDIO_VOCODER_Q_MIN, BOX_AUDIO_VOCODER_Q_MAX },
    { BOX_AUDIO_DYNAMICS_ATTACK_MIN, BOX_AUDIO_DYNAMICS_ATTACK_MAX },
    { BOX_AUDIO_DYNAMICS_RELEASE_MIN, BOX_AUDIO_DYNAMICS_RELEASE_MAX },
    { -1, 1 },
    { 0, 1 },
    { 0, 1 }
};

/** Ramps of a vocoder; the octaves of its bands follow their frequencies */
static const box_audio_effect_ramp_def_t box_audio_vocoder_ramp_table[] = {
    BOX_AUDIO_EFFECT_RAMP_DERIVED(vocoder.low, BOX_AUDIO_VOCODER_RAMP,
        BOX_AUDIO_VOCODER_CONTROL, 0),
    BOX_AUDIO_EFFECT_RAMP_DERIVED(vocoder.high, BOX_AUDIO_VOCODER_RAMP,
        BOX_AUDIO_VOCODER_CONTROL, 0),
    BOX_AUDIO_EFFECT_RAMP(vocoder.q, box_audio_vocoder_params_t, q,
        BOX_AUDIO_VOCODER_RAMP, BOX_AUDIO_VOCODER_CONTROL, 0),
    BOX_AUDIO_EFFECT_RAMP(vocoder.shift, box_audio_vocoder_params_t, shift,
        BOX_AUDIO_VOCODER_RAMP, BOX_AUDIO_VOCODER_CONTROL, 0),
    BOX_AUDIO_EFFECT_RAMP(vocoder.unvoiced, box_audio_vocoder_params_t, unvoiced,
        BOX_AUDIO_VOCODER_RAMP, 1, 0)
};

/** Params of a frequency shifter */
static const box_audio_effect_param_t box_audio_frequency_shifter_param_table[
    BOX_AUDIO_EFFECT_PARAM_COUNT(box_audio_frequency_shifter_params_t)] =
{
    { -BOX_AUDIO_FREQUENCY_SHIFTER_MAX, BOX_AUDIO_FREQUENCY_SHIFTER_MAX },
    BOX_AUDIO_EFFECT_SWITCH,
    { 0, 1 },
    { -BOX_AUDIO_FREQUENCY_SHIFTER_FEEDBACK_MAX, BOX_AUDIO_FREQUENCY_SHIFTER_FEEDBACK_MAX },
    { 0, 1 }
};

/** Ramps of a frequency shifter */
static const box_audio_effect_ramp_def_t box_audio_frequency_shifter_ramp_table[] = {
    BOX_AUDIO_EFFECT_RAMP(frequency_shifter.shift, box_audio_frequency_shifter_params_t, shift,
        BOX_AUDIO_FREQUENCY_SHIFTER_RAMP, 1, 0),
    BOX_AUDIO_EFFECT_RAMP(frequency_shifter.ring, box_audio_frequency_shifter_params_t, mode,
        BOX_AUDIO_FREQUENCY_SHIFTER_RAMP, 1, 0),
    BOX_AUDIO_EFFECT_RAMP(frequency_shifter.stereo, box_audio_frequency_shifter_params_t,
        stereo, BOX_AUDIO_FREQUENCY_SHIFTER_RAMP, 1, 0),
    BOX_AUDIO_EFFECT_RAMP(frequency_shifter.feedback, box_audio_frequency_shifter_params_t,
        feedback, BOX_AUDIO_FREQUENCY_SHIFTER_RAMP, 1, 0)
};

/** Params of a pitch shifter */
static const box_audio_effect_param_t box_audio_pitch_shifter_param_table[
    BOX_AUDIO_EFFECT_PARAM_COUNT(box_audio_pitch_shifter_params_t)] =
{
    { -BOX_AUDIO_PITCH_SHIFTER_SEMITONES, BOX_AUDIO_PITCH_SHIFTER_SEMITONES, 0,
        BOX_AUDIO_EFFECT_PARAM_NAN_ZERO },
    { -BOX_AUDIO_PITCH_SHIFTER_CENTS, BOX_AUDIO_PITCH_SHIFTER_CENTS, 0,
        BOX_AUDIO_EFFECT_PARAM_NAN_ZERO },
    { 0, 1 },
    { BOX_AUDIO_PITCH_SHIFTER_WINDOW_MIN, BOX_AUDIO_PITCH_SHIFTER_WINDOW_MAX },
    { 0, BOX_AUDIO_PITCH_SHIFTER_FEEDBACK_MAX },
    { 0, 1 }
};

/** Ramps of a pitch shifter; the ratio of each channel follows its pitch */
static const box_audio_effect_ramp_def_t box_audio_pitch_shifter_ramp_table[] = {
    BOX_AUDIO_EFFECT_RAMP_DERIVED(pitch_shifter.ratio[0], BOX_AUDIO_PITCH_SHIFTER_RAMP, 1, 0),
    BOX_AUDIO_EFFECT_RAMP_DERIVED(pitch_shifter.ratio[1], BOX_AUDIO_PITCH_SHIFTER_RAMP, 1, 0),
    BOX_AUDIO_EFFECT_RAMP(pitch_shifter.window, box_audio_pitch_shifter_params_t, window,
        BOX_AUDIO_PITCH_SHIFTER_RAMP, 1, BOX_AUDIO_EFFECT_RAMP_MS_SECONDS),
    BOX_AUDIO_EFFECT_RAMP(pitch_shifter.feedback, box_audio_pitch_shifter_params_t, feedback,
        BOX_AUDIO_PITCH_SHIFTER_RAMP, 1, 0)
};

/** A step of a pattern gate */
#define BOX_AUDIO_PATTERN_GATE_STEP { 0, 1 }

/** Params of a pattern gate */
static const box_audio_effect_param_t box_audio_pattern_gate_param_table[
    BOX_AUDIO_EFFECT_PARAM_COUNT(box_audio_pattern_gate_params_t)] =
{
    BOX_AUDIO_PATTERN_GATE_STEP, BOX_AUDIO_PATTERN_GATE_STEP, BOX_AUDIO_PATTERN_GATE_STEP,
    BOX_AUDIO_PATTERN_GATE_STEP, BOX_AUDIO_PATTERN_GATE_STEP, BOX_AUDIO_PATTERN_GATE_STEP,
    BOX_AUDIO_PATTERN_GATE_STEP, BOX_AUDIO_PATTERN_GATE_STEP, BOX_AUDIO_PATTERN_GATE_STEP,
    BOX_AUDIO_PATTERN_GATE_STEP, BOX_AUDIO_PATTERN_GATE_STEP, BOX_AUDIO_PATTERN_GATE_STEP,
    BOX_AUDIO_PATTERN_GATE_STEP, BOX_AUDIO_PATTERN_GATE_STEP, BOX_AUDIO_PATTERN_GATE_STEP,
    BOX_AUDIO_PATTERN_GATE_STEP,
    { 1, BOX_AUDIO_PATTERN_GATE_STEPS },
    { BOX_AUDIO_PATTERN_GATE_RATE_MIN, BOX_AUDIO_PATTERN_GATE_RATE_MAX },
    { 0, BOX_AUDIO_PATTERN_GATE_SWING_MAX },
    { BOX_AUDIO_PATTERN_GATE_EDGE_MIN, BOX_AUDIO_PATTERN_GATE_EDGE_MAX },
    { BOX_AUDIO_PATTERN_GATE_EDGE_MIN, BOX_AUDIO_PATTERN_GATE_EDGE_MAX },
    { BOX_AUDIO_PATTERN_GATE_GATE_MIN, 1 },
    { BOX_AUDIO_PATTERN_GATE_FLOOR_MIN, 0 },
    { 0, 1 }
};

/** Ramps of a pattern gate; its floor is the gain of its floor in dB, which a rest runs on */
static const box_audio_effect_ramp_def_t box_audio_pattern_gate_ramp_table[] = {
    BOX_AUDIO_EFFECT_RAMP_DERIVED(pattern_gate.floor, BOX_AUDIO_PATTERN_GATE_RAMP, 1,
        BOX_AUDIO_EFFECT_RAMP_RUN)
};

/** Params of a rotary */
static const box_audio_effect_param_t box_audio_rotary_param_table[
    BOX_AUDIO_EFFECT_PARAM_COUNT(box_audio_rotary_params_t)] =
{
    { 0, 1 },
    { 0, BOX_AUDIO_MODULATION_RATE_MAX },
    { 0, BOX_AUDIO_MODULATION_RATE_MAX },
    { 0, BOX_AUDIO_MODULATION_RATE_MAX },
    { 0, BOX_AUDIO_MODULATION_RATE_MAX },
    { BOX_AUDIO_ROTARY_ACCELERATION_MIN, BOX_AUDIO_ROTARY_ACCELERATION_MAX },
    { -1, 1 },
    { 0, 1 },
    { 0, 1 },
    { 0, 1 }
};

/** Ramps of a rotary; the gains of the drum and the horn follow the balance */
static const box_audio_effect_ramp_def_t box_audio_rotary_ramp_table[] = {
    BOX_AUDIO_EFFECT_RAMP(rotary.drive, box_audio_rotary_params_t, drive,
        BOX_AUDIO_MODULATION_RAMP, 1, 0),
    BOX_AUDIO_EFFECT_RAMP(rotary.spread, box_audio_rotary_params_t, spread,
        BOX_AUDIO_MODULATION_RAMP, BOX_AUDIO_MODULATION_CONTROL, 0),
    BOX_AUDIO_EFFECT_RAMP_DERIVED(rotary.drum, BOX_AUDIO_MODULATION_RAMP, 1, 0),
    BOX_AUDIO_EFFECT_RAMP_DERIVED(rotary.horn, BOX_AUDIO_MODULATION_RAMP, 1, 0)
};

/** Params of a beat repeat; a negative grid follows the slice in beat_repeat.c */
static const box_audio_effect_param_t box_audio_beat_repeat_param_table[
    BOX_AUDIO_EFFECT_PARAM_COUNT(box_audio_beat_repeat_params_t)] =
{
    { 0, 1 },
    { BOX_AUDIO_BEAT_REPEAT_SLICE_MIN, BOX_AUDIO_BEAT_REPEAT_SLICE_MAX },
    { 0, BOX_AUDIO_BEAT_REPEAT_SLICE_MAX },
    { 0, 1 },
    { -BOX_AUDIO_BEAT_REPEAT_PITCH_MAX, BOX_AUDIO_BEAT_REPEAT_PITCH_MAX, 0,
        BOX_AUDIO_EFFECT_PARAM_NAN_ZERO },
    BOX_AUDIO_EFFECT_SWITCH,
    { BOX_AUDIO_BEAT_REPEAT_GATE_MIN, 1 },
    { 0, 1 }
};

/** Params of a tape stop */
static const box_audio_effect_param_t box_audio_tape_stop_param_table[
    BOX_AUDIO_EFFECT_PARAM_COUNT(box_audio_tape_stop_params_t)] =
{
    { 0, 1 },
    { BOX_AUDIO_TAPE_STOP_TIME_MIN, BOX_AUDIO_TAPE_STOP_TIME_MAX },
    { BOX_AUDIO_TAPE_STOP_TIME_MIN, BOX_AUDIO_TAPE_STOP_TIME_MAX },
    { -1, 1, 0, BOX_AUDIO_EFFECT_PARAM_NAN_ZERO }
};

/** The param table of a kind, for its row of the kinds */
#define BOX_AUDIO_EFFECT_PARAMS_OF(table) \
    .params = table, .param_count = (int32_t)(sizeof(table) / sizeof(table[0]))

/** The ramp table of a kind, for its row of the kinds */
#define BOX_AUDIO_EFFECT_RAMPS_OF(table) \
    .ramps = table, .ramp_count = (int32_t)(sizeof(table) / sizeof(table[0]))

/** The kinds of effects by box_audio_effect_kind_t */
static const box_audio_effect_def_t box_audio_effect_kinds[BOX_AUDIO_EFFECT_KINDS] = {
    [BOX_AUDIO_EFFECT_NONE] = { 0 },
    [BOX_AUDIO_EFFECT_REVERB] = {
        BOX_AUDIO_EFFECT_PARAMS_OF(box_audio_reverb_param_table),
        BOX_AUDIO_EFFECT_RAMPS_OF(box_audio_reverb_ramp_table),
        .feed = true,
        .swap = BOX_AUDIO_REVERB_FADE * 0.5f,
        .mix = BOX_AUDIO_EFFECT_PARAM(box_audio_reverb_params_t, mix),
        .floats = box_audio_reverb_floats,
        .settle = true,
        .derive = box_audio_reverb_derive,
        .start = box_audio_reverb_start,
        .command = box_audio_reverb_command,
        .render = box_audio_reverb_render,
        .tail = box_audio_reverb_tail,
        .decay = box_audio_reverb_decay,
        .reshape = box_audio_reverb_reshape
    },
    [BOX_AUDIO_EFFECT_EQ] = {
        BOX_AUDIO_EFFECT_PARAMS_OF(box_audio_eq_param_table),
        .mix = -1,
        .start = box_audio_eq_start,
        .command = box_audio_eq_command,
        .render = box_audio_eq_render
    },
    [BOX_AUDIO_EFFECT_FILTER] = {
        BOX_AUDIO_EFFECT_PARAMS_OF(box_audio_filter_param_table),
        BOX_AUDIO_EFFECT_RAMPS_OF(box_audio_filter_ramp_table),
        .swap = BOX_AUDIO_FILTER_RAMP,
        .swap_dry = true,
        .mix = BOX_AUDIO_EFFECT_PARAM(box_audio_filter_params_t, mix),
        .derive = box_audio_filter_derive,
        .start = box_audio_filter_start,
        .command = box_audio_filter_command,
        .render = box_audio_filter_render,
        .reshape = box_audio_filter_reshape
    },
    [BOX_AUDIO_EFFECT_COMPRESSOR] = {
        BOX_AUDIO_EFFECT_PARAMS_OF(box_audio_compressor_param_table),
        BOX_AUDIO_EFFECT_RAMPS_OF(box_audio_compressor_ramp_table),
        .mix = BOX_AUDIO_EFFECT_PARAM(box_audio_compressor_params_t, mix),
        .derive = box_audio_compressor_derive,
        .start = box_audio_compressor_start,
        .render = box_audio_compressor_render
    },
    [BOX_AUDIO_EFFECT_GATE] = {
        BOX_AUDIO_EFFECT_PARAMS_OF(box_audio_gate_param_table),
        .mix = -1,
        .derive = box_audio_gate_derive,
        .start = box_audio_gate_start,
        .command = box_audio_gate_command,
        .render = box_audio_gate_render
    },
    [BOX_AUDIO_EFFECT_DELAY] = {
        BOX_AUDIO_EFFECT_PARAMS_OF(box_audio_delay_param_table),
        BOX_AUDIO_EFFECT_RAMPS_OF(box_audio_delay_ramp_table),
        .feed = true,
        .mix = BOX_AUDIO_EFFECT_PARAM(box_audio_delay_params_t, mix),
        .floats = box_audio_delay_floats,
        .derive = box_audio_delay_derive,
        .start = box_audio_delay_start,
        .command = box_audio_delay_command,
        .render = box_audio_delay_render,
        .tail = box_audio_delay_tail,
        .decay = box_audio_delay_decay,
        .rest = box_audio_delay_rest
    },
    [BOX_AUDIO_EFFECT_PHASER] = {
        BOX_AUDIO_EFFECT_PARAMS_OF(box_audio_phaser_param_table),
        BOX_AUDIO_EFFECT_RAMPS_OF(box_audio_phaser_ramp_table),
        .swap = BOX_AUDIO_MODULATION_RAMP,
        .mix = BOX_AUDIO_EFFECT_PARAM(box_audio_phaser_params_t, mix),
        .derive = box_audio_phaser_derive,
        .start = box_audio_phaser_start,
        .command = box_audio_phaser_command,
        .render = box_audio_phaser_render,
        .decay = box_audio_phaser_decay,
        .reshape = box_audio_phaser_reshape,
        .rest = box_audio_phaser_rest
    },
    [BOX_AUDIO_EFFECT_CHORUS] = {
        BOX_AUDIO_EFFECT_PARAMS_OF(box_audio_chorus_param_table),
        BOX_AUDIO_EFFECT_RAMPS_OF(box_audio_chorus_ramp_table),
        .feed = true,
        .swap = BOX_AUDIO_MODULATION_RAMP,
        .mix = BOX_AUDIO_EFFECT_PARAM(box_audio_chorus_params_t, mix),
        .floats = box_audio_chorus_floats,
        .derive = box_audio_chorus_derive,
        .start = box_audio_chorus_start,
        .command = box_audio_chorus_command,
        .render = box_audio_chorus_render,
        .tail = box_audio_chorus_tail,
        .decay = box_audio_chorus_decay,
        .reshape = box_audio_chorus_reshape,
        .rest = box_audio_chorus_rest
    },
    [BOX_AUDIO_EFFECT_SATURATOR] = {
        BOX_AUDIO_EFFECT_PARAMS_OF(box_audio_saturator_param_table),
        BOX_AUDIO_EFFECT_RAMPS_OF(box_audio_saturator_ramp_table),
        .mix = BOX_AUDIO_EFFECT_PARAM(box_audio_saturator_params_t, mix),
        .latency = box_audio_saturator_latency,
        .derive = box_audio_saturator_derive,
        .start = box_audio_saturator_start,
        .command = box_audio_saturator_command,
        .render = box_audio_saturator_render,
        .decay = box_audio_saturator_decay,
        .rest = box_audio_saturator_rest
    },
    [BOX_AUDIO_EFFECT_TRANSIENT_SHAPER] = {
        BOX_AUDIO_EFFECT_PARAMS_OF(box_audio_transient_shaper_param_table),
        BOX_AUDIO_EFFECT_RAMPS_OF(box_audio_transient_shaper_ramp_table),
        .mix = -1,
        .start = box_audio_transient_shaper_start,
        .render = box_audio_transient_shaper_render,
        .decay = box_audio_transient_shaper_decay,
        .rest = box_audio_transient_shaper_rest
    },
    [BOX_AUDIO_EFFECT_VOCODER] = {
        BOX_AUDIO_EFFECT_PARAMS_OF(box_audio_vocoder_param_table),
        BOX_AUDIO_EFFECT_RAMPS_OF(box_audio_vocoder_ramp_table),
        .swap = BOX_AUDIO_VOCODER_RAMP,
        .mix = BOX_AUDIO_EFFECT_PARAM(box_audio_vocoder_params_t, mix),
        .floats = box_audio_vocoder_floats,
        .derive = box_audio_vocoder_derive,
        .start = box_audio_vocoder_start,
        .command = box_audio_vocoder_command,
        .render = box_audio_vocoder_render,
        .reshape = box_audio_vocoder_reshape
    },
    [BOX_AUDIO_EFFECT_FREQUENCY_SHIFTER] = {
        BOX_AUDIO_EFFECT_PARAMS_OF(box_audio_frequency_shifter_param_table),
        BOX_AUDIO_EFFECT_RAMPS_OF(box_audio_frequency_shifter_ramp_table),
        .mix = BOX_AUDIO_EFFECT_PARAM(box_audio_frequency_shifter_params_t, mix),
        .start = box_audio_frequency_shifter_start,
        .render = box_audio_frequency_shifter_render,
        .decay = box_audio_frequency_shifter_decay,
        .rest = box_audio_frequency_shifter_rest
    },
    [BOX_AUDIO_EFFECT_PITCH_SHIFTER] = {
        BOX_AUDIO_EFFECT_PARAMS_OF(box_audio_pitch_shifter_param_table),
        BOX_AUDIO_EFFECT_RAMPS_OF(box_audio_pitch_shifter_ramp_table),
        .feed = true,
        .mix = BOX_AUDIO_EFFECT_PARAM(box_audio_pitch_shifter_params_t, mix),
        .floats = box_audio_pitch_shifter_floats,
        .settle = true,
        .derive = box_audio_pitch_shifter_derive,
        .start = box_audio_pitch_shifter_start,
        .render = box_audio_pitch_shifter_render,
        .tail = box_audio_pitch_shifter_tail,
        .decay = box_audio_pitch_shifter_decay
    },
    [BOX_AUDIO_EFFECT_PATTERN_GATE] = {
        BOX_AUDIO_EFFECT_PARAMS_OF(box_audio_pattern_gate_param_table),
        BOX_AUDIO_EFFECT_RAMPS_OF(box_audio_pattern_gate_ramp_table),
        .mix = BOX_AUDIO_EFFECT_PARAM(box_audio_pattern_gate_params_t, mix),
        .derive = box_audio_pattern_gate_derive,
        .start = box_audio_pattern_gate_start,
        .render = box_audio_pattern_gate_render,
        .decay = box_audio_pattern_gate_decay,
        .rest = box_audio_pattern_gate_rest
    },
    [BOX_AUDIO_EFFECT_ROTARY] = {
        BOX_AUDIO_EFFECT_PARAMS_OF(box_audio_rotary_param_table),
        BOX_AUDIO_EFFECT_RAMPS_OF(box_audio_rotary_ramp_table),
        .feed = true,
        .mix = BOX_AUDIO_EFFECT_PARAM(box_audio_rotary_params_t, mix),
        .floats = box_audio_rotary_floats,
        .derive = box_audio_rotary_derive,
        .start = box_audio_rotary_start,
        .render = box_audio_rotary_render,
        .tail = box_audio_rotary_tail,
        .decay = box_audio_rotary_decay,
        .rest = box_audio_rotary_rest
    },
    [BOX_AUDIO_EFFECT_BEAT_REPEAT] = {
        BOX_AUDIO_EFFECT_PARAMS_OF(box_audio_beat_repeat_param_table),
        .mix = BOX_AUDIO_EFFECT_PARAM(box_audio_beat_repeat_params_t, mix),
        .floats = box_audio_beat_repeat_floats,
        .derive = box_audio_beat_repeat_derive,
        .start = box_audio_beat_repeat_start,
        .command = box_audio_beat_repeat_command,
        .render = box_audio_beat_repeat_render
    },
    [BOX_AUDIO_EFFECT_TAPE_STOP] = {
        BOX_AUDIO_EFFECT_PARAMS_OF(box_audio_tape_stop_param_table),
        .mix = -1,
        .floats = box_audio_tape_stop_floats,
        .derive = box_audio_tape_stop_derive,
        .start = box_audio_tape_stop_start,
        .render = box_audio_tape_stop_render
    }
};

/** Get the row of a kind.
 *
 * @param kind A box_audio_effect_kind_t
 * @return The row, the one of NONE for an unknown kind
 */
static const box_audio_effect_def_t* box_audio_effect_kind(
    uint32_t kind)
{
    return &box_audio_effect_kinds[kind < BOX_AUDIO_EFFECT_KINDS ? kind : 0];
}

/** Decode a float of an effect command by the row of its param: NaN to the min, or to 0 with
 * NAN_ZERO; clamped into the range, or 0 out of it for an ENUM; rounded to the step; a SWITCH
 * to 0 or 1.
 *
 * @param core The core
 * @param row The row of the param
 * @param v The float
 * @return The decoded value
 */
static float box_audio_effect_param(
    const box_audio_core_t *core,
    const box_audio_effect_param_t *row,
    float v)
{
    float max = row->max;
    if (row->flags & BOX_AUDIO_EFFECT_PARAM_RATE) {
        max *= core->sample_rate;
    }

    if (row->flags & BOX_AUDIO_EFFECT_PARAM_ENUM) {
        if (!(v >= row->min && v < max + 0.5f * row->step)) {
            v = 0;
            goto done;
        }
    } else if (v != v && (row->flags & BOX_AUDIO_EFFECT_PARAM_NAN_ZERO)) {
        v = 0;
        goto done;
    } else {
        v = box_audio_clamp(v, row->min, max);
    }

    if (row->step > 0) {
        v = (float)(int32_t)(v / row->step + 0.5f) * row->step;
    }

    if (row->flags & BOX_AUDIO_EFFECT_PARAM_SWITCH) {
        v = v >= 0.5f ? 1.0f : 0.0f;
    }

done:
    return v;
}

/** Get the frames a ramp of a kind moves over, in its steps.
 *
 * @param core The core
 * @param row The row of the ramp
 * @return The steps
 */
static int32_t box_audio_effect_ramp_steps(
    const box_audio_core_t *core,
    const box_audio_effect_ramp_def_t *row)
{
    return (int32_t)(row->seconds * core->sample_rate) / row->control;
}

/** Get the value a ramp of a kind aims at for its decoded param.
 *
 * @param core The core
 * @param row The row of the ramp
 * @param v The param
 * @return The aim
 */
static float box_audio_effect_ramp_aim(
    const box_audio_core_t *core,
    const box_audio_effect_ramp_def_t *row,
    float v)
{
    if (row->flags & BOX_AUDIO_EFFECT_RAMP_MS) {
        v *= 0.001f * core->sample_rate;
    } else if (row->flags & BOX_AUDIO_EFFECT_RAMP_MS_SECONDS) {
        v = v * 0.001f * core->sample_rate;
    }

    return v;
}

/** Get a ramp of the state of an effect by its row.
 *
 * @param fx The effect
 * @param row The row of the ramp
 * @return The ramp
 */
static box_audio_ramp_t* box_audio_effect_ramp(
    box_audio_effect_t *fx,
    const box_audio_effect_ramp_def_t *row)
{
    return (box_audio_ramp_t*)(void*)((uint8_t*)&fx->data + row->at);
}

/** Move a ramp of a kind to an aim over its time, or set it there.
 *
 * @param core The core
 * @param ramp The ramp
 * @param row Its row
 * @param aim The aim
 * @param jump Whether it jumps to the aim rather than move
 */
static void box_audio_effect_ramp_to(
    const box_audio_core_t *core,
    box_audio_ramp_t *ramp,
    const box_audio_effect_ramp_def_t *row,
    float aim,
    bool jump)
{
    if (jump) {
        box_audio_ramp_set(ramp, aim);
    } else {
        box_audio_ramp_to(ramp, aim, box_audio_effect_ramp_steps(core, row));
    }
}

/** Decode the params of an effect into the target of its kind, aim the ramps of the kind at
 * its params, let the kind derive the rest and aim the ramps at what it derived.
 *
 * @param core The core
 * @param fx The effect
 * @param k Its kind
 * @param jump Whether the ramps jump to their aims rather than move
 */
static void box_audio_effect_target(
    const box_audio_core_t *core,
    box_audio_effect_t *fx,
    const box_audio_effect_def_t *k,
    bool jump)
{
    float *target = (float*)(void*)&fx->data;
    int32_t i;
    for (i = 0; i < k->param_count; i ++) {
        target[i] = box_audio_effect_param(core, &k->params[i], fx->params[i]);
    }

    for (i = 0; i < k->ramp_count; i ++) {
        const box_audio_effect_ramp_def_t *row = &k->ramps[i];
        if (row->param >= 0) {
            box_audio_effect_ramp_to(core, box_audio_effect_ramp(fx, row), row,
                box_audio_effect_ramp_aim(core, row, target[row->param]), jump);
        }
    }

    if (k->derive) {
        k->derive(core, fx);
    }

    for (i = 0; i < k->ramp_count; i ++) {
        const box_audio_effect_ramp_def_t *row = &k->ramps[i];
        box_audio_ramp_t *ramp = box_audio_effect_ramp(fx, row);
        if (row->param < 0) {
            box_audio_effect_ramp_to(core, ramp, row, ramp->target, jump);
        }
    }
}

/** Settle the ramps of the kind of an effect at their aims, but for those its rest runs on.
 *
 * @param fx The effect
 * @param k Its kind
 */
static void box_audio_effect_settle(
    box_audio_effect_t *fx,
    const box_audio_effect_def_t *k)
{
    int32_t i;
    for (i = 0; i < k->ramp_count; i ++) {
        box_audio_ramp_t *ramp = box_audio_effect_ramp(fx, &k->ramps[i]);
        if (!(k->ramps[i].flags & BOX_AUDIO_EFFECT_RAMP_RUN)) {
            box_audio_ramp_set(ramp, ramp->target);
        }
    }
}

/** Get the sample rate an effect of a kind is sized and ranged for.
 *
 * @param sample_rate Frames per second of the core
 * @return The rate, 48000 when it is not positive or out of range
 */
static float box_audio_effect_rate(
    float sample_rate)
{
    return sample_rate > 0 && sample_rate < 1e7f ? sample_rate : 48000.0f;
}

int32_t box_audio_effect_floats(
    uint32_t kind,
    float sample_rate)
{
    const box_audio_effect_def_t *k = box_audio_effect_kind(kind);

    return k->floats ? k->floats(box_audio_effect_rate(sample_rate)) : 0;
}

bool box_audio_effect_param_range(
    uint32_t kind,
    int32_t param,
    float sample_rate,
    float *min,
    float *max)
{
    const box_audio_effect_def_t *k = box_audio_effect_kind(kind);
    const box_audio_effect_param_t *row = NULL;
    bool result = false;
    if (param < 0 || param >= k->param_count) {
        goto done;
    }

    row = &k->params[param];
    *min = row->min;
    *max = row->max;
    if (row->flags & BOX_AUDIO_EFFECT_PARAM_RATE) {
        *max *= box_audio_effect_rate(sample_rate);
    }

    result = true;
done:
    return result;
}

/** Check whether the memory of an effect holds a kind.
 *
 * @param core The core
 * @param fx The effect
 * @param kind A box_audio_effect_kind_t
 * @return Whether the kind needs no memory or the slot has enough
 */
static bool box_audio_effect_ready(
    const box_audio_core_t *core,
    const box_audio_effect_t *fx,
    uint32_t kind)
{
    int32_t need = box_audio_effect_floats(kind, core->sample_rate);

    return !need || (fx->memory && fx->floats >= need);
}

/** Get the wet level of the target of an effect.
 *
 * @param k Its kind
 * @param fx The effect
 * @return The level, 0..1, 1 for a kind without one
 */
static float box_audio_effect_mix(
    const box_audio_effect_def_t *k,
    const box_audio_effect_t *fx)
{
    return k->mix >= 0 ? ((const float*)(const void*)&fx->data)[k->mix] : 1.0f;
}

void box_audio_effect_feed_in(
    const box_audio_core_t *core,
    box_audio_effect_t *fx)
{
    box_audio_ramp_set(&fx->feed, 0);
    box_audio_ramp_to(&fx->feed, 1, (int32_t)(BOX_AUDIO_EFFECT_FADE * 0.5f * core->sample_rate));
}

bool box_audio_effect_key(
    const box_audio_core_t *core,
    const box_audio_effect_t *fx,
    const float *l,
    const float **key)
{
    uint32_t bus = fx->key;
    bool result = bus < BOX_AUDIO_BUS_MAX && fx->bus < BOX_AUDIO_BUS_MAX && bus != fx->bus &&
        core->bus_active[bus] && core->bus_active[fx->bus] &&
        core->bus_position[bus] < core->bus_position[fx->bus];
    if (result) {
        ptrdiff_t at = l - core->buses[fx->bus].l;
        key[0] = core->buses[bus].l + at;
        key[1] = core->buses[bus].r + at;
    }

    return result;
}

void box_audio_effect_swap(
    box_audio_core_t *core,
    box_audio_effect_t *fx,
    bool needed)
{
    const box_audio_effect_def_t *k = box_audio_effect_kind(fx->kind);
    int32_t frames = (int32_t)(k->swap * core->sample_rate);
    if (needed && fx->idle) {
        fx->swap = false;
        k->reshape(core, fx);
        box_audio_ramp_set(&fx->fade, 1);
    } else if (needed && !fx->swap) {
        fx->swap = true;
        box_audio_ramp_to(&fx->fade, 0, frames);
    } else if (!needed && fx->swap) {
        fx->swap = false;
        box_audio_ramp_to(&fx->fade, 1, frames);
    }
}

/** Reshape the kind of an effect when its wet signal faded out for a swap, and fade it back
 * in.
 *
 * @param core The core
 * @param fx The effect
 * @param k Its kind
 */
static void box_audio_effect_swapped(
    box_audio_core_t *core,
    box_audio_effect_t *fx,
    const box_audio_effect_def_t *k)
{
    if (fx->swap && fx->fade.left == 0 && fx->fade.value == 0) {
        fx->swap = false;
        k->reshape(core, fx);
        box_audio_ramp_to(&fx->fade, 1, (int32_t)(k->swap * core->sample_rate));
    }
}

/** Start the kind of an effect on clear memory, at its wet level, with a clear dry ring.
 *
 * @param core The core
 * @param fx The effect
 * @param fade_in Whether a kind with lines fades its input in, after a move
 */
static void box_audio_effect_begin(
    box_audio_core_t *core,
    box_audio_effect_t *fx,
    bool fade_in)
{
    const box_audio_effect_def_t *k = box_audio_effect_kind(fx->kind);
    int32_t i;
    box_audio_effect_target(core, fx, k, true);
    box_audio_ramp_set(&fx->mix, box_audio_effect_mix(k, fx));
    box_audio_ramp_set(&fx->feed, 1);
    box_audio_ramp_set(&fx->fade, 1);
    fx->swap = false;
    if (fade_in && k->feed) {
        box_audio_effect_feed_in(core, fx);
    }

    for (i = 0; i < BOX_AUDIO_EFFECT_LATENCY; i ++) {
        fx->dry[0][i] = 0;
        fx->dry[1][i] = 0;
    }

    fx->dry_pos = 0;
    k->start(core, fx);
}

/** Give the kind of a running effect its new params, and ramp its wet level to theirs.
 *
 * @param core The core
 * @param fx The effect
 */
static void box_audio_effect_aim(
    box_audio_core_t *core,
    box_audio_effect_t *fx)
{
    const box_audio_effect_def_t *k = box_audio_effect_kind(fx->kind);
    box_audio_effect_target(core, fx, k, k->settle && fx->idle);
    box_audio_ramp_to(&fx->mix, box_audio_effect_mix(k, fx),
        (int32_t)(BOX_AUDIO_EFFECT_MIX_RAMP * core->sample_rate));
    if (k->command) {
        k->command(core, fx);
    }
}

/** Put an effect in the mask of the bus it renders on, or of the tails, or in none.
 *
 * @param core The core
 * @param slot Slot of the effect
 */
static void box_audio_effect_place(
    box_audio_core_t *core,
    uint32_t slot)
{
    const box_audio_effect_t *fx = &core->effects[slot];
    uint64_t bit = (uint64_t)1 << slot;
    int32_t i;
    for (i = 0; i < BOX_AUDIO_BUS_MAX; i ++) {
        core->bus_effects[i] &= ~bit;
    }

    core->effect_tails &= ~bit;
    if (fx->attached && fx->bus == BOX_AUDIO_BUS_NONE) {
        core->effect_tails |= bit;
    } else if (fx->attached && fx->bus < BOX_AUDIO_BUS_MAX) {
        core->bus_effects[fx->bus] |= bit;
    }
}

/** Apply the target of an effect: its kind, bus, index and key, the kind started on clear
 * memory. An effect whose kind lacks its memory waits for it.
 *
 * @param core The core
 * @param slot Slot of the effect
 * @param fade_in Whether the kind fades its input in, after a move
 */
static void box_audio_effect_apply(
    box_audio_core_t *core,
    uint32_t slot,
    bool fade_in)
{
    box_audio_effect_t *fx = &core->effects[slot];
    const box_audio_effect_def_t *k = box_audio_effect_kind(fx->target_kind);
    if (fx->kind != fx->target_kind) {
        uint8_t *bytes = (uint8_t*)&fx->data;
        size_t i;
        for (i = 0; i < sizeof(fx->data); i ++) {
            bytes[i] = 0;
        }
    }

    fx->kind = fx->target_kind;
    fx->bus = fx->kind ? fx->target_bus : BOX_AUDIO_BUS_NONE;
    fx->index = fx->target_index;
    fx->key = fx->target_key;
    fx->moving = false;
    fx->quiet = 0;
    fx->idle = k->decay != NULL;
    fx->attached = fx->kind != BOX_AUDIO_EFFECT_NONE && fx->bus != BOX_AUDIO_BUS_NONE &&
        box_audio_effect_ready(core, fx, fx->kind);
    if (fx->attached && !fx->entering) {
        box_audio_effect_begin(core, fx, fade_in);
    }

    box_audio_effect_place(core, slot);
}

/** Apply the target of an effect after it faded out of its place, and fade it into the new
 * one.
 *
 * @param core The core
 * @param slot Slot of the effect
 */
static void box_audio_effect_arrive(
    box_audio_core_t *core,
    uint32_t slot)
{
    box_audio_effect_t *fx = &core->effects[slot];
    box_audio_effect_apply(core, slot, true);
    box_audio_ramp_set(&fx->blend, fx->attached ? 0.0f : 1.0f);
    if (fx->attached) {
        box_audio_ramp_to(&fx->blend, 1, core->effect_fade);
    }
}

/** Put an effect that is not attached on its bus. Its kind starts at its first block: when
 * that is silent it starts at once, since its output would be silent either way. Otherwise it
 * fades in from the dry signal as after a move, so that enabling it does not click.
 *
 * @param core The core
 * @param slot Slot of the effect
 */
static void box_audio_effect_enter(
    box_audio_core_t *core,
    uint32_t slot)
{
    box_audio_effect_t *fx = &core->effects[slot];
    fx->entering = true;
    box_audio_effect_apply(core, slot, false);
    fx->entering = fx->attached;
    box_audio_ramp_set(&fx->blend, 1);
}

void box_audio_effects_init(
    box_audio_core_t *core)
{
    int32_t i;
    core->effect_fade = (int32_t)(BOX_AUDIO_EFFECT_FADE * 0.5f * core->sample_rate);
    for (i = 0; i < BOX_AUDIO_EFFECT_MAX; i ++) {
        box_audio_effect_t *fx = &core->effects[i];
        fx->bus = BOX_AUDIO_BUS_NONE;
        fx->key = BOX_AUDIO_BUS_NONE;
        fx->target_bus = BOX_AUDIO_BUS_NONE;
        fx->target_key = BOX_AUDIO_BUS_NONE;
        fx->idle = true;
        box_audio_ramp_set(&fx->blend, 1);
    }
}

bool box_audio_core_effect_memory(
    box_audio_core_t *core,
    uint32_t slot,
    float *data,
    int32_t floats)
{
    bool result = false;
    box_audio_effect_t *fx;
    if (!core || slot >= BOX_AUDIO_EFFECT_MAX || !data || floats <= 0 ||
        (core->effects[slot].memory && floats <= core->effects[slot].floats))
    {
        goto done;
    }

    fx = &core->effects[slot];
    fx->memory = data;
    fx->floats = floats;
    if (fx->target_kind && box_audio_effect_ready(core, fx, fx->target_kind)) {
        box_audio_effect_enter(core, slot);
    } else if (fx->attached && box_audio_effect_floats(fx->kind, core->sample_rate)) {
        fx->attached = false;
        box_audio_effect_place(core, slot);
    }

    result = true;
done:
    return result;
}

bool box_audio_core_effect_running(
    const box_audio_core_t *core,
    uint32_t slot)
{
    const box_audio_effect_t *fx = core && slot < BOX_AUDIO_EFFECT_MAX ?
        &core->effects[slot] : NULL;

    return fx && fx->attached && fx->kind != BOX_AUDIO_EFFECT_NONE && !fx->idle;
}

void box_audio_effect_command(
    box_audio_core_t *core,
    const box_audio_cmd_effect_t *cmd)
{
    box_audio_effect_t *fx;
    bool off;
    int32_t i;
    if (cmd->slot >= BOX_AUDIO_EFFECT_MAX || cmd->kind >= BOX_AUDIO_EFFECT_KINDS ||
        cmd->index >= BOX_AUDIO_EFFECT_SLOTS ||
        (cmd->bus >= BOX_AUDIO_BUS_MAX && cmd->bus != BOX_AUDIO_BUS_NONE) ||
        (cmd->key >= BOX_AUDIO_BUS_MAX && cmd->key != BOX_AUDIO_BUS_NONE))
    {
        box_audio_core_event(core, BOX_AUDIO_EVENT_IGNORED, BOX_AUDIO_CMD_EFFECT, 0);
        goto done;
    }

    fx = &core->effects[cmd->slot];
    off = cmd->kind == BOX_AUDIO_EFFECT_NONE || cmd->bus == BOX_AUDIO_BUS_NONE;
    fx->target_kind = off ? BOX_AUDIO_EFFECT_NONE : cmd->kind;
    fx->target_bus = off ? BOX_AUDIO_BUS_NONE : cmd->bus;
    fx->target_index = cmd->index;
    fx->target_key = cmd->key;
    for (i = 0; !off && i < BOX_AUDIO_EFFECT_PARAMS; i ++) {
        fx->params[i] = cmd->params[i];
        fx->base[i] = cmd->params[i];
    }

    if (!off) {
        box_audio_mods_changed(core, (int32_t)cmd->slot, -1);
    }

    if (fx->target_kind && !box_audio_effect_ready(core, fx, fx->target_kind)) {
        goto done;
    }

    if (!fx->attached || fx->entering) {
        if (fx->target_kind) {
            box_audio_effect_enter(core, cmd->slot);
        } else if (fx->entering) {
            fx->entering = false;
            box_audio_effect_apply(core, cmd->slot, false);
        }

        goto done;
    }

    if (fx->target_kind == fx->kind && fx->bus != BOX_AUDIO_BUS_NONE) {
        box_audio_effect_aim(core, fx);
    }

    if (fx->target_kind == fx->kind && fx->target_bus == fx->bus &&
        fx->target_index == fx->index)
    {
        fx->key = fx->target_key;
        if (fx->moving) {
            fx->moving = false;
            box_audio_ramp_to(&fx->blend, 1, core->effect_fade);
        }

        goto done;
    }

    if (fx->bus != BOX_AUDIO_BUS_NONE && !core->bus_active[fx->bus]) {
        fx->bus = BOX_AUDIO_BUS_NONE;
        fx->quiet = 0;
        box_audio_effect_place(core, cmd->slot);
    }

    if (!fx->moving) {
        fx->moving = true;
        box_audio_ramp_to(&fx->blend, 0, core->effect_fade);
    }

done:
    return;
}

void box_audio_effect_params_command(
    box_audio_core_t *core,
    const box_audio_cmd_effect_params_t *cmd)
{
    box_audio_effect_t *fx;
    int32_t i;
    if (cmd->slot >= BOX_AUDIO_EFFECT_MAX) {
        box_audio_core_event(core, BOX_AUDIO_EVENT_IGNORED, BOX_AUDIO_CMD_EFFECT_PARAMS, 0);
        goto done;
    }

    fx = &core->effects[cmd->slot];
    if (fx->target_kind == BOX_AUDIO_EFFECT_NONE || fx->target_kind != cmd->kind) {
        goto done;
    }

    for (i = 0; i < BOX_AUDIO_EFFECT_PARAMS; i ++) {
        fx->params[i] = cmd->params[i];
        fx->base[i] = cmd->params[i];
    }

    box_audio_effect_changed(core, cmd->slot);
    box_audio_mods_changed(core, (int32_t)cmd->slot, -1);

done:
    return;
}

void box_audio_effect_changed(
    box_audio_core_t *core,
    uint32_t slot)
{
    box_audio_effect_t *fx = &core->effects[slot];
    if (fx->attached && !fx->entering && fx->target_kind == fx->kind &&
        fx->kind != BOX_AUDIO_EFFECT_NONE && fx->bus != BOX_AUDIO_BUS_NONE)
    {
        box_audio_effect_aim(core, fx);
    }
}

void box_audio_effects_order(
    box_audio_core_t *core)
{
    uint32_t slot;
    for (slot = 0; slot < BOX_AUDIO_EFFECT_MAX; slot ++) {
        box_audio_effect_t *fx = &core->effects[slot];
        if (fx->attached && fx->moving && fx->bus != BOX_AUDIO_BUS_NONE &&
            !core->bus_active[fx->bus])
        {
            fx->bus = BOX_AUDIO_BUS_NONE;
            fx->quiet = 0;
            box_audio_effect_place(core, slot);
        }
    }
}

/** Check whether a block of input is silent.
 *
 * @param l Left samples
 * @param r Right samples
 * @param frames Frames of the block
 * @return Whether every sample is under BOX_AUDIO_EFFECT_FLOOR
 */
static bool box_audio_effect_silent(
    const float *l,
    const float *r,
    int32_t frames)
{
    bool result = true;
    int32_t i;
    for (i = 0; i < frames && result; i ++) {
        float a = l[i] < 0 ? -l[i] : l[i], b = r[i] < 0 ? -r[i] : r[i];
        result = a < BOX_AUDIO_EFFECT_FLOOR && b < BOX_AUDIO_EFFECT_FLOOR;
    }

    return result;
}

/** Delay the dry signal of a kind with latency by it, through the dry ring of its effect.
 *
 * @param k The kind
 * @param fx The effect
 * @param l Left dry samples, in place, NULL for silence into a tail
 * @param r Right dry samples
 * @param out_l Receives the left delayed samples
 * @param out_r Receives the right delayed samples
 * @param frames Frames of the stretch
 */
static void box_audio_effect_late(
    const box_audio_effect_def_t *k,
    box_audio_effect_t *fx,
    const float *l,
    const float *r,
    float *out_l,
    float *out_r,
    int32_t frames)
{
    uint32_t late = (uint32_t)k->latency(fx), mask = BOX_AUDIO_EFFECT_LATENCY - 1;
    int32_t i;
    for (i = 0; i < frames; i ++) {
        uint32_t at = fx->dry_pos & mask, from = (fx->dry_pos - late) & mask;
        float dl = fx->dry[0][from], dr = fx->dry[1][from];
        fx->dry[0][at] = l ? l[i] : 0.0f;
        fx->dry[1][at] = r ? r[i] : 0.0f;
        out_l[i] = dl;
        out_r[i] = dr;
        fx->dry_pos ++;
    }
}

/** Mix the wet output of a kind with the dry signal at its wet level, then blend the result
 * with the dry signal. A wet level of 1 gives the wet signal exactly and one of 0 the dry one,
 * and so does a blend.
 *
 * @param fx The effect
 * @param k Its kind
 * @param dry_l Left dry samples, NULL for silence
 * @param dry_r Right dry samples
 * @param l Left wet samples, the output
 * @param r Right wet samples
 * @param frames Frames of the stretch
 * @param blend Whether the blend of the effect moves or is not 1
 */
static void box_audio_effect_mix_out(
    box_audio_effect_t *fx,
    const box_audio_effect_def_t *k,
    const float *dry_l,
    const float *dry_r,
    float *l,
    float *r,
    int32_t frames,
    bool blend)
{
    int32_t i, run = k->mix >= 0 ? box_audio_ramp_run(&fx->mix, frames) : 0;
    run = blend ? box_audio_ramp_join(&fx->blend, run, frames) : run;
    for (i = 0; i < frames; i ++) {
        float w = k->mix >= 0 ? box_audio_ramp_at(&fx->mix, i, run) : 1.0f;
        float b = blend ? box_audio_ramp_at(&fx->blend, i, run) : 1.0f;
        float a = dry_l ? dry_l[i] : 0.0f, c = dry_r ? dry_r[i] : 0.0f;
        if (w != 1.0f) {
            l[i] = a * (1 - w) + l[i] * w;
            r[i] = c * (1 - w) + r[i] * w;
        }

        if (b != 1.0f) {
            l[i] = a + (l[i] - a) * b;
            r[i] = c + (r[i] - c) * b;
        }
    }
}

/** Fade the input of a stretch of an effect in by its feed.
 *
 * @param fx The effect
 * @param l Left samples, in place
 * @param r Right samples
 * @param frames Frames of the stretch
 */
static void box_audio_effect_feed(
    box_audio_effect_t *fx,
    float *l,
    float *r,
    int32_t frames)
{
    int32_t i, run = box_audio_ramp_run(&fx->feed, frames);
    float g = fx->feed.value;
    for (i = 0; i < run; i ++) {
        g = box_audio_ramp_next(&fx->feed);
        l[i] *= g;
        r[i] *= g;
    }

    for (; g != 1.0f && i < frames; i ++) {
        l[i] *= g;
        r[i] *= g;
    }
}

/** Fade the wet signal of a stretch of an effect by the fade of its swap, to silence or to
 * the dry signal.
 *
 * @param fx The effect
 * @param k Its kind
 * @param dry_l Left dry samples, NULL for silence
 * @param dry_r Right dry samples
 * @param l Left wet samples, in place
 * @param r Right wet samples
 * @param frames Frames of the stretch
 */
static void box_audio_effect_fade(
    box_audio_effect_t *fx,
    const box_audio_effect_def_t *k,
    const float *dry_l,
    const float *dry_r,
    float *l,
    float *r,
    int32_t frames)
{
    int32_t i, run = box_audio_ramp_run(&fx->fade, frames);
    for (i = 0; i < frames && (i < run || fx->fade.value != 1.0f); i ++) {
        float g = i < run ? box_audio_ramp_next(&fx->fade) : fx->fade.value;
        if (k->swap_dry && dry_l) {
            l[i] = dry_l[i] + (l[i] - dry_l[i]) * g;
            r[i] = dry_r[i] + (r[i] - dry_r[i]) * g;
        } else {
            l[i] *= g;
            r[i] *= g;
        }
    }
}

/** Let the kind of an effect render the wet signal of a stretch in place, its input faded in
 * when it fades and its output faded around a swap, split where the fade out of a swap ends
 * to reshape it there.
 *
 * Once its input was silent over its tail and it decayed, it goes idle with a clear dry ring.
 *
 * @param core The core
 * @param fx The effect
 * @param k Its kind
 * @param dry_l Left dry samples, NULL for silence or when its wet signal does not fade
 * @param dry_r Right dry samples
 * @param l Left samples
 * @param r Right samples
 * @param frames Frames of the stretch
 * @param silent Whether the input is silent
 */
static void box_audio_effect_wet(
    box_audio_core_t *core,
    box_audio_effect_t *fx,
    const box_audio_effect_def_t *k,
    const float *dry_l,
    const float *dry_r,
    float *l,
    float *r,
    int32_t frames,
    bool silent)
{
    int32_t i, at, run;
    bool fades;
    for (at = 0; at < frames; at += run) {
        box_audio_effect_swapped(core, fx, k);
        fades = fx->fade.left > 0 || fx->fade.value != 1.0f;
        run = fx->swap && fx->fade.left > 0 ?
            box_audio_ramp_run(&fx->fade, frames - at) : frames - at;
        box_audio_effect_feed(fx, l + at, r + at, run);
        k->render(core, fx, l + at, r + at, run);
        if (fades) {
            box_audio_effect_fade(fx, k, dry_l ? dry_l + at : NULL, dry_r ? dry_r + at : NULL,
                l + at, r + at, run);
        }
    }

    box_audio_effect_swapped(core, fx, k);
    if (silent && k->decay && fx->quiet >= (k->tail ? k->tail(core, fx) : 0) &&
        k->decay(core, fx))
    {
        fx->idle = true;
        box_audio_ramp_set(&fx->feed, 1);
        for (i = 0; i < BOX_AUDIO_EFFECT_LATENCY; i ++) {
            fx->dry[0][i] = 0;
            fx->dry[1][i] = 0;
        }

        if (fx->swap) {
            fx->swap = false;
            k->reshape(core, fx);
        }

        box_audio_ramp_set(&fx->fade, 1);
    }
}

/** Run an effect over a stretch of its bus, in place, or skip it when it decayed and nothing
 * comes in. Its wet output is mixed with its input by its wet level and its blend; a frame at
 * a blend of 1 is its output exactly, so the output does not depend on where a block ends.
 *
 * @param core The core
 * @param slot Slot of the effect
 * @param l Left samples
 * @param r Right samples
 * @param frames Frames of the stretch
 */
static void box_audio_effect_run(
    box_audio_core_t *core,
    uint32_t slot,
    float *l,
    float *r,
    int32_t frames)
{
    box_audio_effect_t *fx = &core->effects[slot];
    const box_audio_effect_def_t *k = box_audio_effect_kind(fx->kind);
    bool silent = (k->decay || fx->entering) && box_audio_effect_silent(l, r, frames);
    bool blend, dry;
    int32_t i;
    if (fx->entering) {
        fx->entering = false;
        box_audio_effect_begin(core, fx, !silent);
        if (!silent) {
            box_audio_ramp_set(&fx->blend, 0);
            box_audio_ramp_to(&fx->blend, 1, core->effect_fade);
        }

        silent = silent && k->decay;
    }

    blend = fx->blend.left > 0 || fx->blend.value != 1.0f;
    if (fx->idle && silent) {
        box_audio_effect_settle(fx, k);
        if (k->rest) {
            k->rest(core, fx, frames);
        }

        box_audio_ramp_set(&fx->mix, fx->mix.target);
        box_audio_ramp_set(&fx->feed, fx->feed.target);
        box_audio_ramp_skip(&fx->blend, frames);
    } else {
        fx->idle = false;
        fx->quiet = !silent ? 0 : (fx->quiet < (1 << 30) ? fx->quiet + frames : fx->quiet);
        dry = blend || k->latency || (k->mix >= 0 &&
            (fx->mix.left > 0 || fx->mix.value != 1.0f)) || (k->swap_dry &&
            (fx->swap || fx->fade.left > 0 || fx->fade.value != 1.0f));
        if (k->latency) {
            box_audio_effect_late(k, fx, l, r, core->effect_l, core->effect_r, frames);
        } else {
            for (i = 0; dry && i < frames; i ++) {
                core->effect_l[i] = l[i];
                core->effect_r[i] = r[i];
            }
        }

        box_audio_effect_wet(core, fx, k, dry ? core->effect_l : NULL,
            dry ? core->effect_r : NULL, l, r, frames, silent);
        if (dry) {
            box_audio_effect_mix_out(fx, k, core->effect_l, core->effect_r, l, r, frames,
                blend);
        } else if (k->mix >= 0) {
            box_audio_ramp_skip(&fx->mix, frames);
        }
    }
}

/** Add a stretch of the tail of an effect whose bus went to the master, faded out by its
 * blend.
 *
 * @param core The core
 * @param slot Slot of the effect
 * @param l Left samples of the master
 * @param r Right samples of the master
 * @param frames Frames of the stretch
 */
static void box_audio_effect_tail(
    box_audio_core_t *core,
    uint32_t slot,
    float *l,
    float *r,
    int32_t frames)
{
    box_audio_effect_t *fx = &core->effects[slot];
    const box_audio_effect_def_t *k = box_audio_effect_kind(fx->kind);
    float late_l[BOX_AUDIO_CORE_BLOCK], late_r[BOX_AUDIO_CORE_BLOCK];
    int32_t i;
    if (!fx->idle) {
        for (i = 0; i < frames; i ++) {
            core->effect_l[i] = 0;
            core->effect_r[i] = 0;
        }

        if (k->latency) {
            box_audio_effect_late(k, fx, NULL, NULL, late_l, late_r, frames);
        }

        fx->quiet = fx->quiet < (1 << 30) ? fx->quiet + frames : fx->quiet;
        box_audio_effect_wet(core, fx, k, NULL, NULL, core->effect_l, core->effect_r, frames,
            true);
        box_audio_effect_mix_out(fx, k, k->latency ? late_l : NULL,
            k->latency ? late_r : NULL, core->effect_l, core->effect_r, frames, false);
        box_audio_ramp_mix2(&fx->blend, l, r, core->effect_l, core->effect_r, frames);
    }
}

/** Run an effect over a run of the buses in stretches between the updates of the modulators
 * that give it params, as an insert of its bus or as a tail on the master.
 *
 * At the end of the run, an effect that blended out of its place, or a tail that decayed or
 * faded out, applies its target.
 *
 * @param core The core
 * @param slot Slot of the effect
 * @param l Left samples of the bus
 * @param r Right samples of the bus
 * @param frames Frames of the run
 * @param tail Whether it runs as a tail
 */
static void box_audio_effect_points(
    box_audio_core_t *core,
    uint32_t slot,
    float *l,
    float *r,
    int32_t frames,
    bool tail)
{
    box_audio_effect_t *fx = &core->effects[slot];
    uint64_t clock = core->now;
    int32_t from, to, next;
    for (from = 0; from < frames; from = to) {
        core->now = clock + (uint64_t)from;
        next = box_audio_mods_effect_next(core, slot);
        while (next <= from) {
            box_audio_mods_effect_take(core, slot);
            next = box_audio_mods_effect_next(core, slot);
        }

        to = next < frames ? next : frames;
        if (tail) {
            box_audio_effect_tail(core, slot, l + from, r + from, to - from);
        } else {
            box_audio_effect_run(core, slot, l + from, r + from, to - from);
        }
    }

    if (tail ? fx->idle || (fx->blend.left == 0 && fx->blend.value == 0) :
        fx->moving && fx->blend.left == 0 && fx->blend.value == 0)
    {
        box_audio_effect_arrive(core, slot);
    }

    core->now = clock;
}

void box_audio_effects_render(
    box_audio_core_t *core,
    uint32_t bus,
    float *l,
    float *r,
    int32_t frames)
{
    uint64_t mask = core->bus_effects[bus];
    uint8_t list[BOX_AUDIO_EFFECT_MAX];
    int32_t count = 0, i;
    uint32_t index, s;
    for (index = 0; mask && index < BOX_AUDIO_EFFECT_SLOTS; index ++) {
        for (s = 0; s < BOX_AUDIO_EFFECT_MAX && (mask >> s); s ++) {
            if (((mask >> s) & 1) && core->effects[s].index == index) {
                list[count ++] = (uint8_t)s;
            }
        }
    }

    for (i = 0; i < count; i ++) {
        const box_audio_effect_t *fx = &core->effects[list[i]];
        if (fx->attached && fx->bus == bus) {
            box_audio_effect_points(core, list[i], l, r, frames, false);
        }
    }

    mask = bus == 0 ? core->effect_tails : 0;
    for (s = 0; s < BOX_AUDIO_EFFECT_MAX && (mask >> s); s ++) {
        const box_audio_effect_t *fx = &core->effects[s];
        if (((mask >> s) & 1) && fx->attached && fx->bus == BOX_AUDIO_BUS_NONE) {
            box_audio_effect_points(core, s, l, r, frames, true);
        }
    }
}
