static ecs_vec_t box_draws_placed_parts_hash(
    ecs_world_t *world,
    box_render_draws_t *d,
    box_draw_placed_tile_t *t,
    const box_pcg_visual_t *v)
{
    box_draws_placed_source(world, d, v->area);
    ecs_entity_t area = v->area;
    while (area && !ecs_has(world, area, Tint) && !ecs_has(world, area, Opacity)) {
        area = ecs_get_parent(world, area);
    }

    t->tint_area = area;
    ecs_vec_t result;
    ecs_vec_init_t(NULL, &result, uint64_t, v->item_count);
    int32_t i, k;
    for (i = 0; i < v->item_count; i ++) {
        const box_pcg_look_t *l = &v->items[i];
        uint64_t hash = BOX_HASH_SEED;
        for (k = 0; k < l->parts; k ++) {
            uint64_t h = box_draws_placed_part(world, d, v->parts[l->part + k].entity, area,
                l->impostor)->hash;
            hash = box_hash_bytes(hash, &h, ECS_SIZEOF(uint64_t));
        }

        if (l->parts && l->impostor) {
            uint64_t h = box_draws_placed_part(world, d, 0, v->area, l->impostor)->hash;
            hash = box_hash_bytes(hash, &h, ECS_SIZEOF(uint64_t));
        }

        *ecs_vec_append_t(NULL, &result, uint64_t) = hash;
    }

    return result;
}

static uint64_t box_draws_placed_id(
    const uint32_t *r)
{
    return (uint64_t)r[BOX_PCG_REC_ID] | ((uint64_t)r[BOX_PCG_REC_ID + 1] << 32);
}

static void box_draws_placed_fit(
    ecs_world_t *world,
    box_render_draws_t *d,
    DrawSlot *s,
    box_render_mesh_shading_t *shading,
    const box_draw_placed_part_t *part,
    ecs_entity_t entity,
    const WorldTransform *transform)
{
    TextureFit fit = {0};
    box_draw_material_t material;
    box_render_material_t record = {0};
    if (!box_draws_texture_fit(world, entity, transform, &fit)) {
        return;
    }

    box_draws_material_of(world, entity, d->materials.epoch, &material);
    material.fit = &fit;
    box_draws_material_pack(&record, &material);
    uint32_t old = s->fitted ? shading->material & BOX_RENDER_MESH_MATERIAL_MASK : UINT32_MAX;
    uint32_t id = box_draws_material_shared(d, 0, old, &record);
    if (id >= BOX_RENDER_MATERIALS_MAX) {
        box_materials_drop(&d->materials, id);
        shading->material = part->shading.material;
        s->fitted = false;
        return;
    }

    s->fitted = true;
    shading->material = box_draws_planet_material(id, part->key.planet);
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

        uint8_t changed = BOX_DRAW_TRANSFORM;
        if (part->fitted) {
            box_render_mesh_shading_t *shading = box_draws_slot_mesh_shading(b, s->slot);
            uint32_t prior = shading->material;
            ecs_entity_t entity = *ecs_vec_get_t(&b->entities, ecs_entity_t, s->slot);
            box_draws_placed_fit(world, d, s, shading, part, entity, root);
            if (shading->material != prior) {
                changed |= BOX_DRAW_SHADING;
            }
        }

        box_draws_slot_changed(b, s->slot, changed);
    }
}
