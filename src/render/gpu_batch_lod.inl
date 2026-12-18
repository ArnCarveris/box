static int32_t box_gpu_cull_split_levels(
    const box_gpu_cull_t *c,
    const box_gpu_cull_view_t *view,
    const box_render_batch_t *batch,
    int32_t levels)
{
    bool uniform = c->lod_levels == BOX_GPU_LOD_PROJECTED &&
        batch->lod_radius > 0 && view->lod > 0;
    return uniform ? 0 : levels;
}

static int32_t box_gpu_cull_projected_level(
    const box_gpu_cull_view_t *view,
    const box_render_batch_t *batch,
    int32_t levels)
{
    float pixels = batch->lod_radius * view->lod;
    int32_t level = 0;
    while (level + 1 < levels && pixels <= batch->lod_pixels) {
        pixels *= 2;
        level ++;
    }

    return level;
}
