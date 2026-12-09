"""The command palette of the editor over the shell endpoints: Ctrl+Shift+P (Cmd+Shift+P) and the
Help menu open it over the workspace with its search focused, typing filters and ranks the
commands of the menus, of the keymap and the scenes of the asset index, the arrows move the
highlight, Enter or a click runs the command line of an entry like its menu item, and Escape or a
press next to it closes it.

Every case runs in a fresh apps/boxrun process that opens the editor (--edit) on
test/assets/scenes/editor_tree.flecs (named from the repository root), which declares its own
1280x720 window Surface and the entity world with the children a and b.
"""
from box_client import parse_value

APP = "apps/boxrun"
ARGS = ["--edit", "test/assets/scenes/editor_tree.flecs"]

OPEN = 'eval "box.editor.state.palette"'
AT = 'eval "box.editor.state.palette_at"'
TOP = 'eval "box.editor.state.palette_top"'
TITLES = 'eval "box.editor.palette_list().map((r) -> { r.entry.title })"'
FOCUSED = 'eval "box.ui.FocusStatus[box.ui.FocusStatus].focused"'
INPUT = "box.editor.ui.screen.palette.dialog.search.input"
SEARCH = "box.editor.ui.screen.body.left.dock.body.hierarchy.bar.search"
UNDO = 'eval "box.editor.state.undo.count()"'
STATUS = 'eval "box.editor.state.status"'
ERRORS = "logs error"


def values(out):
    value = parse_value(out)
    return list(value.values())[0] if isinstance(value, dict) else value


def center(app, entity):
    """Where an element of the editor is in the window."""
    p = parse_value(app.exec("get %s box.transform.WorldTransform.position" % entity))
    point = parse_value(app.exec('eval "box.picking.project(box.editor.ui.view, {%g, %g, 0})"' %
                                 (float(p["x"]), float(p["y"]))))
    point = point.get("ScreenPoint", point)
    return int(point["x"]), int(point["y"])


def lines(app):
    """The rows the palette shows by title: the row entity and the index of its entry."""
    result = {}
    for r in parse_value(app.exec("query box.editor.PaletteLine")):
        line = r["fields"][0]["value"]["box.editor.PaletteLine"]
        result[line["row"]["entry"]["title"]] = (r["entity"], line["index"])
    return result


def chord(app, key, modifier="Control"):
    app.exec("key_down %s" % modifier)
    app.exec("key_down Shift")
    app.exec("key_press %s" % key)
    app.exec("key_up Shift")
    app.exec("key_up %s" % modifier)
    app.wait_input()


def press(app, key):
    app.exec("key_press %s" % key)
    app.wait_input()


def wait_open(app):
    app.wait_for(OPEN, "true", what="the open palette")
    app.wait_for(FOCUSED, '"%s"' % INPUT, what="the focused search of the palette")


def type_query(app, text):
    app.exec("key_type %s" % text)
    app.wait_input()
    app.wait_for('eval "box.editor.state.palette_query"', '"%s"' % text, what="the query")


def no_errors(app):
    errors = app.exec(ERRORS)
    app.check(errors == '""', "the palette logged %s" % errors)


def test_shortcut_opens_palette(app):
    app.wait_for("query box.editor.TreeRow", lambda out: len(parse_value(out)) > 0,
                 what="the hierarchy")
    chord(app, "P")
    wait_open(app)
    wait_line = app.wait_for("query box.editor.PaletteLine", lambda out: len(parse_value(out))
                             == 12, what="a full page of rows")
    app.check(wait_line is not None, "the palette shows no rows")
    app.check(app.exec('eval "box.editor.state.playing"') == "false",
              "Ctrl+Shift+P ran Play")
    app.capture("open", "box.editor.ui.camera")

    type_query(app, "grid")
    chord(app, "P")
    app.wait_frames(5)
    app.check(app.exec(OPEN) == "true", "the key closed the open palette")
    app.check(app.exec('eval "box.editor.state.palette_query"') == '"grid"',
              "the key cleared the query of the open palette")

    press(app, "Escape")
    app.wait_for(OPEN, "false", what="the palette closed by Escape")
    chord(app, "P", "Meta")
    wait_open(app)
    no_errors(app)


def test_shortcut_works_from_focused_field(app):
    x, y = center(app, SEARCH + ".input")
    app.exec("mouse_click left [%d, %d]" % (x, y))
    app.wait_input()
    app.wait_for(FOCUSED, '"%s.input"' % SEARCH, what="the focused hierarchy search")
    chord(app, "P")
    wait_open(app)
    app.check(app.exec('eval "box.editor.state.filter"') == '""',
              "the key typed into the hierarchy search")

    press(app, "Escape")
    app.wait_for(OPEN, "false", what="the palette closed by Escape")
    app.wait_for(FOCUSED, '"%s.input"' % SEARCH, what="the focus back in the hierarchy search")
    no_errors(app)


def test_help_menu_opens_palette(app):
    app.exec("edit.menu Help")
    app.wait_for("query box.editor.MenuRow", lambda out: "Command Palette..." in out,
                 what="the Command Palette item")
    rows = {r["fields"][0]["value"]["box.editor.MenuRow"]["item"]["label"]: r["entity"]
            for r in parse_value(app.exec("query box.editor.MenuRow"))}
    item = parse_value(app.exec("get %s box.editor.MenuRow.item" % rows["Command Palette..."]))
    app.check(item["keys"] == "Ctrl+Shift+P", "the item shows the keys %r" % item["keys"])
    x, y = center(app, rows["Command Palette..."])
    app.exec("mouse_click left [%d, %d]" % (x, y))
    app.wait_input()
    wait_open(app)
    app.check(app.exec('eval "box.editor.state.menu"') == '""', "the Help menu is still open")
    no_errors(app)


def test_entries_come_from_menus_keymap_and_scenes(app):
    app.exec("edit.asset_root test/assets")
    titles = values(app.exec(TITLES))
    for title in ["File › Save", "Edit › Undo", "Create › Empty Entity",
                  "Create › 3D Shape › Sphere", "Create › Light › Point Light",
                  "View › Grid", "Window › Hierarchy", "Help › Keyboard Shortcuts",
                  "Selection › Select next in hierarchy", "Open Scene: editor_tree"]:
        app.check(title in titles, "the palette has no entry %s" % title)
    app.check(not any("Command Palette" in t for t in titles),
              "the palette lists itself")
    kinds = values(app.exec('eval "box.editor.create_kinds.map((k) -> { k.title })"'))
    for kind in kinds:
        app.check(any(t.startswith("Create ›") and t.endswith("› " + kind) for t in titles),
                  "the palette cannot create a %s" % kind)


def test_filter_ranks_matches(app):
    app.exec("edit.palette")
    wait_open(app)
    type_query(app, "sphere")
    titles = values(app.wait_for(TITLES, lambda out: len(values(out)) > 0, what="matches"))
    app.check(titles[0] == "Create › 3D Shape › Sphere", "the first match of sphere is %s" %
              titles[0])
    app.wait_for("query box.editor.PaletteLine",
                 lambda out: "Create › 3D Shape › Sphere" in lines(app), what="the Sphere row")
    marks = parse_value(app.exec("get %s box.editor.PaletteLine.row.marks" %
                                 lines(app)["Create › 3D Shape › Sphere"][0]))
    app.check(len(marks) == 6, "the row marks %s" % marks)
    app.capture("sphere", "box.editor.ui.camera")

    for _ in range(6):
        press(app, "Backspace")
    type_query(app, "pntlight")
    titles = values(app.exec(TITLES))
    app.check(titles[0] == "Create › Light › Point Light", "the first match of pntlight is %s"
              % titles[0])

    app.exec('edit.palette_filter "zzqqxx"')
    app.wait_for(TITLES, lambda out: values(out) == [], what="no matches")
    app.wait_for("query box.editor.PaletteLine", lambda out: parse_value(out) == [],
                 what="no rows")
    press(app, "Enter")
    app.check(app.exec(OPEN) == "true", "Enter without a match closed the palette")
    no_errors(app)


def test_keyboard_moves_highlight_with_wrap_and_scroll(app):
    app.exec("edit.palette")
    wait_open(app)
    count = len(values(app.exec(TITLES)))
    app.check(count > 12, "the palette has only %d entries" % count)
    press(app, "ArrowDown")
    press(app, "ArrowDown")
    app.wait_for(AT, "2", what="the third row highlighted")
    press(app, "ArrowUp")
    app.wait_for(AT, "1", what="the second row highlighted")
    press(app, "ArrowUp")
    press(app, "ArrowUp")
    app.wait_for(AT, str(count - 1), what="the highlight wrapped to the last row")
    app.wait_for(TOP, str(count - 12), what="the list scrolled to its end")
    app.wait_for("query box.editor.PaletteLine",
                 lambda out: max(i for _, i in lines(app).values()) == count - 1,
                 what="the last row shown")
    press(app, "ArrowDown")
    app.wait_for(AT, "0", what="the highlight wrapped to the first row")
    app.wait_for(TOP, "0", what="the list scrolled to its start")
    app.check(app.exec('eval "box.editor.state.selection.count()"') == "0",
              "the arrows changed the selection")
    no_errors(app)


def test_enter_runs_create_with_one_undo_step(app):
    before = int(app.exec(UNDO))
    app.exec("edit.palette")
    wait_open(app)
    type_query(app, "sphere")
    press(app, "Enter")
    app.wait_for(OPEN, "false", what="the palette closed")
    app.wait_for('eval "box.editor.state.active.name()"', '"sphere"', what="the new sphere")
    sphere = parse_value(app.exec('eval "box.editor.state.active.path()"'))
    app.check(app.exec('eval "%s != 0"' % sphere) == "true", "there is no entity %s" % sphere)
    app.check(int(app.exec(UNDO)) == before + 1, "the palette made %d undo steps" %
              (int(app.exec(UNDO)) - before))
    status = app.exec(STATUS)
    label = app.exec('eval "box.editor.state.undo.last().label"')

    app.exec("edit.undo")
    app.wait_for('eval "box.editor.root_lookup(\\"%s\\") != 0"' % sphere, "false",
                 what="the sphere undone")
    app.check(int(app.exec(UNDO)) == before, "the undo left %s steps" % app.exec(UNDO))

    app.exec("edit.menu_pick \"edit.create_kind sphere\"")
    app.wait_for(UNDO, str(before + 1), what="the sphere from the menu")
    app.check(app.exec(STATUS) == status, "the menu says %s, the palette %s" %
              (app.exec(STATUS), status))
    app.check(app.exec('eval "box.editor.state.undo.last().label"') == label,
              "the menu step is %s, the palette step %s" %
              (app.exec('eval "box.editor.state.undo.last().label"'), label))

    app.exec("edit.undo")
    app.exec("edit.palette")
    wait_open(app)
    titles = values(app.exec(TITLES))
    app.check(titles[0] == "Create › 3D Shape › Sphere", "the recent command is not first: %s"
              % titles[0])
    no_errors(app)


def test_click_runs_and_hover_highlights(app):
    app.exec("edit.palette")
    wait_open(app)
    type_query(app, "light")
    app.wait_for("query box.editor.PaletteLine", lambda out: "Create › Light › Point Light" in
                 lines(app), what="the Point Light row")
    entity, index = lines(app)["Create › Light › Point Light"]
    x, y = center(app, entity)
    app.exec("mouse_move [%d, %d]" % (x, y - 3))
    app.exec("mouse_move [%d, %d]" % (x, y))
    app.wait_input()
    app.wait_for(AT, str(index), what="the hovered row highlighted")
    app.exec("mouse_click left [%d, %d]" % (x, y))
    app.wait_input()
    app.wait_for(OPEN, "false", what="the palette closed")
    app.wait_for('eval "box.editor.state.active.name()"', '"point_light"',
                 what="the new point light")
    no_errors(app)


def test_escape_and_press_outside_close(app):
    app.exec("edit.palette")
    wait_open(app)
    type_query(app, "grid")
    press(app, "Escape")
    app.wait_for(OPEN, "false", what="the palette closed by Escape")
    app.check(app.exec('eval "box.editor.state.grid"') == "true", "Escape ran a command")

    app.exec("edit.palette")
    wait_open(app)
    app.check(app.exec('eval "box.editor.state.palette_query"') == '""',
              "the palette kept the query")
    app.exec("mouse_click left [40, 690]")
    app.wait_input()
    app.wait_for(OPEN, "false", what="the palette closed by a press next to it")
    app.check(app.exec('eval "box.editor.state.selection.count()"') == "0",
              "the press next to the palette reached the editor")
    no_errors(app)


def test_disabled_entry_cannot_run(app):
    before = app.exec('eval "box.command.commands.edit.scene_entities().count()"')
    app.exec("edit.palette")
    wait_open(app)
    type_query(app, "duplicate")
    app.wait_for("query box.editor.PaletteLine", lambda out: "Edit › Duplicate" in lines(app),
                 what="the Duplicate row")
    entity, index = lines(app)["Edit › Duplicate"]
    row = parse_value(app.exec("get %s box.editor.PaletteLine.row.entry" % entity))
    app.check(not row["enabled"], "Duplicate is enabled without a selection")
    app.exec("edit.palette_hover %d" % index)
    press(app, "Enter")
    app.check(app.exec(OPEN) == "true", "Enter on a disabled entry closed the palette")
    x, y = center(app, entity)
    app.exec("mouse_click left [%d, %d]" % (x, y))
    app.wait_input()
    app.check(app.exec(OPEN) == "true", "a click on a disabled entry closed the palette")
    app.check(app.exec("edit.palette_run %d" % index) == "false", "a disabled entry ran")
    app.check(app.exec('eval "box.command.commands.edit.scene_entities().count()"') == before,
              "a disabled entry changed the scene")
    app.check(app.exec(UNDO) == "0", "a disabled entry made an undo step")
    no_errors(app)
