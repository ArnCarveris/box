"""The viewports of the editor redraw on change: an idle viewport keeps its image and renders
nothing, and a camera move, a component edit, a selection change and a texture that finishes
loading each make it render again; while the game plays it renders every frame.

Every case runs in a fresh apps/boxrun process that opens the editor (--edit) on
test/assets/scenes/editor_view.flecs (named from the repository root): a camera over a ground
with a cube, a pole and a button, which hold no content that moves with time.
"""
from box_client import parse_value

APP = "apps/boxrun"
ARGS = ["--edit", "test/assets/scenes/editor_view.flecs"]

VIEWPORT = "box.editor.vp_0.surface"
STATUS = "box.surface.RedrawStatus"


def status(app):
    return app.get(VIEWPORT, STATUS)


def wait_idle(app):
    """Wait until the viewport keeps its image for a few frames, and return how often it drew."""
    start = app.frame()
    drawn = status(app)["drawn"]
    while True:
        app.wait_frames(5)
        now = status(app)["drawn"]
        if now == drawn:
            return drawn
        drawn = now
        app.check(app.frame() - start < 600, "the viewport did not become idle")


def check_draws(app, change):
    drawn = wait_idle(app)
    change()
    app.wait_frames(3)
    app.check(status(app)["drawn"] > drawn, "the viewport did not draw after the change")
    wait_idle(app)


def test_idle_viewport_stops_rendering(app):
    app.check(status(app)["drawn"] >= 1, "the viewport never drew")
    wait_idle(app)
    kept = status(app)["kept"]
    app.wait_frames(10)
    app.check(status(app)["kept"] >= kept + 10, "the idle viewport did not keep its image")


def test_camera_move_redraws(app):
    check_draws(app, lambda: app.exec("edit.orbit 0 0.4 -0.2"))


def test_component_edit_redraws(app):
    check_draws(app, lambda: app.exec("set cube box.transform.Position {0, 2, 0}"))


def test_selection_change_redraws(app):
    check_draws(app, lambda: app.exec("edit.select cube"))
    check_draws(app, lambda: app.exec("edit.select pole"))


def test_texture_load_redraws(app):
    app.exec("new checker")
    app.exec("set cube box.material.PbrTextures {albedo: checker}")
    drawn = wait_idle(app)
    app.exec("set checker box.texture.Path "
             "{path: \"test/assets/textures/checker_red.png\"}")
    app.wait_for("get checker box.texture.Status.revision", lambda out: int(out) >= 1,
                 what="the texture to load")
    app.wait_frames(3)
    app.check(status(app)["drawn"] > drawn, "the viewport did not draw the loaded texture")
    wait_idle(app)


def test_play_renders_every_frame(app):
    wait_idle(app)
    app.exec("edit.play")
    app.wait_for("get %s box.surface.Surface.redraw" % VIEWPORT, lambda out: "Always" in out,
                 what="the viewport to redraw every frame while playing")
    app.exec("edit.play")
    app.wait_for("get %s box.surface.Surface.redraw" % VIEWPORT, lambda out: "OnChange" in out,
                 what="the viewport to redraw on change after Stop")
