/**
 * @file render/batch.c
 * @brief Persistent instanced batches and what a frame sends of them to the renderer.
 *
 * Every batch owns a run of slots of an instance page (store.c) with transform, shading and,
 * for a mesh batch, surface and frame streams. Changed slots upload through a segment of the
 * change buffer per page and stream; a batch that outgrows its run moves and the GPU copies.
 *
 * Mesh and 2D batches take their runs from stores of their own. A batch with dynamic_transform
 * uploads its transform stream every frame, one with dynamic_material its shading stream.
 */

#include "draw.h"
#include "draw_batch.h"
#include "draw_box_shadow.h"
#include "draw_clip.h"
#include "draw_material.h"
#include "draw_mover.h"
#include "draw_order.h"
#include "draw_store.h"
#include "shadows.h"
#include "packet_material.h"
#include "packet_texture_graph.h"
#include "textures.h"
#include "captures.h"
#include "../types/hash.h"
#include <math.h>

/** Most slots of one blended draw, so the ordered cull pass spreads a long run over jobs */
#define BOX_DRAWS_BLENDED_RUN (512)

/** Bytes the smallest change buffer holds */
#define BOX_DRAWS_MIN_CHANGES (64 * 1024)

/** Bytes the change buffer holds at most, below the 256 MiB buffer size every WebGPU device
 * supports; a batch whose segment does not fit any more uploads all its instances instead */
#define BOX_DRAWS_MAX_CHANGES ((uint64_t)128 << 20)

_Static_assert(sizeof(box_render_transform_t) == 64, "InstanceTransform of instance.wgsl");
_Static_assert(sizeof(box_render_shading_t) == 80, "Shape2DShading of shape2d.wgsl");
_Static_assert(sizeof(box_render_mesh_shading_t) == 16, "MeshShading of instance.wgsl");
_Static_assert(BOX_DRAWS_PAGE_BYTES / sizeof(box_render_transform_t) <= (1u << 22),
    "A visible slot keeps the bits above RANGE_SLOT_BITS of draw_range.wgsl for its dither code");
_Static_assert(sizeof(box_render_material_t) == 320, "Material of material.wgsl");
_Static_assert(sizeof(box_render_material_clock_t) == 64, "motion of material.wgsl");
_Static_assert(BOX_RENDER_MATERIALS_MAX <= BOX_RENDER_MESH_MATERIAL_MASK,
    "the material slots fit below the planet light slot of a mesh shading");

/** Bytes of the header of a scatter segment */
#define BOX_DRAWS_HEADER ((uint32_t)(BOX_RENDER_SCATTER_HEADER * sizeof(uint32_t)))

box_draw_batch_t* box_draws_batch(
    box_render_draws_t *d,
    int32_t index)
{
    return ecs_vec_get_t(&d->batches, box_draw_batch_t, index);
}

box_render_transform_t* box_draws_slot_transform(
    box_draw_batch_t *b,
    int32_t slot)
{
    return ecs_vec_get_t(&b->streams[BOX_RENDER_STREAM_TRANSFORM], box_render_transform_t, slot);
}

box_render_shading_t* box_draws_slot_shading(
    box_draw_batch_t *b,
    int32_t slot)
{
    return ecs_vec_get_t(&b->streams[BOX_RENDER_STREAM_SHADING], box_render_shading_t, slot);
}

box_render_mesh_shading_t* box_draws_slot_mesh_shading(
    box_draw_batch_t *b,
    int32_t slot)
{
    return ecs_vec_get_t(
        &b->streams[BOX_RENDER_STREAM_SHADING], box_render_mesh_shading_t, slot);
}

/** Check whether a batch is drawn by the 2D shape pipeline, whose pages hold the whole shading.
 *
 * @param b The batch
 * @return Whether its key has the 2D shape pipeline
 */
static bool box_draws_is_2d(
    const box_draw_batch_t *b)
{
    return b->key.pipeline == BOX_RENDER_SHADER_SHAPE2D;
}

/** Check whether a batch has the surface stream: a mesh batch with a parametric surface.
 *
 * @param b The batch
 * @return Whether its pages are of the surface or the frame surface store
 */
static bool box_draws_has_surface(
    const box_draw_batch_t *b)
{
    return b->key.surface && !box_draws_is_2d(b);
}

/** Get the store of the batches of a key: 2D, frame (with or without a parametric surface),
 * surface or plain mesh.
 *
 * @param d The state
 * @param key The key
 * @return The store
 */
static box_draw_store_t* box_draws_key_store(
    box_render_draws_t *d,
    const box_draw_key_t *key)
{
    int32_t store = BOX_DRAWS_STORE_MESH;
    if (key->pipeline == BOX_RENDER_SHADER_SHAPE2D) {
        store = BOX_DRAWS_STORE_2D;
    } else if (key->mover && key->frame) {
        store = key->surface ? BOX_DRAWS_STORE_MOVER_FRAME_SURFACE : BOX_DRAWS_STORE_MOVER_FRAME;
    } else if (key->mover) {
        store = key->surface ? BOX_DRAWS_STORE_MOVER_SURFACE : BOX_DRAWS_STORE_MOVER;
    } else if (key->frame) {
        store = key->surface ? BOX_DRAWS_STORE_FRAME_SURFACE : BOX_DRAWS_STORE_FRAME;
    } else if (key->surface) {
        store = BOX_DRAWS_STORE_SURFACE;
    }

    return &d->stores[store];
}

box_draw_store_t* box_draws_batch_store(
    box_render_draws_t *d,
    const box_draw_batch_t *b)
{
    return box_draws_key_store(d, &b->key);
}

uint8_t box_draws_batch_kinds(
    const box_draw_batch_t *b)
{
    return (uint8_t)(BOX_DRAW_BOTH | (box_draws_has_surface(b) ? BOX_DRAW_SURFACE : 0) |
        (b->key.frame && !box_draws_is_2d(b) ? BOX_DRAW_FRAME : 0) |
        (b->key.mover ? BOX_DRAW_MOVER : 0));
}

box_render_surface_t* box_draws_slot_surface(
    box_draw_batch_t *b,
    int32_t slot)
{
    return box_draws_has_surface(b)
        ? ecs_vec_get_t(&b->streams[BOX_RENDER_STREAM_SURFACE], box_render_surface_t, slot)
        : NULL;
}

/** Add bytes uploaded into a stream to the counters.
 *
 * @param d The state
 * @param stream The stream
 * @param bytes The bytes
 */
static void box_draws_count_bytes(
    box_render_draws_t *d,
    int32_t stream,
    int64_t bytes)
{
    if (stream == BOX_RENDER_STREAM_TRANSFORM) {
        d->stats.transform_bytes += bytes;
    } else if (stream == BOX_RENDER_STREAM_SHADING) {
        d->stats.shading_bytes += bytes;
    } else if (stream == BOX_RENDER_STREAM_FRAME) {
        d->stats.frame_bytes += bytes;
    } else if (stream == BOX_RENDER_STREAM_MOVER) {
        d->stats.transform_bytes += bytes;
    } else {
        d->stats.surface_bytes += bytes;
    }

    d->stats.upload_bytes += bytes;
}

uint8_t box_draws_dynamic_kinds(
    const box_draw_batch_t *b)
{
    return (uint8_t)((b->key.dynamic_transform ? BOX_DRAW_TRANSFORM : 0) |
        ((b->key.dynamic_transform || b->live_frames) && b->key.frame ? BOX_DRAW_FRAME : 0) |
        (b->key.dynamic_material ? BOX_DRAW_SHADING : 0));
}

/** Forget the changed slots of every stream of a batch.
 *
 * @param b The batch
 */
static void box_draws_changed_clear(
    box_draw_batch_t *b)
{
    int32_t s;
    for (s = 0; s < BOX_DRAWS_STREAMS; s ++) {
        ecs_vec_clear(&b->changed[s]);
    }
}

/** Get the instances a batch of a store holds before its key continues in another batch: the
 * chunk of the store, and a batch never spans pages, so at most the slots of a page.
 *
 * @param store The store of the batch
 * @return The instances
 */
static uint32_t box_draws_limit(
    const box_draw_store_t *store)
{
    return store->chunk < store->slots ? store->chunk : store->slots;
}

uint32_t box_draws_key_limit(
    box_render_draws_t *d,
    const box_draw_key_t *key)
{
    return box_draws_limit(box_draws_key_store(d, key));
}

/** Give the stream vectors of a batch the strides of the layout of its new store, keeping the
 * vectors whose stride stays.
 *
 * @param b The batch
 * @param from Layout of the store of its last key, all strides 0 for a new batch
 * @param to Layout of the store of its new key
 */
static void box_draws_batch_streams(
    box_draw_batch_t *b,
    const box_draw_layout_t *from,
    const box_draw_layout_t *to)
{
    int32_t s;
    for (s = 0; s < BOX_DRAWS_STREAMS; s ++) {
        if (from->stride[s] == to->stride[s]) {
            continue;
        }

        ecs_vec_fini(NULL, &b->streams[s], (ecs_size_t)from->stride[s]);
        if (to->stride[s]) {
            ecs_vec_init(NULL, &b->streams[s], (ecs_size_t)to->stride[s], 0);
        }
    }
}

int32_t box_draws_batch_ensure(
    box_render_draws_t *d,
    const box_draw_key_t *key)
{
    uint64_t hash = box_xxh64(BOX_HASH_SEED, key, sizeof(*key));
    uint64_t *head = ecs_map_get(&d->lookup, hash);
    int32_t result = head ? (int32_t)*head - 1 : -1;
    uint32_t limit = box_draws_key_limit(d, key);
    const box_draw_layout_t none = {0};
    const box_draw_layout_t *from = &none;
    box_draw_batch_t *b;
    while (result != -1) {
        b = box_draws_batch(d, result);
        if (!ecs_os_memcmp_t(&b->key, key, box_draw_key_t) &&
            (uint32_t)ecs_vec_count(&b->entities) < limit)
        {
            goto done;
        }

        result = b->next;
    }

    if (ecs_vec_count(&d->free_batches)) {
        result = *ecs_vec_last_t(&d->free_batches, int32_t);
        ecs_vec_remove_last(&d->free_batches);
        b = box_draws_batch(d, result);
        from = &box_draws_batch_store(d, b)->layout;
    } else {
        result = ecs_vec_count(&d->batches);
        b = ecs_vec_append_t(NULL, &d->batches, box_draw_batch_t);
        ecs_os_memset_t(b, 0, box_draw_batch_t);
        ecs_vec_init_t(NULL, &b->entities, ecs_entity_t, 0);
        ecs_vec_init_t(NULL, &b->placed, int32_t, 0);
        ecs_vec_init_t(NULL, &b->glyphs, int32_t, 0);
        ecs_vec_init_t(NULL, &b->frame_srcs, box_draw_frame_src_t, 0);
        ecs_vec_init_t(NULL, &b->groups, box_draw_group_t, 0);
        ecs_vec_init_t(NULL, &b->nearest, uint32_t, 0);
        for (int32_t s = 0; s < BOX_DRAWS_STREAMS; s ++) {
            ecs_vec_init_t(NULL, &b->changed[s], int32_t, 0);
        }
    }

    box_draws_batch_streams(b, from, &box_draws_key_store(d, key)->layout);
    b->key = *key;
    b->caster_hash = hash;
    if (key->placed) {
        box_draw_key_t caster = *key;
        caster.placed = false;
        b->caster_hash = box_xxh64(BOX_HASH_SEED, &caster, sizeof(caster));
    }

    b->alive = true;
    b->stamp.flags = 0;
    b->local_valid = false;
    b->local_mesh = false;
    b->page = -1;
    b->first = 0;
    b->capacity = 0;
    b->full = box_draws_batch_kinds(b);
    b->sent = 0;
    b->from_count = 0;
    b->bounds_dirty = false;
    b->bounded = false;
    b->world_dirty = true;
    b->world_valid = false;
    b->groups_dirty = true;
    b->wind_reach = 0.0f;
    b->reach_dirty = true;
    b->reach_valid = false;
    b->wind_box_dirty = true;
    b->nearest_dirty = true;
    b->wind_boxed = false;
    b->live_frames = 0;
    b->was_ready = false;
    b->transform_frame = -1;
    b->shading_frame = -1;
    b->record_frame = -1;
    head = ecs_map_ensure(&d->lookup, hash);
    b->next = *head ? (int32_t)*head - 1 : -1;
    *head = (uint64_t)result + 1;

done:
    return result;
}

/** Take a batch out of use, freeing its run of slots.
 *
 * @param d The state
 * @param p The packet
 * @param index Index of the batch
 */
static void box_draws_batch_free(
    box_render_draws_t *d,
    box_render_packet_t *p,
    int32_t index)
{
    box_draw_batch_t *b = box_draws_batch(d, index);
    uint64_t hash = box_xxh64(BOX_HASH_SEED, &b->key, sizeof(b->key));
    uint64_t *head = ecs_map_get(&d->lookup, hash);
    int32_t s, prev = -1, cur = head ? (int32_t)*head - 1 : -1;
    while (cur != -1 && cur != index) {
        prev = cur;
        cur = box_draws_batch(d, cur)->next;
    }

    if (prev != -1) {
        box_draws_batch(d, prev)->next = b->next;
    } else if (b->next != -1) {
        *head = (uint64_t)b->next + 1;
    } else if (head) {
        ecs_map_remove(&d->lookup, hash);
    }

    if (b->page >= 0) {
        box_draws_store_free(box_draws_batch_store(d, b), p, b->page, b->first, b->capacity);
    }

    box_draws_binding_release(p, d, b);
    ecs_vec_clear(&b->entities);
    ecs_vec_clear(&b->placed);
    ecs_vec_clear(&b->glyphs);
    ecs_vec_clear(&b->frame_srcs);
    ecs_vec_clear(&b->groups);
    for (s = 0; s < BOX_DRAWS_STREAMS; s ++) {
        ecs_vec_clear(&b->streams[s]);
    }

    b->live_frames = 0;
    box_draws_changed_clear(b);
    box_render_redraw_scene(p, b->key.scene);
    ecs_os_memset_n(b->uploaded, 0, uint64_t, BOX_DRAWS_STREAMS);
    b->alive = false;
    b->page = -1;
    b->first = 0;
    b->capacity = 0;
    b->sent = 0;
    b->from_count = 0;
    *ecs_vec_append_t(NULL, &d->free_batches, int32_t) = index;
}

void box_draws_slot_changed(
    box_draw_batch_t *b,
    int32_t slot,
    uint8_t kinds)
{
    int32_t s;
    kinds &= box_draws_batch_kinds(b);
    if (kinds & (BOX_DRAW_TRANSFORM | BOX_DRAW_SURFACE)) {
        b->world_dirty = true;
        b->groups_dirty = true;
        b->wind_box_dirty = true;
        b->nearest_dirty = true;
    }

    if ((kinds & BOX_DRAW_SURFACE) &&
        (b->bounded || box_draws_slot_surface(b, slot)->p[0][0] != 0.0f))
    {
        b->bounds_dirty = true;
    }

    kinds &= (uint8_t)~(box_draws_dynamic_kinds(b) | b->full);
    for (s = 0; kinds && s < BOX_DRAWS_STREAMS; s ++) {
        ecs_vec_t *changed = &b->changed[s];
        if (!(kinds & (1 << s))) {
            continue;
        }

        if (ecs_vec_count(changed) >= ecs_vec_count(&b->entities)) {
            b->full |= (uint8_t)(1 << s);
            ecs_vec_clear(changed);
            continue;
        }

        *ecs_vec_append_t(NULL, changed, int32_t) = slot;
    }
}

int32_t box_draws_slot_add(
    box_render_draws_t *d,
    int32_t index,
    ecs_entity_t e)
{
    box_draw_batch_t *b = box_draws_batch(d, index);
    const box_draw_layout_t *layout = &box_draws_batch_store(d, b)->layout;
    int32_t s, result = ecs_vec_count(&b->entities);
    if (box_draws_is_2d(b)) {
        box_draws_order_slot(d, e);
    }

    for (s = 0; s < layout->streams; s ++) {
        ecs_size_t stride = (ecs_size_t)layout->stride[s];
        if (stride) {
            ecs_os_memset(ecs_vec_append(NULL, &b->streams[s], stride), 0, stride);
        }
    }

    if (b->key.frame) {
        ecs_os_memset_t(ecs_vec_append_t(NULL, &b->frame_srcs, box_draw_frame_src_t), 0,
            box_draw_frame_src_t);
    }

    *ecs_vec_append_t(NULL, &b->entities, ecs_entity_t) = e;
    b->world_dirty = true;
    b->groups_dirty = true;
    b->reach_dirty = true;
    b->wind_box_dirty = true;
    b->nearest_dirty = true;

    return result;
}

int32_t box_draws_glyph_add(
    box_render_draws_t *d,
    int32_t index,
    ecs_entity_t e,
    int32_t glyph)
{
    int32_t result = box_draws_slot_add(d, index, e);
    *ecs_vec_append_t(NULL, &box_draws_batch(d, index)->glyphs, int32_t) = glyph;

    return result;
}

/** Point the slot entry of a moved glyph at its new slot.
 *
 * @param world The world
 * @param b The glyph batch
 * @param moved The entity of the moved glyph
 * @param from The slot the glyph was in
 * @param to The slot the glyph moves to
 */
static void box_draws_glyph_moved(
    ecs_world_t *world,
    box_draw_batch_t *b,
    ecs_entity_t moved,
    int32_t from,
    int32_t to)
{
    int32_t glyph = *ecs_vec_get_t(&b->glyphs, int32_t, from);
    TextSlots *slots = ecs_get_mut(world, moved, TextSlots);
    *ecs_vec_get_t(&b->glyphs, int32_t, to) = glyph;
    if (slots && glyph < ecs_vec_count(&slots->slots)) {
        ecs_vec_get_t(&slots->slots, box_draw_glyph_slot_t, glyph)->slot = to;
    }
}

bool box_draws_caster(
    const box_draw_batch_t *b)
{
    return box_render_is_mesh(b->key.pipeline) && b->key.shadow &&
        b->key.blend == Opaque && !b->key.atlas;
}

bool box_draws_moving(
    const box_draw_batch_t *b)
{
    return b->key.skin || b->key.dynamic_transform || b->key.mover || b->key.terrain;
}

bool box_draws_dynamic_caster(
    const box_draw_batch_t *b)
{
    return box_draws_moving(b) || b->key.range[0] > 0.0f || b->key.range_limit > 0.0f ||
        (b->key.range[1] > 0.0f && !b->key.view_height);
}

bool box_draws_shadow_records(
    const box_render_draws_t *d,
    const box_draw_batch_t *b)
{
    return d->shadow_record && box_draws_caster(b) &&
        (d->shadow_dynamic || !box_draws_dynamic_caster(b));
}

void box_draws_shadow_region(
    const ecs_world_t *world,
    box_render_draws_t *d,
    const box_draw_batch_t *b,
    const box_render_transform_t *transform,
    const box_render_surface_t *surface,
    int32_t change)
{
    box_render_shadow_region_t region;
    if (box_draws_shadow_records(d, b) &&
        box_draws_shadow_bounds(world, b, d->origin, transform, transform, surface, &region))
    {
        region.change = (int8_t)change;
        if (change && !b->key.cutout && !region.dynamic) {
            region.caster = box_xxh64(b->caster_hash, transform, sizeof(*transform));
            if (surface) {
                region.caster = box_xxh64(region.caster, surface, sizeof(*surface));
            }
        }

        *ecs_vec_append_t(NULL, &d->shadow_regions, box_render_shadow_region_t) = region;
    }
}

/** Record the regions of every slot of a caster batch, which the tiles did not draw while the
 * backend lacked its mesh, or drew with another albedo image of an alpha tested batch.
 *
 * @param world The world
 * @param d The state
 * @param b The batch
 */
static void box_draws_shadow_batch(
    const ecs_world_t *world,
    box_render_draws_t *d,
    box_draw_batch_t *b)
{
    int32_t i;
    for (i = 0; box_draws_shadow_records(d, b) && i < ecs_vec_count(&b->entities); i ++)
    {
        box_draws_shadow_slot(world, d, b, i, 0);
    }
}

/** Record the regions of the slots of the alpha tested caster batches that render with a slot
 * of the material table whose cutoff or UV transform changed, and forget those slots.
 *
 * @param world The world
 * @param d The state
 */
static void box_draws_shadow_materials(
    const ecs_world_t *world,
    box_render_draws_t *d)
{
    int32_t i, j, count = ecs_vec_count(&d->shadow_materials);
    for (i = 0; count && i < ecs_vec_count(&d->batches); i ++) {
        box_draw_batch_t *b = box_draws_batch(d, i);
        if (!b->alive || !b->key.cutout || !box_draws_caster(b)) {
            continue;
        }

        for (j = 0; j < ecs_vec_count(&b->entities); j ++) {
            uint32_t material = box_draws_slot_mesh_shading(b, j)->material &
                BOX_RENDER_MESH_MATERIAL_MASK;
            if (box_draws_material_shadowed(d, material)) {
                box_draws_shadow_slot(world, d, b, j, 0);
            }
        }
    }

    box_draws_material_shadows_clear(d);
}

/** Get the revision of the albedo image an alpha tested caster batch renders its tiles with,
 * for a batch with a TextureBlend the sum of the revisions of its mask and of the albedo of
 * each layer, which only grow, so a new image of any of them changes it.
 *
 * @param d The state
 * @param b The batch
 * @return The revision, 0 for a batch that is no alpha tested caster
 */
static uint32_t box_draws_shadow_texture(
    const box_render_draws_t *d,
    const box_draw_batch_t *b)
{
    const TextureBlend *blend;
    uint32_t result = 0;
    int32_t k;
    if (!b->key.cutout || !box_draws_caster(b)) {
        goto done;
    }

    if (!b->key.texture_blend) {
        result = box_textures_revision(d->textures, b->key.textures[0]);
        goto done;
    }

    blend = d->world ? ecs_get(d->world, b->key.textures[0], TextureBlend) : NULL;
    if (!blend) {
        goto done;
    }

    result = box_textures_revision(d->textures, blend->mask);
    for (k = 0; k < BOX_RENDER_BLEND_LAYERS; k ++) {
        ecs_entity_t layer = blend->layers[k];
        const PbrTextures *textures = layer && ecs_is_alive(d->world, layer)
            ? ecs_get(d->world, layer, PbrTextures) : NULL;
        if (textures) {
            result += box_textures_revision(d->textures, textures->albedo);
        }
    }

done:
    return result;
}

void box_draws_slot_remove(
    ecs_world_t *world,
    box_render_draws_t *d,
    int32_t index,
    int32_t slot)
{
    box_draw_batch_t *b = box_draws_batch(d, index);
    const box_draw_layout_t *layout = &box_draws_batch_store(d, b)->layout;
    int32_t st, last = ecs_vec_count(&b->entities) - 1;
    bool flat = box_draws_is_2d(b);
    box_draws_shadow_slot(world, d, b, slot, -1);
    if (b->key.mover) {
        box_draws_mover_unref(d, *box_draws_slot_mover(b, slot) & BOX_RENDER_MOVER_INDEX);
    }

    if (b->key.frame && box_draws_slot_frame_src(b, slot)->live) {
        b->live_frames --;
    }

    if (flat) {
        box_draws_order_slot(d, 0);
    }

    if (slot != last) {
        ecs_entity_t moved = *ecs_vec_get_t(&b->entities, ecs_entity_t, last);
        bool shadow = flat && !b->key.atlas &&
            box_draws_box_shadow_moved(world, moved, index, last, slot);
        DrawSlot *s = b->key.atlas || shadow ? NULL : b->key.placed
            ? box_draws_placed_moved(d, b, last, slot) : box_draws_slot_of(world, d, b, moved);
        if (b->key.atlas) {
            box_draws_glyph_moved(world, b, moved, last, slot);
        }

        *ecs_vec_get_t(&b->entities, ecs_entity_t, slot) = moved;
        for (st = 0; st < layout->streams; st ++) {
            ecs_size_t stride = (ecs_size_t)layout->stride[st];
            if (stride) {
                ecs_os_memcpy(ecs_vec_get(&b->streams[st], stride, slot),
                    ecs_vec_get(&b->streams[st], stride, last), stride);
            }
        }

        if (b->key.frame) {
            *box_draws_slot_frame_src(b, slot) = *box_draws_slot_frame_src(b, last);
        }

        if (s) {
            s->slot = slot;
        }

        box_draws_slot_changed(b, slot, box_draws_batch_kinds(b));
    }

    if (b->bounded) {
        b->bounds_dirty = true;
    }

    b->world_dirty = true;
    b->groups_dirty = true;
    b->reach_dirty = true;
    b->wind_box_dirty = true;
    b->nearest_dirty = true;
    ecs_vec_remove_last(&b->entities);
    for (st = 0; st < layout->streams; st ++) {
        if (layout->stride[st]) {
            ecs_vec_remove_last(&b->streams[st]);
        }
    }

    if (b->key.frame) {
        ecs_vec_remove_last(&b->frame_srcs);
    }

    if (b->key.atlas) {
        ecs_vec_remove_last(&b->glyphs);
    }

    if (b->key.placed) {
        ecs_vec_remove_last(&b->placed);
    }
}

void box_draws_reset_backend(
    box_render_draws_t *d,
    box_mesh_cache_t *cache)
{
    int32_t i;
    ecs_map_iter_t it = ecs_map_iter(&d->meshes);
    while (ecs_map_next(&it)) {
        box_mesh_cache_unhold(cache, (uint32_t)ecs_map_key(&it));
    }

    ecs_map_clear(&d->meshes);
    box_draws_placed_changed(d);
    for (i = 0; i < ecs_vec_count(&d->batches); i ++) {
        box_draw_batch_t *b = box_draws_batch(d, i);
        b->page = -1;
        b->first = 0;
        b->capacity = 0;
        b->full = box_draws_batch_kinds(b);
        b->sent = 0;
        b->from_count = 0;
        box_draws_changed_clear(b);
    }

    for (i = 0; i < BOX_DRAWS_STORES; i ++) {
        box_draws_store_reset(&d->stores[i]);
    }

    d->changes_size = 0;
    box_draws_bindings_reset(d);
    box_draws_movers_reset(d);
    box_draws_clips_reset(d);
    box_draws_materials_reset(d);
}

/** Give a batch a run that holds all its instances. A new batch gets its count rounded up to
 * BOX_DRAWS_GROW_ALIGN slots, at least BOX_DRAWS_MIN_CAPACITY; one that outgrew its run takes
 * the growth step at or above its count (box_draws_grow), so headroom only comes with growth.
 *
 * A run at the top of its page extends in place; otherwise the batch moves and its run is freed,
 * and the send copies the instances the GPU holds into the new run and writes the queued changes
 * over them (box_draws_send_batch). A batch the GPU holds none of uploads every instance.
 *
 * @param p The packet
 * @param d The state
 * @param b The batch
 */
static void box_draws_reserve(
    box_render_packet_t *p,
    box_render_draws_t *d,
    box_draw_batch_t *b)
{
    box_draw_store_t *store = box_draws_batch_store(d, b);
    uint32_t count = (uint32_t)ecs_vec_count(&b->entities);
    uint32_t limit = box_draws_limit(store);
    uint32_t capacity, first;
    int32_t page;
    if (b->page >= 0 && count <= b->capacity) {
        goto done;
    }

    if (b->page < 0) {
        capacity = box_draws_grow(count, count);
    } else {
        capacity = box_draws_grow(0, count);
    }

    if (capacity > limit && count <= limit) {
        capacity = limit;
    }

    if (b->page >= 0 &&
        box_draws_store_extend(store, b->page, b->first, b->capacity, capacity))
    {
        b->capacity = capacity;
        goto done;
    }

    box_draws_store_alloc(store, capacity, &page, &first);
    b->from_count = 0;
    if (b->page >= 0) {
        b->from_page = b->page;
        b->from_first = b->first;
        b->from_count = b->sent < b->capacity ? b->sent : b->capacity;
        b->from_count = b->from_count < count ? b->from_count : count;
        b->from_serial = box_draws_store_page(store, b->page)->serial;
        box_draws_store_free(store, p, b->page, b->first, b->capacity);
    }

    b->page = page;
    b->first = first;
    b->capacity = capacity;
    if (!b->from_count) {
        b->full = box_draws_batch_kinds(b);
        box_draws_changed_clear(b);
    }
done:
    return;
}

/** Make the buffers of every page hold their runs. A buffer created again keeps the instances
 * of the buffer it replaces through a GPU copy, so no batch of the page uploads for it.
 *
 * @param p The packet
 * @param d The state
 */
static void box_draws_pages(
    box_render_packet_t *p,
    box_render_draws_t *d)
{
    int32_t pg, st, s;
    for (st = 0; st < BOX_DRAWS_STORES; st ++) {
        box_draw_store_t *store = &d->stores[st];
        for (pg = 0; pg < ecs_vec_count(&store->pages); pg ++) {
            uint32_t kept = box_draws_store_page(store, pg)->capacity;
            if (!box_draws_store_reserve(store, p, pg) || !kept) {
                continue;
            }

            for (s = 0; s < store->layout.streams; s ++) {
                if (!store->layout.stride[s]) {
                    continue;
                }

                d->stats.kept_pages ++;
                d->stats.kept_bytes += (int64_t)kept * store->layout.stride[s];
            }
        }
    }
}

/** Upload the instances of a stream of a batch from a slot to the end into its run; the
 * changed slots of the stream stay queued.
 *
 * @param p The packet
 * @param d The state
 * @param b The batch
 * @param stream The stream
 * @param from First slot uploaded, 0 for every instance
 */
static void box_draws_upload_from(
    box_render_packet_t *p,
    box_render_draws_t *d,
    box_draw_batch_t *b,
    int32_t stream,
    uint32_t from)
{
    box_draw_store_t *store = box_draws_batch_store(d, b);
    ecs_vec_t *data = &b->streams[stream];
    uint32_t stride = store->layout.stride[stream];
    uint32_t count = (uint32_t)ecs_vec_count(data);
    uint32_t size = from < count ? (count - from) * stride : 0;
    uint32_t offset = (b->first + from) * stride;
    if (size) {
        void *dst = box_render_packet_upload(p,
            box_draws_store_handle(store, b->page, stream), offset, size);
        ecs_os_memcpy(dst, ECS_OFFSET(ecs_vec_first(data), from * stride), (ecs_size_t)size);
        box_draws_count_bytes(d, stream, size);
        if (!from && stream == BOX_RENDER_STREAM_TRANSFORM) {
            b->transform_frame = p->frame;
            b->transform_data = ecs_vec_last_t(&p->uploads, box_render_upload_t)->data;
        } else if (!from && stream == BOX_RENDER_STREAM_SHADING) {
            b->shading_frame = p->frame;
            b->shading_data = ecs_vec_last_t(&p->uploads, box_render_upload_t)->data;
        }
    }
}

/** Upload every instance of a stream of a batch into its run.
 *
 * @param p The packet
 * @param d The state
 * @param b The batch
 * @param stream The stream
 */
static void box_draws_upload_all(
    box_render_packet_t *p,
    box_render_draws_t *d,
    box_draw_batch_t *b,
    int32_t stream)
{
    box_draws_upload_from(p, d, b, stream, 0);
    b->full &= (uint8_t)~(1 << stream);
    ecs_vec_clear(&b->changed[stream]);
}

/** Copy the first slots of a stream of a moved batch from its old run into its new run on the
 * GPU.
 *
 * @param p The packet
 * @param d The state
 * @param b The batch
 * @param stream The stream
 * @param count Slots copied
 */
static void box_draws_copy(
    box_render_packet_t *p,
    box_render_draws_t *d,
    const box_draw_batch_t *b,
    int32_t stream,
    uint32_t count)
{
    box_draw_store_t *store = box_draws_batch_store(d, b);
    uint32_t stride = store->layout.stride[stream];
    box_render_copy_t *c = box_render_packet_append_t(p, copies, box_render_copy_t);
    c->src = box_draws_store_handle(store, b->from_page, stream);
    c->src_offset = b->from_first * stride;
    c->dst = box_draws_store_handle(store, b->page, stream);
    c->dst_offset = b->first * stride;
    c->size = count * stride;
    d->stats.copies ++;
    d->stats.copy_bytes += c->size;
}

/** Check whether the run a batch moved out of still holds its instances on the GPU: its page
 * was not released in the extract, which applies before the copies.
 *
 * @param d The state
 * @param b The batch
 * @return Whether the instances can be copied from the old run
 */
static bool box_draws_from_held(
    box_render_draws_t *d,
    const box_draw_batch_t *b)
{
    box_draw_store_t *store = box_draws_batch_store(d, b);
    const box_draw_page_t *pg;
    bool result = false;
    if (!b->from_count || b->from_page >= ecs_vec_count(&store->pages)) {
        goto done;
    }

    pg = box_draws_store_page(store, b->from_page);
    result = pg->alive && pg->serial == b->from_serial;
done:
    return result;
}

/** Get the bytes of one scatter entry of a stream: the slot and the instance data.
 *
 * @param s The store of the pages of the stream
 * @param stream The stream
 * @return The bytes
 */
static uint32_t box_draws_entry_size(
    const box_draw_store_t *s,
    int32_t stream)
{
    return (uint32_t)sizeof(uint32_t) + s->layout.stride[stream];
}

/** Get the bytes of a scatter segment, aligned for the next segment.
 *
 * @param s The store of the pages of the stream
 * @param stream The stream of the segment
 * @param entries Entries of the segment
 * @return The bytes, 0 for a segment without entries
 */
static uint64_t box_draws_segment_size(
    const box_draw_store_t *s,
    int32_t stream,
    uint32_t entries)
{
    uint64_t size = BOX_DRAWS_HEADER + (uint64_t)entries * box_draws_entry_size(s, stream);

    return entries
        ? (size + BOX_RENDER_SCATTER_ALIGN - 1) & ~(uint64_t)(BOX_RENDER_SCATTER_ALIGN - 1)
        : 0;
}

/** Write the instance page, the run and the bounds of a batch into its draw.
 *
 * @param d The state
 * @param b The batch
 * @param out The draw
 */
static void box_draws_batch_page(
    box_render_draws_t *d,
    const box_draw_batch_t *b,
    box_render_batch_t *out)
{
    out->instances = box_draws_store_handle(box_draws_batch_store(d, b), b->page,
        BOX_RENDER_STREAM_TRANSFORM);
    out->first_instance = b->first;
    out->bounded = b->bounded;
    if (b->bounded) {
        glm_vec3_copy(ECS_CONST_CAST(float*, b->center), out->center);
        glm_vec3_copy(ECS_CONST_CAST(float*, b->extent), out->extent);
    }

    out->bounds = b->world_valid && !b->world_dirty;
    if (out->bounds) {
        int32_t r;
        for (r = 0; r < 3; r ++) {
            out->min[r] = nextafterf((float)((double)b->world_min[r] - d->origin[r]), -INFINITY);
            out->max[r] = nextafterf((float)((double)b->world_max[r] - d->origin[r]), INFINITY);
        }

        out->radius = b->world_radius;
    }
}

/** Send a stream of a batch that moved to a new run.
 *
 * The GPU copies the instances of the old run into the new run, and the slots past them upload.
 * Changed copied slots go into the scatter segment, unless that is not smaller than the rest of
 * the copy or outgrows the change buffer; then the copy stops at the first changed slot.
 *
 * A stream whose copy would make the copies of the frame outgrow BOX_RENDER_COPY_MAX uploads its
 * run.
 *
 * @param p The packet
 * @param d The state
 * @param b The batch
 * @param stream The stream
 * @param changes Bytes the scatter segments of the frame take, updated
 * @param copies Bytes the copies of the frame move, updated
 */
static void box_draws_send_moved(
    box_render_packet_t *p,
    box_render_draws_t *d,
    box_draw_batch_t *b,
    int32_t stream,
    uint64_t *changes,
    uint64_t *copies)
{
    box_draw_store_t *store = box_draws_batch_store(d, b);
    box_draw_page_t *pg = box_draws_store_page(store, b->page);
    ecs_vec_t *changed = &b->changed[stream];
    int32_t *slots = ecs_vec_first(changed);
    int32_t i, count = ecs_vec_count(changed);
    uint32_t stride = store->layout.stride[stream];
    uint32_t held = b->from_count, first = held, entries = 0;
    if (*copies + (uint64_t)held * stride > BOX_RENDER_COPY_MAX) {
        box_draws_upload_all(p, d, b, stream);
        goto done;
    }

    for (i = 0; i < count; i ++) {
        if ((uint32_t)slots[i] < held) {
            first = (uint32_t)slots[i] < first ? (uint32_t)slots[i] : first;
            slots[entries ++] = slots[i];
        }
    }

    ecs_vec_set_count_t(NULL, changed, int32_t, (int32_t)entries);
    if (entries) {
        uint64_t grow = box_draws_segment_size(store, stream, pg->entries[stream] + entries) -
            box_draws_segment_size(store, stream, pg->entries[stream]);
        if ((uint64_t)entries * box_draws_entry_size(store, stream) >=
            (uint64_t)(held - first) * stride || *changes + grow > BOX_DRAWS_MAX_CHANGES)
        {
            held = first;
            ecs_vec_clear(changed);
        } else {
            pg->entries[stream] += entries;
            *changes += grow;
        }
    }

    if (held) {
        box_draws_copy(p, d, b, stream, held);
        *copies += (uint64_t)held * stride;
    }

    box_draws_upload_from(p, d, b, stream, held);
done:
    return;
}

/** Find what the record of an opaque mesh batch is made from besides its key: its run, its
 * bounds, its levels of detail and wind, and the impostor atlases it samples, with what every
 * record is made from.
 *
 * @param d The state
 * @param b The batch
 * @param count Instances of the batch
 * @param out Receives the stamp
 */
static void box_draws_record_stamp(
    box_render_draws_t *d,
    const box_draw_batch_t *b,
    uint32_t count,
    box_draw_record_stamp_t *out)
{
    ecs_os_memset_t(out, 0, box_draw_record_stamp_t);
    out->globals = d->record_globals;
    out->instances = box_draws_store_handle(box_draws_batch_store(d, b), b->page,
        BOX_RENDER_STREAM_TRANSFORM);
    out->first = b->first;
    out->count = count;
    out->lod_pixels = b->lod_pixels;
    out->lod_radius = b->lod_radius;
    ecs_os_memcpy_n(out->lods, b->lods, uint32_t, BOX_LOD_LEVELS_MAX);
    if (b->key.impostor && d->world) {
        out->atlas[0] = box_render_impostor_atlas(d->world, b->key.impostor, ImpostorAlbedo);
        out->atlas[1] = box_render_impostor_atlas(d->world, b->key.impostor, ImpostorDepth);
        out->atlas[2] = box_render_impostor_atlas(d->world, b->key.impostor, ImpostorNormal);
    }

    if (b->bounded) {
        ecs_os_memcpy_n(out->center, b->center, float, 3);
        ecs_os_memcpy_n(out->extent, b->extent, float, 3);
    }

    if (b->world_valid && !b->world_dirty) {
        ecs_os_memcpy_n(out->min, b->world_min, float, 3);
        ecs_os_memcpy_n(out->max, b->world_max, float, 3);
        out->radius = b->world_radius;
    }

    out->wind_reach = b->wind_reach;
    out->flags = 1u | (b->bounded ? 2u : 0u) | (b->world_valid && !b->world_dirty ? 4u : 0u);
}

/** Upload the instances of a batch it needs this frame and add the record of an opaque or 2D
 * batch, the 2D one ordered: the runs of the draw order draw it (box_draws_send_ordered).
 *
 * A stream the batch uploads every frame, or every instance of, uploads its run. Any other
 * stream of a batch that moved to a new run copies the instances of its old run on the GPU
 * (box_draws_send_moved).
 *
 * The changed slots of any other stream go into the scatter segment of its page and stream,
 * unless they are not smaller than its run or the segments of the frame would outgrow the
 * change buffer; the stream uploads its run then.
 *
 * @param p The packet
 * @param d The state
 * @param b The batch
 * @param changes Bytes the scatter segments of the frame take, updated
 * @param copies Bytes the copies of the frame move, updated
 */
static void box_draws_send_batch(
    box_render_packet_t *p,
    box_render_draws_t *d,
    box_draw_batch_t *b,
    uint64_t *changes,
    uint64_t *copies)
{
    box_draw_store_t *store = box_draws_batch_store(d, b);
    uint32_t count = (uint32_t)ecs_vec_count(&b->entities);
    uint8_t dynamic = box_draws_dynamic_kinds(b);
    bool moved = box_draws_from_held(d, b);
    bool changed = moved || b->from_count || b->full || count != b->sent;
    int32_t s;
    if (b->unseen) {
        b->full = box_draws_batch_kinds(b);
        b->from_count = 0;
        for (s = 0; s < BOX_DRAWS_STREAMS; s ++) {
            ecs_vec_clear(&b->changed[s]);
        }

        goto done;
    }

    if (b->from_count && !moved) {
        b->full = box_draws_batch_kinds(b);
    }

    for (s = 0; s < store->layout.streams; s ++) {
        uint32_t stride = store->layout.stride[s];
        changed |= ecs_vec_count(&b->changed[s]) != 0;
        if (stride && (dynamic & (1 << s))) {
            uint64_t hash = box_render_redraw_hash(BOX_HASH_SEED, ecs_vec_first(&b->streams[s]),
                (ecs_size_t)(stride * (uint32_t)ecs_vec_count(&b->streams[s])));
            changed |= hash != b->uploaded[s];
            b->uploaded[s] = hash;
        }
    }

    if (changed) {
        box_render_redraw_scene(p, b->key.scene);
    }

    for (s = 0; s < store->layout.streams; s ++) {
        uint32_t entries = (uint32_t)ecs_vec_count(&b->changed[s]);
        if (!store->layout.stride[s]) {
            continue;
        } else if ((dynamic | b->full) & (1 << s)) {
            box_draws_upload_all(p, d, b, s);
        } else if (moved) {
            box_draws_send_moved(p, d, b, s, changes, copies);
        } else if (entries) {
            box_draw_page_t *pg = box_draws_store_page(store, b->page);
            uint64_t grow = box_draws_segment_size(store, s, pg->entries[s] + entries) -
                box_draws_segment_size(store, s, pg->entries[s]);
            uint64_t run = (uint64_t)count * store->layout.stride[s];
            if ((uint64_t)entries * box_draws_entry_size(store, s) >= run ||
                *changes + grow > BOX_DRAWS_MAX_CHANGES)
            {
                box_draws_upload_all(p, d, b, s);
            } else {
                pg->entries[s] += entries;
                *changes += grow;
            }
        }
    }

    b->from_count = 0;
    b->sent = count;
    b->ready = true;
    bool shape2d = b->key.pipeline == BOX_RENDER_SHADER_SHAPE2D;
    if (b->key.blend != Opaque && !shape2d) {
        goto done;
    }

    if (b->key.impostor && b->key.view_height > 0.0f) {
        bool visible = false;
        bool caster = b->key.shadow && d->world && box_render_get_backend(d->world)->cascade_lod;
        for (int32_t i = 0; i < ecs_vec_count(&p->views); i ++) {
            const box_render_view_t *v = ecs_vec_get_t(&p->views, box_render_view_t, i);
            const Camera *camera = box_render_view_cull_camera(v);
            if (v->scene == b->key.scene &&
                (!camera->ortho || camera->ortho_height >= b->key.view_height ||
                (caster && v->shadow_settings.enabled && v->light_settings.enabled)))
            {
                visible = true;
                break;
            }
        }

        if (!visible) {
            d->stats.impostor_batches --;
            d->stats.impostors -= (int32_t)count;
            goto done;
        }
    }

    box_render_batch_t *out = box_render_packet_batch(p);
    b->record_frame = p->frame;
    b->record = ecs_vec_count(&p->batches) - 1;
    box_draw_record_stamp_t stamp = {0};
    if (!shape2d && !b->key.terrain) {
        box_draws_record_stamp(d, b, count, &stamp);
    }

    if (stamp.flags && !ecs_os_memcmp_t(&stamp, &b->stamp, box_draw_record_stamp_t)) {
        *out = b->kept;
        box_draws_binding_touch(p, d, b);
        box_render_packet_batch_use(p, out);
        goto done;
    }

    box_draws_batch_record(d, b, out);
    out->carried = b->key.carried;
    if (shape2d) {
        box_draws_batch_binding(p, d, b, out);
        box_render_packet_batch_use(p, out);
        out->ordered = true;
        out->instances = box_draws_store_handle(store, b->page, BOX_RENDER_STREAM_TRANSFORM);
        out->first_instance = b->first;
        out->instance_count = count;
        goto done;
    }

    out->impostor = b->key.impostor != 0;
    out->lod_pixels = b->lod_pixels;
    out->lod_radius = b->lod_radius;
    ecs_os_memcpy_n(out->lods, b->lods, uint32_t, BOX_LOD_LEVELS_MAX);
    box_draws_batch_binding(p, d, b, out);
    box_render_packet_batch_use(p, out);
    box_draws_batch_page(d, b, out);
    out->instance_count = count;
    box_draws_send_nearest(p, d, b, out);
    d->stats.recorded ++;
    if (stamp.flags) {
        b->kept = *out;
        b->stamp = stamp;
    }
done:
    return;
}

/** Order the blended instances that are layers around the ground of a planet before the others,
 * which the atmosphere shells draw between (box_draws_layer), then back to front, then by batch
 * and slot for equal depths.
 *
 * @param a The first instance
 * @param b The second instance
 * @return Negative when a draws first
 */
static int box_draws_sorted_cmp(
    const void *a,
    const void *b)
{
    const box_draw_sorted_t *sa = a, *sb = b;
    int result = (int)sb->atmosphere - (int)sa->atmosphere;
    if (!result) {
        result = (sa->depth > sb->depth) - (sa->depth < sb->depth);
    }

    if (!result) {
        result = (sa->batch > sb->batch) - (sa->batch < sb->batch);
    }

    if (!result) {
        result = (sa->slot > sb->slot) - (sa->slot < sb->slot);
    }

    return result;
}

/** Collect the blended instances a view draws with their view depth: that of their origin, or of
 * the farthest point of a Water, which is wide and covers what was drawn before it, so glass in
 * front of a sea draws over it wherever the origin of the sea is.
 *
 * A Water seen from below draws last, as what is above it shows only through it, but before the
 * panes of the openings an eye in a sector sees it through.
 *
 * @param d The state
 * @param v The view
 */
static void box_draws_collect(
    box_render_draws_t *d,
    const box_render_view_t *v)
{
    int32_t i, s;
    const vec4 *m = v->view_matrix;
    ecs_vec_clear(&d->sorted);
    for (i = 0; i < ecs_vec_count(&d->blended); i ++) {
        int32_t index = *ecs_vec_get_t(&d->blended, int32_t, i);
        box_draw_batch_t *b = box_draws_batch(d, index);
        const ecs_vec_t *transforms = &b->streams[BOX_RENDER_STREAM_TRANSFORM];
        int32_t count = ecs_vec_count(transforms);
        const box_render_transform_t *t = ecs_vec_first(transforms);
        if (b->key.scene != v->scene) {
            continue;
        }

        box_draw_layer_t layer;
        bool planet = box_draws_layer_of(d, b, &layer);
        box_draw_sorted_t *out = ecs_vec_grow_t(NULL, &d->sorted, box_draw_sorted_t, count);
        for (s = 0; s < count; s ++) {
            box_render_transform_t tmp;
            const box_render_transform_t *w = b->key.mover
                ? box_draws_slot_world(d, b, s, &tmp) : &t[s];
            vec3 offset;
            box_render_transform_offset(w, d->origin, offset);
            float x = offset[0], y = offset[1], z = offset[2];
            out[s].depth = b->key.water && b->local_valid
                ? box_draws_far_depth(d, b, v, w)
                : m[0][2] * x + m[1][2] * y + m[2][2] * z + m[3][2];
            out[s].atmosphere = planet && box_draws_layer(&layer, w);
            out[s].batch = index;
            out[s].slot = s;
        }
    }
}

/** Add the blended instances of every view, sorted back to front, after the opaque batches; the
 * layers around the ground of a planet come first (box_draws_sorted_cmp). Each draw gets the
 * bounds of its instances in the image plane of the view (box_draws_screen_bounds).
 *
 * The sorted page slots of a view go into the packet data; a run of one batch in that order is
 * one draw listing its slots, split every BOX_DRAWS_BLENDED_RUN slots. Sort and packet storage
 * is reused, so a frame that sorts no more instances than before does not allocate.
 *
 * @param p The packet
 * @param d The state
 */
static void box_draws_send_blended(
    box_render_packet_t *p,
    box_render_draws_t *d)
{
    int32_t v, i;
    for (v = 0; v < ecs_vec_count(&p->views); v ++) {
        box_render_view_t *view = ecs_vec_get_t(&p->views, box_render_view_t, v);
        box_render_batch_t *out = NULL;
        uint32_t offset = 0;
        box_draws_collect(d, view);
        int32_t count = ecs_vec_count(&d->sorted);
        box_draw_sorted_t *sorted = ecs_vec_first(&d->sorted);
        if (count > 1) {
            qsort(sorted, (size_t)count, sizeof(box_draw_sorted_t), box_draws_sorted_cmp);
        }

        uint32_t *slots = box_render_packet_reserve(p,
            (uint32_t)count * (uint32_t)sizeof(uint32_t), &offset);
        for (i = 0; i < count; i ++) {
            slots[i] = box_draws_batch(d, sorted[i].batch)->first + (uint32_t)sorted[i].slot;
        }

        for (i = 0; i < count; i ++) {
            box_draw_batch_t *b = box_draws_batch(d, sorted[i].batch);
            float screen[4];
            bool screened = box_draws_screen_bounds(d, b, view, sorted[i].slot, screen);
            if (out && sorted[i].batch == sorted[i - 1].batch &&
                sorted[i].atmosphere == sorted[i - 1].atmosphere &&
                out->instance_count < BOX_DRAWS_BLENDED_RUN)
            {
                out->instance_count ++;
                out->screened = out->screened && screened;
                if (out->screened) {
                    out->screen[0] = glm_min(out->screen[0], screen[0]);
                    out->screen[1] = glm_min(out->screen[1], screen[1]);
                    out->screen[2] = glm_max(out->screen[2], screen[2]);
                    out->screen[3] = glm_max(out->screen[3], screen[3]);
                }

                continue;
            }

            out = box_render_packet_batch(p);
            out->view = v;
            if (b->record_frame != p->frame) {
                b->record_frame = p->frame;
                b->record = ecs_vec_count(&p->batches) - 1;
            }

            box_draws_batch_record(d, b, out);
            out->atmosphere = sorted[i].atmosphere;
            box_draws_batch_binding(p, d, b, out);
            box_render_packet_batch_use(p, out);
            box_draws_batch_page(d, b, out);
            out->first_instance = 0;
            out->listed = true;
            out->slots = offset + (uint32_t)i * (uint32_t)sizeof(uint32_t);
            out->instance_count = 1;
            out->screened = screened;
            if (screened) {
                ecs_os_memcpy_n(out->screen, screen, float, 4);
            }
        }
    }
}

/** Write the changed slots of a stream of a batch into the scatter segment of its stream.
 *
 * @param d The state
 * @param b The batch
 * @param stream The stream
 * @param data Start of the change buffer upload
 */
static void box_draws_scatter(
    box_render_draws_t *d,
    box_draw_batch_t *b,
    int32_t stream,
    uint8_t *data)
{
    box_draw_store_t *store = box_draws_batch_store(d, b);
    box_draw_page_t *pg = box_draws_store_page(store, b->page);
    const ecs_vec_t *changed = &b->changed[stream];
    const uint8_t *src = ecs_vec_first(&b->streams[stream]);
    uint32_t stride = store->layout.stride[stream];
    uint32_t size = box_draws_entry_size(store, stream);
    uint8_t *entry = data + pg->offset[stream] + BOX_DRAWS_HEADER + pg->written[stream] * size;
    int32_t i, count = ecs_vec_count(changed), slots = ecs_vec_count(&b->entities);
    for (i = 0; i < count; i ++) {
        int32_t slot = *ecs_vec_get_t(changed, int32_t, i);
        uint32_t index = b->first + (uint32_t)slot;
        if (slot >= slots) {
            continue;
        }

        ecs_os_memcpy(entry, &index, ECS_SIZEOF(uint32_t));
        ecs_os_memcpy(entry + sizeof(uint32_t), src + (size_t)slot * stride, (ecs_size_t)stride);
        entry += size;
        pg->written[stream] ++;
    }

    ecs_vec_clear(&b->changed[stream]);
}

/** Upload the change buffer with the segment of every page and stream with changes and add one
 * scatter per page and stream, holding the changed slots of that stream of each page batch.
 *
 * @param p The packet
 * @param d The state
 * @param total Bytes of all segments
 */
static void box_draws_send_changes(
    box_render_packet_t *p,
    box_render_draws_t *d,
    uint64_t total)
{
    uint32_t offset = 0;
    int32_t i, s, st, pages, count = ecs_vec_count(&d->batches);
    if (total > d->changes_size) {
        uint64_t size = d->changes_size ? d->changes_size : BOX_DRAWS_MIN_CHANGES;
        while (size < total) {
            size *= 2;
        }

        if (size > BOX_DRAWS_MAX_CHANGES) {
            size = BOX_DRAWS_MAX_CHANGES;
        }

        box_render_buffer_desc_t *desc = box_render_packet_resource(p, BOX_RENDER_BUFFER,
            BOX_RENDER_CREATE, BOX_RENDER_BUFFER_CHANGES, sizeof(box_render_buffer_desc_t));
        desc->size = size;
        desc->usage = BOX_RENDER_BUFFER_STORAGE;
        d->changes_size = (uint32_t)size;
    }

    uint8_t *data = box_render_packet_upload(p, BOX_RENDER_BUFFER_CHANGES, 0, (uint32_t)total);
    for (st = 0; st < BOX_DRAWS_STORES; st ++) {
        box_draw_store_t *store = &d->stores[st];
        pages = ecs_vec_count(&store->pages);
        for (i = 0; i < pages; i ++) {
            box_draw_page_t *pg = box_draws_store_page(store, i);
            for (s = 0; s < store->layout.streams; s ++) {
                uint64_t size = box_draws_segment_size(store, s, pg->entries[s]);
                pg->offset[s] = offset;
                pg->written[s] = 0;
                offset += (uint32_t)size;
                box_draws_count_bytes(d, s, (int64_t)size);
            }
        }
    }

    for (i = 0; i < count; i ++) {
        box_draw_batch_t *b = box_draws_batch(d, i);
        for (s = 0; b->alive && b->ready && s < BOX_DRAWS_STREAMS; s ++) {
            if (ecs_vec_count(&b->changed[s])) {
                box_draws_scatter(d, b, s, data);
            }
        }
    }

    for (st = 0; st < BOX_DRAWS_STORES; st ++) {
        box_draw_store_t *store = &d->stores[st];
        pages = ecs_vec_count(&store->pages);
        for (i = 0; i < pages; i ++) {
            box_draw_page_t *pg = box_draws_store_page(store, i);
            for (s = 0; s < store->layout.streams; s ++) {
                uint32_t *header = (uint32_t*)(data + pg->offset[s]);
                if (!pg->entries[s]) {
                    continue;
                }

                header[0] = pg->written[s];
                header[1] = store->layout.stride[s] / (uint32_t)sizeof(uint32_t);
                header[2] = 0;
                header[3] = 0;
                pg->entries[s] = 0;
                if (pg->written[s]) {
                    box_render_scatter_t *sc = box_render_packet_scatter(p);
                    sc->buffer = box_draws_store_handle(store, i, s);
                    sc->changes = BOX_RENDER_BUFFER_CHANGES;
                    sc->offset = pg->offset[s];
                    sc->size = BOX_DRAWS_HEADER + pg->written[s] * box_draws_entry_size(store, s);
                    sc->count = pg->written[s];
                    d->stats.scattered += (int32_t)pg->written[s];
                    d->stats.scatters ++;
                }
            }
        }
    }
}

/** Get the step between the rows of an optional field, 0 when its value is inherited.
 *
 * @param it The query result
 * @param ptr The field
 * @param size Size of an element
 * @param index The field index
 * @return The step in bytes
 */
static ecs_size_t box_draws_stride(
    const ecs_iter_t *it,
    const void *ptr,
    ecs_size_t size,
    int8_t index)
{
    return ptr && ecs_field_is_self(it, index) ? size : 0;
}

/** Get the value of an optional field for a row.
 *
 * @param ptr The field
 * @param stride Step between rows
 * @param row The row
 * @return The value, NULL when the field is not set
 */
static const void* box_draws_at(
    const void *ptr,
    ecs_size_t stride,
    int32_t row)
{
    return ptr ? ECS_OFFSET(ptr, stride * row) : NULL;
}

/** Write the shading of the dynamic material shapes of a query result into their instances.
 *
 * A mesh shape writes the slot of its material, its tint and its alpha, and packs the slot it
 * owns again; a shape that renders with the slot of its prefab leaves the slot as it is. A 2D
 * shape writes its whole material.
 *
 * A shape whose resolved blend mode or alpha test no longer matches its batch is queued to
 * move, unless it is transmissive, which ignores both.
 *
 * @param it The query result
 * @param d The state
 * @param walk Whether the opacity and tint of ancestors are read every frame
 */
static void box_draws_fill_material(
    ecs_iter_t *it,
    box_render_draws_t *d,
    bool walk)
{
    const DrawSlot *slots = ecs_field(it, DrawSlot, 1);
    const void *colors = ecs_field(it, Rgb, 3);
    const void *opacities = ecs_field(it, Opacity, 4);
    const void *pbrs = ecs_field(it, PbrMaterial, 5);
    const void *emissives = ecs_field(it, Emissive, 6);
    const void *modes = ecs_field(it, BlendMode, 7);
    const void *uvs = ecs_field(it, TextureTransform, 8);
    const Shape2D *shapes2d = ecs_field(it, Shape2D, 11);
    const void *cutoffs = ecs_field(it, AlphaCutoff, 12);
    const void *reveals = ecs_field(it, VertexReveal, 13);
    const Tint *tints = ecs_table_get_id(it->world, it->table, ecs_id(Tint), it->offset);
    const BoxShadowSlot *shadows = shapes2d ? box_draws_box_shadows(it) : NULL;
    ecs_size_t color_step = box_draws_stride(it, colors, ECS_SIZEOF(Rgb), 3);
    ecs_size_t opacity_step = box_draws_stride(it, opacities, ECS_SIZEOF(Opacity), 4);
    ecs_size_t pbr_step = box_draws_stride(it, pbrs, ECS_SIZEOF(PbrMaterial), 5);
    ecs_size_t emissive_step = box_draws_stride(it, emissives, ECS_SIZEOF(Emissive), 6);
    ecs_size_t mode_step = box_draws_stride(it, modes, ECS_SIZEOF(BlendMode), 7);
    ecs_size_t uv_step = box_draws_stride(it, uvs, ECS_SIZEOF(TextureTransform), 8);
    ecs_size_t cutoff_step = box_draws_stride(it, cutoffs, ECS_SIZEOF(AlphaCutoff), 12);
    ecs_size_t reveal_step = box_draws_stride(it, reveals, ECS_SIZEOF(VertexReveal), 13);
    box_draw_tint_t inherited;
    int32_t i;
    for (i = 0; i < it->count; i ++) {
        if (slots[i].batch < 0) {
            continue;
        }

        box_draw_batch_t *b = box_draws_batch(d, slots[i].batch);
        if (!b->key.dynamic_material || slots[i].slot >= ecs_vec_count(&b->entities)) {
            continue;
        }

        box_draw_material_t material = {
            .color = box_draws_at(colors, color_step, i),
            .opacity = box_draws_at(opacities, opacity_step, i),
            .cutoff = box_draws_at(cutoffs, cutoff_step, i),
            .pbr = box_draws_at(pbrs, pbr_step, i),
            .emissive = box_draws_at(emissives, emissive_step, i),
            .uv = box_draws_at(uvs, uv_step, i),
            .shape2d = shapes2d ? &shapes2d[i] : NULL,
            .tint = tints ? &tints[i] : NULL,
            .inherited = slots[i].tinted ? &slots[i].tint : NULL,
            .fade = slots[i].fade,
            .clip = shapes2d ? slots[i].clip : 0,
            .slice = shapes2d ? slots[i].slice : 0,
            .rank = shapes2d ? slots[i].rank : 0,
            .plane = shapes2d ? slots[i].plane : 0
        };
        if (walk) {
            material.fade = box_draws_fade(it->world, it->entities[i], &inherited);
            material.inherited = &inherited;
        }

        float alpha;
        if (box_draws_is_2d(b)) {
            box_render_shading_t *out = box_draws_slot_shading(b, slots[i].slot);
            box_draws_material(out, &material);
            alpha = box_draws_alpha(&material);
            if (shadows) {
                box_draws_box_shadow_write(it->world, d, it->entities[i], &shadows[i],
                    &slots[i], NULL, &material, BOX_DRAW_SHADING);
            }
        } else {
            uint32_t id = box_draws_material_id(it->world, d, it->entities[i], true, true);
            box_render_mesh_shading_t *out = box_draws_slot_mesh_shading(b, slots[i].slot);
            box_render_mesh_shading_t was = *out;
            box_draws_mesh_shading(out, box_draws_planet_material(id, b->key.planet),
                &material);
            alpha = box_draws_alpha(&material);
            if (b->key.cutout && (was.material != out->material || was.alpha != out->alpha)) {
                box_draws_shadow_slot(it->world, d, b, slots[i].slot, 0);
            }
        }

        bool mesh = !box_draws_is_2d(b);
        const ShapeMesh *shape = mesh ? ecs_get(it->world, it->entities[i], ShapeMesh) : NULL;
        bool test = box_draws_scene_cutout(material.cutoff,
            box_draws_at(reveals, reveal_step, i), material.shape2d,
            mesh ? BOX_RENDER_FEATURE_ALPHA_CUTOUT : b->key.features);
        bool cutout = (shape && shape->cuts) || test;
        bool clip_only = cutout && !test;
        uint8_t blend = box_draws_scene_blend(box_draws_at(modes, mode_step, i), alpha, cutout,
            material.shape2d, mesh ? BOX_RENDER_FEATURE_BLEND_MODES : b->key.features);
        uint8_t was_blend = mesh ? b->key.request_blend : b->key.blend;
        bool was_cutout = mesh ? b->key.request_cutout : b->key.cutout;
        if (!b->key.transmissive && (blend != was_blend || cutout != was_cutout ||
            clip_only != b->key.clip_only))
        {
            box_draws_mark(it->world, d, it->entities[i], BOX_DRAW_ALL | BOX_DRAW_KEY);
        }
    }
}

/** Write the transforms of the dynamic shapes of a query result into their instances.
 *
 * @param it The query result
 * @param d The state
 */
static void box_draws_fill_transform(
    ecs_iter_t *it,
    box_render_draws_t *d)
{
    const ShapeMesh *shapes = ecs_field(it, ShapeMesh, 0);
    const DrawSlot *slots = ecs_field(it, DrawSlot, 1);
    const WorldTransform *transforms = ecs_field(it, WorldTransform, 2);
    bool spread = box_transform_spread(it->world, it->table);
    const BoxShadowSlot *shadows = box_draws_box_shadows(it);
    int32_t i;
    for (i = 0; i < it->count; i ++) {
        if (slots[i].batch < 0) {
            continue;
        }

        box_draw_batch_t *b = box_draws_batch(d, slots[i].batch);
        if (!b->key.dynamic_transform || b->unseen ||
            slots[i].slot >= ecs_vec_count(&b->entities))
        {
            continue;
        }

        WorldTransform buf;
        const WorldTransform *t = spread
            ? box_transform_spread_world(it->world, it->entities[i], &buf)
            : &transforms[i];
        box_render_transform_t *out = box_draws_slot_transform(b, slots[i].slot);
        box_render_transform_t was = *out;
        box_draws_transform(out, t, &shapes[i]);
        if (b->key.frame) {
            box_draws_frame_record(it->world, d, box_draws_slot_frame_src(b, slots[i].slot),
                box_draws_slot_frame(b, slots[i].slot), out);
        }

        if (shadows) {
            box_draws_box_shadow_write(it->world, d, it->entities[i], &shadows[i], &slots[i],
                t, NULL, BOX_DRAW_TRANSFORM);
        }

        if (!box_draws_is_2d(b) && box_draws_shadow_records(d, b) &&
            ecs_os_memcmp_t(&was, out, box_render_transform_t))
        {
            const box_render_surface_t *surface = box_draws_slot_surface(b, slots[i].slot);
            box_draws_shadow_region(it->world, d, b, &was, surface, -1);
            box_draws_shadow_region(it->world, d, b, out, surface, 1);
        }
    }
}

/** Write the streams of every dynamic shape that upload every frame: the transforms of the
 * DynamicTransform shapes and the shading of the DynamicMaterial shapes. A DynamicMaterial
 * shape without DynamicTransform keeps its static transform.
 *
 * The DynamicMaterial shapes without DynamicTransform are only looked for while a batch holds
 * one, as their query visits every table of shapes.
 *
 * @param world The world
 * @param d The state
 * @param materials Whether a batch of DynamicMaterial shapes is alive
 */
static void box_draws_dynamic(
    ecs_world_t *world,
    box_render_draws_t *d,
    bool materials)
{
    ecs_id_t spread = ecs_pair(EcsIsA, DynamicTransformSpread);
    ecs_iter_t it = ecs_query_iter(world, d->dynamic_transform);
    while (ecs_query_next(&it)) {
        if (!box_draws_mover_table(world, it.table, ecs_field_is_set(&it, 11), spread)) {
            box_draws_fill_transform(&it, d);
        }

        if (ecs_field_is_set(&it, 10)) {
            box_draws_fill_material(&it, d, !ecs_field_is_self(&it, 10));
        }
    }

    if (!materials) {
        goto done;
    }

    it = ecs_query_iter(world, d->dynamic_material);
    while (ecs_query_next(&it)) {
        if (!box_transform_dynamic(world, it.table)) {
            box_draws_fill_material(&it, d, !ecs_field_is_self(&it, 9));
        }
    }

done:
    return;
}

void box_draws_send(
    ecs_world_t *world,
    box_render_draws_t *d,
    box_render_packet_t *p)
{
    box_mesh_cache_t *cache = box_mesh_cache_of(world);
    int32_t i, count = ecs_vec_count(&d->batches);
    uint64_t changes = 0, copies = 0;
    bool views = ecs_vec_count(&p->views) != 0, bounds = false, materials = false;
    int32_t levels = box_draws_lod_levels(p);
    d->textures = box_textures_get(world);
    d->world = world;
    d->stats.batches = 0;
    d->stats.box_shadows = d->box_shadows;
    d->stats.instances = 0;
    d->stats.dynamic = 0;
    d->stats.impostors = 0;
    d->stats.impostor_batches = 0;
    d->stats.scatters = 0;
    d->stats.recorded = 0;
    uint64_t globals[5] = { 0, 0, 0, box_render_texture_targets_serial(world),
        d->textures ? d->textures->bind_serial : 0 };
    ecs_os_memcpy_n(globals, d->origin, double, 3);
    d->record_globals = box_hash_bytes(BOX_HASH_SEED, globals, ECS_SIZEOF(globals));
    ecs_map_iter_t costs = ecs_map_iter(&d->lod_indices);
    while (ecs_map_next(&costs)) {
        ecs_map_value(&costs) = 0;
    }

    for (i = 0; i < count; i ++) {
        box_draw_batch_t *b = box_draws_batch(d, i);
        if (b->alive && !ecs_vec_count(&b->entities)) {
            box_draws_batch_free(d, p, i);
        }

        if (!b->alive) {
            continue;
        }

        d->stats.batches ++;
        if (!levels && views && ecs_vec_count(&b->entities) < BOX_LOD_BATCH_MIN) {
            box_draws_lod_collect(d, cache, b);
        }

        materials |= b->key.dynamic_material;
        if (b->key.dynamic_transform || b->key.dynamic_material || b->key.mover) {
            d->stats.dynamic += ecs_vec_count(&b->entities);
        } else {
            d->stats.instances += ecs_vec_count(&b->entities);
        }

        if (b->key.impostor) {
            d->stats.impostor_batches ++;
            d->stats.impostors += ecs_vec_count(&b->entities);
        }
    }

    box_draws_meshes_release(p, d, cache);
    box_draws_movers_send(world, d, p);
    if (!views) {
        goto done;
    }

    for (i = 0; i < ecs_vec_count(&p->views); i ++) {
        bounds |= ecs_vec_get_t(&p->views, box_render_view_t, i)->cull.bounds;
    }

    box_draws_dynamic(world, d, materials);
    box_draws_live_frames(world, d);
    box_draws_materials_send(world, d, p);
    box_draws_shadow_materials(world, d);
    ecs_vec_clear(&d->blended);
    for (i = 0; i < count; i ++) {
        box_draw_batch_t *b = box_draws_batch(d, i);
        b->ready = b->alive && box_draws_mesh_send(p, d, cache, b->key.mesh);
        box_draws_lods(p, d, cache, b, levels);
        if (b->ready) {
            box_draws_reserve(p, d, b);
        }

        uint32_t texture = box_draws_shadow_texture(d, b);
        if (b->ready && (!b->was_ready || texture != b->shadow_texture)) {
            box_draws_shadow_batch(world, d, b);
        }

        b->was_ready = b->ready;
        b->shadow_texture = texture;
    }

    box_draws_pages(p, d);
    box_draws_shadow_movers(world, d);
    box_draws_wind(world, d, p, cache);
    box_render_redraw_scope_t scope = box_render_redraw_push(p, BOX_RENDER_REDRAW_NONE, 0);
    for (i = 0; i < count; i ++) {
        box_draw_batch_t *b = box_draws_batch(d, i);
        if (b->ready && b->bounds_dirty) {
            box_draws_bounds(b, cache);
        }

        if (b->ready) {
            box_draws_batch_local(b, cache);
            box_draws_world_bounds(d, b, cache, bounds);
            box_draws_send_batch(p, d, b, &changes, &copies);
        }

        if (b->ready && b->key.blend != Opaque &&
            b->key.pipeline != BOX_RENDER_SHADER_SHAPE2D)
        {
            *ecs_vec_append_t(NULL, &d->blended, int32_t) = i;
        }
    }

    box_draws_send_ordered(p, d);
    if (ecs_vec_count(&d->blended)) {
        box_draws_send_blended(p, d);
    }

    if (changes) {
        box_draws_send_changes(p, d, changes);
    }

    box_render_redraw_pop(p, scope);

    box_draws_composes(p, d);
    box_draws_edges_send(p, d, cache);

done:
    d->stats.pages = 0;
    d->stats.page_slots = 0;
    int64_t bytes[BOX_DRAWS_STREAMS] = {0};
    for (i = 0; i < BOX_DRAWS_STORES; i ++) {
        d->stats.pages += d->stores[i].alive;
        box_draws_store_memory(&d->stores[i], &d->stats.page_slots, bytes);
    }

    d->stats.page_transform_bytes = bytes[BOX_RENDER_STREAM_TRANSFORM];
    d->stats.page_shading_bytes = bytes[BOX_RENDER_STREAM_SHADING];
    d->stats.page_surface_bytes = bytes[BOX_RENDER_STREAM_SURFACE];
    d->stats.page_frame_bytes = bytes[BOX_RENDER_STREAM_FRAME];
    d->stats.page_bytes = 0;
    for (i = 0; i < BOX_DRAWS_STREAMS; i ++) {
        d->stats.page_bytes += bytes[i];
    }

    d->stats.materials = d->materials.alive;

    return;
}

void box_draws_batches_fini(
    box_render_draws_t *d)
{
    int32_t i, s;
    for (i = 0; i < ecs_vec_count(&d->batches); i ++) {
        box_draw_batch_t *b = box_draws_batch(d, i);
        const box_draw_layout_t *layout = &box_draws_batch_store(d, b)->layout;
        ecs_vec_fini_t(NULL, &b->entities, ecs_entity_t);
        ecs_vec_fini_t(NULL, &b->placed, int32_t);
        ecs_vec_fini_t(NULL, &b->glyphs, int32_t);
        ecs_vec_fini_t(NULL, &b->frame_srcs, box_draw_frame_src_t);
        ecs_vec_fini_t(NULL, &b->groups, box_draw_group_t);
        ecs_vec_fini_t(NULL, &b->nearest, uint32_t);
        for (s = 0; s < BOX_DRAWS_STREAMS; s ++) {
            ecs_vec_fini(NULL, &b->streams[s], (ecs_size_t)layout->stride[s]);
            ecs_vec_fini_t(NULL, &b->changed[s], int32_t);
        }
    }

    ecs_vec_fini_t(NULL, &d->batches, box_draw_batch_t);
    ecs_vec_fini_t(NULL, &d->free_batches, int32_t);
    for (i = 0; i < BOX_DRAWS_STORES; i ++) {
        box_draws_store_fini(&d->stores[i]);
    }

    ecs_map_fini(&d->lookup);
}
