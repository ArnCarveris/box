/**
 * @file Ship.c
 * @brief The ship screens of test/assets/portal on one ship: the chart of its route with the
 * marks of its waypoints and the ship, and the harbour, engine, navigation and helm screens,
 * each of which shows what its ShipStatus says and follows a change of it.
 */

#include "screen_test.h"

/** The ship at its mooring, and a route of three waypoints, a quay, a buoy 50 m from it and a
 * reef 200 m from it. A chart of 100 by 100 m in 240 by 240 pixels, two
 * pixels to a metre inside its margin. */
#define SHIP_SCENE \
    "freighter {\n" \
    "  ShipStatus: {\n" \
    "    x: 55, z: 30, heading: 270, speed: 0, rudder: 0, telegraph: 0, rpm: 0, load: 0.1,\n" \
    "    exhaust: 120, heel: 0, trim: 0, eta: -1, sails: 272, moored: true, manual: false\n" \
    "  }\n" \
    "}\n" \
    "const route: ChartWaypoint[] = [{\"QUAY\", 55, 30}, {\"BUOY\", 85, 70}, {\"REEF\", -65, -130}]\n" \
    "freighter { ChartRoute: {name: \"FREIGHTER\", points: route} }\n" \
    "traffic { TrafficState: {} }\n" \
    "chart {\n" \
    "  RouteChart: {\n" \
    "    points: [{\"A\", 10, 20}, {\"B\", 90, 20}, {\"C\", 50, 80}], ship: freighter,\n" \
    "    x0: 0, z0: 0, x1: 100, z1: 100, width: 240, height: 240\n" \
    "  }\n" \
    "}\n" \
    "console {\n" \
    "  TrafficPage harbour(crafts: [freighter], state: traffic)\n" \
    "  EngineScreen engine(ship: freighter)\n" \
    "  NavigationScreen nav(ship: freighter, route: route)\n" \
    "  HelmScreen helm(ship: freighter)\n" \
    "  NavigationScreen adrift(ship: freighter)\n" \
    "}\n"

/** Create a world with the screen and ship templates and the scene of SHIP_SCENE.
 *
 * @return The world
 */
static ecs_world_t* ship_world(void)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    screen_load(world, "test/assets/ui/widgets.flecs", "box.ui.widgets");
    screen_load(world, "test/assets/equipment/screen.flecs", NULL);
    screen_load(world, "test/assets/portal/door.flecs", NULL);
    screen_load(world, "test/assets/equipment/ship_chart.flecs", NULL);
    screen_load(world, "test/assets/vehicles/drone.flecs", NULL);
    screen_load(world, "test/assets/equipment/harbour_screen.flecs", NULL);
    screen_load(world, "test/assets/equipment/engine_screen.flecs", NULL);
    screen_load(world, "test/assets/equipment/navigation_screen.flecs", NULL);
    screen_load(world, "test/assets/equipment/helm_screen.flecs", NULL);
    test_assert(ecs_script(world, { .code = SHIP_SCENE }) != 0);
    screen_run(world, 4);

    return world;
}

/** Write a member of the ShipStatus of the ship and let the screens follow.
 *
 * @param world The world
 * @param member Name of the member
 * @param value The value, a bool as 0 or 1
 */
static void ship_set(
    ecs_world_t *world,
    const char *member,
    double value)
{
    screen_set(world, "freighter", "ShipStatus", member, value);
    screen_run(world, 4);
}

/** Check where a mark of a chart is.
 *
 * @param world The world
 * @param path Path of the mark
 * @param x Offset of the mark from the middle of the chart, to the right
 * @param y Offset of the mark from the middle of the chart, up
 */
static void ship_check_mark(
    ecs_world_t *world,
    const char *path,
    float x,
    float y)
{
    const Position *p = ecs_get(world, screen_e(world, path), Position);
    test_assert(p != NULL);
    test_assert(fabsf(p->x - x) < 0.01f);
    test_assert(fabsf(p->y - y) < 0.01f);
}

/** Check the color of an element.
 *
 * @param world The world
 * @param path Path of the element with the Rgb
 * @param r Red
 * @param g Green
 * @param b Blue
 */
static void ship_check_color(
    ecs_world_t *world,
    const char *path,
    int r,
    int g,
    int b)
{
    const Rgb *rgb = ecs_get(world, screen_e(world, path), Rgb);
    test_assert(rgb != NULL);
    test_int(rgb->r, r);
    test_int(rgb->g, g);
    test_int(rgb->b, b);
}

void Ship_chart_marks(void) {
    ecs_world_t *world = ship_world();

    /* A mark on each waypoint, and a line through them back to the first */
    test_assert(ecs_lookup(world, "chart.waypoint_0") != 0);
    test_assert(ecs_lookup(world, "chart.waypoint_2") != 0);
    test_assert(ecs_lookup(world, "chart.waypoint_3") == 0);
    test_flt(screen_width(world, "chart"), 240);

    const Path2D *line = ecs_get(world, screen_e(world, "chart.line_path"), Path2D);
    test_assert(line != NULL);
    test_int(ecs_vec_count(&line->segments), 3);

    /* North (+z) is up and east (-x) right, two pixels to a metre from (50, 50) */
    ship_check_mark(world, "chart.waypoint_0", 80, -60);
    ship_check_mark(world, "chart.waypoint_1", -80, -60);
    ship_check_mark(world, "chart.waypoint_2", 0, 60);
    ship_check_mark(world, "chart.dock", 80, -60);

    ecs_fini(world);
}

void Ship_chart_ship_mark(void) {
    ecs_world_t *world = ship_world();
    ship_check_mark(world, "chart.vessel.mark", -10, -40);
    test_assert(ecs_lookup(world, "chart.vessel.ring") == 0);

    /* The mark follows the ship and turns to its heading, clockwise from north */
    ship_set(world, "x", 25);
    ship_set(world, "z", 60);
    ship_check_mark(world, "chart.vessel.mark", 50, 20);

    const Rotation *r = ecs_get(world, screen_e(world, "chart.vessel.mark"), Rotation);
    test_assert(r != NULL);
    test_assert(fabsf(r->z + 270 * 0.01745329f) < 0.001f);

    /* Underway on the leg from C back to A, A is next */
    ship_set(world, "moored", false);
    ship_check_mark(world, "chart.vessel.ring", 80, -60);

    /* On the leg from A to B, B is next */
    ship_set(world, "x", 50);
    ship_set(world, "z", 21);
    ship_check_mark(world, "chart.vessel.ring", -80, -60);

    ecs_fini(world);
}

void Ship_harbour(void) {
    ecs_world_t *world = ship_world();

    test_str(screen_text(world, "console.harbour.header.band.caption"), "HARBOUR // TRAFFIC");
    test_str(screen_text(world, "console.harbour.header.band.state"), "SAILS IN 4:32");
    test_str(screen_text(world, "console.harbour.body.side.state.amount"), "MOORED");
    test_str(screen_text(world, "console.harbour.body.side.speed.amount"), "0.0 kn");
    test_str(screen_text(world, "console.harbour.body.side.heading.amount"), "270" DEGREE);
    test_str(screen_text(world, "console.harbour.body.side.steering.amount"), "AUTOPILOT");
    test_assert(ecs_lookup(world, "console.harbour.body.chart.waypoint_2") != 0);
    test_assert(ecs_lookup(world, "console.harbour.body.chart.vessel.mark") != 0);

    ship_set(world, "moored", false);
    ship_set(world, "speed", 8.4);
    ship_set(world, "heading", 45);
    ship_set(world, "manual", true);
    test_str(screen_text(world, "console.harbour.header.band.state"), "HELM MANUAL");
    test_str(screen_text(world, "console.harbour.body.side.state.amount"), "UNDERWAY");
    test_str(screen_text(world, "console.harbour.body.side.speed.amount"), "8.4 kn");
    test_str(screen_text(world, "console.harbour.body.side.heading.amount"), "45" DEGREE);
    test_str(screen_text(world, "console.harbour.body.side.steering.amount"), "HELM MANUAL");

    ecs_fini(world);
}

void Ship_engine(void) {
    ecs_world_t *world = ship_world();

    test_str(screen_text(world, "console.engine.header.band.state"), "STOPPED");
    test_str(screen_text(world, "console.engine.body.side.order"), "STOP");
    test_str(screen_text(world, "console.engine.body.gauges.speed.amount"), "0");
    test_str(screen_text(world, "console.engine.body.gauges.load.amount"), "10");

    ship_set(world, "telegraph", 2);
    ship_set(world, "rpm", 95);
    ship_set(world, "load", 0.85);
    ship_set(world, "exhaust", 440);
    test_str(screen_text(world, "console.engine.header.band.state"), "RUNNING");
    test_str(screen_text(world, "console.engine.body.side.order"), "HALF AHEAD");
    test_str(screen_text(world, "console.engine.body.gauges.speed.amount"), "95");
    test_str(screen_text(world, "console.engine.body.gauges.load.amount"), "85");
    test_str(screen_text(world, "console.engine.body.gauges.exhaust.amount"), "440");

    /* A hot exhaust turns the dials orange, and the arc of its own dial red in its red zone */
    ship_check_color(world, "console.engine.body.gauges.speed.value", 255, 154, 46);
    ship_check_color(world, "console.engine.body.gauges.exhaust.value", 255, 70, 55);

    ecs_fini(world);
}

void Ship_navigation(void) {
    ecs_world_t *world = ship_world();

    test_str(screen_text(world, "console.nav.header.band.state"), "MOORED");
    test_str(screen_text(world, "console.nav.body.side.eta.amount"), "--:--");
    test_str(screen_text(world, "console.nav.body.waypoints.row_0.caption"), "QUAY");
    test_str(screen_text(world, "console.nav.body.waypoints.row_0.amount"), "0 m");
    test_str(screen_text(world, "console.nav.body.waypoints.row_1.caption"), "BUOY");
    test_str(screen_text(world, "console.nav.body.waypoints.row_1.amount"), "50 m");
    test_str(screen_text(world, "console.nav.body.waypoints.row_2.amount"), "200 m");

    /* Underway, 125 s from the dock, at the buoy */
    ship_set(world, "moored", false);
    ship_set(world, "eta", 125);
    ship_set(world, "x", 85);
    ship_set(world, "z", 70);
    test_str(screen_text(world, "console.nav.header.band.state"), "UNDERWAY");
    test_str(screen_text(world, "console.nav.body.side.eta.amount"), "2:05");
    test_str(screen_text(world, "console.nav.body.waypoints.row_0.amount"), "50 m");
    test_str(screen_text(world, "console.nav.body.waypoints.row_1.amount"), "0 m");

    ecs_fini(world);
}

void Ship_navigation_without_route(void) {
    ecs_world_t *world = ship_world();

    /* A ship that nobody gave a route: the place and speed of it, and an empty chart */
    ship_set(world, "moored", false);
    ship_set(world, "speed", 6);
    test_str(screen_text(world, "console.adrift.header.band.state"), "UNDERWAY");
    test_str(screen_text(world, "console.adrift.body.side.speed.amount"), "6.0 kn");
    test_str(screen_text(world, "console.adrift.body.side.next.amount"), "-");
    test_assert(ecs_lookup(world, "console.adrift.body.chart") != 0);
    test_assert(ecs_lookup(world, "console.adrift.body.chart.waypoint_0") == 0);
    test_assert(ecs_lookup(world, "console.adrift.body.chart.vessel") == 0);

    ecs_fini(world);
}

/** Path of the needle of the rudder */
#define HELM_NEEDLE "console.helm.body.left.rudder.dial.arc.needle"

void Ship_helm(void) {
    ecs_world_t *world = ship_world();

    test_str(screen_text(world, "console.helm.header.band.state"), "AUTOPILOT");
    test_str(screen_text(world, "console.helm.body.left.rudder.foot.amount"),
        "MIDSHIPS 0" DEGREE);

    /* The order of the telegraph is lit in its list, STOP is the third of the words */
    test_str(screen_text(world, "console.helm.body.telegraph.order_2.caption"), "STOP");
    ship_check_color(world, "console.helm.body.telegraph.order_2.caption", 3, 16, 22);

    /* The needle of the rudder stands up */
    const Line *needle = ecs_get(world, screen_e(world, HELM_NEEDLE), Line);
    test_assert(needle != NULL);
    test_assert(fabsf(needle->x2) < 0.1f);

    ship_set(world, "rudder", -12.4);
    ship_set(world, "heel", 3.2);
    ship_set(world, "trim", -1.5);
    ship_set(world, "telegraph", 3);
    ship_set(world, "manual", true);
    test_str(screen_text(world, "console.helm.header.band.state"), "HELM MANUAL");
    test_str(screen_text(world, "console.helm.body.left.rudder.foot.amount"), "PORT 12" DEGREE);
    test_str(screen_text(world, "console.helm.body.left.attitude.middle.angles.heel.amount"), "3.2" DEGREE);
    test_str(screen_text(world, "console.helm.body.left.attitude.middle.angles.trim.amount"), "-1.5" DEGREE);
    test_str(screen_text(world, "console.helm.body.telegraph.order_5.caption"), "FULL AHEAD");
    ship_check_color(world, "console.helm.body.telegraph.order_5.caption", 3, 16, 22);

    /* A rudder to port leans the needle to the left */
    needle = ecs_get(world, screen_e(world, HELM_NEEDLE), Line);
    test_assert(fabsf(needle->x2 + 78 * sinf(12.4f * 0.01745329f)) < 0.1f);

    ecs_fini(world);
}
