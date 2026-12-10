"""Play, Pause and Stop in the editor over the shell endpoints: Play runs the game from the scene
as its scripts made it, Pause holds the game, and Stop puts back what the game changed, moved,
made and deleted while the editor keeps its selection, camera, undo history and unsaved changes.
The scene cannot be changed while the game plays.

Every case runs in a fresh apps/boxrun process that opens the editor (--edit) on
test/assets/scenes/editor_play.flecs (named from the repository root). The gameplay it includes
burns the fuse below sparks into a spark a third of a second into the game, the color of the lamp
expires, and cases delete the crate and the player over REST as a game would. The case that
saves opens a copy of the scene in a folder of its own that it makes under test/integration/out
and removes again.
"""
import json
import os
import shutil
import tempfile

from box_client import Failure, parse_value

APP = "apps/boxrun"
SCENE = "test/assets/scenes/editor_play.flecs"
ARGS = ["--edit", SCENE]

REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(
    __file__)))))

SAILS = 0.785398
BLADES = 0.5


def value(out):
    v = parse_value(out)
    return next(iter(v.values())) if isinstance(v, dict) and len(v) == 1 else v


def state(app, member):
    return value(app.exec('eval "box.editor.state.%s"' % member))


def angle(app, entity):
    return value(app.exec("get %s box.transform.Rotation" % entity))["z"]


def position(app, entity):
    return value(app.exec("get %s box.transform.Position" % entity))


def children(app, parent):
    return parse_value(app.exec("ls %s" % parent)) or []


def play(app):
    app.check(app.exec("edit.play") == "true", "edit.play did not start the game")
    app.wait_for("get box.types.Play box.types.PlayStatus.playing", "true",
                 what="the play session")


def stop(app):
    app.check(app.exec("edit.play") == "false", "edit.play did not stop the game")
    app.wait_for("get box.types.Play box.types.PlayStatus.playing", "false",
                 what="the end of the play session")
    app.wait_frames(2)


def walk(app, frames):
    app.exec("key_down W")
    app.wait_frames(frames)
    app.exec("key_up W")
    app.wait_input()


def sparked(app):
    app.wait_for("ls sparks", lambda out: "sparks.spark" in parse_value(out),
                 what="the spark the game makes")


def fails(app, cmd, message):
    try:
        out = app.exec(cmd)
    except Failure as e:
        app.check(message in (e.output or ""), "%s failed without saying '%s': %s" %
                  (cmd, message, e.output))
        return
    app.fail("%s did not fail while playing, it returned %s" % (cmd, out), cmd, out)


def check_authored(app):
    app.check(abs(angle(app, "windmill.sails") - SAILS) < 1e-4,
              "the sails are at %s, not as the scene made them" % angle(app, "windmill.sails"))
    app.check(abs(angle(app, "mill.blades") - BLADES) < 1e-4,
              "the blades of the mill are at %s" % angle(app, "mill.blades"))
    p = position(app, "player")
    app.check(p == {"x": 0, "y": 0, "z": 0}, "the player is at %s" % p)
    app.check(children(app, "sparks") == ["sparks.fuse"],
              "sparks has %s, not its fuse" % children(app, "sparks"))
    app.check(value(app.exec("get lamp box.material.Rgb")) == {"r": 250, "g": 220, "b": 120},
              "the lamp lost its color")
    app.check(value(app.exec("get box.types.GameTime box.types.GameTime.time")) == 0,
              "the game time did not go back")


def test_the_game_does_not_run_before_play(app):
    app.wait_frames(30)
    check_authored(app)
    app.check(state(app, "playing") is False, "the editor opens playing")


def view_from(app, at, what):
    def near(out):
        p = value(out)
        return all(abs(p[k] - at[i]) < 0.01 for i, k in enumerate("xyz"))

    app.wait_for("get box.editor.vp_0.camera box.transform.Position", near, what=what)
    p = position(app, "box.editor.vp_0.camera")
    app.check(p["y"] > 0, "the view starts below the top of the ground: %s" % p)


def test_the_view_starts_at_the_eye_of_the_player(app):
    view_from(app, (0, 1.7, 0), "the view from the eye of the player")


def test_open_scene_views_from_the_eye_of_the_player(app):
    path = "test/assets/scenes/editor_first_person.flecs"
    app.exec("edit.open_scene " + path)
    app.wait_for('eval "box.editor.state.scene_file"', lambda out: value(out) == path,
                 what="editor_first_person.flecs as the scene")
    view_from(app, (0, 1.6, 29), "the view from the eye of the player")


def test_the_view_of_the_game_draws_nothing_after_an_edit(app):
    drawn = 'eval "player.view[box.view.View].camera != 0"'
    shown = 'eval "box.editor.prop_value(player.view, box.view.View, \\"camera\\")"'
    app.check(app.exec(drawn) == "false", "the view of the game draws while editing")
    app.check(value(app.exec(shown)) == "player",
              "the inspector shows the camera of the view as %s" % app.exec(shown))
    app.exec("edit.set ground box.transform.Position y 1")
    app.check(value(app.exec("get ground box.transform.Position.y")) == 1,
              "the edit did not apply")
    app.check(app.exec(drawn) == "false", "the view of the game draws again after an edit")
    app.check(value(app.exec(shown)) == "player",
              "after an edit the inspector shows the camera of the view as %s" % app.exec(shown))
    app.exec("edit.undo")
    app.check(app.exec(drawn) == "false", "the view of the game draws again after undo")
    play(app)
    stop(app)
    app.check(app.exec(drawn) == "false", "the view of the game draws again after stop")


def test_stop_puts_back_what_the_game_moved(app):
    play(app)
    walk(app, 40)
    app.check(abs(angle(app, "windmill.sails") - SAILS) > 0.1, "the sails did not turn")
    app.check(abs(angle(app, "mill.blades") - BLADES) > 0.1, "the blades did not turn")
    p = position(app, "player")
    app.check(abs(p["z"]) > 0.5 and p["y"] > 1, "the player did not walk: %s" % p)
    app.check(value(app.exec("get player box.controllers.FirstPersonController.grounded")),
              "the player is not on the ground")

    stop(app)
    check_authored(app)
    app.check(value(app.exec("get player box.controllers.FirstPersonController.grounded"))
              is False, "the controller of the player kept its state")
    status = value(app.exec("get box.types.Play box.types.PlayStatus"))
    app.check(status["changed"] > 0, "the stop put nothing back: %s" % status)
    app.check(state(app, "status") == "Stopped", "the status bar says %s" % state(app, "status"))


def test_stop_puts_back_entities_the_game_made_and_deleted(app):
    play(app)
    sparked(app)
    app.check("sparks.fuse" not in children(app, "sparks"), "the game did not burn the fuse")
    app.wait_for('eval "lamp.has(box.material.Rgb)"', "false", what="the color of the lamp expiring")
    for path in ["crate", "player"]:
        status, body = app.request("entity/" + path, method="DELETE")
        app.check(status == 200 and path not in children(app, ""),
                  "the game could not delete the %s: %s" % (path, body))

    stop(app)
    check_authored(app)
    app.check(position(app, "crate") == {"x": -3, "y": 0.5, "z": -4},
              "the crate came back at %s" % position(app, "crate"))
    status = value(app.exec("get box.types.Play box.types.PlayStatus"))
    app.check(status["created"] >= 4 and status["deleted"] >= 1,
              "the stop did not make the fuse, crate and player again and delete the spark: %s" %
              status)
    app.check(children(app, "player") == ["player.view"], "the player came back without its view")
    app.wait_for('eval "box.editor.state.game_camera.path()"', '"player"',
                 what="the player made again as the camera of the game")
    play(app)
    app.wait_for("get box.editor.vp_0.views.scene_view box.view.View.camera", '"player"',
                 what="the view showing the player made again while playing")
    stop(app)


def test_stop_keeps_the_editing_state(app):
    app.exec('edit.set crate box.transform.Position "" "{-2, 0.5, -4}"')
    app.exec("edit.select crate")
    app.exec("edit.select_toggle windmill")
    app.exec("edit.orbit 0 0.4 -0.2")
    app.exec("edit.zoom 0 2")
    before = {m: app.exec('eval "box.editor.state.%s"' % m)
              for m in ["selection", "active", "cams", "undo.count()", "redo.count()", "tool"]}
    unsaved = app.exec("edit.unsaved")
    app.check(unsaved == "true", "the edit of the crate is not unsaved")

    play(app)
    walk(app, 20)
    sparked(app)
    app.exec("edit.select_toggle sparks.spark")
    app.check(state(app, "active") == "sparks.spark", "the spark cannot be selected while playing")
    stop(app)
    app.wait_for('eval "box.editor.state.stopped"', "false", what="the selection found again")

    for m, out in before.items():
        after = app.exec('eval "box.editor.state.%s"' % m)
        app.check(after == out, "%s changed from %s to %s" % (m, out, after))
    app.check(app.exec("edit.unsaved") == unsaved, "Play changed whether the scene is unsaved")
    app.check(position(app, "crate") == {"x": -2, "y": 0.5, "z": -4},
              "the crate lost the edit made before Play: %s" % position(app, "crate"))
    app.exec("edit.undo")
    app.check(position(app, "crate") == {"x": -3, "y": 0.5, "z": -4},
              "undo after Stop did not put the crate back: %s" % position(app, "crate"))


def test_the_scene_cannot_change_while_playing(app):
    app.exec("edit.select crate")
    play(app)
    message = "The game is playing"
    fails(app, 'edit.set crate box.transform.Position "" "{9, 9, 9}"', message)
    fails(app, "edit.reset crate box.transform.Position", message)
    fails(app, "edit.add crate box.movement.Velocity", message)
    fails(app, "edit.delete", message)
    fails(app, "edit.undo", message)
    app.check(position(app, "crate") == {"x": -3, "y": 0.5, "z": -4},
              "the crate changed while playing")
    app.check(alive_crate(app), "the crate was deleted while playing")
    app.check(state(app, "undo.count()") == 0, "an edit while playing went into the history")
    app.check(app.exec("edit.unsaved") == "false", "an edit while playing changed the scene")
    app.check(app.exec("edit.save") == "0", "saving while playing wrote a script")
    stop(app)
    app.exec('edit.set crate box.transform.Position "" "{-1, 0.5, -4}"')
    app.check(position(app, "crate")["x"] == -1, "the scene cannot change after Stop")


def alive_crate(app):
    return "crate" in children(app, "")


def test_save_after_stop_writes_the_scene_as_authored(app):
    out = os.path.join(REPO, "test", "integration", "out")
    os.makedirs(out, exist_ok=True)
    folder = os.path.relpath(tempfile.mkdtemp(prefix="editor_play_", dir=out), REPO)
    try:
        path = folder + "/scene.flecs"
        shutil.copy(os.path.join(REPO, SCENE), os.path.join(REPO, path))
        shutil.copytree(os.path.join(REPO, SCENE[:-len(".flecs")]),
                        os.path.join(REPO, folder, "editor_play"))
        app.exec("edit.open_scene %s" % path)
        app.wait_for('eval "box.editor.state.scene_file"', json.dumps(path),
                     what="the open %s" % path)
        app.wait_for('eval "box.editor.state.scene != 0"', "true", what="the loaded scene")
        app.wait_for("ls", lambda out: "sparks" in parse_value(out), what="the gameplay")
        app.exec('edit.set crate box.transform.Position "" "{-2, 0.5, -4}"')

        play(app)
        walk(app, 30)
        sparked(app)
        stop(app)
        check_authored(app)
        app.check(app.exec("edit.save") == "1", "the edit of the crate was not saved")

        with open(os.path.join(REPO, path)) as f:
            text = f.read()
        app.check("Position: {x: -2, y: 0.5, z: -4}" in text,
                  "the save lost the crate: %s" % text)
        app.check("Rotation: {0, 0, 0.785398}" in text and "Position: {0, 0, 0}" in text,
                  "the save wrote what the game changed: %s" % text)
    finally:
        shutil.rmtree(os.path.join(REPO, folder), ignore_errors=True)


def test_play_and_stop_again(app):
    count = len(children(app, ""))
    for _ in range(3):
        play(app)
        walk(app, 25)
        sparked(app)
        app.request("entity/crate", method="DELETE")
        stop(app)
        check_authored(app)
        app.check(position(app, "crate")["x"] == -3, "the crate did not come back")
        app.check(len(children(app, "")) == count, "Play left entities behind: %s" %
                  children(app, ""))


def viewport_center(app):
    out = app.exec('eval "box.editor.state.rects[0]"')
    r = value(out)
    return int(r["x"] + r["w"] / 2), int(r["y"] + r["h"] / 2)


def test_keys_go_to_the_game_after_a_click_in_the_view(app):
    x, y = viewport_center(app)
    app.exec("edit.select crate")
    app.check("box.editor.vp_0.views.gizmo_view" in children(app, "box.editor.vp_0.views"),
              "the view shows no gizmos while editing")
    app.exec("mouse_move [%d, %d]" % (x, y))
    app.exec("key_down SuperLeft")
    app.exec("key_press P")
    app.exec("key_up SuperLeft")
    app.wait_input()
    app.wait_for('eval "box.editor.state.playing"', "true", what="Cmd+P starting the game")
    app.wait_for("ls box.editor.vp_0.views",
                 lambda out: "box.editor.vp_0.views.gizmo_view" not in parse_value(out),
                 what="the gizmos and the selection hidden while playing")
    app.exec("mouse_click left [%d, %d]" % (x, y))
    app.wait_input()
    app.check(state(app, "selection") == ["crate"], "a click in the view selected %s while "
              "playing" % state(app, "selection"))

    app.exec("key_down W")
    app.wait_for("get box.controllers.first_person.Forward box.input.ActionState.down", "true",
                 what="W holding the Forward action of the game")
    app.wait_frames(30)
    app.exec("key_up W")
    app.wait_input()
    p = position(app, "player")
    app.check(p["z"] < -0.5 and abs(p["x"]) < 0.1, "the player did not walk forward: %s" % p)

    app.exec("key_down Control")
    app.exec("key_press P")
    app.exec("key_up Control")
    app.wait_input()
    app.wait_for('eval "box.editor.state.playing"', "false", what="Ctrl+P stopping the game")
    app.wait_for("get box.types.Play box.types.PlayStatus.playing", "false",
                 what="the end of the play session")
    app.wait_frames(2)
    check_authored(app)
    app.wait_for("ls box.editor.vp_0.views",
                 lambda out: "box.editor.vp_0.views.gizmo_view" in parse_value(out),
                 what="the gizmos back after Stop")


def test_keys_walk_the_player_and_not_the_editor_camera_while_playing(app):
    x, y = viewport_center(app)
    app.check(state(app, "selection") == [], "the editor starts with a selection")
    cams = state(app, "cams")
    play(app)
    app.exec("mouse_move [%d, %d]" % (x, y))
    app.wait_input()
    for key in ["W", "E", "Q"]:
        app.exec("key_press %s 30" % key)
    app.wait_input()
    p = position(app, "player")
    app.check(p["z"] < -0.5, "W did not walk the player: %s" % p)
    app.check(state(app, "cams") == cams, "the keys flew the camera of the editor while playing")
    app.check(state(app, "fly_held") == [], "the keys were held for the editor while playing")
    stop(app)
    app.wait_frames(10)
    app.check(state(app, "cams") == cams, "the camera of the editor moved after Stop")


def test_the_player_walks_through_the_gate(app):
    x, y = viewport_center(app)
    play(app)
    app.exec("mouse_click left [%d, %d]" % (x, y))
    app.wait_input()
    app.exec("key_down W")
    app.wait_for("get player box.transform.Position.z", lambda out: float(out) < -9.5,
                 frames=400, what="the player past the gate")
    app.exec("key_up W")
    app.wait_input()
    p = position(app, "player")
    app.check(abs(p["x"]) < 0.2 and abs(p["y"] - 1.7) < 0.05,
              "the gate pushed the player aside: %s" % p)
    stop(app)
    check_authored(app)


def test_pause_holds_the_game(app):
    fails(app, "edit.pause", "The game is not playing")
    play(app)
    app.wait_frames(10)
    app.check(app.exec("edit.pause") == "true", "edit.pause did not hold the game")
    held = angle(app, "windmill.sails")
    app.wait_frames(10)
    app.check(angle(app, "windmill.sails") == held, "the sails turned while the game was held")
    app.check(state(app, "playing") is True, "Pause stopped the game")

    app.check(app.exec("edit.pause") == "false", "edit.pause did not let the game run again")
    app.wait_frames(10)
    app.check(angle(app, "windmill.sails") != held, "the sails did not turn after Resume")

    app.exec("edit.pause")
    stop(app)
    check_authored(app)
    app.check(state(app, "paused") is False, "Stop left the game held")
    play(app)
    app.wait_frames(10)
    app.check(abs(angle(app, "windmill.sails") - SAILS) > 0.05,
              "the game is held after Play")
    stop(app)
