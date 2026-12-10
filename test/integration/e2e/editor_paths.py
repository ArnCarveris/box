"""The editor opened on a scene named by an absolute path over the shell endpoints: it edits the
script it loaded from that path, so that it shows the settings of the scene and creates entities
in it as it does for a scene named from the repository root.

Every case runs in a fresh apps/boxrun process that opens the editor (--edit) on the absolute
path of test/assets/scenes/editor_scene.flecs, which declares only its own window.
"""
import json
import os

from box_client import parse_value

APP = "apps/boxrun"
REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(
    __file__)))))
SCENE = os.path.join(REPO, "test/assets/scenes/editor_scene.flecs")
ARGS = ["--edit", SCENE]


def value(out):
    v = parse_value(out)
    return next(iter(v.values())) if isinstance(v, dict) and len(v) == 1 else v


def ev(app, expr):
    return value(app.exec("eval " + json.dumps(expr)))


def test_scene_by_absolute_path_is_edited(app):
    app.check(ev(app, "box.editor.state.scene_file") == SCENE,
              "the scene file is %s" % ev(app, "box.editor.state.scene_file"))
    app.check(ev(app, "box.editor.state.scene != 0"), "the editor found no scene script")
    app.exec("edit.create_kind box")
    code = ev(app, "box.editor.script_code(box.editor.state.scene)")
    app.check("\ncube {" in code, "the box is not in the scene script: %s" % code)
