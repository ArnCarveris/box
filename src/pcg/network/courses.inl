static V roof_vertex(Site *s, Frame f, int side, float along, float run, float radius)
{

    V q;
    if (s->kind == Gable) {
        q = at(f, (along * 2 - 1) * radius, 0, run * (s->depth / 2 + .23f));
    } else if (s->round) {
        q = va(f.p, vm(axis(along * 2 * PCG_PI), radius * run));
    } else {
        V a = at(f, side == 0 || side == 3 ? -1 : 1, 0, side < 2 ? 1 : -1);
        V b = at(f, side == 2 || side == 3 ? -1 : 1, 0, side == 0 || side == 3 ? 1 : -1);
        q = vl(f.p, vl(a, b, along), radius * run);
    }
    if (s->kind == Hip && radius < s->width * .5f) {
        return vy(q, deck(s) + s->pitch * (1 - slope3(s, run)));
    }
    return vy(q, roof_height(s, q));
}
static void shingle3(Batch *m, Site *s, Frame f, int side, const PcgContact *r, float span_radius)
{
    float radius = s->kind == Hip ? span_radius : s->depth * .5f + .24f;
    float length = hypotf(s->pitch, radius), width = 2 * span_radius;
    int n = limit(roundf(length / fmaxf(.09f, r->height)), 2, 100);
    for (int i = 0; i < n; i++) {
        float run = 1 - i / (float)n;
        float span = s->kind == Gable ? width : run * width * (s->round ? PCG_PI : 1);
        int count = limit(roundf(span / fmaxf(.08f, r->width)), s->round ? 5 : 1, 256);
        int seed = r->seed + s->id * 37 + side * 13 + i * 199;
        float shift = i % 2 ? .5f : 0;
        for (int k = 0; k < count + (int)(!s->round && shift); k++) {
            float phase = vrand(k, seed), tilt = vrand(k + 1, seed + 7);
            float x = (k - shift) / count, z = x + 1.f / count;
            if (!s->round) {
                x = fmaxf(x, 0);
                z = fminf(z, 1);
            }
            float u = x + r->clearance / (2 * count), v = z - r->clearance / (2 * count);
            float edge = run + phase * r->spacing / n, back = fmaxf(0, run - 1.18f / n);
            V l = roof_vertex(s, f, side, u, edge, span_radius),
              a = roof_vertex(s, f, side, v, edge + (tilt - .5f) * r->spacing / n, span_radius);
            V b = roof_vertex(s, f, side, v, back, span_radius),
              c = roof_vertex(s, f, side, u, back, span_radius);
            V normal = unit3(vc(vs(a, l), vs(c, l)));
            if (normal.y < 0) {
                normal = vm(normal, -1);
            }
            V lift = vm(normal, r->offset * (1 + tilt * .42f)), lower = vm(normal, r->offset * .3f);
            V front[] = {va(l, lift), va(a, lift), va(b, lower), va(c, lower)};
            V under[] = {l, a, vs(b, lower), vs(c, lower)};
            VColor tile = shade(m->colors.roof, 1 + (vrand(seed, k) - .5f) * r->threshold);
            if (r->extent[0] > 0 && phase < r->extent[0]) {
                tile = m->colors.accent;
            }
            quad(m, front[0], front[1], front[2], front[3], tile);
            for (int j = 0; j < 4; j++) {
                int next = (j + 1) % 4;
                quad(m, front[j], under[j], under[next], front[next], shade(tile, .81f));
            }
        }
    }
}
static void cladding(Batch *m, Site *s, Facade *f, int side, const PcgContact *r, bool under_roof)
{
    float len = f->length;
    int rows = limit(roundf(s->height / fmaxf(.08f, r->height)), 1, 128);
    float step = s->height / rows, bottom = 0;
    for (int i = 0; i < rows; i++) {
        int seed = s->id * 31 + i * 37 + r->seed;
        float level = i == rows - 1 ? s->height : step * (i + .77f + .46f * vrand(seed, 1));
        float height = level - bottom;
        float y = s->elevation + (level + bottom) * .5f;
        bottom = level;
        seed += side;
        float width = r->width * (.72f + .58f * vrand(seed, 14));
        int n = limit(roundf(len / fmaxf(.09f, width)), 1, 256);
        float left = 0;
        for (int j = 0; j < n + i % 2; j++) {
            float right = j == n + i % 2 - 1
                              ? len
                              : len * (j + 1 - .5f * (i % 2) + .6f * (vrand(j, seed) - .5f)) / n;
            float u = (left + right) / 2, w = right - left;
            bool corner = !s->round && (left == 0 || right == len);
            left = right;
            if (s->rendered && !corner && vrand(seed, j + 1) > r->extent[0]) {
                continue;
            }
            float x = u - w * .5f, z = right;
            for (int k = 0; k < f->count; k++) {
                Aperture a = f->slots[k];
                if (a.y + a.h < y - height / 2 - .1f || a.y > y + height / 2 + .1f) {
                    continue;
                }
                float center = a.u;
                if (f->round) {
                    center += roundf((u - center) / len) * len;
                }
                float margin = a.w * .5f + (a.door ? .14f : .09f);
                if (center < u) {
                    x = fmaxf(x, center + margin);
                } else {
                    z = fminf(z, center - margin);
                }
            }
            if (z - x < .12f) {
                continue;
            }
            w = z - x;
            u = (x + z) * .5f;
            float rough = vrand(seed, j);
            Frame q = local3(face(s, side, u), 0, y, r->offset * (.85f * rough - .48f));
            float size = height - r->clearance;
            if (under_roof) {
                float depth = r->offset * .85f;
                float half = (w - r->clearance) * .5f;
                float ceiling = fminf(roof_height(s, at(q, -half, 0, depth)),
                                      roof_height(s, at(q, half, 0, depth)));
                if (s->kind == Gable && !(side % 2)) {
                    float mid = limit(len * .5f - u, -half, half);
                    ceiling = fminf(ceiling, roof_height(s, at(q, mid, 0, depth)));
                }
                float trim = fmaxf(0, y + size * .5f - ceiling + r->clearance);
                size -= trim;
                if (size <= r->spacing) {
                    continue;
                }
                q.p.y -= trim * .5f;
            }
            float tint = vrand(j, seed + 3);
            VColor stone = mix_stone(m->colors.trim_color, m->colors.wall, vrand(seed, j + 61) * .48f,
                                     1 + (tint - .5f) * r->threshold * 1.35f);
            ashlar(m, q, w - r->clearance, size, r->offset * 1.7f,
                   r->spacing * (.5f + .6f * vrand(seed, j + 42)), stone);
        }
    }
}
static void volume_fill(Batch *m, Plan *p, Site *s, const PcgContact *r)
{
    float radius = s->width / 2;
    float height = s->height;
    V c = vy(center(s), s->elevation + grade(p, center(s)) + height);
    m = mesh_cell(m, c);
    int seed = s->id + r->seed;
    Finish f = finish3(p->world, s->finish ? s->finish : p->finish);
    if (height > 0) {
        tube(m, va(c, up(-height)), c, radius * r->offset, .03f, f.frame_color, 7);
    }
    int lobes = limit(r->count, 1, 24);
    for (int i = 0; i < lobes; i++) {
        V dir = axis(i * 2.39996f + seed);
        float level = (float)i / lobes;
        float w = radius * (.49f + .27f * vrand(seed, i));
        V o =
            va(va(c, vm(dir, (.6f - .42f * level) * radius)), up(radius * (level - .51f) * 1.08f));
        if (height > 0) {
            tube(m, va(c, up(-height * .4f)), o, w * .06f, .03f, f.frame_color, 5);
        }
        int count = limit(w * w * r->spacing, 40, 560);
        for (int j = 0; j < count; j++) {
            int k = seed + i * 31 + j;
            float y = 2 * (j + .5f) / count - 1;
            V l = axis(j * 2.39996f + i);
            V normal = vy(vm(l, sqrtf(1 - y * y)), y);
            V v = va(o, vm(normal, w * (.78f + .22f * vrand(j, k))));
            V tangent = vm(unit3(va(side3(l), up(vrand(seed, k) - .5f))),
                           w * r->width * (.7f + .5f * vrand(seed, k)));
            V leaf = vm(unit3(va(va(normal, up(.58f)), vm(side3(l), vrand(k, seed) - .5f))),
                        w * r->height);
            VColor color = shade(vrand(k, 1) < r->threshold ? f.accent : f.wall,
                                 .78f + .29f * level + .24f * vrand(k, i));
            int index = ecs_vec_count(&m->mesh.vertices);
            V start = vs(v, vm(leaf, .54f)), end = va(v, leaf), left = vs(v, tangent),
              right = va(v, tangent);
            quad(m, start, vl(right, start, .24f), vl(right, end, .42f), end, color);
            quad(m, start, end, vl(left, end, .42f), vl(left, start, .24f), color);
            V smooth = unit3(va(va(normal, up(.35f)), vm(vs(v, c), .75f / radius)));
            for (int t = index; t < ecs_vec_count(&m->mesh.normals); t++) {
                float *n = (float *)ecs_vec_get_t(&m->mesh.normals, vec3, t);
                n[0] = smooth.x;
                n[1] = smooth.y;
                n[2] = smooth.z;
            }
        }
    }
}
static void crags(Batch *m, Plan *p, Site *s, const PcgContact *r)
{
    Finish f = finish3(p->world, s->finish ? s->finish : p->finish);
    for (int i = 0; i < r->count; i++) {
        int seed = s->id + r->seed;
        V dir = axis(i * 2 * PCG_PI / r->count);
        V pt = va(center(s), vm(vp(dir.x, 0, dir.z / 1.16f), s->width * .86f));
        if (near_curve(p, pt, Strip, r->clearance)) {
            continue;
        }
        V q = vy(pt, s->height * (.78f + .32f * vrand(i, seed)));
        V last = {0}, bottom = {0};
        for (int k = 0; k <= 7; k++) {
            V v = axis((k % 7) * 2 * PCG_PI / 7);
            V a = va(pt, vm(v, r->width * (.54f + .5f * vrand(i, k % 7))));
            V b = vy(vl(a, pt, .34f), q.y - r->height * vrand(k % 7, i));
            if (k) {
                quad(m, b, last, q, q, shade(f.stone_color, .91f + .18f * vrand(k, i)));
                quad(m, bottom, last, b, a, shade(f.stone_color, .8f + .2f * vrand(i, k)));
            }
            last = b;
            bottom = a;
        }
    }
}
