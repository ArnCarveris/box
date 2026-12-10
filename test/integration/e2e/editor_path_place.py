"""Path placement in the editor over the shell endpoints: a Path Placement created from its
kind, a point of the path moved by command and by dragging its handle in the viewport, which the
placed instances follow and undo takes back, an override set on a placed instance written into
the statement of its PathPlace, and the place of a placed instance refused. Points are inserted
by dragging the handle at the middle of an edge and by command, and removed by Delete over their
handle and by command, a point on the transform gizmo is grabbed before the gizmo, a Path2D is
edited in XZ, and the points of a footprint prop of a template instance are dragged.

Every case runs in a fresh apps/boxrun process that opens the editor (--edit) on
test/assets/scenes/editor_path_place.flecs (named from the repository root): fence places a Post
every 2 meters along a path from (0, 0, 2) through (4, 0, 2) to (8, 0, 2), hedge along a Path2D
from (0, -1) to (6, -1) in XZ, and house is a Plot with a footprint of four corners at
(4, 0, -4), seen from above.
"""
from box_client import Failure, parse_value

APP = "apps/boxrun"
ARGS = ["--edit", "test/assets/scenes/editor_path_place.flecs"]

SCENE_VIEW = "box.editor.vp_0.views.scene_view"
HANDLE = "box.editor.vp_0.points.path_points.point_%d"
INSERT = "box.editor.vp_0.points.path_points.insert_%d"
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


def drag(app, start, end):
    app.exec("mouse_move [%d, %d]" % start)
    app.wait_input()
    app.exec("mouse_button left true")
    app.wait_input()
    app.exec("mouse_sweep [%d, %d] [%d, %d]" % (start + end))
    app.wait_input()
    app.exec("mouse_button left false")
    app.wait_input()


def points(app, entity):
    return ev(app, "box.geometry.path_points(%s)" % entity)


def test_point_on_gizmo_is_grabbed(app):
    app.exec("edit.path_move fence 0 0.3 0 0")
    app.exec("edit.select fence")
    app.wait_for('eval "box.std.reflect.alive(%s)"' % (HANDLE % 0), "true",
                 what="the handle of point 0")
    app.wait_input()
    start = to_window(app, (0.3, 0, 0))
    app.exec("mouse_move [%d, %d]" % start)
    app.wait_input()
    app.exec("mouse_button left true")
    app.wait_input()
    app.check(ev(app, "box.editor.state.path_point") == 0 and
              ev(app, "box.editor.state.grab_axis") == -1,
              "the press grabbed point %s, axis %s" % (ev(app, "box.editor.state.path_point"),
                                                      ev(app, "box.editor.state.grab_axis")))
    app.exec("mouse_button left false")
    app.wait_input()


def test_insert_point_by_handle(app):
    app.exec("edit.select fence")
    app.wait_for('eval "box.std.reflect.alive(%s)"' % (INSERT % 1), "true",
                 what="the insert handle of point 1")
    app.wait_input()
    undo = ev(app, "box.editor.state.undo.count()")
    drag(app, to_window(app, (2, 0, 2)), to_window(app, (2, 0, 0)))
    app.check(ev(app, "box.editor.state.undo.count()") == undo + 1,
              "the insert made %d steps" % (ev(app, "box.editor.state.undo.count()") - undo))
    app.check(points(app, "fence") == 4, "fence has %d points" % points(app, "fence"))
    p = ev(app, "box.geometry.path_point(fence, box.geometry.path_anchor(fence, 1))")
    app.check(near((p["x"], p["y"], p["z"]), (2, 0, 0), 0.1), "point 1 is at %s" % p)
    app.exec("edit.undo")
    app.check(points(app, "fence") == 3, "undo left %d points" % points(app, "fence"))


def test_insert_remove_by_command(app):
    before = value(app.exec(CODE))
    app.exec("edit.path_insert fence 2")
    app.check(points(app, "fence") == 4, "fence has %d points" % points(app, "fence"))
    app.exec("edit.path_remove fence 0")
    app.check(points(app, "fence") == 3, "fence has %d points" % points(app, "fence"))
    p = ev(app, "box.geometry.path_point(fence, 0)")
    app.check(near((p["x"], p["y"], p["z"]), (4, 0, 2)), "the path starts at %s" % p)
    app.exec("edit.undo")
    app.exec("edit.undo")
    app.check(value(app.exec(CODE)) == before, "undo left %s" % value(app.exec(CODE)))


def test_delete_hovered_point(app):
    app.exec("edit.select fence")
    app.wait_for('eval "box.std.reflect.alive(%s)"' % (HANDLE % 1), "true",
                 what="the handle of point 1")
    app.wait_input()
    app.exec("mouse_move [%d, %d]" % to_window(app, (4, 0, 2)))
    app.wait_input()
    app.wait_for('eval "box.editor.state.path_hover"', "1", what="the hover of point 1")
    app.exec("key_press Delete")
    app.wait_input()
    app.check(points(app, "fence") == 2, "fence has %d points" % points(app, "fence"))
    app.check(ev(app, "box.std.reflect.alive(fence)"), "the delete removed fence")
    app.exec("edit.undo")
    app.check(points(app, "fence") == 3, "undo left %d points" % points(app, "fence"))


def test_path2d_in_xz(app):
    placed(app, "hedge.item_3", (6, 0, -1))
    app.exec("edit.path_move hedge 1 6 0 -3")
    code = value(app.exec(CODE))
    app.check("{6, -3}" in code, "the script has no moved point: %s" % code)
    placed(app, "hedge.item_0", (0, 0, -1))
    app.exec("edit.select hedge")
    app.wait_for('eval "box.std.reflect.alive(%s)"' % (HANDLE % 1), "true",
                 what="the handle of hedge point 1")
    h = value(app.exec("get %s box.transform.Position" % (HANDLE % 1)))
    app.check(near((h["x"], h["y"], h["z"]), (6, 0, -3)), "the handle is at %s" % h)


def test_drag_footprint_point(app):
    app.exec("edit.select house")
    app.wait_for('eval "box.std.reflect.alive(%s)"' % (HANDLE % 2), "true",
                 what="the handle of corner 2")
    app.wait_input()
    before = value(app.exec(CODE))
    undo = ev(app, "box.editor.state.undo.count()")
    drag(app, to_window(app, (5, 0, -5)), to_window(app, (6, 0, -6)))
    app.check(ev(app, "box.editor.state.undo.count()") == undo + 1, "the drag made no step")
    code = value(app.exec(CODE))
    app.check("Plot house(footprint: [{-1, 1}, {1, 1}, {1.9" in code,
              "the footprint has no moved point: %s" % code)
    app.wait_for("get house.corner_2 box.transform.Position",
                 lambda out: near((value(out)["x"], value(out)["z"]), (2, -2), 0.1),
                 what="corner 2 at (2, -2)")
    app.exec("edit.points_insert house Plot footprint 4")
    app.wait_for("get house.corner_4 box.transform.Position",
                 lambda out: near((value(out)["x"], value(out)["z"]), (-1, 0)),
                 what="the inserted corner")
    app.exec("edit.undo")
    app.exec("edit.undo")
    app.check(value(app.exec(CODE)) == before, "undo left %s" % value(app.exec(CODE)))
