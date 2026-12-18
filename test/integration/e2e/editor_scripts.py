"""The script editor of the editor over the shell endpoints: it is docked on the right, a single
click on a script in the asset browser shows it, a script the scene loaded is applied to the world
and a file no scene loaded is written by save.

Every case runs in a fresh apps/boxrun process that opens the editor (--edit) on
test/assets/editor/scenes/scripted.flecs (named from the repository root), which includes
scripted/lamp.flecs. Next to it is scripted/unused.flecs, which no scene loads. The asset browser
shows the assets under test/assets/editor.
"""
import math
import os
import shutil
import tempfile

from box_client import Failure, parse_value

APP = "apps/boxrun"
ARGS = ["--edit", "test/assets/editor/scenes/scripted.flecs"]

ROOT = "test/assets/editor"
FOLDER = ROOT + "/scenes/scripted"
LAMP = FOLDER + "/lamp.flecs"
UNUSED = FOLDER + "/unused.flecs"
SCENE = ROOT + "/scenes/scripted.flecs"
LAYERED = ROOT + "/scenes/layered.flecs"


def value(out):
    v = parse_value(out)
    return list(v.values())[0] if isinstance(v, dict) and len(v) == 1 else v


def state(app, member):
    return value(app.exec('eval "box.editor.state.%s"' % member))


def inner(row):
    """The value of the one component of a row of a query."""
    return list(row["fields"][0]["value"].values())[0]


def wait_state(app, member, expected, what):
    app.wait_for('eval "box.editor.state.%s"' % member, lambda out: value(out) == expected,
                 what=what)


def text_of(path):
    with open(path) as f:
        return f.read()


def center(app, entity):
    p = parse_value(app.exec("get %s box.transform.WorldTransform.position" % entity))
    point = parse_value(app.exec('eval "box.picking.project(box.editor.ui.view, {%g, %g, 0})"' %
                                 (p["x"], p["y"])))
    point = point.get("ScreenPoint", point)
    return int(point["x"]), int(point["y"])


def find_tile(app, path):
    out = app.wait_for("query box.editor.AssetTile", lambda out: any(
        inner(r)["asset"]["path"] == path
        for r in parse_value(out)), what="the tile of %s" % path)
    for r in parse_value(out):
        if inner(r)["asset"]["path"] == path:
            return r["entity"]
    return None


def extent(app, entity):
    """The top and bottom of an element in world units, y up."""
    y = parse_value(app.exec("get %s box.transform.WorldTransform.position" % entity))["y"]
    h = value(app.exec("get %s box.layout.Bounds.height" % entity))
    return y + h / 2, y - h / 2


def tile(app, path):
    """The tile of an asset in the asset browser, scrolled into view with the wheel."""
    entity = find_tile(app, path)
    area = entity.split(".grid.")[0]
    for i in range(50):
        top, bottom = extent(app, entity)
        view_top, view_bottom = extent(app, area)
        if top <= view_top + 0.5 and bottom >= view_bottom - 0.5:
            return entity
        step = value(app.exec("get %s box.toolkit.ScrollArea.step" % area))
        distance = bottom - view_bottom if bottom < view_bottom else top - view_top
        app.exec("mouse_move [%d, %d]" % center(app, area))
        app.exec("mouse_scroll 0 %g" % (distance / step))
        app.wait_input()
        app.wait_frames(2)
        entity = find_tile(app, path)
    app.fail("the tile of %s does not scroll into view" % path)
    return None


def click(app, entity, button="left"):
    x, y = center(app, entity)
    app.exec("mouse_click %s [%d, %d]" % (button, x, y))
    app.wait_input()


def browse(app, folder):
    app.exec("edit.asset_root %s" % ROOT)
    app.exec("edit.browse %s" % folder)
    app.wait_input()


def code_input(app):
    """The multiline field of the script editor."""
    out = app.wait_for("query box.ui.TextEdit", lambda out: any(
        inner(r)["multiline"] for r in parse_value(out)),
        what="the field of the script editor")
    for r in parse_value(out):
        if inner(r)["multiline"]:
            return r["entity"]
    return None


def shown(app):
    return value(app.exec("get %s box.ui.TextEdit.value" % code_input(app)))


def wait_shown(app, code, what):
    app.wait_for("get %s box.ui.TextEdit.value" % code_input(app),
                 lambda out: value(out) == code, what=what)


def type_at_end(app, text):
    """Type text after the last line of the script editor."""
    entity = code_input(app)
    x, y = center(app, entity)
    h = value(app.exec("get %s box.layout.Bounds.height" % entity))
    app.exec("mouse_click left [%d, %d]" % (x, y + h / 2 - 4))
    app.wait_input()
    app.exec("key_type \"%s\"" % text)
    app.wait_input()


def editor_button(app, label):
    out = app.wait_for("query box.toolkit.Button", lambda out: any(
        inner(r)["label"] == label and
        ".code." in r["entity"] for r in parse_value(out)), what="the button %s" % label)
    for r in parse_value(out):
        b = inner(r)
        if b["label"] == label and ".code." in r["entity"]:
            return r["entity"], b
    return None, None


def test_script_panel_docks_right(app):
    panels = state(app, "panels")
    slot = [p for p in panels if p["name"] == "script"]
    app.check(len(slot) == 1 and slot[0]["dock"] == "right",
              "the script panel is not docked right: %s" % slot)
    app.check(state(app, "tab_right") == "inspector", "the inspector is not the tab on the right")


def test_click_opens_loaded_script(app):
    browse(app, FOLDER)
    click(app, tile(app, LAMP))
    wait_state(app, "tab_right", "script", "the script tab on the right")
    app.check(value(app.exec('eval "box.editor.state.source.path()"')) ==
              "test.assets.editor.scenes.scripted.lamp\\.flecs",
              "the script editor does not show the script of lamp.flecs")
    app.check(state(app, "source_file") == "", "the script editor shows a file")
    app.check(state(app, "asset") == LAMP, "lamp.flecs is not the chosen asset")
    wait_shown(app, text_of(LAMP), "the code of lamp.flecs")


def test_click_opens_file_not_loaded(app):
    browse(app, FOLDER)
    click(app, tile(app, UNUSED))
    wait_state(app, "source_file", UNUSED, "the script editor showing unused.flecs")
    app.check(state(app, "tab_right") == "script", "the script tab is not shown")
    app.check(value(app.exec('eval "box.editor.state.source == 0"')) is True,
              "the script editor still shows a script")
    wait_shown(app, text_of(UNUSED), "the code of unused.flecs")
    _, save = editor_button(app, "Save")
    app.check(not save["enabled"], "Save is enabled before the code changed")


def test_click_on_scene_only_chooses_it(app):
    scene = value(app.exec('eval "box.editor.state.scene.path()"'))
    browse(app, ROOT + "/scenes")
    click(app, tile(app, SCENE))
    wait_state(app, "asset", SCENE, "the scene chosen")
    app.wait_input()
    app.check(state(app, "pending_scene") == "", "a click opens the scene")
    app.check(value(app.exec('eval "box.editor.state.scene.path()"')) == scene,
              "the scene changed after a click")
    app.check(state(app, "tab_right") == "inspector", "a click on a scene shows the script tab")


def test_click_again_keeps_changes(app):
    browse(app, FOLDER)
    click(app, tile(app, UNUSED))
    wait_shown(app, text_of(UNUSED), "the code of unused.flecs")
    type_at_end(app, "more {}")
    changed = text_of(UNUSED) + "more {}"
    wait_shown(app, changed, "the typed code")

    click(app, tile(app, UNUSED))
    app.wait_input()
    app.check(shown(app) == changed, "a click on the open file drops the changes")
    app.check(text_of(UNUSED) + "more {}" == changed, "the file was written without a save")


def test_switching_shows_other_script(app):
    browse(app, FOLDER)
    click(app, tile(app, UNUSED))
    wait_shown(app, text_of(UNUSED), "the code of unused.flecs")
    click(app, tile(app, LAMP))
    wait_shown(app, text_of(LAMP), "the code of lamp.flecs")
    app.check(state(app, "source_file") == "", "the file is still open")
    click(app, tile(app, UNUSED))
    wait_shown(app, text_of(UNUSED), "the code of unused.flecs again")
    app.check(value(app.exec('eval "box.editor.state.source == 0"')) is True,
              "the script of lamp.flecs is still open")


def test_using_in_a_scope_names_file_and_line(app):
    app.exec("edit.edit_line %s 1" % LAMP)
    wait_shown(app, text_of(LAMP), "the code of lamp.flecs")
    code = text_of(LAMP) + "\nspot {\n  using box.material\n}\n"
    line = code.split("\n").index("  using box.material") + 1
    try:
        app.exec('edit.script_edit_apply "%s"' % code.replace("\\", "\\\\")
                 .replace('"', '\\"').replace("\n", "\\n"))
        app.fail("applying a 'using' in a scope did not fail")
    except Failure as e:
        app.check("lamp.flecs: %d:" % line in (e.output or ""), "the error is %s" % e.output)
    rejected = state(app, "script_rejected")
    app.check(rejected.startswith("lamp.flecs: %d:" % line) and "root scope" in rejected,
              "the error is %r, not the 'using' on line %d of lamp.flecs" % (rejected, line))
    app.check(value(app.exec('eval "box.editor.error_line(box.editor.state.script_rejected)"'))
              == line, "the editor shows the error on another line than %d" % line)
    app.check(text_of(LAMP).count("using") == 2, "lamp.flecs was written")
    wait_shown(app, code, "the code that was rejected")


def test_save_writes_file(app):
    folder = tempfile.mkdtemp(prefix="box_editor_scripts.")
    try:
        path = os.path.join(folder, "notes.flecs")
        with open(path, "w") as f:
            f.write("first {}\n")
        app.exec("edit.edit_file %s" % path)
        wait_shown(app, "first {}\n", "the code of the file")
        type_at_end(app, "second {}")
        wait_shown(app, "first {}\nsecond {}", "the typed code")
        app.check(text_of(path) == "first {}\n", "the file was written before a save")

        entity, save = editor_button(app, "Save")
        app.check(save["enabled"], "Save is not enabled after the code changed")
        click(app, entity)
        app.wait_for('eval "box.editor.state.status"', lambda out: "Saved" in value(out),
                     what="the saved status")
        app.check(text_of(path) == "first {}\nsecond {}", "the file has %r" % text_of(path))
        app.wait_for("get %s box.toolkit.Button.enabled" % entity, "false",
                     what="Save disabled after the save")
    finally:
        shutil.rmtree(folder, ignore_errors=True)


def test_save_creates_missing_file(app):
    folder = tempfile.mkdtemp(prefix="box_editor_scripts.")
    try:
        path = os.path.join(folder, "new.flecs")
        app.exec("edit.edit_file %s" % path)
        wait_shown(app, "", "an empty editor")
        type_at_end(app, "made {}")
        entity, _ = editor_button(app, "Save")
        click(app, entity)
        app.wait_for('eval "box.editor.state.status"', lambda out: "Saved" in value(out),
                     what="the saved status")
        app.check(os.path.exists(path) and text_of(path) == "made {}",
                  "the file was not made with the code")
    finally:
        shutil.rmtree(folder, ignore_errors=True)


def test_save_to_folder_that_is_gone_says_so(app):
    folder = tempfile.mkdtemp(prefix="box_editor_scripts.")
    path = os.path.join(folder, "gone", "lost.flecs")
    try:
        app.exec("edit.edit_file %s" % path)
        type_at_end(app, "lost {}")
        entity, _ = editor_button(app, "Save")
        click(app, entity)
        app.wait_for('eval "box.editor.state.status"',
                     lambda out: "Cannot write" in value(out), what="the failed save")
        app.check(not os.path.exists(path), "the file was made")
        app.check(shown(app) == "lost {}", "the code was dropped after a failed save")
    finally:
        shutil.rmtree(folder, ignore_errors=True)


def test_revert_restores_file(app):
    browse(app, FOLDER)
    before = text_of(UNUSED)
    click(app, tile(app, UNUSED))
    wait_shown(app, before, "the code of unused.flecs")
    type_at_end(app, "more {}")
    wait_shown(app, before + "more {}", "the typed code")
    entity, revert = editor_button(app, "Revert")
    app.check(revert["enabled"], "Revert is not enabled after the code changed")
    click(app, entity)
    wait_shown(app, before, "the code of the file again")
    app.check(text_of(UNUSED) == before, "revert changed the file")


def test_apply_changes_loaded_script(app):
    browse(app, FOLDER)
    click(app, tile(app, LAMP))
    wait_shown(app, text_of(LAMP), "the code of lamp.flecs")
    type_at_end(app, "\nbulb {}")
    entity, apply = editor_button(app, "Apply")
    app.check(apply["enabled"], "Apply is not enabled after the code changed")
    click(app, entity)
    app.wait_for('eval "box.editor.state.undo.count()"', lambda out: value(out) >= 1,
                 what="the step of the applied code")
    app.wait_for('eval "box.editor.tree_order().map((e) -> { e.path() })"',
                 lambda out: "bulb" in value(out), what="the entity of the applied code")
    app.check("bulb" not in text_of(LAMP), "apply wrote lamp.flecs")


def test_apply_and_save_keep_final_newline(app):
    repo = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(
        os.path.abspath(__file__)))))
    out = os.path.join(repo, "test", "integration", "out")
    os.makedirs(out, exist_ok=True)
    folder = os.path.relpath(tempfile.mkdtemp(prefix="editor_scripts_", dir=out), repo)
    path = folder + "/scene.flecs"
    code = ("using box.surface\n\nwindow {\n  Surface: {width: 1280, height: 720, vsync: true}\n"
            "}\n\nfirst {}\n")
    try:
        with open(os.path.join(repo, path), "w") as f:
            f.write(code)
        app.exec("edit.open_scene " + path)
        wait_state(app, "scene_file", path, "the scene with a final newline")
        app.wait_for('eval "box.editor.tree_order().map((e) -> { e.path() })"',
                     lambda out: "first" in value(out), what="the entity of the scene")
        app.exec("edit.edit_script first")
        wait_shown(app, code, "the code of the scene with its final newline")
        field = code_input(app)
        x, y = center(app, field)
        h = value(app.exec("get %s box.layout.Bounds.height" % field))
        app.exec("mouse_click left [%d, %d]" % (x, y + h / 2 - 4))
        app.wait_input()
        app.exec("key_press Up")
        app.exec("key_press End")
        app.exec('key_type "\\nsecond {}"')
        app.wait_input()
        typed = value(app.wait_for("get %s box.ui.TextEdit.value" % field,
                                   lambda out: "second {}" in value(out), what="the typed code"))
        app.check(typed.endswith("second {}\n"), "the typed code is %r" % typed)
        entity, _ = editor_button(app, "Apply")
        click(app, entity)
        app.wait_for('eval "box.editor.tree_order().map((e) -> { e.path() })"',
                     lambda out: "second" in value(out), what="the entity of the applied code")
        app.exec("edit.save")
        app.wait_for('eval "box.editor.state.status"', lambda out: "Saved" in value(out),
                     what="the saved status")
        app.check(text_of(path) == typed, "the save wrote %r" % text_of(path))
    finally:
        app.exec("edit.open_scene " + SCENE)
        wait_state(app, "scene_file", SCENE, "scripted.flecs as the scene")
        shutil.rmtree(os.path.join(repo, folder), ignore_errors=True)


def test_open_as_scene_from_script_menu(app):
    browse(app, FOLDER)
    click(app, tile(app, UNUSED), "right")
    out = app.wait_for('eval "box.editor.state.popup.map((i) -> { i.label })"',
                       lambda out: "Open as Scene" in value(out), what="Open as Scene")
    app.check("Open" in value(out), "the menu has no Open item")
    row = app.wait_for("query box.editor.MenuRow", lambda out: any(
        inner(r)["item"]["label"] == "Open as Scene"
        for r in parse_value(out)), what="the row Open as Scene")
    click(app, [r["entity"] for r in parse_value(row)
                if inner(r)["item"]["label"] == "Open as Scene"][0])
    wait_state(app, "scene_file", UNUSED, "unused.flecs as the scene")


def test_script_opens_in_dock_it_was_moved_to(app):
    app.exec("edit.dock script bottom")
    app.exec("edit.tab assets")
    browse(app, FOLDER)
    click(app, tile(app, UNUSED))
    wait_state(app, "tab_bottom", "script", "the script tab at the bottom")
    app.check(state(app, "tab_right") == "inspector", "the right dock changed tab")
    wait_shown(app, text_of(UNUSED), "the code of unused.flecs")


def test_open_scene_unloads_scripts_of_scene(app):
    order = 'eval "box.editor.tree_order().map((e) -> { e.path() })"'
    app.wait_for(order, lambda out: "lamp" in value(out), what="the lamp of the included script")
    app.exec("edit.open_scene test/assets/editor/scenes/templated.flecs")
    wait_state(app, "scene_file", "test/assets/editor/scenes/templated.flecs",
               "templated.flecs as the scene")
    shown = value(app.wait_for(order, lambda out: "gate" in value(out),
                               what="the entities of templated.flecs"))
    app.check("lamp" not in shown, "the lamp of the included script is left: %s" % shown)
    scripts = [s["script"] for s in parse_value(app.exec("scripts"))]
    app.check(not any("scripted" in s for s in scripts),
              "the scripts of scripted.flecs are left: %s" % scripts)
    app.check(any("templated.post" in s for s in scripts),
              "the included script of templated.flecs is not loaded: %s" % scripts)


def test_open_scene_after_scene_with_derived_templates(app):
    order = 'eval "box.editor.tree_order().map((e) -> { e.path() })"'
    app.exec("edit.open_scene test/assets/editor/scenes/layered.flecs")
    app.wait_for(order, lambda out: "lever" in value(out), what="the lever of layered.flecs")
    app.exec("edit.open_scene " + SCENE)
    wait_state(app, "scene_file", SCENE, "scripted.flecs as the scene")
    shown = value(app.wait_for(order, lambda out: "lamp" in value(out),
                               what="the entities of scripted.flecs"))
    app.check("lever" not in shown, "the lever of layered.flecs is left: %s" % shown)
    scripts = [s["script"] for s in parse_value(app.exec("scripts"))]
    app.check(not any("layered" in s for s in scripts),
              "the scripts of layered.flecs are left: %s" % scripts)


def test_open_scene_keeps_game_paused(app):
    app.exec("edit.open_scene " + LAYERED)
    wait_state(app, "scene_file", LAYERED, "layered.flecs as the scene")
    app.wait_frames(3)
    paused = value(app.exec('eval "box.types.GameClock[box.types.GameClock].paused"'))
    app.check(paused is True, "the game runs after opening a scene: paused is %s" % paused)
    app.check(state(app, "playing") is False, "the editor plays after opening a scene")


def test_open_scene_views_from_its_camera(app):
    app.exec("edit.open_scene " + LAYERED)
    wait_state(app, "scene_file", LAYERED, "layered.flecs as the scene")

    def from_camera(out):
        c = value(out)
        cp = math.cos(c["pitch"])
        f = [-math.sin(c["yaw"]) * cp, math.sin(c["pitch"]), -math.cos(c["yaw"]) * cp]
        eye = [c["pivot"][k] - f[i] * c["distance"] for i, k in enumerate("xyz")]
        return all(abs(eye[i] - [8, 5, 3][i]) < 0.01 for i in range(3)) and \
            abs(c["yaw"] - 1.2) < 0.001 and abs(c["pitch"] + 0.5) < 0.001

    app.wait_for('eval "box.editor.state.cams[0]"', from_camera,
                 what="the view from the camera of layered.flecs")


def test_open_scene_lists_its_templates(app):
    files = 'eval "box.editor.state.asset_index.map((a) -> { a.kind + \\":\\" + a.file })"'
    layered = ROOT + "/scenes/layered/"
    app.wait_for(files, lambda out: len(value(out)) > 0, what="the assets")
    app.exec("edit.open_scene " + LAYERED)
    wait_state(app, "scene_file", LAYERED, "layered.flecs as the scene")
    app.wait_for(files, lambda out: "template:%slever.flecs" % layered in value(out) and
                 "template:%sswitch.flecs" % layered in value(out),
                 what="the templates of layered.flecs")
    app.exec("edit.open_scene " + SCENE)
    wait_state(app, "scene_file", SCENE, "scripted.flecs as the scene")
    app.wait_for(files, lambda out: not any(layered in f for f in value(out)),
                 what="no templates of layered.flecs")
