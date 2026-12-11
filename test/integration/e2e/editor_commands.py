"""The commands of the editor over the shell endpoints, given arguments they do not take: an unknown
name, a viewport that does not exist, an entity that is not alive or a file that is not there.
Each fails with a message that says what is wrong, shows that message in the status bar and leaves
the editor as it was, so that the commands after it still work.

Every case runs in a fresh apps/boxrun process that opens the editor (--edit) on
test/assets/scenes/editor_tree.flecs (named from the repository root). Its entity world has the
children a (with a1, and a2 with a21), b, the prefab shape, the disabled entity off and an
anonymous entity, in that order.
"""
from box_client import Failure, parse_value

APP = "apps/boxrun"
ARGS = ["--edit", "test/assets/scenes/editor_tree.flecs"]

DEAD = "999999"


def value(out):
    v = parse_value(out)
    return list(v.values())[0] if isinstance(v, dict) and len(v) == 1 else v


def state(app, member):
    return value(app.exec('eval "box.editor.state.%s"' % member))


def fails(app, cmd, message):
    """Run a command that must fail, check that its error and the status bar say message."""
    try:
        out = app.exec(cmd)
    except Failure as e:
        app.check(message in (e.output or ""), "%s failed without saying '%s': %s" %
                  (cmd, message, e.output))
        status = state(app, "status")
        app.check(message in status, "the status bar does not say '%s' after %s: %s" %
                  (message, cmd, status))
        return
    app.fail("%s did not fail, it returned %s" % (cmd, out), cmd, out)


def exists(app, path):
    parent, _, _ = path.rpartition(".")
    return path in (parse_value(app.exec("ls %s" % parent)) or [])


def undo_count(app):
    return value(app.exec('eval "box.editor.state.undo.count()"'))


def test_tool_rejects_unknown_tool(app):
    app.exec("edit.tool move")
    fails(app, "edit.tool foo", "Unknown tool 'foo'")
    app.check(state(app, "tool") == "move", "a failed edit.tool changed the tool")
    for tool in ["select", "move", "rotate", "scale"]:
        app.check(value(app.exec("edit.tool %s" % tool)) == tool, "edit.tool %s failed" % tool)


def test_viewports_rejects_other_counts(app):
    app.exec("edit.viewports 2")
    for count in [0, 3, 5, -1]:
        fails(app, "edit.viewports %d" % count, "1, 2 or 4 viewports, not %d" % count)
        app.check(state(app, "viewports") == 2, "edit.viewports %d changed the layout" % count)
    for count in [1, 2, 4]:
        app.check(value(app.exec("edit.viewports %d" % count)) == count,
                  "edit.viewports %d failed" % count)


def test_maximize_rejects_missing_viewport(app):
    app.exec("edit.viewports 4")
    for view in [-2, 4, 7]:
        fails(app, "edit.maximize %d" % view, "No viewport %d" % view)
        app.check(state(app, "viewports") == 4, "edit.maximize %d changed the layout" % view)
    app.wait_frames(5)
    app.check(value(app.exec("edit.maximize 2")) == 1, "maximize after a failed one failed")
    app.check(state(app, "focus_view") == 2, "maximize did not focus the viewport")
    app.check(value(app.exec("edit.maximize 2")) == 4, "the maximized viewport did not restore")
    app.check(value(app.exec("edit.viewports 1")) == 1, "the layout no longer changes")


def test_view_commands_reject_missing_viewport(app):
    before = app.exec('eval "box.editor.state.cams"')
    for cmd in ["edit.view_use 9", "edit.orbit 4 1 1", "edit.pan -1 1 1", "edit.zoom 9 1",
                "edit.view_mode 9 top", "edit.view_axis 9 0 false", "edit.pick 9 10 10 false"]:
        fails(app, cmd, "No viewport")
    app.check(app.exec('eval "box.editor.state.cams"') == before,
              "a failed view command moved a camera")
    app.check(state(app, "view") == 0, "a failed view command changed the active viewport")


def test_view_mode_rejects_unknown_view(app):
    app.exec("edit.view_mode 0 top")
    fails(app, "edit.view_mode 0 sideways", "Unknown view 'sideways'")
    fails(app, "edit.view_axis 0 3 false", "No axis 3")
    fails(app, "edit.view_axis 0 -1 true", "No axis -1")
    app.check(value(app.exec('eval "box.editor.state.cams[0].mode"')) == "top",
              "a failed view command changed the view")
    app.check(value(app.exec("edit.view_axis 0 0 true")) == "left", "edit.view_axis failed")


def test_panel_commands_reject_unknown_panel(app):
    before = app.exec('eval "box.editor.state.panels"')
    for cmd in ["edit.tab nope", "edit.panel nope", "edit.panel_show nope",
                "edit.dock nope left", "edit.float_panel nope 100 100",
                "edit.panel_size nope 10 10", "edit.panel_popup nope"]:
        fails(app, cmd, "No panel 'nope'")
    app.check(app.exec('eval "box.editor.state.panels"') == before,
              "a failed panel command changed the panels")
    app.check(state(app, "popup") == [], "a failed edit.panel_popup opened a menu")
    app.check(value(app.exec("edit.tab assets")) == "assets", "edit.tab failed")


def test_dock_commands_reject_unknown_dock(app):
    before = app.exec('eval "box.editor.state.panels"')
    fails(app, "edit.dock script middle", "Unknown dock 'middle'")
    app.check(app.exec('eval "box.editor.state.panels"') == before,
              "a failed edit.dock changed the panels")
    width = state(app, "left_w")
    fails(app, "edit.resize middle 40", "Unknown dock 'middle'")
    app.check(state(app, "left_w") == width, "a failed edit.resize changed a dock")
    app.check(value(app.exec("edit.resize left 40")) == width + 40, "edit.resize failed")


def test_console_commands_reject_unknown_values(app):
    app.exec("edit.console_view output")
    app.exec("edit.console_level warning")
    fails(app, "edit.console_view lines", "Unknown console view 'lines'")
    fails(app, "edit.console_level errors", "Unknown level 'errors'")
    app.check(state(app, "console_view") == "output", "a failed console_view changed the view")
    app.check(state(app, "console_level") == "warning", "a failed console_level changed it")


def test_menu_commands_reject_unknown_menu(app):
    fails(app, "edit.menu Files", "Unknown menu 'Files'")
    app.check(state(app, "menu") == "", "a failed edit.menu opened a menu")
    fails(app, "edit.popup_named nope", "Unknown menu 'nope'")
    app.check(state(app, "popup") == [], "a failed edit.popup_named opened a menu")
    app.check(value(app.exec("edit.menu File")) == "File", "edit.menu failed")
    app.check(value(app.exec("edit.popup_named create")), "edit.popup_named create failed")


def test_entity_commands_reject_dead_entity(app):
    app.exec("edit.select world.a")
    app.exec("edit.expand world")
    expanded = app.exec('eval "box.editor.state.expanded"')
    steps = undo_count(app)
    for cmd in ["edit.select %s", "edit.select_toggle %s", "edit.expand %s",
                "edit.expand_all %s", "edit.select_range %s", "edit.rename %s foo",
                "edit.reparent %s 0", "edit.set %s box.transform.Position x 1",
                "edit.add %s box.transform.Position", "edit.remove %s box.transform.Position",
                "edit.reset %s box.transform.Position", "edit.copy_value %s box.transform.Position",
                "edit.reparent world.b %s"]:
        fails(app, cmd % DEAD, "No entity #%s" % DEAD)
    app.check(value(app.exec('eval "box.editor.state.active.path()"')) == "world.a",
              "a failed command changed the selection")
    app.check(app.exec('eval "box.editor.state.expanded"') == expanded,
              "a failed command changed what the hierarchy expands")
    app.check(undo_count(app) == steps, "a failed command added a step to the history")
    app.check(state(app, "txn_depth") == 0, "a failed command left a transaction open")


def test_select_path_rejects_missing_entity(app):
    app.exec("edit.select world.a")
    fails(app, "edit.select_path world.nope", "No entity world.nope")
    app.check(value(app.exec('eval "box.editor.state.active.path()"')) == "world.a",
              "a failed edit.select_path changed the selection")
    app.exec("edit.select_path world.b")
    app.check(value(app.exec('eval "box.editor.state.active.path()"')) == "world.b",
              "edit.select_path failed")


def test_select_nothing_still_works(app):
    app.exec("edit.select world.a")
    app.exec("edit.select 0")
    app.check(state(app, "selection") == [], "edit.select 0 did not clear the selection")


def test_create_rejects_unknown_kind(app):
    steps = undo_count(app)
    fails(app, "edit.create_kind blob", "Unknown kind of entity 'blob'")
    fails(app, "edit.create_in blob world", "Unknown kind of entity 'blob'")
    app.check(undo_count(app) == steps, "a failed create added a step to the history")
    app.check(state(app, "txn_depth") == 0, "a failed create left a transaction open")
    app.exec("edit.create_in box world.a")
    app.check(exists(app, "world.a.cube"), "edit.create_in failed after a failed one")


def test_create_rejects_parent_no_script_declares(app):
    steps = undo_count(app)
    fails(app, "edit.create_in box box.editor", "is not declared by a script")
    fails(app, "edit.create_in box %s" % DEAD, "No entity #%s" % DEAD)
    app.check(undo_count(app) == steps, "a failed create added a step to the history")
    app.check(state(app, "txn_depth") == 0, "a failed create left a transaction open")


def test_create_resolves_names_as_the_scene_does(app):
    made = value(app.exec('edit.create 0 tinted "Rgb: {1, 2, 3}"'))
    app.check(made == "tinted", "edit.create made %s" % made)
    app.check(value(app.exec("get tinted box.material.Rgb")) == {"r": 1, "g": 2, "b": 3},
              "tinted has %s" % app.exec("get tinted box.material.Rgb"))
    app.check("box.material.Rgb:" in value(app.exec(
        'eval "box.editor.script_code(box.editor.state.scene)"')), "the scene does not name Rgb")
    app.exec('edit.create 0 plain "box.material.Rgb: {4, 5, 6}\\nPosition: {1, 0, 0}\\nkid {\\n  Rgb: {7, 8, 9}\\n}"')
    app.check(value(app.exec("get plain.kid box.material.Rgb")) == {"r": 7, "g": 8, "b": 9},
              "the child of plain has no Rgb")
    try:
        app.exec('edit.create 0 broken "NoSuchComponent: {1}"')
        app.fail("edit.create of a component that does not exist did not fail")
    except Failure as e:
        app.check("NoSuchComponent" in (e.output or ""), "the error is %s" % e.output)


def test_add_named_rejects_unknown_component(app):
    steps = undo_count(app)
    fails(app, "edit.add_named world.a NoSuchComponent", "No component named NoSuchComponent")
    app.check(undo_count(app) == steps, "a failed edit.add_named added a step")
    app.exec("edit.add_named world.a Position")
    app.check(app.exec('eval "world.a.has(box.transform.Position)"') == "true",
              "edit.add_named failed after a failed one")


def test_component_commands_reject_what_is_not_there(app):
    steps = undo_count(app)
    fails(app, "edit.add world.b box.transform.Position", "world.b already has Position")
    fails(app, "edit.remove world.a box.transform.Position", "world.a has no Position")
    fails(app, "edit.reset world.a box.transform.Position", "world.a has no Position")
    fails(app, "edit.copy_value world.a box.transform.Position", "world.a has no Position")
    app.check(undo_count(app) == steps, "a failed component command added a step")
    app.check(state(app, "txn_depth") == 0, "a failed component command left a transaction")


def test_set_rejects_bad_value(app):
    steps = undo_count(app)
    try:
        app.exec("edit.set world.b box.transform.Position x nothing")
        app.fail("edit.set with a value that is not a number did not fail")
    except Failure as e:
        app.check("nothing" in (e.output or ""), "the error does not name the value: %s" %
                  e.output)
    app.check(undo_count(app) == steps, "a failed edit.set added a step")
    app.check(app.exec("get world.b box.transform.Position.x") == "0",
              "a failed edit.set changed the value")
    app.exec("edit.set world.b box.transform.Position x 3")
    app.check(app.exec("get world.b box.transform.Position.x") == "3", "edit.set failed")


def test_set_rejects_the_state_of_the_editor(app):
    steps = undo_count(app)
    fails(app, "edit.set box.editor.state box.transform.Position x 1",
          "not by a script of the scene")
    fails(app, "edit.create box.editor.state child \"box.transform.Position: {1, 0, 0}\"",
          "not by a script of the scene")
    app.check(undo_count(app) == steps, "a failed edit.set added a step")
    app.check(state(app, "txn_depth") == 0, "a failed edit.set left a transaction")
    app.exec("edit.set world.b box.transform.Position x 3")
    app.check(app.exec("get world.b box.transform.Position.x") == "3", "edit.set failed")


def test_set_takes_array_literals(app):
    app.exec('edit.create 0 field "box.world.Scatter: {extent: [10, 20]}"')
    app.check(value(app.exec("get field box.world.Scatter.extent")) == [10, 20],
              "the field has %s" % app.exec("get field box.world.Scatter.extent"))
    app.exec('edit.set field box.world.Scatter extent "[52, 150]"')
    app.check(value(app.exec("get field box.world.Scatter.extent")) == [52, 150],
              "the field has %s" % app.exec("get field box.world.Scatter.extent"))
    app.check("extent: [52, 150]" in value(app.exec(
        'eval "box.editor.script_code(box.editor.state.scene)"')), "the scene does not say [52, 150]")
    app.exec('edit.set field box.world.Scatter extent "[7]"')
    app.check(value(app.exec("get field box.world.Scatter.extent")) == [7, 0],
              "the field has %s" % app.exec("get field box.world.Scatter.extent"))
    app.exec('edit.set field box.world.Scatter extent "[]"')
    app.check(value(app.exec("get field box.world.Scatter.extent")) == [0, 0],
              "the field has %s" % app.exec("get field box.world.Scatter.extent"))
    fails(app, 'edit.set field box.world.Scatter extent "[1, 2, 3]"', "[1, 2, 3]")


def test_rename_rejects_bad_names(app):
    steps = undo_count(app)
    fails(app, 'edit.rename world.a "a b"', "'a b' is not a name")
    fails(app, "edit.rename world.a a.b", "'a.b' is not a name")
    fails(app, 'edit.rename world.a ""', "'' is not a name")
    fails(app, "edit.rename world.a b", "There already is an entity world.b")
    fails(app, "edit.rename box.editor foo", "is not declared by a script")
    app.check(undo_count(app) == steps, "a failed rename added a step")
    app.check(exists(app, "world.a.a1"), "a failed rename changed the scene")
    app.exec("edit.rename world.a c")
    app.check(exists(app, "world.c.a1"), "edit.rename failed after failed ones")


def test_reparent_rejects_moves_into_itself(app):
    steps = undo_count(app)
    fails(app, "edit.reparent world.a world.a", "cannot be moved into itself")
    fails(app, "edit.reparent world.a world.a.a2.a21", "cannot be moved into itself")
    fails(app, "edit.reparent box.editor world", "is not declared by a script")
    app.check(undo_count(app) == steps, "a failed reparent added a step")
    app.exec("edit.reparent world.b world.a")
    app.check(exists(app, "world.a.b"), "edit.reparent failed after failed ones")


def test_asset_commands_reject_missing_paths(app):
    app.exec("edit.browse test/assets/editor")
    fails(app, "edit.browse test/assets/nope", "No folder test/assets/nope")
    fails(app, "edit.asset_root test/nope", "No folder test/nope")
    fails(app, "edit.asset test/assets/nope.flecs", "No asset test/assets/nope.flecs")
    app.check(state(app, "asset_dir") == "test/assets/editor", "a failed browse changed it")
    app.check(state(app, "asset") == "", "a failed edit.asset chose an asset")


def test_browse_kind_rejects_unknown_kind(app):
    app.exec("edit.browse_kind image")
    fails(app, "edit.browse_kind images", "Unknown kind of asset 'images'")
    app.check(state(app, "asset_kind") == "image", "a failed browse_kind changed the kind")
    app.check(value(app.exec("edit.browse_kind all")) == "all", "edit.browse_kind all failed")


def test_scene_commands_reject_missing_and_existing_files(app):
    scene = state(app, "scene_file")
    fails(app, "edit.open_scene test/assets/nope.flecs", "No such file: test/assets/nope.flecs")
    fails(app, "edit.new_scene test/assets/scenes/editor_tree.flecs", "already exists")
    app.wait_frames(3)
    app.check(state(app, "scene_file") == scene, "a failed open changed the scene")
    app.check(state(app, "pending_scene") == "", "a failed open asked for a scene")
    app.check(exists(app, "world.a"), "a failed open closed the scene")


def test_undo_works_after_paste_of_code_with_error(app):
    app.exec("edit.create_in box world.a")
    app.check(exists(app, "world.a.cube"), "edit.create_in made no cube")
    steps = undo_count(app)
    app.exec('clipboard_set "broken : Nope"')
    try:
        app.exec("edit.paste")
        app.fail("pasting code with an error did not fail")
    except Failure:
        pass
    app.wait_frames(1)
    app.check(app.exec("edit.undo") == "true", "undo does nothing after the failed paste")
    app.check(not exists(app, "world.a.cube"), "undo did not take back the cube")
    app.check(undo_count(app) == steps - 1, "the failed paste added a step to the history")
    app.check(state(app, "txn_depth") == 0, "the failed paste left a transaction open")
