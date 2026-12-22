"""Flying the camera of a viewport with the keys of the editor over the shell endpoints: while
nothing is selected W and S fly ahead along the ground, A and D to the side and only Q and E down
and up in the world, faster with Shift, and the arrow keys turn the camera on the spot like those
of the camera controller of the engine (Left and Right yaw, Up and Down pitch, which stops short
of straight up or down, and Shift slows the yaw), with or without a widget of the editor focused.
The pivot moves with the camera, an orthographic view zooms instead of flying along its view and
the arrows fly it instead of turning, the viewport under the pointer flies, and the undo history
keeps nothing of it. With a selection the keys run their commands, and a focused text field takes
them.

Every case runs in a fresh apps/boxrun process that opens the editor (--edit) on
test/assets/scenes/editor_view.flecs (named from the repository root).
"""
import math

from box_client import parse_value

APP = "apps/boxrun"
ARGS = ["--edit", "test/assets/scenes/editor_view.flecs"]

DT = 1 / 60
SPEED = 0.8
EASE = 12
FAST = 4
REST = 0.01
TURN = 1.5
TURN_ACCEL = 5
TURN_DECEL = 15
TURN_SLOW = 0.33
PITCH_MAX = math.pi / 2 - 0.05

VIEWPORT = "box.editor.ui.screen.body.center.views.v0"
SEARCH = "box.editor.ui.screen.body.left.dock.body.hierarchy.bar.search.input"
FOCUSED = 'eval "box.ui.FocusStatus[box.ui.FocusStatus].focused"'


def value(out):
    v = parse_value(out)
    return next(iter(v.values())) if isinstance(v, dict) and len(v) == 1 else v


def ev(app, expr):
    return value(app.exec('eval "%s"' % expr))


def cam(app, i=0):
    return ev(app, "box.editor.state.cams[%d]" % i)


def vec(p):
    return [p["x"], p["y"], p["z"]]


def forward(c):
    return [-math.sin(c["yaw"]), 0, -math.cos(c["yaw"])]


def right(c):
    return [math.cos(c["yaw"]), 0, -math.sin(c["yaw"])]


def sub(a, b):
    return [a[k] - b[k] for k in range(3)]


def length(a):
    return math.sqrt(sum(x * x for x in a))


def flown(frames, distance, fast=False):
    """How far holding a key for a number of frames flies, coming to rest after it."""
    speed = max(distance, 1) * SPEED
    target = speed * (FAST if fast else 1)
    ease = 1 - math.exp(-DT * EASE)
    v = total = 0
    for _ in range(frames):
        v += (target - v) * ease
        total += v * DT
    while True:
        v -= v * ease
        if v < speed * REST:
            return total, speed
        total += v * DT


def turned(frames, slow=False):
    """How far holding an arrow key for a number of frames turns the camera in radians, coming to
    rest after it."""
    target = TURN * (TURN_SLOW if slow else 1)
    up = 1 - math.exp(-DT * TURN_ACCEL)
    down = 1 - math.exp(-DT * TURN_DECEL)
    w = total = 0
    for _ in range(frames):
        w += (target - w) * up
        total += w * DT
    while True:
        w -= w * down
        if w < TURN * REST:
            return total
        total += w * DT


def eye(app, i=0):
    return vec(value(app.exec("get box.editor.vp_%d.camera box.transform.Position" % i)))


def settle(app, i=0):
    """Wait until the camera of a viewport stopped, and return it with where its eye is."""
    last = [None]

    def still(out):
        same = out == last[0]
        last[0] = out
        return same

    app.wait_input()
    app.wait_for('eval "box.editor.state.cams[%d]"' % i, still, what="the camera at rest")
    app.wait_frames(2)
    return cam(app, i), eye(app, i)


def hold(app, key, frames, i=0):
    app.exec("key_press %s %d" % (key, frames))
    return settle(app, i)


def check_flight(app, before, after, direction, frames, fast=False):
    """Check that the camera and its eye flew along a direction for as long as a key was held
    for a number of frames, from before to after: each a camera and where its eye is."""
    (before, eye_before), (after, eye_after) = before, after
    expected, speed = flown(frames, before["distance"], fast)
    moved = sub(vec(after["pivot"]), vec(before["pivot"]))
    eye_moved = sub(eye_after, eye_before)
    app.check(abs(length(moved) - expected) <= 1.5 * speed * DT * (FAST if fast else 1),
              "the camera flew %.3f, not %.3f" % (length(moved), expected))
    along = sum(moved[k] * direction[k] for k in range(3)) / max(length(moved), 1e-6)
    app.check(along > 0.999, "the camera flew along %s, not %s" % (moved, direction))
    app.check(length(sub(eye_moved, moved)) < 1e-3,
              "the eye moved %s and the pivot %s" % (eye_moved, moved))
    for k in ["yaw", "pitch", "distance", "mode"]:
        app.check(after[k] == before[k], "flying changed the %s of the camera" % k)


def check_turn(app, before, after, yaw, pitch, frames, slow=False):
    """Check that the camera turned by an arrow key held for a number of frames, from before to
    after: each a camera and where its eye is. Its yaw and pitch change by the turn in the
    direction of yaw and pitch, the eye stays and the pivot follows the view."""
    (before, eye_before), (after, eye_after) = before, after
    expected = turned(frames, slow)
    tolerance = 1.5 * TURN * DT
    for name, direction in [("yaw", yaw), ("pitch", pitch)]:
        got = after[name] - before[name]
        app.check(abs(got - direction * expected) <= tolerance if direction else got == 0,
                  "the camera %s turned %.4f, not %.4f" % (name, got, direction * expected))
    app.check(length(sub(eye_after, eye_before)) < 1e-3,
              "turning moved the eye from %s to %s" % (eye_before, eye_after))
    cp = math.cos(after["pitch"])
    ahead = [-math.sin(after["yaw"]) * cp, math.sin(after["pitch"]), -math.cos(after["yaw"]) * cp]
    pivot = [eye_after[k] + ahead[k] * after["distance"] for k in range(3)]
    app.check(length(sub(vec(after["pivot"]), pivot)) < 1e-3,
              "the pivot %s is not ahead of the eye %s" % (after["pivot"], eye_after))
    for k in ["distance", "mode"]:
        app.check(after[k] == before[k], "turning changed the %s of the camera" % k)


def test_w_and_s_fly_ahead_along_the_ground(app):
    app.check(ev(app, "box.editor.state.selection.count()") == 0, "the editor starts selected")
    tool = ev(app, "box.editor.state.tool")
    undo = ev(app, "box.editor.state.undo.count()")
    before = settle(app)
    app.check(before[0]["pitch"] < -0.1, "the camera does not look down: %s" % before[0])
    after = hold(app, "W", 40)
    check_flight(app, before, after, forward(before[0]), 40)
    app.check(after[0]["pivot"]["y"] == before[0]["pivot"]["y"],
              "W changed the height of the pivot: %s" % after[0]["pivot"])
    back = hold(app, "S", 40)
    check_flight(app, after, back, [-x for x in forward(before[0])], 40)
    app.check(back[0]["pivot"]["y"] == before[0]["pivot"]["y"],
              "S changed the height of the pivot: %s" % back[0]["pivot"])
    app.check(ev(app, "box.editor.state.tool") == tool, "W or S changed the tool")
    app.check(ev(app, "box.editor.state.undo.count()") == undo, "flying added to the history")

    app.exec("edit.orbit 0 120 0")
    app.exec("edit.zoom 0 1")
    turned = settle(app)
    check_flight(app, turned, hold(app, "W", 20), forward(turned[0]), 20)


def test_a_and_d_fly_to_the_side(app):
    before = settle(app)
    after = hold(app, "D", 30)
    check_flight(app, before, after, right(before[0]), 30)
    check_flight(app, after, hold(app, "A", 30), [-x for x in right(before[0])], 30)


def test_q_and_e_fly_down_and_up_in_the_world(app):
    before = settle(app)
    after = hold(app, "E", 30)
    check_flight(app, before, after, [0, 1, 0], 30)
    check_flight(app, after, hold(app, "Q", 30), [0, -1, 0], 30)
    app.check(ev(app, "box.editor.state.tool") == "move", "Q or E changed the tool")


def test_w_keeps_the_height_of_a_pitched_camera(app):
    for dx, dy, label in [(120, -150, "up"), (0, 300, "down"), (-200, -1000, "straight up"),
                          (0, 1000, "straight down")]:
        app.exec("edit.orbit 0 %d %d" % (dx, dy))
        before = settle(app)
        after = hold(app, "W", 20)
        check_flight(app, before, after, forward(before[0]), 20)
        app.check(after[0]["pivot"]["y"] == before[0]["pivot"]["y"],
                  "W changed the height of a camera looking %s: %s" % (label, after[0]))
        side = hold(app, "D", 20)
        check_flight(app, after, side, right(before[0]), 20)
        app.check(side[0]["pivot"]["y"] == before[0]["pivot"]["y"],
                  "D changed the height of a camera looking %s: %s" % (label, side[0]))
        up = hold(app, "E", 20)
        check_flight(app, side, up, [0, 1, 0], 20)
        app.check(up[0]["pivot"]["y"] > side[0]["pivot"]["y"] + 0.1,
                  "E did not raise a camera looking %s: %s" % (label, up[0]))
        down = hold(app, "Q", 20)
        check_flight(app, up, down, [0, -1, 0], 20)


def test_arrows_turn_when_nothing_is_selected(app):
    tool = ev(app, "box.editor.state.tool")
    undo = ev(app, "box.editor.state.undo.count()")
    expanded = ev(app, "box.editor.state.expanded")
    before = settle(app)
    left = hold(app, "Left", 30)
    check_turn(app, before, left, 1, 0, 30)
    right = hold(app, "Right", 60)
    check_turn(app, left, right, -1, 0, 60)
    up = hold(app, "Up", 30)
    check_turn(app, right, up, 0, 1, 30)
    down = hold(app, "Down", 30)
    check_turn(app, up, down, 0, -1, 30)
    app.check(ev(app, "box.editor.state.selection.count()") == 0, "an arrow selected")
    app.check(ev(app, "box.editor.state.expanded") == expanded, "an arrow expanded a row")
    app.check(ev(app, "box.editor.state.tool") == tool, "an arrow changed the tool")
    app.check(ev(app, "box.editor.state.undo.count()") == undo, "turning added to the history")


def test_left_turns_the_camera_to_the_left(app):
    before, eye_before = settle(app)
    left = hold(app, "Left", 30)
    now = forward(left[0])
    side = [math.cos(before["yaw"]), 0, -math.sin(before["yaw"])]
    app.check(sum(now[k] * side[k] for k in range(3)) < -0.1,
              "Left did not turn the camera to the left: %s" % now)
    up = hold(app, "Up", 30)
    app.check(up[0]["pitch"] > left[0]["pitch"] + 0.1 and
              math.sin(up[0]["pitch"]) > math.sin(left[0]["pitch"]),
              "Up did not look up: %s to %s" % (left[0]["pitch"], up[0]["pitch"]))
    app.check(abs(up[1][1] - eye_before[1]) < 1e-3, "turning changed the height of the eye")


def test_shift_slows_the_yaw_of_the_arrows(app):
    before = settle(app)
    app.exec("key_down Shift")
    app.exec("key_press Left 30")
    app.exec("key_up Shift")
    slow = settle(app)
    check_turn(app, before, slow, 1, 0, 30, slow=True)
    app.exec("key_down Shift")
    app.exec("key_press Up 30")
    app.exec("key_up Shift")
    check_turn(app, slow, settle(app), 0, 1, 30)


def test_arrows_stop_the_pitch_short_of_straight_up_or_down(app):
    before = settle(app)
    up = hold(app, "Up", 150)
    app.check(abs(up[0]["pitch"] - PITCH_MAX) < 1e-4,
              "Up turned the pitch to %.5f, not %.5f" % (up[0]["pitch"], PITCH_MAX))
    app.check(up[0]["yaw"] == before[0]["yaw"], "Up changed the yaw")
    app.check(length(sub(up[1], before[1])) < 1e-3, "turning up moved the eye")
    more = hold(app, "Up", 30)
    app.check(more[0]["pitch"] == up[0]["pitch"], "Up turned past the limit")
    down = hold(app, "Down", 30)
    check_turn(app, more, down, 0, -1, 30)
    low = hold(app, "Down", 300)
    app.check(abs(low[0]["pitch"] + PITCH_MAX) < 1e-4,
              "Down turned the pitch to %.5f, not %.5f" % (low[0]["pitch"], -PITCH_MAX))
    app.check(length(sub(low[1], before[1])) < 1e-3, "turning down moved the eye")
    check_turn(app, low, hold(app, "Up", 30), 0, 1, 30)


def test_arrows_turn_the_camera_in_a_focused_viewport(app):
    r = ev(app, "box.editor.state.rects[0]")
    app.exec("mouse_click left [%d, %d]" % (r["x"] + r["w"] / 2, r["y"] + 12))
    app.wait_input()
    app.wait_for(FOCUSED, '"%s"' % VIEWPORT, what="the focused viewport")
    app.check(ev(app, "box.editor.state.selection.count()") == 0, "the click selected")
    before = settle(app)
    after = hold(app, "Up", 30)
    check_turn(app, before, after, 0, 1, 30)
    check_turn(app, after, hold(app, "Left", 30), 1, 0, 30)
    app.check(ev(app, "box.editor.state.selection.count()") == 0, "an arrow selected")
    app.check(ev(app, "box.editor.state.fly_held") == [], "keys stayed held")


def test_arrows_step_through_the_hierarchy_with_a_selection(app):
    order = ev(app, "box.editor.tree_order().map((e) -> { e.path() })")
    at = order.index("cube")
    app.check(0 < at < len(order) - 1, "the cube is not between rows: %s" % order)
    app.exec("edit.select cube")
    app.wait_for('eval "box.editor.state.active == cube"', lambda out: value(out) is True,
                 what="the selected cube")
    before = settle(app)
    app.exec("key_press Down")
    app.wait_input()
    app.wait_for('eval "box.editor.state.active.path()"', '"%s"' % order[at + 1],
                 what="the next row")
    app.exec("key_press Up")
    app.wait_input()
    app.wait_for('eval "box.editor.state.active.path()"', '"cube"', what="the row of the cube")
    app.exec("key_press Up")
    app.wait_input()
    app.wait_for('eval "box.editor.state.active.path()"', '"%s"' % order[at - 1],
                 what="the previous row")
    for key in ["Left", "Right"]:
        app.exec("key_press %s" % key)
        app.wait_input()
    app.wait_frames(10)
    app.check(cam(app) == before[0], "the camera flew with a selection")
    app.check(ev(app, "box.editor.state.selection.count()") == 1, "the selection changed")


def test_arrows_step_through_the_hierarchy_in_a_focused_viewport(app):
    order = ev(app, "box.editor.tree_order().map((e) -> { e.path() })")
    at = order.index("cube")
    s = ev(app, "box.picking.project(box.editor.vp_0.views.scene_view, {0, 0.5, 0})")
    r = ev(app, "box.editor.state.rects[0]")
    app.exec("mouse_click left [%d, %d]" % (s["x"] + r["x"], s["y"] + r["y"]))
    app.wait_input()
    app.wait_for('eval "box.editor.state.active == cube"', lambda out: value(out) is True,
                 what="the clicked cube")
    app.wait_for(FOCUSED, '"%s"' % VIEWPORT, what="the focused viewport")
    before = settle(app)
    app.exec("key_press Down")
    app.wait_input()
    app.wait_for('eval "box.editor.state.active.path()"', '"%s"' % order[at + 1],
                 what="the next row")
    app.wait_frames(10)
    app.check(cam(app) == before[0], "the camera flew with a selection")


def test_focused_text_field_takes_the_arrows(app):
    p = value(app.exec("get %s box.transform.WorldTransform.position" % SEARCH))
    s = ev(app, "box.picking.project(box.editor.ui.view, {%g, %g, 0})" % (p["x"], p["y"]))
    app.exec("mouse_click left [%d, %d]" % (s["x"], s["y"]))
    app.wait_input()
    app.wait_for(FOCUSED, '"%s"' % SEARCH, what="the focused search")
    app.exec("key_type ce")
    app.wait_input()
    app.wait_for('eval "box.editor.state.filter"', '"ce"', what="the typed search")
    before = cam(app)
    for key in ["Up", "Down", "Right"]:
        app.exec("key_press %s" % key)
        app.wait_input()
    app.exec("key_press Left")
    app.wait_input()
    app.exec("key_type ub")
    app.wait_input()
    app.wait_for('eval "box.editor.state.filter"', '"cube"', what="the search typed before e")
    app.wait_frames(10)
    app.check(cam(app) == before, "the camera flew while typing")
    app.check(app.exec(FOCUSED) == '"%s"' % SEARCH, "the arrows took the focus of the search")
    app.check(ev(app, "box.editor.state.selection.count()") == 0, "an arrow selected")


def test_shift_flies_faster(app):
    before = settle(app)
    app.exec("key_down Shift")
    app.exec("key_press W 30")
    app.exec("key_up Shift")
    check_flight(app, before, settle(app), forward(before[0]), 30, fast=True)


def test_keys_fly_in_a_focused_viewport(app):
    r = ev(app, "box.editor.state.rects[0]")
    app.exec("mouse_click left [%d, %d]" % (r["x"] + r["w"] / 2, r["y"] + 12))
    app.wait_input()
    app.wait_for(FOCUSED, '"%s"' % VIEWPORT, what="the focused viewport")
    app.check(ev(app, "box.editor.state.selection.count()") == 0, "the click selected")

    before = settle(app)
    after = hold(app, "W", 40)
    check_flight(app, before, after, forward(before[0]), 40)

    app.exec("key_down Shift")
    app.exec("key_press E 30")
    app.exec("key_up Shift")
    check_flight(app, after, settle(app), [0, 1, 0], 30, fast=True)
    app.check(ev(app, "box.editor.state.fly_held") == [], "keys stayed held")
    app.check(ev(app, "box.editor.state.tool") == "move", "W or E changed the tool")


def test_selection_keeps_the_keys_of_the_tools(app):
    app.exec("edit.select cube")
    app.wait_for('eval "box.editor.state.active == cube"', lambda out: value(out) is True,
                 what="the selected cube")
    before = cam(app)
    for key, tool in [("E", "rotate"), ("Q", "select"), ("W", "move")]:
        app.exec("key_press %s 20" % key)
        app.wait_input()
        app.wait_for('eval "box.editor.state.tool"', '"%s"' % tool, what="the %s tool" % tool)
    for key in ["A", "S", "D"]:
        app.exec("key_press %s 20" % key)
        app.wait_input()
    app.wait_frames(10)
    app.check(cam(app) == before, "the camera flew with a selection")


def test_selection_keeps_the_keys_of_the_tools_in_a_focused_viewport(app):
    s = ev(app, "box.picking.project(box.editor.vp_0.views.scene_view, {0, 0.5, 0})")
    r = ev(app, "box.editor.state.rects[0]")
    app.exec("mouse_click left [%d, %d]" % (s["x"] + r["x"], s["y"] + r["y"]))
    app.wait_input()
    app.wait_for('eval "box.editor.state.active == cube"', lambda out: value(out) is True,
                 what="the clicked cube")
    app.wait_for(FOCUSED, '"%s"' % VIEWPORT, what="the focused viewport")
    before = settle(app)
    for key, tool in [("E", "rotate"), ("W", "move")]:
        app.exec("key_press %s 20" % key)
        app.wait_input()
        app.wait_for('eval "box.editor.state.tool"', '"%s"' % tool, what="the %s tool" % tool)
    app.wait_frames(10)
    app.check(cam(app) == before[0], "the camera flew with a selection")

    app.exec("key_press Escape")
    app.wait_input()
    app.wait_for('eval "box.editor.state.selection.count()"', "0", what="the empty selection")
    check_flight(app, before, hold(app, "W", 20), forward(before[0]), 20)


def test_focused_text_field_takes_the_keys(app):
    p = value(app.exec("get %s box.transform.WorldTransform.position" % SEARCH))
    s = ev(app, "box.picking.project(box.editor.ui.view, {%g, %g, 0})" % (p["x"], p["y"]))
    app.exec("mouse_click left [%d, %d]" % (s["x"], s["y"]))
    app.wait_input()
    app.wait_for(FOCUSED, '"%s"' % SEARCH, what="the focused search")
    before = cam(app)
    app.exec("key_press W 30")
    app.exec("key_press E 30")
    app.wait_input()
    app.wait_frames(10)
    app.check(cam(app) == before, "the camera flew while typing")
    app.check(app.exec(FOCUSED) == '"%s"' % SEARCH, "the keys took the focus of the search")
    app.exec("key_type we")
    app.wait_input()
    app.wait_for('eval "box.editor.state.filter"', '"we"', what="the typed search")
    app.check(cam(app) == before, "the camera flew while typing")


def test_the_viewport_under_the_pointer_flies(app):
    app.exec("edit.viewports 2")
    app.wait_for('eval "box.editor.state.rects[1].w > 0"', lambda out: value(out) is True,
                 what="the second viewport")
    app.wait_input()
    first = cam(app, 0)
    second = settle(app, 1)
    r = ev(app, "box.editor.state.rects[1]")
    app.exec("mouse_move [%d, %d]" % (r["x"] + r["w"] / 2, r["y"] + r["h"] / 2))
    app.wait_input()
    check_flight(app, second, hold(app, "D", 30, 1), right(second[0]), 30)
    app.check(cam(app, 0) == first, "the viewport away from the pointer flew")
    app.check(ev(app, "box.editor.state.view") == 1, "the viewport that flew is not the active one")


def test_orthographic_view_zooms_along_its_view(app):
    app.exec("edit.view_mode 0 top")
    app.wait_for('eval "box.editor.state.cams[0].mode"', '"top"', what="the top view")
    before = settle(app)[0]
    after = hold(app, "W", 30)[0]
    app.check(after["distance"] < before["distance"] * 0.9, "W did not zoom the top view in")
    app.check(length(sub(vec(after["pivot"]), vec(before["pivot"]))) < 1e-3,
              "W moved the pivot of the top view: %s" % after["pivot"])
    side = hold(app, "D", 30)[0]
    app.check(side["distance"] == after["distance"], "D zoomed the top view")
    app.check(side["pivot"]["x"] > after["pivot"]["x"] + 0.5, "D did not fly the top view right")
    app.check(hold(app, "E", 30)[0]["distance"] > side["distance"] * 1.1,
              "E did not zoom the top view out")


def test_arrows_fly_an_orthographic_view(app):
    app.exec("edit.view_mode 0 top")
    app.wait_for('eval "box.editor.state.cams[0].mode"', '"top"', what="the top view")
    before = settle(app)[0]
    zoomed = hold(app, "Up", 30)[0]
    app.check(zoomed["distance"] < before["distance"] * 0.9, "Up did not zoom the top view in")
    app.check(length(sub(vec(zoomed["pivot"]), vec(before["pivot"]))) < 1e-3,
              "Up moved the pivot of the top view: %s" % zoomed["pivot"])
    side = hold(app, "Right", 30)[0]
    app.check(side["distance"] == zoomed["distance"], "Right zoomed the top view")
    app.check(side["pivot"]["x"] > zoomed["pivot"]["x"] + 0.5,
              "Right did not fly the top view right")
    left = hold(app, "Left", 30)[0]
    app.check(left["pivot"]["x"] < side["pivot"]["x"] - 0.5, "Left did not fly the top view left")
    for k in ["yaw", "pitch", "mode"]:
        app.check(left[k] == before[k], "the arrows changed the %s of the top view" % k)
