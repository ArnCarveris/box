"""Prefabs in the editor over the shell endpoints: Make Prefab turns a group into a
prefab with an instance of it in its place, Replace with Instance of turns copies of the group
into instances that keep their transform and their differences, editing the prefab in one of its
instances changes all of them, a value set for a part of an instance overrides the prefab until
it is reverted, and an instance unlinked from its prefab is a group again. Every change is one
step of the undo history, and a saved scene loads with the same prefab and instances.

Every case runs in a fresh apps/boxrun process that opens the editor (--edit) on
test/assets/editor/scenes/houses.flecs (named from the repository root): house, house_2 and
house_3 are groups with the parts walls and roof, made by duplicating house; house_3 is rotated,
has walls of another color and a chimney of its own. Cases that save open a copy of it in a
folder of their own that they make under test/integration/out and remove again. An error logged
in a case fails it (--fail-on-error).
"""
import json
import os
import shutil
import tempfile

from box_client import Failure, parse_value

APP = "apps/boxrun"
SCENE = "test/assets/editor/scenes/houses.flecs"
ARGS = ["--edit", "--fail-on-error", SCENE]

REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(
    __file__)))))

SCENE_VIEW = "box.editor.vp_0.views.scene_view"
CODE = 'eval "box.editor.script_code(box.editor.state.scene)"'
UNDO = 'eval "box.editor.state.undo.count()"'
HOUSES = ["house", "house_2", "house_3"]
PARTS = ["walls", "roof"]

PANES = """using box.transform
using box.camera
using box.view
using box.surface
using box.geometry
using box.material

window {
  Surface: {width: 1280, height: 720, vsync: true}
}

camera {
  Position: {0, 7, 20}
  Rotation: {-0.3, 0, 0}
  Camera: {fov: 60, aspect_ratio: 1.7777778}
}

view {
  View: {
    camera: camera,
    clear: {enabled: true, color: {20, 20, 30, 255}}
  }
}

@tree ChildOf
prefab Pane {
  Box: {1, 1, 0.1}
  Rgb: {180, 200, 220}
}
"""
CABIN = "Position: {2, 0, 0}\\nBox: {3, 2, 3}\\npane : Pane {\\n  Position: {0, 1, 1.5}\\n}"


def value(out):
    v = parse_value(out)
    return next(iter(v.values())) if isinstance(v, dict) and len(v) == 1 else v


def ev(app, expr):
    return value(app.exec("eval " + json.dumps(expr)))


def inner(row):
    return list(row["fields"][0]["value"].values())[0]


def code(app):
    return value(app.exec(CODE))


def undo_count(app):
    return int(app.exec(UNDO))


def statement(app, path):
    return value(app.exec("script_source %s" % path))


def prefab_of(app, path):
    return ev(app, 'box.editor.prefab_of(%s) != 0 ? box.editor.prefab_of(%s).path() : ""' %
              (path, path))


def color(app, path):
    return value(app.exec("get %s box.material.Rgb" % path))


def rounded(v):
    if isinstance(v, dict):
        return {k: rounded(x) for k, x in v.items()}
    if isinstance(v, list):
        return [rounded(x) for x in v]
    return round(v, 4) if isinstance(v, float) else v


def world(app, path):
    return rounded(value(app.exec("get %s box.transform.WorldTransform" % path)))


def worlds(app):
    return {"%s.%s" % (h, p): world(app, "%s.%s" % (h, p)) for h in HOUSES for p in PARTS}


def ls(app, path):
    return parse_value(app.exec("ls %s" % path)) or []


def center(app, entity):
    p = value(app.exec("get %s box.transform.WorldTransform.position" % entity))
    s = value(app.exec('eval "box.picking.project(box.editor.ui.view, {%g, %g, 0})"' %
                       (p["x"], p["y"])))
    return int(s["x"]), int(s["y"])


def click(app, entity):
    app.exec("mouse_click left [%d, %d]" % center(app, entity))
    app.wait_input()


def to_window(app, path, offset):
    """Where a point at an offset from an entity is in the window, in points."""
    p = value(app.exec("get %s box.transform.WorldTransform.position" % path))
    s = ev(app, "box.picking.project(%s, {%.6f, %.6f, %.6f})" % (
        SCENE_VIEW, p["x"] + offset[0], p["y"] + offset[1], p["z"] + offset[2]))
    r = ev(app, "box.editor.state.rects[0]")
    app.check(s["valid"], "%s is not in front of the camera" % path)
    return int(round(s["x"] + r["x"])), int(round(s["y"] + r["y"]))


def button(app, label, within=".inspector."):
    out = app.wait_for("query box.toolkit.Button", lambda out: any(
        inner(r)["label"] == label and within in r["entity"] for r in parse_value(out)),
        what="the button %s" % label)
    return [r["entity"] for r in parse_value(out)
            if inner(r)["label"] == label and within in r["entity"]][0]


def make(app, selection, name="House"):
    app.exec("edit.select_list [%s]" % ", ".join(selection))
    app.exec('edit.prefab_make_list [%s] %s ""' % (", ".join(selection), name))
    app.wait_for('eval "box.editor.prefab_users(%s)"' % name, str(len(selection)),
                 what="the instances of %s" % name)


def project(app):
    out = os.path.join(REPO, "test", "integration", "out")
    os.makedirs(out, exist_ok=True)
    folder = os.path.relpath(tempfile.mkdtemp(prefix="editor_prefabs_", dir=out), REPO)
    shutil.copy(os.path.join(REPO, SCENE), os.path.join(REPO, folder, "town.flecs"))
    open_scene(app, folder + "/town.flecs")
    return folder


def open_scene(app, path):
    app.exec("edit.open_scene %s" % path)
    app.wait_for('eval "box.editor.state.scene_file"', json.dumps(path), what="the open %s" % path)
    app.wait_for('eval "box.editor.state.scene != 0"', "true", what="the loaded scene")


def text_of(path):
    with open(os.path.join(REPO, path)) as f:
        return f.read()


def test_make_prefab_from_group(app):
    before = code(app)
    places = worlds(app)
    steps = undo_count(app)
    app.exec("edit.select house")
    items = [m["label"] for m in ev(app, "box.editor.entity_menu(house)")]
    app.check("Make Prefab..." in items, "the menu of house has no Make Prefab: %s" % items)

    app.exec("edit.prefab_make_ask house")
    app.wait_for('eval "box.editor.state.make_prefab_name"', '"House"', what="the proposed name")
    app.wait_for('eval "box.editor.lookup(\\"ui.screen.make_prefab.dialog.body.name.input\\") != 0"',
                 "true", what="the dialog")
    app.wait_input()
    app.exec("key_press End")
    for _ in range(8):
        app.exec("key_press Backspace")
    app.exec('key_type "Cottage"')
    app.exec("key_press Enter")
    app.wait_input()
    app.wait_for('eval "box.editor.state.make_prefab_target"', '""', what="the closed dialog")

    scene = code(app)
    app.check("@tree ChildOf\nprefab Cottage {\n  walls {" in scene,
              "the scene does not declare the prefab Cottage: %s" % scene)
    app.check(scene.index("prefab Cottage") < scene.index("house : Cottage {"),
              "house is not an instance of Cottage after the prefab: %s" % scene)
    app.check(statement(app, "house") == "house : Cottage {\n  Position: {-6, 0, 0}\n}",
              "the statement of house is %r" % statement(app, "house"))
    app.check(prefab_of(app, "house") == "Cottage", "house is no instance of Cottage")
    app.check(sorted(ls(app, "house")) == ["house.roof", "house.walls"],
              "the parts of house are %s" % ls(app, "house"))
    app.check(worlds(app) == places, "the parts moved: %s" % worlds(app))
    app.check(ev(app, "box.editor.state.active.path()") == "house", "house is not selected")
    app.check(undo_count(app) == steps + 1, "making the prefab took %d steps" %
              (undo_count(app) - steps))

    app.exec("edit.undo")
    app.check(code(app) == before, "undo left %s" % code(app))
    app.check(prefab_of(app, "house") == "", "house is still an instance after undo")
    app.exec("edit.redo")
    app.check(prefab_of(app, "house") == "Cottage", "redo did not make house an instance")
    app.check(worlds(app) == places, "the parts moved after redo: %s" % worlds(app))


def test_replace_duplicates_with_instances(app):
    places = worlds(app)
    chimney = world(app, "house_3.chimney")
    make(app, ["house"])
    after_make = code(app)
    steps = undo_count(app)

    app.exec("edit.select_list [house_2, house_3]")
    items = [m["label"] for m in ev(app, 'box.editor.submenu_items("prefabs")')]
    app.check(items == ["House"], "the prefabs to replace with are %s" % items)
    app.exec("edit.prefab_replace House")

    for h in HOUSES:
        app.check(prefab_of(app, h) == "House", "%s is no instance of House" % h)
    app.check(statement(app, "house_2") == "house_2 : House {\n  Position: {0, 0, 0}\n}",
              "the statement of house_2 is %r" % statement(app, "house_2"))
    app.check(statement(app, "house_3") ==
              "house_3 : House {\n  Position: {6, 0, 0}\n  Rotation: {0, 0.5, 0}\n"
              "  walls {\n    Rgb: {120, 140, 200}\n  }\n  chimney {\n    Position: {1, 3, 1}\n"
              "    Box: {0.5, 1, 0.5}\n    Rgb: {90, 90, 90}\n  }\n}",
              "the statement of house_3 is %r" % statement(app, "house_3"))
    app.check(worlds(app) == places, "the parts moved: %s" % worlds(app))
    app.check(world(app, "house_3.chimney") == chimney, "the chimney moved")
    app.check(color(app, "house_3.walls") == {"r": 120, "g": 140, "b": 200},
              "the walls of house_3 lost their color: %s" % color(app, "house_3.walls"))
    app.check(undo_count(app) == steps + 1, "replacing took %d steps" % (undo_count(app) - steps))

    app.exec("edit.undo")
    app.check(code(app) == after_make, "undo left %s" % code(app))
    app.check(prefab_of(app, "house_3") == "", "house_3 is still an instance after undo")


def test_edit_prefab_in_instance(app):
    make(app, HOUSES)
    app.exec("edit.select house_2")
    app.exec("edit.frame")
    app.wait_input()
    x, y = to_window(app, "house_2.walls", (1.2, 0.4, 1.9))
    app.exec("mouse_click left [%d, %d]" % (x, y))
    app.exec("mouse_click left [%d, %d]" % (x, y))
    app.wait_input()
    app.wait_for('eval "box.editor.state.prefab_edit"', '"House"', what="editing House")
    app.check(ev(app, "box.editor.state.prefab_host") == "house_2",
              "House is edited in %s" % ev(app, "box.editor.state.prefab_host"))
    app.wait_for("query box.editor.PrefabBanner", lambda out: len(parse_value(out) or []) > 0,
                 what="the banner of the edited prefab")
    instances = {h: statement(app, h) for h in HOUSES}

    app.exec('edit.set house_2.roof box.material.Rgb "" "{10, 20, 30}"')
    for h in HOUSES:
        app.check(color(app, h + ".roof") == {"r": 10, "g": 20, "b": 30},
                  "the roof of %s is %s" % (h, color(app, h + ".roof")))
    app.check("Rgb: {10, 20, 30}" in statement(app, "House.roof"),
              "the prefab has %s" % statement(app, "House.roof"))

    active = ev(app, "box.editor.state.active.path()")
    made = value(app.exec('edit.create house_2 door "Box: {1, 2, 0.2}"'))
    for h in HOUSES:
        app.check("%s.door" % h in ls(app, h), "%s has no door: %s" % (h, ls(app, h)))
    app.check(made == "House.door", "edit.create made %s, not the part of House" % made)
    app.check(ev(app, "box.editor.state.active.path()") == active,
              "edit.create changed the selection")
    app.check({h: statement(app, h) for h in HOUSES} == instances,
              "editing the prefab changed the instances in the scene")

    steps = undo_count(app)
    app.check(value(app.exec("edit.delete_entity house_2.door")) == 1,
              "edit.delete_entity did not delete the door")
    for h in HOUSES:
        app.check("%s.door" % h not in ls(app, h), "%s kept its door" % h)
    app.check(undo_count(app) == steps + 1, "deleting the door took more than one step")
    app.exec("edit.undo")
    for h in HOUSES:
        app.check("%s.door" % h in ls(app, h), "undo did not bring back the door of %s" % h)

    tex = value(app.exec("edit.texture_new_graph house_2.walls albedo"))
    app.exec("edit.texture_assign house_2.roof normal %s" % tex)
    app.check("albedo: %s" % tex in statement(app, "House.walls"),
              "the walls of House have %s" % statement(app, "House.walls"))
    app.check("normal: %s" % tex in statement(app, "House.roof"),
              "the roof of House has %s" % statement(app, "House.roof"))
    app.check(ev(app, "house_3.roof[box.material.PbrTextures].normal.path()") == tex,
              "the roof of house_3 does not have the texture of House")
    app.check({h: statement(app, h) for h in HOUSES} == instances,
              "a texture of the prefab changed the instances in the scene")
    app.exec("edit.undo")
    app.exec("edit.undo")
    app.check("PbrTextures" not in statement(app, "House.walls"),
              "undo left the texture of the walls of House")

    click(app, button(app, "Done", ".editing."))
    app.wait_for('eval "box.editor.state.prefab_edit"', '""', what="the end of editing House")
    app.exec("edit.undo")
    for h in HOUSES:
        app.check("%s.door" % h not in ls(app, h), "undo left the door of %s" % h)
    app.check(color(app, "house_3.roof") == {"r": 10, "g": 20, "b": 30},
              "undo of the door took back the roof")


def test_override_and_revert(app):
    make(app, HOUSES)
    app.exec("edit.select house.walls")
    app.exec('edit.set house.walls box.material.Rgb "" "{1, 2, 3}"')
    app.check(statement(app, "house") ==
              "house : House {\n  Position: {-6, 0, 0}\n  walls {\n    Rgb: {r: 1, g: 2, b: 3}\n"
              "  }\n}", "the override is %r" % statement(app, "house"))
    app.check(color(app, "house_2.walls") == {"r": 200, "g": 180, "b": 150},
              "the override changed house_2")
    app.check(ev(app, "box.editor.prefab_status(house.walls, box.material.Rgb)") == "overridden",
              "the color of the walls is not overridden")
    app.check(ev(app, "box.editor.prefab_status(house.walls, box.geometry.Box)") == "inherited",
              "the box of the walls is not inherited")
    app.wait_for("query box.editor.SectionHeader", lambda out: any(
        inner(r)["note"] == "inherited" and inner(r)["title"] == "Box"
        for r in parse_value(out)), what="the inherited note of Box")

    app.exec('edit.set house.walls box.geometry.Box "" "{4, 3, 4}"')
    app.wait_for("query box.editor.SectionHeader", lambda out: any(
        inner(r)["note"] == "overridden" and inner(r)["title"] == "Box" and inner(r)["revert"]
        for r in parse_value(out)), what="the overridden note of Box")
    app.exec("edit.prefab_revert house.walls box.geometry.Box")
    app.check(value(app.exec("get house.walls box.geometry.Box")) ==
              value(app.exec("get House.walls box.geometry.Box")), "the box was not reverted")

    app.exec("edit.select house")
    click(app, button(app, "1 override"))
    app.wait_for("get house.walls box.material.Rgb", lambda out: value(out) ==
                 {"r": 200, "g": 180, "b": 150}, what="the reverted color")
    app.check(statement(app, "house") == "house : House {\n  Position: {-6, 0, 0}\n}",
              "revert left %r" % statement(app, "house"))
    app.exec("edit.undo")
    app.check(color(app, "house.walls") == {"r": 1, "g": 2, "b": 3}, "undo did not restore it")

    app.exec("edit.prefab_revert house.walls box.material.Rgb")
    app.check(color(app, "house.walls") == {"r": 200, "g": 180, "b": 150},
              "reverting the component did not take back the color")
    app.check(statement(app, "house") == "house : House {\n  Position: {-6, 0, 0}\n}",
              "reverting the component left %r" % statement(app, "house"))


def test_unlink_instance(app):
    make(app, HOUSES)
    places = worlds(app)
    app.exec("edit.select house_3")
    click(app, button(app, "House"))
    app.wait_for('eval "box.editor.state.active.path()"', '"House"', what="the selected prefab")
    app.wait_for("query box.toolkit.Label", lambda out: any(
        inner(r)["text"] == "Prefab, 3 instances" for r in parse_value(out)),
        what="the instances of the prefab")

    before = code(app)
    app.exec("edit.prefab_unlink house_3")
    app.check(prefab_of(app, "house_3") == "", "house_3 is still an instance")
    app.check(sorted(ls(app, "house_3")) == ["house_3.chimney", "house_3.roof", "house_3.walls"],
              "the parts of house_3 are %s" % ls(app, "house_3"))
    app.check(color(app, "house_3.walls") == {"r": 120, "g": 140, "b": 200},
              "unlinking lost the color of the walls")
    app.check(statement(app, "house_3").startswith(
        "house_3 {\n  Position: {6, 0, 0}\n  Rotation: {0, 0.5, 0}\n"),
        "the statement of house_3 is %r" % statement(app, "house_3"))
    app.check(worlds(app) == places, "the parts moved: %s" % worlds(app))
    app.check(ev(app, "box.editor.prefab_users(House)") == 2, "House still has 3 instances")
    app.exec("edit.undo")
    app.check(code(app) == before, "undo left %s" % code(app))


def test_save_and_reload(app):
    folder = project(app)
    try:
        places = worlds(app)
        file = folder + "/town/prefabs.flecs"
        app.exec("edit.select_list [house, house_2, house_3]")
        places_offered = ev(app, "box.editor.prefab_places(house)")
        app.check(file in places_offered, "%s is not offered: %s" % (file, places_offered))
        app.exec("edit.prefab_make_list [house, house_2, house_3] House %s" % file)
        app.exec('edit.set house.roof box.material.Rgb "" "{90, 30, 30}"')
        app.exec("edit.undo")
        app.exec("edit.undo")
        app.check(prefab_of(app, "house") == "", "undo left house an instance")
        app.exec("edit.redo")
        app.exec("edit.redo")
        app.check(color(app, "house.roof") == {"r": 90, "g": 30, "b": 30},
                  "redo did not override the roof")
        app.exec("edit.save")

        scene = text_of(folder + "/town.flecs")
        prefabs = text_of(file)
        app.check("include town/prefabs" in scene, "the scene does not include the prefabs: %s" %
                  scene)
        app.check("@tree ChildOf\nprefab House {" in prefabs and "using box.geometry" in prefabs,
                  "the prefabs file is %s" % prefabs)
        app.check("house_3 : House {" in scene and "prefab House" not in scene,
                  "the saved scene is %s" % scene)

        app.exec("edit.select window")
        open_scene(app, folder + "/town.flecs")
        app.wait_for('eval "box.editor.prefab_users(House)"', "3", what="the loaded instances")
        app.check(code(app).strip() == scene.strip(), "the loaded scene is %s" % code(app))
        app.check(worlds(app) == places, "the loaded parts moved: %s" % worlds(app))
        app.check(color(app, "house.roof") == {"r": 90, "g": 30, "b": 30},
                  "the override of the roof did not load")
        app.check(color(app, "house_3.walls") == {"r": 120, "g": 140, "b": 200},
                  "the override of the walls did not load")
        app.check(color(app, "house_2.roof") == {"r": 150, "g": 60, "b": 40},
                  "house_2 did not load the roof of the prefab")
    finally:
        shutil.rmtree(os.path.join(REPO, folder), ignore_errors=True)


FOCUS = "box.ui.FocusStatus[box.ui.FocusStatus].focused"


def focused(app):
    return ev(app, '%s != 0 ? %s.path() : ""' % (FOCUS, FOCUS))


def active(app):
    return ev(app, 'box.editor.state.active != 0 ? box.editor.state.active.path() : ""')


def selection(app):
    return ev(app, "box.editor.state.selection.map((e) -> { e.path() })")


def tree_rows(app):
    return {inner(r)["e"]: r["entity"] for r in parse_value(app.exec("query box.editor.TreeRow"))}


def menu_rows(app):
    return {inner(r)["item"]["label"]: r["entity"]
            for r in parse_value(app.exec("query box.editor.MenuRow"))}


def menu_row(app, label):
    app.wait_for("query box.editor.MenuRow", lambda out: label in menu_rows(app),
                 what="the menu row %s" % label)
    return menu_rows(app)[label]


def tree_row(app, path):
    app.wait_for("query box.editor.TreeRow", lambda out: path in tree_rows(app),
                 what="the hierarchy row of %s" % path)
    return tree_rows(app)[path]


def prop_editor(app, path, component, member):
    def find(out):
        for r in parse_value(out):
            v = inner(r)
            if v["e"] == path and v["component"] == [component] and v["path"] == member:
                return r["entity"]
        return None
    return find(app.wait_for("query box.editor.PropEditor", find,
                             what="the editor of %s %s" % (component, member)))


def retype(app, field, text):
    click(app, field)
    app.wait_for("eval " + json.dumps('%s != 0 ? %s.path() : ""' % (FOCUS, FOCUS)),
                 lambda out: value(out).startswith(field), what="the focused field")
    app.exec("key_press End")
    for _ in range(12):
        app.exec("key_press Backspace")
    app.exec("key_type %s" % json.dumps(text))
    app.exec("key_press Enter")
    app.wait_input()


def edit_house(app):
    make(app, HOUSES)
    app.exec("edit.prefab_edit house")
    app.wait_for("query box.editor.TreeRow", lambda out: "house.walls" in tree_rows(app),
                 what="the parts of house in the hierarchy")


def test_create_child_in_edited_prefab_edits_the_new_part(app):
    edit_house(app)
    walls = statement(app, "House.walls")
    click(app, tree_row(app, "house.walls"))
    app.check(active(app) == "house.walls", "clicking walls selected %s" % active(app))
    app.exec("mouse_click right [%d, %d]" % center(app, tree_row(app, "house")))
    app.wait_input()
    for label in ["Create Child", "3D Shape"]:
        app.exec("mouse_move [%d, %d]" % center(app, menu_row(app, label)))
        app.wait_input()
    click(app, menu_row(app, "Box"))
    app.wait_for('eval "box.editor.state.active != 0 ? box.editor.state.active.path() : \\"\\""',
                 '"house.cube"', what="the new part selected")
    retype(app, prop_editor(app, "House.cube", "box.geometry.Box", "x") + ".number", "1.5")
    app.wait_for("get House.cube box.geometry.Box.x", "1.5", what="the size of the new part")
    retype(app, prop_editor(app, "House.cube", "box.transform.Position", "y") + ".number", "0.7")
    app.wait_for("get House.cube box.transform.Position.y", "0.7",
                 what="the position of the new part")
    name = "box.editor.ui.screen.body.right.dock.body.inspector.entity.name_row.name"
    retype(app, name + ".input", "door")
    app.wait_for('eval "box.editor.state.active != 0 ? box.editor.state.active.path() : \\"\\""',
                 '"house.door"', what="the renamed part selected")
    app.check(sorted(ls(app, "House")) == ["House.door", "House.roof", "House.walls"],
              "the parts of House are %s" % ls(app, "House"))
    app.check(statement(app, "House.walls") == walls,
              "the walls changed: %s" % statement(app, "House.walls"))
    door = statement(app, "House.door")
    app.check("1.5" in door and "0.7" in door, "the door is %s" % door)
    for h in HOUSES:
        app.check("%s.door" % h in ls(app, h), "%s has no door: %s" % (h, ls(app, h)))


def test_rename_part_in_edited_prefab_keeps_selection(app):
    edit_house(app)
    app.exec("edit.select house.walls")
    app.exec("edit.rename house.walls frame")
    app.check(active(app) == "house.frame", "the renamed part is not active: %s" % active(app))
    app.check(selection(app) == ["house.frame"], "the selection is %s" % selection(app))
    app.check("House.frame" in ls(app, "House"), "House has no frame: %s" % ls(app, "House"))


def test_hierarchy_shows_edited_instance_after_prefab_changes(app):
    edit_house(app)
    app.exec('edit.set house.walls box.geometry.Box "" "{4, 3, 4}"')
    app.exec("edit.create_in box house")
    app.exec("edit.rename house.cube chimney")
    app.exec('edit.set house.roof box.material.Rgb "" "{90, 60, 40}"')
    want = {"house", "house.walls", "house.roof", "house.chimney"}
    app.wait_for("query box.editor.TreeRow", lambda out: set(tree_rows(app)) == want,
                 what="the rows of house and its parts")


def test_field_keeps_focus_when_prefab_changes(app):
    edit_house(app)
    app.exec("edit.select house.walls")
    field = prop_editor(app, "House.walls", "box.geometry.Box", "y") + ".number"
    click(app, field)
    app.wait_for("eval " + json.dumps('%s != 0 ? %s.path() : ""' % (FOCUS, FOCUS)),
                 lambda out: value(out).startswith(field), what="the focused field")
    app.exec('edit.set house.roof box.geometry.TrianglePrism "" "{5, 1, 5}"')
    app.wait_frames(5)
    app.check(focused(app).startswith(field), "the field lost focus to %s" % focused(app))
    app.exec("key_press Backspace")
    app.wait_input()
    app.check("House.walls" in ls(app, "House"), "Backspace deleted the walls")
    app.check(focused(app).startswith(field), "the field lost focus to %s" % focused(app))


def test_select_part_of_edited_prefab(app):
    edit_house(app)
    app.exec("edit.select House.walls")
    app.check(active(app) == "House.walls", "selecting House.walls selected %s" % active(app))
    app.exec("edit.select house.roof")
    app.check(active(app) == "house.roof", "selecting house.roof selected %s" % active(app))


def test_color_of_edited_prefab_updates_instances_in_place(app):
    edit_house(app)
    app.exec("new Kept")
    for h in HOUSES:
        app.exec("add %s.roof Kept" % h)
    app.exec('edit.set house.roof box.material.Rgb "" "{30, 90, 160}"')
    for h in HOUSES:
        app.wait_for("get %s.roof box.material.Rgb" % h, lambda out: value(out) == {
            "r": 30, "g": 90, "b": 160}, what="the new color of %s.roof" % h)
        app.check(ev(app, "%s.roof.has(Kept)" % h), "%s.roof was made again" % h)
    app.exec("edit.create_in box house")
    for h in HOUSES:
        app.wait_for("ls %s" % h, lambda out, h=h: "%s.cube" % h in (parse_value(out) or []),
                     what="the new part of %s" % h)
    app.check(app.running(), "the app stopped after the part was added")


def test_make_prefab_of_entity_leaves_the_selection(app):
    app.exec("edit.select_list [house, house_2, house_3]")
    app.exec('edit.prefab_make house House ""')
    app.check(prefab_of(app, "house") == "House", "house is no instance of House")
    for h in ["house_2", "house_3"]:
        app.check(prefab_of(app, h) == "", "%s became an instance of House" % h)
    app.check(ev(app, "box.editor.prefab_users(House)") == 1,
              "House has %s instances" % ev(app, "box.editor.prefab_users(House)"))


def test_make_prefab_dialog_makes_the_selection_instances(app):
    app.exec("edit.select_list [house, house_3]")
    app.exec("edit.prefab_make_ask house")
    app.wait_for('eval "box.editor.state.make_prefab_name"', '"House"', what="the proposed name")
    app.exec("edit.prefab_ask_done")
    for h, p in [("house", "House"), ("house_2", ""), ("house_3", "House")]:
        app.check(prefab_of(app, h) == p, "%s is an instance of %r" % (h, prefab_of(app, h)))


def test_create_honours_the_bases_of_its_name(app):
    app.exec('edit.prefab_make house House ""')
    made = value(app.exec('edit.create 0 "hut : House" "Position: {20, 0, 0}"'))
    app.check(made == "hut", "edit.create made %s, not hut" % made)
    app.check(prefab_of(app, "hut") == "House", "hut is an instance of %r" % prefab_of(app, "hut"))
    app.check("hut : House {" in code(app), "the scene does not declare hut: %s" % code(app))
    again = value(app.exec('edit.create 0 "hut : House" "Position: {30, 0, 0}"'))
    app.check(again == "hut_2" and prefab_of(app, "hut_2") == "House",
              "the second edit.create made %s: %r" % (again, prefab_of(app, "hut_2")))
    child = value(app.exec('edit.create house_2 "hut : House" "Position: {0, 0, 5}"'))
    app.check(child == "house_2.hut" and prefab_of(app, "house_2.hut") == "House",
              "the child edit.create made %s" % child)


def panes_project(app):
    out = os.path.join(REPO, "test", "integration", "out")
    os.makedirs(out, exist_ok=True)
    folder = os.path.relpath(tempfile.mkdtemp(prefix="editor_prefabs_", dir=out), REPO)
    with open(os.path.join(REPO, folder, "town.flecs"), "w") as f:
        f.write(PANES)
    open_scene(app, folder + "/town.flecs")
    return folder


def test_make_prefab_declares_it_after_what_it_uses(app):
    folder = panes_project(app)
    try:
        app.exec('edit.create 0 cabin "%s"' % CABIN)
        app.exec('edit.prefab_make cabin Cabin ""')
        app.check(prefab_of(app, "cabin") == "Cabin", "cabin is no instance of Cabin")
        scene = code(app)
        app.check(scene.index("prefab Pane") < scene.index("prefab Cabin") <
                  scene.index("cabin : Cabin"), "the scene declares Cabin before Pane: %s" % scene)
        app.exec("edit.save")
        saved = text_of(folder + "/town.flecs")

        app.exec("edit.select window")
        open_scene(app, folder + "/town.flecs")
        app.check(code(app).strip() == saved.strip(), "the loaded scene is %s" % code(app))
        app.check(prefab_of(app, "cabin") == "Cabin", "the loaded cabin is no instance of Cabin")
        app.check(prefab_of(app, "cabin.pane") == "Pane",
                  "the loaded cabin.pane is no instance of Pane")
    finally:
        shutil.rmtree(os.path.join(REPO, folder), ignore_errors=True)


def test_make_prefab_in_file_included_before_what_it_uses_fails(app):
    folder = panes_project(app)
    try:
        app.exec('edit.create 0 cabin "%s"' % CABIN)
        before = code(app)
        steps = undo_count(app)
        file = folder + "/town/prefabs.flecs"
        try:
            out = app.exec("edit.prefab_make cabin Cabin %s" % file)
        except Failure as e:
            app.check("Pane" in (e.output or ""), "the failure does not name Pane: %s" % e.output)
        else:
            app.fail("making Cabin in %s did not fail: %s" % (file, out))
        app.check(code(app) == before, "the failed command changed the scene: %s" % code(app))
        app.check(not os.path.exists(os.path.join(REPO, file)), "the failed command wrote %s" %
                  file)
        app.check(undo_count(app) == steps, "the failed command added a step")
    finally:
        shutil.rmtree(os.path.join(REPO, folder), ignore_errors=True)


def test_instance_in_entity_declared_before_its_prefab_saves_and_loads(app):
    folder = panes_project(app)
    try:
        app.exec("edit.instantiate Pane camera 0 1 0")
        app.check(prefab_of(app, "camera.pane") == "Pane", "camera.pane is no instance of Pane")
        scene = code(app)
        app.check(scene.index("prefab Pane") < scene.index("pane : Pane"),
                  "the scene uses Pane before it declares it: %s" % scene)
        app.exec("edit.save")
        saved = text_of(folder + "/town.flecs")

        app.exec("edit.select window")
        open_scene(app, folder + "/town.flecs")
        app.check(code(app).strip() == saved.strip(), "the loaded scene is %s" % code(app))
        app.check(prefab_of(app, "camera.pane") == "Pane",
                  "the loaded camera.pane is no instance of Pane")
    finally:
        shutil.rmtree(os.path.join(REPO, folder), ignore_errors=True)


STALLS = "test/assets/editor/scenes/stalls.flecs"
STALL_2 = ("stall_2 : Stall {\n  Position: {0, 0, 0}\n\n  awning {\n    valance {\n"
           "      Rgb: {200, 40, 40}\n    }\n\n    canopy {\n      Rgb: {200, 200, 255}\n    }\n"
           "  }\n\n  counter {\n    Box: {2, 1, 1}\n    Rgb: {90, 60, 30}\n  }\n\n  sign {\n"
           "    pane {\n      Rgb: {10, 200, 10}\n    }\n  }\n}")
STALL_3 = ("stall_3 : Stall {\n  Position: {5, 0, 0}\n\n  awning {\n    valance {\n"
           "      Rgb: {200, 40, 40}\n    }\n  }\n}")
RED = {"r": 200, "g": 40, "b": 40}
GREEN = {"r": 40, "g": 120, "b": 60}


def stalls(app):
    out = os.path.join(REPO, "test", "integration", "out")
    os.makedirs(out, exist_ok=True)
    folder = os.path.relpath(tempfile.mkdtemp(prefix="editor_prefabs_", dir=out), REPO)
    shutil.copy(os.path.join(REPO, STALLS), os.path.join(REPO, folder, "stalls.flecs"))
    shutil.copytree(os.path.join(REPO, STALLS[:-len(".flecs")]), os.path.join(REPO, folder,
                                                                                "stalls"))
    open_scene(app, folder + "/stalls.flecs")
    app.check(statement(app, "stall_2") == STALL_2 and statement(app, "stall_3") == STALL_3,
              "the stalls are %r and %r" % (statement(app, "stall_2"), statement(app, "stall_3")))
    return folder


def test_delete_part_of_edited_prefab_deletes_its_overrides(app):
    folder = stalls(app)
    try:
        app.exec("edit.prefab_edit stall_2")
        app.exec("edit.select stall_2.awning.valance")
        steps = undo_count(app)
        app.exec("edit.delete")

        app.check(ls(app, "Stall.awning") == ["Stall.awning.canopy"],
                  "the awning of Stall has %s" % ls(app, "Stall.awning"))
        for s in ["stall", "stall_2", "stall_3"]:
            app.check(ls(app, s + ".awning") == [s + ".awning.canopy"],
                      "the awning of %s has %s" % (s, ls(app, s + ".awning")))
        app.check(statement(app, "stall_2") == STALL_2.replace(
            "    valance {\n      Rgb: {200, 40, 40}\n    }\n\n", ""),
            "the statement of stall_2 is %r" % statement(app, "stall_2"))
        app.check(statement(app, "stall_3") == "stall_3 : Stall {\n  Position: {5, 0, 0}\n}",
                  "the statement of stall_3 is %r" % statement(app, "stall_3"))
        app.check(undo_count(app) == steps + 1, "deleting took %d steps" %
                  (undo_count(app) - steps))

        app.exec("edit.save")
        for f in ["stalls.flecs", "stalls/row.flecs", "stalls/prefabs.flecs"]:
            app.check("valance" not in text_of(folder + "/" + f),
                      "%s keeps the valance: %s" % (f, text_of(folder + "/" + f)))

        app.exec("edit.undo")
        app.check(statement(app, "stall_2") == STALL_2,
                  "undo left %r" % statement(app, "stall_2"))
        app.check(statement(app, "stall_3") == STALL_3,
                  "undo left %r" % statement(app, "stall_3"))
        for s, c in [("stall", GREEN), ("stall_2", RED), ("stall_3", RED)]:
            app.check(color(app, s + ".awning.valance") == c,
                      "the valance of %s is %s after undo" % (s, color(app, s + ".awning.valance")))

        app.exec("edit.redo")
        for s in ["stall", "stall_2", "stall_3"]:
            app.check(ls(app, s + ".awning") == [s + ".awning.canopy"],
                      "the awning of %s has %s after redo" % (s, ls(app, s + ".awning")))
        app.check(statement(app, "stall_3") == "stall_3 : Stall {\n  Position: {5, 0, 0}\n}",
                  "redo left %r" % statement(app, "stall_3"))
    finally:
        shutil.rmtree(os.path.join(REPO, folder), ignore_errors=True)


def test_rename_part_of_edited_prefab_renames_its_overrides(app):
    folder = stalls(app)
    try:
        app.exec("edit.prefab_edit stall_2")
        app.exec("edit.rename stall_2.awning.valance fringe")

        for s, c in [("stall", GREEN), ("stall_2", RED), ("stall_3", RED)]:
            app.check(sorted(ls(app, s + ".awning")) == [s + ".awning.canopy",
                                                        s + ".awning.fringe"],
                      "the awning of %s has %s" % (s, ls(app, s + ".awning")))
            app.check(color(app, s + ".awning.fringe") == c,
                      "the fringe of %s is %s" % (s, color(app, s + ".awning.fringe")))
        for s in ["stall_2", "stall_3"]:
            app.check("valance" not in statement(app, s) and "fringe {" in statement(app, s),
                      "the statement of %s is %r" % (s, statement(app, s)))

        app.exec("edit.undo")
        app.check(statement(app, "stall_2") == STALL_2,
                  "undo left %r" % statement(app, "stall_2"))
        app.check(statement(app, "stall_3") == STALL_3,
                  "undo left %r" % statement(app, "stall_3"))
        for s, c in [("stall", GREEN), ("stall_2", RED), ("stall_3", RED)]:
            app.check(color(app, s + ".awning.valance") == c,
                      "the valance of %s is %s after undo" % (s, color(app, s + ".awning.valance")))

        app.exec("edit.redo")
        for s, c in [("stall", GREEN), ("stall_2", RED), ("stall_3", RED)]:
            app.check(color(app, s + ".awning.fringe") == c,
                      "the fringe of %s is %s after redo" % (s, color(app, s + ".awning.fringe")))
    finally:
        shutil.rmtree(os.path.join(REPO, folder), ignore_errors=True)


def test_move_part_of_edited_prefab_moves_its_overrides(app):
    folder = stalls(app)
    try:
        app.exec("edit.prefab_edit stall_2")
        app.exec("edit.reparent stall_2.awning.valance stall_2")

        for s, c in [("stall", GREEN), ("stall_2", RED), ("stall_3", RED)]:
            app.check(ls(app, s + ".awning") == [s + ".awning.canopy"],
                      "the awning of %s has %s" % (s, ls(app, s + ".awning")))
            app.check(color(app, s + ".valance") == c,
                      "the valance of %s is %s" % (s, color(app, s + ".valance")))
        app.check(statement(app, "stall_3") ==
                  "stall_3 : Stall {\n  Position: {5, 0, 0}\n  valance {\n"
                  "    Rgb: {200, 40, 40}\n  }\n}",
                  "the statement of stall_3 is %r" % statement(app, "stall_3"))

        app.exec("edit.select stall_2")
        app.exec("edit.undo")
        app.check(statement(app, "stall_2") == STALL_2,
                  "undo left %r" % statement(app, "stall_2"))
        app.check(statement(app, "stall_3") == STALL_3,
                  "undo left %r" % statement(app, "stall_3"))
        for s, c in [("stall", GREEN), ("stall_2", RED), ("stall_3", RED)]:
            app.check(color(app, s + ".awning.valance") == c,
                      "the valance of %s is %s after undo" % (s, color(app, s + ".awning.valance")))

        app.exec("edit.redo")
        for s, c in [("stall", GREEN), ("stall_2", RED), ("stall_3", RED)]:
            app.check(color(app, s + ".valance") == c,
                      "the valance of %s is %s after redo" % (s, color(app, s + ".valance")))
    finally:
        shutil.rmtree(os.path.join(REPO, folder), ignore_errors=True)


def test_remove_component_of_edited_prefab_removes_its_overrides(app):
    folder = stalls(app)
    try:
        app.exec("edit.prefab_edit stall_2")
        app.exec("edit.remove stall_2.counter box.material.Rgb")

        for s in ["stall", "stall_2", "stall_3"]:
            app.check(not ev(app, "%s.counter.has(box.material.Rgb)" % s),
                      "the counter of %s has a color" % s)
        app.check(statement(app, "stall_2") == STALL_2.replace("    Rgb: {90, 60, 30}\n", ""),
                  "the statement of stall_2 is %r" % statement(app, "stall_2"))
        app.check(value(app.exec("get stall_2.counter box.geometry.Box")) ==
                  {"x": 2, "y": 1, "z": 1}, "the counter of stall_2 lost its size")

        app.exec("edit.undo")
        app.check(statement(app, "stall_2") == STALL_2,
                  "undo left %r" % statement(app, "stall_2"))
        app.check(color(app, "stall_2.counter") == {"r": 90, "g": 60, "b": 30},
                  "the counter of stall_2 is %s after undo" % color(app, "stall_2.counter"))
        app.check(color(app, "stall.counter") == {"r": 150, "g": 110, "b": 70},
                  "the counter of stall is %s after undo" % color(app, "stall.counter"))

        app.exec("edit.redo")
        app.check(not ev(app, "stall_2.counter.has(box.material.Rgb)"),
                  "the counter of stall_2 has a color after redo")
        app.check("Rgb: {90, 60, 30}" not in statement(app, "stall_2"),
                  "redo left %r" % statement(app, "stall_2"))
    finally:
        shutil.rmtree(os.path.join(REPO, folder), ignore_errors=True)


def test_delete_part_of_prefab_deletes_overrides_of_nested_instances(app):
    folder = stalls(app)
    try:
        app.exec("edit.prefab_edit window_1")
        app.exec("edit.select window_1.pane")
        app.exec("edit.delete")

        for w in ["window_1", "Stall.sign", "stall.sign", "stall_2.sign", "stall_3.sign"]:
            app.check(ls(app, w) == [w + ".frame"], "%s has %s" % (w, ls(app, w)))
        app.check(statement(app, "window_1") == "window_1 : Window {\n  Position: {0, 1, 4}\n}",
                  "the statement of window_1 is %r" % statement(app, "window_1"))
        app.check(statement(app, "Stall.sign") ==
                  "sign : Window {\n  Position: {0, 1.5, -0.5}\n}",
                  "the statement of Stall.sign is %r" % statement(app, "Stall.sign"))
        app.check(statement(app, "stall_2") == STALL_2.replace(
            "\n\n  sign {\n    pane {\n      Rgb: {10, 200, 10}\n    }\n  }", ""),
            "the statement of stall_2 is %r" % statement(app, "stall_2"))

        app.exec("edit.undo")
        app.check(statement(app, "stall_2") == STALL_2,
                  "undo left %r" % statement(app, "stall_2"))
        for w, c in [("window_1", {"r": 255, "g": 0, "b": 0}),
                     ("stall.sign", {"r": 250, "g": 220, "b": 120}),
                     ("stall_2.sign", {"r": 10, "g": 200, "b": 10})]:
            app.check(color(app, w + ".pane") == c,
                      "the pane of %s is %s after undo" % (w, color(app, w + ".pane")))

        app.exec("edit.redo")
        for w in ["window_1", "Stall.sign", "stall_2.sign"]:
            app.check(ls(app, w) == [w + ".frame"], "%s has %s after redo" % (w, ls(app, w)))
        app.check("pane" not in statement(app, "stall_2"),
                  "redo left %r" % statement(app, "stall_2"))
    finally:
        shutil.rmtree(os.path.join(REPO, folder), ignore_errors=True)


def test_rename_part_of_prefab_renames_overrides_of_nested_instances(app):
    folder = stalls(app)
    try:
        app.exec("edit.prefab_edit window_1")
        app.exec("edit.rename window_1.pane glass")

        for w, c in [("window_1", {"r": 255, "g": 0, "b": 0}),
                     ("stall.sign", {"r": 250, "g": 220, "b": 120}),
                     ("stall_2.sign", {"r": 10, "g": 200, "b": 10}),
                     ("stall_3.sign", {"r": 250, "g": 220, "b": 120})]:
            app.check(sorted(ls(app, w)) == [w + ".frame", w + ".glass"],
                      "%s has %s" % (w, ls(app, w)))
            app.check(color(app, w + ".glass") == c,
                      "the glass of %s is %s" % (w, color(app, w + ".glass")))
        for s in ["window_1", "Stall.sign", "stall_2"]:
            app.check("pane" not in statement(app, s) and "glass {" in statement(app, s),
                      "the statement of %s is %r" % (s, statement(app, s)))

        app.exec("edit.undo")
        app.check(statement(app, "stall_2") == STALL_2,
                  "undo left %r" % statement(app, "stall_2"))
        for w, c in [("window_1", {"r": 255, "g": 0, "b": 0}),
                     ("stall.sign", {"r": 250, "g": 220, "b": 120}),
                     ("stall_2.sign", {"r": 10, "g": 200, "b": 10})]:
            app.check(color(app, w + ".pane") == c,
                      "the pane of %s is %s after undo" % (w, color(app, w + ".pane")))

        app.exec("edit.redo")
        app.check(color(app, "stall_2.sign.glass") == {"r": 10, "g": 200, "b": 10},
                  "the glass of stall_2.sign is %s after redo" % color(app, "stall_2.sign.glass"))
    finally:
        shutil.rmtree(os.path.join(REPO, folder), ignore_errors=True)
