/**
 * @file PickClip.c
 * @brief Picking against clips and floats: a scroll view picks only the rows in view, a floating
 * element takes the click over its sibling, and a ClipChildren panel cuts the picks of its child.
 */

#include <box.h>
#include <bake_test.h>
#include <stdlib.h>
#include "render.h"
#include <box_render_null.h>

/** Script of the picking tests: a hud scene with a click counting template */
#define SF_PROBE \
    "using flecs.script\n" \
    "using box.transform\n" \
    "using box.geometry\n" \
    "using box.camera\n" \
    "using box.view\n" \
    "using box.layout\n" \
    "using box.picking\n" \
    "template Probe {\n" \
    "  mut clicks: i32 = 0\n" \
    "  async {\n" \
    "    while true {\n" \
    "      await on.click(this)\n" \
    "      clicks = clicks + 1\n" \
    "    }\n" \
    "  }\n" \
    "}\n"

/** The mutable state of a Probe */
typedef struct {
    int32_t clicks; /**< Clicks the element took */
} sf_mut_t;

/** Get the clicks a Probe element took.
 *
 * @param world The world
 * @param e The element
 * @return The clicks
 */
static int32_t sf_clicks(
    ecs_world_t *world,
    ecs_entity_t e)
{
    ecs_entity_t mut = ecs_lookup(world, "Probe.mut");
    test_assert(mut != 0);
    const sf_mut_t *m = ecs_get_id(world, e, mut);
    test_assert(m != NULL);

    return m->clicks;
}

/** Click at a point of the screen and let the click arrive.
 *
 * @param world The world
 * @param s The terminal session
 * @param cmd The click command
 */
static void sf_click(
    ecs_world_t *world,
    ecs_entity_t s,
    const char *cmd)
{
    ecs_os_free(box_command_run(world, s, cmd, NULL));
    ecs_progress(world, 0);
    ecs_progress(world, 0);
}

void PickClip_scrolled_list_picks_row_under_cursor(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_backend_t backend = box_render_null_backend(box_render_null_new());
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);

    test_assert(ecs_script(world, { .code = SF_PROBE
        "template Row {\n"
        "  Rect: {100, 20}\n"
        "  Interactive\n"
        "  Probe: {}\n"
        "}\n"
        "hud {\n"
        "  Scene: {}\n"
        "  camera {\n"
        "    Position: {0, 0, 100}\n"
        "    Camera: {ortho: true, ortho_scale: 1}\n"
        "  }\n"
        "  list {\n"
        "    Position: {0, 0, 0}\n"
        "    Rect: {100, 40}\n"
        "    Layout: {direction: Column}\n"
        "    Item: {width: {mode: Fixed, value: 100}, height: {mode: Fixed, value: 40}}\n"
        "    Scroll: {vertical: true}\n"
        "    ClipChildren\n"
        "    r0 { Row: {} }\n"
        "    r1 { Row: {} }\n"
        "    r2 { Row: {} }\n"
        "    r3 { Row: {} }\n"
        "    r4 { Row: {} }\n"
        "  }\n"
        "}\n"
        "hud_view {\n"
        "  View: {camera: hud.camera}\n"
        "}\n" }) != 0);

    ecs_entity_t list = ecs_lookup(world, "hud.list");
    ecs_entity_t r0 = ecs_lookup(world, "hud.list.r0");
    ecs_entity_t r1 = ecs_lookup(world, "hud.list.r1");
    ecs_entity_t r3 = ecs_lookup(world, "hud.list.r3");
    test_assert(list != 0 && r0 != 0 && r1 != 0 && r3 != 0);
    ecs_progress(world, 0);

    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    sf_click(world, s, "mouse_click left [640, 350]");
    test_int(sf_clicks(world, r0), 1);
    test_int(sf_clicks(world, r1), 0);

    /* Scrolled by one row, the same point is over the next row */
    ecs_set(world, list, LayoutScroll, { .y = 20, .vertical = true });
    ecs_progress(world, 0);
    sf_click(world, s, "mouse_click left [640, 350]");
    test_int(sf_clicks(world, r0), 1);
    test_int(sf_clicks(world, r1), 1);

    /* Row 3 lies below the view at this offset: clipped, it takes no click */
    test_flt(ecs_get(world, r3, Position)->y, -30);
    sf_click(world, s, "mouse_click left [640, 395]");
    test_int(sf_clicks(world, r3), 0);
    test_int(sf_clicks(world, r0), 1);
    test_int(sf_clicks(world, r1), 1);

    /* Scrolled to the end, row 3 is in view and takes the click */
    ecs_set(world, list, LayoutScroll, { .y = 60, .vertical = true });
    ecs_progress(world, 0);
    sf_click(world, s, "mouse_click left [640, 350]");
    test_int(sf_clicks(world, r3), 1);

    ecs_fini(world);
}

void PickClip_float_takes_click_over_sibling(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_backend_t backend = box_render_null_backend(box_render_null_new());
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);

    test_assert(ecs_script(world, { .code = SF_PROBE
        "hud {\n"
        "  Scene: {}\n"
        "  camera {\n"
        "    Position: {0, 0, 100}\n"
        "    Camera: {ortho: true, ortho_scale: 1}\n"
        "  }\n"
        "  view {\n"
        "    Position: {-10, 10, 0}\n"
        "    Rect: {20, 20}\n"
        "    Layout: {direction: Column}\n"
        "    Item: {width: {mode: Fixed, value: 20}, height: {mode: Fixed, value: 20}}\n"
        "    Scroll: {vertical: true}\n"
        "    ClipChildren\n"
        "    button {\n"
        "      Rect: {20, 10}\n"
        "      Layout: {direction: Column}\n"
        "      Item: {width: {mode: Fixed, value: 20}, height: {mode: Fixed, value: 10}}\n"
        "      list {\n"
        "        Rect: {30, 30}\n"
        "        Float: {h: Left, v: Top, anchor_h: Left, anchor_v: Bottom}\n"
        "        Interactive\n"
        "        Probe: {}\n"
        "      }\n"
        "    }\n"
        "  }\n"
        "  sibling {\n"
        "    Position: {10, -10, 0}\n"
        "    Rect: {20, 20}\n"
        "    Interactive\n"
        "    Probe: {}\n"
        "  }\n"
        "}\n"
        "hud_view {\n"
        "  View: {camera: hud.camera}\n"
        "}\n" }) != 0);

    ecs_entity_t list = ecs_lookup(world, "hud.view.button.list");
    ecs_entity_t sibling = ecs_lookup(world, "hud.sibling");
    test_assert(list != 0 && sibling != 0);
    ecs_progress(world, 0);

    ecs_entity_t s = ecs_shell_session_init(world, NULL);

    /* Where the list overlaps the sibling drawn after it */
    sf_click(world, s, "mouse_click left [645, 370]");
    test_int(sf_clicks(world, list), 1);
    test_int(sf_clicks(world, sibling), 0);

    /* Below the view, outside its clip */
    sf_click(world, s, "mouse_click left [630, 370]");
    test_int(sf_clicks(world, list), 2);
    test_int(sf_clicks(world, sibling), 0);

    /* The sibling where the list does not reach */
    sf_click(world, s, "mouse_click left [655, 370]");
    test_int(sf_clicks(world, list), 2);
    test_int(sf_clicks(world, sibling), 1);

    ecs_fini(world);
}

void PickClip_picking_follows_clip(void) {
    // ui/clip
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_backend_t backend = box_render_null_backend(box_render_null_new());
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);

    test_assert(ecs_script(world, { .code =
        "using flecs.script\n"
        "using box.transform\n"
        "using box.geometry\n"
        "using box.camera\n"
        "using box.view\n"
        "using box.layout\n"
        "using box.picking\n"
        "template Probe {\n"
        "  mut clicks: i32 = 0\n"
        "  async {\n"
        "    while true {\n"
        "      await on.click(this)\n"
        "      clicks = clicks + 1\n"
        "    }\n"
        "  }\n"
        "}\n"
        "hud {\n"
        "  Scene: {}\n"
        "  camera {\n"
        "    Position: {0, 0, 100}\n"
        "    Camera: {ortho: true, ortho_scale: 1}\n"
        "  }\n"
        "  behind {\n"
        "    Position: {30, 0, 0}\n"
        "    Rect: {40, 40}\n"
        "    Interactive\n"
        "    Probe: {}\n"
        "  }\n"
        "  panel {\n"
        "    Position: {-10, 0, 0}\n"
        "    Rect: {40, 40}\n"
        "    child {\n"
        "      Position: {0, 0, 0}\n"
        "      Rect: {120, 20}\n"
        "      Interactive\n"
        "      Probe: {}\n"
        "    }\n"
        "  }\n"
        "}\n"
        "hud_view {\n"
        "  View: {camera: hud.camera}\n"
        "}\n" }) != 0);

    typedef struct { int32_t clicks; } Mut;
    ecs_entity_t mut = ecs_lookup(world, "Probe.mut");
    ecs_entity_t behind = ecs_lookup(world, "hud.behind");
    ecs_entity_t panel = ecs_lookup(world, "hud.panel");
    ecs_entity_t child = ecs_lookup(world, "hud.panel.child");
    test_assert(mut != 0);
    ecs_progress(world, 0);

    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    ecs_os_free(box_command_run(world, s, "mouse_click left [670, 360]", NULL));
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(((const Mut*)ecs_get_id(world, child, mut))->clicks, 1);
    test_int(((const Mut*)ecs_get_id(world, behind, mut))->clicks, 0);

    ecs_add_id(world, panel, ClipChildren);
    ecs_progress(world, 0);
    ecs_os_free(box_command_run(world, s, "mouse_click left [670, 360]", NULL));
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(((const Mut*)ecs_get_id(world, child, mut))->clicks, 1);
    test_int(((const Mut*)ecs_get_id(world, behind, mut))->clicks, 1);

    ecs_os_free(box_command_run(world, s, "mouse_click left [640, 360]", NULL));
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(((const Mut*)ecs_get_id(world, child, mut))->clicks, 2);
    test_int(((const Mut*)ecs_get_id(world, behind, mut))->clicks, 1);

    ecs_os_free(box_command_run(world, s, "mouse_click left [580, 360]", NULL));
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(((const Mut*)ecs_get_id(world, child, mut))->clicks, 2);
    test_int(((const Mut*)ecs_get_id(world, behind, mut))->clicks, 1);

    ecs_fini(world);
}

void PickClip_picking_follows_clip_away_from_origin(void) {
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_backend_t backend = box_render_null_backend(box_render_null_new());
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);

    test_assert(ecs_script(world, { .code = SF_PROBE
        "hud {\n"
        "  Scene: {}\n"
        "  camera {\n"
        "    Position: {3000, 0, 100}\n"
        "    Camera: {ortho: true, ortho_scale: 1}\n"
        "  }\n"
        "  behind {\n"
        "    Position: {3030, 0, 0}\n"
        "    Rect: {40, 40}\n"
        "    Interactive\n"
        "    Probe: {}\n"
        "  }\n"
        "  panel {\n"
        "    Position: {2990, 0, 0}\n"
        "    Rect: {40, 40}\n"
        "    ClipChildren\n"
        "    child {\n"
        "      Position: {0, 0, 0}\n"
        "      Rect: {120, 20}\n"
        "      Interactive\n"
        "      Probe: {}\n"
        "    }\n"
        "  }\n"
        "}\n"
        "hud_view {\n"
        "  View: {camera: hud.camera}\n"
        "}\n" }) != 0);

    ecs_entity_t behind = ecs_lookup(world, "hud.behind");
    ecs_entity_t child = ecs_lookup(world, "hud.panel.child");
    test_assert(behind != 0);
    test_assert(child != 0);
    ecs_progress(world, 0);

    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    sf_click(world, s, "mouse_click left [640, 360]");
    test_int(sf_clicks(world, child), 1);
    test_int(sf_clicks(world, behind), 0);

    sf_click(world, s, "mouse_click left [670, 360]");
    test_int(sf_clicks(world, child), 1);
    test_int(sf_clicks(world, behind), 1);

    sf_click(world, s, "mouse_click left [580, 360]");
    test_int(sf_clicks(world, child), 1);
    test_int(sf_clicks(world, behind), 1);

    ecs_fini(world);
}
