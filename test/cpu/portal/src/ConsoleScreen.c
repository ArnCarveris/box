/**
 * @file ConsoleScreen.c
 * @brief The access control screen of test/assets/equipment/doors_screen.flecs on two doors: it
 * lists them, locks and unlocks them through PortalDoor.locked with clicks aimed like a walker's
 * crosshair at the middle of the view, lights the control under it, and takes no clicks from
 * beyond its range, where it asks to come closer.
 */

#include "screen_test.h"
#include <string.h>

/** A window, two doors into a room behind them, door a asked to be open, the screen 1.35 m up
 * facing +z and a camera looking at it along -z from 2 m. The screen is 1.92 by 0.72 m, 960 by 360
 * virtual pixels. */
#define SCREEN_SCENE \
    "using box.transform\n" \
    "using box.geometry\n" \
    "using box.camera\n" \
    "using box.view\n" \
    "using box.view\n" \
    "using box.portal\n" \
    "using box.surface\n" \
    "window { Surface: {width: 1280, height: 720} }\n" \
    "back {\n" \
    "  Sector\n" \
    "  AreaVolume: {shape: [{-15, -20}, {15, -20}, {15, -10}, {-15, -10}], height: 3}\n" \
    "}\n" \
    "doors {\n" \
    "  a {\n" \
    "    Position: {-10, 1.2, -10}\n" \
    "    Portal\n" \
    "    AreaRect: {size: {2, 2.4}, normal: {0, 0, 1}}\n" \
    "    PortalDoor: {open: true}\n" \
    "    SiteLabel: {\"DOOR A\", 0}\n" \
    "    (PartOf, doors)\n" \
    "  }\n" \
    "  b {\n" \
    "    Position: {10, 1.2, -10}\n" \
    "    Portal\n" \
    "    AreaRect: {size: {2, 2.4}, normal: {0, 0, 1}}\n" \
    "    PortalDoor: {}\n" \
    "    SiteLabel: {\"DOOR B\", 1}\n" \
    "    (PartOf, doors)\n" \
    "  }\n" \
    "}\n" \
    "shed {\n" \
    "  door {\n" \
    "    Position: {0, 1.2, -10}\n" \
    "    Portal\n" \
    "    AreaRect: {size: {2, 2.4}, normal: {0, 0, 1}}\n" \
    "    PortalDoor: {}\n" \
    "    SiteLabel: {\"SHED\", 2}\n" \
    "    (PartOf, shed)\n" \
    "  }\n" \
    "}\n" \
    "console {\n" \
    "  DoorsScreen screen(\n" \
    "    width: 1.92, height: 0.72, site: doors)\n" \
    "  {\n" \
    "    Position: {0, 1.35, 0}\n" \
    "  }\n" \
    "}\n" \
    "camera {\n" \
    "  Position: {0, 1.35, 2}\n" \
    "  Camera: {}\n" \
    "}\n" \
    "view {\n" \
    "  View: {camera: camera}\n" \
    "}\n"

/** Path of the row of door a, in the first column */
#define SCREEN_ROW_A "console.screen.list.first.door_0"

/** Path of the row of door b, in the second column */
#define SCREEN_ROW_B "console.screen.list.second.door_1"

/** Path of the hint to come closer */
#define SCREEN_HINT "console.screen.back.far.hint"

/** Create the world of SCREEN_SCENE with the widgets, the door and the screen templates, and
 * let the templates, the layout and the door settle.
 *
 * @return The world
 */
static ecs_world_t* screen_world(void)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    screen_load(world, "test/assets/ui/widgets.flecs", "box.ui.widgets");
    screen_load(world, "test/assets/portal/door.flecs", NULL);
    screen_load(world, "test/assets/equipment/screen.flecs", NULL);
    screen_load(world, "test/assets/equipment/doors_screen.flecs", NULL);
    test_assert(ecs_script(world, { .code = SCREEN_SCENE }) != 0);
    screen_run(world, 20);

    return world;
}

/** Get whether the portal of a door is locked.
 *
 * @param world The world
 * @param path Path of the door
 * @return PortalDoor.locked
 */
static bool screen_locked(
    ecs_world_t *world,
    const char *path)
{
    return screen_get(world, path, "PortalDoor", "locked") != 0;
}

void ConsoleScreen_lists_doors(void) {
    ecs_world_t *world = screen_world();

    test_str(screen_text(world, SCREEN_ROW_A ".about.title"), "DOOR A");
    test_str(screen_text(world, SCREEN_ROW_B ".about.title"), "DOOR B");
    test_str(screen_text(world, SCREEN_ROW_A ".about.status.word"), "OPEN");
    test_str(screen_text(world, SCREEN_ROW_B ".about.status.word"), "CLOSED");
    test_str(screen_text(world, SCREEN_ROW_A ".lock.caption"), "LOCK");
    test_str(screen_text(world, "console.screen.header.band.caption"), "ACCESS CONTROL");
    test_str(screen_text(world, "console.screen.header.band.state"), "0/2 LOCKED");

    ecs_fini(world);
}

void ConsoleScreen_finds_doors(void) {
    ecs_world_t *world = screen_world();

    /* A door that comes is listed in the order of its label, one without a label is not */
    test_assert(ecs_script(world, { .code =
        "using box.transform\n"
        "using box.view\n"
        "using box.portal\n"
        "doors {\n"
        "  c {\n"
        "    Position: {5, 1.2, -10}\n"
        "    Portal\n"
        "    AreaRect: {size: {2, 2.4}, normal: {0, 0, 1}}\n"
        "    SiteLabel: {\"DOOR C\", -1}\n"
        "    (PartOf, doors)\n"
        "    PortalDoor: {}\n"
        "  }\n"
        "  d {\n"
        "    Position: {-5, 1.2, -10}\n"
        "    Portal\n"
        "    AreaRect: {size: {2, 2.4}, normal: {0, 0, 1}}\n"
        "    PortalDoor: {}\n"
        "    (PartOf, doors)\n"
        "  }\n"
        "}\n" }) != 0);
    screen_run(world, 4);
    test_str(screen_text(world, "console.screen.header.band.state"), "0/3 LOCKED");
    test_str(screen_text(world, SCREEN_ROW_A ".about.title"), "DOOR C");

    /* The doors of another place are not the screen's to lock */
    screen_click(world, "console.screen.footer.lockdown", 2);
    test_bool(screen_locked(world, "doors.c"), true);
    test_bool(screen_locked(world, "doors.a"), true);
    test_bool(screen_locked(world, "doors.d"), false);
    test_bool(screen_locked(world, "shed.door"), false);

    /* One that goes is gone from the list */
    ecs_delete(world, screen_e(world, "doors.c"));
    screen_run(world, 4);
    test_str(screen_text(world, "console.screen.header.band.state"), "2/2 LOCKED");
    test_str(screen_text(world, SCREEN_ROW_A ".about.title"), "DOOR A");

    ecs_fini(world);
}

void ConsoleScreen_lock_shuts_door(void) {
    ecs_world_t *world = screen_world();
    ecs_entity_t a = screen_e(world, "doors.a");
    test_assert(ecs_get(world, a, PortalCover)->open > 0.98f);

    screen_click(world, SCREEN_ROW_A ".lock", 2);
    test_bool(screen_locked(world, "doors.a"), true);
    test_bool(screen_locked(world, "doors.b"), false);

    /* The door is asked to be open, but a locked door shuts and stays shut */
    screen_run(world, 20);
    test_assert(ecs_get(world, a, PortalCover)->open < 0.02f);
    test_str(screen_text(world, SCREEN_ROW_A ".about.status.word"), "LOCKED");
    test_str(screen_text(world, SCREEN_ROW_A ".lock.caption"), "UNLOCK");
    test_str(screen_text(world, "console.screen.header.band.state"), "1/2 LOCKED");

    ecs_fini(world);
}

void ConsoleScreen_unlock_opens_again(void) {
    ecs_world_t *world = screen_world();
    ecs_entity_t a = screen_e(world, "doors.a");

    screen_click(world, SCREEN_ROW_A ".lock", 2);
    screen_run(world, 20);
    test_assert(ecs_get(world, a, PortalCover)->open < 0.02f);

    screen_click(world, SCREEN_ROW_A ".lock", 2);
    test_bool(screen_locked(world, "doors.a"), false);
    screen_run(world, 20);
    test_assert(ecs_get(world, a, PortalCover)->open > 0.98f);
    test_str(screen_text(world, SCREEN_ROW_A ".lock.caption"), "LOCK");

    ecs_fini(world);
}

void ConsoleScreen_lockdown_and_release(void) {
    ecs_world_t *world = screen_world();

    screen_click(world, "console.screen.footer.lockdown", 2);
    test_bool(screen_locked(world, "doors.a"), true);
    test_bool(screen_locked(world, "doors.b"), true);
    screen_run(world, 2);
    test_str(screen_text(world, "console.screen.header.band.state"), "2/2 LOCKED");

    screen_click(world, "console.screen.footer.release", 2);
    test_bool(screen_locked(world, "doors.a"), false);
    test_bool(screen_locked(world, "doors.b"), false);

    ecs_fini(world);
}

void ConsoleScreen_hover(void) {
    ecs_world_t *world = screen_world();
    test_assert(ecs_lookup(world, SCREEN_ROW_A ".lock.around") == 0);

    /* The button under the crosshair glows, with a wider outline */
    screen_click(world, SCREEN_ROW_A ".lock", 2);
    test_assert(ecs_lookup(world, SCREEN_ROW_A ".lock.around") != 0);
    test_assert(ecs_lookup(world, SCREEN_ROW_B ".lock.around") == 0);
    test_flt(ecs_get(world, screen_e(world, SCREEN_ROW_A ".lock.body"), Border)->width, 2);
    test_int(ecs_get(world, screen_e(world, SCREEN_ROW_A ".lock.caption"), Rgb)->r, 235);

    /* And no longer once it is on another one */
    screen_click(world, "console.screen.footer.release", 2);
    test_assert(ecs_lookup(world, SCREEN_ROW_A ".lock.around") == 0);
    test_assert(ecs_lookup(world, "console.screen.footer.release.around") != 0);
    test_flt(ecs_get(world, screen_e(world, SCREEN_ROW_A ".lock.body"), Border)->width, 1.25);

    ecs_fini(world);
}

void ConsoleScreen_out_of_range(void) {
    ecs_world_t *world = screen_world();

    /* Beyond the range of 3 m the click goes past the controls, and the screen says so */
    screen_click(world, SCREEN_ROW_A ".lock", 4);
    test_bool(screen_locked(world, "doors.a"), false);
    test_str(screen_text(world, SCREEN_HINT ".caption"), "MOVE CLOSER TO USE");

    screen_click(world, SCREEN_ROW_A ".lock", 2.5f);
    test_bool(screen_locked(world, "doors.a"), true);
    test_assert(ecs_lookup(world, SCREEN_HINT) == 0);

    /* Nor where it has no control */
    screen_click(world, "console.screen.footer.gap", 2.5f);
    test_assert(ecs_lookup(world, SCREEN_HINT) == 0);

    ecs_fini(world);
}
