"""The menus of the editor over the shell endpoints: the Create menu offers every kind of entity
of the editor in submenus that open while the pointer is on their item, and its items create the
entity of their kind.

Every case runs in a fresh apps/boxrun process that opens the editor (--edit) on
test/assets/scenes/editor_tree.flecs (named from the repository root), which declares its own
1280x720 window Surface and the entity world with the children a and b.
"""
from box_client import Failure, parse_value

APP = "apps/boxrun"
ARGS = ["--edit", "test/assets/scenes/editor_tree.flecs"]

KINDS = 'eval "box.editor.create_kinds.map((k) -> { k.kind })"'


def values(out):
    value = parse_value(out)
    return list(value.values())[0] if isinstance(value, dict) else value


def rows(app):
    """The rows of the open menus by label: the row entity, its level and its submenu."""
    result = {}
    for r in parse_value(app.exec("query box.editor.MenuRow")):
        row = r["fields"][0]["value"]["box.editor.MenuRow"]
        result[row["item"]["label"]] = (r["entity"], row["level"], row["item"]["submenu"])
    return result


def center(app, entity):
    """Where an element of the editor is in the window."""
    p = parse_value(app.exec("get %s box.transform.WorldTransform.position" % entity))
    point = parse_value(app.exec('eval "box.picking.project(box.editor.ui.view, {%g, %g, 0})"' %
                                 (p["x"], p["y"])))
    point = point.get("ScreenPoint", point)
    return int(point["x"]), int(point["y"])


def wait_row(app, label):
    app.wait_for("query box.editor.MenuRow", lambda out: label in rows(app),
                 what="the menu row %s" % label)
    return rows(app)[label][0]


def hover(app, label):
    x, y = center(app, wait_row(app, label))
    app.exec("mouse_move [%d, %d]" % (x, y))
    app.wait_input()


def click(app, label):
    x, y = center(app, wait_row(app, label))
    app.exec("mouse_click left [%d, %d]" % (x, y))
    app.wait_input()


def tree_row(app, path):
    for r in parse_value(app.exec("query box.editor.TreeRow")):
        if r["fields"][0]["value"]["box.editor.TreeRow"]["e"] == path:
            return r["entity"]
    return None


def submenus(app):
    return values(app.exec('eval "box.editor.state.submenus"'))


def test_create_menu_offers_every_kind(app):
    app.exec("edit.menu Create")
    shown = rows(app) if wait_row(app, "3D Shape") else {}
    for label in ["Empty Entity", "3D Shape", "2D Shape", "Light", "Camera", "Text"]:
        app.check(label in shown, "the Create menu has no item %s: %s" % (label, list(shown)))
    app.check(shown["3D Shape"][2] == "create.shapes3d", "3D Shape opens %r" %
              shown["3D Shape"][2])

    hover(app, "3D Shape")
    app.wait_for('eval "box.editor.state.submenus"', lambda out: values(out) ==
                 ["create.shapes3d"], what="the submenu of 3D Shape open")
    shown = rows(app) if wait_row(app, "Torus") else {}
    kinds = values(app.exec('eval "box.editor.create_kinds.filter((k) -> { k.group == '
                            '\\"shapes3d\\" }).map((k) -> { k.title })"'))
    for title in kinds:
        app.check(title in shown and shown[title][1] == 1,
                  "the 3D Shape submenu has no item %s at level 1" % title)
    app.check(len(kinds) >= 15, "there are only %d 3D shapes" % len(kinds))
    app.capture("shapes3d", "box.editor.ui.camera")


def test_submenu_item_creates_entity(app):
    app.exec("edit.menu Create")
    hover(app, "3D Shape")
    click(app, "Torus")
    app.wait_for('eval "box.editor.state.active.name()"', '"torus"', what="the new torus")
    torus = parse_value(app.exec('eval "box.editor.state.active.path()"'))
    tube = parse_value(app.exec("get %s box.geometry.Torus.tube" % torus))
    app.check(abs(tube - 0.2) < 1e-5, "the tube of the torus is %s" % tube)
    app.check(app.exec('eval "box.editor.state.menu"') == '""', "the menu is still open")
    app.check(submenus(app) == [], "submenus are still open: %s" % submenus(app))


def test_hover_sibling_closes_submenu(app):
    app.exec("edit.menu Create")
    hover(app, "3D Shape")
    app.wait_for('eval "box.editor.state.submenus"', lambda out: values(out) ==
                 ["create.shapes3d"], what="the submenu of 3D Shape open")
    hover(app, "Light")
    app.wait_for('eval "box.editor.state.submenus"', lambda out: values(out) ==
                 ["create.lights"], what="the submenu of Light instead")
    app.wait_for("query box.editor.MenuRow", lambda out: "Torus" not in rows(app),
                 what="no rows of the 3D Shape submenu")
    hover(app, "Camera")
    app.wait_for('eval "box.editor.state.submenus"', lambda out: values(out) == [],
                 what="no submenu open")


def test_escape_closes_menu_and_submenus(app):
    app.exec("edit.menu Create")
    hover(app, "2D Shape")
    wait_row(app, "Star")
    app.exec("key_press Escape")
    app.wait_input()
    app.wait_for('eval "box.editor.state.menu"', '""', what="the menu closed")
    app.check(submenus(app) == [], "submenus are still open: %s" % submenus(app))
    app.check("Star" not in rows(app), "the rows of the submenu are left")


def test_context_menu_creates_child_from_nested_submenu(app):
    app.exec("edit.expand world")
    app.wait_for("query box.editor.TreeRow", lambda out: tree_row(app, "world.b") is not None,
                 what="the row of world.b")
    x, y = center(app, tree_row(app, "world.b"))
    app.exec("mouse_click right [%d, %d]" % (x, y))
    app.wait_input()
    hover(app, "Create Child")
    hover(app, "Light")
    app.wait_for('eval "box.editor.state.submenus"', lambda out: values(out) ==
                 ["create world.b", "create.lights world.b"], what="the nested submenu open")
    click(app, "Point Light")
    app.wait_for('eval "box.editor.state.active.path()"', '"world.b.point_light"',
                 what="the new point light under world.b")
    app.check(app.exec("get world.b.point_light box.light.PointLight.range") == "10",
              "the point light has no PointLight")
    app.check(app.exec('eval "box.editor.state.popup.count()"') == "0",
              "the context menu is still open")


def test_tall_submenu_stays_in_window(app):
    size = parse_value(app.exec("get window box.surface.Surface"))
    height = size.get("box.surface.Surface", size)["height"]
    for y in [height // 2 - 40, height // 2 + 40]:
        app.exec("edit.menu_close")
        app.exec("mouse_move [640, %d]" % y)
        app.wait_input()
        app.exec("edit.popup_named create")
        hover(app, "3D Shape")
        app.wait_for('eval "box.editor.state.submenus"', lambda out: values(out) ==
                     ["create.shapes3d"], what="the submenu of 3D Shape open")
        wait_row(app, "Torus")
        app.wait_input()
        for label, (entity, level, _) in rows(app).items():
            p = parse_value(app.exec("get %s box.transform.WorldTransform.position" % entity))
            top = parse_value(app.exec('eval "box.picking.project(box.editor.ui.view, '
                                       '{%g, %g, 0})"' % (p["x"], p["y"] + 12)))
            bottom = parse_value(app.exec('eval "box.picking.project(box.editor.ui.view, '
                                          '{%g, %g, 0})"' % (p["x"], p["y"] - 12)))
            top = top.get("ScreenPoint", top)
            bottom = bottom.get("ScreenPoint", bottom)
            app.check(top["y"] >= -0.5 and bottom["y"] <= height + 0.5,
                      "the row %s of a menu opened at %d is outside the window: %g to %g" %
                      (label, y, top["y"], bottom["y"]))


def test_every_kind_creates_entity(app):
    for kind in values(app.exec(KINDS)):
        out = app.exec("edit.create_kind %s" % kind)
        app.check(out not in ("", '"#0"', "0", '"0"'), "edit.create_kind %s created nothing: %s"
                  % (kind, out))
        errors = app.exec("logs error")
        app.check(errors == '""', "edit.create_kind %s logged %s" % (kind, errors))
    app.capture("kinds", "box.editor.ui.camera")


def test_unknown_kind_creates_nothing(app):
    before = parse_value(app.exec("ls"))
    try:
        out = app.exec("edit.create_kind no_such_kind")
        app.fail("edit.create_kind no_such_kind did not fail, it returned %s" % out)
    except Failure as e:
        app.check("Unknown kind of entity 'no_such_kind'" in (e.output or ""),
                  "edit.create_kind no_such_kind failed with %s" % e.output)
    app.check(parse_value(app.exec("ls")) == before, "edit.create_kind no_such_kind changed "
              "the root entities")
    status = parse_value(app.exec('eval "box.editor.state.status"'))
    app.check("no_such_kind" in str(status), "the status bar shows %r" % status)


def items(app):
    """The items of the open menus by label."""
    return {r["fields"][0]["value"]["box.editor.MenuRow"]["item"]["label"]:
            r["fields"][0]["value"]["box.editor.MenuRow"]["item"]
            for r in parse_value(app.exec("query box.editor.MenuRow"))}


def test_edit_menu_names_undo_and_redo(app):
    app.exec("edit.menu Edit")
    wait_row(app, "Undo")
    shown = items(app)
    app.check(not shown["Undo"]["enabled"] and not shown["Redo"]["enabled"],
              "undo and redo are enabled with an empty history: %s" % list(shown))
    app.exec("edit.menu_close")
    app.exec("edit.rename world.b c")
    app.exec("edit.menu Edit")
    wait_row(app, "Undo Rename b")
    shown = items(app)
    app.check(shown["Undo Rename b"]["enabled"], "Undo Rename b is not enabled")
    app.check("Redo" in shown and not shown["Redo"]["enabled"],
              "the Edit menu offers a redo: %s" % list(shown))
    app.exec("edit.undo")
    wait_row(app, "Redo Rename b")
    shown = items(app)
    app.check(shown["Redo Rename b"]["enabled"], "Redo Rename b is not enabled")
    app.check("Undo" in shown and not shown["Undo"]["enabled"],
              "the Edit menu offers an undo: %s" % list(shown))
    click(app, "Redo Rename b")
    app.wait_for('eval "box.editor.state.undo.count()"', "1", what="the redone rename")
    app.check(app.exec('eval "world.c != 0"') == "true", "the redo did not rename b to c")
