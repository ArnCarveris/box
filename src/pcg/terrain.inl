typedef struct PcgWaterMesh {
    uint64_t hash;
} PcgWaterMesh;

static ECS_COMPONENT_DECLARE(PcgWaterMesh);

static bool pcg_entity_rules(const ecs_world_t *w, const box_pcg_area_t *a)
{
    const box_pcg_prod_t *p = ecs_vec_first(&a->program.prods);
    if (a->stations_revision) {
        return false;
    }
    const PcgArea *config = ecs_get(w, a->entity, PcgArea);
    if (a->program.variants || (config && config->exclusive)) {
        return true;
    }
    if (!ecs_vec_count(&a->program.prods) || ecs_has(w, a->entity, Path3D)) {
        return true;
    }
    for (int i = 0; i < ecs_vec_count(&a->program.prods); i++) {
        if (p[i].when.claims || p[i].when.within ||
            (p[i].when.check_water && ecs_count_id(w, ecs_id(TerrainWater))) ||
            p[i].placement.water || p[i].mode == ScatterRandom) {
            return true;
        }
        for (int j = 0; j < p[i].when.relation_count; j++) {
            ecs_entity_t type = p[i].when.relations[j].kind;
            if (type && ecs_is_alive(w, type) && ecs_has(w, type, EcsScript)) {
                return true;
            }
        }
        if (p[i].emit.prefab && ecs_has(w, p[i].emit.prefab, EcsScript)) {
            return true;
        }
        for (int j = 0; j < BOX_PCG_ITEMS && p[i].place.items[j].prefab; j++) {
            if (ecs_has(w, p[i].place.items[j].prefab, EcsScript)) {
                return true;
            }
        }
    }
    return false;
}

static void pcg_water_point(Mesh3 *m, float x, float y, float z)
{
    glm_vec3_copy((vec3){ x, y, z }, *ecs_vec_append_t(NULL, &m->vertices, vec3));
    glm_vec3_copy((vec3){ 0, 1, 0 }, *ecs_vec_append_t(NULL, &m->normals, vec3));
    glm_vec2_copy((vec2){ x, z }, *ecs_vec_append_t(NULL, &m->uvs, vec2));
}

static void pcg_water_face(Mesh3 *m, int a, int b, int c)
{
    const vec3 *v = ecs_vec_first(&m->vertices);
    bool flip =
        (v[b][0] - v[a][0]) * (v[c][2] - v[a][2]) > (v[b][2] - v[a][2]) * (v[c][0] - v[a][0]);
    *ecs_vec_append_t(NULL, &m->indices, uint32_t) = a;
    *ecs_vec_append_t(NULL, &m->indices, uint32_t) = flip ? c : b;
    *ecs_vec_append_t(NULL, &m->indices, uint32_t) = flip ? b : c;
}

static float pcg_water_height(
    ecs_world_t *w, ecs_entity_t e, ecs_entity_t shape, const TerrainWater *t)
{
    pcg_pose_t p = pcg_pose(w, shape);
    float y = t->height + pcg_pose(w, e).y - p.y;
    if (t->target == TargetGround) {
        for (ecs_entity_t a = e; a; a = ecs_get_parent(w, a)) {
            float h;
            if (ecs_has(w, a, Terrain) && pcg_height(w, a, p.x, p.z, &h)) {
                y = h + t->height - p.y;
                break;
            }
        }
    }
    return y;
}

typedef struct pcg_water_row_t {
    vec2 edge[2];
    float height;
    bool dense;
} pcg_water_row_t;

static bool pcg_water_flat(const pcg_water_row_t *a, const pcg_water_row_t *b)
{
    if (a->height != b->height) {
        return false;
    }
    for (int side = 0; side < 2; side++) {
        float x = b->edge[side][0] - a->edge[side][0];
        float z = b->edge[side][1] - a->edge[side][1];
        if (x * (a->edge[1][1] - a->edge[0][1]) <= z * (a->edge[1][0] - a->edge[0][0]) ||
            x * (b->edge[1][1] - b->edge[0][1]) <= z * (b->edge[1][0] - b->edge[0][0])) {
            return false;
        }
    }
    return true;
}

static void pcg_water_strip(Mesh3 *mesh, const pcg_water_row_t *rows, int count, int columns)
{
    int last = 0, previous = 0;
    for (int i = 0; i < count; i++) {
        const pcg_water_row_t *row = rows + i;
        int n = row->dense ? columns : 1;
        int at = ecs_vec_count(&mesh->vertices);
        const float *a = row->edge[0], *b = row->edge[1];
        pcg_water_point(mesh, a[0], row->height, a[1]);
        for (int j = 1; j < n; j++) {
            float t = (float)j / n;
            pcg_water_point(mesh, glm_lerp(a[0], b[0], t), row->height, glm_lerp(a[1], b[1], t));
        }
        pcg_water_point(mesh, b[0], row->height, b[1]);
        if (i) {
            int u = 0, v = 0;
            while (u < previous || v < n) {
                if ((u + 1) * n <= (v + 1) * previous) {
                    pcg_water_face(mesh, last + u, last + u + 1, at + v);
                    u++;
                } else {
                    pcg_water_face(mesh, at + v, last + u, at + v + 1);
                    v++;
                }
            }
        }
        last = at;
        previous = n;
    }
}

static int pcg_water_linear_end(const pcg_sections_t *sections, const TerrainWater *water,
    int knot, int steps)
{
    const box_path_arc_t *arc = sections->arc;
    const vec3 *c = arc->cubics[knot - 1];
    if (!(arc->total > 0) || (sections->count && water->section != SectionUniform) ||
        (water->target == TargetPath && c[0][1] != c[3][1]) || !pcg_linear_segment(c)) {
        return 0;
    }

    float end = arc->anchors[knot];
    int next = (int)ceilf((end / arc->total) * steps);
    while (next > 0 && arc->total * (next - 1) / steps >= end) {
        next--;
    }
    if (knot < arc->count) {
        const vec3 *b = arc->cubics[knot];
        float x = c[3][0] - c[0][0], z = c[3][2] - c[0][2];
        float dx = b[1][0] - b[0][0], dz = b[1][2] - b[0][2];
        if (x * dz != z * dx || x * dx + z * dz <= 0) {
            next--;
        }
    }
    return next;
}

static void pcg_water_mesh(
    ecs_world_t *w, ecs_entity_t shape, const TerrainWater *t, Mesh3 *m, int stride, float y)
{
    const Ellipse *oval = ecs_get(w, shape, Ellipse);
    const Rectangle *rect = ecs_get(w, shape, Rectangle);
    const box_path_arc_t *arc = box_path_arc_get(w, shape);
    if (arc && arc->valid && (!arc->closed || t->width > 0)) {
        int steps = glm_clamp(ceilf(arc->total * 5 / stride), 1, 16384);
        pcg_sections_t sections = pcg_sections(w, shape, arc, pcg_component(w, shape, ecs_id(PcgSpan)));
        float width = sections.width;
        int columns = glm_clamp(ceilf(fmaxf(width, t->width) * 4 / stride), 2, 32);
        pcg_water_row_t *rows = ecs_os_malloc_n(pcg_water_row_t, steps + arc->count + 1);
        int sample = 0, knot = 1, count = 0;
        while (sample <= steps) {
            float station = arc->total * sample / steps;
            if (knot < arc->count && arc->anchors[knot] < station) {
                station = arc->anchors[knot++];
            } else {
                if (knot < arc->count && arc->anchors[knot] == station) {
                    knot++;
                }
                sample++;
            }
            if (station == arc->anchors[knot - 1]) {
                int end = pcg_water_linear_end(&sections, t, knot, steps);
                sample = sample > end ? sample : end;
            }
            PcgSection s = pcg_section_at(&sections, station);
            float size = pcg_water_width(t, width, s.width);
            float h = t->target == TargetPath ? s.position[1] + t->height : y;
            float dx = sinf(s.yaw), dz = cosf(s.yaw);
            float half = size * 0.5f;
            pcg_water_row_t *row = &rows[count++];
            *row = (pcg_water_row_t){
                .edge = { { s.position[0] - half * dx, s.position[2] - half * dz },
                          { s.position[0] + half * dx, s.position[2] + half * dz } },
                .height = h
            };
            if (row != rows && !pcg_water_flat(row - 1, row)) {
                row[-1].dense = row->dense = true;
            }
        }
        pcg_water_strip(m, rows, count, columns);
        ecs_os_free(rows);
        for (int i = 0; !arc->closed && i < 2; i++) {
            PcgSection s = pcg_section_at(&sections, i * arc->total);
            float radius = pcg_water_width(t, width, s.width) / 2;
            float h = t->target == TargetPath ? s.position[1] + t->height : y;
            int start = ecs_vec_count(&m->vertices);
            pcg_water_point(m, s.position[0], h, s.position[2]);
            int n = glm_max(8, 2 * columns);
            for (int j = 0; j <= n; j++) {
                float angle = s.yaw + (i ? 1 : -1) * GLM_PI * j / n;
                pcg_water_point(m, s.position[0] + radius * sinf(angle), h,
                    s.position[2] + radius * cosf(angle));
                if (j) {
                    pcg_water_face(m, start, start + j, start + j + 1);
                }
            }
        }
    } else if (oval || rect || (arc && arc->valid)) {
        int n = oval   ? glm_max(8, 64 / stride)
                : rect ? 4
                       : glm_clamp(ceilf(arc->total * 3 / stride), 3, 2048);
        vec4 *points = ecs_os_calloc_n(vec4, n);
        float sum = 0;
        for (int i = 0; i < n; i++) {
            float angle = 2 * GLM_PI * i / n;
            if (oval) {
                points[i][0] = oval->radius[0] * cosf(angle);
                points[i][1] = oval->radius[1] * sinf(angle);
            } else if (rect) {
                points[i][0] = rect->size[0] * (i == 1 || i == 2 ? 0.5f : -0.5f);
                points[i][1] = rect->size[1] * (i >= 2 ? 0.5f : -0.5f);
            } else {
                vec3 v, d;
                box_path_arc_eval(arc, arc->total * i / n, v, d);
                points[i][0] = v[0];
                points[i][1] = v[2];
            }
        }
        for (int i = 0; i < n; i++) {
            int j = (i + 1) % n;
            sum += points[i][0] * points[j][1] - points[i][1] * points[j][0];
        }
        for (int i = 0; i < n; i++) {
            if (sum < 0 && i < n / 2) {
                vec4 v;
                glm_vec4_copy(points[i], v);
                glm_vec4_copy(points[n - 1 - i], points[i]);
                glm_vec4_copy(v, points[n - 1 - i]);
            }
            pcg_water_point(m, points[i][0], y, points[i][1]);
        }
        ecs_vec_t indices;
        ecs_vec_init_t(NULL, &indices, int, 0);
        if (box_triangulate(points, n, n, &indices)) {
            const int *v = ecs_vec_first(&indices);
            for (int i = 0; i < ecs_vec_count(&indices); i += 3) {
                pcg_water_face(m, v[i], v[i + 1], v[i + 2]);
            }
        }
        ecs_vec_fini_t(NULL, &indices, int);
        ecs_os_free(points);
    }
}

#include "water_tiles.inl"

static void pcg_water_update(ecs_world_t *w)
{
    ecs_vec_t v = pcg_entities(w, ecs_id(TerrainWater));
    for (int i = 0; i < ecs_vec_count(&v); i++) {
        ecs_entity_t e = *ecs_vec_get_t(&v, ecs_entity_t, i);
        TerrainWater t = *ecs_get(w, e, TerrainWater);
        ecs_entity_t shape = t.shape ? t.shape : e;
        if (!ecs_is_alive(w, shape) || !t.material || !ecs_is_alive(w, t.material)) {
            continue;
        }
        uint64_t hash =
            box_terrain_shape_hash(w, shape, box_hash_bytes(BOX_HASH_SEED, &t, sizeof(t)));
        ecs_entity_t ground = pcg_water_ground(w, e);
        float height = pcg_water_height(w, e, shape, &t);
        hash = box_hash_bytes(hash, &height, sizeof(height));
        hash = pcg_water_tiles(w, ground, hash);
        ecs_entity_t child = pcg_output(w, e, ecs_id(TerrainWater), ecs_id(Mesh3), ecs_id(TerrainWater), 0);
        const PcgWaterMesh *old = ecs_get(w, child, PcgWaterMesh);
        bool changed = !old || old->hash != hash;
        ecs_id_t kinds[] = { ecs_id(Rgb), ecs_id(PbrMaterial), ecs_id(Water), ecs_id(WaterWaves),
            ecs_id(WaterCaustics), ecs_id(PbrTextures) };
        for (size_t k = 0; k < sizeof(kinds) / sizeof(*kinds); k++) {
            const void *src = ecs_get_id(w, t.material, kinds[k]);
            const void *dst = ecs_get_id(w, child, kinds[k]);
            int size = ecs_get_type_info(w, kinds[k])->size;
            if (src && (!dst || memcmp(src, dst, size))) {
                ecs_set_id(w, child, kinds[k], size, src);
            } else if (!src && dst) {
                ecs_remove_id(w, child, kinds[k]);
            }
        }
        pcg_position(w, child, pcg_local(pcg_pose(w, e), pcg_pose(w, shape)));
        if (changed) {
            Mesh3 mesh = { 0 };
            pcg_water_init(&mesh);
            pcg_water_stream(w, shape, ground, &t, &mesh, height);
            if (ecs_vec_count(&mesh.indices)) {
                ecs_set_ptr(w, child, Mesh3, &mesh);
            } else {
                ecs_remove(w, child, Mesh3);
            }
            pcg_water_free(&mesh);
            ecs_set(w, child, PcgWaterMesh, { hash });
        }
    }
    ecs_vec_fini_t(NULL, &v, ecs_entity_t);
}
