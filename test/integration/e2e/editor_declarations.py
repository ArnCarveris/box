"""Templates and prefabs of script files in the asset browser of the editor over the shell
endpoints: the browser lists those of a script the scene does not include, renders a preview of
each, and a template or prefab dragged into the viewport or onto a row of the hierarchy becomes
an instance there, with an include of its script, in one step of the undo history.

Every case runs in a fresh apps/boxrun process that opens the editor (--edit) on
test/assets/editor/scenes/scripted.flecs (named from the repository root), then opens the scene
scene.flecs of a project folder of its own that it makes under test/integration/out and removes
again. The scene has the entity group; the script scene/props.flecs of the folder, which the scene
does not include, declares the template Lamp and the prefab Crate. An error logged in a case fails
it (--fail-on-error).
"""
import os
import shutil
import tempfile

from box_client import parse_value

APP = "apps/boxrun"
ARGS = ["--edit", "--fail-on-error", "test/assets/editor/scenes/scripted.flecs"]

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

group {
  Position: {0, 0, 0}
}
"""

PROPS = """using box.transform
using box.geometry

template Lamp {
  prop height: f32 = 2

  pole {
    Position: {0, height / 2, 0}
    Box: {0.1, height, 0.1}
  }

  shade {
    Position: {0, height, 0}
    Box: {0.5, 0.3, 0.5}
  }
}

prefab Crate {
  Box: {1, 1, 1}
}
"""


def value(out):
    v = parse_value(out)
    return list(v.values())[0] if isinstance(v, dict) and len(v) == 1 else v


def ev(app, expr):
    return value(app.exec('eval "%s"' % expr))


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


def project(app):
    """Make a project folder with the scene and the script, named from the repository root, and
    open its scene."""
    out = os.path.join(REPO, "test", "integration", "out")
    os.makedirs(out, exist_ok=True)
    folder = os.path.relpath(tempfile.mkdtemp(prefix="editor_declarations_", dir=out), REPO)
    write(folder + "/scene.flecs", SCENE)
    write(folder + "/scene/props.flecs", PROPS)
    app.exec("edit.open_scene %s/scene.flecs" % folder)
    app.wait_for('eval "box.editor.state.scene_file"',
                 lambda out: value(out) == folder + "/scene.flecs", what="the scene of the folder")
    app.wait_for('eval "box.editor.state.scene != 0"', "true", what="the scene loaded")
    app.exec("edit.asset_root %s" % folder)
    return folder


def remove(app, folder):
    """Open the scene of the case again, wait until the previews of the script are rendered and
    remove the project folder."""
    props = folder + "/scene/props.flecs"
    app.exec("edit.asset_root test/assets")
    app.exec("edit.open_scene %s" % ARGS[-1])
    app.wait_for('eval "box.editor.state.scene_file"', lambda out: value(out) == ARGS[-1],
                 what="the scene of the case")
    for path in ("Lamp", "Crate"):
        app.wait_for('eval "box.asset.preview(\\"%s\\", \\"%s\\")[box.asset.PreviewStatus]'
                     '.state"' % (props, path), lambda out: value(out) != "LoadPending",
                     what="the preview of %s" % path, frames=600)
    shutil.rmtree(os.path.join(REPO, folder), ignore_errors=True)


def center(app, entity):
    p = parse_value(app.exec("get %s box.transform.WorldTransform.position" % entity))
    point = parse_value(app.exec('eval "box.picking.project(box.editor.ui.view, {%g, %g, 0})"' %
                                 (p["x"], p["y"])))
    point = point.get("ScreenPoint", point)
    return int(round(point["x"])), int(round(point["y"]))


def drag(app, start, end):
    app.exec("mouse_drag left [%d, %d] [%d, %d] 10" % (start + end))
    app.wait_input()


def tile(app, path):
    out = app.wait_for("query box.editor.AssetTile", lambda out: any(
        inner(r)["asset"]["path"] == path for r in parse_value(out)),
        what="the tile of %s" % path)
    return [r["entity"] for r in parse_value(out) if inner(r)["asset"]["path"] == path][0]


def row(app, path):
    out = app.wait_for("query box.editor.TreeRow", lambda out: any(
        inner(r)["e"] == path for r in parse_value(out)), what="the row of %s" % path)
    return [r["entity"] for r in parse_value(out) if inner(r)["e"] == path][0]


def viewport(app):
    r = ev(app, "box.editor.state.rects[0]")
    return int(r["x"] + r["w"] / 2), int(r["y"] + r["h"] / 2)


def scene_code(app):
    return ev(app, "box.editor.script_code(box.editor.state.scene)")


def order(app):
    return value(app.exec(ORDER))


def wait_order(app, predicate, what):
    return value(app.wait_for(ORDER, lambda out: predicate(value(out)), what=what))


def assets(app, kind):
    return {a["path"]: a for a in ev(app, "box.editor.state.asset_index") if a["kind"] == kind}


def preview_state(app, file, path):
    return ev(app, 'box.asset.preview(\\"%s\\", \\"%s\\")[box.asset.PreviewStatus].state' %
              (file, path))


def test_lists_declarations_of_script_not_in_scene(app):
    folder = project(app)
    try:
        props = folder + "/scene/props.flecs"
        templates = assets(app, "template")
        prefabs = assets(app, "prefab")
        app.check("Lamp" in templates and templates["Lamp"]["file"] == props and
                  templates["Lamp"]["line"] == 4, "Lamp is listed as %s" % templates.get("Lamp"))
        app.check(templates["Lamp"]["props"] == "height: f32 = 2",
                  "the props of Lamp are %r" % templates["Lamp"]["props"])
        app.check("Crate" in prefabs and prefabs["Crate"]["line"] == 18,
                  "Crate is listed as %s" % prefabs.get("Crate"))
        app.check(ev(app, 'box.editor.root_lookup(\\"Lamp\\")') in (0, "#0"), "the world has Lamp")
        app.check("include" not in scene_code(app), "the scene includes a script")

        app.exec("edit.browse_kind prefab")
        tile(app, "Crate")
    finally:
        remove(app, folder)


def test_preview_of_template_is_rendered(app):
    folder = project(app)
    try:
        props = folder + "/scene/props.flecs"
        app.exec("edit.browse_kind template")
        lamp = tile(app, "Lamp")
        app.wait_for('eval "box.asset.preview(\\"%s\\", \\"Lamp\\")[box.asset.PreviewStatus]'
                     '.state"' % props, lambda out: value(out) == "LoadReady",
                     what="the preview of Lamp", frames=600)
        image = ev(app, 'box.asset.preview(\\"%s\\", \\"Lamp\\")[box.texture.Path].path' % props)
        app.check(os.path.exists(os.path.join(REPO, image)), "no image %s" % image)
        app.check(os.path.dirname(image).endswith("scene/preview_cache"),
                  "the image is not next to the script: %s" % image)
        shot = ev(app, 'box.asset.preview(\\"%s\\", \\"Lamp\\")' % props)
        picture = '%s.lookup(\\"tile_picture.picture\\")' % lamp
        app.wait_for('eval "%s != 0 ? %s[box.geometry.Image].texture : 0"' % (picture, picture),
                     lambda out: value(out) == shot, what="the preview in the tile of Lamp")
        app.check(preview_state(app, props, "Crate") != "LoadFailed",
                  "the preview of Crate failed")
    finally:
        remove(app, folder)


def test_drag_template_into_viewport_includes_script(app):
    folder = project(app)
    try:
        app.exec("edit.browse_kind template")
        drag(app, center(app, tile(app, "Lamp")), viewport(app))
        wait_order(app, lambda o: "lamp" in o, "the instance lamp")
        code = scene_code(app)
        app.check("include scene/props" in code and "Lamp lamp {" in code,
                  "the scene misses the include or the instance: %s" % code)
        app.check(ev(app, "box.editor.state.active.path()") == "lamp", "lamp is not selected")
        app.check(ev(app, "box.editor.state.drag_asset") == "", "the drag did not end")

        app.exec("edit.undo")
        wait_order(app, lambda o: "lamp" not in o, "no lamp after the undo")
        app.check("include" not in scene_code(app),
                  "the undo kept the include: %s" % scene_code(app))
    finally:
        remove(app, folder)


def test_drag_prefab_onto_row_makes_child(app):
    folder = project(app)
    try:
        app.exec("edit.browse_kind prefab")
        drag(app, center(app, tile(app, "Crate")), center(app, row(app, "group")))
        wait_order(app, lambda o: "group.crate" in o, "the instance group.crate")
        code = scene_code(app)
        app.check("crate : Crate {" in code, "the scene misses the instance: %s" % code)
        app.check(ev(app, 'box.editor.root_lookup(\\"group.crate\\").target(flecs.core.IsA)'
                      '.path()') == "Crate", "group.crate is not a Crate")
        app.exec("edit.undo")
        wait_order(app, lambda o: "group.crate" not in o, "no group.crate after the undo")
    finally:
        remove(app, folder)


def test_added_prefab_is_saved_and_reloaded(app):
    folder = project(app)
    try:
        app.exec("edit.asset_drop Crate prefab -1 -1")
        wait_order(app, lambda o: "crate" in o, "the instance crate")
        app.exec("edit.save")
        saved = text_of(folder + "/scene.flecs")
        app.check("include scene/props" in saved and "crate : Crate {" in saved,
                  "the saved scene misses the include or the instance: %s" % saved)
        app.exec("edit.open_scene %s/scene.flecs" % folder)
        app.wait_for('eval "box.editor.state.scene != 0"', "true", what="the scene loaded again")
        wait_order(app, lambda o: "crate" in o, "crate after the scene is opened again")
        app.check(ev(app, 'box.editor.root_lookup(\\"crate\\").target(flecs.core.IsA).path()') ==
                  "Crate", "crate is not a Crate")
    finally:
        remove(app, folder)
