/**
 * @file Hooks.c
 * @brief Tests that reflected components with owning members have copy, free and move hooks.
 */

#include <box.h>
#include <bake_test.h>

void Hooks_owning_components_have_hooks(void) {
    // engine_core/meta_hooks
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    ECS_IMPORT(world, BoxTexture);

    ecs_entity_t box = ecs_lookup(world, "box");
    test_assert(box != 0);

    /* The widget library is script: flecs generates the hooks of its template types, vectors of
     * strings included, so only the components of the C modules are checked */
    ecs_entity_t widgets = ecs_lookup(world, "box.widgets");

    int32_t owning = 0;
    ecs_iter_t it = ecs_each(world, EcsStruct);
    while (ecs_each_next(&it)) {
        const EcsStruct *st = ecs_field(&it, EcsStruct, 0);
        for (int32_t i = 0; i < it.count; i ++) {
            ecs_entity_t parent = ecs_get_parent(world, it.entities[i]);
            while (parent && parent != box && (!widgets || parent != widgets)) {
                parent = ecs_get_parent(world, parent);
            }

            if (!parent || parent == widgets) {
                continue;
            }

            const ecs_type_info_t *ti = ecs_get_type_info(world, it.entities[i]);
            test_assert(ti != NULL);
            const ecs_member_t *members = st[i].members.array;
            bool owns = false;
            for (int32_t m = 0; m < st[i].members.count; m ++) {
                const ecs_type_info_t *mti = ecs_get_type_info(world, members[m].type);
                owns |= mti && mti->hooks.dtor;
            }

            if (owns) {
                char *path = ecs_get_path(world, it.entities[i]);
                if (!ti->hooks.dtor || !ti->hooks.copy || !ti->hooks.move) {
                    test_str(path, NULL);
                }

                ecs_os_free(path);
                owning ++;
            }
        }
    }

    test_assert(owning > 0);

    ecs_fini(world);
}

void Hooks_owned_values_compare_by_content(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    const ecs_type_info_t *ti = ecs_get_type_info(world, ecs_id(Surface));
    test_assert(ti != NULL);
    test_assert(ti->hooks.equals != NULL);
    test_assert(!(ti->hooks.flags & ECS_TYPE_HOOK_EQUALS_ILLEGAL));

    char a_file[] = "frame.png", b_file[] = "frame.png", c_file[] = "other.png";
    Surface a = { .width = 10, .height = 20, .write_to_file = a_file };
    Surface b = { .width = 10, .height = 20, .write_to_file = b_file };
    Surface c = { .width = 10, .height = 20, .write_to_file = c_file };
    Surface d = { .width = 11, .height = 20, .write_to_file = a_file };
    Surface e = { .width = 10, .height = 20 };
    test_assert(ti->hooks.equals(&a, &b, ti));
    test_assert(!ti->hooks.equals(&a, &c, ti));
    test_assert(!ti->hooks.equals(&a, &d, ti));
    test_assert(!ti->hooks.equals(&a, &e, ti));
    test_assert(!ti->hooks.equals(&e, &a, ti));

    ti = ecs_get_type_info(world, ecs_id(Curve));
    test_assert(ti != NULL);
    test_assert(ti->hooks.equals != NULL);
    Curve ca = { .kind = CurveLinear, .keys = BOX_VEC_VIEW(CurveKey, {0, 1}, {1, 2}) };
    Curve cb = { .kind = CurveLinear, .keys = BOX_VEC_VIEW(CurveKey, {0, 1}, {1, 2}) };
    Curve cc = { .kind = CurveLinear, .keys = BOX_VEC_VIEW(CurveKey, {0, 1}, {1, 3}) };
    Curve cd = { .kind = CurveLinear, .keys = BOX_VEC_VIEW(CurveKey, {0, 1}) };
    Curve ce = { .kind = CurveBezier, .keys = BOX_VEC_VIEW(CurveKey, {0, 1}, {1, 2}) };
    test_assert(ti->hooks.equals(&ca, &cb, ti));
    test_assert(!ti->hooks.equals(&ca, &cc, ti));
    test_assert(!ti->hooks.equals(&ca, &cd, ti));
    test_assert(!ti->hooks.equals(&ca, &ce, ti));

    ecs_fini(world);
}

static void hooks_count_set(ecs_iter_t *it) {
    *(int32_t*)it->ctx += it->count;
}

void Hooks_script_update_keeps_unchanged_owned_value(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    int32_t sets = 0;
    ecs_observer(world, {
        .query.terms = {{ .id = ecs_id(Text) }},
        .events = { EcsOnSet },
        .callback = hooks_count_set,
        .ctx = &sets
    });

    ecs_entity_t s = ecs_script(world, {
        .entity = ecs_entity(world, { .name = "scene" }),
        .code = "label { box.text.Text: {value: \"hello\", size: 12} }\n"
    });
    test_assert(s != 0);
    ecs_entity_t label = ecs_lookup(world, "label");
    test_assert(label != 0);
    test_int(sets, 1);

    test_int(ecs_script_update(world, s, 0,
        "label { box.text.Text: {value: \"hello\", size: 12} }\nother {}\n"), 0);
    test_assert(ecs_lookup(world, "other") != 0);
    test_int(sets, 1);
    test_str(ecs_get(world, label, Text)->value, "hello");

    test_int(ecs_script_update(world, s, 0,
        "label { box.text.Text: {value: \"world\", size: 12} }\nother {}\n"), 0);
    test_int(sets, 2);
    test_str(ecs_get(world, label, Text)->value, "world");

    ecs_fini(world);
}
