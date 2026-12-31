/**
 * @file Parts.c
 * @brief The gate, hatch and lift screens of test/assets/portal on things a template makes, each of
 * two of its instances: a screen lists what is a PartOf its own one, in order, and asks it.
 */

#include "screen_test.h"

/** Two ferries, each with two hatches that open at once, a lift of three floors
 * and a room with a warp end, of the gate a or b, and the screens of the first, 4 m apart. */
#define PARTS_SCENE \
    "using flecs.script\n" \
    "using box.transform\n" \
    "using box.camera\n" \
    "using box.view\n" \
    "using box.portal\n" \
    "using box.streaming\n" \
    "using box.surface\n" \
    "window { Surface: {width: 1280, height: 720} }\n" \
    "template TestHatch {\n" \
    "  mut open = false\n" \
    "  Hatch: {open: open}\n" \
    "  async {\n" \
    "    while true {\n" \
    "      const e = await HatchToggle\n" \
    "      if e.hatch == this { open = !open }\n" \
    "    }\n" \
    "  }\n" \
    "}\n" \
    "template Ferry {\n" \
    "  prop gate: entity = 0\n" \
    "  prop name: string = \"\"\n" \
    "  mut target: i32 = 0\n" \
    "  LiftState: {target: target, open: true}\n" \
    "  TestHatch aft { SiteLabel: {\"AFT\", 1}; (PartOf, this) }\n" \
    "  TestHatch fore { SiteLabel: {\"FORE\", 0}; (PartOf, this) }\n" \
    "  LiftFloors: {[{\"HOLD\", 0}, {\"DECK\", 4}, {\"BRIDGE\", 8}]}\n" \
    "  room {\n" \
    "    Sector\n" \
    "    AreaVolume: {shape: [{-2, -2}, {2, -2}, {2, 2}, {-2, 2}], height: 3}\n" \
    "    warp {\n" \
    "      Position: {0, 1.2, -2}\n" \
    "      Portal\n" \
    "      AreaRect: {size: {2, 2}, normal: {0, 0, -1}}\n" \
    "      PortalSides: {front: room, back: room}\n" \
    "      GateEnd: {}\n" \
    "      SiteLabel: {name, 0}\n" \
    "      (PartOf, gate)\n" \
    "    }\n" \
    "  }\n" \
    "  async {\n" \
    "    while true {\n" \
    "      const e = await LiftCall\n" \
    "      if e.lift == this { target = e.stop }\n" \
    "    }\n" \
    "  }\n" \
    "}\n" \
    "gates {\n" \
    "  a { Position: {0, 1.2, -40}; Portal; AreaRect: {size: {2, 2}, normal: {0, 0, 1}} }\n" \
    "  b { Position: {9, 1.2, -40}; Portal; AreaRect: {size: {2, 2}, normal: {0, 0, 1}} }\n" \
    "}\n" \
    "Ferry one(gate: gates.a, name: \"FERRY ONE\") { Position: {0, 0, -60} }\n" \
    "Ferry two(gate: gates.b, name: \"FERRY TWO\") { Position: {30, 0, -60} }\n" \
    "console {\n" \
    "  HatchScreen hatches(site: one, width: 0.8, height: 0.42, pixels: 240) {\n" \
    "    Position: {0, 1.35, 0}\n" \
    "  }\n" \
    "  LiftScreen lift(lift: one, width: 0.42, height: 0.45, pixels: 240) {\n" \
    "    Position: {4, 1.35, 0}\n" \
    "  }\n" \
    "  LiftCallScreen landing(lift: one, stop: 1, width: 0.3, height: 0.26, pixels: 140) {\n" \
    "    Position: {8, 1.35, 0}\n" \
    "  }\n" \
    "  GateScreen dial(gate: gates.a, width: 1.2, height: 0.72) {\n" \
    "    Position: {12, 1.35, 0}\n" \
    "  }\n" \
    "}\n" \
    "camera { Position: {0, 1.35, 2}; Camera: {} }\n" \
    "view { View: {camera: camera} }\n"

/** Create the world of PARTS_SCENE.
 *
 * @return The world
 */
static ecs_world_t* parts_world(void)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    screen_load(world, "test/assets/ui/widgets.flecs", "box.ui.widgets");
    screen_load(world, "test/assets/portal/door.flecs", NULL);
    screen_load(world, "test/assets/equipment/screen.flecs", NULL);
    screen_load(world, "test/assets/equipment/gate_screen.flecs", NULL);
    screen_load(world, "test/assets/equipment/hatch_screen.flecs", NULL);
    screen_load(world, "test/assets/equipment/lift_screen.flecs", NULL);
    test_assert(ecs_script(world, { .code = PARTS_SCENE }) != 0);
    screen_run(world, 10);

    return world;
}

void Parts_hatches(void) {
    ecs_world_t *world = parts_world();

    test_str(screen_text(world, "console.hatches.list.hatch_0.about.title"), "FORE");
    test_str(screen_text(world, "console.hatches.list.hatch_1.about.title"), "AFT");
    test_assert(ecs_lookup(world, "console.hatches.list.hatch_2") == 0);

    screen_click(world, "console.hatches.list.hatch_1.toggle", 1);
    test_flt(screen_get(world, "one.aft", "Hatch", "open"), 1);
    test_flt(screen_get(world, "one.fore", "Hatch", "open"), 0);
    test_flt(screen_get(world, "two.aft", "Hatch", "open"), 0);
    test_str(screen_text(world, "console.hatches.header.band.state"), "1/2 OPEN");

    ecs_fini(world);
}

void Parts_lift(void) {
    ecs_world_t *world = parts_world();

    /* The floors from the lowest up, whatever their order in the scene */
    test_str(screen_text(world, "console.lift.list.stops.floor_0.press.caption"), "HOLD");
    test_str(screen_text(world, "console.lift.list.stops.floor_2.press.caption"), "BRIDGE");
    test_assert(ecs_lookup(world, "console.lift.list.stops.floor_3") == 0);
    test_str(screen_text(world, "console.lift.where.line.floor_name"), "HOLD");

    screen_click(world, "console.lift.list.stops.floor_2.press", 1);
    test_flt(screen_get(world, "one", "LiftState", "target"), 2);
    screen_click(world, "console.landing.list.call.press", 1);
    test_flt(screen_get(world, "one", "LiftState", "target"), 1);
    test_flt(screen_get(world, "two", "LiftState", "target"), 0);

    ecs_fini(world);
}

void Parts_gate(void) {
    ecs_world_t *world = parts_world();
    ecs_entity_t gate = screen_e(world, "gates.a");

    test_str(screen_text(world, "console.dial.list.rows.bay_0.about.title"), "FERRY ONE");
    test_assert(ecs_lookup(world, "console.dial.list.rows.bay_1") == 0);

    screen_click(world, "console.dial.list.rows.bay_0.dial", 1);
    test_uint(ecs_get(world, gate, PortalLink)->portal, screen_e(world, "one.room.warp"));
    test_str(screen_text(world, "console.dial.header.header.band.state"), "FERRY ONE");

    ecs_fini(world);
}
