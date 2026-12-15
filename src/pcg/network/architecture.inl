typedef struct pcg_network_opening {
    float u, y, w, h;
    int id;
    bool door, grate, corner, attic, merged, terraced;
    ArchStyle arch;
    float inset;
} Aperture;
typedef struct pcg_network_facade {
    Aperture slots[64];
    int count;
    float length;
    bool round;
} Facade;

static float face_delta(Facade *f, float a, float b)
{
    float x = fabsf(a - b);
    return f->round ? fminf(x, f->length - x) : x;
}
static bool available(Facade *f, Aperture o, float pad, float vertical)
{
    for (int i = 0; i < f->count; i++) {
        Aperture b = f->slots[i];
        if (b.y + b.h > o.y - vertical && b.y < o.y + o.h + vertical &&
            face_delta(f, o.u, b.u) < (o.w + b.w) * .5f + pad - .00001f) {
            return false;
        }
    }
    return true;
}
static void append_slot(Facade *f, Aperture a)
{
    if (f->count < 64) {
        f->slots[f->count++] = a;
    }
}
#include "courses.inl"
static void add_door(Plan *p, Site *s, Facade *f, int side, Site *source, float u, float width,
                     float level)
{
    if (s->height < 1.35f) {
        return;
    }
    float w = fminf(width, f->length * .76f);
    u = f->round ? fmodf(u + f->length, f->length) : limit(u, .57f * w, f->length - .57f * w);
    float bottom =
        s->elevation + level * (source->kind == Portal ? limit(floorf(source->elevation / level), 0,
                                                               roundf(s->height / level) - 1)
                                                       : 0);
    PcgDoorStyle style = source->door_style;
    if (style == DoorAuto) {
        style = s->masonry || s->kind == Hip ? DoorRound :
                vrand(s->id, source->id) < .48f ? DoorFlat : DoorPointed;
    }
    ArchStyle arch = style == DoorFlat ? ArchFlat : style == DoorPointed ? ArchPointed : ArchRound;
    float inset = source->kind == Portal ? limit(source->inset, 0, .55f) : .13f;
    for (int j = 0; j < f->count; j++) {
        Aperture a = f->slots[j];
        if (a.door && fabsf(a.y - bottom) < 1.5f && face_delta(f, u, a.u) < (w + a.w) * .5f) {
            Site *existing = find_site(p, a.id);
            if (source->kind == Portal && !a.grate && existing && existing->kind == Strip) {
                f->slots[j].id = source->id;
                f->slots[j].arch = arch;
                f->slots[j].inset = inset;
            }
            return;
        }
    }
    Frame q = face(s, side, u);
    V outside = at(q, 0, 0, .46f);
    float g = grade(p, outside);
    const PcgContact *rule = contact(p, ConnectEntrance, s->kind, source->kind);
    bool path = source->kind == Strip;
    if (path && (!rule || bottom - g >= rule->threshold)) {
        return;
    }
    bool drain = path && bottom < -.22f && (wet(p, outside) || wet(p, q.p));
    if (drain) {
        bottom = fmaxf(.09f, bottom + .32f);
    }
    append_slot(f, (Aperture){u, bottom, w, drain ? .6f : fminf(2.18f, level * .88f), source->id,
                              true, drain, .arch = arch, .inset = inset});
    if (path) {
        note(p, s, vy(q.p, bottom + (drain ? .5f : .8f)), drain ? SignalGrate : SignalEntrance);
    }
    if (source->kind == ApertureSite) {
        note(p, source, vy(q.p, bottom + .9f), SignalThreshold);
    }
}
static ecs_vec_t clear_bays(Plan *p, Site *s, Facade *f, int side, float lo, float hi, float pad)
{
    ecs_vec_t ranges = {0}, free_ranges = {0};
    float len = f->length;
    for (int j = 0; j < p->count; j++) {
        Site *b = p->sites + j;
        if (!building(b) || b == s || b->elevation > hi ||
            dist_house(b, center(s)) > s->width + s->depth) {
            continue;
        }
        runs3(&ranges, (Field3){p, NULL, NULL, s, b, side, lo, hi}, len);
    }
    for (int j = 0; j < ecs_vec_count(&p->joints); j++) {
        Joint a = *ecs_vec_get_t(&p->joints, Joint, j);
        if (a.a != s || a.low > hi || a.high < lo) {
            continue;
        }
        if (a.side < 0) {
            runs3(&ranges, (Field3){p, NULL, NULL, s, a.b, side, lo, hi, .1f}, len);
        } else if (a.side == side && a.b->kind == Barrier) {
            around3(&ranges, a.u, a.width, len, s->round);
        }
    }
    if (pad >= 0) {
        for (int j = 0; j < f->count; j++) {
            Aperture a = f->slots[j];
            if (a.y + a.h + .12f >= lo && a.y - .12f <= hi) {
                around3(&ranges, a.u, a.w + 2 * pad, len, s->round);
            }
        }
    }
    sort_runs(&ranges);
    float start = 0;
    for (int j = 0; j <= ecs_vec_count(&ranges); j++) {
        Interval a = j == ecs_vec_count(&ranges) ? (Interval){len, len}
                                                 : *ecs_vec_get_t(&ranges, Interval, j);
        if (a.hi <= start || a.lo > len) {
            continue;
        }
        if (a.lo - start > .08f) {
            *ecs_vec_append_t(NULL, &free_ranges, Interval) = (Interval){start, a.lo};
        }
        start = fmaxf(start, a.hi);
    }
    ecs_vec_fini_t(NULL, &ranges, Interval);
    return free_ranges;
}
static int compare_glazing(const void *aa, const void *bb)
{
    const Aperture *a = aa, *b = bb;
    return a->u < b->u ? -1 : a->u > b->u;
}
static int compare_anchors(const void *aa, const void *bb)
{
    Site *a = *(Site **)aa, *b = *(Site **)bb;
    return a->elevation < b->elevation   ? -1
           : a->elevation > b->elevation ? 1
                                         : (a->id > b->id) - (a->id < b->id);
}
static void glazing(Plan *p, Site *s, Facade *walls, float level)
{
    const PcgContact *r = contact(p, FitGlazing, s->kind, ApertureSite);
    if (!r || s->height < 1.1f) {
        return;
    }
    Facade pending[4] = {0};
    ecs_vec_t anchors = {0};
    for (int i = 0; i < p->count; i++) {
        Site *a = p->sites + i;
        if (a->kind == ApertureSite && a->host == s->id) {
            *ecs_vec_append_t(NULL, &anchors, Site *) = a;
        }
    }
    if (ecs_vec_count(&anchors) > 1) {
        qsort(ecs_vec_first(&anchors), ecs_vec_count(&anchors), sizeof(Site *), compare_anchors);
    }
    for (int i = 0; i < ecs_vec_count(&anchors); i++) {
        Site *a = *ecs_vec_get_t(&anchors, Site *, i);
        int side = s->round ? 0 : a->side & 3;
        Facade *f = walls + side;
        float len = f->length, w = fminf(a->width > 0 ? a->width : r->width, len * .63f),
              h = fminf(r->height, s->height * .46f);
        float u = limit(a->u, 0, 1) * len,
              y = s->elevation + limit(a->elevation, .15f, s->height - h * .5f - .13f);
        if (y - h / 2 <= grade(p, at(face(s, side, u), 0, 0, .17f)) + r->threshold) {
            add_door(p, s, f, side, a, u, fmaxf(.76f, w), level);
            continue;
        }
        Aperture o = {u, y - h / 2, w, h, a->id};
        if (!available(f, o, .16f, .1f)) {
            float best = .48001f;
            for (int j = 0; j < f->count; j++) {
                for (int k = -1; k <= 1; k += 2) {
                    Aperture q = f->slots[j];
                    float t = q.u + k * ((q.w + w) / 2 + .16f);
                    if (s->round) {
                        t = fmodf(t + len, len);
                    } else if (t <= w * .52f || t >= len - w * .52f) {
                        continue;
                    }
                    o.u = t;
                    float d = face_delta(f, t, a->u * len);
                    if (d < best && available(f, o, .16f, .1f)) {
                        best = d;
                        u = t;
                    }
                }
            }
            if (best > .48f) {
                continue;
            }
            o.u = u;
        }
        if (!s->round && fminf(u, len - u) < w * .52f) {
            bool end = u > len / 2;
            int other = (side + (end ? 1 : 3)) % 4;
            o.corner = true;
            o.w *= .75f;
            o.u = end ? len - w * .28f : w * .28f;
            append_slot(f, o);
            o.u = end ? w * .25f : walls[other].length - w * .25f;
            append_slot(walls + other, o);
            note(p, a, vy(face(s, side, end ? len : 0).p, y), SignalCorner);
        } else {
            append_slot(pending + side, o);
        }
    }
    ecs_vec_fini_t(NULL, &anchors, Site *);
    for (int side = 0; side < (s->round ? 1 : 4); side++) {
        Facade *f = walls + side, *list = pending + side;
        qsort(list->slots, list->count, sizeof(Aperture), compare_glazing);
        int count = 0;
        for (int i = 0; i < list->count; i++) {
            Aperture a = list->slots[i], *prev = count ? list->slots + count - 1 : NULL;
            if (prev && fabsf(a.y - prev->y) <= r->spacing &&
                a.u - a.w / 2 <= prev->u + prev->w / 2 + r->clearance) {
                float lo = prev->u - prev->w / 2, hi = fmaxf(prev->u + prev->w / 2, a.u + a.w / 2);
                prev->w = hi - lo;
                prev->u = (lo + hi) / 2;
                if (p->preview && a.id == p->selected) {
                    prev->id = a.id;
                }
                prev->merged = true;
            } else {
                list->slots[count++] = a;
            }
        }
        if (count > 1 && s->round) {
            Aperture *a = list->slots, b = list->slots[count - 1];
            if (fabsf(a->y - b.y) <= r->spacing &&
                a->u - a->w / 2 + f->length <= b.u + b.w / 2 + r->clearance) {
                float lo = b.u - b.w / 2 - f->length,
                      hi = fmaxf(a->u + a->w / 2, b.u + b.w / 2 - f->length);
                a->u = fmodf((lo + hi) / 2 + f->length, f->length);
                a->w = fminf(hi - lo, f->length);
                if (p->preview && b.id == p->selected) {
                    a->id = b.id;
                }
                a->merged = true;
                count--;
            }
        }
        for (int i = 0; i < count; i++) {
            Aperture o = list->slots[i];
            append_slot(f, o);
            if (o.merged) {
                note(p, find_site(p, o.id), vy(face(s, side, o.u).p, o.y + o.h / 2), SignalMerge);
            }
        }
    }
}
static void solve_facades(Plan *p, Site *s, Facade *walls)
{
    int faces = s->round ? 1 : 4, floors = fmaxf(1, floorf((s->height + .45f) / 2.35f));
    float level = s->height / floors;
    for (int i = 0; i < faces; i++) {
        Facade *f = walls + i;
        float len = f->length = frontage(s, i);
        f->round = s->round;
        for (int j = 0; j < p->curves; j++) {
            Route *c = p->paths + j;
            if (c->site->kind != Strip) {
                continue;
            }
            int n = s->round ? 32 : 1;
            for (int k = 0; k < n; k++) {
                V a = face(s, i, len * k / n).p, b = face(s, i, len * (k + 1) / n).p;
                for (int l = 1; l < c->count; l++) {
                    float t, v;
                    if (intersect3(a, b, c->points[l - 1], c->points[l], &t, &v)) {
                        float w = limit(segment_width(c, l, v), .76f, 2.25f);
                        add_door(p, s, f, i, c->site, len * (k + t) / n, w, level);
                    }
                }
            }
            if (!c->site->closed) {
                for (int k = 0; k < c->count; k += c->count - 1) {
                    float u = 0, d = face_nearest(s, i, c->points[k], &u);
                    Frame b = face(s, i, u);
                    float w = route_width(c, k);
                    if (d < w * .48f && vd(b.n, vs(c->points[k], b.p)) >= -.04f) {
                        add_door(p, s, f, i, c->site, u, limit(w, .76f, 2.25f), level);
                    }
                }
            }
        }
    }
    for (int j = 0; j < p->count; j++) {
        Site *a = p->sites + j;
        if (a->kind != Portal || a->host != s->id) {
            continue;
        }
        int i = s->round ? 0 : a->side & 3;
        add_door(p, s, walls + i, i, a, a->u * walls[i].length, a->width > 0 ? a->width : .94f,
                 level);
    }
    glazing(p, s, walls, level);
    const PcgContact *r = contact(p, RepeatBays, s->kind, SiteNone);
    if (!s->bays || !r || r->spacing < .05f || s->height < 1.35f) {
        return;
    }
    for (int side = 0; side < faces; side++) {
        Facade *f = walls + side;
        int count = fmaxf(1, roundf(f->length / r->spacing));
        for (int k = 0; k < floors; k++) {
            float y = s->elevation + level * (k + .55f), h = fminf(r->height, level * .55f);
            ecs_vec_t spans = clear_bays(p, s, f, side, y - h / 2 - .22f, y + h / 2, -1);
            for (int j = 0; j < count; j++) {
                float u = f->length * (j + .5f) / count;
                bool clear = false;
                for (int t = 0; t < ecs_vec_count(&spans); t++) {
                    Interval a = *ecs_vec_get_t(&spans, Interval, t);
                    if (a.lo <= u - .54f && a.hi >= u + .54f) {
                        clear = true;
                    }
                }
                Aperture o = {u, y - h / 2, r->width, h};
                if (!clear || !available(f, o, .74f - o.w / 2, .15f)) {
                    continue;
                }
                for (int z = -1; z <= 1; z++) {
                    if (blocked(p, s, face(s, side, u + .55f * z).p, y - h / 2 - .22f, y + h / 2,
                                .06f)) {
                        clear = false;
                    }
                }
                if (!clear) {
                    continue;
                }
                append_slot(f, o);
                note(p, s, vy(face(s, side, u).p, y), SignalBay);
            }
            ecs_vec_fini_t(NULL, &spans, Interval);
        }
        const PcgContact *a = contact(p, FitArch, s->kind, RoofOpening);
        if (a && side % 2 && !s->open && s->pitch >= a->threshold) {
            float h = fminf(a->height, s->pitch * .55f), top = s->height + s->elevation;
            Frame q = face(s, side, f->length / 2);
            if (!blocked(p, s, q.p, top, top + a->offset + h, .06f)) {
                append_slot(f,
                            (Aperture){f->length / 2, top + a->offset, a->width, h, .attic = true});
                note(p, s, vy(q.p, top + a->offset + h / 2), SignalGableOpening);
            }
        }
    }
}
static void gallery_railing(Batch *m, V a, V b)
{
    beam(m, va(a, up(.64f)), va(b, up(.64f)), .05f, m->colors.board);
    beam(m, va(a, up(.14f)), va(b, up(.14f)), .043f, m->colors.frame_color);
    int count = fmaxf(1, roundf(gap(a, b) / .19f));
    for (int i = 0; i < count; i++) {
        V q = vl(a, b, (float)i / count);
        tube(m, va(q, up(.1f)), va(q, up(.65f)), .033f, .033f, m->colors.frame_color, 4);
    }
}
static bool door_clearance(Plan *p, V at, float high)
{
    for (int i = 0; i < p->count; i++) {
        Site *s = p->sites + i;
        if (!building(s)) {
            continue;
        }
        for (int k = 0; k < (s->round ? 1 : 4); k++) {
            Facade *f = p->facades + 4 * i + k;
            for (int j = 0; j < f->count; j++) {
                Aperture *o = f->slots + j;
                if (o->door && o->y < high && gap(face(s, k, o->u).p, at) < o->w * .5f + .69f) {
                    return true;
                }
            }
        }
    }
    return false;
}
static void balcony(Batch *m, Plan *p, Site *s, Frame origin, float y, float depth)
{
    typedef struct {
        V a, b;
        bool free;
    } Edge3;
    ecs_vec_t rim = {0};
    int start = 0;
    float best = 1e8f;
    for (int k = 0; k < (s->round ? 1 : 4); k++) {
        float l = frontage(s, k);
        int n = s->round ? 32 : ceilf(l / .36f);
        for (int i = 0; i < n; i++) {
            Frame q = face(s, k, l * i / n);
            V b = s->round ? va(q.p, vm(unit3(vs(q.p, center(s))), depth))
                           : at(q, depth * (2.f * i / n - 1), 0, depth);
            float d = gap(q.p, origin.p);
            if (d < best) {
                best = d;
                start = ecs_vec_count(&rim);
            }
            bool clear = true;
            float samples[] = {.05f, .5f, 1};
            for (int j = 0; j < 3; j++) {
                if (blocked(p, s, vl(q.p, b, samples[j]), y - .14f, y + 1.6f, .06f)) {
                    clear = false;
                }
            }
            *ecs_vec_append_t(NULL, &rim, Edge3) = (Edge3){vy(q.p, y), vy(b, y), clear};
        }
    }
    int n = ecs_vec_count(&rim), count = 0;
    Edge3 *r = ecs_vec_first(&rim);
    while (count < n && r[(start + count) % n].free && r[(start + count + 1) % n].free) {
        count++;
    }
    if (count) {
        while (count < n && r[(start + n - 1) % n].free) {
            start = (start + n - 1) % n;
            count++;
        }
    }
    if (count >= 3) {
        note(p, s, at(origin, 0, y + .37f, .74f), SignalTerrace);
        for (int i = 0; i < count; i++) {
            Edge3 a = r[(start + i) % n], b = r[(start + i + 1) % n];
            for (int k = 0; k < (s->round ? 1 : 4); k++) {
                Facade *wall = p->facades + 4 * (s - p->sites) + k;
                for (int j = 0; j < wall->count; j++) {
                    Aperture *o = wall->slots + j;
                    if (o->door && o->y == y && gap(face(s, k, o->u).p, a.a) < .42f) {
                        o->terraced = true;
                    }
                }
            }
            VColor wood = m->colors.frame_color;
            V under = up(-.13f);
            quad(m, a.a, a.b, b.b, b.a, shade(m->colors.board, .93f + vrand(i, 0) * .14f));
            quad(m, va(a.a, under), va(b.a, under), va(b.b, under), va(a.b, under), wood);
            quad(m, va(a.b, under), va(b.b, under), b.b, a.b, wood);
            beam(m, va(a.b, up(-.025f)), va(b.b, up(-.025f)), .055f, m->colors.board);
            gallery_railing(m, a.b, b.b);
            if (i % 4 == 0 || i == count - 1) {
                tube(m, va(a.b, up(-.15f)), va(a.b, up(.71f)), .072f, .072f, wood, 4);
                tube(m, va(a.a, up(-.8f)), va(a.b, up(-.09f)), .089f, .089f, wood, 4);
                tube(m, va(a.a, up(-.16f)), va(a.b, up(-.16f)), .092f, .092f, wood, 4);
            }
            if (count != n && (i == 0 || i == count - 1)) {
                Edge3 end = i == 0 ? a : b;
                gallery_railing(m, end.a, end.b);
                tube(m, va(end.a, up(-.08f)), va(end.b, up(-.08f)), .088f, .088f, wood, 4);
            }
            float g = grade(p, a.b);
            if (i % 7 || street(p, a.b, .27f) || g > y - .8f || blocked(p, s, a.b, g, y, .06f) ||
                door_clearance(p, a.b, y)) {
                continue;
            }
            Frame foot = frame(vy(a.b, g), axis(0));
            if (!claim(p, s, (Claim){foot, .2f, .2f, g, y}, 1)) {
                continue;
            }
            tube(m, foot.p, a.b, .129f, .106f, wood, 4);
            block(m, foot, 0, .11f, 0, .28f, .22f, .28f, m->colors.stone_color);
            V along = unit3(vs(b.b, a.b));
            for (int side = -1; side <= 1; side += 2) {
                tube(m, va(a.b, up(-.65f)), va(va(a.b, vm(along, side * .45f)), up(-.11f)), .065f,
                     .065f, wood, 4);
            }
        }
    }
    ecs_vec_fini_t(NULL, &rim, Edge3);
}
static void mount_panel(Batch *m, Plan *p, Site *s, const PcgContact *rule, int slot, Frame f,
                        float width, float height)
{
    socket3(p, rule->socket, s->id, slot, f, width, height);
    if (!rule->socket || !ecs_is_alive(p->world, rule->socket)) {
        return;
    }
    const PcgPennant *style = ecs_get(p->world, rule->socket, PcgPennant);
    if (!style || style->width <= 0 || style->height <= 0) {
        return;
    }
    float w = style->width * .5f, h = style->height * .5f, fold = style->fold;
    float corner = limit(style->point, 0, style->height);
    VColor cloth = packed(style->cloth[(unsigned)s->id % 3]), trim = packed(style->trim);
    tube(m, at(f, -w - .13f, h, 0), at(f, w + .13f, h, 0), .039f, .039f, packed(style->rod), 7);
    for (int k = -1; k <= 1; k += 2) {
        V rod = at(f, w * k, h, 0);
        tube(m, at(f, w * k, h, -rule->offset), rod, .032f, .032f, packed(style->bracket), 5);
        gem(m, at(f, (w + .13f) * k, h, 0), .061f, .08f, packed(style->finial));
        V a = at(f, k * w, h - .02f, 0), b = at(f, k * w, -h + corner, 0);
        V bottom = at(f, 0, -h, fold), top = at(f, 0, h - .02f, fold);
        if (k < 0) {
            quad(m, a, b, bottom, top, cloth);
        } else {
            quad(m, top, bottom, b, a, cloth);
        }
        tube(m, a, b, .016f, .016f, trim, 4);
        tube(m, b, bottom, .016f, .016f, trim, 4);
        V crest = at(f, 0, h * .5625f, fold + .02f),
          wing = at(f, k * w * 18 / 31, h * .125f, fold * 2 / 3);
        V point = at(f, 0, -h * .2625f, fold + .02f);
        quad(m, k < 0 ? crest : point, wing, k < 0 ? point : crest, k < 0 ? point : crest, trim);
    }
}

static void fittings(Batch *m, Plan *p, Site *s, Facade *f, int side, int j, bool stone)
{
    Aperture a = f->slots[j];
    if (a.grate || a.corner) {
        return;
    }
    int slot = side * 128 + j;
    Frame q = face(s, side, a.u);
    if (a.door) {
        if (s->storefront && s->elevation + s->height - a.y > a.h + 1.4f) {
            const PcgContact *r = contact(p, MountPanel, s->kind, SiteNone);
            float level = a.y + a.h + .76f;
            Frame sign = local3(q, 0, level, .19f);
            if (r && claim(p, s, (Claim){sign, .86f, .28f, level - .68f, level + .68f}, 1)) {
                mount_panel(m, p, s, r, slot, sign, 1, 1);
                note(p, s, vy(q.p, level), SignalPanelMount);
            }
        }
        if (fabsf(a.y - grade(p, q.p)) >= .27f) {
            return;
        }
        const PcgContact *extra = NULL;
        for (int i = 0; i < ecs_vec_count(&p->contacts); i++) {
            PcgContact *r = ecs_vec_get_t(&p->contacts, PcgContact, i);
            if (r->op != MountSide || (r->from && r->from != s->kind) ||
                (r->to && r->to != Portal)) {
                continue;
            }
            if (r->threshold > 0) {
                extra = r;
            }
            bool placed = false;
            for (int k = -1; k <= 1; k += 2) {
                float u = a.u + k * ((a.w + r->width) * .5f + r->spacing);
                if (!s->round && (u < r->width * .48f || u > f->length - r->width * .48f)) {
                    continue;
                }
                Frame b = local3(face(s, side, u), 0, a.y, r->offset);
                if (!claim(p, s, (Claim){b, r->width, .85f, a.y, a.y + r->height}, 2)) {
                    continue;
                }
                socket3(p, r->socket, s->id, slot + (k > 0 && s->storefront ? 512 : 0), b, 1, 1);
                note(p, s, va(b.p, up(.4f)), SignalSideMount);
                if (r->width > 1) {
                    note(p, s, va(b.p, up(.55f)), SignalWideMount);
                }
                placed = true;
                if (!s->storefront) {
                    return;
                }
            }
            if (placed) {
                break;
            }
        }
        if (s->storefront && s->round && extra) {
            for (int k = -1; k <= 1; k += 2) {
                float u = a.u + k * (a.w * .5f + extra->threshold);
                Frame b = local3(face(s, side, u), 0, a.y, extra->offset);
                if (claim(p, s, (Claim){b, extra->width, .85f, a.y, a.y + extra->height}, 3)) {
                    socket3(p, extra->socket, s->id, slot + (k > 0 ? 1536 : 1024), b, 1, 1);
                    note(p, s, va(b.p, up(.55f)), SignalWideMount);
                }
            }
        }
        return;
    }
    float y = a.y + a.h / 2;
    if (stone) {
        note(p, s, vy(q.p, y), SignalLancet);
    }
    if (!a.attic) {
        *ecs_vec_append_t(NULL, &p->ports, Port) = (Port){s, local3(q, 0, y + .2f, .2f)};
    }
    const PcgContact *jamb = contact(p, MountJamb, s->kind, ApertureSite),
                     *sill = contact(p, MountSill, s->kind, ApertureSite);
    if (stone && (!s->round || !jamb || s->height >= jamb->threshold)) {
        return;
    }
    if (jamb) {
        float room = a.w / 2 + jamb->width;
        bool clear = s->round || (a.u >= room && a.u + room <= f->length);
        for (int i = 0; i < f->count && clear; i++) {
            Aperture b = f->slots[i];
            if (i != j && face_delta(f, b.u, a.u) < room + b.w / 2 + .08f && b.y < a.y + a.h &&
                b.y + b.h > a.y) {
                clear = false;
            }
        }
        if (clear &&
            claim(p, s, (Claim){local3(q, 0, 0, jamb->offset), room * 2, .27f, a.y, a.y + a.h},
                  1)) {
            for (int k = -1; k <= 1; k += 2) {
                socket3(p, jamb->socket, s->id, slot * 3 + k,
                        local3(q, k * (a.w + jamb->width) / 2, y, jamb->offset), 1, a.h);
            }
            note(p, s, vy(q.p, y), SignalJambMount);
        }
    }
    if (sill) {
        Frame b = local3(q, 0, a.y - .13f, sill->offset);
        if (claim(p, s, (Claim){b, a.w, .33f, a.y - sill->height, a.y - .01f}, 1)) {
            socket3(p, sill->socket, s->id, slot, b, a.w, 1);
            note(p, s, vy(b.p, y - .55f), SignalSillMount);
        }
    }
}
static void frame_bays(Batch *m, Plan *p, Site *s, Facade *f, int side, VColor wood,
                       const PcgContact *rule)
{
    int floors = fmaxf(1, floorf((s->height + .45f) / 2.35f));
    float story = s->height / floors, top = s->elevation + s->height;
    if (!s->open && s->kind == Gable) {
        top -= fmaxf(0, .18f * s->pitch / s->depth - .02f) + s->sag;
    } else if (!s->open && s->kind == Hip && !s->gallery && !has_crown(p, s)) {
        Frame edge = face(s, side, f->length / 2);
        top = fminf(top, roof_height(s, at(edge, 0, 0, .09f)));
    }
    if (!side) {
        note(p, s, vy(face(s, side, f->length / 2).p, s->height + s->elevation - .1f),
             SignalFraming);
    }
    for (int i = 0; i <= floors; i++) {
        float y = limit(s->elevation + i * story, s->elevation + .1f, top - .08f);
        for (int pass = 0; pass <= (i < floors); pass++) {
            float lo = pass ? s->elevation + i * story + .11f : y - .08f,
                  hi = pass ? fminf(top, s->elevation + (i + 1) * story) - .1f : y + .08f;
            ecs_vec_t spans = clear_bays(p, s, f, side, lo, hi, pass ? .18f : .1f);
            for (int j = 0; j < ecs_vec_count(&spans); j++) {
                Interval a = *ecs_vec_get_t(&spans, Interval, j);
                float w = a.hi - a.lo;
                Frame b = face(s, side, a.lo);
                if (!pass) {
                    trim_block(m, b, w / 2, y, .02f, w, .105f, .13f, wood);
                    continue;
                }
                int n = ceilf(w / fmaxf(.05f, rule->spacing));
                for (int k = 0; k <= n; k++) {
                    float x = w * k / n;
                    if (a.lo + x > .2f && a.lo + x < f->length - .2f) {
                        trim_block(m, b, x, (lo + hi) / 2, .02f, .078f, hi - lo, .12f, wood);
                    }
                    if (!k || w / n < .73f) {
                        continue;
                    }
                    bool left = (x + a.lo) * 2 - w / n < f->length;
                    V start = at(b, left ? x - w / n : x, lo, .025f);
                    V end = at(b, left ? x : x - w / n, lo + (hi - lo) * .72f, .025f);
                    if (m->flat_trim) {
                        V offset = vm(unit3(vc(vs(end, start), b.n)), .028f);
                        quad(m, vs(start, offset), vs(end, offset), va(end, offset),
                             va(start, offset), wood);
                    } else {
                        beam(m, start, end, .056f, wood);
                    }
                }
            }
            ecs_vec_fini_t(NULL, &spans, Interval);
        }
    }
}
static void free_panel(Batch *m, Plan *p, Site *s, Facade *f, int side)
{
    const PcgContact *r = contact(p, MountPanel, s->kind, SiteNone);
    if (!r || s->height < r->threshold) {
        return;
    }
    float y = s->elevation + s->height - r->height;
    ecs_vec_t spans = clear_bays(p, s, f, side, y - .86f, y + .86f, r->spacing);
    Interval *items = ecs_vec_first(&spans);
    for (;;) {
        int best = -1;
        float width = r->width;
        for (int j = 0; j < ecs_vec_count(&spans); j++) {
            if (items[j].hi - items[j].lo >= width) {
                width = items[j].hi - items[j].lo;
                best = j;
            }
        }
        if (best < 0 || width <= 0) {
            break;
        }
        Frame q = face(s, side, items[best].lo + width / 2);
        items[best].hi = items[best].lo;
        Frame b = local3(q, 0, y + .86f, r->offset);
        if (!claim(p, s, (Claim){b, .91f, r->clearance, y - .84f, y + .86f}, 1)) {
            continue;
        }
        mount_panel(m, p, s, r, side, local3(b, 0, -.86f, 0), r->width, 1.7f);
        note(p, s, vy(q.p, y), SignalPanelMount);
        break;
    }
    ecs_vec_fini_t(NULL, &spans, Interval);
}
static void entrance(Batch *m, Plan *p, Site *s, Frame f, Aperture o)
{
    float w = o.w, h = o.h, g = grade(p, at(f, 0, 0, .46f));
    Frame a = local3(f, 0, o.y, 0);
    if (o.grate) {
        block(m, a, 0, h / 2, .04f, w, h, .09f, m->colors.metal);
        for (int i = -2; i <= 2; i++) {
            block(m, a, i * w / 6, h / 2, .11f, .04f, h, .06f, m->colors.stone_color);
        }
        return;
    }
    bool flat = o.arch == ArchFlat;
    float rise = flat ? 0 : arch_rise(w, h, o.arch == ArchPointed);
    float inset = fminf(o.inset, .38f * fminf(s->width, s->depth));
    float reveal = inset + .15f;
    VColor trim = flat && !s->masonry ? m->colors.frame_color : m->colors.trim_color;
    arch_trim(m, local3(a, 0, 0, .105f - reveal * .5f), w, h, rise, .13f, reveal,
              .03f, o.arch, trim);
    block(m, a, 0, .012f, .1f - inset * .5f, w + .3f, .065f, inset + .36f,
          m->colors.stone_color);
    if (flat) {
        block(m, a, 0, h + .088f, .08f, w + .42f, .155f, .21f, trim);
    } else {
        block(m, a, 0, h + .072f, .102f, .17f, .16f, .115f, shade(trim, 1.1f));
        for (int k = -1; k <= 1; k += 2) {
            block(m, a, k * (w * .5f + .068f), h - rise, .08f, .18f, .083f, .16f, trim);
        }
    }
    Frame door = local3(a, 0, 0, -inset);
    bool pair = w > 1.28f;
    float spring = h - rise;
    VColor wood = mix_stone(m->colors.frame_color, m->colors.board, vrand(o.id, 17) * .75f, .93f);
    arch_fill(m, door, w, h, o.arch, wood, 7);
    if (pair) {
        block(m, door, 0, h * .5f, .024f, .036f, h - .02f, .018f, shade(wood, .52f));
    }
    for (int k = 0; k <= pair; k++) {
        int side = k ? -1 : 1;
        float span = pair ? w * .5f : w;
        float edge = side * w * .5f;
        for (int j = 0; j < 2; j++) {
            float y = spring * (.23f + j * .61f);
            float length = span * .64f;
            block(m, door, edge - side * length * .5f, y, .042f, length, .061f, .04f, m->colors.metal);
            block(m, door, edge - side * .041f, y, .045f, .06f, .147f, .05f, m->colors.metal);
            for (int l = 1; l <= 3; l++) {
                gem(m, at(door, edge - side * length * l * .295f, y, .065f), .015f, .015f,
                    m->colors.accent);
            }
        }
        float x = edge - side * span * .82f, y = spring * .58f;
        block(m, door, x, y, .044f, .088f, .148f, .045f, m->colors.metal);
        gem(m, at(door, x, y + .025f, .076f), .03f, .03f, m->colors.accent);
        V prev = at(door, x, y + .025f, .089f);
        for (int i = 1; i <= 10; i++) {
            float angle = PCG_PI * .2f * i;
            V next = at(door, x + sinf(angle) * .048f, y - .03f + cosf(angle) * .055f, .089f);
            beam(m, prev, next, .012f, m->colors.accent);
            prev = next;
        }
    }
    if (o.y > s->elevation + .25f) {
        return;
    }
    if (o.y > g + .24f && contact(p, FitStairs, Portal, Plateau)) {
        stairs(m, f, w + .4f, g, o.y, 0);
        note(p, s, vy(f.p, o.y + .25f), SignalEntrySteps);
    }
}
static int boundary_order(const void *a, const void *b)
{
    float x = *(const float *)a, y = *(const float *)b;
    return (x > y) - (x < y);
}
static ArchStyle opening_style(Aperture o, bool pointed)
{
    if (o.door) {
        return o.grate ? ArchFlat : o.arch;
    }
    return pointed && !o.corner ? ArchPointed : ArchFlat;
}
static void facade_surface(Batch *m, Site *s, Facade *f, int side, VColor color, int material,
                           bool pointed)
{
    ecs_vec_t cuts = {0};
    bool eave = s->kind == Gable && !s->open && !(side % 2) && s->sag;
    int n = s->round ? 32 : eave ? GableSegments : 1;
    float len = f->length;
    for (int j = 0; j <= n; j++) {
        *ecs_vec_append_t(NULL, &cuts, float) = len * j / n;
    }
    for (int i = 0; i < f->count; i++) {
        Aperture o = f->slots[i];
        vec2 curve[25];
        ArchStyle style = opening_style(o, pointed);
        float rise = style == ArchFlat ? 0 : arch_rise(o.w, o.h, style == ArchPointed);
        int count = box_arch_outline(style, 24, o.w, o.h - rise, rise, curve);
        for (int k = 0; k < count; k++) {
            float x = o.u + curve[k][0];
            if (s->round) {
                x = fmodf(x + len, len);
            }
            if (x > 0 && x < len) {
                *ecs_vec_append_t(NULL, &cuts, float) = x;
            }
        }
    }
    float *xs = ecs_vec_first(&cuts);
    qsort(xs, ecs_vec_count(&cuts), sizeof(float), boundary_order);
    for (int j = 1; j < ecs_vec_count(&cuts); j++) {
        float x = xs[j - 1], z = xs[j], mid = (x + z) / 2;
        if (z - x < .00001f) {
            continue;
        }
        V a = face(s, side, x).p, b = face(s, side, z).p;
        float lo = s->elevation, hi = lo, top = lo + s->height;
        float cursor = lo;
        for (int step = 0; step <= f->count; step++) {
            Aperture *next = NULL;
            for (int i = 0; i < f->count; i++) {
                Aperture *o = f->slots + i;
                if (o->attic || face_delta(f, o->u, mid) > o->w / 2 ||
                    o->y + o->h <= cursor + .00001f) {
                    continue;
                }
                if (!next || o->y < next->y) {
                    next = o;
                }
            }
            float end = next ? next->y : top;
            float left = eave ? fminf(end, roof_height(s, a)) : end;
            float right = eave ? fminf(end, roof_height(s, b)) : end;
            if (left > lo + .00001f || right > hi + .00001f) {
                panel(m, vy(a, lo), vy(b, hi), vy(b, fmaxf(hi, right)), vy(a, fmaxf(lo, left)),
                      color, material, x, (lo + hi) / 2, z, end);
            }
            if (!next) {
                break;
            }
            Aperture o = *next;
            lo = hi = o.y + o.h;
            ArchStyle style = opening_style(o, pointed);
            if (style != ArchFlat) {
                lo = o.y + arch_y(face_delta(f, x, o.u), o.w, o.h, style == ArchPointed);
                hi = o.y + arch_y(face_delta(f, z, o.u), o.w, o.h, style == ArchPointed);
            }
            if (fminf(lo, hi) >= top) {
                break;
            }
            cursor = o.y + o.h;
        }
    }
    ecs_vec_fini_t(NULL, &cuts, float);
}
static void facade_mesh(Batch *m, Plan *p, Site *s, Facade *f, int side, VColor plaster,
                        VColor wood, bool stone)
{
    float len = f->length, base = s->elevation, h = s->height, top = base + h;
    const PcgContact *skin = stone ? contact(p, FaceCourses, s->kind, SiteNone) : NULL;
    if (skin) {
        cladding(m, s, f, side, skin, !s->open && !s->gallery && !has_crown(p, s));
    }
    Frame a = face(s, side, len / 2);
    VColor color = skin    ? (s->rendered ? plaster : shade(m->colors.trim_color, .81f))
                   : stone ? m->colors.trim_color
                           : plaster;
    facade_surface(m, s, f, side, color, stone && !skin ? 2 : 6,
                   stone && !s->rendered && !s->storefront);
    const PcgContact *r = contact(p, FitFrame, s->kind, SiteNone);
    if (!stone && r) {
        frame_bays(m, p, s, f, side, wood, r);
    }
    free_panel(m, p, s, f, side);
    bool attic = false;
    for (int j = 0; j < f->count; j++) {
        Aperture o = f->slots[j];
        Frame b = face(s, side, o.u);
        Batch *surface = m;
        if (p->selected && p->selected == o.id && !o.attic && !stroke(find_site(p, p->selected))) {
            m = p->highlight;
            m->colors = surface->colors;
        }
        if (o.door) {
            entrance(m, p, s, b, o);
        } else {
            lancet(m, local3(b, 0, o.y, 0), o.w, o.h,
                   stone && !s->rendered && !s->storefront && !o.corner);
        }
        m = surface;
        attic |= o.attic;
    }
    if (s->kind == Gable && side % 2 && !s->open) {
        V l = at(a, -len / 2, top, 0), r = at(a, len / 2, top, 0),
          peak = at(a, 0, top + s->pitch, 0);
        if (s->flare) {
            for (int k = 0; k < 12; k++) {
                float x = len * (k / 12.f - .5f), z = len * ((k + 1) / 12.f - .5f);
                V b = at(a, x, top, 0), c = at(a, z, top, 0);
                quad(m, b, c, vy(c, roof_height(s, c)), vy(b, roof_height(s, b)), plaster);
            }
        } else {
            panel(m, l, r, peak, peak,
                  skin    ? (s->rendered ? plaster : shade(m->colors.trim_color, .81f))
                  : stone ? m->colors.trim_color
                          : plaster,
                  stone && !skin ? 2 : 6, 0, top, len, top + s->pitch);
        }
        if (!s->flare) {
            float drop = .095f * hypotf(1, 2 * s->pitch / len);
            beam(m, va(l, up(-drop)), va(peak, up(-drop)), .09f, wood);
            beam(m, va(r, up(-drop)), va(peak, up(-drop)), .09f, wood);
        }
        if (!attic && !stone) {
            block(m, a, 0, top + (s->pitch - .1f) * .5f, .01f, .08f, s->pitch - .1f, .09f, wood);
        }
    }
}
typedef struct pcg_entry {
    V point;
    float width;
} Entry;
static bool near_entry(ecs_vec_t *entries, V point, float width)
{
    for (int i = 0; i < ecs_vec_count(entries); i++) {
        Entry *e = ecs_vec_get_t(entries, Entry, i);
        if (gap(e->point, point) < (width > 0 ? width : e->width * .5f)) {
            return true;
        }
    }
    return false;
}
static void gallery_entries(Batch *m, Plan *p, Site *s, float top, ecs_vec_t *entries)
{
    const PcgContact *rule = contact(p, FitStairs, s->kind, Strip);
    if (!rule || s->height >= rule->threshold || top - grade(p, center(s)) > rule->height) {
        return;
    }
    for (int side = 0; side < (s->round ? 1 : 4); side++) {
        for (int i = 0; i < p->curves; i++) {
            Route *c = p->paths + i;
            if (c->site->kind != Strip) {
                continue;
            }
            for (int j = 0; j < 2; j++) {
                V end = c->points[j ? c->count - 1 : 0];
                float u;
                float road = route_width(c, j ? c->count - 1 : 0);
                if (face_nearest(s, side, end, &u) > road * .5f) {
                    continue;
                }
                Frame q = face(s, side, u);
                float width = road + rule->clearance, low = grade(p, q.p);
                if (top <= low || near_entry(entries, q.p, width)) {
                    continue;
                }
                *ecs_vec_append_t(NULL, entries, Entry) = (Entry){q.p, width};
                stairs(m, q, width, low, top, rule->width);
                note(p, s, vy(q.p, top + rule->offset), SignalEntrySteps);
            }
        }
    }
}
static void roof_trim(Batch *m, V a, V b, float radius, VColor color)
{
    if (m->flat_trim) {
        V drop = up(-2 * radius);
        quad(m, a, b, va(b, drop), va(a, drop), color);
    } else {
        beam(m, a, b, radius, color);
    }
}

static void shelter(Batch *m, Plan *p, Site *s, VColor tile, VColor wood)
{
    Frame f = basis(s);
    float w = s->width / 2, d = s->depth / 2, y = deck(s), h = y + s->pitch;
    int n = s->round ? 32 : 4;
    bool crown = has_crown(p, s);
    if (crown || s->gallery || s->open) {
        float bottom = s->height + s->elevation;
        ecs_vec_t entries = {0};
        if (crown && s->gallery) {
            gallery_entries(m, p, s, bottom, &entries);
        }
        int count = s->round ? 24 : 4;
        for (int j = 0; j < count; j++) {
            float width = s->round ? PCG_PI * s->width / count : frontage(s, j);
            Frame a = face(s, j, s->round ? width * (j + .5f) : width / 2);
            V mid = at(f, 0, bottom, 0);
            quad(m, at(a, -width / 2, bottom, 0), at(a, width / 2, bottom, 0), mid, mid,
                 m->colors.board);
            if (crown || s->open) {
                block(m, a, 0, bottom - .08f, 0, width + .074f, .23f, .4f, m->colors.trim_color);
                int parts = s->round ? 1 : fmaxf(2, roundf(width / .66f));
                if (!s->round || j % 2 == 0) {
                    for (int i = 0; i < parts; i++) {
                        float x = width * ((i + .5f) / parts - .5f);
                        if (!near_entry(&entries, at(a, x, 0, 0), 0) &&
                            !solid(p, s, at(a, x, bottom + .05f, 0), .23f)) {
                            block(m, a, x, bottom + .163f, 0, width * .63f / parts, .32f, .33f,
                                  m->colors.trim_color);
                        }
                    }
                }
            }
            if (s->gallery && (!s->round || j % 3 == 0) &&
                !near_entry(&entries, at(a, s->round ? 0 : width / 2 - .09f, 0, 0), 0)) {
                block(m, a, s->round ? 0 : width / 2 - .09f, bottom + .825f, -.08f, .15f, 1.65f,
                      .15f, m->colors.board);
            }
        }
        ecs_vec_fini_t(NULL, &entries, Entry);
        if (crown) {
            note(p, s, vy(f.p, bottom + .25f), s->gallery ? SignalGallery : SignalCrown);
        }
    }
    if (s->open) {
        return;
    }
    const PcgContact *tiles = contact(p, TileSurface, s->kind, SiteNone);
    if (s->kind == Gable) {
        for (int k = -1; k <= 1; k += 2) {
            Frame a = frame(f.p, vm(f.d, k));
            float e = y - s->pitch * .23f / d;
            V l = at(a, -w - .24f, e, d + .23f), r = at(a, w + .24f, e, d + .23f);
            V u = at(a, -w - .24f, h, 0), v = at(a, w + .24f, h, 0);
            if (tiles || s->sag || s->flare) {
                int rows = s->flare ? 12 : 1, cols = s->sag ? GableSegments + 2 : 1;
                for (int i = 0; i < rows; i++) {
                    for (int j = 0; j < cols; j++) {
                        float x = (float)j / cols, z = (j + 1.f) / cols, run = (float)i / rows,
                              out = (i + 1.f) / rows;
                        if (s->sag) {
                            float step = w / ((w + .24f) * GableSegments);
                            x = j ? .5f + (j - 1 - GableSegments / 2) * step : 0;
                            z = j + 1 < cols ? .5f + (j - GableSegments / 2) * step : 1;
                        }
                        V L = roof_vertex(s, a, k, x, out, w + .24f),
                          R = roof_vertex(s, a, k, z, out, w + .24f),
                          U = roof_vertex(s, a, k, x, run, w + .24f),
                          T = roof_vertex(s, a, k, z, run, w + .24f);
                        quad(m, L, R, T, U, shade(tile, .72f));
                        if (i == rows - 1) {
                            V inset = vm(unit3(vc(vs(R, L), vs(U, L))), -.065f);
                            roof_trim(m, va(L, inset), va(R, inset), .075f, wood);
                        }
                        if (!i && k > 0) {
                            roof_trim(m, U, T, .095f, tile);
                        }
                        if (!j) {
                            roof_trim(m, L, U, .075f, wood);
                        }
                        if (j == cols - 1) {
                            roof_trim(m, R, T, .075f, wood);
                        }
                    }
                }
                if (tiles) {
                    shingle3(m, s, a, k, tiles, w + .24f);
                }
                continue;
            }
            panel(m, l, r, v, u, tile, 3, 0, d + .23f, 2 * w + .48f, 0);
            roof_trim(m, l, r, .112f, wood);
            roof_trim(m, l, u, .095f, wood);
            roof_trim(m, r, v, .095f, wood);
            if (k > 0) {
                roof_trim(m, u, v, .106f, shade(tile, 1.1f));
            }
        }
    } else {
        int rings = s->flare ? 6 : 1;
        bool enclosed = crown && !s->gallery;
        float radius = enclosed ? w * roof_scale(p, s) : w + .24f;
        for (int j = 0; j < n; j++) {
            V a = s->round ? axis(j * 2 * PCG_PI / n)
                           : vs(at(f, j == 0 || j == 3 ? -1 : 1, 0, j < 2 ? 1 : -1), f.p);
            V b = s->round
                      ? axis((j + 1) * 2 * PCG_PI / n)
                      : vs(at(f, j == 2 || j == 3 ? -1 : 1, 0, j == 0 || j == 3 ? 1 : -1), f.p);
            if (tiles && (!s->round || !j)) {
                shingle3(m, s, f, j, tiles, radius);
            }
            for (int i = 0; i < rings; i++) {
                float lo = radius * (1 - i / (float)rings), hi = radius * (1 - (i + 1.f) / rings);
                float run = enclosed ? radius : w;
                float low = h - s->pitch * slope3(s, lo / run),
                      high = h - s->pitch * slope3(s, hi / run);
                V l = va(vy(f.p, low), vm(a, lo)), r = va(vy(f.p, low), vm(b, lo));
                V u = va(vy(f.p, high), vm(a, hi)), v = va(vy(f.p, high), vm(b, hi));
                panel(m, l, r, v, u, tiles ? shade(tile, .74f) : tile, 8, j * radius * 24 / n,
                      (h - low) * 4.3f, (j + 1) * radius * 24 / n, (h - high) * 4.3f);
                if (!i && !enclosed) {
                    V normal = unit3(vc(vs(r, l), vs(u, l)));
                    V inset = vm(normal, normal.y < 0 ? .075f : -.075f);
                    float shrink = fminf(.95f, gap(inset, up(0)) / lo);
                    V trim = vm(vs(r, l), shrink * .5f);
                    roof_trim(m, va(va(l, inset), trim), vs(va(r, inset), trim), .075f, wood);
                }
                if (!s->round) {
                    roof_trim(m, l, u, .055f, tile);
                }
            }
        }
        const PcgContact *peak = contact(p, MountPeak, s->kind, SiteNone);
        if (peak && (crown || s->height > peak->threshold)) {
            socket3(p, peak->socket, s->id, 0, local3(f, 0, h, 0), 1, 1);
        }
    }
}
static void chimney(Batch *m, Frame q, float width, float length, Finish colors, int seed)
{
    float half = width * .5f;
    VColor brick = mix_stone(colors.stone_color, colors.frame_color, .35f, 1);
    int rows = limit(roundf(length / .18f), 2, 128);
    float step = (length - .08f) / rows;
    block(m, q, 0, step * rows * .5f, 0, width, step * rows, width, shade(brick, .68f));
    for (int side = 0; side < 4; side++) {
        Frame f = frame(q.p, axis(atan2f(q.d.z, q.d.x) + side * PCG_PI / 2));
        for (int j = 0; j < rows; j++) {
            bool header = (j + side) % 2;
            float span = width + (header ? .052f : 0);
            int count = header ? 2 : 3;
            float start = -span * .5f;
            for (int k = 0; k < count; k++) {
                float end = k == count - 1 ? span * .5f : span * (k - (header ? 0 : .5f)) * .5f;
                Frame a = local3(f, (start + end) * .5f, step * (j + .5f), half);
                float t = vrand(seed + j * 19, side * 17 + k);
                ashlar(m, a, end - start - .007f, step - .008f, .056f, .012f,
                       mix_stone(brick, colors.trim_color, .35f * t, .85f + t * .29f));
                start = end;
            }
        }
        block(m, f, 0, length + .035f, half * .87f, width * (side % 2 ? .5f : 1.24f),
              .115f, width * .37f, colors.trim_color);
    }
    block(m, q, 0, length - .11f, 0, width + .084f, .065f, width + .084f, colors.trim_color);
    block(m, q, 0, length - .053f, 0, width + .13f, .061f, width + .13f, brick);
    block(m, q, 0, length - .018f, 0, width * .6f, .012f, width * .6f, shade(colors.metal, .34f));
}

static void roof_anchors(Batch *m, Plan *p, int pass)
{
    for (int i = 0; i < p->count; i++) {
        Site *o = p->sites + i;
        if (o->kind != (pass ? RoofOpening : Stack)) {
            continue;
        }
        Site *s = find_site(p, o->host);
        if (!s || !building(s) || s->open) {
            continue;
        }
        m->colors = finish3(p->world, s->finish ? s->finish : p->finish);
        Frame f = basis(s);
        float w = s->width / 2, d = s->depth / 2;
        if (!pass) {
            const PcgContact *r = contact(p, MountRoof, s->kind, Stack);
            if (!r) {
                continue;
            }
            bool external = s->kind == Gable && fabsf(o->elevation) > .94f;
            float x = limit(o->u * 2 - 1, -.88f, .88f) * w,
                  z = external ? copysignf(d + .15f, o->elevation)
                               : limit(o->elevation, -.85f, .85f) * d;
            Frame q = local3(f, x, 0, z);
            float width = .62f, height = .89f;
            for (int j = 0; j < p->count; j++) {
                Site *b = p->sites + j;
                if (!building(b) || b == s || dist_house(b, q.p) >= .68f ||
                    roof_height(b, q.p) < roof_height(s, q.p) - .65f) {
                    continue;
                }
                V delta = vm(unit3(vs(q.p, center(b))), .39f);
                q = local3(f, limit(x + vd(delta, f.d), -.82f * w, .82f * w), 0,
                           limit(z + vd(delta, f.n), -.82f * d, .82f * d));
                width = .38f;
                height = .66f;
                external = false;
                note(p, o, vy(q.p, roof_height(s, q.p) + height), SignalStackOffset);
                break;
            }
            if (external) {
                height += s->pitch * .72f;
            }
            float y = roof_height(s, q.p), base = external ? grade(p, q.p) : y - .5f;
            claim(p, s, (Claim){q, width + .13f, width + .13f, y - .5f, y + height + .6f}, 0);
            if (p->preview && o->id != p->selected) {
                continue;
            }
            q.p = roof_point(s, q.p, roof_scale(p, s));
            Batch *stack = p->selected == o->id || p->selected == s->id ? p->highlight : m;
            Finish colors = m->colors;
            float length = height + y - base;
            chimney(stack, local3(q, 0, base, 0), width, length, colors, o->id);
            owned_socket(p, r->socket, s->id, o->id, local3(q, 0, base, 0), width, length, o->id);
        } else {
            V v = vs(at(f, o->x * w, 0, o->z * d), f.p), n = vm(f.n, o->z < 0 ? -1 : 1);
            if (s->round && length3(v) > .001f) {
                n = unit3(v);
            } else if (s->kind == Hip && fabsf(o->x * w) > fabsf(o->z * d)) {
                n = vm(f.d, o->x < 0 ? -1 : 1);
            }
            float size = fminf(1, fminf(s->pitch / 1.2f, s->width / 2.35f));
            float width =
                limit(o->width > 0 ? o->width : .84f, .5f, fminf(1.55f, s->width * .4f)) * size;
            float height = .82f * size,
                  depth = fminf(s->depth * .36f, height / (s->pitch / d + .2f));
            float run = limit(vd(v, n) + depth * .4f, depth + .14f, d - .03f);
            float edge = fmaxf(0, ((s->kind == Hip && !s->round) ? run - depth * .7f : w) -
                                      width * .5f - .13f);
            Frame q = frame(f.p, vm(side3(n), -1));
            q = local3(q, s->round ? 0 : limit(vd(v, q.d), -edge, edge), 0, run);
            float y = roof_height(s, q.p);
            if (!claim(p, s,
                       (Claim){local3(q, 0, 0, -depth / 2), width + .18f, depth + .16f, y - .12f,
                               y + height + .18f},
                       1)) {
                continue;
            }
            if (p->preview && o->id != p->selected) {
                continue;
            }
            note(p, o, vy(q.p, y + height / 2), SignalRoofOpening);
            q.p = vy(roof_point(s, q.p, roof_scale(p, s)), y);
            Batch *roof = m;
            if (o->id == p->selected) {
                m = p->highlight;
                m->colors = roof->colors;
            }
            block(m, q, 0, height / 2 - .06f, -depth / 2, width + .09f, height + .12f, depth,
                  m->colors.frame_color);
            lancet(m, local3(q, 0, .045f, 0), width, height - .09f, false);
            block(m, q, 0, height + .04f, -depth / 2, width + .29f, .095f, depth + .3f,
                  m->colors.roof);
            m = roof;
        }
    }
}
static void building_mesh(Batch *m, Plan *p, Site *s)
{
    Facade *f = p->facades + 4 * (s - p->sites);
    solve_facades(p, s, f);
    m->colors = finish3(p->world, s->finish ? s->finish : p->finish);
    bool stone = s->masonry || (s->kind == Hip && (!s->timber || s->round));
    for (int j = 0; j < (s->round ? 1 : 4); j++) {
        facade_mesh(m, p, s, f + j, j, m->colors.wall, m->colors.frame_color, stone);
    }
    shelter(m, p, s, m->colors.roof, m->colors.frame_color);
}
static void plan_fittings(Batch *m, Plan *p, Site *s, int pass)
{
    Facade *f = p->facades + 4 * (s - p->sites);
    m->colors = finish3(p->world, s->finish ? s->finish : p->finish);
    bool stone = s->masonry || (s->kind == Hip && (!s->timber || s->round));
    if (pass == 2) {
        for (int i = 0; i < (s->round ? 1 : 4); i++) {
            for (int j = 0; j < f[i].count; j++) {
                fittings(m, p, s, f + i, i, j, stone && !s->rendered && !s->storefront);
            }
        }
        return;
    }
    const PcgContact *gallery = contact(p, FitGallery, s->kind, Portal);
    for (int i = 0; i < (s->round ? 1 : 4); i++) {
        for (int j = 0; j < f[i].count; j++) {
            Aperture o = f[i].slots[j];
            if (!o.door || o.grate) {
                continue;
            }
            Frame q = face(s, i, o.u);
            if (pass == 1) {
                claim(p, s, (Claim){local3(q, 0, 0, .56f), o.w + .33f, 1.18f, o.y, o.y + o.h}, 0);
            }
            if (!pass && gallery && !o.terraced && o.y > s->elevation + .1f) {
                balcony(m, p, s, q, o.y, gallery->width);
            }
        }
    }
}
