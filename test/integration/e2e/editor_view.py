"""The viewports of the editor over the shell endpoints: framing the selection puts it in the
middle of the viewport and fills most of it, for a flat ground as for a tall pole, with the lens
of the scene camera and in an orthographic view; a click on an element of the scene that handles
clicks selects it while the game is paused, and reaches the element while the game plays.

Every case runs in a fresh apps/boxrun process that opens the editor (--edit) on
test/assets/scenes/editor_view.flecs (named from the repository root): a camera with a fov of
40 over a 20 by 20 ground, a unit cube on it at the origin, a pole 6 high at (4, 3, 0) and a
unit button at (-3, 0.5, 0) that counts its clicks.
"""
import math

from box_client import Failure, parse_value

APP = "apps/boxrun"
ARGS = ["--edit", "test/assets/scenes/editor_view.flecs"]

SCENE_VIEW = "box.editor.vp_0.views.scene_view"


def value(out):
    v = parse_value(out)
    return list(v.values())[0] if isinstance(v, dict) and len(v) == 1 else v


def ev(app, expr):
    return value(app.exec('eval "%s"' % expr))


def to_window(app, p):
    """Where a point of the scene is in the window, in points."""
    s = ev(app, "box.picking.project(%s, {%.6f, %.6f, %.6f})" % ((SCENE_VIEW,) + tuple(p)))
    r = ev(app, "box.editor.state.rects[0]")
    app.check(s["valid"], "%s is not in front of the camera" % (p,))
    return int(round(s["x"] + r["x"])), int(round(s["y"] + r["y"]))


def click_button(app):
    app.exec("mouse_click left [%d, %d]" % to_window(app, (-3, 0.5, 0)))
    app.wait_input()


def button_clicks(app):
    return value(app.exec("get button Clicks.mut.count"))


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


def test_frame_fits_the_region_of_a_scatter(app):
    app.exec('edit.create 0 field "box.world.Scatter: {extent: [100, 160]}\\n'
             'box.transform.Position: {200, 0, -40}"')
    app.exec("edit.select field")
    app.exec("edit.frame")
    app.wait_for('eval "box.editor.state.cams[0].pivot"', lambda out: abs(value(out)["x"] - 250) < 1,
                 what="the pivot at the middle of the region")
    pivot = ev(app, "box.editor.state.cams[0].pivot")
    app.check(abs(pivot["z"] - 40) < 1, "the pivot is %s, not at the middle of the region" % pivot)
    distance = ev(app, "box.editor.state.cams[0].distance")
    app.check(distance > 100, "the camera is %.1f from a region of 100 by 160" % distance)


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


def test_click_on_element_of_scene_selects_it(app):
    click_button(app)
    app.wait_for('eval "box.editor.state.active == button"', lambda out: value(out) is True,
                 what="the button selected")
    app.wait_frames(3)
    app.check(button_clicks(app) == 0, "the button handled the click of the editor")


def test_click_on_element_of_scene_reaches_it_while_playing(app):
    app.exec("edit.play")
    app.wait_for('eval "box.editor.state.playing"', lambda out: value(out) is True,
                 what="the game playing")
    click_button(app)
    app.wait_for("get button Clicks.mut.count", lambda out: value(out) == 1,
                 what="the click on the button")
    app.check(value(app.exec('eval "box.editor.state.active == 0"')) is True,
              "the click on the button selected it")
    app.exec("edit.play")
    app.wait_for('eval "box.editor.state.playing"', lambda out: value(out) is False,
                 what="the game stopped")
    app.wait_for("get button Clicks.mut.count", lambda out: value(out) == 0,
                 what="Stop putting back the clicks of the button")
    click_button(app)
    app.wait_for('eval "box.editor.state.active == button"', lambda out: value(out) is True,
                 what="the button selected after stopping")
    app.check(button_clicks(app) == 0, "the button handled a click after Stop")


def test_cam_look_aims_the_camera_from_the_eye_at_the_target(app):
    eye, target = (10.0, 5.0, 10.0), (0.0, 1.0, -2.0)
    app.exec("edit.cam_look 0 %g %g %g %g %g %g" % (eye + target))
    c = ev(app, "box.editor.state.cams[0]")
    d = [t - e for t, e in zip(target, eye)]
    flat = math.hypot(d[0], d[2])
    near = lambda a, b: abs(a - b) < 1e-3
    app.check(c["mode"] == "perspective", "the camera is a %s view" % c["mode"])
    app.check(near(c["yaw"], math.atan2(-d[0], -d[2])), "the yaw is %s" % c["yaw"])
    app.check(near(c["pitch"], math.atan2(d[1], flat)), "the pitch is %s" % c["pitch"])
    app.check(near(c["distance"], math.sqrt(sum(x * x for x in d))), "the distance is %s" %
              c["distance"])
    app.check(all(near(c["pivot"][k], target[i]) for i, k in enumerate("xyz")),
              "the pivot is %s" % c["pivot"])
    got = ev(app, "box.editor.cam_position(box.editor.state.cams[0])")
    app.check(all(near(got[k], eye[i]) for i, k in enumerate("xyz")), "the eye is %s" % got)

    app.exec("edit.cam_look 0 0 5 0 0 0 0")
    c = ev(app, "box.editor.state.cams[0]")
    app.check(near(c["pitch"], -(math.pi / 2 - 0.05)), "the pitch looking down is %s" % c["pitch"])
    app.check(near(c["yaw"], math.atan2(-d[0], -d[2])), "looking down changed the yaw")

    try:
        app.exec("edit.cam_look 0 1 2 3 1 2 3")
        app.fail("edit.cam_look with the eye at the target did not fail")
    except Failure as e:
        app.check("same position" in (e.output or ""), "it failed with %s" % e.output)
