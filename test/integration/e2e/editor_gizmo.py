"""The transform gizmo of the editor over the shell endpoints: a ring turns the selection about
an axis of the world, or in local space about its own axis, by how far the pointer goes along
the ring on the screen, also past the center and on a ring seen edge on; a plane of the scale
tool scales along both its axes; the gizmo keeps its size on the screen with the lens of the
scene camera.

Every case runs in a fresh apps/boxrun process that opens the editor (--edit) on
test/assets/scenes/editor_gizmo.flecs (named from the repository root): a camera at (0, 3, 8)
with a fov of 80, a cube at the origin, a cube tilted by (0.3, 0.5, 0.2) at (3, 0, 0) and the
child arm of rig, which is turned by 0.7 about Y, at (-3, 0, 0).
"""
import math

from box_client import parse_value

APP = "apps/boxrun"
ARGS = ["--edit", "test/assets/scenes/editor_gizmo.flecs"]

GIZMO = "box.editor.vp_0.gizmos.gizmo"
SCENE_VIEW = "box.editor.vp_0.views.scene_view"


def value(out):
    v = parse_value(out)
    return list(v.values())[0] if isinstance(v, dict) and len(v) == 1 else v


def ev(app, expr):
    return value(app.exec('eval "%s"' % expr))


def get(app, entity, component):
    return value(app.exec("get %s %s" % (entity, component)))


def vec(v):
    return v["x"], v["y"], v["z"]


def to_window(app, p):
    """Where a point of the scene is in the window, in points."""
    s = ev(app, "box.picking.project(%s, {%.6f, %.6f, %.6f})" % ((SCENE_VIEW,) + tuple(p)))
    r = ev(app, "box.editor.state.rects[0]")
    app.check(s["valid"], "%s is not in front of the camera" % (p,))
    return s["x"] + r["x"], s["y"] + r["y"]


def basis(app, entity):
    """The columns of the world basis of an entity."""
    v = get(app, entity, "box.transform.WorldTransform")["basis"]["v"]
    return [tuple(v[0:3]), tuple(v[3:6]), tuple(v[6:9])]


def turn(v, axis, angle):
    """A vector turned about a unit axis, counterclockwise when the axis points at the viewer."""
    c, s = math.cos(angle), math.sin(angle)
    d = sum(a * b for a, b in zip(axis, v))
    x = (axis[1] * v[2] - axis[2] * v[1], axis[2] * v[0] - axis[0] * v[2],
         axis[0] * v[1] - axis[1] * v[0])
    return tuple(v[i] * c + x[i] * s + axis[i] * d * (1 - c) for i in range(3))


def near(a, b, tolerance=0.002):
    return all(abs(x - y) <= tolerance for x, y in zip(a, b))


def gizmo(app):
    """The center of the gizmo and its radius in the world."""
    return vec(get(app, GIZMO, "box.transform.Position")), \
        get(app, GIZMO, "box.transform.Scale")["x"]


def ring_point(app, u, v, degrees):
    """A point of the ring of the gizmo spanned by two unit vectors of the world."""
    o, r = gizmo(app)
    a = math.radians(degrees)
    return tuple(o[i] + (u[i] * math.cos(a) + v[i] * math.sin(a)) * r for i in range(3))


def select(app, entity, tool, space="world"):
    app.exec("edit.select %s" % entity)
    app.exec("edit.tool %s" % tool)
    if ev(app, "box.editor.state.space") != space:
        app.exec("edit.toggle_space")
    app.wait_for("get %s box.transform.Position" % GIZMO,
                 lambda out: near(vec(value(out)), vec(get(
                     app, entity, "box.transform.WorldTransform")["position"])),
                 what="the gizmo on %s" % entity)
    app.wait_input()


def press(app, point, axis):
    """Press the pointer on a handle at a point of the window."""
    x, y = round(point[0]), round(point[1])
    app.exec("mouse_move [%d, %d]" % (x, y))
    app.wait_input()
    app.exec("mouse_button left true")
    app.wait_input()
    app.check(ev(app, "box.editor.state.grab_axis") == axis,
              "the press at %s grabbed axis %s, not %d" %
              ((x, y), ev(app, "box.editor.state.grab_axis"), axis))
    return x, y


def sweep(app, start, end):
    app.exec("mouse_sweep [%d, %d] [%d, %d]" % (start[0], start[1], end[0], end[1]))
    app.wait_input()


def release(app):
    app.exec("mouse_button left false")
    app.wait_input()


def expected_angle(app, start, end):
    """The angle a ring turns by for a pointer that went from start to end."""
    t = ev(app, "box.editor.state.grab_tangent")
    radius = ev(app, "box.editor.state.grab_radius")
    return ((end[0] - start[0]) * t["x"] + (end[1] - start[1]) * t["y"]) / radius


def along(app, start, points):
    """The point some distance from start in the direction that turns the grabbed ring."""
    t = ev(app, "box.editor.state.grab_tangent")
    return round(start[0] + t["x"] * points), round(start[1] + t["y"] * points)


def undo_count(app):
    return ev(app, "box.editor.state.undo.count()")


def test_viewport_starts_at_scene_camera(app):
    p = vec(get(app, "box.editor.vp_0.camera", "box.transform.Position"))
    app.check(near(p, (0, 3, 8), 0.01), "the viewport camera starts at %s" % (p,))


def test_gizmo_keeps_size_with_scene_lens(app):
    select(app, "tilted", "rotate")
    o, r = gizmo(app)
    right = ev(app, "box.editor.cam_right(box.editor.view_cam(0))")
    edge = tuple(o[i] + vec(right)[i] * r for i in range(3))
    a = to_window(app, o)
    b = to_window(app, edge)
    points = math.hypot(b[0] - a[0], b[1] - a[1])
    expect = ev(app, "box.editor.gizmo_points(0)")
    app.check(abs(points - expect) < expect * 0.02,
              "the ring is %.1f points wide on the screen, not %.1f" % (points, expect))


def test_ring_highlights_under_pointer(app):
    select(app, "tilted", "rotate")
    tube = GIZMO + ".y.ring"
    rest = get(app, tube, "box.geometry.Torus")["tube"]
    s = 1 / math.sqrt(2)
    x, y = to_window(app, ring_point(app, (s, 0, s), (s, 0, -s), 0))
    app.exec("mouse_move [%d, %d]" % (round(x), round(y)))
    app.wait_for("get %s box.geometry.Torus" % tube, lambda out: value(out)["tube"] > rest,
                 what="a thicker ring under the pointer")
    app.exec("mouse_move [%d, %d]" % (round(x), round(y) + 120))
    app.wait_for("get %s box.geometry.Torus" % tube, lambda out: value(out)["tube"] == rest,
                 what="the ring back when the pointer left")


def test_ring_turns_about_world_axis(app):
    select(app, "tilted", "rotate")
    before = basis(app, "tilted")
    steps = undo_count(app)
    s = 1 / math.sqrt(2)
    start = press(app, to_window(app, ring_point(app, (s, 0, s), (s, 0, -s), 0)), 1)
    end = along(app, start, 50)
    sweep(app, start, end)
    angle = expected_angle(app, start, end)
    app.check(abs(angle) > 0.4, "a drag of 50 points turned the ring by %.3f" % angle)
    release(app)
    after = basis(app, "tilted")
    for k in range(3):
        app.check(near(after[k], turn(before[k], (0, 1, 0), angle)),
                  "axis %d of tilted is %s, not %s turned about Y by %.3f" %
                  (k, after[k], before[k], angle))
    app.check(undo_count(app) == steps + 1, "the turn is not one step of the undo history")
    app.exec("edit.undo")
    app.wait_input()
    r = vec(get(app, "tilted", "box.transform.Rotation"))
    app.check(near(r, (0.3, 0.5, 0.2), 0.001), "undo left the rotation at %s" % (r,))


def test_ring_turns_past_center_without_jump(app):
    select(app, "tilted", "rotate")
    o, _ = gizmo(app)
    s = 1 / math.sqrt(2)
    start = press(app, to_window(app, ring_point(app, (s, 0, s), (s, 0, -s), 0)), 1)
    c = to_window(app, o)
    previous = None
    for k in range(1, 7):
        point = (round(start[0] + (c[0] - start[0]) * k / 3),
                 round(start[1] + (c[1] - start[1]) * k / 3))
        sweep(app, start if previous is None else previous[0], point)
        total = ev(app, "box.editor.state.grab_total")
        expect = expected_angle(app, start, point)
        app.check(abs(total - expect) < 0.01,
                  "at %s the ring turned by %.3f, not %.3f" % (point, total, expect))
        previous = (point, total)
    release(app)


def test_edge_on_ring_turns(app):
    select(app, "cube", "rotate")
    app.exec("edit.view_mode 0 front")
    app.wait_for('eval "box.editor.state.cams[0].mode"', '"front"', what="the front view")
    app.wait_input()
    o, r = gizmo(app)
    before = basis(app, "cube")
    c = to_window(app, o)
    end_point = to_window(app, (o[0] + r, o[1], o[2]))
    start = press(app, (c[0] + (end_point[0] - c[0]) * 0.5, c[1]), 1)
    t = ev(app, "box.editor.state.grab_tangent")
    app.check(abs(t["x"]) > 0.99, "the edge on ring turns along %s on the screen" % t)
    end = (start[0] + 40, start[1])
    sweep(app, start, end)
    angle = expected_angle(app, start, end)
    release(app)
    app.check(abs(angle) > 0.3, "a drag of 40 points turned the ring by %.3f" % angle)
    after = basis(app, "cube")
    for k in range(3):
        app.check(near(after[k], turn(before[k], (0, 1, 0), angle)),
                  "axis %d of the cube is %s after a turn of %.3f about Y" % (k, after[k], angle))


def test_ring_turns_child_about_world_axis(app):
    select(app, "rig.arm", "rotate")
    before = basis(app, "rig.arm")
    s = 1 / math.sqrt(2)
    start = press(app, to_window(app, ring_point(app, (0, s, s), (0, s, -s), 0)), 0)
    end = along(app, start, 40)
    sweep(app, start, end)
    angle = expected_angle(app, start, end)
    release(app)
    after = basis(app, "rig.arm")
    for k in range(3):
        app.check(near(after[k], turn(before[k], (1, 0, 0), angle)),
                  "axis %d of the arm is %s, not %s turned about the X of the world by %.3f" %
                  (k, after[k], before[k], angle))


def test_local_ring_turns_about_own_axis(app):
    select(app, "rig.arm", "rotate", "local")
    before = basis(app, "rig.arm")
    turned = vec(get(app, GIZMO, "box.transform.Rotation"))
    app.check(near(turned, (0, 0.7, 0), 0.001), "the local gizmo is turned by %s" % (turned,))
    s = 1 / math.sqrt(2)
    y = before[1]
    z = before[2]
    u = tuple((y[i] + z[i]) * s for i in range(3))
    v = tuple((y[i] - z[i]) * s for i in range(3))
    start = press(app, to_window(app, ring_point(app, u, v, 0)), 0)
    end = along(app, start, 40)
    sweep(app, start, end)
    angle = expected_angle(app, start, end)
    release(app)
    after = basis(app, "rig.arm")
    for k in range(3):
        app.check(near(after[k], turn(before[k], before[0], angle)),
                  "axis %d of the arm is %s, not %s turned about its own X by %.3f" %
                  (k, after[k], before[k], angle))


def test_press_without_drag_changes_nothing(app):
    select(app, "tilted", "rotate")
    steps = undo_count(app)
    s = 1 / math.sqrt(2)
    press(app, to_window(app, ring_point(app, (s, 0, s), (s, 0, -s), 0)), 1)
    release(app)
    r = vec(get(app, "tilted", "box.transform.Rotation"))
    app.check(near(r, (0.3, 0.5, 0.2), 0.0001), "a click on the ring left %s" % (r,))
    app.check(undo_count(app) == steps, "a click on the ring added a step to the undo history")


def test_snapped_turn_takes_steps(app):
    select(app, "cube", "rotate")
    app.exec("edit.toggle_snap")
    s = 1 / math.sqrt(2)
    start = press(app, to_window(app, ring_point(app, (s, 0, s), (s, 0, -s), 0)), 1)
    end = along(app, start, 40)
    sweep(app, start, end)
    release(app)
    r = vec(get(app, "cube", "box.transform.Rotation"))
    step = math.radians(15)
    app.check(abs(r[1]) > 0 and abs(r[1] / step - round(r[1] / step)) < 0.001,
              "the snapped turn is %s, not a multiple of 15 degrees about Y" % (r,))
    app.check(abs(r[0]) < 0.0001 and abs(r[2]) < 0.0001, "the snapped turn is %s" % (r,))


def test_scale_plane_scales_both_axes(app):
    select(app, "cube", "scale")
    o, r = gizmo(app)
    steps = undo_count(app)
    start = press(app, to_window(app, (o[0] + 0.3 * r, o[1] + 0.3 * r, o[2])), 6)
    sweep(app, start, (start[0] + 30, start[1] - 30))
    release(app)
    s = vec(get(app, "cube", "box.transform.Scale"))
    app.check(s[0] > 1.2 and abs(s[0] - s[1]) < 0.0001 and s[2] == 1,
              "the xy plane scaled the cube to %s" % (s,))
    app.check(undo_count(app) == steps + 1, "the scale is not one step of the undo history")


def test_scale_takes_axes_of_entity(app):
    select(app, "tilted", "scale")
    turned = vec(get(app, GIZMO, "box.transform.Rotation"))
    app.check(near(turned, (0.3, 0.5, 0.2), 0.001),
              "the scale gizmo of tilted is turned by %s" % (turned,))
    o, r = gizmo(app)
    x = basis(app, "tilted")[0]
    start = press(app, to_window(app, tuple(o[i] + x[i] * 0.95 * r for i in range(3))), 0)
    a = to_window(app, o)
    end = (round(start[0] + (start[0] - a[0]) * 0.5), round(start[1] + (start[1] - a[1]) * 0.5))
    sweep(app, start, end)
    release(app)
    s = vec(get(app, "tilted", "box.transform.Scale"))
    app.check(s[0] > 1.2 and s[1] == 1 and s[2] == 1,
              "the X arrow scaled tilted to %s" % (s,))


def test_rings_follow_pointer(app):
    select(app, "cube", "rotate")
    o, r = gizmo(app)
    s = 1 / math.sqrt(2)
    rings = [(0, (1, 0, 0), (0, s, s)), (1, (0, 1, 0), (s, 0, s)), (2, (0, 0, 1), (s, s, 0))]
    for axis, normal, at in rings:
        point = tuple(o[i] + at[i] * r for i in range(3))
        start = press(app, to_window(app, point), axis)
        end = along(app, start, 40)
        sweep(app, start, end)
        angle = expected_angle(app, start, end)
        release(app)
        app.check(angle > 0.3, "a drag along ring %d turned it by %.3f" % (axis, angle))
        moved = turn(tuple(at[i] * r for i in range(3)), normal, angle)
        before = to_window(app, point)
        after = to_window(app, tuple(o[i] + moved[i] for i in range(3)))
        drag = (end[0] - start[0], end[1] - start[1])
        app.check((after[0] - before[0]) * drag[0] + (after[1] - before[1]) * drag[1] > 0,
                  "the point of ring %d went from %s to %s for a drag of %s" %
                  (axis, before, after, drag))
        b = basis(app, "cube")
        for k in range(3):
            expect = turn(tuple(1 if i == k else 0 for i in range(3)), normal, angle)
            app.check(near(b[k], expect), "axis %d of the cube is %s after ring %d turned by %.3f" %
                      (k, b[k], axis, angle))
        app.exec("edit.undo")
        app.wait_input()
