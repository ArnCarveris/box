/**
 * @file TextureFile.c
 * @brief Tests for loading textures from files and reloading them when the files change.
 */

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include <box.h>
#include <bake_test.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <fcntl.h>
#include <sys/stat.h>
#include "../../../../src/posix.h"
#include "render.h"
#include <box_render_null.h>
#include "../../../../src/jobs/jobs.h"

#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STB_IMAGE_WRITE_STATIC
#include <stb_image_write.h>

void TextureFile_load_png(void) {
    // materials/textures
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    char *file = flecs_asprintf("%s/load.png", ecs_singleton_get(world, AppStatus)->tmp_dir);
    uint8_t px[8 * 4 * 4];
    memset(px, 200, sizeof(px));
    test_assert(stbi_write_png(file, 8, 4, 4, px, 8 * 4) != 0);

    ecs_entity_t tex = ecs_new(world);
    ecs_set(world, tex, TexturePath, {.path = file});
    const TextureStatus *status = ecs_get(world, tex, TextureStatus);
    test_assert(status != NULL);
    test_int(status->state, LoadPending);
    test_int(status->revision, 0);
    test_assert(!ecs_has(world, tex, Texture));

    int32_t frames = 0;
    while (ecs_get(world, tex, TextureStatus)->state == LoadPending && frames < 100) {
        ecs_progress(world, 0);
        frames ++;
    }

    status = ecs_get(world, tex, TextureStatus);
    test_int(status->state, LoadReady);
    test_int(status->revision, 1);
    test_assert(status->error == NULL);
    const Texture *t = ecs_get(world, tex, Texture);
    test_assert(t != NULL);
    test_int(t->width, 8);
    test_int(t->height, 4);

    ecs_os_free(file);
    ecs_fini(world);
}

void TextureFile_requested_size(void) {
    // materials/textures
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    char *file = flecs_asprintf("%s/size.png", ecs_singleton_get(world, AppStatus)->tmp_dir);
    uint8_t px[8 * 4 * 4];
    memset(px, 200, sizeof(px));
    test_assert(stbi_write_png(file, 8, 4, 4, px, 8 * 4) != 0);

    ecs_entity_t both = ecs_new(world);
    ecs_set(world, both, TexturePath, {.path = file, .width = 5, .height = 7});
    ecs_entity_t width = ecs_new(world);
    ecs_set(world, width, TexturePath, {.path = file, .width = 16});
    ecs_entity_t height = ecs_new(world);
    ecs_set(world, height, TexturePath, {.path = file, .height = 2});
    int32_t frames = 0;
    while ((ecs_get(world, both, TextureStatus)->state == LoadPending ||
        ecs_get(world, width, TextureStatus)->state == LoadPending ||
        ecs_get(world, height, TextureStatus)->state == LoadPending) && frames < 100)
    {
        ecs_progress(world, 0);
        frames ++;
    }

    test_int(ecs_get(world, both, Texture)->width, 5);
    test_int(ecs_get(world, both, Texture)->height, 7);
    test_int(ecs_get(world, width, Texture)->width, 16);
    test_int(ecs_get(world, width, Texture)->height, 8);
    test_int(ecs_get(world, height, Texture)->width, 4);
    test_int(ecs_get(world, height, Texture)->height, 2);

    ecs_os_free(file);
    ecs_fini(world);
}

void TextureFile_load_svg(void) {
    // materials/textures
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    char *file = flecs_asprintf("%s/icon.svg", ecs_singleton_get(world, AppStatus)->tmp_dir);
    FILE *f = fopen(file, "w");
    test_assert(f != NULL);
    fputs("<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"40\" height=\"20\">"
        "<rect width=\"40\" height=\"20\" fill=\"#ff0000\"/></svg>", f);
    fclose(f);

    ecs_entity_t native = ecs_new(world);
    ecs_set(world, native, TexturePath, {.path = file});
    ecs_entity_t scaled = ecs_new(world);
    ecs_set(world, scaled, TexturePath, {.path = file, .width = 200});
    int32_t frames = 0;
    while ((ecs_get(world, native, TextureStatus)->state == LoadPending ||
        ecs_get(world, scaled, TextureStatus)->state == LoadPending) && frames < 100)
    {
        ecs_progress(world, 0);
        frames ++;
    }

    test_int(ecs_get(world, native, TextureStatus)->state, LoadReady);
    test_int(ecs_get(world, native, Texture)->width, 40);
    test_int(ecs_get(world, native, Texture)->height, 20);
    test_int(ecs_get(world, scaled, TextureStatus)->state, LoadReady);
    test_int(ecs_get(world, scaled, Texture)->width, 200);
    test_int(ecs_get(world, scaled, Texture)->height, 100);

    ecs_os_free(file);
    ecs_fini(world);
}

void TextureFile_missing_file_fails(void) {
    // materials/textures
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    ecs_log_set_level(-4);
    ecs_entity_t tex = ecs_new(world);
    ecs_set(world, tex, TexturePath, {.path = "no/such/texture.png"});
    int32_t frames = 0;
    while (ecs_get(world, tex, TextureStatus)->state == LoadPending && frames < 100) {
        ecs_progress(world, 0);
        frames ++;
    }

    const TextureStatus *status = ecs_get(world, tex, TextureStatus);
    test_int(status->state, LoadFailed);
    test_int(status->revision, 0);
    test_assert(status->error != NULL);
    test_assert(strstr(status->error, "no/such/texture.png") != NULL);
    test_assert(!ecs_has(world, tex, Texture));

    ecs_fini(world);
}

void TextureFile_invalid_image_fails(void) {
    // materials/textures
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    const char *tmp = ecs_singleton_get(world, AppStatus)->tmp_dir;
    char *png = flecs_asprintf("%s/broken.png", tmp);
    char *svg = flecs_asprintf("%s/broken.svg", tmp);
    FILE *f = fopen(png, "w");
    test_assert(f != NULL);
    fputs("this is not an image", f);
    fclose(f);
    f = fopen(svg, "w");
    test_assert(f != NULL);
    fputs("<svg width=", f);
    fclose(f);

    ecs_log_set_level(-4);
    ecs_entity_t raster = ecs_new(world);
    ecs_set(world, raster, TexturePath, {.path = png});
    ecs_entity_t vector = ecs_new(world);
    ecs_set(world, vector, TexturePath, {.path = svg});
    int32_t frames = 0;
    while ((ecs_get(world, raster, TextureStatus)->state == LoadPending ||
        ecs_get(world, vector, TextureStatus)->state == LoadPending) && frames < 100)
    {
        ecs_progress(world, 0);
        frames ++;
    }

    const TextureStatus *status = ecs_get(world, raster, TextureStatus);
    test_int(status->state, LoadFailed);
    test_assert(status->error != NULL);
    test_assert(strstr(status->error, "broken.png") != NULL);
    status = ecs_get(world, vector, TextureStatus);
    test_int(status->state, LoadFailed);
    test_assert(status->error != NULL);
    test_assert(strstr(status->error, "broken.svg") != NULL);
    test_assert(!ecs_has(world, raster, Texture));
    test_assert(!ecs_has(world, vector, Texture));

    ecs_os_free(png);
    ecs_os_free(svg);
    ecs_fini(world);
}

void TextureFile_reload_on_path_change(void) {
    // materials/textures
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    const char *tmp = ecs_singleton_get(world, AppStatus)->tmp_dir;
    char *first = flecs_asprintf("%s/first.png", tmp);
    char *second = flecs_asprintf("%s/second.png", tmp);
    uint8_t px[8 * 4 * 4];
    memset(px, 200, sizeof(px));
    test_assert(stbi_write_png(first, 8, 4, 4, px, 8 * 4) != 0);
    test_assert(stbi_write_png(second, 2, 2, 4, px, 2 * 4) != 0);

    ecs_entity_t tex = ecs_new(world);
    ecs_set(world, tex, TexturePath, {.path = first});
    int32_t frames = 0;
    while (ecs_get(world, tex, TextureStatus)->state == LoadPending && frames < 100) {
        ecs_progress(world, 0);
        frames ++;
    }

    test_int(ecs_get(world, tex, TextureStatus)->revision, 1);
    test_int(ecs_get(world, tex, Texture)->width, 8);

    ecs_set(world, tex, TexturePath, {.path = second});
    test_int(ecs_get(world, tex, TextureStatus)->state, LoadPending);
    test_int(ecs_get(world, tex, Texture)->width, 8);
    frames = 0;
    while (ecs_get(world, tex, TextureStatus)->state == LoadPending && frames < 100) {
        ecs_progress(world, 0);
        frames ++;
    }

    const TextureStatus *status = ecs_get(world, tex, TextureStatus);
    test_int(status->state, LoadReady);
    test_int(status->revision, 2);
    test_int(ecs_get(world, tex, Texture)->width, 2);
    test_int(ecs_get(world, tex, Texture)->height, 2);

    ecs_os_free(first);
    ecs_os_free(second);
    ecs_fini(world);
}

void TextureFile_failed_reload_keeps_image(void) {
    // materials/textures
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    char *file = flecs_asprintf("%s/keep.png", ecs_singleton_get(world, AppStatus)->tmp_dir);
    uint8_t px[8 * 4 * 4];
    memset(px, 200, sizeof(px));
    test_assert(stbi_write_png(file, 8, 4, 4, px, 8 * 4) != 0);

    ecs_entity_t tex = ecs_new(world);
    ecs_set(world, tex, TexturePath, {.path = file});
    int32_t frames = 0;
    while (ecs_get(world, tex, TextureStatus)->state == LoadPending && frames < 100) {
        ecs_progress(world, 0);
        frames ++;
    }

    test_int(ecs_get(world, tex, TextureStatus)->state, LoadReady);

    ecs_log_set_level(-4);
    ecs_set(world, tex, TexturePath, {.path = "no/such/file.png"});
    frames = 0;
    while (ecs_get(world, tex, TextureStatus)->state == LoadPending && frames < 100) {
        ecs_progress(world, 0);
        frames ++;
    }

    const TextureStatus *status = ecs_get(world, tex, TextureStatus);
    test_int(status->state, LoadFailed);
    test_int(status->revision, 1);
    test_assert(strstr(status->error, "no/such/file.png") != NULL);
    test_int(ecs_get(world, tex, Texture)->width, 8);
    test_int(ecs_get(world, tex, Texture)->height, 4);

    ecs_set(world, tex, TexturePath, {.path = file});
    frames = 0;
    while (ecs_get(world, tex, TextureStatus)->state == LoadPending && frames < 100) {
        ecs_progress(world, 0);
        frames ++;
    }

    status = ecs_get(world, tex, TextureStatus);
    test_int(status->state, LoadReady);
    test_int(status->revision, 2);
    test_assert(status->error == NULL);

    ecs_os_free(file);
    ecs_fini(world);
}

void TextureFile_remove_path(void) {
    // materials/textures
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    char *file = flecs_asprintf("%s/remove.png", ecs_singleton_get(world, AppStatus)->tmp_dir);
    uint8_t px[4 * 4 * 4];
    memset(px, 200, sizeof(px));
    test_assert(stbi_write_png(file, 4, 4, 4, px, 4 * 4) != 0);

    ecs_entity_t tex = ecs_new(world);
    ecs_set(world, tex, TexturePath, {.path = file});
    ecs_entity_t pending = ecs_new(world);
    ecs_set(world, pending, TexturePath, {.path = file});
    int32_t frames = 0;
    while (ecs_get(world, tex, TextureStatus)->state == LoadPending && frames < 100) {
        ecs_progress(world, 0);
        frames ++;
    }

    test_assert(ecs_has(world, tex, Texture));
    ecs_remove(world, tex, TexturePath);
    test_assert(!ecs_has(world, tex, Texture));
    test_assert(!ecs_has(world, tex, TextureStatus));

    ecs_set(world, pending, TexturePath, {.path = file, .width = 2});
    ecs_remove(world, pending, TexturePath);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_assert(!ecs_has(world, pending, TextureStatus));
    test_assert(!ecs_has(world, tex, Texture));

    ecs_os_free(file);
    ecs_fini(world);
}

void TextureFile_texture_quality_caps_size(void) {
    // materials/textures
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    char *file = flecs_asprintf("%s/large.png", ecs_singleton_get(world, AppStatus)->tmp_dir);
    uint8_t *px = ecs_os_calloc(1024 * 256 * 4);
    test_assert(stbi_write_png(file, 1024, 256, 4, px, 1024 * 4) != 0);
    ecs_os_free(px);

    ecs_entity_t s = ecs_new(world);
    ecs_set(world, s, Surface, {.width = 32, .height = 32, .texture_quality = TextureQualityLow,
        .resolution_scale = 1});
    ecs_entity_t tex = ecs_new(world);
    ecs_set(world, tex, TexturePath, {.path = file});
    ecs_entity_t small = ecs_new(world);
    ecs_set(world, small, TexturePath, {.path = file, .width = 128});
    int32_t frames = 0;
    while ((ecs_get(world, tex, TextureStatus)->state == LoadPending ||
        ecs_get(world, small, TextureStatus)->state == LoadPending) && frames < 100)
    {
        ecs_progress(world, 0);
        frames ++;
    }

    test_int(ecs_get(world, tex, Texture)->width, 512);
    test_int(ecs_get(world, tex, Texture)->height, 128);
    test_int(ecs_get(world, tex, TextureStatus)->revision, 1);
    test_int(ecs_get(world, small, Texture)->width, 128);
    test_int(ecs_get(world, small, Texture)->height, 32);

    Surface *surface = ecs_get_mut(world, s, Surface);
    surface->texture_quality = TextureQualityMedium;
    ecs_modified(world, s, Surface);
    ecs_progress(world, 0);
    frames = 0;
    while (ecs_get(world, tex, TextureStatus)->state == LoadPending && frames < 100) {
        ecs_progress(world, 0);
        frames ++;
    }

    test_int(ecs_get(world, tex, Texture)->width, 1024);
    test_int(ecs_get(world, tex, Texture)->height, 256);
    test_int(ecs_get(world, tex, TextureStatus)->revision, 2);
    test_int(ecs_get(world, small, Texture)->width, 128);

    ecs_os_free(file);
    ecs_fini(world);
    box_render_null_free(null);
}

/** Write a grey PNG and give it a modification time, so its stamp differs for sure from the
 * stamp of any earlier content.
 *
 * @param path The file
 * @param width Width of the image
 * @param height Height of the image
 * @param mtime Seconds of the modification time
 */
static void texture_write(
    const char *path,
    int32_t width,
    int32_t height,
    int64_t mtime)
{
    uint8_t *px = ecs_os_malloc(width * height * 4);
    memset(px, 200, (size_t)(width * height * 4));
    test_assert(stbi_write_png(path, width, height, 4, px, width * 4) != 0);
    ecs_os_free(px);
    struct timespec times[2] = {{ .tv_sec = (time_t)mtime }, { .tv_sec = (time_t)mtime }};
    test_int(utimensat(AT_FDCWD, path, times, 0), 0);
}

/** Run frames until a texture is no longer loading, checking that the previous image stays
 * until the new one is ready.
 *
 * @param world The world
 * @param tex The texture entity
 * @param width Width of the previous image, 0 when it is not checked
 * @return The status
 */
static const TextureStatus* texture_wait(
    ecs_world_t *world,
    ecs_entity_t tex,
    int32_t width)
{
    int32_t frames = 0;
    while (ecs_get(world, tex, TextureStatus)->state == LoadPending && frames < 100) {
        if (width) {
            test_int(ecs_get(world, tex, Texture)->width, width);
        }

        ecs_progress(world, 0);
        frames ++;
    }

    return ecs_get(world, tex, TextureStatus);
}

void TextureFile_file_change_reloads(void) {
    // engine/file_watch
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, FileWatch, {.interval = 0});
    char *file = flecs_asprintf("%s/change.png", ecs_singleton_get(world, AppStatus)->tmp_dir);
    texture_write(file, 8, 4, 1000000000);

    ecs_entity_t tex = ecs_new(world);
    ecs_set(world, tex, TexturePath, {.path = file});
    test_int(texture_wait(world, tex, 0)->revision, 1);
    ecs_progress(world, 0);
    test_int(ecs_get(world, tex, TextureStatus)->revision, 1);

    texture_write(file, 2, 6, 1000000100);
    test_int(ecs_get(world, tex, Texture)->width, 8);
    ecs_progress(world, 0);
    const TextureStatus *status = ecs_get(world, tex, TextureStatus);
    test_assert(status->state == LoadPending || status->revision == 2);
    if (status->state == LoadPending) {
        test_int(ecs_get(world, tex, Texture)->width, 8);
        test_int(ecs_get(world, tex, Texture)->height, 4);
    }

    status = texture_wait(world, tex, 8);
    test_int(status->state, LoadReady);
    test_int(status->revision, 2);
    test_assert(status->error == NULL);
    test_int(ecs_get(world, tex, Texture)->width, 2);
    test_int(ecs_get(world, tex, Texture)->height, 6);

    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(ecs_get(world, tex, TextureStatus)->state, LoadReady);
    test_int(ecs_get(world, tex, TextureStatus)->revision, 2);

    ecs_os_free(file);
    ecs_fini(world);
}

void TextureFile_file_touch_reloads(void) {
    // engine/file_watch
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, FileWatch, {.interval = 0});
    char *file = flecs_asprintf("%s/touch.png", ecs_singleton_get(world, AppStatus)->tmp_dir);
    texture_write(file, 8, 4, 1000000000);

    ecs_entity_t tex = ecs_new(world);
    ecs_set(world, tex, TexturePath, {.path = file});
    test_int(texture_wait(world, tex, 0)->revision, 1);
    ecs_progress(world, 0);
    test_int(ecs_get(world, tex, TextureStatus)->revision, 1);

    struct timespec times[2] = {{ .tv_sec = 1000000100 }, { .tv_sec = 1000000100 }};
    test_int(utimensat(AT_FDCWD, file, times, 0), 0);
    ecs_progress(world, 0);
    const TextureStatus *status = texture_wait(world, tex, 8);
    test_int(status->state, LoadReady);
    test_int(status->revision, 2);
    test_int(ecs_get(world, tex, Texture)->width, 8);
    test_int(ecs_get(world, tex, Texture)->height, 4);
    test_int(ecs_singleton_get(world, FileWatchStatus)->changes, 1);

    ecs_os_free(file);
    ecs_fini(world);
}

void TextureFile_file_removed_keeps_image(void) {
    // engine/file_watch
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, FileWatch, {.interval = 0});
    char *file = flecs_asprintf("%s/removed.png", ecs_singleton_get(world, AppStatus)->tmp_dir);
    texture_write(file, 8, 4, 1000000000);

    ecs_entity_t tex = ecs_new(world);
    ecs_set(world, tex, TexturePath, {.path = file});
    test_int(texture_wait(world, tex, 0)->revision, 1);
    ecs_progress(world, 0);

    test_int(remove(file), 0);
    ecs_log_set_level(-4);
    ecs_progress(world, 0);
    const TextureStatus *status = texture_wait(world, tex, 8);
    test_int(status->state, LoadFailed);
    test_int(status->revision, 1);
    test_assert(status->error != NULL);
    test_assert(strstr(status->error, "removed.png") != NULL);
    test_int(ecs_get(world, tex, Texture)->width, 8);
    test_int(ecs_get(world, tex, Texture)->height, 4);
    test_int(ecs_singleton_get(world, FileWatchStatus)->files, 1);

    ecs_progress(world, 0);
    test_int(ecs_get(world, tex, TextureStatus)->state, LoadFailed);

    texture_write(file, 4, 4, 1000000100);
    ecs_progress(world, 0);
    status = texture_wait(world, tex, 8);
    test_int(status->state, LoadReady);
    test_int(status->revision, 2);
    test_assert(status->error == NULL);
    test_int(ecs_get(world, tex, Texture)->width, 4);
    test_int(ecs_singleton_get(world, FileWatchStatus)->changes, 2);

    ecs_os_free(file);
    ecs_fini(world);
}

/* Without workers and without the headless wait a decode runs at the end of the frame that
 * requested it and completes in the next frame, before its poll, so a file written between the
 * two frames changes while the reload of the previous change is in flight. */
void TextureFile_file_change_while_loading(void) {
    // engine/file_watch
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);
    ecs_singleton_set(world, FileWatch, {.interval = 0});
    char *file = flecs_asprintf("%s/inflight.png", ecs_singleton_get(world, AppStatus)->tmp_dir);
    test_int(box_jobs_set_workers(world, 0), 0);
    app = ecs_singleton_get_mut(world, App);
    app->headless = false;
    ecs_singleton_modified(world, App);
    texture_write(file, 8, 4, 1000000000);

    ecs_entity_t tex = ecs_new(world);
    ecs_set(world, tex, TexturePath, {.path = file});
    test_int(texture_wait(world, tex, 0)->revision, 1);
    ecs_progress(world, 0);

    texture_write(file, 2, 2, 1000000100);
    ecs_progress(world, 0);
    test_int(ecs_get(world, tex, TextureStatus)->state, LoadPending);
    texture_write(file, 6, 2, 1000000200);
    ecs_progress(world, 0);
    const TextureStatus *status = ecs_get(world, tex, TextureStatus);
    test_int(status->state, LoadPending);
    test_int(status->revision, 2);
    test_int(ecs_get(world, tex, Texture)->width, 2);

    status = texture_wait(world, tex, 2);
    test_int(status->state, LoadReady);
    test_int(status->revision, 3);
    test_int(ecs_get(world, tex, Texture)->width, 6);
    test_int(ecs_get(world, tex, Texture)->height, 2);
    test_int(ecs_singleton_get(world, FileWatchStatus)->changes, 2);

    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(ecs_get(world, tex, TextureStatus)->revision, 3);
    test_int(ecs_get(world, tex, Texture)->width, 6);

    ecs_os_free(file);
    ecs_fini(world);
}
