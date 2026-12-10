"""Path placement in the editor over the shell endpoints: a Path Placement created from its
kind, a point of the path moved by command and by dragging its handle in the viewport, which the
placed instances follow and undo takes back, an override set on a placed instance written into
the statement of its PathPlace, and the place of a placed instance refused.

Every case runs in a fresh apps/boxrun process that opens the editor (--edit) on
test/assets/scenes/editor_path_place.flecs (named from the repository root): fence places a Post
every 2 meters along a path from (0, 0, 2) through (4, 0, 2) to (8, 0, 2), seen from above.
"""
from box_client import Failure, parse_value

APP = "apps/boxrun"
ARGS = ["--edit", "test/assets/scenes/editor_path_place.flecs"]

SCENE_VIEW = "box.editor.vp_0.views.scene_view"
HANDLE = "box.editor.vp_0.gizmos.path_points.point_%d"
CODE = 'eval "box.editor.script_code(box.editor.state.scene)"'


def value(out):
    v = parse_value(out)
    return list(v.values())[0] if isinstance(v, dict) and len(v) == 1 else v


def ev(app, expr):
    return value(app.exec('eval "%s"' % expr))


def position(app, entity):
    p = value(app.exec("get %s box.transform.Position" % entity))
    return p["x"], p["y"], p["z"]


def near(a, b, tolerance=0.01):
    return all(abs(x - y) <= tolerance for x, y in zip(a, b))


def placed(app, entity, expected):
    app.wait_for("get %s box.transform.Position" % entity,
                 lambda out: near((value(out)["x"], value(out)["y"], value(out)["z"]), expected),
                 what="%s at %s" % (entity, expected))


def to_window(app, p):
    s = ev(app, "box.picking.project(%s, {%.6f, %.6f, %.6f})" % ((SCENE_VIEW,) + tuple(p)))
    r = ev(app, "box.editor.state.rects[0]")
    app.check(s["valid"], "%s is not in front of the camera" % (p,))
    return round(s["x"] + r["x"]), round(s["y"] + r["y"])


def test_create_path_place(app):
    undo = ev(app, "box.editor.state.undo.count()")
    app.exec("edit.create_kind path_place")
    app.check(ev(app, "box.editor.state.undo.count()") == undo + 1, "create made no step")
    code = value(app.exec(CODE))
    app.check("path_place {" in code and "PathPlace: {spacing: 2}" in code and "Path3D:" in code,
              "the scene has no path placement: %s" % code)
    app.check(ev(app, "box.editor.state.active.has(box.world.PathPlace)"),
              "the path placement is not selected")
    app.exec("edit.undo")
    app.check("path_place {" not in value(app.exec(CODE)), "undo left the path placement")


def test_move_point_by_command(app):
    placed(app, "fence.item_3", (6, 0, 2))
    before = value(app.exec(CODE))
    app.exec("edit.path_move fence 2 8 0 6")
    code = value(app.exec(CODE))
    app.check(code != before and "{8, 0, 2}" not in code.replace("x: ", "").replace(
        "y: ", "").replace("z: ", ""), "the script has no moved point: %s" % code)
    placed(app, "fence.item_3", (5.414, 0, 3.414))
    app.exec("edit.undo")
    app.check(value(app.exec(CODE)) == before, "undo left %s" % value(app.exec(CODE)))
    placed(app, "fence.item_3", (6, 0, 2))


def test_drag_point_handle(app):
    app.exec("edit.select fence")
    app.wait_for('eval "box.std.reflect.alive(%s)"' % (HANDLE % 1), "true",
                 what="the handle of point 1")
    app.wait_input()
    undo = ev(app, "box.editor.state.undo.count()")
    start = to_window(app, (4, 0, 2))
    end = to_window(app, (4, 0, 4))
    app.exec("mouse_move [%d, %d]" % start)
    app.wait_input()
    app.exec("mouse_button left true")
    app.wait_input()
    app.check(ev(app, "box.editor.state.path_point") == 1,
              "the press grabbed point %s, axis %s, status '%s', handle at %s, pointer at %s" % (
                  ev(app, "box.editor.state.path_point"), ev(app, "box.editor.state.grab_axis"),
                  ev(app, "box.editor.state.status"),
                  value(app.exec("get %s box.transform.Position" % (HANDLE % 1))), start))
    app.exec("mouse_sweep [%d, %d] [%d, %d]" % (start + end))
    app.wait_input()
    app.exec("mouse_button left false")
    app.wait_input()
    app.check(ev(app, "box.editor.state.undo.count()") == undo + 1, "the drag made no step")
    p = ev(app, "box.geometry.path_point(fence, box.geometry.path_anchor(fence, 1))")
    app.check(near((p["x"], p["y"], p["z"]), (4, 0, 4), 0.1), "point 1 is at %s" % p)
    placed(app, "fence.item_0", (0, 0, 2))
    app.check(not near(position(app, "fence.item_1"), (2, 0, 2)), "item_1 did not follow")
    app.exec("edit.undo")
    placed(app, "fence.item_1", (2, 0, 2))


def test_override_placed_instance(app):
    placed(app, "fence.item_1", (2, 0, 2))
    app.exec("edit.set fence.item_1 box.material.Rgb r 10")
    code = value(app.exec(CODE))
    app.check("item_1 {" in code and "Rgb:" in code, "the override is not in the script: %s" %
              code)
    app.exec("edit.path_move fence 2 8 0 4")
    placed(app, "fence.item_4", (7.578, 0, 3.789))
    color = value(app.exec("get fence.item_1 box.material.Rgb"))
    app.check(color["r"] == 10, "item_1 lost its override: %s" % color)
    try:
        out = app.exec("edit.set fence.item_1 box.transform.Position x 5")
    except Failure as e:
        app.check("placed by the PathPlace of fence" in (e.output or ""),
                  "the move of item_1 failed without saying why: %s" % e.output)
        return
    app.fail("the place of item_1 was set: %s" % out)
