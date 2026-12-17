static bool box_cut_inside(const vec4 *data, const vec4 *v, const vec3 world)
{
    const float *lo = v[3], *hi = v[4], *s = v[5], *center = v[6], *extra = v[7];
    int kind = (int)lo[3], axis = (int)hi[3] - 1;
    vec3 p, a;
    for (int i = 0; i < 3; i++) {
        if (world[i] < lo[i] || world[i] > hi[i]) {
            return false;
        }
        p[i] = v[i][3] - center[i];
        for (int j = 0; j < 3; j++) {
            p[i] += v[i][j] * world[j];
        }
        if (i == axis) {
            if (extra[0] > 0 && fabsf(p[i]) > extra[0] * 0.5f) {
                return false;
            }
            p[i] = 0;
        }
        if (fabsf(p[i]) > s[i]) {
            return false;
        }
        a[i] = p[i] / fmaxf(s[i], 1e-6f);
    }
    if (kind == 1 || kind == 2) {
        float h = (p[1] - s[1] + s[3]) / fmaxf(1e-6f, s[3]), x = fabsf(a[0]);
        return h <= 0 || (kind == 1 ? h * h + x * x <= 1 : 3 * h * h + (1 + x) * (1 + x) <= 4);
    }
    if (kind == 3) {
        return a[0] * a[0] + a[2] * a[2] <= 1;
    }
    if (kind == 4) {
        return glm_vec3_norm2(a) <= 1;
    }
    if (kind == 5) {
        return hypotf(a[0], a[2]) <= (1 - a[1]) * 0.5f;
    }
    if (kind == 6) {
        return (1 + a[1]) * s[3] <= 2 * ceilf((1 - a[2]) * 0.5f * s[3]);
    }
    if (kind == 9) {
        int u = (axis + 1) % 3, b = (axis + 2) % 3;
        float x = glm_clamp(31.5f + p[u] * 32 / fmaxf(1e-6f, s[u] - extra[1]), 0, 63);
        float y = glm_clamp(31.5f + p[b] * 32 / fmaxf(1e-6f, s[b] - extra[1]), 0, 63);
        int ix = glm_min((int)x, 62), iy = glm_min((int)y, 62);
        const float *d = (const float *)(data + (int)extra[2]) + iy * 64 + ix;
        float inside =
            glm_lerp(glm_lerp(d[0], d[1], x - ix), glm_lerp(d[64], d[65], x - ix), y - iy);
        return inside <= extra[1];
    }
    if (kind == 10) {
        float radial = fmaxf(0, hypotf(p[0], p[2]) - s[3]);
        return radial * radial + p[1] * p[1] <= s[1] * s[1];
    }
    if (kind == 7 || kind == 8) {
        float x = p[0] + center[0], z = p[2] + center[2];
        float d = FLT_MAX;
        bool inside = false;
        if (kind == 8) {
            d = (1 - hypotf(a[0], a[2])) * fminf(s[0], s[2]);
            inside = d >= 0;
        } else {
            for (int i = 0; i < (int)extra[3]; i++) {
                const float *e = v[8 + i];
                float dx = e[2] - e[0], dz = e[3] - e[1], bx = x - e[0], bz = z - e[1];
                if ((e[1] > z) != (e[3] > z) && bx < dx * bz / dz) {
                    inside = !inside;
                }
                if (extra[2] != 1 || fabsf(dx) >= fabsf(dz)) {
                    float f =
                        glm_clamp((bx * dx + bz * dz) / fmaxf(1e-6f, dx * dx + dz * dz), 0, 1);
                    d = fminf(d, hypotf(bx - dx * f, bz - dz * f));
                }
            }
        }
        return (inside || (kind == 7 && d <= extra[1])) && p[1] + center[1] <= s[3] + center[3] * d + extra[1];
    }
    return true;
}

bool box_cut_contains(const ecs_world_t *w, uint32_t offset, const vec3 world)
{
    return box_cut_contains_except(w, offset, world, 0);
}

bool box_cut_contains_except(
    const ecs_world_t *w, uint32_t offset, const vec3 world, ecs_entity_t ignore)
{
    const BoxCutTable *table = offset ? ecs_singleton_get(w, BoxCutTable) : NULL;
    if (!table || offset >= (uint32_t)ecs_vec_count(&table->data)) {
        return false;
    }
    const vec4 *data = ecs_vec_first(&table->data);
    if (data[offset][3]) {
        return true;
    }
    const vec4 *v = data + (int)data[offset + 7][3];
    for (int i = 0; i < (int)data[offset][0]; i++) {
        if (box_cut_inside(data, data + (int)v[0][3], world)) {
            if (ignore) {
                ecs_entity_t source = *ecs_vec_get_t(&table->sources, ecs_entity_t, (int)v[1][3]);
                while (source && source != ignore && ecs_is_alive(w, source)) {
                    source = ecs_get_parent(w, source);
                }
                if (source == ignore) {
                    v += 2;
                    continue;
                }
            }
            return true;
        }
        v += 2;
    }
    return false;
}

typedef struct box_cut_mask_t {
    uint64_t key;
    int layer, refs;
    float distance[64 * 64];
} box_cut_mask_t;

static int box_cut_project(
    BoxCutTable *table, const ShapeMesh *shape, const box_mesh_t *m, int axis, vec3 size)
{
    uint64_t key = box_hash_bytes(BOX_HASH_SEED, &axis, sizeof(axis));
    key = box_hash_bytes(key, size, sizeof(vec3));
    key = box_hash_bytes(key, m->vertices, m->vertex_count * sizeof(box_vertex_t));
    key = box_hash_bytes(key, m->indices, m->index_count * sizeof(uint32_t));
    for (int i = 0; i < ecs_vec_count(&table->masks); i++) {
        box_cut_mask_t *mask = ecs_vec_get_t(&table->masks, box_cut_mask_t, i);
        if (mask->key == key) {
            mask->refs++;
            return i;
        }
    }
    bool inside[64 * 64] = { 0 };
    int n = m->index_count ? m->index_count : m->vertex_count;
    int u = (axis + 1) % 3, v = (axis + 2) % 3;
    for (int i = 0; i + 2 < n; i += 3) {
        vec2 p[3], lo = { 64, 64 }, hi = { 0, 0 };
        for (int j = 0; j < 3; j++) {
            const float *pos = m->vertices[m->index_count ? m->indices[i + j] : i + j].position;
            for (int k = 0; k < 2; k++) {
                int a = k ? v : u;
                p[j][k] = 64 * (pos[a] - m->min[a]) / fmaxf(1e-7f, m->max[a] - m->min[a]);
                if (shape->scale[a] < 0) {
                    p[j][k] = 64 - p[j][k];
                }
                lo[k] = fminf(lo[k], p[j][k]);
                hi[k] = fmaxf(hi[k], p[j][k]);
            }
        }
        vec2 ab, ac;
        glm_vec2_sub(p[1], p[0], ab);
        glm_vec2_sub(p[2], p[0], ac);
        float det = glm_vec2_cross(ab, ac);
        if (fabsf(det) < 1e-7f) {
            continue;
        }
        for (int y = (int)fmaxf(0, lo[1]); y < fminf(64, hi[1]); y++) {
            for (int x = (int)fmaxf(0, lo[0]); x < fminf(64, hi[0]); x++) {
                vec2 d = { x + 0.5f - p[0][0], y + 0.5f - p[0][1] };
                float s = glm_vec2_cross(d, ac) / det, t = glm_vec2_cross(ab, d) / det;
                if (s >= 0 && t >= 0 && s + t <= 1) {
                    inside[y * 64 + x] = true;
                }
            }
        }
    }
    box_cut_mask_t *mask = NULL;
    for (int i = 0; i < ecs_vec_count(&table->masks); i++) {
        box_cut_mask_t *previous = ecs_vec_get_t(&table->masks, box_cut_mask_t, i);
        if (!previous->layer && !previous->refs) {
            mask = previous;
            break;
        }
    }
    if (!mask) {
        mask = ecs_vec_append_t(NULL, &table->masks, box_cut_mask_t);
    }
    mask->refs = 1;
    mask->key = key;
    mask->layer = 0;
    float dx = size[u] / 32, dy = size[v] / 32;
    float *d = mask->distance;
    for (int i = 0; i < 4096; i++) {
        int x = i % 64, y = i / 64;
        bool edge_x = (x ? inside[i - 1] : false) != inside[i] ||
                      (x < 63 ? inside[i + 1] : false) != inside[i];
        bool edge_y = (y ? inside[i - 64] : false) != inside[i] ||
                      (y < 63 ? inside[i + 64] : false) != inside[i];
        d[i] = fminf(edge_x ? dx * 0.5f : 1e6f, edge_y ? dy * 0.5f : 1e6f);
    }
    float diagonal = hypotf(dx, dy);
    for (int step = 1; step >= -1; step -= 2) {
        for (int j = 0; j < 4096; j++) {
            int i = step == 1 ? j : 4095 - j;
            int x = j % 64;
            if (x) {
                d[i] = fminf(d[i], d[i - step] + dx);
            }
            if (j >= 64) {
                d[i] = fminf(d[i], d[i - step * 64] + dy);
                if (x) {
                    d[i] = fminf(d[i], d[i - step * 65] + diagonal);
                }
                if (x < 63) {
                    d[i] = fminf(d[i], d[i - step * 63] + diagonal);
                }
            }
        }
    }
    for (int i = 0; i < 4096; i++) {
        if (inside[i]) {
            d[i] = -d[i];
        }
    }
    return ecs_vec_count(&table->masks) - 1;
}
