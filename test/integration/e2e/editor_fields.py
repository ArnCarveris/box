"""The search fields of the editor over the shell endpoints: text typed into a search filters its
panel, and the cross that shows while a search has text empties it again.

Every case runs in a fresh apps/boxrun process that opens the editor (--edit) on
test/assets/scenes/editor_tree.flecs (named from the repository root), which declares its own
1280x720 window Surface and the entity world with the children a (with a1, and a2 with a21) and b.
"""
from box_client import parse_value

APP = "apps/boxrun"
ARGS = ["--edit", "test/assets/scenes/editor_tree.flecs"]

SEARCH = "box.editor.ui.screen.body.left.dock.body.hierarchy.bar.search"
FILTER = 'eval "box.editor.state.filter"'
ORDER = 'eval "box.editor.tree_order().map((e) -> { e.path() })"'


def paths(out):
    value = parse_value(out)
    return list(value.values())[0] if isinstance(value, dict) else value


def center(app, entity):
    """Where an element of the editor is in the window."""
    p = parse_value(app.exec("get %s box.transform.WorldTransform.position" % entity))
    point = parse_value(app.exec('eval "box.picking.project(box.editor.ui.view, {%g, %g, 0})"' %
                                 (p["x"], p["y"])))
    point = point.get("ScreenPoint", point)
    return int(point["x"]), int(point["y"])


def exists(app, path):
    return app.exec('eval "box.editor.lookup(\\"%s\\") != 0"' %
                    path.replace("box.editor.", "", 1)) == "true"


def click(app, entity):
    x, y = center(app, entity)
    app.exec("mouse_click left [%d, %d]" % (x, y))
    app.wait_input()


def test_cross_empties_typed_search(app):
    app.wait_for(ORDER, lambda out: "world" in paths(out), what="the row of world")
    app.check(not exists(app, SEARCH + ".clear_text"), "the empty search shows a cross")
    click(app, SEARCH + ".input")
    app.exec("key_type a21")
    app.wait_input()
    app.wait_for(FILTER, '"a21"', what="the typed filter")
    app.wait_for(ORDER, lambda out: paths(out) == ["world.a.a2.a21"], what="the match of a21")
    app.wait_for('eval "box.editor.lookup(\\"ui.screen.body.left.dock.body.hierarchy.bar.search'
                 '.clear_text\\") != 0"', "true", what="the cross of the search")
    app.capture("typed", "box.editor.ui.camera")

    click(app, SEARCH + ".clear_text")
    app.wait_for(FILTER, '""', what="the empty filter")
    app.wait_for(ORDER, lambda out: "world" in paths(out) and
                 "world.a.a2.a21" not in paths(out), what="the tree again")
    app.check(not exists(app, SEARCH + ".clear_text"), "the cross is left after clearing")
    text = parse_value(app.exec("get %s.input box.ui.TextEdit.value" % SEARCH))
    app.check(text == "", "the search still shows %r" % text)

    app.exec("key_type b")
    app.wait_input()
    app.wait_for(FILTER, '"b"', what="typing after clearing")


def test_cross_follows_filter_command(app):
    app.wait_for(ORDER, lambda out: "world" in paths(out), what="the row of world")
    app.exec("edit.filter world")
    app.wait_for('eval "box.editor.lookup(\\"ui.screen.body.left.dock.body.hierarchy.bar.search'
                 '.clear_text\\") != 0"', "true", what="the cross of the search")
    app.exec('edit.filter ""')
    app.wait_for('eval "box.editor.lookup(\\"ui.screen.body.left.dock.body.hierarchy.bar.search'
                 '.clear_text\\") != 0"', "false", what="no cross")


def test_cross_empties_asset_search(app):
    app.exec("edit.asset_filter flecs")
    rows = parse_value(app.exec("query box.editor.Field"))
    crosses = [r["entity"] + ".clear_text" for r in rows
               if r["fields"][0]["value"]["box.editor.Field"]["placeholder"] ==
               "Search all assets"]
    app.check(len(crosses) == 1, "there are %d asset searches" % len(crosses))
    app.wait_for('eval "box.editor.state.asset_filter"', '"flecs"', what="the asset filter")
    click(app, crosses[0])
    app.wait_for('eval "box.editor.state.asset_filter"', '""', what="the empty asset filter")
