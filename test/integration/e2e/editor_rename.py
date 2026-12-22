"""Renaming entities in the hierarchy of the editor over the shell endpoints: a double click on a
row, F2 and the Rename item of the context menu of a row open a field with the name selected, so a
typed name replaces it, and Enter renames the entity, a plain one, a nested one or an instance of
a prefab. Escape and a click next to the field close it and keep the name.

Every case runs in a fresh apps/boxrun process that opens the editor (--edit) on
test/assets/scenes/editor_rename.flecs (named from the repository root), with the entity lamp,
the entity world with the child a and its child a1, and the instance crate of the prefab Crate.
An error logged in a case fails it (--fail-on-error).
"""
import json

from box_client import parse_value

APP = "apps/boxrun"
ARGS = ["--edit", "--fail-on-error", "test/assets/scenes/editor_rename.flecs"]

FOCUSED = 'eval "box.ui.FocusStatus[box.ui.FocusStatus].focused.path()"'
RENAMING = 'eval "box.editor.state.renaming != 0"'


def value(out):
    v = parse_value(out)
    return next(iter(v.values())) if isinstance(v, dict) and len(v) == 1 else v


def ev(app, expr):
    return value(app.exec("eval " + json.dumps(expr)))


def exists(app, path):
    parent, _, name = path.rpartition(".")
    return any(c.split(".")[-1] == name for c in parse_value(app.exec("ls %s" % parent)) or [])


def center(app, entity):
    p = parse_value(app.exec("get %s box.transform.WorldTransform.position" % entity))
    point = parse_value(app.exec('eval "box.picking.project(box.editor.ui.view, {%g, %g, 0})"' %
                                 (p["x"], p["y"])))
    point = point.get("ScreenPoint", point)
    return int(point["x"]), int(point["y"])


def row(app, path):
    """The row of an entity in the hierarchy, once it shows."""
    def find():
        for r in parse_value(app.exec("query box.editor.TreeRow")):
            if r["fields"][0]["value"]["box.editor.TreeRow"]["e"] == path:
                return r["entity"]
        return None
    app.wait_for("query box.editor.TreeRow", lambda out: find() is not None,
                 what="the row of %s" % path)
    return find()


def click(app, entity, button="left"):
    x, y = center(app, entity)
    app.exec("mouse_click %s [%d, %d]" % (button, x, y))
    app.wait_input()


def field(app, path):
    """The input of the rename field of an entity, once it has the focus."""
    out = app.wait_for("query box.editor.RenameField", lambda out: len(parse_value(out)) == 1,
                       what="the rename field of %s" % path)
    r = parse_value(out)[0]
    app.check(r["fields"][0]["value"]["box.editor.RenameField"]["e"] == path,
              "the rename field edits %s" % r["fields"][0]["value"])
    app.wait_for(FOCUSED, '"%s.input"' % r["entity"], what="the focus in the rename field")
    return r["entity"] + ".input"


def type_name(app, text):
    app.exec("key_type %s" % text)
    app.wait_input()


def press(app, key):
    app.exec("key_press %s" % key)
    app.wait_input()


def closed(app):
    app.wait_for("query box.editor.RenameField", lambda out: not parse_value(out),
                 what="the rename field closed")
    app.check(app.exec(RENAMING) == "false", "still renaming")


def test_double_click_renames(app):
    lamp = row(app, "lamp")
    x, y = center(app, lamp)
    app.exec("mouse_click left [%d, %d]" % (x, y))
    app.exec("mouse_click left [%d, %d]" % (x, y))
    app.wait_input()
    field(app, "lamp")
    type_name(app, "bulb")
    press(app, "Enter")
    closed(app)
    app.check(exists(app, "bulb"), "there is no bulb: %s" % parse_value(app.exec("ls")))
    app.check(not exists(app, "lamp"), "lamp is still there")


def test_f2_renames_nested_entity(app):
    app.exec("edit.expand world")
    app.exec("edit.expand world.a")
    click(app, row(app, "world.a.a1"))
    app.wait_for('eval "box.editor.state.active.path()"', '"world.a.a1"', what="the selected a1")
    press(app, "F2")
    field(app, "world.a.a1")
    type_name(app, "leaf")
    press(app, "Enter")
    closed(app)
    app.check(exists(app, "world.a.leaf"), "there is no world.a.leaf")
    app.check(not exists(app, "world.a.a1"), "world.a.a1 is still there")
    app.check(ev(app, "box.editor.state.active.path()") == "world.a.leaf",
              "the renamed entity is not selected")


def test_context_menu_renames_instance(app):
    click(app, row(app, "crate"), "right")

    def find():
        for r in parse_value(app.exec("query box.editor.MenuRow")):
            if r["fields"][0]["value"]["box.editor.MenuRow"]["item"]["label"] == "Rename":
                return r["entity"]
        return None
    app.wait_for("query box.editor.MenuRow", lambda out: find() is not None,
                 what="the Rename item of the context menu")
    item = find()
    click(app, item)
    field(app, "crate")
    type_name(app, "bin")
    press(app, "Enter")
    closed(app)
    app.check(exists(app, "bin"), "there is no bin: %s" % parse_value(app.exec("ls")))
    app.check(ev(app, "box.editor.prefab_of(bin).path()") == "Crate",
              "bin is not an instance of Crate")


def test_escape_keeps_name(app):
    app.exec("edit.rename_begin lamp")
    field(app, "lamp")
    type_name(app, "bulb")
    press(app, "Escape")
    closed(app)
    app.check(exists(app, "lamp") and not exists(app, "bulb"), "Escape renamed lamp")


def test_click_next_to_field_keeps_name(app):
    app.exec("edit.rename_begin lamp")
    field(app, "lamp")
    type_name(app, "bulb")
    click(app, row(app, "crate"))
    closed(app)
    app.check(exists(app, "lamp") and not exists(app, "bulb"), "the click renamed lamp")
