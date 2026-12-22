"""The parts of the instances of a prefab in the editor over the shell endpoints: the part of an
instance for a part of its prefab is found through the slot of the part (instance.target(part)),
also when the parts of the instance have no names, and the hierarchy shows a part of an instance
with the name of the part of the prefab it is made from.

Every case runs in a fresh apps/boxrun process that opens the editor (--edit) on
test/assets/scenes/editor_slots.flecs (named from the repository root). It declares the prefab
Cart2 with the default tree, whose parts wheel (with spoke) and bed have no names in an instance,
the prefabs Cart3 and Cart6 made from Cart2 and Cart3, the prefab Cart4 with the ChildOf tree,
whose parts have names, the prefab Cart5 made from Cart4, and an instance of each: cart2, cart3,
cart6, cart4 and cart5.
"""
import json

from box_client import Failure, parse_value

APP = "apps/boxrun"
ARGS = ["--edit", "test/assets/scenes/editor_slots.flecs"]


def ev(app, expr):
    v = parse_value(app.exec("eval " + json.dumps(expr)))
    return next(iter(v.values())) if isinstance(v, dict) and len(v) == 1 else v


def rows(app):
    result = {}
    for r in parse_value(app.exec("query box.editor.TreeRow")):
        row = r["fields"][0]["value"]["box.editor.TreeRow"]
        result[row["e"]] = r["entity"]
    return result


def caption(app, path):
    found = rows(app).get(path)
    app.check(found is not None, "there is no row for %s" % path)
    return parse_value(app.exec("get %s.caption box.text.Text.value" % found))


def part_path(app, instance, part):
    return ev(app, 'box.editor.part_at(%s, "%s").path()' % (instance, part))


def test_parts_of_the_default_tree_have_no_names(app):
    for part in ["wheel", "wheel.spoke", "bed"]:
        app.expect('eval "box.editor.part_at(cart2, \\"%s\\") != 0"' % part, "true")
        app.expect('eval "box.editor.part_at(cart2, \\"%s\\").name() == \\"\\""' % part,
                   "true")
        app.expect('eval "box.editor.part_name(box.editor.part_at(cart2, \\"%s\\"))"' % part,
                   '"%s"' % part.split(".")[-1])


def test_part_is_the_target_of_the_part_of_the_prefab(app):
    app.expect('eval "box.editor.part_at(cart2, \\"wheel\\") == cart2.target(Cart2.wheel)"',
               "true")
    app.expect('eval "box.editor.part_at(cart2, \\"wheel.spoke\\") == '
               'cart2.target(Cart2.wheel).target(Cart2.wheel.spoke)"', "true")
    app.expect('eval "box.editor.slot_of(cart2.target(Cart2.wheel)) == Cart2.wheel"', "true")
    app.expect('eval "box.editor.slot_of(cart2) == 0"', "true")
    app.expect('eval "box.editor.part_at(cart2, \\"axle\\") == 0"', "true")
    app.expect('eval "box.editor.part_at(cart2, \\"wheel.nut\\") == 0"', "true")


def test_parts_are_found_through_a_chain_of_prefabs(app):
    for instance in ["cart3", "cart6"]:
        app.expect('eval "box.editor.part_at(%s, \\"wheel.spoke\\") == '
                   '%s.target(Cart2.wheel).target(Cart2.wheel.spoke)"' % (instance, instance),
                   "true")
        app.expect('eval "box.editor.part_at(%s, \\"bed\\") == %s.target(Cart2.bed)"' %
                   (instance, instance), "true")
        app.expect('eval "box.editor.part_name(box.editor.part_at(%s, \\"wheel.spoke\\"))"' %
                   instance, '"spoke"')
    app.expect('eval "box.editor.slot_of(box.editor.slot_of(box.editor.slot_of('
               'box.editor.part_at(cart6, \\"bed\\")))) == Cart2.bed"', "true")


def test_parts_of_the_childof_tree_are_found_by_their_names(app):
    app.check(part_path(app, "cart4", "wheel.spoke") == "cart4.wheel.spoke",
              "the spoke of cart4 is %s" % part_path(app, "cart4", "wheel.spoke"))
    app.check(part_path(app, "cart5", "wheel.spoke") == "cart5.wheel.spoke",
              "the spoke of cart5 is %s" % part_path(app, "cart5", "wheel.spoke"))
    app.expect('eval "box.editor.part_name(cart5.wheel.spoke)"', '"spoke"')
    app.expect('eval "box.editor.part_at(cart5, \\"wheel.nut\\") == 0"', "true")


def test_hierarchy_shows_the_names_of_the_parts_of_the_prefab(app):
    wheel = part_path(app, "cart2", "wheel")
    bed = part_path(app, "cart2", "bed")
    spoke = part_path(app, "cart2", "wheel.spoke")
    app.exec("edit.expand cart2")
    app.wait_for("eval 1", lambda out: wheel in rows(app) and bed in rows(app),
                 what="the rows of the parts of cart2")
    app.check(caption(app, wheel) == "wheel", "the wheel is captioned %r" % caption(app, wheel))
    app.check(caption(app, bed) == "bed", "the bed is captioned %r" % caption(app, bed))

    app.exec("edit.expand %s" % wheel)
    app.wait_for("eval 1", lambda out: spoke in rows(app), what="the row of the spoke")
    app.check(caption(app, spoke) == "spoke", "the spoke is captioned %r" % caption(app, spoke))


def test_hierarchy_shows_the_names_of_the_parts_of_a_chain_of_prefabs(app):
    spoke = part_path(app, "cart6", "wheel.spoke")
    wheel = part_path(app, "cart6", "wheel")
    app.exec("edit.expand cart6")
    app.exec("edit.expand %s" % wheel)
    app.wait_for("eval 1", lambda out: spoke in rows(app), what="the row of the spoke of cart6")
    app.check(caption(app, wheel) == "wheel", "the wheel is captioned %r" % caption(app, wheel))
    app.check(caption(app, spoke) == "spoke", "the spoke is captioned %r" % caption(app, spoke))


def test_edit_of_a_part_without_a_name_fails(app):
    part = part_path(app, "cart2", "wheel")
    try:
        app.exec('edit.set %s box.transform.Position "" "{0.8, 0.3, 0}"' % part)
        app.fail("edit.set of a part without a name did not fail")
    except Failure as e:
        app.check("@tree ChildOf" in (e.output or ""), "it failed with %s" % e.output)
    app.expect('eval "box.editor.part_at(cart2, \\"wheel\\")[box.transform.Position].x"', "0.5")
