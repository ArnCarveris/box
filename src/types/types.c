/**
 * @file types/types.c
 * @brief Registers the reflected math types of the box.types module.
 */

#define BOX_TYPES_IMPL
#include <box.h>
#include "play.h"

/* cglm only takes its wasm SIMD path when the compiler targets SIMD128 */
#if defined(__EMSCRIPTEN__) && !defined(CGLM_SIMD_WASM)
#error "the browser build needs wasm SIMD: compile with -msimd128"
#endif

ECS_COMPONENT_DECLARE(vec2);
ECS_COMPONENT_DECLARE(vec3);
ECS_COMPONENT_DECLARE(vec4);
ECS_COMPONENT_DECLARE(mat3);
ECS_COMPONENT_DECLARE(mat4);
ECS_COMPONENT_DECLARE(dvec3);
ECS_TAG_DECLARE(UnscaledTime);
ECS_TAG_DECLARE(RuntimeState);
ECS_TAG_DECLARE(GameState);

int box_entity_compare(
    const void *a,
    const void *b)
{
    ecs_entity_t x = *(const ecs_entity_t*)a, y = *(const ecs_entity_t*)b;

    return (x > y) - (x < y);
}

uint64_t box_hash_bytes(
    uint64_t hash,
    const void *data,
    ecs_size_t size)
{
    const uint8_t *bytes = data;
    for (ecs_size_t i = 0; i < size; i ++) {
        hash = (hash ^ bytes[i]) * 1099511628211ull;
    }

    return hash;
}

float box_game_delta(
    const ecs_world_t *world)
{
    const GameTime *t = ecs_singleton_get(world, GameTime);

    return t ? t->delta_time : 0.0f;
}

double box_game_time(
    const ecs_world_t *world)
{
    const GameTime *t = ecs_singleton_get(world, GameTime);

    return t ? t->time : 0.0;
}

/** Advance the game time by the delta of the frame that starts times GameClock.scale, by 0
 * while GameClock.paused.
 *
 * @param it Iterator of the system
 */
static void BoxGameClock(
    ecs_iter_t *it)
{
    const GameClock *clock = ecs_singleton_get(it->world, GameClock);
    GameTime *time = ecs_singleton_get_mut(it->world, GameTime);
    if (time) {
        time->delta_time = clock && !clock->paused ? it->delta_time * clock->scale : 0.0f;
        time->time += (double)time->delta_time;
    }
}

float box_effect_delta(
    const ecs_world_t *world)
{
    const EffectTime *t = ecs_singleton_get(world, EffectTime);

    return t ? t->delta_time : 0.0f;
}

double box_effect_time(
    const ecs_world_t *world)
{
    const EffectTime *t = ecs_singleton_get(world, EffectTime);

    return t ? t->time : 0.0;
}

/** Advance the effect time by the delta of the frame that starts, by 0 while
 * EffectClock.paused.
 *
 * @param it Iterator of the system
 */
static void BoxEffectClock(
    ecs_iter_t *it)
{
    const EffectClock *clock = ecs_singleton_get(it->world, EffectClock);
    EffectTime *time = ecs_singleton_get_mut(it->world, EffectTime);
    if (time) {
        time->delta_time = clock && !clock->paused ? it->delta_time : 0.0f;
        time->time += (double)time->delta_time;
    }
}

/** Count down the (Expires, T) pairs by the game delta and remove T and the pair at 0.
 *
 * @param it Iterator over the entities with an (Expires, *) pair
 */
static void BoxExpire(
    ecs_iter_t *it)
{
    Expires *e = ecs_field(it, Expires, 0);
    ecs_id_t pair = ecs_field_id(it, 0);
    float dt = box_game_delta(it->world);

    for (int32_t i = 0; i < it->count; i ++) {
        e[i].time_left -= dt;
        if (e[i].time_left <= 0.0f) {
            ecs_remove_id(it->stage, it->entities[i], ecs_pair_second(it->world, pair));
            ecs_remove_id(it->stage, it->entities[i], pair);
        }
    }
}

void BoxTypesImport(
    ecs_world_t *world)
{
    ECS_MODULE(world, BoxTypes);

    ECS_COMPONENT_DEFINE(world, vec2);
    ECS_COMPONENT_DEFINE(world, vec3);
    ECS_COMPONENT_DEFINE(world, vec4);
    ECS_COMPONENT_DEFINE(world, mat3);
    ECS_COMPONENT_DEFINE(world, mat4);
    ECS_COMPONENT_DEFINE(world, dvec3);

    ecs_struct(world, {
        .entity = ecs_id(vec2),
        .members = {
            { .name = "x", .type = ecs_id(ecs_f32_t) },
            { .name = "y", .type = ecs_id(ecs_f32_t) }
        }
    });

    ecs_struct(world, {
        .entity = ecs_id(vec3),
        .members = {
            { .name = "x", .type = ecs_id(ecs_f32_t) },
            { .name = "y", .type = ecs_id(ecs_f32_t) },
            { .name = "z", .type = ecs_id(ecs_f32_t) }
        }
    });

    ecs_struct(world, {
        .entity = ecs_id(vec4),
        .members = {
            { .name = "x", .type = ecs_id(ecs_f32_t) },
            { .name = "y", .type = ecs_id(ecs_f32_t) },
            { .name = "z", .type = ecs_id(ecs_f32_t) },
            { .name = "w", .type = ecs_id(ecs_f32_t) }
        }
    });

    ecs_struct(world, {
        .entity = ecs_id(dvec3),
        .members = {
            { .name = "x", .type = ecs_id(ecs_f64_t) },
            { .name = "y", .type = ecs_id(ecs_f64_t) },
            { .name = "z", .type = ecs_id(ecs_f64_t) }
        }
    });

    ecs_struct(world, {
        .entity = ecs_id(mat3),
        .members = {
            { .name = "v", .type = ecs_id(ecs_f32_t), .count = 9 }
        }
    });

    ecs_struct(world, {
        .entity = ecs_id(mat4),
        .members = {
            { .name = "v", .type = ecs_id(ecs_f32_t), .count = 16 }
        }
    });

    ECS_META_COMPONENT(world, rgb);
    ECS_META_COMPONENT(world, rgba);
    ECS_TAG_DEFINE(world, RuntimeState);
    ECS_TAG_DEFINE(world, GameState);
    ECS_META_COMPONENT(world, LoadState);
    ECS_META_COMPONENT(world, LoadStatus);
    ecs_add_id(world, ecs_id(LoadStatus), RuntimeState);
    box_owned_hooks(world, LoadStatus, BOX_OWNED_STR(LoadStatus, error));

    ECS_META_COMPONENT(world, GameClock);
    ECS_META_COMPONENT(world, GameTime);
    ecs_add_id(world, ecs_id(GameTime), RuntimeState);
    box_types_default(world, GameClock, { .scale = 1.0f });
    ecs_singleton_add(world, GameClock);
    ecs_singleton_add(world, GameTime);
    ECS_META_COMPONENT(world, EffectClock);
    ECS_META_COMPONENT(world, EffectTime);
    ecs_add_id(world, ecs_id(EffectTime), RuntimeState);
    ecs_singleton_add(world, EffectClock);
    ecs_singleton_add(world, EffectTime);
    ECS_TAG_DEFINE(world, UnscaledTime);

    ECS_META_COMPONENT(world, Play);
    ECS_META_COMPONENT(world, PlayStatus);
    box_types_status(world, ecs_id(Play), ecs_id(PlayStatus));
    ecs_add_id(world, ecs_id(PlayStatus), RuntimeState);
    ecs_singleton_add(world, Play);
    box_types_play_init(world);

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "BoxGameClock" }),
        .phase = EcsPreFrame,
        .callback = BoxGameClock
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "BoxEffectClock" }),
        .phase = EcsPreFrame,
        .callback = BoxEffectClock
    });

    ECS_META_COMPONENT(world, Expires);

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "BoxExpire" }),
        .phase = EcsOnUpdate,
        .query.terms = {{ .id = ecs_pair(ecs_id(Expires), EcsWildcard), .src.id = EcsSelf }},
        .callback = BoxExpire
    });
}

void box_types_load_status(
    ecs_world_t *world,
    ecs_entity_t component)
{
    const EcsStruct *layout = ecs_get(world, ecs_id(LoadStatus), EcsStruct);
    ecs_assert(layout != NULL, ECS_INVALID_OPERATION, "box.types is not imported");
    const ecs_member_t *members = ecs_vec_first_t(&layout->members, ecs_member_t);
    int32_t i, count = ecs_vec_count(&layout->members);
    ecs_assert(count <= ECS_MEMBER_DESC_CACHE_SIZE, ECS_INTERNAL_ERROR, NULL);

    ecs_struct_desc_t desc = { .entity = component };
    for (i = 0; i < count; i ++) {
        desc.members[i] = (ecs_member_t){
            .name = members[i].name,
            .type = members[i].type,
            .count = members[i].count,
            .offset = members[i].offset,
            .use_offset = true
        };
    }

    ecs_struct_init(world, &desc);
    ecs_add_id(world, component, RuntimeState);
    box_types_owned_hooks(world, component,
        &(const box_owned_t)BOX_OWNED_STR(LoadStatus, error), 1);
}
