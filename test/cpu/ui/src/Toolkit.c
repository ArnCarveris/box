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
    { "hud.root.left.alpha_field", "ColorField" },
    { "hud.root.left.foldout", "Foldout" },
    { "hud.root.splitter", "Splitter" },
    { "hud.root.right.picker.sv_plane", "SvPlane" },
    { "hud.root.right.picker.hue_bar", "HueBar" },
    { "hud.root.right.picker.alpha_bar", "AlphaBar" },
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

/** Check that an expression is true, print it when it is not.
 *
 * @param world The world
 * @param expr The expression
 */
static void toolkit_check(
    ecs_world_t *world,
    const char *expr)
{
    ecs_value_t v = {0};
    test_assert(ecs_expr_run(world, expr, &v, NULL) != NULL);
    test_assert(v.type == ecs_id(ecs_bool_t));
    if (!*(bool*)v.ptr) {
        printf("false: %s\n", expr);
    }

    test_bool(*(bool*)v.ptr, true);
    ecs_ptr_free(world, v.type, v.ptr);
}

/** A world with the toolkit loaded.
 *
 * @return The world
 */
static ecs_world_t* toolkit_world(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    toolkit_load(world, "etc/editor/toolkit/toolkit.flecs");

    return world;
}

void Toolkit_color_rgb_round_trip(void) {
    ecs_world_t *world = toolkit_world();
    int32_t r, g, b;
    for (r = 0; r <= 255; r += r == 255 ? 1 : (r + 17 > 255 ? 255 - r : 17)) {
        for (g = 0; g <= 255; g += g == 255 ? 1 : (g + 17 > 255 ? 255 - g : 17)) {
            for (b = 0; b <= 255; b += b == 255 ? 1 : (b + 17 > 255 ? 255 - b : 17)) {
                char *expr = flecs_asprintf(
                    "box.toolkit.rgba_hex(box.toolkit.rgb_rgba(box.toolkit.hsv_rgb("
                    "box.toolkit.rgb_hsv({%d, %d, %d})), 1), false) == \"#%02X%02X%02X\" && "
                    "box.toolkit.rgba_hex(box.toolkit.rgb_rgba(box.toolkit.hsl_rgb("
                    "box.toolkit.rgb_hsl({%d, %d, %d})), 1), false) == \"#%02X%02X%02X\"",
                    r, g, b, r, g, b, r, g, b, r, g, b);
                toolkit_check(world, expr);
                ecs_os_free(expr);
            }
        }
    }

    ecs_fini(world);
}

void Toolkit_color_known_values(void) {
    ecs_world_t *world = toolkit_world();
    const char *checks[] = {
        "box.toolkit.rgb_hsv({255, 0, 0}).h == 0 && box.toolkit.rgb_hsv({255, 0, 0}).s == 1 && "
            "box.toolkit.rgb_hsv({255, 0, 0}).v == 1",
        "flecs.script.math.abs(box.toolkit.rgb_hsv({0, 0, 255}).h - 2.0 / 3) < 0.0001",
        "flecs.script.math.abs(box.toolkit.rgb_hsl({255, 128, 0}).h - 30.0 / 360) < 0.001 && "
            "box.toolkit.rgb_hsl({255, 128, 0}).s == 1 && "
            "flecs.script.math.abs(box.toolkit.rgb_hsl({255, 128, 0}).l - 0.5) < 0.002",
        "box.toolkit.rgb_hsl({255, 255, 255}).l == 1 && box.toolkit.rgb_hsl({0, 0, 0}).l == 0",
        "box.toolkit.rgba_hex(box.toolkit.rgb_rgba("
            "box.toolkit.hsl_rgb({h: 0.5, s: 1, l: 0.25}), 1), false) == \"#008080\"",
        "box.toolkit.rgba_hex(box.toolkit.rgb_rgba(box.toolkit.hsv_rgb({h: 1, s: 1, v: 1}), 1), "
            "false) == \"#FF0000\"",
        "flecs.script.math.abs("
            "box.toolkit.hsl_hsv(box.toolkit.hsv_hsl({h: 0.3, s: 0.4, v: 0.7})).s "
            "- 0.4) < 0.00001",
        "flecs.script.math.abs("
            "box.toolkit.hsl_hsv(box.toolkit.hsv_hsl({h: 0.3, s: 0.4, v: 0.7})).v "
            "- 0.7) < 0.00001",
        "flecs.script.math.abs("
            "box.toolkit.hsv_hsl(box.toolkit.hsl_hsv({h: 0.6, s: 0.25, l: 0.8})).s "
            "- 0.25) < 0.00001",
        "flecs.script.math.abs("
            "box.toolkit.hsv_hsl(box.toolkit.hsl_hsv({h: 0.6, s: 0.25, l: 0.8})).l "
            "- 0.8) < 0.00001"
    };

    int32_t i;
    for (i = 0; i < (int32_t)(sizeof(checks) / sizeof(checks[0])); i ++) {
        toolkit_check(world, checks[i]);
    }

    ecs_fini(world);
}

void Toolkit_color_keeps_hue(void) {
    ecs_world_t *world = toolkit_world();
    const char *checks[] = {
        "box.toolkit.rgb_hsv_from({128, 128, 128}, {h: 0.5, s: 0.7, v: 0.1}).h == 0.5",
        "box.toolkit.rgb_hsv_from({128, 128, 128}, {h: 0.5, s: 0.7, v: 0.1}).s == 0",
        "box.toolkit.rgb_hsv_from({0, 0, 0}, {h: 0.5, s: 0.7, v: 0.1}).s == 0.7",
        "box.toolkit.rgb_hsl_from({0, 0, 0}, {h: 0.25, s: 0.6, l: 0.5}).h == 0.25",
        "box.toolkit.rgb_hsl_from({255, 255, 255}, {h: 0.25, s: 0.6, l: 0.5}).s == 0.6",
        "box.toolkit.hsv_hsl_from({h: 0.1, s: 0.3, v: 0}, {h: 0.1, s: 0.9, l: 0.4}).s == 0.9",
        "box.toolkit.hsl_hsv_from({h: 0.1, s: 0.3, l: 0}, {h: 0.1, s: 0.8, v: 0.4}).s == 0.8"
    };

    int32_t i;
    for (i = 0; i < (int32_t)(sizeof(checks) / sizeof(checks[0])); i ++) {
        toolkit_check(world, checks[i]);
    }

    ecs_fini(world);
}

void Toolkit_color_channels_round_trip(void) {
    ecs_world_t *world = toolkit_world();
    test_assert(ecs_script(world, { .code =
        "using box.toolkit\n"
        "using box.material\n"
        "const start: Picked = {hsv: rgb_hsv({200, 60, 40}), hsl: rgb_hsl({200, 60, 40}),\n"
        "  color: {200, 60, 40}, alpha: 1}\n"
        "const hsl_1 = pick_channel(start, \"HSL\", 2, 37.5)\n"
        "const hsl_2 = pick_channel(hsl_1, \"HSL\", 1, 12.3)\n"
        "const hsl_3 = pick_channel(hsl_2, \"HSL\", 0, 201.7)\n"
        "const hsb_1 = pick_channel(hsl_3, \"HSB\", 2, 64.2)\n"
        "const hsb_2 = pick_channel(hsb_1, \"HSB\", 1, 0)\n"
        "const hsb_3 = pick_channel(hsb_2, \"HSB\", 1, 55.5)\n"
        "const rgb_1 = pick_channel(hsb_3, \"RGB\", 1, 77)\n"
        "const black = pick_channel(hsb_3, \"HSB\", 2, 0)\n"
        "const back = pick_channel(black, \"HSB\", 2, 50)\n"
        "if picked_text(hsl_1, \"HSL\", 2) == \"37.5\" {\n"
        "  check_0 {}\n"
        "}\n"
        "if picked_text(hsl_2, \"HSL\", 2) == \"37.5\" &&\n"
        "  picked_text(hsl_2, \"HSL\", 1) == \"12.3\" {\n"
        "  check_1 {}\n"
        "}\n"
        "if picked_text(hsl_3, \"HSL\", 0) == \"201.7\" &&\n"
        "  picked_text(hsl_3, \"HSL\", 1) == \"12.3\" &&\n"
        "  picked_text(hsl_3, \"HSL\", 2) == \"37.5\" {\n"
        "  check_2 {}\n"
        "}\n"
        "if picked_text(hsl_3, \"HSB\", 0) == \"201.7\" {\n"
        "  check_3 {}\n"
        "}\n"
        "if picked_text(hsb_1, \"HSB\", 2) == \"64.2\" &&\n"
        "  picked_text(hsb_1, \"HSB\", 0) == \"201.7\" {\n"
        "  check_4 {}\n"
        "}\n"
        "if picked_text(hsb_2, \"HSB\", 0) == \"201.7\" &&\n"
        "  picked_text(hsb_2, \"HSB\", 1) == \"0\" {\n"
        "  check_5 {}\n"
        "}\n"
        "if picked_text(hsb_3, \"HSB\", 0) == \"201.7\" &&\n"
        "  picked_text(hsb_3, \"HSB\", 1) == \"55.5\" &&\n"
        "  picked_text(hsb_3, \"HSB\", 2) == \"64.2\" {\n"
        "  check_6 {}\n"
        "}\n"
        "if picked_text(rgb_1, \"RGB\", 1) == \"77\" &&\n"
        "  picked_text(rgb_1, \"RGB\", 0) == picked_text(hsb_3, \"RGB\", 0) {\n"
        "  check_7 {}\n"
        "}\n"
        "if same_rgba(rgb_rgba(hsv_rgb(hsb_3.hsv), 1), rgb_rgba(hsb_3.color, 1)) &&\n"
        "  same_rgba(rgb_rgba(hsl_rgb(hsl_3.hsl), 1), rgb_rgba(hsl_3.color, 1)) {\n"
        "  check_8 {}\n"
        "}\n"
        "if picked_text(back, \"HSB\", 0) == \"201.7\" &&\n"
        "  picked_text(back, \"HSB\", 1) == \"55.5\" {\n"
        "  check_9 {}\n"
        "}\n"
    }) != 0);

    int32_t i;
    for (i = 0; i < 10; i ++) {
        char name[16];
        ecs_os_snprintf(name, sizeof(name), "check_%d", i);
        if (!ecs_lookup(world, name)) {
            printf("%s does not hold\n", name);
        }

        test_assert(ecs_lookup(world, name) != 0);
    }

    ecs_fini(world);
}

void Toolkit_color_hex(void) {
    ecs_world_t *world = toolkit_world();
    const char *checks[] = {
        "box.toolkit.rgba_hex({255, 170, 0, 128}, true) == \"#FFAA0080\"",
        "box.toolkit.rgba_hex({255, 170, 0, 128}, false) == \"#FFAA00\"",
        "box.toolkit.same_rgba(box.toolkit.hex_rgba(\"#FFAA00\", {1, 2, 3, 40}), {255, 170, 0, "
            "40})",
        "box.toolkit.same_rgba(box.toolkit.hex_rgba(\"ffaa0080\", {1, 2, 3, 40}), {255, 170, 0, "
            "128})",
        "box.toolkit.same_rgba(box.toolkit.hex_rgba(\" #fa0 \", {1, 2, 3, 40}), {255, 170, 0, 40})",
        "box.toolkit.same_rgba(box.toolkit.hex_rgba(\"#fa08\", {1, 2, 3, 40}), {255, 170, 0, 136})",
        "box.toolkit.same_rgba(box.toolkit.hex_rgba(\"#FFAA0\", {1, 2, 3, 40}), {1, 2, 3, 40})",
        "box.toolkit.same_rgba(box.toolkit.hex_rgba(\"#GGAA00\", {1, 2, 3, 40}), {1, 2, 3, 40})"
    };

    int32_t i;
    for (i = 0; i < (int32_t)(sizeof(checks) / sizeof(checks[0])); i ++) {
        toolkit_check(world, checks[i]);
    }

    ecs_fini(world);
}
