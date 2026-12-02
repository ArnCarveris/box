/**
 * @file ui/overlay.c
 * @brief Overlays: UIs on the main surface, each a scene of its own drawn by a view of its own.
 *
 * One system opens, closes, builds and places every overlay and loads its script; an observer of
 * the surfaces tells it when to find the surface the overlays fill again.
 */

#include "ui.h"
#include "../app/watch.h"
#include <string.h>

/** The script of an overlay changed on disk: load it again in the next update.
 *
 * @param world The world
 * @param ctx The module state
 * @param owner The script entity
 */
static void box_ui_overlay_script_changed(
    ecs_world_t *world,
    void *ctx,
    ecs_entity_t owner)
{
    box_ui_state_t *st = ctx;
    (void)world;
    *ecs_vec_append_t(NULL, &st->overlay_reloads, ecs_entity_t) = owner;
}

/** Load the script of an overlay as a managed script in the root scope and watch its file.
 *
 * @param world The world
 * @param st The module state
 * @param e The overlay
 * @param o Its Overlay
 * @param s Its status, updated
 */
static void box_ui_overlay_script_load(
    ecs_world_t *world,
    box_ui_state_t *st,
    ecs_entity_t e,
    const Overlay *o,
    OverlayStatus *s)
{
    char *path = box_file_locate_cwd(o->script);
    box_file_stamp_t stamp;
    ecs_entity_t scope, script;
    const EcsScript *loaded;
    if (!path) {
        ecs_warn("box.ui: %s not found, the overlay %s is empty", o->script, o->scope);
        s->missing = true;
        goto done;
    }

    box_file_stamp(path, &stamp);
    scope = ecs_set_scope(world, 0);
    script = ecs_script(world, {
        .entity = ecs_entity(world, { .name = "script", .parent = e }),
        .filename = path
    });
    ecs_set_scope(world, scope);

    loaded = script ? ecs_get(world, script, EcsScript) : NULL;
    if (!loaded || !loaded->script || loaded->error) {
        ecs_err("box.ui: failed to load %s", path);
    }

    s->script = script;
    s->missing = false;
    s->loads ++;
    if (st->overlay_watch && script) {
        box_file_watch_add(world, st->overlay_watch, script, path, &stamp);
    }

done:
    ecs_os_free(path);
}

/** Load the script of an overlay again from its file after it changed on disk.
 *
 * A script that fails keeps the entities of the last load that succeeded where flecs does.
 *
 * @param world The world
 * @param st The module state
 * @param s The status of the overlay, updated
 */
static void box_ui_overlay_script_reload(
    ecs_world_t *world,
    box_ui_state_t *st,
    OverlayStatus *s)
{
    const EcsScript *loaded = ecs_get(world, s->script, EcsScript);
    char *path = loaded && loaded->filename ? ecs_os_strdup(loaded->filename) : NULL;
    box_file_stamp_t stamp;
    ecs_entity_t scope;
    if (!path) {
        goto done;
    }

    box_file_stamp(path, &stamp);
    if (stamp.sec < 0) {
        goto done;
    }

    scope = ecs_set_scope(world, 0);
    if (ecs_script_reload(world, s->script, NULL)) {
        ecs_err("box.ui: failed to reload %s", path);
    }

    ecs_set_scope(world, scope);
    s->loads ++;
    if (st->overlay_watch) {
        box_file_watch_add(world, st->overlay_watch, s->script, path, &stamp);
    }

done:
    ecs_os_free(path);
}

/** Load the script of an overlay when it did not load yet and was not found missing.
 *
 * @param world The world
 * @param st The module state
 * @param e The overlay
 * @param o Its Overlay
 * @param s Its status, updated
 */
static void box_ui_overlay_script_sync(
    ecs_world_t *world,
    box_ui_state_t *st,
    ecs_entity_t e,
    const Overlay *o,
    OverlayStatus *s)
{
    if (!o->script || (!s->script && s->missing)) {
        goto done;
    }

    if (!s->script || !ecs_is_alive(world, s->script)) {
        if (s->script && st->overlay_watch) {
            box_file_watch_clear(world, st->overlay_watch, s->script);
        }

        s->script = 0;
        box_ui_overlay_script_load(world, st, e, o, s);
    }

done:
    return;
}

/** Load the scripts that changed on disk again, those of overlays that loaded them.
 *
 * @param world The world
 * @param st The module state
 */
static void box_ui_overlay_reloads(
    ecs_world_t *world,
    box_ui_state_t *st)
{
    int32_t i, count = ecs_vec_count(&st->overlay_reloads);
    for (i = 0; i < count; i ++) {
        ecs_entity_t script = ecs_vec_get_t(&st->overlay_reloads, ecs_entity_t, i)[0];
        ecs_entity_t e = ecs_is_alive(world, script) ? ecs_get_parent(world, script) : 0;
        const OverlayStatus *cur = e ? ecs_get(world, e, OverlayStatus) : NULL;
        OverlayStatus s;
        if (cur && cur->script == script) {
            s = *cur;
            box_ui_overlay_script_reload(world, st, &s);
            ecs_set_ptr(world, e, OverlayStatus, &s);
        }
    }

    ecs_vec_clear(&st->overlay_reloads);
}

/** Find the surface the overlays fill, the first one that does not render into a texture, and
 * its size in points.
 *
 * @param world The world
 * @param st The module state
 */
static void box_ui_overlay_measure(
    ecs_world_t *world,
    box_ui_state_t *st)
{
    float w = BOX_SURFACE_WIDTH, h = BOX_SURFACE_HEIGHT;
    ecs_entity_t surface = 0;
    ecs_iter_t it = ecs_query_iter(world, st->surfaces);
    int32_t i;
    while (!surface && ecs_query_next(&it)) {
        const Surface *s = ecs_field(&it, Surface, 0);
        const SurfaceStatus *status = ecs_field(&it, SurfaceStatus, 1);
        for (i = 0; i < it.count && !surface; i ++) {
            if (!s[i].texture) {
                box_surface_point_size(&s[i], status ? &status[i] : NULL, &w, &h);
                surface = it.entities[i];
            }
        }
    }

    if (surface) {
        ecs_iter_fini(&it);
    }

    st->surface = surface;
    st->surface_width = w;
    st->surface_height = h;
    st->surfaces_changed = false;
}

/** A Surface or SurfaceStatus was set or removed: find the surface of the overlays again.
 *
 * @param it Iterator of the observer
 */
static void box_ui_overlay_surface_changed(
    ecs_iter_t *it)
{
    box_ui_state_t *st = it->ctx;
    st->surfaces_changed = true;
}

/** Overlay was set: give the screen of the overlay its layout.
 *
 * @param it Iterator over the overlays
 */
static void box_ui_overlay_on_set(
    ecs_iter_t *it)
{
    const Overlay *o = ecs_field(it, Overlay, 0);
    int32_t i;
    for (i = 0; i < it->count; i ++) {
        const OverlayStatus *s = ecs_get(it->world, it->entities[i], OverlayStatus);
        if (s && s->screen && ecs_is_alive(it->world, s->screen)) {
            ecs_set_ptr(it->world, s->screen, Layout, &o[i].layout);
        }
    }
}

/** Get the root entity of the content and the view of an overlay, creating it when needed.
 *
 * @param world The world
 * @param o The Overlay
 * @return The root entity
 */
static ecs_entity_t box_ui_overlay_scope(
    ecs_world_t *world,
    const Overlay *o)
{
    ecs_entity_t prev = ecs_set_scope(world, 0);
    ecs_entity_t result = ecs_entity(world, { .name = o->scope });
    ecs_set_scope(world, prev);

    return result;
}

/** Create a named element of the content of an overlay.
 *
 * @param world The world
 * @param parent The parent
 * @param name The name
 * @return The element
 */
static ecs_entity_t box_ui_overlay_element(
    ecs_world_t *world,
    ecs_entity_t parent,
    const char *name)
{
    ecs_entity_t result = ecs_entity(world, { .name = name, .parent = parent });
    ecs_set(world, result, Position, {0, 0, 0});

    return result;
}

/** Create the scene, camera, screen and panel of an overlay, deleting what is left of them.
 *
 * @param world The world
 * @param o The Overlay
 * @param s Its status, updated
 */
static void box_ui_overlay_build(
    ecs_world_t *world,
    const Overlay *o,
    OverlayStatus *s)
{
    if (s->root && ecs_is_alive(world, s->root)) {
        ecs_delete(world, s->root);
    }

    s->root = ecs_entity(world, { .name = "ui", .parent = box_ui_overlay_scope(world, o) });
    ecs_set(world, s->root, Scene, {0});
    if (o->pass_through) {
        ecs_add(world, s->root, SpatialIgnore);
    }

    s->camera = box_ui_overlay_element(world, s->root, "camera");
    ecs_set(world, s->camera, Position, {0, 0, 100});
    ecs_set(world, s->camera, Camera, {
        .fov = 60, .near_ = 0.1f, .far_ = 1000, .ortho = true, .ortho_height = 10,
        .ortho_scale = 1
    });

    s->screen = box_ui_overlay_element(world, s->root, "screen");
    ecs_set_ptr(world, s->screen, Layout, &o->layout);
    s->panel = o->panel ? box_ui_overlay_element(world, s->screen, "panel") : 0;
    s->surface = 0;
    s->width = s->height = 0;
}

/** Make the panel an instance of the panel template, which the script defines.
 *
 * A template that loaded again with a new entity is not on the panel anymore, so it is added
 * again; one that was redefined in place updates the panel itself.
 *
 * @param world The world
 * @param o The Overlay
 * @param s Its status
 */
static void box_ui_overlay_template(
    ecs_world_t *world,
    const Overlay *o,
    const OverlayStatus *s)
{
    ecs_entity_t tmpl = s->panel ? ecs_lookup(world, o->panel) : 0;
    if (tmpl && ecs_has(world, tmpl, EcsComponent) && !ecs_has_id(world, s->panel, tmpl)) {
        ecs_add_id(world, s->panel, tmpl);
    }
}

/** Make the screen of an overlay fill the surface of the overlays, or the default size without
 * one, when either changed.
 *
 * @param world The world
 * @param st The module state
 * @param s The status of the overlay, updated
 */
static void box_ui_overlay_place(
    ecs_world_t *world,
    const box_ui_state_t *st,
    OverlayStatus *s)
{
    if (st->surface == s->surface && st->surface_width == s->width &&
        st->surface_height == s->height)
    {
        goto done;
    }

    s->surface = st->surface;
    s->width = st->surface_width;
    s->height = st->surface_height;
    if (s->surface) {
        ecs_set(world, s->screen, LayoutFill, { s->surface });
    } else {
        ecs_remove(world, s->screen, LayoutFill);
        ecs_set(world, s->screen, LayoutItem, {
            .width = { .mode = SizeModeFixed, .value = s->width },
            .height = { .mode = SizeModeFixed, .value = s->height }
        });
    }

done:
    return;
}

/** Close an overlay: delete its view, and its scene unless it keeps it, and clear a keyboard
 * focus inside the content.
 *
 * @param world The world
 * @param o The Overlay
 * @param s Its status, updated
 */
static void box_ui_overlay_hide(
    ecs_world_t *world,
    const Overlay *o,
    OverlayStatus *s)
{
    ecs_entity_t focus = box_ui_events_ready(world) ? ecs_script_get_focus(world) : 0;
    if (s->view && ecs_is_alive(world, s->view)) {
        ecs_delete(world, s->view);
    }

    if (focus && s->root && box_ui_is_up(world, s->root, focus)) {
        ecs_script_set_focus(world, 0);
    }

    s->view = 0;
    if (!o->keep) {
        if (s->root && ecs_is_alive(world, s->root)) {
            ecs_delete(world, s->root);
        }

        s->root = s->camera = s->screen = s->panel = 0;
    }
}

/** Open an overlay, or keep it open: load its script, build what is missing of its content,
 * create its view and place its screen.
 *
 * @param world The world
 * @param st The module state
 * @param e The overlay
 * @param o Its Overlay
 * @param s Its status, updated
 */
static void box_ui_overlay_show(
    ecs_world_t *world,
    box_ui_state_t *st,
    ecs_entity_t e,
    const Overlay *o,
    OverlayStatus *s)
{
    bool view = s->view && ecs_is_alive(world, s->view);
    bool content = s->root && ecs_is_alive(world, s->root) && ecs_is_alive(world, s->camera) &&
        ecs_is_alive(world, s->screen) && (!s->panel || ecs_is_alive(world, s->panel));
    if (!view) {
        s->missing = false;
    }

    box_ui_overlay_script_sync(world, st, e, o, s);
    if (!content) {
        box_ui_overlay_build(world, o, s);
    }

    if (!view || !content) {
        if (view) {
            ecs_delete(world, s->view);
        }

        s->view = ecs_entity(world, { .name = "view", .parent = box_ui_overlay_scope(world, o) });
        ecs_set(world, s->view, View, { .camera = s->camera, .order = o->order });
    }

    box_ui_overlay_template(world, o, s);
    box_ui_overlay_place(world, st, s);
}

/** Open, close, build and place the overlays and load their scripts.
 *
 * An overlay whose status did not change writes nothing.
 *
 * @param it Iterator of the system, which has no terms
 */
static void BoxUiOverlayUpdate(
    ecs_iter_t *it)
{
    ecs_world_t *world = it->world;
    box_ui_state_t *st = it->ctx;
    ecs_iter_t qit;
    ecs_vec_t *list = &st->overlay_list;
    int32_t i, count;
    box_ui_overlay_reloads(world, st);
    if (st->surfaces_changed) {
        box_ui_overlay_measure(world, st);
    }

    ecs_vec_clear(list);
    qit = ecs_query_iter(world, st->overlays);
    while (ecs_query_next(&qit)) {
        for (i = 0; i < qit.count; i ++) {
            *ecs_vec_append_t(NULL, list, ecs_entity_t) = qit.entities[i];
        }
    }

    count = ecs_vec_count(list);
    for (i = 0; i < count; i ++) {
        ecs_entity_t e = ecs_vec_get_t(list, ecs_entity_t, i)[0];
        const Overlay *o = ecs_get(world, e, Overlay);
        const OverlayStatus *cur = ecs_get(world, e, OverlayStatus);
        OverlayStatus s = *cur;
        if (o->open) {
            box_ui_overlay_show(world, st, e, o, &s);
        } else if (s.view) {
            box_ui_overlay_hide(world, o, &s);
        }

        cur = ecs_get(world, e, OverlayStatus);
        if (memcmp(cur, &s, sizeof(OverlayStatus))) {
            ecs_set_ptr(world, e, OverlayStatus, &s);
        }
    }
}

void box_ui_overlay_import(
    ecs_world_t *world,
    box_ui_state_t *st)
{
    box_owned_hooks(world, Overlay,
        BOX_OWNED_STR(Overlay, scope),
        BOX_OWNED_STR(Overlay, script),
        BOX_OWNED_STR(Overlay, panel));
    ecs_set_hooks(world, OverlayStatus, { .ctor = flecs_default_ctor });
    box_types_status(world, ecs_id(Overlay), ecs_id(OverlayStatus));

    ecs_vec_init_t(NULL, &st->overlay_reloads, ecs_entity_t, 0);
    ecs_vec_init_t(NULL, &st->overlay_list, ecs_entity_t, 0);
    st->overlay_watch = box_file_watch_kind(
        world, "overlay script", box_ui_overlay_script_changed, st);
    st->surfaces_changed = true;

    st->overlays = ecs_query(world, {
        .entity = ecs_entity(world, { .name = "Overlays" }),
        .terms = {{ .id = ecs_id(Overlay), .inout = EcsInOutNone }},
        .cache_kind = EcsQueryCacheAuto
    });

    st->surfaces = ecs_query(world, {
        .entity = ecs_entity(world, { .name = "OverlaySurfaces" }),
        .terms = {
            { .id = ecs_id(Surface), .inout = EcsIn },
            { .id = ecs_id(SurfaceStatus), .inout = EcsIn, .oper = EcsOptional }
        },
        .cache_kind = EcsQueryCacheAuto
    });

    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "OverlaySurfaceOnSet" }),
        .query.terms = {{ .id = ecs_id(Surface), .inout = EcsInOutNone }},
        .events = { EcsOnSet, EcsOnRemove },
        .callback = box_ui_overlay_surface_changed,
        .ctx = st
    });

    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "OverlaySurfaceStatusOnSet" }),
        .query.terms = {{ .id = ecs_id(SurfaceStatus), .inout = EcsInOutNone }},
        .events = { EcsOnSet, EcsOnRemove },
        .callback = box_ui_overlay_surface_changed,
        .ctx = st
    });

    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "OverlayOnSet" }),
        .query.terms = {{ .id = ecs_id(Overlay), .inout = EcsIn }},
        .events = { EcsOnSet },
        .callback = box_ui_overlay_on_set
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "OverlayUpdate" }),
        .phase = EcsPostLoad,
        .run = BoxUiOverlayUpdate,
        .ctx = st,
        .immediate = true
    });
}
