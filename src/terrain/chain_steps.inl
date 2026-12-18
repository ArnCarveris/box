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
