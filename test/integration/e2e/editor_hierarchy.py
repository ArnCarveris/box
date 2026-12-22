"""The hierarchy of the editor with more rows than its panel shows at once: the wheel scrolls the
rows and the row of the active entity is scrolled into view as it changes.

Every case runs in a fresh apps/boxrun process that opens the editor (--edit) on
test/assets/scenes/editor_hierarchy.flecs (named from the repository root) in a 1600x1000
window. Its roots are window, camera, view and box_00 to box_39, each box with a child lamp.
"""
import json

from box_client import Failure, parse_value

APP = "apps/boxrun"
ARGS = ["--edit", "test/assets/scenes/editor_hierarchy.flecs"]

LIST = "box.editor.ui.screen.body.left.dock.body.hierarchy.list"

ORDER = 'eval "box.editor.tree_order().map((e) -> { e.path() })"'


def paths(out):
    value = parse_value(out)
    return list(value.values())[0] if isinstance(value, dict) else value


def wait_order(app, predicate, what):
    return paths(app.wait_for(ORDER, lambda out: predicate(paths(out)), what=what))


def row_of(app, path):
    for r in parse_value(app.exec("query box.editor.TreeRow")):
        if r["fields"][0]["value"]["box.editor.TreeRow"]["e"] == path:
            return r["entity"]
    app.check(False, "there is no row for %s" % path)


def span(app, entity):
    """The top and bottom of an element in world units, y up."""
    y = parse_value(app.exec("get %s box.transform.WorldTransform.position" % entity))["y"]
    h = parse_value(app.exec("get %s box.layout.Bounds" % entity))["height"]
    return y + h / 2, y - h / 2


def shows(app, path):
    """Whether the row of an entity is inside the visible part of the list."""
    top, bottom = span(app, LIST)
    row_top, row_bottom = span(app, row_of(app, path))
    return row_top <= top + 0.5 and row_bottom >= bottom - 0.5


def wait_shows(app, path, what):
    app.wait_for(ORDER, lambda out: shows(app, path), what=what)


def active(app):
    return parse_value(app.exec('eval "box.editor.state.active.path()"'))


def center(app, entity):
    p = parse_value(app.exec("get %s box.transform.WorldTransform.position" % entity))
    point = parse_value(app.exec('eval "box.picking.project(box.editor.ui.view, {%g, %g, 0})"' %
                                 (p["x"], p["y"])))
    point = point.get("ScreenPoint", point)
    return int(point["x"]), int(point["y"])


def test_wheel_scrolls_rows_below_the_fold(app):
    shown = wait_order(app, lambda o: "box_39" in o, "the row of box_39")
    app.check(all("box_%02d" % i in shown for i in range(40)), "the rows are %s" % shown)
    content = parse_value(app.exec("get %s box.layout.Content" % LIST))
    app.check(content["max_y"] > 0, "the rows fit the list: %s" % content)
    app.check(not shows(app, "box_39"), "the row of box_39 shows before scrolling")

    x, y = center(app, LIST)
    app.exec("mouse_move [%d, %d]" % (x, y))
    app.exec("mouse_scroll 0 -40")
    app.wait_input()
    app.wait_for("get %s box.layout.Content" % LIST,
                 lambda out: parse_value(out)["y"] == parse_value(out)["max_y"],
                 what="the list scrolled to its end")
    wait_shows(app, "box_39", "the row of box_39 after scrolling")
    app.check(not shows(app, "box_00"), "the row of box_00 shows after scrolling to the end")

    app.exec("mouse_scroll 0 40")
    app.wait_input()
    app.wait_for("get %s box.layout.Content" % LIST, lambda out: parse_value(out)["y"] == 0,
                 what="the list scrolled back")
    wait_shows(app, "box_00", "the row of box_00 after scrolling back")


def test_keys_keep_active_row_visible(app):
    wait_order(app, lambda o: "box_39" in o, "the row of box_39")
    app.exec("click %s" % row_of(app, "box_00"))
    app.wait_input()
    app.wait_for('eval "box.editor.state.active.path()"', '"box_00"')

    for _ in range(39):
        app.exec("key_press Down")
        app.wait_input()
    app.check(active(app) == "box_39", "the active entity is %s after Down" % active(app))
    wait_shows(app, "box_39", "the row of box_39 after stepping down to it")

    for _ in range(39):
        app.exec("key_press Up")
        app.wait_input()
    app.check(active(app) == "box_00", "the active entity is %s after Up" % active(app))
    wait_shows(app, "box_00", "the row of box_00 after stepping up to it")


def test_select_expands_and_scrolls_to_row(app):
    wait_order(app, lambda o: "box_39" in o, "the row of box_39")
    app.exec("edit.select box_37.lamp")
    wait_order(app, lambda o: "box_37.lamp" in o, "the row of box_37.lamp")
    wait_shows(app, "box_37.lamp", "the row of box_37.lamp after selecting it")

    app.exec("edit.collapse_all")
    app.exec("edit.select_path box_02.lamp")
    wait_order(app, lambda o: "box_02.lamp" in o, "the row of box_02.lamp")
    wait_shows(app, "box_02.lamp", "the row of box_02.lamp after selecting its definition")


def test_create_expands_and_scrolls_to_row(app):
    wait_order(app, lambda o: "box_39" in o, "the row of box_39")
    app.exec("edit.create_in empty box_38")
    wait_order(app, lambda o: "box_38.entity" in o, "the row of box_38.entity")
    wait_shows(app, "box_38.entity", "the row of box_38.entity after creating it")

    app.exec("edit.select box_00")
    wait_shows(app, "box_00", "the row of box_00 after selecting it")
    app.exec("edit.create_kind box")
    wait_order(app, lambda o: "cube" in o, "the row of cube")
    wait_shows(app, "cube", "the row of cube after creating it")


def test_duplicate_expands_and_scrolls_to_row(app):
    wait_order(app, lambda o: "box_39" in o, "the row of box_39")
    app.exec("edit.expand box_36")
    app.exec("edit.select box_36.lamp")
    wait_order(app, lambda o: "box_36.lamp" in o, "the row of box_36.lamp")
    app.exec("edit.collapse_all")
    app.exec("edit.duplicate")
    shown = wait_order(app, lambda o: "box_36.lamp_2" in o, "the row of box_36.lamp_2")
    app.check(active(app) == "box_36.lamp_2", "the active entity is %s after duplicating" %
              active(app))
    app.check("box_36.lamp" in shown, "box_36.lamp has no row next to its copy")
    wait_shows(app, "box_36.lamp_2", "the row of box_36.lamp_2 after duplicating")


def test_paste_expands_and_scrolls_to_row(app):
    wait_order(app, lambda o: "box_39" in o, "the row of box_39")
    app.exec("edit.expand box_35")
    app.exec("edit.select box_35.lamp")
    wait_order(app, lambda o: "box_35.lamp" in o, "the row of box_35.lamp")
    app.exec("edit.copy")
    app.exec("edit.collapse_all")
    app.exec("edit.paste")
    wait_order(app, lambda o: "box_35.lamp_2" in o, "the row of box_35.lamp_2")
    app.check(active(app) == "box_35.lamp_2", "the active entity is %s after pasting" %
              active(app))
    wait_shows(app, "box_35.lamp_2", "the row of box_35.lamp_2 after pasting")


ROOTS = ["window", "camera", "view"] + ["box_%02d" % i for i in range(40)]


def test_rows_follow_declaration_order(app):
    shown = wait_order(app, lambda o: "box_39" in o, "the row of box_39")
    declared = [p for p in shown if p in ROOTS]
    app.check(declared == ROOTS, "the roots of the scene show as %s" % declared)


def test_rows_keep_order_as_components_change(app):
    before = wait_order(app, lambda o: "box_39" in o, "the row of box_39")

    app.exec("edit.add_named box_20 Interaction")
    app.wait_for('eval "box_20?[box.interaction.Interaction]"', "true",
                 what="box_20 with an Interaction")
    app.wait_frames(10)
    shown = paths(app.exec(ORDER))
    app.check(shown == before, "the rows are %s after adding a component to box_20" % shown)

    app.exec("edit.set box_20 box.transform.Position x 5")
    app.wait_frames(10)
    shown = paths(app.exec(ORDER))
    app.check(shown == before, "the rows are %s after setting a value of box_20" % shown)

    app.exec("edit.play")
    app.wait_frames(10)
    app.exec("edit.play")
    app.wait_for('eval "box.editor.state.playing"', "false", what="the game stopped")
    app.wait_frames(10)
    shown = wait_order(app, lambda o: "box_20" in o, "the row of box_20")
    app.check(shown == before, "the rows are %s after playing and stopping" % shown)

    app.exec("edit.undo")
    app.exec("edit.undo")
    app.wait_for('eval "box_20?[box.interaction.Interaction]"', "false",
                 what="box_20 without an Interaction after undo")
    app.wait_frames(10)
    shown = paths(app.exec(ORDER))
    app.check(shown == before, "the rows are %s after undoing" % shown)

    app.exec("edit.select box_00")
    app.exec("edit.create_kind box")
    shown = wait_order(app, lambda o: "cube" in o, "the row of cube")
    at = shown.index("cube")
    app.check(shown[:at] + shown[at + 1:] == before, "the rows are %s after creating cube" % shown)
    app.check(shown[at - 1] == "box_39", "cube shows after %s, not after the last root of the "
              "scene" % shown[at - 1])


def test_row_state_stays_with_entities_as_rows_above_change(app):
    wait_order(app, lambda o: "box_39" in o, "the row of box_39")
    app.exec("edit.expand box_20")
    wait_order(app, lambda o: "box_20.lamp" in o, "the row of box_20.lamp")
    app.exec("edit.rename_begin box_25")
    out = app.wait_for("query box.editor.RenameField", lambda out: len(parse_value(out)) == 1,
                       what="the rename field of box_25")
    field = parse_value(out)[0]["entity"]
    app.wait_for("get %s.input box.ui.TextEditStatus.focused" % field, "true",
                 what="the focus in the rename field")
    app.exec("key_press End")
    app.exec("key_type _x")
    app.wait_input()

    scene = parse_value(app.exec('eval "box.editor.state.scene.path()"'))
    code = "prefab Lamp {\n  Position: {0, 1, 0}\n}\n\nextra : Lamp {}\n\nbox_03 {"
    app.exec("script_replace %s %s %s" % (scene, json.dumps("box_03 {"), json.dumps(code)))
    wait_order(app, lambda o: "extra" in o, "the row of extra")
    app.exec("script_delete box_05")
    wait_order(app, lambda o: "box_05" not in o, "no row of box_05")
    app.wait_frames(10)
    shown = paths(app.exec(ORDER))

    app.check(shown.index("extra") == shown.index("box_03") - 1,
              "extra shows at %d, not above box_03: %s" % (shown.index("extra"), shown))
    app.check(shown[shown.index("box_20") + 1] == "box_20.lamp",
              "box_20 is not expanded after the rows above it changed: %s" % shown)
    app.check(parse_value(app.exec('eval "box.editor.state.expanded.map((e) -> { e.path() })"'))
              == ["box_20"], "the expanded entities changed")
    for r in parse_value(app.exec("query box.editor.TreeRow")):
        path = r["fields"][0]["value"]["box.editor.TreeRow"]["e"]
        if path == "box_25":
            continue
        text = parse_value(app.exec("get %s.caption box.text.Text.value" % r["entity"]))
        app.check(text == path.split(".")[-1], "the row of %s is captioned %r" % (path, text))
        try:
            badge = parse_value(app.exec("get %s.badge box.text.Text.value" % r["entity"]))
        except Failure:
            badge = None
        app.check(badge == ("Lamp" if path == "extra" else None),
                  "the row of %s shows the badge %r" % (path, badge))

    out = parse_value(app.exec("query box.editor.RenameField"))
    app.check(len(out) == 1, "there are %d rename fields" % len(out))
    app.check(out[0]["fields"][0]["value"]["box.editor.RenameField"]["e"] == "box_25",
              "the rename field edits %s" % out[0]["fields"][0]["value"])
    app.check(parse_value(app.exec("get %s.input box.ui.TextEdit.value" % out[0]["entity"])) ==
              "box_25_x", "the typed name was lost when the rows above changed")
    app.check(parse_value(app.exec("get %s.input box.ui.TextEditStatus.focused" %
                                   out[0]["entity"])), "the rename field lost the focus")

    app.exec("key_press Enter")
    app.wait_input()
    shown = wait_order(app, lambda o: "box_25_x" in o, "the row of box_25_x")
    app.check("box_25" not in shown and "box_24" in shown and "box_26" in shown,
              "the rename went to another entity: %s" % shown)
