/**
 * @file Shader.c
 * @brief Tests for shader modules on the GPU.
 */

#include <box.h>
#include <bake_test.h>
#include <stdio.h>
#include <string.h>
#include "render.h"

void Shader_gpu_compiles_engine_shader(void)
{
    // renderer/shader
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Surface, {.width = 32, .height = 32, .resolution_scale = 2});
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    box_render_sync(world);

    ecs_entity_t blit = ecs_lookup(world, "box.shader.builtin.blit");
    test_bool(ecs_get(world, blit, ShaderStatus)->ok, true);

    ecs_fini(world);
}

void Shader_gpu_compiles_component(void)
{
    // renderer/shader
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_singleton_set(world, FileWatch, {.interval = 0});
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    char *path = flecs_asprintf("%s/main.wgsl", ecs_singleton_get(world, AppStatus)->tmp_dir);
    FILE *f = fopen(path, "w");
    fputs("#ifdef RED\nconst R = 1.0;\n#else\nconst R = 0.0;\n#endif\n"
        "@fragment fn fs() -> @location(0) vec4f { return vec4f(R, 0.0, 0.0, 1.0); }\n", f);
    fclose(f);

    ecs_entity_t s1 = ecs_new(world);
    ecs_set(world, s1, Shader, {.path = path, .defines = "RED"});
    ecs_entity_t s2 = ecs_new(world);
    ecs_set(world, s2, Shader, {.path = path});
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Surface, {.width = 16, .height = 16, .resolution_scale = 1});
    ecs_progress(world, 0);
    box_render_sync(world);
    ecs_progress(world, 0);

    const ShaderStatus *st1 = ecs_get(world, s1, ShaderStatus);
    const ShaderStatus *st2 = ecs_get(world, s2, ShaderStatus);
    test_bool(st1->ok, true);
    test_assert(st1->error == NULL);
    test_bool(st2->ok, true);
    test_assert(st2->error == NULL);

    ecs_os_free(path);
    ecs_fini(world);
}

void Shader_gpu_recompiles_on_change(void)
{
    // renderer/shader
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_singleton_set(world, FileWatch, {.interval = 0});
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    char *path = flecs_asprintf("%s/main.wgsl", ecs_singleton_get(world, AppStatus)->tmp_dir);
    FILE *f = fopen(path, "w");
    fputs("const A = 1.0;\n", f);
    fclose(f);

    ecs_entity_t s = ecs_new(world);
    ecs_set(world, s, Shader, {.path = path});
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Surface, {.width = 16, .height = 16, .resolution_scale = 1});
    ecs_progress(world, 0);
    box_render_sync(world);

    f = fopen(path, "w");
    fputs("const A = 2.0;\nconst B = 3.0;\n", f);
    fclose(f);
    ecs_progress(world, 0);
    box_render_sync(world);

    ecs_progress(world, 0);
    const ShaderStatus *st = ecs_get(world, s, ShaderStatus);
    test_int(st->revision, 2);
    test_bool(st->ok, true);
    test_assert(st->error == NULL);

    ecs_os_free(path);
    ecs_fini(world);
}

void Shader_gpu_error_in_status(void)
{
    // renderer/shader_errors
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_singleton_set(world, FileWatch, {.interval = 0});
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    const char *tmp = ecs_singleton_get(world, AppStatus)->tmp_dir;
    const char *files[][2] = {
        {"bad.wgsl", "fn broken( -> {\n"},
        {"invalid.wgsl", "#define X 1\nconst A = 1.0;\nfn f() -> f32 { return undefined_name; }\n"},
        {"inc_lines.wgsl",
            "#pragma once\nconst B = 1.0;\n\nfn g() -> f32 { return undefined_name; }\n"},
        {"main_lines.wgsl", "const A = 1.0;\n#include \"inc_lines.wgsl\"\nconst C = 1.0;\n"},
        {"dropped_lines.wgsl", "#define X 1\n#ifdef X\n#define Y 2\n#endif\n#ifndef X\n"
            "const Z = 1.0;\n#endif\nconst A = 1.0;\n"
            "fn f() -> f32 { return undefined_name; }\n"}
    };
    const char *shaders[][2] = {
        {"bad.wgsl", "bad.wgsl:1: "},
        {"invalid.wgsl", "invalid.wgsl:3: "},
        {"main_lines.wgsl", "inc_lines.wgsl:4: "},
        {"dropped_lines.wgsl", "dropped_lines.wgsl:9: "}
    };
    ecs_entity_t s[4];
    int32_t i;
    for (i = 0; i < 5; i ++) {
        char *path = flecs_asprintf("%s/%s", tmp, files[i][0]);
        FILE *f = fopen(path, "w");
        fputs(files[i][1], f);
        fclose(f);
        ecs_os_free(path);
    }

    for (i = 0; i < 4; i ++) {
        char *path = flecs_asprintf("%s/%s", tmp, shaders[i][0]);
        s[i] = ecs_new(world);
        ecs_set(world, s[i], Shader, {.path = path});
        ecs_os_free(path);
    }

    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Surface, {.width = 16, .height = 16, .resolution_scale = 1});
    ecs_log_set_level(-4);
    ecs_progress(world, 0);
    box_render_sync(world);
    ecs_log_set_level(-1);
    ecs_progress(world, 0);
    box_render_sync(world);

    for (i = 0; i < 4; i ++) {
        const ShaderStatus *st = ecs_get(world, s[i], ShaderStatus);
        test_assert(st != NULL);
        test_bool(st->ok, false);
        test_assert(st->error != NULL);
        test_assert(strstr(st->error, shaders[i][1]) != NULL);
        test_int(st->revision, 1);
        if (i) {
            test_assert(strstr(st->error, "undefined_name") != NULL);
        }
    }

    ecs_entity_t blit = ecs_lookup(world, "box.shader.builtin.blit");
    test_bool(ecs_get(world, blit, ShaderStatus)->ok, true);

    char *path = flecs_asprintf("%s/invalid.wgsl", tmp);
    FILE *f = fopen(path, "w");
    fputs("const A = 2.0;\n", f);
    fclose(f);
    ecs_progress(world, 0);
    box_render_sync(world);
    ecs_progress(world, 0);

    const ShaderStatus *st = ecs_get(world, s[1], ShaderStatus);
    test_bool(st->ok, true);
    test_assert(st->error == NULL);
    test_int(st->revision, 2);

    ecs_os_free(path);
    ecs_fini(world);
}

