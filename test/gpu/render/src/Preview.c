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
