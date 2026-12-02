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
