static V mount_target(Plan *p, V a, V d, SurfaceHit hit, V ground)
{
    float nearest = hit.host ? vd(vs(hit.point, a), d) : INFINITY;
    V q = hit.host ? hit.point : ground;
    for (int i = 0; i < p->curves; i++) {
        Route *c = p->paths + i;
        if (c->site->kind != Barrier) {
            continue;
        }
        float distance = pick_route(p, c, a, d);
        if (distance < nearest) {
            q = va(a, vm(d, distance));
            nearest = distance;
        }
    }
    return q;
}

static bool proposal(Session *s, V a, V d, SurfaceHit hit, V ground, bool snap, Site *result)
{
    Plan *p = &s->plan;
    Site b = s->brush;
    if (b.kind == Portal || b.kind == ApertureSite || b.kind == RoofOpening || b.kind == Stack) {
        if (!anchor_at(p, &b, hit, a, d)) {
            return false;
        }
    } else {
        if (d.y >= -.001f) {
            return false;
        }
        V q = b.kind == Mount || b.kind == Climb ? mount_target(p, a, d, hit, ground) : ground;
        b.x = q.x;
        b.z = q.z;
        if (stroke(&b)) {
            b.count = 2;
            b.knots[0] = (PcgKnot){q.x, q.z};
            b.knots[1] = (PcgKnot){q.x + .1f, q.z};
        } else if (building(&b)) {
            if (snap) {
                snap_site(p, &b);
            }
            b.elevation += grade(p, center(&b));
        }
    }
    b.id = 1;
    for (int i = 0; i < p->count; i++) {
        if (p->sites[i].id >= b.id && p->sites[i].id < INT32_MAX) {
            b.id = p->sites[i].id + 1;
        }
    }
    if (s->finish_count) {
        b.finish = s->finishes[b.id % s->finish_count];
    }
    *result = b;
    return true;
}

static void preview_opening(Plan *p, Batch *mesh, Site *b)
{
    Site *host = find_site(p, b->host);
    if (!host) {
        return;
    }
    mesh->colors = finish3(p->world, host->finish ? host->finish : p->finish);
    if (host->kind == Barrier) {
        Passage *g = door_passage(p, b);
        if (g) {
            passage_mesh(mesh, g);
        }
        return;
    }
    Facade walls[4] = {0};
    solve_facades(p, host, walls);
    for (int side = 0; side < 4; side++) {
        Facade *f = walls + side;
        for (int i = 0; i < f->count; i++) {
            Aperture o = f->slots[i];
            if (o.id != b->id) {
                continue;
            }
            Frame q = face(host, side, o.u);
            if (o.door) {
                entrance(mesh, p, host, q, o);
            } else {
                bool stone = host->masonry || (host->kind == Hip && (!host->timber || host->round));
                lancet(mesh, local3(q, 0, o.y, 0), o.w, o.h,
                       stone && !host->rendered && !host->storefront && !o.corner);
            }
        }
    }
}

static void preview_footprint(Plan *p, Batch *mesh, Site *b)
{
    bool hill = b->kind == Plateau;
    V center3 = vy(center(b), grade(p, center(b)) + .04f);
    float rx = b->width * (hill ? .9f : .5f), rz = hill ? rx / 1.16f : rx;
    float height = b->height;
    for (int i = 0; i < 40; i++) {
        V a = axis(i * PCG_PI / 20), c = axis((i + 1) * PCG_PI / 20);
        V l = va(center3, vp(rx * a.x, 0, rz * a.z)), r = va(center3, vp(rx * c.x, 0, rz * c.z));
        if (height > 0) {
            quad(mesh, l, va(l, up(height)), va(r, up(height)), r, mesh->colors.stone_color);
        }
        quad(mesh, va(center3, up(height)), va(r, up(height)), va(l, up(height)), va(l, up(height)),
             mesh->colors.wall);
    }
}

static bool build_preview(Session *s, Site candidate)
{
    Plan *base = &s->plan;
    if (candidate.id == s->preview.id &&
        (!candidate.id ||
         (s->preview_key == s->key && !memcmp(&candidate, &s->preview, sizeof(Site))))) {
        return s->valid;
    }
    s->preview = candidate;
    s->preview_key = s->key;
    ecs_world_t *w = base->world;
    ecs_entity_t entity = pcg_network_child(w, s->network, "preview");
    ecs_add_id(w, entity, PickThrough);
    Plan p = {.world = w,
              .contacts = base->contacts,
              .paths = base->paths,
              .passages = base->passages,
              .curves = base->curves,
              .finish = base->finish,
              .count = base->count,
              .sites = base->sites,
              .facades = base->facades,
              .selected = candidate.id,
              .preview = true};
    Batch mesh = {.colors = finish3(w, candidate.finish ? candidate.finish : p.finish)};
    p.highlight = &mesh;
    if (candidate.kind == Mount || candidate.kind == Climb) {
        p.joints = base->joints;
        mount_surface(&p, &candidate);
    } else if (candidate.id) {
        p.sites = ecs_os_malloc_n(Site, base->count + 1);
        if (base->count) {
            ecs_os_memcpy_n(p.sites, base->sites, Site, base->count);
        }
        Site *b = p.sites + p.count++;
        *b = candidate;
        if (building(b)) {
            p.facades = ecs_os_calloc_n(Facade, 4 * p.count);
            building_mesh(&mesh, &p, b);
            ecs_os_free(p.facades);
        } else if (b->kind == Portal || b->kind == ApertureSite) {
            preview_opening(&p, &mesh, b);
        } else if (b->kind == Stack || b->kind == RoofOpening) {
            if (b->kind == RoofOpening) {
                roof_anchors(&mesh, &p, 0);
            }
            roof_anchors(&mesh, &p, b->kind == RoofOpening);
        } else if (b->kind == Patch) {
            p.claims = base->claims;
            sample_patch(&p, b);
            p.claims = (ecs_vec_t){0};
        } else {
            preview_footprint(&p, &mesh, b);
        }
        ecs_os_free(p.sites);
    }
    ecs_os_free(p.events);
    ecs_vec_fini_t(NULL, &p.claims, Claim);
    ecs_vec_fini_t(NULL, &p.ports, Port);
    s->valid = ecs_vec_count(&mesh.mesh.vertices) > 0 || ecs_vec_count(&p.sockets) > 0;
    vec4 *color = ecs_vec_first(&mesh.mesh.data0);
    for (int i = 0; i < ecs_vec_count(&mesh.mesh.data0); i++) {
        color[i][0] = color[i][0] * .72f + .065f;
        color[i][1] = color[i][1] * .72f + .275f;
        color[i][2] = color[i][2] * .72f + .187f;
    }
    publish(w, entity, &mesh, false);
    PcgSockets *sockets = ecs_ensure(w, entity, PcgSockets);
    ecs_vec_fini_t(NULL, &sockets->points, PcgSocket);
    sockets->points = p.sockets;
    ecs_modified(w, entity, PcgSockets);
    s->overlay = true;
    return s->valid;
}

static void update_preview(ecs_world_t *w, Session *s)
{
    const PickStatus *status = ecs_singleton_get(w, PickStatus);
    const Input *in = ecs_singleton_get(w, Input);
    if (!status || !in) {
        return;
    }
    bool over_ui = status->handler && status->view != s->view;
    bool create = s->mode == EditCreate && !s->walk && !s->dragging && !over_ui;
    if (s->placed && gap(s->cursor, s->press) >= 3) {
        s->placed = false;
    }
    Site b = {0};
    if (create && !s->placed) {
        vec3 start, dir;
        if (box_view_cursor_ray(w, s->view, start, dir)) {
            V a = vp(start[0], start[1], start[2]), d = unit3(vp(dir[0], dir[1], dir[2]));
            bool shift = in->keys[KeyShiftLeft].down || in->keys[KeyShiftRight].down;
            proposal(s, a, d, surface_hit(&s->plan, a, d), to_plane(a, d, 0), s->snap && !shift,
                     &b);
        }
    }
    bool valid = build_preview(s, b);
    if (over_ui) {
        return;
    }
    PointerCursor cursor = status->shape;
    if (s->dragging) {
        cursor = CursorMove;
    } else if (create && !valid && !s->placed) {
        cursor = CursorNotAllowed;
    } else if (s->mode != EditSelect || s->walk || s->inserting) {
        cursor = CursorCrosshair;
    } else {
        Site *selected = find_site(&s->plan, s->selected);
        if (selected &&
            ((stroke(selected) && pick_handle(s, selected) >= 0) || pick_axis(s, selected))) {
            cursor = CursorMove;
        }
    }
    box_input_cursor_shape(w, cursor);
}
