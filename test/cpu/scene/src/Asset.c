/**
 * @file Asset.c
 * @brief Tests for the declarations listing of box.asset and the preview scenes it renders.
 */

#include <box.h>
#include <bake_test.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../../../src/posix.h"
#include "render.h"
#include <box_render_null.h>

/** Errors logged since the counter was installed */
static int asset_errors = 0;

/** Count logged errors.
 *
 * @param level Level of the message
 * @param file File that logged it
 * @param line Line that logged it
 * @param msg The message
 */
static void asset_count_errors(
    int32_t level,
    const char *file,
    int32_t line,
    const char *msg)
{
    (void)file;
    (void)line;
    (void)msg;
    if (level == -3) {
        asset_errors ++;
    }
}

void Asset_declarations_list(void) {
    // asset/declarations
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_vec_t out;
    ecs_vec_init_t(NULL, &out, AssetDeclaration, 0);
    box_asset_declarations(world, "test/assets/asset", &out);
    test_int(ecs_vec_count(&out), 4);

    AssetDeclaration *d = ecs_vec_first(&out);
    int32_t found = 0;
    for (int32_t i = 0; i < ecs_vec_count(&out); i ++) {
        if (!strcmp(d[i].path, "Lamp")) {
            test_str(d[i].name, "Lamp");
            test_str(d[i].kind, "template");
            test_str(d[i].file, "test/assets/asset/props.flecs");
            test_int(d[i].line, 6);
            test_str(d[i].base, "");
            test_int(ecs_vec_count(&d[i].props), 1);
            AssetProp *p = ecs_vec_first(&d[i].props);
            test_str(p->name, "height");
            test_str(p->type, "f32");
            test_str(p->value, "2");
            found ++;
        } else if (!strcmp(d[i].path, "Crate")) {
            test_str(d[i].kind, "prefab");
            test_int(d[i].line, 20);
            found ++;
        } else if (!strcmp(d[i].path, "Marker")) {
            test_str(d[i].kind, "prefab");
            test_int(d[i].line, 24);
            found ++;
        } else if (!strcmp(d[i].path, "props.Barrel")) {
            test_str(d[i].name, "Barrel");
            test_str(d[i].kind, "prefab");
            test_str(d[i].file, "test/assets/asset/nested/barrel.flecs");
            test_int(d[i].line, 7);
            found ++;
        }

        ecs_ptr_fini(world, ecs_id(AssetDeclaration), &d[i]);
    }

    test_int(found, 4);
    ecs_vec_fini_t(NULL, &out, AssetDeclaration);

    ecs_fini(world);
}

void Asset_declarations_function(void) {
    // asset/declarations
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_value_t v = {0};
    test_assert(ecs_expr_run(world,
        "box.asset.declarations(\"test/assets/asset\").count()", &v, NULL) != NULL);
    test_int(*(int32_t*)v.ptr, 4);
    ecs_ptr_free(world, v.type, v.ptr);

    v = (ecs_value_t){0};
    test_assert(ecs_expr_run(world,
        "box.asset.declarations(\"test/assets/nope\").count()", &v, NULL) != NULL);
    test_int(*(int32_t*)v.ptr, 0);
    ecs_ptr_free(world, v.type, v.ptr);

    ecs_fini(world);
}

void Asset_declarations_unparsable_file(void) {
    // asset/declarations
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    asset_errors = 0;
    ecs_os_api_log_t prev = ecs_os_api.log_;
    ecs_os_api.log_ = asset_count_errors;

    ecs_vec_t out;
    ecs_vec_init_t(NULL, &out, AssetDeclaration, 0);
    box_asset_declarations(world, "test/assets/asset", &out);
    ecs_os_api.log_ = prev;
    test_int(asset_errors, 0);

    AssetDeclaration *d = ecs_vec_first(&out);
    for (int32_t i = 0; i < ecs_vec_count(&out); i ++) {
        test_assert(strcmp(d[i].path, "Broken") != 0);
        ecs_ptr_fini(world, ecs_id(AssetDeclaration), &d[i]);
    }

    ecs_vec_fini_t(NULL, &out, AssetDeclaration);

    ecs_fini(world);
}

void Asset_declarations_changed_file(void) {
    // asset/declarations
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    char dir[] = "/tmp/box_asset_XXXXXX";
    test_assert(mkdtemp(dir) != NULL);
    char *file = flecs_asprintf("%s/a.flecs", dir);
    FILE *f = fopen(file, "w");
    fputs("prefab A {}\n", f);
    fclose(f);

    ecs_vec_t out;
    ecs_vec_init_t(NULL, &out, AssetDeclaration, 0);
    box_asset_declarations(world, dir, &out);
    test_int(ecs_vec_count(&out), 1);
    test_str(ecs_vec_first_t(&out, AssetDeclaration)->path, "A");
    ecs_ptr_fini(world, ecs_id(AssetDeclaration), ecs_vec_first(&out));
    ecs_vec_clear(&out);

    f = fopen(file, "w");
    fputs("prefab Bb {}\ntemplate Cc {}\n", f);
    fclose(f);
    box_asset_declarations(world, dir, &out);
    test_int(ecs_vec_count(&out), 2);
    test_str(ecs_vec_get_t(&out, AssetDeclaration, 0)->path, "Bb");
    test_str(ecs_vec_get_t(&out, AssetDeclaration, 1)->path, "Cc");
    ecs_ptr_fini(world, ecs_id(AssetDeclaration), ecs_vec_get_t(&out, AssetDeclaration, 0));
    ecs_ptr_fini(world, ecs_id(AssetDeclaration), ecs_vec_get_t(&out, AssetDeclaration, 1));
    ecs_vec_clear(&out);

    remove(file);
    box_asset_declarations(world, dir, &out);
    test_int(ecs_vec_count(&out), 0);
    rmdir(dir);

    ecs_vec_fini_t(NULL, &out, AssetDeclaration);
    ecs_os_free(file);

    ecs_fini(world);
}

void Asset_declarations_of_file(void) {
    // asset/declarations
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_vec_t out;
    ecs_vec_init_t(NULL, &out, AssetDeclaration, 0);
    box_asset_declarations(world, "test/assets/asset/nested/barrel.flecs", &out);
    test_int(ecs_vec_count(&out), 1);
    AssetDeclaration *d = ecs_vec_first(&out);
    test_str(d->path, "props.Barrel");
    test_str(d->file, "test/assets/asset/nested/barrel.flecs");
    ecs_ptr_fini(world, ecs_id(AssetDeclaration), d);
    ecs_vec_clear(&out);

    box_asset_declarations(world, "test/assets/asset", &out);
    test_int(ecs_vec_count(&out), 4);
    for (int32_t i = 0; i < ecs_vec_count(&out); i ++) {
        ecs_ptr_fini(world, ecs_id(AssetDeclaration), ecs_vec_get_t(&out, AssetDeclaration, i));
    }

    ecs_vec_fini_t(NULL, &out, AssetDeclaration);

    ecs_fini(world);
}

void Asset_declarations_of_loaded_script(void) {
    // asset/declarations
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    char dir[] = "/tmp/box_asset_XXXXXX";
    test_assert(mkdtemp(dir) != NULL);
    char *file = flecs_asprintf("%s/a.flecs", dir);
    FILE *f = fopen(file, "w");
    fputs("prefab A {}\n", f);
    fclose(f);
    ecs_entity_t s = ecs_script(world, { .filename = file });
    test_assert(s != 0);

    ecs_vec_t out;
    ecs_vec_init_t(NULL, &out, AssetDeclaration, 0);
    box_asset_declarations(world, dir, &out);
    test_int(ecs_vec_count(&out), 1);
    test_str(ecs_vec_first_t(&out, AssetDeclaration)->path, "A");
    ecs_ptr_fini(world, ecs_id(AssetDeclaration), ecs_vec_first(&out));
    ecs_vec_clear(&out);

    test_int(ecs_script_update(world, s, 0, "\n\nprefab A {}\ntemplate B {}\n"), 0);
    box_asset_declarations(world, dir, &out);
    test_int(ecs_vec_count(&out), 2);
    test_str(ecs_vec_get_t(&out, AssetDeclaration, 0)->path, "A");
    test_int(ecs_vec_get_t(&out, AssetDeclaration, 0)->line, 3);
    test_str(ecs_vec_get_t(&out, AssetDeclaration, 1)->path, "B");
    for (int32_t i = 0; i < ecs_vec_count(&out); i ++) {
        ecs_ptr_fini(world, ecs_id(AssetDeclaration), ecs_vec_get_t(&out, AssetDeclaration, i));
    }

    ecs_vec_fini_t(NULL, &out, AssetDeclaration);
    remove(file);
    rmdir(dir);
    ecs_os_free(file);

    ecs_fini(world);
}

void Asset_declarations_create_no_entities(void) {
    // asset/declarations
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ecs_progress(world, 0);
    int32_t before = ecs_count_id(world, ecs_pair(EcsChildOf, EcsWildcard));

    ecs_vec_t out;
    ecs_vec_init_t(NULL, &out, AssetDeclaration, 0);
    box_asset_declarations(world, "test/assets/asset", &out);
    test_int(ecs_vec_count(&out), 4);
    for (int32_t i = 0; i < ecs_vec_count(&out); i ++) {
        ecs_ptr_fini(world, ecs_id(AssetDeclaration), ecs_vec_get_t(&out, AssetDeclaration, i));
    }

    ecs_vec_fini_t(NULL, &out, AssetDeclaration);
    test_assert(ecs_lookup(world, "Lamp") == 0);
    test_assert(ecs_lookup(world, "Crate") == 0);
    test_assert(ecs_lookup(world, "props") == 0);
    test_int(ecs_count_id(world, ecs_pair(EcsChildOf, EcsWildcard)), before);

    ecs_fini(world);
}

void Asset_preview_entity_per_declaration(void) {
    // asset/preview
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);

    ecs_entity_t a = box_asset_preview(world, "test/assets/asset/props.flecs", "Lamp");
    ecs_entity_t b = box_asset_preview(world, "test/assets/asset/props.flecs", "Lamp");
    ecs_entity_t c = box_asset_preview(world, "test/assets/asset/props.flecs", "Crate");
    test_assert(a != 0);
    test_assert(a == b);
    test_assert(a != c);
    test_assert(ecs_has_pair(world, a, EcsChildOf, ecs_lookup(world, BOX_ASSET_PREVIEWS)));
    test_str(ecs_get(world, a, AssetPreview)->path, "Lamp");
    test_int(ecs_get(world, a, AssetPreviewStatus)->state, LoadPending);

    ecs_value_t v = {0};
    test_assert(ecs_expr_run(world,
        "box.asset.preview(\"test/assets/asset/props.flecs\", \"Crate\")", &v, NULL) != NULL);
    test_uint(*(ecs_entity_t*)v.ptr, c);
    ecs_ptr_free(world, v.type, v.ptr);

    ecs_fini(world);
    box_render_null_free(null);
}

void Asset_preview_scene_of_unloaded_template(void) {
    // asset/preview
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);
    char dir[] = "/tmp/box_asset_XXXXXX";
    test_assert(mkdtemp(dir) != NULL);
    char *file = flecs_asprintf("%s/props.flecs", dir);
    FILE *f = fopen(file, "w");
    fputs("using box.transform\nusing box.geometry\n\ntemplate Lamp {\n  prop height: f32 = 2\n\n"
        "  pole {\n    Position: {0, height / 2, 0}\n    Box: {0.1, height, 0.1}\n  }\n\n"
        "  shade {\n    Position: {0, height, 0}\n    Box: {0.5, 0.3, 0.5}\n  }\n}\n\n"
        "prefab Crate {\n  Box: {1, 1, 1}\n}\n", f);
    fclose(f);
    char *cache = flecs_asprintf("%s/" BOX_ASSET_PREVIEW_DIR, dir);
    ecs_progress(world, 0);
    int32_t roots = ecs_count(world, Scene);

    box_asset_preview(world, file, "Lamp");
    ecs_progress(world, 0);
    test_int(ecs_count(world, Scene), roots + 1);
    test_assert(ecs_lookup(world, "Lamp") == 0);
    test_assert(ecs_lookup(world, "pole") == 0);

    ecs_entity_t scenes = ecs_lookup(world, "box.asset.scenes");
    test_assert(scenes != 0);
    ecs_entity_t root = 0;
    ecs_iter_t it = ecs_children(world, scenes);
    while (ecs_children_next(&it)) {
        for (int32_t i = 0; i < it.count; i ++) {
            if (ecs_has(world, it.entities[i], Scene)) {
                root = it.entities[i];
            }
        }
    }

    test_assert(root != 0);
    int32_t boxes = 0;
    ecs_iter_t q = ecs_each(world, Box);
    while (ecs_each_next(&q)) {
        Box *b = ecs_field(&q, Box, 0);
        for (int32_t i = 0; i < q.count; i ++) {
            test_assert(ecs_has_pair(world, q.entities[i], EcsChildOf, EcsWildcard));
            test_assert(!ecs_has_pair(world, q.entities[i], EcsIsA, EcsWildcard));
            if (b[i].y == 2.0f) {
                test_flt(ecs_get(world, q.entities[i], Position)->y, 1.0f);
            }

            boxes ++;
        }
    }

    test_int(boxes, 2);

    ecs_fini(world);
    box_render_null_free(null);
    remove(file);
    rmdir(cache);
    rmdir(dir);
    ecs_os_free(cache);
    ecs_os_free(file);
}

void Asset_preview_scene_of_loaded_prefab(void) {
    // asset/preview
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);
    char dir[] = "/tmp/box_asset_XXXXXX";
    test_assert(mkdtemp(dir) != NULL);
    char *file = flecs_asprintf("%s/props.flecs", dir);
    FILE *f = fopen(file, "w");
    fputs("using box.transform\nusing box.geometry\n\ntemplate Lamp {\n  prop height: f32 = 2\n\n"
        "  pole {\n    Position: {0, height / 2, 0}\n    Box: {0.1, height, 0.1}\n  }\n\n"
        "  shade {\n    Position: {0, height, 0}\n    Box: {0.5, 0.3, 0.5}\n  }\n}\n\n"
        "prefab Crate {\n  Box: {1, 1, 1}\n}\n", f);
    fclose(f);
    char *cache = flecs_asprintf("%s/" BOX_ASSET_PREVIEW_DIR, dir);
    test_assert(ecs_script_run_file(world, file) == 0);
    ecs_entity_t crate = ecs_lookup(world, "Crate");
    test_assert(crate != 0);
    ecs_progress(world, 0);

    box_asset_preview(world, file, "Crate");
    ecs_progress(world, 0);

    int32_t copies = 0;
    ecs_iter_t q = ecs_each(world, Box);
    while (ecs_each_next(&q)) {
        for (int32_t i = 0; i < q.count; i ++) {
            if (q.entities[i] != crate) {
                test_assert(!ecs_has_pair(world, q.entities[i], EcsIsA, crate));
                test_assert(!ecs_has_id(world, q.entities[i], EcsPrefab));
                test_assert(ecs_owns(world, q.entities[i], Box));
                copies ++;
            }
        }
    }

    test_int(copies, 1);
    test_int(ecs_count_id(world, ecs_pair(EcsIsA, crate)), 0);

    ecs_fini(world);
    box_render_null_free(null);
    remove(file);
    rmdir(cache);
    rmdir(dir);
    ecs_os_free(cache);
    ecs_os_free(file);
}

void Asset_preview_nothing_to_draw(void) {
    // asset/preview
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);

    ecs_entity_t p = box_asset_preview(world, "test/assets/asset/props.flecs", "Marker");
    for (int32_t i = 0; i < 10; i ++) {
        ecs_progress(world, 0);
    }

    const AssetPreviewStatus *s = ecs_get(world, p, AssetPreviewStatus);
    test_int(s->state, LoadFailed);
    test_str(s->error, "it has nothing to draw");
    test_int(ecs_count(world, Scene), 0);

    ecs_fini(world);
    box_render_null_free(null);
}

void Asset_preview_material_on_sphere(void) {
    // asset/preview
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);

    char dir[] = "/tmp/box_asset_XXXXXX";
    test_assert(mkdtemp(dir) != NULL);
    char *file = flecs_asprintf("%s/materials.flecs", dir);
    FILE *f = fopen(file, "w");
    fputs("using box.material\n\nprefab Brick {\n  Rgb: {200, 80, 40}\n}\n", f);
    fclose(f);
    char *cache = flecs_asprintf("%s/" BOX_ASSET_PREVIEW_DIR, dir);

    ecs_entity_t p = box_asset_preview(world, file, "Brick");
    int32_t spheres = 0;
    for (int32_t i = 0; i < 6 && !spheres; i ++) {
        ecs_progress(world, 0);
        spheres = ecs_count(world, Sphere);
    }

    test_int(spheres, 1);
    ecs_iter_t it = ecs_each(world, Sphere);
    while (ecs_each_next(&it)) {
        test_int(ecs_get(world, it.entities[0], Rgb)->r, 200);
        test_assert(ecs_owns(world, it.entities[0], Rgb));
    }

    test_int(ecs_get(world, p, AssetPreviewStatus)->state, LoadPending);

    ecs_fini(world);
    box_render_null_free(null);
    remove(file);
    rmdir(cache);
    rmdir(dir);
    ecs_os_free(cache);
    ecs_os_free(file);
}

void Asset_preview_unknown_declaration(void) {
    // asset/preview
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);
    asset_errors = 0;
    ecs_os_api_log_t prev = ecs_os_api.log_;
    ecs_os_api.log_ = asset_count_errors;

    ecs_entity_t p = box_asset_preview(world, "test/assets/asset/props.flecs", "Nope");
    ecs_entity_t q = box_asset_preview(world, "test/assets/asset/broken.flecs", "Broken");
    for (int32_t i = 0; i < 3; i ++) {
        ecs_progress(world, 0);
    }

    ecs_os_api.log_ = prev;
    test_int(asset_errors, 0);
    test_int(ecs_get(world, p, AssetPreviewStatus)->state, LoadFailed);
    test_int(ecs_get(world, q, AssetPreviewStatus)->state, LoadFailed);
    test_assert(ecs_get(world, q, AssetPreviewStatus)->error != NULL);

    ecs_fini(world);
    box_render_null_free(null);
}

void Asset_preview_remaps_nested_refs(void) {
    // asset/preview
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);

    box_asset_preview(world, "test/assets/preview/texture_refs.flecs", "Crates");
    ecs_progress(world, 0);
    test_assert(ecs_lookup(world, "a_0") == 0);

    int32_t albedos = 0;
    ecs_iter_t it = ecs_each(world, TextureGen);
    while (ecs_each_next(&it)) {
        TextureGen *g = ecs_field(&it, TextureGen, 0);
        for (int32_t i = 0; i < it.count; i ++) {
            const char *name = ecs_get_name(world, it.entities[i]);
            if (!name || name[0] != 'a') {
                continue;
            }

            char expect[16];
            snprintf(expect, sizeof(expect), "h_%s", name + 2);
            test_assert(g[i].source != 0);
            test_assert(ecs_is_alive(world, g[i].source));
            test_assert(ecs_has(world, g[i].source, TextureGen));
            test_str(ecs_get_name(world, g[i].source), expect);
            test_assert(ecs_get_parent(world, g[i].source) ==
                ecs_get_parent(world, it.entities[i]));
            albedos ++;
        }
    }

    test_int(albedos, 8);

    ecs_fini(world);
    box_render_null_free(null);
}
