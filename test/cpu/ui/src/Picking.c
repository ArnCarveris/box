/**
 * @file Picking.c
 * @brief Picking driven by input commands: views front to back, bubbling, occlusion, textures.
 */

#include <box.h>
#include <math.h>
#include <bake_test.h>
#include "render.h"
#include <box_render_null.h>

void Picking_screen_ui_over_3d(void) {
    // ui/picking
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
        "camera {\n"
        "  Position: {0, 0, 10}\n"
        "  Camera: {}\n"
        "}\n"
        "view {\n"
        "  View: {camera: camera}\n"
        "}\n"
        "cube {\n"
        "  Position: {0, 0, 0}\n"
        "  box.geometry.Box: {2, 2, 2}\n"
        "  Interactive\n"
        "  Probe: {}\n"
        "}\n"
        "hud {\n"
        "  Scene: {}\n"
        "  camera {\n"
        "    Position: {0, 0, 100}\n"
        "    Camera: {ortho: true, ortho_scale: 1}\n"
        "  }\n"
        "  button {\n"
        "    Position: {0, 0, 0}\n"
        "    Rect: {40, 20}\n"
        "    Interactive\n"
        "    Probe: {}\n"
        "  }\n"
        "}\n"
        "hud_view {\n"
        "  View: {camera: hud.camera}\n"
        "}\n" }) != 0);

    typedef struct { int32_t clicks; } Mut;
    ecs_entity_t mut = ecs_lookup(world, "Probe.mut");
    ecs_entity_t cube = ecs_lookup(world, "cube");
    ecs_entity_t button = ecs_lookup(world, "hud.button");
    test_assert(mut != 0);
    ecs_progress(world, 0);

    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    ecs_os_free(box_command_run(world, s, "mouse_click left [640, 360]", NULL));
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(((const Mut*)ecs_get_id(world, button, mut))->clicks, 1);
    test_int(((const Mut*)ecs_get_id(world, cube, mut))->clicks, 0);

    ecs_os_free(box_command_run(world, s, "mouse_click left [690, 360]", NULL));
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(((const Mut*)ecs_get_id(world, button, mut))->clicks, 1);
    test_int(((const Mut*)ecs_get_id(world, cube, mut))->clicks, 1);

    ecs_fini(world);
}

void Picking_stacked_views_fall_through(void) {
    // ui/picking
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
        "camera {\n"
        "  Position: {0, 0, 10}\n"
        "  Camera: {}\n"
        "}\n"
        "view {\n"
        "  View: {camera: camera}\n"
        "}\n"
        "cube {\n"
        "  Position: {0, 0, 0}\n"
        "  box.geometry.Box: {2, 2, 2}\n"
        "  Interactive\n"
        "  Probe: {}\n"
        "}\n"
        "hud {\n"
        "  Scene: {}\n"
        "  camera {\n"
        "    Position: {0, 0, 100}\n"
        "    Camera: {ortho: true, ortho_scale: 1}\n"
        "  }\n"
        "  panel {\n"
        "    Position: {0, 0, 0}\n"
        "    Rect: {300, 200}\n"
        "    Probe: {}\n"
        "  }\n"
        "}\n"
        "hud_view {\n"
        "  View: {camera: hud.camera}\n"
        "}\n"
        "menu {\n"
        "  Scene: {}\n"
        "  camera {\n"
        "    Position: {0, 0, 100}\n"
        "    Camera: {ortho: true, ortho_scale: 1}\n"
        "  }\n"
        "  item {\n"
        "    Position: {300, 0, 0}\n"
        "    Rect: {40, 40}\n"
        "    Interactive\n"
        "    Probe: {}\n"
        "  }\n"
        "}\n"
        "menu_view {\n"
        "  View: {camera: menu.camera}\n"
        "}\n" }) != 0);

    typedef struct { int32_t clicks; } Mut;
    ecs_entity_t mut = ecs_lookup(world, "Probe.mut");
    ecs_entity_t cube = ecs_lookup(world, "cube");
    ecs_entity_t panel = ecs_lookup(world, "hud.panel");
    ecs_entity_t item = ecs_lookup(world, "menu.item");
    ecs_progress(world, 0);

    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    ecs_os_free(box_command_run(world, s, "mouse_click left [640, 360]", NULL));
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(((const Mut*)ecs_get_id(world, cube, mut))->clicks, 1);
    test_int(((const Mut*)ecs_get_id(world, panel, mut))->clicks, 0);
    test_int(((const Mut*)ecs_get_id(world, item, mut))->clicks, 0);
    const PickStatus *status = ecs_singleton_get(world, PickStatus);
    test_uint(status->target, cube);
    test_uint(status->view, ecs_lookup(world, "view"));
    test_uint(status->hit, panel);
    test_uint(status->hit_view, ecs_lookup(world, "hud_view"));

    ecs_os_free(box_command_run(world, s, "mouse_click left [940, 360]", NULL));
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(((const Mut*)ecs_get_id(world, item, mut))->clicks, 1);
    test_int(((const Mut*)ecs_get_id(world, cube, mut))->clicks, 1);

    ecs_fini(world);
}

void Picking_reverse_view_order(void) {
    // ui/picking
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
        "first {\n"
        "  Scene: {}\n"
        "  camera {\n"
        "    Position: {0, 0, 100}\n"
        "    Camera: {ortho: true, ortho_scale: 1}\n"
        "  }\n"
        "  button {\n"
        "    Position: {0, 0, 0}\n"
        "    Rect: {100, 100}\n"
        "    Interactive\n"
        "    Probe: {}\n"
        "  }\n"
        "}\n"
        "second {\n"
        "  Scene: {}\n"
        "  camera {\n"
        "    Position: {0, 0, 100}\n"
        "    Camera: {ortho: true, ortho_scale: 1}\n"
        "  }\n"
        "  button {\n"
        "    Position: {0, 0, 0}\n"
        "    Rect: {100, 100}\n"
        "    Interactive\n"
        "    Probe: {}\n"
        "  }\n"
        "}\n"
        "first_view {\n"
        "  View: {camera: first.camera}\n"
        "}\n"
        "second_view {\n"
        "  View: {camera: second.camera}\n"
        "}\n" }) != 0);

    typedef struct { int32_t clicks; } Mut;
    ecs_entity_t mut = ecs_lookup(world, "Probe.mut");
    ecs_entity_t first = ecs_lookup(world, "first.button");
    ecs_entity_t second = ecs_lookup(world, "second.button");
    ecs_progress(world, 0);

    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    ecs_os_free(box_command_run(world, s, "mouse_click left [640, 360]", NULL));
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(((const Mut*)ecs_get_id(world, second, mut))->clicks, 1);
    test_int(((const Mut*)ecs_get_id(world, first, mut))->clicks, 0);

    ecs_delete(world, ecs_lookup(world, "second_view"));
    ecs_entity_t view = ecs_new(world);
    ecs_set(world, view, View, {.camera = ecs_lookup(world, "second.camera")});
    ecs_progress(world, 0);
    ecs_os_free(box_command_run(world, s, "mouse_click left [640, 360]", NULL));
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(((const Mut*)ecs_get_id(world, second, mut))->clicks, 2);
    test_int(((const Mut*)ecs_get_id(world, first, mut))->clicks, 0);

    ecs_delete(world, view);
    ecs_progress(world, 0);
    ecs_os_free(box_command_run(world, s, "mouse_click left [640, 360]", NULL));
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(((const Mut*)ecs_get_id(world, second, mut))->clicks, 2);
    test_int(((const Mut*)ecs_get_id(world, first, mut))->clicks, 1);

    ecs_fini(world);
}

void Picking_world_panel_occluded(void) {
    // ui/picking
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
        "template ScreenProbe {\n"
        "  mut clicks: i32 = 0\n"
        "  async {\n"
        "    while true {\n"
        "      await on.click(box.input.screen)\n"
        "      clicks = clicks + 1\n"
        "    }\n"
        "  }\n"
        "}\n"
        "camera {\n"
        "  Position: {0, 0, 10}\n"
        "  Camera: {}\n"
        "}\n"
        "view {\n"
        "  View: {camera: camera}\n"
        "}\n"
        "panel {\n"
        "  Position: {0, 0, 0}\n"
        "  Scale: {0.01, 0.01, 0.01}\n"
        "  Rect: {400, 200}\n"
        "  Interactive\n"
        "  Probe: {}\n"
        "}\n"
        "blocker {\n"
        "  Position: {-1, 0, 2}\n"
        "  box.geometry.Box: {2, 3, 1}\n"
        "}\n"
        "listener {\n"
        "  ScreenProbe: {}\n"
        "}\n" }) != 0);

    typedef struct { int32_t clicks; } Mut;
    ecs_entity_t mut = ecs_lookup(world, "Probe.mut");
    ecs_entity_t screen_mut = ecs_lookup(world, "ScreenProbe.mut");
    ecs_entity_t panel = ecs_lookup(world, "panel");
    ecs_entity_t listener = ecs_lookup(world, "listener");
    ecs_progress(world, 0);

    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    ecs_os_free(box_command_run(world, s, "mouse_click left [578, 360]", NULL));
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(((const Mut*)ecs_get_id(world, panel, mut))->clicks, 0);
    test_int(((const Mut*)ecs_get_id(world, listener, screen_mut))->clicks, 1);
    test_uint(ecs_singleton_get(world, PickStatus)->hit, ecs_lookup(world, "blocker"));

    ecs_os_free(box_command_run(world, s, "mouse_click left [702, 360]", NULL));
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(((const Mut*)ecs_get_id(world, panel, mut))->clicks, 1);
    test_int(((const Mut*)ecs_get_id(world, listener, screen_mut))->clicks, 1);

    ecs_fini(world);
}

void Picking_render_to_texture(void) {
    // ui/picking
    const char *scene =
        "using flecs.script\n"
        "using box.transform\n"
        "using box.geometry\n"
        "using box.material\n"
        "using box.camera\n"
        "using box.view\n"
        "using box.surface\n"
        "using box.picking\n"
        "template Probe {\n"
        "  mut clicks: i32 = 0\n"
        "  mut x: f32 = 0\n"
        "  async {\n"
        "    while true {\n"
        "      const e = await on.click(this)\n"
        "      clicks = clicks + 1\n"
        "      x = e.local_x\n"
        "    }\n"
        "  }\n"
        "}\n"
        "screen_texture {}\n"
        "screen_ui {\n"
        "  Scene: {}\n"
        "  camera {\n"
        "    Position: {0, 0, 100}\n"
        "    Camera: {ortho: true, ortho_scale: 1}\n"
        "  }\n"
        "  button {\n"
        "    Position: {-50, 0, 0}\n"
        "    Rect: {60, 60}\n"
        "    Interactive\n"
        "    Probe: {}\n"
        "  }\n"
        "}\n"
        "screen_views {\n"
        "  view {\n"
        "    View: {camera: screen_ui.camera}\n"
        "  }\n"
        "}\n"
        "screen_surface {\n"
        "  Surface: {width: 200, height: 100, texture: screen_texture, view_root: screen_views}\n"
        "}\n"
        "camera {\n"
        "  Position: {0, 0, 10}\n"
        "  Camera: {}\n"
        "}\n"
        "main_view {\n"
        "  View: {camera: camera}\n"
        "}\n";

    /* The mesh that shows the texture, a window point where the projection of the surface would
     * put the button but the UVs do not, the mesh hit there, and a point where only the UVs put
     * the button:
     * - a quad over x -2..2 with the button (surface x 20..80 of 200) at x -1.6..-0.4
     * - the front face of a box with MappingObject of size 2, which repeats the surface every 2
     *   units: the button at x -0.8..-0.2 and 1.2..1.8
     * - a wall under a TextureFrame at x 1.5 turned by 180 degrees with MappingFrame of size 2,
     *   which projects 1.5 - x: the button at x -0.3..0.3 and 1.7..2
     * - a wall under a TextureFrame scaled by 2 with MappingFrame or MappingObject of size 2,
     *   both in the units of the frame: the button at x -1.6..-0.4 */
    const struct {
        const char *mesh;
        const char *miss;
        const char *hit;
        const char *at;
    } meshes[] = {
        { "quad {\n"
          "  Position: {0, 0, 0}\n"
          "  Quad: {4, 2}\n"
          "  PbrTextures: {albedo: screen_texture}\n"
          "}\n", "[702, 360]", "quad", "[584, 360]" },
        { "wall {\n"
          "  Position: {0, 0, -0.1}\n"
          "  box.geometry.Box: {4, 2, 0.2}\n"
          "  PbrTextures: {albedo: screen_texture}\n"
          "  texture.Mapping: {mode: MappingObject, size: 2}\n"
          "}\n", "[565, 360]", "wall", "[740, 360]" },
        { "ship {\n"
          "  texture.Frame\n"
          "  Position: {1.5, 0, 0}\n"
          "  Rotation: {0, 0, 3.1415927}\n"
          "  wall {\n"
          "    Position: {1.5, 0, -0.1}\n"
          "    box.geometry.Box: {4, 2, 0.2}\n"
          "    PbrTextures: {albedo: screen_texture}\n"
          "    texture.Mapping: {mode: MappingFrame, size: 2}\n"
          "  }\n"
          "}\n", "[609, 360]", "ship.wall", "[640, 360]" },
        { "ship {\n"
          "  texture.Frame\n"
          "  Scale: {2, 2, 2}\n"
          "  wall {\n"
          "    Position: {0, 0, -0.05}\n"
          "    box.geometry.Box: {2, 1, 0.1}\n"
          "    PbrTextures: {albedo: screen_texture}\n"
          "    texture.Mapping: {mode: MappingFrame, size: 2}\n"
          "  }\n"
          "}\n", "[733, 360]", "ship.wall", "[566, 360]" },
        { "ship {\n"
          "  texture.Frame\n"
          "  Scale: {2, 2, 2}\n"
          "  wall {\n"
          "    Position: {0, 0, -0.05}\n"
          "    box.geometry.Box: {2, 1, 0.1}\n"
          "    PbrTextures: {albedo: screen_texture}\n"
          "    texture.Mapping: {mode: MappingObject, size: 2}\n"
          "  }\n"
          "}\n", "[733, 360]", "ship.wall", "[566, 360]" }
    };

    typedef struct { int32_t clicks; float x; } Mut;
    int32_t i;
    for (i = 0; i < 5; i ++) {
        ecs_world_t *world = ecs_init();
        ECS_IMPORT(world, Box);
        box_render_backend_t backend = box_render_null_backend(box_render_null_new());
        backend.free = box_render_null_free;
        box_render_set_backend(world, &backend);
        char *code = flecs_asprintf("%s%s", scene, meshes[i].mesh);
        test_assert(ecs_script(world, { .code = code }) != 0);
        ecs_os_free(code);
        ecs_entity_t mut = ecs_lookup(world, "Probe.mut");
        ecs_entity_t button = ecs_lookup(world, "screen_ui.button");
        ecs_progress(world, 0);

        ecs_entity_t s = ecs_shell_session_init(world, NULL);
        char *line = flecs_asprintf("mouse_click left %s", meshes[i].miss);
        ecs_os_free(box_command_run(world, s, line, NULL));
        ecs_os_free(line);
        ecs_progress(world, 0);
        ecs_progress(world, 0);
        test_int(((const Mut*)ecs_get_id(world, button, mut))->clicks, 0);
        test_uint(ecs_singleton_get(world, PickStatus)->hit, ecs_lookup(world, meshes[i].hit));

        line = flecs_asprintf("mouse_click left %s", meshes[i].at);
        ecs_os_free(box_command_run(world, s, line, NULL));
        ecs_os_free(line);
        ecs_progress(world, 0);
        ecs_progress(world, 0);
        const Mut *m = ecs_get_id(world, button, mut);
        test_int(m->clicks, 1);
        test_assert(i || (m->x > 0 && m->x < 10));
        test_uint(ecs_singleton_get(world, PickStatus)->target, button);

        ecs_fini(world);
    }
}

void Picking_render_to_texture_sweep_mapped(void) {
    // ui/picking
    const char *scene =
        "using flecs.script\n"
        "using box.transform\n"
        "using box.geometry\n"
        "using box.material\n"
        "using box.camera\n"
        "using box.view\n"
        "using box.surface\n"
        "using box.picking\n"
        "template Probe {\n"
        "  mut clicks: i32 = 0\n"
        "  mut x: f32 = 0\n"
        "  mut y: f32 = 0\n"
        "  async {\n"
        "    while true {\n"
        "      const e = await on.click(this)\n"
        "      clicks = clicks + 1\n"
        "      x = e.local_x\n"
        "      y = e.local_y\n"
        "    }\n"
        "  }\n"
        "}\n"
        "screen_texture {}\n"
        "screen_ui {\n"
        "  Scene: {}\n"
        "  camera {\n"
        "    Position: {0, 0, 100}\n"
        "    Camera: {ortho: true, ortho_scale: 1}\n"
        "  }\n"
        "  button {\n"
        "    Position: {0, 0, 0}\n"
        "    Rect: %s\n"
        "    Interactive\n"
        "    Probe: {}\n"
        "  }\n"
        "}\n"
        "screen_views {\n"
        "  view {\n"
        "    View: {camera: screen_ui.camera}\n"
        "  }\n"
        "}\n"
        "screen_surface {\n"
        "  Surface: {width: 100, height: 100, texture: screen_texture, view_root: screen_views}\n"
        "}\n"
        "camera {\n"
        "  Position: {0, 0, 10}\n"
        "  Camera: {}\n"
        "}\n"
        "main_view {\n"
        "  View: {camera: camera}\n"
        "}\n"
        "section_outline {\n"
        "  Path2D: {\n"
        "    start: {-0.5, -0.5},\n"
        "    segments: [\n"
        "      {kind: Line, end: {0.5, -0.5}},\n"
        "      {kind: Line, end: {0.5, 0.5}},\n"
        "      {kind: Line, end: {-0.5, 0.5}}\n"
        "    ],\n"
        "    closed: true\n"
        "  }\n"
        "}\n"
        "section { Profile2D: {outer: section_outline} }\n"
        "%s";

    /* A sweep of a square section with MappingObject of size 0.5, 62.5 window points per unit,
     * clicked where the fractions of the mesh would put the button but the distance over the
     * size does not, then at points that land in the middle of the button or 14 points off it:
     * - along x from -3 over two lines of 1 and 5 units, its front wall at z 0, where v runs
     *   along the path and repeats every half unit; the button covers the surface y 30..70
     * - a section scaled by 2 along +z from z -1 to 0, its end cap facing the camera, where u is
     *   the profile x times the scale over 0.5; the button covers the surface x 30..70 */
    const struct {
        const char *button;
        const char *mesh;
        const char *miss;
        const char *hit;
        int32_t axis;
        int32_t count;
        const char *at[3];
        float off[3];
    } sweeps[] = {
        { "{100, 40}",
          "route {\n"
          "  Path3D: {\n"
          "    start: {-3, 0, -0.5},\n"
          "    segments: [\n"
          "      {kind: Line, end: {-2, 0, -0.5}},\n"
          "      {kind: Line, end: {3, 0, -0.5}}\n"
          "    ]\n"
          "  }\n"
          "}\n"
          "road {\n"
          "  Position: {0, 0, 0}\n"
          "  Sweep: {path: route, profile: section, scale: {1, 1}, rings: 48}\n"
          "  PbrTextures: {albedo: screen_texture}\n"
          "  texture.Mapping: {mode: MappingObject, size: 0.5}\n"
          "}\n", "[640, 360]", "road", 1, 3,
          { "[531, 360]", "[535, 360]", "[468, 360]" }, { 0, 14, 0 } },
        { "{40, 100}",
          "route {\n"
          "  Path3D: {\n"
          "    start: {0, 0, -1},\n"
          "    segments: [\n"
          "      {kind: Line, end: {0, 0, -0.5}},\n"
          "      {kind: Line, end: {0, 0, 0}}\n"
          "    ]\n"
          "  }\n"
          "}\n"
          "post {\n"
          "  Position: {0, 0, 0}\n"
          "  Sweep: {path: route, profile: section, scale: {2, 2}}\n"
          "  PbrTextures: {albedo: screen_texture}\n"
          "  texture.Mapping: {mode: MappingObject, size: 0.5}\n"
          "}\n", "[671, 360]", "post", 0, 2,
          { "[656, 360]", "[660, 360]" }, { 0, 14 } }
    };

    typedef struct { int32_t clicks; float x; float y; } Mut;
    int32_t i, k;
    for (i = 0; i < 2; i ++) {
        ecs_world_t *world = ecs_init();
        ECS_IMPORT(world, Box);
        box_render_backend_t backend = box_render_null_backend(box_render_null_new());
        backend.free = box_render_null_free;
        box_render_set_backend(world, &backend);
        char *code = flecs_asprintf(scene, sweeps[i].button, sweeps[i].mesh);
        test_assert(ecs_script(world, { .code = code }) != 0);
        ecs_os_free(code);
        ecs_entity_t mut = ecs_lookup(world, "Probe.mut");
        ecs_entity_t button = ecs_lookup(world, "screen_ui.button");
        ecs_progress(world, 0);

        ecs_entity_t s = ecs_shell_session_init(world, NULL);
        char *line = flecs_asprintf("mouse_click left %s", sweeps[i].miss);
        ecs_os_free(box_command_run(world, s, line, NULL));
        ecs_os_free(line);
        ecs_progress(world, 0);
        ecs_progress(world, 0);
        test_int(((const Mut*)ecs_get_id(world, button, mut))->clicks, 0);
        test_uint(ecs_singleton_get(world, PickStatus)->hit, ecs_lookup(world, sweeps[i].hit));

        for (k = 0; k < sweeps[i].count; k ++) {
            line = flecs_asprintf("mouse_click left %s", sweeps[i].at[k]);
            ecs_os_free(box_command_run(world, s, line, NULL));
            ecs_os_free(line);
            ecs_progress(world, 0);
            ecs_progress(world, 0);
            const Mut *m = ecs_get_id(world, button, mut);
            float local = sweeps[i].axis ? m->y : m->x;
            test_int(m->clicks, k + 1);
            test_assert(fabsf(fabsf(local) - sweeps[i].off[k]) < 3.0f);
            test_uint(ecs_singleton_get(world, PickStatus)->target, button);
        }

        ecs_fini(world);
    }
}

void Picking_render_to_texture_prism_roof_mapped(void) {
    // ui/picking
    const char *scene =
        "using flecs.script\n"
        "using box.transform\n"
        "using box.geometry\n"
        "using box.material\n"
        "using box.camera\n"
        "using box.view\n"
        "using box.surface\n"
        "using box.picking\n"
        "template Probe {\n"
        "  mut clicks: i32 = 0\n"
        "  async {\n"
        "    while true {\n"
        "      const e = await on.click(this)\n"
        "      clicks = clicks + 1\n"
        "    }\n"
        "  }\n"
        "}\n"
        "screen_texture {}\n"
        "screen_ui {\n"
        "  Scene: {}\n"
        "  camera {\n"
        "    Position: {0, 0, 100}\n"
        "    Camera: {ortho: true, ortho_scale: 1}\n"
        "  }\n"
        "  button {\n"
        "    Position: {-50, 0, 0}\n"
        "    Rect: {60, 60}\n"
        "    Interactive\n"
        "    Probe: {}\n"
        "  }\n"
        "}\n"
        "screen_views {\n"
        "  view {\n"
        "    View: {camera: screen_ui.camera}\n"
        "  }\n"
        "}\n"
        "screen_surface {\n"
        "  Surface: {width: 200, height: 100, texture: screen_texture, view_root: screen_views}\n"
        "}\n"
        "camera {\n"
        "  Position: {0, 0, 10}\n"
        "  Camera: {}\n"
        "}\n"
        "main_view {\n"
        "  View: {camera: camera}\n"
        "}\n";

    /* The button is at u 0.1..0.4 and v 0.2..0.8 of the surface, about 62.5 window points per
     * unit, clicked first where the button is not, then where it is:
     * - the front face at z 0 of a BeveledPrism with MappingObject of size 2 projects x / 2 + 0.5
     *   as a Box does: the button at x -0.8..-0.2 and 1.2..1.8, not at x 0
     * - a steep shed Roof whose slope faces the camera, with MappingObject of size 2, maps its
     *   length along the eave x / 2: the button at x 0.2..0.8, not at x -0.8..-0.2 where the
     *   projection of a plain mesh puts it */
    const struct {
        const char *mesh;
        const char *miss;
        const char *hit;
        const char *at;
    } meshes[] = {
        { "prism {\n"
          "  Position: {0, 0, -0.1}\n"
          "  BeveledPrism: {footprint: [{-2, -0.1}, {2, -0.1}, {2, 0.1}, {-2, 0.1}], depth: 2}\n"
          "  PbrTextures: {albedo: screen_texture}\n"
          "  texture.Mapping: {mode: MappingObject, size: 2}\n"
          "}\n", "[640, 360]", "prism", "[740, 360]" },
        { "roof {\n"
          "  Position: {0, -0.58, -0.1}\n"
          "  Roof: {footprint: [{-2, 0.1}, {2, 0.1}, {2, -0.1}, {-2, -0.1}], form: RoofShed,\n"
          "    pitch: 1.4, ridge_edge: 0, overhang: 0, thickness: 0}\n"
          "  PbrTextures: {albedo: screen_texture}\n"
          "  texture.Mapping: {mode: MappingObject, size: 2}\n"
          "}\n", "[609, 360]", "roof", "[671, 360]" }
    };

    typedef struct { int32_t clicks; } Mut;
    int32_t i;
    for (i = 0; i < 2; i ++) {
        ecs_world_t *world = ecs_init();
        ECS_IMPORT(world, Box);
        box_render_backend_t backend = box_render_null_backend(box_render_null_new());
        backend.free = box_render_null_free;
        box_render_set_backend(world, &backend);
        char *code = flecs_asprintf("%s%s", scene, meshes[i].mesh);
        test_assert(ecs_script(world, { .code = code }) != 0);
        ecs_os_free(code);
        ecs_entity_t mut = ecs_lookup(world, "Probe.mut");
        ecs_entity_t button = ecs_lookup(world, "screen_ui.button");
        ecs_progress(world, 0);

        ecs_entity_t s = ecs_shell_session_init(world, NULL);
        char *line = flecs_asprintf("mouse_click left %s", meshes[i].miss);
        ecs_os_free(box_command_run(world, s, line, NULL));
        ecs_os_free(line);
        ecs_progress(world, 0);
        ecs_progress(world, 0);
        test_int(((const Mut*)ecs_get_id(world, button, mut))->clicks, 0);
        test_uint(ecs_singleton_get(world, PickStatus)->hit, ecs_lookup(world, meshes[i].hit));

        line = flecs_asprintf("mouse_click left %s", meshes[i].at);
        ecs_os_free(box_command_run(world, s, line, NULL));
        ecs_os_free(line);
        ecs_progress(world, 0);
        ecs_progress(world, 0);
        test_int(((const Mut*)ecs_get_id(world, button, mut))->clicks, 1);
        test_uint(ecs_singleton_get(world, PickStatus)->target, button);

        ecs_fini(world);
    }
}

void Picking_nameplate(void) {
    // ui/picking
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
        "using box.projection\n"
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
        "camera {\n"
        "  Position: {0, 0, 10}\n"
        "  Camera: {}\n"
        "}\n"
        "view {\n"
        "  View: {camera: camera}\n"
        "}\n"
        "target {\n"
        "  Position: {2, 0, 0}\n"
        "  box.geometry.Box: {1, 1, 1}\n"
        "}\n"
        "hud {\n"
        "  Scene: {}\n"
        "  camera {\n"
        "    Position: {0, 0, 100}\n"
        "    Camera: {ortho: true, ortho_scale: 1}\n"
        "  }\n"
        "  plate {\n"
        "    Anchor: {target: target, view: view, offset: {0, 1, 0}}\n"
        "    Rect: {40, 16}\n"
        "    Interactive\n"
        "    Probe: {}\n"
        "  }\n"
        "}\n"
        "hud_view {\n"
        "  View: {camera: hud.camera}\n"
        "}\n" }) != 0);

    typedef struct { int32_t clicks; } Mut;
    ecs_entity_t mut = ecs_lookup(world, "Probe.mut");
    ecs_entity_t plate = ecs_lookup(world, "hud.plate");
    ecs_entity_t target = ecs_lookup(world, "target");
    ecs_progress(world, 0);

    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    ecs_os_free(box_command_run(world, s, "mouse_click left [765, 298]", NULL));
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(((const Mut*)ecs_get_id(world, plate, mut))->clicks, 1);

    ecs_set(world, target, Position, {-2, 0, 0});
    ecs_progress(world, 0);
    ecs_os_free(box_command_run(world, s, "mouse_click left [765, 298]", NULL));
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(((const Mut*)ecs_get_id(world, plate, mut))->clicks, 1);

    ecs_os_free(box_command_run(world, s, "mouse_click left [515, 298]", NULL));
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(((const Mut*)ecs_get_id(world, plate, mut))->clicks, 2);

    ecs_fini(world);
}

void Picking_bubbling(void) {
    // ui/picking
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
        "  panel {\n"
        "    Position: {0, 0, 0}\n"
        "    Rect: {300, 200}\n"
        "    Interactive\n"
        "    Probe: {}\n"
        "    button {\n"
        "      Position: {0, 0, 0}\n"
        "      Rect: {100, 40}\n"
        "      Interactive\n"
        "      Probe: {}\n"
        "      label {\n"
        "        Position: {0, 0, 0}\n"
        "        Rect: {50, 20}\n"
        "        Probe: {}\n"
        "      }\n"
        "    }\n"
        "    deco {\n"
        "      Position: {100, 0, 0}\n"
        "      Rect: {40, 40}\n"
        "      Probe: {}\n"
        "    }\n"
        "  }\n"
        "}\n"
        "hud_view {\n"
        "  View: {camera: hud.camera}\n"
        "}\n" }) != 0);

    typedef struct { int32_t clicks; } Mut;
    ecs_entity_t mut = ecs_lookup(world, "Probe.mut");
    ecs_entity_t panel = ecs_lookup(world, "hud.panel");
    ecs_entity_t button = ecs_lookup(world, "hud.panel.button");
    ecs_entity_t label = ecs_lookup(world, "hud.panel.button.label");
    ecs_entity_t deco = ecs_lookup(world, "hud.panel.deco");
    ecs_progress(world, 0);

    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    ecs_os_free(box_command_run(world, s, "mouse_click left [640, 360]", NULL));
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(((const Mut*)ecs_get_id(world, label, mut))->clicks, 1);
    test_int(((const Mut*)ecs_get_id(world, button, mut))->clicks, 1);
    test_int(((const Mut*)ecs_get_id(world, panel, mut))->clicks, 1);
    test_uint(ecs_singleton_get(world, PickStatus)->handler, button);

    ecs_os_free(box_command_run(world, s, "mouse_click left [740, 360]", NULL));
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(((const Mut*)ecs_get_id(world, deco, mut))->clicks, 1);
    test_int(((const Mut*)ecs_get_id(world, panel, mut))->clicks, 2);
    test_int(((const Mut*)ecs_get_id(world, button, mut))->clicks, 1);

    ecs_os_free(box_command_run(world, s, "mouse_click left [540, 300]", NULL));
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(((const Mut*)ecs_get_id(world, panel, mut))->clicks, 3);
    test_int(((const Mut*)ecs_get_id(world, button, mut))->clicks, 1);
    test_int(((const Mut*)ecs_get_id(world, label, mut))->clicks, 1);

    ecs_fini(world);
}

void Picking_hover_enter_leave(void) {
    // ui/picking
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
        "using box.picking\n"
        "template Probe {\n"
        "  mut enters: i32 = 0\n"
        "  mut leaves: i32 = 0\n"
        "  async {\n"
        "    while true {\n"
        "      await on.enter(this)\n"
        "      enters = enters + 1\n"
        "      await on.leave(this)\n"
        "      leaves = leaves + 1\n"
        "    }\n"
        "  }\n"
        "}\n"
        "hud {\n"
        "  Scene: {}\n"
        "  camera {\n"
        "    Position: {0, 0, 100}\n"
        "    Camera: {ortho: true, ortho_scale: 1}\n"
        "  }\n"
        "  button {\n"
        "    Position: {0, 0, 0}\n"
        "    Rect: {100, 40}\n"
        "    Interactive\n"
        "    Probe: {}\n"
        "  }\n"
        "}\n"
        "hud_view {\n"
        "  View: {camera: hud.camera}\n"
        "}\n" }) != 0);

    typedef struct { int32_t enters; int32_t leaves; } Mut;
    ecs_entity_t mut = ecs_lookup(world, "Probe.mut");
    ecs_entity_t button = ecs_lookup(world, "hud.button");
    ecs_progress(world, 0);

    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    ecs_os_free(box_command_run(world, s, "mouse_move [200, 200]", NULL));
    ecs_progress(world, 0);
    test_int(((const Mut*)ecs_get_id(world, button, mut))->enters, 0);
    test_bool(ecs_has(world, button, Hovered), false);
    test_uint(ecs_singleton_get(world, PickStatus)->target, 0);

    ecs_os_free(box_command_run(world, s, "mouse_move [650, 365]", NULL));
    ecs_progress(world, 0);
    test_int(((const Mut*)ecs_get_id(world, button, mut))->enters, 1);
    test_int(((const Mut*)ecs_get_id(world, button, mut))->leaves, 0);
    test_bool(ecs_has(world, button, Hovered), true);
    const PickStatus *status = ecs_singleton_get(world, PickStatus);
    test_uint(status->target, button);
    test_uint(status->handler, button);
    test_uint(status->view, ecs_lookup(world, "hud_view"));
    test_flt(status->cursor[0], 650);
    test_flt(status->cursor[1], 365);

    ecs_os_free(box_command_run(world, s, "mouse_move [660, 370]", NULL));
    ecs_progress(world, 0);
    test_int(((const Mut*)ecs_get_id(world, button, mut))->enters, 1);
    test_int(((const Mut*)ecs_get_id(world, button, mut))->leaves, 0);

    ecs_os_free(box_command_run(world, s, "mouse_move [800, 360]", NULL));
    ecs_progress(world, 0);
    test_int(((const Mut*)ecs_get_id(world, button, mut))->leaves, 1);
    test_bool(ecs_has(world, button, Hovered), false);
    test_uint(ecs_singleton_get(world, PickStatus)->target, 0);

    ecs_fini(world);
}

void Picking_hover_follows_moving_element(void) {
    // ui/picking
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
        "using box.picking\n"
        "template Probe {\n"
        "  mut enters: i32 = 0\n"
        "  mut leaves: i32 = 0\n"
        "  async {\n"
        "    while true {\n"
        "      await on.enter(this)\n"
        "      enters = enters + 1\n"
        "      await on.leave(this)\n"
        "      leaves = leaves + 1\n"
        "    }\n"
        "  }\n"
        "}\n"
        "hud {\n"
        "  Scene: {}\n"
        "  camera {\n"
        "    Position: {0, 0, 100}\n"
        "    Camera: {ortho: true, ortho_scale: 1}\n"
        "  }\n"
        "  button {\n"
        "    Position: {0, 0, 0}\n"
        "    Rect: {100, 40}\n"
        "    Interactive\n"
        "    Probe: {}\n"
        "  }\n"
        "}\n"
        "hud_view {\n"
        "  View: {camera: hud.camera}\n"
        "}\n" }) != 0);

    typedef struct { int32_t enters; int32_t leaves; } Mut;
    ecs_entity_t mut = ecs_lookup(world, "Probe.mut");
    ecs_entity_t button = ecs_lookup(world, "hud.button");
    ecs_progress(world, 0);

    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    ecs_os_free(box_command_run(world, s, "mouse_move [940, 160]", NULL));
    ecs_progress(world, 0);
    test_int(((const Mut*)ecs_get_id(world, button, mut))->enters, 0);

    ecs_set(world, button, Position, {300, 200, 0});
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(((const Mut*)ecs_get_id(world, button, mut))->enters, 1);
    test_bool(ecs_has(world, button, Hovered), true);

    ecs_set(world, button, Position, {0, 0, 0});
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(((const Mut*)ecs_get_id(world, button, mut))->leaves, 1);
    test_bool(ecs_has(world, button, Hovered), false);

    ecs_fini(world);
}

void Picking_press_drag_release(void) {
    // ui/picking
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
        "using box.picking\n"
        "template Probe {\n"
        "  mut presses: i32 = 0\n"
        "  mut drags: i32 = 0\n"
        "  mut releases: i32 = 0\n"
        "  mut clicks: i32 = 0\n"
        "  mut dx: f32 = 0\n"
        "  async {\n"
        "    while true {\n"
        "      await on.press(this)\n"
        "      presses = presses + 1\n"
        "    }\n"
        "  }\n"
        "  async {\n"
        "    while true {\n"
        "      const e = await on.drag(this)\n"
        "      drags = drags + 1\n"
        "      dx = dx + e.delta_x\n"
        "    }\n"
        "  }\n"
        "  async {\n"
        "    while true {\n"
        "      await on.release(this)\n"
        "      releases = releases + 1\n"
        "    }\n"
        "  }\n"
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
        "  slider {\n"
        "    Position: {0, 0, 0}\n"
        "    Rect: {200, 40}\n"
        "    Interactive\n"
        "    Probe: {}\n"
        "  }\n"
        "}\n"
        "hud_view {\n"
        "  View: {camera: hud.camera}\n"
        "}\n" }) != 0);

    typedef struct { int32_t presses, drags, releases, clicks; float dx; } Mut;
    ecs_entity_t mut = ecs_lookup(world, "Probe.mut");
    ecs_entity_t slider = ecs_lookup(world, "hud.slider");
    ecs_progress(world, 0);

    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    ecs_os_free(box_command_run(world, s, "mouse_move [600, 360]", NULL));
    ecs_os_free(box_command_run(world, s, "mouse_button left true", NULL));
    ecs_progress(world, 0);
    const Mut *m = ecs_get_id(world, slider, mut);
    test_int(m->presses, 1);
    test_int(m->releases, 0);
    test_bool(ecs_has(world, slider, Pressed), true);
    test_uint(ecs_singleton_get(world, PickStatus)->pressed, slider);
    int32_t drags = m->drags;

    ecs_os_free(box_command_run(world, s, "mouse_sweep [600, 360] [680, 360] 4 4", NULL));
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    m = ecs_get_id(world, slider, mut);
    test_assert(m->drags >= drags + 4);
    test_flt(m->dx, 80);
    test_int(m->releases, 0);
    test_bool(ecs_has(world, slider, Pressed), true);

    ecs_os_free(box_command_run(world, s, "mouse_button left false", NULL));
    ecs_progress(world, 0);
    m = ecs_get_id(world, slider, mut);
    test_int(m->releases, 1);
    test_int(m->clicks, 1);
    test_int(m->presses, 1);
    test_bool(ecs_has(world, slider, Pressed), false);
    test_uint(ecs_singleton_get(world, PickStatus)->pressed, 0);

    ecs_fini(world);
}

void Picking_scroll(void) {
    // ui/picking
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
        "using box.picking\n"
        "template Probe {\n"
        "  mut scrolls: i32 = 0\n"
        "  mut dy: f32 = 0\n"
        "  async {\n"
        "    while true {\n"
        "      const e = await on.scroll(this)\n"
        "      scrolls = scrolls + 1\n"
        "      dy = e.delta_y\n"
        "    }\n"
        "  }\n"
        "}\n"
        "hud {\n"
        "  Scene: {}\n"
        "  camera {\n"
        "    Position: {0, 0, 100}\n"
        "    Camera: {ortho: true, ortho_scale: 1}\n"
        "  }\n"
        "  list {\n"
        "    Position: {0, 0, 0}\n"
        "    Rect: {200, 300}\n"
        "    Interactive\n"
        "    Probe: {}\n"
        "    row {\n"
        "      Position: {0, 0, 0}\n"
        "      Rect: {180, 30}\n"
        "    }\n"
        "  }\n"
        "}\n"
        "hud_view {\n"
        "  View: {camera: hud.camera}\n"
        "}\n" }) != 0);

    typedef struct { int32_t scrolls; float dy; } Mut;
    ecs_entity_t mut = ecs_lookup(world, "Probe.mut");
    ecs_entity_t list = ecs_lookup(world, "hud.list");
    ecs_progress(world, 0);

    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    ecs_os_free(box_command_run(world, s, "mouse_move [100, 100]", NULL));
    ecs_os_free(box_command_run(world, s, "mouse_scroll 0 -2", NULL));
    ecs_progress(world, 0);
    test_int(((const Mut*)ecs_get_id(world, list, mut))->scrolls, 0);

    ecs_os_free(box_command_run(world, s, "mouse_move [640, 360]", NULL));
    ecs_os_free(box_command_run(world, s, "mouse_scroll 0 -3", NULL));
    ecs_progress(world, 0);
    const Mut *m = ecs_get_id(world, list, mut);
    test_int(m->scrolls, 1);
    test_flt(m->dy, -3);

    ecs_fini(world);
}

void Picking_layout_bounds(void) {
    // ui/picking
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
        "  menu {\n"
        "    Position: {0, 0, 0}\n"
        "    Layout: {direction: Row, padding: {10, 10, 10, 10}, spacing: 10}\n"
        "    Interactive\n"
        "    Probe: {}\n"
        "    item {\n"
        "      Item: {width: {mode: Fixed, value: 100}, height: {mode: Fixed, value: 40}}\n"
        "    }\n"
        "    dot {\n"
        "      Circle: {20}\n"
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
    ecs_entity_t menu = ecs_lookup(world, "hud.menu");
    ecs_entity_t dot = ecs_lookup(world, "hud.menu.dot");
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    const LayoutBounds *b = ecs_get(world, menu, LayoutBounds);
    test_assert(b != NULL);
    test_flt(b->width, 170);
    test_flt(b->height, 60);

    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    ecs_os_free(box_command_run(world, s, "mouse_click left [565, 335]", NULL));
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(((const Mut*)ecs_get_id(world, menu, mut))->clicks, 1);

    ecs_os_free(box_command_run(world, s, "mouse_click left [600, 360]", NULL));
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(((const Mut*)ecs_get_id(world, menu, mut))->clicks, 2);

    ecs_os_free(box_command_run(world, s, "mouse_click left [677, 343]", NULL));
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(((const Mut*)ecs_get_id(world, dot, mut))->clicks, 1);
    test_int(((const Mut*)ecs_get_id(world, menu, mut))->clicks, 3);

    ecs_fini(world);
}

void Picking_box_shadow_not_picked(void) {
    // ui/box_shadow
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
        "  button {\n"
        "    Position: {0, 0, 0}\n"
        "    Rect: {40, 20}\n"
        "    BoxShadow: {offset_x: 30, offset_y: -30, blur: 20, spread: 10, "
            "color: {0, 0, 0, 255}}\n"
        "    Interactive\n"
        "    Probe: {}\n"
        "  }\n"
        "}\n"
        "hud_view {\n"
        "  View: {camera: hud.camera}\n"
        "}\n" }) != 0);

    typedef struct { int32_t clicks; } Mut;
    ecs_entity_t mut = ecs_lookup(world, "Probe.mut");
    ecs_entity_t button = ecs_lookup(world, "hud.button");
    test_assert(mut != 0);
    ecs_progress(world, 0);

    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    ecs_os_free(box_command_run(world, s, "mouse_click left [670, 390]", NULL));
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(((const Mut*)ecs_get_id(world, button, mut))->clicks, 0);

    ecs_os_free(box_command_run(world, s, "mouse_click left [665, 375]", NULL));
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(((const Mut*)ecs_get_id(world, button, mut))->clicks, 0);

    ecs_os_free(box_command_run(world, s, "mouse_click left [650, 360]", NULL));
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(((const Mut*)ecs_get_id(world, button, mut))->clicks, 1);

    ecs_fini(world);
}

void Picking_unhandled_goes_to_screen(void) {
    // ui/picking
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
        "template ScreenProbe {\n"
        "  mut clicks: i32 = 0\n"
        "  async {\n"
        "    while true {\n"
        "      await on.click(box.input.screen)\n"
        "      clicks = clicks + 1\n"
        "    }\n"
        "  }\n"
        "}\n"
        "camera {\n"
        "  Position: {0, 0, 10}\n"
        "  Camera: {}\n"
        "}\n"
        "view {\n"
        "  View: {camera: camera}\n"
        "}\n"
        "cube {\n"
        "  Position: {0, 0, 0}\n"
        "  box.geometry.Box: {2, 2, 2}\n"
        "  Probe: {}\n"
        "}\n"
        "listener {\n"
        "  ScreenProbe: {}\n"
        "}\n" }) != 0);

    typedef struct { int32_t clicks; } Mut;
    ecs_entity_t cube = ecs_lookup(world, "cube");
    ecs_entity_t listener = ecs_lookup(world, "listener");
    ecs_progress(world, 0);

    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    ecs_os_free(box_command_run(world, s, "mouse_click left [640, 360]", NULL));
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(((const Mut*)ecs_get_id(world, cube, ecs_lookup(world, "Probe.mut")))->clicks, 0);
    test_int(((const Mut*)ecs_get_id(
        world, listener, ecs_lookup(world, "ScreenProbe.mut")))->clicks, 1);
    const PickStatus *status = ecs_singleton_get(world, PickStatus);
    test_uint(status->hit, cube);
    test_uint(status->target, 0);
    test_bool(ecs_has(world, cube, Hovered), false);

    ecs_add(world, cube, Interactive);
    ecs_os_free(box_command_run(world, s, "mouse_click left [640, 360]", NULL));
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(((const Mut*)ecs_get_id(world, cube, ecs_lookup(world, "Probe.mut")))->clicks, 1);
    test_int(((const Mut*)ecs_get_id(
        world, listener, ecs_lookup(world, "ScreenProbe.mut")))->clicks, 1);
    test_bool(ecs_has(world, cube, Hovered), true);

    ecs_fini(world);
}

void Picking_capture_drag_leaves_element(void) {
    // ui/pointer_capture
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
        "using box.picking\n"
        "template Probe {\n"
        "  mut presses: i32 = 0\n"
        "  mut drags: i32 = 0\n"
        "  mut releases: i32 = 0\n"
        "  mut enters: i32 = 0\n"
        "  mut leaves: i32 = 0\n"
        "  mut dx: f32 = 0\n"
        "  async {\n"
        "    while true {\n"
        "      await on.press(this)\n"
        "      presses = presses + 1\n"
        "    }\n"
        "  }\n"
        "  async {\n"
        "    while true {\n"
        "      const e = await on.drag(this)\n"
        "      drags = drags + 1\n"
        "      dx = dx + e.delta_x\n"
        "    }\n"
        "  }\n"
        "  async {\n"
        "    while true {\n"
        "      await on.release(this)\n"
        "      releases = releases + 1\n"
        "    }\n"
        "  }\n"
        "  async {\n"
        "    while true {\n"
        "      await on.enter(this)\n"
        "      enters = enters + 1\n"
        "      await on.leave(this)\n"
        "      leaves = leaves + 1\n"
        "    }\n"
        "  }\n"
        "}\n"
        "hud {\n"
        "  Scene: {}\n"
        "  camera {\n"
        "    Position: {0, 0, 100}\n"
        "    Camera: {ortho: true, ortho_scale: 1}\n"
        "  }\n"
        "  slider {\n"
        "    Position: {0, 0, 0}\n"
        "    Rect: {200, 40}\n"
        "    Interactive\n"
        "    Probe: {}\n"
        "  }\n"
        "  other {\n"
        "    Position: {300, 0, 0}\n"
        "    Rect: {40, 40}\n"
        "    Interactive\n"
        "    Probe: {}\n"
        "  }\n"
        "}\n"
        "hud_view {\n"
        "  View: {camera: hud.camera}\n"
        "}\n"
        "" }) != 0);
    typedef struct { int32_t presses, drags, releases, enters, leaves; float dx; } Mut;
    ecs_entity_t mut = ecs_lookup(world, "Probe.mut");
    ecs_entity_t slider = ecs_lookup(world, "hud.slider");
    ecs_entity_t other = ecs_lookup(world, "hud.other");
    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    ecs_progress(world, 0);
    ecs_os_free(box_command_run(world, s, "mouse_move [600, 360]", NULL));
    ecs_progress(world, 0);
    ecs_os_free(box_command_run(world, s, "mouse_button left true", NULL));
    ecs_progress(world, 0);
    const PickStatus *status = ecs_singleton_get(world, PickStatus);
    test_uint(status->captured, slider);
    test_uint(status->pressed, slider);
    ecs_os_free(box_command_run(world, s, "mouse_sweep [600, 360] [960, 360] 6 6", NULL));
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    const Mut *m = ecs_get_id(world, slider, mut);
    const Mut *o = ecs_get_id(world, other, mut);
    status = ecs_singleton_get(world, PickStatus);
    test_assert(m->drags >= 6);
    test_flt(m->dx, 360);
    test_int(m->leaves, 0);
    test_int(m->releases, 0);
    test_bool(ecs_has(world, slider, Pressed), true);
    test_bool(ecs_has(world, slider, Hovered), true);
    test_bool(ecs_has(world, other, Hovered), false);
    test_uint(status->captured, slider);
    test_uint(status->target, slider);
    test_uint(status->hit, other);
    test_flt(status->drag[0], 360);
    test_flt(status->drag[1], 0);
    test_int(o->enters, 0);
    test_int(o->drags, 0);
    test_int(o->presses, 0);
    ecs_os_free(box_command_run(world, s, "mouse_button left false", NULL));
    ecs_progress(world, 0);
    m = ecs_get_id(world, slider, mut);
    test_int(m->releases, 1);

    ecs_fini(world);
}

void Picking_capture_drag_across_second_view(void) {
    // ui/pointer_capture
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
        "using box.picking\n"
        "template Probe {\n"
        "  mut presses: i32 = 0\n"
        "  mut drags: i32 = 0\n"
        "  mut releases: i32 = 0\n"
        "  mut enters: i32 = 0\n"
        "  mut leaves: i32 = 0\n"
        "  mut dx: f32 = 0\n"
        "  async {\n"
        "    while true {\n"
        "      await on.press(this)\n"
        "      presses = presses + 1\n"
        "    }\n"
        "  }\n"
        "  async {\n"
        "    while true {\n"
        "      const e = await on.drag(this)\n"
        "      drags = drags + 1\n"
        "      dx = dx + e.delta_x\n"
        "    }\n"
        "  }\n"
        "  async {\n"
        "    while true {\n"
        "      await on.release(this)\n"
        "      releases = releases + 1\n"
        "    }\n"
        "  }\n"
        "  async {\n"
        "    while true {\n"
        "      await on.enter(this)\n"
        "      enters = enters + 1\n"
        "      await on.leave(this)\n"
        "      leaves = leaves + 1\n"
        "    }\n"
        "  }\n"
        "}\n"
        "hud {\n"
        "  Scene: {}\n"
        "  camera {\n"
        "    Position: {0, 0, 100}\n"
        "    Camera: {ortho: true, ortho_scale: 1}\n"
        "  }\n"
        "  slider {\n"
        "    Position: {0, 0, 0}\n"
        "    Rect: {200, 40}\n"
        "    Interactive\n"
        "    Probe: {}\n"
        "  }\n"
        "  other {\n"
        "    Position: {300, 0, 0}\n"
        "    Rect: {40, 40}\n"
        "    Interactive\n"
        "    Probe: {}\n"
        "  }\n"
        "}\n"
        "hud_view {\n"
        "  View: {camera: hud.camera}\n"
        "}\n"
        "front {\n"
        "  Scene: {}\n"
        "  camera {\n"
        "    Position: {0, 0, 100}\n"
        "    Camera: {ortho: true, ortho_scale: 1}\n"
        "  }\n"
        "  cover {\n"
        "    Position: {200, 0, 0}\n"
        "    Rect: {300, 200}\n"
        "    Interactive\n"
        "    Probe: {}\n"
        "  }\n"
        "}\n"
        "front_view {\n"
        "  View: {camera: front.camera}\n"
        "}\n"
        "" }) != 0);
    typedef struct { int32_t presses, drags, releases, enters, leaves; float dx; } Mut;
    ecs_entity_t mut = ecs_lookup(world, "Probe.mut");
    ecs_entity_t slider = ecs_lookup(world, "hud.slider");
    ecs_entity_t other = ecs_lookup(world, "hud.other");
    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    ecs_progress(world, 0);
    ecs_os_free(box_command_run(world, s, "mouse_move [600, 360]", NULL));
    ecs_progress(world, 0);
    ecs_os_free(box_command_run(world, s, "mouse_button left true", NULL));
    ecs_progress(world, 0);
    ecs_entity_t cover = ecs_lookup(world, "front.cover");
    test_uint(ecs_singleton_get(world, PickStatus)->captured, slider);
    ecs_os_free(box_command_run(world, s, "mouse_sweep [600, 360] [800, 360] 4 4", NULL));
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    const Mut *m = ecs_get_id(world, slider, mut);
    const Mut *c = ecs_get_id(world, cover, mut);
    const PickStatus *status = ecs_singleton_get(world, PickStatus);
    test_flt(m->dx, 200);
    test_int(m->leaves, 0);
    test_uint(status->target, slider);
    test_uint(status->view, ecs_lookup(world, "hud_view"));
    test_uint(status->hit, cover);
    test_uint(status->hit_view, ecs_lookup(world, "front_view"));
    test_bool(ecs_has(world, cover, Hovered), false);
    test_int(c->enters, 0);
    test_int(c->drags, 0);
    test_int(c->presses, 0);
    ecs_os_free(box_command_run(world, s, "mouse_button left false", NULL));
    ecs_progress(world, 0);
    m = ecs_get_id(world, slider, mut);
    c = ecs_get_id(world, cover, mut);
    test_int(m->releases, 1);
    test_int(c->releases, 0);
    ecs_os_free(box_command_run(world, s, "mouse_move [801, 360]", NULL));
    ecs_progress(world, 0);
    status = ecs_singleton_get(world, PickStatus);
    test_uint(status->captured, 0);
    test_uint(status->target, cover);
    test_bool(ecs_has(world, cover, Hovered), true);

    ecs_fini(world);
}

void Picking_capture_release_outside(void) {
    // ui/pointer_capture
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
        "using box.picking\n"
        "template Probe {\n"
        "  mut presses: i32 = 0\n"
        "  mut drags: i32 = 0\n"
        "  mut releases: i32 = 0\n"
        "  mut enters: i32 = 0\n"
        "  mut leaves: i32 = 0\n"
        "  mut dx: f32 = 0\n"
        "  async {\n"
        "    while true {\n"
        "      await on.press(this)\n"
        "      presses = presses + 1\n"
        "    }\n"
        "  }\n"
        "  async {\n"
        "    while true {\n"
        "      const e = await on.drag(this)\n"
        "      drags = drags + 1\n"
        "      dx = dx + e.delta_x\n"
        "    }\n"
        "  }\n"
        "  async {\n"
        "    while true {\n"
        "      await on.release(this)\n"
        "      releases = releases + 1\n"
        "    }\n"
        "  }\n"
        "  async {\n"
        "    while true {\n"
        "      await on.enter(this)\n"
        "      enters = enters + 1\n"
        "      await on.leave(this)\n"
        "      leaves = leaves + 1\n"
        "    }\n"
        "  }\n"
        "}\n"
        "hud {\n"
        "  Scene: {}\n"
        "  camera {\n"
        "    Position: {0, 0, 100}\n"
        "    Camera: {ortho: true, ortho_scale: 1}\n"
        "  }\n"
        "  slider {\n"
        "    Position: {0, 0, 0}\n"
        "    Rect: {200, 40}\n"
        "    Interactive\n"
        "    Probe: {}\n"
        "  }\n"
        "  other {\n"
        "    Position: {300, 0, 0}\n"
        "    Rect: {40, 40}\n"
        "    Interactive\n"
        "    Probe: {}\n"
        "  }\n"
        "}\n"
        "hud_view {\n"
        "  View: {camera: hud.camera}\n"
        "}\n"
        "" }) != 0);
    typedef struct { int32_t presses, drags, releases, enters, leaves; float dx; } Mut;
    ecs_entity_t mut = ecs_lookup(world, "Probe.mut");
    ecs_entity_t slider = ecs_lookup(world, "hud.slider");
    ecs_entity_t other = ecs_lookup(world, "hud.other");
    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    ecs_progress(world, 0);
    ecs_os_free(box_command_run(world, s, "mouse_move [600, 360]", NULL));
    ecs_progress(world, 0);
    ecs_os_free(box_command_run(world, s, "mouse_button left true", NULL));
    ecs_progress(world, 0);
    ecs_os_free(box_command_run(world, s, "mouse_move [2000, 1500]", NULL));
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    const Mut *m = ecs_get_id(world, slider, mut);
    test_assert(m->drags >= 1);
    test_flt(m->dx, 1400);
    test_bool(ecs_has(world, slider, Pressed), true);
    test_uint(ecs_singleton_get(world, PickStatus)->captured, slider);
    ecs_os_free(box_command_run(world, s, "mouse_button left false", NULL));
    ecs_progress(world, 0);
    m = ecs_get_id(world, slider, mut);
    test_int(m->releases, 1);
    test_bool(ecs_has(world, slider, Pressed), false);
    test_uint(ecs_singleton_get(world, PickStatus)->pressed, 0);
    test_uint(ecs_singleton_get(world, PickStatus)->captured, 0);

    ecs_fini(world);
}

void Picking_capture_cleared_after_release(void) {
    // ui/pointer_capture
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
        "using box.picking\n"
        "template Probe {\n"
        "  mut presses: i32 = 0\n"
        "  mut drags: i32 = 0\n"
        "  mut releases: i32 = 0\n"
        "  mut enters: i32 = 0\n"
        "  mut leaves: i32 = 0\n"
        "  mut dx: f32 = 0\n"
        "  async {\n"
        "    while true {\n"
        "      await on.press(this)\n"
        "      presses = presses + 1\n"
        "    }\n"
        "  }\n"
        "  async {\n"
        "    while true {\n"
        "      const e = await on.drag(this)\n"
        "      drags = drags + 1\n"
        "      dx = dx + e.delta_x\n"
        "    }\n"
        "  }\n"
        "  async {\n"
        "    while true {\n"
        "      await on.release(this)\n"
        "      releases = releases + 1\n"
        "    }\n"
        "  }\n"
        "  async {\n"
        "    while true {\n"
        "      await on.enter(this)\n"
        "      enters = enters + 1\n"
        "      await on.leave(this)\n"
        "      leaves = leaves + 1\n"
        "    }\n"
        "  }\n"
        "}\n"
        "hud {\n"
        "  Scene: {}\n"
        "  camera {\n"
        "    Position: {0, 0, 100}\n"
        "    Camera: {ortho: true, ortho_scale: 1}\n"
        "  }\n"
        "  slider {\n"
        "    Position: {0, 0, 0}\n"
        "    Rect: {200, 40}\n"
        "    Interactive\n"
        "    Probe: {}\n"
        "  }\n"
        "  other {\n"
        "    Position: {300, 0, 0}\n"
        "    Rect: {40, 40}\n"
        "    Interactive\n"
        "    Probe: {}\n"
        "  }\n"
        "}\n"
        "hud_view {\n"
        "  View: {camera: hud.camera}\n"
        "}\n"
        "" }) != 0);
    typedef struct { int32_t presses, drags, releases, enters, leaves; float dx; } Mut;
    ecs_entity_t mut = ecs_lookup(world, "Probe.mut");
    ecs_entity_t slider = ecs_lookup(world, "hud.slider");
    ecs_entity_t other = ecs_lookup(world, "hud.other");
    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    ecs_progress(world, 0);
    ecs_os_free(box_command_run(world, s, "mouse_move [600, 360]", NULL));
    ecs_progress(world, 0);
    ecs_os_free(box_command_run(world, s, "mouse_button left true", NULL));
    ecs_progress(world, 0);
    ecs_os_free(box_command_run(world, s, "mouse_move [940, 360]", NULL));
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    ecs_os_free(box_command_run(world, s, "mouse_button left false", NULL));
    ecs_progress(world, 0);
    test_uint(ecs_singleton_get(world, PickStatus)->captured, 0);
    test_int(((const Mut*)ecs_get_id(world, slider, mut))->releases, 1);
    ecs_os_free(box_command_run(world, s, "mouse_move [942, 360]", NULL));
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    const PickStatus *status = ecs_singleton_get(world, PickStatus);
    test_uint(status->target, other);
    test_bool(ecs_has(world, other, Hovered), true);
    test_bool(ecs_has(world, slider, Hovered), false);
    test_int(((const Mut*)ecs_get_id(world, other, mut))->enters, 1);
    ecs_os_free(box_command_run(world, s, "mouse_move [600, 360]", NULL));
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    ecs_os_free(box_command_run(world, s, "mouse_move [940, 360]", NULL));
    ecs_progress(world, 0);
    ecs_os_free(box_command_run(world, s, "mouse_button left true", NULL));
    ecs_progress(world, 0);
    test_uint(ecs_singleton_get(world, PickStatus)->captured, other);
    test_int(((const Mut*)ecs_get_id(world, other, mut))->presses, 1);
    test_int(((const Mut*)ecs_get_id(world, slider, mut))->presses, 1);
    int32_t drags = ((const Mut*)ecs_get_id(world, slider, mut))->drags;
    ecs_os_free(box_command_run(world, s, "mouse_move [600, 360]", NULL));
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_uint(ecs_singleton_get(world, PickStatus)->target, other);
    test_int(((const Mut*)ecs_get_id(world, slider, mut))->drags, drags);
    ecs_os_free(box_command_run(world, s, "mouse_button left false", NULL));
    ecs_progress(world, 0);

    ecs_fini(world);
}

void Picking_capture_cleared_when_deleted(void) {
    // ui/pointer_capture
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
        "using box.picking\n"
        "template Probe {\n"
        "  mut presses: i32 = 0\n"
        "  mut drags: i32 = 0\n"
        "  mut releases: i32 = 0\n"
        "  mut enters: i32 = 0\n"
        "  mut leaves: i32 = 0\n"
        "  mut dx: f32 = 0\n"
        "  async {\n"
        "    while true {\n"
        "      await on.press(this)\n"
        "      presses = presses + 1\n"
        "    }\n"
        "  }\n"
        "  async {\n"
        "    while true {\n"
        "      const e = await on.drag(this)\n"
        "      drags = drags + 1\n"
        "      dx = dx + e.delta_x\n"
        "    }\n"
        "  }\n"
        "  async {\n"
        "    while true {\n"
        "      await on.release(this)\n"
        "      releases = releases + 1\n"
        "    }\n"
        "  }\n"
        "  async {\n"
        "    while true {\n"
        "      await on.enter(this)\n"
        "      enters = enters + 1\n"
        "      await on.leave(this)\n"
        "      leaves = leaves + 1\n"
        "    }\n"
        "  }\n"
        "}\n"
        "hud {\n"
        "  Scene: {}\n"
        "  camera {\n"
        "    Position: {0, 0, 100}\n"
        "    Camera: {ortho: true, ortho_scale: 1}\n"
        "  }\n"
        "  slider {\n"
        "    Position: {0, 0, 0}\n"
        "    Rect: {200, 40}\n"
        "    Interactive\n"
        "    Probe: {}\n"
        "  }\n"
        "  other {\n"
        "    Position: {300, 0, 0}\n"
        "    Rect: {40, 40}\n"
        "    Interactive\n"
        "    Probe: {}\n"
        "  }\n"
        "}\n"
        "hud_view {\n"
        "  View: {camera: hud.camera}\n"
        "}\n"
        "" }) != 0);
    typedef struct { int32_t presses, drags, releases, enters, leaves; float dx; } Mut;
    ecs_entity_t mut = ecs_lookup(world, "Probe.mut");
    ecs_entity_t slider = ecs_lookup(world, "hud.slider");
    ecs_entity_t other = ecs_lookup(world, "hud.other");
    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    ecs_progress(world, 0);
    ecs_os_free(box_command_run(world, s, "mouse_move [600, 360]", NULL));
    ecs_progress(world, 0);
    ecs_os_free(box_command_run(world, s, "mouse_button left true", NULL));
    ecs_progress(world, 0);
    ecs_os_free(box_command_run(world, s, "mouse_move [650, 360]", NULL));
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_uint(ecs_singleton_get(world, PickStatus)->captured, slider);
    ecs_delete(world, slider);
    ecs_os_free(box_command_run(world, s, "mouse_move [700, 360]", NULL));
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    const PickStatus *status = ecs_singleton_get(world, PickStatus);
    test_uint(status->captured, 0);
    test_uint(status->pressed, 0);
    test_uint(status->target, 0);
    ecs_os_free(box_command_run(world, s, "mouse_move [942, 360]", NULL));
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_uint(ecs_singleton_get(world, PickStatus)->target, other);
    test_int(((const Mut*)ecs_get_id(world, other, mut))->drags, 0);
    ecs_os_free(box_command_run(world, s, "mouse_button left false", NULL));
    ecs_progress(world, 0);
    test_uint(ecs_singleton_get(world, PickStatus)->captured, 0);

    ecs_fini(world);
}

void Picking_focused_surface_views(void) {
    // input_fixes/multi_window_input
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_backend_t backend = box_render_null_backend(box_render_null_new());
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    test_assert(ecs_script(world, { .code =
        "using flecs.script\n"
        "using box.transform\n"
        "using box.geometry\n"
        "using box.camera\n"
        "using box.view\n"
        "using box.surface\n"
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
        "cam_a {\n"
        "  Position: {0, 0, 10}\n"
        "  Camera: {}\n"
        "}\n"
        "cam_b {\n"
        "  Position: {100, 0, 10}\n"
        "  Camera: {}\n"
        "}\n"
        "cube_a {\n"
        "  Position: {0, 0, 0}\n"
        "  box.geometry.Box: {2, 2, 2}\n"
        "  Interactive\n"
        "  Probe: {}\n"
        "}\n"
        "cube_b {\n"
        "  Position: {100, 0, 0}\n"
        "  box.geometry.Box: {2, 2, 2}\n"
        "  Interactive\n"
        "  Probe: {}\n"
        "}\n"
        "views_a {\n"
        "  view { View: {camera: cam_a} }\n"
        "}\n"
        "views_b {\n"
        "  view { View: {camera: cam_b} }\n"
        "}\n"
        "surface_a {\n"
        "  Surface: {width: 1280, height: 720, view_root: views_a}\n"
        "}\n"
        "surface_b {\n"
        "  Surface: {width: 1280, height: 720, view_root: views_b}\n"
        "}\n" }) != 0);

    typedef struct { int32_t clicks; } Mut;
    ecs_entity_t mut = ecs_lookup(world, "Probe.mut");
    ecs_entity_t cube_a = ecs_lookup(world, "cube_a");
    ecs_entity_t cube_b = ecs_lookup(world, "cube_b");
    ecs_entity_t surface_a = ecs_lookup(world, "surface_a");
    ecs_entity_t surface_b = ecs_lookup(world, "surface_b");
    ecs_progress(world, 0);

    box_input_platform_push(world, &(InputEvent){
        .kind = InputFocus, .code = 1, .surface = surface_b });
    ecs_progress(world, 0);
    test_uint(ecs_singleton_get(world, Input)->surface, surface_b);

    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    ecs_os_free(box_command_run(world, s, "mouse_click left [640, 360]", NULL));
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(((const Mut*)ecs_get_id(world, cube_b, mut))->clicks, 1);
    test_int(((const Mut*)ecs_get_id(world, cube_a, mut))->clicks, 0);

    box_input_platform_push(world, &(InputEvent){
        .kind = InputFocus, .code = 1, .surface = surface_a });
    ecs_progress(world, 0);
    ecs_os_free(box_command_run(world, s, "mouse_click left [640, 360]", NULL));
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(((const Mut*)ecs_get_id(world, cube_b, mut))->clicks, 1);
    test_int(((const Mut*)ecs_get_id(world, cube_a, mut))->clicks, 1);

    box_input_platform_push(world, &(InputEvent){
        .kind = InputMove, .value = { 640, 360 }, .surface = surface_b });
    box_input_platform_push(world, &(InputEvent){
        .kind = InputKeyDown, .key = KeyMouseLeft, .surface = surface_b });
    box_input_platform_push(world, &(InputEvent){
        .kind = InputKeyUp, .key = KeyMouseLeft, .surface = surface_b });
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(((const Mut*)ecs_get_id(world, cube_b, mut))->clicks, 1);
    test_int(((const Mut*)ecs_get_id(world, cube_a, mut))->clicks, 1);

    ecs_fini(world);
}

void Picking_focus_click_without_move(void) {
    // input_fixes/multi_window_input
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_backend_t backend = box_render_null_backend(box_render_null_new());
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    test_assert(ecs_script(world, { .code =
        "using flecs.script\n"
        "using box.transform\n"
        "using box.geometry\n"
        "using box.camera\n"
        "using box.view\n"
        "using box.surface\n"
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
        "cam_a {\n"
        "  Position: {0, 0, 10}\n"
        "  Camera: {}\n"
        "}\n"
        "cam_b {\n"
        "  Position: {100, 0, 10}\n"
        "  Camera: {}\n"
        "}\n"
        "cube_a {\n"
        "  Position: {0, 0, 0}\n"
        "  box.geometry.Box: {2, 2, 2}\n"
        "  Interactive\n"
        "  Probe: {}\n"
        "}\n"
        "cube_b {\n"
        "  Position: {100, 0, 0}\n"
        "  box.geometry.Box: {2, 2, 2}\n"
        "  Interactive\n"
        "  Probe: {}\n"
        "}\n"
        "views_a {\n"
        "  view { View: {camera: cam_a} }\n"
        "}\n"
        "views_b {\n"
        "  view { View: {camera: cam_b} }\n"
        "}\n"
        "surface_a {\n"
        "  Surface: {width: 1280, height: 720, view_root: views_a}\n"
        "}\n"
        "surface_b {\n"
        "  Surface: {width: 1280, height: 720, view_root: views_b}\n"
        "}\n" }) != 0);

    typedef struct { int32_t clicks; } Mut;
    ecs_entity_t mut = ecs_lookup(world, "Probe.mut");
    ecs_entity_t cube_a = ecs_lookup(world, "cube_a");
    ecs_entity_t cube_b = ecs_lookup(world, "cube_b");
    ecs_entity_t surface_a = ecs_lookup(world, "surface_a");
    ecs_entity_t surface_b = ecs_lookup(world, "surface_b");
    ecs_progress(world, 0);

    box_input_platform_push(world, &(InputEvent){
        .kind = InputFocus, .code = 1, .surface = surface_a });
    box_input_platform_push(world, &(InputEvent){
        .kind = InputMove, .value = { 100, 50 }, .surface = surface_a });
    ecs_progress(world, 0);

    box_input_platform_push(world, &(InputEvent){
        .kind = InputMove, .value = { 640, 360 }, .surface = surface_b });
    ecs_progress(world, 0);

    box_input_platform_push(world, &(InputEvent){
        .kind = InputFocus, .code = 1, .surface = surface_b });
    box_input_platform_push(world, &(InputEvent){
        .kind = InputKeyDown, .key = KeyMouseLeft, .surface = surface_b });
    box_input_platform_push(world, &(InputEvent){
        .kind = InputKeyUp, .key = KeyMouseLeft, .surface = surface_b });
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(((const Mut*)ecs_get_id(world, cube_b, mut))->clicks, 1);
    test_int(((const Mut*)ecs_get_id(world, cube_a, mut))->clicks, 0);

    ecs_fini(world);
}

void Picking_refocus_press_drag_zero_delta(void) {
    // input_fixes/refocus_drag
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_backend_t backend = box_render_null_backend(box_render_null_new());
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    test_assert(ecs_script(world, { .code =
        "using flecs.script\n"
        "using box.transform\n"
        "using box.geometry\n"
        "using box.camera\n"
        "using box.view\n"
        "using box.surface\n"
        "using box.picking\n"
        "template Probe {\n"
        "  mut drags: i32 = 0\n"
        "  mut dx: f32 = 0\n"
        "  mut dy: f32 = 0\n"
        "  async {\n"
        "    while true {\n"
        "      const e = await on.drag(this)\n"
        "      drags = drags + 1\n"
        "      dx = e.delta_x\n"
        "      dy = e.delta_y\n"
        "    }\n"
        "  }\n"
        "}\n"
        "camera {\n"
        "  Position: {0, 0, 10}\n"
        "  Camera: {}\n"
        "}\n"
        "ground {\n"
        "  Position: {0, 0, -5}\n"
        "  box.geometry.Box: {200, 200, 1}\n"
        "  Interactive\n"
        "  Probe: {}\n"
        "}\n"
        "views {\n"
        "  view { View: {camera: camera} }\n"
        "}\n"
        "surface {\n"
        "  Surface: {width: 1280, height: 720, view_root: views}\n"
        "}\n" }) != 0);

    typedef struct { int32_t drags; float dx, dy; } Mut;
    ecs_entity_t mut = ecs_lookup(world, "Probe.mut");
    ecs_entity_t ground = ecs_lookup(world, "ground");
    ecs_entity_t surface = ecs_lookup(world, "surface");
    ecs_progress(world, 0);

    /* The cursor is over one point of the ground */
    box_input_platform_push(world, &(InputEvent){
        .kind = InputFocus, .code = 1, .surface = surface });
    box_input_platform_push(world, &(InputEvent){
        .kind = InputMove, .value = { 200, 200 }, .surface = surface });
    ecs_progress(world, 0);
    test_int(((const Mut*)ecs_get_id(world, ground, mut))->drags, 0);

    /* The window loses the focus and the cursor moves elsewhere */
    box_input_platform_push(world, &(InputEvent){
        .kind = InputFocus, .code = 0, .surface = surface });
    ecs_progress(world, 0);
    box_input_platform_push(world, &(InputEvent){
        .kind = InputMove, .value = { 900, 500 }, .surface = surface });
    ecs_progress(world, 0);

    /* The window gains the focus as glfw reports it: the cursor position, then the focus */
    box_input_platform_push(world, &(InputEvent){
        .kind = InputMove, .value = { 640, 360 }, .surface = surface });
    box_input_platform_push(world, &(InputEvent){
        .kind = InputFocus, .code = 1, .surface = surface });
    ecs_progress(world, 0);

    /* The press that starts the drag has no delta */
    box_input_platform_push(world, &(InputEvent){
        .kind = InputKeyDown, .key = KeyMouseLeft, .surface = surface });
    ecs_progress(world, 0);
    const Mut *m = ecs_get_id(world, ground, mut);
    test_int(m->drags, 1);
    test_flt(m->dx, 0);
    test_flt(m->dy, 0);
    const Input *in = ecs_singleton_get(world, Input);
    test_flt(in->mouse.delta[0], 0);
    test_flt(in->mouse.delta[1], 0);

    /* The next moves give the distance the cursor moved */
    box_input_platform_push(world, &(InputEvent){
        .kind = InputMove, .value = { 650, 360 }, .surface = surface });
    ecs_progress(world, 0);
    m = ecs_get_id(world, ground, mut);
    test_int(m->drags, 2);
    test_flt(m->dx, 10);
    test_flt(m->dy, 0);
    in = ecs_singleton_get(world, Input);
    test_flt(in->mouse.delta[0], 10);
    test_flt(in->mouse.delta[1], 0);

    box_input_platform_push(world, &(InputEvent){
        .kind = InputMove, .value = { 650, 380 }, .surface = surface });
    ecs_progress(world, 0);
    m = ecs_get_id(world, ground, mut);
    test_int(m->drags, 3);
    test_flt(m->dx, 0);
    test_flt(m->dy, 20);
    in = ecs_singleton_get(world, Input);
    test_flt(in->mouse.delta[0], 0);
    test_flt(in->mouse.delta[1], 20);

    box_input_platform_push(world, &(InputEvent){
        .kind = InputKeyUp, .key = KeyMouseLeft, .surface = surface });
    ecs_progress(world, 0);

    ecs_fini(world);
}

void Picking_press_new_target_drag_zero_delta(void) {
    // input_fixes/refocus_drag
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_backend_t backend = box_render_null_backend(box_render_null_new());
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);
    App *app = ecs_singleton_get_mut(world, App);
    app->headless = true;
    app->unpaced = true;
    ecs_singleton_modified(world, App);

    test_assert(ecs_script(world, { .code =
        "using flecs.script\n"
        "using box.transform\n"
        "using box.geometry\n"
        "using box.camera\n"
        "using box.view\n"
        "using box.surface\n"
        "using box.picking\n"
        "template Probe {\n"
        "  mut drags: i32 = 0\n"
        "  mut dx: f32 = 0\n"
        "  mut dy: f32 = 0\n"
        "  async {\n"
        "    while true {\n"
        "      const e = await on.drag(this)\n"
        "      drags = drags + 1\n"
        "      dx = e.delta_x\n"
        "      dy = e.delta_y\n"
        "    }\n"
        "  }\n"
        "}\n"
        "camera {\n"
        "  Position: {0, 0, 10}\n"
        "  Camera: {}\n"
        "}\n"
        "ground {\n"
        "  Position: {0, 1000, -5}\n"
        "  box.geometry.Box: {200, 200, 1}\n"
        "  Interactive\n"
        "  Probe: {}\n"
        "}\n"
        "views {\n"
        "  view { View: {camera: camera} }\n"
        "}\n"
        "surface {\n"
        "  Surface: {width: 1280, height: 720, view_root: views}\n"
        "}\n" }) != 0);

    typedef struct { int32_t drags; float dx, dy; } Mut;
    ecs_entity_t mut = ecs_lookup(world, "Probe.mut");
    ecs_entity_t ground = ecs_lookup(world, "ground");
    ecs_entity_t surface = ecs_lookup(world, "surface");
    ecs_progress(world, 0);

    /* The cursor is over empty space, so the last event goes to the screen in window points */
    box_input_platform_push(world, &(InputEvent){
        .kind = InputFocus, .code = 1, .surface = surface });
    box_input_platform_push(world, &(InputEvent){
        .kind = InputMove, .value = { 640, 360 }, .surface = surface });
    ecs_progress(world, 0);
    test_int(((const Mut*)ecs_get_id(world, ground, mut))->drags, 0);

    /* The ground moves under the cursor after picking ran, so the press is the first event
     * that picks it */
    ecs_set(world, ground, Position, {0, 0, -5});
    ecs_progress(world, 0);
    box_input_platform_push(world, &(InputEvent){
        .kind = InputKeyDown, .key = KeyMouseLeft, .surface = surface });
    ecs_progress(world, 0);
    const Mut *m = ecs_get_id(world, ground, mut);
    test_int(m->drags, 1);
    test_flt(m->dx, 0);
    test_flt(m->dy, 0);

    box_input_platform_push(world, &(InputEvent){
        .kind = InputMove, .value = { 650, 360 }, .surface = surface });
    ecs_progress(world, 0);
    m = ecs_get_id(world, ground, mut);
    test_int(m->drags, 2);
    test_flt(m->dx, 10);
    test_flt(m->dy, 0);

    box_input_platform_push(world, &(InputEvent){
        .kind = InputKeyUp, .key = KeyMouseLeft, .surface = surface });
    ecs_progress(world, 0);

    ecs_fini(world);
}

void Picking_action_through_texture(void) {
    // ui/action_trigger
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_backend_t backend = box_render_null_backend(box_render_null_new());
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);

    test_assert(ecs_script(world, { .code =
        "using flecs.script\n"
        "using box.transform\n"
        "using box.geometry\n"
        "using box.material\n"
        "using box.camera\n"
        "using box.view\n"
        "using box.surface\n"
        "using box.picking\n"
        "using box.input\n"
        "actions {\n"
        "  play { Action: {} }\n"
        "}\n"
        "template Counter {\n"
        "  mut presses: i32 = 0\n"
        "  mut releases: i32 = 0\n"
        "  async {\n"
        "    while true {\n"
        "      await on.pressed(actions.play)\n"
        "      presses = presses + 1\n"
        "    }\n"
        "  }\n"
        "  async {\n"
        "    while true {\n"
        "      await on.released(actions.play)\n"
        "      releases = releases + 1\n"
        "    }\n"
        "  }\n"
        "}\n"
        "counter { Counter: {} }\n"
        "screen_texture {}\n"
        "screen_ui {\n"
        "  Scene: {}\n"
        "  camera {\n"
        "    Position: {0, 0, 100}\n"
        "    Camera: {ortho: true, ortho_scale: 1}\n"
        "  }\n"
        "  button {\n"
        "    Position: {-50, 0, 0}\n"
        "    Rect: {60, 60}\n"
        "    ActionTrigger: {action: actions.play}\n"
        "  }\n"
        "}\n"
        "screen_views {\n"
        "  view {\n"
        "    View: {camera: screen_ui.camera}\n"
        "  }\n"
        "}\n"
        "screen_surface {\n"
        "  Surface: {width: 200, height: 100, texture: screen_texture, view_root: screen_views}\n"
        "}\n"
        "camera {\n"
        "  Position: {0, 0, 10}\n"
        "  Camera: {}\n"
        "}\n"
        "main_view {\n"
        "  View: {camera: camera}\n"
        "}\n"
        "quad {\n"
        "  Position: {0, 0, 0}\n"
        "  Quad: {4, 2}\n"
        "  PbrTextures: {albedo: screen_texture}\n"
        "}\n" }) != 0);

    typedef struct { int32_t presses, releases; } Mut;
    ecs_entity_t mut = ecs_lookup(world, "Counter.mut");
    ecs_entity_t counter = ecs_lookup(world, "counter");
    ecs_entity_t button = ecs_lookup(world, "screen_ui.button");
    ecs_entity_t play = ecs_lookup(world, "actions.play");
    int32_t i, presses = 0;
    ecs_progress(world, 0);

    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    ecs_os_free(box_command_run(world, s, "mouse_click left [702, 360]", NULL));
    for (i = 0; i < 5; i ++) {
        ecs_progress(world, 0);
        presses += ecs_get(world, play, ActionState)->pressed;
    }

    test_int(presses, 0);
    test_uint(ecs_singleton_get(world, PickStatus)->hit, ecs_lookup(world, "quad"));

    ecs_os_free(box_command_run(world, s, "mouse_click left [584, 360]", NULL));
    for (i = 0; i < 5; i ++) {
        ecs_progress(world, 0);
        presses += ecs_get(world, play, ActionState)->pressed;
    }

    test_int(presses, 1);
    test_uint(ecs_singleton_get(world, PickStatus)->handler, button);
    const Mut *m = ecs_get_id(world, counter, mut);
    test_int(m->presses, 1);
    test_int(m->releases, 1);

    ecs_fini(world);
}

/** A viewport as an editor has it: a panel of 400 x 200 at the center of the window shows a
 * surface of 200 x 100 with a scene view under PointerIgnore and a gizmo view over it.
 *
 * A click on the cube of the scene goes to the panel, one on the handle at surface x 40..60 to
 * the handle, and box.picking.pick still finds the cube in the scene view. */
void Picking_pointer_ignore_view(void) {
    // ui/picking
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
        "using box.surface\n"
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
        "viewport_texture {}\n"
        "scene_camera {\n"
        "  Position: {0, 0, 10}\n"
        "  Camera: {}\n"
        "}\n"
        "cube {\n"
        "  Position: {0, 0, 0}\n"
        "  box.geometry.Box: {2, 2, 2}\n"
        "  Interactive\n"
        "  Probe: {}\n"
        "}\n"
        "gizmos {\n"
        "  Scene: {}\n"
        "  camera {\n"
        "    Position: {0, 0, 100}\n"
        "    Camera: {ortho: true, ortho_scale: 1}\n"
        "  }\n"
        "  handle {\n"
        "    Position: {-50, 0, 0}\n"
        "    Rect: {20, 20}\n"
        "    Interactive\n"
        "    Probe: {}\n"
        "  }\n"
        "}\n"
        "viewport_views {\n"
        "  scene_view {\n"
        "    View: {camera: scene_camera}\n"
        "    PointerIgnore\n"
        "  }\n"
        "  gizmo_view {\n"
        "    View: {camera: gizmos.camera, order: 10}\n"
        "  }\n"
        "}\n"
        "viewport_surface {\n"
        "  Surface: {width: 200, height: 100, texture: viewport_texture,\n"
        "    view_root: viewport_views}\n"
        "}\n"
        "hud {\n"
        "  Scene: {}\n"
        "  camera {\n"
        "    Position: {0, 0, 100}\n"
        "    Camera: {ortho: true, ortho_scale: 1}\n"
        "  }\n"
        "  panel {\n"
        "    Position: {0, 0, 0}\n"
        "    Rect: {400, 200}\n"
        "    Image: {texture: viewport_texture}\n"
        "    Interactive\n"
        "    Probe: {}\n"
        "  }\n"
        "}\n"
        "hud_view {\n"
        "  View: {camera: hud.camera}\n"
        "}\n" }) != 0);

    typedef struct { int32_t clicks; } Mut;
    ecs_entity_t mut = ecs_lookup(world, "Probe.mut");
    ecs_entity_t cube = ecs_lookup(world, "cube");
    ecs_entity_t handle = ecs_lookup(world, "gizmos.handle");
    ecs_entity_t panel = ecs_lookup(world, "hud.panel");
    test_assert(mut != 0);
    ecs_progress(world, 0);
    ecs_progress(world, 0);

    ecs_entity_t s = ecs_shell_session_init(world, NULL);
    ecs_os_free(box_command_run(world, s, "mouse_click left [640, 360]", NULL));
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(((const Mut*)ecs_get_id(world, cube, mut))->clicks, 0);
    test_int(((const Mut*)ecs_get_id(world, panel, mut))->clicks, 1);
    test_int(((const Mut*)ecs_get_id(world, handle, mut))->clicks, 0);
    test_uint(ecs_singleton_get(world, PickStatus)->target, panel);

    ecs_os_free(box_command_run(world, s, "mouse_click left [540, 360]", NULL));
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(((const Mut*)ecs_get_id(world, handle, mut))->clicks, 1);
    test_int(((const Mut*)ecs_get_id(world, panel, mut))->clicks, 1);
    test_int(((const Mut*)ecs_get_id(world, cube, mut))->clicks, 0);

    ecs_value_t v = {0};
    test_assert(ecs_expr_run(world,
        "box.picking.pick(viewport_views.scene_view, 100, 50)", &v, NULL) != NULL);
    test_assert(v.type == ecs_id(PickHit));
    test_uint(((const PickHit*)v.ptr)->entity, cube);
    ecs_ptr_free(world, v.type, v.ptr);

    ecs_remove(world, ecs_lookup(world, "viewport_views.scene_view"), PointerIgnore);
    ecs_os_free(box_command_run(world, s, "mouse_click left [640, 360]", NULL));
    ecs_progress(world, 0);
    ecs_progress(world, 0);
    test_int(((const Mut*)ecs_get_id(world, cube, mut))->clicks, 1);
    test_int(((const Mut*)ecs_get_id(world, panel, mut))->clicks, 1);

    ecs_fini(world);
}

void Picking_view_root_window_resized(void) {
    // ui/picking
    ecs_world_t *world = ecs_init();
    ECS_IMPORT(world, Box);
    box_render_backend_t backend = box_render_null_backend(box_render_null_new());
    backend.free = box_render_null_free;
    box_render_set_backend(world, &backend);

    test_assert(ecs_script(world, { .code =
        "using box.transform\n"
        "using box.geometry\n"
        "using box.camera\n"
        "using box.view\n"
        "using box.surface\n"
        "using box.picking\n"
        "scene_camera {\n"
        "  Position: {0, 0, 10}\n"
        "  Camera: {}\n"
        "}\n"
        "cube {\n"
        "  Position: {0, 0, 0}\n"
        "  box.geometry.Box: {2, 2, 2}\n"
        "  Interactive\n"
        "}\n"
        "game_views {\n"
        "  scene_view {\n"
        "    View: {camera: scene_camera}\n"
        "  }\n"
        "}\n"
        "window {\n"
        "  Surface: {width: 1280, height: 720, view_root: game_views}\n"
        "}\n" }) != 0);

    ecs_progress(world, 0);
    ecs_progress(world, 0);

    ecs_entity_t window = ecs_lookup(world, "window");
    ecs_entity_t cube = ecs_lookup(world, "cube");
    test_assert(window != 0);
    test_assert(cube != 0);
    ecs_set(world, window, SurfaceStatus, {
        .width = 640, .height = 360, .point_width = 640, .point_height = 360,
        .render_width = 640, .render_height = 360, .window = true });

    ecs_value_t v = {0};
    test_assert(ecs_expr_run(world,
        "box.picking.pick(game_views.scene_view, 320, 180)", &v, NULL) != NULL);
    test_assert(v.type == ecs_id(PickHit));
    test_uint(((const PickHit*)v.ptr)->entity, cube);
    ecs_ptr_free(world, v.type, v.ptr);

    v = (ecs_value_t){0};
    test_assert(ecs_expr_run(world,
        "box.picking.pick(game_views.scene_view, 630, 350)", &v, NULL) != NULL);
    test_assert(v.type == ecs_id(PickHit));
    test_uint(((const PickHit*)v.ptr)->entity, 0);
    ecs_ptr_free(world, v.type, v.ptr);

    ecs_fini(world);
}
