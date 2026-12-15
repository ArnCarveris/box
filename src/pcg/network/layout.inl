#define PCG_PI 3.14159265358979323846f
#include "geometry.inl"

typedef struct pcg_network_curve {
    Site *site;
    V *points;
    float *station, *widths;
    float max_width, min_width;
    int last[32];
    float tangent[33];
    bool profiled;
    ecs_vec_t ranges;
    int count;
    float length;
} Route;

typedef struct pcg_network_event {
    PcgSignalKind signal;
    V p;
    int id;
} EventSite;

typedef struct {
    Frame frame;
    int host, crossing, door;
    float u, radius, spring, rise, depth;
} Passage;

typedef struct pcg_network_plan {
    struct pcg_network_facade *facades;
    Site *sites;
    int count;
    Route *paths;
    int curves;
    ecs_world_t *world;
    ecs_entity_t finish;
    ecs_vec_t contacts;
    ecs_vec_t sockets;
    ecs_vec_t claims;
    ecs_vec_t ports;
    ecs_vec_t joints, passages;
    ecs_entity_t signals[SignalCount];
    EventSite *events;
    int capacity;
    int event_count;

    float cut;
    int selected;
    Batch *highlight;
    bool preview, terrain;
} Plan;

static const PcgContact *contact(Plan *p, PcgOperation op, PcgSiteKind from, PcgSiteKind to)
{
    const PcgContact *rules = ecs_vec_first(&p->contacts);
    for (int i = 0; i < ecs_vec_count(&p->contacts); i++) {
        const PcgContact *r = rules + i;
        if (r->op == op && (!r->from || r->from == from) && (!r->to || r->to == to)) {
            return r;
        }
    }
    return NULL;
}
static void owned_socket(Plan *p, ecs_entity_t tag, int id, int slot, Frame f, float width,
                         float height, int owner)
{
    if (!tag) {
        return;
    }
    PcgSocket *a = ecs_vec_append_t(NULL, &p->sockets, PcgSocket);
    *a = (PcgSocket){.id = box_pcg_hash(tag, (uint32_t)id, (uint32_t)slot),
                     .kind = tag,
                     .owner = owner,
                     .position = {f.p.x, f.p.y, f.p.z},
                     .yaw = -atan2f(f.d.z, f.d.x),
                     .width = width,
                     .height = height};
}
static void socket3(Plan *p, ecs_entity_t tag, int id, int slot, Frame f, float width, float height)
{
    owned_socket(p, tag, id, slot, f, width, height, id);
}
static void note(Plan *p, Site *s, V pos, PcgSignalKind signal)
{
    if (p->event_count == p->capacity) {
        p->capacity = p->capacity ? p->capacity * 2 : 64;
        p->events = ecs_os_realloc_n(p->events, EventSite, p->capacity);
    }
    p->events[p->event_count++] = (EventSite){signal, pos, s->id};
}
static const char *signal_name(Plan *p, EventSite hit)
{
    ecs_entity_t e = p->signals[hit.signal];
    const char *name = e ? ecs_get_name(p->world, e) : NULL;
    return name ? name : "";
}
static bool building(const Site *s)
{
    return s->kind == Gable || s->kind == Hip;
}
static bool stroke(const Site *s)
{
    return s->kind >= Strip && s->kind <= Channel;
}
static Frame basis(const Site *s)
{
    return frame(center(s), axis(s->rotation * PCG_PI / 180));
}
static Site *find_site(Plan *p, int id)
{
    for (int i = 0; i < p->count; i++) {
        if (p->sites[i].id == id) {
            return &p->sites[i];
        }
    }
    return NULL;
}
static float grade(Plan *p, V a)
{
    float y = 0;
    for (int i = 0; i < p->count; i++) {
        Site *s = p->sites + i;
        if (s->kind == Plateau && hypotf(a.x - s->x, (a.z - s->z) * 1.16f) < s->width * .9f) {
            y = fmaxf(y, s->height);
        }
    }
    return y;
}
static float polygon_radius(Frame f, V q)
{
    float x = vd(f.d, q), z = vd(f.n, q), step = PCG_PI / 16;
    float t = (floorf(atan2f(z, x) / step) + .5f) * step;
    return (x * cosf(t) + z * sinf(t)) / cosf(step * .5f);
}
static float dist_house(Site *s, V a)
{
    Frame f = basis(s);
    V q = vs(a, f.p);
    return s->round ? polygon_radius(f, q) - s->width / 2
                    : fmaxf(fabsf(vd(q, f.d)) - s->width / 2, fabsf(vd(q, f.n)) - s->depth / 2);
}
static float deck(Site *s)
{
    return s->height + s->elevation + (s->gallery && !s->open && s->kind == Hip ? 1.65f : 0);
}
static bool has_crown(Plan *p, Site *s)
{
    const PcgContact *cap = contact(p, FitCrown, s->kind, SiteNone);
    return cap && !s->open &&
           (((!s->timber || s->round || s->masonry) && s->height >= cap->threshold) || s->gallery);
}
static float roof_scale(Plan *p, Site *s)
{
    if (s->kind != Hip || s->gallery || !has_crown(p, s)) {
        return 1;
    }
    float inset = .24f;
    const PcgContact *tiles = contact(p, TileSurface, s->kind, SiteNone);
    if (tiles) {
        inset += tiles->offset * 1.42f + tiles->height * tiles->spacing * 1.5f;
    }
    return fmaxf(.1f, 1 - 2 * inset / s->width);
}
static V roof_point(Site *s, V q, float scale)
{
    V c = center(s);
    return vy(vl(c, q, scale), q.y);
}
static float slope3(Site *s, float r)
{
    if (!s->flare) {
        return r;
    }
    float half = (s->kind == Gable ? s->depth : s->width) * .5f;
    float ratio = half / (half + .23f);
    float v = fminf(1, r * ratio), lo = floorf(v * 6) / 6, hi = lo + 1.f / 6;
    float slope = r * ratio + .68f * (lo * (1 - lo) + (v - lo) * (1 - lo - hi));
    lo = floorf(ratio * 6) / 6;
    hi = lo + 1.f / 6;
    return slope / (ratio + .68f * (lo * (1 - lo) + (ratio - lo) * (1 - lo - hi)));
}
enum { GableSegments = 12 };
static float gable_drop(Site *s, float along)
{
    if (!s->sag || s->kind != Gable) {
        return 0;
    }
    float t = fminf(1, fabsf(along) * 2 / s->width);
    float x = t * (GableSegments / 2);
    float i = floorf(x);
    float square = (i * i + (x - i) * (2 * i + 1)) / (GableSegments * GableSegments / 4);
    return fminf(s->sag, s->height * .5f) * (1 - square);
}
static float roof_height(Site *s, V a)
{
    Frame f = basis(s);
    V v = vs(a, f.p);
    float run = fabsf(vd(v, f.n)) * 2 / s->depth;
    if (s->kind == Hip) {
        run = s->round ? polygon_radius(f, v) * 2 / s->width
                       : fmaxf(run, fabsf(vd(v, f.d)) * 2 / s->width);
    }
    float sag = gable_drop(s, vd(v, f.d));
    return deck(s) + (s->open ? 0 : s->pitch * (1 - slope3(s, run)) - sag);
}
static Site *solid(Plan *p, Site *except, V a, float pad)
{
    for (int i = 0; i < p->count; i++) {
        Site *s = p->sites + i;
        if (s == except || !building(s) || a.y < s->elevation || dist_house(s, a) > pad) {
            continue;
        }
        if (s->gallery && a.y > s->height + s->elevation && a.y < deck(s)) {
            continue;
        }
        if (a.y < roof_height(s, a) - .005f) {
            return s;
        }
    }
    return NULL;
}
static float frontage(Site *s, int side)
{
    return s->round ? 32 * sinf(PCG_PI / 32) * s->width : side % 2 ? s->depth : s->width;
}
static Frame face(Site *s, int side, float u)
{
    float len = frontage(s, side);
    float angle = s->rotation * PCG_PI / 180;
    if (s->round) {
        float k = (u / len - floorf(u / len)) * 32;
        float t = angle + PCG_PI / 2 - floorf(k) * PCG_PI / 16;
        V a = axis(t), b = axis(t - PCG_PI / 16);
        return frame(va(center(s), vm(vl(a, b, k - floorf(k)), s->width / 2)), unit3(vs(b, a)));
    }
    return local3(frame(center(s), axis(angle - side * PCG_PI / 2)), u - len / 2, 0,
                  frontage(s, side + 1) / 2);
}
static float cross2(V a, V b)
{
    return a.x * b.z - a.z * b.x;
}
static bool intersect3(V a, V b, V c, V d, float *u, float *v)
{
    V x = vs(b, a), z = vs(d, c), q = vs(c, a);
    float det = cross2(x, z);
    if (fabsf(det) < .000001f) {
        return false;
    }
    *u = cross2(q, z) / det;
    *v = cross2(q, x) / det;
    return *u >= 0 && *u <= 1 && *v >= 0 && *v <= 1;
}
static float face_nearest(Site *h, int side, V q, float *u)
{
    float len = frontage(h, side), best = 1e8f;
    int n = h->round ? 32 : 1;
    for (int i = 0; i < n; i++) {
        V a = face(h, side, len * i / n).p, b = face(h, side, len * (i + 1) / n).p, ab = vs(b, a);
        float t = limit(vd(vs(q, a), ab) / fmaxf(.0000001f, vd(ab, ab)), 0, 1);
        float d = gap(q, vl(a, b, t));
        if (d < best) {
            best = d;
            *u = len * (i + t) / n;
        }
    }
    return best;
}
static float channel_depth(const Site *s)
{
    return s->depth > 0 ? s->depth : .72f;
}
static V knot(Site *s, int i)
{
    PcgKnot k = s->knots[(i + s->count) % s->count];
    if (s->kind == Channel) {
        return vp(k.x, k.depth > 0 ? k.depth : channel_depth(s), k.z);
    }
    return vp(k.x, k.height > 0 ? k.height : s->height, k.z);
}
static float eased(float v)
{
    v = limit(v, 0, 1);
    return v * v * (3 - 2 * v);
}
static bool has_profile(const Site *s)
{
    for (int i = 0; i < s->count && i < 32; i++) {
        if ((s->kind == Channel ? s->knots[i].depth : s->knots[i].height) > 0) {
            return true;
        }
    }
    return false;
}
static float knot_width(const Site *s, int i)
{
    float width = s->knots[i % s->count].width;
    return width > 0 ? limit(width, .1f, 128) : s->width;
}
static bool varying_width(const Site *s)
{
    if (s->kind == Strip || s->kind == Channel) {
        for (int i = 0; i < s->count && i < 32; i++) {
            if (s->knots[i].width > 0) {
                return true;
            }
        }
    }
    return false;
}
static float interpolate_profile(Route *c, int span, float station, float a, float b,
                                 const float *tangent)
{
    float start = span ? c->station[c->last[span - 1]] : 0;
    float length = c->station[c->last[span]] - start;
    float t = limit((station - start) / fmaxf(.0001f, length), 0, 1);
    return a + (b - a) * eased(t) +
           length * t * (1 - t) * ((1 - t) * tangent[span] - t * tangent[span + 1]);
}
static float profile_at(Route *c, int span, float station)
{
    return interpolate_profile(c, span, station, knot(c->site, span).y,
                               knot(c->site, span + 1).y, c->tangent);
}
static void profile_route(Route *r, int spans, bool width)
{
    Site *s = r->site;
    float slopes[32], values[33], width_tangent[33];
    float *tangent = width ? width_tangent : r->tangent;
    for (int i = 0; i <= spans; i++) {
        values[i] = width ? knot_width(s, i) : knot(s, i).y;
    }
    for (int i = 0; i < spans; i++) {
        float start = i ? r->station[r->last[i - 1]] : 0;
        slopes[i] = (values[i + 1] - values[i]) / fmaxf(.0001f, r->station[r->last[i]] - start);
    }
    for (int i = 0; i <= spans; i++) {
        float a = i ? slopes[i - 1] : s->closed ? slopes[spans - 1] : 0;
        float b = i < spans ? slopes[i] : s->closed ? slopes[0] : 0;
        tangent[i] = a * b > 0 ? 2 * a * b / (a + b) : 0;
    }
    int j = 0;
    for (int i = 0; i < spans; i++) {
        for (; j <= r->last[i]; j++) {
            float v = interpolate_profile(r, i, r->station[j], values[i], values[i + 1], tangent);
            if (width) {
                r->widths[j] = v;
                r->max_width = fmaxf(r->max_width, v);
                r->min_width = fminf(r->min_width, v);
            } else {
                r->points[j].y = v;
            }
        }
    }
}
static float route_width(Route *c, int i)
{
    return c->widths ? c->widths[i] : c->site->width;
}
static float segment_width(Route *c, int end, float t)
{
    if (!c->widths) {
        return c->site->width;
    }
    float a = c->widths[end - 1];
    return a + (c->widths[end] - a) * t;
}
static Route spline(Site *s)
{
    Route r = {.site = s};
    int n = s->count, spans = n - 1 + (s->closed && n > 2);
    if (n < 2 || n > 32) {
        return r;
    }
    int cap = 1;
    for (int i = 0; i < spans; i++) {
        cap += (int)limit(ceilf(gap(knot(s, i), knot(s, i + 1)) / .42f), 3, 512);
    }
    r.points = ecs_os_malloc_n(V, cap);
    bool taper = varying_width(s);
    r.station = ecs_os_malloc_n(float, taper ? 2 * cap : cap);
    r.widths = taper ? r.station + cap : NULL;
    r.points[0] = knot(s, 0);
    r.station[0] = 0;
    r.count = 1;
    for (int i = 0; i < spans; i++) {
        V b = knot(s, i), c = knot(s, i + 1);
        float len = gap(b, c);
        r.last[i] = r.count - 1;
        if (len < .001f) {
            continue;
        }
        V a = i || s->closed ? knot(s, i - 1) : vl(c, b, 2);
        V d = i + 2 < n || s->closed ? knot(s, i + 2) : vl(b, c, 2);
        float t1 = fmaxf(.001f, sqrtf(gap(a, b))), t2 = t1 + sqrtf(len),
              t3 = t2 + fmaxf(.001f, sqrtf(gap(c, d)));
        int steps = (int)limit(ceilf(len / .42f), 3, 512);
        for (int j = 1; j <= steps; j++) {
            float u = (float)j / steps, t = t1 + (t2 - t1) * u;
            V m = vl(b, c, u), left = vl(a, b, t / t1), right = vl(c, d, (t - t2) / (t3 - t2));
            V q = s->knots[i].straight
                      ? m
                      : vl(vl(left, m, t / t2), vl(m, right, (t - t1) / (t3 - t1)), u);
            q.y = b.y + (c.y - b.y) * u * u * (3 - 2 * u);
            r.length += gap(r.points[r.count - 1], q);
            r.station[r.count] = r.length;
            r.points[r.count++] = q;
        }
        r.last[i] = r.count - 1;
    }
    r.profiled = has_profile(s);
    if (r.profiled) {
        profile_route(&r, spans, false);
    }
    r.max_width = r.min_width = knot_width(s, 0);
    if (taper) {
        profile_route(&r, spans, true);
    }
    return r;
}
static int route_segment(Route *c, float u)
{
    int a = 0, b = c->count - 1;
    u = limit(u, 0, c->length);
    while (b - a > 1) {
        int m = (a + b) / 2;
        if (c->station[m] <= u) {
            a = m;
        } else {
            b = m;
        }
    }
    return b;
}
static float segment_fraction(Route *c, int b, float u)
{
    return limit((u - c->station[b - 1]) / fmaxf(.00001f, c->station[b] - c->station[b - 1]), 0, 1);
}
static float width_at(Route *c, float u)
{
    if (!c->widths) {
        return c->site->width;
    }
    int b = route_segment(c, u);
    return segment_width(c, b, segment_fraction(c, b, u));
}
static Frame sample(Route *c, float u)
{
    u = limit(u, 0, c->length);
    int b = route_segment(c, u), a = b - 1;
    float t = segment_fraction(c, b, u);
    V q = vl(c->points[a], c->points[b], t);
    if (c->profiled) {
        int i = 0;
        while (i < c->site->count - 1 && b > c->last[i]) {
            i++;
        }
        q.y = profile_at(c, i, u);
    }
    return frame(q, unit3(vy(vs(c->points[b], c->points[a]), 0)));
}
static float nearest3(Route *c, V p, float *station)
{
    float best = 1e8f;
    for (int i = 1; i < c->count; i++) {
        V a = c->points[i - 1], b = c->points[i], ab = vy(vs(b, a), 0);
        float t = limit(vd(vs(p, a), ab) / fmaxf(.00001f, vd(ab, ab)), 0, 1);
        float d = gap(vl(a, b, t), p);
        if (d < best) {
            best = d;
            if (station) {
                *station = c->station[i - 1] + (c->station[i] - c->station[i - 1]) * t;
            }
        }
    }
    return best;
}
static float route_edge(Route *c, V p)
{
    float u = 0;
    float distance = nearest3(c, p, &u);
    return distance - width_at(c, u) * .5f;
}
static Site *near_curve(Plan *p, V a, int kind, float pad)
{
    for (int i = 0; i < p->curves; i++) {
        Route *c = p->paths + i;
        if ((!kind || c->site->kind == kind) && route_edge(c, a) < pad) {
            return c->site;
        }
    }
    return NULL;
}
static Route *wet(Plan *p, V a)
{
    if (grade(p, a) > .05f) {
        return NULL;
    }
    float best = 1e8f;
    Route *result = NULL;
    for (int i = 0; i < p->curves; i++) {
        Route *c = p->paths + i;
        if (c->site->kind != Channel) {
            continue;
        }
        float u = 0, d = nearest3(c, a, &u);
        if (d < best && d < width_at(c, u) / 2) {
            best = d;
            result = c;
        }
    }
    return result;
}
static void layout3(Plan *p, PcgNetwork *v)
{
    p->count = ecs_vec_count(&v->sites);
    p->sites = p->count ? ecs_os_memdup_n(ecs_vec_first(&v->sites), Site, p->count) : NULL;
    p->finish = v->finish;
    p->curves = 0;
    p->paths = ecs_os_calloc_n(Route, p->count + 1);
    for (int i = 0; i < p->count; i++) {
        Site *s = p->sites + i;
        s->width = limit(s->width, 0, 128);
        s->height = limit(s->height, 0, 128);
        if (building(s)) {
            s->width = fmaxf(s->width, .2f);
            s->depth = limit(s->depth, .2f, 128);
            s->pitch = limit(s->pitch, 0, 128);
        }
        if (s->kind == Hip) {
            s->depth = s->width;
        }
        if (s->kind != Hip) {
            s->round = false;
        }
        if (!stroke(s)) {
            continue;
        }
        Route c = spline(s);
        if (c.length > .01f) {
            p->paths[p->curves++] = c;
        } else {
            ecs_os_free(c.points);
            ecs_os_free(c.station);
        }
    }
}
static void release3(Plan *p)
{
    for (int i = 0; i < p->curves; i++) {
        ecs_vec_fini_t(NULL, &p->paths[i].ranges, RouteRange);
        ecs_os_free(p->paths[i].points);
        ecs_os_free(p->paths[i].station);
    }
    ecs_os_free(p->facades);
    ecs_os_free(p->paths);
    ecs_os_free(p->sites);
}
