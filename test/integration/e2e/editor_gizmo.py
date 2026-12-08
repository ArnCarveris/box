"""The editor that a run opens with --edit, over the shell endpoints: the viewport starts where
the camera of the scene is.

Every case runs in a fresh apps/boxrun process that opens the editor (--edit) on
test/assets/scenes/editor_gizmo.flecs (named from the repository root): a camera at (0, 3, 8)
with a fov of 80, a cube at the origin, a cube tilted by (0.3, 0.5, 0.2) at (3, 0, 0) and the
child arm of rig, which is turned by 0.7 about Y, at (-3, 0, 0).
"""
from box_client import parse_value

APP = "apps/boxrun"
ARGS = ["--edit", "test/assets/scenes/editor_gizmo.flecs"]


def value(out):
    v = parse_value(out)
    return list(v.values())[0] if isinstance(v, dict) and len(v) == 1 else v


def get(app, entity, component):
    return value(app.exec("get %s %s" % (entity, component)))


def vec(v):
    return v["x"], v["y"], v["z"]


def near(a, b, tolerance=0.002):
    return all(abs(x - y) <= tolerance for x, y in zip(a, b))


def test_viewport_starts_at_scene_camera(app):
    p = vec(get(app, "box.editor.vp_0.camera", "box.transform.Position"))
    app.check(near(p, (0, 3, 8), 0.01), "the viewport camera starts at %s" % (p,))
