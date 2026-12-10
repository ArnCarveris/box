APP = "apps/boxrun"
ARGS = ["--fail-on-error", "test/assets/ui/toolkit/standalone.flecs"]

ROOT = "hud.root"


def exists(app, path):
    return app.exec('eval "%s.lookup(\\"%s\\") != 0"' % (ROOT, path)) == "true"


def test_widgets_without_editor(app):
    app.wait_for("query box.ui.FocusScope", lambda out: ROOT in out, what="the widgets")
    app.wait_for('eval "%s.lookup(\\"right.scroll_area\\") != 0"' % ROOT, "true",
                 what="the scroll area")
    app.wait_input()
    app.check(app.exec('eval "box.lookup(\\"editor\\") != 0"') == "false", "the editor is loaded")
    for path in ("left.label", "left.buttons.button", "left.field", "left.number_field",
                 "left.choice", "left.color_field", "left.foldout", "splitter",
                 "right.picker.sv_plane", "right.picker.hue_bar"):
        app.check(exists(app, path), "there is no %s" % path)
