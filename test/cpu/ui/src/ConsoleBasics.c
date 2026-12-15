/**
 * @file ConsoleBasics.c
 * @brief The in game console: toggle, typing, running lines, history, look, size and paste.
 */

#include <box.h>
#include <bake_test.h>
#include <stdio.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "render.h"
#include <box_render_null.h>

#define CONSOLE_INPUT "console.ui.screen.stack.panel.content.input"
#define CONSOLE_LOG "console.ui.screen.stack.panel.content.log"

/** Prompt of the console session at the root */
#define CONSOLE_PROMPT "~ $ "

/** Bytes of the prompt at the root */
#define CONSOLE_PROMPT_LEN (4)

/** Get the input line of the console, after its prompt.
 *
 * @param world The world
 * @return The input line
 */
static const char* console_input(
    ecs_world_t *world)
{
    const Text *t = ecs_get(world, ecs_lookup(world, CONSOLE_INPUT ".line"), Text);
    test_assert(t != NULL && t->value != NULL);
    test_assert(!strncmp(t->value, CONSOLE_PROMPT, CONSOLE_PROMPT_LEN));

    return t->value + CONSOLE_PROMPT_LEN;
}

/** Get the x of the cursor of the console from the left of the input line.
 *
 * @param world The world
 * @return The x
 */
static float console_cursor_x(
    ecs_world_t *world)
{
    return ecs_get(world, ecs_lookup(world, CONSOLE_INPUT ".cursor"), LayoutItem)->x;
}

/** Get the byte of the input line the cursor of the console sits before, from the caret of
 * the line the cursor element is placed on.
 *
 * @param world The world
 * @return The byte after the prompt, -1 when no caret matches the cursor
 */
static int32_t console_cursor(
    ecs_world_t *world)
{
    const Console *c = ecs_singleton_get(world, Console);
    ecs_entity_t line = ecs_lookup(world, CONSOLE_INPUT ".line");
    const LayoutItem *item = ecs_get(world, ecs_lookup(world, CONSOLE_INPUT ".cursor"),
        LayoutItem);
    float half = ecs_get(world, line, TextBounds)->width * 0.5f;
    int32_t i, len = (int32_t)strlen(console_input(world)), result = -1;
    for (i = 0; i <= len && result < 0; i ++) {
        TextCaret caret;
        test_assert(box_text_caret(world, line, CONSOLE_PROMPT_LEN + i, &caret));
        float y = (float)caret.line * c->line_height + (c->line_height - c->font_size) * 0.5f;
        if (fabsf(caret.x + half - item->x) < 0.01f && fabsf(item->y + y) < 0.01f) {
            result = i;
        }
    }

    return result;
}

/** Get the input line of the console before its cursor.
 *
 * @param world The world
 * @return The text, valid until the next call
 */
static const char* console_before(
    ecs_world_t *world)
{
    static char buf[4096];
    int32_t at = console_cursor(world);
    test_assert(at >= 0);
    ecs_os_snprintf(buf, sizeof(buf), "%.*s", at, console_input(world));

    return buf;
}

/** Get the input line of the console after its cursor.
 *
 * @param world The world
 * @return The text
 */
static const char* console_after(
    ecs_world_t *world)
{
    int32_t at = console_cursor(world);
    test_assert(at >= 0);

    return console_input(world) + at;
}

void ConsoleBasics_toggle_opens(void) {
    // ui/console
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_backend_t backend = box_render_null_backend(box_render_null_new());
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_entity_t s = ecs_new(world);
    ecs_set(world, s, Surface, {.width = 640, .height = 360, .resolution_scale = 1});
    ecs_progress(world, 0);
    test_bool(ecs_singleton_get(world, Console)->open, false);
    test_assert(ecs_lookup(world, "console.view") == 0);

    box_input_key_type(world, "`", 1);
    while (box_input_pending(world)) {
        ecs_progress(world, 0);
    }

    test_bool(ecs_singleton_get(world, Console)->open, true);
    ecs_entity_t view = ecs_lookup(world, "console.view");
    test_assert(view != 0);
    ecs_entity_t camera = ecs_get(world, view, View)->camera;
    test_assert(camera == ecs_lookup(world, "console.ui.camera"));
    const Camera *cam = ecs_get(world, camera, Camera);
    test_bool(cam->ortho, true);
    test_flt(cam->ortho_scale, 1);
    test_assert(ecs_has(world, ecs_lookup(world, "console.ui"), Scene));
    const View *v = ecs_get(world, view, View);
    test_bool(v->clear.enabled, false);
    test_bool(v->lighting.enabled, false);
    test_bool(v->shadows.enabled, false);
    test_bool(v->culling.enabled, false);
    test_int(ecs_vec_count(&v->effects), 0);
    test_str(console_before(world), "");

    ecs_fini(world);
}

void ConsoleBasics_toggle_closes(void) {
    // ui/console
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_backend_t backend = box_render_null_backend(box_render_null_new());
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_entity_t s = ecs_new(world);
    ecs_set(world, s, Surface, {.width = 640, .height = 360, .resolution_scale = 1});
    ecs_progress(world, 0);

    ecs_entity_t t = ecs_shell_session_init(world, NULL);
    ecs_os_free(box_command_run(world, t, "key_type `", NULL));
    while (box_input_pending(world)) {
        ecs_progress(world, 0);
    }

    test_bool(ecs_singleton_get(world, Console)->open, true);
    ecs_os_free(box_command_run(world, t, "key_type a`", NULL));
    while (box_input_pending(world)) {
        ecs_progress(world, 0);
    }

    test_bool(ecs_singleton_get(world, Console)->open, false);
    test_assert(ecs_lookup(world, "console.view") == 0);
    test_str(console_before(world), "a");

    ecs_os_free(box_command_run(world, t, "key_type `", NULL));
    while (box_input_pending(world)) {
        ecs_progress(world, 0);
    }

    test_bool(ecs_singleton_get(world, Console)->open, true);
    test_assert(ecs_lookup(world, "console.view") != 0);

    ecs_fini(world);
}

void ConsoleBasics_escape_closes(void) {
    // ui/console
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_backend_t backend = box_render_null_backend(box_render_null_new());
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_entity_t s = ecs_new(world);
    ecs_set(world, s, Surface, {.width = 640, .height = 360, .resolution_scale = 1});
    ecs_progress(world, 0);

    box_input_key_type(world, "`", 1);
    while (box_input_pending(world)) {
        ecs_progress(world, 0);
    }

    test_bool(ecs_singleton_get(world, Console)->open, true);
    box_input_key_press(world, KeyEscape, 1);
    while (box_input_pending(world)) {
        ecs_progress(world, 0);
    }

    test_bool(ecs_singleton_get(world, Console)->open, false);
    test_assert(ecs_lookup(world, "console.view") == 0);

    ecs_fini(world);
}

void ConsoleBasics_toggle_remapped(void) {
    // ui/console
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_backend_t backend = box_render_null_backend(box_render_null_new());
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_entity_t s = ecs_new(world);
    ecs_set(world, s, Surface, {.width = 640, .height = 360, .resolution_scale = 1});
    ecs_entity_t toggle = ecs_lookup(world, BOX_CONSOLE_TOGGLE);
    test_assert(toggle != 0);
    test_assert(ecs_has(world, toggle, Action));
    ecs_set(world, toggle, Binding, { .key = KeyF1 });
    ecs_progress(world, 0);

    box_input_key_type(world, "`", 1);
    while (box_input_pending(world)) {
        ecs_progress(world, 0);
    }

    test_bool(ecs_singleton_get(world, Console)->open, false);
    box_input_key_press(world, KeyF1, 1);
    while (box_input_pending(world)) {
        ecs_progress(world, 0);
    }

    test_bool(ecs_singleton_get(world, Console)->open, true);
    box_input_key_press(world, KeyF1, 1);
    while (box_input_pending(world)) {
        ecs_progress(world, 0);
    }

    test_bool(ecs_singleton_get(world, Console)->open, false);

    ecs_fini(world);
}

void ConsoleBasics_typing_goes_to_input(void) {
    // ui/console
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_backend_t backend = box_render_null_backend(box_render_null_new());
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_entity_t s = ecs_new(world);
    ecs_set(world, s, Surface, {.width = 640, .height = 360, .resolution_scale = 1});
    ecs_progress(world, 0);

    ecs_entity_t t = ecs_shell_session_init(world, NULL);
    ecs_os_free(box_command_run(world, t, "key_type `", NULL));
    ecs_os_free(box_command_run(world, t, "key_type \"ls things\"", NULL));
    while (box_input_pending(world)) {
        ecs_progress(world, 0);
    }

    test_str(console_before(world), "ls things");
    test_str(console_after(world), "");
    test_str(ecs_singleton_get(world, Input)->text, "");

    ecs_fini(world);
}

void ConsoleBasics_typing_fires_no_actions(void) {
    // ui/console
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_backend_t backend = box_render_null_backend(box_render_null_new());
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_entity_t s = ecs_new(world);
    ecs_set(world, s, Surface, {.width = 640, .height = 360, .resolution_scale = 1});
    ecs_entity_t jump = ecs_entity(world, { .name = "controls.Jump" });
    ecs_set(world, jump, Action, { 0 });
    ecs_set(world, jump, Binding, { .key = KeyJ });
    ecs_entity_t fire = ecs_entity(world, { .name = "controls.Fire" });
    ecs_set(world, fire, Action, { 0 });
    ecs_set(world, fire, Binding, { .key = KeyMouseLeft });
    ecs_progress(world, 0);

    box_input_key_type(world, "`", 1);
    while (box_input_pending(world)) {
        ecs_progress(world, 0);
    }

    box_input_key_type(world, "jj", 1);
    box_input_key(world, KeyJ, true);
    box_input_mouse_click(world, KeyMouseLeft, NULL, false, 2);
    while (box_input_pending(world)) {
        ecs_progress(world, 0);
        test_bool(ecs_get(world, jump, ActionState)->down, false);
        test_bool(ecs_get(world, jump, ActionState)->pressed, false);
        test_bool(ecs_get(world, fire, ActionState)->down, false);
    }

    ecs_progress(world, 0);
    test_bool(ecs_get(world, jump, ActionState)->down, false);
    test_str(console_before(world), "jj");

    ecs_fini(world);
}

void ConsoleBasics_close_restores_actions(void) {
    // ui/console
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_backend_t backend = box_render_null_backend(box_render_null_new());
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_entity_t s = ecs_new(world);
    ecs_set(world, s, Surface, {.width = 640, .height = 360, .resolution_scale = 1});
    ecs_entity_t jump = ecs_entity(world, { .name = "controls.Jump" });
    ecs_set(world, jump, Action, { 0 });
    ecs_set(world, jump, Binding, { .key = KeyJ });
    ecs_progress(world, 0);

    ecs_entity_t t = ecs_shell_session_init(world, NULL);
    ecs_os_free(box_command_run(world, t, "key_type `j", NULL));
    ecs_os_free(box_command_run(world, t, "key_press Escape", NULL));
    while (box_input_pending(world)) {
        ecs_progress(world, 0);
        test_bool(ecs_get(world, jump, ActionState)->down, false);
    }

    test_bool(ecs_singleton_get(world, Console)->open, false);
    ecs_os_free(box_command_run(world, t, "key_press J 2", NULL));
    ecs_progress(world, 0);
    test_bool(ecs_get(world, jump, ActionState)->pressed, true);
    ecs_progress(world, 0);
    test_bool(ecs_get(world, jump, ActionState)->down, true);
    ecs_progress(world, 0);
    test_bool(ecs_get(world, jump, ActionState)->released, true);

    ecs_fini(world);
}

void ConsoleBasics_enter_runs_line(void) {
    // ui/console
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_backend_t backend = box_render_null_backend(box_render_null_new());
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_entity_t s = ecs_new(world);
    ecs_set(world, s, Surface, {.width = 640, .height = 360, .resolution_scale = 1});
    ecs_entity(world, { .name = "things.alpha" });
    ecs_entity(world, { .name = "things.beta" });
    ecs_progress(world, 0);

    ecs_entity_t t = ecs_shell_session_init(world, NULL);
    ecs_os_free(box_command_run(world, t, "key_type `", NULL));
    ecs_os_free(box_command_run(world, t, "key_type \"ls things\"", NULL));
    ecs_os_free(box_command_run(world, t, "key_press Enter", NULL));
    while (box_input_pending(world)) {
        ecs_progress(world, 0);
    }

    const Console *c = ecs_singleton_get(world, Console);
    const char *expect[] = {CONSOLE_PROMPT "ls things", "things.alpha", "things.beta"};
    ecs_entities_t children = ecs_get_ordered_children(world, ecs_lookup(world, CONSOLE_LOG));
    int32_t i, lines = children.count;
    test_assert(lines >= 3);
    for (i = 0; i < 3; i ++) {
        ecs_entity_t e = children.ids[lines - 3 + i];
        test_str(ecs_get(world, e, Text)->value, expect[i]);
        const Rgb *color = ecs_get(world, e, Rgb);
        const rgb *want = i ? &c->text : &c->command;
        test_int(color->r, want->r);
        test_int(color->g, want->g);
        test_int(color->b, want->b);
    }

    test_str(console_before(world), "");

    ecs_fini(world);
}

void ConsoleBasics_line_logged_in_session(void) {
    // ui/console
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_backend_t backend = box_render_null_backend(box_render_null_new());
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_entity_t s = ecs_new(world);
    ecs_set(world, s, Surface, {.width = 640, .height = 360, .resolution_scale = 1});
    ecs_entity(world, { .name = "things.alpha" });
    ecs_progress(world, 0);

    box_input_key_type(world, "`ls things", 1);
    box_input_key_press(world, KeyEnter, 1);
    while (box_input_pending(world)) {
        ecs_progress(world, 0);
    }

    ecs_entity_t session = ecs_lookup(world, BOX_CONSOLE_SESSION);
    test_assert(session != 0);
    const EcsCommandSession *cs = ecs_get(world, session, EcsCommandSession);
    test_assert(cs != NULL);
    test_int(ecs_vec_count(&cs->history), 1);
    test_str(ecs_vec_first_t(&cs->history, char*)[0], "ls things");
    test_assert(strstr(ecs_vec_first_t(&cs->results, char*)[0], "things.alpha") != NULL);

    ecs_fini(world);
}

void ConsoleBasics_error_output(void) {
    // ui/console
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_backend_t backend = box_render_null_backend(box_render_null_new());
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_entity_t s = ecs_new(world);
    ecs_set(world, s, Surface, {.width = 640, .height = 360, .resolution_scale = 1});
    ecs_progress(world, 0);

    box_input_key_type(world, "`ls nothing", 1);
    box_input_key_press(world, KeyEnter, 1);
    while (box_input_pending(world)) {
        ecs_progress(world, 0);
    }

    const Console *c = ecs_singleton_get(world, Console);
    ecs_entities_t children = ecs_get_ordered_children(world, ecs_lookup(world, CONSOLE_LOG));
    ecs_entity_t e = children.ids[children.count - 1];
    test_assert(!strncmp(ecs_get(world, e, Text)->value, BOX_COMMAND_ERROR,
        strlen(BOX_COMMAND_ERROR)));
    test_int(ecs_get(world, e, Rgb)->r, c->error.r);
    test_int(ecs_get(world, e, Rgb)->g, c->error.g);
    test_int(ecs_get(world, e, Rgb)->b, c->error.b);

    ecs_fini(world);
}

void ConsoleBasics_history(void) {
    // ui/console
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_backend_t backend = box_render_null_backend(box_render_null_new());
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_entity_t s = ecs_new(world);
    ecs_set(world, s, Surface, {.width = 640, .height = 360, .resolution_scale = 1});
    ecs_progress(world, 0);

    box_input_key_type(world, "`ls", 1);
    box_input_key_press(world, KeyEnter, 1);
    box_input_key_type(world, "man ls", 1);
    box_input_key_press(world, KeyEnter, 1);
    box_input_key_type(world, "ls", 1);
    box_input_key_press(world, KeyEnter, 1);
    while (box_input_pending(world)) {
        ecs_progress(world, 0);
    }

    // An empty line walks every line, Down past the newest restores it
    const char *expect[] = {"ls", "man ls", "ls", "ls", "man ls", "ls", ""};
    Key keys[] = {KeyUp, KeyUp, KeyUp, KeyUp, KeyDown, KeyDown, KeyDown};
    int32_t i;
    for (i = 0; i < 7; i ++) {
        box_input_key_press(world, keys[i], 1);
        while (box_input_pending(world)) {
            ecs_progress(world, 0);
        }

        test_str(console_before(world), expect[i]);
    }

    ecs_fini(world);
}

void ConsoleBasics_cursor_editing(void) {
    // ui/console
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_backend_t backend = box_render_null_backend(box_render_null_new());
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_entity_t s = ecs_new(world);
    ecs_set(world, s, Surface, {.width = 640, .height = 360, .resolution_scale = 1});
    ecs_progress(world, 0);

    box_input_key_type(world, "`acd", 1);
    box_input_key_press(world, KeyLeft, 1);
    box_input_key_press(world, KeyLeft, 1);
    box_input_key_type(world, "b", 1);
    while (box_input_pending(world)) {
        ecs_progress(world, 0);
    }

    test_str(console_before(world), "ab");
    test_str(console_after(world), "cd");

    box_input_key_press(world, KeyBackspace, 1);
    box_input_key_press(world, KeyDelete, 1);
    while (box_input_pending(world)) {
        ecs_progress(world, 0);
    }

    test_str(console_before(world), "a");
    test_str(console_after(world), "d");

    box_input_key_press(world, KeyHome, 1);
    while (box_input_pending(world)) {
        ecs_progress(world, 0);
    }

    test_str(console_before(world), "");
    test_str(console_after(world), "ad");

    box_input_key_press(world, KeyEnd, 1);
    box_input_key_type(world, "x ", 1);
    while (box_input_pending(world)) {
        ecs_progress(world, 0);
    }

    test_str(console_before(world), "adx ");
    test_str(console_after(world), "");
    float x = console_cursor_x(world);
    box_input_key_type(world, " ", 1);
    while (box_input_pending(world)) {
        ecs_progress(world, 0);
    }

    test_assert(console_cursor_x(world) > x);

    ecs_fini(world);
}

void ConsoleBasics_scroll(void) {
    // ui/console
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_backend_t backend = box_render_null_backend(box_render_null_new());
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_entity_t s = ecs_new(world);
    ecs_set(world, s, Surface, {.width = 640, .height = 360, .resolution_scale = 1});
    int32_t i;
    for (i = 0; i < 40; i ++) {
        char name[32];
        ecs_os_snprintf(name, sizeof(name), "many.c%02d", i);
        ecs_entity(world, { .name = name });
    }

    ecs_progress(world, 0);
    box_input_key_type(world, "`ls many", 1);
    box_input_key_press(world, KeyEnter, 1);
    while (box_input_pending(world)) {
        ecs_progress(world, 0);
    }

    ecs_entities_t children = ecs_get_ordered_children(world, ecs_lookup(world, CONSOLE_LOG));
    int32_t lines = children.count;
    test_assert(lines > 2);
    test_assert(lines < 40);
    ecs_entity_t first = children.ids[0];
    char expect[32];
    ecs_os_snprintf(expect, sizeof(expect), "many.c%02d", 40 - lines);
    test_str(ecs_get(world, first, Text)->value, expect);

    box_input_key_press(world, KeyPageUp, 1);
    while (box_input_pending(world)) {
        ecs_progress(world, 0);
    }

    ecs_os_snprintf(expect, sizeof(expect), "many.c%02d", 40 - lines - (lines - 1));
    first = ecs_get_ordered_children(world, ecs_lookup(world, CONSOLE_LOG)).ids[0];
    test_str(ecs_get(world, first, Text)->value, expect);

    box_input_mouse_scroll(world, 0, -1);
    ecs_progress(world, 0);
    ecs_os_snprintf(expect, sizeof(expect), "many.c%02d", 40 - lines - (lines - 1) + 3);
    first = ecs_get_ordered_children(world, ecs_lookup(world, CONSOLE_LOG)).ids[0];
    test_str(ecs_get(world, first, Text)->value, expect);

    box_input_key_press(world, KeyPageDown, 1);
    box_input_key_press(world, KeyPageDown, 1);
    while (box_input_pending(world)) {
        ecs_progress(world, 0);
    }

    ecs_os_snprintf(expect, sizeof(expect), "many.c%02d", 40 - lines);
    first = ecs_get_ordered_children(world, ecs_lookup(world, CONSOLE_LOG)).ids[0];
    test_str(ecs_get(world, first, Text)->value, expect);

    ecs_fini(world);
}

void ConsoleBasics_rebuilt_after_delete(void) {
    // ui/console
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_backend_t backend = box_render_null_backend(box_render_null_new());
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_entity_t s = ecs_new(world);
    ecs_set(world, s, Surface, {.width = 640, .height = 360, .resolution_scale = 1});
    ecs_progress(world, 0);

    box_input_key_type(world, "`ab", 1);
    while (box_input_pending(world)) {
        ecs_progress(world, 0);
    }

    ecs_delete(world, ecs_lookup(world, BOX_CONSOLE_SCOPE));
    ecs_progress(world, 0);
    test_assert(ecs_lookup(world, BOX_CONSOLE_VIEW) != 0);
    test_assert(ecs_lookup(world, CONSOLE_INPUT ".line") != 0);
    test_str(console_before(world), "ab");

    box_input_key_press(world, KeyEnter, 1);
    while (box_input_pending(world)) {
        ecs_progress(world, 0);
    }

    test_assert(ecs_lookup(world, BOX_CONSOLE_SESSION) != 0);

    ecs_fini(world);
}

void ConsoleBasics_look_from_script(void) {
    // ui/console
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_backend_t backend = box_render_null_backend(box_render_null_new());
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_entity_t s = ecs_new(world);
    ecs_set(world, s, Surface, {.width = 640, .height = 360, .resolution_scale = 1});
    test_assert(ecs_script_run(world, "look",
        "using box.console\n"
        "$ {\n"
        "  Console: {open: true, width: 0.5, height: 0.25, font_size: 24, line_height: 30,\n"
        "    padding: 5,\n"
        "    background: {255, 0, 0, 128}, input: {0, 255, 0}}\n"
        "}\n", NULL) == 0);
    ecs_progress(world, 0);
    ecs_progress(world, 0);

    test_bool(ecs_singleton_get(world, Console)->open, true);
    ecs_entity_t bg = ecs_lookup(world, "console.ui.screen.stack.panel");
    test_flt(ecs_get(world, bg, Rect)->width, 320);
    test_flt(ecs_get(world, bg, Rect)->height, 90);
    test_int(ecs_get(world, bg, Rgb)->r, 255);
    test_flt(ecs_get(world, bg, Opacity)->value, 128.0f / 255.0f);
    ecs_entity_t prompt = ecs_lookup(world, CONSOLE_INPUT ".line");
    test_flt(ecs_get(world, prompt, Text)->size, 24);
    test_flt(ecs_get(world, prompt, Text)->line_height, 30);
    test_int(ecs_get(world, prompt, Rgb)->g, 255);
    test_assert(ecs_get_ordered_children(world, ecs_lookup(world, CONSOLE_LOG)).count > 0);
    test_assert(ecs_get_ordered_children(world, ecs_lookup(world, CONSOLE_LOG)).count <= 1);

    ecs_singleton_set(world, Console, {.open = true, .width = 1, .height = 0});
    ecs_progress(world, 0);
    test_flt(ecs_get(world, bg, Rect)->height, 0);
    test_assert(ecs_get_ordered_children(world, ecs_lookup(world, CONSOLE_LOG)).count <= 0);

    ecs_fini(world);
}

void ConsoleBasics_run_from_script(void) {
    // ui/console
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_backend_t backend = box_render_null_backend(box_render_null_new());
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_entity_t s = ecs_new(world);
    ecs_set(world, s, Surface, {.width = 640, .height = 360, .resolution_scale = 1});
    ecs_entity(world, { .name = "things.alpha" });
    test_assert(ecs_script_run(world, "run",
        "using box.text\n"
        "const out: string = box.console.run(\"ls things\")\n"
        "result {\n"
        "  Text: {value: $out}\n"
        "}\n", NULL) == 0);
    test_str(ecs_get(world, ecs_lookup(world, "result"), Text)->value, "things.alpha");

    ecs_singleton_set(world, Console, {.open = true, .height = 0.5f, .font_size = 16,
        .line_height = 20, .padding = 10, .scrollback = 100});
    ecs_progress(world, 0);
    ecs_entities_t children = ecs_get_ordered_children(world, ecs_lookup(world, CONSOLE_LOG));
    test_str(ecs_get(world, children.ids[5], Text)->value, CONSOLE_PROMPT "ls things");
    test_str(ecs_get(world, children.ids[6], Text)->value, "things.alpha");

    box_input_key_press(world, KeyUp, 1);
    while (box_input_pending(world)) {
        ecs_progress(world, 0);
    }

    test_str(console_before(world), "ls things");

    ecs_fini(world);
}

void ConsoleBasics_covers_left_half(void) {
    // ui/console_layout
    int32_t sizes[2][2] = {{640, 360}, {400, 300}};
    int32_t i;
    for (i = 0; i < 2; i ++) {
        float w = (float)sizes[i][0], h = (float)sizes[i][1];
        ecs_world_t *world = ecs_init();
        ECS_IMPORT(world, Box);
        box_render_backend_t backend = box_render_null_backend(box_render_null_new());
        backend.free = box_render_null_free;
        box_render_set_backend(world, &backend);
        App *app = ecs_singleton_get_mut(world, App);
        app->headless = true;
        app->unpaced = true;
        ecs_singleton_modified(world, App);
        ecs_entity_t s = ecs_new(world);
        ecs_set(world, s, Surface, {.width = sizes[i][0], .height = sizes[i][1],
            .resolution_scale = 1});
        ecs_singleton_get_mut(world, Console)->open = true;
        ecs_singleton_modified(world, Console);
        ecs_progress(world, 0);
        ecs_progress(world, 0);

        ecs_entity_t stack = ecs_lookup(world, "console.ui.screen.stack");
        ecs_entity_t panel = ecs_lookup(world, "console.ui.screen.stack.panel");
        test_assert(panel != 0);
        test_flt(ecs_get(world, panel, Rect)->width, w / 2);
        test_flt(ecs_get(world, panel, Rect)->height, h);
        test_flt(ecs_get(world, stack, Position)->x + ecs_get(world, panel, Position)->x,
            -w / 4);
        test_flt(ecs_get(world, stack, Position)->y + ecs_get(world, panel, Position)->y, 0);
        ecs_fini(world);
    }
}

void ConsoleBasics_width_fraction(void) {
    // ui/console_layout
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_backend_t backend = box_render_null_backend(box_render_null_new());
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_entity_t s = ecs_new(world);
    ecs_set(world, s, Surface, {.width = 640, .height = 360, .resolution_scale = 1});
    Console *c = ecs_singleton_get_mut(world, Console);
    test_flt(c->width, 0.5f);
    test_flt(c->height, 1);
    c->open = true;
    c->width = 0.25f;
    ecs_singleton_modified(world, Console);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    ecs_entity_t panel = ecs_lookup(world, "console.ui.screen.stack.panel");
    test_flt(ecs_get(world, panel, Rect)->width, 160);
    test_flt(ecs_get(world, panel, Rect)->height, 360);

    c = ecs_singleton_get_mut(world, Console);
    c->width = 0;
    ecs_singleton_modified(world, Console);
    ecs_progress(world, 0);
    test_flt(ecs_get(world, panel, Rect)->width, 0);

    c = ecs_singleton_get_mut(world, Console);
    c->width = 1;
    ecs_singleton_modified(world, Console);
    ecs_progress(world, 0);
    test_flt(ecs_get(world, panel, Rect)->width, 640);
    ecs_fini(world);
}

void ConsoleBasics_follows_resize(void) {
    // ui/console_layout
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_backend_t backend = box_render_null_backend(box_render_null_new());
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_entity_t s = ecs_new(world);
    ecs_set(world, s, Surface, {.width = 640, .height = 360, .resolution_scale = 1});
    ecs_singleton_get_mut(world, Console)->open = true;
    ecs_singleton_modified(world, Console);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    ecs_entity_t panel = ecs_lookup(world, "console.ui.screen.stack.panel");
    ecs_entity_t stack = ecs_lookup(world, "console.ui.screen.stack");
    test_flt(ecs_get(world, panel, Rect)->width, 320);

    ecs_set(world, s, Surface, {.width = 1000, .height = 500, .resolution_scale = 1});
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_flt(ecs_get(world, panel, Rect)->width, 500);
    test_flt(ecs_get(world, panel, Rect)->height, 500);
    test_flt(ecs_get(world, stack, Position)->x + ecs_get(world, panel, Position)->x, -250);

    ecs_set(world, s, Surface, {.width = 1000, .height = 500, .resolution_scale = 2,
        .pixel_ratio = 2});
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_flt(ecs_get(world, panel, Rect)->width, 500);
    test_flt(ecs_get(world, panel, Rect)->height, 500);

    ecs_set(world, s, Surface, {.width = 300, .height = 600, .resolution_scale = 1});
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_flt(ecs_get(world, panel, Rect)->width, 150);
    test_flt(ecs_get(world, panel, Rect)->height, 600);
    ecs_fini(world);
}

void ConsoleBasics_scrollback_follows_height(void) {
    // ui/console_layout
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_backend_t backend = box_render_null_backend(box_render_null_new());
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_entity_t s = ecs_new(world);
    ecs_set(world, s, Surface, {.width = 640, .height = 360, .resolution_scale = 1});
    ecs_singleton_get_mut(world, Console)->open = true;
    ecs_singleton_modified(world, Console);
    ecs_progress(world, 0);

    // Without the hint line, which wraps to two rows, every row is one element
    ecs_os_free(box_console_run(world, "cls", NULL));
    ecs_progress(world, 0);
    test_assert(ecs_get_ordered_children(world, ecs_lookup(world, CONSOLE_LOG)).count > 15);
    test_assert(ecs_get_ordered_children(world, ecs_lookup(world, CONSOLE_LOG)).count <= 16);

    ecs_set(world, s, Surface, {.width = 640, .height = 200, .resolution_scale = 1});
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_assert(ecs_get_ordered_children(world, ecs_lookup(world, CONSOLE_LOG)).count > 7);
    test_assert(ecs_get_ordered_children(world, ecs_lookup(world, CONSOLE_LOG)).count <= 8);
    ecs_entity_t log = ecs_lookup(world, CONSOLE_LOG "");
    test_flt(ecs_get(world, log, LayoutBounds)->height, 160);

    ecs_set(world, s, Surface, {.width = 640, .height = 440, .resolution_scale = 1});
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_assert(ecs_get_ordered_children(world, ecs_lookup(world, CONSOLE_LOG)).count > 19);
    test_assert(ecs_get_ordered_children(world, ecs_lookup(world, CONSOLE_LOG)).count <= 20);
    ecs_fini(world);
}

void ConsoleBasics_panel_keeps_fraction_with_long_text(void) {
    // ui_fixes/grow_basis
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_backend_t backend = box_render_null_backend(box_render_null_new());
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_entity_t s = ecs_new(world);
    ecs_set(world, s, Surface, {.width = 640, .height = 360, .resolution_scale = 1});
    ecs_singleton_get_mut(world, Console)->open = true;
    ecs_singleton_modified(world, Console);
    ecs_progress(world, 0);

    char line[201];
    for (int32_t i = 0; i < 200; i ++) {
        line[i] = (char)('a' + i % 26);
    }

    line[200] = '\0';
    ecs_os_free(box_console_run(world, line, NULL));
    for (int32_t i = 0; i < 200; i ++) {
        box_input_platform_push(world, &(InputEvent){ .kind = InputText, .code = line[i] });
    }

    ecs_progress(world, 0);
    ecs_progress(world, 0);

    ecs_entity_t input = ecs_lookup(world, CONSOLE_INPUT ".line");
    test_str(console_input(world), line);
    test_assert(ecs_get(world, input, TextBounds)->width <= 300);
    test_assert(box_text_line(world, input, 0, NULL, NULL) > 1);
    ecs_entity_t log = ecs_lookup(world, CONSOLE_LOG);
    float widest = 0;
    ecs_iter_t it = ecs_children(world, log);
    while (ecs_children_next(&it)) {
        for (int32_t i = 0; i < it.count; i ++) {
            const TextBounds *tb = ecs_get(world, it.entities[i], TextBounds);
            widest = tb && tb->width > widest ? tb->width : widest;
        }
    }

    test_assert(widest > 0);
    test_assert(widest <= 300);
    ecs_entity_t stack = ecs_lookup(world, "console.ui.screen.stack");
    ecs_entity_t panel = ecs_lookup(world, "console.ui.screen.stack.panel");
    test_flt(ecs_get(world, stack, LayoutBounds)->width, 320);
    test_flt(ecs_get(world, panel, Rect)->width, 320);
    test_flt(ecs_get(world, panel, Rect)->height, 360);
    test_flt(ecs_get(world, stack, Position)->x + ecs_get(world, panel, Position)->x, -160);

    ecs_fini(world);
}

void ConsoleBasics_paste_long(void) {
    // input_fixes/text_input_limit
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_backend_t backend = box_render_null_backend(box_render_null_new());
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_entity_t s = ecs_new(world);
    ecs_set(world, s, Surface, {.width = 640, .height = 360, .resolution_scale = 1});
    ecs_progress(world, 0);

    ecs_entity_t t = ecs_shell_session_init(world, NULL);
    ecs_os_free(box_command_run(world, t, "key_type `", NULL));
    while (box_input_pending(world)) {
        ecs_progress(world, 0);
    }

    char paste[1001];
    for (int32_t i = 0; i < 1000; i ++) {
        paste[i] = (char)('a' + i % 26);
        box_input_platform_push(world, &(InputEvent){ .kind = InputText, .code = paste[i] });
    }

    paste[1000] = '\0';
    ecs_progress(world, 0);
    ecs_progress(world, 0);

    test_str(console_before(world), paste);
    test_str(ecs_singleton_get(world, Input)->text, "");

    ecs_fini(world);
}

void ConsoleBasics_null_text(void) {
    // input_fixes/text_input_limit
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_backend_t backend = box_render_null_backend(box_render_null_new());
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_entity_t s = ecs_new(world);
    ecs_set(world, s, Surface, {.width = 640, .height = 360, .resolution_scale = 1});
    ecs_progress(world, 0);

    ecs_entity_t t = ecs_shell_session_init(world, NULL);
    ecs_os_free(box_command_run(world, t, "key_type `", NULL));
    while (box_input_pending(world)) {
        ecs_progress(world, 0);
    }

    ecs_singleton_set(world, Input, { .focused = true });
    ecs_progress(world, 0);
    ecs_os_free(box_command_run(world, t, "key_type \"ab\"", NULL));
    while (box_input_pending(world)) {
        ecs_progress(world, 0);
    }

    test_str(console_before(world), "ab");

    ecs_fini(world);
}

void ConsoleBasics_cursor_ill_formed(void) {
    // input_fixes/input_utf8
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_backend_t backend = box_render_null_backend(box_render_null_new());
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_entity_t s = ecs_new(world);
    ecs_set(world, s, Surface, {.width = 640, .height = 360, .resolution_scale = 1});
    ecs_progress(world, 0);

    box_input_key_type(world, "`", 1);
    while (box_input_pending(world)) {
        ecs_progress(world, 0);
    }

    ecs_singleton_set(world, Input, { .text = "a\x80\x80\xE2\x82" "b", .focused = true });
    ecs_progress(world, 0);
    test_str(console_before(world), "a\x80\x80\xE2\x82" "b");

    const char *expect[5] = { "a\x80\x80\xE2\x82", "a\x80\x80", "a\x80", "a", "" };
    for (int32_t i = 0; i < 5; i ++) {
        box_input_key_press(world, KeyLeft, 1);
        while (box_input_pending(world)) {
            ecs_progress(world, 0);
        }

        test_str(console_before(world), expect[i]);
    }

    box_input_key_press(world, KeyRight, 1);
    box_input_key_press(world, KeyRight, 1);
    box_input_key_press(world, KeyDelete, 1);
    while (box_input_pending(world)) {
        ecs_progress(world, 0);
    }

    test_str(console_before(world), "a\x80");
    test_str(console_after(world), "\xE2\x82" "b");

    box_input_key_press(world, KeyBackspace, 1);
    while (box_input_pending(world)) {
        ecs_progress(world, 0);
    }

    test_str(console_before(world), "a");
    test_str(console_after(world), "\xE2\x82" "b");

    ecs_fini(world);
}

/** Get the x of the caret after the last character of a Text, from the left of its block.
 *
 * @param world The world
 * @param e The entity with the Text
 * @return The x
 */
static float console_ref_end(
    ecs_world_t *world,
    ecs_entity_t e)
{
    TextCaret caret;
    const Text *t = ecs_get(world, e, Text);
    test_assert(box_text_caret(world, e, (int32_t)strlen(t->value), &caret));

    return caret.x + ecs_get(world, e, TextBounds)->width * 0.5f;
}

void ConsoleBasics_caret_steps_match_glyphs(void) {
    // ui_fixes/shared_utf8
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_backend_t backend = box_render_null_backend(box_render_null_new());
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_entity_t s = ecs_new(world);
    ecs_set(world, s, Surface, {.width = 640, .height = 360, .resolution_scale = 1});
    ecs_progress(world, 0);

    box_input_key_type(world, "`", 1);
    while (box_input_pending(world)) {
        ecs_progress(world, 0);
    }

    const Text *look = ecs_get(world, ecs_lookup(world, CONSOLE_INPUT ".line"), Text);
    const char *glyphs[4] = { CONSOLE_PROMPT, CONSOLE_PROMPT "\xEF\xBF\xBD",
        CONSOLE_PROMPT "\xEF\xBF\xBD\xEF\xBF\xBD",
        CONSOLE_PROMPT "\xEF\xBF\xBD\xEF\xBF\xBD\xEF\xBF\xBD" };
    ecs_entity_t refs[4];
    int32_t i;
    for (i = 0; i < 4; i ++) {
        refs[i] = ecs_new(world);
        ecs_set(world, refs[i], Text, {.value = (char*)glyphs[i], .size = look->size,
            .font = look->font});
    }

    ecs_singleton_set(world, Input, { .text = "\xC0\xAF\xE2\x82", .focused = true });
    ecs_progress(world, 0);
    test_flt(console_cursor_x(world), console_ref_end(world, refs[3]));
    for (i = 2; i >= 0; i --) {
        box_input_key_press(world, KeyLeft, 1);
        while (box_input_pending(world)) {
            ecs_progress(world, 0);
        }

        test_flt(console_cursor_x(world), console_ref_end(world, refs[i]));
    }

    ecs_fini(world);
}

/** Create a headless world with a surface, and open the console unless told not to.
 *
 * @param open Whether to open the console
 * @return The world
 */
static ecs_world_t* console_paste_world(
    bool open)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_backend_t backend = box_render_null_backend(box_render_null_new());
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_entity_t s = ecs_new(world);
    ecs_set(world, s, Surface, {.width = 640, .height = 360, .resolution_scale = 1});
    ecs_progress(world, 0);
    if (open) {
        box_input_key_type(world, "`", 1);
        while (box_input_pending(world)) {
            ecs_progress(world, 0);
        }

        test_bool(ecs_singleton_get(world, Console)->open, true);
    }

    return world;
}

/** Get the input line of the console before its cursor.
 *
 * @param world The world
 * @return The text
 */
static const char* console_paste_line(
    ecs_world_t *world)
{
    return console_before(world);
}

void ConsoleBasics_paste_drops_line_breaks(void) {
    // widgets/clipboard_cursor
    ecs_world_t *world = console_paste_world(true);
    box_input_paste(world, "one\ntwo\r\n\tthree");
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_str(console_paste_line(world), "onetwothree");

    ecs_fini(world);
}

void ConsoleBasics_paste_closed_not_taken(void) {
    // widgets/clipboard_cursor
    ecs_world_t *world = console_paste_world(false);
    box_input_paste(world, "for the game");
    ecs_progress(world, 0);
    test_bool(ecs_singleton_get(world, Console)->open, false);
    test_str(ecs_singleton_get(world, Input)->paste, "for the game");

    ecs_fini(world);
}

/** Type a line into the open console and press Enter.
 *
 * @param world The world
 * @param line The line
 */
static void console_cls_enter(
    ecs_world_t *world,
    const char *line)
{
    box_input_key_type(world, line, 1);
    box_input_key_press(world, KeyEnter, 1);
    while (box_input_pending(world)) {
        ecs_progress(world, 0);
    }

    ecs_progress(world, 0);
}

/** Count the line elements of the console log and how many of them show text.
 *
 * @param world The world
 * @param shown Receives the number of lines that are not empty
 * @return The number of line elements
 */
static int32_t console_cls_lines(
    ecs_world_t *world,
    int32_t *shown)
{
    ecs_entities_t children = ecs_get_ordered_children(world, ecs_lookup(world, CONSOLE_LOG));
    int32_t result;
    shown[0] = 0;
    for (result = 0; result < children.count; result ++) {
        shown[0] += ecs_get(world, children.ids[result], Text)->value[0] != '\0';
    }

    return result;
}

/** Get the text of a line element of the console log counted from the bottom.
 *
 * @param world The world
 * @param from_bottom 0 for the newest line
 * @return The text
 */
static const char* console_cls_line(
    ecs_world_t *world,
    int32_t from_bottom)
{
    ecs_entities_t children = ecs_get_ordered_children(world, ecs_lookup(world, CONSOLE_LOG));

    return ecs_get(world, children.ids[children.count - 1 - from_bottom], Text)->value;
}

void ConsoleBasics_cls_clears_scrollback(void) {
    // ui/console
    ecs_world_t *world = console_paste_world(true);
    int32_t i, shown;
    for (i = 0; i < 40; i ++) {
        char name[32];
        ecs_os_snprintf(name, sizeof(name), "many.c%02d", i);
        ecs_entity(world, { .name = name });
    }

    ecs_entity(world, { .name = "things.alpha" });
    console_cls_enter(world, "ls many");
    box_input_key_press(world, KeyPageUp, 1);
    while (box_input_pending(world)) {
        ecs_progress(world, 0);
    }

    int32_t lines = console_cls_lines(world, &shown);
    test_assert(lines > 2);
    test_int(shown, lines);

    console_cls_enter(world, "cls");
    test_int(console_cls_lines(world, &shown), lines);
    test_int(shown, 0);
    test_str(console_paste_line(world), "");

    console_cls_enter(world, "ls things");
    test_int(console_cls_lines(world, &shown), lines);
    test_int(shown, 2);
    test_str(console_cls_line(world, 1), CONSOLE_PROMPT "ls things");
    test_str(console_cls_line(world, 0), "things.alpha");

    ecs_fini(world);
}

void ConsoleBasics_cls_kept_in_history(void) {
    // ui/console
    ecs_world_t *world = console_paste_world(true);
    console_cls_enter(world, "ls");
    console_cls_enter(world, "cls");
    box_input_key_press(world, KeyUp, 1);
    while (box_input_pending(world)) {
        ecs_progress(world, 0);
    }

    test_str(console_paste_line(world), "cls");
    box_input_key_press(world, KeyUp, 1);
    while (box_input_pending(world)) {
        ecs_progress(world, 0);
    }

    test_str(console_paste_line(world), "ls");

    ecs_fini(world);
}

void ConsoleBasics_cls_with_args_error(void) {
    // ui/console
    ecs_world_t *world = console_paste_world(true);
    int32_t shown;
    ecs_entity(world, { .name = "things.alpha" });
    console_cls_enter(world, "ls things");
    console_cls_enter(world, "cls x");
    console_cls_lines(world, &shown);
    test_int(shown, 5);
    test_str(console_cls_line(world, 3), CONSOLE_PROMPT "ls things");
    test_str(console_cls_line(world, 1), CONSOLE_PROMPT "cls x");
    test_str(console_cls_line(world, 0), BOX_COMMAND_ERROR "cls takes no arguments, got 1");
    const Console *c = ecs_singleton_get(world, Console);
    ecs_entities_t children = ecs_get_ordered_children(world, ecs_lookup(world, CONSOLE_LOG));
    const Rgb *color = ecs_get(world, children.ids[children.count - 1], Rgb);
    test_int(color->r, c->error.r);
    test_int(color->g, c->error.g);
    test_int(color->b, c->error.b);

    bool error = false;
    char *out = box_console_run(world, "cls a b", &error);
    test_bool(error, true);
    test_str(out, BOX_COMMAND_ERROR "cls takes no arguments, got 2");
    ecs_os_free(out);

    ecs_entity_t session = ecs_lookup(world, BOX_CONSOLE_SESSION);
    test_int(ecs_vec_count(&ecs_get(world, session, EcsCommandSession)->history), 1);

    ecs_fini(world);
}

void ConsoleBasics_cls_not_in_session(void) {
    // ui/console
    ecs_world_t *world = console_paste_world(true);
    ecs_entity(world, { .name = "things.alpha" });
    console_cls_enter(world, "ls things");
    console_cls_enter(world, "cls");
    console_cls_enter(world, "  cls  ");

    ecs_entity_t session = ecs_lookup(world, BOX_CONSOLE_SESSION);
    test_assert(session != 0);
    const EcsCommandSession *cs = ecs_get(world, session, EcsCommandSession);
    test_assert(cs != NULL);
    test_int(ecs_vec_count(&cs->history), 1);
    test_str(ecs_vec_first_t(&cs->history, char*)[0], "ls things");
    test_assert(strstr(ecs_vec_first_t(&cs->results, char*)[0], "things.alpha") != NULL);

    ecs_fini(world);
}

void ConsoleBasics_cls_from_run(void) {
    // ui/console
    ecs_world_t *world = console_paste_world(true);
    int32_t shown;
    ecs_entity(world, { .name = "things.alpha" });
    ecs_os_free(box_console_run(world, "ls things", NULL));
    ecs_progress(world, 0);
    console_cls_lines(world, &shown);
    test_int(shown, 3);

    bool error = true;
    char *out = box_console_run(world, "cls", &error);
    test_bool(error, false);
    test_str(out, "");
    ecs_os_free(out);
    ecs_progress(world, 0);
    console_cls_lines(world, &shown);
    test_int(shown, 0);

    ecs_os_free(box_console_run(world, "ls things", NULL));
    test_assert(ecs_script_run(world, "run",
        "using box.text\n"
        "const out: string = box.console.run(\"cls\")\n"
        "result {\n"
        "  Text: {value: $out}\n"
        "}\n", NULL) == 0);
    test_str(ecs_get(world, ecs_lookup(world, "result"), Text)->value, "");
    ecs_progress(world, 0);
    console_cls_lines(world, &shown);
    test_int(shown, 0);

    ecs_fini(world);
}

void ConsoleBasics_cls_unknown_over_session(void) {
    // ui/console
    ecs_world_t *world = console_paste_world(true);
    int32_t shown;
    ecs_entity(world, { .name = "things.alpha" });
    console_cls_enter(world, "ls things");

    ecs_entity_t t = ecs_shell_session_init(world, NULL);
    bool error = false;
    char *out = box_command_run(world, t, "cls", &error);
    test_bool(error, true);
    test_assert(strstr(out, "unknown command 'cls'") != NULL);
    ecs_os_free(out);
    test_assert(ecs_lookup(world, "box.command.commands.cls") == 0);

    ecs_progress(world, 0);
    console_cls_lines(world, &shown);
    test_int(shown, 3);

    ecs_fini(world);
}
