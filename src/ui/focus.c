/**
 * @file ui/focus.c
 * @brief The keyboard focus: the Focused tag, FocusStatus, the checks that clear it and the Tab
 * walk through the Focusable entities of a FocusScope in 2D draw order.
 *
 * The flecs focus (ecs_script_get_focus) is the Focused entity at all times: every move goes
 * through ecs_script_set_focus or a press or focus() of flecs, and the to_focus hook of keys.c
 * publishes what it decides. flecs sends on.blur and on.focus.
 */

#include "ui.h"
#include "../render/render.h"

bool box_ui_can_focus(
    const ecs_world_t *world,
    ecs_entity_t e)
{
    return e && ecs_is_alive(world, e) && ecs_has_id(world, e, Focusable) &&
        !ecs_has_id(world, e, EcsDisabled) && !ecs_has_id(world, e, EcsPrefab);
}

ecs_entity_t box_ui_up(
    const ecs_world_t *world,
    ecs_entity_t e,
    ecs_id_t id)
{
    int32_t depth = 0;
    while (e && depth < BOX_UI_DEPTH_MAX && !ecs_has_id(world, e, id)) {
        e = ecs_get_parent(world, e);
        depth ++;
    }

    return depth < BOX_UI_DEPTH_MAX ? e : 0;
}

/** Write the focus of the state to the FocusStatus singleton when it changed.
 *
 * @param world The world
 * @param st The module state
 */
static void box_ui_focus_publish(
    ecs_world_t *world,
    const box_ui_state_t *st)
{
    const FocusStatus *cur = ecs_singleton_get(world, FocusStatus);
    FocusStatus status = {
        .focused = st->focused,
        .previous = st->previous,
        .visible = st->visible
    };

    if (!cur || ecs_os_memcmp_t(cur, &status, FocusStatus)) {
        ecs_singleton_set_ptr(world, FocusStatus, &status);
    }
}

bool box_ui_events_ready(
    const ecs_world_t *world)
{
    return ecs_id(EcsScriptFocusEvent) && !ecs_is_fini(ecs_get_world(world));
}

void box_ui_focus_apply(
    ecs_world_t *world,
    box_ui_state_t *st,
    ecs_entity_t e,
    bool visible)
{
    ecs_entity_t from = st->focused;
    if (from == e && (!e || st->visible == visible)) {
        goto done;
    }

    st->focused = e;
    st->visible = e && visible;
    if (from != e) {
        st->previous = from;
        st->space = 0;
        if (st->hold_source && st->hold_source != e) {
            box_ui_hold_release(world, st);
        }

        if (from && ecs_is_alive(world, from)) {
            ecs_remove_id(world, from, Focused);
        }

        if (e) {
            ecs_add_id(world, e, Focused);
        }
    }

    box_ui_focus_publish(world, st);

done:
    return;
}

void box_ui_focus_set(
    ecs_world_t *world,
    box_ui_state_t *st,
    ecs_entity_t e,
    bool visible)
{
    bool setting = st->setting, set_visible = st->set_visible, decided = st->decided;
    ecs_entity_t result;
    if (e == st->focused || !box_ui_events_ready(world)) {
        box_ui_focus_apply(world, st, e, visible);
        goto done;
    }

    st->setting = true;
    st->set_visible = visible;
    st->decided = false;
    result = ecs_script_set_focus(world, e);
    if (!st->decided) {
        box_ui_focus_apply(world, st, result, visible);
    }

    st->setting = setting;
    st->set_visible = set_visible;
    st->decided = decided;

done:
    return;
}

void box_ui_focus_check(
    ecs_world_t *world,
    box_ui_state_t *st)
{
    if (st->focused && !box_ui_can_focus(world, st->focused)) {
        box_ui_focus_set(world, st, 0, false);
    }
}

/** Find the nearest FocusScope above an entity, the entity itself not included.
 *
 * @param world The world
 * @param e The entity
 * @return The scope, 0 when no ancestor is one
 */
static ecs_entity_t box_ui_scope_of(
    const ecs_world_t *world,
    ecs_entity_t e)
{
    ecs_entity_t parent = e ? ecs_get_parent(world, e) : 0;

    return parent ? box_ui_up(world, parent, FocusScope) : 0;
}

/** Check whether an entity is below another one.
 *
 * @param world The world
 * @param e The entity
 * @param ancestor The other entity
 * @return Whether ancestor is a parent of e or of one of its ancestors
 */
static bool box_ui_below(
    const ecs_world_t *world,
    ecs_entity_t e,
    ecs_entity_t ancestor)
{
    int32_t depth = 0;
    bool result = false;
    e = ecs_get_parent(world, e);
    while (e && !result && depth < BOX_UI_DEPTH_MAX) {
        result = e == ancestor;
        e = ecs_get_parent(world, e);
        depth ++;
    }

    return result;
}

/** Check whether Tab, the entity with the focus kept, can move to an entity of a scope: it is
 * below the scope and not clipped away entirely by a ClipChildren ancestor, such as the content
 * of a collapsed section or of a hidden tab page.
 *
 * @param world The world
 * @param e The entity
 * @param scope The scope
 * @param focused The entity with the focus, 0 for none
 * @return Whether Tab can move to the entity
 */
static bool box_ui_tab_reaches(
    const ecs_world_t *world,
    ecs_entity_t e,
    ecs_entity_t scope,
    ecs_entity_t focused)
{
    return box_ui_below(world, e, scope) && (e == focused || !box_render_clip_hides(world, e));
}

/** Check whether a walk in 2D draw order reaches an entity before another one.
 *
 * @param world The world
 * @param a The entity
 * @param b The other entity
 * @param back Whether the walk goes back
 * @return Whether the walk reaches a first
 */
static bool box_ui_walks_before(
    const ecs_world_t *world,
    ecs_entity_t a,
    ecs_entity_t b,
    bool back)
{
    return back ? box_pick_drawn_after(world, a, b) : box_pick_drawn_after(world, b, a);
}

/** Find the Focusable entity Tab moves to inside a scope: the nearest one after the focused one
 * in 2D draw order, else the first one, in the order of the walk.
 *
 * @param world The world
 * @param st The module state
 * @param scope The scope
 * @param back Whether the focus moves back
 * @return The entity, 0 when the scope has no Focusable entity
 */
static ecs_entity_t box_ui_step_in(
    ecs_world_t *world,
    box_ui_state_t *st,
    ecs_entity_t scope,
    bool back)
{
    ecs_iter_t it = ecs_query_iter(world, st->focusables);
    ecs_entity_t focused = st->focused, first = 0, next = 0, result = 0;
    int32_t i;
    while (ecs_query_next(&it)) {
        for (i = 0; i < it.count; i ++) {
            ecs_entity_t e = it.entities[i];
            if (!box_ui_tab_reaches(world, e, scope, focused)) {
                continue;
            }

            if (e == focused) {
                result = focused;
                continue;
            }

            if (!first || box_ui_walks_before(world, e, first, back)) {
                first = e;
            }

            if (focused && box_ui_walks_before(world, focused, e, back) &&
                (!next || box_ui_walks_before(world, e, next, back)))
            {
                next = e;
            }
        }
    }

    if (result && next) {
        result = next;
    } else if (first) {
        result = first;
    }

    return result;
}

/** Find the first FocusScope with a Focusable entity in the scenes of the views of the surface
 * the cursor is on, the front view first, and the entity Tab moves to in it.
 *
 * @param world The world
 * @param st The module state
 * @param pst The picking state
 * @param back Whether the focus moves back
 * @return The entity, 0 when no scope has a Focusable entity
 */
static ecs_entity_t box_ui_step_first(
    ecs_world_t *world,
    box_ui_state_t *st,
    box_pick_state_t *pst,
    bool back)
{
    ecs_entity_t views[BOX_PICK_VIEW_MAX];
    ecs_entity_t result = 0;
    int32_t v, i, count = box_pick_input_views(world, pst, views);
    for (v = 0; v < count && !result; v ++) {
        const View *view = ecs_get(world, views[v], View);
        ecs_entity_t camera = view ? view->camera : 0, scene, best = 0;
        if (!camera || !ecs_is_alive(world, camera)) {
            continue;
        }

        scene = box_view_scene_of(world, camera);
        ecs_iter_t it = ecs_query_iter(world, st->scopes);
        while (ecs_query_next(&it)) {
            for (i = 0; i < it.count; i ++) {
                ecs_entity_t scope = it.entities[i], next;
                if (box_view_scene_of(world, scope) != scene ||
                    (best && !box_pick_drawn_after(world, best, scope)))
                {
                    continue;
                }

                next = box_ui_step_in(world, st, scope, back);
                if (next) {
                    best = scope;
                    result = next;
                }
            }
        }
    }

    return result;
}

bool box_ui_focus_step(
    ecs_world_t *world,
    box_ui_state_t *st,
    box_pick_state_t *pst,
    bool back)
{
    ecs_entity_t scope = box_ui_scope_of(world, st->focused);
    ecs_entity_t next = 0;
    bool result = scope || ecs_query_is_true(st->scopes);
    if (scope) {
        next = box_ui_step_in(world, st, scope, back);
    } else if (result) {
        next = box_ui_step_first(world, st, pst, back);
    }

    if (next) {
        box_ui_focus_set(world, st, next, true);
    }

    return result;
}

ecs_entity_t box_ui_first_focusable(
    ecs_world_t *world,
    box_ui_state_t *st,
    ecs_entity_t scope,
    ecs_entity_t skip)
{
    ecs_entity_t result = 0;
    int32_t i;
    if (!scope || !ecs_is_alive(world, scope)) {
        goto done;
    }

    ecs_iter_t it = ecs_query_iter(world, st->focusables);
    while (ecs_query_next(&it)) {
        for (i = 0; i < it.count; i ++) {
            ecs_entity_t e = it.entities[i];
            bool skipped = skip && (e == skip || box_ui_below(world, e, skip));
            if (!skipped && box_ui_can_focus(world, e) &&
                box_ui_tab_reaches(world, e, scope, st->focused) &&
                (!result || box_pick_drawn_after(world, result, e)))
            {
                result = e;
            }
        }
    }

done:
    return result;
}

/** Clear the focus after the remove or delete that took Focusable from the focused entity, when
 * its tables are no longer locked and the scripts of on.blur can change the world.
 *
 * flecs sends on.blur to an entity that only lost Focusable; a deleted entity is no longer the
 * flecs focus and gets none.
 *
 * @param it Iterator of the observer
 */
static void box_ui_focus_sync(
    ecs_iter_t *it)
{
    box_ui_state_t *st = box_ui_state(it->world);
    ecs_world_t *world = ECS_CONST_CAST(ecs_world_t*, ecs_get_world(it->world));
    if (st && !ecs_should_quit(world)) {
        box_ui_focus_check(world, st);
        box_ui_progress(world, st);
    }
}

/** Queue the check of the focus when its entity loses Focusable or is deleted. The check runs
 * once the remove or delete in progress merges its commands: the entity must not move to
 * another table while its observers run, nor the scripts of on.blur change the world.
 *
 * @param it Iterator of the observer
 */
static void box_ui_focusable_on_remove(
    ecs_iter_t *it)
{
    box_ui_state_t *st = box_ui_state(it->world);
    ecs_world_t *world = ECS_CONST_CAST(ecs_world_t*, ecs_get_world(it->world));
    int32_t i;
    if (!st || ecs_should_quit(world)) {
        goto done;
    }

    for (i = 0; i < it->count; i ++) {
        if (it->entities[i] == st->focused) {
            ecs_enqueue(ecs_get_stage(world, 0), &(ecs_event_desc_t){
                .event = st->focus_lost,
                .ids = &(ecs_type_t){ .array = (ecs_id_t[]){ ecs_id(UiState) }, .count = 1 },
                .entity = ecs_id(UiState)
            });
        }
    }

done:
    return;
}

void box_ui_focus_import(
    ecs_world_t *world,
    box_ui_state_t *st)
{
    st->focus_lost = ecs_entity(world, { .name = "FocusLost" });
    ecs_add_pair(world, Focusable, EcsWith, Interactive);
    ecs_singleton_set(world, FocusStatus, {0});
    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "FocusableRemove" }),
        .query.terms = {{ .id = Focusable }},
        .events = { EcsOnRemove },
        .callback = box_ui_focusable_on_remove
    });
    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "FocusSync" }),
        .query.terms = {{ .id = ecs_id(UiState) }},
        .events = { st->focus_lost },
        .callback = box_ui_focus_sync
    });
}
