import json
import os
import shutil
import tempfile

from box_client import Failure, parse_value

APP = "apps/boxrun"
SCENE = "test/assets/scenes/editor_terrain.flecs"
ARGS = ["--edit", SCENE]

REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(
    __file__)))))

SCENE_VIEW = "box.editor.vp_0.views.scene_view"
UNDO = 'eval "box.editor.state.undo.count()"'
CODE = 'eval "box.editor.script_code(box.editor.state.scene)"'
TOOL = 'eval "box.editor.state.tool"'
ACTIVE = 'eval "box.editor.state.active != 0 ? box.editor.state.active.path() : \\"\\""'
STONE = "test/assets/tiles/stone.flecs"

BARE = """using box.surface
using box.transform
using box.geometry

window {
  Surface: {width: 1280, height: 720, vsync: true}
}

ground {
  Position: {0, -0.5, 0}
  Box: {60, 1, 60}
}
"""


def value(out):
    v = parse_value(out)
    return next(iter(v.values())) if isinstance(v, dict) and len(v) == 1 else v


def code(app):
    return value(app.exec(CODE))


def steps(app):
    return value(app.exec(UNDO))


def run(app, cmd):
    out = app.exec(cmd)
    app.wait_input()
    return out


def tiles(app, e="field"):
    text = value(app.exec('eval "%s[box.terrain.TileTerrain].tiles"' % e))
    return [line.strip() for line in text.split("\n") if line.strip()]


def kinds(app, e="field"):
    count = value(app.exec('eval "box.command.commands.edit.tile_kind_count(%s)"' % e))
    return [value(app.exec('eval "box.command.commands.edit.tile_symbol(%s, %d)"' % (e, i)))
            for i in range(count)]


def screen(app, x, z, e="field"):
    """The point of the window where the viewport shows the middle of a tile."""
    p = value(app.exec('eval "box.terrain.tile_point(%s, %g, %g)"' % (e, x + 0.5, z + 0.5)))
    s = value(app.exec('eval "box.picking.project(%s, {%.6f, %.6f, %.6f})"' %
                       (SCENE_VIEW, p["x"], p["y"], p["z"])))
    r = value(app.exec('eval "box.editor.state.rects[0]"'))
    app.check(s["valid"], "tile %d, %d is not in front of the camera" % (x, z))
    return round(s["x"] + r["x"]), round(s["y"] + r["y"])


def stroke(app, start, end):
    a, b = screen(app, *start), screen(app, *end)
    app.exec("mouse_drag left [%d, %d] [%d, %d] 12" % (a[0], a[1], b[0], b[1]))
    app.wait_input()


def project(app, text=None):
    out = os.path.join(REPO, "test", "integration", "out")
    os.makedirs(out, exist_ok=True)
    folder = os.path.relpath(tempfile.mkdtemp(prefix="editor_terrain_", dir=out), REPO)
    if text is None:
        shutil.copy(os.path.join(REPO, SCENE), os.path.join(REPO, folder, "scene.flecs"))
    else:
        with open(os.path.join(REPO, folder, "scene.flecs"), "w") as f:
            f.write(text)
    open_scene(app, folder + "/scene.flecs")
    return folder


def open_scene(app, path):
    app.exec("edit.open_scene %s" % path)
    app.wait_for('eval "box.editor.state.scene_file"', json.dumps(path), what="the open %s" % path)
    app.wait_for('eval "box.editor.state.scene != 0"', "true", what="the loaded scene")


def expect_failure(app, cmd, message):
    try:
        out = app.exec(cmd)
    except Failure as e:
        app.check(message in (e.output or ""), "%s failed without saying '%s': %s" %
                  (cmd, message, e.output))
        return
    app.fail("%s did not fail, it returned %s" % (cmd, out), cmd, out)


def test_create_menu_has_tile_terrain(app):
    items = parse_value(app.exec('eval "box.editor.submenu_items(\\"create\\")"'))
    labels = [i["label"] for i in items]
    app.check("Terrain" in labels, "the Create menu has no Terrain: %s" % labels)
    items = parse_value(app.exec('eval "box.editor.submenu_items(\\"create.terrain\\")"'))
    commands = [i["command"] for i in items]
    app.check(commands == ["edit.create_kind tile_terrain"],
              "Create > Terrain runs %s" % commands)


def test_create_sets_up_scene(app):
    folder = project(app, BARE)
    try:
        before = code(app)
        start = steps(app)
        run(app, "edit.create_kind tile_terrain")
        app.wait_for(UNDO, str(start + 1), what="one undo step for the terrain")
        app.wait_for(ACTIVE, '"terrain"', what="the selected terrain")
        text = code(app)
        for part in ("grass {", "dirt_path {", "cobble {", "box.texture.Graph:",
                     "MeshShader: {surfaces: true}", "MeshShader: {texture_blend: true}",
                     "box.terrain.TileTerrain: {",
                     'kinds: [{".", grass}, {":", dirt_path}, {"#", cobble}]', "tiles: `"):
            app.check(part in text, "the script has no %s: %s" % (part, text))
        rows = tiles(app, "terrain")
        app.check(len(rows) == 32 and all(r == "." * 32 for r in rows),
                  "the new terrain is not 32 by 32 grass: %s" % rows)
        albedo = value(app.exec("get grass box.material.PbrTextures.albedo"))
        app.check(albedo == "grass.grass_albedo", "the grass kind has albedo %s" % albedo)

        run(app, "edit.create_kind tile_terrain")
        app.wait_for(UNDO, str(start + 2), what="one undo step for the second terrain")
        again = code(app)
        app.check("grass_2" not in again and "shaders_2" not in again,
                  "the second terrain declared its kinds or shaders again: %s" % again)
        app.check("terrain_2 {" in again, "the second terrain is missing: %s" % again)

        run(app, "edit.undo")
        run(app, "edit.undo")
        app.wait_for(CODE, json.dumps(before), what="the scene without the terrains")
    finally:
        shutil.rmtree(os.path.join(REPO, folder), ignore_errors=True)


def test_create_keeps_texture_blend_shader(app):
    folder = project(app)
    try:
        before = code(app)
        run(app, "edit.create_kind tile_terrain")
        app.wait_for(ACTIVE, '"terrain"', what="the selected terrain")
        text = code(app)
        app.check(text.count("MeshShader") == before.count("MeshShader"),
                  "a scene with a texture_blend shader got another shader: %s" % text)
    finally:
        shutil.rmtree(os.path.join(REPO, folder), ignore_errors=True)


def test_paint_stroke_is_one_step(app):
    run(app, "edit.select field")
    run(app, 'edit.paint field "#"')
    app.wait_for(TOOL, '"paint"', what="the paint tool")
    before = steps(app)
    stroke(app, (1, 2), (6, 2))
    app.wait_for(UNDO, str(before + 1), what="one undo step for the stroke")
    rows = tiles(app)
    app.check(rows[2] == ".######.", "the stroke painted %s" % rows)
    app.check(all(r == "........" for i, r in enumerate(rows) if i != 2),
              "the stroke painted outside its row: %s" % rows)
    app.check("      .######." in code(app), "the script does not keep the grid layout: %s" %
              code(app))
    app.check(value(app.exec(ACTIVE)) == "field", "the stroke changed the selection")

    run(app, "edit.paint_size 2")
    a = screen(app, 2, 4)
    run(app, "mouse_click left [%d, %d]" % a)
    app.wait_for(UNDO, str(before + 2), what="one undo step for the brush")
    rows = tiles(app)
    app.check(rows[4] == "..##...." and rows[5] == "..##....",
              "a brush of 2 painted %s" % rows)

    run(app, "edit.undo")
    run(app, "edit.undo")
    app.wait_for('eval "%s"' % 'field[box.terrain.TileTerrain].tiles.contains(\\"#\\")', "false",
                 what="the undone strokes")


def test_hover_previews_brush(app):
    run(app, "edit.select field")
    run(app, 'edit.paint field "#"')
    run(app, "edit.paint_size 3")
    app.exec("mouse_move [%d, %d]" % screen(app, 4, 3))
    app.wait_input()
    brush = "box.editor.vp_0.gizmos.brush.footprint"
    shown = 'eval "box.editor.lookup(\\"vp_0.gizmos.brush.footprint\\") != 0"'
    app.wait_for(shown, "true", what="the brush footprint")
    size = value(app.exec("get %s box.geometry.Box" % brush))
    app.check(abs(size["x"] - 3) < 1e-3 and abs(size["z"] - 3) < 1e-3,
              "the footprint of a brush of 3 is %s" % size)
    at = value(app.exec("get %s box.transform.Position" % brush))
    app.check(abs(at["x"] - 0.5) < 1e-3 and abs(at["z"] - 0.5) < 1e-3,
              "the footprint is at %s" % at)

    r = value(app.exec('eval "box.editor.state.rects[0]"'))
    app.exec("mouse_move [%d, %d]" % (r["x"] + r["w"] + 40, r["y"] + 40))
    app.wait_input()
    app.wait_for(shown, "false", what="no footprint outside the viewport")


def test_escape_and_tools_leave_painting(app):
    run(app, "edit.select field")
    run(app, "edit.tool rotate")
    run(app, 'edit.paint field "#"')
    app.wait_for(TOOL, '"paint"', what="the paint tool")
    run(app, "edit.escape")
    app.wait_for(TOOL, '"rotate"', what="the tool from before painting")
    app.check(value(app.exec('eval "box.editor.state.paint_path"')) == "",
              "escape left the terrain painting")
    app.check(value(app.exec(ACTIVE)) == "field", "escape deselected while painting")

    run(app, 'edit.paint field "."')
    run(app, "edit.tool scale")
    app.wait_for(TOOL, '"scale"', what="the scale tool")
    app.check(value(app.exec('eval "box.editor.state.paint_path"')) == "",
              "another tool left the terrain painting")

    run(app, 'edit.paint field "."')
    run(app, "edit.select crate")
    app.wait_for(TOOL, '"scale"', what="the tool after selecting another entity")
    expect_failure(app, 'edit.paint field "x"', "has no kind x")
    expect_failure(app, 'edit.paint crate "#"', "has no TileTerrain")


def test_click_selects_terrain(app):
    run(app, "edit.deselect")
    run(app, "mouse_click left [%d, %d]" % screen(app, 5, 4))
    app.wait_for(ACTIVE, '"field"', what="the picked terrain")
    app.wait_for('eval "box.editor.lookup(\\"vp_0.gizmos.gizmo.x\\") != 0"', "true",
                 what="the move gizmo of the terrain")
    grid = value(app.exec("get %s box.view.View.debug.grid.enabled" % SCENE_VIEW))
    app.check(grid is True, "the viewport shows no grid over the terrain: %s" % grid)


def test_resize_grid(app):
    before = steps(app)
    run(app, "edit.terrain_resize field 10 4")
    app.wait_for(UNDO, str(before + 1), what="one undo step for the resize")
    rows = tiles(app)
    app.check(rows == ["." * 10] * 4, "the resized grid is %s" % rows)
    app.check(value(app.exec('eval "box.terrain.columns(field)"')) == 10, "not 10 columns")
    expect_failure(app, "edit.terrain_resize field 0 4", "1 to 1024")
    run(app, "edit.undo")
    app.wait_for('eval "box.terrain.rows(field)"', "6", what="the undone resize")


def test_edit_kinds(app):
    run(app, "edit.select field")
    labels = parse_value(app.exec(
        'eval "box.editor.tile_kind_menu(\\"field\\").map((i) -> { i.label })"'))
    for label in ("grass", "dirt_path", "cobble", "New Kind"):
        app.check(label in labels, "the kind menu has no %s: %s" % (label, labels))

    before = steps(app)
    run(app, "edit.terrain_kind_add field %s" % json.dumps(STONE))
    app.wait_for(UNDO, str(before + 1), what="one undo step for the added kind")
    app.check(kinds(app) == [".", "#", ":"], "the kinds are %s" % kinds(app))
    app.check("stone {" in code(app), "the stone kind is not in the script: %s" % code(app))

    run(app, 'edit.terrain_kind_symbol field 2 "s"')
    app.wait_for(UNDO, str(before + 2), what="one undo step for the symbol")
    app.check(kinds(app) == [".", "#", "s"], "the kinds are %s" % kinds(app))
    expect_failure(app, 'edit.terrain_kind_symbol field 2 "#"', "symbol of another kind")
    expect_failure(app, 'edit.terrain_kind_symbol field 2 " "', "one character")

    run(app, 'edit.paint field "#"')
    run(app, "mouse_click left [%d, %d]" % screen(app, 3, 1))
    app.wait_for(UNDO, str(before + 3), what="the painted road")
    run(app, "edit.escape")
    run(app, 'edit.terrain_kind_symbol field 1 "="')
    app.wait_for(UNDO, str(before + 4), what="one undo step for the road symbol")
    rows = tiles(app)
    app.check(rows[1] == "...=....", "the road tile was not renamed: %s" % rows)
    app.check(kinds(app) == [".", "=", "s"], "the kinds are %s" % kinds(app))

    run(app, "edit.terrain_kind_remove field 1")
    app.wait_for(UNDO, str(before + 5), what="one undo step for the removed kind")
    app.check(kinds(app) == [".", "s"], "the kinds are %s" % kinds(app))
    app.check(tiles(app)[1] == "........", "the removed kind left tiles: %s" % tiles(app))
    run(app, "edit.undo")
    app.wait_for('eval "box.command.commands.edit.tile_kind_count(field)"', "3",
                 what="the kind back")
    app.check(tiles(app)[1] == "...=....", "undo did not bring back the tiles")

    run(app, 'edit.texture_assign_image stone albedo "test/assets/textures/tiles_base.png"')
    app.wait_for('eval "box.std.reflect.get(stone, box.material.PbrTextures, \\"albedo\\")"',
                 lambda out: value(out) != "stone.stone_albedo", what="the new stone albedo")

    run(app, "edit.terrain_kind_new field")
    app.wait_for('eval "box.command.commands.edit.tile_kind_count(field)"', "4",
                 what="the new kind")
    app.check("tiles {" in code(app), "the new kind is not in the script: %s" % code(app))


def test_inspector_section(app):
    run(app, "edit.select field")

    def section(out):
        rows = parse_value(out) or []
        return rows[0]["entity"] if rows else None

    s = section(app.wait_for("query box.editor.TileTerrainSection", section,
                             what="the Tile Terrain section"))
    rows = parse_value(app.exec("query box.editor.TileKindRows")) or []
    app.check(len(rows) == 2, "the section shows %d kinds" % len(rows))
    button = "%s.body.kind_1.head.paint" % s
    p = value(app.exec("get %s box.transform.WorldTransform.position" % button))
    xy = value(app.exec('eval "box.picking.project(box.editor.ui.view, {%g, %g, 0})"' %
                        (p["x"], p["y"])))
    run(app, "mouse_click left [%d, %d]" % (round(xy["x"]), round(xy["y"])))
    app.wait_for(TOOL, '"paint"', what="painting from the section")
    app.check(value(app.exec('eval "box.editor.state.paint_kind"')) == "#",
              "the section paints %s" % value(app.exec('eval "box.editor.state.paint_kind"')))


def test_paint_saves_and_loads(app):
    folder = project(app)
    try:
        run(app, "edit.select field")
        run(app, 'edit.paint field "#"')
        stroke(app, (2, 0), (2, 5))
        app.wait_for('eval "field[box.terrain.TileTerrain].tiles.contains(\\"#\\")"', "true",
                     what="the painted road")
        run(app, "edit.escape")
        before = tiles(app)
        run(app, "edit.save")
        with open(os.path.join(REPO, folder, "scene.flecs")) as f:
            saved = f.read()
        app.check("      ..#.....\n" in saved, "the saved grid lost its layout: %s" % saved)

        run(app, "edit.select crate")
        open_scene(app, folder + "/scene.flecs")
        app.check(tiles(app) == before, "the loaded grid is %s" % tiles(app))
        app.check(code(app).strip() == saved.strip(),
                  "the loaded scene is not the saved one: %s" % code(app))
    finally:
        shutil.rmtree(os.path.join(REPO, folder), ignore_errors=True)


def test_paint_heightfield(app):
    with open(os.path.join(REPO, "test/assets/scenes/editor_terrain_hills.flecs")) as f:
        folder = project(app, f.read())
    try:
        app.wait_for('eval "box.terrain.resident(hills, -4, -3) && '
                     'box.terrain.resident(hills, 4, 3)"', "true", what="the heights of the hills")
        low = value(app.exec('eval "box.terrain.tile_point(hills, 1.5, 2.5).y"'))
        high = value(app.exec('eval "box.terrain.tile_point(hills, 6.5, 2.5).y"'))
        app.check(abs(high - low) > 0.05 or abs(low) > 0.05,
                  "the hills are flat under the stroke: %s %s" % (low, high))
        run(app, "edit.select hills")
        run(app, 'edit.paint hills "#"')
        run(app, "edit.paint_size 1")
        app.wait_for(TOOL, '"paint"', what="the paint tool")
        before = steps(app)
        cells = [(1, 2), (6, 1), (4, 4)]
        for i, (x, z) in enumerate(cells):
            app.exec("mouse_click left [%d, %d]" % screen(app, x, z, "hills"))
            app.wait_input()
            app.wait_for(UNDO, str(before + i + 1), what="an undo step for tile %d, %d" % (x, z))
        rows = tiles(app, "hills")
        expect = [["."] * 8 for _ in range(6)]
        for x, z in cells:
            expect[z][x] = "#"
        app.check(rows == ["".join(r) for r in expect],
                  "the clicks on the hills painted %s" % rows)

        app.exec("mouse_move [%d, %d]" % screen(app, 4, 4, "hills"))
        app.wait_input()
        shown = 'eval "box.editor.lookup(\\"vp_0.gizmos.brush.edge_x_0_0\\") != 0"'
        app.wait_for(shown, "true", what="the brush outline on the hills")
        edge = value(app.exec("get box.editor.vp_0.gizmos.brush.edge_x_0_0 "
                              "box.transform.Position"))
        ground = value(app.exec('eval "box.terrain.tile_point(hills, 4.5, 4)"'))
        app.check(abs(edge["x"] - ground["x"]) < 1e-3 and abs(edge["y"] - ground["y"]) < 0.25,
                  "the brush outline is at %s, the ground at %s" % (edge, ground))

        run(app, "edit.save")
        with open(os.path.join(REPO, folder, "scene.flecs")) as f:
            saved = f.read()
        app.check("      .#......\n" in saved, "the saved grid of the hills is %s" % saved)
        for _ in cells:
            run(app, "edit.undo")
        app.wait_for('eval "hills[box.terrain.TileTerrain].tiles.contains(\\"#\\")"', "false",
                     what="the undone clicks on the hills")
    finally:
        shutil.rmtree(os.path.join(REPO, folder), ignore_errors=True)


def test_add_kind_twice_says_so(app):
    run(app, "edit.terrain_kind_add field %s" % json.dumps(STONE))
    before = steps(app)
    script = code(app)
    expect_failure(app, "edit.terrain_kind_add field %s" % json.dumps(STONE), "already a kind")
    app.check(kinds(app) == [".", "#", ":"], "the kinds are %s" % kinds(app))
    app.check(steps(app) == before, "the failed add is a step of the undo history")
    app.check(code(app) == script, "the failed add changed the script: %s" % code(app))
