static void box_terrain_control_evaluate(
    const uint8_t *raw,
    uint32_t fallback,
    int32_t materials,
    box_terrain_control_t *out)
{
    int32_t n = out->cells, side = out->cell + 1, kx, kz, x, z, row = n + 2;
    box_terrain_window_geo_t g = {
        .cells = n,
        .materials = materials,
        .cell = out->cell,
        .texels = box_terrain_resolve_texels(n, out->cell),
        .origin = out->cell + 1,
        .raw = raw,
        .pins = ecs_os_calloc_n(uint8_t, (n + 3) * (n + 3)),
        .ids = ecs_os_calloc_n(uint8_t, row * row * 4)
    };
    box_terrain_resolve_pins(&g, fallback);
    for (kz = -1; kz <= n; kz ++) {
        for (kx = -1; kx <= n; kx ++) {
            box_terrain_resolve_cell(&g, kx, kz, &g.ids[((kz + 1) * row + kx + 1) * 4]);
        }
    }

    out->ids = ecs_os_malloc_n(uint8_t, n * n * 4);
    out->weights = ecs_os_malloc_n(float, n * n * side * side * 4);
    out->deficits = ecs_os_malloc_n(float, n * n);
    for (kz = 0; kz < n; kz ++) {
        for (kx = 0; kx < n; kx ++) {
            int32_t index = kz * n + kx;
            float worst = -1.0f;
            ecs_os_memcpy_n(&out->ids[index * 4], &g.ids[((kz + 1) * row + kx + 1) * 4],
                uint8_t, 4);
            for (z = 0; z < side; z ++) {
                for (x = 0; x < side; x ++) {
                    float *w = &out->weights[((size_t)index * (size_t)(side * side) +
                        (size_t)(z * side + x)) * 4];
                    float d = box_terrain_resolve_texel(&g, kx, kz, x, z, w);
                    worst = d > worst ? d : worst;
                }
            }

            out->deficits[index] = worst;
        }
    }

    ecs_os_free(g.pins);
    ecs_os_free(g.ids);
}
