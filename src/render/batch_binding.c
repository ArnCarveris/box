/**
 * @file render/batch_binding.c
 * @brief The bindings of the batches: the textures, foam and wrap a batch binds, interned into
 * one BOX_RENDER_BINDING per distinct set, which the batches holding it share.
 */

#include "draw.h"
#include "draw_batch.h"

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

/** Send the description of a binding to the backend.
 *
 * @param p The packet
 * @param handle Handle of the binding
 * @param r The binding
 */
static void box_draws_binding_send(
    box_render_packet_t *p,
    uint32_t handle,
    box_draw_binding_t *r)
{
    box_render_binding_t *desc = box_render_packet_resource(p, BOX_RENDER_BINDING,
        BOX_RENDER_CREATE, handle, (uint32_t)sizeof(box_render_binding_t));
    *desc = r->desc;
    r->sent = true;
}

/** Find the binding of a description, creating one when there is none.
 *
 * @param d The state
 * @param desc The description
 * @return Handle of the binding
 */
static uint32_t box_draws_binding_ensure(
    box_render_draws_t *d,
    const box_render_binding_t *desc)
{
    uint64_t hash = box_hash_bytes(BOX_HASH_SEED, desc, ECS_SIZEOF(box_render_binding_t));
    uint64_t *head = ecs_map_get(&d->binding_lookup, hash);
    uint32_t result = head ? (uint32_t)*head : 0;
    box_draw_binding_t *r;
    while (result) {
        r = box_draws_binding(d, result);
        if (!ecs_os_memcmp_t(&r->desc, desc, box_render_binding_t)) {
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
    r->desc = *desc;
    r->refs = 0;
    r->sent = false;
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
    box_render_binding_t desc = {0};
    const box_render_binding_t none = {0};
    box_draw_binding_t *r;
    ecs_os_memcpy_n(desc.textures, out->textures, uint32_t, BOX_RENDER_TEXTURE_SLOTS);
    desc.foam = out->water ? out->foam : 0;
    desc.wrap = out->wrap;
    if (b->binding && !ecs_os_memcmp_t(&box_draws_binding(d, b->binding)->desc, &desc,
        box_render_binding_t))
    {
        goto found;
    }

    box_draws_binding_release(p, d, b);
    if (!ecs_os_memcmp_t(&desc, &none, box_render_binding_t)) {
        goto done;
    }

    b->binding = box_draws_binding_ensure(d, &desc);
    box_draws_binding(d, b->binding)->refs ++;
found:
    r = box_draws_binding(d, b->binding);
    if (!r->sent) {
        box_draws_binding_send(p, b->binding, r);
    }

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

    uint64_t hash = box_hash_bytes(BOX_HASH_SEED, &r->desc, ECS_SIZEOF(box_render_binding_t));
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
