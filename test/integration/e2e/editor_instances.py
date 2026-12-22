"""Instances of a prefab in the editor over the shell endpoints: a copy of an instance, pasted or
duplicated, is an instance of the same prefab under a name no other entity has, and a renamed
instance keeps its prefab and its place in the scene, also when the name of the instance is a
part of the name of its prefab. An instance unlinked from its prefab keeps the values it
overrides, a prefab made of an entity with a component the scene declares is declared below
that component, and a prefab with a shape is no material. Every change is one step of the undo
history.

Every case runs in a fresh apps/boxrun process that opens the editor (--edit) on
test/assets/scenes/editor_instances.flecs (named from the repository root), with the prefab
Crate and its instances crate, rate and painted, which overrides the color of Crate, and sign,
which has the component Label the scene declares. An error logged in a case fails it
(--fail-on-error).
"""
import json

from box_client import parse_value

APP = "apps/boxrun"
ARGS = ["--edit", "--fail-on-error", "test/assets/scenes/editor_instances.flecs"]

CODE = 'eval "box.editor.script_code(box.editor.state.scene)"'
UNDO = 'eval "box.editor.state.undo.count()"'


def value(out):
    v = parse_value(out)
    return next(iter(v.values())) if isinstance(v, dict) and len(v) == 1 else v


def ev(app, expr):
    return value(app.exec("eval " + json.dumps(expr)))


def code(app):
    return value(app.exec(CODE))


def undo_count(app):
    return int(app.exec(UNDO))


def statement(app, path):
    return value(app.exec("script_source %s" % path))


def prefab_of(app, path):
    return ev(app, 'box.editor.prefab_of(%s) != 0 ? box.editor.prefab_of(%s).path() : ""' %
              (path, path))


def roots(app):
    return parse_value(app.exec("ls")) or []


def test_paste_instance(app):
    steps = undo_count(app)
    app.exec("edit.select crate")
    app.exec("edit.copy")
    app.exec("edit.paste")
    app.check("crate_2" in roots(app), "the paste made no crate_2: %s" % roots(app))
    app.check(prefab_of(app, "crate_2") == "Crate", "crate_2 is no instance of Crate")
    app.check(statement(app, "crate_2").startswith("crate_2 : Crate {"),
              "the statement of crate_2 is %r" % statement(app, "crate_2"))
    app.check(undo_count(app) == steps + 1, "the paste is not one step of the history")
    app.check(ev(app, "box.editor.state.txn_depth") == 0, "the paste left a transaction open")


def test_paste_instance_named_in_its_prefab(app):
    before = code(app)
    app.exec("edit.select rate")
    app.exec("edit.copy")
    app.exec("edit.paste")
    app.check("rate_2" in roots(app), "the paste made no rate_2: %s" % roots(app))
    app.check(statement(app, "rate_2").startswith("rate_2 : Crate {"),
              "the statement of rate_2 is %r" % statement(app, "rate_2"))
    app.exec("edit.undo")
    app.check(code(app) == before, "undo left %s" % code(app))


def test_duplicate_instance_named_in_its_prefab(app):
    before = code(app)
    app.exec("edit.select rate")
    app.exec("edit.duplicate")
    app.check("rate_2" in roots(app), "the duplicate made no rate_2: %s" % roots(app))
    app.check(prefab_of(app, "rate_2") == "Crate", "rate_2 is no instance of Crate")
    app.check(statement(app, "rate_2").startswith("rate_2 : Crate {"),
              "the statement of rate_2 is %r" % statement(app, "rate_2"))
    app.check(ev(app, "box.editor.state.txn_depth") == 0,
              "the duplicate left a transaction open")
    app.exec("edit.undo")
    app.check(code(app) == before, "undo left %s" % code(app))


def test_unlink_keeps_overridden_value(app):
    before = code(app)
    app.exec("edit.prefab_unlink painted")
    app.check(prefab_of(app, "painted") == "", "painted is still an instance")
    color = value(app.exec("get painted box.material.Rgb"))
    app.check(color == {"r": 10, "g": 20, "b": 30}, "unlinking lost the color of painted: %s" %
              color)
    app.check(value(app.exec("get painted box.geometry.Box")) == {"x": 1, "y": 1, "z": 1},
              "unlinking lost the box of Crate")
    app.exec("edit.undo")
    app.check(code(app) == before, "undo left %s" % code(app))


def test_make_prefab_of_entity_with_component_of_scene(app):
    window = parse_value(app.exec("cat window"))["id"]
    app.exec('edit.prefab_make sign Sign ""')
    app.check(prefab_of(app, "sign") == "Sign", "sign is no instance of Sign")
    label = parse_value(app.exec("get sign Label"))
    app.check(label == {"text": "Crates"}, "the label of sign is %s" % label)
    scene = code(app)
    app.check(scene.index("struct Label") < scene.index("prefab Sign"),
              "Sign is declared above Label:\n%s" % scene)
    app.check(parse_value(app.exec("cat window"))["id"] == window,
              "making the prefab made the window again")
    app.exec("edit.undo")
    app.check(prefab_of(app, "sign") == "", "undo left sign an instance")


def test_object_prefab_is_no_material(app):
    app.check(ev(app, "box.editor.material_of(crate) == 0"), "crate has a material")
    materials = ev(app, "box.editor.material_list().map((m) -> { m.path() })")
    app.check("Crate" not in materials, "Crate is a material: %s" % materials)


def test_rename_instance_named_in_its_prefab(app):
    before = code(app)
    app.exec("edit.rename_entity rate bin")
    app.check("bin" in roots(app), "the rename made no bin: %s" % roots(app))
    app.check(statement(app, "bin").startswith("bin : Crate {"),
              "the statement of bin is %r" % statement(app, "bin"))
    app.exec("edit.undo")
    app.check(code(app) == before, "undo left %s" % code(app))


def test_rename_keeps_place_of_statement(app):
    app.exec("edit.rename_entity crate box_crate")
    scene = code(app)
    app.check(scene.index("\nbox_crate : Crate {") < scene.index("\nrate : Crate {"),
              "the rename moved the statement of crate:\n%s" % scene)
    order = ev(app, "box.editor.tree_order().map((e) -> { e.path() })")
    app.check(order.index("box_crate") < order.index("rate"),
              "the rename moved the row of crate: %s" % order)
