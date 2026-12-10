import json

from box_client import parse_value

APP = "apps/boxrun"
ARGS = ["--edit", "test/assets/scenes/editor_collections.flecs"]

UNDO = 'eval "box.editor.state.undo.count()"'


def value(out):
    v = parse_value(out)
    return next(iter(v.values())) if isinstance(v, dict) and len(v) == 1 else v


def rows(out):
    found = {}
    for r in parse_value(out) or []:
        v = r["fields"][0]["value"]["box.editor.PropLine"]
        if v["e"] == "target" and v["component"] == ["InspectLists"]:
            found[v["row"]["path"]] = r["entity"]
    return found


def shown(app, paths):
    app.exec("edit.select target")
    return rows(app.wait_for("query box.editor.PropLine",
                             lambda out: all(p in rows(out) for p in paths),
                             what="the rows %s" % ", ".join(paths)))


def hidden(app, paths):
    app.wait_for("query box.editor.PropLine",
                 lambda out: not any(p in rows(out) for p in paths),
                 what="no rows %s" % ", ".join(paths))


def point(app, entity):
    p = value(app.exec("get %s box.transform.WorldTransform.position" % entity))
    s = value(app.exec('eval "box.picking.project(box.editor.ui.view, {%g, %g, 0})"' %
                       (p["x"], p["y"])))
    return round(s["x"]), round(s["y"])


def click(app, entity):
    x, y = point(app, entity)
    app.exec("mouse_move [%d, %d]" % (x, y))
    app.wait_input()
    app.exec("mouse_click left [%d, %d]" % (x, y))
    app.wait_input()


def test_collections_show_their_elements(app):
    shown(app, ["values", "values[0]", "values[1]", "values[2]", "points", "points[0]",
                "points[1]", "fixed", "fixed[0]", "fixed[2]"])


def test_typed_element_sets_member(app):
    row = shown(app, ["values[1]"])["values[1]"]
    field = row + ".editor.number"
    click(app, field)
    focus = "box.ui.FocusStatus[box.ui.FocusStatus].focused"
    app.wait_for("eval " + json.dumps('%s != 0 ? %s.path() : ""' % (focus, focus)),
                 lambda out: value(out).startswith(field), what="the focused field")
    app.exec("key_press End")
    for _ in range(12):
        app.exec("key_press Backspace")
    app.exec('key_type "5"')
    app.exec("key_press Enter")
    app.wait_input()
    app.wait_for("get target InspectLists.values[1]", "5", what="the typed element")
    app.wait_for(UNDO, "1", what="one undo step")
    app.exec("edit.undo")
    app.wait_for("get target InspectLists.values[1]", "2", what="the undone element")


def test_composite_member_folds(app):
    inner = ["nested.inner", "nested.inner.speed", "nested.inner.name", "nested.weight"]
    click(app, shown(app, ["nested"] + inner)["nested"] + ".caption")
    hidden(app, inner)
    shown(app, ["nested", "values[0]"])
    click(app, shown(app, ["nested"])["nested"] + ".caption")
    shown(app, inner)


def test_nested_composite_member_folds(app):
    click(app, shown(app, ["nested.inner"])["nested.inner"] + ".caption")
    hidden(app, ["nested.inner.speed", "nested.inner.name"])
    shown(app, ["nested.inner", "nested.weight"])


def test_collection_folds(app):
    click(app, shown(app, ["points", "points[0]"])["points"] + ".caption")
    hidden(app, ["points[0]", "points[1]"])
    shown(app, ["points", "values[0]", "fixed[0]"])
    click(app, shown(app, ["points"])["points"] + ".caption")
    shown(app, ["points[0]", "points[1]"])
