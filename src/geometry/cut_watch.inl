enum {
    BoxCutValue = 1,
    BoxCutChildren = 2
};

static void box_cut_watch(box_cut_scan_t *scan, box_cut_input_t *input, ecs_entity_t e, int flags)
{
    ecs_map_t *users = ecs_map_get_deref(&scan->watched, ecs_map_t, e);
    if (!users) {
        users = ecs_map_ensure_alloc_t(&scan->watched, ecs_map_t, e);
        ecs_map_init(users, NULL);
    }
    ecs_map_val_t *mask = ecs_map_ensure(users, input->entity);
    if (!*mask) {
        *ecs_vec_append_t(NULL, &input->watches, ecs_entity_t) = e;
    }
    *mask |= flags;
}

static void box_cut_watch_path(const ecs_world_t *w, box_cut_scan_t *scan,
    box_cut_input_t *input, ecs_entity_t e)
{
    for (; e; e = ecs_get_parent(w, e)) {
        box_cut_watch(scan, input, e, BoxCutValue);
    }
}

static void box_cut_unwatch(box_cut_scan_t *scan, box_cut_input_t *input)
{
    for (int i = 0; i < ecs_vec_count(&input->watches); i++) {
        ecs_entity_t e = *ecs_vec_get_t(&input->watches, ecs_entity_t, i);
        ecs_map_t *users = ecs_map_get_deref(&scan->watched, ecs_map_t, e);
        ecs_map_remove(users, input->entity);
        if (!ecs_map_count(users)) {
            ecs_map_fini(users);
            ecs_map_remove_free(&scan->watched, e);
        }
    }
    ecs_vec_clear(&input->watches);
}

static void box_cut_free_input(box_cut_input_t *input)
{
    ecs_vec_fini_t(NULL, &input->watches, ecs_entity_t);
    ecs_vec_fini_t(NULL, &input->targets, ecs_entity_t);
    ecs_vec_fini_t(NULL, &input->masks, int);
}

static void box_cut_mark(const ecs_world_t *w, box_cut_scan_t *scan, ecs_entity_t e, int flags)
{
    if (ecs_map_get(&scan->watched, e)) {
        *ecs_map_ensure(&scan->changed, e) |= flags;
    }
    if (ecs_map_get(&scan->members, e)) {
        for (ecs_entity_t p = e; p; p = ecs_get_parent(w, p)) {
            box_cut_tree_t *tree = ecs_map_get_deref(&scan->roots, box_cut_tree_t, p);
            if (tree) {
                tree->dirty = true;
                *ecs_map_ensure(&scan->changed, p) |= BoxCutValue;
            }
        }
    }
}

static void box_cuts_changed(ecs_iter_t *it)
{
    box_cut_scan_t *scan = it->ctx;
    if (scan->updating || ecs_is_fini(it->world)) {
        return;
    }
    ecs_id_t id = it->event_id;
    bool input = id == ecs_id(Cutout) || id == ecs_id(Courses) || id == ecs_id(Tiles);
    bool enabled = id == EcsDisabled || id == EcsPrefab;
    if (ECS_IS_PAIR(id)) {
        box_cut_mark(it->world, scan, ecs_pair_second(it->world, id), BoxCutChildren);
    }
    if (!input && !enabled && !ecs_map_count(&scan->watched)) {
        return;
    }
    for (int i = 0; i < it->count; i++) {
        ecs_entity_t e = it->entities[i];
        if (input || (enabled && (ecs_has(it->world, e, Cutout) ||
                ecs_has(it->world, e, Courses) || ecs_has(it->world, e, Tiles)))) {
            ecs_map_ensure(&scan->pending, e);
        }
        if (!input) {
            box_cut_mark(it->world, scan, e, BoxCutValue);
        }
    }
}

static void box_cut_enqueue(box_cut_scan_t *scan)
{
    ecs_map_iter_t changes = ecs_map_iter(&scan->changed);
    while (ecs_map_next(&changes)) {
        ecs_map_t *users = ecs_map_get_deref(&scan->watched, ecs_map_t, ecs_map_key(&changes));
        if (!users) {
            continue;
        }
        ecs_map_iter_t it = ecs_map_iter(users);
        while (ecs_map_next(&it)) {
            if (ecs_map_value(&it) & ecs_map_value(&changes)) {
                ecs_map_ensure(&scan->pending, ecs_map_key(&it));
            }
        }
    }
}

static void box_cut_watch_free(void *ctx)
{
    box_cut_scan_t *scan = ctx;
    ecs_map_iter_t it = ecs_map_iter(&scan->watched);
    while (ecs_map_next(&it)) {
        ecs_map_fini(ecs_map_ptr(&it));
        ecs_os_free(ecs_map_ptr(&it));
    }
    it = ecs_map_iter(&scan->inputs);
    while (ecs_map_next(&it)) {
        box_cut_free_input(ecs_map_ptr(&it));
        ecs_os_free(ecs_map_ptr(&it));
    }
    it = ecs_map_iter(&scan->outputs);
    while (ecs_map_next(&it)) {
        box_cut_output_t *out = ecs_map_ptr(&it);
        ecs_vec_fini_t(NULL, &out->pairs, box_cut_pair_t);
        ecs_os_free(out);
    }
    it = ecs_map_iter(&scan->roots);
    while (ecs_map_next(&it)) {
        box_cut_tree_t *tree = ecs_map_ptr(&it);
        ecs_vec_fini_t(NULL, &tree->targets, box_cut_target_t);
        ecs_os_free(tree);
    }
    for (int i = 0; i < BoxCutBins; i++) {
        ecs_vec_fini_t(NULL, &scan->free[i], int);
    }
    ecs_vec_fini_t(NULL, &scan->records, vec4);
    ecs_map_fini(&scan->inputs);
    ecs_map_fini(&scan->outputs);
    ecs_map_fini(&scan->pending);
    ecs_map_fini(&scan->publish);
    ecs_map_fini(&scan->retired);
    ecs_map_fini(&scan->members);
    ecs_map_fini(&scan->watched);
    ecs_map_fini(&scan->changed);
    ecs_map_fini(&scan->roots);
    ecs_os_free(ctx);
}
