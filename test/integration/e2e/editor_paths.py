"""The editor opened on a scene named by an absolute path over the shell endpoints: it edits the
script it loaded from that path under the name of the file in the project, so that it shows the
settings of the scene and creates entities in it as it does for a scene named from the repository
root.

Every case runs in a fresh apps/boxrun process that opens the editor (--edit) on the absolute
path of test/assets/scenes/editor_scene.flecs, which declares only its own window. The Make Prefab
cases start apps of their own on a copy of test/assets/editor/scenes/houses.flecs in a folder they
make under test/integration/out and remove again: by its absolute path, and by its name without
.flecs from apps/boxrun, the folder bake3 run starts the app in.
"""
import json
import os
import shutil
import tempfile

from box_client import App, Failure, parse_value

APP = "apps/boxrun"
REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(
    __file__)))))
NAME = "test/assets/scenes/editor_scene.flecs"
SCENE = os.path.join(REPO, NAME)
ARGS = ["--edit", SCENE]
HOUSES = "test/assets/editor/scenes/houses.flecs"


def value(out):
    v = parse_value(out)
    return next(iter(v.values())) if isinstance(v, dict) and len(v) == 1 else v


def ev(app, expr):
    return value(app.exec("eval " + json.dumps(expr)))


def prefab_of(app, path):
    return ev(app, 'box.editor.prefab_of(%s) != 0 ? box.editor.prefab_of(%s).path() : ""' %
              (path, path))


def houses_copy():
    out = os.path.join(REPO, "test", "integration", "out")
    os.makedirs(out, exist_ok=True)
    folder = os.path.relpath(tempfile.mkdtemp(prefix="editor_paths_", dir=out), REPO)
    shutil.copy(os.path.join(REPO, HOUSES), os.path.join(REPO, folder, "town.flecs"))
    return folder


def start(app, args, cwd, name):
    guard = [arg for arg in app.args if arg == "--unguarded"]
    other = App(app.binary, guard + ["--edit", "--fail-on-error"] + args, log=app.log,
                timeout=app.timeout, out=app.out, prefix="%s.%s" % (app.prefix, name), cwd=cwd)
    other.start()
    other.wait_for('eval "box.editor.state.scene != 0"', "true", what="the scene script")
    return other


def make_prefab_with_dialog(app, file):
    app.check(ev(app, "box.editor.state.scene_file") == file,
              "the scene file is %s" % ev(app, "box.editor.state.scene_file"))
    app.check(ev(app, "box.app.App[box.app.App].scene") == file,
              "App.scene is %s" % ev(app, "box.app.App[box.app.App].scene"))
    app.check(ev(app, "box.editor.script_file(box.editor.state.scene)") == file,
              "the scene script is loaded from %s" %
              ev(app, "box.editor.script_file(box.editor.state.scene)"))

    app.exec("edit.prefab_make_ask house")
    app.wait_for('eval "box.editor.state.make_prefab_name"', '"House"', what="the proposed name")
    places = ev(app, "box.editor.prefab_places(house)")
    app.check(places and places[0] == file, "the dialog offers %s" % places)
    app.check(all(not os.path.isabs(p) for p in places), "the dialog offers %s" % places)
    app.check(ev(app, "box.editor.state.make_prefab_file") == file,
              "the dialog declares the prefab in %s" % ev(app, "box.editor.state.make_prefab_file"))

    app.exec("edit.prefab_ask_done")
    app.check(ev(app, "box.editor.state.make_prefab_target") == "", "the dialog is still open")
    app.check(prefab_of(app, "house") == "House", "house is no instance of House")
    code = ev(app, "box.editor.script_code(box.editor.state.scene)")
    app.check("@tree ChildOf\nprefab House {" in code and "house : House {" in code,
              "the scene script is %s" % code)

    app.exec("edit.save")
    with open(os.path.join(REPO, file)) as f:
        saved = f.read()
    app.check(saved.strip() == code.strip(), "the saved scene is %s" % saved)

    app.exec("edit.select window")
    app.exec("edit.open_scene %s" % json.dumps(os.path.join(REPO, file)))
    app.wait_for('eval "box.editor.state.scene != 0"', "true", what="the opened scene")
    app.check(ev(app, "box.editor.state.scene_file") == file,
              "the opened scene file is %s" % ev(app, "box.editor.state.scene_file"))
    app.check(prefab_of(app, "house") == "House", "house loaded as no instance of House")


def test_scene_by_absolute_path_is_edited(app):
    app.check(ev(app, "box.editor.state.scene_file") == NAME,
              "the scene file is %s" % ev(app, "box.editor.state.scene_file"))
    app.check(ev(app, "box.app.App[box.app.App].scene") == NAME,
              "App.scene is %s" % ev(app, "box.app.App[box.app.App].scene"))
    app.check(ev(app, "box.editor.state.scene != 0"), "the editor found no scene script")
    app.exec("edit.create_kind box")
    code = ev(app, "box.editor.script_code(box.editor.state.scene)")
    app.check("\ncube {" in code, "the box is not in the scene script: %s" % code)


def test_make_prefab_in_scene_by_absolute_path(app):
    folder = houses_copy()
    file = folder + "/town.flecs"
    other = None
    try:
        other = start(app, [os.path.join(REPO, file)], REPO, "absolute")
        make_prefab_with_dialog(other, file)
        other.quit()
    finally:
        if other:
            other.kill()
        shutil.rmtree(os.path.join(REPO, folder), ignore_errors=True)


def test_make_prefab_in_scene_named_from_app_folder(app):
    folder = houses_copy()
    file = folder + "/town.flecs"
    other = None
    try:
        other = start(app, [folder + "/town"], os.path.join(REPO, "apps", "boxrun"), "app_folder")
        make_prefab_with_dialog(other, file)
        other.quit()
    finally:
        if other:
            other.kill()
        shutil.rmtree(os.path.join(REPO, folder), ignore_errors=True)


def test_failed_make_prefab_shows_its_error(app):
    error = "'Two words' is not a name"
    app.exec("edit.create_kind box")
    app.exec("edit.prefab_make_ask cube")
    app.wait_for('eval "box.editor.lookup(\\"ui.screen.make_prefab.dialog.body.name.input\\") != 0"',
                 "true", what="the dialog")
    app.wait_input()
    app.exec("key_press End")
    for _ in range(8):
        app.exec("key_press Backspace")
    app.exec('key_type "Two words"')
    app.exec("key_press Enter")
    app.wait_input()
    app.wait_for('eval "box.editor.state.status"', lambda out: error in (value(out) or ""),
                 what="the error in the status bar")
    app.check(ev(app, "box.editor.state.status_failed") is True, "the status bar shows no error")
    app.check(ev(app, "box.editor.state.make_prefab_target") == "cube", "the dialog closed")
    app.check(prefab_of(app, "cube") == "", "cube became an instance")
    app.check(error in value(app.exec("logs error")), "the error is not logged")

    out = None
    try:
        out = app.exec("edit.prefab_ask_done")
    except Failure as e:
        app.check(error in (e.output or ""), "edit.prefab_ask_done failed with %s" % e.output)
    app.check(out is None, "edit.prefab_ask_done made a prefab named 'Two words': %s" % out)

    app.exec("edit.prefab_ask_name Cube")
    app.exec("edit.prefab_ask_done")
    app.check(ev(app, "box.editor.state.status_failed") is False, "the error is still shown")
    app.check(ev(app, "box.editor.state.make_prefab_target") == "", "the dialog is still open")
    app.check(prefab_of(app, "cube") == "Cube", "cube is no instance of Cube")
    app.quit()
