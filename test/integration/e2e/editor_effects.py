"""The effects toggle of the editor: with the effects off, the wind and the particles hold still
while the game does not play, so an idle viewport stops drawing; with them on they move and the
viewport keeps drawing; Play moves them whatever the toggle says.

Every case runs in a fresh apps/boxrun process that opens the editor (--edit) on
test/assets/scenes/editor_effects.flecs (named from the repository root): the ground, a chimney
that emits particles and a pole that sways in a wind.
"""
from box_client import parse_value

APP = "apps/boxrun"
ARGS = ["--edit", "test/assets/scenes/editor_effects.flecs"]

VIEWPORT = "box.editor.vp_0.surface"
STATUS = "box.surface.RedrawStatus"


def drawn(app):
    return app.get(VIEWPORT, STATUS)["drawn"]


def effect_time(app):
    return float(app.exec("get $ box.types.EffectTime.time"))


def draws(app, frames):
    """How often the viewport drew in a number of frames."""
    start = drawn(app)
    app.wait_frames(frames)
    return drawn(app) - start


def test_effects_on_keep_drawing(app):
    app.check(parse_value(app.exec('eval "box.editor.state.effects"')) is not False,
              "the effects are off by default")
    app.wait_frames(30)
    app.check(draws(app, 10) >= 8, "the viewport does not draw while the effects move")


def test_effects_off_stop_drawing(app):
    app.wait_frames(30)
    app.exec("edit.toggle_effects")
    app.wait_frames(60)
    t = effect_time(app)
    app.check(draws(app, 10) == 0, "the viewport draws while the effects are off")
    app.check(effect_time(app) == t, "the effect clock runs while the effects are off")
    app.exec("edit.toggle_effects")
    app.wait_frames(5)
    app.check(draws(app, 10) >= 8, "the viewport does not draw after the effects are on again")
    app.check(effect_time(app) > t, "the effect clock does not run after the effects are on again")


def test_play_moves_effects_that_are_off(app):
    app.exec("edit.toggle_effects")
    app.wait_frames(5)
    t = effect_time(app)
    app.exec("edit.play")
    app.wait_for('eval "box.editor.state.playing"', lambda out: "true" in out,
                 what="the game to play")
    app.wait_frames(10)
    app.check(effect_time(app) > t, "the effect clock holds while the game plays")
    app.exec("edit.play")
    app.wait_for('eval "box.editor.state.playing"', lambda out: "false" in out,
                 what="the game to stop")
    app.wait_frames(5)
    t = effect_time(app)
    app.wait_frames(10)
    app.check(effect_time(app) == t, "the effect clock runs after Stop with the effects off")
