"""The fields of the editor over the shell endpoints: text typed into a search filters its panel,
the cross that shows while a search has text empties it again, the keys of the editor leave a
focused field alone, and a field of the inspector drops what was typed when it shows another
entity.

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
INSPECTOR = "box.editor.ui.screen.body.right.dock.body.inspector"
NAME = INSPECTOR + ".entity.name_row.name"
POSITION_X = INSPECTOR + ".list.transform.body.position.part_0.number"
FOCUSED = 'eval "box.ui.FocusStatus[box.ui.FocusStatus].focused"'
ACTIVE = 'eval "box.editor.state.active"'
COUNT = 'eval "box.editor.state.selection.count()"'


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
    app.wait_for(ORDER, lambda out: paths(out) == ["world", "world.a", "world.a.a2",
                                                   "world.a.a2.a21"],
                 what="the match of a21 under its ancestors")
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
    rows = parse_value(app.exec("query box.toolkit.Field"))
    crosses = [r["entity"] + ".clear_text" for r in rows
               if r["fields"][0]["value"]["box.toolkit.Field"]["placeholder"] ==
               "Search all assets"]
    app.check(len(crosses) == 1, "there are %d asset searches" % len(crosses))
    app.wait_for('eval "box.editor.state.asset_filter"', '"flecs"', what="the asset filter")
    click(app, crosses[0])
    app.wait_for('eval "box.editor.state.asset_filter"', '""', what="the empty asset filter")


def test_keys_skip_focused_field(app):
    app.exec("edit.select world.a")
    app.wait_for(ACTIVE, '"world.a"', what="the selection of world.a")
    click(app, NAME + ".input")
    app.wait_for(FOCUSED, '"%s.input"' % NAME, what="the focused name field")

    for key in ["a", "d", "z"]:
        for modifier in ["Control", "Meta"]:
            app.exec("key_down %s" % modifier)
            app.exec("key_press %s" % key)
            app.exec("key_up %s" % modifier)
            app.wait_input()
            app.check(app.exec(COUNT) == "1" and app.exec(ACTIVE) == '"world.a"',
                      "%s+%s in the name field ran a key of the editor" % (modifier, key))
            app.check(app.exec(FOCUSED) == '"%s.input"' % NAME,
                      "%s+%s in the name field took its focus" % (modifier, key))

    app.exec("key_type ground")
    app.exec("key_press Enter")
    app.wait_input()
    app.wait_for('eval "box.editor.root_lookup(\\"world.ground\\") != 0"', "true",
                 what="the renamed world.a")
    app.check(app.exec('eval "box.editor.root_lookup(\\"window\\") != 0"') == "true",
              "the window was renamed")


def test_selection_change_drops_typed_name(app):
    app.exec("edit.select world.a")
    app.wait_for(ACTIVE, '"world.a"', what="the selection of world.a")
    click(app, NAME + ".input")
    app.wait_for(FOCUSED, '"%s.input"' % NAME, what="the focused name field")
    app.exec("key_type xy")
    app.wait_input()

    app.exec("edit.select world.b")
    app.wait_for(ACTIVE, '"world.b"', what="the selection of world.b")
    app.wait_for(FOCUSED, '"#0"', what="the name field without focus")
    app.wait_for("get %s.input box.ui.TextEdit.value" % NAME, '"b"', what="the name of world.b")

    app.exec("key_type zz")
    app.exec("key_press Enter")
    app.wait_input()
    for name in ["a", "b"]:
        app.check(app.exec('eval "box.editor.root_lookup(\\"world.%s\\") != 0"' % name) ==
                  "true", "world.%s was renamed" % name)


def test_selection_change_drops_typed_number(app):
    app.exec("edit.select world.b")
    app.wait_for(ACTIVE, '"world.b"', what="the selection of world.b")
    click(app, POSITION_X)
    app.wait_for(FOCUSED, '"%s.input"' % POSITION_X, what="the focused x of the position")
    app.exec("key_type 7")
    app.wait_input()

    app.exec("edit.select camera")
    app.wait_for(ACTIVE, '"camera"', what="the selection of camera")
    app.wait_for(FOCUSED, '"#0"', what="the x of the position without focus")

    app.exec("key_type 9")
    app.exec("key_press Enter")
    app.wait_input()
    for e in ["camera", "world.b"]:
        x = app.exec('eval "%s[box.transform.Position].x"' % e)
        app.check(x == "0", "the x of %s is %s" % (e, x))
