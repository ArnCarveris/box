/**
 * @file Args.c
 * @brief Tests for parsing the command line into the App singleton.
 */

#include <box.h>
#include <bake_test.h>
#include "render.h"
#include <box_render_null.h>
#include "../../../../src/posix.h"

void Args_defaults(void) {
    // engine_core/app
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    char *argv[] = {"boxrun"};
    test_int(box_app_parse(world, 1, argv), 0);

    const App *app = ecs_singleton_get(world, App);
    test_assert(app != NULL);
    test_bool(app->headless, false);
    test_bool(app->unguarded, false);
    test_int(app->frames, 0);
    test_flt(app->timeout, 0);
    test_flt(app->cpu_budget, 100);
    test_flt(app->fps, 0);
    test_flt(app->delta_time, 0);
    test_int(app->port, 27750);
    test_assert(app->scene == NULL);

    ecs_fini(world);
}

void Args_accepted(void) {
    // engine_core/app
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    const App defaults = *ecs_singleton_get(world, App);
    const struct {
        const char *args[12];
        size_t offset;
        char kind;
        double value;
        const char *str;
    } rows[] = {
        {{"--headless"}, offsetof(App, headless), 'b', 1},
        {{"--no-audio"}, offsetof(App, no_audio), 'b', 1},
        {{"--no-audio"}, offsetof(App, headless), 'b', 0},
        {{"--headless", "--unguarded"}, offsetof(App, unguarded), 'b', 1},
        {{"--headless", "--async-loads"}, offsetof(App, async_loads), 'b', 1},
        {{"--headless", "--benchmark"}, offsetof(App, benchmark), 'b', 1},
        {{"--headless", "--benchmark"}, offsetof(App, frames), 'i', 0},
        {{"--headless", "--fail-on-error"}, offsetof(App, fail_on_error), 'b', 1},
        {{"--frames", "10"}, offsetof(App, frames), 'i', 10},
        {{"--frames", "10"}, offsetof(App, headless), 'b', 0},
        {{"--timeout", "2.5"}, offsetof(App, timeout), 'd', 2.5},
        {{"--timeout", "infinite"}, offsetof(App, timeout), 'd', -1},
        {{"--cpu-budget", "25"}, offsetof(App, cpu_budget), 'f', 25},
        {{"--cpu-budget", "150%"}, offsetof(App, cpu_budget), 'f', 150},
        {{"--fps", "120"}, offsetof(App, fps), 'f', 120},
        {{"--port", "0"}, offsetof(App, port), 'i', 0},
        {{"scenes/scene.flecs"}, offsetof(App, scene), 's', 0, "scenes/scene.flecs"},
        {{"--surface", "800x600"}, offsetof(App, surface_width), 'i', 800},
        {{"--surface", "800x600"}, offsetof(App, surface_height), 'i', 600},
        {{"--help"}, offsetof(App, help), 'b', 1},
        {{"--help"}, offsetof(App, scene), 's', 0, NULL},
        {{"-h"}, offsetof(App, help), 'b', 1},
        {{"--headless", "--frames", "5", "--design", "--camera", "main", "scene.flecs",
            "--help", "--fast", "--frames", "abc"}, offsetof(App, frames), 'i', 5},
        {{"--headless", "--frames", "5"}, offsetof(App, help), 'b', 0},
        {{"--fps", "30", "--benchmark"}, offsetof(App, fps), 'f', 30}
    };
    int32_t i, count = (int32_t)(sizeof(rows) / sizeof(rows[0]));
    for (i = 0; i < count; i ++) {
        char *argv[13] = {"boxrun"};
        int argc = 1;
        while (argc < 13 && rows[i].args[argc - 1]) {
            argv[argc] = ECS_CONST_CAST(char*, rows[i].args[argc - 1]);
            argc ++;
        }

        ecs_singleton_set_ptr(world, App, &defaults);
        test_int(box_app_parse(world, argc, argv), 0);
        const void *field = ECS_OFFSET(ecs_singleton_get(world, App), rows[i].offset);
        if (rows[i].kind == 'b') {
            test_bool(*(const bool*)field, rows[i].value != 0);
        } else if (rows[i].kind == 'i') {
            test_int(*(const int32_t*)field, (int32_t)rows[i].value);
        } else if (rows[i].kind == 'f') {
            test_flt(*(const float*)field, (float)rows[i].value);
        } else if (rows[i].kind == 'd') {
            test_flt(*(const double*)field, rows[i].value);
        } else {
            test_str(*(char* const*)field, rows[i].str);
        }
    }

    test_bool(ecs_singleton_get(world, App)->benchmark, true);
    test_flt(box_app_fps(world), 0);

    ecs_fini(world);
}

void Args_rejected(void) {
    // engine_core/app
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_log_set_level(-4);
    const App defaults = *ecs_singleton_get(world, App);
    const char *rows[][4] = {
        {"--benchmark", "--frames", "10"},
        {"--benchmark", "--surface", "1280x720"},
        {"--fast"},
        {"--hel"},
        {"--frames"},
        {"--frames", "ten"},
        {"--frames", "0"},
        {"--frames", "1.5"},
        {"--timeout", "forever"},
        {"--timeout", "0"},
        {"--cpu-budget", "0"},
        {"--cpu-budget", "half"},
        {"--port", "70000"},
        {"a.flecs", "b.flecs"}
    };
    int32_t i, count = (int32_t)(sizeof(rows) / sizeof(rows[0]));
    for (i = 0; i < count; i ++) {
        char *argv[5] = {"boxrun"};
        int argc = 1;
        while (argc < 5 && rows[i][argc - 1]) {
            argv[argc] = ECS_CONST_CAST(char*, rows[i][argc - 1]);
            argc ++;
        }

        ecs_singleton_set_ptr(world, App, &defaults);
        test_assert(box_app_parse(world, argc, argv) != 0);
        test_bool(ecs_singleton_get(world, App)->help, false);
    }

    ecs_fini(world);
}

void Args_delta_time_fraction(void) {
    // engine_core/app
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    char *argv[] = {"boxrun", "--delta-time", "1/60"};
    test_int(box_app_parse(world, 3, argv), 0);
    test_flt(ecs_singleton_get(world, App)->delta_time, 1.0f / 60.0f);

    char *argv_decimal[] = {"boxrun", "--delta-time", "0.5"};
    test_int(box_app_parse(world, 3, argv_decimal), 0);
    test_flt(ecs_singleton_get(world, App)->delta_time, 0.5f);

    char *argv_long[] = {"boxrun", "--delta-time", "0.016666667"};
    test_int(box_app_parse(world, 3, argv_long), 0);
    test_flt(ecs_singleton_get(world, App)->delta_time, 1.0f / 60.0f);

    char *argv_zero[] = {"boxrun", "--delta-time", "0"};
    test_int(box_app_parse(world, 3, argv_zero), 0);
    test_flt(ecs_singleton_get(world, App)->delta_time, 0);

    ecs_fini(world);
}

void Args_invalid_delta_time(void) {
    // engine_core/app
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_log_set_level(-4);

    const char *values[] = {"1/0", "-1/60", "1/", "abc", "-0.01", "fast", "0.01s", "inf",
        "nan", "1e300"};
    int32_t i;
    for (i = 0; i < (int32_t)(sizeof(values) / sizeof(values[0])); i ++) {
        char *argv[] = {"boxrun", "--delta-time", ECS_CONST_CAST(char*, values[i])};
        test_assert(box_app_parse(world, 3, argv) != 0);
    }

    char *argv_missing[] = {"boxrun", "--delta-time"};
    test_assert(box_app_parse(world, 2, argv_missing) != 0);
    test_flt(ecs_singleton_get(world, App)->delta_time, 0);

    ecs_fini(world);
}

void Args_all_options(void) {
    // engine_core/app
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    char *argv[] = {"boxrun", "--headless", "--frames", "5", "--timeout", "30",
        "--cpu-budget", "50", "--fps", "30", "--delta-time", "0.025", "--port", "8000",
        "scene.flecs"};
    test_int(box_app_parse(world, 15, argv), 0);

    const App *app = ecs_singleton_get(world, App);
    test_bool(app->headless, true);
    test_int(app->frames, 5);
    test_flt(app->timeout, 30);
    test_flt(app->cpu_budget, 50);
    test_flt(app->fps, 30);
    test_flt(app->delta_time, 0.025f);
    test_int(app->port, 8000);
    test_str(app->scene, "scene.flecs");

    ecs_fini(world);
}

void Args_invalid_surface(void) {
    // test_fixes/surface_option
    const char *values[] = {"800", "800x", "x600", "0x600", "800x0", "-800x600", "800x-600",
        "800x600x2", "800X600", " 800x600", "8193x600", "600x8193", "abc", ""};
    int32_t i;
    ecs_log_set_level(-4);
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    for (i = 0; i < (int32_t)(sizeof(values) / sizeof(values[0])); i ++) {
        char *argv[] = {"boxrun", "--surface", ECS_CONST_CAST(char*, values[i])};
        test_assert(box_app_parse(world, 3, argv) != 0);

        const App *app = ecs_singleton_get(world, App);
        test_int(app->surface_width, 0);
        test_int(app->surface_height, 0);
    }

    ecs_fini(world);
}

void Args_surface_created_when_none(void) {
    // test_fixes/surface_option
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);

    char *argv[] = {"boxrun", "--headless", "--frames", "3", "--surface", "320x200"};
    test_int(box_app_parse(world, 6, argv), 0);
    App *app = ecs_singleton_get_mut(world, App);
    app->unguarded = true;
    app->unpaced = true;
    test_int(box_app_run(world), 0);

    test_int(ecs_count(world, Surface), 1);
    ecs_iter_t it = ecs_each(world, Surface);
    test_bool(ecs_each_next(&it), true);
    const Surface *s = ecs_field(&it, Surface, 0);
    test_int(s[0].width, 320);
    test_int(s[0].height, 200);
    test_flt(s[0].resolution_scale, 1);
    test_flt(s[0].pixel_ratio, 1);
    ecs_iter_fini(&it);

    ecs_fini(world);
    box_render_null_free(null);
}

void Args_surface_not_created_when_present(void) {
    // test_fixes/surface_option
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);

    ecs_entity_t own = ecs_entity(world, { .name = "own" });
    Surface *own_s = ecs_ensure(world, own, Surface);
    own_s->width = 64;
    own_s->height = 48;
    ecs_modified(world, own, Surface);

    char *argv[] = {"boxrun", "--headless", "--frames", "3", "--surface", "320x200"};
    test_int(box_app_parse(world, 6, argv), 0);
    App *app = ecs_singleton_get_mut(world, App);
    app->unguarded = true;
    app->unpaced = true;
    test_int(box_app_run(world), 0);

    test_int(ecs_count(world, Surface), 1);
    const Surface *s = ecs_get(world, own, Surface);
    test_int(s->width, 320);
    test_int(s->height, 200);

    ecs_fini(world);
    box_render_null_free(null);
}

void Args_surface_created_next_to_texture_surface(void) {
    // test_fixes/surface_option
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);

    ecs_entity_t tex = ecs_entity(world, { .name = "screen_texture" });
    ecs_entity_t screen = ecs_entity(world, { .name = "screen" });
    Surface *screen_s = ecs_ensure(world, screen, Surface);
    screen_s->width = 64;
    screen_s->height = 48;
    screen_s->texture = tex;
    ecs_modified(world, screen, Surface);

    char *argv[] = {"boxrun", "--headless", "--frames", "3", "--surface", "320x200"};
    test_int(box_app_parse(world, 6, argv), 0);
    App *app = ecs_singleton_get_mut(world, App);
    app->unguarded = true;
    app->unpaced = true;
    test_int(box_app_run(world), 0);

    test_int(ecs_count(world, Surface), 2);
    int32_t windows = 0, i;
    ecs_iter_t it = ecs_each(world, Surface);
    while (ecs_each_next(&it)) {
        const Surface *s = ecs_field(&it, Surface, 0);
        for (i = 0; i < it.count; i ++) {
            if (!s[i].texture) {
                windows ++;
                test_int(s[i].width, 320);
                test_int(s[i].height, 200);
            }
        }
    }

    test_int(windows, 1);
    test_int(ecs_get(world, screen, Surface)->width, 64);

    ecs_fini(world);
    box_render_null_free(null);
}

void Args_surface_first_frame(void) {
    // test_fixes/surface_option
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);

    char *argv[] = {"boxrun", "--headless", "--frames", "1", "--surface", "320x200"};
    test_int(box_app_parse(world, 6, argv), 0);
    App *app = ecs_singleton_get_mut(world, App);
    app->unguarded = true;
    app->unpaced = true;
    test_int(box_app_run(world), 0);

    test_int(ecs_count(world, Surface), 1);
    ecs_iter_t it = ecs_each(world, Surface);
    test_bool(ecs_each_next(&it), true);
    ecs_entity_t e = it.entities[0];
    ecs_iter_fini(&it);

    const SurfaceStatus *status = ecs_get(world, e, SurfaceStatus);
    test_assert(status != NULL);
    test_int(status->point_width, 320);
    test_int(status->point_height, 200);

    ecs_fini(world);
    box_render_null_free(null);
}

void Args_out(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    char *argv[] = {"boxrun", "--out", "model.png"};
    test_int(box_app_parse(world, 3, argv), 0);
    test_str(ecs_singleton_get(world, App)->out, "model.png");
    ecs_entity_t copy = ecs_new(world);
    ecs_set_ptr(world, copy, App, ecs_singleton_get(world, App));
    test_assert(ecs_get(world, copy, App)->out != ecs_singleton_get(world, App)->out);
    test_str(ecs_get(world, copy, App)->out, "model.png");
    char *repeat[] = {"boxrun", "--out", "other"};
    test_int(box_app_parse(world, 3, repeat), 0);
    test_str(ecs_singleton_get(world, App)->out, "other");
    test_str(ecs_get(world, copy, App)->out, "model.png");
    ecs_fini(world);
}

void Args_invalid_out(void) {
    char *args[][3] = {
        {"boxrun", "--out"},
        {"boxrun", "--out", ""},
        {"boxrun", "--out", "--design"}
    };
    ecs_log_set_level(-4);
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    for (int i = 0; i < 3; i ++) {
        test_assert(box_app_parse(world, i ? 3 : 2, args[i]) != 0);
        test_assert(ecs_singleton_get(world, App)->out == NULL);
    }

    ecs_fini(world);
}

void Args_out_capture(void) {
    for (int i = 0; i < 3; i ++) {
        ecs_world_t *world = ecs_init();
        ECS_IMPORT(world, Box);
        box_render_null_t *null = box_render_null_new();
        box_render_backend_t backend = box_render_null_backend(null);
        box_render_set_backend(world, &backend);
        if (i) {
            ecs_entity_t surface = ecs_new(world);
            ecs_set(world, surface, Surface, {
                .width = 64, .height = 48, .resolution_scale = 1, .write_to_file = "old.png"
            });
        }
        char *argv[] = {"boxrun", "--headless", "--frames", "1", "--port", "0",
            "--out", i == 2 ? "/tmp/box-out-test.png" : "model"};
        test_int(box_app_parse(world, 8, argv), 0);
        App *app = ecs_singleton_get_mut(world, App);
        app->unguarded = true;
        app->unpaced = true;
        test_int(box_app_run(world), 0);
        test_int(ecs_count(world, Surface), 1);
        ecs_iter_t it = ecs_each(world, Surface);
        test_assert(ecs_each_next(&it));
        const Surface *surface = ecs_field(&it, Surface, 0);
        test_assert(BOX_POSIX_ABSOLUTE(surface->write_to_file));
        if (i == 2) {
            test_str(surface->write_to_file, "/tmp/box-out-test.png");
        } else {
            size_t length = strlen(surface->write_to_file);
            test_str(surface->write_to_file + length - 10, "/model.png");
        }
        ecs_iter_fini(&it);
        ecs_fini(world);
        box_render_null_free(null);
    }
}

static void surface_scene_run(
    const char *size,
    int32_t width,
    int32_t height)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);

    char *argv[] = {"boxrun", "--headless", "--frames", "1",
        "test/assets/app/surface_window.flecs", "--surface", ECS_CONST_CAST(char*, size)};
    int argc = size ? 7 : 5;

    test_int(box_app_parse(world, argc, argv), 0);
    App *app = ecs_singleton_get_mut(world, App);
    app->unguarded = true;
    app->unpaced = true;
    test_int(box_app_run(world), 0);

    ecs_entity_t window = ecs_lookup(world, "window");
    test_assert(window != 0);
    test_int(ecs_count(world, Surface), 1);
    const Surface *s = ecs_get(world, window, Surface);
    test_assert(s != NULL);
    test_int(s->width, width);
    test_int(s->height, height);

    /* A later write of the Surface, as a reload does, keeps the size of the command line */
    ecs_set(world, window, Surface, {.width = 800, .height = 600, .resolution_scale = 1});
    ecs_progress(world, 0);
    s = ecs_get(world, window, Surface);
    test_int(s->width, size ? width : 800);
    test_int(s->height, size ? height : 600);

    ecs_fini(world);
    box_render_null_free(null);
}

void Args_surface_overrides_scene_window(void) {
    // test_fixes/surface_arg_override
    surface_scene_run("1280x720", 1280, 720);
}

void Args_surface_scene_window_without_option(void) {
    // test_fixes/surface_arg_override
    surface_scene_run(NULL, 640, 360);
}
