"""Entity members of components in the inspector over the shell endpoints: adding a component
writes only the members that differ from its default, a member that names no entity is 0, and
the inspector edits every entity member the editor writes (none, a path, #0 of an older script)
as a literal.

Every case runs in a fresh apps/boxrun process that opens the editor (--edit) on
test/assets/scenes/editor_material.flecs (named from the repository root), which declares the
texture fan, the material prefab Stone with the shape linked that inherits it, the shape plain
and the entities refs and legacy without a shape.
"""
import json
import os
import shutil
import tempfile

from box_client import parse_value

APP = "apps/boxrun"
ARGS = ["--edit", "test/assets/scenes/editor_material.flecs"]

PBR = "box.material.PbrTextures"
BLEND = "box.material.texture.Blend"


def value(out):
    v = parse_value(out)
    return list(v.values())[0] if isinstance(v, dict) and len(v) == 1 else v


def inner(row):
    return list(row["fields"][0]["value"].values())[0]


def component_of(v):
    c = v["component"]
    return c[0] if isinstance(c, list) else c


def source(app, entity):
    return value(app.exec('eval "flecs.script.shell.commands.script.script_source(%s)"' % entity))


def editors(app, entity, component):
    """The member editors of a component of the active entity by member path."""
    return {inner(r)["path"]: inner(r) for r in parse_value(app.exec("query box.editor.PropEditor"))
            if inner(r)["e"] == entity and component_of(inner(r)) == component}


def section_note(app, entity, component):
    for r in parse_value(app.exec("query box.editor.SectionHeader")):
        v = inner(r)
        if v["e"] == entity and component_of(v) == component:
            return v["note"]
    return None


def select(app, entity, component, paths):
    app.exec("edit.select %s" % entity)
    app.wait_for("query box.editor.PropEditor", lambda out: all(
        p in editors(app, entity, component) for p in paths),
        what="the editors of %s of %s" % (component, entity))


def test_add_writes_literal_default(app):
    app.exec("edit.select refs")
    app.exec("edit.add refs %s" % PBR)
    text = source(app, "refs")
    app.check("#0" not in text, "adding PbrTextures wrote #0: %s" % text)
    app.check("PbrTextures: {}" in text, "adding PbrTextures wrote %s" % text)
    select(app, "refs", PBR, ["albedo", "emissive", "orm", "normal"])
    app.check(section_note(app, "refs", PBR) == "",
              "the section of the added PbrTextures says %r" % section_note(app, "refs", PBR))
    for path, e in editors(app, "refs", PBR).items():
        app.check(not e["locked"], "the editor of %s is locked" % path)
        app.check(value(app.exec('eval "box.std.reflect.get(refs, %s, \\"%s\\")"' %
                                 (PBR, path))) == "",
                  "the absent %s does not show its default" % path)

    app.exec("edit.set refs %s emissive fan" % PBR)
    text = source(app, "refs")
    app.check("PbrTextures: {emissive: fan}" in text, "setting emissive wrote %s" % text)


def test_assign_and_clear_entity_member(app):
    app.exec("edit.add refs %s" % PBR)
    app.exec("edit.set refs %s albedo fan" % PBR)
    app.check("PbrTextures: {albedo: fan}" in source(app, "refs"),
              "assigning albedo wrote %s" % source(app, "refs"))
    app.expect('eval "refs[%s].albedo.path()"' % PBR, '"fan"')

    app.exec('edit.set refs %s albedo ""' % PBR)
    app.check("PbrTextures: {albedo: 0}" in source(app, "refs"),
              "clearing albedo wrote %s" % source(app, "refs"))
    app.expect('eval "refs[%s].albedo == 0"' % PBR, "true")

    app.exec("edit.undo")
    app.check("albedo: fan" in source(app, "refs"), "undo of the clear left %s" %
              source(app, "refs"))
    app.expect('eval "refs[%s].albedo.path()"' % PBR, '"fan"')


def test_hash_zero_is_a_literal(app):
    select(app, "legacy", PBR, ["albedo", "normal"])
    app.check(section_note(app, "legacy", PBR) != "computed",
              "PbrTextures with #0 shows as computed")
    eds = editors(app, "legacy", PBR)
    app.check(not eds["albedo"]["locked"] and not eds["normal"]["locked"],
              "the entity members of PbrTextures with #0 are locked")
    app.exec("edit.set legacy %s albedo fan" % PBR)
    app.check("PbrTextures: {albedo: fan, normal: fan}" in source(app, "legacy"),
              "assigning albedo over #0 wrote %s" % source(app, "legacy"))


def test_entity_array_elements(app):
    select(app, "legacy", BLEND, ["layers[0]", "layers[3]"])
    eds = editors(app, "legacy", BLEND)
    for i in range(4):
        e = eds["layers[%d]" % i]
        app.check(e["kind"] == "entity" and not e["locked"],
                  "layer %d is edited as %s, locked %s" % (i, e["kind"], e["locked"]))
    app.check(section_note(app, "legacy", BLEND) != "computed", "texture.Blend shows as computed")

    app.exec('edit.set legacy %s layers[1] ""' % BLEND)
    app.check("texture.Blend: {layers: [#0, 0]}" in source(app, "legacy"),
              "clearing a layer wrote %s" % source(app, "legacy"))
    app.exec("edit.set legacy %s layers[3] fan" % BLEND)
    text = source(app, "legacy")
    app.check("layers: [0, 0, 0, fan]" in text and "#0" not in text.split("texture.Blend")[1],
              "setting a layer that is not written wrote %s" % text)
    app.expect('eval "legacy[%s].layers[3].path()"' % BLEND, '"fan"')
    app.exec("edit.undo")
    app.check("texture.Blend: {layers: [#0, 0]}" in source(app, "legacy"),
              "undo left %s" % source(app, "legacy"))


def test_override_of_inherited_member_keeps_the_others(app):
    app.exec("edit.set linked box.material.PbrMaterial roughness 0.9")
    app.check("PbrMaterial: {metallic: 0.5, roughness: 0.9}" in source(app, "linked"),
              "overriding roughness wrote %s" % source(app, "linked"))
    app.expect('eval "linked[box.material.PbrMaterial].metallic"', "0.5")
    app.exec("edit.undo")
    app.check("PbrMaterial" not in source(app, "linked"), "undo left %s" % source(app, "linked"))
    app.expect('eval "box.std.reflect.owns(linked, box.material.PbrMaterial)"', "false")
    app.expect('eval "linked[box.material.PbrMaterial].roughness"', "0.3")


REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(
    __file__)))))

SCENE_VIEW = "box.editor.vp_0.views.scene_view"

FOCUS = ('eval "box.ui.FocusStatus[box.ui.FocusStatus].focused != 0 ? '
         'box.ui.FocusStatus[box.ui.FocusStatus].focused.path() : \\"\\""')

PROJECT_SCENE = """using box.transform
using box.geometry
using box.material
using box.camera
using box.view
using box.surface
using box.light

window {
  Surface: {width: 1280, height: 720, vsync: true}
}

camera {
  Position: {0, 2, 6}
  Camera: {fov: 60, aspect_ratio: 1.7777778}
}

view {
  View: {camera: camera, clear: {enabled: true, color: {20, 20, 30, 255}}}
}

sun {
  Rotation: {-0.8, 0.5, 0}
  DirectionalLight: {}
}

crate {
  Position: {-1.5, 0, 0}
  Box: {1, 1, 1}
  Rgb: {180, 120, 60}
  PbrMaterial: {metallic: 0.2, roughness: 0.6}
}

ball {
  Position: {1.5, 0, 0}
  Box: {1, 1, 1}
}
"""

CRATE = """prefab Crate {
  Rgb: {r: 180, g: 120, b: 60}
  PbrMaterial: {metallic: 0.2, roughness: 0.6}
  PbrTextures: {albedo: fan}
}"""


def ev(app, expr):
    return value(app.exec('eval "%s"' % expr))


def project(app):
    out = os.path.join(REPO, "test", "integration", "out")
    os.makedirs(out, exist_ok=True)
    folder = os.path.relpath(tempfile.mkdtemp(prefix="editor_material_", dir=out), REPO)
    with open(os.path.join(REPO, folder, "scene.flecs"), "w") as f:
        f.write(PROJECT_SCENE)
    shutil.copy(os.path.join(REPO, "test", "assets", "materials", "fan_blades.svg"),
                os.path.join(REPO, folder, "fan.svg"))
    app.exec("edit.open_scene %s/scene.flecs" % folder)
    app.wait_for('eval "box.editor.state.scene_file"',
                 lambda out: value(out) == folder + "/scene.flecs", what="the scene of the project")
    app.wait_for('eval "box.editor.state.scene != 0"', "true", what="the scene loaded")
    app.exec("edit.asset_root %s" % folder)
    app.exec("edit.browse %s" % folder)
    app.wait_input()
    app.wait_for("query box.editor.TreeRow", lambda out: any(
        inner(r)["e"] == "ball" for r in parse_value(out)), what="the row of ball")
    tile(app, folder + "/fan.svg")
    return folder


def remove(app, folder):
    app.exec("edit.asset_root test/assets")
    app.exec("edit.open_scene %s" % ARGS[1])
    app.wait_for('eval "box.editor.state.scene_file"', lambda out: value(out) == ARGS[1],
                 what="the scene of the case")
    app.wait_frames(5)
    shutil.rmtree(os.path.join(REPO, folder), ignore_errors=True)


def scene_code(app):
    return ev(app, "box.editor.script_code(box.editor.state.scene)")


def materials_code(app, folder):
    return ev(app, 'box.editor.script_code(box.command.commands.script_of('
              '\\"%s/scene/materials.flecs\\"))' % folder)


def errors(app):
    return ev(app, "flecs.script.shell.commands.script.script_errors()")


def status(app, entity, component, path):
    return ev(app, 'box.editor.surface_status(%s, %s, \\"%s\\")' % (entity, component, path))


def center(app, entity):
    p = parse_value(app.exec("get %s box.transform.WorldTransform.position" % entity))
    point = parse_value(app.exec('eval "box.picking.project(box.editor.ui.view, {%g, %g, 0})"' %
                                 (p["x"], p["y"])))
    point = point.get("ScreenPoint", point)
    return int(round(point["x"])), int(round(point["y"]))


def to_window(app, p):
    s = ev(app, "box.picking.project(%s, {%.6f, %.6f, %.6f})" % ((SCENE_VIEW,) + tuple(p)))
    r = ev(app, "box.editor.state.rects[0]")
    app.check(s["valid"], "%s is not in front of the camera" % (p,))
    return int(round(s["x"] + r["x"])), int(round(s["y"] + r["y"]))


def click(app, entity):
    app.exec("mouse_click left [%d, %d]" % center(app, entity))
    app.wait_input()


def drag(app, start, end):
    app.exec("mouse_drag left [%d, %d] [%d, %d] 10" % (start + end))
    app.wait_input()


def find(app, template, match, what):
    name = template if "." in template else "editor." + template
    out = app.wait_for("query box.%s" % name, lambda out: any(
        match(inner(r)) for r in parse_value(out)), what=what)
    return [r["entity"] for r in parse_value(out) if match(inner(r))][0]


def slot(app, entity, name):
    return find(app, "TextureSlot", lambda v: v["e"] == entity and v["slot"] == name,
                "the %s slot of %s" % (name, entity))


def tile(app, path):
    return find(app, "AssetTile", lambda v: v["asset"]["path"] == path, "the tile of %s" % path)


def choice(app, label):
    return find(app, "TextureChoice", lambda v: v["label"] == label,
                "the choice %s of the list of textures" % label)


def button(app, label):
    return find(app, "toolkit.Button", lambda v: v["label"] == label, "the button %s" % label)


def wait_source(app, entity, part, what):
    app.wait_for('eval "flecs.script.shell.commands.script.script_source(%s)"' % entity,
                 lambda out: part in value(out), what=what)


def save_crate(app, folder):
    app.exec("edit.texture_assign_image crate albedo %s/fan.svg" % folder)
    app.exec('edit.material_save crate ""')


def test_drop_image_on_slot_and_clear(app):
    folder = project(app)
    try:
        app.exec("edit.select crate")
        albedo = slot(app, "crate", "albedo")
        drag(app, center(app, tile(app, folder + "/fan.svg")), center(app, albedo))
        wait_source(app, "crate", "albedo: fan", "fan in the albedo slot of crate")
        code = scene_code(app)
        app.check('fan {\n  box.texture.Path: {path: "%s/fan.svg"}\n}' % folder in code,
                  "dropping fan.svg declared %s" % code)
        app.check(code.index("fan {") < code.index("crate {"), "fan is declared after crate")
        app.check("PbrTextures: {albedo: fan}" in
                  source(app, "crate"), "the drop wrote %s" % source(app, "crate"))
        app.check(errors(app) == [], "the drop left errors: %s" % errors(app))

        app.exec("edit.undo")
        app.check("fan {" not in scene_code(app) and "PbrTextures" not in source(app, "crate"),
                  "one undo left %s" % scene_code(app))
        app.exec("edit.redo")
        app.check("albedo: fan" in source(app, "crate"), "redo left %s" % source(app, "crate"))

        click(app, slot(app, "crate", "albedo") + ".clear")
        wait_source(app, "crate", "albedo: 0", "the albedo slot of crate cleared")
        app.expect('eval "crate[box.material.PbrTextures].albedo == 0"', "true")
        app.exec("edit.undo")
        app.check("albedo: fan" in source(app, "crate"), "undo of the clear left %s" %
                  source(app, "crate"))
    finally:
        remove(app, folder)


def test_slot_list_picks_texture(app):
    folder = project(app)
    try:
        app.exec("edit.select crate")
        click(app, slot(app, "crate", "normal") + ".pick")
        image = choice(app, "fan.svg")
        app.wait_for("get %s.thumb.checker.picture.texture box.texture.Path.path" % image,
                     lambda out: value(out) == folder + "/fan.svg",
                     what="the thumbnail of fan.svg")
        click(app, image)
        wait_source(app, "crate", "normal: fan", "fan in the normal slot of crate")
        app.expect('eval "box.editor.state.texture_pick"', '""')

        click(app, slot(app, "crate", "normal") + ".pick")
        fan = choice(app, "fan")
        app.check(parse_value(app.exec("get %s box.editor.TextureChoice.chosen" % fan)) is True,
                  "the texture in the slot is not marked in the list")
        click(app, choice(app, "None"))
        wait_source(app, "crate", "normal: 0", "the normal slot of crate cleared")
    finally:
        remove(app, folder)


def test_new_texture_graph(app):
    folder = project(app)
    try:
        app.exec("edit.select crate")
        click(app, slot(app, "crate", "albedo") + ".pick")
        click(app, choice(app, "New Texture Graph"))
        wait_source(app, "crate", "albedo: crate_albedo", "the new graph in the albedo slot")
        code = scene_code(app)
        app.check("crate_albedo {" in code and "box.texture.nodes.Ramp" in code and
                  "box.texture.Graph: {output: color, width: 512}" in code,
                  "the new graph is %s" % code)
        app.check(errors(app) == [], "the new graph has errors: %s" % errors(app))
        app.expect('eval "box.editor.state.source == box.editor.state.scene"', "true")
        app.wait_for('eval "crate_albedo.has(box.texture.Texture)"', "true",
                     what="the texture of the graph")
        app.exec("edit.undo")
        app.check("crate_albedo" not in scene_code(app), "one undo left %s" % scene_code(app))
    finally:
        remove(app, folder)


def test_save_apply_and_edit_shared_material(app):
    folder = project(app)
    try:
        app.exec("edit.texture_assign_image crate albedo %s/fan.svg" % folder)
        app.exec("edit.select crate")
        click(app, button(app, "Save as Material"))
        find(app, "MaterialNameField", lambda v: v["e"] == "crate", "the name of the material")
        key(app, "Enter")
        wait_source(app, "crate", "(IsA, Crate)", "crate using its material")
        mats = materials_code(app, folder)
        app.check(CRATE in mats and "fan {" in mats, "the materials script is %s" % mats)
        code = scene_code(app)
        app.check(code.startswith("include scene/materials\n") and "fan {" not in code,
                  "the scene is %s" % code)
        app.check(source(app, "crate") ==
                  "crate {\n  Position: {-1.5, 0, 0}\n  Box: {1, 1, 1}\n  (IsA, Crate)\n}",
                  "crate is %s" % source(app, "crate"))
        app.check(errors(app) == [], "saving the material left errors: %s" % errors(app))
        for c, p in [("box.material.Rgb", ""), ("box.material.PbrMaterial", "roughness"),
                     ("box.material.PbrTextures", "albedo")]:
            app.check(status(app, "crate", c, p) == "inherited",
                      "%s of crate is %r" % (c, status(app, "crate", c, p)))
        editor = find(app, "PropEditor", lambda v: v["e"] == "crate" and
                      component_of(v) == "box.material.PbrMaterial" and v["path"] == "roughness",
                      "the roughness editor of crate")
        app.check(parse_value(app.exec("get %s box.editor.PropEditor.locked" % editor)) is False,
                  "the inherited roughness is locked")

        app.exec("edit.undo")
        app.check("include" not in scene_code(app) and "Rgb: {180, 120, 60}" in
                  source(app, "crate"), "one undo left %s" % scene_code(app))
        app.check(errors(app) == [], "undo left errors: %s" % errors(app))
        app.exec("edit.redo")
        app.check(CRATE in materials_code(app, folder), "redo left %s" %
                  materials_code(app, folder))
        app.check(errors(app) == [], "redo left errors: %s" % errors(app))

        app.exec("edit.select ball")
        app.exec("edit.frame")
        app.wait_for('eval "box.editor.state.cams[0].pivot"', lambda out: abs(
            value(out)["x"] - 1.5) < 0.001, what="the pivot at ball")
        app.exec("edit.browse_kind material")
        drag(app, center(app, tile(app, "Crate")), to_window(app, (1.5, 0, 0)))
        wait_source(app, "ball", "(IsA, Crate)", "ball using Crate")
        app.expect('eval "ball[box.material.PbrTextures].albedo.path()"', '"fan"')

        app.exec("edit.set Crate box.material.Rgb r 10")
        app.expect('eval "crate[box.material.Rgb].r"', "10")
        app.expect('eval "ball[box.material.Rgb].r"', "10")
        app.check("Rgb: {r: 10, g: 120, b: 60}" in materials_code(app, folder),
                  "editing the material wrote %s" % materials_code(app, folder))

        app.exec("edit.undo")
        app.exec("edit.undo")
        app.check("IsA" not in source(app, "ball"), "undo of the drop left %s" %
                  source(app, "ball"))
    finally:
        remove(app, folder)


def test_drop_material_on_hierarchy_row(app):
    folder = project(app)
    try:
        save_crate(app, folder)
        app.exec("edit.browse_kind material")
        row = find(app, "TreeRow", lambda v: v["e"] == "ball", "the row of ball")
        drag(app, center(app, tile(app, "Crate")), center(app, row))
        wait_source(app, "ball", "(IsA, Crate)", "ball using Crate")
        app.expect('eval "box.editor.state.drop_target == 0"', "true")
    finally:
        remove(app, folder)


def test_override_reset_and_unlink(app):
    folder = project(app)
    try:
        save_crate(app, folder)
        app.exec("edit.material_apply ball Crate")
        app.exec("edit.select ball")
        app.exec("edit.set ball box.material.PbrMaterial roughness 0.9")
        app.check("PbrMaterial: {metallic: 0.2, roughness: 0.9}" in source(app, "ball"),
                  "overriding roughness wrote %s" % source(app, "ball"))
        app.check(status(app, "ball", "box.material.PbrMaterial", "roughness") == "",
                  "the overridden roughness is %r" %
                  status(app, "ball", "box.material.PbrMaterial", "roughness"))
        app.check(status(app, "ball", "box.material.Rgb", "") == "inherited",
                  "the color of ball is %r" % status(app, "ball", "box.material.Rgb", ""))

        row = find(app, "SurfaceRow", lambda v: v["e"] == "ball" and v["label"] == "Roughness",
                   "the roughness row of ball")
        click(app, row + ".reset")
        app.wait_for('eval "flecs.script.shell.commands.script.script_source(ball)"',
                     lambda out: "PbrMaterial" not in value(out), what="the override reset")
        app.expect('eval "ball[box.material.PbrMaterial].roughness"', "0.6")

        click(app, find(app, "toolkit.IconButton", lambda v: v["tip"] == "Unlink Material",
                        "the unlink button"))
        app.wait_for('eval "flecs.script.shell.commands.script.script_source(ball)"',
                     lambda out: "IsA" not in value(out), what="ball unlinked")
        text = source(app, "ball")
        app.check("Rgb: {r: 180, g: 120, b: 60}" in text and "albedo: fan" in text and
                  "PbrMaterial: {metallic: 0.2, roughness: 0.6}" in text,
                  "unlinking wrote %s" % text)
        app.check(errors(app) == [], "unlinking left errors: %s" % errors(app))
        app.exec("edit.undo")
        app.check("(IsA, Crate)" in source(app, "ball"), "undo of the unlink left %s" %
                  source(app, "ball"))
    finally:
        remove(app, folder)


def test_texture_slot_reset_uses_material(app):
    folder = project(app)
    try:
        save_crate(app, folder)
        app.exec("edit.material_apply ball Crate")
        app.exec("edit.select ball")
        app.exec("edit.texture_clear ball albedo")
        wait_source(app, "ball", "PbrTextures", "the albedo slot of ball cleared")
        app.expect('eval "ball[box.material.PbrTextures].albedo == 0"', "true")
        reset = slot(app, "ball", "albedo") + ".reset"
        app.wait_for("get %s box.toolkit.IconButton.tip" % reset, '"Use Crate"',
                     what="the reset of the albedo slot")
        app.expect("get %s box.toolkit.IconButton.enabled" % (slot(app, "ball", "orm") + ".reset"),
                   "false")
        click(app, reset)
        app.wait_for('eval "flecs.script.shell.commands.script.script_source(ball)"',
                     lambda out: "PbrTextures" not in value(out),
                     what="the albedo slot of ball back to Crate")
        app.expect('eval "box.editor.slot_texture(ball, \\"albedo\\").name()"', '"fan"')

        app.exec("edit.texture_clear ball albedo")
        app.exec("edit.texture_assign ball normal fan")
        wait_source(app, "ball", "normal: fan", "fan in the normal slot of ball")
        click(app, slot(app, "ball", "albedo") + ".reset")
        wait_source(app, "ball", "albedo: fan", "the albedo slot of ball set to the one of Crate")
        app.check("normal: fan" in source(app, "ball"), "the reset of albedo left %s" %
                  source(app, "ball"))
        app.check(errors(app) == [], "the reset left errors: %s" % errors(app))
        app.exec("edit.undo")
        app.expect('eval "ball[box.material.PbrTextures].albedo == 0"', "true")
    finally:
        remove(app, folder)


def test_save_round_trip(app):
    folder = project(app)
    try:
        save_crate(app, folder)
        app.exec("edit.material_apply ball Crate")
        app.exec("edit.texture_new_graph Crate normal")
        app.exec("edit.set Crate box.material.Rgb r 10")
        app.exec("edit.save")
        with open(os.path.join(REPO, folder, "scene", "materials.flecs")) as f:
            mats = f.read()
        app.check("crate_normal {" in mats and "Rgb: {r: 10, g: 120, b: 60}" in mats and
                  "normal: crate_normal" in mats, "the saved materials are %s" % mats)
        with open(os.path.join(REPO, folder, "scene.flecs")) as f:
            scene = f.read()
        app.check(scene.startswith("include scene/materials\n") and "(IsA, Crate)" in scene,
                  "the saved scene is %s" % scene)

        app.exec("edit.open_scene %s/scene.flecs" % folder)
        app.wait_for('eval "box.editor.state.scene != 0"', "true", what="the scene loaded again")
        app.check(errors(app) == [], "the saved scene has errors: %s" % errors(app))
        app.expect('eval "ball[box.material.Rgb].r"', "10")
        app.expect('eval "ball[box.material.PbrTextures].normal.path()"', '"crate_normal"')
        app.expect('eval "crate[box.material.PbrTextures].albedo.path()"', '"fan"')
        app.expect('eval "box.editor.material_of(ball).path()"', '"Crate"')
    finally:
        remove(app, folder)


def test_texture_keeps_final_newline_of_scene(app):
    folder = project(app)
    try:
        app.exec("edit.texture_assign_image crate albedo %s/fan.svg" % folder)
        for redo in [False, True]:
            if redo:
                app.exec("edit.undo")
                app.exec("edit.redo")
            app.exec("edit.save")
            with open(os.path.join(REPO, folder, "scene.flecs")) as f:
                scene = f.read()
            app.check("albedo: fan" in scene and scene.endswith("}\n") and
                      not scene.endswith("\n\n"), "the saved scene ends with %r" % scene[-40:])
    finally:
        remove(app, folder)


def lit(app):
    at = int(app.exec('eval "box.editor.state.texture_at"'))
    rows = [inner(r) for r in parse_value(app.exec("query box.editor.TextureChoice"))]
    return [r["label"] for r in rows if r["index"] == at]


def key(app, name):
    app.exec("key_press %s" % name)
    app.wait_input()


def test_slot_list_keyboard(app):
    folder = project(app)
    try:
        app.exec("edit.select crate")
        click(app, slot(app, "crate", "normal") + ".pick")
        choice(app, "fan.svg")
        app.check(lit(app) == ["None"], "the list opened with %s lit" % lit(app))
        key(app, "ArrowDown")
        app.check(lit(app) == ["New Texture Graph"], "ArrowDown lit %s" % lit(app))
        key(app, "ArrowUp")
        key(app, "ArrowUp")
        app.check(lit(app) == ["fan.svg"], "ArrowUp from the first row lit %s" % lit(app))

        app.exec("key_type fan")
        app.wait_input()
        app.wait_for('eval "box.editor.state.texture_filter"', '"fan"', what="the filter")
        app.check(lit(app) == ["fan.svg"], "typing lit %s" % lit(app))
        key(app, "Enter")
        wait_source(app, "crate", "normal: fan", "fan in the normal slot of crate")
        app.expect('eval "box.editor.state.texture_pick"', '""')

        click(app, slot(app, "crate", "normal") + ".pick")
        choice(app, "None")
        key(app, "Escape")
        app.wait_for('eval "box.editor.state.texture_pick"', '""', what="the list closed")
        app.expect('eval "box.editor.state.active.path()"', '"crate"')
    finally:
        remove(app, folder)


def test_slot_list_reaches_every_image(app):
    app.exec("edit.asset_scan")
    app.exec("edit.select plain")
    click(app, slot(app, "plain", "normal") + ".pick")
    choice(app, "None")
    count = ev(app, "box.editor.texture_pick_entries().count()")
    app.check(count > 100, "the list has %d entries" % count)
    key(app, "ArrowUp")
    app.check(int(app.exec('eval "box.editor.state.texture_at"')) == count - 1,
              "ArrowUp from the first row did not light the last")
    last = find(app, "TextureChoice", lambda v: v["index"] == count - 1, "the last row")
    area = last.split(".rows.")[0]
    top = parse_value(app.exec("get %s box.layout.Content" % area))["y"]
    app.check(top > 0, "the list did not scroll to the last row")
    y = parse_value(app.exec("get %s box.transform.WorldTransform.position" % last))["y"]
    a = parse_value(app.exec("get %s box.transform.WorldTransform.position" % area))["y"]
    h = parse_value(app.exec("get %s box.layout.Bounds" % area))["height"]
    app.check(abs(y - a) <= h / 2, "the last row is outside the list: %g of %g" % (y - a, h))
    app.exec("key_press Escape")


def test_save_material_asks_for_its_name(app):
    folder = project(app)
    try:
        app.exec("edit.select crate")
        click(app, button(app, "Save as Material"))
        field = find(app, "MaterialNameField", lambda v: v["e"] == "crate",
                     "the name of the material")
        app.wait_for(FOCUS, lambda out: value(out) == field + ".input", what="the focused name")
        status = value(app.exec("get %s.input box.ui.TextEditStatus" % field))
        app.check(status["anchor"] == 0 and status["caret"] == len("Crate"),
                  "the name field selects %d to %d" % (status["anchor"], status["caret"]))
        app.exec("key_type %s" % json.dumps("brick wall"))
        key(app, "Enter")
        wait_source(app, "crate", "(IsA, BrickWall)", "crate using BrickWall")
        app.check("prefab BrickWall {" in materials_code(app, folder),
                  "the materials script is %s" % materials_code(app, folder))
        app.expect('eval "box.editor.state.material_naming"', '""')

        app.exec("edit.set ball box.material.Rgb r 10")
        app.exec("edit.select ball")
        click(app, button(app, "Save as Material"))
        field = find(app, "MaterialNameField", lambda v: v["e"] == "ball",
                     "the name of the material of ball")
        app.wait_for(FOCUS, lambda out: value(out) == field + ".input", what="the focused name")
        app.exec("key_type BrickWall")
        key(app, "Enter")
        app.expect('eval "box.editor.state.status"', '"BrickWall already exists"')
        app.check("(IsA" not in source(app, "ball"), "ball is %s" % source(app, "ball"))
        app.expect('eval "box.editor.state.material_naming"', '"ball"')
        key(app, "Escape")
        app.wait_for('eval "box.editor.state.material_naming"', '""', what="the name closed")
        app.expect('eval "box.editor.state.active.path()"', '"ball"')
        app.check(errors(app) == [], "naming the material left errors: %s" % errors(app))
    finally:
        remove(app, folder)


def test_new_component_writes_only_changed_members(app):
    folder = project(app)
    try:
        app.exec("edit.select crate")
        click(app, slot(app, "crate", "albedo") + ".pick")
        click(app, choice(app, "fan.svg"))
        wait_source(app, "crate", "PbrTextures:", "the textures of crate")
        app.check("PbrTextures: {albedo: fan}\n" in source(app, "crate"),
                  "the slot wrote %s" % source(app, "crate"))
        app.exec("edit.set ball box.material.Emissive strength 2")
        app.check("Emissive: {strength: 2}\n" in source(app, "ball"),
                  "the member wrote %s" % source(app, "ball"))
        app.check(errors(app) == [], "the edits left errors: %s" % errors(app))

        app.exec('edit.material_save crate ""')
        app.exec("edit.material_unlink crate")
        app.check("PbrTextures: {albedo: fan}\n" in source(app, "crate") and
                  "(IsA" not in source(app, "crate"), "unlink wrote %s" % source(app, "crate"))
    finally:
        remove(app, folder)
