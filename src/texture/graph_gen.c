/**
 * @file texture/graph_gen.c
 * @brief The patterns of the layers of TextureGen and the node kinds of the graphs a TextureGen
 * lowers to that the CPU evaluates: periodic height fields of noise, blocks and cells.
 *
 * Every pattern repeats over the texture: the noise lattices have a whole number of cells across
 * it, the block cuts and the cell points wrap.
 *
 * The randomness is integer hashing, and no library function but the exact sqrt and floor of IEEE
 * 754 is used, so a description gives the same bytes on every platform.
 */

#include "texture.h"
#include <math.h>

#if defined(__clang__)
#pragma STDC FP_CONTRACT OFF
#elif defined(__GNUC__)
#pragma GCC optimize("fp-contract=off")
#elif defined(_MSC_VER)
#pragma fp_contract(off)
#endif

/** Most colors of a TexPalette */
#define BOX_TEXTURE_PALETTE_COLORS (BOX_TEXTURE_NODE_ARRAY_MAX)

/** Largest number of courses, blocks per course or cells along an axis */
#define BOX_GEN_MAX_COUNT (4096)

/** Largest number of noise octaves */
#define BOX_GEN_MAX_OCTAVES (16)

/** Unit gradients of the noise lattice, 22.5 degrees apart */
static const double box_gen_grad[16][2] = {
    { 1.0, 0.0 }, { 0.92387953251128674, 0.38268343236508978 },
    { 0.70710678118654752, 0.70710678118654752 }, { 0.38268343236508978, 0.92387953251128674 },
    { 0.0, 1.0 }, { -0.38268343236508978, 0.92387953251128674 },
    { -0.70710678118654752, 0.70710678118654752 }, { -0.92387953251128674, 0.38268343236508978 },
    { -1.0, 0.0 }, { -0.92387953251128674, -0.38268343236508978 },
    { -0.70710678118654752, -0.70710678118654752 }, { -0.38268343236508978, -0.92387953251128674 },
    { 0.0, -1.0 }, { 0.38268343236508978, -0.92387953251128674 },
    { 0.70710678118654752, -0.70710678118654752 }, { 0.92387953251128674, -0.38268343236508978 }
};

/** Scramble the bits of a value (lowbias32).
 *
 * @param x The value
 * @return The scrambled value
 */
static uint32_t box_gen_mix(
    uint32_t x)
{
    x ^= x >> 16;
    x *= 0x7feb352dU;
    x ^= x >> 15;
    x *= 0x846ca68bU;
    x ^= x >> 16;

    return x;
}

/** Combine a hash with a value.
 *
 * @param h The hash
 * @param v The value
 * @return The combined hash
 */
static uint32_t box_gen_hash(
    uint32_t h,
    uint32_t v)
{
    return box_gen_mix(h ^ box_gen_mix(v + 0x9e3779b9U));
}

/** Turn a hash into a number in [0, 1).
 *
 * @param h The hash
 * @return 24 bits of it as a fraction
 */
static double box_gen_unit(
    uint32_t h)
{
    return (double)(h >> 8) * (1.0 / 16777216.0);
}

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

/** Hermite smoothstep from lo to hi.
 *
 * @param lo Value that gives 0
 * @param hi Value that gives 1
 * @param x The value
 * @return 0..1
 */
static double box_gen_smooth(
    double lo,
    double hi,
    double x)
{
    double t = (x - lo) / (hi - lo);
    t = t < 0 ? 0 : (t > 1 ? 1 : t);

    return t * t * (3.0 - 2.0 * t);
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

/** Pick a random tone.
 *
 * @param r A number in [0, 1)
 * @param tones Number of tones, 0 for none
 * @return floor(r * tones), 0 without tones
 */
static int32_t box_gen_random_tone(
    double r,
    int32_t tones)
{
    int32_t tone = (int32_t)floor(r * tones);

    return tones < 1 ? 0 : (tone >= tones ? tones - 1 : tone);
}

/** Get the seed of a layer from the seed of its generator.
 *
 * @param layer The layer
 * @param seed Seed of the generator
 * @return The seed of the randomness of the layer
 */
static uint32_t box_gen_layer_seed(
    const TextureGenLayer *layer,
    int32_t seed)
{
    uint32_t h = box_gen_hash(0x5bd1e995U, (uint32_t)seed);
    h = box_gen_hash(h, (uint32_t)layer->seed);

    return box_gen_hash(h, (uint32_t)layer->kind);
}

/** Blend the gradients of the corners of a lattice cell at a position in the cell.
 *
 * @param corners Gradient index of the corners, left and right of the top, then of the bottom
 * @param fx Position across in the cell, 0..1
 * @param fy Position down in the cell, 0..1
 * @param u Fade of fx
 * @param v Fade of fy
 * @return The noise, within +-sqrt(2) / 2
 */
static double box_gen_perlin_blend(
    const uint32_t *corners,
    double fx,
    double fy,
    double u,
    double v)
{
    double dot[4];
    int32_t c;
    for (c = 0; c < 4; c ++) {
        int32_t cx = c & 1, cy = c >> 1;
        const double *g = box_gen_grad[corners[c]];
        dot[c] = g[0] * (fx - cx) + g[1] * (fy - cy);
    }

    double top = dot[0] + (dot[1] - dot[0]) * u;
    double bottom = dot[2] + (dot[3] - dot[2]) * u;

    return top + (bottom - top) * v;
}

/** Get the fade of a position in a lattice cell.
 *
 * @param f The position, 0..1
 * @return The fade
 */
static double box_gen_fade(
    double f)
{
    return f * f * f * (f * (f * 6.0 - 15.0) + 10.0);
}

/** Get the gradient index of a lattice point.
 *
 * @param seed Seed of the lattice
 * @param x Column of the point, wrapped
 * @param y Row of the point, wrapped
 * @return Index in box_gen_grad
 */
static uint32_t box_gen_gradient(
    uint32_t seed,
    int32_t x,
    int32_t y)
{
    return box_gen_hash(box_gen_hash(seed, (uint32_t)x), (uint32_t)y) & 15;
}

/** Evaluate periodic gradient noise.
 *
 * @param seed Seed of the lattice
 * @param x Position across, in lattice cells, 0..px
 * @param y Position down, in lattice cells, 0..py
 * @param px Lattice cells across, the period
 * @param py Lattice cells down, the period
 * @return The noise, within +-sqrt(2) / 2
 */
static double box_gen_perlin(
    uint32_t seed,
    double x,
    double y,
    int32_t px,
    int32_t py)
{
    int32_t ix = (int32_t)floor(x), iy = (int32_t)floor(y), c;
    double fx = x - ix, fy = y - iy;
    uint32_t corners[4];
    for (c = 0; c < 4; c ++) {
        corners[c] = box_gen_gradient(seed, box_gen_wrap(ix + (c & 1), px),
            box_gen_wrap(iy + (c >> 1), py));
    }

    return box_gen_perlin_blend(corners, fx, fy, box_gen_fade(fx), box_gen_fade(fy));
}

/** Add an octave of periodic gradient noise to a field. The gradients of the lattice are a
 * table and the terms of a column or row are computed once, unless the lattice has more points
 * than the field has pixels.
 *
 * @param seed Seed of the lattice
 * @param px Lattice cells across, the period
 * @param py Lattice cells down, the period
 * @param amp Amplitude of the octave
 * @param width Width in pixels
 * @param height Height in pixels
 * @param sum The field the noise is added to
 */
static void box_gen_noise_octave(
    uint32_t seed,
    int32_t px,
    int32_t py,
    double amp,
    int32_t width,
    int32_t height,
    double *sum)
{
    int32_t x, y, c;
    if ((int64_t)px * py > (int64_t)width * height) {
        for (y = 0; y < height; y ++) {
            double ny = (y + 0.5) * py / height;
            for (x = 0; x < width; x ++) {
                double nx = (x + 0.5) * px / width;
                sum[y * width + x] += amp * box_gen_perlin(seed, nx, ny, px, py);
            }
        }

        goto done;
    }

    uint8_t *grad = ecs_os_malloc_n(uint8_t, px * py);
    int32_t *col = ecs_os_malloc_n(int32_t, width * 2);
    double *cf = ecs_os_malloc_n(double, width * 2);
    for (y = 0; y < py; y ++) {
        for (x = 0; x < px; x ++) {
            grad[y * px + x] = (uint8_t)box_gen_gradient(seed, x, y);
        }
    }

    for (x = 0; x < width; x ++) {
        double nx = (x + 0.5) * px / width;
        int32_t ix = (int32_t)floor(nx);
        col[x * 2] = box_gen_wrap(ix, px);
        col[x * 2 + 1] = box_gen_wrap(ix + 1, px);
        cf[x * 2] = nx - ix;
        cf[x * 2 + 1] = box_gen_fade(cf[x * 2]);
    }

    for (y = 0; y < height; y ++) {
        double ny = (y + 0.5) * py / height;
        int32_t iy = (int32_t)floor(ny);
        double fy = ny - iy, v = box_gen_fade(fy);
        const uint8_t *top = &grad[box_gen_wrap(iy, py) * px];
        const uint8_t *bottom = &grad[box_gen_wrap(iy + 1, py) * px];
        for (x = 0; x < width; x ++) {
            uint32_t corners[4];
            for (c = 0; c < 4; c ++) {
                corners[c] = (c >> 1 ? bottom : top)[col[x * 2 + (c & 1)]];
            }

            sum[y * width + x] += amp * box_gen_perlin_blend(corners, cf[x * 2], fy,
                cf[x * 2 + 1], v);
        }
    }

    ecs_os_free(cf);
    ecs_os_free(col);
    ecs_os_free(grad);
done:
    return;
}

/** Fill a GenNoise layer: fbm of periodic gradient noise.
 *
 * @param layer The layer
 * @param seed Seed of the layer
 * @param width Width in pixels
 * @param height Height in pixels
 * @param value Receives the noise of each pixel, 0..1
 */
static void box_gen_noise(
    const TextureGenLayer *layer,
    uint32_t seed,
    int32_t width,
    int32_t height,
    float *value)
{
    int32_t octaves = layer->octaves > 0 ? layer->octaves : 1, o;
    double frequency = layer->frequency > 0 ? layer->frequency : 4.0;
    double lacunarity = layer->lacunarity > 0 ? layer->lacunarity : 2.0;
    double gain = layer->gain > 0 ? layer->gain : 0.5;
    double amp = 1.0, norm = 0.0;
    int32_t count = width * height, i;
    octaves = octaves > BOX_GEN_MAX_OCTAVES ? BOX_GEN_MAX_OCTAVES : octaves;
    double *sum = ecs_os_calloc_n(double, count);
    for (o = 0; o < octaves; o ++) {
        int32_t px = box_gen_round(frequency);
        px = px < 1 ? 1 : (px > BOX_GEN_MAX_COUNT ? BOX_GEN_MAX_COUNT : px);
        int32_t py = box_gen_round((double)px * height / width);
        py = py < 1 ? 1 : (py > BOX_GEN_MAX_COUNT ? BOX_GEN_MAX_COUNT : py);
        uint32_t s = box_gen_hash(box_gen_hash(seed, (uint32_t)o), (uint32_t)px);
        box_gen_noise_octave(s, px, py, amp, width, height, sum);
        norm += amp;
        amp *= gain;
        frequency *= lacunarity;
    }

    for (i = 0; i < count; i ++) {
        double v = 0.5 + 0.70710678118654752 * sum[i] / norm;
        value[i] = (float)(v < 0 ? 0 : (v > 1 ? 1 : v));
    }

    ecs_os_free(sum);
}

/** Fill a GenBlocks layer: courses of blocks with beveled joints.
 *
 * The block that starts at a cut keeps the index of its cut through the sort of the cuts, so a
 * cut that wraps past 1 moves the block in the order but not its tone.
 *
 * @param layer The layer
 * @param seed Seed of the layer
 * @param softness Width of the bevel as a fraction of the width, 0 for a hard edge, below 0
 * for 1.3 times the gap
 * @param width Width in pixels
 * @param height Height in pixels
 * @param value Receives the face mask of each pixel, 0..1
 * @param id Receives the random id of the block of each pixel, 0..1
 * @param tone Receives the tone of the block of each pixel, or NULL
 * @param random Receives a second random number of the block of each pixel, or NULL
 */
static void box_gen_blocks(
    const TextureGenLayer *layer,
    uint32_t seed,
    double softness,
    int32_t width,
    int32_t height,
    float *value,
    float *id,
    int32_t *tone,
    float *random)
{
    int32_t courses = layer->courses > 0 ? layer->courses : 8;
    int32_t n = layer->per_course > 0 ? layer->per_course : 4;
    int32_t k, i, j, x, y;
    courses = courses > BOX_GEN_MAX_COUNT ? BOX_GEN_MAX_COUNT : courses;
    n = n > BOX_GEN_MAX_COUNT ? BOX_GEN_MAX_COUNT : n;
    double half = 0.5 * layer->gap * width;
    double bevel = softness >= 0 ? softness * width : 1.3 * layer->gap * width;
    double *cuts = ecs_os_malloc_n(double, courses * n);
    float *ids = ecs_os_malloc_n(float, courses * n);
    float *randoms = ecs_os_malloc_n(float, courses * n);
    int32_t tones = box_gen_tones(layer);
    int32_t *order = ecs_os_malloc_n(int32_t, n);
    int32_t *block_tones = ecs_os_malloc_n(int32_t, courses * n);
    for (k = 0; k < courses; k ++) {
        double *c = &cuts[k * n];
        uint32_t hk = box_gen_hash(seed, (uint32_t)k);
        for (i = 0; i < n; i ++) {
            order[i] = i;
        }

        double shift = (k % 2) ? layer->stagger : 0.0;
        for (i = 0; i < n; i ++) {
            double jitter = (box_gen_unit(box_gen_hash(hk, (uint32_t)i)) * 2.0 - 1.0)
                * layer->jitter;
            double cut = (i + jitter + shift) / n;
            c[i] = cut - floor(cut);
        }

        for (i = 1; i < n; i ++) {
            double v = c[i];
            int32_t o = order[i];
            for (j = i; j > 0 && c[j - 1] > v; j --) {
                c[j] = c[j - 1];
                order[j] = order[j - 1];
            }

            c[j] = v;
            order[j] = o;
        }

        uint32_t hid = box_gen_hash(hk ^ 0xa511e9b3U, 1);
        uint32_t htone = box_gen_hash(hk ^ 0x3c6ef372U, 2);
        uint32_t hrandom = box_gen_hash(hk ^ 0x85ebca6bU, 3);
        for (i = 0; i < n; i ++) {
            int32_t b = order[i], t = 0;
            ids[k * n + i] = (float)box_gen_unit(box_gen_hash(hid, (uint32_t)i));
            randoms[k * n + i] = (float)box_gen_unit(box_gen_hash(hrandom, (uint32_t)i));
            if (tones > 0) {
                if (layer->tone_order == GenToneChecker) {
                    t = (k + b) % tones;
                } else if (layer->tone_order == GenToneCourses) {
                    t = k % tones;
                } else if (layer->tone_order == GenToneColumns) {
                    t = b % tones;
                } else {
                    t = box_gen_random_tone(
                        box_gen_unit(box_gen_hash(htone, (uint32_t)b)), tones);
                }
            }

            block_tones[k * n + i] = t;
        }
    }

    for (y = 0; y < height; y ++) {
        double v = (y + 0.5) * courses / height;
        k = (int32_t)floor(v);
        k = k >= courses ? courses - 1 : k;
        double dy = v - k < k + 1 - v ? v - k : k + 1 - v;
        dy *= (double)height / courses;
        const double *c = &cuts[k * n];
        for (x = 0; x < width; x ++) {
            double u = (x + 0.5) / width, start, end;
            for (i = n - 1; i >= 0 && c[i] > u; i --) { }
            if (i < 0) {
                i = n - 1;
                start = c[n - 1] - 1.0;
            } else {
                start = c[i];
            }

            end = i + 1 < n ? c[i + 1] : c[0] + 1.0;
            double dx = (u - start < end - u ? u - start : end - u) * width;
            double d = dx < dy ? dx : dy;
            double mask = bevel > 0 ? box_gen_smooth(half, half + bevel, d)
                : (d >= half ? 1.0 : 0.0);
            value[y * width + x] = (float)mask;
            id[y * width + x] = ids[k * n + i];
            if (tone) {
                tone[y * width + x] = block_tones[k * n + i];
            }

            if (random) {
                random[y * width + x] = randoms[k * n + i];
            }
        }
    }

    ecs_os_free(cuts);
    ecs_os_free(ids);
    ecs_os_free(randoms);
    ecs_os_free(order);
    ecs_os_free(block_tones);
}

/** Fill a GenCells layer: periodic Voronoi cells of jittered grid points.
 *
 * @param layer The layer
 * @param seed Seed of the layer
 * @param width Width in pixels
 * @param height Height in pixels
 * @param value Receives the distance of each pixel, 0..1
 * @param id Receives the random id of the cell of each pixel, 0..1
 * @param tone Receives the random tone of the cell of each pixel, or NULL
 */
static void box_gen_cells(
    const TextureGenLayer *layer,
    uint32_t seed,
    int32_t width,
    int32_t height,
    float *value,
    float *id,
    int32_t *tone)
{
    double count = layer->count > 0 ? layer->count : 64;
    double squash = layer->squash > 0 ? layer->squash : 1.0;
    double edge = layer->edge > 0 ? layer->edge : 0.25;
    int32_t gx = box_gen_round(sqrt(count * width / height / squash)), gy, i, j, x, y;
    gx = gx < 1 ? 1 : (gx > BOX_GEN_MAX_COUNT ? BOX_GEN_MAX_COUNT : gx);
    gy = box_gen_round(count / gx);
    gy = gy < 1 ? 1 : (gy > BOX_GEN_MAX_COUNT ? BOX_GEN_MAX_COUNT : gy);
    double cw = (double)width / gx, ch = (double)height / gy;
    double size = sqrt(cw * ch * squash);
    double *jx = ecs_os_malloc_n(double, gx * gy);
    double *jy = ecs_os_malloc_n(double, gx * gy);
    float *ids = ecs_os_malloc_n(float, gx * gy);
    int32_t *cell_tones = ecs_os_malloc_n(int32_t, gx * gy);
    int32_t tones = box_gen_tones(layer);
    for (j = 0; j < gy; j ++) {
        for (i = 0; i < gx; i ++) {
            uint32_t h = box_gen_hash(box_gen_hash(seed, (uint32_t)i), (uint32_t)j);
            jx[j * gx + i] = 0.15 + 0.7 * box_gen_unit(box_gen_hash(h, 0));
            jy[j * gx + i] = 0.15 + 0.7 * box_gen_unit(box_gen_hash(h, 1));
            ids[j * gx + i] = (float)box_gen_unit(box_gen_hash(h, 2));
            cell_tones[j * gx + i] = box_gen_random_tone(box_gen_unit(box_gen_hash(h, 3)), tones);
        }
    }

    for (y = 0; y < height; y ++) {
        double py = y + 0.5;
        int32_t cj = (int32_t)floor(py / ch);
        for (x = 0; x < width; x ++) {
            double px = x + 0.5, d1 = 1e30, d2 = 1e30;
            int32_t ci = (int32_t)floor(px / cw), oi, oj, nearest = 0;
            for (oj = -2; oj <= 2; oj ++) {
                int32_t wj = box_gen_wrap(cj + oj, gy);
                for (oi = -2; oi <= 2; oi ++) {
                    int32_t cell = wj * gx + box_gen_wrap(ci + oi, gx);
                    double dx = px - (ci + oi + jx[cell]) * cw;
                    double dy = (py - (cj + oj + jy[cell]) * ch) * squash;
                    double d = sqrt(dx * dx + dy * dy);
                    if (d < d1) {
                        d2 = d1;
                        d1 = d;
                        nearest = cell;
                    } else if (d < d2) {
                        d2 = d;
                    }
                }
            }

            double v;
            if (layer->distance == GenEdge) {
                v = box_gen_smooth(0.0, edge, (d2 - d1) / size);
            } else {
                v = d1 / size;
                v = v > 1 ? 1 : v;
            }

            value[y * width + x] = (float)v;
            id[y * width + x] = ids[nearest];
            if (tone) {
                tone[y * width + x] = cell_tones[nearest];
            }
        }
    }

    ecs_os_free(jx);
    ecs_os_free(jy);
    ecs_os_free(ids);
    ecs_os_free(cell_tones);
}

void box_texture_gen_pattern(
    const TextureGenLayer *layer,
    int32_t seed,
    int32_t width,
    int32_t height,
    float *value,
    float *id,
    int32_t *tone)
{
    uint32_t s = box_gen_layer_seed(layer, seed);
    int32_t count = width * height;
    if (layer->kind == GenBlocks) {
        box_gen_blocks(layer, s, layer->softness > 0 ? layer->softness : -1.0, width, height,
            value, id, tone, NULL);
    } else if (layer->kind == GenCells) {
        box_gen_cells(layer, s, width, height, value, id, tone);
    } else {
        box_gen_noise(layer, s, width, height, value);
        ecs_os_memset(id, 0, count * ECS_SIZEOF(float));
        if (tone) {
            ecs_os_memset(tone, 0, count * ECS_SIZEOF(int32_t));
        }
    }
}

/** Read a 32 bit word of the parameters of a node.
 *
 * @param node The node
 * @param offset Byte offset of the word in its parameters
 * @return The word
 */
static uint32_t box_texture_gen_word(
    const box_texture_cpu_node_t *node,
    int32_t offset)
{
    uint32_t word;
    ecs_os_memcpy(&word, node->params + offset, ECS_SIZEOF(uint32_t));

    return word;
}

/** Read an f32 of the parameters of a node.
 *
 * @param node The node
 * @param offset Byte offset of the f32 in its parameters
 * @return The value
 */
static float box_texture_gen_float(
    const box_texture_cpu_node_t *node,
    int32_t offset)
{
    float value;
    ecs_os_memcpy(&value, node->params + offset, ECS_SIZEOF(float));

    return value;
}

/** Pack the colors of a TexPalette: a word per channel.
 *
 * @param node The TexPalette
 * @param origin Not used
 * @param area Not used, every color is packed
 * @param max Most colors
 * @param out Receives a vec4 per color
 * @param count Receives the number of colors
 * @return NULL, every palette is valid
 */
static char* box_texture_palette_pack(
    const void *node,
    const double *origin,
    const double *area,
    int32_t max,
    uint32_t *out,
    int32_t *count)
{
    const TexPalette *palette = node;
    const rgb *colors = ecs_vec_first_t(&palette->colors, rgb);
    int32_t i;
    *count = glm_imin(ecs_vec_count(&palette->colors), max);
    for (i = 0; i < *count; i ++) {
        out[i * 4] = colors[i].r;
        out[i * 4 + 1] = colors[i].g;
        out[i * 4 + 2] = colors[i].b;
    }

    return NULL;
}

/** Evaluate a TexPalette node.
 *
 * @param node The node
 * @return NULL
 */
static char* box_texture_palette_cpu(
    const box_texture_cpu_node_t *node)
{
    int32_t count = node->width * node->height, i, c;
    int32_t tones = (int32_t)box_texture_gen_word(node, 0);
    int32_t colors = (int32_t)box_texture_gen_word(node, node->param_size - 12);
    int32_t first = node->param_size + 32;
    for (i = 0; i < count; i ++) {
        double *out = &node->out[i * 4];
        int32_t tone = 0;
        for (c = 0; c < 4; c ++) {
            out[c] = box_texture_cpu_input(node, 0, i, c);
        }

        if (!colors) {
            continue;
        }

        if (tones > 1) {
            tone = (int32_t)floor(box_texture_cpu_input(node, 1, i, 0) * (tones - 1) + 0.5);
            tone = tone < 0 ? 0 : tone;
        }

        int32_t color = first + (tone % colors) * 16;
        for (c = 0; c < 3; c ++) {
            double stored = box_texture_cpu_byte(box_texture_cpu_srgb(out[c]));
            double tint = box_texture_gen_word(node, color + c * 4);
            double v = floor(tint * stored / 255.0 + 0.5);
            out[c] = box_texture_cpu_linear((v > 255 ? 255 : v) / 255.0);
        }
    }

    return NULL;
}

/** Evaluate a TexRescale node.
 *
 * @param node The node
 * @return NULL
 */
static char* box_texture_rescale_cpu(
    const box_texture_cpu_node_t *node)
{
    int32_t count = node->width * node->height, i;
    double lo = box_texture_cpu_input(node, 0, 0, 0), hi = lo;
    for (i = 1; i < count; i ++) {
        double v = box_texture_cpu_input(node, 0, i, 0);
        lo = v < lo ? v : lo;
        hi = v > hi ? v : hi;
    }

    double range = hi - lo;
    for (i = 0; i < count; i ++) {
        node->out[i] = range > 1e-12
            ? (float)((box_texture_cpu_input(node, 0, i, 0) - lo) / range)
            : 0.5f;
    }

    return NULL;
}

/** Fill the channels of a vector of a block or cell pattern: the value, the id, the tone level
 * tone / (tones - 1) and a random number.
 *
 * @param node The node
 * @param tones Tones of the pattern, clamped
 * @param value Value of each texel
 * @param id Id of each texel
 * @param tone Tone of each texel
 * @param random Random number of each texel, NULL for 0
 */
static void box_texture_gen_channels(
    const box_texture_cpu_node_t *node,
    int32_t tones,
    const float *value,
    const float *id,
    const int32_t *tone,
    const float *random)
{
    int32_t count = node->width * node->height, i;
    for (i = 0; i < count; i ++) {
        double *out = &node->out[i * 4];
        out[0] = value[i];
        out[1] = id[i];
        out[2] = tones > 1 ? (double)tone[i] / (tones - 1) : 0.0;
        out[3] = random ? random[i] : 0.0;
    }
}

/** Evaluate a TexBlocks node at the texels of the image, as box_texture_gen_pattern makes a
 * GenBlocks layer.
 *
 * @param node The node
 * @return Why it cannot be evaluated: with a coords node
 */
static char* box_texture_blocks_cpu(
    const box_texture_cpu_node_t *node)
{
    int32_t count = node->width * node->height;
    char *result = NULL;
    if (node->inputs[0]) {
        result = ecs_os_strdup("TexBlocks with a coords node is not evaluated on the CPU");
        goto done;
    }

    TextureGenLayer layer = {
        .kind = GenBlocks,
        .courses = (int32_t)box_texture_gen_word(node, 0),
        .per_course = (int32_t)box_texture_gen_word(node, 4),
        .tones = (int32_t)box_texture_gen_word(node, 8),
        .tone_order = (TextureGenToneOrder)box_texture_gen_word(node, 12),
        .gap = box_texture_gen_float(node, 16),
        .jitter = box_texture_gen_float(node, 20),
        .stagger = box_texture_gen_float(node, 24),
        .seed = (int32_t)box_texture_gen_word(node, 36)
    };
    float *value = ecs_os_malloc_n(float, count);
    float *id = ecs_os_malloc_n(float, count);
    float *random = ecs_os_malloc_n(float, count);
    int32_t *tone = ecs_os_malloc_n(int32_t, count);
    box_gen_blocks(&layer, box_gen_layer_seed(&layer, (int32_t)box_texture_gen_word(node, 32)),
        box_texture_gen_float(node, 28), node->width, node->height, value, id, tone, random);
    box_texture_gen_channels(node, box_gen_tones(&layer), value, id, tone, random);
    ecs_os_free(value);
    ecs_os_free(id);
    ecs_os_free(random);
    ecs_os_free(tone);
done:
    return result;
}

/** Evaluate a TexTiledNoise node.
 *
 * @param node The node
 * @return NULL
 */
static char* box_texture_tiled_noise_cpu(
    const box_texture_cpu_node_t *node)
{
    int32_t count = node->width * node->height, i;
    TextureGenLayer layer = {
        .kind = GenNoise,
        .frequency = box_texture_gen_float(node, 0),
        .octaves = (int32_t)box_texture_gen_word(node, 4),
        .lacunarity = box_texture_gen_float(node, 8),
        .gain = box_texture_gen_float(node, 12),
        .seed = (int32_t)box_texture_gen_word(node, 20)
    };
    float *value = ecs_os_malloc_n(float, count);
    box_gen_noise(&layer, box_gen_layer_seed(&layer, (int32_t)box_texture_gen_word(node, 16)),
        node->width, node->height, value);
    for (i = 0; i < count; i ++) {
        node->out[i] = value[i];
    }

    ecs_os_free(value);

    return NULL;
}

/** Evaluate a TexTiledCells node.
 *
 * @param node The node
 * @return NULL
 */
static char* box_texture_tiled_cells_cpu(
    const box_texture_cpu_node_t *node)
{
    int32_t count = node->width * node->height;
    TextureGenLayer layer = {
        .kind = GenCells,
        .count = (int32_t)box_texture_gen_word(node, 0),
        .squash = box_texture_gen_float(node, 4),
        .edge = box_texture_gen_float(node, 8),
        .distance = (TextureGenDistance)box_texture_gen_word(node, 12),
        .tones = (int32_t)box_texture_gen_word(node, 16),
        .seed = (int32_t)box_texture_gen_word(node, 24)
    };
    float *value = ecs_os_malloc_n(float, count);
    float *id = ecs_os_malloc_n(float, count);
    int32_t *tone = ecs_os_malloc_n(int32_t, count);
    box_gen_cells(&layer, box_gen_layer_seed(&layer, (int32_t)box_texture_gen_word(node, 20)),
        node->width, node->height, value, id, tone);
    box_texture_gen_channels(node, box_gen_tones(&layer), value, id, tone, NULL);
    ecs_os_free(value);
    ecs_os_free(id);
    ecs_os_free(tone);

    return NULL;
}

void box_texture_gen_kinds_register(
    ecs_world_t *world)
{
    box_texture_node_register_cpu(world, &(box_texture_node_desc_t){
        .component = ecs_id(TexPalette),
        .output = TexVector,
        .inputs = {
            { "color", offsetof(TexPalette, color), TexVector, "color_value",
                offsetof(TexPalette, color_value) },
            { "tone", offsetof(TexPalette, tone), TexScalar, "tone_value",
                offsetof(TexPalette, tone_value) }
        },
        .params = {{ "tones", offsetof(TexPalette, tones), 4, BOX_TEXTURE_PARAM_I32 }},
        .array = { "colors", offsetof(TexPalette, colors), ECS_SIZEOF(rgb),
            BOX_TEXTURE_PALETTE_COLORS, box_texture_palette_pack }
    }, box_texture_palette_cpu);

    box_texture_node_register_cpu(world, &(box_texture_node_desc_t){
        .component = ecs_id(TexRescale),
        .output = TexScalar,
        .inputs = {
            { "input", offsetof(TexRescale, input), TexScalar, "input_value",
                offsetof(TexRescale, input_value) }
        }
    }, box_texture_rescale_cpu);

    box_texture_node_register_cpu(world, &(box_texture_node_desc_t){
        .component = ecs_id(TexTiledNoise),
        .output = TexScalar,
        .params = {
            { "frequency", offsetof(TexTiledNoise, frequency), 4, BOX_TEXTURE_PARAM_F32 },
            { "octaves", offsetof(TexTiledNoise, octaves), 4, BOX_TEXTURE_PARAM_I32 },
            { "lacunarity", offsetof(TexTiledNoise, lacunarity), 4, BOX_TEXTURE_PARAM_F32 },
            { "gain", offsetof(TexTiledNoise, gain), 4, BOX_TEXTURE_PARAM_F32 },
            { "seed", offsetof(TexTiledNoise, seed), 4, BOX_TEXTURE_PARAM_I32 },
            { "layer_seed", offsetof(TexTiledNoise, layer_seed), 4, BOX_TEXTURE_PARAM_I32 }
        }
    }, box_texture_tiled_noise_cpu);

    box_texture_node_register_cpu(world, &(box_texture_node_desc_t){
        .component = ecs_id(TexTiledCells),
        .output = TexVector,
        .params = {
            { "count", offsetof(TexTiledCells, count), 4, BOX_TEXTURE_PARAM_I32 },
            { "squash", offsetof(TexTiledCells, squash), 4, BOX_TEXTURE_PARAM_F32 },
            { "edge", offsetof(TexTiledCells, edge), 4, BOX_TEXTURE_PARAM_F32 },
            { "distance", offsetof(TexTiledCells, distance), 4, BOX_TEXTURE_PARAM_I32 },
            { "tones", offsetof(TexTiledCells, tones), 4, BOX_TEXTURE_PARAM_I32 },
            { "seed", offsetof(TexTiledCells, seed), 4, BOX_TEXTURE_PARAM_I32 },
            { "layer_seed", offsetof(TexTiledCells, layer_seed), 4, BOX_TEXTURE_PARAM_I32 }
        }
    }, box_texture_tiled_cells_cpu);

    box_texture_node_kind_t *blocks = box_graph_kind_of(&box_textures_get(world)->node_kinds,
        ecs_id(TexBlocks));
    if (blocks) {
        blocks->cpu = box_texture_blocks_cpu;
    }
}
