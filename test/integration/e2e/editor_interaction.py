"""Making entities interactive in the editor over the shell endpoints: the Interaction section of
the inspector adds triggers and states, captures the pose of the entity into a state and adds
effects, each as one undo step that the scene script keeps. While the game plays, a click
toggles a door, the player walking up opens a gate, E near the player toggles a lantern and a
state plays a sound.

Every case runs in a fresh apps/boxrun process that opens the editor (--edit) on
test/assets/scenes/editor_interaction.flecs (named from the repository root), which declares its
own 1280x720 window Surface, the ground, a door with a Rotation and a lantern with a PointLight.
Cases that save open a copy of it in a folder of their own that they make under
test/integration/out and remove again.
"""
import json
import os
import re
import shutil
import tempfile

import box_client
from box_client import parse_value

APP = "apps/boxrun"
SCENE = "test/assets/scenes/editor_interaction.flecs"
ARGS = ["--edit", SCENE]

REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(
    __file__)))))

SCENE_VIEW = "box.editor.vp_0.views.scene_view"
UNDO = 'eval "box.editor.state.undo.count()"'
CODE = 'eval "box.editor.script_code(box.editor.state.scene)"'
INTERACTION = "box.interaction.Interaction"
SOUND = "test/assets/audio/long_stereo.wav"
SET_ROWS = 'eval "box.editor.interaction_effect_rows(lantern, 1, \\"set\\", 0)"'


def value(out):
    v = parse_value(out)
    return next(iter(v.values())) if isinstance(v, dict) and len(v) == 1 else v


def code(app):
    return value(app.exec(CODE))


def point(app, entity):
    p = value(app.exec("get %s box.transform.WorldTransform.position" % entity))
    s = value(app.exec('eval "box.picking.project(box.editor.ui.view, {%g, %g, 0})"' %
                       (p["x"], p["y"])))
    return round(s["x"]), round(s["y"])


def click(app, entity):
    app.exec("mouse_click left [%d, %d]" % point(app, entity))
    app.wait_input()


def click_in_inspector(app, entity):
    """Scroll the inspector until an element of it is in view and click it."""
    x, y = point(app, entity)
    for _ in range(20):
        if 100 < y < 640:
            break
        app.exec("mouse_move [%d, 400]" % x)
        app.exec("mouse_scroll 0 %d" % (-1 if y >= 640 else 1))
        app.wait_input()
        x, y = point(app, entity)
    app.exec("mouse_click left [%d, %d]" % (x, y))
    app.wait_input()


def click_in_scene(app, entity):
    """Click an entity of the scene where the viewport shows it."""
    p = value(app.exec("get %s box.transform.WorldTransform.position" % entity))
    s = value(app.exec('eval "box.picking.project(%s, {%.6f, %.6f, %.6f})"' %
                       (SCENE_VIEW, p["x"], p["y"], p["z"])))
    r = value(app.exec('eval "box.editor.state.rects[0]"'))
    app.check(s["valid"], "%s is not in front of the camera" % entity)
    app.exec("mouse_click left [%d, %d]" % (round(s["x"] + r["x"]), round(s["y"] + r["y"])))
    app.wait_input()


def menu_rows(app):
    """The rows of the open menu by label: the row entity and its item."""
    result = {}
    for r in parse_value(app.exec("query box.editor.MenuRow")) or []:
        row = r["fields"][0]["value"]["box.editor.MenuRow"]
        result[row["item"]["label"]] = (r["entity"], row["item"])
    return result


def menu_row(app, label):
    app.wait_for("query box.editor.MenuRow", lambda out: label in menu_rows(app),
                 what="the menu row %s" % label)
    return menu_rows(app)[label][0]


def section(app):
    out = app.wait_for("query box.editor.InteractionSection",
                       lambda out: len(parse_value(out) or []) == 1,
                       what="the Interaction section of the inspector")
    return parse_value(out)[0]["entity"]


def state_of(app, entity):
    return value(app.exec('eval "box.interaction.state(%s)"' % entity))


def wait_state(app, entity, name):
    app.wait_for('eval "box.interaction.state(%s)"' % entity, json.dumps(name),
                 what="%s in state %s" % (entity, name))


def steps(app):
    return value(app.exec(UNDO))


def interaction(app, entity):
    return app.exec("get %s %s" % (entity, INTERACTION))


def run(app, cmd):
    out = app.exec(cmd)
    app.wait_input()
    return out


def toggle(app, entity):
    """Make an entity a toggle: a Click trigger and the states off and on, with the commands of
    the Interaction section."""
    run(app, "edit.select %s" % entity)
    run(app, "edit.add_named %s Interaction" % entity)
    run(app, "edit.interaction_append %s triggers -1" % entity)
    run(app, "edit.interaction_append %s states -1" % entity)
    run(app, "edit.interaction_append %s states -1" % entity)
    run(app, 'edit.set %s %s "states[0].name" "off"' % (entity, INTERACTION))
    run(app, 'edit.set %s %s "states[1].name" "on"' % (entity, INTERACTION))


def project(app):
    out = os.path.join(REPO, "test", "integration", "out")
    os.makedirs(out, exist_ok=True)
    folder = os.path.relpath(tempfile.mkdtemp(prefix="editor_interaction_", dir=out), REPO)
    shutil.copy(os.path.join(REPO, SCENE), os.path.join(REPO, folder, "scene.flecs"))
    open_scene(app, folder + "/scene.flecs")
    return folder


def open_scene(app, path):
    app.exec("edit.open_scene %s" % path)
    app.wait_for('eval "box.editor.state.scene_file"', json.dumps(path), what="the open %s" % path)
    app.wait_for('eval "box.editor.state.scene != 0"', "true", what="the loaded scene")


def voices(app):
    return int(re.search(r"(\d+) voices", value(app.exec("audio"))).group(1))


def player(app, x, z):
    """Create the first person player of the Create menu and put it at x, z on the ground."""
    run(app, "edit.create_kind player")
    app.wait_for('eval "box.editor.state.active != 0 ? box.editor.state.active.path() : \\"\\""',
                 '"player"', what="the new player")
    run(app, 'edit.set player box.transform.Position "" "{%g, 1, %g}"' % (x, z))


def test_section_buttons_add_triggers_and_states(app):
    run(app, "edit.select door")
    before = steps(app)
    run(app, "edit.add_named door Interaction")
    app.wait_for(UNDO, str(before + 1), what="one undo step for Add Interaction")
    s = section(app)

    click(app, s + ".body.triggers_head.add")
    app.wait_for('eval "box.std.reflect.count(door, %s, \\"triggers\\")"' % INTERACTION, "1",
                 what="the added trigger")
    click(app, s + ".body.states_head.add")
    app.wait_for('eval "box.std.reflect.count(door, %s, \\"states\\")"' % INTERACTION, "1",
                 what="the added state")
    app.wait_for(UNDO, str(before + 3), what="one undo step for each button")
    app.check("triggers: [{}]" in re.sub(r"\s+", " ", code(app)),
              "the script does not keep the trigger: %s" % code(app))
    app.check("null" not in code(app), "the script holds a null: %s" % code(app))

    app.wait_for("query box.editor.InteractionStateRows",
                 lambda out: len(parse_value(out) or []) == 1, what="the row of the state")
    app.wait_for("query box.editor.InteractionTriggerRows",
                 lambda out: len(parse_value(out) or []) == 1, what="the row of the trigger")


def test_add_effect_menu_adds_and_resets(app):
    toggle(app, "door")
    s = section(app)
    button = s + ".body.state_0.add.button"
    app.wait_for("query box.toolkit.Button", lambda out: button in str(out),
                 what="the Add effect button of the state")
    click_in_inspector(app, button)
    click(app, menu_row(app, "Enable"))
    app.wait_for('eval "box.std.reflect.count(door, %s, \\"states[0].enable\\")"' % INTERACTION,
                 "1", what="the added Enable effect")
    app.wait_for('eval "box.editor.state.popup.count()"', "0", what="the closed menu")

    click_in_inspector(app, button)
    menu_row(app, "Enable")
    checked = [label for label, (_, item) in menu_rows(app).items() if item["checked"]]
    app.check(checked == [], "the menu marks the last choice: %s" % checked)
    click(app, menu_row(app, "Rotation"))
    app.wait_for('eval "box.std.reflect.count(door, %s, \\"states[0].set\\")"' % INTERACTION,
                 "1", what="the captured Rotation")
    app.check(re.search(r"Rotation: \{x: 0, y: 0, z: 0\}", code(app)) is not None,
              "the script does not keep the captured Rotation: %s" % code(app))


def test_capture_offers_no_runtime_state(app):
    toggle(app, "door")
    items = parse_value(app.exec('eval "box.editor.interaction_effect_menu(door, 0)"'))
    options = [i["label"] for i in items]
    app.check("Rotation" in options, "no capture of Rotation: %s" % options)
    app.check("InteractionStatus" not in options,
              "a capture of a component the engine writes: %s" % options)
    try:
        app.exec('edit.interaction_add_effect door 0 "Capture InteractionStatus"')
        failed = False
    except box_client.Failure:
        failed = True
    app.check(failed, "a capture of InteractionStatus was added: %s" % code(app))


def test_set_value_edits_member_type(app):
    toggle(app, "lantern")
    run(app, 'edit.interaction_add_effect lantern 1 "Set"')
    rows = parse_value(app.exec(SET_ROWS))
    app.check(not any(r["label"] == "value" for r in rows), "a raw value row: %s" % rows)

    run(app, 'edit.set lantern %s "states[1].set[0].component" "box.light.PointLight"' %
        INTERACTION)
    run(app, 'edit.set lantern %s "states[1].set[0].member" "intensity"' % INTERACTION)
    rows = parse_value(app.exec(SET_ROWS))
    value_rows = [r for r in rows if r["path"] == "states[1].set[0].value.f32"]
    app.check(len(value_rows) == 1 and value_rows[0]["kind"] == "float",
              "no number row for the f32 member: %s" % rows)
    app.check(app.exec('eval "box.editor.interaction_value_held(lantern, 1, 0)"') == "false",
              "an empty value shows as set")

    run(app, 'edit.set lantern %s "states[1].set[0].value.f32" "4"' % INTERACTION)
    app.check("value: {f32: 4}" in code(app), "the value is not stored as f32: %s" % code(app))
    app.check(app.exec('eval "box.editor.interaction_value_held(lantern, 1, 0)"') == "true",
              "the value shows as not set")

    run(app, "edit.play")
    run(app, 'edit.interaction_go lantern "on"')
    app.wait_for("get lantern box.light.PointLight.intensity", "4", what="the set intensity")
    run(app, "edit.play")


def test_entity_field_refuses_bare_number(app):
    toggle(app, "door")
    try:
        app.exec('edit.set door %s "triggers[0].action" "3"' % INTERACTION)
        failed = False
    except box_client.Failure:
        failed = True
    app.check(failed, "a bare number set an entity: %s" % code(app))
    app.check(re.search(r"\baction:", code(app)) is None, "the action changed: %s" % code(app))

    named = value(app.exec('eval "#5"'))
    run(app, 'edit.set door %s "triggers[0].action" "#5"' % INTERACTION)
    app.check(re.search(r"action: [\w.]*%s\b" % named.split(".")[-1], code(app)) is not None,
              "#5 does not name %s: %s" % (named, code(app)))
    run(app, 'edit.set door %s "triggers[0].action" "box.interaction.Use"' % INTERACTION)
    app.check("action: box.interaction.Use" in code(app),
              "a path does not name the entity: %s" % code(app))


def test_click_toggles_door_with_captured_states(app):
    toggle(app, "door")
    run(app, 'edit.interaction_add_effect door 0 "Capture Rotation"')
    run(app, 'edit.set door box.transform.Rotation "" "{0, 1.5, 0}"')
    run(app, 'edit.interaction_add_effect door 1 "Capture Rotation"')
    run(app, 'edit.set door box.transform.Rotation "" "{0, 0, 0}"')
    text = code(app)
    app.check(re.search(r'name: "off",((?!name:).)*set: \[((?!name:).)*Rotation: \{x: 0, y: 0, '
                        r'z: 0\}', text, re.S),
              "the script does not keep the captured closed pose: %s" % text)
    app.check(re.search(r'name: "on",((?!name:).)*Rotation: \{x: 0, y: 1.5, z: 0\}', text, re.S),
              "the script does not keep the captured open pose: %s" % text)

    run(app, "edit.deselect")
    click_in_scene(app, "door")
    app.check(state_of(app, "door") == "off", "a click while editing entered a state")
    run(app, "edit.deselect")

    run(app, "edit.play")
    app.wait_for('eval "box.editor.vp_0.views.scene_view.has(box.picking.PointerIgnore)"', "false",
                 what="the scene view taking the pointer")
    click_in_scene(app, "door")
    wait_state(app, "door", "on")
    app.wait_for("get door box.transform.Rotation.y", "1.5", what="the open door")
    click_in_scene(app, "door")
    wait_state(app, "door", "off")
    app.wait_for("get door box.transform.Rotation.y", "0", what="the closed door")
    run(app, "edit.play")


def test_player_walking_up_opens_gate(app):
    toggle(app, "door")
    run(app, 'edit.set door %s "triggers[0].event" "InteractionEnter"' % INTERACTION)
    run(app, 'edit.set door %s "triggers[0].radius" "3"' % INTERACTION)
    run(app, 'edit.set door %s "triggers[0].to" "on"' % INTERACTION)
    run(app, "edit.interaction_append door triggers -1")
    run(app, 'edit.set door %s "triggers[1].event" "InteractionLeave"' % INTERACTION)
    run(app, 'edit.set door %s "triggers[1].radius" "3"' % INTERACTION)
    run(app, 'edit.set door %s "triggers[1].to" "off"' % INTERACTION)
    player(app, 0, 15)

    run(app, "edit.play")
    app.wait_frames(10)
    app.check(state_of(app, "door") == "off", "the gate opened with the player far away")
    app.exec("set player box.transform.Position {0, 1, 1.5}")
    wait_state(app, "door", "on")
    app.exec("set player box.transform.Position {0, 1, 15}")
    wait_state(app, "door", "off")
    run(app, "edit.play")


def test_e_near_player_toggles_lantern(app):
    toggle(app, "lantern")
    run(app, 'edit.set lantern %s "triggers[0].event" "InteractionUse"' % INTERACTION)
    run(app, 'edit.set lantern %s "triggers[0].radius" "3"' % INTERACTION)
    run(app, 'edit.set lantern box.light.PointLight "intensity" "0"')
    run(app, 'edit.interaction_add_effect lantern 0 "Capture PointLight"')
    run(app, 'edit.set lantern box.light.PointLight "intensity" "5"')
    run(app, 'edit.interaction_add_effect lantern 1 "Capture PointLight"')
    run(app, 'edit.set lantern %s "initial" "on"' % INTERACTION)
    player(app, 6, 15)

    run(app, "edit.play")
    app.exec("key_press E")
    app.wait_frames(10)
    app.check(state_of(app, "lantern") == "on", "E toggled the lantern with the player far away")
    app.exec("set player box.transform.Position {6, 1, 2}")
    app.wait_frames(5)
    app.exec("key_press E")
    wait_state(app, "lantern", "off")
    app.wait_for("get lantern box.light.PointLight.intensity", "0", what="the dark lantern")
    app.exec("key_press E")
    wait_state(app, "lantern", "on")
    app.wait_for("get lantern box.light.PointLight.intensity", "5", what="the lit lantern")
    run(app, "edit.play")


def test_state_plays_sound(app):
    toggle(app, "door")
    run(app, 'edit.interaction_add_effect door 1 "Sound"')
    run(app, 'edit.set door %s "states[1].sounds[0].file" "%s"' % (INTERACTION, SOUND))
    app.check('file: "%s"' % SOUND in code(app),
              "the script does not keep the sound: %s" % code(app))
    sounds = parse_value(app.exec("ls box.interaction.sounds")) or []
    app.check(len(sounds) == 1, "no sound entity for the file: %s" % sounds)
    app.wait_for("get %s box.audio.SoundFile.path" % sounds[0], json.dumps(SOUND),
                 what="the sound file")
    app.wait_for("get %s box.audio.SoundStatus.load.state" % sounds[0], '"LoadReady"',
                 what="the loaded sound")

    run(app, "edit.play")
    before = voices(app)
    app.exec('edit.interaction_go door "on"')
    app.wait_for("audio", lambda out: voices(app) > before, what="the voice of the sound")
    run(app, "edit.play")


def test_undo_interaction_edits(app):
    run(app, "edit.select door")
    run(app, "edit.add_named door Interaction")
    empty = interaction(app, "door")
    before = steps(app)
    run(app, "edit.interaction_append door states -1")
    one = interaction(app, "door")
    run(app, 'edit.interaction_add_effect door 0 "Capture Rotation"')
    captured = interaction(app, "door")
    run(app, "edit.interaction_erase door set 0 0")
    app.wait_for(UNDO, str(before + 3), what="one undo step for each edit")

    run(app, "edit.undo")
    app.wait_for("get door %s" % INTERACTION, captured, what="the undone erase")
    run(app, "edit.undo")
    app.wait_for("get door %s" % INTERACTION, one, what="the undone capture")
    run(app, "edit.undo")
    app.wait_for("get door %s" % INTERACTION, empty, what="the undone state")
    run(app, "edit.redo")
    app.wait_for("get door %s" % INTERACTION, one, what="the redone state")


def test_interaction_saves_and_loads(app):
    folder = project(app)
    try:
        toggle(app, "door")
        run(app, 'edit.interaction_add_effect door 1 "Capture Rotation"')
        run(app, 'edit.interaction_add_effect door 1 "Sound"')
        run(app, 'edit.set door %s "states[1].sounds[0].file" "%s"' % (INTERACTION, SOUND))
        before = interaction(app, "door")
        run(app, "edit.save")
        with open(os.path.join(REPO, folder, "scene.flecs")) as f:
            saved = f.read()
        app.check("Interaction: {" in saved, "the saved scene has no Interaction: %s" % saved)
        app.check("null" not in saved, "the saved scene holds a null: %s" % saved)

        run(app, "edit.select window")
        open_scene(app, folder + "/scene.flecs")
        app.wait_for("get door %s" % INTERACTION, before,
                     what="the Interaction of the loaded scene")
        app.check(code(app).strip() == saved.strip(),
                  "the loaded scene is not the saved one: %s" % code(app))
    finally:
        shutil.rmtree(os.path.join(REPO, folder), ignore_errors=True)


def test_long_interaction_saves_wrapped(app):
    folder = project(app)
    try:
        toggle(app, "door")
        run(app, 'edit.interaction_add_effect door 0 "Capture Rotation"')
        run(app, 'edit.interaction_add_effect door 1 "Capture Rotation"')
        before = interaction(app, "door")
        run(app, "edit.save")
        with open(os.path.join(REPO, folder, "scene.flecs")) as f:
            saved = f.read()
        lines = saved.split("\n")
        start = [i for i, l in enumerate(lines) if "Interaction: {" in l]
        app.check(len(start) == 1, "the saved scene has no Interaction: %s" % saved)
        indent = len(lines[start[0]]) - len(lines[start[0]].lstrip())
        block = lines[start[0]:start[0] + 1]
        for line in lines[start[0] + 1:]:
            block.append(line)
            if line.strip() == "}" and len(line) - len(line.lstrip()) == indent:
                break
        app.check(len(block) > 4, "the Interaction is not written over lines: %s" % saved)
        app.check(all(len(l) <= 100 for l in block),
                  "the Interaction has lines wider than 100 columns: %s" % saved)
        app.check(any(l.strip() == "states: [" for l in block),
                  "the states of the Interaction do not start a line: %s" % saved)

        run(app, "edit.select window")
        open_scene(app, folder + "/scene.flecs")
        app.wait_for("get door %s" % INTERACTION, before,
                     what="the Interaction of the loaded scene")
    finally:
        shutil.rmtree(os.path.join(REPO, folder), ignore_errors=True)


def test_interaction_saves_changed_members(app):
    folder = project(app)
    try:
        toggle(app, "door")
        run(app, 'edit.interaction_add_effect door 1 "Set"')
        run(app, 'edit.set door %s "states[1].set[0].component" "box.transform.Rotation"' %
            INTERACTION)
        run(app, 'edit.set door %s "states[1].set[0].member" "y"' % INTERACTION)
        run(app, 'edit.set door %s "states[1].set[0].value.f32" "1.5"' % INTERACTION)
        before = interaction(app, "door")
        run(app, "edit.save")
        with open(os.path.join(REPO, folder, "scene.flecs")) as f:
            saved = f.read()
        flat = re.sub(r"\s+", " ", saved)
        saved = flat[flat.find("door {"):]
        app.check("triggers: [{}]" in flat, "the trigger is not written as its changes: %s" % saved)
        app.check(re.search(r'\{name: "off"\}', flat) is not None,
                  "the off state is not written as its name: %s" % saved)
        app.check(re.search(r'set: \[\{ ?component: box\.transform\.Rotation, member: "y", '
                            r'value: \{f32: 1\.5\} ?\}\]', flat) is not None,
                  "the set effect is not written as its changes: %s" % saved)
        for default in ["enable: []", "sounds: []", "look: false", "radius: 0",
                        "target: 0", 'path: ""']:
            app.check(default not in flat, "the saved scene writes %s: %s" % (default, saved))

        run(app, "edit.select window")
        open_scene(app, folder + "/scene.flecs")
        app.wait_for("get door %s" % INTERACTION, before,
                     what="the Interaction of the loaded scene")
    finally:
        shutil.rmtree(os.path.join(REPO, folder), ignore_errors=True)


def test_stop_resets_interaction_state(app):
    if value(app.exec('eval "box.command.commands.edit.lookup(\\"stop\\") != 0"')) is not True:
        print("SKIP editor_interaction.test_stop_resets_interaction_state: needs Play/Stop with "
              "scene state restoration")
        return

    toggle(app, "door")
    run(app, 'edit.interaction_add_effect door 1 "Capture Rotation"')
    run(app, "edit.play")
    run(app, 'edit.interaction_go door "on"')
    wait_state(app, "door", "on")
    run(app, "edit.stop")
    wait_state(app, "door", "off")
