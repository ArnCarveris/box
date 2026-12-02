/**
 * @file particle/simulate.h
 * @brief C twin of the particle simulation of etc/shaders/particle_sim.wgsl and
 * etc/shaders/include/particle.wgsl that the extract shares with the shaders: the hash, the
 * range draws, the lifetimes, the spawn phase and cone, the baked curves and gradients and the
 * points sampled from a mesh. The rest of the twin lives with the particle tests.
 *
 * Every function here has a WGSL twin with the same name minus the box_ prefix; a change to
 * one is a change to both. Lifetimes are whole microseconds, so the spawn accounting of the
 * extract and the integrate pass agree on the frame every particle dies in.
 */

#ifndef BOX_PARTICLE_SIMULATE_H
#define BOX_PARTICLE_SIMULATE_H

#include <box.h>
#include <math.h>
#include <string.h>

/** Hash stream of the lifetime of a particle */
#define BOX_PARTICLE_STREAM_LIFE (0u)

/** Hash stream of the speed of a particle */
#define BOX_PARTICLE_STREAM_SPEED (1u)

/** Hash stream of the size of a particle */
#define BOX_PARTICLE_STREAM_SIZE (2u)

/** Hash stream of the initial rotation of a particle */
#define BOX_PARTICLE_STREAM_ROTATION (3u)

/** Hash stream of the spin of a particle */
#define BOX_PARTICLE_STREAM_SPIN (4u)

/** Hash stream of the opacity of a particle */
#define BOX_PARTICLE_STREAM_OPACITY (5u)

/** First of the two hash streams of the direction of a particle in its cone */
#define BOX_PARTICLE_STREAM_DIRECTION (9u)

/** Hash stream of the triangle of a mesh table point */
#define BOX_PARTICLE_STREAM_TRIANGLE (12u)

/** First of the two hash streams of the barycentric coordinates of a mesh table point */
#define BOX_PARTICLE_STREAM_BARY (13u)

/** First of the three hash streams of the color of a particle, one per channel */
#define BOX_PARTICLE_STREAM_COLOR (15u)

/** Hash stream of the phase of the wander field of an emitter, drawn for indices 0 to 2 */
#define BOX_PARTICLE_STREAM_WANDER (18u)

/** Hash stream of the radial speed of a particle */
#define BOX_PARTICLE_STREAM_RADIAL (19u)

/** Card words, one uint32_t per particle of a ParticleCard pool, one pool slot holds */
#define BOX_PARTICLE_CARD_WORDS (8u)

/** Rows of the curve table a vector curve of ParticleMotion takes, four floats per sample: the
 * velocity x, y and z and the speed, or the force x, y and z and the drag */
#define BOX_PARTICLE_VECTOR_ROWS (4)

/** Ground collision mode of an emitter without a ground plane */
#define BOX_PARTICLE_GROUND_NONE (0u)

/** Ground collision mode of particles that bounce off the ground plane */
#define BOX_PARTICLE_GROUND_BOUNCE (1u)

/** Ground collision mode of particles that die on the ground plane */
#define BOX_PARTICLE_GROUND_DIE (2u)

/** Longest lifetime in microseconds, so a lifetime and a frame delta fit in 32 bits */
#define BOX_PARTICLE_LIFE_MAX_US (4000000000u)

/** Period of each axis of the argument of the wander field: sin(q) and sin(1.618 q) both repeat
 * after 1000 pi, up to 1e-4 radians for the float 1.618 */
#define BOX_PARTICLE_WANDER_PERIOD (3141.592653589793)

/** Points of the table an EmitterMesh spawns from */
#define BOX_PARTICLE_MESH_POINTS (4096)

/** Samples of a row of the curve table, from age 0 to 1: 63 intervals, so keys at 1/3 and 2/3,
 * as the float of 1.0f / 3.0f and 2.0f / 3.0f, fall on the samples 21 and 42 */
#define BOX_PARTICLE_CURVE_SAMPLES (64)

/** Row of a constant curve, which reads no row of the curve table */
#define BOX_PARTICLE_CURVE_CONSTANT (0xFFFFFFFFu)

/** Rows of the curve table a gradient takes, a linear color of four floats per sample */
#define BOX_PARTICLE_GRADIENT_ROWS (4)

/** Rows of the curve table a spin curve takes, its values and their accumulated area */
#define BOX_PARTICLE_SPIN_ROWS (2)

/** A sampled point of the surface of a mesh, as TablePoint in particle.wgsl */
typedef struct box_particle_point_t {
    float position[4];      /**< Position in the space of the source shape, w unused */
    float normal[4];        /**< Unit normal of the surface, w unused */
} box_particle_point_t;

/** A particle as the pools hold it, as Particle in particle.wgsl.
 *
 * Size, rotation, spin and opacity are drawn again from the seed and the index when the
 * particle is drawn, so a slot holds only what moves.
 */
typedef struct box_particle_t {
    float position[3];      /**< World position, in the space of a local emitter */
    uint32_t remaining;     /**< Microseconds left to live, 0 for a free slot */
    float velocity[3];      /**< World velocity, in the space of a local emitter */
    uint32_t index;         /**< Spawn index of the particle in its emitter */
} box_particle_t;

/** The rows of the curves of a ParticleMotion, as MotionRows in particle.wgsl. The velocity and
 * the speed are one vector curve of four floats per sample, the force and the drag another, so
 * the block of an emitter names two rows and their max rows */
typedef struct box_particle_motion_rows_t {
    uint32_t velocity_row;  /**< First of the BOX_PARTICLE_VECTOR_ROWS rows of the velocity and
                             *   the speed, BOX_PARTICLE_CURVE_CONSTANT while all four are
                             *   constant */
    uint32_t velocity_max_row; /**< First row of their max curves, BOX_PARTICLE_CURVE_CONSTANT
                             *   when they have none */
    uint32_t force_row;     /**< First row of the force and the drag, as velocity_row */
    uint32_t force_max_row; /**< First row of their max curves, as velocity_max_row */
    float velocity[4];      /**< Velocity xyz and speed w while constant */
    float force[4];         /**< Force xyz and drag w while constant */
} box_particle_motion_rows_t;

/** What a particle draws from its streams, as the spawn and the draw shaders draw it */
typedef struct box_particle_sample_t {
    float direction[3];     /**< Unit direction in emitter space, zero for none */
    float speed;            /**< Initial speed */
    float radial;           /**< Initial speed away from the origin of the emitter */
    uint32_t life;          /**< Lifetime in microseconds */
    float size;             /**< Diameter */
    float rotation;         /**< Initial rotation in degrees */
    float spin;             /**< Spin in degrees per second */
    float opacity;          /**< Opacity */
    float color[3];         /**< Linear color */
} box_particle_sample_t;

/** Hash a word, the PCG hash of Jarzynski and Olano, "Hash Functions for GPU Rendering".
 *
 * @param v The word
 * @return The hash
 */
static inline uint32_t box_particle_pcg(
    uint32_t v)
{
    uint32_t state = v * 747796405u + 2891336453u;
    uint32_t word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;

    return (word >> 22u) ^ word;
}

/** Hash the draw of one stream of one particle of an emitter.
 *
 * @param seed The seed of the emitter
 * @param index The spawn index of the particle
 * @param stream The stream, one per value drawn
 * @return The hash
 */
static inline uint32_t box_particle_hash(
    uint32_t seed,
    uint32_t index,
    uint32_t stream)
{
    return box_particle_pcg(box_particle_pcg(seed + box_particle_pcg(stream)) + index);
}

/** Turn a hash into a number in [0, 1), from its upper 24 bits so the float is exact.
 *
 * @param h The hash
 * @return The number
 */
static inline float box_particle_unit(
    uint32_t h)
{
    return (float)(h >> 8u) * (1.0f / 16777216.0f);
}

/** Draw from a range with a number in [0, 1).
 *
 * @param min Smallest value
 * @param max Largest value, a max not above min hands out min
 * @param u The number
 * @return The value
 */
static inline float box_particle_range(
    float min,
    float max,
    float u)
{
    return max > min ? min + (max - min) * u : min;
}

/** Draw one stream of a particle from a range.
 *
 * @param seed The seed of the emitter
 * @param index The spawn index of the particle
 * @param stream The stream of the value
 * @param min Smallest value
 * @param max Largest value, a max not above min hands out min
 * @return The value
 */
static inline float box_particle_draw(
    uint32_t seed,
    uint32_t index,
    uint32_t stream,
    float min,
    float max)
{
    return box_particle_range(min, max,
        box_particle_unit(box_particle_hash(seed, index, stream)));
}

/** Draw the color of a particle, each channel from its own stream around the color.
 *
 * @param seed The seed of the emitter
 * @param index The spawn index of the particle
 * @param color Display encoded color, 0 to 1 per channel
 * @param variance Display encoded amount per channel the color is drawn around color
 * @param out Receives the linear color, of the display encoded draw clamped to 0 to 1
 */
static inline void box_particle_color(
    uint32_t seed,
    uint32_t index,
    const float *color,
    const float *variance,
    float *out)
{
    int32_t c;
    for (c = 0; c < 3; c ++) {
        float u = box_particle_unit(
            box_particle_hash(seed, index, BOX_PARTICLE_STREAM_COLOR + (uint32_t)c));
        float v = color[c] + (2.0f * u - 1.0f) * variance[c];
        out[c] = box_srgb_to_linear(fminf(fmaxf(v, 0.0f), 1.0f));
    }
}

/** Convert seconds to whole microseconds, clamped to 0 to BOX_PARTICLE_LIFE_MAX_US.
 *
 * @param seconds The seconds
 * @return The microseconds, 0 for a value that is not a positive number
 */
static inline uint32_t box_particle_us(
    double seconds)
{
    double us = seconds * 1e6;
    uint32_t result = 0;
    if (us >= (double)BOX_PARTICLE_LIFE_MAX_US) {
        result = BOX_PARTICLE_LIFE_MAX_US;
    } else if (us > 0) {
        result = (uint32_t)(us + 0.5);
    }

    return result;
}

/** Draw the lifetime of a particle in whole microseconds, integers only so the GPU and the
 * spawn accounting agree.
 *
 * @param seed The seed of the emitter
 * @param index The spawn index of the particle
 * @param min Shortest lifetime in microseconds
 * @param span Microseconds the longest lifetime is above min, 0 for min
 * @return The lifetime, min to min + span
 */
static inline uint32_t box_particle_life(
    uint32_t seed,
    uint32_t index,
    uint32_t min,
    uint32_t span)
{
    uint32_t h = box_particle_hash(seed, index, BOX_PARTICLE_STREAM_LIFE);

    return span ? min + h % (span + 1u) : min;
}

/** Draw a direction in the cone around a unit direction, uniform over the solid angle.
 *
 * @param n The unit direction, or zero for none
 * @param cos_spread Cosine of the half angle of the cone
 * @param u Two numbers in [0, 1)
 * @param out Receives the unit direction, zero when n is zero
 */
static inline void box_particle_cone(
    const float *n,
    float cos_spread,
    const float *u,
    float *out)
{
    float cos_t = 1.0f - u[0] * (1.0f - cos_spread);
    float sin_t = sqrtf(fmaxf(0.0f, 1.0f - cos_t * cos_t));
    float phi = 6.28318530718f * u[1];
    float x = sin_t * cosf(phi), y = sin_t * sinf(phi);
    float sign = n[2] >= 0.0f ? 1.0f : -1.0f;
    float a = -1.0f / (sign + n[2]);
    float b = n[0] * n[1] * a;
    float t[3] = { 1.0f + sign * n[0] * n[0] * a, sign * b, -sign * n[0] };
    float s[3] = { b, sign + n[1] * n[1] * a, -n[1] };
    int32_t i;
    if (n[0] == 0.0f && n[1] == 0.0f && n[2] == 0.0f) {
        out[0] = out[1] = out[2] = 0.0f;
    } else {
        for (i = 0; i < 3; i ++) {
            out[i] = t[i] * x + s[i] * y + n[i] * cos_t;
        }
    }
}

/** Draw the phase of the wander field of an emitter from its seed, which the extract sends in
 * the block, so it has no WGSL twin.
 *
 * @param seed The seed of the emitter
 * @param out Receives the phase, 0 to 64 per axis
 */
static inline void box_particle_phase(
    uint32_t seed,
    float *out)
{
    uint32_t c;
    for (c = 0; c < 3; c ++) {
        out[c] = 64.0f * box_particle_unit(
            box_particle_hash(seed, c, BOX_PARTICLE_STREAM_WANDER));
    }
}

/** Offset the phase of the wander field of an emitter by the displacement of its frame of
 * reference, so the field at a world position is the one at the position minus the offset.
 *
 * The shift wraps at BOX_PARTICLE_WANDER_PERIOD, so the phase stays small however far the frame
 * moved. The extract sends the phase in the block, so it has no WGSL twin.
 *
 * @param phase The phase from the seed
 * @param offset World displacement of the frame of reference
 * @param scale Frequency multiplier of the field
 * @param out Receives the phase
 */
static inline void box_particle_frame_phase(
    const float *phase,
    const double *offset,
    float scale,
    float *out)
{
    int32_t c;
    for (c = 0; c < 3; c ++) {
        out[c] = (float)((double)phase[c] -
            fmod(offset[c] * (double)scale, BOX_PARTICLE_WANDER_PERIOD));
    }
}

/** Draw the properties of a particle of an emitter as the spawn and the draw shaders do, each
 * from its own stream.
 *
 * @param emitter The emitter
 * @param index The spawn index of the particle
 * @param out Receives the draws
 */
void box_particle_sample(
    const ParticleEmitter *emitter,
    uint32_t index,
    box_particle_sample_t *out);

/** Decode an 8 bit display encoded channel to linear.
 *
 * @param c The channel
 * @return The linear value, 0 to 1
 */
static inline float box_particle_linear(
    uint8_t c)
{
    return box_srgb_to_linear((float)c / 255.0f);
}

/** Bake a ParticleCurve to a row of BOX_PARTICLE_CURVE_SAMPLES samples from age 0 to 1, as the
 * curve table holds it, by box_curve_bake: sample i is at the time i / 63, so a key at the float
 * of 1.0f / 3.0f or 2.0f / 3.0f lands exactly on the sample 21 or 42.
 *
 * The Curve views the keys of the ParticleCurve, so it allocates nothing.
 *
 * @param curve The curve, valid by box_particle_curve_check
 * @param fallback The value without keys, the default of its field
 * @param out Receives BOX_PARTICLE_CURVE_SAMPLES samples
 */
static inline void box_particle_curve_bake(
    const ParticleCurve *curve,
    float fallback,
    float *out)
{
    Curve view = { .kind = curve->kind, .keys = curve->keys };
    box_curve_bake(&view, 0.0f, 1.0f, BOX_PARTICLE_CURVE_SAMPLES, fallback, out);
}

/** Bake the accumulated area under a row of samples, the row the curve table holds after the
 * values of a spin curve: area[i] is the area under the sampled curve from age 0 to sample i,
 * exact for the curve linear between the samples.
 *
 * @param values BOX_PARTICLE_CURVE_SAMPLES samples from age 0 to 1
 * @param out Receives BOX_PARTICLE_CURVE_SAMPLES areas, in normalized age times value
 */
static inline void box_particle_curve_bake_area(
    const float *values,
    float *out)
{
    double dt = 1.0 / (double)(BOX_PARTICLE_CURVE_SAMPLES - 1), sum = 0.0;
    int32_t i;
    out[0] = 0.0f;
    for (i = 1; i < BOX_PARTICLE_CURVE_SAMPLES; i ++) {
        sum += 0.5 * dt * ((double)values[i - 1] + (double)values[i]);
        out[i] = (float)sum;
    }
}

/** Bake a ParticleGradient to BOX_PARTICLE_GRADIENT_ROWS rows of the curve table, a linear color
 * of four floats per sample, w 1: each channel of the linear colors of the keys is a Curve of the
 * kind of the gradient with flat slopes, baked as a ParticleCurve; without keys it is white.
 *
 * @param gradient The gradient, valid by box_particle_gradient_check
 * @param out Receives BOX_PARTICLE_CURVE_SAMPLES colors of four floats
 */
static inline void box_particle_gradient_bake(
    const ParticleGradient *gradient,
    float *out)
{
    const ParticleGradientKey *keys = ecs_vec_first_t(&gradient->keys, ParticleGradientKey);
    int32_t c, i, count = ecs_vec_count(&gradient->keys);
    float row[BOX_PARTICLE_CURVE_SAMPLES];
    CurveKey local[BOX_PARTICLE_CURVE_SAMPLES];
    CurveKey *channel = count > BOX_PARTICLE_CURVE_SAMPLES
        ? ecs_os_malloc_n(CurveKey, count) : local;
    Curve curve = {
        .kind = gradient->kind,
        .keys = { .array = channel, .count = count, .size = count }
    };
#ifdef FLECS_SANITIZE
    curve.keys.elem_size = ECS_SIZEOF(CurveKey);
#endif
    for (c = 0; c < 3; c ++) {
        for (i = 0; i < count; i ++) {
            const rgb *color = &keys[i].color;
            uint8_t v = c == 0 ? color->r : (c == 1 ? color->g : color->b);
            channel[i] = (CurveKey){ .time = keys[i].time, .value = box_particle_linear(v) };
        }

        box_curve_bake(&curve, 0.0f, 1.0f, BOX_PARTICLE_CURVE_SAMPLES, 1.0f, row);
        for (i = 0; i < BOX_PARTICLE_CURVE_SAMPLES; i ++) {
            out[i * 4 + c] = row[i];
        }
    }

    for (i = 0; i < BOX_PARTICLE_CURVE_SAMPLES; i ++) {
        out[i * 4 + 3] = 1.0f;
    }

    if (channel != local) {
        ecs_os_free(channel);
    }
}

/** Get the pool slots that hold the card words of a ParticleCard pool, one word per particle,
 * after its particle slots: a card word is 0 while the card is in the air and 1 plus the age in
 * microseconds at which it came to rest on the ground plane once it rests.
 *
 * @param capacity Particle slots of the pool
 * @return The slots of the card words
 */
static inline uint32_t box_particle_card_slots(
    uint32_t capacity)
{
    return (capacity + BOX_PARTICLE_CARD_WORDS - 1u) / BOX_PARTICLE_CARD_WORDS;
}

/** Sample points over the surface of a mesh, area weighted, as the table of an EmitterMesh.
 *
 * Point j lies on the triangle its BOX_PARTICLE_STREAM_TRIANGLE draw picks by area, at the
 * barycentric coordinates of its two BOX_PARTICLE_STREAM_BARY draws. A mesh without area
 * gives no points.
 *
 * @param mesh The mesh, in unit shape space
 * @param scale Scale of the shape the mesh is drawn with
 * @param seed Seed of the emitter
 * @param out Receives the points, count of them
 * @param count Points to sample
 * @return Points written, count or 0
 */
int32_t box_particle_mesh_table(
    const box_mesh_t *mesh,
    const float *scale,
    uint32_t seed,
    box_particle_point_t *out,
    int32_t count);

#endif
