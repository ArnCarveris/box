/**
 * @file editor/editor.c
 * @brief Registers the box.editor module: the Editor singleton, which opens and closes the Overlay
 * of the editor in box.ui, and the system that lays out the editor panel.
 */

#define BOX_EDITOR_IMPL
#include "editor.h"

ECS_COMPONENT_DECLARE(EditorHost);

/** Construct Editor values: closed, a quarter of the surface width on the right.
 *
 * @param ptr The components
 * @param count Number of components
 * @param ti Type info
 */
static void box_editor_ctor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    Editor *values = ptr;
    int32_t i;
    (void)ti;
    for (i = 0; i < count; i ++) {
        values[i] = (Editor){
            .width = 0.25f,
            .side = EditorSideRight
        };
    }
}

/** Editor was set or removed: open or close the overlay, dock the screen to the side of the
 * panel and lay the panel out again.
 *
 * @param it Iterator over the Editor singleton
 */
static void box_editor_on_set(
    ecs_iter_t *it)
{
    ecs_world_t *world = it->world;
    box_editor_t *ed = it->ctx;
    const Editor *editor = ecs_field(it, Editor, 0);
    const Overlay *o;
    Overlay *mut;
    bool open = it->event == EcsOnSet && editor->open;
    Align h = it->event == EcsOnSet && editor->side == EditorSideLeft ? AlignLeft : AlignRight;
    ed->relayout = true;
    if (ecs_is_fini(world) || !ecs_is_alive(world, ed->overlay)) {
        goto done;
    }

    o = ecs_get(world, ed->overlay, Overlay);
    if (o && (o->open != open || o->layout.h != h)) {
        mut = ecs_get_mut(world, ed->overlay, Overlay);
        mut->open = open;
        mut->layout.h = h;
        ecs_modified(world, ed->overlay, Overlay);
    }

done:
    return;
}

/** Lay the editor panel out while the editor is open.
 *
 * @param it Iterator of the system, which has no terms
 */
static void BoxEditorUpdate(
    ecs_iter_t *it)
{
    ecs_world_t *world = it->world;
    box_editor_t *ed = it->ctx;
    const Editor *editor = ecs_singleton_get(world, Editor);
    const OverlayStatus *status = ecs_get(world, ed->overlay, OverlayStatus);
    if (editor && status && status->view) {
        box_editor_ui_sync(world, ed, status, editor);
    }
}

/** Free the editor state when the world is deleted.
 *
 * @param world The world
 * @param ctx The editor state
 */
static void box_editor_free(
    ecs_world_t *world,
    void *ctx)
{
    (void)world;
    ecs_os_free(ctx);
}

void BoxEditorImport(
    ecs_world_t *world)
{
    ECS_MODULE(world, BoxEditor);
    ECS_IMPORT(world, BoxTypes);
    ECS_IMPORT(world, BoxTransform);
    ECS_IMPORT(world, BoxGeometry);
    ECS_IMPORT(world, BoxCamera);
    ECS_IMPORT(world, BoxSurface);
    ECS_IMPORT(world, BoxView);
    ECS_IMPORT(world, BoxMaterial);
    ECS_IMPORT(world, BoxLayout);
    ECS_IMPORT(world, BoxText);
    ECS_IMPORT(world, BoxInput);
    ECS_IMPORT(world, BoxPicking);
    ECS_IMPORT(world, BoxUi);

    ecs_set_name_prefix(world, "Editor");
    ECS_META_COMPONENT(world, EditorSide);
    ecs_set_name_prefix(world, NULL);
    ECS_META_COMPONENT(world, Editor);
    ecs_set_hooks(world, Editor, { .ctor = box_editor_ctor });
    ecs_set_name_prefix(world, "Editor");
    ECS_COMPONENT_DEFINE(world, EditorHost);
    ecs_set_name_prefix(world, NULL);
    ecs_set_hooks(world, EditorHost, { .ctor = flecs_default_ctor });

    box_editor_t *ed = ecs_os_calloc_t(box_editor_t);
    ed->module = ecs_id(BoxEditor);
    ecs_singleton_set(world, EditorHost, { ed });
    ecs_atfini(world, box_editor_free, ed);
    ed->overlay = ecs_entity(world, { .name = "overlay" });
    ecs_set(world, ed->overlay, Overlay, {
        .scope = ECS_CONST_CAST(char*, BOX_EDITOR_SCOPE),
        .script = ECS_CONST_CAST(char*, BOX_EDITOR_SCRIPT_PATH),
        .panel = ECS_CONST_CAST(char*, BOX_EDITOR_TEMPLATE),
        .layout = { .direction = DirectionRow, .h = AlignRight },
        .order = BOX_VIEW_ORDER_EDITOR,
        .keep = true
    });
    ecs_singleton_add(world, Editor);
    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "OnSet" }),
        .query.terms = {{ .id = ecs_id(Editor), .inout = EcsIn }},
        .events = { EcsOnSet, EcsOnRemove },
        .callback = box_editor_on_set,
        .ctx = ed
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "Update" }),
        .phase = EcsPostLoad,
        .run = BoxEditorUpdate,
        .ctx = ed,
        .immediate = true
    });
}
