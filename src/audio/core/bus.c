/**
 * @file audio/core/bus.c
 * @brief Buses of the audio core: their gains and order, and a run of them: inserts, width,
 * sends, gains, meters and the limiter on the master.
 *
 * A bus with BOX_AUDIO_PARAM_LOUDNESS on runs the K-weighting of BS.1770 at its output, whose
 * squares go into its meter. Without libm.
 */

#include "internal.h"

/** Filter a sample with a biquad of the K-weighting.
 *
 * @param c Its coefficients: b0, b1, b2, a1 and a2
 * @param z Its state: x[n-1], x[n-2], y[n-1] and y[n-2]
 * @param x The sample
 * @return The filtered sample
 */
static inline double box_audio_kweight_biquad(
    const double *c,
    double *z,
    double x)
{
    double y = c[0] * x + c[1] * z[0] + c[2] * z[1] - c[3] * z[2] - c[4] * z[3];
    z[1] = z[0];
    z[0] = x;
    z[3] = z[2];
    z[2] = y;

    return y;
}

/** Set up the coefficients of the K-weighting of BS.1770 at the rate of a core, as
 * box_audio_kweight_init of analyze.c does.
 *
 * @param core The core
 */
static void box_audio_core_kweight_init(
    box_audio_core_t *core)
{
    double turns = 1681.974450955533 / (double)core->sample_rate;
    double q = 0.7071752369554196, g = 3.999843853973347;
    double kk = box_audio_sin(turns * 0.5) /
        box_audio_cos(turns * 0.5);
    double vh = box_audio_exp2(g / 20.0 * 3.321928094887362);
    double vb = box_audio_exp2(box_audio_log2(vh) * 0.4996667741545416);
    double a0 = 1.0 + kk / q + kk * kk;
    core->kweight[0][0] = (vh + vb * kk / q + kk * kk) / a0;
    core->kweight[0][1] = 2.0 * (kk * kk - vh) / a0;
    core->kweight[0][2] = (vh - vb * kk / q + kk * kk) / a0;
    core->kweight[0][3] = 2.0 * (kk * kk - 1.0) / a0;
    core->kweight[0][4] = (1.0 - kk / q + kk * kk) / a0;
    turns = 38.13547087602444 / (double)core->sample_rate;
    q = 0.5003270373238773;
    kk = box_audio_sin(turns * 0.5) /
        box_audio_cos(turns * 0.5);
    a0 = 1.0 + kk / q + kk * kk;
    core->kweight[1][0] = 1.0;
    core->kweight[1][1] = -2.0;
    core->kweight[1][2] = 1.0;
    core->kweight[1][3] = 2.0 * (kk * kk - 1.0) / a0;
    core->kweight[1][4] = (1.0 - kk / q + kk * kk) / a0;
}

/** K-weight the output of a bus over a block for its loudness meter.
 *
 * @param core The core
 * @param b The bus
 * @param l Left samples of the bus after its gains
 * @param r Right samples
 * @param frames Frames of the block
 * @return The sum of the K-weighted squares of both channels
 */
static float box_audio_core_kweight(
    box_audio_core_t *core,
    box_audio_bus_t *b,
    const float *l,
    const float *r,
    int32_t frames)
{
    double sum = 0;
    int32_t i, c;
    for (c = 0; c < 2; c ++) {
        const float *x = c ? r : l;
        double *shelf = b->kweight[c][0], *high_pass = b->kweight[c][1];
        for (i = 0; i < frames; i ++) {
            double y = box_audio_kweight_biquad(core->kweight[1], high_pass,
                box_audio_kweight_biquad(core->kweight[0], shelf, (double)x[i]));
            sum += y * y;
        }

        for (i = 0; i < 4; i ++) {
            shelf[i] = shelf[i] < 1e-30 && shelf[i] > -1e-30 ? 0 : shelf[i];
            high_pass[i] = high_pass[i] < 1e-30 && high_pass[i] > -1e-30 ? 0 : high_pass[i];
        }
    }

    return (float)sum;
}

/** Turn the loudness meter of a bus on or off; turned on, its K-weighting
 * starts from silence.
 *
 * @param b The bus
 * @param on Whether it measures
 */
static void box_audio_core_loudness(
    box_audio_bus_t *b,
    bool on)
{
    int32_t c, f, j;
    if (on && !b->loudness) {
        for (c = 0; c < 2; c ++) {
            for (f = 0; f < 2; f ++) {
                for (j = 0; j < 4; j ++) {
                    b->kweight[c][f][j] = 0;
                }
            }
        }
    }

    b->loudness = on;
}

/** Set the gain targets of a bus from its volume, pan, width, mute and send levels. A
 * pre-fader send follows the mute, a post-fader one gets it through the gains of the bus.
 *
 * @param core The core
 * @param b The bus
 */
static void box_audio_bus_gains(
    box_audio_core_t *core,
    box_audio_bus_t *b)
{
    box_audio_bus_gains_to(core, b, NULL, core->ramp_frames);
    box_audio_mods_changed(core, -1, (int32_t)(b - core->buses));
}

void box_audio_bus_gains_to(
    box_audio_core_t *core,
    box_audio_bus_t *b,
    const float *add,
    int32_t frames)
{
    float l, r, volume = b->volume, pan = b->pan, width = b->width, level;
    int32_t j;
    if (add) {
        volume = box_audio_clamp(volume + add[BOX_AUDIO_MOD_BUS_VOLUME], 0,
            BOX_AUDIO_VOLUME_MAX);
        pan = box_audio_clamp(pan + add[BOX_AUDIO_MOD_BUS_PAN], -1, 1);
        width = box_audio_clamp(width + add[BOX_AUDIO_MOD_BUS_WIDTH], 0,
            BOX_AUDIO_WIDTH_MAX);
    }

    volume = b->mute ? 0.0f : volume;
    box_audio_pan(pan, &l, &r);
    box_audio_ramp_to(&b->left, volume * l, frames);
    box_audio_ramp_to(&b->right, volume * r, frames);
    box_audio_ramp_to(&b->side, width, frames);
    for (j = 0; j < BOX_AUDIO_SENDS; j ++) {
        bool muted = b->mute && (b->pre_fader & (1u << j));
        level = b->send_level[j];
        if (add) {
            level = box_audio_clamp(level + add[BOX_AUDIO_MOD_BUS_SEND + j], 0,
                BOX_AUDIO_VOLUME_MAX);
        }

        box_audio_ramp_to(&b->send[j], muted ? 0.0f : level, frames);
    }
}

void box_audio_cmd_bus_set(
    box_audio_core_t *core,
    const box_audio_cmd_set_t *cmd)
{
    box_audio_bus_t *b;
    float value = cmd->value;
    bool known = true;
    if (cmd->target >= BOX_AUDIO_BUS_MAX) {
        box_audio_core_event(core, BOX_AUDIO_EVENT_IGNORED, BOX_AUDIO_CMD_BUS_SET, 0);
        goto done;
    }

    b = &core->buses[cmd->target];
    if (cmd->param == BOX_AUDIO_PARAM_VOLUME) {
        b->volume = box_audio_clamp(value, 0, BOX_AUDIO_VOLUME_MAX);
    } else if (cmd->param == BOX_AUDIO_PARAM_PAN) {
        b->pan = box_audio_clamp(value, -1, 1);
    } else if (cmd->param == BOX_AUDIO_PARAM_MUTE) {
        b->mute = value != 0 && value == value;
    } else if (cmd->param == BOX_AUDIO_PARAM_SEND) {
        b->send_level[0] = box_audio_clamp(value, 0, BOX_AUDIO_VOLUME_MAX);
    } else if (cmd->param >= BOX_AUDIO_PARAM_SEND_1 && cmd->param <= BOX_AUDIO_PARAM_SEND_3) {
        b->send_level[cmd->param - BOX_AUDIO_PARAM_SEND_1 + 1] =
            box_audio_clamp(value, 0, BOX_AUDIO_VOLUME_MAX);
    } else if (cmd->param == BOX_AUDIO_PARAM_WIDTH) {
        b->width = box_audio_clamp(value, 0, BOX_AUDIO_WIDTH_MAX);
    } else if (cmd->param == BOX_AUDIO_PARAM_LOUDNESS) {
        box_audio_core_loudness(b, value != 0 && value == value);
        known = false;
    } else {
        known = false;
        box_audio_core_event(core, BOX_AUDIO_EVENT_IGNORED, BOX_AUDIO_CMD_BUS_SET, 0);
    }

    if (known) {
        box_audio_bus_gains(core, b);
    }

done:
    return;
}

void box_audio_cmd_order(
    box_audio_core_t *core,
    const uint8_t *bytes,
    int32_t size)
{
    box_audio_cmd_order_t cmd;
    box_audio_route_t routes[BOX_AUDIO_BUS_MAX];
    int32_t position[BOX_AUDIO_BUS_MAX];
    int32_t i, j, count;
    bool valid = true;
    box_audio_copy(&cmd, bytes, (int32_t)sizeof(cmd));
    count = cmd.count > BOX_AUDIO_BUS_MAX ? -1 : (int32_t)cmd.count;
    if (count < 1 || size < (int32_t)sizeof(cmd) + count * (int32_t)sizeof(box_audio_route_t)) {
        box_audio_core_event(core, BOX_AUDIO_EVENT_ORDER_REFUSED, 0, (int32_t)cmd.count);
        goto done;
    }

    box_audio_copy(routes, bytes + sizeof(cmd), count * (int32_t)sizeof(box_audio_route_t));
    for (i = 0; i < BOX_AUDIO_BUS_MAX; i ++) {
        position[i] = -1;
    }

    for (i = 0; i < count && valid; i ++) {
        if (routes[i].bus >= BOX_AUDIO_BUS_MAX || position[routes[i].bus] >= 0) {
            valid = false;
        } else {
            position[routes[i].bus] = i;
        }
    }

    valid = valid && routes[count - 1].bus == 0 &&
        routes[count - 1].output == BOX_AUDIO_BUS_NONE;
    for (j = 0; j < BOX_AUDIO_SENDS && valid; j ++) {
        valid = routes[count - 1].sends[j] == BOX_AUDIO_BUS_NONE;
    }

    for (i = 0; i < count - 1 && valid; i ++) {
        uint8_t out = routes[i].output;
        valid = out < BOX_AUDIO_BUS_MAX && position[out] > i;
        for (j = 0; j < BOX_AUDIO_SENDS && valid; j ++) {
            uint8_t send = routes[i].sends[j];
            valid = send == BOX_AUDIO_BUS_NONE ||
                (send < BOX_AUDIO_BUS_MAX && position[send] > i);
        }
    }

    if (!valid) {
        box_audio_core_event(core, BOX_AUDIO_EVENT_ORDER_REFUSED, 0, count);
        goto done;
    }

    core->bus_fed = 0;
    core->bus_voiced = 0;
    for (i = 0; i < BOX_AUDIO_BUS_MAX; i ++) {
        core->bus_active[i] = position[i] >= 0;
        core->bus_position[i] = (uint8_t)(position[i] >= 0 ? position[i] : 0);
    }

    for (i = 0; i < count; i ++) {
        if (routes[i].output != BOX_AUDIO_BUS_NONE) {
            core->bus_fed |= (uint64_t)1 << routes[i].output;
        }

        for (j = 0; j < BOX_AUDIO_SENDS; j ++) {
            if (routes[i].sends[j] != BOX_AUDIO_BUS_NONE) {
                core->bus_fed |= (uint64_t)1 << routes[i].sends[j];
            }
        }
    }

    for (i = 0; i < count; i ++) {
        if (!((core->bus_fed >> routes[i].bus) & 1)) {
            core->bus_voiced |= (uint64_t)1 << routes[i].bus;
        }
    }

    box_audio_effects_order(core);

    for (i = 0; i < count; i ++) {
        box_audio_bus_t *b = &core->buses[routes[i].bus];
        uint8_t pre = 0;
        for (j = 0; j < BOX_AUDIO_SENDS; j ++) {
            if (routes[i].sends[j] != BOX_AUDIO_BUS_NONE && (routes[i].pre_fader & (1u << j))) {
                pre |= (uint8_t)(1u << j);
            }
        }

        if (b->pre_fader != pre) {
            b->pre_fader = pre;
            box_audio_bus_gains(core, b);
        }
    }

    box_audio_copy(core->order, routes, count * (int32_t)sizeof(box_audio_route_t));
    core->order_count = count;

done:
    return;
}

void box_audio_buses_init(
    box_audio_core_t *core)
{
    int32_t i, k;
    box_audio_core_kweight_init(core);
    for (i = 0; i < BOX_AUDIO_BUS_MAX; i ++) {
        box_audio_bus_t *b = &core->buses[i];
        b->volume = 1;
        b->width = 1;
        box_audio_ramp_set(&b->left, 1);
        box_audio_ramp_set(&b->right, 1);
        box_audio_ramp_set(&b->side, 1);
        for (k = 0; k < BOX_AUDIO_SENDS; k ++) {
            box_audio_ramp_set(&b->send[k], 0);
        }
    }

    core->order[0].bus = 0;
    core->order[0].output = BOX_AUDIO_BUS_NONE;
    for (k = 0; k < BOX_AUDIO_SENDS; k ++) {
        core->order[0].sends[k] = BOX_AUDIO_BUS_NONE;
    }

    core->order_count = 1;
    core->bus_active[0] = true;
    core->bus_voiced = 1;
    core->limiter_gain = 1;
    core->limiter_step = 1.0f / (BOX_AUDIO_LIMITER_RELEASE * core->sample_rate);
}

/** Apply the width of a bus to a block: a gain of its side signal, nothing at a width of 1.
 *
 * @param b The bus
 * @param l Left samples of the block
 * @param r Right samples of the block
 * @param frames Frames of the block
 */
static void box_audio_bus_width(
    box_audio_bus_t *b,
    float *l,
    float *r,
    int32_t frames)
{
    int32_t i, run = box_audio_ramp_run(&b->side, frames);
    float w;
    if (b->side.left == 0 && b->side.value == 1.0f) {
        goto done;
    }

    for (i = 0; i < run; i ++) {
        float mid = 0.5f * (l[i] + r[i]);
        float side = 0.5f * (l[i] - r[i]) * box_audio_ramp_next(&b->side);
        l[i] = mid + side;
        r[i] = mid - side;
    }

    w = b->side.value;
    for (; i < frames; i ++) {
        float mid = 0.5f * (l[i] + r[i]), side = 0.5f * (l[i] - r[i]) * w;
        l[i] = mid + side;
        r[i] = mid - side;
    }

done:
    return;
}

/** Add the sends of a bus of one kind, pre-fader or post-fader, to their buses. A send
 * without a bus only advances its ramp.
 *
 * @param core The core
 * @param route The route of the bus
 * @param b The bus
 * @param pre Whether to add the pre-fader sends, else the post-fader ones
 * @param at First frame of the block in the buffers of the buses
 * @param frames Frames of the block
 */
static void box_audio_bus_sends(
    box_audio_core_t *core,
    const box_audio_route_t *route,
    box_audio_bus_t *b,
    bool pre,
    int32_t at,
    int32_t frames)
{
    int32_t j;
    for (j = 0; j < BOX_AUDIO_SENDS; j ++) {
        box_audio_ramp_t *ramp = &b->send[j];
        box_audio_bus_t *send;
        if (((b->pre_fader & (1u << j)) != 0) != pre) {
            continue;
        }

        if (route->sends[j] == BOX_AUDIO_BUS_NONE) {
            box_audio_ramp_skip(ramp, frames);
            continue;
        }

        send = &core->buses[route->sends[j]];
        box_audio_ramp_mix2(ramp, send->l + at, send->r + at, b->l + at, b->r + at, frames);
    }
}

/** Run a bus after its inserts over a stretch of a run in which its gains do not jump to
 * another ramp: width, pre-fader sends, gains, meter, output and post-fader sends.
 *
 * @param core The core
 * @param route The route of the bus
 * @param at First frame of the stretch in the buffers of the buses
 * @param frames Frames of the stretch
 */
static void box_audio_bus_run(
    box_audio_core_t *core,
    const box_audio_route_t *route,
    int32_t at,
    int32_t frames)
{
    box_audio_bus_t *b = &core->buses[route->bus];
    float *bl = b->l + at, *br = b->r + at;
    float *out_l = route->output != BOX_AUDIO_BUS_NONE ?
        core->buses[route->output].l + at : NULL;
    float *out_r = out_l ? core->buses[route->output].r + at : NULL;
    box_audio_meter_t *m = &core->meters[route->bus];
    float peak_l = m->peak_left, peak_r = m->peak_right, square_l = 0, square_r = 0;
    int32_t i;
    box_audio_bus_width(b, bl, br, frames);
    if (b->pre_fader) {
        box_audio_bus_sends(core, route, b, true, at, frames);
    }

    box_audio_ramp_scale(&b->left, bl, frames);
    box_audio_ramp_scale(&b->right, br, frames);
    for (i = 0; i < frames; i ++) {
        float l = bl[i], r = br[i];
        float al = l < 0 ? -l : l, ar = r < 0 ? -r : r;
        peak_l = al > peak_l ? al : peak_l;
        peak_r = ar > peak_r ? ar : peak_r;
        square_l += l * l;
        square_r += r * r;
        if (out_l) {
            out_l[i] += l;
            out_r[i] += r;
        }
    }

    m->loudness += b->loudness ? box_audio_core_kweight(core, b, bl, br, frames) : 0.0f;
    m->peak_left = peak_l;
    m->peak_right = peak_r;
    m->square_left += (double)square_l;
    m->square_right += (double)square_r;
    m->frames += (uint32_t)frames;

    box_audio_bus_sends(core, route, b, false, at, frames);
}

void box_audio_buses_render(
    box_audio_core_t *core,
    int32_t at,
    int32_t frames)
{
    int32_t k, from, to, next;
    for (k = 0; k < core->order_count; k ++) {
        const box_audio_route_t *route = &core->order[k];
        box_audio_bus_t *b = &core->buses[route->bus];
        float *bl = b->l + at, *br = b->r + at;
        if (((core->mods.keys & core->bus_fed) >> route->bus) & 1) {
            from = core->mods.keyed_from;
            box_audio_mods_follow(core, route->bus, bl + from, br + from, frames - from);
        }

        if (core->bus_effects[route->bus] || (!route->bus && core->effect_tails)) {
            box_audio_effects_render(core, route->bus, bl, br, frames);
        }

        for (from = 0; from < frames; from = to) {
            next = box_audio_mods_bus_next(core, route->bus);
            while (next <= from) {
                box_audio_mods_bus_take(core, route->bus);
                next = box_audio_mods_bus_next(core, route->bus);
            }

            to = next < frames ? next : frames;
            box_audio_bus_run(core, route, at + from, to - from);
        }
    }
}

void box_audio_limit(
    box_audio_core_t *core,
    const float *l,
    const float *r,
    float *left,
    float *right,
    int32_t frames)
{
    float gain = core->limiter_gain, step = core->limiter_step;
    int32_t i;
    for (i = 0; i < frames; i ++) {
        float a = l[i] < 0 ? -l[i] : l[i];
        float b = r[i] < 0 ? -r[i] : r[i];
        float peak = a > b ? a : b, x, y;
        gain = gain + step < 1 ? gain + step : 1;
        if (peak > BOX_AUDIO_LIMITER_THRESHOLD && peak * gain > BOX_AUDIO_LIMITER_THRESHOLD) {
            gain = BOX_AUDIO_LIMITER_THRESHOLD / peak;
        }

        x = l[i] * gain;
        y = r[i] * gain;
        left[i] = x > 1 ? 1 : (x < -1 ? -1 : x);
        right[i] = y > 1 ? 1 : (y < -1 ? -1 : y);
    }

    core->limiter_gain = gain;
}
