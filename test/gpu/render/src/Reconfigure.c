/**
 * @file Reconfigure.c
 * @brief Tests that a removed, deleted or set again Surface reconfigures what is rendered.
 */

#include <box.h>
#include <bake_test.h>
#include <stdio.h>
#include "render.h"

#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#include <stb_image.h>

void Reconfigure_remove_and_delete_stop_rendering(void) {
    // renderer/device
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    ecs_entity_t removed = ecs_new(world);
    ecs_set(world, removed, Surface, {.width = 8, .height = 8, .write_to_file = "removed.png",
        .resolution_scale = 1});
    ecs_entity_t deleted = ecs_new(world);
    ecs_set(world, deleted, Surface, {.width = 8, .height = 8, .write_to_file = "deleted.png",
        .resolution_scale = 1});
    ecs_progress(world, 0);
    box_render_sync(world);

    const char *tmp = ecs_singleton_get(world, AppStatus)->tmp_dir;
    char *removed_path = flecs_asprintf("%s/removed.png", tmp);
    char *deleted_path = flecs_asprintf("%s/deleted.png", tmp);
    FILE *f = fopen(removed_path, "rb");
    test_assert(f != NULL);
    fclose(f);
    test_int(remove(removed_path), 0);
    f = fopen(deleted_path, "rb");
    test_assert(f != NULL);
    fclose(f);
    test_int(remove(deleted_path), 0);

    ecs_remove(world, removed, Surface);
    ecs_delete(world, deleted);
    test_assert(ecs_is_alive(world, removed));
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    box_render_sync(world);
    test_assert(fopen(removed_path, "rb") == NULL);
    test_assert(fopen(deleted_path, "rb") == NULL);

    ecs_os_free(removed_path);
    ecs_os_free(deleted_path);
    ecs_fini(world);
}

void Reconfigure_set_again_after_remove(void) {
    // renderer/device
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    ecs_entity_t e = ecs_new(world);
    ecs_set(world, e, Surface, {.width = 64, .height = 32, .write_to_file = "again.png",
        .resolution_scale = 1});
    ecs_progress(world, 0);
    ecs_remove(world, e, Surface);
    ecs_set(world, e, Surface, {.width = 16, .height = 8, .write_to_file = "again.png",
        .resolution_scale = 1});
    ecs_progress(world, 0);
    box_render_sync(world);

    char *path = flecs_asprintf("%s/again.png", ecs_singleton_get(world, AppStatus)->tmp_dir);
    int w = 0, h = 0, n = 0;
    unsigned char *px = stbi_load(path, &w, &h, &n, 4);
    test_assert(px != NULL);
    test_int(w, 16);
    test_int(h, 8);
    test_int(ecs_get(world, e, SurfaceStatus)->width, 16);

    stbi_image_free(px);
    ecs_os_free(path);
    ecs_fini(world);
}
