typedef struct {
    Batch *mesh;
    Plan *plan;
    Route *route;
    const PcgContact *cap, *rough;
    const Interval *holes;
    int count;
    const PcgContact *skin;
} WallRun;

typedef struct {
    float station, radius, spring, rise;
    bool arched;
} WallOpening;

static WallOpening wall_opening(Route *c, Interval a)
{
    float u = (a.hi + a.lo) * .5f, r = (a.hi - a.lo) * .5f;
    const PcgContact *rule = a.path ? a.path : a.channel;
    float height = sample(c, u).p.y;
    float spring = a.path ? rule->height : limit(height * .29f, .26f, .85f);
    float rise = fminf(r, rule->threshold);
    float room = height - spring - rule->extent[1];
    bool arched = height > rule->extent[0] && room >= fminf(rise, .4f);
    if (arched) {
        rise = fminf(room, rise);
    }
    return (WallOpening){u, r, spring, rise, arched};
}

static Passage *door_passage(Plan *p, Site *door)
{
    Passage *best = NULL;
    for (int i = 0; i < ecs_vec_count(&p->passages); i++) {
        Passage *a = ecs_vec_get_t(&p->passages, Passage, i);
        if (a->host == door->host && a->crossing == door->crossing &&
            (!best || fabsf(a->u - door->u) < fabsf(best->u - door->u))) {
            best = a;
        }
    }
    return best;
}

static float passage_top(const Passage *a, float x)
{
    float t = x / a->radius;
    return a->spring + a->rise * sqrtf(fmaxf(0, 1 - t * t));
}

static void passage_mesh(Batch *m, const Passage *a)
{
    Frame f = a->frame;
    bool gate = a->rise == 0;
    float radius = a->radius - (gate ? .095f : .025f);
    int n = limit(roundf(radius / (gate ? .17f : .12f)), 2, 32);
    for (int side = -1; side <= 1; side += 2) {
        if (gate) {
            float h = a->spring + .11f;
            block(m, f, side * (a->radius - .03f), h / 2, 0, .13f, h, .16f, m->colors.frame_color);
            block(m, f, side * (a->radius - .03f), h, 0, .17f, .07f, .2f, m->colors.board);
        }
        for (int i = 0; i < n; i++) {
            float step = radius / n, x = (i + .5f) * step;
            float width = gate ? step * .68f : step - .006f;
            float top = gate ? a->spring - .07f * x / radius : passage_top(a, x) - .036f;
            Frame plank = local3(f, x * side, 0, 0);
            VColor col = shade(m->colors.board, .8f + vrand(i, side) * .25f);
            if (gate) {
                block(m, plank, 0, top * .5f + .035f, 0, width, top - .07f, .068f, col);
            } else {
                float left = passage_top(a, x - width * .5f) - .04f;
                float right = passage_top(a, x + width * .5f) - .04f;
                for (int k = -1; k <= 1; k += 2) {
                    float z = k * .05f;
                    quad(m, at(f, side * (x - width * .5f), .02f, z),
                         at(f, side * (x + width * .5f), .02f, z),
                         at(f, side * (x + width * .5f), right, z),
                         at(f, side * (x - width * .5f), left, z), col);
                    float u = side * (x + k * width * .5f), h = k < 0 ? left : right;
                    quad(m, at(f, u, .02f, -.05f), at(f, u, .02f, .05f), at(f, u, h, .05f),
                         at(f, u, h, -.05f), shade(col, .7f));
                }
                quad(m, at(plank, -side * width * .5f, left, -.05f),
                     at(plank, side * width * .5f, right, -.05f),
                     at(plank, side * width * .5f, right, .05f),
                     at(plank, -side * width * .5f, left, .05f), col);
            }
        }
        for (int k = -1; k <= 1; k += 2) {
            float z = k * (gate ? .055f : .075f);
            for (int j = 0; j < 2; j++) {
                float y = a->spring * (.27f + j * .52f);
                block(m, f, side * radius * .5f, y, z, radius, .085f, .055f,
                      gate ? m->colors.frame_color : m->colors.metal);
                for (int l = 1; l <= 3; l++) {
                    gem(m, at(f, side * radius * l * .28f, y, z + k * .03f), .019f, .02f,
                        m->colors.accent);
                }
            }
            if (gate) {
                beam(m, at(f, side * radius * .94f, a->spring * .27f, z),
                     at(f, side * radius * .08f, a->spring * .79f, z), .043f,
                     m->colors.frame_color);
            } else {
                gem(m, at(f, side * .09f, a->spring * .64f, z), .05f, .066f, m->colors.accent);
            }
        }
    }
}

static Frame wall_frame(Route *c, float u)
{
    Frame f = sample(c, u);
    float delta = fminf(.19f, c->length * .25f);
    float a = u - delta, b = u + delta;
    if (c->site->closed) {
        a += a < 0 ? c->length : 0;
        b -= b > c->length ? c->length : 0;
    }
    V d = vy(vs(sample(c, b).p, sample(c, a).p), 0);
    return vd(d, d) > .00001f ? frame(f.p, unit3(d)) : f;
}

static Frame arch_station(Route *c, float u, float base)
{
    Frame f = wall_frame(c, u);
    f.p = vy(va(f.p, vm(f.d, u - limit(u, 0, c->length))), base);
    return f;
}

static void stone_arch(WallRun *wall, WallOpening o, float base)
{
    Route *c = wall->route;
    Batch *m = wall->mesh;
    float half = c->site->width * .5f + .125f;
    int n = 2 * (int)ceilf((o.radius + o.rise) * 2.4f) + 1;
    for (int i = 0; i < n; i++) {
        bool key = i == n / 2;
        float depth = half + (key ? .052f : 0);
        VColor stone =
            shade(m->colors.trim_color, key ? 1.13f : .84f + vrand(i, c->site->id) * .2f);
        V front[4], back[4];
        for (int j = 0; j < 4; j++) {
            float angle = PCG_PI * (i + (j == 1 || j == 2)) / n;
            float edge = j < 2 ? -.008f : key ? .29f : .21f;
            float u = o.station + cosf(angle) * (o.radius + edge);
            float y = o.spring + sinf(angle) * (o.rise + edge);
            Frame f = arch_station(c, u, base);
            front[j] = at(f, 0, y, depth);
            back[j] = at(f, 0, y, -depth);
        }
        quad(m, front[0], front[1], front[2], front[3], stone);
        quad(m, back[3], back[2], back[1], back[0], stone);
        for (int j = 0; j < 4; j++) {
            int k = (j + 1) % 4;
            quad(m, front[j], back[j], back[k], front[k], stone);
        }
    }
    int rows = fmaxf(1, roundf(o.spring / .28f));
    float step = o.spring / rows;
    for (int k = -1; k <= 1; k += 2) {
        Frame f = arch_station(c, o.station + k * (o.radius + .101f), base);
        for (int i = 0; i < rows; i++) {
            block(m, f, 0, step * (i + .5f), 0, .22f, step - .005f, half * 2,
                  shade(m->colors.trim_color, .86f + vrand(i, k) * .18f));
        }
        block(m, f, 0, o.spring - .052f, 0, .32f, .11f, half * 2 + .08f, m->colors.trim_color);
        block(m, f, 0, .076f, 0, .31f, .15f, half * 2 + .1f, m->colors.stone_color);
    }
}

static void fieldstone(Batch *m, Frame f, float width, float height, float depth, VColor color,
                       int seed, float slope)
{
    V ring[3][8];
    float scale[] = {.95f, 1, .86f}, level[] = {-.5f, .26f, .5f};
    for (int i = 0; i < 4; i++) {
        int x = i == 0 || i == 3 ? 1 : -1, z = i < 2 ? 1 : -1;
        float cut = .1f + vrand(seed, x + 3 * z) * .19f;
        for (int j = 0; j < 2; j++) {
            bool side = (x == z) == (j == 0);
            for (int k = 0; k < 3; k++) {
                float u = x * width * scale[k] * (side ? .5f : .5f - cut);
                float v = z * depth * scale[k] * (side ? .5f - cut : .5f);
                ring[k][i * 2 + j] = at(f, u, level[k] * height + u * slope, v);
            }
        }
    }
    V top = at(f, 0, height * .5f, 0), bottom = at(f, 0, -height * .5f, 0);
    for (int i = 0; i < 8; i++) {
        int j = (i + 1) % 8;
        quad(m, ring[0][i], ring[0][j], ring[1][j], ring[1][i], color);
        quad(m, ring[1][i], ring[1][j], ring[2][j], ring[2][i], shade(color, 1.06f));
        quad(m, ring[2][i], ring[2][j], top, top, color);
        quad(m, ring[0][j], ring[0][i], bottom, bottom, color);
    }
}

static VColor mix_stone(VColor a, VColor b, float t, float intensity)
{
    VColor color = 0;
    for (int i = 0; i < 24; i += 8) {
        float x = (a >> i) & 255, y = (b >> i) & 255;
        color |= (VColor)limit((x + (y - x) * t) * intensity, 0, 255) << i;
    }
    return color;
}

static void rubble_row(WallRun *wall, float start, float end, int row, int rows)
{
    Route *c = wall->route;
    Batch *m = wall->mesh;
    float u = start;
    for (int j = 0; u < end; j++) {
        int seed = row * 71 + j + c->site->id * 13;
        float stop = u + .29f + vrand(seed, 0) * .45f;
        float v = stop + .23f > end ? end : stop, mid = (u + v) * .5f;
        Frame f = sample(c, mid);
        float step = f.p.y / rows, cap = row == rows - 1 ? .045f + vrand(seed, 7) * .12f : 0;
        float slope = (sample(c, v).p.y - sample(c, u).p.y) / (v - u) * (row + .5f) / rows;
        f.p.y = grade(wall->plan, f.p) + step * (row + .5f) + cap * .5f;
        if (!solid(wall->plan, NULL, f.p, .01f)) {
            VColor color = mix_stone(m->colors.stone_color, m->colors.trim_color,
                                     vrand(seed, 1) * .48f, .74f + vrand(seed, 2) * .35f);
            fieldstone(m, f, v - u + .009f, step + .008f + cap,
                       c->site->width + .085f + vrand(seed, 4) * .14f, color, seed, slope);
        }
        u = v;
    }
}

typedef enum { WallPlain, WallRubble, WallCastle } WallStyle;
typedef enum {
    CourseFlat,
    CourseAshlar,
    CourseCoping,
    CourseRubble,
    CourseMerlon,
    CoursePier
} CourseKind;
typedef struct {
    CourseKind kind;
    float y, height, depth, size;
    VColor color;
    int row, rows;
} WallCourse;

static void fitted_stone(WallRun *wall, WallCourse row, float left, float right, int index)
{
    Route *c = wall->route;
    Batch *m = wall->mesh;
    const PcgContact *r = wall->skin;
    bool cap = row.kind == CourseCoping;
    float joint = cap ? .009f : r->clearance;
    float span = right - left - joint;
    if (span < .035f) {
        return;
    }
    int seed = c->site->id * 31 + row.row * 37 + (cap ? 0 : r->seed);
    float offset = cap ? row.depth * .5f : r->offset * (.35f + vrand(seed, index) * .45f);
    float bevel = fminf(cap ? .014f : r->spacing, fminf(span * .2f, offset * .67f));
    float half = c->site->width * .5f;
    VColor color = shade(row.color, 1 + (vrand(index, seed + 3) - .5f) * (cap ? .16f : r->threshold));
    int steps = c->profiled ? ceilf(span / .12f) : 1;
    V previous[8];
    for (int i = 0; i <= steps + 2; i++) {
        bool end = i == 0 || i == steps + 2;
        float x = end ? (i ? span : 0) : bevel + (span - 2 * bevel) * (i - 1) / steps;
        Frame f = wall_frame(c, left + joint * .5f + x);
        float ground = grade(wall->plan, f.p);
        float bottom = row.y - row.height * .5f + (cap ? f.p.y : joint * .5f);
        float h = cap ? row.height : limit(f.p.y - bottom - .005f, 0, row.height - joint);
        f.p.y = ground + (cap ? bottom : fminf(bottom, f.p.y - .005f));
        float edge = fminf(bevel, h * .45f);
        float d = half + offset - (end ? edge : 0);
        V ring[8];
        for (int side = 0; side < 2; side++) {
            int k = side ? -1 : 1;
            int j = side * 4;
            ring[j] = at(f, 0, side ? h : 0, k * (d - edge));
            ring[j + 1] = at(f, 0, side ? h - edge : edge, k * d);
            ring[j + 2] = at(f, 0, side ? edge : h - edge, k * d);
            ring[j + 3] = at(f, 0, side ? 0 : h, k * (d - edge));
        }
        if (i && (h > 0 || previous[3].y > previous[0].y)) {
            for (int j = 0; j < 8; j++) {
                int k = (j + 1) % 8;
                quad(m, previous[j], ring[j], ring[k], previous[k], color);
            }
        }
        if (end && h > 0) {
            quad(m, ring[0], ring[3], ring[4], ring[7], shade(color, .92f));
            quad(m, ring[0], ring[1], ring[2], ring[3], color);
            quad(m, ring[4], ring[5], ring[6], ring[7], color);
        }
        memcpy(previous, ring, sizeof(ring));
    }
}

static void course_section(WallRun *wall, float a, float b, WallCourse row)
{
    if (b - a <= .09f) {
        return;
    }
    if (row.kind == CourseRubble) {
        rubble_row(wall, a, b, row.row, row.rows);
        return;
    }
    Batch *m = wall->mesh;
    Route *c = wall->route;
    float span = b - a;
    if ((row.kind == CourseMerlon && span < .42f) || (row.kind == CoursePier && span < .84f)) {
        return;
    }
    int count =
        fmaxf(1, row.kind == CourseMerlon ? roundf(span / row.size) : ceilf(span / row.size));
    float step = span / count;
    bool stagger = row.kind == CourseAshlar && (row.row % 2);
    for (int i = 0; i < count + stagger; i++) {
        float left = fmaxf(a, a + (i - .5f * stagger) * step);
        float right = fminf(b, a + (i + 1 - .5f * stagger) * step);
        float u = (left + right) * .5f;
        Frame f = sample(c, u);
        float ground = grade(wall->plan, f.p), h = f.p.y, w = c->site->width;
        f.p.y = ground;
        if (solid(wall->plan, NULL, va(f.p, up(.35f)), .01f)) {
            continue;
        }
        if (row.kind == CourseAshlar || row.kind == CourseCoping) {
            if (row.kind == CourseAshlar && row.y - row.height * .5f >=
                fmaxf(h, fmaxf(sample(c, left).p.y, sample(c, right).p.y))) {
                continue;
            }
            fitted_stone(wall, row, left, right, i);
        } else if (row.kind == CourseMerlon) {
            float strength = crown_factor(wall->cap, w, h, c->profiled);
            if (strength < .09f) {
                continue;
            }
            float width = fminf(.64f, step * .72f);
            float low = fminf(sample(c, u - width * .5f).p.y, sample(c, u + width * .5f).p.y);
            float top = h + .13f + .51f * strength;
            block(m, f, 0, (low + top) * .5f, 0, width, top - low, w, m->colors.stone_color);
            block(m, f, 0, top, 0, width + .075f, .085f, w + .07f, m->colors.trim_color);
        } else if (row.kind == CoursePier) {
            block(m, f, 0, h * .46f, 0, .54f, h * .92f, w + .34f,
                  shade(m->colors.stone_color, .84f));
            block(m, f, 0, .37f, 0, .71f, .74f, w + .55f, m->colors.stone_color);
            block(m, f, 0, .77f, 0, .75f, .12f, w + .59f, m->colors.trim_color);
            block(m, f, 0, h - .43f, 0, .67f, .23f, w + .46f, m->colors.stone_color);
            block(m, f, 0, h - .23f, 0, .76f, .16f, w + .52f, m->colors.trim_color);
        } else {
            block(m, f, 0, row.y, 0, step - .008f, row.height, w + row.depth,
                  shade(row.color, .92f + vrand(i + 1, c->site->id) * .14f));
        }
    }
}

static void wall_course(WallRun *wall, float start, float end, WallCourse row)
{
    float cursor = start;
    for (int i = 0; i < wall->count; i++) {
        WallOpening o = wall_opening(wall->route, wall->holes[i]);
        float height = sample(wall->route, limit(o.station, start, end)).p.y;
        float base = row.y - row.height * .5f, margin = -.024f;
        switch (row.kind) {
        case CourseFlat:
        case CourseAshlar:
            break;
        case CourseCoping:
            base += height;
            break;
        case CourseRubble:
            base = height * row.row / row.rows;
            margin = -.04f;
            break;
        case CourseMerlon:
            base = height;
            margin = .05f;
            break;
        case CoursePier:
            margin = .24f;
            break;
        }
        if (o.arched && base > o.spring + o.rise + .3f) {
            continue;
        }
        float t = limit((base - o.spring) / (o.rise + .29f), 0, 1);
        float half = o.arched ? (o.radius + .21f) * sqrtf(1 - t * t) + margin : o.radius;
        if (o.station + half <= cursor || o.station - half >= end) {
            continue;
        }
        course_section(wall, cursor, o.station - half, row);
        cursor = fmaxf(cursor, o.station + half);
    }
    course_section(wall, cursor, end, row);
}

static void wall_run(WallRun *wall, float a, float b, WallStyle style)
{
    Route *c = wall->route;
    if (style == WallRubble || wall->skin) {
        float h = fmaxf(sample(c, a).p.y, sample(c, b).p.y);
        for (int i = 0; i < c->site->count - 1; i++) {
            float u = c->station[c->last[i]];
            if (u > a && u < b) {
                h = fmaxf(h, sample(c, u).p.y);
            }
        }
        if (style == WallRubble) {
            int n =
                limit(ceilf(h / (wall->rough->height > 0 ? wall->rough->height : .25f)), 1, 128);
            for (int i = 0; i < n; i++) {
                wall_course(wall, a, b, (WallCourse){CourseRubble, .row = i, .rows = n});
            }
            return;
        }
        const PcgContact *r = wall->skin;
        int n = limit(roundf(h / fmaxf(.08f, r->height)), 1, 128);
        float step = h / n;
        for (int i = 0; i < n; i++) {
            wall_course(wall, a, b,
                        (WallCourse){CourseAshlar, .y = (i + .5f) * step, .height = step,
                                     .size = fmaxf(.1f, r->width),
                                     .color = wall->mesh->colors.stone_color, .row = i});
        }
    }
    VColor stone = wall->mesh->colors.stone_color, trim = wall->mesh->colors.trim_color;
    wall_course(wall, a, b, (WallCourse){CourseCoping, .068f, .146f, .14f, .52f, stone});
    if (style == WallCastle) {
        wall_course(wall, a, b, (WallCourse){CourseFlat, .19f, .38f, .25f, .68f, stone});
        wall_course(wall, a, b, (WallCourse){CourseFlat, .43f, .1f, .17f, .64f, trim});
        wall_course(wall, a, b, (WallCourse){CourseCoping, -.24f, .18f, .16f, .58f, trim});
        wall_course(wall, a, b, (WallCourse){CourseMerlon, .size = 1.14f});
        wall_course(wall, a, b, (WallCourse){CoursePier, .size = 3.42f});
    }
}

static WallStyle wall_style(WallRun *wall, float u)
{
    float h = sample(wall->route, u).p.y, w = wall->route->site->width;
    if (wall->rough && h <= wall->rough->threshold && w <= wall->rough->width) {
        return WallRubble;
    }
    if (wall->cap && h >= wall->cap->threshold && w >= wall->cap->width) {
        return WallCastle;
    }
    return WallPlain;
}

static void wall_courses(WallRun *wall)
{
    Route *c = wall->route;
    float start = 0, prev = 0;
    WallStyle style = wall_style(wall, 0);
    if (c->profiled) {
        int spans = c->site->count - 1 + (c->site->closed && c->site->count > 2);
        for (int i = 0; i < spans; i++) {
            float end = c->station[c->last[i]];
            WallStyle next = wall_style(wall, end);
            while (style != next) {
                float a = prev, b = end;
                for (int k = 0; k < 16; k++) {
                    float t = (a + b) * .5f;
                    if (wall_style(wall, t) == style) {
                        a = t;
                    } else {
                        b = t;
                    }
                }
                if (b - start > .001f) {
                    wall_run(wall, start, b, style);
                }
                start = prev = b;
                style = wall_style(wall, b);
            }
            prev = end;
        }
    }
    wall_run(wall, start, c->length, style);
}
