static bool box_gpu_palette_same(const box_gpu_blend_array_t *a, uint32_t i,
    const box_gpu_blend_array_t *b, uint32_t j)
{
    return a->key.sources[i] == b->key.sources[j] &&
        a->key.heights[i] == b->key.heights[j] &&
        a->serials[i] == b->serials[j] &&
        a->height_serials[i] == b->height_serials[j] &&
        ((a->key.flat >> i) & 1u) == ((b->key.flat >> j) & 1u);
}

static uint64_t box_gpu_palette_reuse(box_gpu_t *gpu, WGPUCommandEncoder encoder,
    const box_gpu_blend_array_t *a, uint32_t width, uint32_t height, uint32_t mips,
    bool packed, uint64_t dirty)
{
    box_gpu_blend_array_t *const *arrays = ecs_vec_first(&gpu->blends->arrays);
    if (a->key.count < 64) {
        dirty &= (1ull << a->key.count) - 1u;
    }
    for (int32_t k = ecs_vec_count(&gpu->blends->arrays) - 1; k >= 0 && dirty; k --) {
        const box_gpu_blend_array_t *b = arrays[k];
        if (a == b || !b->texture || !b->key.palette || b->key.map != a->key.map ||
            b->key.codec != a->key.codec || wgpuTextureGetWidth(b->texture) != width ||
            wgpuTextureGetHeight(b->texture) != height)
        {
            continue;
        }
        uint32_t end = a->key.count < b->key.count ? a->key.count : b->key.count;
        for (uint32_t s = 0; s < end;) {
            uint32_t begin = s;
            while (s < end && ((dirty >> s) & 1u) && box_gpu_palette_same(a, s, b, s)) {
                dirty &= ~(1ull << s);
                s ++;
            }
            if (begin == s) {
                s ++;
                continue;
            }
            for (uint32_t level = 0; level < mips; level ++) {
                uint32_t w = width >> level, h = height >> level;
                w = w ? w : 1u;
                h = h ? h : 1u;
                if (packed) {
                    w = (w + 3u) & ~3u;
                    h = (h + 3u) & ~3u;
                }
                WGPUTexelCopyTextureInfo from = { .texture = b->texture, .mipLevel = level,
                    .origin = {0, 0, begin}, .aspect = WGPUTextureAspect_All };
                WGPUTexelCopyTextureInfo to = from;
                to.texture = a->texture;
                box_gpu_encoder_copy_texture(encoder, &from, &to, &(WGPUExtent3D){w, h, s - begin});
            }
        }
    }
    return dirty;
}
