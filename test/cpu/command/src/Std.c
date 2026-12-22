/**
 * @file Std.c
 * @brief Tests for the box.std script library: string methods, reflection and files.
 */

#include <box.h>
#include <bake_test.h>
#include <string.h>
#include <math.h>
#include "../../../../src/posix.h"

static int std_sets = 0;

static void Std_on_set(ecs_iter_t *it) {
    std_sets += it->count;
}

void Std_string_methods(void) {
    // std/string
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    const char *exprs[][2] = {
        { "\"Hello\".upper()", "HELLO" },
        { "\"Hello\".lower()", "hello" },
        { "\"  a b \".trim()", "a b" },
        { "\"box.editor\".sub(4, 10)", "editor" },
        { "\"a/b/c\".replace(\"/\", \".\")", "a.b.c" },
        { "box.std.str.join(\"a,b,c\".split(\",\"), \"-\")", "a-b-c" },
        { "box.std.str.number(0.4000000060, 4)", "0.4" },
        { "box.std.str.quote(\"a b\")", "\"a b\"" },
        { "box.std.str.quote(\"a\\\"b\")", "\"a\\\"b\"" }
    };

    for (int32_t i = 0; i < (int32_t)(sizeof(exprs) / sizeof(exprs[0])); i ++) {
        ecs_value_t v = {0};
        test_assert(ecs_expr_run(world, exprs[i][0], &v, NULL) != NULL);
        test_assert(v.type == ecs_id(ecs_string_t));
        test_str(*(char**)v.ptr, exprs[i][1]);
        ecs_ptr_free(world, v.type, v.ptr);
    }

    const char *checks[] = {
        "\"Hello\".len() == 5",
        "\"Hello\".contains(\"ell\")",
        "!\"Hello\".contains(\"xyz\")",
        "\"Hello\".find(\"l\") == 2",
        "\"Hello\".rfind(\"l\") == 3",
        "\"Hello\".starts_with(\"He\")",
        "\"Hello\".ends_with(\"lo\")",
        "\"1.5\".is_number()",
        "!\"abc\".is_number()",
        "\"1.5\".to_number() == 1.5",
        "\"a,b,c\".split(\",\").count() == 3"
    };

    for (int32_t i = 0; i < (int32_t)(sizeof(checks) / sizeof(checks[0])); i ++) {
        ecs_value_t v = {0};
        test_assert(ecs_expr_run(world, checks[i], &v, NULL) != NULL);
        test_assert(v.type == ecs_id(ecs_bool_t));
        test_bool(*(bool*)v.ptr, true);
        ecs_ptr_free(world, v.type, v.ptr);
    }

    ecs_fini(world);
}

void Std_reflect_get(void) {
    // std/reflect
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t e = ecs_entity(world, { .name = "e" });
    ecs_set(world, e, Position, {1, 2, 3});

    ecs_value_t v = {0};
    test_assert(ecs_expr_run(world,
        "box.std.reflect.get(e, box.transform.Position, \"y\")", &v, NULL) != NULL);
    test_str(*(char**)v.ptr, "2");
    ecs_ptr_free(world, v.type, v.ptr);

    v = (ecs_value_t){0};
    test_assert(ecs_expr_run(world,
        "box.std.reflect.get(e, box.transform.Position, \"nope\")", &v, NULL) != NULL);
    test_str(*(char**)v.ptr, "");
    ecs_ptr_free(world, v.type, v.ptr);

    v = (ecs_value_t){0};
    test_assert(ecs_expr_run(world,
        "box.std.reflect.members(box.transform.Position).count() == 3 && "
        "box.std.reflect.kind(box.transform.Position) == \"struct\" && "
        "box.std.reflect.alive(e) && box.std.reflect.ids(e).count() > 0", &v, NULL) != NULL);
    test_bool(*(bool*)v.ptr, true);
    ecs_ptr_free(world, v.type, v.ptr);

    ecs_fini(world);
}

void Std_reflect_owns(void) {
    // std/reflect
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t base = ecs_entity(world, { .name = "base" });
    ecs_add_id(world, base, EcsPrefab);
    ecs_set(world, base, Rgb, {10, 20, 30});
    ecs_entity_t e = ecs_entity(world, { .name = "e" });
    ecs_add_pair(world, e, EcsIsA, base);

    ecs_value_t v = {0};
    test_assert(ecs_expr_run(world,
        "e.has(box.material.Rgb) && !box.std.reflect.owns(e, box.material.Rgb) && "
        "box.std.reflect.owns(base, box.material.Rgb) && "
        "!box.std.reflect.owns(e, box.transform.Position)", &v, NULL) != NULL);
    test_bool(*(bool*)v.ptr, true);
    ecs_ptr_free(world, v.type, v.ptr);

    ecs_set(world, e, Rgb, {1, 2, 3});

    v = (ecs_value_t){0};
    test_assert(ecs_expr_run(world, "box.std.reflect.owns(e, box.material.Rgb)", &v, NULL) != NULL);
    test_bool(*(bool*)v.ptr, true);
    ecs_ptr_free(world, v.type, v.ptr);

    ecs_fini(world);
}

void Std_reflect_unique_name(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t parent = ecs_entity(world, { .name = "parent" });
    ecs_entity(world, { .name = "cube", .parent = parent });
    ecs_entity(world, { .name = "cube_2", .parent = parent });
    ecs_entity(world, { .name = "light" });

    const char *exprs[][2] = {
        { "box.std.reflect.unique_name(parent, \"cube\")", "cube_3" },
        { "box.std.reflect.unique_name(parent, \"light\")", "light" },
        { "box.std.reflect.unique_name(0, \"light\")", "light_2" },
        { "box.std.reflect.unique_name(0, \"cube\")", "cube" },
        { "box.std.reflect.unique_name(0, \"parent\")", "parent_2" },
        { "box.std.reflect.unique_name(0, \"Prefab\")", "Prefab_2" }
    };

    for (int32_t i = 0; i < (int32_t)(sizeof(exprs) / sizeof(exprs[0])); i ++) {
        ecs_value_t v = {0};
        test_assert(ecs_expr_run(world, exprs[i][0], &v, NULL) != NULL);
        test_assert(v.type == ecs_id(ecs_string_t));
        test_str(*(char**)v.ptr, exprs[i][1]);
        ecs_ptr_free(world, v.type, v.ptr);
    }

    ecs_fini(world);
}

void Std_reflect_unique_name_reactive(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t text = ecs_struct(world, {
        .entity = ecs_entity(world, { .name = "Text" }),
        .members = {{ "value", ecs_id(ecs_string_t) }}
    });

    ecs_entity_t parent = ecs_entity(world, { .name = "parent" });
    ecs_entity_t cube = ecs_entity(world, { .name = "cube", .parent = parent });

    ecs_entity_t s = ecs_script(world, {
        .entity = ecs_entity(world, { .name = "view" }),
        .code =
            "using box.std\n"
            "template Names {\n"
            "  out { Text: {reflect.unique_name(parent, \"cube\")} }\n"
            "}\n"
            "n { Names: {} }\n"
    });
    test_assert(s != 0);

    ecs_entity_t out = ecs_lookup(world, "n.out");
    test_assert(out != 0);
    test_str(*(char**)ecs_get_id(world, out, text), "cube_2");

    ecs_entity_t cube_2 = ecs_entity(world, { .name = "cube_2", .parent = parent });
    test_str(*(char**)ecs_get_id(world, out, text), "cube_3");

    ecs_delete(world, cube);
    test_str(*(char**)ecs_get_id(world, out, text), "cube");

    ecs_set_name(world, cube_2, "cube");
    test_str(*(char**)ecs_get_id(world, out, text), "cube_2");

    ecs_fini(world);
}

void Std_reflect_path_name(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t parent = ecs_entity(world, { .name = "parent" });
    ecs_entity(world, { .name = "child", .parent = parent });
    ecs_entity_t gone = ecs_new(world);
    ecs_delete(world, gone);

    ecs_script_vars_t *vars = ecs_script_vars_init(world);
    *(ecs_entity_t*)ecs_script_vars_define(vars, "gone", ecs_entity_t)->value.ptr = gone;
    *(ecs_entity_t*)ecs_script_vars_define(vars, "anon", ecs_entity_t)->value.ptr =
        ecs_new(world);

    const char *exprs[][2] = {
        { "box.std.reflect.path_of(parent.child)", "parent.child" },
        { "box.std.reflect.name_of(parent.child)", "child" },
        { "box.std.reflect.path_of(parent)", "parent" },
        { "box.std.reflect.path_of(gone)", "" },
        { "box.std.reflect.name_of(gone)", "" },
        { "box.std.reflect.path_of(0)", "" },
        { "box.std.reflect.name_of(anon)", "" }
    };

    for (int32_t i = 0; i < (int32_t)(sizeof(exprs) / sizeof(exprs[0])); i ++) {
        ecs_value_t v = {0};
        test_assert(ecs_expr_run(world, exprs[i][0], &v,
            &(ecs_expr_eval_desc_t){ .vars = vars }) != NULL);
        test_assert(v.type == ecs_id(ecs_string_t));
        test_str(*(char**)v.ptr, exprs[i][1]);
        ecs_ptr_free(world, v.type, v.ptr);
    }

    ecs_script_vars_fini(vars);
    ecs_fini(world);
}

void Std_reflect_path_reactive(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t text = ecs_struct(world, {
        .entity = ecs_entity(world, { .name = "Text" }),
        .members = {{ "value", ecs_id(ecs_string_t) }}
    });

    ecs_entity_t parent = ecs_entity(world, { .name = "parent" });
    ecs_entity_t child = ecs_entity(world, { .name = "child", .parent = parent });

    ecs_entity_t s = ecs_script(world, {
        .entity = ecs_entity(world, { .name = "view" }),
        .code =
            "using box.std\n"
            "template Paths {\n"
            "  prop e: entity = 0\n"
            "  path { Text: {reflect.path_of(e)} }\n"
            "  name { Text: {reflect.name_of(e)} }\n"
            "}\n"
            "n { Paths: {e: parent.child} }\n"
    });
    test_assert(s != 0);

    ecs_entity_t path = ecs_lookup(world, "n.path");
    ecs_entity_t name = ecs_lookup(world, "n.name");
    test_assert(path != 0);
    test_assert(name != 0);
    test_str(*(char**)ecs_get_id(world, path, text), "parent.child");
    test_str(*(char**)ecs_get_id(world, name, text), "child");

    ecs_set_name(world, parent, "root");
    test_str(*(char**)ecs_get_id(world, path, text), "root.child");

    ecs_set_name(world, child, "kid");
    test_str(*(char**)ecs_get_id(world, path, text), "root.kid");
    test_str(*(char**)ecs_get_id(world, name, text), "kid");

    ecs_delete(world, child);
    test_str(*(char**)ecs_get_id(world, path, text), "");
    test_str(*(char**)ecs_get_id(world, name, text), "");

    ecs_fini(world);
}

void Std_reflect_within(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t a = ecs_entity(world, { .name = "a" });
    ecs_entity_t b = ecs_entity(world, { .name = "b", .parent = a });
    ecs_entity(world, { .name = "c", .parent = b });
    ecs_entity(world, { .name = "d" });
    ecs_entity_t gone = ecs_new(world);
    ecs_delete(world, gone);

    ecs_script_vars_t *vars = ecs_script_vars_init(world);
    *(ecs_entity_t*)ecs_script_vars_define(vars, "gone", ecs_entity_t)->value.ptr = gone;

    const char *checks[] = {
        "box.std.reflect.within(a, a)",
        "box.std.reflect.within(a.b.c, a)",
        "box.std.reflect.within(a.b.c, a.b)",
        "!box.std.reflect.within(a, a.b)",
        "!box.std.reflect.within(d, a)",
        "!box.std.reflect.within(0, a)",
        "!box.std.reflect.within(a, 0)",
        "!box.std.reflect.within(gone, a)"
    };

    for (int32_t i = 0; i < (int32_t)(sizeof(checks) / sizeof(checks[0])); i ++) {
        ecs_value_t v = {0};
        test_assert(ecs_expr_run(world, checks[i], &v,
            &(ecs_expr_eval_desc_t){ .vars = vars }) != NULL);
        test_assert(v.type == ecs_id(ecs_bool_t));
        test_bool(*(bool*)v.ptr, true);
        ecs_ptr_free(world, v.type, v.ptr);
    }

    ecs_script_vars_fini(vars);
    ecs_fini(world);
}

void Std_color_round_trip(void) {
    for (int32_t r = 0; r < 256; r += 3) {
        for (int32_t g = 0; g < 256; g += 3) {
            for (int32_t b = 0; b < 256; b += 3) {
                rgba c = { (uint8_t)r, (uint8_t)g, (uint8_t)b, 77 };
                rgba v = box_std_from_hsv(box_std_hsv(c), 77);
                rgba l = box_std_from_hsl(box_std_hsl(c), 77);
                if (memcmp(&v, &c, sizeof(rgba)) || memcmp(&l, &c, sizeof(rgba))) {
                    printf("%d %d %d\n", r, g, b);
                }

                test_assert(!memcmp(&v, &c, sizeof(rgba)));
                test_assert(!memcmp(&l, &c, sizeof(rgba)));
            }
        }
    }

    for (int32_t i = 0; i <= 20; i ++) {
        for (int32_t j = 0; j <= 20; j ++) {
            StdHsv hsv = { 0.37f, i / 20.0f, j / 20.0f };
            StdHsv back = box_std_hsl_hsv(box_std_hsv_hsl(hsv));
            test_flt(back.h, hsv.h);
            test_assert(fabsf(back.v - hsv.v) < 1e-5f);
            if (hsv.v > 0) {
                test_assert(fabsf(back.s - hsv.s) < 1e-5f);
            }

            StdHsl hsl = { 0.81f, i / 20.0f, j / 20.0f };
            StdHsl again = box_std_hsv_hsl(box_std_hsl_hsv(hsl));
            test_assert(fabsf(again.l - hsl.l) < 1e-5f);
            if (hsl.l > 0 && hsl.l < 1) {
                test_assert(fabsf(again.s - hsl.s) < 1e-5f);
            }
        }
    }
}

void Std_color_known_values(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    const char *checks[] = {
        "box.std.color.hsv({255, 0, 0, 255}).h == 0 && box.std.color.hsv({255, 0, 0, 255}).s == 1",
        "box.std.color.hsv({255, 0, 0, 255}).v == 1",
        "flecs.script.math.abs(box.std.color.hsv({0, 0, 255, 255}).h - 2.0 / 3) < 0.0001",
        "flecs.script.math.abs(box.std.color.hsl({255, 128, 0, 255}).h - 30.0 / 360) < 0.001",
        "box.std.color.hsl({255, 128, 0, 255}).s == 1",
        "flecs.script.math.abs(box.std.color.hsl({255, 128, 0, 255}).l - 0.5) < 0.002",
        "box.std.color.hsl({255, 255, 255, 255}).l == 1 && box.std.color.hsl({0, 0, 0, 0}).l == 0",
        "box.std.color.hsv({128, 128, 128, 255}).s == 0",
        "box.std.color.hex(box.std.color.from_hsl({h: 0.5, s: 1, l: 0.25}), true) == \"#008080FF\"",
        "box.std.color.hex(box.std.color.from_hsv({h: 1, s: 1, v: 1}), false) == \"#FF0000\"",
        "box.std.color.hex(box.std.color.from_hsv({h: -0.5, s: 1, v: 1}), false) == \"#00FFFF\"",
        "box.std.color.hsv_hsl({h: 0.2, s: 0, v: 1}).l == 1",
        "box.std.color.hsl_hsv({h: 0.2, s: 1, l: 0.5}).s == 1",
        "box.std.color.hsl_hsv({h: 0.2, s: 1, l: 0.5}).v == 1"
    };

    for (int32_t i = 0; i < (int32_t)(sizeof(checks) / sizeof(checks[0])); i ++) {
        ecs_value_t v = {0};
        test_assert(ecs_expr_run(world, checks[i], &v, NULL) != NULL);
        test_assert(v.type == ecs_id(ecs_bool_t));
        if (!*(bool*)v.ptr) {
            printf("%s\n", checks[i]);
        }

        test_bool(*(bool*)v.ptr, true);
        ecs_ptr_free(world, v.type, v.ptr);
    }

    ecs_fini(world);
}

void Std_color_hex(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    const char *texts[][2] = {
        { "box.std.color.hex({255, 170, 0, 128}, true)", "#FFAA0080" },
        { "box.std.color.hex({255, 170, 0, 128}, false)", "#FFAA00" },
        { "box.std.color.hex(box.std.color.parse(\"#FFAA00\", {1, 2, 3, 40}), true)",
            "#FFAA0028" },
        { "box.std.color.hex(box.std.color.parse(\"ffaa0080\", {1, 2, 3, 40}), true)",
            "#FFAA0080" },
        { "box.std.color.hex(box.std.color.parse(\" #fa0 \", {1, 2, 3, 40}), true)",
            "#FFAA0028" },
        { "box.std.color.hex(box.std.color.parse(\"#fa08\", {1, 2, 3, 40}), true)",
            "#FFAA0088" },
        { "box.std.color.hex(box.std.color.parse(\"#FFAA0\", {1, 2, 3, 40}), true)",
            "#01020328" },
        { "box.std.color.hex(box.std.color.parse(\"#GGAA00\", {1, 2, 3, 40}), true)",
            "#01020328" },
        { "box.std.color.hex(box.std.color.parse(\"\", {1, 2, 3, 40}), true)", "#01020328" },
        { "box.std.color.hex(box.std.color.parse(\"#\", {1, 2, 3, 40}), true)", "#01020328" }
    };

    for (int32_t i = 0; i < (int32_t)(sizeof(texts) / sizeof(texts[0])); i ++) {
        ecs_value_t v = {0};
        test_assert(ecs_expr_run(world, texts[i][0], &v, NULL) != NULL);
        test_assert(v.type == ecs_id(ecs_string_t));
        test_str(*(char**)v.ptr, texts[i][1]);
        ecs_ptr_free(world, v.type, v.ptr);
    }

    char out[10];
    box_std_hex((rgba){ 1, 35, 69, 103 }, true, out);
    test_str(out, "#01234567");
    rgba parsed = box_std_parse_hex("#01234567", (rgba){0});
    test_int(parsed.r, 1);
    test_int(parsed.g, 35);
    test_int(parsed.b, 69);
    test_int(parsed.a, 103);

    ecs_fini(world);
}

void Std_reflect_find(void) {
    // std/reflect
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t tag = ecs_entity(world, { .name = "Tag" });
    ecs_entity_t alpha = ecs_entity(world, { .name = "Alpha" });
    ecs_add_id(world, alpha, tag);
    ecs_entity_t beta = ecs_entity(world, { .name = "beta" });
    ecs_add_id(world, beta, tag);
    ecs_entity_t inner = ecs_entity(world, { .name = "ALPHA_2", .parent = alpha });
    ecs_add_id(world, inner, tag);
    ecs_entity(world, { .name = "alphabet" });
    ecs_add_id(world, ecs_new(world), tag);

    ecs_value_t v = {0};
    test_assert(ecs_expr_run(world,
        "box.std.reflect.find(\"Tag\", \"alpha\", 10).count() == 2 && "
        "box.std.reflect.find(\"Tag\", \"alpha\", 10).contains(Alpha) && "
        "box.std.reflect.find(\"Tag\", \"alpha\", 10).contains(Alpha.ALPHA_2) && "
        "box.std.reflect.find(\"Tag\", \"ETA\", 10).count() == 1 && "
        "box.std.reflect.find(\"Tag\", \"ETA\", 10).contains(beta) && "
        "box.std.reflect.find(\"Tag\", \"\", 10).count() == 3 && "
        "box.std.reflect.find(\"Tag\", \"a\", 1).count() == 1 && "
        "box.std.reflect.find(\"Tag\", \"a\", 0).count() == 0 && "
        "box.std.reflect.find(\"Tag\", \"gamma\", 10).count() == 0", &v, NULL) != NULL);
    test_bool(*(bool*)v.ptr, true);
    ecs_ptr_free(world, v.type, v.ptr);

    ecs_fini(world);
}

void Std_reflect_ancestors(void) {
    // std/reflect
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t p = ecs_entity(world, { .name = "p" });
    ecs_entity_t c = ecs_entity(world, { .name = "c", .parent = p });
    ecs_entity(world, { .name = "g", .parent = c });
    ecs_entity(world, { .name = "h", .parent = c });
    ecs_entity(world, { .name = "r" });

    ecs_value_t v = {0};
    test_assert(ecs_expr_run(world,
        "box.std.reflect.ancestors([p.c.g, r]).count() == 2 && "
        "box.std.reflect.ancestors([p.c.g, r]).first() == p.c && "
        "box.std.reflect.ancestors([p.c.g, r]).last() == p && "
        "box.std.reflect.ancestors([p.c.g, p.c.h, p.c]).count() == 2 && "
        "box.std.reflect.ancestors([r]).count() == 0", &v, NULL) != NULL);
    test_bool(*(bool*)v.ptr, true);
    ecs_ptr_free(world, v.type, v.ptr);

    ecs_fini(world);
}

void Std_reflect_children(void) {
    // std/reflect
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity(world, { .name = "Marker" });
    ecs_entity_t moved = ecs_entity(world, { .name = "Moved" });
    ecs_delete(world, ecs_new(world));
    ecs_entity_t p = ecs_entity(world, { .name = "p" });
    test_assert(p != (uint32_t)p);
    ecs_entity_t z = ecs_entity(world, { .name = "z", .parent = p });

    ecs_entity_t s = ecs_script(world, {
        .entity = ecs_entity(world, { .name = "scene" }),
        .code =
            "p {\n"
            "  Marker\n"
            "  c {}\n"
            "  a {}\n"
            "  b {}\n"
            "}\n"
            "q { Marker }\n"
            "o {\n"
            "  flecs.core.OrderedChildren\n"
            "  y {}\n"
            "  x {}\n"
            "}\n"
    });
    test_assert(s != 0);

    ecs_entity_t a = ecs_lookup(world, "p.a"), b = ecs_lookup(world, "p.b");
    ecs_entity_t c = ecs_lookup(world, "p.c"), q = ecs_lookup(world, "q");
    ecs_entity_t o = ecs_lookup(world, "o");
    ecs_entity_t x = ecs_lookup(world, "o.x"), y = ecs_lookup(world, "o.y");
    test_assert(a != 0 && b != 0 && c != 0 && q != 0 && x != 0 && y != 0);
    ecs_add_id(world, c, moved);
    ecs_add_id(world, p, moved);
    ecs_set_child_order(world, o, (ecs_entity_t[]){ x, y }, 2);

    ecs_value_t v = {0};
    test_assert(ecs_expr_run(world, "box.std.reflect.children(p, \"\")", &v, NULL) != NULL);
    test_int(ecs_vec_count(v.ptr), 4);
    test_uint(ecs_vec_get_t(v.ptr, ecs_entity_t, 0)[0], c);
    test_uint(ecs_vec_get_t(v.ptr, ecs_entity_t, 1)[0], a);
    test_uint(ecs_vec_get_t(v.ptr, ecs_entity_t, 2)[0], b);
    test_uint(ecs_vec_get_t(v.ptr, ecs_entity_t, 3)[0], z);
    ecs_ptr_free(world, v.type, v.ptr);

    v = (ecs_value_t){0};
    test_assert(ecs_expr_run(world, "box.std.reflect.children(p, \"Moved\")", &v, NULL) != NULL);
    test_int(ecs_vec_count(v.ptr), 1);
    test_uint(ecs_vec_get_t(v.ptr, ecs_entity_t, 0)[0], c);
    ecs_ptr_free(world, v.type, v.ptr);

    v = (ecs_value_t){0};
    test_assert(ecs_expr_run(world, "box.std.reflect.children(0, \"Marker\")", &v, NULL) != NULL);
    test_int(ecs_vec_count(v.ptr), 2);
    test_uint(ecs_vec_get_t(v.ptr, ecs_entity_t, 0)[0], p);
    test_uint(ecs_vec_get_t(v.ptr, ecs_entity_t, 1)[0], q);
    ecs_ptr_free(world, v.type, v.ptr);

    v = (ecs_value_t){0};
    test_assert(ecs_expr_run(world, "box.std.reflect.children(o, \"\")", &v, NULL) != NULL);
    test_int(ecs_vec_count(v.ptr), 2);
    test_uint(ecs_vec_get_t(v.ptr, ecs_entity_t, 0)[0], x);
    test_uint(ecs_vec_get_t(v.ptr, ecs_entity_t, 1)[0], y);
    ecs_ptr_free(world, v.type, v.ptr);

    ecs_fini(world);
}

void Std_reflect_inline_array(void) {
    // std/reflect
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t tex = ecs_entity(world, { .name = "tex" });
    ecs_entity_t e = ecs_entity(world, { .name = "e" });
    ecs_set(world, e, TextureBlend, {0});

    ecs_value_t v = {0};
    test_assert(ecs_expr_run(world,
        "box.std.reflect.set(e, box.material.texture.Blend, \"layers[2]\", \"tex\")",
        &v, NULL) != NULL);
    test_bool(*(bool*)v.ptr, true);
    ecs_ptr_free(world, v.type, v.ptr);
    test_uint(ecs_get(world, e, TextureBlend)->layers[2], tex);
    test_uint(ecs_get(world, e, TextureBlend)->layers[1], 0);

    v = (ecs_value_t){0};
    test_assert(ecs_expr_run(world,
        "box.std.reflect.get(e, box.material.texture.Blend, \"layers[2]\")", &v, NULL) != NULL);
    test_str(*(char**)v.ptr, "tex");
    ecs_ptr_free(world, v.type, v.ptr);

    v = (ecs_value_t){0};
    test_assert(ecs_expr_run(world,
        "box.std.reflect.get(e, box.material.texture.Blend, \"layers[4]\")", &v, NULL) != NULL);
    test_str(*(char**)v.ptr, "");
    ecs_ptr_free(world, v.type, v.ptr);

    v = (ecs_value_t){0};
    test_assert(ecs_expr_run(world,
        "box.std.reflect.get(e, box.material.texture.Blend, \"contrast[0]\")", &v, NULL) != NULL);
    test_str(*(char**)v.ptr, "");
    ecs_ptr_free(world, v.type, v.ptr);

    ecs_fini(world);
}

void Std_reflect_default(void) {
    // std/reflect
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_value_t v = {0};
    test_assert(ecs_expr_run(world,
        "box.std.reflect.default(box.material.PbrMaterial, \"roughness\")", &v, NULL) != NULL);
    test_str(*(char**)v.ptr, "1");
    ecs_ptr_free(world, v.type, v.ptr);

    v = (ecs_value_t){0};
    test_assert(ecs_expr_run(world,
        "box.std.reflect.default(box.material.texture.Mapping, \"mode\")", &v, NULL) != NULL);
    test_str(*(char**)v.ptr, "MappingUv");
    ecs_ptr_free(world, v.type, v.ptr);

    v = (ecs_value_t){0};
    test_assert(ecs_expr_run(world,
        "box.std.reflect.default(box.material.PbrTextures, \"albedo\")", &v, NULL) != NULL);
    test_str(*(char**)v.ptr, "");
    ecs_ptr_free(world, v.type, v.ptr);

    v = (ecs_value_t){0};
    test_assert(ecs_expr_run(world,
        "box.std.reflect.default(box.material.PbrMaterial, \"nope\")", &v, NULL) != NULL);
    test_str(*(char**)v.ptr, "");
    ecs_ptr_free(world, v.type, v.ptr);

    ecs_fini(world);
}

void Std_reflect_set(void) {
    // std/reflect
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t e = ecs_entity(world, { .name = "e" });
    ecs_set(world, e, Position, {1, 2, 3});
    ecs_observer(world, {
        .query.terms = {{ ecs_id(Position) }},
        .events = { EcsOnSet },
        .callback = Std_on_set
    });

    std_sets = 0;
    ecs_value_t v = {0};
    test_assert(ecs_expr_run(world,
        "box.std.reflect.set(e, box.transform.Position, \"y\", \"5\")", &v, NULL) != NULL);
    test_bool(*(bool*)v.ptr, true);
    ecs_ptr_free(world, v.type, v.ptr);
    test_int(std_sets, 1);
    test_flt(ecs_get(world, e, Position)->x, 1);
    test_flt(ecs_get(world, e, Position)->y, 5);
    test_flt(ecs_get(world, e, Position)->z, 3);

    v = (ecs_value_t){0};
    test_assert(ecs_expr_run(world,
        "box.std.reflect.set(e, box.transform.Position, \"\", \"\\{7, 8, 9}\")", &v, NULL) != NULL);
    test_bool(*(bool*)v.ptr, true);
    ecs_ptr_free(world, v.type, v.ptr);
    test_flt(ecs_get(world, e, Position)->x, 7);
    test_flt(ecs_get(world, e, Position)->z, 9);

    v = (ecs_value_t){0};
    test_assert(ecs_expr_run(world,
        "box.std.reflect.set(e, box.transform.Position, \"nope\", \"5\")", &v, NULL) != NULL);
    test_bool(*(bool*)v.ptr, false);
    ecs_ptr_free(world, v.type, v.ptr);
    test_int(std_sets, 2);

    ecs_fini(world);
}

void Std_reflect_set_template(void) {
    // std/reflect
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    test_int(ecs_script_run(world, "std_template",
        "using box.transform\n"
        "template Tower {\n"
        "  prop height: f32 = 3\n"
        "  shaft { Position: {0, height, 0} }\n"
        "}\n"
        "Tower t(height: 4)\n", NULL), 0);

    ecs_value_t v = {0};
    test_assert(ecs_expr_run(world,
        "box.std.reflect.set(t, Tower, \"height\", \"6\")", &v, NULL) != NULL);
    test_bool(*(bool*)v.ptr, true);
    ecs_ptr_free(world, v.type, v.ptr);

    ecs_entity_t shaft = ecs_lookup(world, "t.shaft");
    test_assert(shaft != 0);
    test_flt(ecs_get(world, shaft, Position)->y, 6);

    ecs_fini(world);
}

void Std_fs(void) {
    // std/fs
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_singleton_set(world, App, { .headless = true, .frames = 1, .cpu_budget = 100 });
    const char *dir = ecs_singleton_get(world, AppStatus)->tmp_dir;
    test_assert(dir != NULL);
    const char *checks[] = {
        "box.std.fs.write(\"%s/std_fs.txt\", \"one two\")",
        "box.std.fs.exists(\"%s/std_fs.txt\")",
        "!box.std.fs.exists(\"%s/std_none.txt\")",
        "box.std.fs.read(\"%s/std_fs.txt\") == \"one two\"",
        "box.std.fs.list(\"%s\").any((f) -> { f.name == \"std_fs.txt\" && !f.dir })"
    };

    ecs_value_t v = {0};
    for (int32_t i = 0; i < (int32_t)(sizeof(checks) / sizeof(checks[0])); i ++) {
        char *expr = flecs_asprintf(checks[i], dir);
        v = (ecs_value_t){0};
        test_assert(ecs_expr_run(world, expr, &v, NULL) != NULL);
        test_assert(v.type == ecs_id(ecs_bool_t));
        test_bool(*(bool*)v.ptr, true);
        ecs_ptr_free(world, v.type, v.ptr);
        ecs_os_free(expr);
    }

    v = (ecs_value_t){0};
    test_assert(ecs_expr_run(world,
        "box.std.fs.base(\"a/b/c.flecs\") == \"c.flecs\" && "
        "box.std.fs.stem(\"a/b/c.flecs\") == \"c\" && "
        "box.std.fs.ext(\"a/b/c.flecs\") == \"flecs\" && "
        "box.std.fs.dir(\"a/b/c.flecs\") == \"a/b\"", &v, NULL) != NULL);
    test_bool(*(bool*)v.ptr, true);
    ecs_ptr_free(world, v.type, v.ptr);

    ecs_fini(world);
}

void Std_fs_within(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    const char *checks[] = {
        "box.std.fs.within(\"a/b\", \"a/b\")",
        "box.std.fs.within(\"a/b/c.flecs\", \"a/b\")",
        "box.std.fs.within(\"a/b/c/d\", \"a\")",
        "!box.std.fs.within(\"a/bc\", \"a/b\")",
        "!box.std.fs.within(\"a\", \"a/b\")",
        "!box.std.fs.within(\"b/a\", \"a\")",
        "box.std.fs.within(\"/a\", \"\")",
        "!box.std.fs.within(\"a\", \"\")"
    };

    for (int32_t i = 0; i < (int32_t)(sizeof(checks) / sizeof(checks[0])); i ++) {
        ecs_value_t v = {0};
        test_assert(ecs_expr_run(world, checks[i], &v, NULL) != NULL);
        test_assert(v.type == ecs_id(ecs_bool_t));
        test_bool(*(bool*)v.ptr, true);
        ecs_ptr_free(world, v.type, v.ptr);
    }

    ecs_fini(world);
}

void Std_fs_mkdir(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_singleton_set(world, App, { .headless = true, .frames = 1, .cpu_budget = 100 });
    const char *dir = ecs_singleton_get(world, AppStatus)->tmp_dir;
    test_assert(dir != NULL);
    const char *checks[][2] = {
        { "box.std.fs.mkdir(\"%s/made\")", "true" },
        { "box.std.fs.list(\"%s\").any((f) -> { f.name == \"made\" && f.dir })", "true" },
        { "box.std.fs.mkdir(\"%s/made\")", "false" },
        { "box.std.fs.mkdir(\"%s/none/made\")", "false" },
        { "box.std.fs.write(\"%s/made/a.txt\", \"a\")", "true" }
    };

    for (int32_t i = 0; i < (int32_t)(sizeof(checks) / sizeof(checks[0])); i ++) {
        char *expr = flecs_asprintf(checks[i][0], dir);
        ecs_value_t v = {0};
        test_assert(ecs_expr_run(world, expr, &v, NULL) != NULL);
        test_assert(v.type == ecs_id(ecs_bool_t));
        test_bool(*(bool*)v.ptr, !strcmp(checks[i][1], "true"));
        ecs_ptr_free(world, v.type, v.ptr);
        ecs_os_free(expr);
    }

    ecs_fini(world);
}

void Std_fs_rename(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_singleton_set(world, App, { .headless = true, .frames = 1, .cpu_budget = 100 });
    const char *dir = ecs_singleton_get(world, AppStatus)->tmp_dir;
    test_assert(dir != NULL);
    const char *checks[][2] = {
        { "box.std.fs.write(\"%s/a.txt\", \"one\")", "true" },
        { "box.std.fs.write(\"%s/b.txt\", \"two\")", "true" },
        { "box.std.fs.rename(\"%s/a.txt\", \"%s/c.txt\")", "true" },
        { "!box.std.fs.exists(\"%s/a.txt\")", "true" },
        { "box.std.fs.read(\"%s/c.txt\") == \"one\"", "true" },
        { "box.std.fs.rename(\"%s/c.txt\", \"%s/b.txt\")", "false" },
        { "box.std.fs.read(\"%s/b.txt\") == \"two\"", "true" },
        { "box.std.fs.rename(\"%s/none.txt\", \"%s/d.txt\")", "false" },
        { "box.std.fs.mkdir(\"%s/dir\")", "true" },
        { "box.std.fs.write(\"%s/dir/e.txt\", \"three\")", "true" },
        { "box.std.fs.rename(\"%s/dir\", \"%s/moved\")", "true" },
        { "box.std.fs.read(\"%s/moved/e.txt\") == \"three\"", "true" }
    };

    for (int32_t i = 0; i < (int32_t)(sizeof(checks) / sizeof(checks[0])); i ++) {
        char *expr = flecs_asprintf(checks[i][0], dir, dir);
        ecs_value_t v = {0};
        test_assert(ecs_expr_run(world, expr, &v, NULL) != NULL);
        test_assert(v.type == ecs_id(ecs_bool_t));
        test_bool(*(bool*)v.ptr, !strcmp(checks[i][1], "true"));
        ecs_ptr_free(world, v.type, v.ptr);
        ecs_os_free(expr);
    }

    ecs_fini(world);
}

void Std_fs_copy(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_singleton_set(world, App, { .headless = true, .frames = 1, .cpu_budget = 100 });
    const char *dir = ecs_singleton_get(world, AppStatus)->tmp_dir;
    test_assert(dir != NULL);
    const char *checks[][2] = {
        { "box.std.fs.write(\"%s/a.txt\", \"one\")", "true" },
        { "box.std.fs.copy(\"%s/a.txt\", \"%s/b.txt\")", "true" },
        { "box.std.fs.read(\"%s/b.txt\") == \"one\"", "true" },
        { "box.std.fs.read(\"%s/a.txt\") == \"one\"", "true" },
        { "box.std.fs.copy(\"%s/a.txt\", \"%s/b.txt\")", "false" },
        { "box.std.fs.mkdir(\"%s/dir\")", "true" },
        { "box.std.fs.mkdir(\"%s/dir/sub\")", "true" },
        { "box.std.fs.write(\"%s/dir/sub/c.txt\", \"two\")", "true" },
        { "box.std.fs.copy(\"%s/dir\", \"%s/copy\")", "true" },
        { "box.std.fs.read(\"%s/copy/sub/c.txt\") == \"two\"", "true" },
        { "box.std.fs.exists(\"%s/dir/sub/c.txt\")", "true" },
        { "box.std.fs.copy(\"%s/none\", \"%s/other\")", "false" }
    };

    for (int32_t i = 0; i < (int32_t)(sizeof(checks) / sizeof(checks[0])); i ++) {
        char *expr = flecs_asprintf(checks[i][0], dir, dir);
        ecs_value_t v = {0};
        test_assert(ecs_expr_run(world, expr, &v, NULL) != NULL);
        test_assert(v.type == ecs_id(ecs_bool_t));
        test_bool(*(bool*)v.ptr, !strcmp(checks[i][1], "true"));
        ecs_ptr_free(world, v.type, v.ptr);
        ecs_os_free(expr);
    }

    ecs_fini(world);
}

void Std_fs_remove(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_singleton_set(world, App, { .headless = true, .frames = 1, .cpu_budget = 100 });
    const char *dir = ecs_singleton_get(world, AppStatus)->tmp_dir;
    test_assert(dir != NULL);
    const char *checks[][2] = {
        { "box.std.fs.write(\"%s/a.txt\", \"one\")", "true" },
        { "box.std.fs.remove(\"%s/a.txt\")", "true" },
        { "box.std.fs.exists(\"%s/a.txt\")", "false" },
        { "box.std.fs.remove(\"%s/a.txt\")", "false" },
        { "box.std.fs.mkdir(\"%s/dir\")", "true" },
        { "box.std.fs.mkdir(\"%s/dir/sub\")", "true" },
        { "box.std.fs.write(\"%s/dir/sub/b.txt\", \"two\")", "true" },
        { "box.std.fs.remove(\"%s/dir\")", "true" },
        { "box.std.fs.exists(\"%s/dir\")", "false" },
        { "box.std.fs.exists(\"%s\")", "true" }
    };

    for (int32_t i = 0; i < (int32_t)(sizeof(checks) / sizeof(checks[0])); i ++) {
        char *expr = flecs_asprintf(checks[i][0], dir);
        ecs_value_t v = {0};
        test_assert(ecs_expr_run(world, expr, &v, NULL) != NULL);
        test_assert(v.type == ecs_id(ecs_bool_t));
        test_bool(*(bool*)v.ptr, !strcmp(checks[i][1], "true"));
        ecs_ptr_free(world, v.type, v.ptr);
        ecs_os_free(expr);
    }

    ecs_fini(world);
}

void Std_fs_relative(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    char cwd[4096];
    test_assert(getcwd(cwd, sizeof(cwd)) != NULL);
    char *found = box_app_locate("include/box.h");
    char *dir = found[0] == '/' ? ecs_os_strdup(found) : flecs_asprintf("%s/%s", cwd, found);
    dir[strlen(dir) - strlen("/include/box.h")] = '\0';
    const char *checks[][2] = {
        { "box.std.fs.relative(\"%s/include/./box.h\")", "include/box.h" },
        { "box.std.fs.relative(\"include//box.h\")", "include/box.h" },
        { "box.std.fs.relative(\"\")", "" }
    };

    for (int32_t i = 0; i < (int32_t)(sizeof(checks) / sizeof(checks[0])); i ++) {
        char *expr = flecs_asprintf(checks[i][0], dir);
        ecs_value_t v = {0};
        test_assert(ecs_expr_run(world, expr, &v, NULL) != NULL);
        test_assert(v.type == ecs_id(ecs_string_t));
        test_str(*(char**)v.ptr, checks[i][1]);
        ecs_ptr_free(world, v.type, v.ptr);
        ecs_os_free(expr);
    }

    ecs_os_free(dir);
    ecs_os_free(found);
    ecs_fini(world);
}

void Std_spatial_bounds(void) {
    // spatial/bounds
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t scene = ecs_entity(world, { .name = "scene" });
    ecs_add(world, scene, Scene);
    ecs_entity_t parent = ecs_entity(world, { .name = "scene.parent" });
    ecs_set(world, parent, Position, {10, 0, 0});
    ecs_entity_t a = ecs_entity(world, { .name = "scene.parent.a" });
    ecs_set(world, a, Position, {0, 1, 0});
    ecs_set(world, a, Box, {2, 2, 2});
    ecs_entity_t b = ecs_entity(world, { .name = "scene.parent.b" });
    ecs_set(world, b, Position, {4, 0, 0});
    ecs_set(world, b, Box, {2, 2, 2});
    ecs_entity_t empty = ecs_entity(world, { .name = "scene.empty" });
    ecs_set(world, empty, Position, {1, 2, 3});
    ecs_progress(world, 0);
    ecs_progress(world, 0);

    ecs_value_t v = {0};
    test_assert(ecs_expr_run(world, "box.spatial.bounds(scene.parent)", &v, NULL) != NULL);
    test_assert(v.type == ecs_id(WorldBounds));
    const WorldBounds *wb = v.ptr;
    test_bool(wb->valid, true);
    test_flt(wb->min[0], 9);
    test_flt(wb->min[1], -1);
    test_flt(wb->max[0], 15);
    test_flt(wb->max[1], 2);
    ecs_ptr_free(world, v.type, v.ptr);

    v = (ecs_value_t){0};
    test_assert(ecs_expr_run(world, "box.spatial.bounds(scene.empty)", &v, NULL) != NULL);
    wb = v.ptr;
    test_bool(wb->valid, true);
    test_flt(wb->min[0], 1);
    test_flt(wb->max[2], 3);
    ecs_ptr_free(world, v.type, v.ptr);

    ecs_fini(world);
}

void Std_reflect_value_member(void) {
    // std/reflect
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    typedef struct {
        ecs_value_t v;
    } Holder;

    ecs_entity_t holder = ecs_struct(world, {
        .entity = ecs_entity(world, { .name = "Holder" }),
        .members = {{ "v", ecs_id(ecs_value_t) }}
    });

    ecs_entity_t e = ecs_entity(world, { .name = "e" });
    Holder h = { .v = ecs_value_new(world, ecs_id(ecs_i64_t)) };
    *(int64_t*)h.v.ptr = 4;
    ecs_set_id(world, e, holder, sizeof(Holder), &h);
    ecs_value_fini(world, &h.v);

    char *text = NULL;
    ecs_value_t v = { .type = ecs_id(ecs_string_t), .ptr = &text };
    test_assert(ecs_expr_run(world, "box.std.reflect.get(e, Holder, \"v.f32\")", &v, NULL));
    test_str(text, "");
    ecs_entity_t type = 0;
    ecs_value_t t = { .type = ecs_id(ecs_entity_t), .ptr = &type };
    test_assert(ecs_expr_run(world, "box.std.reflect.type(e, Holder, \"v.f32\")", &t, NULL));
    test_uint(type, ecs_id(ecs_f32_t));
    test_assert(ecs_expr_run(world, "box.std.reflect.type(e, Holder, \"v.Position.y\")", &t,
        NULL));
    test_uint(type, ecs_id(ecs_f64_t));
    test_int(*(int64_t*)((const Holder*)ecs_get_id(world, e, holder))->v.ptr, 4);

    bool ok = false;
    ecs_value_t b = { .type = ecs_id(ecs_bool_t), .ptr = &ok };
    test_assert(ecs_expr_run(world, "box.std.reflect.set(e, Holder, \"v.f32\", \"2.5\")", &b,
        NULL));
    test_bool(ok, true);
    const Holder *cur = ecs_get_id(world, e, holder);
    test_uint(cur->v.type, ecs_id(ecs_f32_t));
    test_flt(*(float*)cur->v.ptr, 2.5);
    test_assert(ecs_expr_run(world, "box.std.reflect.get(e, Holder, \"v.f32\")", &v, NULL));
    test_str(text, "2.5");

    test_assert(ecs_expr_run(world,
        "box.std.reflect.set(e, Holder, \"v.Position.y\", \"3\")", &b, NULL));
    test_bool(ok, true);
    cur = ecs_get_id(world, e, holder);
    test_uint(cur->v.type, ecs_id(Position));
    test_flt(((Position*)cur->v.ptr)->y, 3);
    test_assert(ecs_expr_run(world, "box.std.reflect.get(e, Holder, \"v.Position\")", &v, NULL));
    test_str(text, "{x: 0, y: 3, z: 0}");

    ecs_os_free(text);
    ecs_fini(world);
}

void Std_reflect_changed(void) {
    // std/reflect
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t e = ecs_entity(world, { .name = "e" });
    ecs_add_id(world, e, ecs_lookup(world, "box.interaction.Interaction"));

    bool ok = false;
    ecs_value_t b = { .type = ecs_id(ecs_bool_t), .ptr = &ok };
    test_assert(ecs_expr_run(world, "box.std.reflect.set(e, box.interaction.Interaction, \"\", "
        "\"\\{triggers: [\\{}], states: [\\{name: \\\"off\\\"}, \\{name: \\\"on\\\", set: "
        "[\\{member: \\\"y\\\", value: \\{f32: 1.5}}]}]}\")", &b, NULL));
    test_bool(ok, true);

    char *text = NULL;
    ecs_value_t v = { .type = ecs_id(ecs_string_t), .ptr = &text };
    test_assert(ecs_expr_run(world,
        "box.std.reflect.changed(e, box.interaction.Interaction, \"\")", &v, NULL));
    test_str(text, "{triggers: [{}], states: [{name: \"off\"}, {name: \"on\", set: "
        "[{member: \"y\", value: {f32: 1.5}}]}]}");
    test_assert(ecs_expr_run(world,
        "box.std.reflect.changed(e, box.interaction.Interaction, \"states[1].name\")", &v, NULL));
    test_str(text, "\"on\"");
    test_assert(ecs_expr_run(world,
        "box.std.reflect.changed(e, box.interaction.Interaction, \"triggers[0].action\")", &v,
        NULL));
    test_str(text, "0");

    test_assert(ecs_expr_run(world, "box.std.reflect.set(e, box.interaction.Interaction, "
        "\"triggers[0].extent.x\", \"2\")", &b, NULL));
    test_bool(ok, true);
    test_assert(ecs_expr_run(world,
        "box.std.reflect.changed(e, box.interaction.Interaction, \"triggers\")", &v, NULL));
    test_str(text, "[{extent: {x: 2}}]");

    ecs_os_free(text);
    ecs_fini(world);
}

void Std_reflect_changed_lines(void) {
    // std/reflect
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t text = ecs_struct(world, {
        .entity = ecs_entity(world, { .name = "Text" }),
        .members = {{ "value", ecs_id(ecs_string_t) }}
    });

    ecs_entity_t e = ecs_entity(world, { .name = "e" });
    ecs_add_id(world, e, text);
    char *s = NULL;
    ecs_value_t v = { .type = ecs_id(ecs_string_t), .ptr = &s };

    *(char**)ecs_ensure_id(world, e, text, sizeof(char*)) = ecs_os_strdup("\n  ..#\n  .##\n");
    test_assert(ecs_expr_run(world, "box.std.reflect.changed(e, Text, \"value\")", &v, NULL));
    test_str(s, "`\n  ..#\n  .##\n`");

    ecs_os_free(*(char**)ecs_ensure_id(world, e, text, sizeof(char*)));
    *(char**)ecs_ensure_id(world, e, text, sizeof(char*)) = ecs_os_strdup("a\\b\nc");
    test_assert(ecs_expr_run(world, "box.std.reflect.changed(e, Text, \"value\")", &v, NULL));
    test_str(s, "\"a\\\\b\\nc\"");

    ecs_os_free(*(char**)ecs_ensure_id(world, e, text, sizeof(char*)));
    *(char**)ecs_ensure_id(world, e, text, sizeof(char*)) = ecs_os_strdup("a`b\nc");
    test_assert(ecs_expr_run(world, "box.std.reflect.changed(e, Text, \"value\")", &v, NULL));
    test_str(s, "\"a`b\\nc\"");

    ecs_os_free(*(char**)ecs_ensure_id(world, e, text, sizeof(char*)));
    *(char**)ecs_ensure_id(world, e, text, sizeof(char*)) = ecs_os_strdup("one line");
    test_assert(ecs_expr_run(world, "box.std.reflect.changed(e, Text, \"value\")", &v, NULL));
    test_str(s, "\"one line\"");

    ecs_os_free(s);
    ecs_fini(world);
}

void Std_reflect_element_types(void) {
    // std/reflect
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_value_t v = {0};
    test_assert(ecs_expr_run(world, "box.std.reflect.element_types()", &v, NULL) != NULL);
    const ecs_entity_t *types = ecs_vec_first_t((ecs_vec_t*)v.ptr, ecs_entity_t);
    int32_t i, count = ecs_vec_count((ecs_vec_t*)v.ptr);
    bool key = false, trigger = false, position = false;
    for (i = 0; i < count; i ++) {
        key = key || types[i] == ecs_id(CurveKey);
        trigger = trigger || types[i] == ecs_id(InteractionTrigger);
        position = position || types[i] == ecs_id(Position);
    }

    test_bool(key, true);
    test_bool(trigger, true);
    test_bool(position, false);
    ecs_ptr_free(world, v.type, v.ptr);
    ecs_fini(world);
}

void Std_reflect_refs(void) {
    // std/reflect
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t s = ecs_script(world, {
        .entity = ecs_entity(world, { .name = "scene" }),
        .code =
            "using box.view\n"
            "using box.effects\n"
            "cam {}\n"
            "grade { ColorGrading: {} }\n"
            "prefab base {}\n"
            "v : base {\n"
            "  tone { Tonemap: {} }\n"
            "  View: {camera: cam, effects: [{effect: grade}, {effect: v.tone}]}\n"
            "}\n"
    });
    test_assert(s != 0);

    ecs_entity_t v = ecs_lookup(world, "v"), cam = ecs_lookup(world, "cam");
    ecs_entity_t grade = ecs_lookup(world, "grade"), tone = ecs_lookup(world, "v.tone");
    ecs_entity_t base = ecs_lookup(world, "base");
    test_assert(v != 0 && cam != 0 && grade != 0 && tone != 0 && base != 0);

    ecs_value_t r = {0};
    test_assert(ecs_expr_run(world, "box.std.reflect.refs(v, box.view.View)", &r, NULL) != NULL);
    const ecs_entity_t *refs = ecs_vec_first_t((ecs_vec_t*)r.ptr, ecs_entity_t);
    int32_t count = ecs_vec_count((ecs_vec_t*)r.ptr);
    test_int(count, 4);
    test_uint(refs[0], ecs_id(View));
    test_uint(refs[1], cam);
    test_uint(refs[2], grade);
    test_uint(refs[3], tone);
    ecs_ptr_free(world, r.type, r.ptr);

    ecs_script_vars_t *vars = ecs_script_vars_init(world);
    ecs_script_var_t *pair = ecs_script_vars_define(vars, "pair", ecs_id_t);
    *(ecs_id_t*)pair->value.ptr = ecs_pair(EcsIsA, base);
    r = (ecs_value_t){0};
    test_assert(ecs_expr_run(world, "box.std.reflect.refs(v, pair)", &r,
        &(ecs_expr_eval_desc_t){ .vars = vars }) != NULL);
    ecs_script_vars_fini(vars);
    refs = ecs_vec_first_t((ecs_vec_t*)r.ptr, ecs_entity_t);
    count = ecs_vec_count((ecs_vec_t*)r.ptr);
    test_int(count, 2);
    test_uint(refs[0], EcsIsA);
    test_uint(refs[1], base);
    ecs_ptr_free(world, r.type, r.ptr);

    r = (ecs_value_t){0};
    test_assert(ecs_expr_run(world, "box.std.reflect.refs(cam, box.view.View)", &r, NULL) != NULL);
    test_int(ecs_vec_count((ecs_vec_t*)r.ptr), 0);
    ecs_ptr_free(world, r.type, r.ptr);

    ecs_fini(world);
}

void Std_reflect_reactive(void) {
    // std/reflect
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t text = ecs_struct(world, {
        .entity = ecs_entity(world, { .name = "Text" }),
        .members = {{ "value", ecs_id(ecs_string_t) }}
    });

    ecs_entity_t e = ecs_entity(world, { .name = "e" });
    ecs_set(world, e, Position, {1, 2, 3});

    ecs_entity_t s = ecs_script(world, {
        .entity = ecs_entity(world, { .name = "view" }),
        .code =
            "using box.std\n"
            "const target: entity = e\n"
            "y { Text: {reflect.get(target, box.transform.Position, \"y\")} }\n"
            "ids { Text: {\"{reflect.ids(target).count()}\"} }\n"
            "alive { Text: {reflect.alive(target) ? \"yes\" : \"no\"} }\n"
    });
    test_assert(s != 0);

    ecs_entity_t y = ecs_lookup(world, "y");
    ecs_entity_t ids = ecs_lookup(world, "ids");
    ecs_entity_t alive = ecs_lookup(world, "alive");
    test_assert(y != 0);
    test_assert(ids != 0);
    test_assert(alive != 0);
    test_str(*(char**)ecs_get_id(world, y, text), "2");
    test_str(*(char**)ecs_get_id(world, alive, text), "yes");
    int32_t count = ecs_get_type(world, e)->count;
    char *str = flecs_asprintf("%d", count);
    test_str(*(char**)ecs_get_id(world, ids, text), str);
    ecs_os_free(str);

    ecs_set(world, e, Position, {1, 5, 3});
    test_str(*(char**)ecs_get_id(world, y, text), "5");

    ecs_remove(world, e, Position);
    test_str(*(char**)ecs_get_id(world, y, text), "");
    str = flecs_asprintf("%d", ecs_get_type(world, e)->count);
    test_str(*(char**)ecs_get_id(world, ids, text), str);
    ecs_os_free(str);

    ecs_set(world, e, Position, {1, 7, 3});
    test_str(*(char**)ecs_get_id(world, y, text), "7");
    str = flecs_asprintf("%d", ecs_get_type(world, e)->count);
    test_str(*(char**)ecs_get_id(world, ids, text), str);
    ecs_os_free(str);

    ecs_fini(world);
}

void Std_reflect_find_reactive(void) {
    // std/reflect
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t text = ecs_struct(world, {
        .entity = ecs_entity(world, { .name = "Text" }),
        .members = {{ "value", ecs_id(ecs_string_t) }}
    });

    ecs_entity_t tag = ecs_entity(world, { .name = "Tag" });
    ecs_entity_t alpha = ecs_entity(world, { .name = "alpha" });
    ecs_add_id(world, alpha, tag);

    ecs_entity_t s = ecs_script(world, {
        .entity = ecs_entity(world, { .name = "view" }),
        .code =
            "using box.std\n"
            "template Hits {\n"
            "  const hits = reflect.find(\"Tag\", \"al\", 10)\n"
            "  out { Text: {\"{hits.count()}\"} }\n"
            "}\n"
            "h { Hits: {} }\n"
    });
    test_assert(s != 0);

    ecs_entity_t out = ecs_lookup(world, "h.out");
    test_assert(out != 0);
    test_str(*(char**)ecs_get_id(world, out, text), "1");

    ecs_entity_t pal = ecs_entity(world, { .name = "pal" });
    test_str(*(char**)ecs_get_id(world, out, text), "1");

    ecs_add_id(world, pal, tag);
    test_str(*(char**)ecs_get_id(world, out, text), "2");

    ecs_set_name(world, alpha, "beta");
    test_str(*(char**)ecs_get_id(world, out, text), "1");

    ecs_set_name(world, alpha, "alpha");
    test_str(*(char**)ecs_get_id(world, out, text), "2");

    ecs_remove_id(world, pal, tag);
    test_str(*(char**)ecs_get_id(world, out, text), "1");

    ecs_delete(world, alpha);
    test_str(*(char**)ecs_get_id(world, out, text), "0");

    ecs_fini(world);
}

void Std_reflect_ancestors_reactive(void) {
    // std/reflect
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t text = ecs_struct(world, {
        .entity = ecs_entity(world, { .name = "Text" }),
        .members = {{ "value", ecs_id(ecs_string_t) }}
    });

    ecs_entity_t p = ecs_entity(world, { .name = "p" });
    ecs_entity_t q = ecs_entity(world, { .name = "q" });
    ecs_entity_t c = ecs_entity(world, { .name = "c", .parent = p });
    ecs_entity_t g = ecs_entity(world, { .name = "g", .parent = c });

    ecs_entity_t s = ecs_script(world, {
        .entity = ecs_entity(world, { .name = "view" }),
        .code =
            "using box.std\n"
            "template Above {\n"
            "  prop e: entity = 0\n"
            "  const above = reflect.ancestors([e])\n"
            "  out { Text: {\"{above.count()} {above.last().name()}\"} }\n"
            "}\n"
            "a { Above: {p.c.g} }\n"
    });
    test_assert(s != 0);

    ecs_entity_t out = ecs_lookup(world, "a.out");
    test_assert(out != 0);
    test_str(*(char**)ecs_get_id(world, out, text), "2 p");

    ecs_add_pair(world, c, EcsChildOf, q);
    test_str(*(char**)ecs_get_id(world, out, text), "2 q");

    ecs_add_pair(world, g, EcsChildOf, q);
    test_str(*(char**)ecs_get_id(world, out, text), "1 q");

    ecs_add_pair(world, q, EcsChildOf, p);
    test_str(*(char**)ecs_get_id(world, out, text), "2 p");

    ecs_fini(world);
}

void Std_world_transform_reactive(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t parent = ecs_entity(world, { .name = "parent" });
    ecs_set(world, parent, Position, {10, 0, 0});
    ecs_entity_t child = ecs_entity(world, { .name = "child" });
    ecs_add_pair(world, child, EcsChildOf, parent);
    ecs_set(world, child, Position, {2, 0, 0});
    ecs_entity_t script = ecs_script(world, { .code =
        "using box.transform\n"
        "const e = parent.child\n"
        "const p = box.transform.world(e).position\n"
        "result { Position: {p.x, p.y, p.z} }\n"
    });
    test_assert(script != 0);
    ecs_entity_t result = ecs_lookup(world, "result");
    test_assert(result != 0);
    test_flt(ecs_get(world, result, Position)->x, 12);

    ecs_get_mut(world, parent, Position)->x = 20;
    ecs_modified(world, parent, Position);
    test_flt(ecs_get(world, result, Position)->x, 22);

    ecs_set(world, parent, Scale, {2, 1, 1});
    test_flt(ecs_get(world, result, Position)->x, 24);
    ecs_set(world, parent, Rotation, {0, 0, GLM_PI_2f});
    test_flt(ecs_get(world, result, Position)->y, 4);

    ecs_entity_t manual = ecs_new(world);
    ecs_add(world, manual, ManualTransform);
    ecs_set(world, manual, WorldTransform, {
        .position = {30, 0, 0}, .basis = GLM_MAT3_IDENTITY_INIT
    });
    ecs_add_pair(world, child, EcsChildOf, manual);
    test_flt(ecs_get(world, result, Position)->x, 32);
    ecs_set(world, manual, WorldTransform, {
        .position = {40, 0, 0}, .basis = GLM_MAT3_IDENTITY_INIT
    });
    test_flt(ecs_get(world, result, Position)->x, 42);

    ecs_fini(world);
}

void Std_spatial_bounds_reactive(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t parent = ecs_entity(world, { .name = "parent" });
    ecs_set(world, parent, Position, {10, 0, 0});
    ecs_entity_t script = ecs_script(world, { .code =
        "using box.transform\n"
        "const e = parent\n"
        "const b = box.spatial.bounds(e)\n"
        "result { Position: {b.min.x, b.max.x, b.max.y} }\n"
    });
    test_assert(script != 0);
    ecs_entity_t result = ecs_lookup(world, "result");
    test_assert(result != 0);
    test_flt(ecs_get(world, result, Position)->x, 10);
    test_flt(ecs_get(world, result, Position)->y, 10);

    ecs_entity_t child = ecs_new(world);
    ecs_set(world, child, Position, {2, 0, 0});
    ecs_set(world, child, Box, {2, 2, 2});
    ecs_set(world, child, EcsParent, {parent});
    test_flt(ecs_get(world, result, Position)->x, 11);
    test_flt(ecs_get(world, result, Position)->y, 13);

    ecs_set(world, parent, Position, {20, 0, 0});
    test_flt(ecs_get(world, result, Position)->x, 21);
    ecs_set(world, child, Box, {4, 2, 2});
    test_flt(ecs_get(world, result, Position)->x, 20);
    test_flt(ecs_get(world, result, Position)->y, 24);
    ecs_entity_t other = ecs_new(world);
    ecs_set(world, child, EcsParent, {other});
    test_flt(ecs_get(world, result, Position)->y, 20);
    ecs_set(world, child, EcsParent, {parent});
    test_flt(ecs_get(world, result, Position)->y, 24);
    ecs_delete(world, child);
    test_flt(ecs_get(world, result, Position)->y, 20);

    ecs_fini(world);
}

void Std_spatial_flat_bounds(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t parent = ecs_entity(world, { .name = "parent" });
    ecs_set(world, parent, Position, {10, 0, 0});
    ecs_entity_t mesh = ecs_entity(world, { .name = "parent.mesh" });
    ecs_set(world, mesh, Position, {4, 0, 0});
    ecs_set(world, mesh, Box, {2, 2, 2});
    ecs_entity_t script = ecs_script(world, { .code =
        "using box.transform\n"
        "const e = parent\n"
        "const b = box.spatial.flat_bounds(e)\n"
        "const all = box.spatial.bounds(e)\n"
        "result { Position: {b.min.x, b.max.x, b.max.y} }\n"
        "all_result { Position: {all.min.x, all.max.x, all.max.y} }\n"
    });
    test_assert(script != 0);
    ecs_progress(world, 0);
    ecs_entity_t result = ecs_lookup(world, "result");
    ecs_entity_t all = ecs_lookup(world, "all_result");
    test_assert(result != 0);
    test_assert(all != 0);
    test_flt(ecs_get(world, result, Position)->x, 10);
    test_flt(ecs_get(world, result, Position)->y, 10);
    test_flt(ecs_get(world, result, Position)->z, 0);
    test_flt(ecs_get(world, all, Position)->y, 15);

    ecs_entity_t flat = ecs_entity(world, { .name = "parent.flat" });
    ecs_set(world, flat, Position, {-4, 0, 0});
    ecs_set(world, flat, Rect, {2, 4});
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_flt(ecs_get(world, result, Position)->x, 5);
    test_flt(ecs_get(world, result, Position)->y, 7);
    test_flt(ecs_get(world, result, Position)->z, 2);
    test_flt(ecs_get(world, all, Position)->x, 5);
    test_flt(ecs_get(world, all, Position)->y, 15);

    ecs_delete(world, flat);
    ecs_progress(world, 0);
    test_flt(ecs_get(world, result, Position)->x, 10);
    test_flt(ecs_get(world, result, Position)->y, 10);

    ecs_fini(world);
}

void Std_spatial_bounds_reactive_descendants(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t parent = ecs_entity(world, { .name = "parent" });
    ecs_set(world, parent, Position, {10, 0, 0});
    ecs_entity_t child = ecs_entity(world, { .name = "parent.child" });
    ecs_set(world, child, Position, {0, 0, 0});
    ecs_entity_t leaf = ecs_entity(world, { .name = "parent.child.leaf" });
    ecs_set(world, leaf, Position, {2, 0, 0});
    ecs_set(world, leaf, Box, {2, 2, 2});
    ecs_entity_t script = ecs_script(world, { .code =
        "using box.transform\n"
        "const e = parent\n"
        "const b = box.spatial.bounds(e)\n"
        "result { Position: {b.min.x, b.max.x, b.max.y} }\n"
    });
    test_assert(script != 0);
    ecs_entity_t result = ecs_lookup(world, "result");
    test_assert(result != 0);
    test_flt(ecs_get(world, result, Position)->x, 11);
    test_flt(ecs_get(world, result, Position)->y, 13);
    test_flt(ecs_get(world, result, Position)->z, 1);

    ecs_set(world, leaf, Position, {4, 0, 0});
    test_flt(ecs_get(world, result, Position)->x, 13);
    test_flt(ecs_get(world, result, Position)->y, 15);
    ecs_set(world, child, Position, {0, 3, 0});
    test_flt(ecs_get(world, result, Position)->z, 4);
    ecs_set(world, child, Scale, {2, 1, 1});
    test_flt(ecs_get(world, result, Position)->x, 16);
    test_flt(ecs_get(world, result, Position)->y, 20);

    ecs_add(world, child, SpatialIgnore);
    test_flt(ecs_get(world, result, Position)->x, 10);
    test_flt(ecs_get(world, result, Position)->y, 10);
    ecs_remove(world, child, SpatialIgnore);
    test_flt(ecs_get(world, result, Position)->y, 20);

    ecs_entity_t other = ecs_entity(world, { .name = "other" });
    ecs_add_pair(world, child, EcsChildOf, other);
    test_flt(ecs_get(world, result, Position)->y, 10);
    ecs_add_pair(world, child, EcsChildOf, parent);
    test_flt(ecs_get(world, result, Position)->y, 20);
    ecs_add_id(world, leaf, EcsPrefab);
    test_flt(ecs_get(world, result, Position)->y, 10);

    ecs_fini(world);
}

void Std_spatial_bounds_reactive_reads(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    ecs_entity_t parent = ecs_entity(world, { .name = "parent" });
    ecs_set(world, parent, Position, {10, 0, 0});
    ecs_entity_t child = ecs_new(world);
    ecs_add_pair(world, child, EcsChildOf, parent);
    ecs_set(world, child, Position, {0, 0, 0});
    ecs_set(world, child, Box, {2, 2, 2});
    ecs_entity_t script = ecs_script(world, { .code =
        "using box.transform\n"
        "const e = parent\n"
        "const b = box.spatial.bounds(e)\n"
        "result { Position: {b.min.x, b.max.x, b.max.y} }\n"
    });
    test_assert(script != 0);
    ecs_entity_t result = ecs_lookup(world, "result");
    test_assert(result != 0);
    test_flt(ecs_get(world, result, Position)->y, 11);
    int32_t observers = ecs_count_id(world, EcsObserver);

    for (int32_t i = 0; i < 16; i ++) {
        ecs_entity_t e = ecs_new(world);
        ecs_add_pair(world, e, EcsChildOf, child);
        ecs_set(world, e, Position, {(float)i, 0, 0});
        ecs_set(world, e, Box, {2, 2, 2});
    }

    test_flt(ecs_get(world, result, Position)->y, 26);
    test_int(ecs_count_id(world, EcsObserver), observers);

    ecs_fini(world);
}
