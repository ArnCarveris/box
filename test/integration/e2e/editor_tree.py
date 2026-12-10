"""The hierarchy of the editor over the shell endpoints: its rows follow the entities of the scene
as they are made, renamed, moved, deleted and as their components change, and a search shows the
entities whose name contains the filter under their ancestors.

Every case runs in a fresh apps/boxrun process that opens the editor (--edit) on
test/assets/scenes/editor_tree.flecs (named from the repository root). Its entity world has the
children a (with a1, and a2 with a21), b, the prefab shape, the disabled entity off and an
anonymous entity, in that order.
"""
import json
from pathlib import Path
from tempfile import TemporaryDirectory

from box_client import Failure, parse_value

APP = "apps/boxrun"
SCENE = "test/assets/scenes/editor_tree.flecs"
ARGS = ["--edit", SCENE]

ORDER = 'eval "box.editor.tree_order().map((e) -> { e.path() })"'

WORLD = ["world.a", "world.b", "world.shape", "world.off"]


def paths(out):
    """The paths of the rows of the hierarchy in the output of ORDER, in the order they show."""
    value = parse_value(out)
    return list(value.values())[0] if isinstance(value, dict) else value


def order(app):
    return paths(app.exec(ORDER))


def wait_order(app, predicate, what):
    """Wait until the rows of the hierarchy hold predicate, return them."""
    return paths(app.wait_for(ORDER, lambda out: predicate(paths(out)), what=what))


def rows(app):
    """The rows of the hierarchy by the path of their entity: the row entity, depth and whether
    the entity has children."""
    result = {}
    for r in parse_value(app.exec("query box.editor.TreeRow")):
        row = r["fields"][0]["value"]["box.editor.TreeRow"]
        result[row["e"]] = (r["entity"], row["depth"], row["kids"])
    return result


def row_of(app, path):
    found = rows(app).get(path)
    app.check(found is not None, "there is no row for %s" % path)
    return found[0]


def caption(app, path):
    return parse_value(app.exec("get %s.caption box.text.Text.value" % row_of(app, path)))


def icon(app, path):
    return parse_value(app.exec("get %s.glyph.glyph box.toolkit.Icon.name" % row_of(app, path)))


def expand(app, path):
    app.exec("edit.expand %s" % path)


def test_roots_leave_out_the_engine(app):
    roots = wait_order(app, lambda o: "world" in o, "the row of world")
    app.check("flecs" not in roots and "box" not in roots,
              "the rows %s show the modules of the engine" % roots)
    app.check(all("." not in p for p in roots), "the rows %s show children of collapsed "
              "entities" % roots)

    app.exec("edit.toggle_engine")
    wait_order(app, lambda o: "flecs" in o and "box" in o, "the rows of flecs and box")

    app.exec("edit.toggle_engine")
    wait_order(app, lambda o: "flecs" not in o and "box" not in o, "no rows of flecs and box")


def test_expand_shows_children_in_order(app):
    wait_order(app, lambda o: "world" in o, "the row of world")
    expand(app, "world")
    shown = wait_order(app, lambda o: "world.a" in o, "the rows of the children of world")
    at = shown.index("world")
    app.check(shown[at + 1:at + 5] == WORLD, "the children of world show as %s, expected %s "
              "after world" % (shown[at + 1:at + 6], WORLD))
    anonymous = shown[at + 5]
    app.check(anonymous.startswith("#"), "the anonymous child of world shows as %s" % anonymous)
    app.check(caption(app, anonymous) == anonymous, "the anonymous child is captioned %r" %
              caption(app, anonymous))
    app.check(rows(app)["world.a"][1] == 1, "the depth of world.a is %d" % rows(app)["world.a"][1])

    expand(app, "world.a")
    expand(app, "world.a.a2")
    shown = wait_order(app, lambda o: "world.a.a2.a21" in o, "the row of world.a.a2.a21")
    at = shown.index("world.a")
    app.check(shown[at:at + 5] == ["world.a", "world.a.a1", "world.a.a2", "world.a.a2.a21",
                                   "world.b"], "the rows under world.a are %s" %
              shown[at:at + 5])
    app.check(rows(app)["world.a.a2.a21"][1] == 3, "the depth of world.a.a2.a21 is %d" %
              rows(app)["world.a.a2.a21"][1])

    expand(app, "world")
    wait_order(app, lambda o: "world" in o and "world.a" not in o,
               "no rows under world after collapsing it")

    expand(app, "world")
    wait_order(app, lambda o: "world.a.a2.a21" in o,
               "the rows under the expanded children of world again")


def test_new_child_shows_with_its_name(app):
    expand(app, "world")
    wait_order(app, lambda o: "world.a" in o, "the rows of the children of world")
    app.exec("new world.c")
    shown = wait_order(app, lambda o: "world.c" in o, "the row of world.c")
    app.check(shown.index("world.c") > shown.index("world.off"),
              "world.c shows at %d, before the children declared before it" %
              shown.index("world.c"))
    app.check(caption(app, "world.c") == "c", "world.c is captioned %r" %
              caption(app, "world.c"))
    app.check(app.exec("logs error") == '""', "creating world.c logged errors")


def test_rename_updates_caption(app):
    expand(app, "world")
    wait_order(app, lambda o: "world.b" in o, "the row of world.b")
    app.exec("mv world.b world.bee")
    shown = wait_order(app, lambda o: "world.bee" in o, "the row of world.bee")
    app.check("world.b" not in shown, "world.b still has a row")
    app.check(shown.index("world.bee") == shown.index("world.a") + 1,
              "world.bee moved to %d" % shown.index("world.bee"))
    app.check(caption(app, "world.bee") == "bee", "world.bee is captioned %r" %
              caption(app, "world.bee"))


def test_delete_removes_rows(app):
    expand(app, "world")
    expand(app, "world.a")
    wait_order(app, lambda o: "world.a.a1" in o, "the rows under world.a")
    app.exec("rm world.a")
    shown = wait_order(app, lambda o: not any(p.startswith("world.a") for p in o),
                       "no rows of world.a and its children")
    app.check("world.b" in shown, "world.b has no row after deleting world.a")


def test_reparent_moves_row(app):
    expand(app, "world")
    expand(app, "world.a")
    wait_order(app, lambda o: "world.a.a1" in o, "the rows under world.a")
    app.exec("mv world.b world.a.b")
    shown = wait_order(app, lambda o: "world.a.b" in o and "world.b" not in o,
                       "the row of world.a.b")
    app.check(shown.index("world.a.b") > shown.index("world.a.a2"),
              "world.a.b shows at %d, before the children of world.a" %
              shown.index("world.a.b"))
    app.check(rows(app)["world.a.b"][1] == 2, "the depth of world.a.b is %d" %
              rows(app)["world.a.b"][1])


def test_arrow_follows_children(app):
    expand(app, "world")
    wait_order(app, lambda o: "world.b" in o, "the row of world.b")
    app.check(not rows(app)["world.b"][2], "world.b has an arrow without children")
    app.exec("new world.b.child")
    app.wait_for("query box.editor.TreeRow", lambda out: rows(app)["world.b"][2],
                 what="an arrow on world.b")
    app.exec("rm world.b.child")
    app.wait_for("query box.editor.TreeRow", lambda out: not rows(app)["world.b"][2],
                 what="no arrow on world.b")


def test_icon_follows_components(app):
    expand(app, "world")
    wait_order(app, lambda o: "world.b" in o, "the row of world.b")
    app.check(icon(app, "world.b") == "entity", "world.b shows the icon %r" %
              icon(app, "world.b"))
    app.check(icon(app, "world.a") == "group", "world.a shows the icon %r" %
              icon(app, "world.a"))
    app.exec("add world.b box.camera.Camera")
    app.wait_for("get %s.glyph.glyph box.toolkit.Icon.name" % row_of(app, "world.b"),
                 '"camera"')
    app.exec("rm world.b box.camera.Camera")
    app.wait_for("get %s.glyph.glyph box.toolkit.Icon.name" % row_of(app, "world.b"),
                 '"entity"')


def test_search_shows_matches(app):
    wait_order(app, lambda o: "world" in o, "the row of world")
    app.exec('edit.filter a2')
    shown = wait_order(app, lambda o: o == ["world", "world.a", "world.a.a2", "world.a.a2.a21"],
                       "the rows of world.a.a2 and world.a.a2.a21 under their ancestors")
    app.check([rows(app)[p][1] for p in shown] == [0, 1, 2, 3],
              "the matches are not under their ancestors")

    app.exec('edit.filter A21')
    wait_order(app, lambda o: o == ["world", "world.a", "world.a.a2", "world.a.a2.a21"],
               "a search that ignores case")

    app.exec('edit.filter nothing_has_this_name')
    wait_order(app, lambda o: o == [], "no rows")
    app.check(parse_value(app.exec("query box.editor.TreeList")) != [], "there is no list")
    hint = parse_value(app.exec("get %s.empty.hint box.toolkit.Label.text" %
                                parse_value(app.exec("query box.editor.TreeList"))[0]["entity"]))
    app.check(hint == "No entity matches", "the list shows %r without matches" % hint)

    app.exec('edit.filter ""')
    wait_order(app, lambda o: "world" in o and "world.a.a2" not in o, "the tree again")


def test_search_follows_names(app):
    wait_order(app, lambda o: "world" in o, "the row of world")
    app.exec('edit.filter zeta')
    wait_order(app, lambda o: o == [], "no rows")
    app.exec("new world.zeta")
    wait_order(app, lambda o: o == ["world", "world.zeta"], "the row of world.zeta")
    app.exec("mv world.zeta world.eta")
    wait_order(app, lambda o: o == [], "no rows after the rename")


def test_search_with_engine_leaves_out_its_rows(app):
    wait_order(app, lambda o: "world" in o, "the row of world")
    app.exec("edit.toggle_engine")
    app.exec('edit.filter caption')
    first = wait_order(app, lambda o: len(o) > 0, "the entities named caption")
    app.wait_frames(10)
    second = order(app)
    app.check(second == first, "the search shows %d rows, then %d" % (len(first), len(second)))
    app.check(all(rows(app)[p][1] == 0 or p.rsplit(".", 1)[0] in second for p in second),
              "a match is not under its ancestors")


def context(app, path):
    out = app.exec("get %s box.editor.TreeRow.context" % row_of(app, path))
    return parse_value(out)


def test_search_match_expands_with_context(app):
    wait_order(app, lambda o: "world" in o, "the row of world")
    app.exec('edit.filter b')
    wait_order(app, lambda o: o == ["world", "world.b"], "world.b under world")
    app.check(context(app, "world"), "world, which does not match, is not a context row")
    app.check(not context(app, "world.b"), "the match world.b is a context row")
    app.check(not rows(app)["world.b"][2], "world.b has an arrow without children")

    expand(app, "world")
    app.wait_frames(5)
    app.check(order(app) == ["world", "world.b"], "the context row world closed: %s" % order(app))
    expand(app, "world")

    app.exec("new world.b.c")
    app.wait_for("query box.editor.TreeRow", lambda out: rows(app)["world.b"][2],
                 what="an arrow on the match world.b")
    expand(app, "world.b")
    wait_order(app, lambda o: o == ["world", "world.b", "world.b.c"],
               "the child of the match world.b")
    app.check(rows(app)["world.b.c"][1] == 2, "the depth of world.b.c is %d" %
              rows(app)["world.b.c"][1])
    app.check(caption(app, "world.b.c") == "c", "world.b.c is captioned %r" %
              caption(app, "world.b.c"))

    app.exec("new world.b.c.d")
    expand(app, "world.b.c")
    wait_order(app, lambda o: o == ["world", "world.b", "world.b.c", "world.b.c.d"],
               "the child of world.b.c under the match")

    expand(app, "world.b")
    wait_order(app, lambda o: o == ["world", "world.b"], "the match world.b collapsed")

    app.exec('edit.filter a2')
    wait_order(app, lambda o: o == ["world", "world.a", "world.a.a2", "world.a.a2.a21"],
               "the match world.a.a2.a21 under the match world.a.a2")
    expand(app, "world.a.a2")
    app.wait_frames(5)
    app.check(order(app) == ["world", "world.a", "world.a.a2", "world.a.a2.a21"],
              "the rows of the expanded match world.a.a2 are %s" % order(app))
    app.exec("rm world.a.a2.a21")
    wait_order(app, lambda o: o == ["world", "world.a", "world.a.a2"],
               "the match world.a.a2 after deleting the match below it")

    app.exec('edit.filter a1')
    wait_order(app, lambda o: o == ["world", "world.a", "world.a.a1"], "the row of world.a.a1")
    app.exec("rm world.a.a1")
    wait_order(app, lambda o: o == [], "no rows after deleting the match")
    app.check(app.exec("logs error") == '""', "deleting a match logged errors")


def test_keys_step_through_rows(app):
    expand(app, "world")
    wait_order(app, lambda o: "world.a" in o, "the rows of the children of world")
    app.exec("edit.select world.a")
    app.exec("key_press Down")
    app.wait_input()
    app.wait_for("eval \"box.editor.state.active.path()\"", '"world.b"')
    app.exec("key_press Up")
    app.wait_input()
    app.wait_for("eval \"box.editor.state.active.path()\"", '"world.a"')
    app.exec("key_press Right")
    app.wait_input()
    wait_order(app, lambda o: "world.a.a1" in o, "the rows under world.a")
    app.exec("key_press Right")
    app.wait_input()
    app.wait_for("eval \"box.editor.state.active.path()\"", '"world.a.a1"')


def test_shift_click_selects_range(app):
    expand(app, "world")
    wait_order(app, lambda o: "world.off" in o, "the rows of the children of world")
    app.exec("click %s" % row_of(app, "world.a"))
    app.wait_input()
    app.exec("click %s shift+left" % row_of(app, "world.off"))
    app.wait_input()
    selected = paths(app.exec('eval "box.editor.state.selection.map((e) -> { e.path() })"'))
    app.check(selected == WORLD, "a Shift click selected %s, expected %s" % (selected, WORLD))
    active = parse_value(app.exec('eval "box.editor.state.active.path()"'))
    app.check(active == "world.off", "the active entity is %s" % active)


def test_revert_keeps_expanded_rows(app):
    expand(app, "world")
    expand(app, "world.a")
    wait_order(app, lambda o: "world.a.a1" in o, "the rows under world.a")
    app.exec("new world.c")
    wait_order(app, lambda o: "world.c" in o, "the row of world.c")
    app.exec("edit.revert")
    shown = wait_order(app, lambda o: "world.c" not in o and "world.a.a1" in o,
                       "the rows under world and world.a without world.c after the revert")
    at = shown.index("world.a")
    app.check(shown[at:at + 3] == ["world.a", "world.a.a1", "world.a.a2"],
              "the rows under world.a are %s after the revert" % shown[at:at + 3])


def test_revert_keeps_window(app):
    window = parse_value(app.exec("cat window"))["id"]
    app.exec('script_insert world "d {}"')
    wait_order(app, lambda o: "world" in o, "the row of world")
    app.exec("edit.revert")
    app.wait_frames(5)
    app.check(parse_value(app.exec("cat window"))["id"] == window,
              "the revert created the window again")
    app.check("world.d" not in parse_value(app.exec("ls world")), "world.d is left after the revert")
    app.check(app.exec("logs error") == '""', "the revert logged errors")


def test_revert_drops_runtime_children(app):
    app.exec("new world.a.x")
    app.check("world.a.x" in parse_value(app.exec("ls world.a")), "world.a.x was not created")
    app.exec("edit.revert")
    app.wait_frames(5)
    left = parse_value(app.exec("ls world.a"))
    app.check("world.a.x" not in left, "world.a.x is left after the revert")
    app.check("world.a.a1" in left and "world.a.a2" in left,
              "the children of world.a after the revert are %s" % left)


def test_revert_with_parse_error_keeps_scene(app):
    with TemporaryDirectory() as folder:
        scene = Path(folder) / "editor_tree.flecs"
        scene.write_text(Path(SCENE).read_text())
        app.exec("edit.open_scene " + json.dumps(str(scene)))
        app.wait_for('eval "box.editor.state.status"', json.dumps("Editing " + str(scene)))
        window = parse_value(app.exec("cat window"))["id"]
        app.exec("new world.a.x")
        scene.write_text("world {\n  a {\n")
        try:
            out = app.exec("edit.revert")
            app.fail("the revert of a scene that does not parse returned %s" % out)
        except Failure as e:
            app.check("Cannot revert editor_tree.flecs" in (e.output or ""),
                      "the revert failed without naming the scene: %s" % e.output)
        status = parse_value(app.exec('eval "box.editor.state.status"'))
        app.check(status.startswith("Cannot revert editor_tree.flecs"),
                  "the status bar says '%s' after the failed revert" % status)
        app.check(parse_value(app.exec("cat window"))["id"] == window,
                  "the failed revert created the window again")
        left = parse_value(app.exec("ls world.a"))
        app.check("world.a.x" in left and "world.a.a1" in left,
                  "the children of world.a after the failed revert are %s" % left)
        app.check(not parse_value(app.exec('eval "box.editor.script_error(box.editor.state.scene)"')),
                  "the failed revert left an error on the scene script")
        app.quit()


def test_reopen_editor(app):
    wait_order(app, lambda o: "world" in o, "the row of world")
    app.check(not app.edit(), "the edit command did not close the editor")
    app.wait_frames(2)
    left = parse_value(app.exec("ls box.editor"))
    app.check("box.editor.ui" not in left, "the UI of the editor is left after closing it")
    app.check(app.edit(), "the edit command did not open the editor")
    wait_order(app, lambda o: "world" in o, "the row of world after opening the editor again")
    expand(app, "world")
    wait_order(app, lambda o: "world.a" in o, "the rows under world after opening the editor "
               "again")


def center(app, path):
    """Where the row of an entity is in the window."""
    row = row_of(app, path)
    p = parse_value(app.exec("get %s box.transform.WorldTransform.position" % row))
    point = parse_value(app.exec('eval "box.picking.project(box.editor.ui.view, {%g, %g, 0})"' %
                                 (p["x"], p["y"])))
    point = point.get("ScreenPoint", point)
    return int(point["x"]), int(point["y"])


def drag(app, source, target):
    x0, y0 = center(app, source)
    x1, y1 = target if isinstance(target, tuple) else center(app, target)
    app.exec("mouse_drag left [%d, %d] [%d, %d]" % (x0, y0, x1, y1))
    app.wait_input()


def test_drag_row_onto_row_reparents(app):
    expand(app, "world")
    wait_order(app, lambda o: "world.b" in o, "the rows of the children of world")
    drag(app, "world.b", "world.a")
    shown = wait_order(app, lambda o: "world.a.b" in o and "world.b" not in o,
                       "the row of world.a.b")
    app.check(shown.index("world.a.b") > shown.index("world.a.a2"),
              "world.a.b shows before the children of world.a: %s" % shown)
    active = parse_value(app.exec('eval "box.editor.state.active.path()"'))
    app.check(active == "world.a.b", "the active entity is %s after the move" % active)
    app.check(parse_value(app.exec("eval \"box.editor.state.drop_target\"")) in (0, "#0", "0"),
              "the drop target is left after the drop")
    app.check(app.exec("logs error") == '""', "the move logged errors")

    app.exec("edit.undo")
    wait_order(app, lambda o: "world.b" in o and "world.a.b" not in o,
               "the row of world.b after undoing the move")


def test_drag_row_onto_own_child_does_nothing(app):
    expand(app, "world")
    expand(app, "world.a")
    wait_order(app, lambda o: "world.a.a1" in o, "the rows under world.a")
    before = order(app)
    drag(app, "world.a", "world.a.a1")
    app.wait_frames(5)
    app.check(order(app) == before, "dragging world.a onto its child changed the rows to %s" %
              order(app))
    app.check(app.exec("logs error") == '""', "the drag logged errors")


def test_drag_within_row_does_nothing(app):
    expand(app, "world")
    wait_order(app, lambda o: "world.b" in o, "the rows of the children of world")
    x, y = center(app, "world.b")
    before = order(app)
    drag(app, "world.b", (x + 40, y))
    app.wait_frames(5)
    app.check(order(app) == before, "dragging world.b within its row changed the rows to %s" %
              order(app))
    app.check(app.exec("logs error") == '""', "the drag logged errors")
