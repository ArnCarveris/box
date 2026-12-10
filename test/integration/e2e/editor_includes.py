import json
import os
import shutil
import tempfile
import time

from box_client import Failure, parse_value

APP = "apps/boxrun"
SCENE = "test/assets/editor/scenes/quarters.flecs"
ARGS = ["--edit", "--fail-on-error", SCENE]

REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(
    __file__)))))

QUARTERS = ["north", "south", "east", "west"]


def value(out):
    v = parse_value(out)
    return next(iter(v.values())) if isinstance(v, dict) and len(v) == 1 else v


def ev(app, expr):
    return value(app.exec("eval " + json.dumps(expr)))


def out_folder(prefix):
    out = os.path.join(REPO, "test", "integration", "out")
    os.makedirs(out, exist_ok=True)
    return os.path.relpath(tempfile.mkdtemp(prefix=prefix, dir=out), REPO)


def copy_scene():
    folder = out_folder("editor_includes_")
    shutil.copy(os.path.join(REPO, SCENE), os.path.join(REPO, folder, "quarters.flecs"))
    shutil.copytree(os.path.join(REPO, SCENE[:-len(".flecs")]),
                    os.path.join(REPO, folder, "quarters"))
    return folder


def open_scene(app, path, seconds=30):
    app.exec("edit.open_scene %s" % path)
    app.wait_for('eval "box.editor.state.scene_file"', json.dumps(path),
                 what="the open %s" % path, seconds=seconds)
    app.wait_for('eval "box.editor.state.scene != 0"', "true", what="the loaded scene",
                 seconds=seconds)


def text_of(path):
    with open(os.path.join(REPO, path)) as f:
        return f.read()


def scene_code(app):
    return ev(app, "box.editor.script_code(box.editor.state.scene)")


def script_of(app, entity):
    return ev(app, "box.command.commands.edit.declared_by(%s).path()" % entity)


def code_of(app, script):
    return ev(app, "flecs.script.shell.commands.script.script_text(%s)" % script)


def statement(app, path):
    return value(app.exec("script_source %s" % path))


def ls(app, path):
    return parse_value(app.exec("ls %s" % path)) or []


def last_step(app):
    return ev(app, "box.editor.state.undo.last().paths")


def stamps(folder, files):
    return {f: os.stat(os.path.join(REPO, folder, f)).st_mtime_ns for f in files}


def written(folder, mtimes):
    return sorted(f for f, t in mtimes.items()
                  if os.stat(os.path.join(REPO, folder, f)).st_mtime_ns != t)


def expect_only(app, script, scene, what):
    app.check(scene_code(app) == scene, "%s rewrote the scene script" % what)
    app.check(last_step(app) == [script], "%s changed the scripts %s, not only %s" %
              (what, last_step(app), script))


def test_edits_go_to_the_included_script_that_declares_the_entity(app):
    folder = copy_scene()
    try:
        open_scene(app, folder + "/quarters.flecs")
        scene = scene_code(app)
        scripts = {q: script_of(app, q) for q in QUARTERS}
        app.check(len(set(scripts.values())) == 4 and
                  ev(app, "box.editor.state.scene.path()") not in scripts.values(),
                  "the quarters are declared by %s" % scripts)

        app.exec('edit.set north.hall box.material.Rgb "" "{10, 20, 30}"')
        app.check("Rgb: {r: 10, g: 20, b: 30}" in statement(app, "north.hall"),
                  "the hall is %s" % statement(app, "north.hall"))
        expect_only(app, scripts["north"], scene, "setting a value")

        app.exec('edit.create north.hall lamp "Position: {0, 2, 0}"')
        app.check("north.hall.lamp" in ls(app, "north.hall"), "the hall has no lamp")
        app.check("lamp {" in code_of(app, scripts["north"]),
                  "the lamp is not in north.flecs: %s" % code_of(app, scripts["north"]))
        expect_only(app, scripts["north"], scene, "creating a child")

        app.exec("edit.delete_entity south.shed")
        app.check("south.shed" not in ls(app, "south"), "the shed is still there")
        app.check("shed" not in code_of(app, scripts["south"]),
                  "the shed is still in south.flecs: %s" % code_of(app, scripts["south"]))
        expect_only(app, scripts["south"], scene, "deleting")

        app.exec("edit.rename east.tower spire")
        app.check(ls(app, "east") == ["east.spire"], "east has %s" % ls(app, "east"))
        app.check("spire {" in code_of(app, scripts["east"]) and
                  "tower" not in code_of(app, scripts["east"]),
                  "the rename is not in east.flecs: %s" % code_of(app, scripts["east"]))
        expect_only(app, scripts["east"], scene, "renaming")

        app.exec('edit.set west.hut_2.walls box.material.Rgb "" "{1, 2, 3}"')
        app.check("Rgb: {r: 1, g: 2, b: 3}" in statement(app, "west.hut_2"),
                  "the override is %s" % statement(app, "west.hut_2"))
        expect_only(app, scripts["west"], scene, "overriding a value of a prefab")

        app.exec("edit.prefab_edit west.hut_1")
        app.exec('edit.set west.hut_1.roof box.material.Rgb "" "{90, 90, 200}"')
        app.check("Rgb: {r: 90, g: 90, b: 200}" in statement(app, "Hut.roof"),
                  "the prefab is %s" % statement(app, "Hut.roof"))
        app.check(value(app.exec("get west.hut_1.roof box.material.Rgb")) ==
                  {"r": 90, "g": 90, "b": 200}, "the roof of hut_1 did not change")
        expect_only(app, scripts["west"], scene, "editing a prefab")
        app.exec("edit.prefab_done")

        files = ["quarters.flecs"] + ["quarters/%s.flecs" % q for q in QUARTERS]
        mtimes = stamps(folder, files)
        app.check(value(app.exec("edit.save")) == 4, "the save did not save the four quarters")
        app.check(written(folder, mtimes) == sorted(files[1:]), "the save wrote %s" %
                  written(folder, mtimes))
        app.check(text_of(folder + "/quarters.flecs") == text_of(SCENE),
                  "the scene file changed: %s" % text_of(folder + "/quarters.flecs"))
        app.check("lamp {" in text_of(folder + "/quarters/north.flecs") and
                  "Rgb: {r: 10, g: 20, b: 30}" in text_of(folder + "/quarters/north.flecs"),
                  "north.flecs is %s" % text_of(folder + "/quarters/north.flecs"))
        app.check("shed" not in text_of(folder + "/quarters/south.flecs"),
                  "south.flecs is %s" % text_of(folder + "/quarters/south.flecs"))
        app.check("spire {" in text_of(folder + "/quarters/east.flecs"),
                  "east.flecs is %s" % text_of(folder + "/quarters/east.flecs"))
        app.check("Rgb: {r: 90, g: 90, b: 200}" in text_of(folder + "/quarters/west.flecs"),
                  "west.flecs is %s" % text_of(folder + "/quarters/west.flecs"))

        mtimes = stamps(folder, files)
        app.exec('edit.set east.spire box.transform.Position "" "{0, 4, 0}"')
        app.check(value(app.exec("edit.save")) == 1, "the save saved more than east.flecs")
        app.check(written(folder, mtimes) == ["quarters/east.flecs"], "the save wrote %s" %
                  written(folder, mtimes))
    finally:
        shutil.rmtree(os.path.join(REPO, folder), ignore_errors=True)


def test_edits_of_four_included_scripts_in_turn_leave_the_scene_alone(app):
    folder = copy_scene()
    try:
        open_scene(app, folder + "/quarters.flecs")
        scene = scene_code(app)
        targets = {"north": "north.hall", "south": "south.barn", "east": "east.tower",
                   "west": "west.hut_2"}
        scripts = {q: script_of(app, q) for q in QUARTERS}
        files = ["quarters.flecs"] + ["quarters/%s.flecs" % q for q in QUARTERS]
        mtimes = stamps(folder, files)

        for i in range(3):
            for q in QUARTERS:
                app.exec('edit.set %s box.transform.Position "" "{%d, 0, %d}"' %
                         (targets[q], i + 1, len(q)))
                expect_only(app, scripts[q], scene, "moving %s" % targets[q])
                app.check(ev(app, "%s[box.transform.Position].x" % targets[q]) == i + 1,
                          "%s did not move" % targets[q])

        app.check(written(folder, mtimes) == [], "editing wrote %s" % written(folder, mtimes))
        app.check(value(app.exec("edit.save")) == 4, "the save did not save the four quarters")
        app.check(written(folder, mtimes) == sorted(files[1:]), "the save wrote %s" %
                  written(folder, mtimes))
        for q in QUARTERS:
            text = text_of(folder + "/quarters/%s.flecs" % q)
            app.check("Position: {x: 3, z: %d}" % len(q) in text or
                      "Position: {3, 0, %d}" % len(q) in text,
                      "%s.flecs is %s" % (q, text))
    finally:
        shutil.rmtree(os.path.join(REPO, folder), ignore_errors=True)


def test_a_failed_apply_leaves_the_script_and_its_file_alone(app):
    folder = copy_scene()
    try:
        open_scene(app, folder + "/quarters.flecs")
        east = script_of(app, "east")
        before = code_of(app, east)
        rejected = "east {\n  tower {\n    Position: {0, 9, 0\n  }\n}\n"
        app.exec("edit.edit_script %s" % east)
        try:
            out = app.exec("edit.script_apply %s" % json.dumps(rejected))
        except Failure:
            out = "false"
        app.check(out == "false", "the apply of code with a syntax error returned %s" % out)
        app.check(code_of(app, east) == before,
                  "the failed apply changed east.flecs to %r" % code_of(app, east))
        app.check(ev(app, "box.editor.state.script_text") == rejected and
                  ev(app, "box.editor.state.script_edited"),
                  "the script editor does not keep the rejected code")

        files = ["quarters.flecs"] + ["quarters/%s.flecs" % q for q in QUARTERS]
        mtimes = stamps(folder, files)
        app.check(value(app.exec("edit.save")) == 0, "the save saved the rejected code")
        app.check(written(folder, mtimes) == [], "the save wrote %s" % written(folder, mtimes))
        app.check(text_of(folder + "/quarters/east.flecs") == text_of(SCENE[:-len(".flecs")] +
                  "/east.flecs"), "east.flecs is %s" % text_of(folder + "/quarters/east.flecs"))
    finally:
        shutil.rmtree(os.path.join(REPO, folder), ignore_errors=True)


def test_move_to_file_moves_the_declaration_to_another_script(app):
    folder = copy_scene()
    try:
        open_scene(app, folder + "/quarters.flecs")
        scene = scene_code(app)
        scripts = {q: script_of(app, q) for q in QUARTERS}
        north = code_of(app, scripts["north"])
        west = code_of(app, scripts["west"])
        undo = ev(app, "box.editor.state.undo.count()")
        labels = ev(app, "box.editor.entity_menu(square).map((i) -> { i.label })")
        app.check("Move to File" in labels, "the menu of square is %s" % labels)
        files = ev(app, 'box.editor.move_menu(\"square\").map((i) -> { i.label })')
        app.check(sorted(files) == ["east.flecs", "north.flecs", "south.flecs", "west.flecs"],
                  "square can be moved to %s" % files)

        app.exec("edit.move_to_file square %s/quarters/north.flecs" % folder)
        app.check(script_of(app, "square") == scripts["north"],
                  "square is declared by %s" % script_of(app, "square"))
        app.check("square {" not in scene_code(app), "square is still in the scene script")
        app.check("Rgb: {120, 120, 110}" in code_of(app, scripts["north"]),
                  "north.flecs is %s" % code_of(app, scripts["north"]))
        app.check(ev(app, "box.editor.state.undo.count()") == undo + 1,
                  "the move is not one step of the undo history")

        app.exec("edit.move_to_file east %s" % scripts["west"])
        app.check(script_of(app, "east") == scripts["west"] and
                  script_of(app, "east.tower") == scripts["west"],
                  "east and its tower are declared by %s and %s" %
                  (script_of(app, "east"), script_of(app, "east.tower")))
        app.check(value(app.exec("get east.tower box.transform.Position")) ==
                  {"x": 0, "y": 3, "z": 0}, "the tower moved")

        files = ["quarters.flecs"] + ["quarters/%s.flecs" % q for q in QUARTERS]
        mtimes = stamps(folder, files)
        app.check(value(app.exec("edit.save")) == 4, "the save did not save the four scripts")
        app.check(written(folder, mtimes) == ["quarters.flecs", "quarters/east.flecs",
                                              "quarters/north.flecs", "quarters/west.flecs"],
                  "the save wrote %s" % written(folder, mtimes))
        app.check("tower {" in text_of(folder + "/quarters/west.flecs") and
                  "tower" not in text_of(folder + "/quarters/east.flecs"),
                  "west.flecs is %s" % text_of(folder + "/quarters/west.flecs"))

        app.exec("edit.undo")
        app.exec("edit.undo")
        app.check(scene_code(app) == scene and code_of(app, scripts["north"]) == north and
                  code_of(app, scripts["west"]) == west, "undo did not restore the scripts")
        app.check(script_of(app, "square") == ev(app, "box.editor.state.scene.path()"),
                  "square is declared by %s after undo" % script_of(app, "square"))
    finally:
        shutil.rmtree(os.path.join(REPO, folder), ignore_errors=True)



def test_failed_prefab_declare_in_new_file_leaves_no_file(app):
    folder = out_folder("editor_includes_")
    scene = folder + "/posts.flecs"
    with open(os.path.join(REPO, scene), "w") as f:
        f.write("using box.transform\nusing box.geometry\n\nconst post_height: f32 = 2\n\n"
                "post {\n  Position: {0, post_height, 0}\n  Box: {1, 1, 1}\n}\n")
    try:
        open_scene(app, scene)
        code = scene_code(app)
        undo = ev(app, "box.editor.state.undo.count()")
        file = folder + "/parts/post.flecs"
        try:
            out = app.exec("edit.prefab_make post Post %s" % file)
        except Failure:
            out = None
        app.check(out is None, "declaring Post in %s did not fail: %s" % (file, out))
        app.check(not os.path.exists(os.path.join(REPO, folder, "parts")),
                  "the failed declare left %s" % os.listdir(os.path.join(REPO, folder)))
        app.check(scene_code(app) == code, "the failed declare changed the scene script")
        app.check(ev(app, "box.editor.state.undo.count()") == undo,
                  "the failed declare is a step of the undo history")
    finally:
        shutil.rmtree(os.path.join(REPO, folder), ignore_errors=True)


def test_delete_of_a_prefab_takes_its_annotation_along(app):
    folder = copy_scene()
    try:
        open_scene(app, folder + "/quarters.flecs")
        west = script_of(app, "west")
        app.exec("edit.edit_script %s" % west)
        shed = "@tree ChildOf\nprefab Shed {\n  Position: {0, 0, 0}\n}\n\n"
        app.check(app.exec("edit.script_apply %s" % json.dumps(
            code_of(app, west).replace("@tree ChildOf\nprefab Hut", shed +
                                       "@tree ChildOf\nprefab Hut"))) == "true",
                  "the apply of the shed failed")
        app.exec("edit.delete_entity Shed")
        code = code_of(app, west)
        app.check("Shed" not in code and code.count("@tree ChildOf") == 1 and
                  "@tree ChildOf\nprefab Hut" in code, "west.flecs is %s" % code)
    finally:
        shutil.rmtree(os.path.join(REPO, folder), ignore_errors=True)


def test_remove_finds_the_block_that_sets_the_component(app):
    folder = copy_scene()
    try:
        open_scene(app, folder + "/quarters.flecs")
        east = script_of(app, "east")
        app.exec("edit.edit_script %s" % east)
        code = code_of(app, east) + "\neast {\n  Rgb: {1, 2, 3}\n}\n"
        app.check(app.exec("edit.script_apply %s" % json.dumps(code)) == "true",
                  "the apply of the second block failed")
        app.exec("edit.remove east box.material.Rgb")
        app.check(not ev(app, "east.has(box.material.Rgb)"), "east still has Rgb")
        app.check("Rgb: {1, 2, 3}" not in code_of(app, east) and
                  "Position: {10, 0, 0}" in code_of(app, east),
                  "east.flecs is %s" % code_of(app, east))
    finally:
        shutil.rmtree(os.path.join(REPO, folder), ignore_errors=True)
