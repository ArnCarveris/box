"""The hierarchy of the editor with more rows than its panel shows at once: the wheel scrolls the
rows and the row of the active entity is scrolled into view as it changes.

Every case runs in a fresh apps/boxrun process that opens the editor (--edit) on
test/assets/scenes/editor_hierarchy.flecs (named from the repository root) in a 1600x1000
window. Its roots are window, camera, view and box_00 to box_39, each box with a child lamp.
"""
from box_client import parse_value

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
