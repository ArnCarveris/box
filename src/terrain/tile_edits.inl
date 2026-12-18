static bool box_terrain_defer_refresh(const ecs_world_t *world, ecs_entity_t texture)
{
    const TerrainState *state = ecs_singleton_get(world, TerrainState);
    box_terrain_ctx_t *ctx = state ? state->state : NULL;
    box_terrain_tile_t *t = ctx && ctx->spread
        ? ecs_map_get_deref(&ctx->textures, box_terrain_tile_t, texture) : NULL;
    if (!t || !t->ready) {
        return false;
    }

    t->owner->dirty = true;
    t->graph_pending = true;
    t->graph_changed = true;
    return true;
}

static double box_terrain_refresh_tile(box_textures_t *registry, box_terrain_tile_t *t)
{
    ecs_entity_t textures[BOX_TERRAIN_TILE_TEXTURES];
    int32_t count = box_terrain_tile_textures(t, textures);
    double texels = 0;
    for (int32_t i = 0; i < count; i ++) {
        box_texture_t *tex = box_texture_entry(registry, textures[i]);
        if (tex && tex->graph_dirty) {
            const box_texture_graph_t *graph = tex->graph;
            if (graph) {
                double border = graph->apron * 2.0;
                texels += (graph->width + border) * (graph->height + border) *
                    fmax(1.0, graph->node_count / 8.0);
            } else {
                double size = t->owner->settings.resolution;
                texels += size * size;
            }
            box_texture_graph_list(registry, tex);
        }
    }
    t->graph_pending = false;
    return texels;
}

static double box_terrain_refresh_ms(const box_terrain_tile_t *t, double texels, bool height)
{
    int32_t resolution = t->owner->settings.resolution;
    int32_t cell = box_terrain_cell_intervals(resolution);
    int32_t cells = (resolution - 1) / cell;
    int32_t fine = box_terrain_resolve_texels(cells, cell);
    int32_t coarse = t->lean ? 0 : box_terrain_resolve_texels(cells / 2, cell);
    uint32_t samples = (uint32_t)(fine * fine + coarse * coarse);
    double units = box_terrain_units(samples, t->stack.materials);
    double controls = box_terrain_control_ms(units, t->stack.materials);
    if (height) {
        texels += samples * 2;
    }

    return .01 + controls + texels / 1000000.0;
}

static bool box_terrain_finish_tiles(ecs_world_t *world, box_terrain_tiles_t *tiles,
    const double local[3], const TerrainPalette *palette, bool edited, bool shaped,
    bool restyle, bool refocus, bool moved)
{
    bool changed = false;
    box_terrain_tile_t **list = ecs_vec_first(&tiles->set.list);
    int32_t tile_count = ecs_vec_count(&tiles->set.list);
    box_terrain_ctx_t *ctx = tiles->ctx;
    box_terrain_work_t *w = &ctx->work;
    int32_t start = tiles->edit_cursor;
    bool submit = !ctx->spread || (w->edits < BOX_TERRAIN_REFRESH_TILES &&
        w->planned_ms < w->allowance_ms);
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
        double texels = 0;
        bool submitted_edit = edits != t->restacks + t->reshapes;
        if (t->graph_changed) {
            box_terrain_track_edit(tiles, t);
            t->graph_changed = false;
        }
        if (t->graph_pending && (submit || submitted_edit || !ctx->spread)) {
            texels = box_terrain_refresh_tile(ctx->registry, t);
            submitted_edit = true;
        }
        bool pending = t->graph_pending || t->restack_pending || t->reshape_pending;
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
        tiles->edit_pending |= pending;
        if (submitted_edit) {
            tiles->edit_cursor = index + 1;
            w->edits ++;
            double spent = (double)(ecs_os_now() - ctx->start) * 1e-6;
            w->planned_ms += box_terrain_refresh_ms(t, texels, reshaped);
            submit = !ctx->spread || (w->edits < BOX_TERRAIN_REFRESH_TILES &&
                w->planned_ms < w->allowance_ms &&
                spent + spent / (double)w->edits < ctx->main_left);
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
