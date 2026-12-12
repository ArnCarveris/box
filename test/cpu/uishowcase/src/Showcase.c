/**
 * @file Showcase.c
 * @brief The UI showcase scene driven through the command API: screen UI over the 3D scene,
 * UI on a world space panel and UI through a texture surface.
 */

#include "showcase.h"
#include <bake_test.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define SHOWCASE_COUNTER "[166, 298]"

/** Window points of the check box of the shadows toggle */
#define SHOWCASE_TOGGLE "[47, 340]"

/** Window points of the knob of the sun slider at its initial value of 2 */
#define SHOWCASE_KNOB "[166, 399]"

/** Window points a little right of the knob on the slider track */
#define SHOWCASE_KNOB_RIGHT "[206, 399]"

/** Window points far right of the slider, past its end */
#define SHOWCASE_SLIDER_PAST_RIGHT "[600, 399]"

/** Window points far left of the slider, past its start and outside the window */
#define SHOWCASE_SLIDER_PAST_LEFT "[-200, 399]"

/** Window points of the crate where the panel does not cover it */
#define SHOWCASE_CRATE "[345, 350]"

/** Window points of the panel background where it covers the crate */
#define SHOWCASE_PANEL_OVER_CRATE "[300, 360]"

/** Path of the counter button */
#define SHOWCASE_COUNTER_PATH "showcase.hud.screen.panel.counter"

/** Path of the panel, the InputBlocker of the HUD */
#define SHOWCASE_PANEL_PATH "showcase.hud.screen.panel"

void Showcase_scene_loads(void) {
    // uishowcase/screen
    ecs_entity_t s = 0;
    ecs_world_t *world = showcase_load(&s);

    char *out = showcase_run(world, s, "action_list");
    test_assert(strstr(out, "actions.count: Count a click\n") != NULL);
    test_assert(strstr(out, "actions.select: Select the crate\n") != NULL);
    test_assert(strstr(out, "actions.shadows: Toggle the shadows of the 3D view\n") != NULL);
    test_assert(strstr(out, "actions.lamp: Switch the lamp\n") != NULL);
    test_assert(strstr(out, "actions.paint: Paint the crate\n") != NULL);
    test_assert(strstr(out, "actions.reactor: Toggle the reactor\n") != NULL);
    test_assert(strstr(out, "actions.reactor_start: Start the reactor\n") != NULL);
    test_assert(strstr(out, "actions.reactor_stop: Stop the reactor\n") != NULL);
    ecs_os_free(out);
    showcase_step(world, 5);
    showcase_expect(world, s, "logs warning 100", "");

    showcase_expect(world, s, "get showcase Showcase.mut",
        "{\"Showcase.mut\":{\"clicks\":0, \"shadows\":true, \"sun\":2, \"selected\":false, "
        "\"last\":\"none\", \"lamp\":false, \"paint\":0, \"reactor\":false}}");
    showcase_expect(world, s, "get showcase.world_view box.view.View.shadows.enabled", "true");
    test_assert(fabs(showcase_value(world, s,
        "get showcase.sun box.light.DirectionalLight.intensity") - 2 * GLM_PI) < 1e-5);
    showcase_expect(world, s, "get " SHOWCASE_COUNTER_PATH ".text box.text.Text.value",
        "\"Clicks: 0\"");
    test_assert(ecs_lookup(world, "showcase.hud_view") > ecs_lookup(world, "showcase.world_view"));

    ecs_fini(world);
}

void Showcase_click_counts(void) {
    // uishowcase/screen
    ecs_entity_t s = 0;
    ecs_world_t *world = showcase_load(&s);
    int32_t i;

    showcase_hover(world, s, SHOWCASE_COUNTER, SHOWCASE_COUNTER_PATH);
    showcase_expect(world, s, "get " SHOWCASE_COUNTER_PATH " Button.mut.hover", "true");
    showcase_expect(world, s, "get " SHOWCASE_COUNTER_PATH " box.material.Rgb",
        "{\"Rgb\":{\"r\":90, \"g\":140, \"b\":220}}");

    showcase_hover(world, s, SHOWCASE_CRATE, "showcase.crate");
    showcase_expect(world, s, "get " SHOWCASE_COUNTER_PATH " Button.mut.hover", "false");
    showcase_expect(world, s, "get " SHOWCASE_COUNTER_PATH " box.material.Rgb",
        "{\"Rgb\":{\"r\":60, \"g\":100, \"b\":170}}");

    showcase_hover(world, s, SHOWCASE_COUNTER, SHOWCASE_COUNTER_PATH);
    for (i = 0; i < 3; i ++) {
        ecs_os_free(showcase_run(world, s, "mouse_click left " SHOWCASE_COUNTER));
    }

    showcase_settle(world, s);
    showcase_expect(world, s, "get showcase Showcase.mut.clicks", "3");
    showcase_expect(world, s, "get showcase Showcase.mut.last", "\"count\"");
    showcase_expect(world, s, "get " SHOWCASE_COUNTER_PATH ".text box.text.Text.value",
        "\"Clicks: 3\"");
    showcase_expect(world, s, "get showcase Showcase.mut.selected", "false");

    ecs_fini(world);
}

void Showcase_key_counts(void) {
    // uishowcase/screen
    ecs_entity_t s = 0;
    ecs_world_t *world = showcase_load(&s);

    showcase_hover(world, s, SHOWCASE_COUNTER, SHOWCASE_COUNTER_PATH);
    ecs_os_free(showcase_run(world, s, "mouse_click left " SHOWCASE_COUNTER));
    showcase_settle(world, s);
    showcase_expect(world, s, "get showcase Showcase.mut.clicks", "1");

    ecs_os_free(showcase_run(world, s, "key_press C"));
    showcase_settle(world, s);
    showcase_expect(world, s, "get showcase Showcase.mut.clicks", "2");
    showcase_expect(world, s, "get " SHOWCASE_COUNTER_PATH ".text box.text.Text.value",
        "\"Clicks: 2\"");

    ecs_os_free(showcase_run(world, s, "key_press C"));
    showcase_settle(world, s);
    showcase_expect(world, s, "get showcase Showcase.mut.clicks", "3");

    ecs_fini(world);
}

void Showcase_toggle_shadows(void) {
    // uishowcase/screen
    ecs_entity_t s = 0;
    ecs_world_t *world = showcase_load(&s);
    const char *toggle = "showcase.hud.screen.panel.shadow_toggle";

    showcase_hover(world, s, SHOWCASE_TOGGLE, toggle);
    showcase_expect(world, s, "get showcase.world_view box.view.View.shadows.enabled", "true");
    test_assert(ecs_lookup(world, "showcase.hud.screen.panel.shadow_toggle.check.mark") != 0);

    ecs_os_free(showcase_run(world, s, "mouse_click left " SHOWCASE_TOGGLE));
    showcase_settle(world, s);
    showcase_expect(world, s, "get showcase Showcase.mut.shadows", "false");
    showcase_expect(world, s, "get showcase.world_view box.view.View.shadows.enabled", "false");
    showcase_expect(world, s, "get showcase Showcase.mut.last", "\"shadows\"");
    test_assert(ecs_lookup(world, "showcase.hud.screen.panel.shadow_toggle.check.mark") == 0);

    showcase_hover(world, s, SHOWCASE_TOGGLE, toggle);
    ecs_os_free(showcase_run(world, s, "mouse_click left " SHOWCASE_TOGGLE));
    showcase_settle(world, s);
    showcase_expect(world, s, "get showcase Showcase.mut.shadows", "true");
    showcase_expect(world, s, "get showcase.world_view box.view.View.shadows.enabled", "true");
    test_assert(ecs_lookup(world, "showcase.hud.screen.panel.shadow_toggle.check.mark") != 0);

    ecs_os_free(showcase_run(world, s, "key_press H"));
    showcase_settle(world, s);
    showcase_expect(world, s, "get showcase.world_view box.view.View.shadows.enabled", "false");

    ecs_fini(world);
}

void Showcase_slider_drag(void) {
    // uishowcase/screen
    ecs_entity_t s = 0;
    ecs_world_t *world = showcase_load(&s);
    const char *slider = "showcase.hud.screen.panel.sun_slider";
    double sun = 0, raised = 0;

    showcase_hover(world, s, SHOWCASE_KNOB, slider);
    ecs_os_free(showcase_run(world, s,
        "mouse_drag left " SHOWCASE_KNOB " " SHOWCASE_KNOB_RIGHT));
    showcase_settle(world, s);
    raised = showcase_number(world, s, "sun");
    test_assert(raised > 2.5);
    test_assert(raised < 3);
    char *out = showcase_run(world, s, "get showcase.sun box.light.DirectionalLight.intensity");
    test_assert(fabs(strtod(out, NULL) - raised * GLM_PI) < 1e-4);
    ecs_os_free(out);

    showcase_hover(world, s, SHOWCASE_KNOB_RIGHT, slider);
    ecs_os_free(showcase_run(world, s,
        "mouse_drag left " SHOWCASE_KNOB_RIGHT " " SHOWCASE_SLIDER_PAST_RIGHT));
    showcase_settle(world, s);
    showcase_expect(world, s, "get showcase Showcase.mut.sun", "4");
    test_assert(fabs(showcase_value(world, s,
        "get showcase.sun box.light.DirectionalLight.intensity") - 4 * GLM_PI) < 1e-5);

    showcase_hover(world, s, SHOWCASE_KNOB_RIGHT, slider);
    ecs_os_free(showcase_run(world, s,
        "mouse_drag left " SHOWCASE_KNOB_RIGHT " " SHOWCASE_KNOB));
    showcase_settle(world, s);
    sun = showcase_number(world, s, "sun");
    test_assert(sun < raised);
    test_assert(sun > 1.5);

    ecs_os_free(showcase_run(world, s,
        "mouse_drag left " SHOWCASE_KNOB " " SHOWCASE_SLIDER_PAST_LEFT));
    showcase_settle(world, s);
    showcase_expect(world, s, "get showcase Showcase.mut.sun", "0");
    showcase_expect(world, s, "get showcase.sun box.light.DirectionalLight.intensity", "0");
    showcase_expect(world, s, "get showcase Showcase.mut.last", "\"none\"");

    ecs_fini(world);
}

void Showcase_crate_click_selects(void) {
    // uishowcase/screen
    ecs_entity_t s = 0;
    ecs_world_t *world = showcase_load(&s);
    ecs_entity_t crate = ecs_lookup(world, "showcase.crate");

    showcase_hover(world, s, SHOWCASE_CRATE, "showcase.crate");
    test_bool(ecs_has(world, crate, Tint), false);
    char *position = showcase_run(world, s, "get camera box.transform.Position");
    char *rotation = showcase_run(world, s, "get camera box.transform.Rotation");
    ecs_os_free(showcase_run(world, s, "mouse_click left " SHOWCASE_CRATE));
    showcase_settle(world, s);
    showcase_expect(world, s, "get showcase Showcase.mut.selected", "true");
    showcase_expect(world, s, "get showcase Showcase.mut.last", "\"select\"");
    showcase_expect(world, s, "get showcase.crate box.material.Tint",
        "{\"Tint\":{\"r\":255, \"g\":220, \"b\":90, \"a\":150}}");
    showcase_expect(world, s, "get camera box.transform.Position", position);
    showcase_expect(world, s, "get camera box.transform.Rotation", rotation);
    ecs_os_free(position);
    ecs_os_free(rotation);

    showcase_hover(world, s, SHOWCASE_CRATE, "showcase.crate");
    ecs_os_free(showcase_run(world, s, "mouse_click left " SHOWCASE_CRATE));
    showcase_settle(world, s);
    showcase_expect(world, s, "get showcase Showcase.mut.selected", "false");
    test_bool(ecs_has(world, crate, Tint), false);

    ecs_fini(world);
}

void Showcase_panel_blocks_crate(void) {
    // uishowcase/screen
    ecs_entity_t s = 0;
    ecs_world_t *world = showcase_load(&s);

    showcase_hover(world, s, SHOWCASE_PANEL_OVER_CRATE, SHOWCASE_PANEL_PATH);
    showcase_expect(world, s, "get $ box.picking.PickStatus.hit",
        "\"" SHOWCASE_PANEL_PATH "\"");
    ecs_os_free(showcase_run(world, s, "mouse_click left " SHOWCASE_PANEL_OVER_CRATE));
    showcase_settle(world, s);
    showcase_expect(world, s, "get showcase Showcase.mut.selected", "false");
    showcase_expect(world, s, "get showcase Showcase.mut.last", "\"none\"");

    ecs_os_free(showcase_run(world, s, "rm " SHOWCASE_PANEL_PATH " box.picking.InputBlocker"));
    showcase_hover(world, s, SHOWCASE_PANEL_OVER_CRATE, "showcase.crate");
    ecs_os_free(showcase_run(world, s, "mouse_click left " SHOWCASE_PANEL_OVER_CRATE));
    showcase_settle(world, s);
    showcase_expect(world, s, "get showcase Showcase.mut.selected", "true");

    ecs_fini(world);
}

/** Window points of the lamp button of the world panel */
#define WORLD_LAMP "[475, 183]"

/** Window points of the color button of the world panel */
#define WORLD_COLOR "[477, 220]"

/** Window points of the button of the service panel, which the cabinet hides */
#define WORLD_HIDDEN "[584, 322]"

/** Path of the lamp button */
#define WORLD_LAMP_PATH "showcase.control.lamp_button"

/** Path of the color button */
#define WORLD_COLOR_PATH "showcase.control.paint_button"

/** Get the intensity of the point light of the lamp.
 *
 * @param world The world
 * @param session The terminal session
 * @return The intensity
 */
static double world_lamp_intensity(
    ecs_world_t *world,
    ecs_entity_t session)
{
    return showcase_value(world, session,
        "get showcase.lamp box.light.PointLight.intensity");
}

void Showcase_lamp_button_toggles_light(void) {
    // uishowcase/world
    ecs_entity_t s = 0;
    ecs_world_t *world = showcase_load(&s);

    showcase_hover(world, s, WORLD_LAMP, WORLD_LAMP_PATH);
    showcase_expect(world, s, "get $ box.picking.PickStatus.view",
        "\"showcase.world_view\"");
    showcase_expect(world, s, "get $ box.picking.PickStatus.target",
        "\"" WORLD_LAMP_PATH ".text\"");
    showcase_expect(world, s, "get " WORLD_LAMP_PATH " Button.mut.hover", "true");
    showcase_expect(world, s, "get " WORLD_LAMP_PATH " box.material.Rgb",
        "{\"Rgb\":{\"r\":90, \"g\":140, \"b\":220}}");

    showcase_hover(world, s, WORLD_COLOR, WORLD_COLOR_PATH);
    showcase_expect(world, s, "get " WORLD_LAMP_PATH " Button.mut.hover", "false");
    showcase_expect(world, s, "get " WORLD_LAMP_PATH " box.material.Rgb",
        "{\"Rgb\":{\"r\":60, \"g\":100, \"b\":170}}");
    showcase_expect(world, s, "get " WORLD_COLOR_PATH " Button.mut.hover", "true");

    ecs_entity_t bulb = ecs_lookup(world, "showcase.lamp.bulb");
    test_assert(bulb != 0);
    test_flt(world_lamp_intensity(world, s), 0);
    test_bool(ecs_has(world, bulb, Emissive), false);

    showcase_hover(world, s, WORLD_LAMP, WORLD_LAMP_PATH);
    showcase_click(world, s, WORLD_LAMP);
    showcase_expect(world, s, "get showcase Showcase.mut.lamp", "true");
    showcase_expect(world, s, "get showcase Showcase.mut.last", "\"lamp\"");
    test_assert(world_lamp_intensity(world, s) > 5);
    test_bool(ecs_has(world, bulb, Emissive), true);

    showcase_hover(world, s, WORLD_LAMP, WORLD_LAMP_PATH);
    showcase_click(world, s, WORLD_LAMP);
    showcase_expect(world, s, "get showcase Showcase.mut.lamp", "false");
    test_flt(world_lamp_intensity(world, s), 0);
    test_bool(ecs_has(world, bulb, Emissive), false);
    showcase_expect(world, s, "get showcase Showcase.mut.paint", "0");

    ecs_fini(world);
}

void Showcase_lamp_key_toggles_light(void) {
    // uishowcase/world
    ecs_entity_t s = 0;
    ecs_world_t *world = showcase_load(&s);
    ecs_entity_t bulb = ecs_lookup(world, "showcase.lamp.bulb");

    showcase_key(world, s, "L");
    showcase_expect(world, s, "get showcase Showcase.mut.lamp", "true");
    showcase_expect(world, s, "get showcase Showcase.mut.last", "\"lamp\"");
    test_assert(world_lamp_intensity(world, s) > 5);
    test_bool(ecs_has(world, bulb, Emissive), true);

    showcase_key(world, s, "L");
    showcase_expect(world, s, "get showcase Showcase.mut.lamp", "false");
    test_flt(world_lamp_intensity(world, s), 0);
    test_bool(ecs_has(world, bulb, Emissive), false);

    showcase_hover(world, s, WORLD_LAMP, WORLD_LAMP_PATH);
    showcase_click(world, s, WORLD_LAMP);
    showcase_key(world, s, "L");
    showcase_expect(world, s, "get showcase Showcase.mut.lamp", "false");
    test_flt(world_lamp_intensity(world, s), 0);

    ecs_fini(world);
}

void Showcase_color_button_cycles_crate(void) {
    // uishowcase/world
    ecs_entity_t s = 0;
    ecs_world_t *world = showcase_load(&s);
    char *colors[3];
    int32_t i;

    colors[0] = showcase_run(world, s, "get showcase.crate box.material.Rgb");
    test_str(colors[0], "{\"Rgb\":{\"r\":200, \"g\":150, \"b\":80}}");
    for (i = 1; i < 3; i ++) {
        showcase_hover(world, s, WORLD_COLOR, WORLD_COLOR_PATH);
        showcase_click(world, s, WORLD_COLOR);
        colors[i] = showcase_run(world, s, "get showcase.crate box.material.Rgb");
    }

    showcase_expect(world, s, "get showcase Showcase.mut.paint", "2");
    showcase_expect(world, s, "get showcase Showcase.mut.last", "\"paint\"");
    test_assert(strcmp(colors[0], colors[1]) != 0);
    test_assert(strcmp(colors[1], colors[2]) != 0);
    test_assert(strcmp(colors[0], colors[2]) != 0);

    showcase_hover(world, s, WORLD_COLOR, WORLD_COLOR_PATH);
    showcase_click(world, s, WORLD_COLOR);
    showcase_expect(world, s, "get showcase Showcase.mut.paint", "0");
    showcase_expect(world, s, "get showcase.crate box.material.Rgb", colors[0]);

    showcase_key(world, s, "P");
    showcase_expect(world, s, "get showcase.crate box.material.Rgb", colors[1]);
    showcase_expect(world, s, "get showcase Showcase.mut.lamp", "false");

    for (i = 0; i < 3; i ++) {
        ecs_os_free(colors[i]);
    }

    ecs_fini(world);
}

void Showcase_occluded_panel_ignores_click(void) {
    // uishowcase/world
    ecs_entity_t s = 0;
    ecs_world_t *world = showcase_load(&s);
    const char *state = "{\"Showcase.mut\":{\"clicks\":0, \"shadows\":true, \"sun\":2, "
        "\"selected\":false, \"last\":\"none\", \"lamp\":false, \"paint\":0, \"reactor\":false}}";

    showcase_hover(world, s, WORLD_HIDDEN, "#0");
    showcase_expect(world, s, "get $ box.picking.PickStatus.hit", "\"cabinet\"");
    showcase_click(world, s, WORLD_HIDDEN);
    showcase_expect(world, s, "get showcase Showcase.mut", state);
    test_flt(world_lamp_intensity(world, s), 0);
    showcase_expect(world, s, "get service.switch Button.mut.down", "false");

    ecs_os_free(showcase_run(world, s, "rm cabinet box.geometry.Box"));
    showcase_hover(world, s, WORLD_HIDDEN, "service.switch");
    showcase_click(world, s, WORLD_HIDDEN);
    showcase_expect(world, s, "get showcase Showcase.mut.lamp", "true");

    ecs_fini(world);
}

/** Window points of the START button on the left end of the screen */
#define TEXTURE_START "[760, 250]"

/** Window points of the STOP button on the right end of the screen */
#define TEXTURE_STOP "[975, 250]"

/** Window points of the screen between the two buttons */
#define TEXTURE_FRAME "[865, 250]"

/** Path of the START button in the UI scene of the texture */
#define TEXTURE_START_PATH "showcase.screen_ui.dashboard.controls.start"

/** Path of the STOP button in the UI scene of the texture */
#define TEXTURE_STOP_PATH "showcase.screen_ui.dashboard.controls.stop"

/** Path of the status text in the UI scene of the texture */
#define TEXTURE_STATUS_PATH "showcase.screen_ui.dashboard.head.status"

/** Check the state of the reactor, its status text and the glow of its core.
 *
 * @param world The world
 * @param session The terminal session
 * @param on Whether the reactor runs
 */
static void texture_expect_reactor(
    ecs_world_t *world,
    ecs_entity_t session,
    bool on)
{
    showcase_expect(world, session, "get showcase Showcase.mut.reactor", on ? "true" : "false");
    showcase_expect(world, session, "get " TEXTURE_STATUS_PATH " box.text.Text.value",
        on ? "\"ONLINE\"" : "\"OFFLINE\"");
    test_bool(ecs_has(world, ecs_lookup(world, "showcase.core"), Emissive), on);
}

/** Get the slice of the curved screen the last pick hit.
 *
 * @param world The world
 * @param session The terminal session
 * @return The path of the slice, owned by the caller
 */
static char* texture_hit_slice(
    ecs_world_t *world,
    ecs_entity_t session)
{
    char *result = showcase_run(world, session, "get $ box.picking.PickStatus.hit");
    size_t len = strlen(result);
    test_assert(len > 2 && result[0] == '"' && result[len - 1] == '"');
    memmove(result, result + 1, len - 2);
    result[len - 2] = '\0';
    test_assert(!strncmp(result, "showcase.screen.slice_", strlen("showcase.screen.slice_")));

    return result;
}

void Showcase_start_through_uv(void) {
    // uishowcase/texture
    ecs_entity_t s = 0;
    ecs_world_t *world = showcase_load(&s);

    showcase_hover(world, s, TEXTURE_START, TEXTURE_START_PATH);
    char *target = showcase_run(world, s, "get $ box.picking.PickStatus.target");
    test_assert(!strncmp(target, "\"showcase.screen_ui.", strlen("\"showcase.screen_ui.")));
    ecs_os_free(target);
    showcase_expect(world, s, "get $ box.picking.PickStatus.view",
        "\"showcase.screen_views.view\"");
    showcase_expect(world, s, "get $ box.picking.PickStatus.hit_view",
        "\"showcase.world_view\"");
    ecs_os_free(texture_hit_slice(world, s));
    showcase_expect(world, s, "get " TEXTURE_START_PATH " Button.mut.hover", "true");
    showcase_expect(world, s, "get " TEXTURE_START_PATH " box.material.Rgb",
        "{\"Rgb\":{\"r\":90, \"g\":140, \"b\":220}}");

    showcase_hover(world, s, TEXTURE_FRAME, "#0");
    showcase_expect(world, s, "get " TEXTURE_START_PATH " Button.mut.hover", "false");
    showcase_expect(world, s, "get " TEXTURE_START_PATH " box.material.Rgb",
        "{\"Rgb\":{\"r\":60, \"g\":100, \"b\":170}}");

    texture_expect_reactor(world, s, false);

    showcase_hover(world, s, TEXTURE_START, TEXTURE_START_PATH);
    showcase_click(world, s, TEXTURE_START);
    texture_expect_reactor(world, s, true);
    showcase_expect(world, s, "get showcase Showcase.mut.last", "\"reactor_start\"");

    showcase_hover(world, s, TEXTURE_START, TEXTURE_START_PATH);
    showcase_click(world, s, TEXTURE_START);
    texture_expect_reactor(world, s, true);

    ecs_fini(world);
}

void Showcase_stop_on_other_slice(void) {
    // uishowcase/texture
    ecs_entity_t s = 0;
    ecs_world_t *world = showcase_load(&s);

    showcase_hover(world, s, TEXTURE_START, TEXTURE_START_PATH);
    char *start = texture_hit_slice(world, s);
    showcase_click(world, s, TEXTURE_START);
    texture_expect_reactor(world, s, true);

    showcase_hover(world, s, TEXTURE_STOP, TEXTURE_STOP_PATH);
    char *stop = texture_hit_slice(world, s);
    test_assert(strcmp(start, stop) != 0);
    char *start_offset = showcase_run(world, s,
        "get %s box.material.texture.Transform.offset_x", start);
    char *stop_offset = showcase_run(world, s,
        "get %s box.material.texture.Transform.offset_x", stop);
    test_assert(strtod(start_offset, NULL) < 0.5);
    test_assert(strtod(stop_offset, NULL) > 0.5);
    showcase_click(world, s, TEXTURE_STOP);
    texture_expect_reactor(world, s, false);
    showcase_expect(world, s, "get showcase Showcase.mut.last", "\"reactor_stop\"");

    ecs_os_free(start);
    ecs_os_free(stop);
    ecs_os_free(start_offset);
    ecs_os_free(stop_offset);
    ecs_fini(world);
}

void Showcase_screen_frame_does_nothing(void) {
    // uishowcase/texture
    ecs_entity_t s = 0;
    ecs_world_t *world = showcase_load(&s);
    const char *state = "{\"Showcase.mut\":{\"clicks\":0, \"shadows\":true, \"sun\":2, "
        "\"selected\":false, \"last\":\"none\", \"lamp\":false, \"paint\":0, \"reactor\":false}}";

    showcase_hover(world, s, TEXTURE_FRAME, "#0");
    ecs_os_free(texture_hit_slice(world, s));
    showcase_click(world, s, TEXTURE_FRAME);
    showcase_expect(world, s, "get showcase Showcase.mut", state);
    texture_expect_reactor(world, s, false);

    showcase_key(world, s, "R");
    showcase_hover(world, s, TEXTURE_FRAME, "#0");
    showcase_click(world, s, TEXTURE_FRAME);
    texture_expect_reactor(world, s, true);
    showcase_expect(world, s, "get showcase Showcase.mut.last", "\"reactor\"");

    ecs_fini(world);
}

void Showcase_reactor_key_toggles(void) {
    // uishowcase/texture
    ecs_entity_t s = 0;
    ecs_world_t *world = showcase_load(&s);

    showcase_key(world, s, "R");
    texture_expect_reactor(world, s, true);
    showcase_expect(world, s, "get showcase Showcase.mut.last", "\"reactor\"");

    showcase_key(world, s, "R");
    texture_expect_reactor(world, s, false);

    showcase_hover(world, s, TEXTURE_START, TEXTURE_START_PATH);
    showcase_click(world, s, TEXTURE_START);
    showcase_key(world, s, "R");
    texture_expect_reactor(world, s, false);

    ecs_fini(world);
}
