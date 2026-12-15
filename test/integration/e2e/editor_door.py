"""Filling the opening of an Arch with a door in the editor over the shell endpoints: the context
menu of an Arch offers single and double doors, and edit.arch_door creates the door as a child
of the Arch, each leaf an ArchPanel slice of the opening under a hinge at its outer edge, as one
undo step that the scene script keeps. A door that opens on a click gets an Interaction that a
click while the game plays moves to its open state, which turns the hinges.

Every case runs in a fresh apps/boxrun process that opens the editor (--edit) on
test/assets/scenes/editor_door.flecs (named from the repository root), which declares its own
1280x720 window Surface, the ground, a round Arch gate, a pointed Arch chapel with a sill and a
wall that is no Arch. Cases that save open a copy of it in a folder of their own that they make
under test/integration/out and remove again.
"""
import json
import math
import os
import shutil
import tempfile

from box_client import Failure, parse_value

APP = "apps/boxrun"
SCENE = "test/assets/scenes/editor_door.flecs"
ARGS = ["--edit", SCENE]

REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(
    __file__)))))

SCENE_VIEW = "box.editor.vp_0.views.scene_view"
UNDO = 'eval "box.editor.state.undo.count()"'
CODE = 'eval "box.editor.script_code(box.editor.state.scene)"'
PANEL = "box.geometry.ArchPanel"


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


def opening(app, arch):
    return parse_value(app.exec('eval "box.geometry.arch_opening(%s)"' % arch))


def panel(app, leaf):
    return parse_value(app.exec("get %s %s" % (leaf, PANEL)))


def exists(app, path):
    parent, _, _ = path.rpartition(".")
    return path in (parse_value(app.exec("ls %s" % parent)) or [])


def close(a, b, what, app):
    app.check(abs(a - b) < 1e-3, "%s is %s, expected %s" % (what, a, b))


def labels(app, expr):
    return parse_value(app.exec('eval "%s.map((i) -> { i.label })"' % expr)) or []


def click_at(app, x, y, z):
    """Click the point of the scene at x, y, z where the viewport shows it."""
    s = value(app.exec('eval "box.picking.project(%s, {%.6f, %.6f, %.6f})"' %
                       (SCENE_VIEW, x, y, z)))
    r = value(app.exec('eval "box.editor.state.rects[0]"'))
    app.check(s["valid"], "%g, %g, %g is not in front of the camera" % (x, y, z))
    app.exec("mouse_click left [%d, %d]" % (round(s["x"] + r["x"]), round(s["y"] + r["y"])))
    app.wait_input()


def project(app):
    out = os.path.join(REPO, "test", "integration", "out")
    os.makedirs(out, exist_ok=True)
    folder = os.path.relpath(tempfile.mkdtemp(prefix="editor_door_", dir=out), REPO)
    shutil.copy(os.path.join(REPO, SCENE), os.path.join(REPO, folder, "scene.flecs"))
    open_scene(app, folder + "/scene.flecs")
    return folder


def open_scene(app, path):
    app.exec("edit.open_scene %s" % path)
    app.wait_for('eval "box.editor.state.scene_file"', json.dumps(path), what="the open %s" % path)
    app.wait_for('eval "box.editor.state.scene != 0"', "true", what="the loaded scene")


def test_menu_offers_doors_for_arches(app):
    gate = labels(app, "box.editor.entity_menu(gate)")
    app.check("Add Door" in gate, "the menu of an Arch has no Add Door: %s" % gate)
    wall = labels(app, "box.editor.entity_menu(wall)")
    app.check("Add Door" not in wall, "the menu of a Box has Add Door: %s" % wall)
    items = parse_value(app.exec('eval "box.editor.submenu_items(\\"door gate\\")"'))
    commands = [i["command"] for i in items if i["command"]]
    app.check(commands == ["edit.arch_door gate 1 false", "edit.arch_door gate 2 false",
                           "edit.arch_door gate 1 true", "edit.arch_door gate 2 true"],
              "the door submenu runs %s" % commands)
    kinds = parse_value(app.exec(
        'eval "box.editor.create_kinds.filter((k) -> { k.group == \\"shapes3d\\" })'
        '.map((k) -> { k.kind })"'))
    app.check("arch_panel" in kinds, "3D Shape has no Arch Panel: %s" % kinds)


def test_double_door_fills_opening(app):
    o = opening(app, "gate")
    app.check(o["valid"], "the gate has no opening: %s" % o)
    before = steps(app)
    run(app, "edit.arch_door gate 2 false")
    app.wait_for(UNDO, str(before + 1), what="one undo step for the double door")
    app.wait_for('eval "box.editor.state.active != 0 ? box.editor.state.active.path() : \\"\\""',
                 '"gate.door"', what="the selected door")

    for side, start, end, sign in (("left", 0, 0.5, -1), ("right", 0.5, 1, 1)):
        leaf = "gate.door.%s.leaf" % side
        app.check(exists(app, leaf), "no %s" % leaf)
        p = panel(app, leaf)
        close(p["x"], o["x"], "the width of %s" % leaf, app)
        close(p["y"], o["y"], "the height of %s" % leaf, app)
        close(p["start"], start, "the start of %s" % leaf, app)
        close(p["end"], end, "the end of %s" % leaf, app)
        app.check(p["style"] == "ArchRound", "%s is %s" % (leaf, p["style"]))
        app.check(p["segments"] == 16, "%s has %s segments" % (leaf, p["segments"]))
        hinge = value(app.exec("get gate.door.%s box.transform.Position" % side))
        close(hinge["x"], sign * o["x"] / 2, "the hinge of %s" % leaf, app)
        at = value(app.exec("get %s box.transform.WorldTransform.position" % leaf))
        close(at["x"], 0, "the world x of %s" % leaf, app)
        close(at["y"], 1.5 + o["position"]["y"], "the world y of %s" % leaf, app)
        close(at["z"], -0.3 + p["z"] / 2, "the world z of %s" % leaf, app)

    text = code(app)
    app.check("box.geometry.ArchPanel: {" in text, "the script has no ArchPanel: %s" % text)
    app.check("Interaction" not in text, "a plain door got an Interaction: %s" % text)


def test_single_door_on_pointed_arch(app):
    o = opening(app, "chapel")
    run(app, "edit.arch_door chapel 1 false")
    leaf = "chapel.door.hinge.leaf"
    app.check(exists(app, leaf), "no %s" % leaf)
    p = panel(app, leaf)
    close(p["x"], o["x"], "the width of the leaf", app)
    close(p["y"], o["y"], "the height of the leaf", app)
    close(p["start"], 0, "the start of the leaf", app)
    close(p["end"], 1, "the end of the leaf", app)
    app.check(p["style"] == "ArchPointed", "the leaf is %s" % p["style"])
    app.check(p["segments"] == 12, "the leaf has %s segments" % p["segments"])
    hinge = value(app.exec("get chapel.door.hinge box.transform.Position"))
    close(hinge["x"], -o["x"] / 2, "the hinge", app)

    run(app, 'edit.set chapel.door.hinge box.transform.Rotation "" "{0, 1.5708, 0}"')
    app.wait_frames(2)
    at = value(app.exec("get %s box.transform.WorldTransform.position" % leaf))
    pivot = value(app.exec("get chapel.door.hinge box.transform.WorldTransform.position"))
    dx, dz = at["x"] - pivot["x"], at["z"] - pivot["z"]
    yaw = -0.5
    close(dx * math.cos(yaw) + dz * math.sin(yaw), p["z"] / 2, "the swung leaf across", app)
    close(-dx * math.sin(yaw) + dz * math.cos(yaw), -o["x"] / 2, "the swung leaf behind", app)


def test_door_needs_arch_with_opening(app):
    before = steps(app)
    for cmd, message in (("edit.arch_door wall 2 false", "is not an Arch"),
                         ("edit.arch_door gate 3 false", "1 or 2 leaves")):
        try:
            out = app.exec(cmd)
        except Failure as e:
            app.check(message in (e.output or ""), "%s failed without saying '%s': %s" %
                      (cmd, message, e.output))
            continue
        app.fail("%s did not fail, it returned %s" % (cmd, out), cmd, out)

    run(app, 'edit.set gate box.geometry.Arch "opening" "0"')
    after = steps(app)
    try:
        out = app.exec("edit.arch_door gate 1 false")
    except Failure as e:
        app.check("has no opening" in (e.output or ""), "a closed Arch failed with %s" %
                  e.output)
    else:
        app.fail("a door filled an Arch without an opening: %s" % out)
    app.check(steps(app) == after, "a failed door added an undo step")
    app.check(after == before + 1, "the opening edit is not one undo step")
    app.check(not exists(app, "gate.door"), "a failed door left gate.door")


def test_undo_and_redo_door(app):
    text = code(app)
    run(app, "edit.arch_door gate 2 true")
    with_door = code(app)
    app.check(with_door != text, "the door did not change the script")
    run(app, "edit.undo")
    app.wait_for(CODE, json.dumps(text), what="the script without the door")
    app.check(not exists(app, "gate.door"), "undo left gate.door")
    run(app, "edit.redo")
    app.wait_for(CODE, json.dumps(with_door), what="the script with the door again")
    app.check(exists(app, "gate.door.right.leaf"), "redo did not bring back the leaves")


def test_door_opens_on_click(app):
    run(app, "edit.arch_door gate 2 true")
    text = code(app)
    app.check("box.interaction.Interaction: {" in text,
              "the door has no Interaction: %s" % text)
    app.check("box.transition.Transition: [box.transform.Rotation: {duration: 0.8}]" in text,
              "the hinges do not animate: %s" % text)
    app.wait_for('eval "box.interaction.state(gate.door)"', '"closed"',
                 what="the door in its closed state")
    o = opening(app, "gate")
    y = 1.5 + o["position"]["y"]

    run(app, "edit.deselect")
    run(app, "edit.play")
    app.wait_for('eval "%s.has(box.picking.PointerIgnore)"' % SCENE_VIEW, "false",
                 what="the scene view taking the pointer")
    click_at(app, -o["x"] / 4, y, -0.3 + 0.06)
    app.wait_for('eval "box.interaction.state(gate.door)"', '"open"',
                 what="the door in its open state")
    app.wait_for("get gate.door.left box.transform.Rotation.y", "1.5708",
                 what="the open left leaf")
    app.wait_for("get gate.door.right box.transform.Rotation.y", "-1.5708",
                 what="the open right leaf")
    run(app, 'edit.interaction_go gate.door "closed"')
    app.wait_for("get gate.door.left box.transform.Rotation.y", "0", what="the closed left leaf")
    run(app, "edit.play")


def test_door_saves_and_loads(app):
    folder = project(app)
    try:
        run(app, "edit.arch_door chapel 2 true")
        before = panel(app, "chapel.door.right.leaf")
        run(app, "edit.save")
        with open(os.path.join(REPO, folder, "scene.flecs")) as f:
            saved = f.read()
        app.check("ArchPanel: {" in saved, "the saved scene has no ArchPanel: %s" % saved)
        app.check("Interaction: {" in saved, "the saved scene has no Interaction: %s" % saved)

        run(app, "edit.select wall")
        open_scene(app, folder + "/scene.flecs")
        app.check(panel(app, "chapel.door.right.leaf") == before,
                  "the leaf of the loaded scene differs")
        app.check(exists(app, "chapel.door.left.leaf"), "the loaded scene has no left leaf")
        app.check(code(app).strip() == saved.strip(),
                  "the loaded scene is not the saved one: %s" % code(app))
    finally:
        shutil.rmtree(os.path.join(REPO, folder), ignore_errors=True)
