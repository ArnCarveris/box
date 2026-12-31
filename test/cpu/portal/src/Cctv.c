/**
 * @file Cctv.c
 * @brief Tests for the CCTV of test/assets/equipment/cctv_screen.flecs: the cameras it finds, selecting
 * one with a click, an offline camera, the tab of the harbour traffic, and the SurfaceSchedule of the feed that renders only
 * while its screen is seen.
 */

#include "screen_test.h"
#include <string.h>

/** A window, two security cameras (b offline), the CCTV screen 1.35 m up facing +z at the
 * origin, its feed, and a camera looking at the screen from 2 m */
#define CCTV_SCENE \
    "using box.transform\n" \
    "using box.camera\n" \
    "using box.view\n" \
    "using box.surface\n" \
    "window { Surface: {width: 1280, height: 720} }\n" \
    "state { CctvState: {}; TrafficState: {} }\n" \
    "cameras {\n" \
    "  SecurityCamera a(label: \"CAM-A\", title: \"HALL\", place: \"NORTH\", yaw: 1) {\n" \
    "    Position: {0, 2, 5}\n" \
    "  }\n" \
    "  SecurityCamera b(label: \"CAM-B\", title: \"YARD\", place: \"SOUTH\", offline: true) {\n" \
    "    Position: {0, 2, -5}\n" \
    "  }\n" \
    "}\n" \
    "feed { texture {} }\n" \
    "console {\n" \
    "  CctvScreen screen(\n" \
    "    width: 1.92, height: 0.72, state: state, picture: feed.texture)\n" \
    "  {\n" \
    "    Position: {0, 1.35, 0}\n" \
    "  }\n" \
    "}\n" \
    "feed {\n" \
    "  CctvFeed: {state: state, seen: console.screen}\n" \
    "}\n" \
    "camera {\n" \
    "  Position: {0, 1.35, 2}\n" \
    "  Rotation: {0, 0, 0}\n" \
    "  Camera: {}\n" \
    "}\n" \
    "view {\n" \
    "  View: {camera: camera}\n" \
    "}\n"

/** Path of the list of cameras */
#define CCTV_PICK "console.screen.cctv.body.list.pick"

/** Two ships and a drone with routes, for the traffic */
#define CCTV_SHIPS \
    "tug {\n" \
    "  ShipStatus: {x: 5, z: 5, speed: 3, moored: false}\n" \
    "  ChartRoute: {name: \"TUG\", points: [{\"A\", 0, 0}, {\"B\", 10, 20}]}\n" \
    "}\n" \
    "ferry {\n" \
    "  ShipStatus: {x: 0, z: 0, sails: 65, moored: true}\n" \
    "  ChartRoute: {name: \"BOAT\", points: [{\"A\", 0, 0}, {\"B\", 40, 0}, {\"C\", 0, 40}]}\n" \
    "}\n" \
    "drone {\n" \
    "  box.transform.Position: {3, 1.5, 4}\n" \
    "  box.controllers.RouteStatus: {heading: -1.5707963}\n" \
    "  box.physics.DriveStatus: {speed: 2.5}\n" \
    "  DroneStatus: {name: \"HALL\", goal: 2}\n" \
    "  ShipStatus: {}\n" \
    "  ChartRoute: {name: \"DRONE\", ways: [{0, 1, 5, 2}, {0, 2, 0, 5}],\n" \
    "    points: [{\"HALL\", 0, 0}, {\"VAULT\", 10, 0}, {\"YARD\", 0, 10}]}\n" \
    "}\n"

/** Path of the page of the harbour traffic */
#define CCTV_HARBOUR "console.screen.harbour"

/** Path of the frame of the picture */
#define CCTV_FRAME "console.screen.cctv.body.feed.frame"

/** Create the world of a scene with the widgets and the screen templates and run 20 frames.
 *
 * @param scene The scene
 * @return The world
 */
static ecs_world_t* cctv_world(
    const char *scene)
{
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);

    screen_load(world, "test/assets/ui/widgets.flecs", "box.ui.widgets");
    screen_load(world, "test/assets/portal/door.flecs", NULL);
    screen_load(world, "test/assets/equipment/screen.flecs", NULL);
    screen_load(world, "test/assets/equipment/ship_chart.flecs", NULL);
    screen_load(world, "test/assets/vehicles/drone.flecs", NULL);
    screen_load(world, "test/assets/equipment/harbour_screen.flecs", NULL);
    screen_load(world, "test/assets/equipment/cctv_screen.flecs", NULL);
    test_assert(ecs_script(world, { .code = scene }) != 0);
    screen_run(world, 20);

    return world;
}

/** Get the frames the feed rendered.
 *
 * @param world The world
 * @return SurfaceScheduleStatus.renders of the feed
 */
static int32_t cctv_renders(
    ecs_world_t *world)
{
    const SurfaceScheduleStatus *status = ecs_get(
        world, screen_e(world, "feed"), SurfaceScheduleStatus);
    test_assert(status != NULL);

    return status->renders;
}

/** Get the camera of the view of the feed.
 *
 * @param world The world
 * @return View.camera of the feed's view
 */
static ecs_entity_t cctv_camera(
    ecs_world_t *world)
{
    const View *view = ecs_get(world, screen_e(world, "feed.views.view"), View);
    test_assert(view != NULL);

    return view->camera;
}

void Cctv_lists_cameras(void) {
    ecs_world_t *world = cctv_world(CCTV_SCENE);

    test_str(screen_text(world, CCTV_PICK ".caption"), "CAM-A  HALL");
    test_str(screen_text(world, "console.screen.cctv.header.band.caption"), "SECURITY // CCTV");
    test_str(screen_text(world, "console.screen.cctv.header.band.state"), "1/2 ONLINE");
    test_str(screen_text(world, CCTV_FRAME ".label"), "CAM-A  HALL");
    test_str(screen_text(world, CCTV_FRAME ".where"), "REC  NORTH");
    test_assert(ecs_lookup(world, CCTV_FRAME ".image") != 0);
    test_assert(ecs_lookup(world, CCTV_FRAME ".signal") == 0);

    test_uint(cctv_camera(world), screen_e(world, "cameras.a"));
    test_assert(!ecs_get(world, screen_e(world, "feed"), SurfaceSchedule)->paused);
    test_uint(
        ecs_get(world, screen_e(world, "feed"), Surface)->texture,
        screen_e(world, "feed.texture"));

    ecs_fini(world);
}

void Cctv_camera_pans(void) {
    ecs_world_t *world = cctv_world(CCTV_SCENE);
    ecs_entity_t a = screen_e(world, "cameras.a");
    float low = 100, high = -100;
    int32_t i;

    for (i = 0; i < 300; i ++) {
        screen_run(world, 1);

        float y = ecs_get(world, a, Rotation)->y;
        low = y < low ? y : low;
        high = y > high ? y : high;
    }

    test_assert(low < 0.7f);
    test_assert(low >= 0.65f - 1e-4f);
    test_assert(high > 1.3f);
    test_assert(high <= 1.35f + 1e-4f);

    ecs_fini(world);
}

void Cctv_click_selects_camera(void) {
    ecs_world_t *world = cctv_world(CCTV_SCENE);

    screen_click(world, CCTV_PICK, 1);
    test_str(screen_text(world, CCTV_PICK ".list.option_1.caption"), "CAM-B  YARD");
    test_assert(ecs_lookup(world, CCTV_PICK ".list.option_2") == 0);

    /* A walker keeps its keys while the list is open */
    test_assert(!ecs_has_id(world, screen_e(world, CCTV_PICK), KeyCapture));

    screen_click(world, CCTV_PICK ".list.option_1", 1);
    test_uint(cctv_camera(world), screen_e(world, "cameras.b"));
    test_assert(ecs_lookup(world, CCTV_PICK ".list.option_0") == 0);
    test_assert(ecs_get(world, screen_e(world, "feed"), SurfaceSchedule)->paused);
    test_str(screen_text(world, CCTV_FRAME ".signal"), "NO SIGNAL");
    test_str(screen_text(world, CCTV_FRAME ".which"), "CAM-B  YARD");
    test_assert(ecs_lookup(world, CCTV_FRAME ".image") == 0);

    screen_click(world, CCTV_PICK, 1);
    screen_click(world, CCTV_PICK ".list.option_0", 1);
    test_uint(cctv_camera(world), screen_e(world, "cameras.a"));
    test_assert(!ecs_get(world, screen_e(world, "feed"), SurfaceSchedule)->paused);
    test_assert(ecs_lookup(world, CCTV_FRAME ".image") != 0);

    ecs_fini(world);
}

void Cctv_finds_cameras(void) {
    ecs_world_t *world = cctv_world(CCTV_SCENE);

    /* One that comes is listed in its place by label, and the chosen one stays chosen */
    test_assert(ecs_script(world, { .code =
        "using box.transform\n"
        "SecurityCamera first(label: \"CAM-0\", title: \"GATE\") { Position: {0, 1, 0} }\n" }) != 0);
    screen_run(world, 6);
    test_str(screen_text(world, "console.screen.cctv.header.band.state"), "2/3 ONLINE");
    test_str(screen_text(world, CCTV_PICK ".caption"), "CAM-A  HALL");
    screen_click(world, CCTV_PICK, 1);
    test_str(screen_text(world, CCTV_PICK ".list.option_0.caption"), "CAM-0  GATE");
    test_str(screen_text(world, CCTV_PICK ".list.option_2.caption"), "CAM-B  YARD");

    /* One that goes leaves the open list, also the chosen one */
    ecs_delete(world, screen_e(world, "cameras.a"));
    screen_run(world, 6);
    test_str(screen_text(world, "console.screen.cctv.header.band.state"), "1/2 ONLINE");
    test_str(screen_text(world, CCTV_PICK ".caption"), "CAM-0  GATE");
    test_uint(cctv_camera(world), screen_e(world, "first"));

    ecs_fini(world);
}

void Cctv_harbour_tab(void) {
    ecs_world_t *world = cctv_world(CCTV_SCENE CCTV_SHIPS);
    int32_t before;

    test_assert(ecs_lookup(world, CCTV_HARBOUR) == 0);

    /* The tabs change the page, also with a list open, and the feed rests behind the other one */
    screen_click(world, CCTV_PICK, 1);
    screen_click(world, "console.screen.tabs.harbour", 1);
    test_assert(ecs_lookup(world, "console.screen.cctv") == 0);
    test_assert(ecs_get(world, screen_e(world, "feed"), SurfaceSchedule)->paused);
    before = cctv_renders(world);
    screen_run(world, 10);
    test_int(cctv_renders(world), before);

    test_str(screen_text(world, CCTV_HARBOUR ".header.band.caption"), "HARBOUR // TRAFFIC");
    test_str(screen_text(world, CCTV_HARBOUR ".header.band.state"), "SAILS IN 1:05");
    test_str(screen_text(world, CCTV_HARBOUR ".body.side.pick.caption"), "BOAT");
    test_assert(ecs_lookup(world, CCTV_HARBOUR ".body.chart.waypoint_2") != 0);

    screen_click(world, CCTV_HARBOUR ".body.side.pick", 1);
    screen_click(world, CCTV_HARBOUR ".body.side.pick.list.option_2", 1);
    test_str(screen_text(world, CCTV_HARBOUR ".body.side.pick.caption"), "TUG");
    test_str(screen_text(world, CCTV_HARBOUR ".body.side.speed.amount"), "3.0 kn");
    test_assert(ecs_lookup(world, CCTV_HARBOUR ".body.chart.waypoint_1") != 0);
    test_assert(ecs_lookup(world, CCTV_HARBOUR ".body.chart.waypoint_2") == 0);

    screen_click(world, "console.screen.tabs.cctv", 1);
    test_assert(ecs_lookup(world, CCTV_HARBOUR) == 0);
    test_assert(!ecs_get(world, screen_e(world, "feed"), SurfaceSchedule)->paused);
    test_assert(ecs_lookup(world, CCTV_FRAME ".image") != 0);

    /* The route stays chosen */
    screen_click(world, "console.screen.tabs.harbour", 1);
    test_str(screen_text(world, CCTV_HARBOUR ".body.side.pick.caption"), "TUG");

    ecs_fini(world);
}

void Cctv_drone_traffic(void) {
    ecs_world_t *world = cctv_world(CCTV_SCENE CCTV_SHIPS);

    screen_click(world, "console.screen.tabs.harbour", 1);
    screen_click(world, CCTV_HARBOUR ".body.side.pick", 1);
    screen_click(world, CCTV_HARBOUR ".body.side.pick.list.option_1", 1);
    test_str(screen_text(world, CCTV_HARBOUR ".header.band.caption"), "DRONE // TRAFFIC");
    test_str(screen_text(world, CCTV_HARBOUR ".body.side.flight.state.amount"), "FLYING");
    test_str(screen_text(world, CCTV_HARBOUR ".body.side.flight.speed.amount"), "2.5 m/s");
    test_str(screen_text(world, CCTV_HARBOUR ".body.side.flight.heading.amount"), "90" DEGREE);
    test_str(screen_text(world, CCTV_HARBOUR ".body.side.flight.height.amount"), "1.5 m");
    test_str(screen_text(world, CCTV_HARBOUR ".body.side.flight.place.amount"), "HALL");
    test_str(screen_text(world, CCTV_HARBOUR ".body.side.flight.goal.amount"), "YARD");

    /* Its ways in place of a round, and the drone where it is */
    const Polygon2D *way = ecs_get(
        world, screen_e(world, CCTV_HARBOUR ".body.chart.way_1.line"), Polygon2D);
    test_uint(way->path, screen_e(world, CCTV_HARBOUR ".body.chart.way_1.bends"));
    test_assert(ecs_lookup(world, CCTV_HARBOUR ".body.chart.line") == 0);
    test_assert(ecs_lookup(world, CCTV_HARBOUR ".body.chart.vessel.ring") != 0);
    test_flt(screen_get(world, "drone", "ShipStatus", "x"), 3);
    ecs_set(world, screen_e(world, "drone"), Position, {6, 1.5f, 4});
    screen_run(world, 6);
    test_flt(screen_get(world, "drone", "ShipStatus", "x"), 6);

    /* It goes while it shows */
    ecs_delete(world, screen_e(world, "drone"));
    screen_run(world, 10);
    test_str(screen_text(world, CCTV_HARBOUR ".body.side.pick.caption"), "BOAT");
    test_str(screen_text(world, CCTV_HARBOUR ".header.band.caption"), "HARBOUR // TRAFFIC");

    ecs_fini(world);
}

void Cctv_feed_renders_while_seen(void) {
    ecs_world_t *world = cctv_world(CCTV_SCENE);
    ecs_entity_t feed = screen_e(world, "feed");
    ecs_entity_t camera = screen_e(world, "camera");
    int32_t before = cctv_renders(world);

    test_assert(ecs_get(world, feed, SurfaceScheduleStatus)->seen);
    test_assert(before > 10);

    screen_run(world, 10);
    test_int(cctv_renders(world), before + 10);

    ecs_set(world, camera, Rotation, {0, 3.14159265f, 0});
    screen_run(world, 2);
    test_assert(!ecs_get(world, feed, SurfaceScheduleStatus)->seen);
    before = cctv_renders(world);
    screen_run(world, 10);
    test_int(cctv_renders(world), before);

    ecs_set(world, camera, Rotation, {0, 0, 0});
    ecs_set(world, camera, Position, {0, 1.35f, 20});
    screen_run(world, 2);
    test_assert(!ecs_get(world, feed, SurfaceScheduleStatus)->seen);
    before = cctv_renders(world);
    screen_run(world, 10);
    test_int(cctv_renders(world), before);

    ecs_set(world, camera, Position, {0, 1.35f, 2});
    screen_run(world, 2);
    test_assert(ecs_get(world, feed, SurfaceScheduleStatus)->seen);
    test_assert(cctv_renders(world) > before);

    ecs_fini(world);
}

void Cctv_feed_keeps_interval(void) {
    ecs_world_t *world = cctv_world(CCTV_SCENE);
    ecs_entity_t feed = screen_e(world, "feed");
    SurfaceSchedule *schedule = ecs_get_mut(world, feed, SurfaceSchedule);
    int32_t before;

    schedule->interval = 0.25f;
    ecs_modified(world, feed, SurfaceSchedule);
    screen_run(world, 3);
    before = cctv_renders(world);
    screen_run(world, 30);

    test_assert(cctv_renders(world) - before >= 9);
    test_assert(cctv_renders(world) - before <= 11);

    ecs_fini(world);
}

void Cctv_offline_feed_renders_nothing(void) {
    ecs_world_t *world = cctv_world(CCTV_SCENE);
    int32_t before;

    screen_click(world, CCTV_PICK, 1);
    screen_click(world, CCTV_PICK ".list.option_1", 1);
    test_assert(ecs_get(world, screen_e(world, "feed"), SurfaceSchedule)->paused);
    before = cctv_renders(world);
    screen_run(world, 10);
    test_int(cctv_renders(world), before);

    ecs_fini(world);
}

/** A room whose door at z -10 opens south to the outdoors, the CCTV screen inside it at z -15
 * facing the door, and a camera outdoors at z -5 looking at it through the door */
#define CCTV_ROOM_SCENE \
    "using box.transform\n" \
    "using box.camera\n" \
    "using box.view\n" \
    "using box.view\n" \
    "using box.portal\n" \
    "using box.surface\n" \
    "window { Surface: {width: 1280, height: 720} }\n" \
    "room {\n" \
    "  Sector\n" \
    "  AreaVolume: {shape: [{-5, -20}, {5, -20}, {5, -10}, {-5, -10}], height: 3}\n" \
    "}\n" \
    "door {\n" \
    "  Position: {0, 1.2, -10}\n" \
    "  Portal\n" \
    "  AreaRect: {size: {2, 2.4}, normal: {0, 0, 1}}\n" \
    "  PortalCover: {open: 1}\n" \
    "}\n" \
    "state { CctvState: {}; TrafficState: {} }\n" \
    "cameras {\n" \
    "  SecurityCamera a(label: \"CAM-A\") { Position: {0, 2, -18} }\n" \
    "}\n" \
    "feed { texture {} }\n" \
    "console {\n" \
    "  (InSector, room)\n" \
    "  CctvScreen screen(state: state, picture: feed.texture) {\n" \
    "    Position: {0, 1.35, -15}\n" \
    "  }\n" \
    "}\n" \
    "feed {\n" \
    "  CctvFeed: {state: state, seen: console.screen}\n" \
    "}\n" \
    "camera {\n" \
    "  Position: {0, 1.35, -5}\n" \
    "  Rotation: {0, 0, 0}\n" \
    "  Camera: {}\n" \
    "}\n" \
    "view {\n" \
    "  View: {camera: camera}\n" \
    "}\n"

void Cctv_closed_door_hides_screen(void) {
    ecs_world_t *world = cctv_world(CCTV_ROOM_SCENE);
    ecs_entity_t feed = screen_e(world, "feed");
    ecs_entity_t door = screen_e(world, "door");
    int32_t before;

    test_assert(ecs_get(world, feed, SurfaceScheduleStatus)->seen);

    ecs_get_mut(world, door, PortalCover)->open = 0;
    ecs_modified(world, door, PortalCover);
    screen_run(world, 2);
    test_assert(!ecs_get(world, feed, SurfaceScheduleStatus)->seen);
    before = cctv_renders(world);
    screen_run(world, 10);
    test_int(cctv_renders(world), before);

    ecs_get_mut(world, door, PortalCover)->open = 1;
    ecs_modified(world, door, PortalCover);
    screen_run(world, 2);
    test_assert(ecs_get(world, feed, SurfaceScheduleStatus)->seen);

    ecs_fini(world);
}
