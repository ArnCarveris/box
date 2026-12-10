/**
 * @file box/types.h
 * @brief Reflected math types shared by every box module.
 *
 * The types are registered by the box.types module so scripts can use them.
 */

#ifndef BOX_TYPES_H
#define BOX_TYPES_H

#include <flecs.h>
#include <cglm/cglm.h>

#ifdef BOX_TYPES_IMPL
#define ECS_META_IMPL IMPL
#else
#define ECS_META_IMPL EXTERN
#endif

#ifdef __cplusplus
extern "C" {
#endif

extern ECS_COMPONENT_DECLARE(vec2);
extern ECS_COMPONENT_DECLARE(vec3);
extern ECS_COMPONENT_DECLARE(vec4);
extern ECS_COMPONENT_DECLARE(mat3);
extern ECS_COMPONENT_DECLARE(mat4);

/** A point or vector in f64, for positions that keep their precision anywhere in a large
 * world */
typedef double dvec3[3];

extern ECS_COMPONENT_DECLARE(dvec3);

/** Copy a dvec3.
 *
 * @param v The vector
 * @param out Receives the copy
 */
static inline void box_dvec3_copy(
    const dvec3 v,
    dvec3 out)
{
    out[0] = v[0];
    out[1] = v[1];
    out[2] = v[2];
}

/** Get a point relative to an origin in f32: a - origin, subtracted in f64.
 *
 * @param a The point
 * @param origin The origin
 * @param out Receives the relative point
 */
static inline void box_dvec3_rel(
    const dvec3 a,
    const dvec3 origin,
    vec3 out)
{
    out[0] = (float)(a[0] - origin[0]);
    out[1] = (float)(a[1] - origin[1]);
    out[2] = (float)(a[2] - origin[2]);
}

/** Clamp an integer to a range.
 *
 * @param v The value
 * @param lo Smallest result
 * @param hi Largest result, at least lo
 * @return The clamped value
 */
static inline int32_t box_clampi(
    int32_t v,
    int32_t lo,
    int32_t hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

/** Wrap a value to 0..period, 0 when it or the period is not finite or the period is not
 * above 0.
 *
 * @param v The value
 * @param period The period
 * @return The wrapped value, below period
 */
static inline double box_wrap(
    double v,
    double period)
{
    double result = 0.0;
    if (isfinite(v) && isfinite(period) && period > 0.0) {
        result = fmod(v, period);
        if (result < 0.0) {
            result += period;
        }

        if (result >= period) {
            result = 0.0;
        }
    }

    return result;
}

/** Wrap a value to 0..period in double precision and round it to a float below the period.
 *
 * @param v The value
 * @param period The period
 * @return The wrapped value, 0 when it or the period is not finite
 */
static inline float box_wrapf(
    double v,
    double period)
{
    float result = (float)box_wrap(v, period);

    return result >= (float)period ? 0.0f : result;
}

/** Decode a display encoded (sRGB) channel to linear.
 *
 * @param c The channel, 0 to 1
 * @return The linear value
 */
static inline float box_srgb_to_linear(
    float c)
{
    return c <= 0.04045f ? c / 12.92f : powf((c + 0.055f) / 1.055f, 2.4f);
}

/** Encode a linear channel for display (sRGB).
 *
 * @param c The linear value, 0 to 1
 * @return The display encoded channel
 */
static inline float box_linear_to_srgb(
    float c)
{
    return c <= 0.0031308f ? c * 12.92f : 1.055f * powf(c, 1.0f / 2.4f) - 0.055f;
}

/** Decode an 8 bit display encoded (sRGB) channel to linear.
 *
 * @param value The channel, 0 to 255
 * @return The linear value, 0 to 1
 */
static inline float box_srgb8_to_linear(
    uint8_t value)
{
    return box_srgb_to_linear((float)value / 255.0f);
}

/** Largest finite half float */
#define BOX_HALF_MAX (65504.0f)

/** Convert the bits of a half float to a float.
 *
 * @param h The half float
 * @return The value
 */
static inline float box_half_to_float(
    uint16_t h)
{
    uint32_t sign = (uint32_t)(h >> 15) << 31, exponent = (h >> 10) & 0x1f, mantissa = h & 0x3ff;
    uint32_t bits;
    float result;
    if (!exponent) {
        result = (float)mantissa * (1.0f / 16777216.0f);
        result = sign ? -result : result;
        goto done;
    }

    bits = exponent == 0x1f
        ? sign | 0x7f800000u | (mantissa << 13)
        : sign | ((exponent + 112) << 23) | (mantissa << 13);
    ecs_os_memcpy(&result, &bits, ECS_SIZEOF(float));
done:
    return result;
}

/** Convert a float to the bits of the nearest half float, finite values clamped to the
 * largest half and NaN to zero.
 *
 * @param f The value
 * @return The half float
 */
static inline uint16_t box_float_to_half(
    float f)
{
    uint32_t bits, sign, exponent, mantissa;
    uint16_t result;
    f = f != f ? 0.0f : f;
    f = f > BOX_HALF_MAX ? BOX_HALF_MAX : f;
    f = f < -BOX_HALF_MAX ? -BOX_HALF_MAX : f;
    ecs_os_memcpy(&bits, &f, ECS_SIZEOF(bits));
    sign = (bits >> 16) & 0x8000u;
    exponent = (bits >> 23) & 0xffu;
    mantissa = bits & 0x7fffffu;
    if (exponent < 103) {
        result = (uint16_t)sign;
    } else if (exponent < 113) {
        mantissa |= 0x800000u;
        uint32_t shift = 126 - exponent;
        uint32_t half = mantissa >> shift;
        uint32_t rest = mantissa & ((1u << shift) - 1);
        uint32_t mid = 1u << (shift - 1);
        half += rest > mid || (rest == mid && (half & 1));
        result = (uint16_t)(sign | half);
    } else {
        uint32_t half = ((exponent - 112) << 10) | (mantissa >> 13);
        uint32_t rest = mantissa & 0x1fffu;
        half += rest > 0x1000u || (rest == 0x1000u && (half & 1));
        result = (uint16_t)(sign | half);
    }

    return result;
}

/** Increment of the splitmix64 generator, the golden ratio in 64 bits */
#define BOX_RANDOM_GOLDEN (0x9E3779B97F4A7C15ull)

/** Mix the bits of a 64 bit value with the splitmix64 finalizer, a hash of the value.
 *
 * @param x The value
 * @return The mixed value
 */
static inline uint64_t box_random_mix(
    uint64_t x)
{
    x ^= x >> 30;
    x *= 0xBF58476D1CE4E5B9ull;
    x ^= x >> 27;
    x *= 0x94D049BB133111EBull;
    x ^= x >> 31;

    return x;
}

/** Advance a splitmix64 generator and get its next number.
 *
 * @param state The state of the generator, advanced by the draw
 * @return The number
 */
static inline uint64_t box_random_next(
    uint64_t *state)
{
    *state += BOX_RANDOM_GOLDEN;

    return box_random_mix(*state);
}

/** Get a double from 0 up to but not including 1 from the top 53 bits of a random number.
 *
 * @param bits The random number
 * @return The double
 */
static inline double box_random_double(
    uint64_t bits)
{
    return (double)(bits >> 11) * (1.0 / 9007199254740992.0);
}

/** Draw the next number of a splitmix64 generator as a float from its top 24 bits.
 *
 * @param state The state of the generator, advanced by the draw
 * @return A number from 0 up to but not including 1
 */
static inline float box_random01(
    uint64_t *state)
{
    return (float)(box_random_next(state) >> 40) * (1.0f / 16777216.0f);
}

/** Display encoded color with 8 bit channels */
ECS_STRUCT(rgb, {
    uint8_t r; /**< Red */
    uint8_t g; /**< Green */
    uint8_t b; /**< Blue */
});

/** Display encoded color with 8 bit channels and an 8 bit alpha channel */
ECS_STRUCT(rgba, {
    uint8_t r; /**< Red */
    uint8_t g; /**< Green */
    uint8_t b; /**< Blue */
    uint8_t a; /**< Alpha */
});

/** Progress of the load of a resource, such as a texture, a font, a sound or a mesh graph */
ECS_ENUM(LoadState, {
    LoadPending = 0, /**< A load is in flight */
    LoadReady = 1,   /**< The last load succeeded */
    LoadFailed = 2   /**< The last load failed, error says why */
});

/** Tag of a component entity: marks a component whose value the engine writes and applications
 * only read, such as a status, a load outcome or a measured size. Tools show it as read-only
 * runtime state and do not write it into scripts. */
extern ECS_TAG_DECLARE(RuntimeState);

/** Tag of a RuntimeState component entity whose value is state of the game rather than a copy of
 * other components or of something outside the world, such as where a state machine is. A Play
 * session that stops puts it back, as it does other components and not RuntimeState. */
extern ECS_TAG_DECLARE(GameState);

/** Outcome of the loads of a resource, written by the engine and read only for applications.
 * TextureStatus and FontStatus are a LoadStatus; MeshGraphStatus and SoundStatus hold one in
 * their load member. */
ECS_STRUCT(LoadStatus, {
    LoadState state;  /**< Progress of the last requested load */
    int32_t revision; /**< Loads that succeeded, the resource changed when it increments */
    char *error;      /**< Why the last load failed, NULL unless state is LoadFailed */
});

/** Clock of the game, a singleton. Gameplay advances with it: particle effects, movement,
 * animators, the drift of light cookies and the time of day. UI, audio and rendering keep the
 * time of the world, scene effects that move while the game is paused the EffectClock, and an
 * entity with UnscaledTime the time of the world. Pause or slow it down to pause or
 * slow the game. */
ECS_STRUCT(GameClock, {
    bool paused; /**< The game stands still, default false */
    float scale; /**< Seconds of game time per second of the world, default 1 */
});

/** Time of the game clock, a singleton the engine writes at the start of every frame from the
 * GameClock of then, so every system of a frame sees the same game time. A change of the
 * GameClock applies from the next frame on. */
ECS_STRUCT(GameTime, {
    float delta_time; /**< Seconds the game advances in this frame, 0 while paused */
    double time;      /**< Seconds the game advanced since the world started, at the end of
                       *   this frame */
});

/** Clock of the scene effects that move whether or not the game plays, a singleton: wind and
 * what it sways, fog and cloud drift, water, scrolling and distortion materials, and particle
 * previews with the flicker of their lights.
 *
 * Pause it to hold them still, as the editor does while its effects are off. */
ECS_STRUCT(EffectClock, {
    bool paused; /**< The effects stand still, default false */
});

/** Time of the effect clock, a singleton the engine writes at the start of every frame from the
 * EffectClock of then. */
ECS_STRUCT(EffectTime, {
    float delta_time; /**< Seconds the effects advance in this frame, 0 while paused */
    double time;      /**< Seconds the effects advanced since the world started, at the end of
                       *   this frame */
});

/** Time left of a component, used as the pair (Expires, T): it counts down with the GameClock
 * and at 0 the engine removes T and the pair. */
ECS_STRUCT(Expires, {
    float time_left; /**< Seconds of game time until T is removed */
});

/** Tag of an entity that moves and animates with the time of the world instead of the
 * GameClock: its Velocity, AngularVelocity, PathFollow, Parallax and Animator keep going while
 * the game is paused and ignore GameClock.scale, as the motion of a menu does. */
extern ECS_TAG_DECLARE(UnscaledTime);

/** A play session, a singleton. Setting playing runs the game from the entities of the scene
 * script and the scripts it includes as they are; clearing it puts them back the way they were.
 * The session starts and stops at the start of the next frame.
 *
 * A stop deletes the entities of the scene that play created, makes those it deleted again and
 * puts back the parent, name, tags and components play changed, but not RuntimeState that is not
 * GameState. An entity made again whose id was taken gets a new id the scene then points at. */
ECS_STRUCT(Play, {
    bool playing;       /**< A session runs, default false */
    ecs_entity_t scene; /**< Script of the scene the session puts back */
});

/** What the last start and stop of a Play session did, a singleton written by the engine */
ECS_STRUCT(PlayStatus, {
    bool playing;     /**< A session runs: the scene was kept at its start */
    int32_t entities; /**< Entities of the scene the session kept */
    int32_t changed;  /**< Entities the last stop put back */
    int32_t created;  /**< Entities the last stop made again, which play deleted */
    int32_t deleted;  /**< Entities the last stop deleted, which play created */
});

/** Get the seconds the game advances this frame: the delta of the frame times GameClock.scale,
 * 0 while GameClock.paused, GameTime.delta_time.
 *
 * @param world The world or a stage
 * @return The seconds, 0 while the game is paused
 */
float box_game_delta(
    const ecs_world_t *world);

/** Get the game time at the end of this frame, GameTime.time.
 *
 * @param world The world or a stage
 * @return The seconds
 */
double box_game_time(
    const ecs_world_t *world);

/** Get the seconds the effects advance this frame: the delta of the frame, 0 while
 * EffectClock.paused, EffectTime.delta_time.
 *
 * @param world The world or a stage
 * @return The seconds, 0 while the effects are paused
 */
float box_effect_delta(
    const ecs_world_t *world);

/** Get the effect time at the end of this frame, EffectTime.time.
 *
 * @param world The world or a stage
 * @return The seconds
 */
double box_effect_time(
    const ecs_world_t *world);

/** Member of a component that owns heap memory. */
typedef struct box_owned_t {
    ecs_size_t offset;      /**< Offset of the member in the component */
    ecs_size_t elem_size;   /**< Element size of an ecs_vec_t member, 0 for a char* member,
                             *   BOX_OWNED_ONE for one value of elem_type */
    ecs_entity_t elem_type; /**< Component of the elements whose hooks copy and free them, 0
                             *   for trivially copyable elements */
} box_owned_t;

/** Element size of an owned member that holds one value of its elem_type */
#define BOX_OWNED_ONE (-1)

/** Owned char* member of component T */
#define BOX_OWNED_STR(T, member) { (ecs_size_t)offsetof(T, member), 0, 0 }

/** Owned ecs_vec_t member of component T with trivially copyable elements of type E */
#define BOX_OWNED_VEC(T, member, E) { (ecs_size_t)offsetof(T, member), ECS_SIZEOF(E), 0 }

/** Owned ecs_vec_t member of component T with elements of component E, copied and freed with
 * the hooks of E */
#define BOX_OWNED_VEC_OF(T, member, E)\
    { (ecs_size_t)offsetof(T, member), ECS_SIZEOF(E), ecs_id(E) }

/** Owned member of component T that holds one value of component E, constructed zeroed and
 * copied and freed with the hooks of E, such as an ecs_value_t */
#define BOX_OWNED_ONE_OF(T, member, E)\
    { (ecs_size_t)offsetof(T, member), BOX_OWNED_ONE, ecs_id(E) }

/** Elements in a literal array of type T */
#define BOX_VEC_LITERAL_COUNT(T, ...) ((int32_t)(sizeof((T[]){ __VA_ARGS__ }) / sizeof(T)))

/** A literal array of type T as an ecs_vec_t that owns nothing, for a value that ecs_set copies
 * into a component with owned hooks; C only:
 *
 *     ecs_set(world, e, Curve, { .keys = BOX_VEC_VIEW(CurveKey, {0, 1}, {1, 2}) });
 */
#ifdef FLECS_SANITIZE
#define BOX_VEC_VIEW(T, ...) ((ecs_vec_t){ .array = (T[]){ __VA_ARGS__ },\
    .count = BOX_VEC_LITERAL_COUNT(T, __VA_ARGS__), .size = BOX_VEC_LITERAL_COUNT(T, __VA_ARGS__),\
    .elem_size = ECS_SIZEOF(T), .type_name = #T })
#else
#define BOX_VEC_VIEW(T, ...) ((ecs_vec_t){ .array = (T[]){ __VA_ARGS__ },\
    .count = BOX_VEC_LITERAL_COUNT(T, __VA_ARGS__), .size = BOX_VEC_LITERAL_COUNT(T, __VA_ARGS__) })
#endif

/** Install the lifecycle hooks of reflected component T from its owned members.
 *
 * Flecs generates no dtor, copy or move for C structs registered with ECS_META_COMPONENT,
 * so components with BOX_OWNED_STR, BOX_OWNED_VEC or BOX_OWNED_VEC_OF members call this right
 * after it. The component of a BOX_OWNED_VEC_OF member must be registered first.
 */
#define box_owned_hooks(world, T, ...)\
    box_types_owned_hooks(world, ecs_id(T), (const box_owned_t[]){ __VA_ARGS__ },\
        (int32_t)(sizeof((const box_owned_t[]){ __VA_ARGS__ }) / sizeof(box_owned_t)))

/** Install ctor, dtor, copy, move and equals hooks that free, deep copy, hand over and compare
 * owned members.
 *
 * Must be called before the component is used.
 *
 * @param world The world
 * @param component The component
 * @param members The members that own heap memory
 * @param count Number of members
 */
void box_types_owned_hooks(
    ecs_world_t *world,
    ecs_entity_t component,
    const box_owned_t *members,
    int32_t count);

/** Whether ecs_fini is deleting the world. It deletes the entities before ecs_is_fini holds, so
 * a module whose state is freed whole checks this to skip the entities one at a time.
 *
 * @param world The world or a stage
 * @return Whether ecs_fini runs
 */
bool box_types_fini(
    const ecs_world_t *world);

/** Install the lifecycle hooks of component T, whose first member is a pointer to state it
 * owns; C only:
 *
 *     box_state_hooks(world, TextRegistry, box_text_state_free);
 */
#define box_state_hooks(world, T, free)\
    box_types_state_hooks(world, ecs_id(T), free, false)

/** Install the lifecycle hooks of component T like box_state_hooks, for state whose free
 * releases all its state observers keep for entities; C only. */
#define box_state_hooks_whole(world, T, free)\
    box_types_state_hooks(world, ecs_id(T), free, true)

/** Install ctor, dtor and move hooks for a component whose first member is a pointer to state
 * it owns, the way modules keep their state in a singleton.
 *
 * The ctor zeroes a value, the dtor frees the state of a value with free, and a move hands the
 * state over. The other members must be trivially copyable. Must be called before the
 * component is used.
 *
 * @param world The world
 * @param component The component
 * @param free Frees the state, called only with a non-NULL state
 * @param whole Whether free releases all that the state observers of the component keep for
 * entities: they then skip the entities ecs_fini deletes (box_types_fini)
 */
void box_types_state_hooks(
    ecs_world_t *world,
    ecs_entity_t component,
    ecs_ctx_free_t free,
    bool whole);

/** The state a singleton T with box_state_hooks owns; C only:
 *
 *     box_text_state_t *s = box_state(world, TextRegistry);
 */
#define box_state(world, T)\
    box_types_state(world, ecs_id(T))

/** Get the state a singleton with box_types_state_hooks owns.
 *
 * @param world The world
 * @param component The singleton, 0 before its module was imported in any world
 * @return The state, NULL when the world has no such singleton
 */
void* box_types_state(
    const ecs_world_t *world,
    ecs_entity_t component);

/** Create an observer that runs with the state of singleton T as it->ctx; C only:
 *
 *     box_state_observer(world, RenderDraws, { .query.terms = {{ ecs_id(Text) }},
 *         .events = { EcsOnRemove }, .callback = OnTextRemove });
 */
#define box_state_observer(world, T, ...)\
    box_types_state_observer(world, ecs_id(T), &(ecs_observer_desc_t)__VA_ARGS__)

/** Create an observer that reads the state of a singleton with box_types_state_hooks each time
 * it runs and passes it to its callback as it->ctx.
 *
 * The observer does nothing once the world no longer has the state, so a module's observers
 * never see its freed state while the world is deleted, nor while ecs_fini deletes the entities
 * when the state hooks free the state whole. The state hooks are installed before the observer
 * is created. The descriptor sets neither ctx, callback_ctx nor run.
 *
 * @param world The world
 * @param component The singleton
 * @param desc The observer
 * @return The observer
 */
ecs_entity_t box_types_state_observer(
    ecs_world_t *world,
    ecs_entity_t component,
    const ecs_observer_desc_t *desc);

/** Construct every new value of reflected component T as a copy of a default value; C only:
 *
 *     box_types_default(world, Camera, { .fov = 60, .near_ = 0.1f, .far_ = 1000 });
 */
#define box_types_default(world, T, ...)\
    box_types_default_hooks(world, ecs_id(T), &(T)__VA_ARGS__)

/** Install a ctor that copies a default value into every new value of a component.
 *
 * Uses the ctx of the hooks, so the component sets no other hook ctx. Hooks set later with a
 * dtor, copy or move and no ctor replace the ctor, so this goes after them.
 *
 * @param world The world
 * @param component The component
 * @param value The default value, copied
 */
void box_types_default_hooks(
    ecs_world_t *world,
    ecs_entity_t component,
    const void *value);

/** Make a status component follow a component: adding the component adds the status, zero
 * initialized unless the status has a ctor, and removing it removes the status.
 *
 * Must be called before the status is used.
 *
 * @param world The world
 * @param component The component
 * @param status The status component
 */
void box_types_status(
    ecs_world_t *world,
    ecs_entity_t component,
    ecs_entity_t status);

/** Give a component the layout, reflection, hooks and RuntimeState of LoadStatus, for the status
 * component of a kind of resource whose C type is LoadStatus.
 *
 * Must be called before the component is used.
 *
 * @param world The world
 * @param component The component, registered with the size of LoadStatus
 */
void box_types_load_status(
    ecs_world_t *world,
    ecs_entity_t component);

/** Order two entity ids, for qsort and bsearch.
 *
 * @param a Pointer to the first entity
 * @param b Pointer to the second entity
 * @return Negative, zero or positive when a is less than, equal to or greater than b
 */
int box_entity_compare(
    const void *a,
    const void *b);

/** Starting value of a hash built with box_hash_bytes, the FNV-1a offset basis */
#define BOX_HASH_SEED (14695981039346656037ull)

/** Hash bytes into a running 64-bit FNV-1a hash.
 *
 * @param hash The running hash, BOX_HASH_SEED to start a new one
 * @param data The bytes
 * @param size Number of bytes
 * @return The new hash
 */
uint64_t box_hash_bytes(
    uint64_t hash,
    const void *data,
    ecs_size_t size);

/** Most levels of detail of a shape mesh, level 0 (the mesh as authored) included */
#define BOX_LOD_LEVELS_MAX (4)

/** Code point that stands for an ill formed UTF-8 sequence or an invalid code point */
#define BOX_UTF8_REPLACEMENT (0xFFFD)

/** Read the code point of a UTF-8 sequence and move past it.
 *
 * Decodes per table 3-7 of the Unicode standard, as the WHATWG Encoding decoder does: overlong
 * forms, surrogates and code points above U+10FFFF are ill formed.
 *
 * Each maximal subpart of an ill formed sequence reads as one U+FFFD and the next sequence
 * starts at the byte that broke it, so a terminating zero is never passed.
 *
 * @param str The string, advanced past the sequence or the maximal subpart
 * @return The code point, BOX_UTF8_REPLACEMENT for an ill formed sequence
 */
int32_t box_utf8_next(
    const char **str);

/** Find the start of the character after a byte of a string, as box_utf8_next decodes it.
 *
 * @param str The string
 * @param length Bytes of the string
 * @param at The byte, at the start of a character
 * @return The first byte of the next character, the length at the end
 */
int32_t box_utf8_next_at(
    const char *str,
    int32_t length,
    int32_t at);

/** Find the start of the character before a byte of a string.
 *
 * Decodes from the start of the string, since only a forward read finds the maximal subparts
 * of an ill formed sequence.
 *
 * @param str The string
 * @param length Bytes of the string
 * @param at The byte, at the start of a character
 * @return The first byte of the character before it, 0 at the start
 */
int32_t box_utf8_prev_at(
    const char *str,
    int32_t length,
    int32_t at);

/** Move a byte offset of a string to the start of the character it is in.
 *
 * @param str The string
 * @param length Bytes of the string
 * @param at The byte offset
 * @return The start of the character at or before it, the length at or past the end
 */
int32_t box_utf8_floor(
    const char *str,
    int32_t length,
    int32_t at);

/** Count the characters of a byte range of a string.
 *
 * @param str The string
 * @param length Bytes of the string
 * @param from First byte, at the start of a character
 * @param to Byte after the range
 * @return Number of characters
 */
int32_t box_utf8_count(
    const char *str,
    int32_t length,
    int32_t from,
    int32_t to);

/** Encode a code point as UTF-8.
 *
 * Surrogates, negative values and values above U+10FFFF encode as U+FFFD.
 *
 * @param code The code point
 * @param out Receives the bytes, at least 4
 * @return Number of bytes written, 1 to 4
 */
int32_t box_utf8_encode(
    int32_t code,
    char *out);

/** Register the box.types module.
 *
 * @param world The world
 */
void BoxTypesImport(
    ecs_world_t *world);

#ifdef __cplusplus
}
#endif

#undef ECS_META_IMPL

#endif
