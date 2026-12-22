"""The list of components the inspector adds from, over the shell endpoints: it lists the
components under their modules with the modules of box first, its search matches the names of
components and of the tags of flecs, of modules and of the scene, and it closes like a menu.

Every case runs in a fresh apps/boxrun process that opens the editor (--edit) on
test/assets/scenes/editor_tree.flecs (named from the repository root), which declares its own
1280x720 window Surface and the entity world with the children a (with a1, and a2 with a21) and b.
Cases that add tags open a copy of test/assets/scenes/editor_tags.flecs in a folder of their own
under test/integration/out and remove it again: it declares the tag Enemy, the entity hero and
the group town with the tag Marked and the entity house.
"""
import json
import os
import shutil
import tempfile

from box_client import parse_value

APP = "apps/boxrun"
ARGS = ["--edit", "test/assets/scenes/editor_tree.flecs"]
TAGS = "test/assets/scenes/editor_tags.flecs"
CODE = 'eval "box.editor.script_code(box.editor.state.scene)"'

REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(
    __file__)))))

ADDER = "box.editor.ui.screen.body.right.dock.body.inspector.list.add"
PICKER = ADDER + ".picker"


def value(out):
    v = parse_value(out)
    return list(v.values())[0] if isinstance(v, dict) and len(v) == 1 else v


def center(app, entity):
    p = parse_value(app.exec("get %s box.transform.WorldTransform.position" % entity))
    point = parse_value(app.exec('eval "box.picking.project(box.editor.ui.view, {%g, %g, 0})"' %
                                 (p["x"], p["y"])))
    point = point.get("ScreenPoint", point)
    return int(point["x"]), int(point["y"])


def click(app, entity, button="left"):
    x, y = center(app, entity)
    app.exec("mouse_click %s [%d, %d]" % (button, x, y))
    app.wait_input()


def shown(app, template, member):
    """The entities of a template in the picker by the value of a member, top to bottom."""
    found = []
    name = template if "." in template else "editor." + template
    for r in parse_value(app.exec("query box.%s" % name)):
        if r["entity"].startswith(PICKER + "."):
            v = list(r["fields"][0]["value"].values())[0][member]
            found.append((center(app, r["entity"])[1], r["entity"], v))
    return [(e, v) for _, e, v in sorted(found)]


def open_picker(app, select="world.a"):
    app.exec("edit.select %s" % select)
    app.wait_for("query box.toolkit.Button", lambda out: any(
        list(r["fields"][0]["value"].values())[0]["label"] == "Add Component"
        for r in parse_value(out)), what="the Add Component button")
    click(app, ADDER + ".add")
    app.wait_for('eval "box.editor.state.adding"', "true", what="the open picker")
    app.wait_for('eval "box.ui.FocusStatus[box.ui.FocusStatus].focused.path()"',
                 '"%s.search.input"' % PICKER, what="the focused search of the picker")


def has(app, entity, component):
    return app.exec('eval "%s.has(%s)"' % (entity, component)) == "true"


def project(app):
    out = os.path.join(REPO, "test", "integration", "out")
    os.makedirs(out, exist_ok=True)
    folder = os.path.relpath(tempfile.mkdtemp(prefix="editor_components_", dir=out), REPO)
    shutil.copy(os.path.join(REPO, TAGS), os.path.join(REPO, folder, "scene.flecs"))
    open_scene(app, folder + "/scene.flecs")
    return folder


def open_scene(app, path):
    app.exec("edit.open_scene %s" % path)
    app.wait_for('eval "box.editor.state.scene_file"', json.dumps(path), what="the open %s" % path)
    app.wait_for('eval "box.editor.state.scene != 0"', "true", what="the loaded scene")


def code(app):
    return value(app.exec(CODE))


def sections(app):
    return [list(r["fields"][0]["value"].values())[0]["component"][0]
            for r in parse_value(app.exec("query box.editor.ComponentSection"))]


def test_modules_list_box_first(app):
    catalog = value(app.exec('eval "box.editor.component_catalog(\\"\\")"'))
    groups = [c["group"] for c in catalog if c["path"] == ""]
    app.check(len(groups) == len(set(groups)), "a module is listed twice: %s" % groups)
    box = [g for g in groups if g.startswith("box.")]
    app.check(groups[:len(box)] == box, "box modules are not first: %s" % groups)
    app.check(box == sorted(box), "the box modules are not sorted: %s" % box)
    app.check(not any(g.startswith("flecs") or g.startswith("box.editor") for g in groups),
              "the list offers modules of flecs or the editor: %s" % groups)

    group = None
    names = []
    for c in catalog + [{"group": "", "path": ""}]:
        if c["path"] == "":
            app.check(names == sorted(names, key=str.lower),
                      "the components of %s are not sorted: %s" % (group, names))
            group, names = c["group"], []
        else:
            app.check(c["group"] == group, "%s is listed under %s" % (c["path"], group))
            app.check(c["path"].rsplit(".", 1)[0] == group or group == "",
                      "%s is listed under %s" % (c["path"], group))
            names.append(c["path"].rsplit(".", 1)[-1])

    open_picker(app)
    heads = shown(app, "CatalogHeader", "group")
    app.check([g for _, g in heads][:3] == groups[:3],
              "the picker shows the modules %s" % [g for _, g in heads][:3])
    app.capture("open", "box.editor.ui.camera")


def test_list_leaves_out_member_types(app):
    catalog = value(app.exec('eval "box.editor.component_catalog(\\"Interaction\\")"'))
    paths = [c["path"] for c in catalog if c["path"] != ""]
    app.check("box.interaction.Interaction" in paths, "Interaction is not offered: %s" % paths)
    app.check([p for p in paths if p != "box.interaction.Interaction"] == [],
              "the list offers the types of members: %s" % paths)
    keys = [c["path"] for c in value(app.exec('eval "box.editor.component_catalog(\\"Key\\")"'))]
    app.check("box.curve.Key" not in keys, "the list offers the keys of a curve: %s" % keys)


def test_search_matches_component_names(app):
    open_picker(app)
    app.exec("key_type pointli")
    app.wait_input()
    app.wait_for('eval "box.editor.state.component_filter"', '"pointli"', what="the typed search")
    app.wait_for("query box.editor.CatalogRow",
                 lambda out: [v for _, v in shown(app, "CatalogRow", "path")] ==
                 ["box.light.PointLight"], what="only PointLight")
    app.check([v for _, v in shown(app, "CatalogHeader", "group")] == ["box.light"],
              "the search shows the modules %s" % shown(app, "CatalogHeader", "group"))

    app.exec("key_press Backspace")
    app.exec("key_press Backspace")
    app.exec("key_press Backspace")
    app.exec("key_press Backspace")
    app.exec("key_press Backspace")
    app.exec("key_press Backspace")
    app.exec("key_press Backspace")
    app.exec("key_type geometry")
    app.wait_input()
    app.wait_for('eval "box.editor.state.component_filter"', '"geometry"',
                 what="a search for the name of a module")
    app.wait_for("query box.editor.CatalogRow", lambda out: shown(app, "CatalogRow", "path") == [],
                 what="no component for the name of a module")
    app.check(app.exec('eval "box.editor.lookup(\\"%s.items.none\\") != 0"' %
                       PICKER.replace("box.editor.", "", 1)) == "true",
              "the picker does not say that nothing matches")


def test_enter_adds_first_match(app):
    open_picker(app)
    app.exec("key_type directionall")
    app.wait_input()
    app.wait_for("query box.editor.CatalogRow",
                 lambda out: [v for _, v in shown(app, "CatalogRow", "path")] ==
                 ["box.light.DirectionalLight"], what="only DirectionalLight")
    app.exec("key_press Enter")
    app.wait_input()
    app.wait_for('eval "box.editor.state.adding"', "false", what="the picker closed by Enter")
    app.wait_for('eval "world.a.has(box.light.DirectionalLight)"', "true",
                 what="the added DirectionalLight")
    app.exec("edit.undo")
    app.wait_for('eval "world.a.has(box.light.DirectionalLight)"', "false",
                 what="the undone DirectionalLight")


def test_click_adds_component(app):
    open_picker(app)
    app.exec("key_type spotl")
    app.wait_input()
    app.wait_for("query box.editor.CatalogRow",
                 lambda out: [v for _, v in shown(app, "CatalogRow", "path")] ==
                 ["box.light.SpotLight"], what="only SpotLight")
    click(app, shown(app, "CatalogRow", "path")[0][0])
    app.wait_for('eval "world.a.has(box.light.SpotLight)"', "true", what="the added SpotLight")
    app.check(app.exec('eval "box.editor.state.adding"') == "false", "the picker stayed open")


def test_reopen_clears_search(app):
    open_picker(app)
    app.exec("key_type light")
    app.wait_input()
    app.wait_for('eval "box.editor.state.component_filter"', '"light"', what="the typed search")
    app.exec("key_press Escape")
    app.wait_input()
    app.wait_for('eval "box.editor.state.adding"', "false", what="the picker closed by Escape")
    app.check(app.exec('eval "box.editor.state.selection.count()"') == "1",
              "Escape on the picker also deselected")

    click(app, ADDER + ".add")
    app.wait_for('eval "box.editor.state.adding"', "true", what="the reopened picker")
    app.check(app.exec('eval "box.editor.state.component_filter"') == '""',
              "the reopened picker is filtered")
    app.wait_for("query box.editor.CatalogHeader",
                 lambda out: len(shown(app, "CatalogHeader", "group")) > 3,
                 what="every module in the reopened picker")


def test_selection_change_closes_picker(app):
    open_picker(app)
    app.exec("edit.select world.b")
    app.wait_for('eval "box.editor.state.adding"', "false", what="a picker closed by selecting")

    open_picker(app, "world.b")
    app.exec("edit.select world.b")
    app.wait_input()
    app.check(app.exec('eval "box.editor.state.adding"') == "true",
              "selecting the selected entity closed the picker")


def test_selection_change_closes_context_menu(app):
    app.exec("edit.expand world")
    app.wait_for("query box.editor.TreeRow", lambda out: any(
        r["fields"][0]["value"]["box.editor.TreeRow"]["e"] == "world.a" for r in parse_value(out)),
        what="the row of world.a")
    row = [r["entity"] for r in parse_value(app.exec("query box.editor.TreeRow"))
           if r["fields"][0]["value"]["box.editor.TreeRow"]["e"] == "world.a"][0]
    click(app, row, "right")
    app.wait_for('eval "box.editor.state.popup.count() > 0"', "true", what="the context menu")
    app.check(app.exec('eval "box.editor.state.active.path()"') == '"world.a"',
              "the context menu did not select its entity")
    app.exec("edit.select world.b")
    app.wait_for('eval "box.editor.state.popup.count()"', "0", what="a menu closed by selecting")


def test_profile_shapes_add_with_profile(app):
    code = 'eval "box.editor.script_code(box.editor.state.scene)"'
    for shape in ["Lathe", "Sweep", "Loft", "ProfileExtrusion"]:
        steps = value(app.exec('eval "box.editor.state.undo.count()"'))
        app.exec("edit.add world.b box.geometry.%s" % shape)
        app.check(has(app, "world.b", "box.geometry.%s" % shape), "world.b has no %s" % shape)
        app.check(value(app.exec('eval "box.editor.state.undo.count()"')) == steps + 1,
                  "adding %s took more than one step" % shape)
        app.check("profile" in value(app.exec(code)),
                  "the scene declares no profile for %s: %s" % (shape, value(app.exec(code))))
        app.wait_for('eval "world.b.has(box.geometry.ShapeMesh)"', "true",
                     what="the mesh of the %s" % shape)
        app.check(value(app.exec("logs error")) == "", "adding %s logged %s" %
                  (shape, app.exec("logs error")))
        app.exec("edit.undo")
        app.check(not has(app, "world.b", "box.geometry.%s" % shape),
                  "undo left the %s" % shape)
        app.check("profile" not in value(app.exec(code)), "undo left the profile of %s" % shape)


def test_search_lists_tags(app):
    app.check(value(app.exec('eval "box.editor.entity_catalog(\\"\\")"')) == [],
              "an empty search lists entities")
    app.check(value(app.exec('eval "box.editor.add_catalog(world.a, \\"\\")"')) ==
              value(app.exec('eval "box.editor.component_catalog(\\"\\")"')),
              "an empty search does not list the components only")
    for name in ["Prefab", "Disabled", "Final"]:
        catalog = value(app.exec('eval "box.editor.entity_catalog(\\"%s\\")"' % name))
        app.check({"group": "flecs.core", "path": name, "tag": True} in catalog,
                  "a search for %s does not list it: %s" % (name, catalog))

    catalog = value(app.exec('eval "box.editor.entity_catalog(\\"e\\")"'))
    paths = [c["path"] for c in catalog if c["path"] != ""]
    groups = [c["group"] for c in catalog if c["path"] == ""]
    app.check(not any(g.split(".")[:2] in (["box", "editor"], ["box", "render"]) for g in groups),
              "the search lists entities of the editor: %s" % groups)
    app.check(not any(p == "etc" or p.startswith("etc.") for p in paths),
              "the search lists scripts or their folders: %s" % paths)
    app.check("OnSet" not in paths and "box.render.PointLights" not in paths,
              "the search lists events or queries: %s" % paths)

    open_picker(app)
    app.exec("key_type Prefab")
    app.wait_input()
    app.wait_for("query box.editor.CatalogRow",
                 lambda out: [v for _, v in shown(app, "CatalogRow", "path")] == ["Prefab"],
                 what="only Prefab")
    app.check([v for _, v in shown(app, "CatalogHeader", "group")] == ["flecs.core"],
              "the search shows the modules %s" % shown(app, "CatalogHeader", "group"))
    app.capture("prefab", "box.editor.ui.camera")


def test_add_prefab_tag(app):
    folder = project(app)
    try:
        before = code(app)
        open_picker(app, "hero")
        app.exec("key_type Prefab")
        app.wait_input()
        app.wait_for("query box.editor.CatalogRow",
                     lambda out: [v for _, v in shown(app, "CatalogRow", "path")] == ["Prefab"],
                     what="only Prefab")
        app.exec("key_press Enter")
        app.wait_input()
        app.wait_for('eval "hero.has(flecs.core.Prefab)"', "true", what="the added Prefab")
        statement = value(app.exec("script_source hero"))
        app.check(statement == "hero {\n  Position: {0, 0, 0}\n  Prefab\n}",
                  "adding Prefab wrote %s" % statement)
        app.wait_for("query box.editor.ComponentSection",
                     lambda out: "flecs.core.Prefab" in sections(app),
                     what="the section of Prefab")

        app.exec("edit.undo")
        app.wait_for('eval "hero.has(flecs.core.Prefab)"', "false", what="the undone Prefab")
        app.check(code(app) == before, "undo left the scene %s" % code(app))
        app.exec("edit.redo")
        app.wait_for('eval "hero.has(flecs.core.Prefab)"', "true", what="the redone Prefab")

        app.exec("edit.save")
        with open(os.path.join(REPO, folder, "scene.flecs")) as f:
            saved = f.read()
        app.check("hero {\n  Position: {0, 0, 0}\n  Prefab\n}" in saved,
                  "the saved scene is %s" % saved)

        app.exec("edit.select camera")
        open_scene(app, folder + "/scene.flecs")
        app.wait_for('eval "hero.has(flecs.core.Prefab)"', "true", what="the loaded prefab")
        app.check(code(app).strip() == saved.strip(), "the loaded scene is %s" % code(app))
    finally:
        shutil.rmtree(os.path.join(REPO, folder), ignore_errors=True)


def test_add_scene_tag(app):
    folder = project(app)
    try:
        before = code(app)
        catalog = value(app.exec('eval "box.editor.entity_catalog(\\"enemy\\")"'))
        app.check(catalog == [{"group": "", "path": "", "tag": True},
                              {"group": "", "path": "Enemy", "tag": True}],
                  "a search for Enemy lists %s" % catalog)

        open_picker(app, "town.house")
        app.exec("key_type mark")
        app.wait_input()
        app.wait_for("query box.editor.CatalogRow",
                     lambda out: [v for _, v in shown(app, "CatalogRow", "path")] ==
                     ["town.Marked"], what="only Marked")
        click(app, shown(app, "CatalogRow", "path")[0][0])
        app.wait_for('eval "town.house.has(town.Marked)"', "true", what="the added Marked")
        statement = value(app.exec("script_source town.house"))
        app.check(statement == "house {\n  Position: {1, 0, 0}\n  Marked\n}",
                  "adding Marked wrote %s" % statement)
        app.wait_for("query box.editor.ComponentSection",
                     lambda out: "town.Marked" in sections(app), what="the section of Marked")

        app.exec("edit.undo")
        app.wait_for('eval "town.house.has(town.Marked)"', "false", what="the undone Marked")
        app.check(code(app) == before, "undo left the scene %s" % code(app))
    finally:
        shutil.rmtree(os.path.join(REPO, folder), ignore_errors=True)
