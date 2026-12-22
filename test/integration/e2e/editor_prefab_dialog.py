import os

from box_client import parse_value

APP = "apps/boxrun"
SCENE = "test/assets/editor/scenes/houses.flecs"
REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(
    __file__)))))
ARGS = ["--edit", "--fail-on-error", os.path.join(REPO, SCENE)]

DIALOG = "box.editor.ui.screen.make_prefab.dialog"
BODY = DIALOG + ".body"


def value(out):
    v = parse_value(out)
    return next(iter(v.values())) if isinstance(v, dict) and len(v) == 1 else v


def width(app, path):
    return value(app.exec("get %s box.layout.Bounds" % path))["width"]


def open_dialog(app):
    app.exec("edit.prefab_make_ask house")
    dialog = "ui.screen.make_prefab.dialog.body.name.input"
    app.wait_for('eval "box.editor.lookup(\\"%s\\") != 0"' % dialog, "true", what="the dialog")
    app.wait_input()


def inside(app):
    outer = width(app, DIALOG)
    for part in ("body", "body.name", "body.file", "body.name.input", "body.file.shown"):
        w = width(app, "%s.%s" % (DIALOG, part))
        app.check(w <= outer, "%s is %g wide in a dialog of %g" % (part, w, outer))


def test_file_stays_inside(app):
    open_dialog(app)
    file = value(app.exec('eval "box.editor.state.make_prefab_file"'))
    shown = value(app.exec("get %s.file.shown.caption box.text.Text.value" % BODY))
    app.check(shown == file, "the list shows %r for %r" % (shown, file))
    inside(app)


def test_long_name_stays_inside(app):
    open_dialog(app)
    app.exec('key_type "%s"' % ("Long" * 40))
    app.wait_input()
    app.wait_for('eval "box.editor.state.make_prefab_name.len() > 160"', "true",
                 what="the typed name")
    app.wait_input()
    inside(app)
