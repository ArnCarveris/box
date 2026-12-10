"""File management in the asset browser of the editor over the shell endpoints: the context menu
of the empty part of the browser makes scripts and folders, the context menu of a file or folder
renames, duplicates, deletes and copies its path, a rename is typed into the tile, and a script
can be included in the scene, which the scene script keeps when it is saved.

Every case runs in a fresh apps/boxrun process that opens the editor (--edit) on
test/assets/editor/scenes/scripted.flecs (named from the repository root), then works in a
project folder of its own that it makes under test/integration/out and removes again. Cases that
include a script open the scene scene.flecs of that folder, whose scripts are in its folder scene.
"""
import json
import os
import shutil
import tempfile

from box_client import Failure, parse_value

APP = "apps/boxrun"
ARGS = ["--edit", "test/assets/editor/scenes/scripted.flecs"]

ORDER = 'eval "box.editor.tree_order().map((e) -> { e.path() })"'

REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(
    __file__)))))

SCENE = """using box.transform
using box.camera
using box.view
using box.surface

window {
  Surface: {width: 1280, height: 720, vsync: true}
}

camera {
  Position: {0, 2, 6}
  Camera: {fov: 60, aspect_ratio: 1.7777778}
}

view {
  View: {
    camera: camera,
    clear: {enabled: true, color: {20, 20, 30, 255}}
  }
}
"""

BRICK = """using box.texture
using box.geometry

brick_tex {
  uv { nodes.Coords: {} }
  Graph: {output: uv, width: 64}
}

template Brick {
  Box: {1, 1, 1}
}
"""


def value(out):
    v = parse_value(out)
    return list(v.values())[0] if isinstance(v, dict) and len(v) == 1 else v


def state(app, member):
    return value(app.exec('eval "box.editor.state.%s"' % member))


def inner(row):
    """The value of the one component of a row of a query."""
    return list(row["fields"][0]["value"].values())[0]


def text_of(path):
    with open(os.path.join(REPO, path)) as f:
        return f.read()


def write(path, text):
    os.makedirs(os.path.dirname(os.path.join(REPO, path)), exist_ok=True)
    with open(os.path.join(REPO, path), "w") as f:
        f.write(text)


def exists(path):
    return os.path.exists(os.path.join(REPO, path))


def project():
    """Make an empty project folder, named from the repository root."""
    out = os.path.join(REPO, "test", "integration", "out")
    os.makedirs(out, exist_ok=True)
    return os.path.relpath(tempfile.mkdtemp(prefix="editor_files_", dir=out), REPO)


def remove(folder):
    shutil.rmtree(os.path.join(REPO, folder), ignore_errors=True)


def center(app, entity):
    p = parse_value(app.exec("get %s box.transform.WorldTransform.position" % entity))
    point = parse_value(app.exec('eval "box.picking.project(box.editor.ui.view, {%g, %g, 0})"' %
                                 (p["x"], p["y"])))
    point = point.get("ScreenPoint", point)
    return int(point["x"]), int(point["y"])


def browse(app, folder):
    app.exec("edit.asset_root %s" % folder)
    app.exec("edit.browse %s" % folder)
    app.wait_input()


def find_tile(app, path):
    out = app.wait_for("query box.editor.AssetTile", lambda out: any(
        inner(r)["asset"]["path"] == path for r in parse_value(out)),
        what="the tile of %s" % path)
    return [r["entity"] for r in parse_value(out) if inner(r)["asset"]["path"] == path][0]


def no_tile(app, path):
    app.wait_for("query box.editor.AssetTile", lambda out: not any(
        inner(r)["asset"]["path"] == path for r in parse_value(out)),
        what="no tile of %s" % path)


def area(app):
    out = app.wait_for("query box.editor.AssetGrid", lambda out: len(parse_value(out)) > 0,
                       what="the grid of the asset browser")
    return parse_value(out)[0]["entity"].rsplit(".", 1)[0]


def empty_point(app):
    """A point in the browser below its tiles."""
    entity = area(app)
    x, y = center(app, entity)
    h = value(app.exec("get %s box.layout.Bounds.height" % entity))
    return x, int(y + h / 2 - 10)


def rows(app):
    """The rows of the open menu by label."""
    return {inner(r)["item"]["label"]: (r["entity"], inner(r)["item"])
            for r in parse_value(app.exec("query box.editor.MenuRow"))}


def menu(app, x, y, label):
    """Open a context menu with a right click at a point and wait for one of its rows."""
    app.exec("mouse_click right [%d, %d]" % (x, y))
    app.wait_input()
    app.wait_for("query box.editor.MenuRow", lambda out: label in rows(app),
                 what="the menu row %s" % label)
    return rows(app)


def tile_menu(app, path, label):
    x, y = center(app, find_tile(app, path))
    return menu(app, x, y, label)


def pick(app, label):
    entity = rows(app)[label][0]
    x, y = center(app, entity)
    app.exec("mouse_click left [%d, %d]" % (x, y))
    app.wait_input()


def rename_input(app):
    out = app.wait_for("query box.editor.AssetRenameField", lambda out: len(parse_value(out)) == 1,
                       what="the rename field of a tile")
    entity = parse_value(out)[0]["entity"] + ".input"
    app.wait_for("get %s box.ui.TextEditStatus.focused" % entity, "true",
                 what="the focus in the rename field")
    return entity


def retype(app, text):
    """Replace the name in the rename field with text."""
    rename_input(app)
    app.exec("key_press End")
    for _ in range(40):
        app.exec("key_press Backspace")
    app.exec("key_type %s" % text)
    app.wait_input()


def wait_status(app, part):
    return app.wait_for('eval "box.editor.state.status"', lambda out: part in value(out),
                        what="a status with %r" % part)


def open_scene(app, folder):
    write(folder + "/scene.flecs", SCENE)
    write(folder + "/scene/brick.flecs", BRICK)
    app.exec("edit.open_scene %s/scene.flecs" % folder)
    app.wait_for('eval "box.editor.state.scene_file"',
                 lambda out: value(out) == folder + "/scene.flecs", what="the scene of the folder")
    app.wait_for('eval "box.editor.state.scene != 0"', "true", what="the scene loaded")
    browse(app, folder + "/scene")


def scene_code(app):
    return value(app.exec('eval "box.editor.script_code(box.editor.state.scene)"'))


def order(app):
    return value(app.exec(ORDER))


def wait_entity(app, name, what):
    app.wait_for(ORDER, lambda out: name in value(out), what=what)


def test_empty_area_menu_makes_scripts(app):
    folder = project()
    try:
        browse(app, folder)
        x, y = empty_point(app)
        shown = menu(app, x, y, "New Script")
        app.check("New Folder" in shown and "Refresh" in shown,
                  "the menu of the folder has %s" % sorted(shown))
        pick(app, "New Script")
        first = folder + "/untitled.flecs"
        app.wait_for('eval "box.editor.state.source_file"', lambda out: value(out) == first,
                     what="the new script in the script editor")
        app.check(exists(first) and text_of(first) == "", "untitled.flecs was not made empty")
        app.check(state(app, "asset_renaming") == first, "the new script is not renamed")
        find_tile(app, first)
        rename_input(app)

        app.exec("key_press Escape")
        app.wait_input()
        app.wait_for('eval "box.editor.state.asset_renaming"', lambda out: value(out) == "",
                     what="the rename ended by Escape")
        menu(app, x, y, "New Script")
        pick(app, "New Script")
        second = folder + "/untitled_2.flecs"
        app.wait_for('eval "box.editor.state.source_file"', lambda out: value(out) == second,
                     what="untitled_2.flecs in the script editor")
        app.check(exists(first), "the first script is gone")
    finally:
        remove(folder)


def test_create_button_makes_folder(app):
    folder = project()
    try:
        browse(app, folder)
        out = app.wait_for("query box.toolkit.IconButton", lambda out: any(
            inner(r)["command"] == "edit.asset_folder_popup" for r in parse_value(out)),
            what="the create button of the asset browser")
        button = [r["entity"] for r in parse_value(out)
                  if inner(r)["command"] == "edit.asset_folder_popup"][0]
        x, y = center(app, button)
        app.exec("mouse_click left [%d, %d]" % (x, y))
        app.wait_input()
        app.wait_for("query box.editor.MenuRow", lambda out: "New Folder" in rows(app),
                     what="the row New Folder")
        pick(app, "New Folder")
        made = folder + "/new_folder"
        app.wait_for('eval "box.editor.state.asset_renaming"', lambda out: value(out) == made,
                     what="the rename of the new folder")
        app.check(os.path.isdir(os.path.join(REPO, made)), "new_folder was not made")
        retype(app, "textures")
        app.exec("key_press Enter")
        app.wait_input()
        find_tile(app, folder + "/textures")
        app.check(os.path.isdir(os.path.join(REPO, folder, "textures")) and not exists(made),
                  "new_folder was not renamed to textures")
    finally:
        remove(folder)


def check_rename_in_view(app, path, stem):
    """Check that the tile of path is in the view of the browser and that its rename field has
    the focus with the name before the extension selected."""
    entity = rename_input(app)
    x, y = center(app, find_tile(app, path))
    ax, ay = center(app, area(app))
    h = value(app.exec("get %s box.layout.Bounds.height" % area(app)))
    app.check(ay - h / 2 <= y <= ay + h / 2,
              "the tile of %s at y %d is outside the browser from %d to %d" %
              (path, y, ay - h / 2, ay + h / 2))
    status = value(app.exec("get %s box.ui.TextEditStatus" % entity))
    app.check(status["anchor"] == 0 and status["caret"] == len(stem),
              "the rename field selects %d to %d, not %r" %
              (status["anchor"], status["caret"], stem))


def test_new_script_in_full_folder_is_shown_and_focused(app):
    folder = project()
    try:
        for i in range(60):
            write("%s/a%02d.flecs" % (folder, i), "")
        browse(app, folder)
        find_tile(app, folder + "/a00.flecs")
        app.exec("edit.asset_new_script %s" % folder)
        check_rename_in_view(app, folder + "/untitled.flecs", "untitled")
        app.exec("key_type brick")
        app.exec("key_press Enter")
        app.wait_input()
        app.wait_for('eval "box.editor.state.asset_renaming"', lambda out: value(out) == "",
                     what="the rename ended by Enter")
        app.check(exists(folder + "/brick.flecs") and not exists(folder + "/untitled.flecs"),
                  "typing into the rename field did not rename untitled.flecs to brick.flecs")
    finally:
        remove(folder)


def test_rename_and_duplicate_far_down_are_shown_and_focused(app):
    folder = project()
    try:
        for i in range(60):
            write("%s/a%02d.flecs" % (folder, i), "")
        browse(app, folder)
        find_tile(app, folder + "/a00.flecs")
        app.exec("edit.asset_rename_begin %s/a57.flecs" % folder)
        check_rename_in_view(app, folder + "/a57.flecs", "a57")
        app.exec("key_press Escape")
        app.wait_input()
        app.wait_for('eval "box.editor.state.asset_renaming"', lambda out: value(out) == "",
                     what="the rename ended by Escape")
        app.exec("edit.asset_rename_begin %s/a00.flecs" % folder)
        check_rename_in_view(app, folder + "/a00.flecs", "a00")
        app.exec("key_press Escape")
        app.wait_input()
        app.exec("edit.asset_duplicate %s/a59.flecs" % folder)
        check_rename_in_view(app, folder + "/a59_2.flecs", "a59_2")
        app.exec("key_type copy")
        app.exec("key_press Enter")
        app.wait_input()
        app.wait_for('eval "box.editor.state.asset_renaming"', lambda out: value(out) == "",
                     what="the rename of the copy ended by Enter")
        app.check(exists(folder + "/copy.flecs") and exists(folder + "/a59.flecs"),
                  "the copy of a59.flecs was not renamed to copy.flecs")
    finally:
        remove(folder)


def test_rename_keeps_extension_and_follows_script_editor(app):
    folder = project()
    try:
        browse(app, folder)
        app.exec("edit.asset_new_script %s" % folder)
        retype(app, "brick")
        app.exec("key_press Enter")
        app.wait_input()
        path = folder + "/brick.flecs"
        app.wait_for('eval "box.editor.state.asset_renaming"', lambda out: value(out) == "",
                     what="the rename ended by Enter")
        app.check(exists(path) and not exists(folder + "/untitled.flecs"),
                  "untitled.flecs was not renamed to brick.flecs")
        app.check(state(app, "source_file") == path, "the script editor still shows the old name")
        app.check(state(app, "asset") == path, "brick.flecs is not the chosen asset")
        find_tile(app, path)
        no_tile(app, folder + "/untitled.flecs")
    finally:
        remove(folder)


def test_rename_from_menu_and_blur_cancels(app):
    folder = project()
    try:
        write(folder + "/notes.flecs", "notes {}\n")
        browse(app, folder)
        tile_menu(app, folder + "/notes.flecs", "Rename")
        pick(app, "Rename")
        rename_input(app)
        retype(app, "other")
        x, y = empty_point(app)
        app.exec("mouse_click left [%d, %d]" % (x, y))
        app.wait_input()
        app.wait_for('eval "box.editor.state.asset_renaming"', lambda out: value(out) == "",
                     what="the rename ended by a click elsewhere")
        app.check(exists(folder + "/notes.flecs") and not exists(folder + "/other.flecs"),
                  "a rename that lost the focus renamed the file")
    finally:
        remove(folder)


def test_rename_to_taken_or_invalid_name_says_so(app):
    folder = project()
    try:
        write(folder + "/a.flecs", "a {}\n")
        write(folder + "/b.flecs", "b {}\n")
        browse(app, folder)
        app.exec("edit.asset_rename_begin %s/b.flecs" % folder)
        retype(app, "a")
        app.exec("key_press Enter")
        app.wait_input()
        wait_status(app, "There already is a a.flecs")
        app.check(state(app, "asset_renaming") == folder + "/b.flecs",
                  "the rename ended after a taken name")
        app.check(text_of(folder + "/a.flecs") == "a {}\n", "a.flecs was replaced")
        retype(app, "bad/name")
        app.exec("key_press Enter")
        app.wait_input()
        wait_status(app, "is not a file name")
        app.check(exists(folder + "/b.flecs"), "b.flecs was renamed")
    finally:
        remove(folder)


def test_duplicate_copies_file_and_folder(app):
    folder = project()
    try:
        write(folder + "/brick.flecs", BRICK)
        write(folder + "/tex/wood.flecs", "wood {}\n")
        browse(app, folder)
        tile_menu(app, folder + "/brick.flecs", "Duplicate")
        pick(app, "Duplicate")
        find_tile(app, folder + "/brick_2.flecs")
        app.check(text_of(folder + "/brick_2.flecs") == BRICK, "the copy has other text")
        tile_menu(app, folder + "/tex", "Duplicate")
        pick(app, "Duplicate")
        find_tile(app, folder + "/tex_2")
        app.check(text_of(folder + "/tex_2/wood.flecs") == "wood {}\n",
                  "the copy of the folder misses its file")
    finally:
        remove(folder)


def test_delete_asks_first(app):
    folder = project()
    try:
        write(folder + "/tex/wood.flecs", "wood {}\n")
        write(folder + "/old.flecs", "old {}\n")
        browse(app, folder)
        tile_menu(app, folder + "/old.flecs", "Delete")
        pick(app, "Delete")
        shown = app.wait_for("query box.editor.MenuRow", lambda out: "Cancel" in rows(app),
                             what="the question whether to delete")
        app.check(any(label.startswith("Delete old.flecs?") for label in rows(app)),
                  "the question does not name old.flecs: %s" % sorted(rows(app)))
        app.check(shown and exists(folder + "/old.flecs"), "old.flecs was deleted before an answer")
        pick(app, "Cancel")
        app.wait_for('eval "box.editor.state.popup.count()"', "0", what="the question closed")
        app.check(exists(folder + "/old.flecs"), "Cancel deleted old.flecs")

        app.exec("edit.edit_file %s/old.flecs" % folder)
        tile_menu(app, folder + "/old.flecs", "Delete")
        pick(app, "Delete")
        app.wait_for("query box.editor.MenuRow", lambda out: "Cancel" in rows(app),
                     what="the question whether to delete")
        pick(app, "Delete")
        no_tile(app, folder + "/old.flecs")
        app.check(not exists(folder + "/old.flecs"), "old.flecs is still there")
        app.check(state(app, "source_file") == "", "the script editor still shows old.flecs")

        tile_menu(app, folder + "/tex", "Delete")
        pick(app, "Delete")
        app.wait_for("query box.editor.MenuRow", lambda out: "Cancel" in rows(app),
                     what="the question whether to delete the folder")
        pick(app, "Delete")
        no_tile(app, folder + "/tex")
        app.check(not exists(folder + "/tex"), "the folder tex is still there")
    finally:
        remove(folder)


def test_copy_path(app):
    folder = project()
    try:
        write(folder + "/brick.flecs", BRICK)
        browse(app, folder)
        shown = tile_menu(app, folder + "/brick.flecs", "Copy Path")
        app.check("Open" in shown, "the menu of a file has no Open")
        pick(app, "Copy Path")
        wait_status(app, "Copied %s/brick.flecs" % folder)
    finally:
        remove(folder)


def test_menu_of_files_with_spaces(app):
    folder = project()
    try:
        write(folder + "/my scene.flecs", SCENE)
        write(folder + "/sub dir/my brick.flecs", BRICK)
        browse(app, folder)
        tile_menu(app, folder + "/sub dir", "Open Folder")
        pick(app, "Open Folder")
        app.wait_for('eval "box.editor.state.asset_dir"',
                     lambda out: value(out) == folder + "/sub dir", what="the folder sub dir")
        tile_menu(app, folder + "/sub dir/my brick.flecs", "Copy Path")
        pick(app, "Copy Path")
        wait_status(app, "Copied %s/sub dir/my brick.flecs" % folder)
        browse(app, folder)
        tile_menu(app, folder + "/my scene.flecs", "Open as Scene")
        pick(app, "Open as Scene")
        app.wait_for('eval "box.editor.state.scene_file"',
                     lambda out: value(out) == folder + "/my scene.flecs", what="my scene.flecs")
    finally:
        remove(folder)


def test_new_script_is_edited_saved_and_included(app):
    folder = project()
    try:
        open_scene(app, folder)
        app.exec("edit.asset_new_script %s/scene" % folder)
        retype(app, "glow")
        app.exec("key_press Enter")
        app.wait_input()
        path = folder + "/scene/glow.flecs"
        app.wait_for('eval "box.editor.state.source_file"', lambda out: value(out) == path,
                     what="glow.flecs in the script editor")

        out = app.wait_for("query box.ui.TextEdit", lambda out: any(
            inner(r)["multiline"] for r in parse_value(out)), what="the field of the script editor")
        code = [r["entity"] for r in parse_value(out) if inner(r)["multiline"]][0]
        x, y = center(app, code)
        app.exec("mouse_click left [%d, %d]" % (x, y))
        app.wait_input()
        app.exec('key_type "using box.texture\nglow_tex {\nuv { nodes.Coords: {} }\n'
                 'Graph: {output: uv, width: 64}\n}\n"')
        app.wait_input()
        app.exec("edit.script_apply_editor")
        wait_status(app, "Saved %s" % path)
        app.check("glow_tex" in text_of(path), "glow.flecs was not saved: %r" % text_of(path))
        app.check("glow_tex" not in order(app), "the scene has glow_tex before the include")

        shown = tile_menu(app, path, "Include in Scene")
        app.check(shown["Include in Scene"][1]["enabled"], "Include in Scene is not enabled")
        pick(app, "Include in Scene")
        wait_status(app, "Include glow.flecs")
        app.check("include scene/glow" in scene_code(app),
                  "the scene script does not include glow: %s" % scene_code(app))
        wait_entity(app, "glow_tex", "the graph glow_tex")

        shown = tile_menu(app, path, "Include in Scene")
        app.check(not shown["Include in Scene"][1]["enabled"],
                  "Include in Scene is enabled for an included script")
        app.check(not shown["Delete"][1]["enabled"] and not shown["Rename"][1]["enabled"],
                  "an included script can be deleted or renamed")
        app.exec("edit.menu_close")

        app.exec("edit.save")
        app.check("include scene/glow" in text_of(folder + "/scene.flecs"),
                  "the saved scene does not include glow")
        app.exec("edit.open_scene %s/scene.flecs" % folder)
        app.wait_for('eval "box.editor.state.scene != 0"', "true", what="the scene loaded again")
        wait_entity(app, "glow_tex", "the graph glow_tex after opening the saved scene")
    finally:
        remove(folder)


def test_script_next_to_scene_in_scenes_folder_can_be_included(app):
    folder = project()
    try:
        scenes = folder + "/scenes"
        path = scenes + "/main_textures.flecs"
        write(scenes + "/main.flecs", SCENE)
        write(path, BRICK.replace("brick_tex", "main_tex"))
        app.exec("edit.open_scene %s/main.flecs" % scenes)
        app.wait_for('eval "box.editor.state.scene != 0"', "true", what="the scene loaded")
        browse(app, scenes)
        shown = tile_menu(app, scenes + "/main.flecs", "Include in Scene")
        app.check(not shown["Include in Scene"][1]["enabled"],
                  "Include in Scene is enabled for the scene itself")
        app.exec("edit.menu_close")

        shown = tile_menu(app, path, "Include in Scene")
        app.check(shown["Include in Scene"][1]["enabled"],
                  "Include in Scene is not enabled for a script in the folder of the scene")
        pick(app, "Include in Scene")
        wait_status(app, "Include main_textures.flecs")
        app.check("include main_textures" in scene_code(app),
                  "the scene script does not include main_textures: %s" % scene_code(app))
        app.wait_for("ls", lambda out: "main_tex" in (parse_value(out) or []),
                     what="the graph main_tex")
        app.check(app.exec('eval "box.editor.includable(\\"%s\\")"' % path) == "false",
                  "main_textures.flecs can be included again")
    finally:
        remove(folder)


def test_template_of_script_not_in_scene_writes_include(app):
    folder = project()
    try:
        open_scene(app, folder)
        brick = folder + "/scene/brick.flecs"
        app.exec("script_load %s" % brick)
        app.exec("edit.asset_scan")
        app.check("include" not in scene_code(app), "the scene includes a script")
        app.exec("edit.asset_drop Brick template -1 -1")
        wait_entity(app, "brick", "the instance of Brick")
        app.check("include scene/brick" in scene_code(app),
                  "the scene does not include brick.flecs: %s" % scene_code(app))
        app.exec("edit.save")
        saved = text_of(folder + "/scene.flecs")
        app.check("include scene/brick" in saved and "Brick brick" in saved,
                  "the saved scene misses the include or the instance: %s" % saved)
    finally:
        remove(folder)


def test_save_keeps_script_changed_on_disk_and_saves_the_others(app):
    folder = project()
    try:
        open_scene(app, folder)
        wall = folder + "/scene/wall.flecs"
        roof = folder + "/scene/roof.flecs"
        write(wall, "using box.geometry\n\nwall {\n  Box: {1, 1, 1}\n}\n")
        write(roof, "using box.geometry\n\nroof {\n  Box: {1, 1, 1}\n}\n")
        app.exec("edit.asset_include %s" % roof)
        app.exec("edit.asset_include %s" % wall)
        wait_entity(app, "wall", "the entity of wall.flecs")
        wait_entity(app, "roof", "the entity of roof.flecs")
        app.exec('edit.set wall box.geometry.Box "" "{2, 2, 2}"')
        app.exec('edit.set roof box.geometry.Box "" "{3, 3, 3}"')
        changed = "using box.geometry\n\nwall {\n  Box: {5, 5, 5}\n}\n"
        write(wall, changed)

        try:
            out = app.exec("edit.save")
        except Failure as e:
            app.check("wall.flecs" in (e.output or "") and "changed on disk" in (e.output or ""),
                      "the failed save does not name wall.flecs: %s" % e.output)
        else:
            app.fail("saving over the changed wall.flecs did not fail: %s" % out)
        app.check("wall.flecs" in state(app, "status"), "the status is %s" % state(app, "status"))
        app.check(text_of(wall) == changed, "the save wrote over wall.flecs: %s" % text_of(wall))
        app.check("Box: {x: 3, y: 3, z: 3}" in text_of(roof), "roof.flecs was not saved: %s" %
                  text_of(roof))
        saved = text_of(folder + "/scene.flecs")
        app.check("include scene/roof" in saved and "include scene/wall" in saved,
                  "the scene was not saved: %s" % saved)
        app.check(value(app.exec('eval "box.command.commands.edit.unsaved()"')),
                  "the changes of wall.flecs are no longer unsaved")
    finally:
        remove(folder)


LAMP = """using box.transform
using box.light

lamp {
  Position: {0, 3, 0}
  PointLight: {intensity: 10, range: 8}
}
"""


def intensity(app):
    return value(app.exec("get lamp box.light.PointLight.intensity"))


def test_include_of_script_naming_what_it_does_not_include_says_so(app):
    scene = "test/assets/editor/scenes/dependent.flecs"
    materials = "test/assets/editor/scenes/dependent/materials.flecs"
    app.exec("edit.open_scene %s" % scene)
    app.wait_for('eval "box.editor.state.scene_file"', json.dumps(scene), what="the scene")
    app.wait_for('eval "box.editor.state.scene != 0"', "true", what="the scene loaded")
    before = scene_code(app)
    steps = value(app.exec('eval "box.editor.state.undo.count()"'))

    message = ("Cannot include materials.flecs: stone on line 6 of %s is not declared by the "
               "scene or by a script that materials.flecs includes" % materials)
    try:
        out = app.exec("edit.asset_include %s" % materials)
        app.fail("materials.flecs was included without the textures it names: %s" % out)
    except Failure as e:
        app.check(message in (e.output or ""), "the include failed without saying '%s': %s" %
                  (message, e.output))
        app.check("unresolved reference" not in (e.output or ""),
                  "the include failed with the error of the script: %s" % e.output)
    status = value(app.exec('eval "box.editor.state.status"'))
    app.check(status == message, "the status bar says %s" % status)
    app.check(scene_code(app) == before, "a refused include changed the scene: %s" %
              scene_code(app))
    app.check(value(app.exec('eval "box.editor.state.undo.count()"')) == steps,
              "a refused include added a step")
    app.check("Wall" not in (parse_value(app.exec("ls")) or []),
              "a refused include left the entities of materials.flecs")

    app.check(app.exec("edit.asset_include test/assets/editor/scenes/dependent/textures.flecs")
              == "true", "textures.flecs was not included")
    app.check(app.exec("edit.asset_include %s" % materials) == "true",
              "materials.flecs was not included after the textures it names")
    app.check("include dependent/materials" in scene_code(app),
              "the scene does not include materials: %s" % scene_code(app))


def test_changed_include_loads_again(app):
    folder = project()
    try:
        lamp = folder + "/scene/lamp.flecs"
        write(folder + "/scene.flecs", "include scene/lamp\n\n" + SCENE)
        write(lamp, LAMP)
        app.exec("edit.open_scene %s/scene.flecs" % folder)
        app.wait_for('eval "box.editor.state.scene != 0"', "true", what="the scene loaded")
        app.wait_for("get lamp box.light.PointLight.intensity", "10", what="the included lamp")

        write(lamp, LAMP.replace("intensity: 10", "intensity: 200"))
        app.wait_for("get lamp box.light.PointLight.intensity", "200",
                     what="the lamp of the changed file")

        app.exec('set box.app.FileWatch box.app.FileWatch "{interval: -1}"')
        write(lamp, LAMP.replace("intensity: 10", "intensity: 3000"))
        app.wait_frames(5)
        app.check(intensity(app) == 200, "the lamp changed while the watch was off")
        app.check(app.exec("edit.refresh") == "1", "edit.refresh did not load the lamp again")
        app.check(intensity(app) == 3000, "the lamp is %s after edit.refresh" % intensity(app))

        write(lamp, LAMP.replace("intensity: 10", "intensity: 40000"))
        app.exec("edit.revert")
        app.wait_for("get lamp box.light.PointLight.intensity",
                     lambda out: float(value(out)) == 40000,
                     what="the lamp of the file after edit.revert")
        app.check(value(app.exec("logs error")) == "", "errors: %s" % app.exec("logs error"))
    finally:
        remove(folder)
