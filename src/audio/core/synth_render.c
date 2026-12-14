/**
 * @file audio/core/synth_render.c
 * @brief The render of the synth source in runs: its envelopes, LFOs and glide into the
 * buffers of a run, a kernel per layer for its oscillators, wavetables, strings, bows and unison
 * voices, then a loop per run for its drive, its filter or comb filter and its output.
 */

#include "synth_wave.h"

/** Advance the glide of a source by a frame: every oscillator moves by its factor, and the end
 * of its sweep with it.
 *
 * @param src The source
 */
static void box_audio_synth_glide_next(
    box_audio_synth_source_t *src)
{
    int32_t l;
    for (l = 0; l < src->layers; l ++) {
        box_audio_synth_osc_t *o = &src->part[l]->osc;
        o->inc = o->inc * o->glide;
        o->inc = o->inc < src->inc_max ? o->inc : src->inc_max;
        if (o->sweep > 0) {
            o->inc_end = o->inc_end * o->glide;
            o->inc_end = o->inc_end < src->inc_max ? o->inc_end : src->inc_max;
        }
    }

    if (-- src->glide_left == 0 && src->modulated) {
        box_audio_synth_limits(src);
    }
}

/** Whether the oscillator of a layer advances over a run: always, but that of a string only
 * while one of its strings rings.
 *
 * @param part The part of the layer
 * @return Whether it advances
 */
static bool box_audio_synth_advances(
    const box_audio_synth_part_t *part)
{
    const box_audio_synth_string_t *s = part->string;
    bool result = s == NULL;
    for (; s && !result; s = s->next) {
        result = s->ringing;
    }

    return result;
}

/** Move the turns per frame of each oscillator of a source over the frames of a run after the
 * first into the buffers of the run: its glide before each frame, the glide of its first
 * frame already moved, and its sweep after each frame it advances.
 *
 * @param src The source
 * @param run The run
 * @param n Frames of the run, through which a glide that runs goes on
 */
static void box_audio_synth_glide_run(
    box_audio_synth_source_t *src,
    box_audio_synth_run_t *run,
    int32_t n)
{
    bool glide = src->glide_left > 0, sweep;
    double inc, end;
    int32_t l, j;
    for (l = 0; l < src->layers; l ++) {
        box_audio_synth_osc_t *o = &src->part[l]->osc;
        sweep = o->sweep > 0 && box_audio_synth_advances(src->part[l]);
        inc = o->inc;
        end = o->inc_end;
        for (j = 0; j < n; j ++) {
            if (j > 0 && glide) {
                inc = inc * o->glide;
                inc = inc < src->inc_max ? inc : src->inc_max;
                if (o->sweep > 0) {
                    end = end * o->glide;
                    end = end < src->inc_max ? end : src->inc_max;
                }
            }

            run->inc[l][j] = inc;
            if (sweep && o->sweep > 0) {
                o->sweep --;
                inc = o->sweep ? inc * o->ratio : end;
            }
        }

        o->inc = inc;
        o->inc_end = end;
    }

    if (glide) {
        src->glide_left -= n - 1;
    }
}

/** Advance the LFOs of a source by a control block, through their delays, fades and phases,
 * and its pitch envelopes, and aim every destination at their values at the end of the
 * block.
 *
 * @param src The source
 * @param rate Frames per second
 */
static void box_audio_synth_lfo_block(
    box_audio_synth_source_t *src,
    float rate)
{
    float raw;
    double t;
    int32_t k;
    for (k = 0; k < src->lfos; k ++) {
        box_audio_synth_mod_t *m = &src->lfo[k];
        if (m->delay > 0) {
            m->delay -= BOX_AUDIO_SYNTH_CONTROL;
        } else {
            m->gain = m->gain + m->fade_step < 1 ? m->gain + m->fade_step : 1.0f;
            t = m->phase + m->inc;
            if (t >= 1) {
                t -= (double)(int64_t)t;
                if (m->wave == BOX_AUDIO_SYNTH_LFO_RANDOM) {
                    m->held = box_audio_noise(&src->lfo_rng);
                }
            }

            m->phase = t;
        }

        raw = box_audio_synth_lfo_wave(m);
        m->value = m->smooth ? m->value + (raw - m->value) * src->lfo_smooth : raw;
    }

    if (src->bends) {
        box_audio_synth_bend_block(src);
    }

    if (src->drifts) {
        box_audio_synth_drift_block(src, rate);
    }

    box_audio_synth_lfo_aim(src, rate, false);
}

/** Step a destination of the LFOs over the frames of a run toward its aim.
 *
 * @param value The destination, at its value of the last frame of the run
 * @param step Its change per frame
 * @param out Receives its value for each frame
 * @param n Frames of the run
 */
static inline void box_audio_synth_ramp_run(
    double *value,
    double step,
    double *out,
    int32_t n)
{
    double v = *value;
    int32_t j;
    for (j = 0; j < n; j ++) {
        v += step;
        out[j] = v;
    }

    *value = v;
}

/** Step a destination of the LFOs of single precision over the frames of a run toward its aim.
 *
 * @param value The destination, at its value of the last frame of the run
 * @param step Its change per frame
 * @param out Receives its value for each frame
 * @param n Frames of the run
 */
static inline void box_audio_synth_ramp_run_f(
    float *value,
    float step,
    float *out,
    int32_t n)
{
    float v = *value;
    int32_t j;
    for (j = 0; j < n; j ++) {
        v += step;
        out[j] = v;
    }

    *value = v;
}

/** Step every destination of the LFOs of a source over the frames of a run toward its aim,
 * into the buffers of the run.
 *
 * @param src The source, with LFOs
 * @param run The run
 * @param n Frames of the run
 */
static void box_audio_synth_lfo_run(
    box_audio_synth_source_t *src,
    box_audio_synth_run_t *run,
    int32_t n)
{
    double drift[BOX_AUDIO_SYNTH_RUN];
    int32_t l, k, j;
    for (l = 0; l < src->layers; l ++) {
        box_audio_synth_osc_t *o = &src->part[l]->osc;
        box_audio_synth_unison_t *u = &src->part[l]->unison;
        box_audio_synth_ramp_run(&o->vibrato, o->vibrato_step, run->vibrato[l], n);
        box_audio_synth_ramp_run(&o->width, o->width_step, run->width[l], n);
        box_audio_synth_ramp_run_f(&o->tremolo, o->tremolo_step, run->tremolo[l], n);
        if (o->synced) {
            box_audio_synth_ramp_run(&o->sync, o->sync_step, run->sync[l], n);
        }

        if (o->table) {
            box_audio_synth_ramp_run(&o->position_lfo, o->position_step, run->position[l], n);
        }

        for (k = 0; src->drifts && k < u->voices && u->voices > 1; k ++) {
            box_audio_synth_ramp_run(&u->drift[k], u->drift_step[k], drift, n);
            for (j = 0; j < n; j ++) {
                run->drift[l][j][k] = drift[j];
            }
        }
    }

    box_audio_synth_ramp_run_f(&src->tremolo, src->tremolo_step, run->amp, n);
    if (src->panned) {
        box_audio_synth_ramp_run_f(&src->pan_l, src->pan_l_step, run->pan_l, n);
        box_audio_synth_ramp_run_f(&src->pan_r, src->pan_r_step, run->pan_r, n);
    }
}

/** Advance the envelopes that only the routes of a source use by a frame: the mod envelope,
 * and the filter envelope when the filter does not advance it.
 *
 * @param src The source, with routes
 */
static inline void box_audio_synth_route_envs_next(
    box_audio_synth_source_t *src)
{
    if (src->menv_on) {
        box_audio_synth_env_next(&src->menv);
    }

    if (src->fenv_routed) {
        box_audio_synth_env_next(&src->fenv);
    }
}

/** Advance an envelope over frames of a run, the frames inside a linear segment in one loop.
 *
 * @param e The envelope
 * @param out Receives the level of each frame
 * @param from First frame
 * @param n End of the frames
 * @return The first of the frames after which it is done, n while it plays on
 */
static int32_t box_audio_synth_env_run(
    box_audio_synth_env_t *e,
    float *out,
    int32_t from,
    int32_t n)
{
    int32_t result = n, j = from, k;
    float v, step;
    while (j < n) {
        if (e->left > 1 && !e->curved) {
            k = e->left - 1 < n - j ? e->left - 1 : n - j;
            e->left -= k;
            v = e->value;
            step = e->step;
            for (; k > 0; k --) {
                v = v + step;
                out[j ++] = v;
            }

            e->value = v;
        } else {
            out[j] = box_audio_synth_env_step(e);
            if (e->segment >= BOX_AUDIO_SYNTH_DONE && result == n) {
                result = j;
            }

            j ++;
        }
    }

    return result;
}

/** Advance the envelopes a source uses over frames of a run.
 *
 * @param src The source
 * @param run The run, which receives the level of each envelope for each frame
 * @param from First frame
 * @param n End of the frames
 * @return The end of the frames through which one of them plays, from when none does
 */
static int32_t box_audio_synth_envs_run(
    box_audio_synth_source_t *src,
    box_audio_synth_run_t *run,
    int32_t from,
    int32_t n)
{
    int32_t result = from, l, end;
    if (src->envs & 1u) {
        result = box_audio_synth_env_run(&src->env, run->levels[0], from, n);
    }

    for (l = 0; l < src->layers; l ++) {
        if (src->envs & (2u << l)) {
            end = box_audio_synth_env_run(&src->part[l]->env, run->levels[l + 1], from, n);
            result = end > result ? end : result;
        }
    }

    return result;
}

/** Render a frame of a string that rings and advance it.
 *
 * A string follows the turns per frame it is given, glides, sweeps and vibrato included: tuned
 * cheaply every frame and exactly every BOX_AUDIO_SYNTH_STRING_RETUNE frames while it moves,
 * never at a steady pitch. A period under BOX_AUDIO_SYNTH_STRING_SILENCE leaves src->ringing.
 *
 * Per frame the frame out of the delay line goes through the lowpass (b0, b1, b0), the
 * allpass and the gain of the loop back into it; during the crossfade of a crossing the old
 * read point too, and the sample and the frame back into the line move from it to the new.
 *
 * @param src The source
 * @param s The string, ringing
 * @param rings_free Whether its layer has no envelope, so it counts in ringing_free
 * @param inc Turns of the frame
 * @return The sample, the frame out of the delay line
 */
static inline float box_audio_synth_string_ring(
    box_audio_synth_source_t *src,
    box_audio_synth_string_t *s,
    bool rings_free,
    double inc)
{
    const int32_t mask = BOX_AUDIO_SYNTH_STRING_FRAMES - 1;
    float x, f, a, m;
    if (inc != s->inc) {
        box_audio_synth_string_move(s, inc);
    }

    x = s->line[(s->write - s->delay) & mask];
    f = s->b0 * (x + s->x2) + s->b1 * s->x1;
    a = box_audio_clean(s->c * (f - s->a1) + s->f1);
    s->x2 = s->x1;
    s->x1 = x;
    s->f1 = f;
    s->a1 = a;
    if (s->fade > 0) {
        float xo = s->line[(s->write - s->delay_old) & mask], fo, ao, w;
        fo = s->b0 * (xo + s->x2_old) + s->b1 * s->x1_old;
        ao = box_audio_clean(s->c_old * (fo - s->a1_old) + s->f1_old);
        s->x2_old = s->x1_old;
        s->x1_old = xo;
        s->f1_old = fo;
        s->a1_old = ao;
        w = (float)s->fade * (1.0f / (BOX_AUDIO_SYNTH_STRING_FADE + 1));
        x += (xo - x) * w;
        a += (ao - a) * w;
        s->fade --;
    }

    s->line[s->write] = box_audio_clean(s->gain * a);
    s->write = (s->write + 1) & mask;
    m = x < 0 ? -x : x;
    s->peak = m > s->peak ? m : s->peak;
    if (-- s->window <= 0) {
        if (s->peak < BOX_AUDIO_SYNTH_STRING_SILENCE) {
            s->ringing = false;
            src->ringing --;
            src->ringing_free -= rings_free;
        }

        s->peak = 0;
        s->window = s->delay + 2;
    }

    return x;
}

/** Render a frame of the string of a pluck layer of one voice and advance it and its
 * oscillator, while it rings.
 *
 * @param src The source
 * @param part The part of the string
 * @param inc Turns of the frame: the inc of its oscillator, or that times its vibrato
 * @return The sample, 0 once the string is silent
 */
static inline float box_audio_synth_string_next(
    box_audio_synth_source_t *src,
    box_audio_synth_part_t *part,
    double inc)
{
    box_audio_synth_string_t *s = part->string;
    box_audio_synth_osc_t *o = &part->osc;
    float x = 0;
    if (s->ringing) {
        x = box_audio_synth_string_ring(src, s, o->env == BOX_AUDIO_SYNTH_ENV_FREE, inc);
        box_audio_synth_osc_advance(o, inc);
    }

    return x;
}

/** Move the bow of a bowed layer a frame toward the pressure, speed and position it aims at.
 *
 * @param b The bow
 */
static inline void box_audio_synth_bow_next(
    box_audio_synth_bow_t *b)
{
    b->pressure_play = box_audio_clean(b->pressure_play +
        (b->pressure_aim - b->pressure_play) * b->smooth);
    b->speed_play = box_audio_clean(b->speed_play + (b->speed_aim - b->speed_play) * b->smooth);
    b->position_play += (b->position_aim - b->position_play) * b->smooth;
    b->slope = BOX_AUDIO_SYNTH_BOW_SLOPE - BOX_AUDIO_SYNTH_BOW_SLOPE_RANGE * b->pressure_play;
}

/** Render a frame of a bowed string that rings and advance it. The waves that arrive at the bow,
 * from the bridge through its lowpass and gain and from the nut, both inverted, sum to the
 * velocity of the string there.
 *
 * The difference of the velocity of the bow to it goes through the friction curve, which sticks or
 * slips, and what the bow adds, with the noise of the hair, goes out to both sides. The slope of
 * the friction is over the velocity of the bow, so the motion scales with it.
 *
 * The bow touches the string while the level of the envelope is over 0, with a contact that rises
 * up to BOX_AUDIO_SYNTH_BOW_LIFT. A window of a period without the bow whose peak is under
 * BOX_AUDIO_SYNTH_STRING_SILENCE leaves src->ringing and src->bowing.
 *
 * @param src The source
 * @param b The bow of its layer
 * @param s The string, ringing
 * @param inc Turns of the frame
 * @param level Level of the envelope of its layer, which the speed of the bow follows
 * @return The sample: the wave at the bridge less BOX_AUDIO_SYNTH_BOW_NOTCH of it a bow position
 * earlier, which notches the harmonics at the multiples of 1 / position
 */
static inline float box_audio_synth_bow_ring(
    box_audio_synth_source_t *src,
    const box_audio_synth_bow_t *b,
    box_audio_synth_string_t *s,
    double inc,
    float level)
{
    const int32_t mask = BOX_AUDIO_SYNTH_STRING_FRAMES - 1;
    float xb, xn, xo, rb, rn, v, dv, t, r, j = 0, contact, m;
    double db, dn;
    if (inc != s->inc || b->pressure_play != s->pressure) {
        box_audio_synth_bow_move(s, inc, b->pressure_play);
    }

    db = (double)b->position_play * s->loop;
    db = db > BOX_AUDIO_SYNTH_BOW_DELAY_MIN ? db : BOX_AUDIO_SYNTH_BOW_DELAY_MIN;
    dn = s->loop - db;
    dn = dn > BOX_AUDIO_SYNTH_BOW_DELAY_MIN ? (dn < BOX_AUDIO_SYNTH_BOW_DELAY_MAX ? dn :
        BOX_AUDIO_SYNTH_BOW_DELAY_MAX) : BOX_AUDIO_SYNTH_BOW_DELAY_MIN;
    xb = box_audio_lagrange(s->bridge, mask, s->write, db);
    xn = box_audio_lagrange(s->line, mask, s->write, dn);
    xo = xb - BOX_AUDIO_SYNTH_BOW_NOTCH *
        box_audio_lagrange(s->bridge, mask, s->write, db + db);
    s->lp = box_audio_clean(s->lp + s->a * (xb - s->lp));
    rb = -s->gain * s->lp;
    rn = -xn;
    contact = level * (1.0f / BOX_AUDIO_SYNTH_BOW_LIFT);
    contact = contact < 1 ? contact : 1.0f;
    if (contact > 0) {
        v = BOX_AUDIO_SYNTH_BOW_VELOCITY * b->speed_play * level;
        dv = v - (rb + rn);
        r = BOX_AUDIO_SYNTH_BOW_SLIP;
        if (v > 0) {
            t = dv * b->slope / v;
            t = (t < 0 ? -t : t) + 0.75f;
            t *= t;
            r = 1.0f / (t * t);
            r = r < BOX_AUDIO_SYNTH_BOW_STICK ? (r > BOX_AUDIO_SYNTH_BOW_SLIP ? r :
                BOX_AUDIO_SYNTH_BOW_SLIP) : BOX_AUDIO_SYNTH_BOW_STICK;
        }

        j = contact * dv * r;
        if (b->noise > 0) {
            j += b->noise * v * box_audio_noise(&src->rng);
        }

        s->bowed = true;
    }

    s->line[s->write] = box_audio_clean(rb + j);
    s->bridge[s->write] = box_audio_clean(rn + j);
    s->write = (s->write + 1) & mask;
    m = xb < 0 ? -xb : xb;
    s->peak = m > s->peak ? m : s->peak;
    if (-- s->window <= 0) {
        if (!s->bowed && s->peak < BOX_AUDIO_SYNTH_STRING_SILENCE) {
            s->ringing = false;
            src->ringing --;
            src->bowing --;
        }

        s->peak = 0;
        s->bowed = false;
        s->window = (int32_t)s->period + 2;
    }

    return box_audio_dc_next(&s->dc, xo, b->dc) * BOX_AUDIO_SYNTH_BOW_LEVEL;
}

/** Render a frame of the string of a bowed layer of one voice and advance it, its bow and its
 * oscillator, while it rings. Its sample is not times the level of its envelope, which is the
 * speed of its bow instead.
 *
 * @param src The source
 * @param part The part of the string
 * @param inc Turns of the frame: the inc of its oscillator, or that times its vibrato
 * @param level Level of the envelope of the layer
 * @return The sample, 0 once the string is silent
 */
static inline float box_audio_synth_bowed_next(
    box_audio_synth_source_t *src,
    box_audio_synth_part_t *part,
    double inc,
    float level)
{
    box_audio_synth_string_t *s = part->string;
    float x = 0;
    if (s->ringing) {
        box_audio_synth_bow_next(&part->bow);
        x = box_audio_synth_bow_ring(src, &part->bow, s, inc, level);
        box_audio_synth_osc_advance(&part->osc, inc);
    }

    return x;
}

/** Whether a source with strings plays on: while one of its envelopes plays, unless every
 * layer is a string and all of them, those of every unison voice, are silent, and while a
 * string without an envelope or a bowed string rings.
 *
 * @param src The source, with strings
 * @param envs Whether one of its envelopes plays
 * @return Whether it plays on
 */
static inline bool box_audio_synth_strings_play(
    const box_audio_synth_source_t *src,
    bool envs)
{
    bool result = envs || src->ringing_free > 0 || src->bowing > 0;
    if (src->strings == src->layers && !src->ringing) {
        result = false;
    }

    return result;
}

/** Turns per frame of an oscillator with the vibrato of the LFOs, under the top.
 *
 * @param src The source
 * @param inc Turns per frame of the oscillator
 * @param vibrato The vibrato of its layer for the frame
 * @return The turns
 */
static inline double box_audio_synth_osc_inc(
    const box_audio_synth_source_t *src,
    double inc,
    double vibrato)
{
    inc *= vibrato;

    return inc < src->inc_max ? inc : src->inc_max;
}

/** Turns per frame of a unison voice of a layer: those of its oscillator times the detune and
 * the drift of the voice, under the top.
 *
 * @param src The source
 * @param u The unison voices of the layer
 * @param k The voice
 * @param inc Turns of the frame of the oscillator
 * @param drift Factor of the pitch of each voice from its drift for the frame, with drift
 * @return The turns
 */
static inline double box_audio_synth_voice_inc(
    const box_audio_synth_source_t *src,
    const box_audio_synth_unison_t *u,
    int32_t k,
    double inc,
    const double *drift)
{
    double dt = inc * u->detune[k];
    if (src->drifts) {
        dt *= drift[k];
    }

    return dt < src->inc_max ? dt : src->inc_max;
}

/** Turns per frame an oscillator moves at under modulation, for its polyBLEP and polyBLAMP.
 *
 * The change of its modulated phase since the last frame, wrapped into -0.5..0.5 so that a
 * phase moving backwards is a negative speed and not nearly a turn, as a magnitude under the
 * top. A speed of 0 takes neither correction, so nothing divides by it.
 *
 * @param src The source
 * @param d Change of the phase in turns, its inc plus the change of its modulation
 * @return The magnitude of the speed, 0..inc_max
 */
static inline double box_audio_synth_speed(
    const box_audio_synth_source_t *src,
    double d)
{
    d -= (double)(int64_t)d;
    d = d >= 0.5 ? d - 1 : (d < -0.5 ? d + 1 : d);
    d = d < 0 ? -d : d;

    return d < src->inc_max ? d : src->inc_max;
}

/** Render a frame of the unison voices of a layer and advance them, with the phase of its
 * oscillator.
 *
 * @param src The source
 * @param part The part of the layer, with more than one voice
 * @param shift Turns added to the phase of every voice, its modulation and feedback
 * Each voice has a sub of its own when the layer has one, from the phase of the voice without
 * the shift.
 *
 * @param inc Turns of the frame of its oscillator: its inc, or that times its vibrato
 * @param width Square: share of the period it is high
 * @param ratio Ratio of a synced wave to its oscillator
 * @param drift Factor of the pitch of each voice from its drift for the frame, with drift
 * @param left Receives the left sample
 * @param right Receives the right sample
 * @param sub Receives the mean of the subs on both channels, 0 without a sub
 */
static inline void box_audio_synth_unison_next(
    box_audio_synth_source_t *src,
    box_audio_synth_part_t *part,
    double shift,
    double inc,
    double width,
    double ratio,
    const double *drift,
    float *left,
    float *right,
    float *sub)
{
    box_audio_synth_osc_t *o = &part->osc;
    box_audio_synth_unison_t *u = &part->unison;
    float l = 0, r = 0, sl = 0, sr = 0, x, y;
    double dt, t;
    int32_t k;
    for (k = 0; k < u->voices; k ++) {
        dt = box_audio_synth_voice_inc(src, u, k, inc, drift);
        if (o->synced) {
            x = box_audio_synth_sync(o, u->phase[k], dt, ratio, width, shift, 0, &src->rng);
        } else {
            t = shift != 0 ? box_audio_synth_wrap(u->phase[k] + shift) : u->phase[k];
            x = box_audio_synth_wave(o, o->wave, t, dt, width, &src->rng);
        }

        if (part->color.sections) {
            x = box_audio_synth_color_next(&part->color, k, x);
        }

        l += x * u->left[k];
        r += x * u->right[k];
        if (o->sub != 0) {
            y = o->sub * box_audio_synth_sub(u->phase[k], u->wraps[k], o->sub_octave, dt);
            sl += y * u->left[k];
            sr += y * u->right[k];
        }

        t = u->phase[k] + dt;
        u->wraps[k] += t >= 1;
        u->phase[k] = t >= 1 ? t - 1 : t;
    }

    box_audio_synth_osc_advance(o, inc);
    if (o->sub != 0) {
        l += sl;
        r += sr;
    }

    *left = l;
    *right = r;
    *sub = 0.5f * (sl + sr);
}

/** Render a frame of the strings of the unison voices of a pluck layer and advance them, each
 * at the detune of its voice and with its gains, and its oscillator while one rings.
 *
 * @param src The source
 * @param part The part of the layer, with more than one voice
 * @param inc Turns of the frame of its oscillator: its inc, or that times its vibrato
 * @param drift Factor of the pitch of each voice from its drift for the frame, with drift
 * @param left Receives the left sample
 * @param right Receives the right sample
 */
static inline void box_audio_synth_strings_next(
    box_audio_synth_source_t *src,
    box_audio_synth_part_t *part,
    double inc,
    const double *drift,
    float *left,
    float *right)
{
    box_audio_synth_osc_t *o = &part->osc;
    box_audio_synth_unison_t *u = &part->unison;
    box_audio_synth_string_t *s;
    bool rings_free = o->env == BOX_AUDIO_SYNTH_ENV_FREE, rang = false;
    float l = 0, r = 0, x;
    double dt;
    int32_t k;
    for (s = part->string, k = 0; s; s = s->next, k ++) {
        if (s->ringing) {
            dt = box_audio_synth_voice_inc(src, u, k, inc, drift);
            x = box_audio_synth_string_ring(src, s, rings_free, dt);
            l += x * u->left[k];
            r += x * u->right[k];
            rang = true;
        }
    }

    if (rang) {
        box_audio_synth_osc_advance(o, inc);
    }

    *left = l;
    *right = r;
}

/** Render a frame of the strings of the unison voices of a bowed layer and advance them, each
 * at the detune of its voice and with its gains, and its bow and its oscillator while one rings.
 *
 * @param src The source
 * @param part The part of the layer, with more than one voice
 * @param inc Turns of the frame of its oscillator: its inc, or that times its vibrato
 * @param level Level of the envelope of the layer, the speed of its bows
 * @param drift Factor of the pitch of each voice from its drift for the frame, with drift
 * @param left Receives the left sample
 * @param right Receives the right sample
 */
static inline void box_audio_synth_bows_next(
    box_audio_synth_source_t *src,
    box_audio_synth_part_t *part,
    double inc,
    float level,
    const double *drift,
    float *left,
    float *right)
{
    box_audio_synth_unison_t *u = &part->unison;
    box_audio_synth_string_t *s;
    float l = 0, r = 0, x;
    bool rang = false;
    double dt;
    int32_t k;
    box_audio_synth_bow_next(&part->bow);
    for (s = part->string, k = 0; s; s = s->next, k ++) {
        if (s->ringing) {
            dt = box_audio_synth_voice_inc(src, u, k, inc, drift);
            x = box_audio_synth_bow_ring(src, &part->bow, s, dt, level);
            l += x * u->left[k];
            r += x * u->right[k];
            rang = true;
        }
    }

    if (rang) {
        box_audio_synth_osc_advance(&part->osc, inc);
    }

    *left = l;
    *right = r;
}

/** Turns of the oscillator of a layer for a frame of a run: with its vibrato under the top when
 * the source has LFOs.
 *
 * @param src The source
 * @param run The run
 * @param l The layer
 * @param j The frame
 * @param lfo Whether the source has LFOs, a constant of each kernel
 * @return The turns
 */
static BOX_AUDIO_SYNTH_INLINE double box_audio_synth_turns(
    const box_audio_synth_source_t *src,
    const box_audio_synth_run_t *run,
    int32_t l,
    int32_t j,
    bool lfo)
{
    return lfo ? box_audio_synth_osc_inc(src, run->inc[l][j], run->vibrato[l][j]) :
        run->inc[l][j];
}

/** Move the position of a wavetable layer for a frame of a run: its position, plus that of the
 * LFOs, plus its depth times the level of its envelope, clamped to the frames of its table.
 *
 * @param src The source
 * @param run The run
 * @param o The oscillator of the layer, with a table
 * @param l The layer
 * @param j The frame
 */
static inline void box_audio_synth_table_next(
    const box_audio_synth_source_t *src,
    const box_audio_synth_run_t *run,
    box_audio_synth_osc_t *o,
    int32_t l,
    int32_t j)
{
    double p = o->position_base + (src->mods ? run->position[l][j] : o->position_lfo) +
        (double)(o->position_env * run->levels[o->env][j]);
    double top = (double)(o->table_frames - 1);
    o->position = p > 0 ? (p < top ? p : top) : 0.0;
}

/** Turns the modulation and the feedback of a layer move its phase by in a frame, which it keeps
 * for the speed of its edges in the next.
 *
 * @param src The source
 * @param o The oscillator of the layer
 * @param offset Turns its modulators move it by in the frame
 * @param inc Turns of the frame of the oscillator
 * @param dt Receives the turns per frame of its modulated phase, for the corrections of its edges
 * @param moved Receives the change of the shift since the last frame
 * @return The shift
 */
static BOX_AUDIO_SYNTH_INLINE double box_audio_synth_shift(
    const box_audio_synth_source_t *src,
    box_audio_synth_osc_t *o,
    double offset,
    double inc,
    double *dt,
    double *moved)
{
    double shift = offset;
    if (o->feedback != 0) {
        shift += (double)(o->feedback * 0.5f * (o->fb1 + o->fb2));
    }

    *moved = shift - o->shift;
    *dt = inc;
    if (shift != o->shift) {
        *dt = box_audio_synth_speed(src, inc + *moved);
        o->shift = shift;
    }

    return shift;
}

/** Mix a frame of a layer into the mix of the run, after the ring modulation of its modulators:
 * a modulator adds its output times its level, scaled by its index, to the phase of its target,
 * or multiplies it, and mixes in only when audible.
 *
 * @param run The run
 * @param o The oscillator of the layer
 * @param l The layer
 * @param j The frame
 * @param x The output of the layer, the mean of its channels
 * @param xl Its left output
 * @param xr Its right output
 * @param level The level it mixes at
 * @param modulated Whether a layer of the source modulates, a constant of each kernel
 * @param wide Whether a layer of the source has unison voices, so both channels mix, a constant
 */
static BOX_AUDIO_SYNTH_INLINE void box_audio_synth_mix_frame(
    box_audio_synth_run_t *run,
    const box_audio_synth_osc_t *o,
    int32_t l,
    int32_t j,
    float x,
    float xl,
    float xr,
    float level,
    bool modulated,
    bool wide)
{
    float signal, gain;
    bool heard = true;
    if (modulated) {
        x *= run->ring[l][j];
        xl *= run->ring[l][j];
        xr *= run->ring[l][j];
        if (o->target >= 0) {
            signal = x * level;
            if (o->ring) {
                run->ring[o->target][j] *= 1 - o->index + o->index * signal;
            } else {
                run->offset[o->target][j] += (double)(o->index * signal);
            }

            heard = o->audible;
        }
    }

    if (heard) {
        gain = o->level * level;
        run->left[j] += xl * gain;
        if (wide) {
            run->right[j] += xr * gain;
        }
    }
}

/** Render a run of the oscillator of a layer that is not a string into the mix and advance it,
 * a kernel of one wave: per frame its wave, hard synced or at its phase moved by its modulation
 * and feedback, colored, plus its sub.
 *
 * @param src The source
 * @param run The run
 * @param l The layer
 * @param n Frames of the run
 * @param wave The wave of the oscillator, a constant of each kernel
 * @param lfo Whether the source has LFOs, a constant of each kernel
 * @param modulated Whether a layer of the source modulates, a constant of each kernel
 * @param wide Whether a layer of the source has unison voices, a constant of each kernel
 */
static BOX_AUDIO_SYNTH_INLINE void box_audio_synth_osc_run(
    box_audio_synth_source_t *src,
    box_audio_synth_run_t *run,
    int32_t l,
    int32_t n,
    int32_t wave,
    bool lfo,
    bool modulated,
    bool wide)
{
    box_audio_synth_part_t *part = src->part[l];
    box_audio_synth_osc_t *o = &part->osc;
    const float *env = run->levels[o->env];
    double inc, dt, t, shift, moved, width;
    float x, sub;
    int32_t j;
    for (j = 0; j < n; j ++) {
        inc = box_audio_synth_turns(src, run, l, j, lfo);
        width = lfo ? run->width[l][j] : o->width;
        dt = inc;
        t = o->phase;
        shift = 0;
        moved = 0;
        if (modulated) {
            shift = box_audio_synth_shift(src, o, run->offset[l][j], inc, &dt, &moved);
            t = box_audio_synth_wrap(o->phase + shift);
        }

        if (o->table) {
            box_audio_synth_table_next(src, run, o, l, j);
        }

        x = o->synced ? box_audio_synth_sync(o, o->phase, inc, lfo ? run->sync[l][j] : o->sync,
            width, shift, moved, &src->rng) :
            box_audio_synth_wave(o, wave, t, dt, width, &src->rng);
        if (part->color.sections) {
            x = box_audio_synth_color_next(&part->color, 0, x);
        }

        sub = 0;
        if (o->sub != 0) {
            sub = o->sub * box_audio_synth_sub(o->phase, o->wraps, o->sub_octave, inc);
        }

        box_audio_synth_osc_advance(o, inc);
        if (modulated) {
            o->fb2 = o->fb1;
            o->fb1 = x;
        }

        if (o->sub != 0) {
            x += sub;
        }

        box_audio_synth_mix_frame(run, o, l, j, x, x, x,
            lfo ? env[j] * run->tremolo[l][j] : env[j], modulated, wide);
    }
}

/** Render a run of the oscillator of a layer that is not a string through the kernel of its
 * wave.
 *
 * @param src The source
 * @param run The run
 * @param l The layer
 * @param n Frames of the run
 * @param lfo Whether the source has LFOs, a constant of each call
 * @param modulated Whether a layer of the source modulates, a constant of each call
 * @param wide Whether a layer of the source has unison voices, a constant of each call
 */
static BOX_AUDIO_SYNTH_INLINE void box_audio_synth_osc_kernel(
    box_audio_synth_source_t *src,
    box_audio_synth_run_t *run,
    int32_t l,
    int32_t n,
    bool lfo,
    bool modulated,
    bool wide)
{
    switch (src->part[l]->osc.wave) {
    case BOX_AUDIO_SYNTH_SAW:
        box_audio_synth_osc_run(src, run, l, n, BOX_AUDIO_SYNTH_SAW, lfo, modulated, wide);
        break;
    case BOX_AUDIO_SYNTH_SQUARE:
        box_audio_synth_osc_run(src, run, l, n, BOX_AUDIO_SYNTH_SQUARE, lfo, modulated, wide);
        break;
    case BOX_AUDIO_SYNTH_TRIANGLE:
        box_audio_synth_osc_run(src, run, l, n, BOX_AUDIO_SYNTH_TRIANGLE, lfo, modulated, wide);
        break;
    case BOX_AUDIO_SYNTH_NOISE:
        box_audio_synth_osc_run(src, run, l, n, BOX_AUDIO_SYNTH_NOISE, lfo, modulated, wide);
        break;
    case BOX_AUDIO_SYNTH_WAVETABLE:
        box_audio_synth_osc_run(src, run, l, n, BOX_AUDIO_SYNTH_WAVETABLE, lfo, modulated,
            wide);
        break;
    default:
        box_audio_synth_osc_run(src, run, l, n, BOX_AUDIO_SYNTH_SINE, lfo, modulated, wide);
        break;
    }
}

/** Render a run of the string of a pluck layer, or of a bowed layer, of one voice into the mix
 * and advance it while it rings. A bowed layer mixes at its tremolo alone: the level of its
 * envelope is the speed of its bow.
 *
 * @param src The source
 * @param run The run
 * @param l The layer
 * @param n Frames of the run
 * @param lfo Whether the source has LFOs, a constant of each call
 * @param modulated Whether a layer of the source modulates, a constant of each call
 * @param wide Whether a layer of the source has unison voices, a constant of each call
 */
static BOX_AUDIO_SYNTH_INLINE void box_audio_synth_string_run(
    box_audio_synth_source_t *src,
    box_audio_synth_run_t *run,
    int32_t l,
    int32_t n,
    bool lfo,
    bool modulated,
    bool wide)
{
    box_audio_synth_part_t *part = src->part[l];
    box_audio_synth_osc_t *o = &part->osc;
    const float *env = run->levels[o->env];
    bool bowed = o->wave == BOX_AUDIO_SYNTH_BOWED;
    double inc, dt, moved;
    float x, level;
    int32_t j;
    for (j = 0; j < n; j ++) {
        inc = box_audio_synth_turns(src, run, l, j, lfo);
        if (modulated) {
            box_audio_synth_shift(src, o, run->offset[l][j], inc, &dt, &moved);
        }

        if (bowed) {
            x = box_audio_synth_bowed_next(src, part, inc, env[j]);
            level = lfo ? run->tremolo[l][j] : 1.0f;
        } else {
            x = box_audio_synth_string_next(src, part, inc);
            level = lfo ? env[j] * run->tremolo[l][j] : env[j];
        }

        if (modulated) {
            o->fb2 = o->fb1;
            o->fb1 = x;
        }

        box_audio_synth_mix_frame(run, o, l, j, x, x, x, level, modulated, wide);
    }
}

/** Render a run of the unison voices of a layer into both channels of the mix and advance them:
 * of its oscillator, its pluck strings or its bowed strings.
 *
 * @param src The source, with unison voices
 * @param run The run
 * @param l The layer, with more than one voice
 * @param n Frames of the run
 * @param lfo Whether the source has LFOs, a constant of each call
 */
static BOX_AUDIO_SYNTH_INLINE void box_audio_synth_unison_run(
    box_audio_synth_source_t *src,
    box_audio_synth_run_t *run,
    int32_t l,
    int32_t n,
    bool lfo)
{
    box_audio_synth_part_t *part = src->part[l];
    box_audio_synth_osc_t *o = &part->osc;
    const float *env = run->levels[o->env];
    double inc, shift, dt, moved;
    float xl, xr, x, sub, level;
    int32_t j;
    for (j = 0; j < n; j ++) {
        inc = box_audio_synth_turns(src, run, l, j, lfo);
        level = lfo ? env[j] * run->tremolo[l][j] : env[j];
        shift = box_audio_synth_shift(src, o, run->offset[l][j], inc, &dt, &moved);
        sub = 0;
        if (o->wave == BOX_AUDIO_SYNTH_BOWED) {
            box_audio_synth_bows_next(src, part, inc, env[j], run->drift[l][j], &xl, &xr);
            level = lfo ? run->tremolo[l][j] : 1.0f;
        } else if (part->string) {
            box_audio_synth_strings_next(src, part, inc, run->drift[l][j], &xl, &xr);
        } else {
            if (o->table) {
                box_audio_synth_table_next(src, run, o, l, j);
            }

            box_audio_synth_unison_next(src, part, shift, inc,
                lfo ? run->width[l][j] : o->width, lfo ? run->sync[l][j] : o->sync,
                run->drift[l][j], &xl, &xr, &sub);
        }

        x = 0.5f * (xl + xr);
        o->fb2 = o->fb1;
        o->fb1 = o->sub != 0 ? x - sub : x;
        box_audio_synth_mix_frame(run, o, l, j, x, xl, xr, level, true, true);
    }
}

/** Render a run of the layers of a source into the mix of the run, from the last, so every
 * modulator renders before the layers it modulates, each through the kernel of its kind.
 *
 * A unison layer modulates with the mean of its channels and its modulation moves the phase of
 * each of its voices; a layer without unison is the same on both channels.
 *
 * @param src The source
 * @param run The run
 * @param n Frames of the run
 * @param lfo Whether the source has LFOs, the vibrato and tremolo of each layer, a constant
 * @param modulated Whether a layer modulates another or itself, a constant of each call
 * @param wide Whether a layer has unison voices, so both channels render, a constant
 */
static BOX_AUDIO_SYNTH_INLINE void box_audio_synth_mix_run(
    box_audio_synth_source_t *src,
    box_audio_synth_run_t *run,
    int32_t n,
    bool lfo,
    bool modulated,
    bool wide)
{
    int32_t l, j;
    for (j = 0; j < n; j ++) {
        run->left[j] = 0;
        run->right[j] = 0;
    }

    for (l = 0; modulated && l < src->layers; l ++) {
        for (j = 0; j < n; j ++) {
            run->offset[l][j] = 0;
            run->ring[l][j] = 1;
        }
    }

    for (l = src->layers - 1; l >= 0; l --) {
        box_audio_synth_part_t *part = src->part[l];
        if (wide && part->unison.voices > 1) {
            box_audio_synth_unison_run(src, run, l, n, lfo);
        } else if (part->string) {
            box_audio_synth_string_run(src, run, l, n, lfo, modulated, wide);
        } else {
            box_audio_synth_osc_kernel(src, run, l, n, lfo, modulated, wide);
        }
    }
}

/** Render a run of the layers of a source into the mix of the run through the instance of its
 * kind: with or without LFOs, modulation and unison voices, each a constant of its instance.
 *
 * @param src The source
 * @param run The run
 * @param n Frames of the run
 */
static void box_audio_synth_layers_run(
    box_audio_synth_source_t *src,
    box_audio_synth_run_t *run,
    int32_t n)
{
    if (src->unison) {
        if (src->mods) {
            box_audio_synth_mix_run(src, run, n, true, true, true);
        } else {
            box_audio_synth_mix_run(src, run, n, false, true, true);
        }
    } else if (src->modulated) {
        if (src->mods) {
            box_audio_synth_mix_run(src, run, n, true, true, false);
        } else {
            box_audio_synth_mix_run(src, run, n, false, true, false);
        }
    } else if (src->mods) {
        box_audio_synth_mix_run(src, run, n, true, false, false);
    } else {
        box_audio_synth_mix_run(src, run, n, false, false, false);
    }
}

/** Move the cutoff of a source by its filter envelope, every BOX_AUDIO_SYNTH_CONTROL frames,
 * unless an LFO moves the cutoff, which then takes the level of the envelope per control block.
 *
 * @param src The source, with a filter
 * @param rate Frames per second
 */
static inline void box_audio_synth_control(
    box_audio_synth_source_t *src,
    float rate)
{
    if (src->amount != 0 && src->fenv.segment < BOX_AUDIO_SYNTH_DONE) {
        float level = box_audio_synth_env_next(&src->fenv);
        if (!src->lfo_cutoff && (-- src->control <= 0 ||
            src->fenv.segment >= BOX_AUDIO_SYNTH_DONE))
        {
            src->control = BOX_AUDIO_SYNTH_CONTROL;
            box_audio_synth_cutoff(src, level, rate);
        }
    }
}

/** Move the vowel of a formant filter by its filter envelope, every BOX_AUDIO_SYNTH_CONTROL
 * frames, unless an LFO moves the vowel, which then takes the level of the envelope per control
 * block.
 *
 * @param src The source, with a formant filter
 * @param rate Frames per second
 */
static inline void box_audio_synth_formant_control(
    box_audio_synth_source_t *src,
    float rate)
{
    if (src->vowel_amount != 0 && src->fenv.segment < BOX_AUDIO_SYNTH_DONE) {
        float level = box_audio_synth_env_next(&src->fenv);
        if (!src->lfo_vowel && (-- src->control <= 0 ||
            src->fenv.segment >= BOX_AUDIO_SYNTH_DONE))
        {
            src->control = BOX_AUDIO_SYNTH_CONTROL;
            box_audio_synth_vowel(src, level, rate);
        }
    }
}

/** Move the delay of a comb filter by a frame toward its aim, which it takes from the note
 * every BOX_AUDIO_SYNTH_CONTROL frames, so it follows a glide and the LFOs smoothly.
 *
 * @param src The source, with a comb filter
 * @param rate Frames per second
 */
static inline void box_audio_synth_comb_control(
    box_audio_synth_source_t *src,
    float rate)
{
    if (-- src->comb_control <= 0) {
        src->comb_control = BOX_AUDIO_SYNTH_CONTROL;
        src->comb_step = (box_audio_synth_comb_aim(src, rate) - src->comb_delay) *
            (1.0 / BOX_AUDIO_SYNTH_CONTROL);
    }

    src->comb_delay += src->comb_step;
}

/** Run a sample of a channel through a comb filter: y = x + feedback lowpass(delayed(y)), the
 * delayed output read at the fractional delay of the comb by a 3rd order Lagrange
 * interpolation of the 4 frames around it, and returned times the gain of the comb.
 *
 * @param src The source, with a comb filter
 * @param c The delay line of the channel
 * @param x The input
 * @return The output
 */
static inline float box_audio_synth_comb_next(
    const box_audio_synth_source_t *src,
    box_audio_synth_comb_t *c,
    float x)
{
    const int32_t mask = BOX_AUDIO_SYNTH_COMB_FRAMES - 1;
    float r = box_audio_lagrange(c->line, mask, c->write, src->comb_delay), y, m;
    c->damp = box_audio_clean(c->damp + (float)src->comb_a * (r - c->damp));
    y = box_audio_clean(x + src->comb_feedback * c->damp);
    c->line[c->write] = y;
    c->write = (c->write + 1) & mask;
    y *= src->comb_gain;
    m = y < 0 ? -y : y;
    c->peak = m > c->peak ? m : c->peak;

    return y;
}

/** Whether the comb filter of a source rings on once its envelopes have ended, with no more
 * input: until the output of a period of every channel falls under
 * BOX_AUDIO_SYNTH_STRING_SILENCE, as a string does.
 *
 * @param src The source, with a comb filter
 * @return Whether it still rings
 */
static inline bool box_audio_synth_comb_rings(
    box_audio_synth_source_t *src)
{
    box_audio_synth_comb_t *r = src->comb[1];
    if (-- src->comb_window <= 0) {
        float peak = src->comb[0]->peak;
        if (r) {
            peak = r->peak > peak ? r->peak : peak;
            r->peak = 0;
        }

        src->comb_ringing = peak >= BOX_AUDIO_SYNTH_STRING_SILENCE;
        src->comb[0]->peak = 0;
        src->comb_window = (int32_t)src->comb_delay + 2;
    }

    return src->comb_ringing;
}

/** Run a run of the mix of the layers of a source through its drive, in place.
 *
 * @param src The source, with a drive
 * @param run The run
 * @param n Frames of the run
 */
static void box_audio_synth_drive_run(
    box_audio_synth_source_t *src,
    box_audio_synth_run_t *run,
    int32_t n)
{
    int32_t j;
    for (j = 0; j < n; j ++) {
        run->left[j] = box_audio_synth_drive_next(src, 0, run->left[j]);
    }

    for (j = 0; src->stereo && j < n; j ++) {
        run->right[j] = box_audio_synth_drive_next(src, 1, run->right[j]);
    }
}

/** Move the key of a source by a frame of a run after the first, which moved it in its start.
 *
 * @param src The source
 * @param j The frame of the run
 * @param rate Frames per second
 */
static inline void box_audio_synth_key_run(
    box_audio_synth_source_t *src,
    int32_t j,
    float rate)
{
    if (j > 0 && src->key_left > 0) {
        box_audio_synth_key_next(src, rate);
    }
}

/** Run a run of the mix of the layers of a source through its filter, in place, the loop of its
 * kind chosen once per run: per frame the key and the filter envelope move the cutoff, then the
 * stages of the filter run on each channel.
 *
 * @param src The source
 * @param run The run
 * @param n Frames of the run
 * @param tail Whether the comb filter rings on alone, without input
 * @param rate Frames per second
 */
static void box_audio_synth_filter_run(
    box_audio_synth_source_t *src,
    box_audio_synth_run_t *run,
    int32_t n,
    bool tail,
    float rate)
{
    float *l = run->left, *r = run->right;
    bool stereo = src->stereo;
    int32_t j;
    if (src->filter == BOX_AUDIO_SYNTH_FORMANT) {
        for (j = 0; j < n; j ++) {
            box_audio_synth_key_run(src, j, rate);
            box_audio_synth_formant_control(src, rate);
            l[j] = box_audio_formant_next(&src->formant, src->formant.svf, l[j], src->drive);
            if (stereo) {
                r[j] = box_audio_formant_next(&src->formant, src->formant.svf_r, r[j],
                    src->drive);
            }
        }
    } else if (src->filter == BOX_AUDIO_SYNTH_COMB) {
        for (j = 0; j < n; j ++) {
            box_audio_synth_key_run(src, j, rate);
            box_audio_synth_control(src, rate);
            box_audio_synth_comb_control(src, rate);
            l[j] = box_audio_synth_comb_next(src, src->comb[0], tail ? 0.0f : l[j]);
            if (stereo) {
                r[j] = box_audio_synth_comb_next(src, src->comb[1], tail ? 0.0f : r[j]);
            }
        }
    } else if (src->filter && src->model == BOX_AUDIO_SYNTH_LADDER) {
        for (j = 0; j < n; j ++) {
            box_audio_synth_key_run(src, j, rate);
            box_audio_synth_control(src, rate);
            l[j] = box_audio_ladder_next(&src->ladder[0], &src->ladder_coefs, l[j]);
            if (stereo) {
                r[j] = box_audio_ladder_next(&src->ladder[1], &src->ladder_coefs, r[j]);
            }
        }
    } else if (src->filter) {
        for (j = 0; j < n; j ++) {
            box_audio_synth_key_run(src, j, rate);
            box_audio_synth_control(src, rate);
            if (src->stages > 1) {
                l[j] = box_audio_svf_drive(&src->svf[1], src->filter, l[j], src->drive);
                if (stereo) {
                    r[j] = box_audio_svf_drive(&src->svf_r[1], src->filter, r[j], src->drive);
                }
            }

            l[j] = box_audio_svf_drive(&src->svf[0], src->filter, l[j], src->drive);
            if (stereo) {
                r[j] = box_audio_svf_drive(&src->svf_r[0], src->filter, r[j], src->drive);
            }
        }
    } else {
        for (j = 0; j < n; j ++) {
            box_audio_synth_key_run(src, j, rate);
        }
    }
}

/** Write a run of the mix of a source to the output of the core: times its amp and its tremolo,
 * then its pan.
 *
 * @param core The core
 * @param src The source
 * @param run The run
 * @param at Frame of the block the run starts at
 * @param n Frames of the run
 */
static void box_audio_synth_out_run(
    box_audio_core_t *core,
    const box_audio_synth_source_t *src,
    const box_audio_synth_run_t *run,
    int32_t at,
    int32_t n)
{
    float *out_l = core->src_l + at, *out_r = core->src_r + at, l, r;
    bool stereo = src->stereo;
    int32_t j;
    for (j = 0; j < n; j ++) {
        l = run->left[j] * src->amp;
        r = run->right[j] * src->amp;
        if (src->mods) {
            l = l * run->amp[j];
            r = r * run->amp[j];
        }

        if (src->panned) {
            out_r[j] = box_audio_clean((stereo ? r : l) * run->pan_r[j]);
            out_l[j] = box_audio_clean(l * run->pan_l[j]);
        } else {
            out_l[j] = box_audio_clean(l);
            if (stereo) {
                out_r[j] = box_audio_clean(r);
            }
        }
    }
}

/** Shorten a run of a source to the frames before the window of one of its strings that rings
 * ends, so a string falls silent only in the last frame of a run.
 *
 * @param src The source, with strings that ring
 * @param n Frames of the run
 * @return Frames of the run
 */
static int32_t box_audio_synth_strings_run(
    const box_audio_synth_source_t *src,
    int32_t n)
{
    const box_audio_synth_string_t *s;
    int32_t l;
    for (l = 0; l < src->layers; l ++) {
        for (s = src->part[l]->string; s; s = s->next) {
            if (s->ringing && s->window < n) {
                n = s->window;
            }
        }
    }

    return n;
}

/** Start a run of a source, frames over which no control block runs, no envelope ends its play
 * and no string or comb filter falls silent before the last.
 *
 * The first frame advances the envelopes and ends the play or starts a loop over once they
 * have ended; it moves the glide, the key, the envelopes of the routes and the LFOs, whose
 * control block runs only in the first frame of a run.
 *
 * The other frames advance the envelopes into the levels of the run, and the envelopes of the
 * routes, which only the control block reads.
 *
 * @param core The core
 * @param src The source
 * @param run The run, which receives the level of each envelope for each frame
 * @param left Frames left of the block
 * @param tail Receives whether the comb filter rings on alone, without input
 * @return Frames of the run, 0 once the play ended
 */
static int32_t box_audio_synth_run_start(
    box_audio_core_t *core,
    box_audio_synth_source_t *src,
    box_audio_synth_run_t *run,
    int32_t left,
    bool *tail)
{
    float rate = core->sample_rate;
    bool playing = box_audio_synth_envs_run(src, run, 0, 1) > 0, envs;
    int32_t n = left < BOX_AUDIO_SYNTH_RUN ? left : BOX_AUDIO_SYNTH_RUN, j;
    if (src->strings) {
        playing = box_audio_synth_strings_play(src, playing);
    }

    *tail = false;
    if (!playing && src->comb[0] && !src->loop) {
        *tail = box_audio_synth_comb_rings(src);
        playing = *tail;
    }

    if (!playing) {
        if (!src->loop || (!src->envs && !src->strings)) {
            n = 0;
            goto done;
        }

        box_audio_synth_pass(core, src);
        box_audio_synth_envs_run(src, run, 0, 1);
    }

    if (src->glide_left > 0) {
        box_audio_synth_glide_next(src);
        n = src->glide_left > 0 && src->glide_left < n ? src->glide_left : n;
    }

    if (src->key_left > 0) {
        box_audio_synth_key_next(src, rate);
    }

    if (src->routes) {
        box_audio_synth_route_envs_next(src);
    }

    if (src->filter == BOX_AUDIO_SYNTH_COMB) {
        n = src->comb_control < n ? src->comb_control : n;
    }

    if (src->mods) {
        if (-- src->lfo_control <= 0) {
            src->lfo_control = BOX_AUDIO_SYNTH_CONTROL;
            box_audio_synth_lfo_block(src, rate);
        }

        n = src->lfo_control < n ? src->lfo_control : n;
    }

    if (*tail) {
        n = src->comb_window < n ? src->comb_window : n;
    }

    if (src->ringing) {
        n = box_audio_synth_strings_run(src, n);
    }

    envs = !*tail && !(src->strings && (src->ringing_free > 0 || src->bowing > 0));
    if (n > 1) {
        int32_t end = box_audio_synth_envs_run(src, run, 1, n);
        n = envs && end < n ? end : n;
    }

    for (j = 1; src->routes && j < n; j ++) {
        box_audio_synth_route_envs_next(src);
    }

    if (src->mods) {
        src->lfo_control -= n - 1;
    }

    if (*tail) {
        src->comb_window -= n - 1;
    }

done:
    return n;
}

int32_t box_audio_synth_render(
    box_audio_core_t *core,
    box_audio_synth_source_t *src,
    int32_t frames)
{
    box_audio_synth_run_t *run = &core->synth_run;
    bool tail;
    int32_t i, j, n;
    for (j = 0; j < BOX_AUDIO_SYNTH_RUN; j ++) {
        run->levels[BOX_AUDIO_SYNTH_ENV_FREE][j] = 1;
    }

    for (i = 0; i < frames; i += n) {
        n = box_audio_synth_run_start(core, src, run, frames - i, &tail);
        if (!n) {
            break;
        }

        box_audio_synth_glide_run(src, run, n);
        if (src->mods) {
            box_audio_synth_lfo_run(src, run, n);
        }

        box_audio_synth_layers_run(src, run, n);
        if (src->has_drive) {
            box_audio_synth_drive_run(src, run, n);
        }

        box_audio_synth_filter_run(src, run, n, tail, core->sample_rate);
        box_audio_synth_out_run(core, src, run, i, n);
    }

    return i;
}
