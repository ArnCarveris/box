typedef struct PcgPlumbState {
    double y, applied;
    float height, extent;
} PcgPlumbState;

typedef struct PcgHidden {
    int64_t frame;
} PcgHidden;

static ECS_COMPONENT_DECLARE(PcgPlumbState);
static ECS_COMPONENT_DECLARE(PcgHidden);

static void pcg_hide_tree(ecs_world_t *w, ecs_entity_t e, int64_t frame, ecs_vec_t *add)
{
    PcgHidden *h = ecs_get_mut(w, e, PcgHidden);
    if (h) {
        h->frame = frame;
    } else if (!ecs_has_id(w, e, EcsDisabled)) {
        *ecs_vec_append_t(NULL, add, ecs_entity_t) = e;
    }
    ecs_iter_t children = ecs_children(w, e);
    while (ecs_children_next(&children)) {
        for (int i = 0; i < children.count; i++) {
            pcg_hide_tree(w, children.entities[i], frame, add);
        }
    }
}

static void pcg_bounds_fini(ecs_vec_t *bounds);

static bool pcg_clear_blocked(ecs_world_t *w, ecs_map_t *sets, ecs_entity_t type,
    ecs_entity_t owner, pcg_pose_t p, float radius)
{
    ecs_vec_t *bounds = ecs_map_get_deref(sets, ecs_vec_t, type);
    if (!bounds) {
        bounds = ecs_map_ensure_alloc_t(sets, ecs_vec_t, type);
        ecs_vec_t entities = pcg_instances(w, type);
        ecs_vec_init_t(NULL, bounds, pcg_shape_t, ecs_vec_count(&entities));
        for (int i = 0; i < ecs_vec_count(&entities); i++) {
            ecs_entity_t e = *ecs_vec_get_t(&entities, ecs_entity_t, i);
            *ecs_vec_append_t(NULL, bounds, pcg_shape_t) =
                pcg_shape(w, e, pcg_component(w, e, type));
        }
        ecs_vec_fini_t(NULL, &entities, ecs_entity_t);
    }
    const pcg_shape_t *shapes = ecs_vec_first(bounds);
    for (int i = 0; i < ecs_vec_count(bounds); i++) {
        const pcg_shape_t *s = &shapes[i];
        if (!s->path && ecs_vec_count(&s->lines) &&
            (p.x < s->minx - radius || p.x > s->maxx + radius ||
             p.z < s->minz - radius || p.z > s->maxz + radius)) {
            continue;
        }
        if (pcg_near_shape(w, s, p.x, p.z).distance <= radius &&
            !pcg_under(w, owner, s->e) && !pcg_under(w, s->e, owner)) {
            return true;
        }
    }
    return false;
}

static void pcg_clear(ecs_world_t *w, pcg_changes_t *changes)
{
    int64_t frame = ecs_get_world_info(w)->frame_count_total;
    ecs_vec_t add, remove;
    ecs_vec_init_t(NULL, &add, ecs_entity_t, 0);
    ecs_vec_init_t(NULL, &remove, ecs_entity_t, 0);
    ecs_map_t sets;
    ecs_map_init(&sets, NULL);
    ecs_iter_t it = ecs_each(w, PcgClear);
    while (ecs_each_next(&it)) {
        if (ecs_table_has_id(w, it.table, EcsPrefab)) {
            continue;
        }
        const PcgClear *c = ecs_field(&it, PcgClear, 0);
        for (int i = 0; i < it.count; i++) {
            ecs_entity_t e = it.entities[i];
            pcg_pose_t p = pcg_pose(w, e);
            if (pcg_dirty(changes, e) ||
                pcg_affected(changes, p, c[i].radius, c[i].types, 8)) {
                ecs_map_remove(&changes->blocked, e);
                for (int j = 0; j < 8 && c[i].types[j]; j++) {
                    if (pcg_clear_blocked(w, &sets, c[i].types[j], e, p, c[i].radius)) {
                        ecs_map_ensure(&changes->blocked, e);
                        break;
                    }
                }
            }
            if (ecs_map_get(&changes->blocked, e)) {
                pcg_hide_tree(w, e, frame, &add);
            }
        }
    }
    ecs_map_iter_t iter = ecs_map_iter(&sets);
    while (ecs_map_next(&iter)) {
        pcg_bounds_fini(ecs_map_ptr(&iter));
        ecs_os_free(ecs_map_ptr(&iter));
    }
    ecs_map_fini(&sets);
    it = ecs_each(w, PcgHidden);
    while (ecs_each_next(&it)) {
        const PcgHidden *h = ecs_field(&it, PcgHidden, 0);
        for (int i = 0; i < it.count; i++) {
            if (h[i].frame != frame) {
                *ecs_vec_append_t(NULL, &remove, ecs_entity_t) = it.entities[i];
            }
        }
    }
    for (int i = 0; i < ecs_vec_count(&add); i++) {
        ecs_entity_t e = *ecs_vec_get_t(&add, ecs_entity_t, i);
        ecs_set(w, e, PcgHidden, { frame });
        ecs_add_id(w, e, EcsDisabled);
    }
    for (int i = 0; i < ecs_vec_count(&remove); i++) {
        ecs_entity_t e = *ecs_vec_get_t(&remove, ecs_entity_t, i);
        ecs_remove_id(w, e, EcsDisabled);
        ecs_remove(w, e, PcgHidden);
    }
    ecs_vec_fini_t(NULL, &add, ecs_entity_t);
    ecs_vec_fini_t(NULL, &remove, ecs_entity_t);
}

static float pcg_roof_surface(const ecs_world_t *w, ecs_entity_t e, float x, float z)
{
    const Shell *shell = ecs_get(w, e, Shell);
    if (!shell || !shell->roof || !ecs_is_alive(w, shell->roof)) {
        return 0;
    }
    const Roof *roof = ecs_get(w, shell->roof, Roof);
    pcg_pose_t local = pcg_local(pcg_pose(w, e), (pcg_pose_t){ .x = x, .z = z });
    return roof ? box_roof_height(roof, local.x, local.z) : 0;
}

static void pcg_plumb(ecs_world_t *w, pcg_changes_t *changes)
{
    ecs_vec_t list = pcg_entities(w, ecs_id(Plumb));
    for (int i = 0; i < ecs_vec_count(&list); i++) {
        ecs_entity_t e = *ecs_vec_get_t(&list, ecs_entity_t, i);
        const Plumb *pl = ecs_get(w, e, Plumb);
        const Position *pos = ecs_get(w, e, Position);
        const Box *b = ecs_get(w, e, Box);
        const Cylinder *c = ecs_get(w, e, Cylinder);
        const Stairs *s = ecs_get(w, e, Stairs);
        const PcgPlumbState *old = ecs_get(w, e, PcgPlumbState);
        Position v = pos ? *pos : (Position){ 0 };
        float height = b ? b->y : c ? c->length : s ? s->y : 0;
        PcgPlumbState st = { .y = old && old->applied == v.y ? old->y : v.y,
            .height = old && old->extent == height ? old->height : height };
        pcg_pose_t p = pcg_world_pose(w, ecs_get_parent(w, e),
            (pcg_pose_t){ .x = v.x, .y = st.y, .z = v.z });
        if (old && !pcg_dirty(changes, e) && !pcg_affected(changes, p, 0, pl->types, 4)) {
            continue;
        }
        PcgGroundSamples *samples = ecs_singleton_get_mut(w, PcgGroundSamples);
        samples->owner = e;
        samples->producer = PcgRenewGround;
        *ecs_map_ensure(&changes->renewed, e) |= PcgRenewGround;
        float floor = pcg_surface(w, e, p);
        samples->owner = samples->producer = 0;
        float top = p.y + st.height / 2;
        for (int k = 0; k < 4 && pl->types[k]; k++) {
            ecs_vec_t targets = pcg_instances(w, pl->types[k]);
            for (int j = 0; j < ecs_vec_count(&targets); j++) {
                ecs_entity_t target = *ecs_vec_get_t(&targets, ecs_entity_t, j);
                if (pcg_under(w, e, target) || pcg_under(w, target, e)) {
                    continue;
                }
                pcg_shape_t shape = pcg_shape(w, target, pcg_component(w, target, pl->types[k]));
                PcgNear q = pcg_near_shape(w, &shape, p.x, p.z);
                ecs_vec_fini_t(NULL, &shape.lines, pcg_line_t);
                if (q.distance <= 0) {
                    float y = q.top + pcg_roof_surface(w, target, p.x, p.z);
                    if (y <= top && y > floor) {
                        floor = y;
                    }
                }
            }
            ecs_vec_fini_t(NULL, &targets, ecs_entity_t);
        }
        st.extent = pl->move ? st.height : fmaxf(st.height, top - floor);
        st.applied =
            pl->move ? st.y + (floor - p.y) + st.height / 2 : st.y + (st.height - st.extent) / 2;
        if (st.extent != height) {
            if (b) {
                ecs_get_mut(w, e, Box)->y = st.extent;
                ecs_modified(w, e, Box);
            } else if (c) {
                ecs_get_mut(w, e, Cylinder)->length = st.extent;
                ecs_modified(w, e, Cylinder);
            } else if (s) {
                ecs_get_mut(w, e, Stairs)->y = st.extent;
                ecs_modified(w, e, Stairs);
            }
        }
        if (v.y != st.applied) {
            v.y = st.applied;
            ecs_set_ptr(w, e, Position, &v);
        }
        ecs_set_ptr(w, e, PcgPlumbState, &st);
    }
    ecs_vec_fini_t(NULL, &list, ecs_entity_t);
}

static bool pcg_avoids(ecs_world_t *w, pcg_claim_t *x, const ecs_vec_t *bounds)
{
    pcg_pose_t p = pcg_transform(x->pose, (pcg_pose_t){ .x = x->slide });
    const PcgClaim *c = &x->c;
    float half = x->result.width * 0.5f;
    if (c->avoid & AvoidSlope) {
        float a = pcg_surface(w, x->e, pcg_transform(p, (pcg_pose_t){ .x = half }));
        float b = pcg_surface(w, x->e, pcg_transform(p, (pcg_pose_t){ .x = -half }));
        if (fabsf(a - b) > half) {
            return false;
        }
    }
    for (int i = 0; i < ecs_vec_count(bounds); i++) {
        const pcg_shape_t *s = ecs_vec_get_t(bounds, pcg_shape_t, i);
        if (!(c->avoid & (s->path ? AvoidStreets : AvoidVolumes))) {
            continue;
        }
        float width = half + (s->path ? 0 : c->pad[0]);
        float depth = c->size[2] * 0.5f;
        float r = width + depth + (s->path ? s->width : s->overhang);
        if (p.x + r < s->minx || p.x - r > s->maxx || p.z + r < s->minz || p.z - r > s->maxz ||
            pcg_under(w, x->e, s->e) || pcg_under(w, s->e, x->e)) {
            continue;
        }
        for (int j = -1; j <= 1; j++) {
            pcg_pose_t at = pcg_transform(p, (pcg_pose_t){ .x = width * j });
            PcgNear q = pcg_near_shape(w, s, at.x, at.z);
            if (q.distance >= depth + s->overhang) {
                continue;
            }
            if (s->path) {
                return false;
            }
            float bottom = p.y - c->size[1] / 2, top = p.y + c->size[1] / 2;
            if (q.distance < depth && top > q.bottom && bottom < q.top) {
                return false;
            }
            const Shell *shell = ecs_get(w, s->e, Shell);
            const Roof *roof = shell && shell->roof && ecs_is_alive(w, shell->roof)
                ? ecs_get(w, shell->roof, Roof) : NULL;
            if (roof) {
                float surface = q.top + pcg_roof_surface(w, s->e, at.x, at.z);
                float low = q.distance < depth ? q.bottom : surface;
                if (top > low && bottom < surface + roof->thickness) {
                    return false;
                }
            }
        }
    }
    return true;
}

static void pcg_bounds(ecs_world_t *w, ecs_vec_t *out, ecs_entity_t type)
{
    ecs_vec_t list = pcg_instances(w, type);
    for (int i = 0; i < ecs_vec_count(&list); i++) {
        ecs_entity_t e = *ecs_vec_get_t(&list, ecs_entity_t, i);
        if (type == ecs_id(TerrainArea) &&
            (!ecs_has(w, e, Path3D) || ecs_has(w, e, TerrainWater))) {
            continue;
        }
        pcg_shape_t *shape = ecs_vec_append_t(NULL, out, pcg_shape_t);
        *shape = pcg_shape(
            w, e, pcg_component(w, e, type == ecs_id(TerrainArea) ? ecs_id(PcgSpan) : type));
        const Shell *shell = ecs_get(w, e, Shell);
        const Roof *roof = shell && shell->roof && ecs_is_alive(w, shell->roof)
            ? ecs_get(w, shell->roof, Roof) : NULL;
        shape->overhang = roof ? fmaxf(0, roof->overhang) : 0;
    }
    ecs_vec_fini_t(NULL, &list, ecs_entity_t);
}

static void pcg_bounds_fini(ecs_vec_t *bounds)
{
    for (int i = 0; i < ecs_vec_count(bounds); i++) {
        ecs_vec_fini_t(NULL, &ecs_vec_get_t(bounds, pcg_shape_t, i)->lines, pcg_line_t);
    }
    ecs_vec_fini_t(NULL, bounds, pcg_shape_t);
}
