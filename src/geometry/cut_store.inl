typedef struct box_cut_span_t {
    int at, count;
} box_cut_span_t;

typedef struct box_cut_pair_t {
    ecs_entity_t source;
    int record;
} box_cut_pair_t;

typedef struct box_cut_output_t {
    ecs_vec_t pairs;
    box_cut_span_t header, bounds;
} box_cut_output_t;

typedef struct box_cut_input_t {
    ecs_entity_t entity, root;
    ecs_vec_t watches, targets, masks;
    box_cut_span_t records;
} box_cut_input_t;

typedef struct box_cut_target_t {
    ecs_entity_t entity;
    vec3 lo, hi;
    int next;
    bool mesh;
} box_cut_target_t;

typedef struct box_cut_tree_t {
    ecs_vec_t targets;
    int refs;
    uint64_t checked;
    bool dirty;
} box_cut_tree_t;

enum { BoxCutBins = 31 };

typedef struct box_cut_scan_t {
    ecs_map_t roots, members, retired;
    ecs_map_t inputs, outputs, watched;
    ecs_map_t changed, pending, publish;
    ecs_vec_t free[BoxCutBins], records;
    uint64_t revision;
    bool updating;
} box_cut_scan_t;

static int box_cut_bin(int count)
{
    int bin = 0;
    while ((1 << bin) < count) {
        bin++;
    }
    return bin;
}

static int box_cut_reserve(BoxCutTable *table, box_cut_scan_t *scan, box_cut_span_t *span,
    int count)
{
    int prev = box_cut_bin(span->count);
    int bin = box_cut_bin(count);
    if (span->count && (!count || prev != bin)) {
        *ecs_vec_append_t(NULL, &scan->free[prev], int) = span->at;
        span->at = 0;
    }
    if (count && !span->at) {
        ecs_vec_t *slots = &scan->free[bin];
        int n = ecs_vec_count(slots);
        if (n) {
            span->at = *ecs_vec_get_t(slots, int, n - 1);
            ecs_vec_remove_last(slots);
        } else {
            span->at = ecs_vec_count(&table->data);
            box_cut_append(&table->data, 1 << bin);
            int pages = (ecs_vec_count(&table->data) + BoxCutPage - 1) / BoxCutPage;
            while (ecs_vec_count(&table->pages) < pages) {
                *ecs_vec_append_t(NULL, &table->pages, uint64_t) = scan->revision;
            }
        }
    }
    if (count) {
        int last = (span->at + count - 1) / BoxCutPage;
        for (int i = span->at / BoxCutPage; i <= last; i++) {
            *ecs_vec_get_t(&table->pages, uint64_t, i) = scan->revision;
        }
    }
    span->count = count;
    return span->at;
}

static void box_cut_store(BoxCutTable *table, box_cut_scan_t *scan, box_cut_input_t *input)
{
    int count = ecs_vec_count(&scan->records);
    int start = box_cut_reserve(table, scan, &input->records, count);
    if (!count) {
        return;
    }

    int index = start / 8;
    if (index >= ecs_vec_count(&table->sources)) {
        ecs_vec_set_count_t(NULL, &table->sources, ecs_entity_t, index + 1);
    }
    *ecs_vec_get_t(&table->sources, ecs_entity_t, index) = input->entity;
    vec4 *records = ecs_vec_first(&scan->records);
    for (int i = 0; i < count; i += 8 + (int)records[i + 7][3]) {
        if (records[i + 3][3] != 9) {
            continue;
        }
        int id = (int)records[i + 7][2];
        box_cut_mask_t *mask = ecs_vec_get_t(&table->masks, box_cut_mask_t, id);
        if (!mask->layer) {
            box_cut_span_t span = {0};
            mask->layer = box_cut_reserve(table, scan, &span, 1024);
            memcpy((vec4 *)ecs_vec_first(&table->data) + mask->layer, mask->distance,
                sizeof(mask->distance));
        }
        *ecs_vec_append_t(NULL, &input->masks, int) = id;
        records[i + 7][2] = mask->layer;
    }
    memcpy((vec4 *)ecs_vec_first(&table->data) + start, records, count * sizeof(vec4));
}

static void box_cut_prune_masks(BoxCutTable *table, box_cut_scan_t *scan)
{
    for (int i = ecs_vec_count(&table->masks) - 1; i >= 0; i--) {
        box_cut_mask_t *mask = ecs_vec_get_t(&table->masks, box_cut_mask_t, i);
        if (!mask->refs) {
            if (mask->layer) {
                box_cut_span_t span = {mask->layer, 1024};
                box_cut_reserve(table, scan, &span, 0);
                mask->layer = 0;
            }
            if (i == ecs_vec_count(&table->masks) - 1) {
                ecs_vec_remove_last(&table->masks);
            }
        }
    }
}

static void box_cut_pair(box_cut_scan_t *scan, box_cut_input_t *input, ecs_entity_t e,
    int record)
{
    box_cut_output_t *out = ecs_map_get_deref(&scan->outputs, box_cut_output_t, e);
    if (!out) {
        out = ecs_map_ensure_alloc_t(&scan->outputs, box_cut_output_t, e);
        *out = (box_cut_output_t){0};
        ecs_vec_init_t(NULL, &out->pairs, box_cut_pair_t, 0);
    }
    *ecs_vec_append_t(NULL, &out->pairs, box_cut_pair_t) =
        (box_cut_pair_t){input->entity, record};
    *ecs_vec_append_t(NULL, &input->targets, ecs_entity_t) = e;
    ecs_map_ensure(&scan->publish, e);
}

static void box_cut_detach(BoxCutTable *table, box_cut_scan_t *scan, box_cut_input_t *input)
{
    for (int i = 0; i < ecs_vec_count(&input->targets); i++) {
        ecs_entity_t e = *ecs_vec_get_t(&input->targets, ecs_entity_t, i);
        box_cut_output_t *out = ecs_map_get_deref(&scan->outputs, box_cut_output_t, e);
        box_cut_pair_t *pairs = ecs_vec_first(&out->pairs);
        for (int j = ecs_vec_count(&out->pairs) - 1; j >= 0; j--) {
            if (pairs[j].source == input->entity) {
                ecs_vec_remove_t(&out->pairs, box_cut_pair_t, j);
                break;
            }
        }
        ecs_map_ensure(&scan->publish, e);
    }
    ecs_vec_clear(&input->targets);
    for (int i = 0; i < ecs_vec_count(&input->masks); i++) {
        int id = *ecs_vec_get_t(&input->masks, int, i);
        ecs_vec_get_t(&table->masks, box_cut_mask_t, id)->refs--;
    }
    ecs_vec_clear(&input->masks);
    if (input->root) {
        box_cut_tree_t *tree = ecs_map_get_deref(&scan->roots, box_cut_tree_t, input->root);
        if (!--tree->refs) {
            ecs_map_ensure(&scan->retired, input->root);
        }
        input->root = 0;
    }
}
