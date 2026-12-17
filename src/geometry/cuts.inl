ECS_COMPONENT_DECLARE(BoxCutTable);

#include "cut_test.inl"

typedef struct box_cut_pair_t {
    ecs_entity_t target, source;
    uint32_t first, count, header;
} box_cut_pair_t;

static int box_cut_compare(const void *a, const void *b)
{
    const box_cut_pair_t *x = a, *y = b;
    if (x->target != y->target) {
        return x->target < y->target ? -1 : 1;
    }
    return x->source < y->source ? -1 : x->source > y->source;
}

static WorldTransform box_cut_transform(const ecs_world_t *w, ecs_entity_t e)
{
    for (; e; e = ecs_get_parent(w, e)) {
        WorldTransform buf;
        const WorldTransform *tr = box_transform_world(w, e, &buf);
        if (tr) {
            return *tr;
        }
    }
    return (WorldTransform){ .basis = GLM_MAT3_IDENTITY_INIT };
}

static void box_cut_matrix(const WorldTransform *t, vec4 *v)
{
    WorldTransform inv;
    box_transform_inverse(t, &inv);
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) {
            v[i][j] = inv.basis[j][i];
        }
        v[i][3] = inv.position[i];
    }
}

static void box_cut_bounds(const WorldTransform *t, vec3 center, vec3 size, float *lo, float *hi)
{
    for (int i = 0; i < 3; i++) {
        float p = t->position[i], r = 0;
        for (int j = 0; j < 3; j++) {
            p += t->basis[j][i] * center[j];
            r += fabsf(t->basis[j][i]) * size[j];
        }
        lo[i] = p - r;
        hi[i] = p + r;
    }
}

static const box_mesh_t *box_cut_mesh(const ecs_world_t *w, ecs_entity_t e, vec3 center, vec3 size)
{
    const ShapeMesh *s = ecs_get(w, e, ShapeMesh);
    const box_mesh_t *m = s && s->mesh ? box_mesh_cache_get(box_mesh_cache_of(w), s->mesh) : NULL;
    if (m) {
        for (int i = 0; i < 3; i++) {
            center[i] = (m->max[i] + m->min[i]) * s->scale[i] * 0.5f;
            size[i] = (m->max[i] - m->min[i]) * fabsf(s->scale[i]) * 0.5f;
        }
    }
    return m;
}

static vec4 *box_cut_append(ecs_vec_t *data, int n)
{
    int at = ecs_vec_count(data);
    ecs_vec_set_count_t(NULL, data, vec4, at + n);
    vec4 *v = (vec4 *)ecs_vec_first(data) + at;
    memset(v, 0, n * sizeof(vec4));
    return v;
}

static int box_cut_record(ecs_world_t *w, ecs_entity_t shape, const Cutout *cut, ecs_vec_t *data)
{
    vec3 center, size;
    const box_mesh_t *mesh = box_cut_mesh(w, shape, center, size);
    if (!mesh) {
        return 0;
    }
    WorldTransform tr = box_cut_transform(w, shape);
    const ArchFrame *frame = ecs_get(w, shape, ArchFrame);
    const ArchPanel *panel = ecs_get(w, shape, ArchPanel);
    const Arch *arch = ecs_get(w, shape, Arch);
    const Stairs *steps = ecs_get(w, shape, Stairs);
    const Foliage *foliage = ecs_get(w, shape, Foliage);
    const Shell *shell = ecs_get(w, shape, Shell);
    const Roof *roof = ecs_get(w, shape, Roof);
    if (shell && shell->roof && ecs_is_alive(w, shell->roof)) {
        roof = ecs_get(w, shell->roof, Roof);
    }
    const ecs_vec_t *fp = shell ? &shell->footprint : roof ? &roof->footprint : NULL;
    int n = fp ? ecs_vec_count(fp) : 0;
    const Rock *rock = ecs_get(w, shape, Rock);
    if (rock) {
        n = rock->sides > 2 ? glm_min(128, rock->sides) : 7;
    }
    vec4 *v = box_cut_append(data, 8 + n);
    box_cut_matrix(&tr, v);
    int kind = 0;
    if (frame || panel || arch) {
        int style = frame ? frame->style : panel ? panel->style : arch->style;
        float border = frame ? frame->thickness : 0;
        bool inner = cut->fill == CutInner;
        if (frame || panel) {
            size[0] = (frame ? frame->x : panel->x) * 0.5f;
            size[1] = (frame ? frame->y : panel->y) * 0.5f;
            center[0] = center[1] = 0;
        }
        float rise = frame && frame->rise > 0
                         ? frame->rise
                         : panel && panel->rise > 0 ? panel->rise
                         : (size[0] - border) * (style == ArchPointed ? 1.73205f : 1);
        if (inner && frame) {
            size[0] -= border;
            size[1] -= border * 0.5f;
            center[1] -= border * 0.5f;
        } else if (inner && arch) {
            size[0] *= arch->opening;
            float bottom = (arch->sill - 0.5f) * arch->y;
            float top = fminf(arch->y * 0.5f,
                (arch->spring - 0.5f) * arch->y +
                    (style == ArchFlat ? 0 : size[0] * (style == ArchPointed ? 1.73205f : 1)));
            size[1] = (top - bottom) * 0.5f;
            center[1] = (top + bottom) * 0.5f;
            rise = top - (arch->spring - 0.5f) * arch->y;
        }
        if (style != ArchFlat && (!arch || inner)) {
            kind = style == ArchPointed ? 2 : 1;
            v[5][3] = fminf(size[1] * 2, rise + (inner ? 0 : border));
        }
    } else if (ecs_has(w, shape, Cylinder)) {
        kind = 3;
    } else if (ecs_has(w, shape, Torus)) {
        kind = 10;
        v[5][3] = fmaxf(0, size[0] - size[1]);
    } else if (ecs_has(w, shape, IcoSphere) || ecs_has(w, shape, Sphere) || foliage) {
        kind = 4;
        if (foliage) {
            glm_vec3_copy((vec3){ 0, foliage->trunk, 0 }, center);
            glm_vec3_fill(size, foliage->radius);
        }
    } else if (ecs_has(w, shape, Cone)) {
        kind = 5;
    } else if (steps) {
        kind = 6;
        v[5][3] = steps->steps ? steps->steps : 6;
    } else if (rock) {
        kind = 7;
        v[5][3] = rock->height;
        v[7][3] = n;
        for (int i = 0; i < n; i++) {
            for (int k = 0; k < 2; k++) {
                int j = (i + k) % n;
                float a = (j + primitive_rand(rock->seed, j) * 0.35f) * 2 * GLM_PI / n;
                float r = rock->radius * (0.8f + 0.3f * primitive_rand(rock->seed, j + n));
                v[8 + i][k * 2] = r * sinf(a);
                v[8 + i][k * 2 + 1] = r * cosf(a);
            }
        }
    } else if (fp) {
        kind = (shell ? shell->round : roof->round) ? 8 : 7;
        v[5][3] = shell ? shell->height : 0;
        v[6][3] = roof ? tanf(roof->pitch) : 0;
        v[7][2] = roof ? roof->form : 0;
        v[7][3] = n;
        const PlanPoint *p = ecs_vec_first(fp);
        if (kind == 8 && shell && mesh->colors) {
            glm_vec3_zero(center);
            glm_vec3_zero(size);
            for (int i = 0; i < n; i++) {
                size[0] = fmaxf(size[0], fabsf(p[i].x));
                size[2] = fmaxf(size[2], fabsf(p[i].z));
            }
        }
        for (int i = 0; i < n; i++) {
            int j = (i + 1) % n;
            glm_vec4_copy((vec4){ p[i].x, p[i].z, p[j].x, p[j].z }, v[i + 8]);
        }
        float h = v[5][3] + v[6][3] * fmaxf(size[0], size[2]);
        size[1] = h * 0.5f;
        center[1] = size[1];
    } else if (mesh->colors && ecs_has(w, shape, Box)) {
        const Box *box = ecs_get(w, shape, Box);
        glm_vec3_zero(center);
        glm_vec3_copy((vec3){box->x * 0.5f, box->y * 0.5f, box->z * 0.5f}, size);
    }
    if (!kind && !frame && !arch && !panel && !ecs_has(w, shape, Box)) {
        kind = 9;
        int axis = cut->axis == CutX ? 0 : cut->axis == CutY ? 1 : 2;
        v[7][2] = box_cut_project(
            ecs_singleton_get_mut(w, BoxCutTable), ecs_get(w, shape, ShapeMesh), mesh, axis, size);
    }
    v[3][3] = kind;
    v[4][3] = cut->mode == CutProjected || kind == 9 ? (cut->axis == CutX      ? 1
                                                           : cut->axis == CutY ? 2
                                                                               : 3)
                                                     : 0;
    for (int i = 0; i < 3; i++) {
        v[5][i] = size[i] = fmaxf(0, size[i] + cut->grow);
        v[6][i] = center[i];
    }
    v[7][0] = cut->depth;
    v[7][1] = cut->grow;
    if (v[4][3]) {
        size[(int)v[4][3] - 1] = cut->depth > 0 ? cut->depth * 0.5f : 1e12f;
    }
    box_cut_bounds(&tr, center, size, v[3], v[4]);
    return 8 + n;
}

static void box_cut_watch(ecs_map_t *watched, const ecs_world_t *w, ecs_entity_t e)
{
    for (; e; e = ecs_get_parent(w, e)) {
        ecs_map_val_t *seen = ecs_map_ensure(watched, e);
        if (*seen) {
            break;
        }
        *seen = 1;
    }
}

typedef struct box_cut_target_t {
    ecs_entity_t entity;
    vec3 lo, hi;
    int next;
    bool mesh;
} box_cut_target_t;

typedef struct box_cut_tree_t {
    ecs_vec_t targets;
    bool dirty, used;
} box_cut_tree_t;

typedef struct box_cut_scan_t {
    ecs_map_t roots, members, changed, watched;
    bool updating;
} box_cut_scan_t;

static void box_cut_clear_tree(box_cut_scan_t *scan, box_cut_tree_t *tree)
{
    const box_cut_target_t *targets = ecs_vec_first(&tree->targets);
    for (int i = 0; i < ecs_vec_count(&tree->targets); i++) {
        ecs_map_val_t *refs = ecs_map_get(&scan->members, targets[i].entity);
        if (!--*refs) {
            ecs_map_remove(&scan->members, targets[i].entity);
        }
    }
    ecs_vec_clear(&tree->targets);
}

static void box_cut_scan(const ecs_world_t *w, ecs_entity_t e, box_cut_scan_t *scan,
    ecs_vec_t *targets)
{
    int index = ecs_vec_count(targets);
    box_cut_target_t *t = ecs_vec_append_t(NULL, targets, box_cut_target_t);
    t->entity = e;
    (*ecs_map_ensure(&scan->members, e))++;
    vec3 center, size;
    t->mesh = box_cut_mesh(w, e, center, size) != NULL;
    if (t->mesh) {
        WorldTransform tr = box_cut_transform(w, e);
        box_cut_bounds(&tr, center, size, t->lo, t->hi);
    }
    ecs_iter_t it = ecs_children(w, e);
    while (ecs_children_next(&it)) {
        for (int i = 0; i < it.count; i++) {
            box_cut_scan(w, it.entities[i], scan, targets);
        }
    }
    ecs_vec_get_t(targets, box_cut_target_t, index)->next = ecs_vec_count(targets);
}

static void box_cut_prune(box_cut_scan_t *scan)
{
    ecs_vec_t unused;
    ecs_vec_init_t(NULL, &unused, ecs_entity_t, 0);
    ecs_map_iter_t it = ecs_map_iter(&scan->roots);
    while (ecs_map_next(&it)) {
        box_cut_tree_t *tree = ecs_map_ptr(&it);
        if (!tree->used) {
            box_cut_clear_tree(scan, tree);
            ecs_vec_fini_t(NULL, &tree->targets, box_cut_target_t);
            *ecs_vec_append_t(NULL, &unused, ecs_entity_t) = ecs_map_key(&it);
        }
        tree->used = false;
    }
    for (int i = 0; i < ecs_vec_count(&unused); i++) {
        ecs_map_remove_free(&scan->roots, *ecs_vec_get_t(&unused, ecs_entity_t, i));
    }
    ecs_vec_fini_t(NULL, &unused, ecs_entity_t);
    ecs_map_clear(&scan->changed);
}

static void box_cut_collect(const ecs_world_t *w,
    ecs_entity_t root,
    box_cut_pair_t pair,
    const vec4 *v,
    ecs_vec_t *pairs,
    box_cut_scan_t *scan)
{
    box_cut_tree_t *tree = ecs_map_get_deref(&scan->roots, box_cut_tree_t, root);
    if (!tree) {
        tree = ecs_map_ensure_alloc_t(&scan->roots, box_cut_tree_t, root);
        ecs_vec_init_t(NULL, &tree->targets, box_cut_target_t, 0);
        tree->dirty = true;
        tree->used = false;
    }
    if (!tree->used) {
        tree->used = true;
        box_cut_watch(&scan->watched, w, root);
        for (ecs_entity_t p = root; !tree->dirty && p; p = ecs_get_parent(w, p)) {
            tree->dirty = ecs_map_get(&scan->changed, p) != NULL;
        }
        if (tree->dirty) {
            box_cut_clear_tree(scan, tree);
            box_cut_scan(w, root, scan, &tree->targets);
            tree->dirty = false;
        }
    }
    const box_cut_target_t *targets = ecs_vec_first(&tree->targets);
    for (int i = 0; i < ecs_vec_count(&tree->targets);) {
        const box_cut_target_t *t = &targets[i];
        if (t->entity == pair.source) {
            i = t->next;
            continue;
        }
        i++;
        if (t->mesh && t->hi[0] >= v[3][0] && t->lo[0] <= v[4][0] &&
            t->hi[1] >= v[3][1] && t->lo[1] <= v[4][1] &&
            t->hi[2] >= v[3][2] && t->lo[2] <= v[4][2]) {
            pair.target = t->entity;
            *ecs_vec_append_t(NULL, pairs, box_cut_pair_t) = pair;
        }
    }
}

static void box_cut_color(float *out, rgb c)
{
    out[0] = c.r / 255.f;
    out[1] = c.g / 255.f;
    out[2] = c.b / 255.f;
}

static void box_cut_detail(const ecs_world_t *w, ecs_entity_t e, vec4 *v)
{
    const Courses *c = ecs_get(w, e, Courses);
    const Tiles *t = ecs_get(w, e, Tiles);
    if (c && box_courses_baked(w, e)) {
        c = NULL;
    }
    const Cutout *cut = ecs_get(w, e, Cutout);
    v[0][3] = cut && cut->hidden;
    if (c || t) {
        WorldTransform tr = box_cut_transform(w, e);
        box_cut_matrix(&tr, v + 1);
    }
    if (c) {
        v[0][1] = 1 + c->pattern;
        v[0][2] = (uint32_t)c->seed % 65521u;
        box_cut_color(v[4], c->stone);
        box_cut_color(v[5], c->infill);
        box_cut_color(v[6], c->frame);
        box_cut_color(v[7], c->accent);
        glm_vec4_copy((vec4){ c->height, c->length, c->jitter, c->relief }, v[8]);
        glm_vec4_copy((vec4){ c->bevel, c->joint, c->shade, c->keep }, v[9]);
        glm_vec4_copy((vec4){ c->spacing, c->brace, c->floors, c->margin }, v[10]);
        const Shell *shell = ecs_get(w, e, Shell);
        if (shell) {
            v[4][3] = shell->height;
            const PlanPoint *points = ecs_vec_first(&shell->footprint);
            for (int i = 0; i < ecs_vec_count(&shell->footprint); i++) {
                v[5][3] = fmaxf(v[5][3], fabsf(points[i].x));
                v[6][3] = fmaxf(v[6][3], fabsf(points[i].z));
            }
        }
    } else if (t) {
        v[0][1] = 7 + t->pattern;
        v[0][2] = (uint32_t)t->seed % 65521u;
        const Roof *roof = ecs_get(w, e, Roof);
        if (roof && roof->round) {
            v[10][0] = cosf(roof->pitch);
        }
        box_cut_color(v[4], t->color);
        box_cut_color(v[7], t->accent);
        glm_vec4_copy((vec4){ t->size[0], t->size[1], t->jitter, t->lift }, v[8]);
        glm_vec4_copy((vec4){ t->gap, t->shade, t->accent_chance, t->base_shade }, v[9]);
    }
}

static void box_cut_source(ecs_world_t *w,
    ecs_entity_t shape,
    const Cutout *cut,
    box_cut_pair_t pair,
    ecs_entity_t root,
    ecs_vec_t *records,
    ecs_vec_t *pairs,
    box_cut_scan_t *scan)
{
    pair.first = ecs_vec_count(records);
    pair.count = box_cut_record(w, shape, cut, records);
    if (ecs_has(w, shape, ShapeMesh)) {
        box_cut_watch(&scan->watched, w, shape);
    }
    if (pair.count) {
        box_cut_collect(w, root, pair, (vec4 *)ecs_vec_first(records) + pair.first, pairs,
            scan);
        return;
    }
    ecs_iter_t children = ecs_children(w, shape);
    while (ecs_children_next(&children)) {
        for (int i = 0; i < children.count; i++) {
            ecs_entity_t child = children.entities[i];
            if (child != pair.source && !ecs_has_id(w, child, EcsDisabled)) {
                box_cut_source(w, child, cut, pair, root, records, pairs, scan);
            }
        }
    }
}

static bool box_cut_geometry(const ecs_world_t *w, ecs_entity_t e, ecs_entity_t skip)
{
    if (e == skip) {
        return false;
    }
    if (ecs_has(w, e, ShapeMesh)) {
        return true;
    }
    ecs_iter_t it = ecs_children(w, e);
    while (ecs_children_next(&it)) {
        for (int i = 0; i < it.count; i++) {
            if (box_cut_geometry(w, it.entities[i], skip)) {
                ecs_iter_fini(&it);
                return true;
            }
        }
    }
    return false;
}

static void box_cuts_changed(ecs_iter_t *it)
{
    if (ecs_is_fini(it->world)) {
        return;
    }
    BoxCutTable *table = ecs_singleton_get_mut(it->world, BoxCutTable);
    box_cut_scan_t *scan = it->ctx;
    if (!table || scan->updating) {
        return;
    }
    ecs_id_t id = it->event_id;
    bool parent = ECS_IS_PAIR(id);
    bool mesh = id == ecs_id(ShapeMesh);
    if (!parent && !mesh && id != ecs_id(Position) && id != ecs_id(Rotation) &&
        id != ecs_id(Scale) && id != ecs_id(WorldTransform)) {
        table->dirty = true;
        return;
    }
    for (int i = 0; i < it->count; i++) {
        ecs_entity_t e = it->entities[i];
        if (!(mesh && it->event != EcsOnSet) && !ecs_map_get(&scan->watched, e) &&
            !ecs_map_get(&scan->members, e) &&
            !(parent && ecs_map_get(&scan->members, ecs_pair_second(it->world, id)))) {
            continue;
        }
        table->dirty = true;
        if (!ecs_map_count(&scan->roots)) {
            continue;
        }
        ecs_map_ensure(&scan->changed, e);
        for (ecs_entity_t p = e; p; p = ecs_get_parent(it->world, p)) {
            box_cut_tree_t *tree = ecs_map_get_deref(&scan->roots, box_cut_tree_t, p);
            if (tree) {
                tree->dirty = true;
            }
        }
    }
}

static void box_cut_bins(ecs_vec_t *data, int at, int count)
{
    if (count < 5) {
        return;
    }
    int groups = (count + 23) / 24;
    vec4 *bins = box_cut_append(data, 2 + groups * 16);
    const vec4 *bounds = (const vec4 *)ecs_vec_first(data) + at;
    for (int axis = 0; axis < 3; axis++) {
        float lo = bounds[0][axis], hi = bounds[1][axis];
        for (int i = 1; i < count; i++) {
            lo = fminf(lo, bounds[i * 2][axis]);
            hi = fmaxf(hi, bounds[i * 2 + 1][axis]);
        }
        float scale = 16 / fmaxf(0.001f, hi - lo);
        bins[0][axis] = lo;
        bins[1][axis] = scale;
        for (int i = 0; i < count; i++) {
            float a = (bounds[i * 2][axis] - lo) * scale;
            float b = (bounds[i * 2 + 1][axis] - lo) * scale;
            int first = glm_clamp(a - 0.001f, 0, 15);
            int last = glm_clamp(b + 0.001f, 0, 15);
            for (int k = first; k <= last; k++) {
                bins[2 + i / 24 * 16 + k][axis] += 1u << (i % 24);
            }
        }
    }
}

enum { BoxCutHeader = 11 };

static void box_cut_slots(ecs_world_t *w, BoxCutTable *table, box_cut_pair_t *a, int n)
{
    int old = ecs_vec_count(&table->targets), count = 0;
    ecs_entity_t *targets = ecs_vec_first(&table->targets);
    bool *used = old ? ecs_os_calloc_n(bool, old) : NULL;
    for (int i = 0; i < n; i++) {
        ecs_entity_t e = a[i].target;
        if (i && a[i - 1].target == e) {
            continue;
        }
        const ShapeMesh *shape = ecs_get(w, e, ShapeMesh);
        if (!shape) {
            continue;
        }
        count++;
        if (shape->cuts) {
            uint32_t slot = (shape->cuts - 1) / BoxCutHeader;
            if (slot < (uint32_t)old && targets[slot] == e) {
                a[i].header = 1 + slot * BoxCutHeader;
                used[slot] = true;
            }
        }
    }
    for (int i = 0; i < old; i++) {
        if (!used[i] && targets[i]) {
            ecs_entity_t e = targets[i];
            ShapeMesh *shape = ecs_is_alive(w, e) ? ecs_get_mut(w, e, ShapeMesh) : NULL;
            if (shape && shape->cuts) {
                shape->cuts = 0;
                ecs_modified(w, e, ShapeMesh);
            }
            targets[i] = 0;
        }
    }
    ecs_os_free(used);
    while (old && !targets[old - 1]) {
        old--;
    }
    int slots = old > 2 * count ? count : (old > count ? old : count);
    if (slots < old) {
        old = 0;
        for (int i = 0; i < n; i++) {
            a[i].header = 0;
        }
    }
    ecs_vec_set_count_t(NULL, &table->targets, ecs_entity_t, slots);
    targets = ecs_vec_first(&table->targets);
    if (slots > old) {
        memset(targets + old, 0, (slots - old) * sizeof(ecs_entity_t));
    }
    box_cut_append(&table->data, 1 + slots * BoxCutHeader);
}

static void box_cuts_update(ecs_iter_t *it)
{
    ecs_world_t *w = it->world;
    BoxCutTable *table = ecs_singleton_get_mut(w, BoxCutTable);
    if (!table->dirty) {
        return;
    }
    box_cut_scan_t *scan = it->ctx;
    scan->updating = true;
    ecs_map_t *watched = &scan->watched;
    ecs_map_clear(watched);
    ecs_vec_t pairs, records;
    ecs_vec_init_t(NULL, &pairs, box_cut_pair_t, 0);
    ecs_vec_init_t(NULL, &records, vec4, 0);
    ecs_id_t types[] = { ecs_id(Cutout), ecs_id(Tiles), ecs_id(Courses) };
    for (int t = 0; t < 3; t++) {
        ecs_iter_t q = ecs_each_id(w, types[t]);
        while (ecs_each_next(&q)) {
            for (int i = 0; i < q.count; i++) {
                ecs_entity_t e = q.entities[i];
                if (ecs_has_id(w, e, EcsPrefab) || ecs_has_id(w, e, EcsDisabled)) {
                    continue;
                }
                if (t == 2 && box_courses_baked(w, e)) {
                    continue;
                }
                const Cutout *cut = t ? NULL : ecs_get(w, e, Cutout);
                if (!cut || cut->hidden) {
                    *ecs_vec_append_t(NULL, &pairs, box_cut_pair_t) =
                        (box_cut_pair_t){ .target = e };
                }
                if (cut) {
                    ecs_entity_t shape = cut->shape ? cut->shape : e;
                    if (!ecs_is_alive(w, shape)) {
                        continue;
                    }
                    box_cut_pair_t pair = { .source = e };
                    ecs_entity_t root = cut->target;
                    if (!root) {
                        ecs_entity_t parent = ecs_get_parent(w, e);
                        root = parent;
                        while (root && !ecs_has(w, root, ShapeMesh) && !ecs_has(w, root, Path3D)) {
                            root = ecs_get_parent(w, root);
                        }
                        if (!root) {
                            root = parent;
                            while (root && !box_cut_geometry(w, root, e)) {
                                root = ecs_get_parent(w, root);
                            }
                        }
                    }
                    if (root && ecs_is_alive(w, root)) {
                        box_cut_source(w, shape, cut, pair, root, &records, &pairs, scan);
                    }
                }
            }
        }
    }
    box_cut_prune(scan);
    int n = ecs_vec_count(&pairs);
    box_cut_pair_t *a = ecs_vec_first(&pairs);
    if (n > 1) {
        qsort(a, n, sizeof(*a), box_cut_compare);
    }
    ecs_vec_clear(&table->data);
    ecs_vec_clear(&table->sources);
    box_cut_slots(w, table, a, n);
    for (int i = 0; i < ecs_vec_count(&table->masks); i++) {
        ecs_vec_get_t(&table->masks, box_cut_mask_t, i)->layer = 0;
    }
    for (int i = 0; i < n; i++) {
        if (!a[i].count) {
            continue;
        }
        vec4 *record = (vec4 *)ecs_vec_first(&records) + a[i].first;
        if (record[3][3] == 9) {
            int index = (int)record[7][2];
            box_cut_mask_t *mask = ecs_vec_get_t(&table->masks, box_cut_mask_t, index);
            if (!mask->layer) {
                mask->layer = ecs_vec_count(&table->data);
                memcpy(box_cut_append(&table->data, 1024), mask->distance, sizeof(mask->distance));
            }
        }
    }
    int first = ecs_vec_count(&table->data);
    int total = ecs_vec_count(&records);
    if (total) {
        vec4 *dst = box_cut_append(&table->data, total);
        memcpy(dst, ecs_vec_first(&records), total * sizeof(vec4));
        for (int k = 0; k < total; k += 8 + (int)dst[k + 7][3]) {
            if (dst[k + 3][3] == 9) {
                int index = (int)dst[k + 7][2];
                dst[k + 7][2] = ecs_vec_get_t(&table->masks, box_cut_mask_t, index)->layer;
            }
        }
    }
    ecs_entity_t *targets = ecs_vec_first(&table->targets);
    int slot = 0;
    for (int i = 0; i < n;) {
        ecs_entity_t e = a[i].target;
        int start = i;
        while (i < n && a[i].target == e) {
            i++;
        }
        if (!ecs_is_alive(w, e) || !ecs_has(w, e, ShapeMesh)) {
            continue;
        }
        uint32_t at = a[start].header;
        if (!at) {
            while (targets[slot]) {
                slot++;
            }
            targets[slot] = e;
            at = 1 + slot++ * BoxCutHeader;
        }
        box_cut_watch(watched, w, e);
        vec4 *header = (vec4 *)ecs_vec_first(&table->data) + at;
        box_cut_detail(w, e, header);
        int offset = ecs_vec_count(&table->data);
        header[7][3] = offset;
        int count = 0;
        for (int k = start; k < i; k++) {
            if (a[k].count) {
                vec4 *bounds = box_cut_append(&table->data, 2);
                const vec4 *record = (vec4 *)ecs_vec_first(&records) + a[k].first;
                glm_vec3_copy(ECS_CONST_CAST(float *, record[3]), bounds[0]);
                glm_vec3_copy(ECS_CONST_CAST(float *, record[4]), bounds[1]);
                bounds[0][3] = first + a[k].first;
                bounds[1][3] = ecs_vec_count(&table->sources);
                *ecs_vec_append_t(NULL, &table->sources, ecs_entity_t) = a[k].source;
                count++;
            }
        }
        ((vec4 *)ecs_vec_first(&table->data))[at][0] = count;
        box_cut_bins(&table->data, offset, count);
        ShapeMesh *shape = ecs_get_mut(w, e, ShapeMesh);
        if (shape && shape->cuts != at) {
            shape->cuts = at;
            ecs_modified(w, e, ShapeMesh);
        }
    }
    ecs_vec_fini_t(NULL, &pairs, box_cut_pair_t);
    ecs_vec_fini_t(NULL, &records, vec4);
    for (int i = ecs_vec_count(&table->masks) - 1; i >= 0; i--) {
        if (!ecs_vec_get_t(&table->masks, box_cut_mask_t, i)->layer) {
            ecs_vec_remove_t(&table->masks, box_cut_mask_t, i);
        }
    }
    table->dirty = false;
    scan->updating = false;
}

static void box_cut_watch_free(void *ctx)
{
    box_cut_scan_t *scan = ctx;
    box_cut_prune(scan);
    ecs_map_fini(&scan->members);
    ecs_map_fini(&scan->watched);
    ecs_map_fini(&scan->changed);
    ecs_map_fini(&scan->roots);
    ecs_os_free(ctx);
}

static void box_cut_import(ecs_world_t *w)
{
    box_cut_scan_t *scan = ecs_os_calloc_t(box_cut_scan_t);
    ecs_map_init(&scan->members, NULL);
    ecs_map_init(&scan->watched, NULL);
    ecs_map_init(&scan->changed, NULL);
    ecs_map_init(&scan->roots, NULL);
    ECS_COMPONENT_DEFINE(w, BoxCutTable);
    box_owned_hooks(w, BoxCutTable, BOX_OWNED_VEC(BoxCutTable, data, vec4),
        BOX_OWNED_VEC(BoxCutTable, targets, ecs_entity_t),
        BOX_OWNED_VEC(BoxCutTable, sources, ecs_entity_t),
        BOX_OWNED_VEC(BoxCutTable, masks, box_cut_mask_t));
    ecs_singleton_set(w, BoxCutTable, { .dirty = true });
    ecs_id_t inputs[] = { ecs_id(Cutout), ecs_id(Courses), ecs_id(Tiles), ecs_id(ShapeMesh),
        ecs_id(Position), ecs_id(Rotation), ecs_id(Scale), ecs_pair(EcsChildOf, EcsWildcard),
        ecs_id(WorldTransform), EcsDisabled };
    for (size_t i = 0; i < sizeof(inputs) / sizeof(*inputs); i++) {
        ecs_observer(w, { .query.terms = { { .id = inputs[i] } },
                            .query.flags = EcsQueryMatchDisabled | EcsQueryMatchPrefab,
                            .events = { EcsOnAdd, EcsOnRemove, EcsOnSet },
                            .ctx = scan,
                            .callback = box_cuts_changed });
    }
    ecs_system(w, { .entity = ecs_entity(w, { .name = "CollectCuts" }),
                      .phase = EcsPreStore,
                      .ctx = scan,
                      .ctx_free = box_cut_watch_free,
                      .callback = box_cuts_update,
                      .immediate = true });
}
