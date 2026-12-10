/**
 * @file Toolkit.c
 * @brief The widget toolkit etc/editor/toolkit without the editor: it loads with its skin, every
 * widget instantiates, and an application can give it a skin of its own.
 */

#include <box.h>
#include <bake_test.h>
#include <string.h>

/** Instances of test/assets/ui/toolkit/widgets.flecs and the template of each */
static const char *toolkit_instances[][2] = {
    { "hud.root.left.label", "Label" },
    { "hud.root.left.code", "Code" },
    { "hud.root.left.icons.icon", "Icon" },
    { "hud.root.left.icons.spring", "Spring" },
    { "hud.root.left.icons.gap", "Gap" },
    { "hud.root.left.icons.separator", "Separator" },
    { "hud.root.left.icons.key_cap", "KeyCap" },
    { "hud.root.left.divider", "Divider" },
    { "hud.root.left.buttons.button", "Button" },
    { "hud.root.left.buttons.button.tip", "Tip" },
    { "hud.root.left.buttons.primary", "Button" },
    { "hud.root.left.buttons.icon_button", "IconButton" },
    { "hud.root.left.buttons.close_button", "CloseButton" },
    { "hud.root.left.buttons.checkbox", "Checkbox" },
    { "hud.root.left.segment", "Segment" },
    { "hud.root.left.field", "Field" },
    { "hud.root.left.number_field", "NumberField" },
    { "hud.root.left.choice", "Choice" },
    { "hud.root.left.color_field", "ColorField" },
    { "hud.root.left.foldout", "Foldout" },
    { "hud.root.splitter", "Splitter" },
    { "hud.root.right.picker.sv_plane", "SvPlane" },
    { "hud.root.right.picker.hue_bar", "HueBar" },
    { "hud.root.right.scroll_area", "ScrollArea" }
};

/** Load a script file as the script_load command does.
 *
 * @param world The world
 * @param file The file, from the root of the repository
 */
static void toolkit_load(
    ecs_world_t *world,
    const char *file)
{
    char *expr = flecs_asprintf("box.command.commands.script_load(\"%s\")", file);
    ecs_value_t v = {0};
    test_assert(ecs_expr_run(world, expr, &v, NULL) != NULL);
    test_assert(*(ecs_entity_t*)v.ptr != 0);
    ecs_ptr_free(world, v.type, v.ptr);
    ecs_os_free(expr);
}

/** Get the warnings and errors the log capture of a world kept.
 *
 * @param world The world
 * @return The messages, owned by the caller
 */
static char* toolkit_warnings(
    ecs_world_t *world)
{
    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    bool error = true;
    char *result = box_command_run(world, s, "logs warning 100", &error);
    test_bool(error, false);

    return result;
}

/** Run frames, so the templates, the layout and the async blocks settle.
 *
 * @param world The world
 */
static void toolkit_frames(
    ecs_world_t *world)
{
    int32_t i;
    for (i = 0; i < 6; i ++) {
        ecs_progress(world, 0);
    }
}

void Toolkit_standalone(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    toolkit_load(world, "etc/editor/toolkit/toolkit.flecs");
    toolkit_load(world, "test/assets/ui/toolkit/widgets.flecs");
    toolkit_frames(world);

    char *logs = toolkit_warnings(world);
    test_str(logs, "");
    ecs_os_free(logs);

    test_assert(ecs_lookup(world, "box.editor") == 0);
    test_assert(ecs_lookup(world, "box.toolkit.skin") != 0);

    int32_t i, count = (int32_t)(sizeof(toolkit_instances) / sizeof(toolkit_instances[0]));
    for (i = 0; i < count; i ++) {
        char *path = flecs_asprintf("box.toolkit.%s", toolkit_instances[i][1]);
        ecs_entity_t t = ecs_lookup(world, path);
        ecs_entity_t e = ecs_lookup(world, toolkit_instances[i][0]);
        if (!e || !t || !ecs_has_id(world, e, t)) {
            printf("%s is no %s\n", toolkit_instances[i][0], path);
        }

        test_assert(t != 0);
        test_assert(e != 0);
        test_assert(ecs_has_id(world, e, t));
        ecs_os_free(path);
    }

    ecs_fini(world);
}

void Toolkit_own_skin(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    toolkit_load(world, "etc/editor/toolkit/theme/theme.flecs");
    test_assert(ecs_script(world, { .code =
        "module box.toolkit\n"
        "using box.material\n"
        "export const skin: Skin = {text: {1, 2, 3}, font: 20, control: 30}\n"
    }) != 0);
    toolkit_load(world, "etc/editor/toolkit/widgets.flecs");
    test_assert(ecs_script(world, { .code =
        "using box.toolkit\n"
        "using box.transform\n"
        "panel {\n"
        "  Position: {0, 0, 0}\n"
        "  box.layout.Layout: {}\n"
        "  Label label(text: \"Label\")\n"
        "}\n"
    }) != 0);
    toolkit_frames(world);

    ecs_entity_t label = ecs_lookup(world, "panel.label");
    test_assert(label != 0);
    const Rgb *color = ecs_get(world, label, Rgb);
    test_assert(color != NULL);
    test_int(color->r, 1);
    test_int(color->g, 2);
    test_int(color->b, 3);
    const Text *text = ecs_get(world, label, Text);
    test_assert(text != NULL);
    test_flt(text->size, 20);

    ecs_fini(world);
}
