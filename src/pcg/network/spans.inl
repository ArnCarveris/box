typedef struct {
    float lo, hi;
    const PcgContact *path, *channel;
    int crossing;
} Interval;
typedef struct {
    Plan *p;
    Route *curve, *other;
    Site *site, *obstacle;
    int side;
    float low, high, pad;
} Field3;
static bool within(Field3 f, float u)
{
    if (f.curve) {
        V v = sample(f.curve, u).p;
        return (f.other->site->kind != Channel || grade(f.p, v) <= .05f) &&
               route_edge(f.other, v) <= f.pad;
    }
    V q = face(f.site, f.side, u).p;
    return f.pad > 0 ? dist_house(f.obstacle, q) < f.pad
                     : volume(f.obstacle, q, f.low, f.high, .01f);
}
static void runs3(ecs_vec_t *out, Field3 field, float length)
{
    int n = ceilf(length / .12f);
    bool active = within(field, 0);
    float start = 0;
    for (int i = 1; i <= n; i++) {
        float l = length * (i - 1) / n, h = length * i / n;
        if (within(field, h) == active) {
            continue;
        }
        for (int j = 0; j < 12; j++) {
            float mid = (l + h) * .5f;
            if (within(field, mid) == active) {
                l = mid;
            } else {
                h = mid;
            }
        }
        float end = (l + h) * .5f;
        if (active) {
            *ecs_vec_append_t(NULL, out, Interval) = (Interval){start, end};
        }
        start = end;
        active = !active;
    }
    if (active) {
        *ecs_vec_append_t(NULL, out, Interval) = (Interval){start, length};
    }
}
static int by_start(const void *a, const void *b)
{
    float d = ((const Interval *)a)->lo - ((const Interval *)b)->lo;
    return (d > 0) - (d < 0);
}
static void sort_runs(ecs_vec_t *v)
{
    if (ecs_vec_count(v) > 1) {
        qsort(ecs_vec_first(v), ecs_vec_count(v), sizeof(Interval), by_start);
    }
}
static void around3(ecs_vec_t *out, float u, float w, float len, bool closed)
{
    for (int i = closed ? -1 : 0; i <= (int)closed; i++) {
        *ecs_vec_append_t(NULL, out, Interval) =
            (Interval){u + i * len - w / 2, u + i * len + w / 2};
    }
}
static void pier3(Batch *m, Plan *p, Site *h, int side, float u, Route *c, float station)
{
    Frame f = face(h, side, u), wall = sample(c, station);
    float g = grade(p, f.p), lo = fmaxf(g, h->elevation),
          hi = fminf(g + wall.p.y + .22f, h->elevation + h->height),
          alignment = fabsf(vd(wall.d, f.n));
    if (hi - lo < .22f || alignment < .25f || joint_near(p, f.p, .22f, Barrier)) {
        return;
    }
    float w = c->site->width / alignment + .32f;
    *ecs_vec_append_t(NULL, &p->joints, Joint) = (Joint){h, c->site, f, side, u, w, lo, hi};
    block(m, f, 0, (hi + lo) / 2, .09f, w, hi - lo, .28f, m->colors.trim_color);
    note(p, c->site, vy(f.p, (hi + lo) / 2), SignalPier);
}
static void piers3(Batch *m, Plan *p, Route *c)
{
    if (!contact(p, FitJoint, Barrier, SiteNone)) {
        return;
    }
    for (int i = 0; i < p->count; i++) {
        Site *h = p->sites + i;
        if (!building(h)) {
            continue;
        }
        for (int side = 0; side < (h->round ? 1 : 4); side++) {
            float len = frontage(h, side);
            int n = h->round ? 32 : 1;
            for (int j = 0; j < n; j++) {
                V a = face(h, side, len * j / n).p, b = face(h, side, len * (j + 1) / n).p;
                for (int k = 1; k < c->count; k++) {
                    float t, v;
                    if (intersect3(a, b, c->points[k - 1], c->points[k], &t, &v)) {
                        pier3(m, p, h, side, len * (j + t) / n, c,
                              c->station[k - 1] + v * (c->station[k] - c->station[k - 1]));
                    }
                }
            }
            if (!c->site->closed) {
                for (int k = 0; k < c->count; k += c->count - 1) {
                    float u;
                    if (face_nearest(h, side, c->points[k], &u) <= .13f) {
                        pier3(m, p, h, side, u, c, c->station[k]);
                    }
                }
            }
        }
    }
}
