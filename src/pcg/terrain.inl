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
    if (config && config->exclusive) {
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
        int sample = 0, knot = 1;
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
            PcgSection s = pcg_section_at(&sections, station);
            float size = pcg_water_width(t, width, s.width);
            float h = t->target == TargetPath ? s.position[1] + t->height : y;
            float dx = sinf(s.yaw), dz = cosf(s.yaw);
            for (int j = 0; j <= columns; j++) {
                float offset = size * ((float)j / columns - 0.5f);
                int v = ecs_vec_count(&m->vertices);
                pcg_water_point(m, s.position[0] + offset * dx, h, s.position[2] + offset * dz);
                if (v > columns && j) {
                    pcg_water_face(m, v - columns - 2, v - columns - 1, v - 1);
                    pcg_water_face(m, v - 1, v - columns - 1, v);
                }
            }
        }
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
