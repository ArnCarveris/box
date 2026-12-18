static ecs_entity_t box_terrain_chain_node(
    box_terrain_lowering_ctx_t *l,
    ecs_entity_t type)
{
    ecs_vec_t *nodes = &l->parent->nodes;
    ecs_entity_t *slot;
    int32_t index = l->parent->used ++;
    if (index < ecs_vec_count(nodes)) {
        slot = ecs_vec_get_t(nodes, ecs_entity_t, index);
        if (ecs_is_alive(l->world, *slot)) {
            if (ecs_has_id(l->world, *slot, type)) {
                return *slot;
            }
            ecs_delete(l->world, *slot);
        }
    } else {
        slot = ecs_vec_append_t(NULL, nodes, ecs_entity_t);
    }
    *slot = ecs_new_w_pair(l->world, EcsChildOf, l->parent->container);
    return *slot;
}

static void box_terrain_chain_trim(box_terrain_lowering_ctx_t *l)
{
    ecs_vec_t *nodes = &l->parent->nodes;
    if (ecs_vec_count(nodes) == l->parent->used) {
        return;
    }

    const ecs_entity_t *ids = ecs_vec_first(nodes);
    for (int32_t i = l->parent->used; i < ecs_vec_count(nodes); i ++) {
        if (ecs_is_alive(l->world, ids[i])) {
            ecs_delete(l->world, ids[i]);
        }
    }
    ecs_vec_set_count_t(NULL, nodes, ecs_entity_t, l->parent->used);
}

static void box_terrain_chain_write(
    box_terrain_lowering_ctx_t *l,
    ecs_entity_t e)
{
    TerrainModifiersNode *node = ecs_ensure(l->world, e, TerrainModifiersNode);
    node->height = l->height;
    node->source = l->source;
    node->x = l->anchor[0];
    node->z = l->anchor[1];
    ecs_vec_set_count_t(NULL, &node->steps, box_terrain_step_word_t, ecs_vec_count(&l->steps));
    ecs_os_memcpy_n(ecs_vec_first(&node->steps), ecs_vec_first(&l->steps),
        box_terrain_step_word_t, ecs_vec_count(&l->steps));
    ecs_modified(l->world, e, TerrainModifiersNode);
    l->height = e;
    l->source = 0;
    ecs_vec_clear(&l->steps);
}

static void box_terrain_chain_grow(double rect[4], double reach)
{
    rect[0] -= reach;
    rect[1] -= reach;
    rect[2] += reach;
    rect[3] += reach;
}

static bool box_terrain_path_reaches(const box_terrain_modifier_t *m,
    const double rect[4], double spacing)
{
    const TexAreaDistance *d = &m->distance;
    if (d->kind != ShapePolyline) {
        return true;
    }

    double reach = 0.5 * d->width + box_terrain_chain_falloff(m, spacing) + m->grow + 1e-3;
    double local[] = {rect[0] - d->x, rect[1] - d->z, rect[2] - d->x, rect[3] - d->z};
    const vec2 *p = ecs_vec_first(&d->points);
    for (int32_t i = 1; i < ecs_vec_count(&d->points); i ++) {
        double line[] = {p[i - 1][0], p[i - 1][1], p[i][0], p[i][1]};
        if (box_texture_segment_near(local, line, reach)) {
            return true;
        }
    }

    return false;
}
