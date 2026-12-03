/**
 * @file texture/gen.c
 * @brief Generates the images of TextureGen on a worker thread: periodic height fields of noise,
 * blocks and cells, and the albedo and normal maps derived from them.
 *
 * Every pattern repeats over the texture: the noise lattices have a whole number of cells across
 * it, the block cuts and the cell points wrap.
 *
 * The randomness is integer hashing, and no library function but the exact sqrt and floor of IEEE
 * 754 is used, so a description gives the same bytes on every platform.
 */

#include "texture.h"
#include <math.h>

/* A fused multiply add rounds once where two operations round twice, which would change the
 * bytes between platforms that contract and those that do not. GCC ignores the standard pragma
 * and contracts by default unless a strict ISO C mode is selected, so it is told directly. */
#if defined(__clang__)
#pragma STDC FP_CONTRACT OFF
#elif defined(__GNUC__)
#pragma GCC optimize("fp-contract=off")
#elif defined(_MSC_VER)
#pragma fp_contract(off)
#endif

/** Width a normal map strength refers to, in pixels */
#define BOX_GEN_STRENGTH_WIDTH (512.0)

/** Largest number of tones of a layer */
#define BOX_GEN_MAX_COUNT (4096)

/** Round to the nearest whole number, halves up.
 *
 * @param v The value
 * @return The rounded value
 */
static int32_t box_gen_round(
    double v)
{
    return (int32_t)floor(v + 0.5);
}

/** Wrap an index into 0..n - 1.
 *
 * @param i The index
 * @param n The period
 * @return The index modulo n, not negative
 */
static int32_t box_gen_wrap(
    int32_t i,
    int32_t n)
{
    int32_t r = i % n;

    return r < 0 ? r + n : r;
}

/** Clamp the tones of a layer.
 *
 * @param layer The layer
 * @return Its number of tones, 0 for none
 */
static int32_t box_gen_tones(
    const TextureGenLayer *layer)
{
    int32_t tones = layer->tones;

    return tones < 0 ? 0 : (tones > BOX_GEN_MAX_COUNT ? BOX_GEN_MAX_COUNT : tones);
}

void box_texture_gen_height(
    const box_texture_gen_t *gen,
    float *height,
    int32_t *tone)
{
    int32_t count = gen->width * gen->height, l, i;
    double *sum = ecs_os_calloc_n(double, count);
    float *value = ecs_os_malloc_n(float, count);
    float *id = ecs_os_malloc_n(float, count);
    int32_t *scratch = NULL;
    if (tone) {
        ecs_os_memset(tone, 0, count * ECS_SIZEOF(int32_t));
    }

    for (l = 0; l < gen->layer_count; l ++) {
        TextureGenLayer layer = gen->layers[l];
        double amount = layer.amount, id_amount = layer.id_amount;
        double tone_amount = layer.tone_amount;
        int32_t tones = box_gen_tones(&layer);
        if (amount == 0 && id_amount == 0 && tone_amount == 0) {
            amount = 1.0;
        }

        tone_amount = tones > 1 ? tone_amount / (tones - 1) : 0.0;
        int32_t *t = NULL;
        if (tone && l == gen->palette_layer) {
            t = tone;
            if (!tones) {
                layer.tones = gen->palette_count;
            }
        } else if (tone_amount != 0) {
            if (!scratch) {
                scratch = ecs_os_malloc_n(int32_t, count);
            }

            t = scratch;
        }

        box_texture_gen_pattern(&layer, gen->seed, gen->width, gen->height, value, id, t);
        for (i = 0; i < count; i ++) {
            double v = amount * value[i] + id_amount * id[i];
            if (tone_amount != 0) {
                v += tone_amount * t[i];
            }

            if (layer.op == GenMultiply) {
                sum[i] *= v;
            } else if (layer.op == GenMax) {
                sum[i] = v > sum[i] ? v : sum[i];
            } else {
                sum[i] += v;
            }
        }
    }

    double lo = count ? sum[0] : 0, hi = lo;
    for (i = 1; i < count; i ++) {
        lo = sum[i] < lo ? sum[i] : lo;
        hi = sum[i] > hi ? sum[i] : hi;
    }

    double range = hi - lo;
    for (i = 0; i < count; i ++) {
        height[i] = range > 1e-12 ? (float)((sum[i] - lo) / range) : 0.5f;
    }

    ecs_os_free(sum);
    ecs_os_free(value);
    ecs_os_free(id);
    ecs_os_free(scratch);
}

/** Store a value in 0..1 as a byte.
 *
 * @param v The value
 * @return round(255 v), clamped
 */
static uint8_t box_gen_byte(
    double v)
{
    int32_t b = box_gen_round(v * 255.0);

    return (uint8_t)(b < 0 ? 0 : (b > 255 ? 255 : b));
}

/** Map a height through a color ramp.
 *
 * @param keys The keys in order of position, at least one
 * @param key_count Number of keys
 * @param h The height
 * @param p Receives the display encoded red, green and blue
 */
static void box_gen_ramp(
    const TextureGenKey *keys,
    int32_t key_count,
    double h,
    uint8_t *p)
{
    int32_t k;
    const rgb *a = &keys[0].color, *b = a;
    double t = 0;
    if (h >= keys[key_count - 1].position) {
        a = b = &keys[key_count - 1].color;
    } else if (h > keys[0].position) {
        for (k = 0; k + 1 < key_count && keys[k + 1].position <= h; k ++) { }
        double p0 = keys[k].position, p1 = keys[k + 1].position;
        a = &keys[k].color;
        b = &keys[k + 1].color;
        t = p1 > p0 ? (h - p0) / (p1 - p0) : 1.0;
    }

    p[0] = (uint8_t)box_gen_round(a->r + (b->r - a->r) * t);
    p[1] = (uint8_t)box_gen_round(a->g + (b->g - a->g) * t);
    p[2] = (uint8_t)box_gen_round(a->b + (b->b - a->b) * t);
}

void box_texture_gen_albedo(
    const float *height,
    int32_t count,
    const TextureGenKey *keys,
    int32_t key_count,
    const int32_t *tone,
    const rgb *palette,
    int32_t palette_count,
    uint8_t *rgba)
{
    int32_t i;
    bool tinted = palette && palette_count > 0;
    for (i = 0; i < count; i ++) {
        double h = height[i];
        uint8_t *p = &rgba[i * 4];
        p[3] = 255;
        if (!key_count) {
            p[0] = p[1] = p[2] = tinted ? 255 : box_gen_byte(h);
        } else {
            box_gen_ramp(keys, key_count, h, p);
        }

        if (tinted) {
            const rgb *c = &palette[(tone ? tone[i] : 0) % palette_count];
            p[0] = (uint8_t)box_gen_round((double)c->r * p[0] / 255.0);
            p[1] = (uint8_t)box_gen_round((double)c->g * p[1] / 255.0);
            p[2] = (uint8_t)box_gen_round((double)c->b * p[2] / 255.0);
        }
    }
}

void box_texture_gen_normal(
    const float *height,
    int32_t width,
    int32_t h,
    float strength,
    uint8_t *rgba)
{
    double scale = (double)strength * width / BOX_GEN_STRENGTH_WIDTH;
    int32_t x, y;
    for (y = 0; y < h; y ++) {
        const float *row = &height[y * width];
        const float *up = &height[box_gen_wrap(y - 1, h) * width];
        const float *down = &height[box_gen_wrap(y + 1, h) * width];
        for (x = 0; x < width; x ++) {
            double dx = ((double)row[box_gen_wrap(x + 1, width)]
                - row[box_gen_wrap(x - 1, width)]) * scale;
            double dy = ((double)down[x] - up[x]) * scale;
            double len = sqrt(dx * dx + dy * dy + 1.0);
            uint8_t *p = &rgba[(y * width + x) * 4];
            p[0] = box_gen_byte(0.5 - 0.5 * dx / len);
            p[1] = box_gen_byte(0.5 + 0.5 * dy / len);
            p[2] = box_gen_byte(0.5 + 0.5 / len);
            p[3] = 255;
        }
    }
}

void box_texture_gen_free(
    box_texture_gen_t *gen)
{
    if (gen) {
        ecs_os_free(gen->layers);
        ecs_os_free(gen->colors);
        ecs_os_free(gen->palette);
        ecs_os_free(gen);
    }
}

void box_texture_generate(
    box_texture_job_t *job)
{
    const box_texture_gen_t *gen = job->gen;
    int32_t count = gen->width * gen->height, i;
    float *height = ecs_os_malloc_n(float, count);
    int32_t *tone = NULL;
    if (gen->output == GenAlbedo && gen->palette_count) {
        tone = ecs_os_malloc_n(int32_t, count);
    }

    box_texture_gen_height(gen, height, tone);
    job->width = gen->width;
    job->height = gen->height;
    job->single_channel = gen->output == GenHeight;
    if (gen->output == GenAlbedo) {
        job->pixels = ecs_os_malloc(count * 4);
        box_texture_gen_albedo(height, count, gen->colors, gen->color_count, tone,
            tone ? gen->palette : NULL, tone ? gen->palette_count : 0, job->pixels);
    } else if (gen->output == GenNormal) {
        job->pixels = ecs_os_malloc(count * 4);
        box_texture_gen_normal(height, gen->width, gen->height, gen->strength, job->pixels);
    } else {
        job->pixels = ecs_os_malloc(count);
        for (i = 0; i < count; i ++) {
            job->pixels[i] = box_gen_byte(height[i]);
        }
    }

    ecs_os_free(height);
    ecs_os_free(tone);
}
