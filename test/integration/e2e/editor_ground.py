"""Snapping the selection to the ground in the editor over the shell endpoints: each selected
entity drops so the bottom of its bounds rests on the highest ground below its center and
corners, on a terrain of hills or on a shape, also far beyond the query radius of the terrain,
where the drop waits until the heights are resident, in one undo step; aligned to the normal
of the ground, and while the move tool drags with snapping to the ground on.

Every case runs in a fresh apps/boxrun process that opens the editor (--edit) on
test/assets/scenes/editor_ground.flecs (named from the repository root).
"""
import re

from box_client import parse_value

APP = "apps/boxrun"
ARGS = ["--edit", "test/assets/scenes/editor_ground.flecs"]


def value(out):
    v = parse_value(out)
    return list(v.values())[0] if isinstance(v, dict) and len(v) == 1 else v


def ev(app, expr):
    return value(app.exec('eval "%s"' % expr))


def bounds(app, entity):
    return ev(app, "box.spatial.bounds(%s)" % entity)


def position(app, entity):
    v = value(app.exec("get %s box.transform.Position" % entity))
    return v["x"], v["y"], v["z"]


def terrain_ground(app, b):
    """The highest height of the hills below the center and the corners of bounds."""
    cx, cz = (b["min"]["x"] + b["max"]["x"]) / 2, (b["min"]["z"] + b["max"]["z"]) / 2
    hx, hz = (b["max"]["x"] - b["min"]["x"]) * 0.49, (b["max"]["z"] - b["min"]["z"]) * 0.49
    points = [(cx, cz), (cx - hx, cz - hz), (cx + hx, cz - hz), (cx - hx, cz + hz),
              (cx + hx, cz + hz)]
    for x, z in points:
        expr = "box.terrain.known(hills, %f, %f) && box.terrain.resident(hills, %f, %f)"
        app.wait_for('eval "%s"' % (expr % (x, z, x, z)), lambda out: value(out) is True,
                     what="the hills resident at %s" % ((x, z),))
    return max(ev(app, "box.terrain.height(hills, %f, %f)" % p) for p in points)


def undo_count(app):
    return ev(app, "box.editor.state.undo.count()")


def snap(app, entities, command="edit.snap_to_ground"):
    app.exec("edit.select %s" % entities[0])
    for e in entities[1:]:
        app.exec("edit.select_toggle %s" % e)
    before = undo_count(app)
    app.exec(command)
    app.wait_for('eval "box.editor.state.undo.count()"', lambda out: value(out) == before + 1,
                 what="the snap as one undo step")
    app.wait_frames(2)


def resting(app, entity, ground, tolerance=0.02):
    b = app.wait_for('eval "box.spatial.bounds(%s)"' % entity,
                     lambda out: abs(value(out)["min"]["y"] - ground) <= tolerance,
                     what="the bottom of %s on the ground at %.3f" % (entity, ground))
    return b


def test_snaps_selection_on_hills(app):
    starts = {e: position(app, e) for e in ("crate", "buried", "far")}
    app.wait_for('eval "box.terrain.resident(hills, 5, 3)"', lambda out: value(out) is True,
                 what="the hills resident near the camera")
    app.check(not ev(app, "box.terrain.resident(hills, 400, -300)"),
              "the far crate is not over resident heights before the snap")
    snap(app, ["crate", "buried", "far"])
    for e in ("crate", "buried", "far"):
        b = bounds(app, e)
        resting(app, e, terrain_ground(app, b))
        p = position(app, e)
        app.check(abs(p[0] - starts[e][0]) < 1e-4 and abs(p[2] - starts[e][2]) < 1e-4,
                  "%s kept x and z, now at %s" % (e, p))

    app.exec("edit.undo")
    for e in ("crate", "buried", "far"):
        app.wait_for("get %s box.transform.Position" % e,
                     lambda out, e=e: abs(value(out)["y"] - starts[e][1]) < 1e-4,
                     what="undo of the snap of %s" % e)


def test_snaps_onto_shape(app):
    snap(app, ["table"])
    top = bounds(app, "table")["max"]["y"]
    snap(app, ["cup"])
    resting(app, "cup", top)


def test_snaps_aligned_to_normal(app):
    snap(app, ["crate"], "edit.snap_to_ground_aligned")
    b = bounds(app, "crate")
    cx, cz = (b["min"]["x"] + b["max"]["x"]) / 2, (b["min"]["z"] + b["max"]["z"]) / 2
    n = [ev(app, "box.terrain.normal_%s(hills, %f, %f)" % (a, cx, cz)) for a in "xyz"]
    up = value(app.exec("get crate box.transform.WorldTransform"))["basis"]["v"][3:6]
    dot = sum(a * b for a, b in zip(n, up))
    app.check(dot > 0.995, "the up axis of the crate %s is the normal %s" % (up, n))
    app.check(n[1] < 0.999, "the ground under the crate is not flat")


def test_moves_on_ground(app):
    app.exec("edit.select crate")
    app.exec("edit.tool move")
    app.exec("edit.toggle_snap_ground")
    app.check(ev(app, "box.editor.state.snap_ground") is True, "snap to ground is on")
    app.wait_frames(2)
    app.exec("edit.grab 0 5")
    app.check(ev(app, "box.editor.state.grab_entities.count()") == 1, "the crate is grabbed")
    b = bounds(app, "crate")
    p = position(app, "crate")
    moved = {"min": {"x": b["min"]["x"] + 2, "z": b["min"]["z"] - 3},
             "max": {"x": b["max"]["x"] + 2, "z": b["max"]["z"] - 3}}
    cx = (moved["min"]["x"] + moved["max"]["x"]) / 2
    cz = (moved["min"]["z"] + moved["max"]["z"]) / 2
    app.wait_for('eval "box.terrain.resident(hills, %f, %f)"' % (cx, cz),
                 lambda out: value(out) is True, what="the hills resident below the drag")
    text = ev(app, "box.command.commands.edit.grab_value(0, 5, {2, 0, -3}, 0)")
    v = {k: float(n) for k, n in re.findall(r"(\w+): (-?[\d.eE+-]+)", text)}
    ground = ev(app, "box.terrain.height(hills, %f, %f)" % (cx, cz))
    bottom = v["y"] - (p[1] - b["min"]["y"])
    app.check(abs(v["x"] - (p[0] + 2)) < 1e-3 and abs(v["z"] - (p[2] - 3)) < 1e-3,
              "the drag moves the crate along x and z: %s" % (v,))
    app.check(abs(bottom - ground) < 0.02,
              "the dragged crate rests at %.3f on the ground at %.3f" % (bottom, ground))
