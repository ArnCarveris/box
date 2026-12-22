import json
from pathlib import Path
from tempfile import TemporaryDirectory

from box_client import Failure, parse_value

APP = "apps/boxrun"
ARGS = ["--edit", "test/assets/scenes/editor_reactive.flecs"]

SCREEN = "box.editor.ui.screen"
INSPECTOR = SCREEN + ".body.right.dock.body.inspector"
POSITION_X = INSPECTOR + ".list.transform.body.position.part_0.number"
SCRIPT_STATUS = SCREEN + ".body.right.dock.body.code.footer.status"


def value(out):
    v = parse_value(out)
    return next(iter(v.values())) if isinstance(v, dict) and len(v) == 1 else v


def move(app, x):
    app.exec("set mover box.transform.Position {x: %d}" % x)


def test_inspector_follows_set_and_system_modified(app):
    app.exec("edit.select mover")
    field = "get %s box.toolkit.NumberField.value" % POSITION_X
    app.wait_for("query box.toolkit.NumberField", lambda out: POSITION_X in out)
    app.wait_for(field, '"1"', what="the initial X field")
    move(app, 7)
    app.wait_for(field, '"7"', what="the X field after set")
    app.exec("set mover box.controllers.CameraController {velocity: {10, 0, 0}, deceleration: 0}")
    app.exec("edit.play")
    app.wait_for(field, lambda out: float(value(out)) > 7, what="the X field after the controller moves")


def test_script_panel_follows_failed_apply(app):
    app.exec("edit.edit_script mover")
    app.wait_for("query box.toolkit.Label", lambda out: SCRIPT_STATUS + ".message_ok" in out)
    app.wait_for("get %s.message_ok box.text.Text.value" % SCRIPT_STATUS, '"No errors"')
    try:
        app.exec('edit.script_apply "mover { MissingComponent }"')
    except Failure as exc:
        app.check("MissingComponent" in str(exc.output), "the apply command failed unexpectedly")
    else:
        app.fail("the invalid script applied successfully")
    app.wait_for("query box.toolkit.Label", lambda out: SCRIPT_STATUS + '.message"' in out
                 and "MissingComponent" in out, what="the apply error in the panel")


def test_console_follows_log(app):
    app.exec("edit.panel_show console")
    app.exec("edit.console_level error")
    rows = "query box.editor.LogRow"
    app.wait_for(rows, lambda out: not parse_value(out), what="the empty console")
    code = 'async { flecs.script.core.error("reactive log marker") }'
    app.exec("script_write ReactiveLog " + json.dumps(code))
    app.wait_for(rows, lambda out: "error: reactive log marker" in out,
                 what="the new error in the console")
    app.expect("logs error", json.dumps(
        "error: reactive log marker\n"
        "error: 1: error in script function 'flecs.script.core.error'\n"
        + code + "\n        ^"))
    app.quit()


def test_gizmo_and_selection_box_follow_move(app):
    app.exec("edit.select mover")
    app.exec("edit.tool move")
    for widget in ("gizmo", "box_0"):
        app.wait_for("get box.editor.vp_0.gizmos.%s box.transform.Position.x" % widget, "1")

    move(app, 7)
    for widget in ("gizmo", "box_0"):
        app.wait_for("get box.editor.vp_0.gizmos.%s box.transform.Position.x" % widget, "7")


def test_selection_outline(app):
    outline = "get box.editor.vp_0.views.scene_view box.view.Outline"
    outlined = "query box.view.Outline"
    app.exec("edit.select mover")
    app.wait_for(outline, lambda out: value(out)["entities"] == ["mover"] and
                 value(out)["active"] == "mover", what="the outline of the selected mover")
    app.wait_for("get box.editor.vp_0.gizmos.box_0 box.transform.Position.x", "1")
    app.check("box_0.x_0" not in app.exec("query box.geometry.Box"),
              "the selection box of the mover draws edges")
    app.exec("edit.play")
    app.wait_for(outlined, lambda out: "scene_view" not in out, what="no outline while playing")
    app.exec("edit.play")
    app.wait_for(outlined, lambda out: "scene_view" in out, what="the outline after stopping")
    app.exec("edit.deselect")
    app.wait_for(outline, lambda out: value(out)["entities"] == [],
                 what="the outline without a selection")


def test_viewport_rect_follows_dock_resize(app):
    rect = 'eval "box.editor.state.rects[0]"'
    before = value(app.wait_for(rect, lambda out: value(out)["x"] > 0))
    app.exec("edit.resize left 60")
    after = value(app.wait_for(rect, lambda out: value(out)["w"] == before["w"] - 60))
    app.check(after["x"] == before["x"] + 60, "the viewport's left edge did not move")
    app.wait_for("get box.editor.vp_0.surface box.surface.Surface.width",
                 lambda out: value(out) == after["w"], what="the resized viewport surface")


def test_number_field_focuses_its_input(app):
    app.exec("edit.select mover")
    app.wait_for("query box.toolkit.NumberField", lambda out: POSITION_X in out)
    pos = value(app.exec("get %s box.transform.WorldTransform.position" % POSITION_X))
    point = value(app.exec('eval "box.picking.project(box.editor.ui.view, {%g, %g, 0})"' %
                           (pos["x"], pos["y"])))
    app.exec("mouse_click left [%d, %d]" % (round(point["x"]), round(point["y"])))
    app.wait_input()
    focus = "box.ui.FocusStatus[box.ui.FocusStatus].focused"
    app.wait_for("eval " + json.dumps(f'{focus} != 0 ? {focus}.path() : ""'),
                 json.dumps(POSITION_X + ".input"), what="the focused number input")


def test_asset_scan_updates_the_open_folder(app):
    with TemporaryDirectory() as folder:
        app.exec("edit.asset_root " + json.dumps(folder))
        tiles = "query box.editor.AssetTile"
        app.wait_for(tiles, "[]")
        asset = Path(folder) / "new_asset.flecs"
        asset.write_text("asset {}")
        app.exec("edit.asset_scan")
        app.wait_for(tiles, lambda out: asset.name in out, what="the new asset tile")
        asset.unlink()
        app.exec("edit.asset_scan")
        app.wait_for(tiles, "[]", what="the tile removed after rescanning")


def test_asset_ghost_follows_pointer(app):
    app.exec("edit.asset_drag Sample template")
    path = SCREEN + ".asset_ghost"
    app.wait_for("query box.layout.Float", lambda out: path in out)
    element = "get %s box.layout.Float" % path
    app.exec("mouse_move [120, 100]")
    app.wait_for(element, lambda out: value(out)["x"] == 134 and value(out)["y"] == -112)
    app.exec("mouse_move [200, 180]")
    app.wait_for(element, lambda out: value(out)["x"] == 214 and value(out)["y"] == -192)
    app.exec("edit.asset_drag_end")
    app.wait_for("query box.layout.Float", lambda out: path not in out)


def test_console_scroll_follows_growing_output(app):
    app.exec("edit.panel_show console")
    app.exec("edit.console_view output")
    app.exec("edit.console_clear")
    code = 'eval "1"'
    for _ in range(12):
        app.exec("edit.console_run " + json.dumps(code))

    content = "get %s.body.center.bottom.dock.body.console.list box.layout.Content" % SCREEN
    before = value(app.wait_for(content, lambda out:
                                value(out)["max_y"] > 0 and value(out)["y"] == value(out)["max_y"],
                                what="the end of the console output"))
    app.exec("edit.console_run " + json.dumps(code))
    app.wait_for(content, lambda out: value(out)["y"] > before["y"] and
                 value(out)["y"] == value(out)["max_y"], what="the end of the new output")


def test_failed_scene_open_pauses_game(app):
    with TemporaryDirectory() as folder:
        scene = Path(folder) / "broken.flecs"
        scene.write_text("}")
        app.exec("edit.play")
        app.exec("edit.open_scene " + json.dumps(str(scene)))
        app.wait_for('eval "box.editor.state.status"', json.dumps("Failed to open " + str(scene)))
        app.expect('eval "box.types.GameClock[box.types.GameClock].paused"', "true")
        app.expect('eval "box.editor.state.playing"', "false")
        errors = value(app.exec("logs error"))
        app.check("failed to load script" in errors and scene.name in errors,
                  "the failed load did not report the scene")
        app.quit()
