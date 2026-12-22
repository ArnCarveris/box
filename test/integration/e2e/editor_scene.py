"""Building a scene from an empty window in the editor over the shell endpoints: the Scene row on
top of the Hierarchy shows the settings of the scene in the inspector, which adds and edits
singletons in $ blocks of the scene script, and the Create menu makes a game camera, a first
person player, a sky, a fog volume, a reflection probe and lights that work in one undo step.
Saved scenes load again with the same settings and entities, and Play shows the game camera.

Every case runs in a fresh apps/boxrun process that opens the editor (--edit) on
test/assets/scenes/editor_scene.flecs (named from the repository root), which declares only its
own 1280x720 window Surface. Cases that save open a copy of it in a folder of their own that they
make under test/integration/out and remove again.
"""
import json
import os
import shutil
import tempfile

from box_client import Failure, parse_value

APP = "apps/boxrun"
SCENE = "test/assets/scenes/editor_scene.flecs"
ARGS = ["--edit", SCENE]

REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(
    __file__)))))

INSPECTOR = "box.editor.ui.screen.body.right.dock.body.inspector"
ADDER = INSPECTOR + ".scene.list.add"
PICKER = ADDER + ".picker"
UNDO = 'eval "box.editor.state.undo.count()"'
CODE = 'eval "box.editor.script_code(box.editor.state.scene)"'


def value(out):
    v = parse_value(out)
    return next(iter(v.values())) if isinstance(v, dict) and len(v) == 1 else v


def center(app, entity):
    p = value(app.exec("get %s box.transform.WorldTransform.position" % entity))
    s = value(app.exec('eval "box.picking.project(box.editor.ui.view, {%g, %g, 0})"' %
                       (p["x"], p["y"])))
    return int(s["x"]), int(s["y"])


def click(app, entity):
    app.exec("mouse_click left [%d, %d]" % center(app, entity))
    app.wait_input()


def code(app):
    return value(app.exec(CODE))


def has(app, entity, component):
    return app.exec('eval "%s.has(%s)"' % (entity, component)) == "true"


def alive(app, path):
    parent, _, _ = path.rpartition(".")
    return path in (parse_value(app.exec("ls %s" % parent)) or [])


def menu_rows(app):
    result = {}
    for r in parse_value(app.exec("query box.editor.MenuRow")):
        row = r["fields"][0]["value"]["box.editor.MenuRow"]
        result[row["item"]["label"]] = r["entity"]
    return result


def menu_row(app, label):
    app.wait_for("query box.editor.MenuRow", lambda out: label in menu_rows(app),
                 what="the menu row %s" % label)
    return menu_rows(app)[label]


def hover(app, label):
    app.exec("mouse_move [%d, %d]" % center(app, menu_row(app, label)))
    app.wait_input()


def create(app, path, name):
    app.exec("edit.menu Create")
    for label in path[:-1]:
        hover(app, label)
    click(app, menu_row(app, path[-1]))
    app.wait_for('eval "box.editor.state.active != 0 ? box.editor.state.active.path() : \\"\\""',
                 json.dumps(name), what="the new %s" % name)


def scene_row(app):
    out = app.wait_for("query box.editor.SceneRow", lambda out: len(parse_value(out)) == 1,
                       what="the Scene row of the Hierarchy")
    return parse_value(out)[0]["entity"]


def select_scene(app):
    click(app, scene_row(app))
    app.wait_for('eval "box.editor.state.scene_selected"', "true", what="the selected Scene")


def add_to_scene(app, typed, component):
    select_scene(app)
    app.wait_for('eval "box.editor.lookup(\\"%s.add\\") != 0"' %
                 ADDER.replace("box.editor.", "", 1), "true", what="the Add Component button")
    click(app, ADDER + ".add")
    app.wait_for('eval "box.editor.state.adding"', "true", what="the open picker")
    app.wait_for('eval "box.ui.FocusStatus[box.ui.FocusStatus].focused.path()"',
                 '"%s.search.input"' % PICKER, what="the focused search of the picker")
    app.exec("key_type %s" % typed)
    app.wait_input()
    app.wait_for('eval "box.editor.state.component_filter"', json.dumps(typed),
                 what="the typed search")
    app.exec("key_press Enter")
    app.wait_input()
    app.wait_for('eval "%s.has(%s)"' % (component, component), "true",
                 what="the added %s" % component)


def editor(app, e, component, path):
    def find(out):
        for r in parse_value(out):
            v = r["fields"][0]["value"]["box.editor.PropEditor"]
            if v["e"] == e and v["component"] == [component] and v["path"] == path:
                return r["entity"]
        return None

    return find(app.wait_for("query box.editor.PropEditor", find,
                             what="the editor of %s %s" % (component, path)))


def retype(app, field, text):
    click(app, field)
    focus = "box.ui.FocusStatus[box.ui.FocusStatus].focused"
    app.wait_for("eval " + json.dumps('%s != 0 ? %s.path() : ""' % (focus, focus)),
                 lambda out: value(out).startswith(field), what="the focused field")
    app.exec("key_press End")
    for _ in range(12):
        app.exec("key_press Backspace")
    app.exec("key_type %s" % json.dumps(text))
    app.exec("key_press Enter")
    app.wait_input()


def project(app):
    out = os.path.join(REPO, "test", "integration", "out")
    os.makedirs(out, exist_ok=True)
    folder = os.path.relpath(tempfile.mkdtemp(prefix="editor_scene_", dir=out), REPO)
    shutil.copy(os.path.join(REPO, SCENE), os.path.join(REPO, folder, "scene.flecs"))
    open_scene(app, folder + "/scene.flecs")
    return folder


def open_scene(app, path):
    app.exec("edit.open_scene %s" % path)
    app.wait_for('eval "box.editor.state.scene_file"', json.dumps(path), what="the open %s" % path)
    app.wait_for('eval "box.editor.state.scene != 0"', "true", what="the loaded scene")


def text_of(path):
    with open(os.path.join(REPO, path)) as f:
        return f.read()


def test_scene_row_shows_scene_settings(app):
    row = scene_row(app)
    rows = [r["entity"] for r in parse_value(app.exec("query box.editor.TreeRow"))]
    app.check(rows != [], "the Hierarchy has no rows")
    app.check(all(center(app, row)[1] < center(app, r)[1] for r in rows),
              "the Scene row is not on top of the Hierarchy")

    select_scene(app)
    app.wait_for('eval "box.editor.lookup(\\"%s.scene\\") != 0"' %
                 INSPECTOR.replace("box.editor.", "", 1), "true", what="the scene inspector")
    app.check(app.exec('eval "box.editor.state.selection.count()"') == "0",
              "an entity is still selected")

    app.exec("edit.select window")
    app.wait_for('eval "box.editor.state.scene_selected"', "false",
                 what="the Scene row deselected by an entity")


def test_add_and_edit_scene_setting(app):
    steps = value(app.exec(UNDO))
    add_to_scene(app, "ambientl", "box.light.AmbientLight")
    app.check("$ {\n  box.light.AmbientLight: {}\n}" in code(app),
              "the scene script has no $ block for AmbientLight: %s" % code(app))
    app.wait_for(UNDO, str(steps + 1), what="one undo step for Add AmbientLight")

    e = editor(app, "box.light.AmbientLight", "box.light.AmbientLight", "intensity")
    retype(app, e + ".number", "0.25")
    app.wait_for("get box.light.AmbientLight box.light.AmbientLight.intensity", "0.25",
                 what="the typed intensity")
    app.check("box.light.AmbientLight: {intensity: 0.25}" in code(app),
              "the scene script does not keep the intensity: %s" % code(app))

    app.exec("edit.undo")
    app.wait_for("get box.light.AmbientLight box.light.AmbientLight.intensity",
                 lambda out: value(out) != 0.25, what="the undone intensity")
    app.exec("edit.undo")
    app.wait_for('eval "box.light.AmbientLight.has(box.light.AmbientLight)"', "false",
                 what="the undone AmbientLight")
    app.check("$" not in code(app), "the undo left a $ block: %s" % code(app))

    app.exec("edit.redo")
    app.wait_for('eval "box.light.AmbientLight.has(box.light.AmbientLight)"', "true",
                 what="the redone AmbientLight")


def test_remove_scene_setting(app):
    add_to_scene(app, "ambientl", "box.light.AmbientLight")
    app.exec("edit.remove box.light.AmbientLight box.light.AmbientLight")
    app.wait_for('eval "box.light.AmbientLight.has(box.light.AmbientLight)"', "false",
                 what="the removed AmbientLight")
    app.check("$" not in code(app), "the remove left a $ block: %s" % code(app))
    app.exec("edit.undo")
    app.wait_for('eval "box.light.AmbientLight.has(box.light.AmbientLight)"', "true",
                 what="the restored AmbientLight")


def test_scene_settings_save_and_load(app):
    folder = project(app)
    try:
        add_to_scene(app, "ambientl", "box.light.AmbientLight")
        e = editor(app, "box.light.AmbientLight", "box.light.AmbientLight", "intensity")
        retype(app, e + ".number", "0.5")
        app.wait_for("get box.light.AmbientLight box.light.AmbientLight.intensity", "0.5",
                     what="the typed intensity")
        app.exec("edit.scene_set box.view.Scene environment true")
        app.exec("edit.save")
        saved = text_of(folder + "/scene.flecs")
        app.check("box.light.AmbientLight: {intensity: 0.5}" in saved,
                  "the saved scene has no AmbientLight: %s" % saved)
        app.check("Surface: {width: 1280, height: 720, vsync: true}" in saved,
                  "the saved scene lost the window: %s" % saved)

        app.exec("edit.select window")
        open_scene(app, folder + "/scene.flecs")
        app.wait_for("get box.light.AmbientLight box.light.AmbientLight.intensity", "0.5",
                     what="the intensity of the loaded scene")
        select_scene(app)
        out = app.wait_for('eval "box.command.commands.edit.scene_settings(box.editor.state.scene)'
                           '.map((c) -> { c.path() })"',
                           lambda out: "box.light.AmbientLight" in value(out),
                           what="AmbientLight in the settings of the loaded scene")
        app.check(code(app).strip() == saved.strip(),
                  "the loaded scene is not the saved one: %s" % code(app))
    finally:
        shutil.rmtree(os.path.join(REPO, folder), ignore_errors=True)


def test_lights_have_defaults_and_color(app):
    create(app, ["Light", "Directional Light"], "directional_light")
    intensity = value(app.exec("get directional_light box.light.DirectionalLight.intensity"))
    app.check(intensity == 3, "the directional light has intensity %s" % intensity)
    app.check(has(app, "directional_light", "box.material.Rgb"), "the light has no Rgb")
    editor(app, "directional_light", "box.material.Rgb", "")

    create(app, ["Light", "Point Light"], "point_light")
    p = value(app.exec("get point_light box.transform.Position"))
    app.check(p["y"] > 1, "the point light is at the ground: %s" % p)
    app.check(has(app, "point_light", "box.material.Rgb"), "the point light has no Rgb")


def test_game_camera_in_one_step(app):
    steps = value(app.exec(UNDO))
    create(app, ["Game Camera"], "game_camera")
    app.wait_for(UNDO, str(steps + 1), what="one undo step for the game camera")
    view = value(app.exec("get game_camera.view box.view.View"))
    app.check("camera: game_camera," in code(app), "the view does not show the camera: %s" %
              code(app))
    app.wait_for('eval "box.editor.state.game_camera.path()"', '"game_camera"',
                 what="the game camera of the editor")
    app.check([x["effect"] for x in view["effects"]] ==
              ["game_camera.view.gtao", "game_camera.view.bloom", "game_camera.view.tonemap",
               "game_camera.view.smaa"], "the view has the effects %s" % view["effects"])
    app.check(view["shadows"]["enabled"], "the view has no shadows")
    app.wait_for('eval "box.editor.state.game_view.path()"', '"game_camera.view"',
                 what="the editor taking over the view")

    app.exec("edit.undo")
    app.wait_for(UNDO, str(steps), what="the undone game camera")
    app.check(not alive(app, "game_camera"), "the undo left the game camera")
    app.check("game_camera" not in code(app), "the undo left code: %s" % code(app))


def test_player_plays_through_its_camera(app):
    create(app, ["3D Shape", "Box"], "cube")
    app.exec("edit.set cube box.geometry.Box \"\" \"{40, 0.1, 40}\"")
    create(app, ["First-Person Player"], "player")
    app.check(has(app, "player", "box.controllers.FirstPersonController"), "no controller")
    app.wait_for('eval "box.editor.state.game_camera.path()"', '"player"',
                 what="the player as the game camera")
    scene_view = "box.editor.vp_0.views.scene_view"
    start = value(app.exec("get player box.transform.Position"))

    app.exec("key_down W")
    app.wait_frames(20)
    app.exec("key_up W")
    moved = value(app.exec("get player box.transform.Position"))
    app.check(moved == start, "the player moved before Play: %s" % moved)

    app.exec("edit.play")
    app.wait_for("get %s box.view.View.camera" % scene_view, '"player"',
                 what="the viewport showing the player camera")
    app.exec("key_down W")
    app.wait_frames(20)
    app.exec("key_up W")
    moved = value(app.exec("get player box.transform.Position"))
    app.check(abs(moved["x"] - start["x"]) + abs(moved["z"] - start["z"]) > 0.5,
              "the player did not walk while playing: %s" % moved)

    app.exec("edit.play")
    app.wait_for("get %s box.view.View.camera" % scene_view, '"box.editor.vp_0.camera"',
                 what="the editor camera after Play")
    app.check(app.exec('eval "box.editor.state.game_view.path()"') == '"player.view"',
              "the editor lost the game view")


def test_play_leaves_keys_to_the_game(app):
    create(app, ["3D Shape", "Box"], "cube")
    create(app, ["First-Person Player"], "player")
    app.exec("edit.select cube")
    app.exec("edit.tool select")
    cams = app.exec('eval "box.editor.state.cams"')

    app.exec("edit.play")
    app.wait_for('eval "box.editor.state.playing"', "true", what="the game playing")
    for key in ["W", "E", "R", "F", "G", "Delete", "Backspace", "Escape"]:
        app.exec("key_press %s" % key)
    app.wait_input()
    app.wait_frames(5)
    app.check(value(app.exec('eval "box.editor.state.tool"')) == "select",
              "a key changed the tool while playing to %s" %
              app.exec('eval "box.editor.state.tool"'))
    app.check(alive(app, "cube"), "a key deleted the cube while playing")
    app.check(app.exec('eval "box.editor.state.active.path()"') == '"cube"',
              "a key changed the selection while playing")
    app.check(app.exec('eval "box.editor.state.cams"') == cams, "a key moved the editor camera")
    app.check(app.exec('eval "box.editor.state.grid"') == "true", "a key hid the grid")

    app.exec("key_down Control")
    app.exec("key_press P")
    app.exec("key_up Control")
    app.wait_input()
    app.wait_for('eval "box.editor.state.playing"', "false", what="Ctrl+P stopping the game")
    app.exec("key_press E")
    app.wait_input()
    app.wait_for('eval "box.editor.state.tool"', '"rotate"', what="E choosing the rotate tool")


def test_create_places_kinds_where_the_view_meets_the_ground(app):
    app.exec("edit.create_kind empty")
    app.exec('edit.set entity box.transform.Position "" "{3, 1.6, -2}"')
    app.exec("edit.frame")
    app.wait_for('eval "box.editor.state.cams[0].pivot.y"', lambda out: abs(float(out) - 1.6) < 0.01,
                 what="the pivot on the entity")
    made = {}
    for kind, name in [("empty", "entity_2"), ("point_light", "point_light"),
                       ("box", "cube"), ("arch", "arch")]:
        app.exec("edit.create_kind %s" % kind)
        app.wait_for('eval "box.editor.state.active.path()"', json.dumps(name),
                     what="the new %s" % name)
        made[name] = value(app.exec("get %s box.transform.Position" % name))
        app.exec("edit.delete")

    ground = made["entity_2"]
    app.check(abs(ground["y"]) < 0.01, "the empty entity is not on the ground: %s" % ground)
    app.check(abs(ground["x"] - 3) + abs(ground["z"] + 2) > 0.5,
              "the empty entity is under the pivot, not where the view meets the ground: %s" %
              ground)
    for name, p in made.items():
        lift = 2.5 if name == "point_light" else 0
        app.check(abs(p["x"] - ground["x"]) < 0.01 and abs(p["z"] - ground["z"]) < 0.01 and
                  abs(p["y"] - lift) < 0.01,
                  "%s is at %s, not %g above %s" % (name, p, lift, ground))

    for kind, name in [("box", "cube"), ("point_light", "point_light"), ("empty", "entity")]:
        app.exec("edit.create_in %s entity" % kind)
        app.wait_for('eval "box.editor.state.active.path()"', json.dumps("entity." + name),
                     what="the new child %s" % name)
        p = value(app.exec("get entity.%s box.transform.Position" % name))
        app.check(p == {"x": 0, "y": 0, "z": 0}, "the child %s is at %s" % (name, p))


def test_environment_submenu(app):
    create(app, ["Light", "Directional Light"], "directional_light")
    create(app, ["Environment", "Sky"], "sky")
    sun = value(app.exec("get sky box.atmosphere.Atmosphere.sun"))
    app.check(sun == "directional_light", "the sky is lit by %s" % sun)

    create(app, ["Environment", "Fog Volume"], "fog_volume")
    density = value(app.exec("get fog_volume box.light.FogVolume.density"))
    app.check(density > 0, "the fog has density %s" % density)

    steps = value(app.exec(UNDO))
    create(app, ["Environment", "Reflection Probe"], "reflection_probe")
    app.wait_for(UNDO, str(steps + 1), what="one undo step for the reflection probe")
    app.check(app.exec("get box.view.Scene box.view.Scene.reflections") == "true",
              "the scene does not render reflections")
    app.check(has(app, "box.light.ReflectionBake", "box.light.ReflectionBake"),
              "there is no ReflectionBake")
    app.wait_for("get box.light.ReflectionBake box.light.ReflectionBakeStatus.converged", "true",
                 what="the baked probe")
    app.check(value(app.exec("logs error")) == "", "errors: %s" % app.exec("logs error"))

    app.exec("edit.undo")
    app.wait_for('eval "box.light.ReflectionBake.has(box.light.ReflectionBake)"', "false",
                 what="the undone ReflectionBake")
    app.check(not has(app, "box.view.Scene", "box.view.Scene"), "the undo left the Scene")
    app.check("$" not in code(app), "the undo left a $ block: %s" % code(app))


def test_engine_state_of_sky_is_read_only(app):
    status = "box.light.EnvironmentStatus"

    def notes(out):
        result = {}
        for r in parse_value(out):
            v = r["fields"][0]["value"]["box.editor.SectionHeader"]
            if v["e"] == "sky":
                result[v["component"] if isinstance(v["component"], str) else
                       v["component"][0]] = v["note"]
        return result

    create(app, ["Light", "Directional Light"], "directional_light")
    create(app, ["Environment", "Sky"], "sky")
    out = app.wait_for("query box.editor.SectionHeader", lambda out: status in notes(out) and
                       "box.light.Environment" in notes(out),
                       what="the sections of EnvironmentStatus and Environment")
    shown = notes(out)
    app.check(shown[status] == "read-only", "EnvironmentStatus says %r" % shown[status])
    app.check(shown["box.light.Environment"] == "default",
              "the Environment the sky added says %r" % shown["box.light.Environment"])
    app.check(shown["box.atmosphere.Atmosphere"] == "",
              "the Atmosphere of the script says %r" % shown["box.atmosphere.Atmosphere"])
    for r in parse_value(app.exec("query box.editor.PropEditor")):
        v = r["fields"][0]["value"]["box.editor.PropEditor"]
        if v["e"] == "sky" and v["component"] in (status, [status]):
            app.check(v["locked"], "the editor of EnvironmentStatus %s is not locked" % v["path"])

    before = code(app)
    try:
        app.exec("edit.set sky %s version 7" % status)
        app.fail("edit.set wrote EnvironmentStatus")
    except Failure as e:
        app.check("written by the engine" in (e.output or ""), "edit.set failed with %s" %
                  e.output)
    app.check(code(app) == before and "EnvironmentStatus" not in code(app),
              "the script changed: %s" % code(app))
    app.check(app.exec('eval "box.editor.component_catalog(\\"EnvironmentStatus\\")'
                       '.count()"') == "0", "EnvironmentStatus can be added")
    items = {i["label"]: i["enabled"] for i in parse_value(app.exec(
        'eval "box.editor.component_menu(sky, %s)"' % status))}
    app.check(not items["Remove Component"] and not items["Reset to Default"] and
              items["Copy Value"], "the menu of EnvironmentStatus offers %s" % items)


def test_sky_without_sun_makes_its_own(app):
    create(app, ["Environment", "Sky"], "sky")
    app.check(app.exec("get sky box.atmosphere.Atmosphere.sun") == '"sky"',
              "the sky is not lit by its own sun")
    app.check(has(app, "sky", "box.light.DirectionalLight"), "the sky has no sun")


def test_created_entities_save_and_load(app):
    folder = project(app)
    try:
        for kind in ["directional_light", "game_camera", "player", "sky", "fog_volume",
                     "reflection_probe"]:
            app.exec("edit.create_kind %s" % kind)
        app.exec("edit.save")
        saved = text_of(folder + "/scene.flecs")
        open_scene(app, folder + "/scene.flecs")
        app.wait_for('eval "box.editor.state.game_view != 0"', "true", what="the game view")
        app.check(code(app).strip() == saved.strip(), "the loaded scene is not the saved one: %r" %
                  saved)
        for path in ["game_camera.view.smaa", "player.view", "sky", "fog_volume",
                     "reflection_probe"]:
            app.check(alive(app, path), "the loaded scene has no %s" % path)
        app.check(app.exec("get sky box.atmosphere.Atmosphere.sun") == '"directional_light"',
                  "the loaded sky lost its sun")
        app.check(app.exec("get box.view.Scene box.view.Scene.reflections") == "true",
                  "the loaded scene lost its reflections")
        app.check(value(app.exec("logs error")) == "", "errors: %s" % app.exec("logs error"))
    finally:
        shutil.rmtree(os.path.join(REPO, folder), ignore_errors=True)


def test_effect_added_to_view_saves_and_loads(app):
    folder = project(app)
    try:
        app.exec("edit.create_kind player")
        app.exec('edit.create player.view grade "box.effects.ColorGrading: {contrast: 1.1}"')
        effects = [x["effect"] for x in value(app.exec("get player.view box.view.View"))["effects"]]
        effects.append("player.view.grade")
        listed = ", ".join("{effect: %s}" % e for e in effects)
        app.exec('edit.set player.view box.view.View effects "[%s]"' % listed)
        app.exec("edit.save")
        saved = text_of(folder + "/scene.flecs")
        app.check(saved.index("grade {") < saved.index("effect: player.view.grade"),
                  "the saved scene uses grade before it declares it: %s" % saved)

        open_scene(app, folder + "/scene.flecs")
        app.check(code(app).strip() == saved.strip(), "the loaded scene is %s" % code(app))
        loaded = [x["effect"] for x in value(app.exec("get player.view box.view.View"))["effects"]]
        app.check(loaded == effects, "the loaded view has the effects %s" % loaded)
    finally:
        shutil.rmtree(os.path.join(REPO, folder), ignore_errors=True)


def test_effect_declared_after_view_saves_and_loads(app):
    folder = project(app)
    try:
        app.exec("edit.create_kind game_camera")
        app.exec('edit.create 0 look "box.effects.ColorGrading: {saturation: 0.8}"')
        effects = [x["effect"] for x in
                   value(app.exec("get game_camera.view box.view.View"))["effects"]]
        effects.insert(0, "look")
        listed = ", ".join("{effect: %s}" % e for e in effects)
        app.exec('edit.set game_camera.view box.view.View effects "[%s]"' % listed)
        app.exec("edit.save")
        saved = text_of(folder + "/scene.flecs")
        app.check(saved.index("look {") < saved.index("effect: look"),
                  "the saved scene uses look before it declares it: %s" % saved)

        open_scene(app, folder + "/scene.flecs")
        app.check(code(app).strip() == saved.strip(), "the loaded scene is %s" % code(app))
        loaded = [x["effect"] for x in
                  value(app.exec("get game_camera.view box.view.View"))["effects"]]
        app.check(loaded == effects, "the loaded view has the effects %s" % loaded)
    finally:
        shutil.rmtree(os.path.join(REPO, folder), ignore_errors=True)


def test_new_scene_has_window_for_editor(app):
    out = os.path.join(REPO, "test", "integration", "out")
    os.makedirs(out, exist_ok=True)
    folder = os.path.relpath(tempfile.mkdtemp(prefix="editor_scene_", dir=out), REPO)
    try:
        path = folder + "/new.flecs"
        app.exec("edit.new_scene %s" % path)
        open_scene(app, path)
        app.check("Surface: {" in text_of(path), "the new scene has no window: %s" % text_of(path))
        app.wait_frames(5)
        app.wait_for("ls box.editor.ui", lambda out: "box.editor.ui.screen" in
                     (parse_value(out) or []), what="the editor on the window of the new scene")
        app.check(alive(app, "window"), "the new scene has no window entity")
        app.check(value(app.exec("logs error")) == "", "errors: %s" % app.exec("logs error"))
    finally:
        shutil.rmtree(os.path.join(REPO, folder), ignore_errors=True)


def test_commands_create_without_selecting_and_delete_by_path(app):
    active = 'eval "box.editor.state.active != 0 ? box.editor.state.active.path() : \\"\\""'
    app.exec("edit.create_kind empty")
    app.wait_for(active, '"entity"', what="the entity the menu path made and selected")

    made = value(app.exec("edit.create 0 crate flecs.core.Prefab"))
    app.check(made == "crate", "edit.create made %s" % made)
    app.check(value(app.exec(active)) == "entity", "edit.create changed the selection")
    made = value(app.exec("edit.instantiate crate 0 2 0 1"))
    app.check(made == "crate_2", "edit.instantiate made %s" % made)
    app.check(value(app.exec(active)) == "entity", "edit.instantiate changed the selection")

    steps = value(app.exec(UNDO))
    app.check(value(app.exec("edit.delete_entity crate_2")) == 1, "edit.delete_entity failed")
    app.check(not alive(app, "crate_2"), "edit.delete_entity left crate_2")
    app.check(value(app.exec(UNDO)) == steps + 1, "edit.delete_entity took more than one step")
    app.check(value(app.exec(active)) == "entity", "edit.delete_entity changed the selection")
    app.exec("edit.undo")
    app.check(alive(app, "crate_2"), "undo did not bring crate_2 back")

    try:
        app.exec("edit.delete_entity box.editor")
        app.fail("edit.delete_entity of an entity no script declares did not fail")
    except Failure as e:
        app.check("is not declared by a script" in (e.output or ""),
                  "edit.delete_entity box.editor failed with %s" % e.output)
    app.check(value(app.exec(UNDO)) == steps, "a failed delete added a step")

    app.exec("edit.delete")
    app.check(not alive(app, "entity"), "edit.delete left the selected entity")
    app.check(alive(app, "crate_2"), "edit.delete deleted more than the selection")
