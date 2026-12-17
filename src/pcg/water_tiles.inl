static void pcg_water_init(Mesh3 *mesh)
{
    ecs_vec_init_t(NULL, &mesh->vertices, vec3, 0);
    ecs_vec_init_t(NULL, &mesh->normals, vec3, 0);
    ecs_vec_init_t(NULL, &mesh->uvs, vec2, 0);
    ecs_vec_init_t(NULL, &mesh->indices, uint32_t, 0);
}

static void pcg_water_free(Mesh3 *mesh)
{
    ecs_vec_fini_t(NULL, &mesh->vertices, vec3);
    ecs_vec_fini_t(NULL, &mesh->normals, vec3);
    ecs_vec_fini_t(NULL, &mesh->uvs, vec2);
    ecs_vec_fini_t(NULL, &mesh->indices, uint32_t);
}

static int pcg_water_clip(vec3 *input, int count, vec3 *output, int axis, float edge, int sign)
{
    int n = 0;
    for (int i = 0; i < count; i++) {
        float *p = input[i], *q = input[(i + 1) % count];
        float a = (p[axis] - edge) * sign, b = (q[axis] - edge) * sign;
        if (a >= 0) {
            glm_vec3_copy(p, output[n++]);
        }
        if ((a > 0 && b < 0) || (a < 0 && b > 0)) {
            glm_vec3_lerp(p, q, a / (a - b), output[n++]);
        }
    }
    return n;
}

static void pcg_water_world_vertices(Mesh3 *mesh, pcg_pose_t frame)
{
    vec3 *v = ecs_vec_first(&mesh->vertices);
    for (int i = 0; i < ecs_vec_count(&mesh->vertices); i++) {
        pcg_pose_t p = pcg_transform(frame, (pcg_pose_t){ v[i][0], v[i][1], v[i][2], 0 });
        glm_vec3_copy((vec3){ p.x, p.y, p.z }, v[i]);
    }
}

typedef struct pcg_water_node_t {
    float bounds[4];
    int begin, end;
} pcg_water_node_t;

static void pcg_water_index(const Mesh3 *mesh, pcg_water_node_t *tree,
    int at, int begin, int end)
{
    pcg_water_node_t *node = &tree[at];
    node->begin = begin;
    node->end = end;
    float *b = node->bounds;
    if (end - begin <= 48) {
        const vec3 *v = ecs_vec_first(&mesh->vertices);
        const uint32_t *indices = ecs_vec_first(&mesh->indices);
        b[0] = b[1] = FLT_MAX;
        b[2] = b[3] = -FLT_MAX;
        for (int i = begin; i < end; i ++) {
            const float *p = v[indices[i]];
            b[0] = fminf(b[0], p[0]);
            b[1] = fminf(b[1], p[2]);
            b[2] = fmaxf(b[2], p[0]);
            b[3] = fmaxf(b[3], p[2]);
        }
    } else {
        int mid = begin + (end - begin) / 6 * 3;
        pcg_water_index(mesh, tree, at * 2, begin, mid);
        pcg_water_index(mesh, tree, at * 2 + 1, mid, end);
        const float *l = tree[at * 2].bounds, *r = tree[at * 2 + 1].bounds;
        b[0] = fminf(l[0], r[0]);
        b[1] = fminf(l[1], r[1]);
        b[2] = fmaxf(l[2], r[2]);
        b[3] = fmaxf(l[3], r[3]);
    }
}

static void pcg_water_window(const Mesh3 *mesh,
    const pcg_water_node_t *tree, int at, int *vertices,
    pcg_pose_t frame,
    const float *rect,
    Mesh3 *result)
{
    const vec3 *v = ecs_vec_first(&mesh->vertices);
    const uint32_t *indices = ecs_vec_first(&mesh->indices);
    if (rect[0] >= rect[2] || rect[1] >= rect[3]) {
        return;
    }
    int begin = 0, end = ecs_vec_count(&mesh->indices);
    if (tree) {
        const float *b = tree[at].bounds;
        if (b[2] < rect[0] || b[3] < rect[1] || b[0] > rect[2] || b[1] > rect[3]) {
            return;
        }
        begin = tree[at].begin;
        end = tree[at].end;
        if (end - begin > 48) {
            pcg_water_window(mesh, tree, at * 2, vertices, frame, rect, result);
            pcg_water_window(mesh, tree, at * 2 + 1, vertices, frame, rect, result);
            return;
        }
    }
    for (int j = begin; j < end; j += 3) {
        const float *p = v[indices[j]], *q = v[indices[j + 1]], *r = v[indices[j + 2]];
        if ((p[0] < rect[0] && q[0] < rect[0] && r[0] < rect[0]) ||
            (p[2] < rect[1] && q[2] < rect[1] && r[2] < rect[1]) ||
            (p[0] > rect[2] && q[0] > rect[2] && r[0] > rect[2]) ||
            (p[2] > rect[3] && q[2] > rect[3] && r[2] > rect[3])) {
            continue;
        }
        if (vertices && p[0] >= rect[0] && p[0] <= rect[2] && p[2] >= rect[1] && p[2] <= rect[3] &&
            q[0] >= rect[0] && q[0] <= rect[2] && q[2] >= rect[1] && q[2] <= rect[3] &&
            r[0] >= rect[0] && r[0] <= rect[2] && r[2] >= rect[1] && r[2] <= rect[3])
        {
            int face[3];
            for (int k = 0; k < 3; k ++) {
                uint32_t index = indices[j + k];
                if (vertices[index] < 0) {
                    const float *a = v[index];
                    pcg_pose_t local = pcg_local(frame, (pcg_pose_t){ a[0], a[1], a[2], 0 });
                    vertices[index] = ecs_vec_count(&result->vertices);
                    pcg_water_point(result, local.x, local.y, local.z);
                }
                face[k] = vertices[index];
            }
            pcg_water_face(result, face[0], face[1], face[2]);
            continue;
        }
        vec3 a[8], b[8];
        for (int k = 0; k < 3; k++) {
            ecs_os_memcpy(a[k], v[indices[j + k]], sizeof(vec3));
        }
        int n = pcg_water_clip(a, 3, b, 0, rect[0], 1);
        n = pcg_water_clip(b, n, a, 2, rect[1], 1);
        n = pcg_water_clip(a, n, b, 0, rect[2], -1);
        n = pcg_water_clip(b, n, a, 2, rect[3], -1);
        int at = ecs_vec_count(&result->vertices);
        for (int k = 0; k < n && n >= 3; k++) {
            pcg_pose_t p = pcg_local(frame, (pcg_pose_t){ a[k][0], a[k][1], a[k][2], 0 });
            pcg_water_point(result, p.x, p.y, p.z);
            if (k > 1) {
                pcg_water_face(result, at, at + k - 1, at + k);
            }
        }
    }
}

static ecs_entity_t pcg_water_ground(const ecs_world_t *w, ecs_entity_t e)
{
    for (; e; e = ecs_get_parent(w, e)) {
        if (ecs_has(w, e, Terrain)) {
            return e;
        }
    }
    return 0;
}

static uint64_t pcg_water_tiles(const ecs_world_t *w, ecs_entity_t ground, uint64_t hash)
{
    if (!ground) {
        return hash;
    }
    int n;
    box_terrain_tile_t *const *tiles = box_terrain_tiles(w, ground, &n);
    for (int i = 0; i < n; i++) {
        const box_terrain_tile_t *tile = tiles[i];
        if (tile->drawn) {
            hash = box_hash_bytes(hash, tile->position, sizeof(tile->position));
            hash = box_hash_bytes(hash, &tile->shape.size, sizeof(float));
        }
    }
    return hash;
}

static void pcg_water_stream(ecs_world_t *w,
    ecs_entity_t shape,
    ecs_entity_t ground,
    const TerrainWater *water,
    Mesh3 *mesh,
    float height)
{
    int n = 0;
    box_terrain_tile_t *const *tiles = ground ? box_terrain_tiles(w, ground, &n) : NULL;
    const Terrain *terrain = ground ? ecs_get(w, ground, Terrain) : NULL;
    if (!terrain || (!n && terrain->extent <= 0 && terrain->extent_z <= 0)) {
        pcg_water_mesh(w, shape, water, mesh, 1, height);
        return;
    }
    pcg_pose_t pose = pcg_pose(w, ground), frame = pcg_pose(w, shape);
    float dx = terrain->extent > 0 ? terrain->extent : FLT_MAX;
    float dz = terrain->extent_z > 0 ? terrain->extent_z : dx;
    float bounds[] = { pose.x - dx, pose.z - dz, pose.x + dx, pose.z + dz };
    if (!n) {
        Mesh3 source = { 0 };
        pcg_water_init(&source);
        pcg_water_mesh(w, shape, water, &source, 1, height);
        pcg_water_world_vertices(&source, frame);
        pcg_water_window(&source, NULL, 0, NULL, frame, bounds, mesh);
        pcg_water_free(&source);
        return;
    }
    for (int level = 0; level < BOX_TERRAIN_LEVELS; level++) {
        Mesh3 source = { 0 };
        pcg_water_init(&source);
        pcg_water_node_t *tree = NULL;
        int *vertices = NULL;
        bool ready = false;
        for (int i = 0; i < n; i++) {
            const box_terrain_tile_t *tile = tiles[i];
            if (!tile->drawn || tile->shape.level != level) {
                continue;
            }
            if (!ready) {
                pcg_water_mesh(w, shape, water, &source, 1 << level, height);
                pcg_water_world_vertices(&source, frame);
                int count = ecs_vec_count(&source.indices);
                if (count > 48) {
                    int size = ecs_vec_count(&source.vertices);
                    vertices = ecs_os_malloc_n(int, size);
                    ecs_os_memset_n(vertices, 0xff, int, size);
                    int leaves = 1;
                    while (leaves * 48 < count) {
                        leaves *= 2;
                    }
                    tree = ecs_os_malloc_n(pcg_water_node_t, 2 * leaves);
                    pcg_water_index(&source, tree, 1, 0, count);
                }
                ready = true;
            }
            float half = tile->shape.size * 0.5f;
            float x = tile->position[0], z = tile->position[2];
            float rect[] = { fmaxf(bounds[0], x - half), fmaxf(bounds[1], z - half),
                fminf(bounds[2], x + half), fminf(bounds[3], z + half) };
            pcg_water_window(&source, tree, 1, vertices, frame, rect, mesh);
        }
        ecs_os_free(vertices);
        ecs_os_free(tree);
        pcg_water_free(&source);
    }
}
