"""The edit command over the shell endpoints: opening the editor loads its script and the scripts
that script includes, and closing it unloads every one of them again, each time the command
toggles the editor.

Every case runs in a fresh apps/boxrun process with test/assets/scenes/editor_tree.flecs (named
from the repository root), with the editor closed.
"""
from box_client import parse_value

APP = "apps/boxrun"
ARGS = ["test/assets/scenes/editor_tree.flecs"]

EDITOR = "etc.editor.editor\\.flecs"


def scripts(app):
    return sorted(r["entity"] for r in parse_value(app.exec("query flecs.script.Script")))


def of_editor(names):
    return [n for n in names if n.startswith("etc.editor.") or n.startswith("box.editor.")]


def ui_exists(app):
    return app.exec('eval "box.lookup(\\"editor.ui.screen\\") != 0"') == "true"


def open_editor(app):
    app.check(app.edit("on"), "the editor did not open")
    app.wait_for('eval "box.lookup(\\"editor.ui.screen\\") != 0"', "true",
                 what="the screen of the editor")
    loaded = of_editor(scripts(app))
    app.check(EDITOR in loaded, "the editor script is not loaded: %s" % loaded)
    app.check(len([n for n in loaded if n.startswith("etc.editor.")]) > 1,
              "the editor script included no script: %s" % loaded)
    return loaded


def wait_closed(app, before):
    app.wait_for("query flecs.script.Script",
                 lambda out: sorted(r["entity"] for r in parse_value(out)) == before,
                 what="the scripts from before the editor opened")
    app.check(not ui_exists(app), "the screen of the editor is left after closing it")


def test_open_loads_editor_scripts(app):
    before = scripts(app)
    app.check(not of_editor(before), "editor scripts are loaded before it opens: %s" % before)
    loaded = open_editor(app)
    app.check(all(n in scripts(app) for n in before), "opening the editor unloaded a script")
    app.check(app.exec('eval "box.command.commands.edit.active"') == "true",
              "the edit command does not report the editor open")
    app.check("etc.editor.toolkit.widgets\\.flecs" in loaded,
              "a script in a folder of the editor is not loaded: %s" % loaded)


def test_close_unloads_editor_scripts(app):
    before = scripts(app)
    open_editor(app)
    app.check(not app.edit("off"), "the editor did not close")
    wait_closed(app, before)
    app.check(app.exec('eval "box.command.commands.edit.active"') == "false",
              "the edit command reports the editor open")


def test_toggle_unloads_each_time(app):
    before = scripts(app)
    for i in range(3):
        loaded = open_editor(app)
        app.check(not app.edit(), "the edit command did not close the editor the %d time" % i)
        wait_closed(app, before)
        if i == 0:
            first = loaded
        else:
            app.check(loaded == first, "the editor loaded other scripts the %d time: %s" %
                      (i, sorted(set(loaded) ^ set(first))))


def test_close_when_closed_changes_nothing(app):
    before = scripts(app)
    app.check(not app.edit("off"), "closing a closed editor opened it")
    app.wait_frames(3)
    app.check(scripts(app) == before, "closing a closed editor changed the scripts")


def test_open_when_open_keeps_scripts(app):
    open_editor(app)
    loaded = scripts(app)
    app.check(app.edit("on"), "opening an open editor closed it")
    app.wait_frames(3)
    app.check(scripts(app) == loaded, "opening an open editor changed the scripts")


def test_wait_loaded_waits_for_the_editor_to_load(app):
    app.check(app.exec("edit.wait_loaded 0.2", wait=True) == "false",
              "edit.wait_loaded reports a scene loaded while the editor is closed")
    for i in range(2):
        app.check(app.edit("on"), "the editor did not open the %d time" % i)
        app.check(app.exec("edit.wait_loaded 30", wait=True) == "true",
                  "edit.wait_loaded did not see the scene load the %d time" % i)
        app.check(app.exec("edit.loaded") == "true",
                  "edit.loaded disagrees with edit.wait_loaded the %d time" % i)
        app.check(not app.edit("off"), "the editor did not close the %d time" % i)

