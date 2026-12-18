static bool box_round_distance_lod(
    const box_shape_key_t *key)
{
    return key->i[1] != 0;
}

static float box_icosphere_lod_limit(
    const box_shape_key_t *key)
{
    if (!key->i[0]) {
        return 0;
    }

    return key->i[1] ? 16.0f : 6.0f * (float)(1 << (key->i[0] - 1));
}
