/**
 * @file render/batch_key.c
 * @brief Hashing and comparing the keys that group shapes into batches.
 */

#include "draw.h"

uint64_t box_draws_key_hash(
    const box_draw_key_t *key)
{
    uint64_t h = key->scene * 0x9E3779B97F4A7C15ull;
    int32_t i;
    h ^= ((uint64_t)key->mesh + 0x632BE59BD9B4E019ull) * 0xC2B2AE3D27D4EB4Full;
    h ^= (((uint64_t)key->pipeline * 2 + key->dynamic_transform) * 2 + key->dynamic_material) *
        0x165667B19E3779F9ull;
    h ^= (((((uint64_t)key->blend * 2 + key->back_face) * 4 + key->wrap) * 2 + key->cutout) * 2 +
        key->transmissive + 1) * 0x27D4EB2F165667C5ull;
    h ^= ((uint64_t)key->surface + (uint64_t)key->water * 2 + (uint64_t)key->frame * 4 +
        (uint64_t)key->mover * 8 + (uint64_t)key->wind * 16 + (uint64_t)key->skin * 32) *
        0x85EBCA77C2B2AE63ull;
    h ^= (((uint64_t)key->foam + 1) * 0x9FB21C651E98DF25ull) ^ box_draws_layers_hash(key);
    h ^= (key->impostor ^ ((uint64_t)key->carried << 63)) * 0xD1B54A32D192ED03ull;
    h ^= key->terrain * 0xA24BAED4963EE407ull;
    for (i = 0; i < BOX_RENDER_TEXTURE_SLOTS; i ++) {
        h = (h ^ (h >> 31)) * 0x9E3779B97F4A7C15ull + key->textures[i];
    }

    h ^= (((((((uint64_t)key->shadow * 2 + key->bake) * 2 + key->box_shadow) * 2 + key->slice) *
        2 + key->texture_blend) * 2 + key->polygon) * 2 + key->fixture) * 0x94D049BB133111EBull;
    h ^= ((uint64_t)key->atlas + 1) * 0xD6E8FEB86659FD93ull;
    h ^= ((uint64_t)key->owner + 1) * 0xC2B2AE3D27D4EB4Full;
    h ^= ((uint64_t)key->features + 1) * 0xA0761D6478BD642Full;
    h ^= ((uint64_t)key->planet + 1) * 0xE7037ED1A0B428DBull;
    h ^= (key->atmosphere + 1) * 0x8EBC6AF09C88C6E3ull;
    h ^= ((uint64_t)(key->range[0] * 1024.0f) + (uint64_t)(key->range[1] * 32.0f) * 0x10001ull +
        (uint64_t)(key->range[2] * 1024.0f) * 0x1000001ull) * 0xBF58476D1CE4E5B9ull;

    return h ^ (h >> 29);
}

bool box_draws_key_eq(
    const box_draw_key_t *a,
    const box_draw_key_t *b)
{
    return a->scene == b->scene && a->mesh == b->mesh && a->pipeline == b->pipeline &&
        a->blend == b->blend && a->cutout == b->cutout && a->back_face == b->back_face &&
        a->transmissive == b->transmissive && a->water == b->water && a->foam == b->foam &&
        a->dynamic_transform == b->dynamic_transform && a->carried == b->carried &&
        a->dynamic_material == b->dynamic_material && a->mover == b->mover &&
        a->wrap == b->wrap && !ecs_os_memcmp(a->textures, b->textures,
            ECS_SIZEOF(a->textures) + ECS_SIZEOF(a->layers)) &&
        a->shadow == b->shadow && a->fixture == b->fixture && a->bake == b->bake &&
        a->owner == b->owner &&
        a->atlas == b->atlas && a->features == b->features && a->planet == b->planet &&
        a->atmosphere == b->atmosphere && a->surface == b->surface && a->frame == b->frame &&
        a->box_shadow == b->box_shadow && a->slice == b->slice &&
        a->texture_blend == b->texture_blend && a->polygon == b->polygon && a->wind == b->wind &&
        a->skin == b->skin && a->impostor == b->impostor && a->terrain == b->terrain &&
        !ecs_os_memcmp(a->range, b->range, ECS_SIZEOF(a->range));
}
