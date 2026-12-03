/**
 * @file Shader.c
 * @brief Tests for the WGSL preprocessor and the Shader component on the null backend.
 */

#include <box.h>
#include <bake_test.h>
#include <stdio.h>
#include <string.h>
#include "render.h"
#include <box_render_null.h>
#include "preprocess.h"

/** Read a file from a NULL terminated list of path and contents pairs.
 *
 * @param ctx The list
 * @param path The file
 * @return A copy of the contents, NULL when the list has no such file
 */
static char* test_read(
    void *ctx,
    const char *path)
{
    const char **files = ctx;
    char *result = NULL;
    int i;
    for (i = 0; files[i] && !result; i += 2) {
        if (!strcmp(files[i], path)) {
            result = ecs_os_strdup(files[i + 1]);
        }
    }

    return result;
}

void Shader_plain_source(void)
{
    // renderer/shader
    ecs_os_init();
    const char *files[] = {"main.wgsl", "fn a() {}\nfn b() {}", NULL};
    box_shader_output_t out;
    test_int(box_shader_preprocess(&(box_shader_desc_t){
        .path = "main.wgsl", .read = test_read, .ctx = files}, &out), 0);
    test_str(out.code, "fn a() {}\nfn b() {}\n");
    test_assert(out.error == NULL);
    box_shader_output_fini(&out);
    ecs_os_fini();
}

void Shader_include_relative(void)
{
    // renderer/shader
    ecs_os_init();
    const char *files[] = {
        "shaders/main.wgsl", "a\n#include \"common.wgsl\"\nc\n",
        "shaders/common.wgsl", "b\n",
        NULL};
    box_shader_output_t out;
    test_int(box_shader_preprocess(&(box_shader_desc_t){
        .path = "shaders/main.wgsl", .read = test_read, .ctx = files}, &out), 0);
    test_str(out.code, "a\nb\nc\n");
    box_shader_output_fini(&out);
    ecs_os_fini();
}

void Shader_include_nested(void)
{
    // renderer/shader
    ecs_os_init();
    const char *files[] = {
        "s/main.wgsl", "#include \"lib/a.wgsl\"\nmain\n",
        "s/lib/a.wgsl", "#include \"b.wgsl\"\na\n",
        "s/lib/b.wgsl", "b\n",
        NULL};
    box_shader_output_t out;
    test_int(box_shader_preprocess(&(box_shader_desc_t){
        .path = "s/main.wgsl", .read = test_read, .ctx = files}, &out), 0);
    test_str(out.code, "b\na\nmain\n");
    box_shader_output_fini(&out);
    ecs_os_fini();
}

void Shader_include_search_path(void)
{
    // renderer/shader
    ecs_os_init();
    const char *files[] = {
        "app/main.wgsl", "#include \"etc/lib.wgsl\"\nmain\n",
        "etc/lib.wgsl", "lib\n",
        NULL};
    box_shader_output_t out;
    test_int(box_shader_preprocess(&(box_shader_desc_t){
        .path = "app/main.wgsl", .read = test_read, .ctx = files}, &out), 0);
    test_str(out.code, "lib\nmain\n");
    box_shader_output_fini(&out);
    ecs_os_fini();
}

void Shader_include_once(void)
{
    // renderer/shader
    ecs_os_init();
    const char *files[] = {
        "main.wgsl", "#include \"a.wgsl\"\n#include \"a.wgsl\"\nmain\n",
        "a.wgsl", "#pragma once\na\n",
        NULL};
    box_shader_output_t out;
    test_int(box_shader_preprocess(&(box_shader_desc_t){
        .path = "main.wgsl", .read = test_read, .ctx = files}, &out), 0);
    test_str(out.code, "a\nmain\n");
    box_shader_output_fini(&out);
    ecs_os_fini();
}

void Shader_include_missing(void)
{
    // renderer/shader
    ecs_os_init();
    const char *files[] = {"main.wgsl", "a\n#include \"nope.wgsl\"\n", NULL};
    box_shader_output_t out;
    test_assert(box_shader_preprocess(&(box_shader_desc_t){
        .path = "main.wgsl", .read = test_read, .ctx = files}, &out) != 0);
    test_assert(out.code == NULL);
    test_str(out.error, "main.wgsl:2: cannot find include 'nope.wgsl'");
    box_shader_output_fini(&out);
    ecs_os_fini();
}

void Shader_include_recursive(void)
{
    // renderer/shader
    ecs_os_init();
    const char *files[] = {
        "main.wgsl", "#include \"b.wgsl\"\n",
        "b.wgsl", "#include \"main.wgsl\"\n",
        NULL};
    box_shader_output_t out;
    test_assert(box_shader_preprocess(&(box_shader_desc_t){
        .path = "main.wgsl", .read = test_read, .ctx = files}, &out) != 0);
    test_str(out.error, "b.wgsl:1: recursive include of 'main.wgsl'");
    box_shader_output_fini(&out);
    ecs_os_fini();
}

void Shader_define_expands(void)
{
    // renderer/shader
    ecs_os_init();
    const char *files[] = {
        "main.wgsl", "#define N 4\nvar<private> a: array<f32, N>;\n", NULL};
    box_shader_output_t out;
    test_int(box_shader_preprocess(&(box_shader_desc_t){
        .path = "main.wgsl", .read = test_read, .ctx = files}, &out), 0);
    test_str(out.code, "var<private> a: array<f32, 4>;\n");
    box_shader_output_fini(&out);
    ecs_os_fini();
}

void Shader_define_whole_identifiers(void)
{
    // renderer/shader
    ecs_os_init();
    const char *files[] = {"main.wgsl", "#define N 4\nN_MAX + N + aN + N2 + 1N\n", NULL};
    box_shader_output_t out;
    test_int(box_shader_preprocess(&(box_shader_desc_t){
        .path = "main.wgsl", .read = test_read, .ctx = files}, &out), 0);
    test_str(out.code, "N_MAX + 4 + aN + N2 + 1N\n");
    box_shader_output_fini(&out);
    ecs_os_fini();
}

void Shader_define_nested(void)
{
    // renderer/shader
    ecs_os_init();
    const char *files[] = {"main.wgsl", "#define A B * 2\n#define B 3\nA\n", NULL};
    box_shader_output_t out;
    test_int(box_shader_preprocess(&(box_shader_desc_t){
        .path = "main.wgsl", .read = test_read, .ctx = files}, &out), 0);
    test_str(out.code, "3 * 2\n");
    box_shader_output_fini(&out);
    ecs_os_fini();
}

void Shader_define_self_reference(void)
{
    // renderer/shader
    ecs_os_init();
    const char *files[] = {
        "main.wgsl", "#define X X + 1\n#define P Q\n#define Q P\nX\nP\n", NULL};
    box_shader_output_t out;
    test_int(box_shader_preprocess(&(box_shader_desc_t){
        .path = "main.wgsl", .read = test_read, .ctx = files}, &out), 0);
    test_str(out.code, "X + 1\nP\n");
    box_shader_output_fini(&out);
    ecs_os_fini();
}

void Shader_define_empty(void)
{
    // renderer/shader
    ecs_os_init();
    const char *files[] = {"main.wgsl", "#define E\na E b\n", NULL};
    box_shader_output_t out;
    test_int(box_shader_preprocess(&(box_shader_desc_t){
        .path = "main.wgsl", .read = test_read, .ctx = files}, &out), 0);
    test_str(out.code, "a  b\n");
    box_shader_output_fini(&out);
    ecs_os_fini();
}

void Shader_define_in_include(void)
{
    // renderer/shader
    ecs_os_init();
    const char *files[] = {
        "main.wgsl", "#include \"defs.wgsl\"\nSIZE\n",
        "defs.wgsl", "#define SIZE 64u\n",
        NULL};
    box_shader_output_t out;
    test_int(box_shader_preprocess(&(box_shader_desc_t){
        .path = "main.wgsl", .read = test_read, .ctx = files}, &out), 0);
    test_str(out.code, "64u\n");
    box_shader_output_fini(&out);
    ecs_os_fini();
}

void Shader_undef(void)
{
    // renderer/shader
    ecs_os_init();
    const char *files[] = {
        "main.wgsl", "#define A 1\nA\n#undef A\nA\n#ifdef A\ndefined\n#endif\n", NULL};
    box_shader_output_t out;
    test_int(box_shader_preprocess(&(box_shader_desc_t){
        .path = "main.wgsl", .read = test_read, .ctx = files}, &out), 0);
    test_str(out.code, "1\nA\n");
    box_shader_output_fini(&out);
    ecs_os_fini();
}

void Shader_ifdef_else(void)
{
    // renderer/shader
    ecs_os_init();
    const char *files[] = {
        "main.wgsl", "#ifdef A\na\n#else\nnot a\n#endif\nend\n", NULL};
    box_shader_output_t out;
    test_int(box_shader_preprocess(&(box_shader_desc_t){
        .path = "main.wgsl", .read = test_read, .ctx = files}, &out), 0);
    test_str(out.code, "not a\nend\n");
    box_shader_output_fini(&out);

    test_int(box_shader_preprocess(&(box_shader_desc_t){
        .path = "main.wgsl", .defines = "A", .read = test_read, .ctx = files}, &out), 0);
    test_str(out.code, "a\nend\n");
    box_shader_output_fini(&out);
    ecs_os_fini();
}

void Shader_ifndef(void)
{
    // renderer/shader
    ecs_os_init();
    const char *files[] = {
        "main.wgsl", "#ifndef QUALITY\n#define QUALITY 1\n#endif\nQUALITY\n", NULL};
    box_shader_output_t out;
    test_int(box_shader_preprocess(&(box_shader_desc_t){
        .path = "main.wgsl", .read = test_read, .ctx = files}, &out), 0);
    test_str(out.code, "1\n");
    box_shader_output_fini(&out);

    test_int(box_shader_preprocess(&(box_shader_desc_t){
        .path = "main.wgsl", .defines = "QUALITY=3", .read = test_read, .ctx = files}, &out),
        0);
    test_str(out.code, "3\n");
    box_shader_output_fini(&out);
    ecs_os_fini();
}

void Shader_nested_conditionals(void)
{
    // renderer/shader
    ecs_os_init();
    const char *files[] = {
        "main.wgsl",
        "#ifdef A\n"
        "  #ifdef B\nab\n  #else\na\n  #endif // B\n"
        "#else\n"
        "  #ifdef B\nb\n  #endif\n"
        "#endif\n",
        NULL};
    box_shader_output_t out;
    test_int(box_shader_preprocess(&(box_shader_desc_t){
        .path = "main.wgsl", .defines = "A,B", .read = test_read, .ctx = files}, &out), 0);
    test_str(out.code, "ab\n");
    box_shader_output_fini(&out);

    test_int(box_shader_preprocess(&(box_shader_desc_t){
        .path = "main.wgsl", .defines = "A", .read = test_read, .ctx = files}, &out), 0);
    test_str(out.code, "a\n");
    box_shader_output_fini(&out);

    test_int(box_shader_preprocess(&(box_shader_desc_t){
        .path = "main.wgsl", .defines = "B", .read = test_read, .ctx = files}, &out), 0);
    test_str(out.code, "b\n");
    box_shader_output_fini(&out);

    test_int(box_shader_preprocess(&(box_shader_desc_t){
        .path = "main.wgsl", .read = test_read, .ctx = files}, &out), 0);
    test_str(out.code, "");
    box_shader_output_fini(&out);
    ecs_os_fini();
}

void Shader_pipeline_defines(void)
{
    // renderer/shader
    ecs_os_init();
    const char *files[] = {"main.wgsl", "COUNT SCALE\n#ifdef SHADOW\nshadow\n#endif\n", NULL};
    box_shader_output_t out;
    test_int(box_shader_preprocess(&(box_shader_desc_t){
        .path = "main.wgsl", .defines = " COUNT=8, SCALE=0.5 ;SHADOW", .read = test_read,
        .ctx = files}, &out), 0);
    test_str(out.code, "8 0.5\nshadow\n");
    box_shader_output_fini(&out);
    ecs_os_fini();
}

void Shader_same_file_two_pipelines(void)
{
    // renderer/shader
    ecs_os_init();
    const char *files[] = {
        "mesh.wgsl", "#ifdef DEPTH_ONLY\nfn fs() {}\n#else\nfn fs() -> vec4f {}\n#endif\n",
        NULL};
    box_shader_output_t a, b;
    test_int(box_shader_preprocess(&(box_shader_desc_t){
        .path = "mesh.wgsl", .defines = "DEPTH_ONLY", .read = test_read, .ctx = files}, &a), 0);
    test_int(box_shader_preprocess(&(box_shader_desc_t){
        .path = "mesh.wgsl", .read = test_read, .ctx = files}, &b), 0);
    test_str(a.code, "fn fs() {}\n");
    test_str(b.code, "fn fs() -> vec4f {}\n");
    box_shader_output_fini(&a);
    box_shader_output_fini(&b);
    ecs_os_fini();
}

void Shader_error_in_included_file(void)
{
    // renderer/shader
    ecs_os_init();
    const char *files[] = {
        "s/main.wgsl", "a\n\n#include \"inc.wgsl\"\n",
        "s/inc.wgsl", "b\n\n\n#bogus\n",
        NULL};
    box_shader_output_t out;
    test_assert(box_shader_preprocess(&(box_shader_desc_t){
        .path = "s/main.wgsl", .read = test_read, .ctx = files}, &out) != 0);
    test_str(out.error, "s/inc.wgsl:4: unknown directive '#bogus'");
    box_shader_output_fini(&out);
    ecs_os_fini();
}

void Shader_skipped_directives_ignored(void)
{
    // renderer/shader
    ecs_os_init();
    const char *files[] = {
        "main.wgsl", "#ifdef A\n#bogus\n#include \"nope.wgsl\"\n#define B\n#endif\nB\n", NULL};
    box_shader_output_t out;
    test_int(box_shader_preprocess(&(box_shader_desc_t){
        .path = "main.wgsl", .read = test_read, .ctx = files}, &out), 0);
    test_str(out.code, "B\n");
    box_shader_output_fini(&out);
    ecs_os_fini();
}

void Shader_missing_file(void)
{
    // renderer/shader
    ecs_os_init();
    const char *files[] = {NULL};
    box_shader_output_t out;
    test_assert(box_shader_preprocess(&(box_shader_desc_t){
        .path = "nope.wgsl", .read = test_read, .ctx = files}, &out) != 0);
    test_str(out.error, "nope.wgsl: cannot read file");
    box_shader_output_fini(&out);
    ecs_os_fini();
}

void Shader_component_preprocessed(void)
{
    // renderer/shader
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    char *path = flecs_asprintf("%s/main.wgsl", ecs_singleton_get(world, AppStatus)->tmp_dir);
    FILE *f = fopen(path, "w");
    fputs("#define N 2\n#include \"inc.wgsl\"\n", f);
    fclose(f);
    char *inc = flecs_asprintf("%s/inc.wgsl", ecs_singleton_get(world, AppStatus)->tmp_dir);
    f = fopen(inc, "w");
    fputs("fn n() -> u32 { return N; }\n", f);
    fclose(f);

    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Shader, {.path = path});
    ecs_progress(world, 0);

    const ShaderStatus *status = ecs_get(world, e, ShaderStatus);
    test_assert(status != NULL);
    test_bool(status->ok, true);
    test_int(status->revision, 1);
    test_assert(status->error == NULL);

    ecs_os_free(path);
    ecs_os_free(inc);
    ecs_fini(world);
    box_render_null_free(null);
}

void Shader_component_defines(void)
{
    // renderer/shader
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    char *path = flecs_asprintf("%s/main.wgsl", ecs_singleton_get(world, AppStatus)->tmp_dir);
    FILE *f = fopen(path, "w");
    fputs("#ifdef A\n#include \"missing.wgsl\"\n#endif\nB\n", f);
    fclose(f);

    ecs_entity_t e1 = ecs_new(world);
    ecs_set(world, e1, Shader, {.path = path, .defines = "A,B=7"});
    ecs_entity_t e2 = ecs_new(world);
    ecs_set(world, e2, Shader, {.path = path, .defines = "B=7"});
    ecs_log_set_level(-4);
    ecs_progress(world, 0);
    ecs_log_set_level(-1);

    const ShaderStatus *with = ecs_get(world, e1, ShaderStatus);
    const ShaderStatus *without = ecs_get(world, e2, ShaderStatus);
    test_bool(with->ok, false);
    test_assert(with->error != NULL);
    test_assert(strstr(with->error, "missing.wgsl") != NULL);
    test_bool(without->ok, true);
    test_assert(without->error == NULL);

    ecs_os_free(path);
    ecs_fini(world);
    box_render_null_free(null);
}

void Shader_unchanged_not_recompiled(void)
{
    // renderer/shader
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);
    ecs_singleton_set(world, FileWatch, {.interval = 0});
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    char *path = flecs_asprintf("%s/main.wgsl", ecs_singleton_get(world, AppStatus)->tmp_dir);
    FILE *f = fopen(path, "w");
    fputs("a\n", f);
    fclose(f);

    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Shader, {.path = path});
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    box_render_sync(world);

    test_int(ecs_get(world, e, ShaderStatus)->revision, 1);

    ecs_os_free(path);
    ecs_fini(world);
    box_render_null_free(null);
}

void Shader_set_again_recompiles(void)
{
    // renderer/shader
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    char *path = flecs_asprintf("%s/main.wgsl", ecs_singleton_get(world, AppStatus)->tmp_dir);
    FILE *f = fopen(path, "w");
    fputs("V\n", f);
    fclose(f);

    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Shader, {.path = path, .defines = "V=1"});
    ecs_progress(world, 0);
    box_render_sync(world);

    ecs_set(world, e, Shader, {.path = path, .defines = "V=2"});
    ecs_progress(world, 0);
    box_render_sync(world);

    test_int(ecs_get(world, e, ShaderStatus)->revision, 2);

    ecs_os_free(path);
    ecs_fini(world);
    box_render_null_free(null);
}

void Shader_file_change_recompiles(void)
{
    // renderer/shader
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);
    ecs_singleton_set(world, FileWatch, {.interval = 0});
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    char *path = flecs_asprintf("%s/main.wgsl", ecs_singleton_get(world, AppStatus)->tmp_dir);
    FILE *f = fopen(path, "w");
    fputs("old\n", f);
    fclose(f);

    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Shader, {.path = path});
    ecs_progress(world, 0);
    box_render_sync(world);

    f = fopen(path, "w");
    fputs("new code\n", f);
    fclose(f);
    ecs_progress(world, 0);
    box_render_sync(world);

    test_int(ecs_get(world, e, ShaderStatus)->revision, 2);

    ecs_progress(world, 0);
    box_render_sync(world);
    test_int(ecs_get(world, e, ShaderStatus)->revision, 2);

    ecs_os_free(path);
    ecs_fini(world);
    box_render_null_free(null);
}

void Shader_include_change_recompiles(void)
{
    // renderer/shader
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);
    ecs_singleton_set(world, FileWatch, {.interval = 0});
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    char *path = flecs_asprintf("%s/main.wgsl", ecs_singleton_get(world, AppStatus)->tmp_dir);
    char *inc = flecs_asprintf("%s/inc.wgsl", ecs_singleton_get(world, AppStatus)->tmp_dir);
    FILE *f = fopen(path, "w");
    fputs("#include \"inc.wgsl\"\nmain\n", f);
    fclose(f);
    f = fopen(inc, "w");
    fputs("v1\n", f);
    fclose(f);

    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Shader, {.path = path});
    ecs_progress(world, 0);
    box_render_sync(world);
    test_int(ecs_get(world, e, ShaderStatus)->revision, 1);

    f = fopen(inc, "w");
    fputs("version 2\n", f);
    fclose(f);
    ecs_progress(world, 0);
    box_render_sync(world);

    test_int(ecs_get(world, e, ShaderStatus)->revision, 2);

    ecs_os_free(path);
    ecs_os_free(inc);
    ecs_fini(world);
    box_render_null_free(null);
}

void Shader_shared_include_counted_once(void)
{
    // engine/file_watch
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);
    ecs_singleton_set(world, FileWatch, {.interval = 0});
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    const char *tmp = ecs_singleton_get(world, AppStatus)->tmp_dir;
    char *path_a = flecs_asprintf("%s/a.wgsl", tmp);
    char *path_b = flecs_asprintf("%s/b.wgsl", tmp);
    char *inc = flecs_asprintf("%s/shared.wgsl", tmp);
    FILE *f = fopen(path_a, "w");
    fputs("#include \"shared.wgsl\"\na\n", f);
    fclose(f);
    f = fopen(path_b, "w");
    fputs("#include \"shared.wgsl\"\nb\n", f);
    fclose(f);
    f = fopen(inc, "w");
    fputs("v1\n", f);
    fclose(f);

    ecs_entity_t a = ecs_new(world);
    ecs_set(world, a, Shader, {.path = path_a});
    ecs_entity_t b = ecs_new(world);
    ecs_set(world, b, Shader, {.path = path_b});
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    box_render_sync(world);
    test_int(ecs_get(world, a, ShaderStatus)->revision, 1);
    test_int(ecs_get(world, b, ShaderStatus)->revision, 1);
    test_int(ecs_singleton_get(world, FileWatchStatus)->files, 3);

    f = fopen(inc, "w");
    fputs("version 2\n", f);
    fclose(f);
    ecs_progress(world, 0);
    box_render_sync(world);

    test_int(ecs_get(world, a, ShaderStatus)->revision, 2);
    test_int(ecs_get(world, b, ShaderStatus)->revision, 2);
    const FileWatchStatus *status = ecs_singleton_get(world, FileWatchStatus);
    test_int(status->files, 3);
    test_int(status->changes, 1);
    test_str(status->last, inc);

    ecs_progress(world, 0);
    box_render_sync(world);
    test_int(ecs_get(world, a, ShaderStatus)->revision, 2);
    test_int(ecs_get(world, b, ShaderStatus)->revision, 2);

    ecs_os_free(path_a);
    ecs_os_free(path_b);
    ecs_os_free(inc);
    ecs_fini(world);
    box_render_null_free(null);
}

void Shader_poll_disabled(void)
{
    // renderer/shader
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);
    ecs_singleton_set(world, FileWatch, {.interval = -1});
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    char *path = flecs_asprintf("%s/main.wgsl", ecs_singleton_get(world, AppStatus)->tmp_dir);
    FILE *f = fopen(path, "w");
    fputs("old\n", f);
    fclose(f);

    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Shader, {.path = path});
    ecs_progress(world, 0);
    f = fopen(path, "w");
    fputs("new code\n", f);
    fclose(f);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    box_render_sync(world);

    test_int(ecs_get(world, e, ShaderStatus)->revision, 1);

    ecs_os_free(path);
    ecs_fini(world);
    box_render_null_free(null);
}

void Shader_status_error(void)
{
    // renderer/shader
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    char *path = flecs_asprintf("%s/bad.wgsl", ecs_singleton_get(world, AppStatus)->tmp_dir);
    FILE *f = fopen(path, "w");
    fputs("a\n#ifdef A\n", f);
    fclose(f);

    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Shader, {.path = path});
    ecs_log_set_level(-4);
    ecs_progress(world, 0);
    ecs_log_set_level(-1);
    box_render_sync(world);

    const ShaderStatus *status = ecs_get(world, e, ShaderStatus);
    test_assert(status != NULL);
    test_bool(status->ok, false);
    test_int(status->revision, 0);
    char *expect = flecs_asprintf("%s:2: #ifdef without #endif", path);
    test_str(status->error, expect);

    ecs_os_free(expect);
    ecs_os_free(path);
    ecs_fini(world);
    box_render_null_free(null);
}

void Shader_error_keeps_code(void)
{
    // renderer/shader
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);
    ecs_singleton_set(world, FileWatch, {.interval = 0});
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    char *path = flecs_asprintf("%s/main.wgsl", ecs_singleton_get(world, AppStatus)->tmp_dir);
    FILE *f = fopen(path, "w");
    fputs("good\n", f);
    fclose(f);

    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Shader, {.path = path});
    ecs_progress(world, 0);

    f = fopen(path, "w");
    fputs("#endif\n", f);
    fclose(f);
    ecs_log_set_level(-4);
    ecs_progress(world, 0);
    ecs_log_set_level(-1);
    box_render_sync(world);

    test_bool(ecs_get(world, e, ShaderStatus)->ok, false);
    test_int(ecs_get(world, e, ShaderStatus)->revision, 1);

    f = fopen(path, "w");
    fputs("fixed code\n", f);
    fclose(f);
    ecs_progress(world, 0);
    box_render_sync(world);

    const ShaderStatus *status = ecs_get(world, e, ShaderStatus);
    test_bool(status->ok, true);
    test_assert(status->error == NULL);
    test_int(status->revision, 2);

    ecs_os_free(path);
    ecs_fini(world);
    box_render_null_free(null);
}

void Shader_missing_file_appears(void)
{
    // renderer/shader
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);
    ecs_singleton_set(world, FileWatch, {.interval = 0});
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    char *path = flecs_asprintf("%s/late.wgsl", ecs_singleton_get(world, AppStatus)->tmp_dir);
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Shader, {.path = path});
    ecs_log_set_level(-4);
    ecs_progress(world, 0);
    ecs_log_set_level(-1);
    box_render_sync(world);
    test_bool(ecs_get(world, e, ShaderStatus)->ok, false);

    FILE *f = fopen(path, "w");
    fputs("late\n", f);
    fclose(f);
    ecs_progress(world, 0);
    box_render_sync(world);

    test_bool(ecs_get(world, e, ShaderStatus)->ok, true);

    ecs_os_free(path);
    ecs_fini(world);
    box_render_null_free(null);
}

void Shader_remove_removes_status(void)
{
    // renderer/shader
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    char *path = flecs_asprintf("%s/main.wgsl", ecs_singleton_get(world, AppStatus)->tmp_dir);
    FILE *f = fopen(path, "w");
    fputs("a\n", f);
    fclose(f);

    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Shader, {.path = path});
    ecs_progress(world, 0);
    test_assert(ecs_has(world, e, ShaderStatus));

    ecs_remove(world, e, Shader);
    test_assert(!ecs_has(world, e, ShaderStatus));
    ecs_progress(world, 0);
    test_assert(!ecs_has(world, e, ShaderStatus));

    ecs_os_free(path);
    ecs_fini(world);
    box_render_null_free(null);
}

void Shader_engine_shaders_are_components(void)
{
    // renderer/shader
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    const char *names[] = {
        "box.shader.builtin.blit", "box.shader.builtin.mesh", "box.shader.builtin.scatter"
    };
    int32_t i;
    for (i = 0; i < 3; i ++) {
        ecs_entity_t e = ecs_lookup(world, names[i]);
        test_assert(e != 0);
        const Shader *shader = ecs_get(world, e, Shader);
        test_assert(shader != NULL);
        test_assert(shader->path != NULL);
        test_assert(!strncmp(shader->path, "etc/shaders/", 12));
    }

    ecs_fini(world);
}

void Shader_write_records(void)
{
    // renderer/shader
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    const char *tmp = ecs_singleton_get(world, AppStatus)->tmp_dir;
    char *path = flecs_asprintf("%s/main.wgsl", tmp);
    FILE *f = fopen(path, "w");
    fputs("fn n() -> u32 { return N; }\n", f);
    fclose(f);
    ecs_entity_t e = ecs_entity(world, { .name = "app_shader" });
    ecs_set(world, e, Shader, {.path = path, .defines = "N=2"});

    char *out = flecs_asprintf("%s/shaders", tmp);
    test_int(box_shader_write(world, out), 0);

    f = fopen(out, "rb");
    test_assert(f != NULL);
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *data = ecs_os_malloc(size + 1);
    test_int((long)fread(data, 1, (size_t)size, f), size);
    data[size] = '\0';
    fclose(f);

    char *origin = flecs_asprintf("%s:1\n", path);
    bool app_found = false, variant_found = false;
    long at = 0;
    while (at < size) {
        const char *name = &data[at];
        const char *code = name + strlen(name) + 1;
        const char *lines = code + strlen(code) + 1;
        if (!strcmp(name, "app_shader")) {
            test_str(code, "fn n() -> u32 { return 2; }\n");
            test_str(lines, origin);
            app_found = true;
        }

        if (!strcmp(name, "box.shader.builtin.terrain_layers")) {
            test_assert(strstr(code, "#ifdef") == NULL);
            test_assert(strstr(code, "#include") == NULL);
            variant_found = true;
        }

        at = (lines + strlen(lines) + 1) - data;
    }

    test_bool(app_found, true);
    test_bool(variant_found, true);

    ecs_os_free(origin);
    ecs_os_free(data);
    ecs_os_free(out);
    ecs_os_free(path);
    ecs_fini(world);
}

void Shader_copy_owns_strings(void)
{
    // renderer/shader
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);

    char path[] = "nope.wgsl";
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Shader, {.path = path, .defines = "A"});
    const Shader *s = ecs_get(world, e, Shader);
    test_assert(s->path != path);
    test_str(s->path, "nope.wgsl");
    path[0] = 'X';
    test_str(ecs_get(world, e, Shader)->path, "nope.wgsl");

    ecs_entity_t c = ecs_clone(world, 0, e, true);
    const Shader *a = ecs_get(world, e, Shader);
    const Shader *b = ecs_get(world, c, Shader);
    test_str(b->path, "nope.wgsl");
    test_str(b->defines, "A");
    test_assert(a->path != b->path);
    test_assert(a->defines != b->defines);

    ecs_add_id(world, e, ecs_new(world));
    test_str(ecs_get(world, e, Shader)->path, "nope.wgsl");
    ecs_set(world, e, Shader, {.path = "other.wgsl"});
    test_str(ecs_get(world, e, Shader)->path, "other.wgsl");
    test_assert(ecs_get(world, e, Shader)->defines == NULL);
    ecs_delete(world, c);

    ecs_log_set_level(-4);
    ecs_progress(world, 0);
    ecs_log_set_level(-1);
    box_render_sync(world);
    const ShaderStatus *st = ecs_get(world, e, ShaderStatus);
    ecs_entity_t c2 = ecs_clone(world, 0, e, true);
    test_assert(ecs_get(world, c2, ShaderStatus)->error != st->error);
    test_str(ecs_get(world, c2, ShaderStatus)->error, st->error);

    ecs_log_set_level(-4);
    ecs_fini(world);
    ecs_log_set_level(-1);
    box_render_null_free(null);
}

void Shader_directive_errors(void)
{
    // renderer/shader
    ecs_os_init();
    const char *cases[][4] = {
        {"#ifdef A\n#include \"inc.wgsl\"\n#endif\n", "x\n#ifndef X\ny\n", "A",
            "inc.wgsl:2: #ifndef without #endif"},
        {"a\n#else\n", NULL, NULL, "main.wgsl:2: #else without #ifdef"},
        {"#ifdef A\n#include \"inc.wgsl\"\n#endif\n", "#endif\n", "A",
            "inc.wgsl:1: #endif without #ifdef"},
        {"#ifdef A\n#else\n#else\n#endif\n", NULL, NULL, "main.wgsl:3: #else after #else"},
        {"a\n", NULL, "A,1B", "main.wgsl: invalid define '1B'"},
        {"#define F(x) x\n", NULL, NULL,
            "main.wgsl:1: function-like macros are not supported"},
        {"\n#include common.wgsl\n", NULL, NULL, "main.wgsl:2: #include expects \"file\""}
    };
    int32_t i;
    for (i = 0; i < (int32_t)(sizeof(cases) / sizeof(cases[0])); i ++) {
        const char *files[] = {"main.wgsl", cases[i][0], "inc.wgsl", cases[i][1], NULL};
        if (!cases[i][1]) {
            files[2] = NULL;
        }

        box_shader_output_t out;
        test_assert(box_shader_preprocess(&(box_shader_desc_t){
            .path = "main.wgsl", .defines = cases[i][2], .read = test_read, .ctx = files},
            &out) != 0);
        test_str(out.error, cases[i][3]);
        box_shader_output_fini(&out);
    }

    ecs_os_fini();
}
