/**
 * @file EditorPick.c
 * @brief Picks over the panel of the editor overlay go to the editor, over the console to the
 * console, and the panel keeps them from the game view.
 */

#include <box.h>
#include <bake_test.h>
#include <stdlib.h>
#include <string.h>
#include "render.h"
#include <box_render_null.h>

/** Test whether an entity is a scope or below it.
 *
 * @param world The world
 * @param e The entity
 * @param scope Path of the scope
 * @return Whether e is the scope or one of its descendants
 */
static bool editor_in_scope(
    ecs_world_t *world,
    ecs_entity_t e,
    const char *scope)
{
    ecs_entity_t root = ecs_lookup(world, scope);
    while (e && e != root) {
        e = ecs_get_parent(world, e);
    }

    return root != 0 && e == root;
}

/** Create a headless world with the widget library, a game view that clears to blue and a
 * surface.
 *
 * @param width Width of the surface
 * @param height Height of the surface
 * @param game Receives the game view, NULL to ignore
 * @return The world
 */
static ecs_world_t* editor_world(
    int32_t width,
    int32_t height,
    ecs_entity_t *game)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_backend_t backend = box_render_null_backend(box_render_null_new());
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);
    char *widgets = box_app_locate("test/assets/ui/widgets.flecs");
    test_assert(ecs_script(world, {
        .entity = ecs_entity(world, { .name = "box.ui.widgets" }),
        .filename = widgets
    }) != 0);
    ecs_os_free(widgets);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 5});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera,
        .clear = {.enabled = true, .color = {0, 0, 255, 255}}});
    ecs_entity_t s = ecs_new(world);
    ecs_set(world, s, Surface, {.width = width, .height = height, .resolution_scale = 1});
    Console *c = ecs_singleton_get_mut(world, Console);
    c->background = (rgba){200, 0, 0, 255};
    ecs_singleton_modified(world, Console);
    ecs_progress(world, 0);
    if (game) {
        game[0] = view;
    }

    return world;
}

/** Open the editor, covering the surface width times width, and run frames.
 *
 * @param world The world
 * @param width Part of the surface the panel covers
 */
static void editor_open(
    ecs_world_t *world,
    float width)
{
    Editor *e = ecs_singleton_get_mut(world, Editor);
    e->open = true;
    e->width = width;
    ecs_singleton_modified(world, Editor);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
}

/** Open the console and run frames.
 *
 * @param world The world
 */
static void editor_console_open(
    ecs_world_t *world)
{
    Console *c = ecs_singleton_get_mut(world, Console);
    c->open = true;
    ecs_singleton_modified(world, Console);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
}

void EditorPick_pick_panel_and_console(void) {
    // editor/overlay
    ecs_entity_t game;
    ecs_world_t *world = editor_world(640, 360, &game);
    editor_console_open(world);
    editor_open(world, 0.25f);

    ecs_entity_t editor = ecs_lookup(world, BOX_EDITOR_VIEW);
    ecs_entity_t console = ecs_lookup(world, BOX_CONSOLE_VIEW);
    ecs_entity_t panel = ecs_lookup(world, BOX_EDITOR_PANEL);
    test_assert(editor != 0);
    test_assert(console != 0);

    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    ecs_os_free(box_command_run(world, s, "mouse_move [600, 300]", NULL));
    while (box_input_pending(world)) {
        ecs_progress(world, 0);
    }

    ecs_progress(world, 0);
    const PickStatus *status = ecs_singleton_get(world, PickStatus);
    test_uint(status->view, editor);
    test_uint(status->target, ecs_lookup(world, BOX_EDITOR_PANEL ".inspector_view"));
    test_uint(status->handler, status->target);
    test_assert(editor_in_scope(world, status->handler, BOX_EDITOR_PANEL));
    test_assert(!editor_in_scope(world, status->hit, BOX_CONSOLE_UI ".screen.stack"));

    ecs_os_free(box_command_run(world, s, "mouse_move [100, 200]", NULL));
    while (box_input_pending(world)) {
        ecs_progress(world, 0);
    }

    ecs_progress(world, 0);
    status = ecs_singleton_get(world, PickStatus);
    test_uint(status->hit_view, console);
    test_assert(editor_in_scope(world, status->hit, BOX_CONSOLE_UI ".screen.stack"));
    test_assert(status->view != editor);
    test_assert(status->handler != panel);
    test_assert(!editor_in_scope(world, status->target, BOX_EDITOR_UI));

    ecs_fini(world);
}

void EditorPick_panel_blocks_game(void) {
    // editor/overlay
    ecs_entity_t game;
    ecs_world_t *world = editor_world(640, 360, &game);
    editor_open(world, 0.25f);
    ecs_entity_t editor = ecs_lookup(world, BOX_EDITOR_VIEW);
    ecs_entity_t panel = ecs_lookup(world, BOX_EDITOR_PANEL);

    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    ecs_os_free(box_command_run(world, s, "mouse_move [600, 300]", NULL));
    ecs_os_free(box_command_run(world, s, "mouse_scroll 0 3", NULL));
    while (box_input_pending(world)) {
        ecs_progress(world, 0);
    }

    ecs_progress(world, 0);
    const PickStatus *status = ecs_singleton_get(world, PickStatus);
    test_uint(status->view, editor);
    test_uint(status->handler, ecs_lookup(world, BOX_EDITOR_PANEL ".inspector_view"));
    test_assert(editor_in_scope(world, status->handler, BOX_EDITOR_PANEL));

    ecs_os_free(box_command_run(world, s, "mouse_move [100, 200]", NULL));
    while (box_input_pending(world)) {
        ecs_progress(world, 0);
    }

    ecs_progress(world, 0);
    status = ecs_singleton_get(world, PickStatus);
    test_assert(status->view != editor);
    test_assert(status->handler != panel);

    ecs_fini(world);
}
