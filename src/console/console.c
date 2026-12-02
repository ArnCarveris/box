/**
 * @file console/console.c
 * @brief Registers the box.console module: the Console singleton, which opens and closes the
 * Overlay of the console in box.ui, the toggle action, the keyboard capture and the systems that
 * edit and draw the console.
 */

#define BOX_CONSOLE_IMPL
#include "console.h"
#include "../input/input.h"
#include <string.h>

ECS_COMPONENT_DECLARE(ConsoleHost);

/** Construct Console values: closed, the left half of the surface, light text on a dark panel,
 * command lines colored in light tones, unknown names and extra arguments in the error color, the
 * prompt in teal and grey, the history suggestion dimmed, output in explorer dark theme colors.
 *
 * @param ptr The components
 * @param count Number of components
 * @param ti Type info
 */
static void box_console_ctor(
    void *ptr,
    int32_t count,
    const ecs_type_info_t *ti)
{
    Console *values = ptr;
    int32_t i;
    (void)ti;
    for (i = 0; i < count; i ++) {
        values[i] = (Console){
            .width = 0.5f,
            .height = 1.0f,
            .font_size = 16,
            .line_height = 20,
            .padding = 10,
            .scrollback = 1000,
            .background = {12, 16, 26, 240},
            .border = {80, 140, 220},
            .text = {215, 220, 230},
            .command = {120, 200, 255},
            .error = {255, 110, 100},
            .input = {255, 255, 255},
            .syntax = {
                .name = {110, 190, 255},
                .unknown = {255, 110, 100},
                .entity = {130, 220, 150},
                .missing = {255, 190, 80},
                .number = {200, 160, 255},
                .string = {235, 210, 140},
                .boolean = {255, 150, 200},
                .value = {140, 225, 225},
                .extra = {255, 110, 100},
                .scope = {80, 200, 200},
                .symbol = {150, 160, 180},
                .ghost = {95, 105, 125}
            },
            .output = {
                .dim = {125, 133, 150},
                .entity = {88, 166, 255},
                .component = {126, 231, 135},
                .key = {121, 192, 255},
                .number = {210, 168, 255},
                .string = {255, 203, 107},
                .boolean = {255, 123, 114},
                .keyword = {255, 123, 172},
                .command = {88, 166, 255},
                .param = {255, 166, 87},
                .type = {126, 231, 135},
                .brief = {175, 184, 198},
                .match = {255, 214, 10},
                .added = {86, 211, 100},
                .removed = {248, 81, 73},
                .red = {248, 81, 73},
                .green = {86, 211, 100},
                .yellow = {227, 179, 65},
                .blue = {88, 166, 255},
                .magenta = {188, 140, 255},
                .cyan = {57, 197, 207},
                .white = {240, 246, 252},
                .grey = {139, 148, 158}
            }
        };
    }
}

/** Get the console state of a world.
 *
 * @param world The world
 * @return The state, NULL when box.console is not imported
 */
static box_console_t* box_console_get(
    const ecs_world_t *world)
{
    const ConsoleHost *host = ecs_id(ConsoleHost) ?
        ecs_singleton_get(world, ConsoleHost) : NULL;

    return host ? host->con : NULL;
}

/** Input was written: while the console is open, take the typed and pasted text, the key presses,
 * the keys pressed with Ctrl or Shift held (readline keys, Shift+Tab) and the wheel, and
 * release every key and button but those of the toggle so no other action fires.
 *
 * Ctrl is read from the keys the device holds, since the console releases it from Input.keys.
 *
 * @param it Iterator over the Input singleton
 */
static void box_console_capture(
    ecs_iter_t *it)
{
    box_console_t *con = it->ctx;
    Input *in = ecs_field(it, Input, 0);
    bool keep[BOX_KEY_COUNT] = {0};
    const InputDevice *dev;
    int32_t i, size;
    bool ctrl, shift;
    if (!con->shown || !it->count) {
        goto done;
    }

    box_input_action_keys(it->world, con->action, keep);
    dev = box_input_device(it->world);
    ctrl = dev && (dev->held[KeyCtrlLeft] || dev->held[KeyCtrlRight]);
    shift = dev && (dev->held[KeyShiftLeft] || dev->held[KeyShiftRight]);
    for (i = KeyNone + 1; i < BOX_KEY_COUNT; i ++) {
        con->pressed[i] = con->pressed[i] || in->keys[i].pressed;
        con->chord[i] = con->chord[i] || (ctrl && in->keys[i].pressed);
        con->shifted[i] = con->shifted[i] || (shift && in->keys[i].pressed);
        if (!keep[i]) {
            in->keys[i] = (KeyState){0};
        }
    }

    size = in->text ? (int32_t)strlen(in->text) : 0;
    if (size) {
        memcpy(ecs_vec_grow_t(NULL, &con->typed, char, size), in->text, (size_t)size);
        in->text[0] = '\0';
    }

    size = in->paste ? (int32_t)strlen(in->paste) : 0;
    if (size) {
        memcpy(ecs_vec_grow_t(NULL, &con->typed, char, size), in->paste, (size_t)size);
    }

    ecs_os_free(in->paste);
    in->paste = NULL;
    con->wheel += in->mouse.scroll[1];
    in->mouse.scroll[0] = in->mouse.scroll[1] = 0;
done:
    return;
}

/** Console was set: open or close the overlay and lay the content out again for the new look.
 *
 * @param it Iterator over the Console singleton
 */
static void box_console_on_set(
    ecs_iter_t *it)
{
    ecs_world_t *world = it->world;
    box_console_t *con = it->ctx;
    const Console *console = ecs_field(it, Console, 0);
    const Overlay *o = ecs_is_alive(world, con->overlay) ?
        ecs_get(world, con->overlay, Overlay) : NULL;
    con->relayout = true;
    if (o && o->open != console->open) {
        ecs_get_mut(world, con->overlay, Overlay)->open = console->open;
        ecs_modified(world, con->overlay, Overlay);
    }
}

/** Forget the input collected since the last update.
 *
 * @param con The console state
 */
static void box_console_reset_input(
    box_console_t *con)
{
    ecs_os_zeromem(&con->pressed);
    ecs_os_zeromem(&con->chord);
    ecs_os_zeromem(&con->shifted);
    ecs_vec_clear(&con->typed);
    con->wheel = 0;
}

/** Enable the toggle action while the world has a Surface to show the console on.
 *
 * @param world The world
 * @param con The console state
 */
static void box_console_enable(
    ecs_world_t *world,
    box_console_t *con)
{
    bool surface = ecs_query_is_true(con->surfaces);
    ActionState *state;
    if (surface == con->enabled || !ecs_is_alive(world, con->action)) {
        goto done;
    }

    state = ecs_get_mut(world, con->action, ActionState);
    if (state) {
        ecs_os_zeromem(state);
    }

    ecs_enable(world, con->action, surface);
    con->enabled = surface;
done:
    return;
}

/** Show the console in the overlay: build its content when needed and greet.
 *
 * @param world The world
 * @param con The console state
 * @param status The OverlayStatus of the console
 */
static void box_console_show(
    ecs_world_t *world,
    box_console_t *con,
    const OverlayStatus *status)
{
    box_console_ui_build(world, con, status);
    box_console_greet(world, con);
    con->view = status->view;
    con->shown = true;
    con->relayout = true;
    box_console_reset_input(con);
}

/** The overlay closed or made a new view: give the keyboard back.
 *
 * @param con The console state
 */
static void box_console_hide(
    box_console_t *con)
{
    con->view = 0;
    con->shown = false;
    box_console_reset_input(con);
    box_console_complete_close(con);
}

/** Toggle and edit the console after the actions of the frame resolved. Console.open opens and
 * closes its overlay.
 *
 * @param it Iterator of the system, which has no terms
 */
static void BoxConsoleInput(
    ecs_iter_t *it)
{
    ecs_world_t *world = it->world;
    box_console_t *con = it->ctx;
    const ActionState *toggle;
    bool toggled, escape = false;
    Console *console;
    box_console_enable(world, con);
    if (con->complete.bell > 0) {
        con->complete.bell -= it->delta_time;
        con->complete.bell = con->complete.bell > 0 ? con->complete.bell : 0;
        con->refresh = con->refresh || con->complete.bell == 0;
    }

    toggle = con->enabled && ecs_is_alive(world, con->action) ?
        ecs_get(world, con->action, ActionState) : NULL;
    toggled = toggle && toggle->pressed;
    if (con->shown && !toggled) {
        escape = box_console_edit(world, con);
    }

    box_console_reset_input(con);
    console = ecs_singleton_get_mut(world, Console);
    if (console && (toggled || (escape && console->open))) {
        console->open = !console->open;
        ecs_singleton_modified(world, Console);
    }
}

/** Follow the overlay of the console and draw the console while it is shown.
 *
 * @param it Iterator of the system, which has no terms
 */
static void BoxConsoleUpdate(
    ecs_iter_t *it)
{
    ecs_world_t *world = it->world;
    box_console_t *con = it->ctx;
    const OverlayStatus *status = ecs_get(world, con->overlay, OverlayStatus);
    const Console *console = ecs_singleton_get(world, Console);
    if (!status || !console) {
        goto done;
    }

    if (con->shown && status->view != con->view) {
        box_console_hide(con);
    }

    if (status->view && !con->shown) {
        box_console_show(world, con, status);
    }

    if (!con->shown) {
        goto done;
    }

    if (status->width != con->width || status->height != con->height) {
        con->width = status->width;
        con->height = status->height;
        con->relayout = true;
    }

    box_console_ui_sync(world, con, console);
done:
    return;
}

/** Script function box.console.run(line): run a line in the console and return its output.
 *
 * @param ctx Call context
 * @param argc Number of arguments
 * @param argv The line
 * @param result Receives the output
 */
static void box_console_run_function(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    const char *line = *(const char**)argv[0].ptr;
    (void)argc;
    *(char**)result->ptr = box_console_run(ctx->world, line ? line : "", NULL);
}

char* box_console_run(
    ecs_world_t *world,
    const char *line,
    bool *error)
{
    ecs_world_t *real = ECS_CONST_CAST(ecs_world_t*, ecs_get_world(world));
    box_console_t *con = box_console_get(real);
    char *result;
    if (!con) {
        result = ecs_os_strdup(BOX_COMMAND_ERROR "box.console is not imported");
        if (error) {
            error[0] = true;
        }

        goto done;
    }

    result = box_console_exec(real, con, line, error);
done:
    return result;
}

/** Script function box.console.type(text): type text into the input line of the console.
 *
 * @param ctx Call context
 * @param argc Number of arguments
 * @param argv The text
 * @param result Receives the input line
 */
static void box_console_type_function(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    const char *text = *(const char**)argv[0].ptr;
    (void)argc;
    *(char**)result->ptr = box_console_type(ctx->world, text ? text : "");
}

char* box_console_type(
    ecs_world_t *world,
    const char *text)
{
    ecs_world_t *real = ECS_CONST_CAST(ecs_world_t*, ecs_get_world(world));
    box_console_t *con = box_console_get(real);
    char *result = NULL;
    if (!con) {
        result = ecs_os_strdup("");
        goto done;
    }

    box_console_complete_close(con);
    box_console_insert_text(con, text, (int32_t)strlen(text));
    result = ecs_os_strdup(con->line);
done:
    return result;
}

/** Script function box.console.complete(back): complete the input line as Tab does.
 *
 * @param ctx Call context
 * @param argc Number of arguments
 * @param argv Whether to cycle backward
 * @param result Receives the input line
 */
static void box_console_complete_function(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_value_t *result)
{
    bool back = *(const bool*)argv[0].ptr;
    (void)argc;
    *(char**)result->ptr = box_console_complete(ctx->world, back);
}

char* box_console_complete(
    ecs_world_t *world,
    bool back)
{
    ecs_world_t *real = ECS_CONST_CAST(ecs_world_t*, ecs_get_world(world));
    box_console_t *con = box_console_get(real);
    char *result = NULL;
    if (!con) {
        result = ecs_os_strdup("");
        goto done;
    }

    box_console_complete_tab(real, con, back);
    result = ecs_os_strdup(con->line);
done:
    return result;
}

ecs_entity_t box_console_scope(
    ecs_world_t *world,
    box_console_t *con)
{
    if (!con->scope || !ecs_is_alive(world, con->scope)) {
        ecs_entity_t prev = ecs_set_scope(world, 0);
        con->scope = ecs_entity(world, { .name = BOX_CONSOLE_SCOPE });
        ecs_set_scope(world, prev);
    }

    return con->scope;
}

/** Free the console state when the world is deleted.
 *
 * @param world The world
 * @param ctx The console state
 */
static void box_console_free(
    ecs_world_t *world,
    void *ctx)
{
    box_console_t *con = ctx;
    (void)world;
    box_console_edit_fini(con);
    ecs_os_free(con);
}

/** Create the toggle action, bound to the grave key and disabled until there is a Surface.
 *
 * @param world The world
 * @param con The console state
 */
static void box_console_action(
    ecs_world_t *world,
    box_console_t *con)
{
    con->action = ecs_entity(world, { .name = "toggle", .parent = con->module });
    ecs_set(world, con->action, Action, {
        .description = ECS_CONST_CAST(char*, "Open and close the console") });
    ecs_set(world, con->action, Binding, { .key = KeyGrave });
    ecs_enable(world, con->action, false);
}

void BoxConsoleImport(
    ecs_world_t *world)
{
    ECS_MODULE(world, BoxConsole);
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
    ECS_IMPORT(world, BoxCommand);
    ECS_IMPORT(world, BoxUi);

    ecs_set_name_prefix(world, "Console");
    ECS_META_COMPONENT(world, ConsoleSyntax);
    ECS_META_COMPONENT(world, ConsoleOutput);
    ecs_set_name_prefix(world, NULL);
    ECS_META_COMPONENT(world, Console);
    ecs_set_hooks(world, Console, { .ctor = box_console_ctor });
    ecs_set_name_prefix(world, "Console");
    ECS_COMPONENT_DEFINE(world, ConsoleHost);
    ecs_set_name_prefix(world, NULL);
    ecs_set_hooks(world, ConsoleHost, { .ctor = flecs_default_ctor });

    box_console_t *con = ecs_os_calloc_t(box_console_t);
    con->module = ecs_id(BoxConsole);
    con->line = ecs_os_strdup("");
    ecs_vec_init_t(NULL, &con->lines, box_console_line_t, 0);
    ecs_vec_init_t(NULL, &con->history, char*, 0);
    ecs_vec_init_t(NULL, &con->ui.lines, ecs_entity_t, 0);
    ecs_vec_init_t(NULL, &con->ui.shown, int64_t, 0);
    ecs_vec_init_t(NULL, &con->typed, char, 0);
    ecs_vec_init_t(NULL, &con->spans, box_console_span_t, 0);
    ecs_vec_init_t(NULL, &con->args, box_console_arg_t, 0);
    ecs_vec_init_t(NULL, &con->complete.candidates, box_console_candidate_t, 0);
    con->complete.active = -1;
    ecs_singleton_set(world, ConsoleHost, { con });
    ecs_atfini(world, box_console_free, con);
    box_console_action(world, con);
    con->overlay = ecs_entity(world, { .name = "overlay" });
    ecs_set(world, con->overlay, Overlay, {
        .scope = ECS_CONST_CAST(char*, BOX_CONSOLE_SCOPE),
        .layout = { .direction = DirectionRow },
        .order = BOX_VIEW_ORDER_CONSOLE,
        .keep = true
    });
    ecs_singleton_add(world, Console);

    con->surfaces = ecs_query(world, {
        .entity = ecs_entity(world, { .name = "Surfaces" }),
        .terms = {{ .id = ecs_id(Surface), .inout = EcsIn }},
        .cache_kind = EcsQueryCacheAuto
    });

    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "Capture" }),
        .query.terms = {{ .id = ecs_id(Input), .inout = EcsInOut }},
        .events = { EcsOnSet },
        .callback = box_console_capture,
        .ctx = con
    });

    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "OnSet" }),
        .query.terms = {{ .id = ecs_id(Console), .inout = EcsIn }},
        .events = { EcsOnSet },
        .callback = box_console_on_set,
        .ctx = con
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "Input" }),
        .phase = EcsOnLoad,
        .run = BoxConsoleInput,
        .ctx = con,
        .immediate = true
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "Update" }),
        .phase = EcsPostLoad,
        .run = BoxConsoleUpdate,
        .ctx = con,
        .immediate = true
    });

    ecs_function(world, {
        .name = "run",
        .parent = con->module,
        .return_type = ecs_id(ecs_string_t),
        .params = {{ .name = "line", .type = ecs_id(ecs_string_t) }},
        .callback = box_console_run_function
    });

    ecs_function(world, {
        .name = "type",
        .parent = con->module,
        .return_type = ecs_id(ecs_string_t),
        .params = {{ .name = "text", .type = ecs_id(ecs_string_t) }},
        .callback = box_console_type_function
    });

    ecs_function(world, {
        .name = "complete",
        .parent = con->module,
        .return_type = ecs_id(ecs_string_t),
        .params = {{ .name = "back", .type = ecs_id(ecs_bool_t) }},
        .callback = box_console_complete_function
    });
}
