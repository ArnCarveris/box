/**
 * @file render/batch_binding.c
 * @brief The bindings of the batches: the textures, foam, wrap, TextureBlend and TextureLayers a
 * batch binds, interned into one BOX_RENDER_BINDING per distinct set, which the batches holding
 * it share. The TextureBlend and TextureLayers of a binding are packed once per extract.
 */

#include "draw.h"
#include "draw_batch.h"
#include "draw_material.h"
#include "packet_texture_graph.h"

/** Get a binding by handle.
 *
 * @param d The state
 * @param handle The handle
 * @return The binding
 */
static box_draw_binding_t* box_draws_binding(
    box_render_draws_t *d,
    uint32_t handle)
{
    return ecs_vec_get_t(&d->bindings, box_draw_binding_t, (int32_t)handle - 1);
}

/** Pack the TextureBlend, TileTerrain or biome palette of an owner as the batches draw it.
 *
 * Writes the texture handles of the mask, layers and heights, the TextureTransform of each layer
 * and the contrast, so a change of a layer reaches the draw without a change of the key.
 *
 * Without a contrast the heights stay 0. A deleted layer counts as one without PbrTextures.
 *
 * @param d The state
 * @param owner Entity with the TextureBlend, TileTerrain or Terrain with a biome
 * @param mesh Mesh of the batches, the grid mesh of a Terrain with masks
 * @param r Receives the record
 */
static void box_draws_blend_pack(
    const box_render_draws_t *d,
    ecs_entity_t owner,
    uint32_t mesh,
    box_render_texture_blend_t *r)
{
    const TileTerrain *terrain = ecs_get(d->world, owner, TileTerrain);
    const TextureBlend *blend = terrain ? NULL : ecs_get(d->world, owner, TextureBlend);
    int32_t k;
    ecs_os_memset_t(r, 0, box_render_texture_blend_t);
    r->count = 1;
    r->quality = d->textures && d->textures->quality
        ? (uint32_t)d->textures->quality : BOX_TEXTURE_QUALITY_DEFAULT;
    for (k = 0; k < BOX_RENDER_BLEND_LAYERS; k ++) {
        r->transforms[k][0] = 1.0f;
        r->transforms[k][1] = 1.0f;
    }

    if (terrain) {
        box_draws_batch_tiles(d, owner, terrain, r);
        goto done;
    }

    const Terrain *ground = ecs_id(Terrain) ? ecs_get(d->world, owner, Terrain) : NULL;
    if (ground && ground->biome) {
        r->terrain = mesh;
        box_draws_batch_palette(d, owner, r);
        goto done;
    }

    if (!blend) {
        goto done;
    }

    float contrast = isfinite(blend->contrast) && blend->contrast > 0.0f
        ? blend->contrast : 0.0f;
    const Terrain *heights = ecs_id(Terrain) ? ecs_get(d->world, owner, Terrain) : NULL;
    if (heights && heights->masks) {
        r->terrain = mesh;
    } else {
        r->mask = box_draws_texture_handle(d, blend->mask);
    }

    r->contrast = contrast;
    box_draws_blend_world(blend, r);
    for (k = 0; k < BOX_RENDER_BLEND_LAYERS; k ++) {
        ecs_entity_t layer = blend->layers[k];
        bool alive = layer && ecs_is_alive(d->world, layer);
        const PbrTextures *textures = alive ? ecs_get(d->world, layer, PbrTextures) : NULL;
        const TextureTransform *uv = alive ? ecs_get(d->world, layer, TextureTransform) : NULL;
        if (!layer) {
            continue;
        }

        r->count = (uint32_t)k + 1;
        if (contrast > 0.0f) {
            r->layers[k][BOX_RENDER_BLEND_HEIGHT] = box_draws_texture_handle(d,
                blend->heights[k]);
        }

        if (textures) {
            r->layers[k][BOX_RENDER_BLEND_ALBEDO] = box_draws_texture_handle(d, textures->albedo);
            r->layers[k][BOX_RENDER_BLEND_ORM] = box_draws_texture_handle(d, textures->orm);
            r->layers[k][BOX_RENDER_BLEND_NORMAL] = box_draws_texture_handle(d,
                textures->normal);
        }

        if (uv) {
            r->transforms[k][0] = uv->scale_x;
            r->transforms[k][1] = uv->scale_y;
            r->transforms[k][2] = uv->offset_x;
            r->transforms[k][3] = uv->offset_y;
        }
    }

done:
    return;
}

/** Pack the TextureBlend and TextureLayers of a binding once per extract, and send its
 * description when the backend does not have it or it changed.
 *
 * @param p The packet
 * @param d The state
 * @param handle Handle of the binding
 */
static void box_draws_binding_pack(
    box_render_packet_t *p,
    box_render_draws_t *d,
    uint32_t handle)
{
    box_draw_binding_t *r = box_draws_binding(d, handle);
    box_render_resource_op_t op = BOX_RENDER_CREATE;
    box_render_binding_t *desc;
    if (r->packed == d->tick && r->sent) {
        goto done;
    }

    if (r->packed != d->tick && (r->key.blend || r->desc.texture_layers)) {
        box_render_binding_t packed = r->desc;
        if (r->key.blend) {
            box_draws_blend_pack(d, r->key.blend, r->key.mesh, &packed.blend);
        }

        if (packed.texture_layers) {
            box_draws_layers_pack(d, r->key.layers, &packed.layers);
        }

        if (r->sent && ecs_os_memcmp_t(&packed, &r->desc, box_render_binding_t)) {
            op = BOX_RENDER_UPDATE;
            r->sent = false;
        }

        r->desc = packed;
    }

    r->packed = d->tick;
    if (r->sent) {
        goto done;
    }

    desc = box_render_packet_resource(p, BOX_RENDER_BINDING, op, handle,
        (uint32_t)sizeof(box_render_binding_t));
    *desc = r->desc;
    r->sent = true;
done:
    return;
}

/** Find the binding of a key, creating one when there is none.
 *
 * @param d The state
 * @param key The key
 * @param layered The batches draw with the TextureLayers of the key
 * @return Handle of the binding
 */
static uint32_t box_draws_binding_ensure(
    box_render_draws_t *d,
    const box_draw_binding_key_t *key,
    bool layered)
{
    uint64_t hash = box_hash_bytes(BOX_HASH_SEED, key, ECS_SIZEOF(box_draw_binding_key_t));
    uint64_t *head = ecs_map_get(&d->binding_lookup, hash);
    uint32_t result = head ? (uint32_t)*head : 0;
    box_draw_binding_t *r;
    while (result) {
        r = box_draws_binding(d, result);
        if (!ecs_os_memcmp_t(&r->key, key, box_draw_binding_key_t)) {
            goto done;
        }

        result = r->next;
    }

    if (ecs_vec_count(&d->free_bindings)) {
        result = *ecs_vec_last_t(&d->free_bindings, uint32_t);
        ecs_vec_remove_last(&d->free_bindings);
    } else {
        ecs_vec_append_t(NULL, &d->bindings, box_draw_binding_t);
        result = (uint32_t)ecs_vec_count(&d->bindings);
    }

    r = box_draws_binding(d, result);
    ecs_os_memset_t(r, 0, box_draw_binding_t);
    r->key = *key;
    r->packed = -1;
    ecs_os_memcpy_n(r->desc.textures, key->textures, uint32_t, BOX_RENDER_TEXTURE_SLOTS);
    r->desc.foam = key->foam;
    r->desc.height = key->height;
    r->desc.wrap = key->wrap;
    r->desc.texture_blend = key->blend != 0;
    r->desc.texture_layers = layered;
    head = ecs_map_ensure(&d->binding_lookup, hash);
    r->next = (uint32_t)*head;
    *head = result;
done:
    return result;
}

void box_draws_batch_binding(
    box_render_packet_t *p,
    box_render_draws_t *d,
    box_draw_batch_t *b,
    box_render_batch_t *out)
{
    box_draw_binding_key_t key;
    const box_draw_binding_key_t none = {0};
    ecs_os_memset_t(&key, 0, box_draw_binding_key_t);
    if (b->key.texture_blend) {
        out->texture_blend = true;
        out->textures[0] = 0;
        out->textures[2] = 0;
        out->textures[3] = 0;
        key.blend = b->key.textures[0];
        key.mesh = b->key.mesh;
    }

    out->texture_layers = d->world && (box_draws_key_layered(&b->key) ||
        (box_render_is_terrain(b->key.pipeline) &&
            (b->key.features & BOX_RENDER_FEATURE_TEXTURE_LAYERS)));
    if (out->texture_layers) {
        ecs_os_memcpy_n(key.layers, b->key.layers, ecs_entity_t, BOX_RENDER_LAYERS);
        key.layered = 1;
    }

    ecs_os_memcpy_n(key.textures, out->textures, uint32_t, BOX_RENDER_TEXTURE_SLOTS);
    key.foam = out->water ? out->foam : 0;
    key.height = out->height;
    key.wrap = out->wrap;
    if (b->binding && !ecs_os_memcmp_t(&box_draws_binding(d, b->binding)->key, &key,
        box_draw_binding_key_t))
    {
        goto found;
    }

    box_draws_binding_release(p, d, b);
    if (!ecs_os_memcmp_t(&key, &none, box_draw_binding_key_t)) {
        goto done;
    }

    b->binding = box_draws_binding_ensure(d, &key, out->texture_layers);
    box_draws_binding(d, b->binding)->refs ++;
found:
    box_draws_binding_pack(p, d, b->binding);
done:
    out->binding = b->binding;
}

void box_draws_binding_release(
    box_render_packet_t *p,
    box_render_draws_t *d,
    box_draw_batch_t *b)
{
    uint32_t handle = b->binding;
    box_draw_binding_t *r;
    b->binding = 0;
    if (!handle) {
        goto done;
    }

    r = box_draws_binding(d, handle);
    if (-- r->refs > 0) {
        goto done;
    }

    uint64_t hash = box_hash_bytes(BOX_HASH_SEED, &r->key, ECS_SIZEOF(box_draw_binding_key_t));
    uint64_t *head = ecs_map_get(&d->binding_lookup, hash);
    uint32_t prev = 0, cur = head ? (uint32_t)*head : 0;
    while (cur && cur != handle) {
        prev = cur;
        cur = box_draws_binding(d, cur)->next;
    }

    if (prev) {
        box_draws_binding(d, prev)->next = r->next;
    } else if (r->next) {
        *head = r->next;
    } else if (head) {
        ecs_map_remove(&d->binding_lookup, hash);
    }

    if (r->sent) {
        box_render_packet_resource(p, BOX_RENDER_BINDING, BOX_RENDER_DESTROY, handle, 0);
    }

    r->sent = false;
    r->next = 0;
    *ecs_vec_append_t(NULL, &d->free_bindings, uint32_t) = handle;
done:
    return;
}

void box_draws_bindings_reset(
    box_render_draws_t *d)
{
    int32_t i;
    for (i = 0; i < ecs_vec_count(&d->bindings); i ++) {
        ecs_vec_get_t(&d->bindings, box_draw_binding_t, i)->sent = false;
    }
}

void box_draws_bindings_fini(
    box_render_draws_t *d)
{
    ecs_vec_fini_t(NULL, &d->bindings, box_draw_binding_t);
    ecs_vec_fini_t(NULL, &d->free_bindings, uint32_t);
    ecs_map_fini(&d->binding_lookup);
}
