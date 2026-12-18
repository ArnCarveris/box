static float box_draws_lod_radius(
    const box_draw_batch_t *b,
    const box_mesh_t *mesh,
    int32_t count)
{
    if (count >= BOX_LOD_BATCH_MIN || b->key.mover || !count ||
        ecs_vec_count(&b->streams[BOX_RENDER_STREAM_TRANSFORM]) != count)
    {
        return 0;
    }

    const box_render_transform_t *t = ecs_vec_first(&b->streams[BOX_RENDER_STREAM_TRANSFORM]);
    float smallest = FLT_MAX, largest = 0.0f;
    for (int32_t i = 0; i < count; i ++) {
        float scale = 0.0f;
        for (int32_t j = 0; j < 3; j ++) {
            float x = t[i].rows[0][j], y = t[i].rows[1][j], z = t[i].rows[2][j];
            scale = glm_max(scale, x * x + y * y + z * z);
        }

        smallest = glm_min(smallest, scale);
        largest = glm_max(largest, scale);
    }

    if (largest > smallest * 1.0001f) {
        return 0;
    }

    vec3 extent;
    glm_vec3_sub(ECS_CONST_CAST(float*, mesh->max), ECS_CONST_CAST(float*, mesh->min), extent);
    return 0.5f * sqrtf(glm_vec3_norm2(extent) * largest);
}
