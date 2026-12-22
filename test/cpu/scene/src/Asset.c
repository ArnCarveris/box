/**
 * @file Asset.c
 * @brief Tests for the declarations listing of box.asset and the preview scenes it renders.
 */

#include <box.h>
#include <bake_test.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "../../../dirent_test.h"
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
    for (int32_t i = 0; i < 20 && ecs_count(world, Box) < 2; i ++) {
        ecs_progress(world, 0);
    }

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
    int32_t copies = 0;
    for (int32_t frame = 0; frame < 20 && !copies; frame ++) {
        ecs_progress(world, 0);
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
    for (int32_t i = 0; i < 20 && !spheres; i ++) {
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
    for (int32_t i = 0; i < 20; i ++) {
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
    for (int32_t i = 0; i < 20 && ecs_count(world, TextureGen) < 16; i ++) {
        ecs_progress(world, 0);
    }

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

void Asset_preview_context_of_including_scene(void) {
    // asset/preview
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);
    char dir[] = "/tmp/box_asset_XXXXXX";
    test_assert(mkdtemp(dir) != NULL);
    char *kit = flecs_asprintf("%s/kit", dir);
    test_assert(mkdir(kit, 0755) == 0);
    char *scene = flecs_asprintf("%s/scene.flecs", dir);
    char *materials = flecs_asprintf("%s/kit/materials.flecs", dir);
    char *props = flecs_asprintf("%s/kit/props.flecs", dir);
    FILE *f = fopen(scene, "w");
    fputs("include kit/materials\ninclude kit/props\n\nTree tree()\n", f);
    fclose(f);
    f = fopen(materials, "w");
    fputs("using box.geometry\n\nprefab Bark {\n  Box: {1, 2, 3}\n}\n", f);
    fclose(f);
    f = fopen(props, "w");
    fputs("using box.transform\n\ntemplate Tree {\n  trunk : Bark {\n"
        "    Position: {0, 1, 0}\n  }\n}\n", f);
    fclose(f);

    ecs_entity_t p = box_asset_preview(world, props, "Tree");
    int32_t trunks = 0;
    for (int32_t frame = 0; frame < 60 && !trunks; frame ++) {
        ecs_progress(world, 0);
        ecs_iter_t it = ecs_each(world, Box);
        while (ecs_each_next(&it)) {
            Box *b = ecs_field(&it, Box, 0);
            for (int32_t i = 0; i < it.count; i ++) {
                trunks += b[i].y == 2.0f && b[i].z == 3.0f;
            }
        }
    }

    test_int(trunks, 1);
    test_int(ecs_get(world, p, AssetPreviewStatus)->state, LoadPending);
    test_assert(ecs_lookup(world, "Bark") == 0);
    test_assert(ecs_lookup(world, "tree") == 0);

    ecs_fini(world);
    box_render_null_free(null);
    char *rm = flecs_asprintf("rm -rf %s", dir);
    test_int(system(rm), 0);
    ecs_os_free(rm);
    ecs_os_free(props);
    ecs_os_free(materials);
    ecs_os_free(scene);
    ecs_os_free(kit);
}

void Asset_preview_shown_first(void) {
    // asset/preview
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);
    char dir[] = "/tmp/box_asset_XXXXXX";
    test_assert(mkdtemp(dir) != NULL);
    char *file = flecs_asprintf("%s/kinds.flecs", dir);
    FILE *f = fopen(file, "w");
    fputs("using box.geometry\n\n", f);
    for (int32_t i = 0; i < 6; i ++) {
        fprintf(f, "template Kind%d {\n  Box: {%d, 1, 1}\n}\n\n", i, i + 1);
    }

    fclose(f);

    ecs_entity_t p[6];
    for (int32_t i = 0; i < 6; i ++) {
        char name[16];
        snprintf(name, sizeof(name), "Kind%d", i);
        p[i] = box_asset_preview(world, file, name);
    }

    ecs_entity_t tile = ecs_new(world);
    ecs_add_pair(world, tile, AssetShows, p[5]);
    int32_t first = 0, most = 0;
    for (int32_t frame = 0; frame < 60 && !first; frame ++) {
        int32_t before = ecs_count(world, Scene);
        ecs_progress(world, 0);
        if (ecs_count(world, Scene) - before > most) {
            most = ecs_count(world, Scene) - before;
        }

        ecs_iter_t it = ecs_each(world, Box);
        while (ecs_each_next(&it)) {
            Box *b = ecs_field(&it, Box, 0);
            for (int32_t i = 0; i < it.count; i ++) {
                first = first ? first : (int32_t)b[i].x;
            }
        }
    }

    test_int(first, 6);
    test_int(most, 1);

    ecs_fini(world);
    box_render_null_free(null);
    char *rm = flecs_asprintf("rm -rf %s", dir);
    test_int(system(rm), 0);
    ecs_os_free(rm);
    ecs_os_free(file);
}

void Asset_preview_scrolled_out_waits(void) {
    // asset/preview
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);
    char dir[] = "/tmp/box_asset_XXXXXX";
    test_assert(mkdtemp(dir) != NULL);
    char *file = flecs_asprintf("%s/kinds.flecs", dir);
    FILE *f = fopen(file, "w");
    fputs("using box.geometry\n\ntemplate Gone {\n  Box: {1, 1, 1}\n}\n\n"
        "template Kept {\n  Box: {2, 1, 1}\n}\n", f);
    fclose(f);

    ecs_entity_t gone = box_asset_preview(world, file, "Gone");
    ecs_entity_t kept = box_asset_preview(world, file, "Kept");
    ecs_entity_t a = ecs_new(world);
    ecs_entity_t b = ecs_new(world);
    ecs_add_pair(world, a, AssetShows, gone);
    ecs_add_pair(world, b, AssetShows, kept);
    ecs_progress(world, 0);
    ecs_delete(world, a);

    bool seen_gone = false, seen_kept = false;
    for (int32_t frame = 0; frame < 60; frame ++) {
        ecs_progress(world, 0);
        ecs_iter_t it = ecs_each(world, Box);
        while (ecs_each_next(&it)) {
            Box *box = ecs_field(&it, Box, 0);
            for (int32_t i = 0; i < it.count; i ++) {
                seen_gone |= box[i].x == 1.0f;
                seen_kept |= box[i].x == 2.0f;
            }
        }
    }

    test_assert(seen_kept);
    test_assert(!seen_gone);
    test_int(ecs_get(world, gone, AssetPreviewStatus)->state, LoadPending);

    ecs_entity_t c = ecs_new(world);
    ecs_add_pair(world, c, AssetShows, gone);
    for (int32_t frame = 0; frame < 60 && !seen_gone; frame ++) {
        ecs_progress(world, 0);
        ecs_iter_t it = ecs_each(world, Box);
        while (ecs_each_next(&it)) {
            Box *box = ecs_field(&it, Box, 0);
            for (int32_t i = 0; i < it.count; i ++) {
                seen_gone |= box[i].x == 1.0f;
            }
        }
    }

    test_assert(seen_gone);

    ecs_fini(world);
    box_render_null_free(null);
    char *rm = flecs_asprintf("rm -rf %s", dir);
    test_int(system(rm), 0);
    ecs_os_free(rm);
    ecs_os_free(file);
}

void Asset_preview_scrolled_out_render_stops(void) {
    // asset/preview
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);
    char dir[] = "/tmp/box_asset_XXXXXX";
    test_assert(mkdtemp(dir) != NULL);
    char *file = flecs_asprintf("%s/kinds.flecs", dir);
    FILE *f = fopen(file, "w");
    fputs("using box.geometry\n\ntemplate Big {\n  for i in 0..2000 {\n"
        "    \"part_{i}\" { Box: {1, 1, 1} }\n  }\n}\n\n"
        "template Small {\n  Box: {5, 1, 1}\n}\n", f);
    fclose(f);

    ecs_entity_t big = box_asset_preview(world, file, "Big");
    ecs_entity_t small = box_asset_preview(world, file, "Small");
    ecs_entity_t a = ecs_new(world);
    ecs_add_pair(world, a, AssetShows, big);
    for (int32_t frame = 0; frame < 20 && !ecs_count(world, Scene); frame ++) {
        ecs_progress(world, 0);
    }

    ecs_progress(world, 0);
    test_int(ecs_count(world, Scene), 1);
    ecs_entity_t root = 0;
    ecs_iter_t sit = ecs_each(world, Scene);
    while (ecs_each_next(&sit)) {
        root = sit.entities[0];
    }

    test_assert(ecs_count(world, Box) > 0);
    test_assert(ecs_count(world, Box) < 2000);

    ecs_delete(world, a);
    ecs_entity_t b = ecs_new(world);
    ecs_add_pair(world, b, AssetShows, small);
    bool seen_small = false;
    for (int32_t frame = 0; frame < 20 && !seen_small; frame ++) {
        ecs_progress(world, 0);
        ecs_iter_t it = ecs_each(world, Box);
        while (ecs_each_next(&it)) {
            Box *box = ecs_field(&it, Box, 0);
            for (int32_t i = 0; i < it.count; i ++) {
                seen_small |= box[i].x == 5.0f;
            }
        }
    }

    test_assert(seen_small);
    test_assert(!ecs_is_alive(world, root));
    test_int(ecs_count(world, Scene), 1);
    test_int(ecs_get(world, big, AssetPreviewStatus)->state, LoadPending);

    ecs_fini(world);
    box_render_null_free(null);
    char *rm = flecs_asprintf("rm -rf %s", dir);
    test_int(system(rm), 0);
    ecs_os_free(rm);
    ecs_os_free(file);
}

void Asset_preview_too_many_entities(void) {
    // asset/preview
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);
    char dir[] = "/tmp/box_asset_XXXXXX";
    test_assert(mkdtemp(dir) != NULL);
    char *file = flecs_asprintf("%s/city.flecs", dir);
    FILE *f = fopen(file, "w");
    fputs("using box.geometry\n\ntemplate City {\n  for i in 0..5000 {\n"
        "    \"house_{i}\" { Box: {1, 1, 1} }\n  }\n}\n", f);
    fclose(f);

    ecs_entity_t p = box_asset_preview(world, file, "City");
    for (int32_t frame = 0; frame < 20 &&
        ecs_get(world, p, AssetPreviewStatus)->state == LoadPending; frame ++)
    {
        ecs_progress(world, 0);
    }

    const AssetPreviewStatus *s = ecs_get(world, p, AssetPreviewStatus);
    test_int(s->state, LoadFailed);
    test_assert(s->error != NULL);
    test_assert(strstr(s->error, "4096") != NULL);
    test_int(ecs_count(world, Scene), 0);
    test_int(ecs_count(world, Box), 0);

    ecs_fini(world);
    box_render_null_free(null);
    char *rm = flecs_asprintf("rm -rf %s", dir);
    test_int(system(rm), 0);
    ecs_os_free(rm);
    ecs_os_free(file);
}

void Asset_preview_failure_kept(void) {
    // asset/preview
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_null_t *null = box_render_null_new();
    box_render_backend_t backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);
    char dir[] = "/tmp/box_asset_XXXXXX";
    test_assert(mkdtemp(dir) != NULL);
    char file[64];
    snprintf(file, sizeof(file), "%s/props.flecs", dir);
    FILE *f = fopen(file, "w");
    fputs("prefab Crate {}\n", f);
    fclose(f);

    ecs_entity_t p = box_asset_preview(world, file, "Nope");
    int32_t frames = 0;
    while (frames < 20 && ecs_get(world, p, AssetPreviewStatus)->state == LoadPending) {
        ecs_progress(world, 0);
        frames ++;
    }

    test_int(ecs_get(world, p, AssetPreviewStatus)->state, LoadFailed);
    ecs_fini(world);

    char cache[96];
    snprintf(cache, sizeof(cache), "%s/" BOX_ASSET_PREVIEW_DIR, dir);
    DIR *d = opendir(cache);
    int32_t kept = 0;
    struct dirent *entry;
    while (d && (entry = readdir(d))) {
        kept += entry->d_name[0] != '.';
    }

    if (d) {
        closedir(d);
    }

    test_int(kept, 1);
    box_render_null_free(null);

    world = ecs_init();
    ECS_IMPORT(world, Box);
    null = box_render_null_new();
    backend = box_render_null_backend(null);
    box_render_set_backend(world, &backend);
    p = box_asset_preview(world, file, "Nope");
    ecs_progress(world, 0);
    const AssetPreviewStatus *s = ecs_get(world, p, AssetPreviewStatus);
    test_int(s->state, LoadFailed);
    test_str(s->error, "the file does not declare it");

    ecs_fini(world);
    box_render_null_free(null);
    char *rm = flecs_asprintf("rm -rf %s", dir);
    test_int(system(rm), 0);
    ecs_os_free(rm);
}

void Asset_preview_meshes_of_own_world(void) {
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
    fputs("using box.geometry\n\nball { Sphere: {segments: 7, radius: 1} }\n"
        "ring { Torus: {} }\n\ntemplate Crate {\n  Box: {1, 2, 3}\n}\n", f);
    fclose(f);

    ecs_entity_t p = box_asset_preview(world, file, "Crate");
    for (int32_t frame = 0; frame < 200 &&
        ecs_get(world, p, AssetPreviewStatus)->state == LoadPending; frame ++)
    {
        ecs_progress(world, 0);
    }

    test_assert(ecs_get(world, p, AssetPreviewStatus)->state != LoadFailed);

    ecs_fini(world);
    box_render_null_free(null);
    char *rm = flecs_asprintf("rm -rf %s", dir);
    test_int(system(rm), 0);
    ecs_os_free(rm);
    ecs_os_free(file);
}

void Asset_preview_errors_of_other_world_kept(void) {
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
    fputs("using box.transform\n\ntemplate Face {\n"
        "  prop item: entity = 0\n\n  const at = item[Position]\n  Position: {at.x, 0, 0}\n}\n", f);
    fclose(f);

    asset_errors = 0;
    ecs_os_api_log_t prev = ecs_os_api.log_;
    ecs_os_api.log_ = asset_count_errors;
    ecs_entity_t p = box_asset_preview(world, file, "Face");
    for (int32_t frame = 0; frame < 200 &&
        ecs_get(world, p, AssetPreviewStatus)->state == LoadPending; frame ++)
    {
        ecs_progress(world, 0);
    }

    ecs_os_api.log_ = prev;
    test_int(asset_errors, 0);
    const AssetPreviewStatus *s = ecs_get(world, p, AssetPreviewStatus);
    test_int(s->state, LoadFailed);
    test_assert(s->error != NULL);
    test_assert(strstr(s->error, "invalid entity") != NULL);

    ecs_fini(world);
    box_render_null_free(null);
    char *rm = flecs_asprintf("rm -rf %s", dir);
    test_int(system(rm), 0);
    ecs_os_free(rm);
    ecs_os_free(file);
}

void Asset_preview_job_group(void) {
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
    fputs("prefab Crate {}\n", f);
    fclose(f);

    ecs_entity_t p = box_asset_preview(world, file, "Nope");
    for (int32_t frame = 0; frame < 20 &&
        ecs_get(world, p, AssetPreviewStatus)->state == LoadPending; frame ++)
    {
        ecs_progress(world, 0);
    }

    test_int(ecs_get(world, p, AssetPreviewStatus)->state, LoadFailed);
    ecs_progress(world, 0);
    ecs_entity_t group = box_task_group(world, "Rendering previews", false);
    test_assert(group != 0);
    const JobGroup *g = ecs_get(world, group, JobGroup);
    test_assert(g != NULL);
    test_int(g->state, JobFailed);
    test_int(g->submitted, 1);
    test_int(g->finished, 1);
    test_int(g->failed, 1);
    int32_t jobs = 0;
    ecs_iter_t it = ecs_children(world, group);
    while (ecs_children_next(&it)) {
        for (int32_t i = 0; i < it.count; i ++) {
            const Job *job = ecs_get(world, it.entities[i], Job);
            if (job && job->target == p) {
                test_int(job->state, JobFailed);
                test_str(job->error, "the file does not declare it");
                jobs ++;
            }
        }
    }

    test_int(jobs, 1);

    ecs_fini(world);
    box_render_null_free(null);
    char *rm = flecs_asprintf("rm -rf %s", dir);
    test_int(system(rm), 0);
    ecs_os_free(rm);
    ecs_os_free(file);
}
