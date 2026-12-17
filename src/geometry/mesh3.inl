static bool box_mesh3_has_lod(
    const void *value)
{
    const Mesh3 *m = value;
    return ecs_vec_count(&m->vertices) >= 4 && ecs_vec_count(&m->indices) >= 12 &&
        !ecs_vec_count(&m->normals) && !ecs_vec_count(&m->uvs) && !ecs_vec_count(&m->colors) &&
        !ecs_vec_count(&m->data0) && !ecs_vec_count(&m->data1) &&
        !ecs_vec_count(&m->data2) && !ecs_vec_count(&m->data3);
}

static void box_mesh3_copy(
    void *dst,
    const void *src)
{
    const Mesh3 *from = src;
    Mesh3 *to = dst;
    *to = (Mesh3){
        .vertices = ecs_vec_copy_t(NULL, &from->vertices, vec3),
        .indices = ecs_vec_copy_t(NULL, &from->indices, uint32_t)
    };
}

static void box_mesh3_fini(
    void *value)
{
    Mesh3 *m = value;
    ecs_vec_fini_t(NULL, &m->vertices, vec3);
    ecs_vec_fini_t(NULL, &m->indices, uint32_t);
}

static void box_mesh3_register(
    ecs_world_t *world)
{
    box_shape_register(world, &(box_shape_desc_t){
        .component = ecs_id(Mesh3), .key = box_key_mesh3, .generate = box_gen_mesh3,
        .lod = true, .lod_pixels = 64.0f
    });
    box_shape_t *shape = box_mesh_cache_shape(box_mesh_cache_of(world), ecs_id(Mesh3));
    shape->has_lod = box_mesh3_has_lod;
    shape->value_copy = box_mesh3_copy;
    shape->value_fini = box_mesh3_fini;
}
