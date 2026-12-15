static void stairs(Batch *m, Frame f, float width, float low, float high, float travel)
{
    float h = high - low;
    int count = (int)ceilf(h / .18f);
    float step = travel > 0 && count ? travel / count : .26f;
    for (int i = 0; i < count; i++) {
        float y = h * (count - i) / count;
        block(m, f, 0, low + y / 2, (i + .5f) * step, width, y, step + .005f, m->colors.trim_color);
    }
}
static void crossing(Batch *m, Plan *p, Route *c, float start, float end, Route *water)
{
    V a = sample(c, start).p, b = sample(c, end).p;
    float len = gap(a, b), w = width_at(c, (start + end) * .5f);
    if (len < .34f) {
        return;
    }
    Frame f = frame(vl(a, b, .5f), unit3(vy(vs(b, a), 0)));
    f.p = vy(f.p, 0);
    if (solid(p, NULL, vy(f.p, .3f), 0)) {
        return;
    }
    const PcgContact *rule = contact(p, BuildCrossing, c->site->kind, water->site->kind);
    if (!rule) {
        return;
    }
    float station = 0;
    nearest3(water, f.p, &station);
    bool bridge = width_at(water, station) > rule->threshold || w > rule->width;
    note(p, c->site, vy(f.p, .33f), SignalCrossing);
    int n = ceilf(len / (bridge ? .24f : .51f));
    for (int i = 0; i < n; i++) {
        float t = (i + .5f) / n;
        if (bridge) {
            block(m, f, len * (t - .5f), .08f + .16f * sinf(PCG_PI * t), 0, len / n - .007f, .155f,
                  width_at(c, start + (end - start) * t) + .13f,
                  shade(m->colors.board, .9f + vrand(i, 2) * .24f));
        } else {
            gem(m, at(f, len * (t - .5f), 0, (i % 2 - .5f) * .31f), .31f, .14f,
                m->colors.stone_color);
        }
    }
    if (!bridge) {
        return;
    }
    n = ceilf(len / .85f);
    for (int k = -1; k <= 1; k += 2) {
        V prev = {0};
        for (int i = 0; i <= n; i++) {
            float t = (float)i / n;
            float half = width_at(c, start + (end - start) * t) * .5f;
            V a = at(f, len * (t - .5f), .13f + .16f * sinf(t * PCG_PI), half * k),
              b = va(a, up(.49f));
            beam(m, a, b, .055f, m->colors.frame_color);
            if (i) {
                beam(m, prev, b, .04f, m->colors.frame_color);
            }
            prev = b;
        }
    }
}

static bool painted_route(Plan *p, Route *c)
{
    ecs_entity_t biome = c->site->payload;
    return p->terrain && c->site->kind == Strip && biome && ecs_is_alive(p->world, biome) &&
           ecs_has(p->world, biome, Biome);
}
static void water_edge(Batch *m, V a, V b, V c)
{
    V tri[] = {a, b, c}, clipped[4];
    int count = 0;
    for (int i = 0; i < 3; i++) {
        V p = tri[i], q = tri[(i + 1) % 3];
        if (p.y <= 0) {
            clipped[count++] = vy(p, -.025f);
        }
        if ((p.y < 0 && q.y > 0) || (p.y > 0 && q.y < 0)) {
            clipped[count++] = vy(vl(p, q, p.y / (p.y - q.y)), -.025f);
        }
    }
    if (count >= 3) {
        quad(m, clipped[0], clipped[1], clipped[2], clipped[count - 1], 0xffffff);
    }
}

static void water_surface(Batch *m, Route *c, const Terrain *terrain)
{
    float radius = c->max_width * .5f;
    if (radius <= 0) {
        return;
    }
    V lo = c->points[0], hi = lo;
    for (int i = 1; i < c->count; i++) {
        V q = c->points[i];
        lo.x = fminf(lo.x, q.x);
        lo.z = fminf(lo.z, q.z);
        hi.x = fmaxf(hi.x, q.x);
        hi.z = fmaxf(hi.z, q.z);
    }
    float span = fmaxf(hi.x - lo.x, hi.z - lo.z) + radius * 2;
    float step = fmaxf(span / 512, fminf(.25f, c->min_width * .25f));
    lo = vp(floorf((lo.x - radius) / step) * step, 0, floorf((lo.z - radius) / step) * step);
    int nx = 1 + ceilf((hi.x + radius - lo.x) / step);
    int nz = 1 + ceilf((hi.z + radius - lo.z) / step);
    int size = nx * nz;
    float *field = ecs_os_malloc_n(float, c->widths ? size * 2 : size);
    for (int i = 0; i < size; i++) {
        field[i] = step * 2;
        if (c->widths) {
            field[size + i] = INFINITY;
        }
    }
    float width = terrain && terrain->extent > 0 ? terrain->extent : INFINITY;
    float depth = terrain && terrain->extent_z > 0 ? terrain->extent_z : width;
    for (int i = 1; i < c->count; i++) {
        V a = vy(c->points[i - 1], 0), b = vy(c->points[i], 0), d = vs(b, a);
        int x0 = fmaxf(0, floorf((fminf(a.x, b.x) - radius - lo.x) / step) - 1);
        int z0 = fmaxf(0, floorf((fminf(a.z, b.z) - radius - lo.z) / step) - 1);
        int x1 = fminf(nx - 1, ceilf((fmaxf(a.x, b.x) + radius - lo.x) / step) + 1);
        int z1 = fminf(nz - 1, ceilf((fmaxf(a.z, b.z) + radius - lo.z) / step) + 1);
        float inv = 1 / fmaxf(.000001f, vd(d, d));
        for (int z = z0; z <= z1; z++) {
            for (int x = x0; x <= x1; x++) {
                V q = va(lo, vp(x * step, 0, z * step));
                float t = limit(vd(vs(q, a), d) * inv, 0, 1);
                float distance = gap(q, vl(a, b, t));
                int index = z * nx + x;
                if (c->widths) {
                    if (distance >= field[size + index]) {
                        continue;
                    }
                    field[size + index] = distance;
                }
                float dist = distance - segment_width(c, i, t) * .5f;
                dist = fmaxf(dist, fmaxf(fabsf(q.x) - width, fabsf(q.z) - depth));
                field[index] = c->widths ? dist : fminf(field[index], dist);
            }
        }
    }
    for (int z = 1; z < nz; z++) {
        for (int x = 1; x < nx; x++) {
            int i = z * nx + x;
            float u = lo.x + (x - 1) * step, v = lo.z + (z - 1) * step;
            V a = vp(u, field[i - nx - 1], v), b = vp(u, field[i - 1], v + step);
            V d = vp(u + step, field[i - nx], v), e = vp(u + step, field[i], v + step);
            if (a.y <= 0 && b.y <= 0 && d.y <= 0 && e.y <= 0) {
                quad(m, vy(a, -.025f), vy(b, -.025f), vy(e, -.025f), vy(d, -.025f), 0xffffff);
            } else if (a.y < 0 || b.y < 0 || d.y < 0 || e.y < 0) {
                water_edge(m, a, b, e);
                water_edge(m, a, e, d);
            }
        }
    }
    ecs_os_free(field);
}

static void ribbon(Batch *m, Plan *p, Route *c)
{
    float start = 0;
    Route *river = NULL;
    V l = {0}, r = {0};
    bool draw = false;
    bool painted = painted_route(p, c);
    float last = 0, prev = 0;
    const PcgContact *steps = contact(p, FitStairs, c->site->kind, Plateau);
    int samples = 1 + (int)ceilf(c->length / .12f);
    for (int i = 0; i < samples; i++) {
        float u = fminf(i * .12f, c->length);
        Frame f = sample(c, u);
        float y = grade(p, f.p);
        float w = width_at(c, u);
        Route *hit = wet(p, f.p);
        bool show = !hit && !solid(p, NULL, vy(f.p, y + .24f), 0);
        if (hit && !river) {
            start = prev;
            river = hit;
        }
        if (!hit && river) {
            crossing(m, p, c, start, u, river);
            river = NULL;
        }
        if (i && !hit && steps && fabsf(y - last) > steps->threshold) {
            Frame step =
                frame(vy(y > last ? f.p : sample(c, prev).p, 0), vm(side3(f.d), y > last ? 1 : -1));
            stairs(m, step, w + .15f, fminf(y, last), fmaxf(y, last), 0);
            note(p, c->site, vy(step.p, fmaxf(y, last) + .2f), SignalGradeChange);
            draw = false;
        }
        last = y;
        if (painted) {
            prev = u;
            continue;
        }
        f.p = vy(f.p, y + .026f);
        V n = f.n;
        if (i && i + 1 < samples) {
            V incoming = unit3(vy(vs(f.p, sample(c, prev).p), 0));
            V outgoing = unit3(vy(vs(sample(c, u + .12f).p, f.p), 0));
            n = side3(unit3(va(incoming, outgoing)));
            n = vm(n, 1 / fmaxf(.55f, vd(n, side3(outgoing))));
        }
        V a = va(f.p, vm(n, w / 2)), b = vs(f.p, vm(n, w / 2));
        if (draw && show) {
            panel(m, l, a, b, r, m->colors.wall, 5, prev, 0, u, w);
        }
        prev = u;
        l = a;
        r = b;
        draw = show;
        if (show && !c->site->closed && (!i || i == samples - 1)) {
            for (int j = 0; j < 16; j++) {
                V q = va(f.p, vm(axis(j * PCG_PI / 8), w / 2)),
                  t = va(f.p, vm(axis((j + 1) * PCG_PI / 8), w / 2));
                quad(m, f.p, t, q, q, m->colors.wall);
            }
        }
    }
}
static float crown_factor(const PcgContact *cap, float w, float h, bool profiled)
{
    if (!cap || w < cap->width || h < cap->threshold) {
        return 0;
    }
    return profiled && cap->spacing > 0 ? eased((h - cap->threshold) / cap->spacing) : 1;
}
#include "masonry.inl"

static void fence_post(Batch *m, Frame f, float h, float w, int seed)
{
    VColor wood = shade(m->colors.frame_color, .9f + .24f * vrand(seed, 7));
    float top = h + vrand(seed, 16) * .055f;
    block(m, f, 0, top * .5f, 0, w, top, w, wood);
    block(m, f, 0, top - .072f, 0, w + .012f, .031f, w + .012f, m->colors.metal);
    float d = w * .5f;
    for (int i = 0; i < 4; i++) {
        Frame side = frame(at(f, 0, top, 0), axis(atan2f(f.d.z, f.d.x) + i * PCG_PI / 2));
        quad(m, at(side, -d, 0, d), at(side, d, 0, d), at(side, d * .48f, d * .6f, d * .48f),
             at(side, -d * .48f, d * .6f, d * .48f), shade(wood, 1.18f));
    }
    block(m, f, 0, top + d * .6f, 0, d, .006f, d, m->colors.board);
    for (int j = 1; j <= 2; j++) {
        tube(m, at(f, 0, h * j * .37f, -d - .008f), at(f, 0, h * j * .37f, d + .008f),
             .018f, .018f, m->colors.metal, 6);
    }
}

static void fence_run(Batch *m, Plan *p, Route *c, float start, float end)
{
    if (end - start < .1f) {
        return;
    }
    int count = ceilf((end - start) / .88f);
    float width = limit(c->site->width * .62f, .105f, .235f);
    Frame prev = {0};
    float last = 0;
    for (int i = 0; i <= count; i++) {
        float u = start + (end - start) * i / count;
        Frame f = wall_frame(c, u);
        float h = f.p.y > 0 ? f.p.y : .98f;
        f.p.y = grade(p, f.p);
        int seed = c->site->id * 17 + i;
        if (!solid(p, NULL, va(f.p, up(.35f)), .01f) &&
            !(i == count && c->site->closed && end == c->length)) {
            fence_post(m, f, h, width, seed);
        }
        if (i && !solid(p, NULL, va(vl(prev.p, f.p, .5f), up(.35f)), .01f)) {
            V delta = vs(f.p, prev.p);
            float length = fmaxf(.001f, gap(f.p, prev.p));
            Frame rail = frame(prev.p, unit3(vy(delta, 0)));
            bool brace = (i + c->site->id) % 3 == 0;
            for (int j = 1; j <= 2 + brace; j++) {
                float a = last * (j == 3 ? .37f : j * .37f);
                float b = h * (j == 3 ? .74f : j * .37f);
                rail.d.y = (delta.y + b - a) / length;
                block(m, rail, length * .5f, a, j == 3 ? width * .4f : 0, length,
                      j == 3 ? .065f : .095f, width * (j == 3 ? .32f : .53f),
                      shade(m->colors.board, .81f + .32f * vrand(j, seed)));
            }
        }
        last = h;
        prev = f;
    }
}

static void barrier(Batch *m, Plan *p, Route *c)
{
    Site *s = c->site;
    bool fence = s->kind == Railing;
    ecs_vec_t spans = {0};
    const PcgContact *cap = contact(p, FitCrown, s->kind, SiteNone),
                     *rough = contact(p, FitCourses, s->kind, SiteNone);
    if (!fence) {
        piers3(m, p, c);
        V q = sample(c, c->length * .5f).p;
        float w = s->width;
        if (cap && q.y >= cap->threshold && w >= cap->width) {
            note(p, s, vy(q, grade(p, q) + q.y * .64f), SignalCrenellation);
        }
        if (rough && q.y <= rough->threshold && w <= rough->width) {
            note(p, s, vy(q, grade(p, q) + q.y * .64f), SignalRoughCourses);
        }
    }
    for (int i = 0; i < p->curves; i++) {
        Route *r = p->paths + i;
        const PcgContact *cut = contact(p, CutOpening, s->kind, r->site->kind);
        bool joint = fence && r->site->kind == Barrier && contact(p, FitJoint, s->kind, Barrier);
        if (!cut && !joint) {
            continue;
        }
        if (r->site->kind == Channel || joint) {
            int first = ecs_vec_count(&spans);
            runs3(&spans, (Field3){p, c, r, .pad = joint ? .085f : 0}, c->length);
            for (int j = first; j < ecs_vec_count(&spans); j++) {
                Interval *a = ecs_vec_get_t(&spans, Interval, j);
                Frame f = sample(c, (a->lo + a->hi) * .5f);
                float v = 0;
                nearest3(r, f.p, &v);
                Frame g = sample(r, v);
                if (joint) {
                    g.p = vy(g.p, grade(p, g.p));
                    if (!joint_near(p, g.p, .36f, Railing)) {
                        *ecs_vec_append_t(NULL, &p->joints, Joint) = (Joint){r->site, s, g};
                        note(p, s, va(g.p, up(1)), SignalRailJoint);
                        block(m, g, 0, .58f, 0, .34f, 1.16f, r->site->width + .12f,
                              m->colors.trim_color);
                    }
                    continue;
                }
                float co = fabsf(vd(f.d, g.d)),
                      extra = cut->clearance +
                              s->width * .5f * co / fmaxf(.4f, sqrtf(fmaxf(0, 1 - co * co)));
                *a =
                    (Interval){fmaxf(0, a->lo - extra), fminf(c->length, a->hi + extra), NULL, cut};
            }
        } else {
            for (int j = 1; j < c->count; j++) {
                for (int k = 1; k < r->count; k++) {
                    float t, v;
                    if (!intersect3(c->points[j - 1], c->points[j], r->points[k - 1], r->points[k],
                                    &t, &v)) {
                        continue;
                    }
                    float u = c->station[j - 1] + t * (c->station[j] - c->station[j - 1]);
                    V d = sample(c, u).d,
                      b = sample(r, r->station[k - 1] + v * (r->station[k] - r->station[k - 1])).d;
                    float across = fence ? 0 : s->width * fabsf(vd(d, b));
                    float w = limit((segment_width(r, k, v) + across) / fmaxf(.62f, fabsf(cross2(d, b))) +
                                        cut->clearance,
                                    .63f, 4.8f);
                    *ecs_vec_append_t(NULL, &spans, Interval) =
                        (Interval){fmaxf(0, u - w / 2), fminf(c->length, u + w / 2), cut,
                                   .crossing = r->site->id};
                }
            }
        }
    }
    sort_runs(&spans);
    Interval *holes = ecs_vec_first(&spans);
    int count = 0;
    for (int i = 0; i < ecs_vec_count(&spans); i++) {
        Interval a = holes[i];
        const PcgContact *r = a.path ? a.path : a.channel;
        if (count && r && a.lo - holes[count - 1].hi < r->spacing) {
            Interval *last = holes + count - 1;
            last->hi = fmaxf(last->hi, a.hi);
            if (a.path) {
                last->path = a.path;
                last->crossing = a.crossing;
            }
            if (a.channel) {
                last->channel = a.channel;
            }
        } else {
            holes[count++] = a;
        }
    }
    int used = 0;
    for (int i = 0; i < count; i++) {
        if (holes[i].hi - holes[i].lo >= .28f && (holes[i].path || holes[i].channel)) {
            holes[used++] = holes[i];
        }
    }
    count = used;
    WallRun wall = {m, p, c, cap, rough, holes, count, contact(p, FaceCourses, s->kind, SiteNone)};
    for (int i = 0; i < count; i++) {
        Interval a = holes[i];
        float w = a.hi - a.lo;
        WallOpening o = wall_opening(c, a);
        Frame f = sample(c, o.station);
        float spring = o.spring, rise = o.rise;
        f.p = vy(f.p, grade(p, f.p));
        if (!fence && a.path && !a.channel) {
            float gate = limit(sample(c, o.station).p.y, .55f, 1.25f);
            *ecs_vec_append_t(NULL, &p->passages, Passage) =
                (Passage){.frame = f,
                          .host = s->id,
                          .crossing = a.crossing,
                          .u = o.station / c->length,
                          .radius = o.radius,
                          .spring = o.arched ? spring : gate,
                          .rise = o.arched ? rise : 0,
                          .depth = s->width};
        }
        if (!fence && !o.arched) {
            if (a.path) {
                note(p, s, f.p, SignalGap);
            }
            for (int k = -1; k <= 1; k += 2) {
                float u = o.station + k * (o.radius + .035f);
                Frame end = sample(c, u);
                float height = end.p.y;
                end.p.y = grade(p, end.p);
                block(m, end, 0, height / 2, 0, .07f, height, s->width,
                      m->colors.stone_color);
            }
            continue;
        }
        if (!fence) {
            stone_arch(&wall, o, f.p.y);
        }
        if (a.channel) {
            note(p, s, va(f.p, up(spring)), SignalChannelArch);
        }
        if (!a.path) {
            continue;
        }
        if (fence) {
            note(p, s, va(f.p, up(.9f)), SignalGap);
            Frame q = local3(f, w * .8f + .55f, 0, 0);
            if (!wet(p, q.p)) {
                note(p, s, va(q.p, up(.5f)), SignalGapMount);
                socket3(p, a.path->socket, s->id, i, q, 1, 1);
            }
        } else {
            note(p, s, va(f.p, up(1.6f)), SignalArch);
            note(p, s, va(f.p, up(spring + rise)), SignalArchCrest);
        }
    }
    if (fence) {
        float start = 0;
        for (int i = 0; i < count; i++) {
            fence_run(m, p, c, start, holes[i].lo);
            start = holes[i].hi;
        }
        fence_run(m, p, c, start, c->length);
        ecs_vec_fini_t(NULL, &spans, Interval);
        return;
    }
    wall_courses(&wall);
    int n = ceilf(c->length / .065f);
    float step = c->length / n;
    for (int i = 0; i < n; i++) {
        float u = (i + .5f) * step;
        Frame f = sample(c, u);
        float h = f.p.y > 0 ? f.p.y : 2.48f, g = grade(p, f.p);
        f.p.y = g;
        if (solid(p, NULL, va(f.p, up(.35f)), .01f)) {
            continue;
        }
        float base = 0;
        for (int j = 0; j < count; j++) {
            WallOpening o = wall_opening(c, holes[j]);
            if (!o.arched) {
                if (fabsf(u - o.station) < o.radius) {
                    base = h;
                }
                continue;
            }
            float t = (u - o.station) / (o.radius + .075f);
            if (fabsf(t) < 1) {
                base = fmaxf(base, o.spring + (o.rise + .075f) * sqrtf(1 - t * t));
            }
        }
        if (base >= h) {
            continue;
        }
        float left = i * step, right = (i + 1) * step;
        Frame a = wall_frame(c, left), b = wall_frame(c, right);
        float half = s->width * .5f;
        float ha = a.p.y > 0 ? a.p.y : h, hb = b.p.y > 0 ? b.p.y : h;
        a.p.y = grade(p, a.p);
        b.p.y = grade(p, b.p);
        for (int k = -1; k <= 1; k += 2) {
            panel(m, at(a, 0, base, k * half), at(b, 0, base, k * half), at(b, 0, hb, k * half),
                  at(a, 0, ha, k * half), m->colors.stone_color, 2, left, base, right, h);
        }
        quad(m, at(a, 0, ha, half), at(b, 0, hb, half), at(b, 0, hb, -half), at(a, 0, ha, -half),
             m->colors.stone_color);
        if (!s->closed && i == 0) {
            quad(m, at(a, 0, base, -half), at(a, 0, base, half), at(a, 0, ha, half), at(a, 0, ha, -half),
                 m->colors.stone_color);
        }
        if (!s->closed && i == n - 1) {
            quad(m, at(b, 0, base, half), at(b, 0, base, -half), at(b, 0, hb, -half), at(b, 0, hb, half),
                 m->colors.stone_color);
        }
    }
    ecs_vec_fini_t(NULL, &spans, Interval);
}
static void landform(ecs_world_t *w, ecs_entity_t parent, Plan *p)
{
    if (!parent || !ecs_is_alive(w, parent)) {
        return;
    }
    ecs_delete_with(w, ecs_pair(EcsChildOf, parent));
    for (int i = 0; i < p->count; i++) {
        Site *s = p->sites + i;
        if (s->kind != Plateau) {
            continue;
        }
        ecs_entity_t e = ecs_new_w_pair(w, EcsChildOf, parent);
        ecs_set(w, e, Position, {s->x, 0, s->z});
        ecs_set(w, e, Ellipse, {{s->width * .9f, s->width * .9f / 1.16f}});
        ecs_set(w, e, TerrainModifier,
                {.height = s->height, .falloff = s->width * .1f, .strength = 1});
    }
    for (int i = 0; i < p->curves; i++) {
        Route *c = p->paths + i;
        if (c->site->kind != Channel && !painted_route(p, c)) {
            continue;
        }
        ecs_entity_t e = ecs_new_w_pair(w, EcsChildOf, parent);
        if (c->widths && c->max_width > 0) {
            TerrainPathScale *scale = ecs_ensure(w, e, TerrainPathScale);
            for (int j = 0; j < c->count; j++) {
                *ecs_vec_append_t(NULL, &scale->values, float) = c->widths[j] / c->max_width;
            }
            ecs_modified(w, e, TerrainPathScale);
        }
        if (c->site->kind == Channel) {
            Path3D *path = ecs_ensure(w, e, Path3D);
            for (int j = 0; j < c->count; j++) {
                V q = c->points[j];
                vec3 point = {q.x, -.025f - q.y, q.z};
                if (!j) {
                    glm_vec3_copy(point, path->start);
                } else {
                    PathSegment3D *segment = ecs_vec_append_t(NULL, &path->segments, PathSegment3D);
                    *segment = (PathSegment3D){.kind = PathLine};
                    glm_vec3_copy(point, segment->end);
                }
            }
            ecs_modified(w, e, Path3D);
            ecs_set(w, e, TerrainModifier,
                    {.target = TargetPath, .width = c->max_width * .12f,
                     .falloff = c->max_width * .44f, .strength = 1, .limit = LimitCut,
                     .edge_noise = {.amplitude = fminf(.09f, c->max_width * .026f),
                                    .scale = .62f, .seed = c->site->id}});
        } else {
            Path2D *path = ecs_ensure(w, e, Path2D);
            path->start[0] = c->points[0].x;
            path->start[1] = c->points[0].z;
            for (int j = 1; j < c->count; j++) {
                *ecs_vec_append_t(NULL, &path->segments, PathSegment2D) =
                    (PathSegment2D){.kind = PathLine, .end = {c->points[j].x, c->points[j].z}};
            }
            ecs_modified(w, e, Path2D);
        }
        if (c->site->payload) {
            ecs_set(w, e, TerrainArea,
                    {.biome = c->site->payload,
                     .width = c->max_width,
                     .falloff = .18f,
                     .opacity = 1});
        }
    }
}
