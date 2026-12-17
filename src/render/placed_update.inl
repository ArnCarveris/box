static uint64_t box_draws_placed_id(
    const uint32_t *r)
{
    return (uint64_t)r[BOX_PCG_REC_ID] | ((uint64_t)r[BOX_PCG_REC_ID + 1] << 32);
}

static void box_draws_placed_move(
    ecs_world_t *world,
    box_render_draws_t *d,
    int32_t handle,
    const box_draw_placed_part_t *part,
    const WorldTransform *root,
    const WorldTransform *local)
{
    if (handle < 0) {
        return;
    }

    DrawSlot *s = ecs_vec_get_t(&d->placed_slots, DrawSlot, handle);
    box_draw_batch_t *b = box_draws_batch(d, s->batch);
    box_render_transform_t *out = box_draws_slot_transform(b, s->slot);
    box_render_transform_t old = *out;
    WorldTransform transform;
    if (local) {
        box_transform_mul(root, local, &transform);
        root = &transform;
    }

    box_draws_transform(out, root, &part->shape);
    if (ecs_os_memcmp_t(&old, out, box_render_transform_t)) {
        if (box_draws_shadow_records(d, b)) {
            box_draws_shadow_region(world, d, b, &old, NULL, -1);
            box_draws_shadow_region(world, d, b, out, NULL, 1);
        }

        box_draws_slot_changed(b, s->slot, BOX_DRAW_TRANSFORM);
    }
}
