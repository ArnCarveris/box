"""The edit command typed in the console over the shell endpoints: the console closes when the
editor opens, and stays open when the command closes the editor.

Every case runs in a fresh apps/boxrun process with test/assets/scenes/editor_tree.flecs (named
from the repository root), which declares its own 1280x720 window Surface. The console opens with
the grave key and runs the line it has when Enter is pressed.
"""
APP = "apps/boxrun"
ARGS = ["test/assets/scenes/editor_tree.flecs"]

OPEN = "get $ box.console.Console.open"
ACTIVE = 'eval "box.command.commands.edit.active"'


def key(app, name):
    app.exec("key_press %s" % name)
    app.wait_input()


def console_line(app, line):
    """Open the console with its key, type a line and run it with Enter."""
    key(app, "Grave")
    app.wait_for(OPEN, "true")
    app.exec("key_type %s" % line)
    app.wait_input()
    key(app, "Enter")


def active(app):
    return app.exec(ACTIVE) == "true"


def test_edit_closes_console(app):
    app.expect(OPEN, "false")
    console_line(app, "edit")
    app.wait_for(ACTIVE, "true", what="the editor open")
    app.wait_for(OPEN, "false", what="the console closed")
    app.check(app.exec("logs error") == '""', "opening the editor logged errors")


def test_edit_that_closes_editor_keeps_console(app):
    app.check(app.edit("on"), "the editor did not open")
    app.expect(OPEN, "false")
    console_line(app, "edit")
    app.wait_for(ACTIVE, "false", what="the editor closed")
    app.wait_frames(2)
    app.expect(OPEN, "true")


def test_other_command_keeps_console(app):
    console_line(app, "ls")
    app.wait_frames(2)
    app.expect(OPEN, "true")
    app.check(not active(app), "ls opened the editor")
