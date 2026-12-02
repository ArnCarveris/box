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
}
