import json
import os
import shutil
import tempfile

from box_client import parse_value

APP = "apps/boxrun"
SCENE = "test/assets/scenes/editor_terrain.flecs"
ARGS = ["--edit", SCENE]

REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(
    __file__)))))

SCENE_VIEW = "box.editor.vp_0.views.scene_view"
TOOL = 'eval "box.editor.state.tool"'

LAND = """using box.surface
using box.transform
using box.texture
using box.terrain

window {
  Surface: {width: 1280, height: 720, vsync: true}
}

grass { TerrainMaterial: {} }
dirt { TerrainMaterial: {} }
meadow { Biome: {layers: [{material: grass}]} }

land {
  base { nodes.Constant: {value: {0, 0, 0, 0}} }
  Terrain: {height: base, biome: meadow, tile_size: 16, resolution: 33, levels: 3, extent: 64,
    min_height: -20, max_height: 20}
}
"""


def value(out):
    v = parse_value(out)
    return next(iter(v.values())) if isinstance(v, dict) and len(v) == 1 else v


def run(app, cmd):
    out = app.exec(cmd)
    app.wait_input()
    return out


def project(app):
    out = os.path.join(REPO, "test", "integration", "out")
    os.makedirs(out, exist_ok=True)
    folder = os.path.relpath(tempfile.mkdtemp(prefix="editor_paint_", dir=out), REPO)
    with open(os.path.join(REPO, folder, "scene.flecs"), "w") as f:
        f.write(LAND)
    path = folder + "/scene.flecs"
    app.exec("edit.open_scene %s" % path)
    app.wait_for('eval "box.editor.state.scene_file"', json.dumps(path), what="the open %s" % path)
    app.wait_for('eval "box.editor.state.scene != 0"', "true", what="the loaded scene")
    return folder


def screen(app, x, z):
    """The point of the window where the viewport shows a point of the ground."""
    s = value(app.exec('eval "box.picking.project(%s, {%.6f, 0, %.6f})"' % (SCENE_VIEW, x, z)))
    r = value(app.exec('eval "box.editor.state.rects[0]"'))
    app.check(s["valid"], "%g, %g is not in front of the camera" % (x, z))
    return round(s["x"] + r["x"]), round(s["y"] + r["y"])


def weight_above(app, x, z, material, least, what):
    cmd = 'eval "box.terrain.material_weight(land, %g, %g, %s)"' % (x, z, material)
    app.wait_for(cmd, lambda out: float(value(out)) > least, what=what)


def test_brush_paints_material(app):
    folder = project(app)
    try:
        run(app, "edit.select land")
        weight_above(app, 0, 0, "grass", 0.99, "the grass of the meadow")
        run(app, "edit.paint_brush land dirt")
        app.wait_for(TOOL, '"paint"', what="the paint tool")
        run(app, "edit.paint_radius 2")
        run(app, "edit.paint_strength 1")
        a, b = screen(app, -3, 0), screen(app, 3, 0)
        app.exec("mouse_move [%d, %d]" % a)
        app.wait_input()
        shown = 'eval "box.editor.lookup(\\"vp_0.gizmos.material_brush.seg_0\\") != 0"'
        app.wait_for(shown, "true", what="the ring of the brush")
        app.exec("mouse_drag left [%d, %d] [%d, %d] 12" % (a[0], a[1], b[0], b[1]))
        app.wait_input()
        app.wait_for('eval "box.editor.lookup(\\"land.paint_dirt\\") == 0 && '
                     'land.lookup(\\"paint_dirt\\") != 0"', "true", what="the paint area")
        weight_above(app, 0, 0, "dirt", 0.9, "the painted dirt")
        weight_above(app, 0, 6, "grass", 0.99, "the grass beside the stroke")

        run(app, "edit.paint_eraser land")
        app.exec("mouse_click left [%d, %d]" % screen(app, 0, 0))
        app.wait_input()
        weight_above(app, 0, 0, "grass", 0.9, "the grass where the paint was erased")

        app.check(value(app.exec("edit.paint_save land")) is True, "the save failed")
        saved = os.path.join(REPO, folder, "scene_paint", "land", "dirt")
        app.check(len(os.listdir(saved)) > 0, "the paint saved no tile")
    finally:
        shutil.rmtree(os.path.join(REPO, folder), ignore_errors=True)


def test_overlays(app):
    folder = project(app)
    try:
        run(app, "edit.select land")
        weight_above(app, 0, 0, "grass", 0.99, "the grass of the meadow")
        run(app, "edit.terrain_overlay weight grass")
        app.exec("mouse_move [%d, %d]" % screen(app, 0, 0))
        app.wait_input()
        dot = 'eval "box.editor.lookup(\\"vp_0.gizmos.overlay.dot_7_7\\") != 0"'
        app.wait_for(dot, "true", what="the weight of the grass")
        run(app, 'edit.terrain_overlay budget ""')
        app.wait_for(dot, "false", what="no cell over budget")
        run(app, 'edit.terrain_overlay none ""')
        app.wait_for(dot, "false", what="no overlay")
    finally:
        shutil.rmtree(os.path.join(REPO, folder), ignore_errors=True)
