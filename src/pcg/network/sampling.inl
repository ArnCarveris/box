static double random_cell(double x, double z)
{
    volatile double a = x * 127.1, b = z * 311.7;
    double n = sin(a + b) * 43758.5453123;
    return n - floor(n);
}
static bool vacant(Plan *p, V a, float pad)
{
    if (near_curve(p, a, 0, pad)) {
        return false;
    }
    for (int i = 0; i < p->count; i++) {
        if (building(p->sites + i) && dist_house(p->sites + i, a) < pad) {
            return false;
        }
    }
    return true;
}
static bool marker_visible(Plan *p, Site *s)
{
    float pad = s->payload ? s->width : s->clearance;
    return pad <= 0 || vacant(p, center(s), pad);
}
static void sample_rules(Plan *p)
{
    const PcgContact *rules = ecs_vec_first(&p->contacts);
    for (int j = 0; j < ecs_vec_count(&p->contacts); j++) {
        const PcgContact *r = rules + j;
        if (r->op == SampleArea) {
            for (int i = 0; i < r->count; i++) {
                V v = vp((vrand(i, r->seed) * 2 - 1) * r->extent[0], 0,
                         (vrand(i, r->seed + 8) * 2 - 1) * r->extent[1]);
                if (!vacant(p, v, r->clearance)) {
                    continue;
                }
                owned_socket(p, r->socket, r->seed, i, frame(vy(v, grade(p, v)), axis(0)), 1, 1, 0);
            }
        }
        if (r->op == SampleEdge && r->spacing > .001f) {
            for (int i = 0; i < p->curves; i++) {
                Route *c = p->paths + i;
                if (c->site->kind != r->from) {
                    continue;
                }
                float cap = c->site->closed ? 0 : PCG_PI * .25f;
                float before = route_width(c, 0) * cap;
                float span = c->length + before + route_width(c, c->count - 1) * cap;
                int count = ceilf(span / r->spacing);
                int seed = r->seed + c->site->id;
                for (int j = 0; j < count; j++) {
                    for (int k = -1; k <= 1; k += 2) {
                        int slot = j * 2 + (k > 0);
                        float u = (j + .18f + .64f * vrand(slot, seed)) * span / count - before;
                        float radius = width_at(c, u) * .5f;
                        Frame f = sample(c, u);
                        float angle = (u - limit(u, 0, c->length)) / fmaxf(.001f, radius);
                        V out = va(vm(f.n, k * cosf(angle)), vm(f.d, sinf(angle)));
                        float offset = r->offset + vrand(seed, slot) * r->width;
                        V q = va(f.p, vm(out, radius + offset));
                        if (vrand(slot, seed + 17) >= r->threshold ||
                            fabsf(q.x) > r->extent[0] || fabsf(q.z) > r->extent[1] ||
                            (r->from == Channel &&
                             (near_curve(p, q, Strip, r->clearance) ||
                              near_curve(p, q, Barrier, r->clearance) ||
                              near_curve(p, q, Railing, r->clearance) ||
                              near_curve(p, q, Channel, offset - .035f)))) {
                            continue;
                        }
                        q.y = grade(p, q) + r->height;
                        if (blocked(p, NULL, q, q.y, q.y + .45f, r->clearance)) {
                            continue;
                        }
                        float size = .65f + vrand(slot, seed + 23) * .8f;
                        socket3(p, r->socket, c->site->id, slot, frame(q, side3(out)), size, size);
                    }
                }
            }
        }
    }
}
static void sample_patch(Plan *p, Site *s)
{
    const PcgContact *dry = contact(p, SamplePatch, s->kind, SiteNone);
    const PcgContact *water = contact(p, SamplePatch, s->kind, Channel);
    if (!dry || dry->spacing <= 0) {
        return;
    }
    float step = dry->spacing, unit = 2 * step, r = s->width > 0 ? s->width : dry->width;
    float cx = roundf(s->x / unit) * unit, cz = roundf(s->z / unit) * unit;
    bool submerged = false;
    for (int x = floorf((cx - r) / step); x <= ceilf((cx + r) / step); x++) {
        for (int z = floorf((cz - r) / step); z <= ceilf((cz + r) / step); z++) {
            V v = vp((x + .18f + vrand(x, z) * .64f) * step, 0,
                     (z + .18f + vrand(z, x + 13) * .64f) * step);
            if (hypotf(v.x - cx, v.z - cz) > r) {
                continue;
            }
            bool blocked = false;
            for (int i = 0; i < p->count && !blocked; i++) {
                Site *a = p->sites + i;
                if (building(a) && dist_house(a, v) < 0) {
                    blocked = true;
                }
                if (a < s && a->kind == Patch &&
                    hypotf(v.x - roundf(a->x / unit) * unit, v.z - roundf(a->z / unit) * unit) <=
                        (a->width > 0 ? a->width : dry->width)) {
                    blocked = true;
                }
            }
            if (blocked || near_curve(p, v, Strip, dry->clearance) ||
                near_curve(p, v, Barrier, dry->clearance) ||
                near_curve(p, v, Railing, dry->clearance)) {
                continue;
            }
            for (int i = 0; i < ecs_vec_count(&p->claims); i++) {
                Claim q = *ecs_vec_get_t(&p->claims, Claim, i);
                V d = vs(v, q.f.p);
                if (q.low < grade(p, v) + .48f && fabsf(vd(d, q.f.d)) < q.width / 2 &&
                    fabsf(vd(d, q.f.n)) < q.depth / 2) {
                    blocked = true;
                }
            }
            if (blocked) {
                continue;
            }
            bool hit = wet(p, v) != NULL;
            const PcgContact *r = hit ? water : dry;
            if (!r) {
                continue;
            }
            double seed = random_cell(x + 47, z - 13);
            if (hit && random_cell((seed - floor(seed)) * 107, 31) < r->threshold) {
                continue;
            }
            v.y = grade(p, v) + r->offset;
            owned_socket(p, r->socket, x, z, frame(v, axis(0)), 1, 1, s->id);
            if (hit && !submerged) {
                note(p, s, vy(v, r->height), SignalWaterPatch);
                submerged = true;
            }
        }
    }
}
static float pick_route(Plan *p, Route *c, V a, V d);

static float lantern_offset(Plan *p, Route *c, Frame f, float y, float depth, float offset)
{
    float reach = depth + .55f;
    for (int i = -1; i <= 1; i++) {
        for (int j = -1; j <= 1; j++) {
            V start = at(f, i * .15f, y + j * .16f, reach);
            float distance = pick_route(p, c, start, vm(f.n, -1));
            offset = fmaxf(offset, reach - distance - depth + .19f);
        }
    }
    return offset;
}

static void mount_surface(Plan *p, Site *s)
{
    const PcgContact *r = contact(p, SampleSurface, s->kind, SiteNone);
    if (!r) {
        return;
    }
    V v = center(s);
    Frame best = frame(v, axis(0));
    float dist = r->clearance, base = grade(p, v), height = r->height, depth = 0;
    int side = 0;
    Site *host = NULL;
    Route *wall = NULL;
    float station = 0;
    for (int j = 0; j < p->count; j++) {
        Site *o = p->sites + j;
        if (!building(o)) {
            continue;
        }
        for (int k = 0; k < (o->round ? 1 : 4); k++) {
            float u, d = face_nearest(o, k, v, &u);
            if (d < dist) {
                dist = d;
                height = o->height;
                base = o->elevation;
                best = face(o, k, u);
                side = k;
                host = o;
                station = u;
            }
        }
    }
    for (int j = 0; j < p->curves; j++) {
        Route *c = p->paths + j;
        if (c->site->kind != Barrier) {
            continue;
        }
        float u = 0, d = nearest3(c, v, &u);
        if (d < dist) {
            host = NULL;
            dist = d;
            wall = c;
            best = sample(c, u);
            height = best.p.y;
            base = grade(p, v);
            best.p.y = 0;
            if (vd(vs(v, best.p), best.n) < 0) {
                best = frame(best.p, vm(best.d, -1));
            }
            depth = c->site->width / 2;
        }
    }
    bool attached = dist < r->clearance && dist <= r->threshold + depth;
    if (attached && host) {
        bool light = s->kind == Mount;
        Facade *f = p->facades + 4 * (host - p->sites) + side;
        ecs_vec_t opts = clear_bays(p, host, f, side, base + (light ? 1.26f : .13f),
                                    base + (light ? 1.87f : 2.31f), light ? .26f : .37f);
        attached = false;
        float closest = 1.15f;
        for (int i = 0; i < ecs_vec_count(&opts); i++) {
            Interval range = *ecs_vec_get_t(&opts, Interval, i);
            float t = limit(station, range.lo, range.hi), distance = fabsf(t - station);
            if (distance < closest) {
                closest = distance;
                best = face(host, side, t);
                attached = true;
            }
        }
        ecs_vec_fini_t(NULL, &opts, Interval);
    }
    float mount = depth ? limit(height - .26f, .18f, r->height) : r->height;
    if (attached) {
        float offset = r->offset;
        if (s->kind == Mount) {
            offset = wall ? lantern_offset(p, wall, best, base + mount, depth, offset)
                          : fmaxf(offset, .34f);
        }
        Frame q = local3(best, 0, base + (s->kind == Climb ? 0 : mount), depth + offset);
        float lo = s->kind == Climb ? base : base + mount - .17f;
        float hi = s->kind == Climb ? base + fminf(height, 2.53f) : base + mount + .25f;
        if (blocked(p, host, q.p, lo, hi, s->kind == Climb ? .27f : .18f)) {
            return;
        }
        socket3(p, r->socket, s->id, 0, q, 1, fminf(height, 2.53f));
        note(p, s, vy(q.p, base + (s->kind == Climb ? fminf(mount, 1.15f) : mount)),
             s->kind == Climb ? SignalClimber : SignalWallMount);
    } else {
        float ground = grade(p, v);
        if (blocked(p, NULL, v, ground, ground + r->height, .2f) ||
            near_curve(p, v, Barrier, .18f)) {
            return;
        }
        socket3(p, s->payload, s->id, 0, frame(vy(v, ground), axis(0)), 1, 1);
    }
}
static void entrance_lights(Plan *p)
{
    const PcgContact *lamp = contact(p, SampleSurface, Portal, SiteNone);
    if (!lamp) {
        return;
    }
    for (int i = 0; i < p->count; i++) {
        Site *s = p->sites + i;
        if (!building(s)) {
            continue;
        }
        for (int side = 0; side < (s->round ? 1 : 4); side++) {
            Facade *f = &p->facades[i * 4 + side];
            for (int j = 0; j < f->count; j++) {
                Aperture a = f->slots[j];
                if (!a.door || a.grate || a.h < lamp->height) {
                    continue;
                }
                for (int k = 1; k >= -1; k -= 2) {
                    float u = a.u + k * (a.w * .5f + lamp->spacing);
                    float h = a.y + lamp->height;
                    if ((!s->round && (u < .22f || u > f->length - .22f)) ||
                        !available(f, (Aperture){u, h - .2f, .4f, .5f}, .1f, .05f)) {
                        continue;
                    }
                    Frame q = local3(face(s, side, u), 0, h, lamp->offset);
                    if (!near_curve(p, q.p, Barrier, .24f) &&
                        claim(p, s, (Claim){q, .44f, .57f, h - .2f, h + .3f}, 1)) {
                        socket3(p, lamp->socket, s->id, 1 + side * 64 + j, q, 1, 1);
                        break;
                    }
                }
            }
        }
    }
}
static void scatter_network(Plan *p)
{
    sample_rules(p);
    entrance_lights(p);
    for (int i = 0; i < p->count; i++) {
        Site *s = p->sites + i;
        if (s->kind == Patch) {
            sample_patch(p, s);
        }
        if (s->kind == Climb || s->kind == Mount) {
            mount_surface(p, s);
        }
        if (s->kind == Marker && s->payload && marker_visible(p, s)) {
            socket3(p, s->payload, s->id, 0,
                    local3(basis(s), 0, grade(p, center(s)) + s->elevation, 0), 1, 1);
        }
    }
}
