"""How the editor writes the scene script over the shell endpoints: identifiers in a value resolve
as the script resolves them where the value is written and are written as the shortest name that
resolves the same there, a rename changes the name where the entity is declared, a value set as a
whole is written with only the members that differ from their default, components get the
shortest name that resolves at their statement, and inserted code is indented by the step of the
script.

Every case runs in a fresh apps/boxrun process that opens the editor (--edit) on
test/assets/scenes/editor_writes.flecs (named from the repository root), indented by four spaces.
It uses box.material and declares player.view with the effects gtao and tonemap, the houses
house, house_2, house_2_2 and house_3 in that order, sky with a HeightFog, tile with a texture
Mapping, the prefab BasketFruit, the prefab Stall whose parts write their statements flush with
the part and positional values, its instance stall, ramp with a generated texture whose color
ramp is positional on a line longer than the edit width and turner with a Rotation.
"""
import json
import re

from box_client import Failure, parse_value

APP = "apps/boxrun"
ARGS = ["--edit", "test/assets/scenes/editor_writes.flecs"]

CODE = 'eval "box.editor.script_code(box.editor.state.scene)"'
ORDER = 'eval "box.editor.tree_order().map((e) -> { e.path() })"'


def value(out):
    v = parse_value(out)
    return next(iter(v.values())) if isinstance(v, dict) and len(v) == 1 else v


def code(app):
    return value(app.exec(CODE))


def source(app, entity):
    return value(app.exec('eval "flecs.script.shell.commands.script.script_source(%s)"' % entity))


def test_set_resolves_names_in_the_scope_of_the_entity(app):
    app.exec('edit.set player.view box.view.View effects "[{effect: gtao}, {effect: tonemap}]"')
    text = source(app, "player.view")
    app.check("effects: [{effect: gtao}, {effect: tonemap}]" in text,
              "setting the effects wrote %s" % text)
    app.check("camera: camera" in text, "the camera of the view changed: %s" % text)
    app.expect('eval "player.view[box.view.View].effects[1].effect.path()"',
               '"player.view.tonemap"')

    app.exec('edit.set player.view box.view.View effects "[{effect: player.view.gtao}]"')
    text = source(app, "player.view")
    app.check("effects: [{effect: gtao}]" in text, "a path was written as %s" % text)
    app.expect('eval "player.view[box.view.View].effects[0].effect.path()"',
               '"player.view.gtao"')


def test_rename_keeps_the_place_of_the_declaration(app):
    app.exec("edit.rename house_2_2 house_5")
    text = code(app)
    app.check("house_2_2" not in text, "the old name is still in the script: %s" % text)
    at = [text.find(s) for s in ["house_2 {", "// The house that is renamed\nhouse_5 {\n"
                                 "    // Its comment stays\n    Position: {4, 0, 0}\n}",
                                 "house_3 {"]]
    app.check(-1 not in at and at == sorted(at),
              "house_5 is not declared where house_2_2 was: %s" % text)
    order = value(app.wait_for(ORDER, lambda out: "house_5" in value(out),
                               what="the row of house_5"))
    app.check(order.index("house_2") < order.index("house_5") < order.index("house_3"),
              "the hierarchy lists %s" % order)


def test_whole_value_writes_changed_members(app):
    app.exec('edit.set sky box.effects.HeightFog "" "{density: 0.004, max_opacity: 0.25}"')
    text = source(app, "sky")
    app.check("HeightFog: {density: 0.004, max_opacity: 0.25}" in text,
              "setting HeightFog wrote %s" % text)

    app.exec('edit.set tile box.material.texture.Mapping "" "{mode: MappingFit, size: 1.3}"')
    text = source(app, "tile")
    app.check("texture.Mapping: {mode: MappingFit, size: 1.3}" in text,
              "setting Mapping wrote %s" % text)

    app.exec('edit.scene_set box.light.AmbientLight "" "{ground: {r: 120, g: 104, b: 84}, '
             'intensity: 0.5}"')
    text = code(app)
    found = re.search(r"^\$ \{\n    AmbientLight: (\{.*\})\n\}$", text, re.M)
    app.check(found is not None, "the scene does not set AmbientLight: %s" % text)
    written = found.group(1)
    app.check("ground: {r: 120, g: 104, b: 84}" in written and "intensity: 0.5" in written and
              not written.startswith("{{"), "setting AmbientLight wrote %s" % written)


def test_added_and_created_components_use_short_names(app):
    app.exec("edit.add house box.material.Rgb")
    text = source(app, "house")
    app.check(re.search(r"^    Rgb: \{\}$", text, re.M) is not None,
              "adding Rgb wrote %s" % text)
    app.exec("edit.add house box.material.texture.Mapping")
    text = source(app, "house")
    app.check(re.search(r"^    texture\.Mapping: \{\}$", text, re.M) is not None,
              "adding Mapping wrote %s" % text)

    app.exec("edit.create_in tube player")
    text = source(app, "player.tube")
    app.check("Position: {}" in text, "the tube is written at the origin as %s" % text)
    app.check("arc" not in text and "{0, 0, 0}" not in text,
              "the tube is written with defaults: %s" % text)
    app.check(re.search(r"^    Rgb: \{r: 200, g: 200, b: 200\}$", text, re.M) is not None,
              "the color of the tube is written as %s" % text)
    app.check("box.material.Rgb" not in text, "the tube writes a full name: %s" % text)


def test_instance_is_named_after_its_prefab(app):
    app.exec("edit.instantiate BasketFruit 0 1 2 3")
    app.expect('eval "basket_fruit.target(flecs.core.IsA).name()"', '"BasketFruit"')
    text = source(app, "basket_fruit")
    app.check(text == "basket_fruit : BasketFruit {\n    Position: {x: 1, y: 2, z: 3}\n}",
              "the instance is written as %r" % text)


def test_created_code_is_indented_by_the_step_of_the_script(app):
    app.exec('edit.create player shed "Position: {1, 2, 3}\\nroof {\\nPosition: {0, 1, 0}\\n'
             'chimney {\\nPosition: {0, 2, 0}\\n}\\n}"')
    app.expect('eval "player.shed.roof.chimney[box.transform.Position].y"', "2")
    text = code(app)
    expected = ("    shed {\n"
                "        Position: {x: 1, y: 2, z: 3}\n"
                "        roof {\n"
                "            Position: {y: 1}\n"
                "            chimney {\n"
                "                Position: {y: 2}\n"
                "            }\n"
                "        }\n"
                "    }\n")
    app.check(expected in text, "the created code is written as %s" % json.dumps(text))


def test_replaced_values_keep_their_style(app):
    app.exec("edit.prefab_edit stall")
    app.exec('edit.set stall.post_fl box.geometry.Box "" "{0.22, 2.42, 0.22}"')
    app.exec('edit.set stall.post_fl box.material.Rgb "" "{104, 66, 40}"')
    app.exec('edit.set stall.top box.transform.Position "" "{0, 0.9, 0}"')
    app.exec('edit.set stall.post_fl box.geometry.Bevel "" "{radius: 0.05}"')
    text = code(app)
    expected = ("    post_fl {\n"
                "    Position: {1.25, 1.21, 0.85}\n"
                "    box.geometry.Box: {0.22, 2.42, 0.22}\n"
                "    Rgb: {104, 66, 40}\n"
                "        box.geometry.Bevel: {radius: 0.05}\n"
                "    }\n"
                "    top {\n"
                "    Position: {0, 0.9, 0}\n"
                "    }\n")
    app.check(expected in text, "the stall is written as %s" % json.dumps(text))

    app.exec('edit.set ramp box.texture.Gen colors "[{0, {36, 44, 62}}, {0.35, {64, 80, 100}}, '
             '{0.85, {94, 114, 146}}, {1, {134, 152, 180}}]"')
    text = code(app)
    app.check("ramp { box.texture.Gen: {width: 16, output: GenAlbedo, colors: [{0, {36, 44, 62}}, "
              "{0.35, {64, 80, 100}}, {0.85, {94, 114, 146}}, {1, {134, 152, 180}}]} }\n" in text,
              "the ramp is written as %s" % json.dumps(text))

    app.exec('edit.set turner box.transform.Rotation "" "{0, 0, -1.5708}"')
    text = source(app, "turner")
    app.check("Rotation: {0, 0, -1.5708}" in text, "the rotation is written as %r" % text)


def test_reindent_sets_the_indentation_of_a_script_to_the_depth_of_its_scopes(app):
    before = code(app)
    app.exec("edit.edit_script %s" % value(app.exec('eval "box.editor.state.scene.path()"')))
    app.exec("edit.script_reindent_editor")
    shown = value(app.exec('eval "box.editor.script_shown()"'))
    app.check("    post_fl {\n        Position: {1.25, 1.21, 0.85}\n        box.geometry.Box: "
              "{0.12, 2.42, 0.12}\n        Rgb: {150, 112, 78}\n    }\n" in shown,
              "the reindented script is %s" % json.dumps(shown))
    app.exec("edit.script_apply_editor")
    text = code(app)
    app.check(text == shown, "the applied script is %s" % json.dumps(text))
    app.check(re.sub(r"\s+", "", text) == re.sub(r"\s+", "", before), "the script changed: %s" %
              json.dumps(text))


def test_nested_children_of_an_instance_are_written_by_their_depth(app):
    app.exec('edit.set cart.wheel.spoke box.material.Rgb "" "{100, 70, 40}"')
    app.exec('edit.set cart.wheel box.transform.Position "" "{0.5, 0.35, 0}"')
    app.exec('edit.set cart.bed box.geometry.Box "" "{1.4, 0.1, 0.8}"')
    text = source(app, "cart")
    expected = ("cart : Cart {\n"
                "    Position: {3, 0, 0}\n"
                "    wheel {\n"
                "        spoke {\n"
                "            Rgb: {r: 100, g: 70, b: 40}\n"
                "        }\n"
                "        Position: {x: 0.5, y: 0.35}\n"
                "    }\n"
                "    bed {\n"
                "        box.geometry.Box: {x: 1.4, y: 0.1, z: 0.8}\n"
                "    }\n"
                "}")
    app.check(text == expected, "the instance is written as %s" % json.dumps(text))


def test_nested_children_of_a_prefab_are_written_by_their_depth(app):
    app.exec("edit.prefab_edit cart")
    app.exec('edit.set cart.wheel.spoke box.material.Rgb "" "{100, 70, 40}"')
    app.exec('edit.set cart.wheel box.transform.Position "" "{0.5, 0.35, 0}"')
    app.exec('edit.set cart.wheel.spoke box.geometry.Bevel "" "{radius: 0.01}"')
    app.exec('edit.set cart.bed box.material.Rgb "" "{60, 40, 20}"')
    text = code(app)
    expected = ("@tree ChildOf\n"
                "prefab Cart {\n"
                "    Position: {0, 0, 0}\n"
                "    wheel {\n"
                "        Position: {0.5, 0.35, 0}\n"
                "        box.geometry.Cylinder: {length: 0.1, radius: 0.3}\n"
                "        spoke {\n"
                "            Position: {0, 0.1, 0}\n"
                "            Rgb: {100, 70, 40}\n"
                "            box.geometry.Bevel: {radius: 0.01}\n"
                "        }\n"
                "    }\n"
                "    bed {\n"
                "        Position: {0, 0.6, 0}\n"
                "        box.geometry.Box: {1.2, 0.1, 0.8}\n"
                "        Rgb: {r: 60, g: 40, b: 20}\n"
                "    }\n"
                "}\n")
    app.check(expected in text, "the prefab is written as %s" % json.dumps(text))


def test_set_replies_where_it_wrote(app):
    reply = value(app.exec('edit.set house_2 box.transform.Position "" "{2.5, 0, 0}"'))
    at = re.match(r"^wrote test/assets/scenes/editor_writes\.flecs:(\d+)$", reply)
    app.check(at is not None, "edit.set replied %r" % reply)
    lines = code(app).split("\n")
    app.check("Position: {2.5, 0, 0}" in lines[int(at.group(1)) - 1],
              "line %s of the script is %r" % (at.group(1), lines[int(at.group(1)) - 1]))

    reply = value(app.exec('edit.set cart.wheel.spoke box.material.Rgb "" "{100, 70, 40}"'))
    app.check(re.match(r"^wrote test/assets/scenes/editor_writes\.flecs:\d+$", reply) is not None,
              "edit.set of a part of an instance replied %r" % reply)

    reply = value(app.exec('edit.set box.editor box.transform.Position "" "{1, 2, 3}"'))
    app.check(reply.startswith("wrote nothing"), "edit.set of an entity no script declares "
              "replied %r" % reply)


def test_set_all_sets_a_member_of_every_match_in_one_step(app):
    query = '"box.transform.Position, !(flecs.core.ChildOf, *)"'
    steps = value(app.exec('eval "box.editor.state.undo.count()"'))
    reply = value(app.exec("edit.set_all %s box.transform.Position y +0.5" % query))
    app.check(reply.startswith("set ") and "test/assets/scenes/editor_writes.flecs" in reply,
              "edit.set_all replied %r" % reply)
    for name, x in [("house", 0), ("house_2", 2), ("house_3", 6)]:
        app.expect('eval "%s[box.transform.Position].y"' % name, "0.5")
        text = source(app, name)
        app.check("Position: {%d, 0.5, 0}" % x in text, "%s is written as %r" % (name, text))
    app.check(value(app.exec('eval "box.editor.state.undo.count()"')) == steps + 1,
              "edit.set_all took more than one step")

    app.exec("edit.set_all %s box.transform.Position y *=3" % query)
    app.expect('eval "house[box.transform.Position].y"', "1.5")
    app.exec("edit.set_all %s box.transform.Position y -=0.25" % query)
    app.expect('eval "house[box.transform.Position].y"', "1.25")
    app.exec("edit.set_all %s box.transform.Position y 2" % query)
    app.expect('eval "house_3[box.transform.Position].y"', "2")

    app.exec("edit.undo")
    app.expect('eval "house_3[box.transform.Position].y"', "1.25")
    app.exec("edit.undo")
    app.exec("edit.undo")
    app.exec("edit.undo")
    app.expect('eval "house[box.transform.Position].y"', "0")
    text = source(app, "house_2")
    app.check("0.5" not in text, "undo left %r" % text)

    try:
        app.exec('edit.set_all "box.transform.Position, !(flecs.core.ChildOf, *)" '
                 'box.transform.Position y +=abc')
        app.fail("edit.set_all with a value that is not a number did not fail")
    except Failure as e:
        app.check(e.output is not None, "no output")


def test_loaded_tells_when_the_scene_is_loaded(app):
    app.wait_loaded()
    app.expect("edit.loaded", "true")
    app.expect('eval "house[box.transform.Position].x"', "0")


def test_parts_are_addressed_through_a_chain_of_bases(app):
    app.expect('eval "cart5.wheel.spoke.path()"', '"cart5.wheel.spoke"')
    app.exec('edit.set cart5.wheel.spoke box.transform.Position "" "{0, 0.2, 0}"')
    text = source(app, "cart5")
    expected = ("cart5 : Cart5 {\n"
                "    Position: {5, 0, 0}\n"
                "    wheel {\n"
                "        spoke {\n"
                "            Position: {y: 0.2}\n"
                "        }\n"
                "    }\n"
                "}")
    app.check(text == expected, "the instance is written as %s" % json.dumps(text))


def test_a_part_without_a_name_is_not_written_as_a_block_without_one(app):
    status, body = app.request("query", {"expr": "(IsA, Cart2.wheel)", "entity_id": "true"})
    part = json.loads(body)["results"][0]["name"]
    app.check(part.startswith("#"), "the part of an instance of Cart2 is named %s" % part)
    try:
        app.exec('edit.set %s box.transform.Position "" "{0.8, 0.3, 0}"' % part)
        app.fail("edit.set of a part without a name did not fail")
    except Failure as e:
        app.check("@tree ChildOf" in (e.output or ""), "it failed with %s" % e.output)
    text = source(app, "cart2")
    app.check(text == "cart2 : Cart2 {\n    Position: {3, 0, 0}\n}",
              "the instance is written as %s" % json.dumps(text))
