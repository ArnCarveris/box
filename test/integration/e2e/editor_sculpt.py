import json
import os
import tempfile

from box_client import Failure, parse_value

APP = "apps/boxrun"
SCENE = "test/assets/scenes/editor_terrain.flecs"
ARGS = ["--edit", SCENE]

REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(
    __file__)))))

UNDO = 'eval "box.editor.state.undo.count()"'
CODE = 'eval "box.editor.script_code(box.editor.state.scene)"'

LAND = """using box.surface
using box.transform
using box.texture
using box.terrain

window {
  Surface: {width: 1280, height: 720, vsync: true}
}

relief { Path: {path: "test/assets/textures/tiles_base.png"} }

land {
  base { nodes.Constant: {value: {2, 2, 2, 2}} }
  Terrain: {height: base, tile_size: 16, resolution: 33, levels: 3, extent: 64,
    min_height: -20, max_height: 20}
}
"""


def value(out):
    v = parse_value(out)
    return next(iter(v.values())) if isinstance(v, dict) and len(v) == 1 else v


def code(app):
    return value(app.exec(CODE))


def steps(app):
    return value(app.exec(UNDO))


def project(app):
    out = os.path.join(REPO, "test", "integration", "out")
    os.makedirs(out, exist_ok=True)
    folder = os.path.relpath(tempfile.mkdtemp(prefix="editor_sculpt_", dir=out), REPO)
    with open(os.path.join(REPO, folder, "scene.flecs"), "w") as f:
        f.write(LAND)
    path = folder + "/scene.flecs"
    app.exec("edit.open_scene %s" % path)
    app.wait_for('eval "box.editor.state.scene_file"', json.dumps(path), what="the open %s" % path)
    app.wait_for('eval "box.editor.state.scene != 0"', "true", what="the loaded scene")
    return folder


def height_near(app, x, z, expected, what):
    cmd = 'eval "box.terrain.height(land, %g, %g)"' % (x, z)
    app.wait_for(cmd, lambda out: abs(float(value(out)) - expected) < 0.02,
                 what="%s: a height of %g at %g, %g" % (what, expected, x, z))


def expect_failure(app, cmd, message):
    try:
        out = app.exec(cmd)
    except Failure as e:
        app.check(message in (e.output or ""), "%s failed without saying '%s': %s" %
                  (cmd, message, e.output))
        return
    app.fail("%s did not fail, it returned %s" % (cmd, out), cmd, out)


def test_ramp_is_a_modifier(app):
    project(app)
    height_near(app, 0, 0, 2, "the ground")
    before = steps(app)
    made = value(app.exec("edit.ramp land -10 2 0 10 6 0 4"))
    app.check(made == "land.ramp", "edit.ramp made %s" % made)
    app.check(steps(app) == before + 1, "the ramp is not one step")
    text = code(app)
    app.check("TargetPath" in text and "Path3D" in text, "the scene has no ramp: %s" % text)
    app.wait_for('eval "land.ramp[box.terrain.TerrainModifierStatus].resolved"', "true",
                 what="the resolved ramp")
    height_near(app, 0, 0, 4, "the middle of the ramp")
    height_near(app, -5, 0, 3, "a quarter of the ramp")
    app.exec("edit.undo")
    height_near(app, 0, 0, 2, "the ground after the undo")
    expect_failure(app, "edit.ramp land 0 0 0 1 0 0 0", "A ramp has a width")


def test_stamp_is_a_modifier(app):
    project(app)
    before = steps(app)
    made = value(app.exec("edit.stamp land relief 0 0 8 3"))
    app.check(made == "land.stamp", "edit.stamp made %s" % made)
    app.check(steps(app) == before + 1, "the stamp is not one step")
    text = code(app)
    app.check("ModifierImage" in text and "relief" in text, "the scene has no stamp: %s" % text)
    app.wait_for('eval "box.terrain.height(land, 0, 0) > 2.01"', "true",
                 what="the stamp raising the ground")
    expect_failure(app, "edit.stamp land relief 0 0 0 1", "A stamp has a size")


def test_sculpt_brushes(app):
    folder = project(app)
    height_near(app, 0, 0, 2, "the ground")
    app.check(value(app.exec("edit.sculpt_raise land 0 0 4 2")) is True, "the raise did nothing")
    app.check("ModifierSculpt" in code(app), "the scene has no sculpt layer")
    height_near(app, 0, 0, 4, "the raise")
    height_near(app, 2, 0, 2 + 2 * 0.5625, "the edge of the raise")
    app.check(value(app.exec("edit.sculpt_lower land 0 0 4 1")) is True, "the lower did nothing")
    height_near(app, 0, 0, 3, "the lower")
    app.check(value(app.exec("edit.sculpt_flatten land 0 0 2 2 1")) is True,
              "the flatten did nothing")
    height_near(app, 0, 0, 2, "the flatten")
    app.check(value(app.exec("edit.sculpt_raise land 0 0 1 4")) is True, "the spike did nothing")
    height_near(app, 0, 0, 6, "the spike")
    app.check(value(app.exec("edit.sculpt_smooth land 0 0 2 1")) is True,
              "the smooth did nothing")
    cmd = 'eval "box.terrain.height(land, 0, 0)"'
    app.wait_for(cmd, lambda out: float(value(out)) < 5.9, what="the smoothed spike")
    app.check(value(app.exec("edit.sculpt_save land")) is True, "the save failed")
    saved = os.path.join(REPO, folder, "scene_sculpt", "land")
    files = sorted(os.listdir(saved))
    app.check(files == ["-1_-1.png", "-1_0.png", "0_-1.png", "0_0.png"],
              "the sculpt saved %s" % files)
