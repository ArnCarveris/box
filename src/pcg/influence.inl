typedef struct pcg_extent_t {
    ecs_entity_t e, type;
    float minx, minz, maxx, maxz;
} pcg_extent_t;

static bool pcg_overlaps(const pcg_extent_t *box, pcg_pose_t p, float radius)
{
    return p.x + radius >= box->minx && p.z + radius >= box->minz &&
        p.x - radius <= box->maxx && p.z - radius <= box->maxz;
}

static void pcg_track_kind(pcg_changes_t *s, ecs_entity_t type)
{
    if (!ecs_map_get(&s->kinds, type)) {
        ecs_map_t *map = ecs_map_ensure_alloc_t(&s->kinds, ecs_map_t, type);
        ecs_map_init(map, NULL);
    }
}

typedef struct pcg_target_shape_t {
    pcg_shape_t shape;
    pcg_extent_t bounds;
} pcg_target_shape_t;

static void pcg_shapes_clear(ecs_map_t *items)
{
    ecs_map_iter_t it = ecs_map_iter(items);
    while (ecs_map_next(&it)) {
        pcg_target_shape_t *target = ecs_map_ptr(&it);
        ecs_vec_fini_t(NULL, &target->shape.lines, pcg_line_t);
        ecs_os_free(target);
    }
    ecs_map_clear(items);
}

static void pcg_influence_fini(pcg_changes_t *s)
{
    ecs_map_iter_t it = ecs_map_iter(&s->kinds);
    while (ecs_map_next(&it)) {
        ecs_map_t *items = ecs_map_ptr(&it);
        pcg_shapes_clear(items);
        ecs_map_fini(items);
        ecs_os_free(items);
    }
    ecs_map_fini(&s->kinds);
    ecs_vec_fini_t(NULL, &s->impacts, pcg_extent_t);
}

static const pcg_shape_t *pcg_target_shape(const ecs_world_t *w, pcg_changes_t *s,
    ecs_entity_t e, ecs_entity_t type)
{
    ecs_map_t *items = ecs_map_get_deref(&s->kinds, ecs_map_t, type);
    if (!items) {
        pcg_track_kind(s, type);
        items = ecs_map_get_deref(&s->kinds, ecs_map_t, type);
    }
    pcg_target_shape_t *target = ecs_map_get_deref(items, pcg_target_shape_t, e);
    if (target) {
        return &target->shape;
    }
    target = ecs_map_ensure_alloc_t(items, pcg_target_shape_t, e);
    pcg_track_parents(w, s, e);
    ecs_entity_t base = type == ecs_id(TerrainArea) ? ecs_id(PcgSpan) : type;
    pcg_shape_t shape = pcg_shape(w, e, pcg_component(w, e, base));
    if (shape.geometry) {
        *ecs_map_ensure(&s->geometry, e) = shape.geometry_hash;
    }
    float radius = 0;
    if (shape.path) {
        float width = shape.width;
        const pcg_line_t *lines = ecs_vec_first(&shape.lines);
        for (int i = 0; i < ecs_vec_count(&shape.lines); i++) {
            width = fmaxf(width, lines[i].width + fmaxf(0, lines[i].width_delta));
        }
        radius = width;
    }
    const Shell *shell = ecs_get(w, e, Shell);
    if (shell && shell->roof && ecs_is_alive(w, shell->roof)) {
        const Roof *roof = ecs_get(w, shell->roof, Roof);
        shape.overhang = roof ? fmaxf(0, roof->overhang) : 0;
        radius += shape.overhang;
    }
    target->shape = shape;
    if (!ecs_vec_count(&shape.lines)) {
        shape.minx = shape.maxx = shape.pose.x;
        shape.minz = shape.maxz = shape.pose.z;
    }
    radius += 0.001f;
    target->bounds = (pcg_extent_t){ e, type, shape.minx - radius, shape.minz - radius,
        shape.maxx + radius, shape.maxz + radius };
    if (!s->full) {
        *ecs_vec_append_t(NULL, &s->impacts, pcg_extent_t) = target->bounds;
    }
    return &target->shape;
}

static void pcg_invalidate_shapes(ecs_world_t *w, pcg_changes_t *s)
{
    ecs_vec_clear(&s->impacts);
    if (s->full) {
        ecs_map_clear(&s->geometry);
    } else {
        ecs_map_iter_t geometry = ecs_map_iter(&s->geometry);
        while (ecs_map_next(&geometry)) {
            ecs_entity_t e = ecs_map_key(&geometry);
            WorldBounds bounds = { 0 };
            if (!pcg_dirty(s, e) && (!ecs_is_alive(w, e) ||
                pcg_mesh_bounds(w, e, &bounds) != ecs_map_value(&geometry))) {
                ecs_map_ensure(&s->active, e);
            }
        }
    }
    ecs_map_iter_t it = ecs_map_iter(&s->kinds);
    while (ecs_map_next(&it)) {
        ecs_map_t *items = ecs_map_ptr(&it);
        if (s->full) {
            pcg_shapes_clear(items);
        } else {
            ecs_map_iter_t changes = ecs_map_iter(&s->active);
            while (ecs_map_next(&changes)) {
                ecs_entity_t e = ecs_map_key(&changes);
                pcg_target_shape_t *old = ecs_map_get_deref(items, pcg_target_shape_t, e);
                if (old) {
                    if (old->shape.geometry) {
                        ecs_map_remove(&s->geometry, e);
                    }
                    *ecs_vec_append_t(NULL, &s->impacts, pcg_extent_t) = old->bounds;
                    ecs_vec_fini_t(NULL, &old->shape.lines, pcg_line_t);
                    ecs_map_remove_free(items, e);
                }
            }
        }
    }
}

static void pcg_influence(ecs_world_t *w, pcg_changes_t *s)
{
    ecs_map_iter_t it = ecs_map_iter(&s->kinds);
    while (ecs_map_next(&it)) {
        ecs_entity_t type = ecs_map_key(&it);
        if (!ecs_is_alive(w, type)) {
            continue;
        }
        ecs_vec_t list = pcg_instances(w, type);
        for (int i = 0; i < ecs_vec_count(&list); i++) {
            ecs_entity_t e = *ecs_vec_get_t(&list, ecs_entity_t, i);
            pcg_target_shape(w, s, e, type);
        }
        ecs_vec_fini_t(NULL, &list, ecs_entity_t);
    }
}

static bool pcg_affected(const pcg_changes_t *s, pcg_pose_t p, float radius,
    const ecs_entity_t *types, int count)
{
    const pcg_extent_t *boxes = ecs_vec_first(&s->impacts);
    for (int i = 0; i < ecs_vec_count(&s->impacts); i++) {
        if (pcg_overlaps(&boxes[i], p, radius)) {
            for (int j = 0; j < count && types[j]; j++) {
                if (types[j] == boxes[i].type) {
                    return true;
                }
            }
        }
    }
    return false;
}

static void pcg_occupancy_impact(pcg_changes_t *s, const PcgOccupied *space)
{
    if (space && !s->full) {
        float r = (space->width + space->depth) * 0.5f;
        pcg_pose_t p = space->pose;
        *ecs_vec_append_t(NULL, &s->impacts, pcg_extent_t) =
            (pcg_extent_t){ 0, ecs_id(PcgOccupied), p.x - r, p.z - r, p.x + r, p.z + r };
    }
}
