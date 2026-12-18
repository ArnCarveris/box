static void box_terrain_path_windows(box_terrain_modifiers_t *mods, int32_t first,
    double margin, double falloff)
{
    int32_t end = ecs_vec_count(&mods->dirty) / 4;
    if (first < end) {
        *ecs_vec_append_t(NULL, &mods->path_regions, box_terrain_path_region_t) =
            (box_terrain_path_region_t){ .first = first, .end = end,
                .margin = margin, .falloff = falloff };
    }
}

static void box_terrain_path_outline(box_terrain_modifiers_t *mods,
    const TexAreaDistance *path, double grow, double falloff)
{
    const vec2 *points = ecs_vec_first(&path->points);
    int32_t first = ecs_vec_count(&mods->dirty) / 4;
    double reach = path->range + 0.5 * path->width;
    for (int32_t i = 1; i < ecs_vec_count(&path->points); i ++) {
        box_terrain_segment_edit(&mods->dirty, points[i - 1], points[i],
            path->x, path->z, reach);
    }
    box_terrain_path_windows(mods, first, path->range - grow, falloff);
}

static bool box_terrain_same_outline(const TexAreaDistance *a, const TexAreaDistance *b)
{
    int32_t count = ecs_vec_count(&a->points);
    return a->x == b->x && a->z == b->z && a->width == b->width && a->range == b->range &&
        count == ecs_vec_count(&b->points) && !ecs_os_memcmp(ecs_vec_first(&a->points),
            ecs_vec_first(&b->points), count * ECS_SIZEOF(vec2));
}
