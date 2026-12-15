#include "layout.inl"
#include "contacts.inl"
#include "spans.inl"
#include "routes.inl"
#include "architecture.inl"
#include "sampling.inl"

typedef struct pcg_network_session {
    Plan plan;
    uint64_t key, land, volumes;
    ecs_entity_t modifiers, terrain;
    int selected, point, rule, last_selected;
    ecs_entity_t network, view;
    PcgEdit mode;
    Site brush, before, preview;
    uint64_t preview_key;
    bool valid, placed;
    ecs_entity_t finishes[8];
    int finish_count;
    bool dragging, saved, snap, debug, overlay, perspective, walk;
    V drag_start, press, previous_click, cursor, pivot;
    float click_time, width, height, drag_y;
    int constraint, previous_target, drag_point;
    bool inserting, adjusting, refresh, split_on_release;
    PcgEdit transform;
    ecs_entity_t tool;
    ecs_vec_t guides, samples;
    ecs_vec_t routes, structures, spans, foliage;
    bool deferred;
    int used;
    bool dirty;
    ecs_vec_t original, history[32];
    int history_index, total;
    float yaw, tilt, span;
    V target;
} Session;

typedef struct NetworkRuntime {
    Session *session;
} NetworkRuntime;
static ECS_COMPONENT_DECLARE(NetworkRuntime);
static ECS_TAG_DECLARE(NetworkOutputOf);

static void free_session(Session *s)
{
    if (!s) {
        return;
    }
    ecs_vec_fini_t(NULL, &s->guides, ecs_entity_t);
    ecs_vec_fini_t(NULL, &s->samples, V);
    ecs_vec_fini_t(NULL, &s->routes, ecs_entity_t);
    ecs_vec_fini_t(NULL, &s->structures, ecs_entity_t);
    ecs_vec_fini_t(NULL, &s->spans, ecs_entity_t);
    ecs_vec_fini_t(NULL, &s->foliage, ecs_entity_t);
    release3(&s->plan);
    ecs_os_free(s->plan.events);
    ecs_vec_fini_t(NULL, &s->plan.claims, Claim);
    ecs_vec_fini_t(NULL, &s->plan.joints, Joint);
    ecs_vec_fini_t(NULL, &s->plan.passages, Passage);
    ecs_vec_fini_t(NULL, &s->plan.ports, Port);
    ecs_vec_fini_t(NULL, &s->plan.contacts, PcgContact);
    ecs_vec_fini_t(NULL, &s->plan.sockets, PcgSocket);
    ecs_vec_fini_t(NULL, &s->original, Site);
    for (int i = 0; i < 32; i++) {
        ecs_vec_fini_t(NULL, &s->history[i], Site);
    }
    ecs_os_free(s);
}
ECS_DTOR(NetworkRuntime, ptr, { free_session(ptr->session); })
ECS_COPY(NetworkRuntime, dst, src, {
    (void)src;
    free_session(dst->session);
    dst->session = NULL;
})
ECS_MOVE(NetworkRuntime, dst, src, {
    free_session(dst->session);
    dst->session = src->session;
    src->session = NULL;
})
static void copy_sites(ecs_vec_t *to, const ecs_vec_t *from)
{
    int n = ecs_vec_count(from);
    ecs_vec_set_count_t(NULL, to, Site, n);
    if (n) {
        memcpy(ecs_vec_first(to), ecs_vec_first(from), n * sizeof(Site));
    }
}
static ecs_entity_t pcg_network_child(ecs_world_t *w, ecs_entity_t e, const char *name)
{
    ecs_entity_t result = ecs_lookup_child(w, e, name);
    if (!result) {
        result = ecs_new_w_pair(w, EcsChildOf, e);
        ecs_set_name(w, result, name);
        ecs_set(w, result, Position, {0});
    }
    return result;
}
static void generate(ecs_world_t *w, ecs_entity_t e, PcgNetwork *v, Session *s)
{
    Plan *p = &s->plan;
    release3(p);
    layout3(p, v);
    p->event_count = 0;
    p->world = w;
    ecs_vec_clear(&p->sockets);
    ecs_vec_clear(&p->ports);
    ecs_vec_clear(&p->claims);
    ecs_vec_clear(&p->joints);
    ecs_vec_clear(&p->passages);
    MeshGrid grid = {.size = v->cell_size > 0 ? v->cell_size : 6.f};
    Batch water = {0}, selected = {.cut = p->cut}, selected_water = {0};
    const PcgEditor *editor = ecs_get(w, e, PcgEditor);
    p->selected = editor && editor->view && ecs_is_alive(w, editor->view) &&
                          ecs_has(w, editor->view, ViewOutline)
                      ? s->selected
                      : 0;
    p->highlight = &selected;
    ecs_entity_t focused = pcg_network_child(w, e, "selected");
    ecs_entity_t liquid = pcg_network_child(w, e, "selected_water");
    ecs_entity_t routes = pcg_network_child(w, e, "routes");
    Batch b = grid_batch(&grid, w, routes, &s->routes, p->cut);
    ecs_entity_t river =
        v->water && ecs_is_alive(w, v->water) ? v->water : pcg_network_child(w, e, "water");
    uint64_t land = box_hash_bytes(BOX_HASH_SEED, &v->terrain, sizeof(v->terrain));
    for (int i = 0; i < p->count; i++) {
        Site *o = p->sites + i;
        if (o->kind == Channel || o->kind == Plateau || (o->kind == Strip && o->payload)) {
            land = box_hash_bytes(land, o, sizeof(Site));
        }
    }
    if (s->terrain != v->terrain) {
        if (s->modifiers && ecs_is_alive(w, s->modifiers)) {
            ecs_delete(w, s->modifiers);
        }
        s->modifiers = 0;
        s->terrain = v->terrain;
    }
    p->terrain = v->terrain && ecs_is_alive(w, v->terrain);
    if (p->terrain && (!s->modifiers || !ecs_is_alive(w, s->modifiers) || land != s->land)) {
        if (!s->modifiers || !ecs_is_alive(w, s->modifiers)) {
            s->modifiers = ecs_new_w_pair(w, EcsChildOf, v->terrain);
            ecs_add_pair(w, s->modifiers, NetworkOutputOf, e);
            ecs_set(w, s->modifiers, Position, {0});
        }
        landform(w, s->modifiers, p);
        s->land = land;
    }
    for (int i = 0; i < p->curves; i++) {
        Route *c = p->paths + i;
        bool chosen = c->site->id == p->selected;
        bool channel = c->site->kind == Channel;
        Batch *dest = channel ? (chosen ? &selected_water : &water) : (chosen ? &selected : &b);
        dest->entity = channel ? (chosen ? liquid : river) : (chosen ? focused : routes);
        dest->ranges = &c->ranges;
        dest->colors = finish3(w, c->site->finish ? c->site->finish : v->finish);
        if (channel) {
            water_surface(dest, c, p->terrain ? ecs_get(w, v->terrain, Terrain) : NULL);
        } else if (c->site->kind == Strip) {
            ribbon(dest, p, c);
        } else {
            barrier(dest, p, c);
        }
        dest->ranges = NULL;
    }
    for (int i = 0; i < p->count; i++) {
        Site *site = p->sites + i;
        if (site->kind != Portal || !site->crossing) {
            continue;
        }
        Passage *a = door_passage(p, site);
        if (a && !a->door) {
            a->door = site->id;
            Site *host = find_site(p, a->host);
            Batch *dest = site->id == p->selected ? &selected : &b;
            dest->colors = finish3(w, host->finish ? host->finish : v->finish);
            passage_mesh(dest, a);
        }
    }
    if (ecs_vec_count(&selected_water.mesh.vertices)) {
        const Water *body = ecs_get(w, river, Water);
        if (body) {
            ecs_set_ptr(w, liquid, Water, body);
        }
        const WaterWaves *waves = ecs_get(w, river, WaterWaves);
        if (waves) {
            ecs_set_ptr(w, liquid, WaterWaves, waves);
        }
        const WaterCaustics *caustics = ecs_get(w, river, WaterCaustics);
        if (caustics) {
            ecs_set_ptr(w, liquid, WaterCaustics, caustics);
        }
        const Rgb *tint = ecs_get(w, river, Rgb);
        if (tint) {
            ecs_set_ptr(w, liquid, Rgb, tint);
        }
        const PbrMaterial *mat = ecs_get(w, river, PbrMaterial);
        if (mat) {
            ecs_set_ptr(w, liquid, PbrMaterial, mat);
        }
    }
    publish(w, liquid, &selected_water, true);
    publish(w, river, &water, true);
    publish_grid(&b);
    b = grid_batch(&grid, w, pcg_network_child(w, e, "structures"), &s->structures, p->cut);
    b.flat_trim = selected.flat_trim = v->flat_trim;
    solve_contacts(&b, p);
    roof_anchors(&b, p, 0);
    roof_anchors(&b, p, 1);
    p->facades = ecs_os_calloc_n(Facade, 4 * p->count + 1);
    for (int i = 0; i < p->count; i++) {
        if (building(p->sites + i)) {
            building_mesh(p->sites[i].id == p->selected ? &selected : &b, p, p->sites + i);
        }
    }
    for (int pass = 0; pass < 3; pass++) {
        for (int i = 0; i < p->count; i++) {
            if (building(p->sites + i)) {
                plan_fittings(p->sites[i].id == p->selected ? &selected : &b, p, p->sites + i,
                              pass);
            }
        }
    }
    publish_grid(&b);
    b = grid_batch(&grid, w, pcg_network_child(w, e, "spans"), &s->spans, p->cut);
    b.colors = finish3(w, v->finish);
    connect_ports(p, &b);
    publish_grid(&b);
    const PcgContact *volume_rule = contact(p, FillVolume, Marker, SiteNone);
    const PcgContact *outcrop = contact(p, RockFace, Plateau, SiteNone);
    uint64_t volumes = box_hash_bytes(BOX_HASH_SEED, &grid.size, sizeof(grid.size));
    if (volume_rule) {
        volumes = box_hash_bytes(volumes, volume_rule, sizeof(*volume_rule));
    }
    if (outcrop) {
        volumes = box_hash_bytes(volumes, outcrop, sizeof(*outcrop));
    }
    for (int i = 0; i < p->count; i++) {
        Site *a = p->sites + i;
        if ((volume_rule && a->kind == Marker && a->id != p->selected && !a->payload &&
             marker_visible(p, a)) ||
            a->kind == Plateau || (outcrop && a->kind == Strip)) {
            Finish f = finish3(w, a->finish ? a->finish : p->finish);
            volumes = box_hash_bytes(volumes, &f, sizeof(f));
            volumes = box_hash_bytes(volumes, a, sizeof(*a));
        }
    }
    int highlighted_volume =
        p->selected && find_site(p, p->selected) && find_site(p, p->selected)->kind == Marker
            ? p->selected
            : 0;
    volumes = box_hash_bytes(volumes, &highlighted_volume, sizeof(highlighted_volume));
    if (volumes != s->volumes) {
        s->volumes = volumes;
        b = grid_batch(&grid, w, pcg_network_child(w, e, "volumes"), &s->foliage, 0);
        for (int i = 0; i < p->count; i++) {
            Site *a = p->sites + i;
            if (volume_rule && a->kind == Marker && !a->payload && a->width > .01f &&
                marker_visible(p, a)) {
                if (highlighted_volume != a->id) {
                    volume_fill(&b, p, a, volume_rule);
                }
            }
            if (outcrop && a->kind == Plateau) {
                crags(&b, p, a, outcrop);
            }
        }
        publish_grid(&b);
    }
    if (highlighted_volume && volume_rule) {
        Site *tree = find_site(p, highlighted_volume);
        if (!tree->payload && tree->width > .01f && marker_visible(p, tree)) {
            volume_fill(&selected, p, tree, volume_rule);
        }
    }
    publish(w, focused, &selected, false);
    p->highlight = NULL;
    scatter_network(p);
    PcgMatches *matches = ecs_get_mut(w, e, PcgMatches);
    ecs_vec_set_count_t(NULL, &matches->items, PcgMatch, p->event_count);
    for (int j = 0; j < p->event_count; j++) {
        EventSite a = p->events[j];
        *ecs_vec_get_t(&matches->items, PcgMatch, j) =
            (PcgMatch){p->signals[a.signal], a.id, {a.p.x, a.p.y, a.p.z}};
    }
    ecs_modified(w, e, PcgMatches);
    PcgSockets *out = ecs_get_mut(w, e, PcgSockets);
    ecs_vec_t previous = out->points;
    out->points = p->sockets;
    p->sockets = previous;
    ecs_modified(w, e, PcgSockets);
}

static void orbit(ecs_world_t *w, const PcgEditor *ed, Session *s)
{
    if (!ed->view || !ecs_is_alive(w, ed->view)) {
        return;
    }
    const View *view = ecs_get(w, ed->view, View);
    if (!view || !view->camera) {
        return;
    }
    ecs_entity_t camera = view->camera;
    V v = va(s->target,
             vm(vp(sinf(s->yaw) * cosf(s->tilt), sinf(s->tilt), cosf(s->yaw) * cosf(s->tilt)),
                s->walk          ? 0
                : s->perspective ? s->span * 1.37374f
                                 : 65));
    ecs_set(w, camera, Position, {v.x, v.y, v.z});
    ecs_set(w, camera, Rotation, {-s->tilt, s->yaw, 0});
    ecs_set(
        w, camera, Camera,
        {.ortho = !s->perspective, .ortho_height = s->span, .near_ = .1f, .far_ = 180, .fov = 40});
}

#include "tools.inl"

static bool drag_preview(ecs_world_t *w, PcgNetwork *v, Session *s)
{
    Plan *p = &s->plan;
    Site *site = selected_site(v, s);
    Site *placed = find_site(p, s->selected);
    if (!site || !placed || site->kind != placed->kind || p->count != ecs_vec_count(&v->sites)) {
        return false;
    }
    if (site->kind == Marker && !site->payload && p->selected == site->id &&
        s->transform == EditMove && s->saved) {
        V start = center(&s->before), end = center(site);
        float dy = grade(p, end) - grade(p, start) + site->elevation - s->before.elevation;
        ecs_entity_t mesh = pcg_network_child(w, s->network, "selected");
        ecs_set(w, mesh, Position, {end.x - start.x, dy, end.z - start.z});
        *placed = *site;
        return true;
    }
    if (site->kind == Strip) {
        Route *c = site_curve(p, site->id);
        if (!c || !painted_route(p, c)) {
            return false;
        }
        Route next = spline(site);
        if (next.length < .01f) {
            ecs_os_free(next.points);
            ecs_os_free(next.station);
            return false;
        }
        *placed = *site;
        next.site = placed;
        ecs_os_free(c->points);
        ecs_os_free(c->station);
        *c = next;
        return true;
    }
    return false;
}

static void pcg_network_update(ecs_iter_t *it)
{
    ecs_world_t *w = it->world;
    while (ecs_iter_next(it)) {
        PcgNetwork *v = ecs_field(it, PcgNetwork, 0);
        NetworkRuntime *rt = ecs_field(it, NetworkRuntime, 1);
        for (int i = 0; i < it->count; i++) {
            ecs_entity_t e = it->entities[i];
            const PcgEditor *ed = ecs_get(w, e, PcgEditor);
            if (!rt[i].session) {
                Session *s = rt[i].session = ecs_os_calloc_t(Session);
                s->network = e;
                copy_sites(&s->original, &v[i].sites);
                if (ed) {
                    s->snap = true;
                    s->selected = ed->initial;
                    s->transform = EditMove;
                    s->point = s->rule = -1;
                    home3(s, ed);
                    orbit(w, ed, s);
                }
            }
            Session *s = rt[i].session;
            if (ed) {
                s->view = ed->view;
            }
            if (ed && s->key && controls3(w, e, v + i, s, ed, it->delta_time)) {
                ecs_modified(w, e, PcgNetwork);
            }
            uint64_t key = box_hash_bytes(BOX_HASH_SEED, ecs_vec_first(&v[i].sites),
                                          ecs_vec_count(&v[i].sites) * sizeof(Site));
            key = box_hash_bytes(key, &v[i].rule, sizeof(PcgNetwork) - offsetof(PcgNetwork, rule));
            Plan *p = &s->plan;
            ecs_vec_clear(&p->contacts);
            memset(p->signals, 0, sizeof(p->signals));
            if (v[i].rule && ecs_is_alive(w, v[i].rule)) {
                ecs_iter_t children = ecs_children(w, v[i].rule);
                while (ecs_children_next(&children)) {
                    for (int j = 0; j < children.count; j++) {
                        const PcgSignal *signal = ecs_get(w, children.entities[j], PcgSignal);
                        if (signal && (unsigned)signal->kind < SignalCount) {
                            p->signals[signal->kind] = children.entities[j];
                        }
                        const PcgContact *r = ecs_get(w, children.entities[j], PcgContact);
                        if (r && !ecs_has_id(w, children.entities[j], EcsDisabled)) {
                            *ecs_vec_append_t(NULL, &p->contacts, PcgContact) = *r;
                            key = box_hash_bytes(key, r, sizeof(*r));
                            if (r->op == SpanSockets && r->alternate &&
                                ecs_is_alive(w, r->alternate)) {
                                const PcgDrape *style = ecs_get(w, r->alternate, PcgDrape);
                                if (style) {
                                    key = box_hash_bytes(key, style, sizeof(*style));
                                }
                            }
                            if (r->op == MountPanel && r->socket && ecs_is_alive(w, r->socket)) {
                                const PcgPennant *style = ecs_get(w, r->socket, PcgPennant);
                                if (style) {
                                    key = box_hash_bytes(key, style, sizeof(*style));
                                }
                            }
                        }
                    }
                }
            }
            key = box_hash_bytes(key, p->signals, sizeof(p->signals));
            Finish base = finish3(w, v[i].finish);
            key = box_hash_bytes(key, &base, sizeof(base));
            Site *sites = ecs_vec_first(&v[i].sites);
            for (int j = 0; j < ecs_vec_count(&v[i].sites); j++) {
                if (sites[j].finish) {
                    Finish f = finish3(w, sites[j].finish);
                    key = box_hash_bytes(key, &f, sizeof(f));
                }
            }
            bool regenerate = key != s->key || s->dirty || s->selected != s->last_selected ||
                              (s->deferred && !s->dragging);
            if (regenerate && s->dragging && s->last_selected == s->selected &&
                drag_preview(w, v + i, s)) {
                s->deferred = true;
                s->key = key;
                s->overlay = true;
            } else if (regenerate) {
                if (s->deferred) {
                    ecs_set(w, pcg_network_child(w, e, "selected"), Position, {0});
                    s->deferred = false;
                }
                s->last_selected = s->selected;
                generate(w, e, v + i, s);
                if (ed && ed->trace) {
                    for (int j = 0; j < p->event_count; j++) {
                        EventSite hit = p->events[j];
                        ecs_trace("match %d %f %f %f %s", hit.id, hit.p.x, hit.p.z, hit.p.y,
                                  signal_name(p, hit));
                    }
                }
                s->key = key;
                s->dirty = false;
                s->overlay = true;
            }
            if (ed && ed->actions && ed->view && ecs_is_alive(w, ed->view)) {
                update_preview(w, s);
            }
            if ((s->overlay || s->refresh) && ed && ed->actions && ecs_is_alive(w, ed->actions)) {
                inspector3(w, e, s, ed);
                s->refresh = (regenerate && s->selected != 0) || (s->overlay && s->valid);
                s->overlay = false;
            }
        }
    }
}

static void pcg_network_window(ecs_iter_t *it)
{
    PcgLancet *l = ecs_field(it, PcgLancet, 0);
    for (int i = 0; i < it->count; i++) {
        Batch m = {.colors = finish3(it->world, l[i].finish)};
        lancet(&m, frame(up(0), axis(0)), limit(l[i].width, .2f, 10), limit(l[i].height, .3f, 16),
               true);
        publish(it->world, pcg_network_child(it->world, it->entities[i], "tracery"), &m, false);
    }
}

static void box_pcg_network_import(ecs_world_t *world)
{
    ECS_TAG_DEFINE(world, NetworkOutputOf);
    ecs_add_pair(world, NetworkOutputOf, EcsOnDeleteTarget, EcsDelete);
    ecs_add_pair(world, ecs_id(PcgEditor), EcsWith, ecs_id(PcgSelection));
    ECS_COMPONENT_DEFINE(world, NetworkRuntime);
    ecs_set_hooks(world, NetworkRuntime,
                  {.ctor = flecs_default_ctor,
                   .dtor = ecs_dtor(NetworkRuntime),
                   .move = ecs_move(NetworkRuntime),
                   .copy = ecs_copy(NetworkRuntime)});
    ecs_add_pair(world, ecs_id(PcgNetwork), EcsWith, ecs_id(NetworkRuntime));
    ecs_add_pair(world, ecs_id(PcgNetwork), EcsWith, ecs_id(PcgSockets));
    ecs_add_pair(world, ecs_id(PcgNetwork), EcsWith, ecs_id(PcgMatches));
    ecs_system(world, {.entity = ecs_entity(world, {.name = "NetworkUpdate"}),
                       .query.terms = {{.id = ecs_id(PcgNetwork)}, {.id = ecs_id(NetworkRuntime)}},
                       .phase = EcsOnUpdate,
                       .run = pcg_network_update,
                       .immediate = true});
    ecs_observer(world, {.query.terms = {{.id = ecs_id(PcgLancet)}},
                         .events = {EcsOnSet},
                         .callback = pcg_network_window});
}
