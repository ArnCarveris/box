/**
 * @file FpsPanelInput.c
 * @brief The pointer, clicks and the mouse wheel over the fps panel go to the game.
 */

#include <box.h>
#include <bake_test.h>
#include "render.h"
#include <box_render_null.h>

/** Width of the surface of the tests in points */
#define FPS_W (640)

/** Height of the surface of the tests in points */
#define FPS_H (360)

/** Test whether an entity is a scope or below it.
 *
 * @param world The world
 * @param e The entity
 * @param scope Path of the scope
 * @return Whether e is the scope or one of its descendants
 */
static bool fps_in_scope(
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

/** Create a headless world with the widget library, a game view that clears to blue, a full
 * window of fixed samples over the top of the chart and a surface.
 *
 * @param game Receives the game view
 * @return The world
 */
static ecs_world_t* fps_world(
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
    FrameSamples *samples = ecs_singleton_get_mut(world, FrameSamples);
    samples->hold = true;
    for (int32_t i = 0; i < BOX_FRAME_WINDOW; i ++) {
        box_frame_samples_add(samples, 200.0);
    }

    ecs_singleton_modified(world, FrameSamples);
    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Position, {0, 0, 5});
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera,
        .clear = {.enabled = true, .color = {0, 0, 255, 255}}});
    ecs_entity_t s = ecs_new(world);
    ecs_set(world, s, Surface, {.width = FPS_W, .height = FPS_H, .resolution_scale = 1});
    Console *c = ecs_singleton_get_mut(world, Console);
    c->background = (rgba){200, 0, 0, 255};
    ecs_singleton_modified(world, Console);
    ecs_progress(world, 0);
    game[0] = view;

    return world;
}

void FpsPanelInput_reaches_game(void) {
    // fps/panel
    ecs_entity_t game;
    ecs_world_t *world = fps_world(&game);
    test_assert(ecs_script(world, { .code =
        "using flecs.script\n"
        "using box.transform\n"
        "using box.geometry\n"
        "using box.picking\n"
        "template Probe {\n"
        "  mut scrolls: i32 = 0\n"
        "  async {\n"
        "    while true {\n"
        "      await on.scroll(this)\n"
        "      scrolls = scrolls + 1\n"
        "    }\n"
        "  }\n"
        "}\n"
        "wall {\n"
        "  Position: {0, 0, 0}\n"
        "  Box: {20, 20, 1}\n"
        "  Interactive\n"
        "  Probe: {}\n"
        "}\n" }) != 0);

    typedef struct { int32_t scrolls; } Mut;
    ecs_entity_t mut = ecs_lookup(world, "Probe.mut");
    ecs_entity_t wall = ecs_lookup(world, "wall");
    test_assert(mut != 0);
    test_assert(wall != 0);
    ecs_progress(world, 0);

    FpsPanel *p = ecs_singleton_get_mut(world, FpsPanel);
    p->open = true;
    ecs_singleton_modified(world, FpsPanel);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    ecs_entity_t fps = ecs_lookup(world, BOX_FPS_VIEW);
    test_assert(fps != 0);
    test_assert(ecs_lookup(world, BOX_FPS_PANEL) != 0);
    test_int(((const Mut*)ecs_get_id(world, wall, mut))->scrolls, 0);

    /* The pointer over the panel picks the game */
    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    ecs_os_free(box_command_run(world, s, "mouse_move [600, 60]", NULL));
    while (box_input_pending(world)) {
        ecs_progress(world, 0);
    }

    ecs_progress(world, 0);
    const PickStatus *status = ecs_singleton_get(world, PickStatus);
    test_uint(status->view, game);
    test_uint(status->target, wall);
    test_uint(status->handler, wall);
    test_assert(status->view != fps);
    test_assert(!fps_in_scope(world, status->handler, BOX_FPS_UI));

    /* A click over the panel goes to the game */
    ecs_os_free(box_command_run(world, s, "mouse_click left [600, 60]", NULL));
    while (box_input_pending(world)) {
        ecs_progress(world, 0);
    }

    ecs_progress(world, 0);
    status = ecs_singleton_get(world, PickStatus);
    test_uint(status->view, game);
    test_uint(status->target, wall);
    test_uint(status->handler, wall);
    test_assert(status->view != fps);
    test_assert(!fps_in_scope(world, status->target, BOX_FPS_UI));
    test_assert(!fps_in_scope(world, status->handler, BOX_FPS_UI));

    /* The mouse wheel over the panel goes to the game */
    ecs_os_free(box_command_run(world, s, "mouse_scroll 0 3", NULL));
    float scroll = 0;
    while (box_input_pending(world)) {
        ecs_progress(world, 0);
        scroll += ecs_singleton_get(world, Input)->mouse.scroll[1];
    }

    ecs_progress(world, 0);
    scroll += ecs_singleton_get(world, Input)->mouse.scroll[1];
    status = ecs_singleton_get(world, PickStatus);
    test_uint(status->view, game);
    test_uint(status->handler, wall);
    test_assert(status->view != fps);
    test_assert(!fps_in_scope(world, status->handler, BOX_FPS_UI));
    test_flt(scroll, 3);
    test_int(((const Mut*)ecs_get_id(world, wall, mut))->scrolls, 1);

    ecs_fini(world);
}
