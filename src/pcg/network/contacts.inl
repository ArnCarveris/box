typedef struct pcg_network_claim {
    Frame f;
    float width, depth, low, high;
} Claim;
typedef struct pcg_network_joint {
    Site *a, *b;
    Frame f;
    int side;
    float u, width, low, high;
} Joint;
typedef struct pcg_network_port {
    Site *host;
    Frame f;
    bool used;
} Port;

static bool volume(Site *s, V q, float lo, float hi, float pad)
{
    if (hi < s->elevation || dist_house(s, q) >= pad) {
        return false;
    }
    if (lo > s->height + s->elevation && hi < deck(s)) {
        return false;
    }
    return lo < roof_height(s, q) - .002f;
}
static bool blocked(Plan *p, Site *s, V q, float lo, float hi, float pad)
{
    for (int i = 0; i < p->count; i++) {
        Site *a = p->sites + i;
        if (a != s && building(a) && volume(a, q, lo, hi, pad)) {
            return true;
        }
    }
    return false;
}
static float project_radius(Claim a, V d)
{
    return .5f * (fabsf(vd(a.f.d, d)) * a.width + fabsf(vd(a.f.n, d)) * a.depth);
}
static bool overlaps(Claim a, Claim b)
{
    if (a.low >= b.high || b.low >= a.high) {
        return false;
    }
    V dirs[] = {a.f.d, a.f.n, b.f.d, b.f.n};
    for (int i = 0; i < 4; i++) {
        if (fabsf(vd(vs(a.f.p, b.f.p), dirs[i])) >=
            project_radius(a, dirs[i]) + project_radius(b, dirs[i])) {
            return false;
        }
    }
    return true;
}
static bool street(Plan *p, V q, float pad)
{
    return wet(p, q) || near_curve(p, q, Strip, pad) || near_curve(p, q, Barrier, pad) ||
           near_curve(p, q, Railing, pad);
}
static bool claim(Plan *p, Site *s, Claim box, int mode)
{
    if (mode) {
        Claim *claims = ecs_vec_first(&p->claims);
        for (int i = 0; i < ecs_vec_count(&p->claims); i++) {
            if (overlaps(box, claims[i])) {
                return false;
            }
        }
        for (int i = 0; i < 5; i++) {
            V q =
                i ? at(box.f, (i % 2 - .5f) * box.width, (float)0, (i > 2 ? .5f : -.5f) * box.depth)
                  : box.f.p;
            if (blocked(p, s, q, box.low, box.high, .06f)) {
                return false;
            }
            if ((mode >= 2 && street(p, q, .1f)) ||
                (mode == 2 && fabsf(grade(p, q) - box.low) > .12f)) {
                return false;
            }
        }
    }
    *ecs_vec_append_t(NULL, &p->claims, Claim) = box;
    return true;
}
typedef struct pcg_network_polygon {
    V v[72];
    int count;
} Polygon3;
static float area3(Polygon3 *p)
{
    float sum = 0;
    for (int i = 1; i + 1 < p->count; i++) {
        sum += cross2(vs(p->v[i], p->v[0]), vs(p->v[i + 1], p->v[0]));
    }
    return sum / 2;
}
static Polygon3 clip3(Polygon3 a, Polygon3 b)
{
    float sign = area3(&b) < 0 ? -1 : 1;
    for (int i = 0; i < b.count && a.count; i++) {
        V v = b.v[i], edge = vs(b.v[(i + 1) % b.count], v);
        Polygon3 out = {0};
        for (int j = 0; j < a.count && out.count < 70; j++) {
            V l = a.v[j], r = a.v[(j + 1) % a.count];
            float x = sign * cross2(edge, vs(l, v)), y = sign * cross2(edge, vs(r, v));
            if (x >= -1e-7f) {
                out.v[out.count++] = l;
            }
            if (x * y < 0 && fminf(fabsf(x), fabsf(y)) > 1e-7f) {
                out.v[out.count++] = vl(l, r, x / (x - y));
            }
        }
        a = out;
    }
    return a;
}
static Polygon3 outline3(Site *s)
{
    Frame f = basis(s);
    float x = s->width / 2 + (s->open ? 0 : .23f), z = s->depth / 2 + (s->open ? 0 : .23f);
    Polygon3 a = {.count = s->round ? 32 : 4};
    for (int i = 0; i < a.count; i++) {
        a.v[i] = s->round ? at(f, -x * sinf(i * PCG_PI / 16), 0, z * cosf(i * PCG_PI / 16))
                          : at(f, i == 1 || i == 2 ? x : -x, 0, i < 2 ? -z : z);
    }
    return a;
}
static Polygon3 facet3(Site *s, Polygon3 *ring, int i)
{
    V a = ring->v[i], b = ring->v[(i + 1) % ring->count];
    if (s->kind == Hip) {
        return (Polygon3){{a, b, center(s)}, 3};
    }
    a = ring->v[i * 2];
    b = ring->v[i * 2 + 1];
    return (Polygon3){
        {a, b, vl(b, ring->v[(i * 2 + 2) % 4], .5f), vl(a, ring->v[(i * 2 + 3) % 4], .5f)}, 4};
}
static void ridge(Plan *p, Site *a, Site *b)
{
    const PcgContact *r = contact(p, MountSeam, a->kind, b->kind);
    if (!r || a->open || b->open) {
        return;
    }
    Polygon3 x = outline3(a), z = outline3(b), both = clip3(x, z);
    if (fabsf(area3(&both)) <= .00005f) {
        return;
    }
    float longest = .001f;
    V q = {0};
    for (int i = 0; i < both.count; i++) {
        q = va(q, vm(both.v[i], 1.f / both.count));
    }
    for (int i = 0; i < (a->kind == Hip ? x.count : 2); i++) {
        for (int j = 0; j < (b->kind == Hip ? z.count : 2); j++) {
            Polygon3 poly = clip3(facet3(a, &x, i), facet3(b, &z, j));
            if (fabsf(area3(&poly)) < 1e-6f) {
                continue;
            }
            V start = {0}, end = {0};
            int hits = 0;
            for (int k = 0; k < poly.count; k++) {
                V c = poly.v[k], d = poly.v[(k + 1) % poly.count];
                float v = roof_height(a, c) - roof_height(b, c),
                      w = roof_height(a, d) - roof_height(b, d);
                if (fabsf(v) < .000001f || v * w < 0) {
                    end = fabsf(v) < .000001f ? c : vl(c, d, v / (v - w));
                    if (!hits++) {
                        start = end;
                    }
                }
            }
            if (hits >= 2 && hits < poly.count + 1 && gap(start, end) >= longest - .000005f) {
                longest = gap(start, end);
                q = vl(start, end, .5f);
            }
        }
    }
    float ha = roof_height(a, q), hb = roof_height(b, q);
    if (fabsf(ha - hb) > r->threshold || gap(q, both.v[0]) < r->clearance) {
        return;
    }
    q.y = fmaxf(ha, hb) + .12f;
    socket3(p, r->socket, a->id, b->id, frame(q, basis(a).d), 1, 1);
    note(p, a, va(q, up(.1f)), SignalSeamMount);
}
static bool joint_near(Plan *p, V pt, float d, PcgSiteKind kind)
{
    Joint *j = ecs_vec_first(&p->joints);
    for (int i = 0; i < ecs_vec_count(&p->joints); i++) {
        if (j[i].b->kind == kind && gap(j[i].f.p, pt) < d) {
            return true;
        }
    }
    return false;
}
static void joins3(Batch *m, Plan *p, Site *a, Site *b)
{
    float low = fmaxf(a->elevation, b->elevation),
          high = fminf(a->height + a->elevation, b->height + b->elevation);
    const PcgContact *joint = contact(p, FitJoint, a->kind, b->kind);
    if (!joint || high - low < joint->height) {
        return;
    }
    for (int i = 0; i < (a->round ? 32 : 4); i++) {
        for (int j = 0; j < (b->round ? 32 : 4); j++) {
            int l = a->round ? 0 : i, r = b->round ? 0 : j;
            float w = frontage(a, l) / (a->round ? 32 : 1),
                  d = frontage(b, r) / (b->round ? 32 : 1);
            Frame fa = face(a, l, a->round ? i * w : 0), fb = face(b, r, b->round ? j * d : 0);
            float t, u;
            if (!intersect3(fa.p, at(fa, w, 0, 0), fb.p, at(fb, d, 0, 0), &t, &u) ||
                fabsf(vd(fa.n, fb.n)) > .98f) {
                continue;
            }
            V pt = at(fa, t * w, 0, 0), n = unit3(va(fa.n, fb.n)), q = va(pt, vm(n, joint->offset));
            if (solid(p, NULL, vy(q, low + .1f), 0) ||
                joint_near(p, pt, joint->clearance, b->kind)) {
                continue;
            }
            Frame f = frame(pt, side3(n));
            *ecs_vec_append_t(NULL, &p->joints, Joint) =
                (Joint){a, b, f, l, t * w, joint->width, low, high};
            block(m, f, 0, (low + high) / 2, 0, joint->width, high - low, joint->width,
                  m->colors.frame_color);
            note(p, a, vy(q, (low + high) * .5f), SignalIntersection);
        }
    }
}
static void corbel(Batch *m, Site *s, Frame f, V tip, float drop, const PcgContact *rule)
{
    int count = limit(roundf(drop / (rule->height > 0 ? rule->height : .18f)), 3, 7);
    int sides = s->round ? 32 : 4;
    for (int row = 0; row < count; row++) {
        float t = (float)row / count;
        float radius = (s->width * .5f + .105f) * (1 - powf(t, 1.42f) * .98f);
        float bottom = s->elevation - drop * (row + 1) / count;
        float top = s->elevation - t * drop + (row ? 0 : .09f);
        float lip = bottom + (top - bottom) * .17f;
        Frame course = f;
        course.p = vl(f.p, tip, t);
        V ring[32];
        for (int i = 0; i < sides; i++) {
            V q = s->round ? axis(PCG_PI * .5f + i * PCG_PI / 16)
                           : vp(i == 0 || i == 3 ? -1 : 1, 0, i < 2 ? -1 : 1);
            ring[i] = at(course, q.x * radius, 0, q.z * radius);
        }
        for (int i = 0; i < sides; i++) {
            V a = ring[i], b = ring[(i + 1) % sides];
            V left = vy(vl(course.p, a, .96f), bottom), right = vy(vl(course.p, b, .96f), bottom);
            VColor stone = shade(m->colors.trim_color, .96f + vrand((i + row % 2) / 2, row) * .22f);
            quad(m, vy(a, top), vy(b, top), vy(b, lip), vy(a, lip), stone);
            quad(m, vy(a, lip), vy(b, lip), right, left, shade(stone, .66f));
            quad(m, vy(course.p, bottom), left, right, right, stone);
            quad(m, vy(course.p, top), vy(b, top), vy(a, top), vy(a, top), stone);
        }
    }
}
static bool brace_anchor(Plan *p, Site *s, V q, const PcgContact *rule, Frame *anchor)
{
    float best = rule->extent[0];
    bool found = false;
    for (int i = 0; i < p->count; i++) {
        Site *host = p->sites + i;
        if (!building(host) || host == s || host->elevation + rule->threshold >= s->elevation ||
            fabsf(host->height + host->elevation - s->elevation) > rule->clearance ||
            dist_house(host, q) > best) {
            continue;
        }
        if (dist_house(host, q) <= 0) {
            return !anchor;
        }
        for (int j = 0; j < (host->round ? 1 : 4); j++) {
            float u, distance = face_nearest(host, j, q, &u);
            if (distance > best) {
                continue;
            }
            Frame f = face(host, j, u);
            if (vd(vs(q, f.p), f.n) <= 0 || dist_house(s, at(f, 0, 0, -.05f)) > 0) {
                continue;
            }
            if (!anchor) {
                return true;
            }
            *anchor = f;
            best = distance;
            found = true;
        }
    }
    return found;
}

static void knee_braces(Batch *m, Plan *p, Site *s, const PcgContact *r)
{
    if (r->spacing <= 0 || r->extent[0] <= 0) {
        return;
    }
    for (int side = 0; side < (s->round ? 1 : 4); side++) {
        float len = frontage(s, side);
        int n = limit(ceilf(len / r->spacing), 1, 128);
        for (int i = 0; i < n; i++) {
            Frame edge = face(s, side, (i + .5f) * len / n), host;
            if (!brace_anchor(p, s, edge.p, r, &host) || vd(host.n, edge.n) < .6f) {
                continue;
            }
            float reach = vd(vs(edge.p, host.p), host.n);
            if (reach < .08f) {
                continue;
            }
            float drop = fminf(r->extent[1], .32f + reach * .87f);
            host.p.y = s->elevation - .09f;
            VColor oak = shade(m->colors.frame_color, .93f + vrand(i, side) * .15f);
            block(m, host, 0, -.073f, reach * .5f, .16f, .15f, reach + .11f, oak);
            block(m, host, 0, -drop * .5f, .025f, .15f, drop, .13f, oak);
            V foot = at(host, 0, -drop + .105f, .05f);
            V knee = at(host, 0, -.12f, reach * .86f);
            tube(m, foot, knee, .085f, .081f, oak, 6);
            block(m, host, 0, -drop + .08f, .08f, .17f, .11f, .14f, m->colors.board);
            gem(m, at(host, 0, -.068f, reach + .055f), .03f, .03f, m->colors.metal);
        }
    }
}

static void supports3(Batch *m, Plan *p, Site *s)
{
    Frame f = basis(s);
    float y = s->elevation;
    const PcgContact *rule = contact(p, FitPost, s->kind, SiteNone);
    if (!rule || y <= grade(p, f.p) + rule->threshold) {
        return;
    }
    const PcgContact *bracket = contact(p, FitBracket, s->kind, SiteNone);
    Site *host = NULL;
    int coverage = 0;
    if (bracket && !s->gallery) {
        for (int i = 0; i < p->count; i++) {
            Site *a = p->sites + i;
            if (!building(a) || a == s || a->elevation >= y - .24f ||
                a->height + a->elevation <= y + .18f) {
                continue;
            }
            int n = 0, total = 0;
            for (int j = 0; j < (s->round ? 1 : 4); j++) {
                float len = frontage(s, j);
                int steps = ceilf(len / fmaxf(.01f, bracket->spacing));
                for (int k = 0; k <= steps; k++) {
                    total++;
                    n += dist_house(a, face(s, j, len * k / steps).p) < 0;
                }
            }
            if (n > coverage && n < total) {
                host = a;
                coverage = n;
            }
        }
    }
    if (host) {
        float drop =
            fminf(y - fmaxf(grade(p, f.p), host->elevation) - .05f, s->width * bracket->width);
        if (drop >= bracket->threshold) {
            Frame tip = f;
            if (dist_house(host, f.p) >= 0) {
                float best = 1e9f;
                for (int k = 0; k < (host->round ? 1 : 4); k++) {
                    float u, d = face_nearest(host, k, f.p, &u);
                    if (d < best) {
                        best = d;
                        tip = face(host, k, u);
                    }
                }
            }
            corbel(m, s, f, tip.p, drop, bracket);
            *ecs_vec_append_t(NULL, &p->joints, Joint) = (Joint){host, s, f, -1, 0, 0, y - drop, y};
            note(p, s, vy(f.p, y - drop * .49f), SignalBracket);
            return;
        }
    }
    block(m, f, 0, y, 0, s->width + .13f, .18f, s->depth + .13f, m->colors.frame_color);
    note(p, s, vy(f.p, y * .58f), SignalSupport);
    knee_braces(m, p, s, rule);
    for (int i = 0; i < (s->round ? 8 : 6); i++) {
        V v = s->round ? axis(i * PCG_PI / 4) : vp(i < 3 ? i - 1 : 4 - i, 0, i < 3 ? -1 : 1);
        V q = at(f, v.x * s->width * rule->offset, 0, v.z * s->depth * rule->offset);
        float g = grade(p, q), low = g;
        for (int j = 0; j < p->count; j++) {
            Site *o = p->sites + j;
            if (o != s && building(o) && volume(o, q, low, y, 0)) {
                low = fmaxf(low, roof_height(o, q));
            }
        }
        if (low >= y ||
            (rule->spacing > 0 && rule->extent[0] > 0 && brace_anchor(p, s, q, rule, NULL))) {
            continue;
        }
        block(m, frame(q, f.d), 0, (low + y) / 2, 0, rule->width, y - low, rule->width,
              m->colors.frame_color);
        block(m, frame(q, f.d), 0, low + .12f, 0, .33f, .24f, .33f, m->colors.stone_color);
        if (low > g + .05f) {
            note(p, s, vy(q, low + .12f), SignalRoofContact);
        }
    }
}
static void solve_contacts(Batch *m, Plan *p)
{
    m->colors = finish3(p->world, p->finish);
    for (int i = 0; i < p->count; i++) {
        Site *a = p->sites + i;
        if (!building(a)) {
            continue;
        }
        for (int j = i + 1; j < p->count; j++) {
            Site *b = p->sites + j;
            if (building(b)) {
                ridge(p, a, b);
                joins3(m, p, a, b);
            }
        }
        supports3(m, p, a);
    }
}
typedef struct pcg_network_link {
    int i, j;
    float length;
} Link3;
static int compare_links(const void *a, const void *b)
{
    float d = ((Link3 *)a)->length - ((Link3 *)b)->length;
    return (d > 0) - (d < 0);
}
static V sagged(V a, V b, float sag, float t)
{
    return va(vl(a, b, t), up(-4 * sag * t * (1 - t)));
}
static void drape_span(Batch *m, V start, V end, float sag, int seed, const PcgDrape *style)
{
    float len = gap(start, end);
    int n = limit(floorf(len / fmaxf(.1f, style->spacing)), 2, 16);
    V dir = unit3(vy(vs(end, start), 0));
    for (int i = 0; i < n; i++) {
        int kind = (seed + i) % 3;
        float h = style->height * (kind == 0 ? .69f : kind == 1 ? 1 : .85f);
        float w = fminf(style->width * (kind == 1 ? .8f : 1), .8f * len / n);
        VColor color = packed(style->cloth[(seed + i) % 4]);
        V row[11], prev[11];
        for (int j = 0; j <= 8; j++) {
            float v = j / 8.f;
            for (int k = 0; k <= 10; k++) {
                float u = k / 10.f - .5f, t = (i + .5f) / n + u * w / len;
                V top = sagged(start, end, sag, t);
                float neck = kind == 2 ? fmaxf(0, .2f - fabsf(u)) * .31f : 0;
                float wave = sinf(u * 15 + i + v * .8f);
                float fall = v * (h + wave * .018f) + neck * (1 - v);
                float drift = style->fold * v * (1.8f + wave);
                Frame f = frame(top, dir);
                row[k] = at(f, v * .036f, -fall, drift);
                if (!j && (k == 2 || k == 8)) {
                    block(m, f, 0, -.012f, 0, .034f, .084f, .039f, packed(style->clip));
                }
                if (j && k && !(kind == 2 && j > 3 && (k <= 2 || k > 8))) {
                    bool stripe = kind == 1 && (j == 2 || j == 7);
                    quad(m, prev[k - 1], prev[k], row[k], row[k - 1],
                         stripe ? packed(style->cloth[(seed + i + 1) % 4]) : color);
                }
            }
            memcpy(prev, row, sizeof(row));
        }
    }
}

static void connect_ports(Plan *p, Batch *m)
{
    Port *ports = ecs_vec_first(&p->ports);
    const PcgContact *r = contact(p, SpanSockets, SiteNone, SiteNone);
    if (!r) {
        return;
    }
    ecs_vec_t pairs = {0};
    int n = ecs_vec_count(&p->ports);
    for (int i = 0; i < n; i++) {
        for (int j = i + 1; j < n; j++) {
            Frame a = ports[i].f, b = ports[j].f;
            if (ports[i].host == ports[j].host || fabsf(a.p.y - b.p.y) > r->height) {
                continue;
            }
            float len = gap(a.p, b.p);
            if (len < r->extent[0] || len > r->extent[1]) {
                continue;
            }
            V d = unit3(vy(vs(b.p, a.p), 0));
            if (vd(d, a.n) < r->threshold || vd(d, b.n) > -r->threshold) {
                continue;
            }
            *ecs_vec_append_t(NULL, &pairs, Link3) = (Link3){i, j, len};
        }
    }
    if (ecs_vec_count(&pairs) > 1) {
        qsort(ecs_vec_first(&pairs), ecs_vec_count(&pairs), sizeof(Link3), compare_links);
    }
    for (int i = 0; i < ecs_vec_count(&pairs); i++) {
        Link3 q = *ecs_vec_get_t(&pairs, Link3, i);
        Port *a = ports + q.i, *b = ports + q.j;
        if (a->used || b->used) {
            continue;
        }
        V start = a->f.p, end = b->f.p;
        int steps = ceilf(q.length / .13f);
        float sag = fminf(q.length * r->offset, .55f);
        bool clear = true;
        for (int j = 0; j <= steps && clear; j++) {
            V v = sagged(start, end, sag, (float)j / steps);
            if (blocked(p, NULL, v, v.y - r->clearance, v.y, .025f)) {
                clear = false;
            }
            for (int k = 0; k < p->curves; k++) {
                Route *c = p->paths + k;
                if (c->site->kind != Barrier) {
                    continue;
                }
                float u;
                if (nearest3(c, v, &u) < c->site->width * .5f &&
                    v.y - r->clearance < grade(p, v) + sample(c, u).p.y + .17f) {
                    clear = false;
                }
            }
        }
        if (!clear) {
            continue;
        }
        V mid = sagged(start, end, sag, .5f);
        bool high = mid.y > r->width;
        note(p, a->host, mid, high ? SignalHighSpan : SignalLowSpan);
        a->used = b->used = true;
        const PcgDrape *style = !high && r->alternate && ecs_is_alive(p->world, r->alternate)
                                    ? ecs_get(p->world, r->alternate, PcgDrape)
                                    : NULL;
        if (style) {
            drape_span(m, start, end, sag, q.i, style);
        }
        V prev = start;
        for (int j = 1; j <= steps; j++) {
            V v = sagged(start, end, sag, (float)j / steps);
            beam(m, prev, v, .013f, m->colors.frame_color);
            if (j % (high ? 3 : 5) == 0 && j < steps - 1) {
                socket3(p, high ? r->socket : r->alternate, a->host->id, q.i * 1024 + j,
                        frame(v, unit3(vy(vs(end, start), 0))), 1, 1);
            }
            prev = v;
        }
    }
    ecs_vec_fini_t(NULL, &pairs, Link3);
}
