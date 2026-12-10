"""The window of the editor when it opens another scene or a new scene, in an apps/boxrun process
with windows (HEADLESS = False): the window surface of the next scene adopts the native window of
the scene before it, which keeps its id, position and size, also when the next scene asks for
another size, so no window closes and no new window opens.

The case opens the editor (--edit) on test/assets/scenes/editor_window_a.flecs (named from the
repository root), whose window asks for 1280x720, then test/assets/scenes/editor_window_b.flecs,
whose window has another name and asks for 960x600, then a new scene that edit.new_scene makes,
as File > New Scene does, in a folder of its own under test/integration/out that it removes
again.
"""
import json
import os
import shutil
import tempfile

from box_client import parse_value

APP = "apps/boxrun"
HEADLESS = False
SCENE_A = "test/assets/scenes/editor_window_a.flecs"
SCENE_B = "test/assets/scenes/editor_window_b.flecs"
ARGS = ["--edit", SCENE_A]

REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(
    __file__)))))


def windows(out):
    """The surfaces that present to a window in the output of a query of SurfaceStatus:
    (entity, SurfaceStatus) of each."""
    result = []
    for r in parse_value(out) or []:
        status = next(iter(r["fields"][0]["value"].values()))
        if status.get("window"):
            result.append((r["entity"], status))
    return result


def window(app, entity):
    """Wait until the editor is on the window of the scene, which entity presents, and return
    its SurfaceStatus."""
    app.wait_for("ls box.editor.ui", lambda out: "box.editor.ui.screen" in
                 (parse_value(out) or []), what="the editor on the window of the scene")
    out = app.wait_for("query box.surface.Status",
                       lambda out: [e for e, _ in windows(out)] == [entity],
                       what="%s as the only window surface" % entity)
    return windows(out)[0][1]


def loaded(app, path):
    app.wait_for('eval "box.editor.state.scene_file"', json.dumps(path), what="the open %s" % path)
    app.wait_for('eval "box.editor.state.scene != 0"', "true", what="the loaded scene")


def same_window(app, first, status, scene):
    for member in ["window_id", "window_x", "window_y", "point_width", "point_height"]:
        app.check(status[member] == first[member], "the window of %s has %s %s, not %s" % (
            scene, member, status[member], first[member]))


def test_scene_changes_keep_the_window(app):
    first = window(app, "window")
    app.check(first["window_id"] > 0, "the first scene has no native window: %s" % first)
    app.check((first["point_width"], first["point_height"]) == (1280, 720),
              "the first window is not 1280x720: %s" % first)

    app.exec("edit.open_scene %s" % SCENE_B)
    loaded(app, SCENE_B)
    same_window(app, first, window(app, "main_window"), SCENE_B)
    surface = parse_value(app.exec("get main_window box.surface.Surface"))
    surface = surface.get("Surface", surface)
    app.check((surface["width"], surface["height"]) == (960, 600),
              "the Surface of %s changed: %s" % (SCENE_B, surface))

    out = os.path.join(REPO, "test", "integration", "out")
    os.makedirs(out, exist_ok=True)
    folder = os.path.relpath(tempfile.mkdtemp(prefix="editor_scene_window_", dir=out), REPO)
    try:
        path = folder + "/new.flecs"
        app.exec("edit.new_scene %s" % path)
        loaded(app, path)
        same_window(app, first, window(app, "window"), path)
    finally:
        shutil.rmtree(os.path.join(REPO, folder), ignore_errors=True)
