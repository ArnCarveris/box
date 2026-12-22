"""The overlays of the editor in a window that was resized after it opened, over the shell
endpoints: the cover under a menu, the shade of the shortcuts dialog and the place a dragged
panel goes take the size the window has, not the size the scene asked for.

Every case runs in a fresh apps/boxrun process that opens the editor (--edit) on
test/assets/scenes/editor_tree.flecs (named from the repository root), which asks for a 1280x720
window. A resize is what a window reports when the user resizes it: the point size of its
box.surface.Status and the size of box.input.Input, here 1600x900.
"""
from box_client import parse_value

APP = "apps/boxrun"
ARGS = ["--edit", "test/assets/scenes/editor_tree.flecs"]

SCREEN = "box.editor.ui.screen"
OUTSIDE = (1550, 860)


def resize(app, width, height):
    app.exec('set window box.surface.Status "{point_width: %d, point_height: %d, window: true}"' %
             (width, height))
    app.exec('set $ box.input.Input "{size: {%d, %d}}"' % (width, height))
    app.wait_for("get %s box.layout.Bounds" % SCREEN,
                 lambda out: bounds(out) == (width, height), what="the resized workspace")


def bounds(out):
    value = parse_value(out)
    value = value.get("LayoutBounds", value)
    return round(value["width"]), round(value["height"])


def size_of(app, entity):
    return bounds(app.exec("get %s box.layout.Bounds" % entity))


def screen_point(app, x, y):
    point = parse_value(app.exec('eval "box.picking.project(box.editor.ui.view, {%g, %g, 0})"' %
                                 (x, y)))
    point = point.get("ScreenPoint", point)
    return round(point["x"]), round(point["y"])


def center(app, entity):
    """Where the center of an element of the editor is in the window."""
    p = parse_value(app.exec("get %s box.transform.WorldTransform.position" % entity))
    return screen_point(app, p["x"], p["y"])


def box_of(app, entity):
    """The left, top, right and bottom of an element in window points."""
    x, y = center(app, entity)
    w, h = size_of(app, entity)
    return x - w / 2, y - h / 2, x + w / 2, y + h / 2


def state(app, member):
    return parse_value(app.exec('eval "box.editor.state.%s"' % member))


def find(app, template, member, value):
    name = template if "." in template else "editor." + template
    for r in parse_value(app.exec("query box.%s" % name)):
        fields = r["fields"][0]["value"]
        if list(fields.values())[0].get(member) == value:
            return r["entity"]
    return None


def click(app, x, y, button="left"):
    app.exec("mouse_click %s [%d, %d]" % (button, x, y))
    app.wait_input()


def test_click_outside_closes_menu(app):
    resize(app, 1600, 900)
    menu = find(app, "Menu", "title", "Create")
    app.check(menu is not None, "the menu bar has no Create menu")
    click(app, *center(app, menu))
    app.wait_for('eval "box.editor.state.menu"', '"Create"', what="the open Create menu")
    cover = SCREEN + ".backdrop.cover"
    app.wait_for("get %s box.layout.Bounds" % cover, lambda out: bounds(out) == (1600, 872),
                 what="a cover of the window below the menu bar")
    app.capture("open", "box.editor.ui.camera")

    click(app, *OUTSIDE)
    app.wait_for('eval "box.editor.state.menu"', '""', what="the closed menu")
    app.check(app.exec('eval "box.editor.lookup(\\"ui.screen.backdrop.cover\\") != 0"') == "false",
              "the cover is left after the menu closed")


def test_click_outside_closes_context_menu(app):
    resize(app, 1600, 900)
    app.exec("edit.popup_named create")
    app.wait_for('eval "box.editor.state.popup.count()"', lambda out: parse_value(out) > 0,
                 what="the open context menu")
    app.wait_for("get %s.backdrop.cover box.layout.Bounds" % SCREEN,
                 lambda out: bounds(out) == (1600, 900), what="a cover of the whole window")
    click(app, *OUTSIDE)
    app.wait_for('eval "box.editor.state.popup.count()"', "0", what="the closed context menu")


def test_component_picker_closes(app):
    resize(app, 1600, 900)
    app.exec("edit.select world.a")
    app.wait_for("query box.toolkit.Button",
                 lambda out: find(app, "toolkit.Button", "label", "Add Component") is not None,
                 what="the Add Component button")
    button = find(app, "toolkit.Button", "label", "Add Component")

    click(app, *center(app, button))
    app.wait_for('eval "box.editor.state.adding"', "true", what="the open component picker")
    click(app, *OUTSIDE)
    app.wait_for('eval "box.editor.state.adding"', "false", what="a picker closed by a click")

    click(app, *center(app, button))
    app.wait_for('eval "box.editor.state.adding"', "true", what="the reopened component picker")
    app.exec("key_press Escape")
    app.wait_input()
    app.wait_for('eval "box.editor.state.adding"', "false", what="a picker closed by Escape")
    app.check(app.exec('eval "box.editor.state.selection.count()"') == "1",
              "Escape on the picker also deselected")

    click(app, *center(app, button))
    app.wait_for('eval "box.editor.state.adding"', "true", what="the picker opened again")
    app.exec("edit.menu Edit")
    app.wait_for('eval "box.editor.state.adding"', "false", what="a picker closed by a menu")


def test_click_inside_picker_keeps_it_open(app):
    app.exec("edit.select world.a")
    app.wait_for("query box.toolkit.Button",
                 lambda out: find(app, "toolkit.Button", "label", "Add Component") is not None,
                 what="the Add Component button")
    click(app, *center(app, find(app, "toolkit.Button", "label", "Add Component")))
    app.wait_for('eval "box.editor.state.adding"', "true", what="the open component picker")
    field = find(app, "toolkit.Field", "placeholder", "Search components")
    app.check(field is not None, "the picker has no search field")
    click(app, *center(app, field))
    app.exec("key_type Position")
    app.wait_input()
    app.check(app.exec('eval "box.editor.state.adding"') == "true",
              "a click in the picker closed it")


def test_shortcuts_dialog_fills_resized_window(app):
    resize(app, 1600, 900)
    app.exec("edit.shortcuts")
    shade = SCREEN + ".shortcuts.shade"
    app.wait_for("get %s box.layout.Bounds" % shade, lambda out: bounds(out) == (1600, 900),
                 what="a shade over the whole window")
    x, y = center(app, SCREEN + ".shortcuts.dialog")
    app.check(abs(x - 800) <= 1 and abs(y - 450) <= 1,
              "the dialog is centered at %d, %d" % (x, y))
    app.capture("dialog", "box.editor.ui.camera")

    click(app, *OUTSIDE)
    app.wait_for('eval "box.editor.state.shortcuts"', "false", what="the closed dialog")


def test_drop_hint_shows_dock_area(app):
    resize(app, 1600, 900)
    tab = find(app, "DockTab", "name", "inspector")
    app.check(tab is not None, "the inspector has no tab")
    x, y = center(app, tab)
    hint = SCREEN + ".hint"
    left, top, right, bottom = box_of(app, SCREEN + ".body")
    c_left, c_top, c_right, c_bottom = box_of(app, SCREEN + ".body.center")
    left_w = state(app, "left_w")
    right_w = state(app, "right_w")
    bottom_h = state(app, "bottom_h")

    app.exec("mouse_move [%d, %d]" % (x, y))
    app.exec("mouse_button left true")
    app.exec("mouse_sweep [%d, %d] [20, 450]" % (x, y))
    app.wait_input()
    app.wait_for('eval "box.editor.state.drag_zone"', '"left"', what="the left zone")
    app.wait_for("get %s box.layout.Bounds" % hint,
                 lambda out: bounds(out) == (round(left_w), round(bottom - top)),
                 what="a hint as tall as the body")
    h = box_of(app, hint)
    app.check(abs(h[0] - left) <= 1 and abs(h[1] - top) <= 1,
              "the left hint is at %s, the body at %s" % (h[:2], (left, top)))

    app.exec("mouse_sweep [20, 450] [1590, 450]")
    app.wait_input()
    app.wait_for('eval "box.editor.state.drag_zone"', '"right"', what="the right zone")
    app.wait_for("get %s box.layout.Bounds" % hint,
                 lambda out: bounds(out) == (round(right_w), round(bottom - top)),
                 what="a right hint as tall as the body")
    h = box_of(app, hint)
    app.check(abs(h[2] - right) <= 1, "the right hint ends at %g, the body at %g" % (h[2], right))
    app.capture("right", "box.editor.ui.camera")

    app.exec("mouse_sweep [1590, 450] [800, 870]")
    app.wait_input()
    app.wait_for('eval "box.editor.state.drag_zone"', '"bottom"', what="the bottom zone")
    app.wait_for("get %s box.layout.Bounds" % hint,
                 lambda out: bounds(out) == (round(c_right - c_left), round(bottom_h)),
                 what="a hint as wide as the center")
    h = box_of(app, hint)
    app.check(abs(h[0] - c_left) <= 1 and abs(h[3] - c_bottom) <= 1,
              "the bottom hint is at %s, the center at %s" % (h, (c_left, c_bottom)))

    app.exec("mouse_sweep [800, 870] [700, 300]")
    app.wait_input()
    app.wait_for('eval "box.editor.state.drag_zone"', '"float"', what="the float zone")
    app.wait_input()
    h = box_of(app, hint)
    app.exec("mouse_button left false")
    app.wait_input()
    slot = [p for p in state(app, "panels") if p["name"] == "inspector"][0]
    app.check(slot["dock"] == "float", "the inspector went to %s" % slot["dock"])
    app.check(abs(h[0] - slot["x"]) <= 1 and abs(h[1] - slot["y"]) <= 1,
              "the hint was at %s, the panel floats at %s" % (h[:2], (slot["x"], slot["y"])))


def test_drop_far_right_docks_in_resized_window(app):
    resize(app, 1600, 900)
    tab = find(app, "DockTab", "name", "hierarchy")
    x, y = center(app, tab)
    app.exec("mouse_drag left [%d, %d] [1500, 400]" % (x, y))
    app.wait_input()
    app.wait_for('eval "box.editor.state.panels.filter((p) -> { p.name == \\"hierarchy\\" })[0].dock"',
                 '"right"', what="the hierarchy docked right")

    tab = find(app, "DockTab", "name", "hierarchy")
    x, y = center(app, tab)
    app.exec("mouse_drag left [%d, %d] [1200, 400]" % (x, y))
    app.wait_input()
    app.wait_for('eval "box.editor.state.panels.filter((p) -> { p.name == \\"hierarchy\\" })[0].dock"',
                 '"float"', what="the hierarchy floating left of the right zone")
