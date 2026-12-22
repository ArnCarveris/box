"""Editing the members of a component in the inspector over the shell endpoints: a number typed
or dragged, a check box, a list, a color and a text field set the member, and Edit > Undo sets it
back.

Every case runs in a fresh apps/boxrun process that opens the editor (--edit) on
test/assets/scenes/editor_inspector.flecs (named from the repository root), which declares its
own 1280x720 window Surface and the entity target with a Position {1, 2, 3}, a Rotation, a
Box {2, 2, 2}, an Rgb {255, 0, 0} and an InspectProps {flag: false, mode: Idle, label: "old",
count: 4}.
"""
import json

from box_client import parse_value

APP = "apps/boxrun"
ARGS = ["--edit", "test/assets/scenes/editor_inspector.flecs"]

UNDO = 'eval "box.editor.state.undo.count()"'


def value(out):
    v = parse_value(out)
    return next(iter(v.values())) if isinstance(v, dict) and len(v) == 1 else v


def editor(app, component, path):
    """The PropEditor of a member of target in the inspector."""
    def find(out):
        for r in parse_value(out):
            v = r["fields"][0]["value"]["box.editor.PropEditor"]
            if v["e"] == "target" and v["component"] == [component] and v["path"] == path:
                return r["entity"]
        return None

    app.exec("edit.select target")
    return find(app.wait_for("query box.editor.PropEditor", find,
                             what="the editor of %s %s" % (component, path)))


def point(app, entity):
    p = value(app.exec("get %s box.transform.WorldTransform.position" % entity))
    s = value(app.exec('eval "box.picking.project(box.editor.ui.view, {%g, %g, 0})"' %
                       (p["x"], p["y"])))
    return round(s["x"]), round(s["y"])


def click(app, entity):
    app.exec("mouse_click left [%d, %d]" % point(app, entity))
    app.wait_input()


def retype(app, field, text):
    """Click a field, replace its text and press Enter."""
    click(app, field)
    focus = "box.ui.FocusStatus[box.ui.FocusStatus].focused"
    app.wait_for("eval " + json.dumps('%s != 0 ? %s.path() : ""' % (focus, focus)),
                 lambda out: value(out).startswith(field), what="the focused field")
    app.exec("key_press End")
    for _ in range(12):
        app.exec("key_press Backspace")
    app.exec("key_type %s" % json.dumps(text))
    app.exec("key_press Enter")
    app.wait_input()


def member(app, component, path):
    return value(app.exec("get target %s.%s" % (component, path)))


def undo(app, steps):
    app.wait_for(UNDO, str(steps), what="%d undo steps" % steps)
    app.exec("edit.undo")


def test_typed_number_sets_member(app):
    e = editor(app, "box.transform.Position", "y")
    retype(app, e + ".number", "5")
    app.wait_for("get target box.transform.Position.y", "5", what="the typed Position y")
    app.wait_for("get %s.number box.toolkit.NumberField.value" % e, '"5"',
                 what="the field showing the new value")
    undo(app, 1)
    app.wait_for("get target box.transform.Position.y", "2", what="the undone Position y")
    app.wait_for("get %s.number box.toolkit.NumberField.value" % e, '"2"',
                 what="the field showing the undone value")


def test_typed_number_sets_member_twice(app):
    e = editor(app, "box.geometry.Box", "x")
    retype(app, e + ".number", "3")
    app.wait_for("get target box.geometry.Box.x", "3", what="the first typed Box x")
    retype(app, e + ".number", "4")
    app.wait_for("get target box.geometry.Box.x", "4", what="the second typed Box x")
    undo(app, 2)
    app.wait_for("get target box.geometry.Box.x", "3", what="the Box x after one undo")


def test_typed_integer_sets_member(app):
    e = editor(app, "InspectProps", "count")
    retype(app, e + ".number", "9")
    app.wait_for("get target InspectProps.count", "9", what="the typed count")
    undo(app, 1)
    app.wait_for("get target InspectProps.count", "4", what="the undone count")


def test_typed_degrees_set_radians(app):
    e = editor(app, "box.transform.Rotation", "x")
    retype(app, e + ".number", "90")
    app.wait_for("get target box.transform.Rotation.x",
                 lambda out: abs(float(out) - 1.570796) < 1e-4, what="90 degrees as radians")
    undo(app, 1)
    app.wait_for("get target box.transform.Rotation.x", "0", what="the undone rotation")


def test_typed_number_adds_missing_transform(app):
    app.exec("edit.remove target box.transform.Rotation")
    app.exec("edit.select target")
    field = ("box.editor.ui.screen.body.right.dock.body.inspector.list.transform.body.rotation"
             ".part_2")
    app.wait_for("query box.toolkit.NumberField", lambda out: '"%s"' % field in out,
                 what="the Z field of the missing rotation")
    retype(app, field, "45")
    app.wait_for("get target box.transform.Rotation.z",
                 lambda out: abs(float(out) - 0.785398) < 1e-4, what="the added rotation")


def test_dragged_number_sets_member(app):
    e = editor(app, "box.transform.Position", "x")
    x, y = point(app, e + ".number")
    app.exec("mouse_drag left [%d, %d] [%d, %d] 10" % (x, y, x + 40, y))
    app.wait_input()
    app.wait_for("get target box.transform.Position.x", lambda out: float(out) > 1,
                 what="the dragged Position x")
    undo(app, 1)
    app.wait_for("get target box.transform.Position.x", "1", what="the undone Position x")


def test_checkbox_sets_member(app):
    e = editor(app, "InspectProps", "flag")
    click(app, e + ".check")
    app.wait_for("get target InspectProps.flag", "true", what="the checked flag")
    undo(app, 1)
    app.wait_for("get target InspectProps.flag", "false", what="the undone flag")


def test_choice_sets_member(app):
    e = editor(app, "InspectProps", "mode")
    click(app, e + ".list")
    option = e + ".list.list.option_1"
    app.wait_for('eval "box.editor.lookup(\\"%s\\") != 0"' % option.replace("box.editor.", "", 1),
                 "true", what="the open list")
    x, y = point(app, option)
    app.exec("mouse_move [%d, %d]" % (x, y))
    app.wait_input()
    app.exec("mouse_click left [%d, %d]" % (x, y))
    app.wait_input()
    app.wait_for("get target InspectProps.mode", '"Walk"', what="the chosen mode")
    undo(app, 1)
    app.wait_for("get target InspectProps.mode", '"Idle"', what="the undone mode")


def test_choice_keys_move_through_open_list(app):
    e = editor(app, "InspectProps", "mode")
    click(app, e + ".list")
    option = e + ".list.list.option_1"
    is_open = 'eval "box.editor.lookup(\\"%s\\") != 0"' % option.replace("box.editor.", "", 1)
    app.wait_for(is_open, "true", what="the open list")
    for k in ["Down", "Up", "Up"]:
        app.exec("key_press " + k)
        app.wait_input()
    app.exec("key_press Enter")
    app.wait_input()
    app.wait_for("get target InspectProps.mode", '"Run"', what="the mode chosen with the keys")
    app.check(value(app.exec('eval "box.editor.state.active.path()"')) == "target",
              "the arrow keys kept the selection")
    click(app, e + ".list")
    app.wait_for(is_open, "true", what="the open list")
    app.exec("key_press Up")
    app.wait_input()
    app.exec("key_press Escape")
    app.wait_input()
    app.wait_for(is_open, "false", what="the list closed by Escape")
    app.check(value(app.exec("get target InspectProps.mode")) == "Run",
              "Escape kept the mode")
    app.check(value(app.exec('eval "box.editor.state.active.path()"')) == "target",
              "Escape kept the selection")


def test_text_field_sets_member(app):
    e = editor(app, "InspectProps", "label")
    retype(app, e + ".field", "new")
    app.wait_for("get target InspectProps.label", '"new"', what="the typed label")
    undo(app, 1)
    app.wait_for("get target InspectProps.label", '"old"', what="the undone label")


def test_color_hex_sets_component(app):
    e = editor(app, "box.material.Rgb", "")
    click(app, e + ".color")
    hex_field = e + ".color.picker.values.hex_field"
    app.wait_for("query box.toolkit.Field", lambda out: '"%s"' % hex_field in out,
                 what="the open color picker")
    retype(app, hex_field, "#5E7A3A")
    app.wait_for("get target box.material.Rgb", lambda out: value(out) ==
                 {"r": 0x5E, "g": 0x7A, "b": 0x3A}, what="the typed color")
    undo(app, 1)
    app.wait_for("get target box.material.Rgb", lambda out: value(out) ==
                 {"r": 255, "g": 0, "b": 0}, what="the undone color")
