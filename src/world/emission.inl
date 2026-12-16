static int box_emit_fields(ecs_entity_t t, size_t *offsets)
{
#define FIELD(T, F) if (t==ecs_id(T)) { offsets[0]=offsetof(T,F); return 1; }
    FIELD(PcgContact, emit)
    FIELD(PcgAt, emit)
    FIELD(PcgClaim, emit)
    FIELD(PcgItem, emit)
    FIELD(PathPlaceItem, emit)
    FIELD(PcgScatter, emit)
    FIELD(PcgCluster, emit)
#undef FIELD
    if (t == ecs_id(PcgAttach)) {
        offsets[0] = offsetof(PcgAttach, emit);
        offsets[1] = offsetof(PcgAttach, emit_free);
        return 2;
    }
    if (t == ecs_id(PcgLink)) {
        offsets[0] = offsetof(PcgLink, emit);
        offsets[1] = offsetof(PcgLink, emit_low);
        return 2;
    }
    if (t == ecs_id(PcgRuns)) {
        for (int i = 0; i < 5; i++) {
            offsets[i] = offsetof(PcgRuns, emit) + sizeof(ecs_value_t) * i;
        }
        return 5;
    }
    if (t == ecs_id(PcgAlong)) {
        for (int i = 0; i < 8; i++) {
            offsets[i] = offsetof(PcgAlong, items) + sizeof(PathPlaceItem) * i +
                         offsetof(PathPlaceItem, emit);
        }
        offsets[8] = offsetof(PcgAlong, joint);
        offsets[9] = offsetof(PcgAlong, segment);
        return 10;
    }
    for (int i = 0; i < 16; i++) {
        offsets[i] = offsetof(PcgPlace, items) + sizeof(PcgItem) * i + offsetof(PcgItem, emit);
    }
    return 16;
}

static void box_emit_fini(void *p, int32_t count, const ecs_type_info_t *ti)
{
    size_t offsets[16];
    int n = box_emit_fields(ti->component, offsets);
    const ecs_type_info_t *value = ti->hooks.lifecycle_ctx;
    for (int i = 0; i < count; i++) {
        for (int j = 0; j < n; j++) {
            value->hooks.dtor((char *)p + i * ti->size + offsets[j], 1, value);
        }
    }
}

static void box_emit_copy(void *dst, const void *src, int32_t count, const ecs_type_info_t *ti)
{
    if (src == dst) {
        return;
    }
    size_t offsets[16];
    int n = box_emit_fields(ti->component, offsets);
    const ecs_type_info_t *value = ti->hooks.lifecycle_ctx;
    box_emit_fini(dst, count, ti);
    memcpy(dst, src, ti->size * count);
    for (int i = 0; i < count; i++) {
        for (int j = 0; j < n; j++) {
            size_t off = i * ti->size + offsets[j];
            ecs_value_t *v = (ecs_value_t *)((char *)dst + off);
            *v = (ecs_value_t){ 0 };
            value->hooks.copy(v, (const char *)src + off, 1, value);
        }
    }
}

static void box_emit_move(void *dst, void *src, int32_t count, const ecs_type_info_t *ti)
{
    if (src != dst) {
        box_emit_fini(dst, count, ti);
        memcpy(dst, src, count * ti->size);
        memset(src, 0, count * ti->size);
    }
}

static void box_emit_hooks(ecs_world_t *w)
{
    ecs_entity_t types[] = { ecs_id(PcgContact), ecs_id(PcgRuns), ecs_id(PcgAt), ecs_id(PcgLink),
        ecs_id(PcgClaim), ecs_id(PcgAttach), ecs_id(PcgItem), ecs_id(PathPlaceItem),
        ecs_id(PcgScatter), ecs_id(PcgCluster), ecs_id(PcgPlace), ecs_id(PcgAlong) };
    for (size_t i = 0; i < sizeof(types) / sizeof(*types); i++) {
        ecs_set_hooks_id(w, types[i],
            &(ecs_type_hooks_t){ .ctor = flecs_default_ctor,
                .dtor = box_emit_fini,
                .copy = box_emit_copy,
                .move = box_emit_move,
                .lifecycle_ctx = (void *)ecs_get_type_info(w, ecs_id(ecs_value_t)) });
    }
}
