"""The viewports of the editor over the shell endpoints: framing the selection puts it in the
middle of the viewport and fills most of it, for a flat ground as for a tall pole, with the lens
of the scene camera and in an orthographic view.

Every case runs in a fresh apps/boxrun process that opens the editor (--edit) on
test/assets/scenes/editor_view.flecs (named from the repository root): a camera with a fov of
40 over a 20 by 20 ground, a unit cube on it at the origin and a pole 6 high at (4, 3, 0).
"""
from box_client import parse_value

APP = "apps/boxrun"
ARGS = ["--edit", "test/assets/scenes/editor_view.flecs"]

SCENE_VIEW = "box.editor.vp_0.views.scene_view"


def value(out):
    v = parse_value(out)
    return list(v.values())[0] if isinstance(v, dict) and len(v) == 1 else v


def ev(app, expr):
    return value(app.exec('eval "%s"' % expr))


def corners(app, entities):
    lo = [float("inf")] * 3
    hi = [float("-inf")] * 3
    for e in entities:
        b = ev(app, "box.spatial.bounds(%s)" % e)
        app.check(b["valid"], "%s has no bounds" % e)
        for i, k in enumerate("xyz"):
            lo[i] = min(lo[i], b["min"][k])
            hi[i] = max(hi[i], b["max"][k])
    return [(hi[0] if c & 1 else lo[0], hi[1] if c & 2 else lo[1], hi[2] if c & 4 else lo[2])
            for c in range(8)], tuple((lo[i] + hi[i]) / 2 for i in range(3))


def frame(app, entities):
    """Frame entities and return how far the box around them reaches to the edges of the
    viewport: 1 for a corner on an edge."""
    app.exec("edit.select_list [%s]" % ", ".join(entities))
    app.exec("edit.frame")
    points, center = corners(app, entities)
    app.wait_for('eval "box.editor.state.cams[0].pivot"', lambda out: all(
        abs(value(out)[k] - center[i]) < 0.001 for i, k in enumerate("xyz")),
        what="the pivot at the center of %s" % entities)
    app.wait_input()
    r = ev(app, "box.editor.state.rects[0]")
    reach = 0
    for p in points:
        s = ev(app, "box.picking.project(%s, {%.6f, %.6f, %.6f})" % ((SCENE_VIEW,) + p))
        app.check(s["valid"], "a corner of %s is behind the camera" % entities)
        dx = abs(s["x"] - r["w"] / 2) / (r["w"] / 2)
        dy = abs(s["y"] - r["h"] / 2) / (r["h"] / 2)
        app.check(dx <= 1 and dy <= 1, "a corner of %s is outside the viewport at %s" %
                  (entities, (s["x"], s["y"])))
        reach = max(reach, dx, dy)
    return reach


def check_reach(app, entities):
    reach = frame(app, entities)
    app.check(0.75 <= reach <= 0.9, "framed %s reaches %.2f of the viewport" % (entities, reach))


def test_frame_cube(app):
    check_reach(app, ["cube"])


def test_frame_flat_ground(app):
    check_reach(app, ["ground"])


def test_frame_tall_pole(app):
    check_reach(app, ["pole"])


def test_frame_selection_of_two(app):
    check_reach(app, ["cube", "pole"])


def test_frame_in_top_view(app):
    app.exec("edit.view_mode 0 top")
    app.wait_for('eval "box.editor.state.cams[0].mode"', '"top"', what="the top view")
    check_reach(app, ["ground"])
    check_reach(app, ["cube"])
