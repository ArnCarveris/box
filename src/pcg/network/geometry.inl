#include "../../geometry/arch_frame.h"
typedef struct pcg_network_point {
    float x, y, z;
} V;
typedef struct pcg_network_frame {
    V p, d, n;
} Frame;
typedef unsigned VColor;
typedef PcgSite Site;

typedef struct pcg_network_finish {
    VColor frame_color, board, stone_color, trim_color, metal, pane, accent, wall, roof;
} Finish;
static VColor packed(rgb c)
{
    return ((unsigned)c.r << 16) | ((unsigned)c.g << 8) | c.b;
}
static Finish finish3(ecs_world_t *w, ecs_entity_t e)
{
    const PcgFinish *f = e && ecs_is_alive(w, e) ? ecs_get(w, e, PcgFinish) : NULL;
    if (!f) {
        return (Finish){0};
    }
    return (Finish){packed(f->frame),  packed(f->board), packed(f->stone),
                    packed(f->trim),   packed(f->metal), packed(f->glass),
                    packed(f->accent), packed(f->wall),  packed(f->roof)};
}
static V vp(float x, float y, float z)
{
    return (V){x, y, z};
}
static V va(V a, V b)
{
    return vp(a.x + b.x, a.y + b.y, a.z + b.z);
}
static V vs(V a, V b)
{
    return vp(a.x - b.x, a.y - b.y, a.z - b.z);
}
static V vm(V a, float s)
{
    return vp(a.x * s, a.y * s, a.z * s);
}
static V vl(V a, V b, float t)
{
    return va(a, vm(vs(b, a), t));
}
static V vy(V p, float y)
{
    p.y = y;
    return p;
}
static V up(float y)
{
    return vp(0, y, 0);
}
static float vd(V a, V b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}
static V vc(V a, V b)
{
    return vp(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x);
}
static float length3(V a)
{
    return sqrtf(vd(a, a));
}
static float gap(V a, V b)
{
    return hypotf(a.x - b.x, a.z - b.z);
}
static V unit3(V a)
{
    return vm(a, 1 / fmaxf(1e-7f, length3(a)));
}
static V axis(float a)
{
    return vp(cosf(a), 0, sinf(a));
}
static V side3(V d)
{
    return vp(-d.z, 0, d.x);
}
static V center(const Site *s)
{
    return vp(s->x, 0, s->z);
}
static float limit(float v, float l, float h)
{
    return fminf(h, fmaxf(l, v));
}
static float vrand(int i, int j)
{
    double v = sin(i * 127.1 + j * 311.7) * 43758.5453123;
    return (float)(v - floor(v));
}
static VColor shade(VColor c, float v)
{
    VColor r = 0;
    for (int i = 0; i < 24; i += 8) {
        r |= (VColor)limit(((c >> i) & 255) * v, 0, 255) << i;
    }
    return r;
}
static Frame frame(V p, V d)
{
    return (Frame){p, d, side3(d)};
}
static V at(Frame f, float x, float y, float z)
{
    return va(va(f.p, vm(f.d, x)), va(up(y), vm(f.n, z)));
}
static Frame local3(Frame f, float x, float y, float z)
{
    f.p = at(f, x, y, z);
    return f;
}

typedef struct pcg_network_range {
    ecs_entity_t mesh;
    int first_index, end_index;
} RouteRange;

typedef struct pcg_network_grid {
    ecs_world_t *world;
    ecs_entity_t root;
    ecs_map_t cells;
    ecs_vec_t *outputs;
    float size;
    int count;
} MeshGrid;

typedef struct pcg_network_mesh {
    Finish colors;
    Mesh3 mesh;
    float cut;
    MeshGrid *grid;
    ecs_entity_t entity;
    ecs_vec_t *ranges;
    int range;
    bool flat_trim;
} Batch;

static Batch grid_batch(MeshGrid *grid, ecs_world_t *w, ecs_entity_t root,
                        ecs_vec_t *outputs, float cut)
{
    grid->world = w;
    grid->root = root;
    grid->outputs = outputs;
    grid->count = 0;
    ecs_map_init(&grid->cells, NULL);
    return (Batch){.grid = grid, .cut = cut};
}

static Batch *mesh_cell(Batch *b, V point)
{
    MeshGrid *grid = b->grid;
    if (!grid) {
        return b;
    }
    int32_t x = (int32_t)floorf(point.x / grid->size + .5f);
    int32_t z = (int32_t)floorf(point.z / grid->size + .5f);
    uint64_t key = ((uint64_t)(uint32_t)x << 32) | (uint32_t)z;
    Batch *cell = ecs_map_get_deref(&grid->cells, Batch, key);
    if (!cell) {
        cell = ecs_os_calloc_t(Batch);
        ecs_map_insert_ptr(&grid->cells, key, cell);
        cell->cut = b->cut;
        cell->entity = grid->root;
        if (key) {
            ecs_vec_t *outputs = grid->outputs;
            if (grid->count == ecs_vec_count(outputs)) {
                *ecs_vec_append_t(NULL, outputs, ecs_entity_t) = 0;
            }
            ecs_entity_t *id = ecs_vec_get_t(outputs, ecs_entity_t, grid->count++);
            if (!*id || !ecs_is_alive(grid->world, *id)) {
                *id = ecs_new_w_pair(grid->world, EcsChildOf, grid->root);
                ecs_set(grid->world, *id, Position, {0});
            }
            cell->entity = *id;
        }
    }
    return cell;
}

static void vertex(Batch *b, V p, V n, VColor c, int mat, float u, float v)
{
    Mesh3 *m = &b->mesh;
    float *a = (float *)ecs_vec_append_t(NULL, &m->vertices, vec3);
    a[0] = p.x;
    a[1] = p.y;
    a[2] = p.z;
    a = (float *)ecs_vec_append_t(NULL, &m->normals, vec3);
    a[0] = n.x;
    a[1] = n.y;
    a[2] = n.z;
    a = (float *)ecs_vec_append_t(NULL, &m->uvs, vec2);
    a[0] = u;
    a[1] = v;
    a = (float *)ecs_vec_append_t(NULL, &m->data0, vec4);
    a[0] = (c >> 16) / 255.f;
    a[1] = ((c >> 8) & 255) / 255.f;
    a[2] = (c & 255) / 255.f;
    a[3] = mat;
}

static void mesh_panel(Batch *m, V a, V b, V c, V d, VColor color, int mat, float u, float v, float r,
                  float t)
{
    if (m->cut > 0 && fminf(fminf(a.y, b.y), fminf(c.y, d.y)) > m->cut) {
        return;
    }
    V n = unit3(vc(vs(b, a), vs(d, a)));
    if (vd(n, n) < .5f) {
        n = unit3(vc(vs(c, a), vs(d, a)));
    }
    if (vd(n, n) < .5f) {
        return;
    }
    int i = ecs_vec_count(&m->mesh.vertices);
    if (m->cut > 0 && fmaxf(fmaxf(a.y, b.y), fmaxf(c.y, d.y)) > m->cut) {
        V corners[] = {a, b, c, d};
        float xs[] = {u, r, r, u}, ys[] = {v, v, t, t};
        int size = length3(vs(c, d)) < .00001f ? 3 : 4;
        for (int j = 0; j < size; j++) {
            int k = (j + 1) % size;
            V h = corners[j], l = corners[k];
            if (h.y <= m->cut) {
                vertex(m, h, n, color, mat, xs[j], ys[j]);
            }
            if ((h.y < m->cut && l.y > m->cut) || (h.y > m->cut && l.y < m->cut)) {
                float w = (m->cut - h.y) / (l.y - h.y);
                vertex(m, vy(vl(h, l, w), m->cut), n, color, mat, xs[j] + w * (xs[k] - xs[j]),
                       ys[j] + w * (ys[k] - ys[j]));
            }
        }
        int end = ecs_vec_count(&m->mesh.vertices);
        for (int j = i + 2; j < end; j++) {
            *ecs_vec_append_t(NULL, &m->mesh.indices, uint32_t) = i;
            *ecs_vec_append_t(NULL, &m->mesh.indices, uint32_t) = j - 1;
            *ecs_vec_append_t(NULL, &m->mesh.indices, uint32_t) = j;
        }
        return;
    }
    bool vertical = mat == 2 || mat == 6 || mat == 7 || mat == 9 || mat == 10;
    float base = vertical ? .5f * (a.y + b.y) - v : 0;
    vertex(m, a, n, color, mat, u, vertical ? a.y - base : v);
    vertex(m, b, n, color, mat, r, vertical ? b.y - base : v);
    vertex(m, c, n, color, mat, r, vertical ? c.y - base : t);
    vertex(m, d, n, color, mat, u, vertical ? d.y - base : t);
    int indices[] = {0, 1, 2, 0, 2, 3};
    int count = length3(vs(c, d)) < .00001f ? 3 : 6;
    for (int k = 0; k < count; k++) {
        *ecs_vec_append_t(NULL, &m->mesh.indices, uint32_t) = i + indices[k];
    }
}

static void panel(Batch *m, V a, V b, V c, V d, VColor color, int mat, float u, float v, float r,
                  float t)
{
    Batch *cell = mesh_cell(m, vm(va(va(a, b), va(c, d)), .25f));
    int first = ecs_vec_count(&cell->mesh.indices);
    mesh_panel(cell, a, b, c, d, color, mat, u, v, r, t);
    if (m->ranges && ecs_vec_count(&cell->mesh.indices) > first) {
        if (cell->ranges != m->ranges || !ecs_vec_count(m->ranges)) {
            cell->ranges = m->ranges;
            cell->range = ecs_vec_count(m->ranges);
            *ecs_vec_append_t(NULL, m->ranges, RouteRange) = (RouteRange){cell->entity, first, 0};
        }
        ecs_vec_get_t(m->ranges, RouteRange, cell->range)->end_index =
            ecs_vec_count(&cell->mesh.indices);
    }
}

static void quad(Batch *m, V a, V b, V c, V d, VColor col)
{
    panel(m, a, b, c, d, col, 0, 0, 0, 1, 1);
}

static void block(Batch *m, Frame f, float x, float y, float z, float w, float h, float depth,
                  VColor col)
{
    if (w <= 0 || h <= 0 || depth <= 0) {
        return;
    }
    V a = at(f, x - w / 2, y - h / 2, z - depth / 2), b = va(a, vm(f.d, w)),
      d = va(a, vm(f.n, depth)), c = va(b, vm(f.n, depth));
    V A = va(a, up(h)), B = va(b, up(h)), C = va(c, up(h)), D = va(d, up(h));
    quad(m, a, b, c, d, col);
    quad(m, A, D, C, B, col);
    quad(m, d, c, C, D, col);
    quad(m, b, a, A, B, col);
    quad(m, a, d, D, A, col);
    quad(m, c, b, B, C, col);
}

static void trim_block(Batch *m, Frame f, float x, float y, float z, float w, float h,
                       float depth, VColor col)
{
    if (!m->flat_trim) {
        block(m, f, x, y, z, w, h, depth, col);
        return;
    }
    V a = at(f, x - w / 2, y - h / 2, z + depth / 2);
    V b = va(a, vm(f.d, w));
    quad(m, a, b, va(b, up(h)), va(a, up(h)), col);
}

static void tube(Batch *m, V a, V b, float r, float s, VColor col, int sides)
{
    V y = unit3(vs(b, a));
    if (vd(y, y) < .5f) {
        return;
    }
    V x = unit3(vc(y, fabsf(y.y) > .9f ? axis(0) : up(1))), z = vc(y, x), p = x;
    for (int i = 1; i <= sides; i++) {
        float t = i * 2 * PCG_PI / sides;
        V q = va(vm(x, cosf(t)), vm(z, sinf(t)));
        V c = va(b, vm(q, s)), d = va(b, vm(p, s));
        quad(m, va(a, vm(p, r)), va(a, vm(q, r)), c, d, col);
        if (s > 0) {
            quad(m, b, d, c, c, col);
        }
        p = q;
    }
}
static void beam(Batch *m, V a, V b, float r, VColor col)
{
    tube(m, a, b, r, r, col, 5);
}
static void gem(Batch *m, V p, float r, float h, VColor col)
{
    V top = va(p, up(h)), bottom = va(p, up(-h * .7f));
    for (int i = 0; i < 6; i++) {
        V a = va(p, vm(axis(i * PCG_PI / 3), r)), b = va(p, vm(axis((i + 1) * PCG_PI / 3), r));
        quad(m, b, a, top, top, col);
        quad(m, a, b, bottom, bottom, shade(col, .87f));
    }
}

typedef struct {
    Batch *batch;
    Frame frame;
    VColor color;
} ArchDraw;

static void arch_face(void *ctx, vec3 a, vec3 b, vec3 c, vec3 d)
{
    ArchDraw *draw = ctx;
    Frame f = draw->frame;
    quad(draw->batch, at(f, a[0], a[1], a[2]), at(f, b[0], b[1], b[2]), at(f, c[0], c[1], c[2]),
         at(f, d[0], d[1], d[2]), draw->color);
}

static void arch_trim(Batch *m, Frame f, float width, float height, float rise, float border,
                      float depth, float ridge, ArchStyle style, VColor color)
{
    ArchFrame shape = {
        width + 2 * border, height + border, depth + ridge, border, rise, style, 24, ridge};
    ArchDraw draw = {m, local3(f, 0, shape.y * .5f, ridge * .5f), color};
    box_arch_frame_emit(&shape, arch_face, &draw);
}

static float arch_rise(float w, float h, bool pointed)
{
    return pointed ? fminf(h * .42f, w * .67f) : fminf(h * .6f, w * .5f);
}

static float arch_y(float x, float w, float h, bool pointed)
{
    float t = limit(fabsf(x) * 2 / w, 0, 1);
    float rise = arch_rise(w, h, pointed);
    return h - rise + rise * sqrtf(fmaxf(0, pointed ? (1 - t) * (3 + t) / 3 : 1 - t * t));
}

static void arch_fill(Batch *m, Frame f, float w, float h, ArchStyle style, VColor color, int mat)
{
    vec2 curve[25];
    float rise = style == ArchFlat ? 0 : arch_rise(w, h, style == ArchPointed);
    int n = box_arch_outline(style, 24, w, h - rise, rise, curve);
    for (int i = 1; i < n; i++) {
        float a = curve[i - 1][0], b = curve[i][0];
        panel(m, at(f, a, 0, .02f), at(f, b, 0, .02f), at(f, b, curve[i][1], .02f),
              at(f, a, curve[i - 1][1], .02f), color, mat, a, 0, b, h);
    }
}

static void lancet(Batch *m, Frame f, float w, float h, bool pointed)
{
    VColor trim = pointed ? m->colors.trim_color : m->colors.frame_color;
    arch_fill(m, f, w, h, pointed ? ArchPointed : ArchFlat, m->colors.pane,
              vrand(roundf(f.p.x * 3), roundf(f.p.z * 3 + f.p.y)) < .68f ? 9 : 10);
    if (pointed) {
        float rise = arch_rise(w, h, true);
        float t = fminf(.083f, w * .106f), bar = fminf(.048f, w * .07f);
        arch_trim(m, local3(f, 0, 0, .045f), w, h, rise, t, .12f, t * .49f, ArchPointed, trim);
        float sub = rise * .46f, edge = fminf(.028f, w * .04f);
        float opening = (w - bar) * .5f;
        for (int k = -1; k <= 1; k += 2) {
            Frame a = local3(f, k * (w + bar) * .25f, h - rise, .059f);
            arch_trim(m, a, opening - edge, sub, sub, edge, .046f, edge * .55f, ArchRound, trim);
        }
        trim_block(m, f, 0, h * .5f, .055f, bar, h, .07f, trim);
    } else {
        for (int k = -1; k <= 1; k += 2) {
            trim_block(m, f, k * w * .5f, h / 2, .06f, .098f, h, .14f, trim);
        }
        int panes = fmaxf(2, roundf(w / .44f));
        for (int j = 1; j < panes; j++) {
            trim_block(m, f, w * ((float)j / panes - .5f), h / 2, .046f, .048f, h, .07f, trim);
        }
        trim_block(m, f, 0, h, .051f, w + .1f, .094f, .13f, trim);
        trim_block(m, f, 0, h / 2, .041f, w, .048f, .074f, trim);
    }
    trim_block(m, f, 0, -.043f, .09f, w + .22f, .09f, .26f,
          pointed ? m->colors.board : m->colors.trim_color);
}

static void publish(ecs_world_t *world, ecs_entity_t e, Batch *b, bool water)
{
    Mesh3 *m = &b->mesh;
    if (ecs_vec_count(&m->vertices)) {
        if (!water) {
            ecs_add_id(world, e, Architectural);
            ecs_set(world, e, Rgb, {255, 255, 255});
            ecs_set(world, e, BackFaceMode, {BackFacePlain});
        } else {
            ecs_vec_fini_t(NULL, &m->data0, vec4);
        }
        Mesh3 *dst = ecs_ensure(world, e, Mesh3);
        ecs_vec_fini_t(NULL, &dst->vertices, vec3);
        ecs_vec_fini_t(NULL, &dst->normals, vec3);
        ecs_vec_fini_t(NULL, &dst->indices, uint32_t);
        ecs_vec_fini_t(NULL, &dst->uvs, vec2);
        ecs_vec_fini_t(NULL, &dst->data0, vec4);
        ecs_vec_fini_t(NULL, &dst->colors, rgba);
        ecs_vec_fini_t(NULL, &dst->data1, vec4);
        ecs_vec_fini_t(NULL, &dst->data2, vec4);
        ecs_vec_fini_t(NULL, &dst->data3, vec4);
        *dst = *m;
        ecs_modified(world, e, Mesh3);
    } else {
        ecs_remove(world, e, Mesh3);
    }
    *b = (Batch){0};
}

static void publish_grid(Batch *b)
{
    MeshGrid *grid = b->grid;
    ecs_world_t *w = grid->world;
    if (!ecs_map_get(&grid->cells, 0)) {
        ecs_remove(w, grid->root, Mesh3);
    }
    ecs_map_iter_t it = ecs_map_iter(&grid->cells);
    while (ecs_map_next(&it)) {
        Batch *cell = ecs_map_ptr(&it);
        ecs_entity_t entity = cell->entity;
        publish(w, entity, cell, false);
        if (entity != grid->root && ecs_has(w, grid->root, Emissive)) {
            if (ecs_owns(w, entity, Mesh3)) {
                ecs_add_pair(w, entity, EcsIsA, grid->root);
            } else {
                ecs_remove_pair(w, entity, EcsIsA, grid->root);
            }
        }
        ecs_os_free(cell);
    }
    ecs_map_fini(&grid->cells);
    while (ecs_vec_count(grid->outputs) > grid->count) {
        ecs_entity_t stale = *ecs_vec_last_t(grid->outputs, ecs_entity_t);
        if (ecs_is_alive(w, stale)) {
            ecs_delete(w, stale);
        }
        ecs_vec_remove_last(grid->outputs);
    }
    *b = (Batch){0};
}

static void ashlar(Batch *m, Frame f, float width, float height, float depth, float bevel,
                   VColor col)
{
    float w = width * .5f, h = height * .5f, d = depth * .5f;
    float b = fminf(bevel, fminf(h, fminf(d, w)) * .72f);
    V a[4], c[4], back[4];
    for (int i = 0; i < 4; i++) {
        int x = i == 0 || i == 3 ? -1 : 1, y = i < 2 ? -1 : 1;
        a[i] = at(f, (w - b) * x, (h - b) * y, d);
        c[i] = at(f, w * x, h * y, d - b);
        back[i] = at(f, w * x, h * y, -d);
    }
    quad(m, a[0], a[1], a[2], a[3], col);
    quad(m, back[3], back[2], back[1], back[0], col);
    for (int i = 0; i < 4; i++) {
        int j = (i + 1) % 4;
        quad(m, a[i], c[i], c[j], a[j], shade(col, 1.04f));
        quad(m, c[i], back[i], back[j], c[j], shade(col, .92f));
    }
}
