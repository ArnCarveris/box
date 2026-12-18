static int32_t box_rounded_lod_segments(
    int32_t segments,
    int32_t level)
{
    if (segments > 2 && level && box_shape_lod_even(segments, level - 1) <= 2) {
        return 0;
    }

    return box_shape_lod_even(segments, level);
}

static float box_rounded_lod_limit(
    const box_shape_key_t *key)
{
    float radius = key->f[3];
    if (key->i[1] == BOX_BEVEL_PER_EDGE) {
        const box_bevel_key_t *k = (const box_bevel_key_t*)key;
        for (int32_t i = 0; i < BOX_BEVEL_EDGES; i ++) {
            radius = glm_max(radius, k->radii[i]);
        }
    }

    int32_t steps = (key->i[0] + 1) / 2;
    float diameter = sqrtf(key->f[0] * key->f[0] + key->f[1] * key->f[1] + key->f[2] * key->f[2]);

    return steps > 1 && radius > 0 ? 0.5f * diameter * steps / radius : 0;
}
