/**
 * @file Capture.c
 * @brief Tests for PNG captures of surfaces written by the webgpu backend in headless worlds.
 */

#include <box.h>
#include <bake_test.h>
#include <stdio.h>
#include <stdlib.h>
#include "../../../../src/posix.h"
#include "render.h"

#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#include <stb_image.h>

/** Errors logged since the counter was installed */
static int capture_errors = 0;

/** Count logged errors.
 *
 * @param level Level of the message
 * @param file File that logged it
 * @param line Line that logged it
 * @param msg The message
 */
static void capture_count_errors(
    int32_t level,
    const char *file,
    int32_t line,
    const char *msg)
{
    (void)file;
    (void)line;
    (void)msg;
    if (level == -3) {
        capture_errors ++;
    }
}

void Capture_cleared_surface(void) {
    // renderer/device
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t view = ecs_new(world);
    ecs_entity_t e = ecs_new(world);
    uint8_t colors[2][3] = {{255, 128, 0}, {255, 255, 255}};
    int32_t sizes[2][2] = {{64, 32}, {32, 16}};
    for (int32_t pass = 0; pass < 2; pass ++) {
        const uint8_t *c = colors[pass];
        if (pass == 1) {
            ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
        }
        ecs_set(world, view, View, {.camera = camera,
            .clear = {.enabled = true, .color = {c[0], c[1], c[2], 255}}});
        ecs_set(world, e, Surface, {.width = sizes[pass][0], .height = sizes[pass][1],
            .write_to_file = "clear.png", .resolution_scale = 1});
        ecs_progress(world, 0);
        box_render_sync(world);

        char *path = flecs_asprintf("%s/clear.png", ecs_singleton_get(world, AppStatus)->tmp_dir);
        int w = 0, h = 0, n = 0, i, wrong = 0;
        unsigned char *px = stbi_load(path, &w, &h, &n, 4);
        test_assert(px != NULL);
        test_int(w, sizes[pass][0]);
        test_int(h, sizes[pass][1]);
        for (i = 0; i < w * h; i ++) {
            wrong += px[i * 4] != c[0] || px[i * 4 + 1] != c[1] || px[i * 4 + 2] != c[2] ||
                px[i * 4 + 3] != 255;
        }

        test_int(wrong, 0);
        stbi_image_free(px);
        ecs_os_free(path);
    }
    ecs_fini(world);
}

void Capture_no_clearing_view_is_black(void) {
    // renderer/device
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = camera, .clear = {.color = {255, 255, 255, 255}}});
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Surface, {.width = 16, .height = 16, .write_to_file = "black.png",
        .resolution_scale = 1});
    ecs_progress(world, 0);
    box_render_sync(world);

    char *path = flecs_asprintf("%s/black.png", ecs_singleton_get(world, AppStatus)->tmp_dir);
    int w = 0, h = 0, n = 0, i, wrong = 0;
    unsigned char *px = stbi_load(path, &w, &h, &n, 4);
    test_assert(px != NULL);
    test_int(w, 16);
    test_int(h, 16);
    for (i = 0; i < w * h; i ++) {
        wrong += px[i * 4] || px[i * 4 + 1] || px[i * 4 + 2] || px[i * 4 + 3] != 255;
    }

    test_int(wrong, 0);

    stbi_image_free(px);
    ecs_os_free(path);
    ecs_fini(world);
}

void Capture_resolution_scale(void) {
    // renderer/device
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {
        .camera = camera, .clear = {.enabled = true, .color = {20, 200, 90, 255}}});
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Surface, {
        .width = 64, .height = 32, .resolution_scale = 4, .write_to_file = "scaled.png"});
    ecs_progress(world, 0);
    box_render_sync(world);

    char *path = flecs_asprintf("%s/scaled.png", ecs_singleton_get(world, AppStatus)->tmp_dir);
    int w = 0, h = 0, n = 0, i, wrong = 0;
    unsigned char *px = stbi_load(path, &w, &h, &n, 4);
    test_assert(px != NULL);
    test_int(w, 64);
    test_int(h, 32);
    for (i = 0; i < w * h; i ++) {
        wrong += px[i * 4] != 20 || px[i * 4 + 1] != 200 || px[i * 4 + 2] != 90 ||
            px[i * 4 + 3] != 255;
    }

    test_int(wrong, 0);
    const SurfaceStatus *status = ecs_get(world, e, SurfaceStatus);
    test_int(status->render_width, 16);
    test_int(status->render_height, 8);

    stbi_image_free(px);
    ecs_os_free(path);
    ecs_fini(world);
}

void Capture_after_resize(void) {
    // renderer/device
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {
        .camera = camera, .clear = {.enabled = true, .color = {0, 0, 255, 255}}});
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Surface, {.width = 64, .height = 32, .write_to_file = "resize.png",
        .resolution_scale = 1});
    ecs_progress(world, 0);
    ecs_set(world, e, Surface, {.width = 48, .height = 40, .write_to_file = "resize.png",
        .resolution_scale = 1});
    ecs_progress(world, 0);
    box_render_sync(world);

    char *path = flecs_asprintf("%s/resize.png", ecs_singleton_get(world, AppStatus)->tmp_dir);
    int w = 0, h = 0, n = 0, i, wrong = 0;
    unsigned char *px = stbi_load(path, &w, &h, &n, 4);
    test_assert(px != NULL);
    test_int(w, 48);
    test_int(h, 40);
    for (i = 0; i < w * h; i ++) {
        wrong += px[i * 4] || px[i * 4 + 1] || px[i * 4 + 2] != 255 || px[i * 4 + 3] != 255;
    }

    test_int(wrong, 0);

    stbi_image_free(px);
    ecs_os_free(path);
    ecs_fini(world);
}

void Capture_absolute_path(void) {
    // renderer/device
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    char *path = flecs_asprintf("%s/absolute.png", ecs_singleton_get(world, AppStatus)->tmp_dir);
    test_assert(path[0] == '/');
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Surface, {.width = 8, .height = 4, .write_to_file = path,
        .resolution_scale = 1});
    ecs_progress(world, 0);
    box_render_sync(world);

    int w = 0, h = 0, n = 0;
    unsigned char *px = stbi_load(path, &w, &h, &n, 4);
    test_assert(px != NULL);
    test_int(w, 8);
    test_int(h, 4);

    stbi_image_free(px);
    ecs_os_free(path);
    ecs_fini(world);
}

void Capture_view_root_selects_clear(void) {
    // renderer/device
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t other = ecs_new(world);
    ecs_set(world, other, View, {
        .camera = camera, .clear = {.enabled = true, .color = {255, 0, 0, 255}}});
    ecs_entity_t root = ecs_new(world);
    ecs_entity_t view = ecs_new_w_pair(world, EcsChildOf, root);
    ecs_set(world, view, View, {
        .camera = camera, .clear = {.enabled = true, .color = {0, 255, 0, 255}}});
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Surface, {
        .width = 8, .height = 8, .view_root = root, .write_to_file = "root.png",
            .resolution_scale = 1});
    ecs_progress(world, 0);
    box_render_sync(world);

    char *path = flecs_asprintf("%s/root.png", ecs_singleton_get(world, AppStatus)->tmp_dir);
    int w = 0, h = 0, n = 0, i, wrong = 0;
    unsigned char *px = stbi_load(path, &w, &h, &n, 4);
    test_assert(px != NULL);
    for (i = 0; i < w * h; i ++) {
        wrong += px[i * 4] || px[i * 4 + 1] != 255 || px[i * 4 + 2] || px[i * 4 + 3] != 255;
    }

    test_int(wrong, 0);

    stbi_image_free(px);
    ecs_os_free(path);
    ecs_fini(world);
}

void Capture_every_frame(void) {
    // renderer/device
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Surface, {.width = 8, .height = 8, .write_to_file = "frames.png",
        .resolution_scale = 1});
    char *path = flecs_asprintf("%s/frames.png", ecs_singleton_get(world, AppStatus)->tmp_dir);
    int32_t i;
    for (i = 0; i < 3; i ++) {
        ecs_progress(world, 0);
        box_render_sync(world);
        FILE *f = fopen(path, "rb");
        test_assert(f != NULL);
        fclose(f);
        test_int(remove(path), 0);
    }

    ecs_set(world, e, Surface, {.width = 8, .height = 8, .resolution_scale = 1});
    ecs_progress(world, 0);
    box_render_sync(world);
    test_assert(fopen(path, "rb") == NULL);

    ecs_os_free(path);
    ecs_fini(world);
}

void Capture_relative_path_written_before_exit(void) {
    // renderer/capture_path
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {
        .camera = camera, .clear = {.enabled = true, .color = {255, 255, 255, 255}}});
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Surface, {.width = 8, .height = 8, .write_to_file = "exit.png",
        .resolution_scale = 1});
    ecs_progress(world, 0);

    ecs_os_api_log_t log = ecs_os_api.log_;
    capture_errors = 0;
    ecs_os_api.log_ = capture_count_errors;
    ecs_fini(world);
    ecs_os_api.log_ = log;
    test_int(capture_errors, 0);
}

void Capture_frame_completes_while_pending(void) {
    // render_fixes/capture_async
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_singleton_set(world, RenderSettings, {.in_flight = 2, .main_thread = true});
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {
        .camera = camera, .clear = {.enabled = true, .color = {40, 80, 160, 255}}});
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Surface, {.width = 64, .height = 32, .write_to_file = "pending.png",
        .resolution_scale = 1});
    ecs_progress(world, 0);

    box_render_gpu_stats_t stats;
    test_bool(box_render_gpu_stats(world, &stats), true);
    test_assert(stats.count.frames >= 1);
    test_int(stats.count.captures, 0);

    box_render_sync(world);
    box_render_gpu_stats(world, &stats);
    test_int(stats.count.captures, 1);
    test_int(stats.count.errors, 0);

    char *path = flecs_asprintf("%s/pending.png", ecs_singleton_get(world, AppStatus)->tmp_dir);
    int w = 0, h = 0, n = 0, i, wrong = 0;
    unsigned char *px = stbi_load(path, &w, &h, &n, 4);
    test_assert(px != NULL);
    test_int(w, 64);
    test_int(h, 32);
    for (i = 0; i < w * h; i ++) {
        wrong += px[i * 4] != 40 || px[i * 4 + 1] != 80 || px[i * 4 + 2] != 160 ||
            px[i * 4 + 3] != 255;
    }

    test_int(wrong, 0);

    stbi_image_free(px);
    ecs_os_free(path);
    ecs_fini(world);
}

void Capture_completes_while_frames_run(void) {
    // render_fixes/capture_async
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {
        .camera = camera, .clear = {.enabled = true, .color = {200, 30, 70, 255}}});
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Surface, {.width = 32, .height = 32, .write_to_file = "running.png",
        .resolution_scale = 1});
    ecs_progress(world, 0);
    ecs_set(world, e, Surface, {.width = 32, .height = 32, .resolution_scale = 1});

    box_render_gpu_stats_t stats = {0};
    int32_t frames;
    for (frames = 0; frames < 200 && !stats.count.captures; frames ++) {
        ecs_progress(world, 0);
        box_render_gpu_stats(world, &stats);
    }

    test_int(stats.count.captures, 1);
    test_int(stats.count.errors, 0);

    char *path = flecs_asprintf("%s/running.png", ecs_singleton_get(world, AppStatus)->tmp_dir);
    int w = 0, h = 0, n = 0, i, wrong = 0;
    unsigned char *px = stbi_load(path, &w, &h, &n, 4);
    test_assert(px != NULL);
    for (i = 0; i < w * h; i ++) {
        wrong += px[i * 4] != 200 || px[i * 4 + 1] != 30 || px[i * 4 + 2] != 70 ||
            px[i * 4 + 3] != 255;
    }

    test_int(wrong, 0);

    stbi_image_free(px);
    ecs_os_free(path);
    ecs_fini(world);
}

void Capture_written_whole_at_exit(void) {
    // render_fixes/capture_writer
    char dir[] = "/tmp/box_capture_XXXXXX", path[256], part[256];
    test_assert(mkdtemp(dir) != NULL);
    snprintf(path, sizeof(path), "%s/exit.png", dir);
    snprintf(part, sizeof(part), "%s/exit.png.part", dir);

    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    ecs_entity_t camera = ecs_new(world);
    ecs_set(world, camera, Camera, {.fov = 60, .near_ = 0.1f});
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {
        .camera = camera, .clear = {.enabled = true, .color = {30, 140, 220, 255}}});
    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Surface, {.width = 2048, .height = 1024, .write_to_file = path,
        .resolution_scale = 1});
    ecs_progress(world, 0);

    ecs_os_api_log_t log = ecs_os_api.log_;
    capture_errors = 0;
    ecs_os_api.log_ = capture_count_errors;
    ecs_fini(world);
    ecs_os_api.log_ = log;
    test_int(capture_errors, 0);

    int w = 0, h = 0, n = 0, i, wrong = 0;
    unsigned char *px = stbi_load(path, &w, &h, &n, 4);
    test_assert(px != NULL);
    test_int(w, 2048);
    test_int(h, 1024);
    for (i = 0; i < w * h; i ++) {
        wrong += px[i * 4] != 30 || px[i * 4 + 1] != 140 || px[i * 4 + 2] != 220 ||
            px[i * 4 + 3] != 255;
    }

    test_int(wrong, 0);
    test_assert(access(part, F_OK) != 0);

    stbi_image_free(px);
    test_int(remove(path), 0);
    test_int(rmdir(dir), 0);
}
