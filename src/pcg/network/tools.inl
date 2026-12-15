#include "../../picking/picking.h"

static Site *selected_site(PcgNetwork *v, Session *s)
{
    Site *a = ecs_vec_first(&v->sites);
    for (int i = 0; i < ecs_vec_count(&v->sites); i++) {
        if (a[i].id == s->selected) {
            return a + i;
        }
    }
    return NULL;
}
static void checkpoint(Session *s, ecs_vec_t *sites)
{
    if (s->history_index == 31) {
        ecs_vec_t tmp = s->history[0];
        memmove(s->history, s->history + 1, 31 * sizeof(tmp));
        s->history[31] = tmp;
        s->history_index--;
    }
    copy_sites(&s->history[s->history_index++], sites);
    s->total = s->history_index;
}
static void delete_site(PcgNetwork *v, int id)
{
    Site *a = ecs_vec_first(&v->sites);
    int n = 0;
    for (int i = 0; i < ecs_vec_count(&v->sites); i++) {
        if (a[i].id != id && a[i].host != id && a[i].crossing != id) {
            a[n++] = a[i];
        }
    }
    ecs_vec_set_count_t(NULL, &v->sites, Site, n);
}
static void fit_sites(Session *s, const PcgEditor *ed)
{
    float left = ed->margins[0], right = ed->margins[1];
    float available = s->width - left - right;
    if ((!left && !right) || available <= 0 || s->height <= 0) {
        return;
    }
    float lo = 0, hi = 0;
    V across = axis(-s->yaw);
    for (int i = 0; i < ecs_vec_count(&s->original); i++) {
        Site *b = ecs_vec_get_t(&s->original, Site, i);
        if (b->host) {
            continue;
        }
        float pad = building(b) ? .5f * hypotf(b->width, b->depth) : .5f * b->width;
        int count = stroke(b) ? b->count : 1;
        for (int j = 0; j < count && j < 32; j++) {
            V q = stroke(b) ? knot(b, j) : center(b);
            float x = vd(vs(q, s->target), across);
            lo = fminf(lo, x - pad);
            hi = fmaxf(hi, x + pad);
        }
    }
    float unit = s->span / s->height;
    if (lo >= (left - s->width * .5f) * unit && hi <= (s->width * .5f - right) * unit) {
        return;
    }
    unit = fmaxf(unit, (hi - lo) / available);
    s->span = unit * s->height;
    s->target = va(s->target, vm(across, .5f * (hi + lo + (right - left) * unit)));
}
static void home3(Session *s, const PcgEditor *ed)
{
    s->yaw = ed->yaw;
    s->tilt = ed->tilt;
    s->span = ed->span > 0 ? ed->span : 25;
    s->target = vp(ed->target[0], ed->target[1], ed->target[2]);
    s->walk = s->perspective = false;
    fit_sites(s, ed);
}
static void change_shape(PcgNetwork *v, Site *a, bool round)
{
    if (a->kind != Hip || a->round == round) {
        return;
    }
    Site old = *a;
    a->round = round;
    for (int i = 0; i < ecs_vec_count(&v->sites); i++) {
        Site *b = ecs_vec_get_t(&v->sites, Site, i);
        if (b->host != a->id || (b->kind != Portal && b->kind != ApertureSite)) {
            continue;
        }
        V point = face(&old, b->side, b->u * frontage(&old, b->side)).p;
        float best = INFINITY;
        for (int j = 0; j < (round ? 1 : 4); j++) {
            float u = 0;
            float distance = face_nearest(a, j, point, &u);
            if (distance < best) {
                best = distance;
                b->side = j;
                b->u = u / frontage(a, j);
            }
        }
    }
}
static V transform_center(Session *s, Site *a);
static void transform_site(Site *b, Site *before, V pivot, float angle, V scale);
static bool edit3(PcgNetwork *v, Session *s, const PcgEditor *ed, PcgTool t)
{
    Site *a = selected_site(v, s);
    int n = ecs_vec_count(&v->sites);
    float d = t.delta;
    s->dragging = false;
    switch (t.op) {
    case EditTurn:
    case EditMove:
    case EditScale:
        s->mode = EditSelect;
        s->inserting = false;
        s->transform = t.op;
        s->point = -1;
        return false;
    case EditInsert:
        s->mode = EditSelect;
        s->inserting = !s->inserting;
        return false;
    case EditDelete:
        if (!a) {
            return false;
        }
        checkpoint(s, &v->sites);
        delete_site(v, a->id);
        s->selected = 0;
        s->point = -1;
        return true;
    case EditSelect:
    case EditCreate:
    case EditErase:
        s->inserting = false;
        s->transform = EditMove;
        s->mode = t.op;
        s->brush = t.site;
        s->placed = false;
        s->finish_count = 0;
        while (s->finish_count < 8 && t.finishes[s->finish_count]) {
            s->finish_count++;
        }
        memcpy(s->finishes, t.finishes, sizeof(t.finishes));
        s->point = -1;
        if (t.op == EditCreate) {
            s->selected = 0;
        }
        return false;
    case EditUndo:
    case EditRedo: {
        bool undo = t.op == EditUndo;
        if (undo ? !s->history_index : s->history_index >= s->total) {
            return false;
        }
        if (s->history_index == s->total) {
            copy_sites(&s->history[s->history_index], &v->sites);
        }
        s->history_index += undo ? -1 : 1;
        copy_sites(&v->sites, &s->history[s->history_index]);
        s->point = -1;
        return true;
    }
    case EditClear:
    case EditReset:
        checkpoint(s, &v->sites);
        s->selected = 0;
        s->mode = EditSelect;
        s->point = -1;
        if (t.op == EditReset) {
            copy_sites(&v->sites, &s->original);
        } else {
            ecs_vec_clear(&v->sites);
        }
        return true;
    case EditPrev:
    case EditNext:
        if (n) {
            Site *first = ecs_vec_first(&v->sites);
            int i = a ? (int)(a - first) : t.op == EditNext ? -1 : 0;
            s->selected = first[(n + i + (t.op == EditNext ? 1 : -1)) % n].id;
            s->point = -1;
            s->mode = EditSelect;
        }
        return false;
    case EditRule:
        if (s->plan.event_count) {
            s->rule = (s->rule + 1) % s->plan.event_count;
            EventSite q = s->plan.events[s->rule];
            s->selected = q.id;
            s->target = q.p;
            s->span = fminf(s->span, 9);
            s->mode = EditSelect;
            s->point = -1;
        }
        return false;
    case EditFrame:
        home3(s, ed);
        s->rule = -1;
        return false;
    case EditZoom:
        s->span = limit(s->span * d, 1, 96);
        return false;
    case EditPlan:
        s->tilt = s->tilt > 1.54f ? ed->tilt : 1.57f;
        return false;
    case EditDebug:
        s->debug = !s->debug;
        return false;
    case EditSnap:
        s->snap = !s->snap;
        return false;
    case EditProjection:
        s->walk = false;
        s->perspective = !s->perspective;
        return false;
    case EditWalk:
        s->walk = !s->walk;
        s->perspective = s->walk;
        if (s->walk) {
            s->target.y = 1.65f;
            s->tilt = .04f;
        } else {
            home3(s, ed);
        }
        return false;
    case EditCut:
        s->plan.cut = s->plan.cut ? 0 : (a ? fmaxf(.3f, a->height + a->elevation) : 2.4f);
        s->dirty = true;
        return false;
    default:
        break;
    }
    bool brush = !a && s->mode == EditCreate;
    if (brush) {
        a = &s->brush;
    }
    if (!a) {
        return false;
    }
    int k = s->point;
    bool point = stroke(a) && k >= 0 && k < a->count && k < 32;
    if (t.op == EditRemove && (!point || a->count <= 2 || a->count > 32)) {
        return false;
    }
    if (!brush) {
        checkpoint(s, &v->sites);
    }
    switch (t.op) {
    case EditWidth:
        a->width = limit(a->width + d, .15f, 32);
        break;
    case EditHeight:
        if (point) {
            a->knots[k].height =
                limit((a->knots[k].height ? a->knots[k].height : a->height) + d, .05f, 32);
        } else {
            a->height = limit(a->height + d, .05f, 32);
        }
        break;
    case EditDepth:
        a->depth = limit(a->depth + d, .2f, 32);
        break;
    case EditElevation:
        a->elevation = limit(a->elevation + d, -3, 32);
        break;
    case EditPitch:
        a->pitch = limit(a->pitch + d, .1f, 16);
        break;
    case EditSag:
        a->sag = limit(a->sag + d, 0, a->height * .5f);
        break;
    case EditRotate:
        if (stroke(a) && a->count > 1 && a->count <= 32) {
            Site before = *a;
            transform_site(a, &before, transform_center(s, a), d * PCG_PI / 180, vp(1, 1, 1));
        } else {
            a->rotation = remainderf(a->rotation + d, 360);
        }
        break;
    case EditShape:
        change_shape(v, a, !a->round);
        break;
    case EditDoorStyle:
        a->door_style = t.site.door_style;
        break;
    case EditBays:
        a->bays = !a->bays;
        break;
    case EditRoof:
        a->open = !a->open;
        break;
    case EditGallery:
        a->gallery = !a->gallery;
        break;
    case EditFlare:
        a->flare = !a->flare;
        break;
    case EditMasonry:
        a->masonry = !a->masonry;
        break;
    case EditRendered:
        a->rendered = !a->rendered;
        break;
    case EditFinish: {
        int i = 0;
        while (i < 8 && t.finishes[i] && t.finishes[i] != a->finish) {
            i++;
        }
        a->finish = i < 7 && t.finishes[i + 1] ? t.finishes[i + 1] : t.finishes[0];
        break;
    }
    case EditClose:
        if (stroke(a) && a->count >= 3) {
            a->closed = !a->closed;
        }
        break;
    case EditStraight:
        if (point) {
            a->knots[k].straight = !a->knots[k].straight;
        }
        break;
    case EditStorefront:
        a->storefront = !a->storefront;
        break;
    case EditTimber:
        a->timber = !a->timber;
        break;
    case EditDefaultWidth:
        if (point) {
            a->knots[k].width = 0;
        }
        break;
    case EditResetWidths:
        for (int j = 0; j < a->count && j < 32; j++) {
            a->knots[j].width = 0;
        }
        break;
    case EditDefaultHeight:
        if (point) {
            if (a->kind == Channel) {
                a->knots[k].depth = 0;
            } else {
                a->knots[k].height = 0;
            }
        }
        break;
    case EditFlatten:
        for (int j = 0; j < a->count && j < 32; j++) {
            a->knots[j].height = 0;
            a->knots[j].depth = 0;
        }
        break;
    case EditRemove: {
        int prev = k ? k - 1 : a->count - 1;
        a->knots[prev].straight &= a->knots[k].straight;
        memmove(a->knots + k, a->knots + k + 1, (a->count - k - 1) * sizeof(PcgKnot));
        a->knots[--a->count] = (PcgKnot){0};
        a->closed &= a->count >= 3;
        if (!a->closed) {
            a->knots[a->count - 1].straight = false;
        }
        s->point = k < a->count ? k : a->count - 1;
        break;
    }
    default:
        break;
    }
    return !brush;
}
static V to_plane(V a, V d, float y)
{
    return va(a, vm(d, (y - a.y) / (fabsf(d.y) < .00001f ? -.00001f : d.y)));
}
static void snap_site(Plan *p, Site *a)
{
    V orig = center(a);
    float score = 1e8f, angle = a->rotation;
    for (int i = 0; i < p->curves; i++) {
        Route *c = p->paths + i;
        bool align = a->kind == Hip;
        if (c->site->kind != (align ? Barrier : Strip)) {
            continue;
        }
        float u = 0;
        nearest3(c, orig, &u);
        V pt = vy(sample(c, u).p, 0);
        V d = unit3(vy(vs(sample(c, u + .32f).p, sample(c, u - .32f).p), 0));
        V delta = vs(orig, pt);
        if (!align) {
            float off = vd(delta, side3(d)), verge = width_at(c, u) / 2 + .18f,
                  setback = a->depth / 2 + verge;
            if (fabsf(off) < setback - 1.15f ||
                ((u == 0 || u == c->length) && fabsf(vd(delta, d)) > .12f)) {
                continue;
            }
            V side = vm(side3(d), off < 0 ? -1 : 1);
            float reach = a->width / 2 + verge, bend = 0;
            for (int j = 1; j < c->count; j++) {
                if (c->station[j] < u - 2 * reach || c->station[j - 1] > u + 2 * reach) {
                    continue;
                }
                V v = vs(c->points[j - 1], pt), b = vs(c->points[j], pt);
                float x = vd(v, d), z = vd(b, d), l = vd(v, side), r = vd(b, side);
                if (c->widths) {
                    l += (c->widths[j - 1] - width_at(c, u)) * .5f;
                    r += (c->widths[j] - width_at(c, u)) * .5f;
                }
                if (fminf(x, z) > reach || fmaxf(x, z) < -reach) {
                    continue;
                }
                for (int k = -1; k <= 1; k += 2) {
                    bend = fmaxf(bend, fabsf(z - x) < .000001f
                                           ? fmaxf(l, r)
                                           : l + (r - l) * limit((reach * k - x) / (z - x), 0, 1));
                }
            }
            pt = va(pt, vm(side, setback + bend));
        }
        float dist = gap(pt, orig);
        if (dist >= score || dist > (align ? c->site->width / 2 + .55f : 1.15f)) {
            continue;
        }
        score = dist;
        a->x = pt.x;
        a->z = pt.z;
        float dir = atan2f(d.z, d.x) * 180 / PCG_PI;
        a->rotation = dir + 180 * roundf((angle - dir) / 180);
    }
}
typedef struct {
    Site *host;
    V point;
    int side;
    float u;
    bool roof;
    float scale;
} SurfaceHit;
static SurfaceHit surface_hit(Plan *p, V a, V d)
{
    SurfaceHit hit = {0};
    float best = 1e9f;
    for (int i = 0; i < p->count; i++) {
        Site *b = p->sites + i;
        if (!building(b)) {
            continue;
        }
        for (int j = 0; j < (b->round ? 32 : 4); j++) {
            int side = b->round ? 0 : j;
            float l = frontage(b, side);
            float u = b->round ? j / 32.f : 0, v = b->round ? (j + 1) / 32.f : 1, x, y;
            if (!intersect3(a, va(a, vm(d, 250)), face(b, side, l * u).p, face(b, side, l * v).p,
                            &x, &y)) {
                continue;
            }
            V q = va(a, vm(d, 250 * x));
            if (q.y < b->elevation || q.y > deck(b) || x * 250 >= best) {
                continue;
            }
            hit = (SurfaceHit){b, q, side, u + (v - u) * y};
            best = x * 250;
        }
        if (d.y >= -.001f) {
            continue;
        }
        float start = (deck(b) + (b->open ? 0 : b->pitch) - a.y) / d.y,
              end = fminf(best, (deck(b) - a.y) / d.y);
        if (start > end) {
            continue;
        }
        float scale = roof_scale(p, b);
        for (int k = 0; k <= 64; k++) {
            float t = start + (end - start) * k / 64;
            V q = va(a, vm(d, t));
            if (dist_house(b, q) > 0 ||
                q.y > fmaxf(deck(b), roof_height(b, roof_point(b, q, 1 / scale))) + .001f) {
                continue;
            }
            hit = (SurfaceHit){b, q, 0, 0, true, scale};
            best = t;
            break;
        }
    }
    return hit;
}
static bool set_anchor(Site *a, SurfaceHit hit)
{
    Site *h = hit.host;
    if (!h) {
        return false;
    }
    if ((a->kind == Stack && !hit.roof) || (a->kind == Portal && hit.roof)) {
        return false;
    }
    a->host = h->id;
    a->crossing = 0;
    Frame f = basis(h);
    V v = vs(hit.point, f.p);
    if (hit.roof) {
        v = vm(v, 1 / hit.scale);
    }
    float x = vd(v, f.d) * 2 / h->width, z = vd(v, f.n) * 2 / h->depth;
    if (a->kind == Stack) {
        a->u = (x + 1) / 2;
        a->elevation = z;
    } else if (hit.roof && (a->kind == RoofOpening || a->kind == ApertureSite)) {
        a->kind = RoofOpening;
        a->x = x;
        a->z = z;
    } else {
        if (a->kind == RoofOpening) {
            a->kind = ApertureSite;
        }
        a->side = hit.side;
        a->u = hit.u;
        a->elevation = hit.point.y - h->elevation;
    }
    return true;
}
static Passage *passage_hit(Plan *p, V a, V d, float *nearest, bool placing)
{
    Passage *best = NULL;
    for (int i = 0; i < ecs_vec_count(&p->passages); i++) {
        Passage *g = ecs_vec_get_t(&p->passages, Passage, i);
        if (!placing && !g->door) {
            continue;
        }
        Frame f = g->frame;
        float den = vd(d, f.n);
        if (fabsf(den) > .001f) {
            float t = vd(vs(f.p, a), f.n) / den;
            V local = vs(va(a, vm(d, t)), f.p);
            float x = vd(local, f.d);
            if (t >= 0 && t < *nearest && fabsf(x) <= g->radius && local.y >= 0 &&
                local.y <= passage_top(g, x) + (placing ? .22f : 0)) {
                best = g;
                *nearest = t;
            }
        }
        if (placing && d.y < -.001f) {
            V local = vs(to_plane(a, d, f.p.y), f.p);
            float t = vd(vs(va(f.p, local), a), d);
            if (t < *nearest && fabsf(vd(local, f.d)) <= g->radius &&
                fabsf(vd(local, f.n)) <= g->depth * .5f + .24f) {
                best = g;
                *nearest = t;
            }
        }
    }
    return best;
}

static bool anchor_at(Plan *p, Site *site, SurfaceHit hit, V a, V d)
{
    if (site->kind == Portal) {
        float t = hit.host ? vd(vs(hit.point, a), d) : INFINITY;
        Passage *g = passage_hit(p, a, d, &t, true);
        if (g) {
            if (g->door && g->door != site->id) {
                return false;
            }
            site->host = g->host;
            site->crossing = g->crossing;
            site->u = g->u;
            return true;
        }
    }
    return set_anchor(site, hit);
}

static V site_pos(Plan *p, Site *a)
{
    Site *h = a->host ? find_site(p, a->host) : NULL;
    if (a->crossing) {
        Passage *g = door_passage(p, a);
        if (g) {
            return g->frame.p;
        }
    }
    if (h && building(h)) {
        if (a->kind == RoofOpening || a->kind == Stack) {
            V q = at(basis(h), (a->kind == Stack ? a->u * 2 - 1 : a->x) * h->width / 2, 0,
                     (a->kind == Stack ? a->elevation : a->z) * h->depth / 2);
            return vy(roof_point(h, q, roof_scale(p, h)), roof_height(h, q));
        }
        return at(face(h, a->side, a->u * frontage(h, a->side)), 0, h->elevation + a->elevation,
                  .1f);
    }
    if (stroke(a) && a->count > 0 && a->count <= 32) {
        return knot(a, 0);
    }
    return vy(center(a), a->elevation + a->height);
}
#include "guides.inl"

static int pick_site(Session *s, V a, V d, SurfaceHit hit, V ground)
{
    Plan *p = &s->plan;
    int id = hit.host ? hit.host->id : 0;
    float nearest = hit.host ? vd(vs(hit.point, a), d) : INFINITY;
    for (int i = 0; i < p->curves; i++) {
        Route *c = p->paths + i;
        float distance = pick_route(p, c, a, d);
        if (painted_route(p, c)) {
            V q = to_plane(a, d, grade(p, ground));
            if (!wet(p, q) && route_edge(c, q) <= 0) {
                distance = fminf(distance, vd(vs(q, a), d));
            }
        }
        if (distance < nearest) {
            nearest = distance;
            id = c->site->id;
        }
    }
    Passage *g = passage_hit(p, a, d, &nearest, false);
    if (g) {
        id = g->door;
    }
    const PickingState *state = ecs_singleton_get(p->world, PickingState);
    if (state && state->state) {
        PickHit h = {0};
        box_pick_view_at(p->world, state->state, s->view, (vec2){s->cursor.x, s->cursor.z}, &h);
        for (ecs_entity_t e = h.entity; e && h.distance <= nearest + .05f;
             e = ecs_get_parent(p->world, e)) {
            const PcgSource *source = ecs_get(p->world, e, PcgSource);
            if (source && source->network == s->network && find_site(p, source->site)) {
                return source->site;
            }
        }
    }
    float best = .46f;
    for (int i = 0; i < p->count; i++) {
        Site *b = p->sites + i;
        if (building(b) || stroke(b) || b->crossing) {
            continue;
        }
        if (b->kind == Plateau) {
            V q = to_plane(a, d, b->height);
            float distance = vd(vs(q, a), d);
            if (distance < nearest && hypotf(q.x - b->x, (q.z - b->z) * 1.16f) < b->width * .9f) {
                nearest = distance;
                id = b->id;
            }
            continue;
        }
        V v = site_pos(p, b);
        float reach = .46f;
        if (b->kind == Portal) {
            v.y += .94f;
            reach = .95f;
        }
        if (b->kind == RoofOpening || b->kind == Stack) {
            v.y += .43f;
        }
        if (b->kind == Marker) {
            if (!marker_visible(p, b)) {
                continue;
            }
            v.y += grade(p, center(b));
            reach = fmaxf(.1f, b->width * .5f);
        }
        if (b->kind == Patch) {
            v.y = grade(p, ground) + .2f;
            reach = fmaxf(.55f, b->width * .6f);
        }
        float distance = vd(vs(v, a), d);
        if (distance < 0 || distance > nearest + reach) {
            continue;
        }
        float delta = length3(vc(vs(v, a), d)) * .46f / reach;
        if (delta < best) {
            best = delta;
            id = b->id;
        }
    }
    return id;
}
static void transform_site(Site *b, Site *before, V pivot, float angle, V scale)
{
    if (stroke(b)) {
        V x = axis(angle), z = side3(x);
        for (int i = 0; i < b->count && i < 32; i++) {
            V q = vs(knot(before, i), pivot);
            V pt = va(pivot, va(vm(x, q.x * scale.x), vm(z, q.z * scale.z)));
            b->knots[i].x = pt.x;
            b->knots[i].z = pt.z;
            b->knots[i].height = before->knots[i].height * scale.y;
            b->knots[i].depth = before->knots[i].depth * scale.y;
            if (scale.x == scale.z && before->knots[i].width > 0) {
                b->knots[i].width = limit(before->knots[i].width * scale.x, .1f, 32);
            }
        }
        if (b->kind == Channel && scale.y != 1) {
            b->depth = channel_depth(before) * scale.y;
        }
        if (scale.x == scale.z) {
            b->width = limit(before->width * scale.x, .1f, 32);
        }
    } else {
        b->rotation = remainderf(before->rotation + angle * 180 / PCG_PI, 360);
        b->width =
            limit(before->width * (b->kind == Hip && scale.z != 1 ? scale.z : scale.x), .15f, 32);
        if (b->kind == Hip) {
            b->depth = b->width;
        } else if (b->depth > 0) {
            b->depth = limit(before->depth * scale.z, .2f, 32);
        }
        if (b->pitch > 0) {
            b->pitch = limit(before->pitch * scale.y, .1f, 16);
        }
    }
    if (before->height > 0) {
        b->height = limit(before->height * scale.y, .05f, 32);
    }
}
#include "preview.inl"

static bool draw_wall(Session *s, Site *b, V q, bool shift)
{
    int n = ecs_vec_count(&s->samples);
    V *points = ecs_vec_first(&s->samples);
    if (!n) {
        return false;
    }
    if (gap(points[n - 1], q) > .10f) {
        *ecs_vec_append_t(NULL, &s->samples, V) = q;
        points = ecs_vec_first(&s->samples);
        n++;
    } else if (n == 1) {
        return false;
    }
    bool close = !shift && gap(s->press, s->cursor) < 16;
    int keep[32] = {0, n - 1}, count = 2;
    for (; !shift && count < 32; count++) {
        float max = b->kind == Barrier ? .30f : .18f;
        int split = 0, slot = 0;
        for (int i = 1; i < count; i++) {
            V end = i == count - 1 ? (close ? points[0] : q) : points[keep[i]];
            for (int j = keep[i - 1] + 1; j < keep[i]; j++) {
                float t, d = screen_segment(points[j], points[keep[i - 1]], end, &t);
                if (d > max) {
                    max = d;
                    split = j;
                    slot = i;
                }
            }
        }
        if (!split) {
            break;
        }
        memmove(keep + slot + 1, keep + slot, (count - slot) * sizeof(int));
        keep[slot] = split;
    }
    b->closed = close && count >= 4;
    b->count = count - b->closed;
    for (int i = 0; i < b->count; i++) {
        V pt = i == count - 1 ? q : points[keep[i]];
        b->knots[i] = (PcgKnot){pt.x, pt.z, .straight = shift};
    }
    return true;
}

static bool pointer3(PcgNetwork *v, Session *s, V a, V d, bool press, bool shift)
{
    Plan *p = &s->plan;
    SurfaceHit hit = surface_hit(p, a, d);
    V q = to_plane(a, d, 0);
    bool snap = s->snap && !shift;
    if (press) {
        s->press = s->cursor;
        s->split_on_release = false;
        s->constraint = 0;
        s->dragging = false;
        s->rule = -1;
        Site *old = selected_site(v, s);
        if (s->mode == EditCreate) {
            Site b;
            if (!proposal(s, a, d, hit, q, snap, &b) || !build_preview(s, b)) {
                return false;
            }
            s->placed = true;
            checkpoint(s, &v->sites);
            *ecs_vec_append_t(NULL, &v->sites, Site) = b;
            s->point = -1;
            s->selected = b.id;
            s->dragging = stroke(&b);
            ecs_vec_clear(&s->samples);
            if (b.kind == Barrier || b.kind == Railing) {
                *ecs_vec_append_t(NULL, &s->samples, V) = vy(knot(&b, 0), 0);
            }
            s->before = b;
            return true;
        }
        s->point = -1;
        bool on_curve = false;
        if (old && s->mode == EditSelect) {
            if (stroke(old)) {
                s->point = pick_handle(s, old);
                on_curve = split_curve(v, s, old, false);
                bool twice = s->previous_target == old->id && s->click_time < .42f &&
                             gap(s->cursor, s->previous_click) < 6;
                s->split_on_release = twice && on_curve && s->point < 0 && !s->inserting;
                if (s->point < 0 && s->inserting) {
                    s->previous_target = 0;
                    return split_curve(v, s, old, true);
                }
            }
            if (s->point < 0) {
                s->constraint = pick_axis(s, old);
            }
        }
        if (!on_curve && !s->constraint && s->point < 0) {
            s->selected = pick_site(s, a, d, hit, q);
        }
        Site *b = selected_site(v, s);
        if (b != old) {
            s->transform = EditMove;
            s->inserting = false;
        }
        if (!b) {
            return false;
        }
        if (s->mode == EditErase) {
            checkpoint(s, &v->sites);
            delete_site(v, b->id);
            s->selected = 0;
            return true;
        }
        s->previous_target = b->id;
        s->previous_click = s->cursor;
        s->click_time = 0;
        s->dragging = true;
        s->saved = false;
        s->before = *b;
        s->drag_point = s->point;
        s->pivot = transform_center(s, b);
        s->drag_y = 0;
        if (s->point >= 0) {
            s->drag_y = handle_position(p, b, knot(b, s->point)).y;
            if (shift && (b->kind == Barrier || b->kind == Railing || b->kind == Channel)) {
                s->constraint = 5;
            }
        }
        s->drag_start = to_plane(a, d, s->drag_y);
        return false;
    }
    Site *b = selected_site(v, s);
    if (!b || !s->dragging) {
        return false;
    }
    if (s->mode == EditCreate) {
        if (b->count < 2 || b->count > 32) {
            return false;
        }
        if (b->kind == Barrier || b->kind == Railing) {
            return draw_wall(s, b, vy(q, 0), shift);
        }
        *b = s->before;
        if (shift) {
            b->count = 2;
            b->knots[0].straight = true;
        } else if (gap(knot(b, b->count - 2), q) > 1.3f && b->count < 32) {
            b->count++;
        }
        b->knots[b->count - 1] = (PcgKnot){q.x, q.z};
        s->before = *b;
        s->point = -1;
        if (!shift && gap(s->press, s->cursor) < 16) {
            loop_snap(s, b, b->count - 1, s->press);
        }
        return true;
    }
    V delta = vs(s->cursor, s->press);
    if (!s->saved) {
        if (length3(delta) < 3) {
            return false;
        }
        checkpoint(s, &v->sites);
        s->saved = true;
        s->previous_target = 0;
    }
    Site *before = &s->before;
    *b = *before;
    if (b->kind == Mount || b->kind == Climb) {
        V at = mount_target(p, a, d, hit, q);
        Site test = *b;
        test.x = at.x;
        test.z = at.z;
        Plan trial = *p;
        trial.sockets = (ecs_vec_t){0};
        trial.events = NULL;
        trial.capacity = trial.event_count = 0;
        mount_surface(&trial, &test);
        bool valid = ecs_vec_count(&trial.sockets) != 0;
        ecs_vec_fini_t(NULL, &trial.sockets, PcgSocket);
        ecs_os_free(trial.events);
        if (valid) {
            *b = test;
        }
        return true;
    }
    if (b->host) {
        return anchor_at(p, b, hit, a, d);
    }
    int k = s->constraint;
    V diff = vs(to_plane(a, d, s->drag_y), s->drag_start);
    if (k == 5) {
        float dy = delta.z * s->span / fmaxf(1, s->height * cosf(s->tilt));
        float h = knot(before, s->drag_point).y;
        if (b->kind == Channel) {
            b->knots[s->drag_point].depth = roundf(limit(h + dy, .08f, 1.8f) * 100) / 100;
            return true;
        }
        h -= dy;
        b->knots[s->drag_point].height =
            roundf(limit(h, .35f, b->kind == Barrier ? 5.5f : 3) * 100) / 100;
        return true;
    }
    if (k) {
        V c = project_guide(s, s->pivot);
        if (s->transform == EditTurn) {
            V start = vs(s->press, c), now = vs(s->cursor, c);
            float angle = atan2f(cross2(start, now), vd(start, now));
            if (shift) {
                angle = roundf(angle * 12 / PCG_PI) * PCG_PI / 12;
            }
            transform_site(b, before, s->pivot, angle, vp(1, 1, 1));
            return true;
        }
        V axis3 = k == 4 ? up(1) : transform_axis(s, before, k);
        V vec = vs(project_guide(s, va(s->pivot, axis3)), c);
        float projected = vd(delta, unit3(vec));
        if (s->transform == EditScale) {
            float ratio = limit(1 + (k == 4 ? (delta.x - delta.z) : projected) / 95, .08f, 10);
            V factors = vp(k == 4 || k == 1 ? ratio : 1, k == 4 || k == 2 ? ratio : 1,
                           k == 4 || k == 3 ? ratio : 1);
            if (b->kind == Plateau && k == 3) {
                factors.x = ratio;
            }
            transform_site(b, before, s->pivot, 0, factors);
            return true;
        }
        if (k <= 3) {
            diff = vm(axis3, projected / fmaxf(1, length3(vec)));
        }
    }
    if (stroke(b)) {
        s->point = s->drag_point;
        for (int i = 0; i < b->count && i < 32; i++) {
            if (s->point < 0 || s->point == i) {
                b->knots[i].x += diff.x;
                b->knots[i].z += diff.z;
            }
        }
        if (s->point >= 0) {
            loop_snap(s, b, s->point, s->cursor);
        }
    } else {
        b->x += diff.x;
        b->z += diff.z;
        b->elevation += diff.y;
        if (building(b) && snap && !k) {
            snap_site(p, b);
        }
    }
    return true;
}
static bool apply_adjustment(PcgNetwork *v, Session *s, PcgAdjustment *adj)
{
    ecs_entity_t e = adj->action;
    adj->action = 0;
    ecs_world_t *w = s->plan.world;
    const PcgTool *tool = ecs_is_alive(w, e) ? ecs_get(w, e, PcgTool) : NULL;
    Site *b = selected_site(v, s);
    if (!tool || !b) {
        return false;
    }
    if (tool->op == EditShape && b->round == (adj->value == 0)) {
        return false;
    }
    if (tool->op == EditChooseKnot) {
        s->point = (int)limit(adj->value, -1, b->count - 1);
        s->overlay = true;
        return false;
    }
    if (adj->start || !s->adjusting) {
        checkpoint(s, &v->sites);
    }
    adj->start = false;
    s->adjusting = true;
    float value = adj->value;
    switch (tool->op) {
    case EditShape:
        change_shape(v, b, value == 0);
        break;
    case EditWidth:
        b->width = value;
        if (b->kind == Hip) {
            b->depth = value;
        }
        break;
    case EditDepth:
        b->depth = value;
        break;
    case EditPitch:
        b->pitch = value;
        break;
    case EditSag:
        b->sag = limit(value, 0, b->height * .5f);
        break;
    case EditRotate:
        b->rotation = value;
        break;
    case EditElevation:
        b->elevation = value;
        break;
    case EditHeight:
        b->height = value;
        break;
    case EditInset:
        b->inset = value;
        break;
    case EditPointWidth:
        if (s->point >= 0 && s->point < b->count && s->point < 32) {
            b->knots[s->point].width = value;
        }
        break;
    case EditPointDepth:
        if (s->point >= 0 && s->point < b->count && s->point < 32) {
            b->knots[s->point].depth = value;
        }
        break;
    case EditPointHeight:
        if (s->point >= 0 && s->point < b->count && s->point < 32) {
            b->knots[s->point].height = value;
        }
        break;
    default:
        return false;
    }
    return true;
}
static bool controls3(ecs_world_t *w, ecs_entity_t owner, PcgNetwork *v, Session *s,
                      const PcgEditor *ed, float dt)
{
    const Input *in = ecs_singleton_get(w, Input);
    if (!ed->actions || !in || !ecs_is_alive(w, ed->actions)) {
        return false;
    }
    bool changed = false, cam = false;
    s->click_time += dt;
    s->cursor = vp(in->mouse.position[0], 0, in->mouse.position[1]);
    float width = in->size[0], height = in->size[1];
    if (width <= 0 || height <= 0) {
        const PickingState *pick = ecs_singleton_get(w, PickingState);
        if (pick && pick->state) {
            box_surface_view_size(w, pick->state->surfaces, ed->view, &width, &height);
        }
    }
    if (s->width != width || s->height != height) {
        s->overlay = true;
    }
    bool first_size = (!s->width || !s->height) && width > 0 && height > 0;
    s->width = width;
    s->height = height;
    if (first_size) {
        fit_sites(s, ed);
        cam = true;
    }
    PcgAdjustment *adj = ecs_get_mut(w, owner, PcgAdjustment);
    if (adj && adj->action) {
        changed |= apply_adjustment(v, s, adj);
    }
    ecs_iter_t actions = ecs_children(w, ed->actions);
    while (ecs_children_next(&actions)) {
        for (int j = 0; j < actions.count; j++) {
            ecs_entity_t e = actions.entities[j];
            const ActionState *state = ecs_get(w, e, ActionState);
            if (!state || !state->pressed) {
                continue;
            }
            const PcgTool *t = ecs_get(w, e, PcgTool);
            if (!t) {
                continue;
            }
            if (t->op == EditCreate || t->op == EditSelect || t->op == EditErase) {
                s->tool = e;
            }
            changed |= edit3(v, s, ed, *t);
            s->overlay = cam = true;
        }
    }
    const KeyState *keys = in->keys;
    bool shift = keys[KeyShiftLeft].down || keys[KeyShiftRight].down;
    bool ctrl = keys[KeySuperLeft].down || keys[KeySuperRight].down || keys[KeyCtrlLeft].down ||
                keys[KeyCtrlRight].down;
    if (ctrl && (keys[KeyZ].pressed || keys[KeyY].pressed)) {
        changed |= edit3(v, s, ed, (PcgTool){shift || keys[KeyY].pressed ? EditRedo : EditUndo});
    }
    if ((keys[KeyDelete].pressed || keys[KeyBackspace].pressed) && s->selected) {
        changed |= edit3(v, s, ed, (PcgTool){s->point >= 0 ? EditRemove : EditDelete});
    }
    if (keys[KeyH].pressed && ed->overlay && ecs_is_alive(w, ed->overlay)) {
        ecs_enable(w, ed->overlay, ecs_has_id(w, ed->overlay, EcsDisabled));
    }
    if (keys[KeyEscape].pressed) {
        if (s->walk) {
            home3(s, ed);
        }
        s->mode = EditSelect;
        s->inserting = false;
        s->selected = 0;
        s->rule = -1;
        s->debug = false;
        s->dragging = false;
        s->overlay = cam = true;
    }
    if (keys[KeyG].pressed || keys[KeyO].pressed) {
        edit3(v, s, ed, (PcgTool){keys[KeyG].pressed ? EditWalk : EditProjection});
        cam = true;
    }
    const Mouse *m = &in->mouse;
    float dx = m->delta[0], dy = m->delta[1];
    InputDevice *dev = box_input_device(w);
    if (!dev) {
        return changed;
    }
    bool free = !box_input_key_blocked(dev, KeyMouseLeft);
    V right = axis(-s->yaw), back = side3(right);
    if (s->walk) {
        float speed = (shift ? 9 : 3.6f) * dt;
        V move = va(vm(right, keys[KeyD].down - keys[KeyA].down),
                    vm(back, keys[KeyS].down - keys[KeyW].down));
        move.y = keys[KeyE].down - keys[KeyQ].down;
        s->target = va(s->target, vm(move, speed));
        cam = true;
    } else if (keys[KeyQ].pressed || keys[KeyE].pressed) {
        changed |= edit3(v, s, ed, (PcgTool){EditRotate, keys[KeyQ].pressed ? -5 : 5});
    }
    bool orbiting = keys[KeyMouseRight].down && !box_input_key_blocked(dev, KeyMouseRight);
    if ((keys[KeyMouseMiddle].down && !box_input_key_blocked(dev, KeyMouseMiddle)) ||
        (shift && orbiting)) {
        V pan = s->perspective ? up(-dy) : vm(back, dy / fmaxf(.2f, sinf(s->tilt)));
        s->target = vs(s->target, vm(va(vm(right, dx), pan), s->span / fmaxf(s->height, 1)));
        cam = true;
    } else if (orbiting || (s->walk && keys[KeyMouseLeft].down && free)) {
        s->yaw -= dx * .006f;
        s->tilt = limit(s->tilt + dy * .007f, s->walk ? -1.5f : .08f, 1.57f);
        cam = true;
    } else if (m->scroll[1]) {
        s->span = limit(s->span * expf(-.1f * m->scroll[1]), 1, 96);
        cam = true;
    } else if (!s->walk && free &&
               (keys[KeyMouseLeft].pressed ||
                (s->dragging && keys[KeyMouseLeft].down && (dx || dy)))) {
        vec3 a, d;
        if (box_view_cursor_ray(w, ed->view, a, d)) {
            changed |= pointer3(v, s, vp(a[0], a[1], a[2]), unit3(vp(d[0], d[1], d[2])),
                                keys[KeyMouseLeft].pressed, shift);
            s->overlay = true;
        }
    }
    if (!keys[KeyMouseLeft].down) {
        if (s->dragging && s->split_on_release && !s->saved) {
            Site *b = selected_site(v, s);
            if (b && split_curve(v, s, b, true)) {
                changed = true;
                s->previous_target = 0;
            }
        }
        s->split_on_release = false;
        s->adjusting = false;
        s->dragging = false;
    }
    if (cam) {
        orbit(w, ed, s);
        s->overlay = true;
    }
    return changed;
}
static void inspector3(ecs_world_t *w, ecs_entity_t e, Session *s, const PcgEditor *ed)
{
    Plan *p = &s->plan;
    Site *a = find_site(p, s->selected);
    PcgSelection state = {.point = s->point, .transform = s->transform, .inserting = s->inserting};
    if (s->mode == EditSelect) {
        s->tool = 0;
    }
    state.tool = s->tool;
    if (a) {
        state.site = *a;
        if (a->crossing) {
            Passage *g = door_passage(p, a);
            if (g) {
                state.site.height = g->spring + g->rise;
                state.site.width = g->radius * 2;
                state.gate = g->rise == 0;
            }
        }
        if (a->kind == Portal && !a->width) {
            state.site.width = .94f;
        }
        if (a->kind == ApertureSite && !a->width) {
            state.site.width = .78f;
        }
        if (a->kind == RoofOpening && !a->width) {
            state.site.width = .84f;
        }
        if (a->kind == Channel) {
            state.site.depth = channel_depth(a);
        }
        state.profiled = has_profile(a);
        state.varying_width = varying_width(a);
        if (a->count > 0 && a->count <= 32) {
            state.min_height = state.max_height = knot(a, 0).y;
            for (int j = 1; j < a->count; j++) {
                state.min_height = fminf(state.min_height, knot(a, j).y);
                state.max_height = fmaxf(state.max_height, knot(a, j).y);
            }
        }
        if (s->point >= 0 && s->point < a->count && s->point < 32) {
            state.point_width = knot_width(a, s->point);
            state.width_overridden = a->knots[s->point].width > 0;
            state.point_height = knot(a, s->point).y;
            state.overridden = a->kind == Channel ? a->knots[s->point].depth > 0
                                                  : a->knots[s->point].height > 0;
        }
    }
    const PcgSelection *current = ecs_get(w, e, PcgSelection);
    if (!current || memcmp(current, &state, sizeof(state))) {
        ecs_set_ptr(w, e, PcgSelection, &state);
    }
    draw_guides(w, s, a, ed->guides);
    if (ed->view && ecs_is_alive(w, ed->view)) {
        ViewOutline *out = ecs_get_mut(w, ed->view, ViewOutline);
        if (out) {
            ecs_vec_clear(&out->entities);
            ecs_entity_t preview = s->valid ? ecs_lookup_child(w, e, "preview") : 0;
            if (preview && ecs_has(w, preview, Mesh3)) {
                *ecs_vec_append_t(NULL, &out->entities, ecs_entity_t) = preview;
            }
            if (a) {
                ecs_entity_t entity =
                    ecs_lookup_child(w, e, a->kind == Channel ? "selected_water" : "selected");
                if (entity && ecs_has(w, entity, Mesh3)) {
                    *ecs_vec_append_t(NULL, &out->entities, ecs_entity_t) = entity;
                }
            }
            if (a || preview) {
                ecs_iter_t members = ecs_each(w, PcgSource);
                while (ecs_each_next(&members)) {
                    const PcgSource *src = ecs_field(&members, PcgSource, 0);
                    for (int j = 0; j < members.count; j++) {
                        if ((a && src[j].network == e && src[j].site == a->id) ||
                            (preview && src[j].network == preview)) {
                            *ecs_vec_append_t(NULL, &out->entities, ecs_entity_t) =
                                members.entities[j];
                        }
                    }
                }
            }
            ecs_modified(w, ed->view, ViewOutline);
        }
    }
}
