"""Entity members of components in the inspector over the shell endpoints: adding a component
writes its default with literals, a member that names no entity is 0, and the inspector edits
every entity member the editor writes (none, a path, #0 of an older script) as a literal.

Every case runs in a fresh apps/boxrun process that opens the editor (--edit) on
test/assets/scenes/editor_material.flecs (named from the repository root), which declares the
texture fan, the material prefab Stone with the shape linked that inherits it, the shape plain
and the entities refs and legacy without a shape.
"""
from box_client import parse_value

APP = "apps/boxrun"
ARGS = ["--edit", "test/assets/scenes/editor_material.flecs"]

PBR = "box.material.PbrTextures"
BLEND = "box.material.texture.Blend"


def value(out):
    v = parse_value(out)
    return list(v.values())[0] if isinstance(v, dict) and len(v) == 1 else v


def inner(row):
    return list(row["fields"][0]["value"].values())[0]


def component_of(v):
    c = v["component"]
    return c[0] if isinstance(c, list) else c


def source(app, entity):
    return value(app.exec('eval "flecs.script.shell.commands.script.script_source(%s)"' % entity))


def editors(app, entity, component):
    """The member editors of a component of the active entity by member path."""
    return {inner(r)["path"]: inner(r) for r in parse_value(app.exec("query box.editor.PropEditor"))
            if inner(r)["e"] == entity and component_of(inner(r)) == component}


def section_note(app, entity, component):
    for r in parse_value(app.exec("query box.editor.SectionHeader")):
        v = inner(r)
        if v["e"] == entity and component_of(v) == component:
            return v["note"]
    return None


def select(app, entity, component, paths):
    app.exec("edit.select %s" % entity)
    app.wait_for("query box.editor.PropEditor", lambda out: all(
        p in editors(app, entity, component) for p in paths),
        what="the editors of %s of %s" % (component, entity))


def test_add_writes_literal_default(app):
    app.exec("edit.select refs")
    app.exec("edit.add refs %s" % PBR)
    text = source(app, "refs")
    app.check("#0" not in text, "adding PbrTextures wrote #0: %s" % text)
    app.check("PbrTextures: {albedo: 0, emissive: 0, orm: 0, normal: 0}" in text,
              "adding PbrTextures wrote %s" % text)
    select(app, "refs", PBR, ["albedo", "emissive", "orm", "normal"])
    app.check(section_note(app, "refs", PBR) == "",
              "the section of the added PbrTextures says %r" % section_note(app, "refs", PBR))
    for path, e in editors(app, "refs", PBR).items():
        app.check(not e["locked"], "the editor of %s is locked" % path)


def test_assign_and_clear_entity_member(app):
    app.exec("edit.add refs %s" % PBR)
    app.exec("edit.set refs %s albedo fan" % PBR)
    app.check("PbrTextures: {albedo: fan, emissive: 0, orm: 0, normal: 0}" in source(app, "refs"),
              "assigning albedo wrote %s" % source(app, "refs"))
    app.expect('eval "refs[%s].albedo.path()"' % PBR, '"fan"')

    app.exec('edit.set refs %s albedo ""' % PBR)
    app.check("PbrTextures: {albedo: 0, emissive: 0, orm: 0, normal: 0}" in source(app, "refs"),
              "clearing albedo wrote %s" % source(app, "refs"))
    app.expect('eval "refs[%s].albedo == 0"' % PBR, "true")

    app.exec("edit.undo")
    app.check("albedo: fan" in source(app, "refs"), "undo of the clear left %s" %
              source(app, "refs"))
    app.expect('eval "refs[%s].albedo.path()"' % PBR, '"fan"')


def test_hash_zero_is_a_literal(app):
    select(app, "legacy", PBR, ["albedo", "normal"])
    app.check(section_note(app, "legacy", PBR) != "computed",
              "PbrTextures with #0 shows as computed")
    eds = editors(app, "legacy", PBR)
    app.check(not eds["albedo"]["locked"] and not eds["normal"]["locked"],
              "the entity members of PbrTextures with #0 are locked")
    app.exec("edit.set legacy %s albedo fan" % PBR)
    app.check("PbrTextures: {albedo: fan, normal: fan}" in source(app, "legacy"),
              "assigning albedo over #0 wrote %s" % source(app, "legacy"))


def test_entity_array_elements(app):
    select(app, "legacy", BLEND, ["layers[0]", "layers[3]"])
    eds = editors(app, "legacy", BLEND)
    for i in range(4):
        e = eds["layers[%d]" % i]
        app.check(e["kind"] == "entity" and not e["locked"],
                  "layer %d is edited as %s, locked %s" % (i, e["kind"], e["locked"]))
    app.check(section_note(app, "legacy", BLEND) != "computed", "texture.Blend shows as computed")

    app.exec('edit.set legacy %s layers[1] ""' % BLEND)
    app.check("texture.Blend: {layers: [#0, 0]}" in source(app, "legacy"),
              "clearing a layer wrote %s" % source(app, "legacy"))
    app.exec("edit.set legacy %s layers[3] fan" % BLEND)
    text = source(app, "legacy")
    app.check("layers: [0, 0, 0, fan]" in text and "#0" not in text.split("texture.Blend")[1],
              "setting a layer that is not written wrote %s" % text)
    app.expect('eval "legacy[%s].layers[3].path()"' % BLEND, '"fan"')
    app.exec("edit.undo")
    app.check("texture.Blend: {layers: [#0, 0]}" in source(app, "legacy"),
              "undo left %s" % source(app, "legacy"))


def test_override_of_inherited_member_keeps_the_others(app):
    app.exec("edit.set linked box.material.PbrMaterial roughness 0.9")
    app.check("PbrMaterial: {metallic: 0.5, roughness: 0.9}" in source(app, "linked"),
              "overriding roughness wrote %s" % source(app, "linked"))
    app.expect('eval "linked[box.material.PbrMaterial].metallic"', "0.5")
    app.exec("edit.undo")
    app.check("PbrMaterial" not in source(app, "linked"), "undo left %s" % source(app, "linked"))
    app.expect('eval "box.std.reflect.owns(linked, box.material.PbrMaterial)"', "false")
    app.expect('eval "linked[box.material.PbrMaterial].roughness"', "0.3")
