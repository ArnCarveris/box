/**
 * @file types/types.c
 * @brief Registers the reflected math types of the box.types module.
 */

#define BOX_TYPES_IMPL
#include <box.h>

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

/** Advance the game time by the delta of the frame, scaled by the game clock, unless it is
 * paused.
 *
 * @param it Iterator of the system
 */
static void BoxGameClock(
    ecs_iter_t *it)
{
    const GameClock *clock = ecs_singleton_get(it->world, GameClock);
    GameTime *time = ecs_singleton_get_mut(it->world, GameTime);
    if (clock && time) {
        time->delta_time = clock->paused ? 0.0f : it->delta_time * clock->scale;
        time->time += (double)time->delta_time;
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
    ECS_META_COMPONENT(world, LoadState);
    ECS_META_COMPONENT(world, LoadStatus);
    box_owned_hooks(world, LoadStatus, BOX_OWNED_STR(LoadStatus, error));

    ECS_META_COMPONENT(world, GameClock);
    ECS_META_COMPONENT(world, GameTime);
    box_types_default(world, GameClock, { .scale = 1.0f });
    ecs_singleton_add(world, GameClock);
    ecs_singleton_add(world, GameTime);

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "BoxGameClock" }),
        .phase = EcsPreFrame,
        .callback = BoxGameClock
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
    box_types_owned_hooks(world, component,
        &(const box_owned_t)BOX_OWNED_STR(LoadStatus, error), 1);
}
