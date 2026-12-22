/**
 * @file Preview.c
 * @brief Tests for the previews of box.asset: images of templates and prefabs rendered on the
 * GPU in a scene of their own and kept on disk.
 */

#include <box.h>
#include <bake_test.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../../../src/posix.h"
#include "render.h"

#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#include <stb_image.h>

void Preview_template_from_unloaded_file(void) {
    // asset/preview
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    ecs_entity_t p = box_asset_preview(world, "test/assets/asset/props.flecs", "Lamp");
    int32_t frames = 0;
    while (frames < 1200 && ecs_get(world, p, AssetPreviewStatus)->state == LoadPending) {
        ecs_progress(world, 0);
        frames ++;
    }

    const AssetPreviewStatus *s = ecs_get(world, p, AssetPreviewStatus);
    test_int(s->state, LoadReady);
    test_int(s->revision, 1);
    test_assert(ecs_lookup(world, "Lamp") == 0);
    const TexturePath *tp = ecs_get(world, p, TexturePath);
    test_assert(tp != NULL);
    test_assert(strstr(tp->path, "test/assets/asset/" BOX_ASSET_PREVIEW_DIR "/") != NULL);

    int w = 0, h = 0, n = 0, i, drawn = 0;
    unsigned char *px = stbi_load(tp->path, &w, &h, &n, 4);
    test_assert(px != NULL);
    test_int(w, BOX_ASSET_PREVIEW_SIZE);
    test_int(h, BOX_ASSET_PREVIEW_SIZE);
    for (i = 0; i < w * h; i ++) {
        drawn += px[i * 4 + 3] != 0;
    }

    test_assert(drawn > w * h / 50);
    test_assert(drawn < w * h);
    test_int(px[3], 0);
    stbi_image_free(px);
    remove(tp->path);

    ecs_fini(world);
}

void Preview_image_on_disk_reused(void) {
    // asset/preview
    char *path = NULL;
    for (int32_t pass = 0; pass < 2; pass ++) {
        ecs_world_t *world = ecs_init();
        ECS_IMPORT(world, Box);
        App *app = ecs_singleton_get_mut(world, App);
        app->headless = true;
        app->unpaced = true;
        ecs_singleton_modified(world, App);

        ecs_entity_t p = box_asset_preview(world, "test/assets/asset/props.flecs", "Crate");
        int32_t frames = 0, scenes = 0;
        while (frames < 1200 && ecs_get(world, p, AssetPreviewStatus)->state == LoadPending) {
            ecs_progress(world, 0);
            scenes += ecs_count(world, Scene);
            frames ++;
        }

        test_int(ecs_get(world, p, AssetPreviewStatus)->state, LoadReady);
        const TexturePath *tp = ecs_get(world, p, TexturePath);
        if (pass == 0) {
            path = ecs_os_strdup(tp->path);
        } else {
            test_str(tp->path, path);
            test_int(scenes, 0);
        }

        ecs_fini(world);
    }

    remove(path);
    ecs_os_free(path);
}

void Preview_material_on_sphere(void) {
    // asset/preview
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    char dir[] = "/tmp/box_preview_XXXXXX";
    test_assert(mkdtemp(dir) != NULL);
    char *file = flecs_asprintf("%s/materials.flecs", dir);
    FILE *f = fopen(file, "w");
    fputs("using box.material\n\nprefab Brick {\n  Rgb: {220, 40, 30}\n}\n", f);
    fclose(f);

    ecs_entity_t p = box_asset_preview(world, file, "Brick");
    int32_t frames = 0;
    while (frames < 1200 && ecs_get(world, p, AssetPreviewStatus)->state == LoadPending) {
        ecs_progress(world, 0);
        frames ++;
    }

    test_int(ecs_get(world, p, AssetPreviewStatus)->state, LoadReady);
    const TexturePath *tp = ecs_get(world, p, TexturePath);
    int w = 0, h = 0, n = 0, i, red = 0;
    unsigned char *px = stbi_load(tp->path, &w, &h, &n, 4);
    test_assert(px != NULL);
    for (i = 0; i < w * h; i ++) {
        red += px[i * 4 + 3] != 0 && px[i * 4] > px[i * 4 + 1] * 2;
    }

    test_assert(red > w * h / 10);
    test_int(px[3], 0);
    stbi_image_free(px);
    remove(tp->path);
    char *cache = flecs_asprintf("%s/" BOX_ASSET_PREVIEW_DIR, dir);
    rmdir(cache);
    remove(file);
    rmdir(dir);
    ecs_os_free(cache);
    ecs_os_free(file);

    ecs_fini(world);
}

void Preview_material_sphere_fills_image(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    char dir[] = "/tmp/box_preview_XXXXXX";
    test_assert(mkdtemp(dir) != NULL);
    char *file = flecs_asprintf("%s/materials.flecs", dir);
    FILE *f = fopen(file, "w");
    fputs("using box.material\n\nprefab Slate {\n  Rgb: {60, 90, 200}\n}\n", f);
    fclose(f);

    ecs_entity_t p = box_asset_preview(world, file, "Slate");
    int32_t frames = 0;
    while (frames < 1200 && ecs_get(world, p, AssetPreviewStatus)->state == LoadPending) {
        ecs_progress(world, 0);
        frames ++;
    }

    test_int(ecs_get(world, p, AssetPreviewStatus)->state, LoadReady);
    const TexturePath *tp = ecs_get(world, p, TexturePath);
    int w = 0, h = 0, n = 0, x, y, drawn = 0, left = INT32_MAX, right = -1;
    unsigned char *px = stbi_load(tp->path, &w, &h, &n, 4);
    test_assert(px != NULL);
    for (y = 0; y < h; y ++) {
        for (x = 0; x < w; x ++) {
            if (px[(y * w + x) * 4 + 3] != 0) {
                drawn ++;
                left = x < left ? x : left;
                right = x > right ? x : right;
            }
        }
    }

    test_assert(right - left + 1 >= w * 85 / 100);
    test_assert(drawn >= w * h * 55 / 100);
    stbi_image_free(px);
    remove(tp->path);
    char *cache = flecs_asprintf("%s/" BOX_ASSET_PREVIEW_DIR, dir);
    rmdir(cache);
    remove(file);
    rmdir(dir);
    ecs_os_free(cache);
    ecs_os_free(file);

    ecs_fini(world);
}

void Preview_box_fills_image(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    char dir[] = "/tmp/box_preview_XXXXXX";
    test_assert(mkdtemp(dir) != NULL);
    char *file = flecs_asprintf("%s/props.flecs", dir);
    FILE *f = fopen(file, "w");
    fputs("using box.transform\nusing box.geometry\n\nprefab Plank {\n"
        "  Box: {2, 0.2, 0.4}\n}\n", f);
    fclose(f);

    ecs_entity_t p = box_asset_preview(world, file, "Plank");
    int32_t frames = 0;
    while (frames < 1200 && ecs_get(world, p, AssetPreviewStatus)->state == LoadPending) {
        ecs_progress(world, 0);
        frames ++;
    }

    test_int(ecs_get(world, p, AssetPreviewStatus)->state, LoadReady);
    const TexturePath *tp = ecs_get(world, p, TexturePath);
    int w = 0, h = 0, n = 0, x, y, left = INT32_MAX, right = -1, top = INT32_MAX, bottom = -1;
    unsigned char *px = stbi_load(tp->path, &w, &h, &n, 4);
    test_assert(px != NULL);
    for (y = 0; y < h; y ++) {
        for (x = 0; x < w; x ++) {
            if (px[(y * w + x) * 4 + 3] != 0) {
                left = x < left ? x : left;
                right = x > right ? x : right;
                top = y < top ? y : top;
                bottom = y > bottom ? y : bottom;
            }
        }
    }

    int span = right - left > bottom - top ? right - left + 1 : bottom - top + 1;
    test_assert(span >= w * 85 / 100);
    test_assert(left > 0 && top > 0 && right < w - 1 && bottom < h - 1);
    stbi_image_free(px);
    remove(tp->path);
    char *cache = flecs_asprintf("%s/" BOX_ASSET_PREVIEW_DIR, dir);
    rmdir(cache);
    remove(file);
    rmdir(dir);
    ecs_os_free(cache);
    ecs_os_free(file);

    ecs_fini(world);
}

void Preview_shown_finish_first(void) {
    // asset/preview
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    char dir[] = "/tmp/box_preview_XXXXXX";
    test_assert(mkdtemp(dir) != NULL);
    char *file = flecs_asprintf("%s/kinds.flecs", dir);
    FILE *f = fopen(file, "w");
    fputs("using box.geometry\n\n", f);
    for (int32_t i = 0; i < 8; i ++) {
        fprintf(f, "template Kind%d {\n  Box: {1, %d, 1}\n}\n\n", i, i + 1);
    }

    fclose(f);

    ecs_entity_t p[8], tiles[8];
    for (int32_t i = 0; i < 8; i ++) {
        char name[16];
        snprintf(name, sizeof(name), "Kind%d", i);
        p[i] = box_asset_preview(world, file, name);
        tiles[i] = 0;
    }

    for (int32_t i = 0; i < 4; i ++) {
        tiles[i] = ecs_new(world);
        ecs_add_pair(world, tiles[i], AssetShows, p[i]);
    }

    ecs_progress(world, 0);
    for (int32_t i = 0; i < 4; i ++) {
        ecs_delete(world, tiles[i]);
        tiles[i + 4] = ecs_new(world);
        ecs_add_pair(world, tiles[i + 4], AssetShows, p[i + 4]);
    }

    int32_t frames = 0, shown_ready = 0;
    while (frames < 1200 && shown_ready < 4) {
        ecs_progress(world, 0);
        shown_ready = 0;
        for (int32_t i = 4; i < 8; i ++) {
            shown_ready += ecs_get(world, p[i], AssetPreviewStatus)->state == LoadReady;
        }

        frames ++;
    }

    test_int(shown_ready, 4);
    for (int32_t i = 0; i < 4; i ++) {
        test_int(ecs_get(world, p[i], AssetPreviewStatus)->state, LoadPending);
    }

    for (int32_t frame = 0; frame < 60; frame ++) {
        ecs_progress(world, 0);
    }

    for (int32_t i = 0; i < 4; i ++) {
        test_int(ecs_get(world, p[i], AssetPreviewStatus)->state, LoadPending);
    }

    tiles[0] = ecs_new(world);
    ecs_add_pair(world, tiles[0], AssetShows, p[0]);
    frames = 0;
    while (frames < 1200 && ecs_get(world, p[0], AssetPreviewStatus)->state == LoadPending) {
        ecs_progress(world, 0);
        frames ++;
    }

    test_int(ecs_get(world, p[0], AssetPreviewStatus)->state, LoadReady);

    ecs_fini(world);
    char *rm = flecs_asprintf("rm -rf %s", dir);
    test_int(system(rm), 0);
    ecs_os_free(rm);
    ecs_os_free(file);
}
