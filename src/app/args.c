/**
 * @file app/args.c
 * @brief Writes command line arguments into the App singleton.
 */

#include "app.h"
#include <float.h>
#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/** Parse a whole argument as a number.
 *
 * @param text The argument
 * @param suffix Character allowed after the number, 0 for none
 * @param out Receives the number
 * @return 0 when the argument is a finite number, nonzero when it is not
 */
static int box_app_number(
    const char *text,
    char suffix,
    double *out)
{
    char *end = NULL;
    int result = -1;
    if (!text || !text[0]) {
        goto done;
    }

    *out = strtod(text, &end);
    if (suffix && end[0] == suffix) {
        end ++;
    }

    if (end[0] || !isfinite(*out)) {
        goto done;
    }

    result = 0;
done:
    return result;
}

/** Parse a delta time written as a decimal number, or as a fraction <a>/<b> of two positive
 * finite numbers such as 1/60.
 *
 * @param text The argument
 * @param out Receives the delta time in seconds
 * @return 0 when the argument is a valid delta time, nonzero when it is not
 */
static int box_app_delta_time(
    const char *text,
    double *out)
{
    char *end = NULL;
    double a = 0, b = 0;
    int result = -1;
    if (!text || !text[0]) {
        goto done;
    }

    if (!strchr(text, '/')) {
        if (!box_app_number(text, 0, out) && *out >= 0 && *out <= FLT_MAX) {
            result = 0;
        }

        goto done;
    }

    a = strtod(text, &end);
    if (end == text || end[0] != '/' || !isfinite(a) || a <= 0) {
        goto done;
    }

    if (box_app_number(end + 1, 0, &b) || b <= 0) {
        goto done;
    }

    *out = a / b;
    if (!isfinite(*out) || *out <= 0 || *out > FLT_MAX) {
        goto done;
    }

    result = 0;
done:
    return result;
}

/** Parse a size written as <width>x<height>, both whole numbers from 1 to 8192, the largest
 * size box.surface renders.
 *
 * @param text The argument
 * @param width Receives the width
 * @param height Receives the height
 * @return 0 when the argument is a valid size, nonzero when it is not
 */
static int box_app_size(
    const char *text,
    int32_t *width,
    int32_t *height)
{
    char *end = NULL;
    long w = 0, h = 0;
    int result = -1;
    if (!text || text[0] < '0' || text[0] > '9') {
        goto done;
    }

    w = strtol(text, &end, 10);
    if (end[0] != 'x' || end[1] < '0' || end[1] > '9') {
        goto done;
    }

    h = strtol(end + 1, &end, 10);
    if (end[0] || w < 1 || h < 1 || w > 8192 || h > 8192) {
        goto done;
    }

    *width = (int32_t)w;
    *height = (int32_t)h;
    result = 0;
done:
    return result;
}

/** Parse a camera placement written as <name>[,<distance>[,<angle>]]: the entity the camera
 * looks at, its distance in world units and the degrees it is turned around it. An empty
 * distance or angle keeps the default.
 *
 * @param app The App singleton, written when the argument is valid
 * @param text The argument
 * @return 0 when the argument is a valid placement, nonzero when it is not
 */
static int box_app_camera_at_parse(
    App *app,
    const char *text)
{
    double values[2] = {0, 0};
    char *name = NULL, *field = NULL, *next = NULL;
    int32_t i;
    int result = -1;
    if (!text || !text[0] || text[0] == '-' || text[0] == ',') {
        goto done;
    }

    name = ecs_os_strdup(text);
    field = strchr(name, ',');
    for (i = 0; field && i < 2; i ++) {
        *field = '\0';
        field ++;
        next = strchr(field, ',');
        if (next) {
            *next = '\0';
        }

        if (field[0] && box_app_number(field, 0, &values[i])) {
            goto done;
        }

        if (field[0] && (fabs(values[i]) > FLT_MAX || (!i && !((float)values[i] > 0)))) {
            goto done;
        }

        if (next) {
            *next = ',';
        }

        field = next;
    }

    if (field) {
        goto done;
    }

    ecs_os_free(app->camera_at);
    app->camera_at = name;
    app->camera_at_distance = (float)values[0];
    app->camera_at_angle = (float)values[1];
    name = NULL;
    result = 0;
done:
    ecs_os_free(name);

    return result;
}

/** Parse a timeout: seconds above 0, or infinite for none.
 *
 * @param app The App singleton, written when the argument is valid
 * @param text The argument
 * @return 0 when the argument is a valid timeout, nonzero when it is not
 */
static int box_app_timeout_parse(
    App *app,
    const char *text)
{
    double v = 0;
    int result = -1;
    if (text && !strcmp(text, "infinite")) {
        app->timeout = -1;
        result = 0;
    } else if (!box_app_number(text, 0, &v) && v > 0) {
        app->timeout = v;
        result = 0;
    }

    return result;
}

/** Parse a delta time into the App singleton.
 *
 * @param app The App singleton, written when the argument is valid
 * @param text The argument
 * @return 0 when the argument is a valid delta time, nonzero when it is not
 */
static int box_app_delta_time_parse(
    App *app,
    const char *text)
{
    double v = 0;
    int result = box_app_delta_time(text, &v);
    if (!result) {
        app->delta_time = (float)v;
    }

    return result;
}

/** Parse the size of the window surface into the App singleton.
 *
 * @param app The App singleton, written when the argument is valid
 * @param text The argument
 * @return 0 when the argument is a valid size, nonzero when it is not
 */
static int box_app_surface_parse(
    App *app,
    const char *text)
{
    return box_app_size(text, &app->surface_width, &app->surface_height);
}

/** Parse a value that the app accepts and ignores.
 *
 * @param app The App singleton, not written
 * @param text The argument
 * @return 0 when there is an argument, nonzero when there is none
 */
static int box_app_ignore_parse(
    App *app,
    const char *text)
{
    (void)app;

    return text ? 0 : -1;
}

/** Parse the value of an option with a custom format into the App singleton.
 *
 * @param app The App singleton, written when the argument is valid
 * @param text The argument, NULL when there is none
 * @return 0 when the argument is valid, nonzero when it is not
 */
typedef int (*box_app_option_parse_fn)(
    App *app,
    const char *text);

/** How an option writes its member of App */
typedef enum box_app_option_kind_t {
    BoxAppOptionHelp,    /**< Prints the usage and stops the parse */
    BoxAppOptionFlag,    /**< Sets a bool member, takes no value */
    BoxAppOptionString,  /**< Copies a value that does not start with a dash to a char* */
    BoxAppOptionInt,     /**< A whole number from min to max into an int32_t */
    BoxAppOptionFloat,   /**< A number from min to max into a float */
    BoxAppOptionCustom   /**< The parse function of the option reads the value */
} box_app_option_kind_t;

/** An option of the command line */
typedef struct box_app_option_t {
    const char *name;            /**< The option without its dashes */
    const char *value;           /**< How the usage spells the value, NULL for no value */
    box_app_option_kind_t kind;  /**< How the option writes App */
    ecs_size_t offset;           /**< Offset of the member of App, for a flag, string or number */
    double min;                  /**< Smallest value of a number */
    double max;                  /**< Largest value of a number */
    bool above;                  /**< A number must be above min rather than at least min */
    char suffix;                 /**< Character allowed after a number, 0 for none */
    box_app_option_parse_fn parse; /**< Parse function of a custom option */
    const char *help;            /**< Usage text, lines after the first on their own lines */
} box_app_option_t;

/** Options of the command line, in the order the usage lists them */
static const box_app_option_t box_app_options[] = {
    { "help", NULL, BoxAppOptionHelp, 0, 0, 0, false, 0, NULL,
        "print this usage and exit" },
    { "headless", NULL, BoxAppOptionFlag, offsetof(App, headless), 0, 0, false, 0, NULL,
        "run without a window, needs --frames or --timeout" },
    { "design", NULL, BoxAppOptionFlag, offsetof(App, design), 0, 0, false, 0, NULL,
        "render the gallery of design cameras, not with --camera" },
    { "no-audio", NULL, BoxAppOptionFlag, offsetof(App, no_audio), 0, 0, false, 0, NULL,
        "open no audio output" },
    { "no-hot-reload", NULL, BoxAppOptionFlag, offsetof(App, no_hot_reload), 0, 0, false, 0,
        NULL, "disable automatic reloading of all files" },
    { "no-texture-cache", NULL, BoxAppOptionFlag, offsetof(App, no_texture_cache), 0, 0, false,
        0, NULL, "evaluate every texture graph, don't read or write the image\n"
        "files next to the scripts" },
    { "no-shader-cache", NULL, BoxAppOptionFlag, offsetof(App, no_shader_cache), 0, 0, false,
        0, NULL, "compile every shader from scratch, without the shader caches\n"
        "of the OS, driver or browser" },
    { "clear-shader-cache", NULL, BoxAppOptionFlag, offsetof(App, clear_shader_cache), 0, 0,
        false, 0, NULL, "remove the shader cache of the OS before the first shader\n"
        "compiles, macOS only (the Metal shader cache)" },
    { "unguarded", NULL, BoxAppOptionFlag, offsetof(App, unguarded), 0, 0, false, 0, NULL,
        "start a headless run even when the machine is oversubscribed" },
    { "async-loads", NULL, BoxAppOptionFlag, offsetof(App, async_loads), 0, 0, false, 0, NULL,
        "headless frames don't wait for texture, text and other loads" },
    { "edit", NULL, BoxAppOptionFlag, offsetof(App, edit), 0, 0, false, 0, NULL,
        "start with the editor open, as the edit command opens it" },
    { "fail-on-error", NULL, BoxAppOptionFlag, offsetof(App, fail_on_error), 0, 0, false, 0,
        NULL, "exit with 1 when an error was logged during the run" },
    { "benchmark", NULL, BoxAppOptionFlag, offsetof(App, benchmark), 0, 0, false, 0, NULL,
        "time 600 frames at 3840x2160 once the scene settled, without\n"
        "vsync or frame pacing, print the result and exit" },
    { "frames", "<n>", BoxAppOptionInt, offsetof(App, frames), 1, INT32_MAX, false, 0, NULL,
        "stop after n frames, n >= 1" },
    { "timeout", "<s|infinite>", BoxAppOptionCustom, 0, 0, 0, false, 0, box_app_timeout_parse,
        "stop after s seconds (s > 0), or never with infinite" },
    { "cpu-budget", "<pct>", BoxAppOptionFloat, offsetof(App, cpu_budget), 0, HUGE_VAL, true,
        '%', NULL, "percent of one core a headless run may use, such as 50 or 50%,\n"
        "default 100" },
    { "fps", "<n>", BoxAppOptionFloat, offsetof(App, fps), 0, HUGE_VAL, false, 0, NULL,
        "target frames per second, 0 for no cap (default: the scene's)" },
    { "delta-time", "<s>", BoxAppOptionCustom, 0, 0, 0, false, 0, box_app_delta_time_parse,
        "seconds every frame advances, such as 0.016 or 1/60,\n0 to measure the delta" },
    { "enable-rest", NULL, BoxAppOptionFlag, offsetof(App, enable_rest), 0, 0, false, 0, NULL,
        "serve the REST API, which includes the command endpoints" },
    { "enable-stats", NULL, BoxAppOptionFlag, offsetof(App, enable_stats), 0, 0, false, 0,
        NULL, "collect flecs statistics" },
    { "port", "<n>", BoxAppOptionInt, offsetof(App, port), 0, 65535, false, 0, NULL,
        "port of the REST API, default 27750" },
    { "surface", "<w>x<h>", BoxAppOptionCustom, 0, 0, 0, false, 0, box_app_surface_parse,
        "size of the window surface, 1 to 8192 each, such as 1280x720" },
    { "camera", "<name>", BoxAppOptionString, offsetof(App, camera), 0, 0, false, 0, NULL,
        "camera the surface shows" },
    { "camera-at", "<name>[,<distance>[,<angle>]]", BoxAppOptionCustom, 0, 0, 0, false, 0,
        box_app_camera_at_parse,
        "start with the camera looking at an entity, distance in world\n"
        "units (default: fits the entity), angle in degrees around it\n"
        "(default 0), such as town.church,40,90, not with --design" },
    { "out", "<file>", BoxAppOptionString, offsetof(App, out), 0, 0, false, 0, NULL,
        "image file the surface is written to, such as /tmp/frame.png" },
    { "shaders", "<file>", BoxAppOptionString, offsetof(App, shaders), 0, 0, false, 0, NULL,
        "write the preprocessed shaders to file and exit without running,\n"
        "for tools/wgsl_check.mjs" },
    { "gpu", "<value>", BoxAppOptionCustom, 0, 0, 0, false, 0, box_app_ignore_parse,
        "accepted and ignored by the app" }
};

/** Number of options of the command line */
#define BOX_APP_OPTION_COUNT \
    ((int32_t)(sizeof(box_app_options) / sizeof(box_app_options[0])))

/** Column of the usage at which the text of an option starts */
#define BOX_APP_USAGE_COLUMN (25)

/** Find an option of the command line.
 *
 * @param arg The argument, such as --frames or -h
 * @return The option, NULL when the argument is not one
 */
static const box_app_option_t* box_app_option_find(
    const char *arg)
{
    const box_app_option_t *result = NULL;
    const char *name = !strcmp(arg, "-h") ? "help" : (arg[1] == '-' ? &arg[2] : NULL);
    for (int32_t i = 0; name && i < BOX_APP_OPTION_COUNT; i ++) {
        if (!strcmp(box_app_options[i].name, name)) {
            result = &box_app_options[i];
            break;
        }
    }

    return result;
}

/** Parse the value of one option into the App singleton.
 *
 * @param app The App singleton
 * @param option The option
 * @param value The argument after the option, NULL when there is none
 * @return 0 when the value is valid, nonzero when it is not
 */
static int box_app_option(
    App *app,
    const box_app_option_t *option,
    const char *value)
{
    void *member = ECS_OFFSET(app, option->offset);
    double v = 0;
    int result = -1;
    bool number = (option->kind == BoxAppOptionInt || option->kind == BoxAppOptionFloat) &&
        !box_app_number(value, option->suffix, &v) && v <= option->max &&
        (option->above ? v > option->min : v >= option->min);
    if (option->kind == BoxAppOptionString) {
        if (value && value[0] && value[0] != '-') {
            ecs_os_free(*(char**)member);
            *(char**)member = ecs_os_strdup(value);
            result = 0;
        }
    } else if (option->kind == BoxAppOptionInt) {
        if (number && v == floor(v)) {
            *(int32_t*)member = (int32_t)v;
            result = 0;
        }
    } else if (option->kind == BoxAppOptionFloat) {
        if (number) {
            *(float*)member = (float)v;
            result = 0;
        }
    } else if (option->kind == BoxAppOptionCustom) {
        result = option->parse(app, value);
    }

    if (result) {
        ecs_err("invalid value '%s' for --%s", value ? value : "", option->name);
    }

    return result;
}

/** Print the usage of the command line to stdout.
 *
 * @param program The executable, argv[0], NULL for boxrun
 */
static void box_app_usage(
    const char *program)
{
    const char *name = program && program[0] ? program : "boxrun";
    const char *slash = strrchr(name, '/');
    ecs_strbuf_t buf = ECS_STRBUF_INIT;
    name = slash && slash[1] ? slash + 1 : name;
    ecs_strbuf_append(&buf, "usage: %s [options] [scene.flecs]\n\noptions:\n", name);
    for (int32_t i = 0; i < BOX_APP_OPTION_COUNT; i ++) {
        const box_app_option_t *option = &box_app_options[i];
        const char *help = option->help;
        int32_t width = ecs_os_strlen(option->name) + 4 + (option->kind == BoxAppOptionHelp
            ? 4 : 0) + (option->value ? ecs_os_strlen(option->value) + 1 : 0);
        ecs_strbuf_append(&buf, "  %s--%s%s%s", option->kind == BoxAppOptionHelp ? "-h, " : "",
            option->name, option->value ? " " : "", option->value ? option->value : "");
        if (width >= BOX_APP_USAGE_COLUMN) {
            ecs_strbuf_appendch(&buf, '\n');
            width = 0;
        }

        while (help) {
            const char *end = strchr(help, '\n');
            int32_t len = end ? (int32_t)(end - help) : ecs_os_strlen(help);
            ecs_strbuf_append(&buf, "%*s%.*s\n", BOX_APP_USAGE_COLUMN - width, "", len, help);
            help = end ? end + 1 : NULL;
            width = 0;
        }
    }

    char *str = ecs_strbuf_get(&buf);
    printf("%s", str);
    fflush(stdout);
    ecs_os_free(str);
}

int box_app_parse(
    ecs_world_t *world,
    int argc,
    char *argv[])
{
    App *app = ecs_singleton_get_mut(world, App);
    int result = 0, i;
    bool scene = false;
    if (!app) {
        ecs_err("box.app is not imported");
        result = -1;
        goto done;
    }

    for (i = 1; i < argc && !result; i ++) {
        const char *arg = argv[i];
        if (arg[0] != '-') {
            if (scene) {
                ecs_err("more than one scene: '%s'", arg);
                result = -1;
            } else {
                ecs_os_free(app->scene);
                app->scene = ecs_os_strdup(arg);
                scene = true;
            }
        } else {
            const box_app_option_t *option = box_app_option_find(arg);
            if (!option) {
                ecs_err("unknown option '%s', see --help", arg);
                result = -1;
            } else if (option->kind == BoxAppOptionHelp) {
                app->help = true;
                box_app_usage(argv[0]);
                break;
            } else if (option->kind == BoxAppOptionFlag) {
                *(bool*)ECS_OFFSET(app, option->offset) = true;
            } else {
                result = box_app_option(app, option, i + 1 < argc ? argv[i + 1] : NULL);
                i ++;
            }
        }
    }

    if (!result && !app->help && app->design && app->camera) {
        ecs_err("--design and --camera cannot be combined");
        result = -1;
    }

    if (!result && !app->help && app->design && app->camera_at) {
        ecs_err("--design and --camera-at cannot be combined");
        result = -1;
    }

    if (!result && !app->help && app->benchmark && app->frames > 0) {
        ecs_err("--benchmark and --frames cannot be combined, a benchmark measures %d frames",
            BOX_APP_BENCHMARK_FRAMES);
        result = -1;
    }

    if (!result && !app->help && app->benchmark && app->surface_width > 0) {
        ecs_err("--benchmark and --surface cannot be combined, a benchmark renders at %dx%d",
            BOX_APP_BENCHMARK_WIDTH, BOX_APP_BENCHMARK_HEIGHT);
        result = -1;
    }

    ecs_singleton_modified(world, App);
done:
    return result;
}
