"""Code put into the script editor of the editor over the shell endpoints: a paste with the paste
shortcut replaces the selected code, a large paste does not stall the editor, and a command puts
code into the script editor, which apply writes to a file that no scene loaded.

Every case runs in a fresh apps/boxrun process that opens the editor (--edit) on
test/assets/editor/scenes/scripted.flecs (named from the repository root), and edits a file of a
folder of its own that it makes and removes again.
"""
import os
import shutil
import tempfile
import time

from box_client import Failure, parse_value

APP = "apps/boxrun"
ARGS = ["--edit", "test/assets/editor/scenes/scripted.flecs"]


def value(out):
    v = parse_value(out)
    return list(v.values())[0] if isinstance(v, dict) and len(v) == 1 else v


def inner(row):
    return list(row["fields"][0]["value"].values())[0]


def text_of(path):
    with open(path) as f:
        return f.read()


def code_input(app):
    out = app.wait_for("query box.ui.TextEdit", lambda out: any(
        inner(r)["multiline"] for r in parse_value(out)),
        what="the field of the script editor")
    for r in parse_value(out):
        if inner(r)["multiline"]:
            return r["entity"]
    return None


def shown(app):
    return value(app.exec("get %s box.ui.TextEdit.value" % code_input(app)))


def wait_shown(app, code, what):
    app.wait_for("get %s box.ui.TextEdit.value" % code_input(app),
                 lambda out: value(out) == code, what=what)


def open_file(app, folder, text):
    path = os.path.join(folder, "code.flecs")
    with open(path, "w") as f:
        f.write(text)
    app.exec("edit.edit_file %s" % path)
    wait_shown(app, text, "the code of the file")
    return path


def click_code(app):
    entity = code_input(app)
    p = parse_value(app.exec("get %s box.transform.WorldTransform.position" % entity))
    point = parse_value(app.exec('eval "box.picking.project(box.editor.ui.view, {%g, %g, 0})"' %
                                 (p["x"], p["y"])))
    point = point.get("ScreenPoint", point)
    app.exec("mouse_click left [%d, %d]" % (int(point["x"]), int(point["y"])))
    app.wait_input()


def shortcut(app, key):
    mac = value(app.exec("get box.input.Input box.input.Input.mac"))
    modifier = "SuperLeft" if mac else "CtrlLeft"
    app.exec("key_down %s" % modifier)
    app.exec("key_press %s" % key)
    app.exec("key_up %s" % modifier)
    app.wait_input()


def test_paste_replaces_selected_code(app):
    folder = tempfile.mkdtemp(prefix="box_editor_script_input.")
    try:
        open_file(app, folder, "old {}\n")
        click_code(app)
        app.exec('clipboard_set "pasted {}\\nmore {}\\n"')
        shortcut(app, "A")
        shortcut(app, "V")
        wait_shown(app, "pasted {}\nmore {}\n", "the pasted code")
    finally:
        shutil.rmtree(folder, ignore_errors=True)


def test_large_paste_does_not_stall(app):
    folder = tempfile.mkdtemp(prefix="box_editor_script_input.")
    try:
        open_file(app, folder, "old {}\n")
        click_code(app)
        line = "entity_%05d { box.transform.Position: {1, 2, 3} }\\n"
        code = "".join(line % i for i in range(9000))
        start = time.time()
        app.exec('clipboard_set "%s"' % code)
        shortcut(app, "A")
        shortcut(app, "V")
        app.wait_for("get %s box.ui.TextEdit.value" % code_input(app),
                     lambda out: len(value(out)) == len(code.replace("\\n", "\n")),
                     what="the pasted code")
        spent = time.time() - start
        app.check(spent < 10, "the paste of %d bytes took %.1f s" % (len(code), spent))
    finally:
        shutil.rmtree(folder, ignore_errors=True)


def test_command_puts_code_that_apply_writes(app):
    folder = tempfile.mkdtemp(prefix="box_editor_script_input.")
    try:
        path = open_file(app, folder, "old {}\n")
        code = 'using box.transform\n\nnew {\n  Position: {1, 2, 3}\n}\nsaid {"a \\"b\\""}\n'
        app.exec('edit.script_edit "%s"' % code.replace("\\", "\\\\").replace('"', '\\"')
                 .replace("\n", "\\n"))
        wait_shown(app, code, "the code the command put")
        app.check(text_of(path) == "old {}\n", "the file was written before apply")
        app.exec("edit.script_apply_editor")
        app.check(text_of(path) == code, "apply wrote %r" % text_of(path))
    finally:
        shutil.rmtree(folder, ignore_errors=True)


def test_edit_apply_puts_and_applies_code_in_one_command(app):
    folder = tempfile.mkdtemp(prefix="box_editor_script_input.")
    try:
        path = open_file(app, folder, "old {}\n")
        app.exec('edit.script_edit "half done {}"')
        code = 'new {\n  said {"a \\"b\\""}\n}\n'
        app.exec('edit.script_edit_apply "%s"' % code.replace("\\", "\\\\").replace('"', '\\"')
                 .replace("\n", "\\n"))
        app.check(text_of(path) == code, "script_edit_apply wrote %r" % text_of(path))
        app.exec('edit.script_edit "half done {}"')
        try:
            app.exec('edit.script_edit_apply "unterminated \\q"; edit.script_apply_editor')
            app.fail("script_edit_apply with an invalid escape did not fail")
        except Failure:
            pass
        app.check(text_of(path) == code, "a failed batch wrote %r" % text_of(path))
    finally:
        shutil.rmtree(folder, ignore_errors=True)
