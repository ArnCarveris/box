static V project_guide(Session *s, V point)
{
    V relative = vs(point, s->target);
    V right = axis(-s->yaw), back = side3(right);
    float scale = s->height / fmaxf(1, s->span);
    float z = vd(relative, back);
    if (s->perspective) {
        float depth =
            (s->walk ? 0 : s->span * 1.37374f) - z * cosf(s->tilt) - relative.y * sinf(s->tilt);
        if (depth < .1f) {
            return vp(-10000, 0, -10000);
        }
        scale = s->height * 1.37374f / depth;
    }
    return vp(s->width * .5f + vd(right, relative) * scale, 0,
              s->height * .5f + (z * sinf(s->tilt) - relative.y * cosf(s->tilt)) * scale);
}
static V handle_position(Plan *p, Site *o, V q)
{
    float y = grade(p, q);
    if (o->kind == Barrier) {
        const PcgContact *rule = contact(p, FitCrown, Barrier, SiteNone);
        y += q.y + .215f;
        bool profiled = has_profile(o);
        y += .51f * crown_factor(rule, o->width, q.y, profiled);
    } else {
        y += o->kind == Railing ? q.y + .08f : .12f;
    }
    return vy(q, y);
}
static Route *site_curve(Plan *p, int id)
{
    for (int i = 0; i < p->curves; i++) {
        if (p->paths[i].site->id == id) {
            return p->paths + i;
        }
    }
    return NULL;
}
static float screen_segment(V pt, V a, V b, float *u)
{
    V d = vs(b, a);
    *u = limit(vd(vs(pt, a), d) / fmaxf(.00001f, vd(d, d)), 0, 1);
    return gap(pt, vl(a, b, *u));
}
static int pick_handle(Session *s, Site *b)
{
    float nearest = 12;
    int result = -1;
    for (int i = 0; i < b->count && i < 32; i++) {
        V q = project_guide(s, handle_position(&s->plan, b, knot(b, i)));
        float distance = gap(s->cursor, q);
        if (distance < nearest) {
            nearest = distance;
            result = i;
        }
    }
    return result;
}
static bool split_curve(PcgNetwork *v, Session *s, Site *b, bool split)
{
    Route *c = site_curve(&s->plan, b->id);
    if (!c || b->count > 32 || b->count < 2) {
        return false;
    }
    float nearest = 17;
    V point = {0}, a = project_guide(s, handle_position(&s->plan, b, c->points[0]));
    int segment = 0;
    for (int j = 1; j < c->count; j++) {
        V end = project_guide(s, handle_position(&s->plan, b, c->points[j]));
        float t, dist = screen_segment(s->cursor, a, end, &t);
        if (dist < nearest) {
            segment = j;
            nearest = dist;
            point = vl(c->points[j - 1], c->points[j], t);
        }
        a = end;
    }
    if (!split) {
        return segment != 0;
    }
    if (!segment || b->count >= 32) {
        return false;
    }
    int index = 1;
    while (index <= b->count && segment > c->last[index - 1]) {
        index++;
    }
    if (index > b->count || gap(point, knot(b, index - 1)) < .12f ||
        gap(point, knot(b, index)) < .12f) {
        return false;
    }
    checkpoint(s, &v->sites);
    float t = gap(point, c->points[segment - 1]) /
              fmaxf(.0001f, gap(c->points[segment], c->points[segment - 1]));
    if (c->profiled) {
        point.y = profile_at(c, index - 1,
                             c->station[segment - 1] +
                                 t * (c->station[segment] - c->station[segment - 1]));
    }
    memmove(b->knots + index + 1, b->knots + index, (b->count - index) * sizeof(PcgKnot));
    float value = c->profiled ? roundf(point.y * 100) / 100 : 0;
    b->knots[index] = (PcgKnot){point.x, point.z, b->kind == Channel ? 0 : value,
                                b->knots[index - 1].straight, b->kind == Channel ? value : 0};
    if (c->widths && (b->knots[index - 1].width || b->knots[(index + 1) % (b->count + 1)].width)) {
        b->knots[index].width = roundf(segment_width(c, segment, t) * 100) / 100;
    }
    b->count++;
    s->point = index;
    s->inserting = false;
    s->dragging = false;
    return true;
}
static bool loop_snap(Session *s, Site *b, int index, V cursor)
{
    int last = b->count - 1;
    if (b->closed || last < 3 || last >= 32 || (index != 0 && index != last)) {
        return false;
    }
    V target = knot(b, last - index);
    V screen = project_guide(s, handle_position(&s->plan, b, target));
    if (gap(cursor, screen) >= 16 && gap(knot(b, index), target) >= .13f) {
        return false;
    }
    if (index == 0) {
        bool straight = b->knots[0].straight;
        memmove(b->knots, b->knots + 1, last * sizeof(PcgKnot));
        b->knots[last - 1].straight = straight;
    }
    b->closed = true;
    b->count--;
    s->point = index == 0 ? last - 1 : 0;
    return true;
}
static float ray_triangle(V a, V d, V p, V q, V r)
{
    V e = vs(q, p), f = vs(r, p), h = vc(d, f);
    float det = vd(e, h);
    if (fabsf(det) < 1e-8f) {
        return INFINITY;
    }
    V delta = vs(a, p);
    float u = vd(delta, h) / det;
    if (u < 0 || u > 1) {
        return INFINITY;
    }
    V cross = vc(delta, e);
    float v = vd(d, cross) / det;
    if (v < 0 || u + v > 1) {
        return INFINITY;
    }
    float t = vd(f, cross) / det;
    return t >= 0 ? t : INFINITY;
}
static float pick_range(Plan *p, const RouteRange *c, V a, V d)
{
    const Mesh3 *m = ecs_is_alive(p->world, c->mesh) ? ecs_get(p->world, c->mesh, Mesh3) : NULL;
    if (!m || c->end_index > ecs_vec_count(&m->indices)) {
        return INFINITY;
    }
    const uint32_t *idx = ecs_vec_first(&m->indices);
    const vec3 *vertices = ecs_vec_first(&m->vertices);
    float best = INFINITY;
    for (int i = c->first_index; i + 2 < c->end_index; i += 3) {
        V tri[3];
        for (int j = 0; j < 3; j++) {
            const float *v = vertices[idx[i + j]];
            tri[j] = vp(v[0], v[1], v[2]);
        }
        best = fminf(best, ray_triangle(a, d, tri[0], tri[1], tri[2]));
    }
    return best;
}
static float pick_route(Plan *p, Route *c, V a, V d)
{
    float best = INFINITY;
    for (int i = 0; i < ecs_vec_count(&c->ranges); i++) {
        best = fminf(best, pick_range(p, ecs_vec_get_t(&c->ranges, RouteRange, i), a, d));
    }
    return best;
}
static V transform_center(Session *s, Site *a)
{
    if (stroke(a)) {
        V c = {0};
        for (int i = 0; i < a->count && i < 32; i++) {
            c = va(c, knot(a, i));
        }
        c = vm(c, 1.f / fmaxf(1, a->count));
        return vy(c, grade(&s->plan, c) + (a->kind == Channel ? 0 : c.y * .5f));
    }
    if (building(a)) {
        return vy(center(a), a->elevation + a->height * .5f);
    }
    return site_pos(&s->plan, a);
}
static V transform_axis(Session *s, Site *a, int k)
{
    float angle = s->transform == EditScale && building(a) ? a->rotation * PCG_PI / 180 : 0;
    return k == 2 ? up(1) : axis(angle + (k == 3 ? PCG_PI * .5f : 0));
}
static bool axis_available(Session *s, Site *a, int k)
{
    if (a->host) {
        return false;
    }
    if (k == 2 && stroke(a)) {
        return s->transform == EditScale && (a->kind == Barrier || a->kind == Railing);
    }
    if (k == 2 && !building(a)) {
        return s->transform == EditScale && a->kind == Plateau;
    }
    return s->transform != EditScale || stroke(a) || building(a) || a->width > 0;
}
static V axis_end(Session *s, Site *a, V center, int k)
{
    V p = project_guide(s, center);
    V direction = vs(project_guide(s, va(center, transform_axis(s, a, k))), p);
    return va(p, vm(unit3(direction), 76));
}
static int pick_axis(Session *s, Site *a)
{
    if (a->host || (!building(a) && !stroke(a) && a->kind != Plateau)) {
        return 0;
    }
    V c = transform_center(s, a), p = project_guide(s, c);
    float radius = gap(p, s->cursor);
    if (s->transform == EditTurn) {
        return fabsf(radius - 65) < 10 ? 4 : 0;
    }
    if (radius < 10) {
        return 4;
    }
    for (int k = 1; k <= 3; k++) {
        if (!axis_available(s, a, k)) {
            continue;
        }
        float u;
        if (screen_segment(s->cursor, p, axis_end(s, a, c, k), &u) < 10) {
            return k;
        }
    }
    return 0;
}
static ecs_entity_t guide_part(ecs_world_t *w, Session *s, ecs_entity_t root, V q, int layer,
                               VColor col)
{
    ecs_entity_t e;
    if (s->used == ecs_vec_count(&s->guides)) {
        e = ecs_new_w_pair(w, EcsChildOf, root);
        ecs_add_id(w, e, PickThrough);
        *ecs_vec_append_t(NULL, &s->guides, ecs_entity_t) = e;
    } else {
        e = *ecs_vec_get_t(&s->guides, ecs_entity_t, s->used);
    }
    s->used++;
    ecs_set(w, e, Position, {q.x - s->width * .5f, s->height * .5f - q.z, layer * .01f});
    ecs_set(w, e, Rgb, {col >> 16, (col >> 8) & 255, col & 255});
    return e;
}
static void guide_line(ecs_world_t *w, Session *s, ecs_entity_t root, V a, V b, int layer,
                       float width, VColor color)
{
    if (gap(a, b) < .1f || a.x <= -9999 || b.x <= -9999) {
        return;
    }
    ecs_entity_t e = guide_part(w, s, root, a, layer, color);
    if (ecs_has(w, e, Rect)) {
        ecs_remove(w, e, Rect);
        ecs_remove(w, e, Border);
    }
    ecs_set(w, e, Line, {0, 0, b.x - a.x, a.z - b.z, width});
}
static void guide_dot(ecs_world_t *w, Session *s, ecs_entity_t root, V q, int layer, float size,
                      VColor color, bool square)
{
    ecs_entity_t e = guide_part(w, s, root, q, layer, color);
    if (ecs_has(w, e, Line)) {
        ecs_remove(w, e, Line);
    }
    ecs_set(w, e, Rect, {size, size});
    ecs_set(w, e, Border, {2, square ? 3 : size * .5f, {255, 251, 225, 255}});
}
static void draw_guides(ecs_world_t *w, Session *s, Site *a, ecs_entity_t root)
{
    if (!root || !ecs_is_alive(w, root)) {
        return;
    }
    s->used = 0;
    if (a && !s->walk) {
        V c = transform_center(s, a), p = project_guide(s, c);
        Route *r = site_curve(&s->plan, a->id);
        if (r) {
            if (painted_route(&s->plan, r)) {
                for (int k = -1; k <= 1; k += 2) {
                    V last = {0};
                    for (int j = 0; j < r->count; j++) {
                        int prev = j ? j - 1 : a->closed ? r->count - 2 : 0;
                        int next = j + 1 < r->count ? j + 1 : a->closed ? 1 : j;
                        V dir = unit3(vy(vs(r->points[next], r->points[prev]), 0));
                        V edge = va(r->points[j], vm(side3(dir), k * .5f * route_width(r, j)));
                        V q = project_guide(s, vy(edge, grade(&s->plan, edge) + .02f));
                        if (j) {
                            guide_line(w, s, root, last, q, 1, 2.5f, 0xffbc34);
                        }
                        last = q;
                    }
                }
            }
            V q = project_guide(s, handle_position(&s->plan, a, r->points[0]));
            for (int j = 1; j < r->count; j++) {
                V next = project_guide(s, handle_position(&s->plan, a, r->points[j]));
                guide_line(w, s, root, q, next, 1, 5, 0x294837);
                guide_line(w, s, root, q, next, 2, 2.5f, s->inserting ? 0xffba39 : 0xfff1b5);
                q = next;
            }
        }
        if (a->kind == Plateau || a->kind == Patch) {
            float radius = a->width;
            const PcgContact *r = contact(&s->plan, SamplePatch, Patch, SiteNone);
            if (a->kind == Patch && radius == 0 && r) {
                radius = r->width;
            }
            if (a->kind == Plateau) {
                radius *= .9f;
            }
            V previous = {0};
            for (int i = 0; i <= 64; i++) {
                V v = vm(axis(i * PCG_PI / 32), radius);
                if (a->kind == Plateau) {
                    v.z /= 1.16f;
                }
                V q = project_guide(s, va(c, v));
                if (i) {
                    guide_line(w, s, root, previous, q, 2, 2.6f, 0xffc13e);
                }
                previous = q;
            }
        }
        if (!a->host && s->mode == EditSelect && !s->inserting &&
            (building(a) || stroke(a) || a->kind == Plateau)) {
            if (s->transform == EditTurn) {
                for (int i = 0; i < 64; i++) {
                    V l = va(p, vm(axis(i * PCG_PI / 32), 65)),
                      h = va(p, vm(axis((i + 1) * PCG_PI / 32), 65));
                    guide_line(w, s, root, l, h, 3, 6, 0x334635);
                    guide_line(w, s, root, l, h, 4, 3, 0xffbd45);
                }
                guide_dot(w, s, root, va(p, vp(65, 0, 0)), 5, 14, 0xf59f2a, false);
            } else {
                VColor colors[] = {0, 0xd94c3e, 0x39985e, 0x387dd0};
                for (int k = 1; k <= 3; k++) {
                    if (!axis_available(s, a, k)) {
                        continue;
                    }
                    V tip = axis_end(s, a, c, k);
                    guide_line(w, s, root, p, tip, 3, 6, 0xfffbe8);
                    guide_line(w, s, root, p, tip, 4, 3, colors[k]);
                    if (s->transform == EditScale) {
                        guide_dot(w, s, root, tip, 5, 14, colors[k], true);
                    } else {
                        V tail = vm(unit3(vs(p, tip)), 12);
                        for (int i = -1; i <= 1; i += 2) {
                            guide_line(w, s, root, tip,
                                       va(tip, va(tail, vm(side3(tail), i * .45f))), 5, 4,
                                       colors[k]);
                        }
                    }
                }
                guide_dot(w, s, root, p, 6, 15, 0x394c42, s->transform == EditScale);
            }
        }
        if (stroke(a)) {
            for (int i = 0; i < a->count && i < 32; i++) {
                V q = project_guide(s, handle_position(&s->plan, a, knot(a, i)));
                bool active = i == s->point;
                bool end = !a->closed && (!i || i == a->count - 1);
                guide_dot(w, s, root, q, 7, active ? 21 : 18, 0x254634, end);
                guide_dot(w, s, root, q, 8, active ? 18 : 15, active ? 0xffb530 : 0x427055, end);
            }
        }
        if (!building(a) && !stroke(a)) {
            guide_dot(w, s, root, p, 7, 13, 0xffb530, false);
        }
    }
    while (ecs_vec_count(&s->guides) > s->used) {
        ecs_delete(w, *ecs_vec_last_t(&s->guides, ecs_entity_t));
        ecs_vec_remove_last(&s->guides);
    }
}
