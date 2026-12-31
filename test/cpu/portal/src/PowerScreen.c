/**
 * @file PowerScreen.c
 * @brief The power distribution screen and the generator screen of test/assets/portal on the
 * power of three sectors and two units: what they show, and the breaker, LOAD SHED, ALL ON and
 * START / STOP buttons clicked with an aim like a walker's crosshair at the middle of the view.
 */

#include "screen_test.h"

/** The sectors hall, vault (essential) and yard (draws nothing), two units, a grid, the power screen and the screen of
 * unit g1 side by side 2 m apart, 1.35 m up facing +z, and a camera looking at them along -z.
 * A screen is 1.42 by 0.62 m, 710 by 310 virtual pixels. */
#define POWER_SCREEN_SCENE \
    "using box.transform\n" \
    "using box.camera\n" \
    "using box.view\n" \
    "using box.surface\n" \
    "window { Surface: {width: 1280, height: 720} }\n" \
    "site {}\n" \
    "hall { PowerBreaker: {demand: 20}; SiteLabel: {\"HALL\", 0}; (PartOf, site) }\n" \
    "vault { PowerBreaker: {demand: 30, essential: true}; SiteLabel: {\"VAULT\", 1}; (PartOf, site) }\n" \
    "yard { PowerBreaker: {}; SiteLabel: {\"YARD\", 2}; (PartOf, site) }\n" \
    "g1 {\n" \
    "  PowerGenerator: {running: true, rpm: 1500, coolant: 78, fuel: 0.8, capacity: 60}\n" \
    "  SiteLabel: {\"UNIT G1\", 0}\n" \
    "  (PartOf, site)\n" \
    "}\n" \
    "g2 {\n" \
    "  PowerGenerator: {running: true, rpm: 1500, coolant: 78, fuel: 0.8, capacity: 60}\n" \
    "  SiteLabel: {\"UNIT G2\", 1}\n" \
    "  (PartOf, site)\n" \
    "}\n" \
    "PowerGrid grid(site: site)\n" \
    "console {\n" \
    "  PowerScreen power(\n" \
    "    width: 1.42, height: 0.62, grid: grid)\n" \
    "  {\n" \
    "    Position: {0, 1.35, 0}\n" \
    "  }\n" \
    "  GeneratorScreen gen(width: 1.42, height: 0.62, unit: g1, title: \"GENERATOR G1\")\n" \
    "  {\n" \
    "    Position: {2, 1.35, 0}\n" \
    "  }\n" \
    "}\n" \
    "camera {\n" \
    "  Position: {0, 1.35, 2}\n" \
    "  Camera: {}\n" \
    "}\n" \
    "view {\n" \
    "  View: {camera: camera}\n" \
    "}\n"

/** Path of the breaker of the hall, in the first column */
#define POWER_HALL "console.power.body.breakers.cells.column_0.sector_0"

/** Path of the breaker of the vault, in the second column */
#define POWER_VAULT "console.power.body.breakers.cells.column_1.sector_1"

/** Path of the buttons below the breakers and the note beside them */
#define POWER_FOOTER "console.power.body.breakers.footer"

/** Path of the panel with the state and the buttons of unit g1 */
#define POWER_UNIT "console.gen.body.side"

/** Create the world of POWER_SCREEN_SCENE with the widgets, the screen and the power templates,
 * and let the grid tick and the layout settle.
 *
 * @return The world
 */
static ecs_world_t* power_screen_world(void)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    screen_load(world, "test/assets/ui/widgets.flecs", "box.ui.widgets");
    screen_load(world, "test/assets/equipment/screen.flecs", NULL);
    screen_load(world, "test/assets/equipment/power.flecs", NULL);
    screen_load(world, "test/assets/equipment/power_screen.flecs", NULL);
    screen_load(world, "test/assets/equipment/generator_screen.flecs", NULL);
    test_assert(ecs_script(world, { .code = POWER_SCREEN_SCENE }) != 0);
    screen_run(world, 20);

    return world;
}

void PowerScreen_shows_sectors(void) {
    ecs_world_t *world = power_screen_world();

    test_str(screen_text(world, "console.power.header.band.caption"), "POWER // DISTRIBUTION");
    test_str(screen_text(world, "console.power.header.band.state"), "2 UNITS " MIDDLE_DOT " 50 / 120 kW");
    test_str(screen_text(world, POWER_HALL ".about.title"), "HALL");
    test_str(screen_text(world, POWER_VAULT ".about.title"), "VAULT");
    test_str(screen_text(world, POWER_HALL ".about.status.word"), "LIVE");
    test_str(screen_text(world, POWER_HALL ".about.status.draw"), "20.0 kW");
    test_str(screen_text(world, "console.power.body.supply.unit_1.speed.head.amount"), "ONLINE");
    test_str(screen_text(world, "console.power.body.supply.load.head.amount"), "50 / 120 kW");
    test_str(screen_text(world, POWER_FOOTER ".message"), "0 of 3 breakers off");

    ecs_fini(world);
}

void PowerScreen_breaker_button(void) {
    ecs_world_t *world = power_screen_world();

    screen_click(world, POWER_HALL, 2);
    test_flt(screen_get(world, "hall", "PowerBreaker", "off"), 1);
    test_flt(screen_get(world, "vault", "PowerBreaker", "off"), 0);

    screen_run(world, 8);
    test_flt(screen_get(world, "hall", "PowerBreaker", "dark"), 1);
    test_str(screen_text(world, POWER_HALL ".about.status.word"), "OFF");
    test_str(screen_text(world, POWER_FOOTER ".message"), "1 of 3 breakers off");
    test_str(screen_text(world, "console.power.header.band.state"), "2 UNITS " MIDDLE_DOT " 30 / 120 kW");

    /* Another click closes it again */
    screen_click(world, POWER_HALL, 2);
    test_flt(screen_get(world, "hall", "PowerBreaker", "off"), 0);
    screen_run(world, 8);
    test_flt(screen_get(world, "hall", "PowerBreaker", "dark"), 0);
    test_str(screen_text(world, POWER_HALL ".about.status.word"), "LIVE");

    ecs_fini(world);
}

void PowerScreen_load_shed_and_restore(void) {
    ecs_world_t *world = power_screen_world();

    /* LOAD SHED keeps the essential vault */
    screen_click(world, POWER_FOOTER ".shed", 2);
    test_flt(screen_get(world, "hall", "PowerBreaker", "off"), 1);
    test_flt(screen_get(world, "yard", "PowerBreaker", "off"), 1);
    test_flt(screen_get(world, "vault", "PowerBreaker", "off"), 0);

    screen_click(world, POWER_FOOTER ".restore", 2);
    test_flt(screen_get(world, "hall", "PowerBreaker", "off"), 0);
    test_flt(screen_get(world, "yard", "PowerBreaker", "off"), 0);
    test_flt(screen_get(world, "vault", "PowerBreaker", "off"), 0);

    ecs_fini(world);
}

void PowerScreen_no_power(void) {
    ecs_world_t *world = power_screen_world();

    screen_set(world, "g1", "PowerGenerator", "running", false);
    screen_set(world, "g2", "PowerGenerator", "running", false);
    screen_run(world, 100);

    test_str(screen_text(world, "console.power.header.band.state"), "0 UNITS " MIDDLE_DOT " 0 / 0 kW");
    test_str(screen_text(world, POWER_HALL ".about.status.word"), "NO POWER");
    test_str(screen_text(world, POWER_FOOTER ".message"), "NO POWER " MIDDLE_DOT " START A UNIT");

    ecs_fini(world);
}

void PowerScreen_generator_shows_unit(void) {
    ecs_world_t *world = power_screen_world();

    test_str(screen_text(world, "console.gen.header.band.caption"), "GENERATOR G1");
    test_str(screen_text(world, "console.gen.header.band.state"), "ONLINE");
    test_str(screen_text(world, POWER_UNIT ".state"), "ONLINE");
    test_str(screen_text(world, "console.gen.body.gauges.dials.speed.amount"), "1506");
    test_str(screen_text(world, POWER_UNIT ".fuel.head.amount"), "80%");

    ecs_fini(world);
}

void PowerScreen_generator_stop_and_start(void) {
    ecs_world_t *world = power_screen_world();

    screen_click(world, POWER_UNIT ".buttons.stop", 2);
    test_flt(screen_get(world, "g1", "PowerGenerator", "running"), 0);

    /* The unit spins down, the other one still carries the sectors */
    screen_run(world, 100);
    test_assert(screen_get(world, "g1", "PowerGenerator", "rpm") < 30);
    test_str(screen_text(world, "console.gen.header.band.state"), "STOPPED");
    test_str(screen_text(world, "console.gen.body.gauges.dials.speed.amount"), "0");
    test_flt(screen_get(world, "hall", "PowerBreaker", "dark"), 0);

    screen_click(world, POWER_UNIT ".buttons.start", 2);
    test_flt(screen_get(world, "g1", "PowerGenerator", "running"), 1);
    screen_run(world, 100);
    test_assert(screen_get(world, "g1", "PowerGenerator", "rpm") > 1200);
    test_str(screen_text(world, "console.gen.header.band.state"), "ONLINE");

    ecs_fini(world);
}
