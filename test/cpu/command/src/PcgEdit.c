/**
 * @file PcgEdit.c
 * @brief Tests for the editor commands on the instances a pcg.Area placed: what is set on one
 * goes into the statement of the area in a block named after its slot, and its place is the
 * engine's.
 */

#include <box.h>
#include <bake_test.h>
#include <string.h>
#include "../../../../src/posix.h"
#include <sys/stat.h>

/** The scene of the tests: an area of trees on the plane */
static const char *pcg_edit_scene =
    "using box.transform\n"
    "using box.terrain\n"
    "using box.world\n"
    "\n"
    "prefab EditTree {}\n"
    "EditForest {\n"
    "  pcg.Rule\n"
    "  trees { pcg.Scatter: {density: 2, spacing: 3, seed: 5, emit: EditTree} }\n"
    "}\n"
    "\n"
    "woods {\n"
    "  Position: {0, 0, 0}\n"
    "  Rectangle: {size: {40, 40}}\n"
    "  pcg.Area: {rule: EditForest, seed: 1}\n"
    "}\n";

void PcgEdit_placed_instance_edits_its_slot(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    char *dir = flecs_asprintf("/tmp/box_editor_pcg_%d", (int)getpid());
    int32_t i;
    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    char *scene = flecs_asprintf("%s/scene.flecs", dir);
    test_int(mkdir(dir, 0755), 0);
    FILE *f = fopen(scene, "w");
    test_assert(f != NULL);
    fputs(pcg_edit_scene, f);
    fclose(f);
    bool error = true;
    char *out = box_command_run(world, s, "edit", &error);
    test_bool(error, false);
    ecs_os_free(out);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    char *cmd = flecs_asprintf("edit.open_scene %s", scene);
    out = box_command_run(world, s, cmd, &error);
    test_bool(error, false);
    ecs_os_free(out);
    ecs_os_free(cmd);
    for (i = 0; i < 4; i ++) {
        ecs_progress(world, 0);
    }

    unlink(scene);
    ecs_os_free(scene);

    ecs_entity_t woods = ecs_lookup(world, "woods");
    test_assert(woods != 0);
    ecs_entity_t inst = 0;
    ecs_iter_t it = ecs_children(world, woods);
    while (ecs_children_next(&it)) {
        for (i = 0; i < it.count && !inst; i ++) {
            if (box_pcg_instance_id(world, it.entities[i])) {
                inst = it.entities[i];
            }
        }
    }

    test_assert(inst != 0);
    char *path = ecs_get_path(world, inst);
    const char *name = ecs_get_name(world, inst);
    char *placed = flecs_asprintf("eval \"box.editor.path_placed(%s)\"", path);
    char *rgb = flecs_asprintf("edit.set %s box.material.Rgb \"\" \"{1, 2, 3}\"", path);
    char *code = flecs_asprintf(
        "eval \"box.editor.script_code(box.editor.state.scene).contains(\\\"%s\\\")\"", name);
    char *pos = flecs_asprintf("edit.set %s box.transform.Position \"\" \"{1, 0, 1}\"", path);
    const char *steps[][3] = {
        { "eval \"box.editor.state.scene != 0\"", "true", NULL },
        { placed, "true", NULL },
        { "eval \"box.editor.path_placed(woods)\"", "false", NULL },
        { rgb, "", NULL },
        { code, "true", NULL },
        { pos, "is placed by woods", "" }
    };
    for (i = 0; i < (int32_t)(sizeof(steps) / sizeof(steps[0])); i ++) {
        out = box_command_run(world, s, steps[i][0], &error);
        test_bool(error, steps[i][2] != NULL);
        test_assert(strstr(out, steps[i][1]) != NULL);
        test_assert(error || !steps[i][1][0] || !strcmp(out, steps[i][1]));
        ecs_os_free(out);
    }

    ecs_progress(world, 0);
    test_assert(ecs_is_alive(world, inst));
    test_assert(ecs_has_id(world, inst, PcgPlaced));
    test_int(ecs_get(world, inst, Rgb)->g, 2);
    ecs_os_free(placed);
    ecs_os_free(rgb);
    ecs_os_free(code);
    ecs_os_free(pos);
    ecs_os_free(path);
    ecs_fini(world);
    test_int(rmdir(dir), 0);
    ecs_os_free(dir);
}
