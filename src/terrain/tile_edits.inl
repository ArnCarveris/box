static bool box_terrain_finish_tiles(ecs_world_t *world, box_terrain_tiles_t *tiles,
    const double local[3], const TerrainPalette *palette, bool edited, bool shaped,
    bool restyle, bool refocus, bool moved)
{
    bool changed = false;
    box_terrain_tile_t **list = ecs_vec_first(&tiles->set.list);
    int32_t tile_count = ecs_vec_count(&tiles->set.list);
    box_terrain_ctx_t *ctx = tiles->ctx;
    box_terrain_work_t *w = &ctx->work;
    int32_t start = tiles->edit_cursor, submitted = 0;
    int32_t minimum = (tiles->edit_backlog + 3) / 4;
    tiles->edit_backlog = 0;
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
        bool pending = t->restack_pending || t->reshape_pending;
        if (t->queued_at) {
            int32_t age = w->generation - t->queued_at;
            w->oldest = age > w->oldest ? age : w->oldest;
            if (!pending) {
                if (!w->oldest_submit || t->requested_at < w->oldest_submit) {
                    w->oldest_submit = t->requested_at;
                }
                w->latest_submit = t->requested_at > w->latest_submit ?
                    t->requested_at : w->latest_submit;
                t->queued_at = 0;
            }
        }
        w->cpu_pending += pending;
        tiles->edit_backlog += pending;
        tiles->edit_pending = tiles->edit_backlog != 0;
        if (edits != t->restacks + t->reshapes) {
            tiles->edit_cursor = index + 1;
            submitted ++;
            w->edits ++;
            double spent = (double)(ecs_os_now() - ctx->start) * 1e-6;
            submit = submitted < tiles->settings.budget &&
                (submitted < minimum || spent + spent / (double)w->edits < ctx->main_left);
        }

        t->fresh = false;
        changed |= reshaped;
        if (fresh || refocus || restyle || measured || restacked) {
            box_terrain_tile_write(world, tiles, &tiles->settings, tiles->entity, t);
        }

        uint32_t control = t->computed ? box_terrain_tile_control(world, t) : 0u;
        if (control != t->shape.control) {
            t->shape.control = control;
            tiles->version ++;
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
