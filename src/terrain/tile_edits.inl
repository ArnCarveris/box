static bool box_terrain_finish_tiles(ecs_world_t *world, box_terrain_tiles_t *tiles,
    const double local[3], const TerrainPalette *palette, bool edited, bool shaped,
    bool restyle, bool refocus, bool moved)
{
    bool changed = false;
    box_terrain_tile_t **list = ecs_vec_first(&tiles->set.list);
    int32_t tile_count = ecs_vec_count(&tiles->set.list);
    int32_t start = tiles->edit_cursor, submitted = 0;
    bool submit = true;
    tiles->edit_pending = false;
    for (int32_t i = 0; i < tile_count; i ++) {
        int32_t index = (start + i) % tile_count;
        box_terrain_tile_t *t = list[index];
        bool fresh = t->fresh;
        int32_t edits = t->restacks + t->reshapes;
        bool measured = !fresh && box_terrain_measure(world, t);
        bool restacked = !fresh && box_terrain_tile_restack(world, tiles, t, palette,
            restyle, edited, submit);
        bool reshaped = !fresh && (shaped || t->reshape_pending) &&
            box_terrain_tile_rechain(world, tiles, t, submit);
        tiles->edit_pending |= t->restack_pending || t->reshape_pending;
        if (edits != t->restacks + t->reshapes) {
            tiles->edit_cursor = index + 1;
            submitted ++;
            submit = submitted < tiles->settings.budget;
        }

        t->fresh = false;
        changed |= reshaped;
        if (fresh || refocus || restyle || measured || restacked) {
            box_terrain_tile_write(world, tiles, &tiles->settings, tiles->entity, t);
        }

        if (fresh || moved) {
            box_terrain_tile_place(tiles, &tiles->settings, t, local);
        }

        changed |= measured || t->drawn != t->enabled ||
            box_terrain_tile_bits(t) != t->before;
        if (t->drawn != t->enabled) {
            t->enabled = t->drawn;
            tiles->version ++;
        }

        bool resident = t->retained && t->ready && !t->drawn;
        if (resident != t->resident) {
            t->resident = resident;
            tiles->version ++;
        }
    }

    return changed;
}
