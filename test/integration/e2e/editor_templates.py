"""Templates in the editor over the shell endpoints: the hierarchy shows the parts of instances and
leaves out the members and observers of a template, and the inspector, the asset browser and the
edit_script command open the script that declares a template.

Every case runs in a fresh apps/boxrun process that opens the editor (--edit) on
test/assets/editor/scenes/templated.flecs (named from the repository root), which includes
templated/post.flecs. That script declares the template Post with the prop height and the parts
pole and cap, and Fence, which derives from Post and adds the parts rail_0 to rail_2 in a for loop.
The scene has gate with the instances left and right of Post, and fence, which has Fence as a
component. An error logged in a case fails it (--fail-on-error).
"""
from box_client import parse_value

APP = "apps/boxrun"
ARGS = ["--edit", "--fail-on-error", "test/assets/editor/scenes/templated.flecs"]

POST = "test/assets/editor/scenes/templated/post.flecs"
POST_SCRIPT = "test.assets.editor.scenes.templated.post\\.flecs"
ORDER = 'eval "box.editor.tree_order().map((e) -> { e.path() })"'


def value(out):
    v = parse_value(out)
    return list(v.values())[0] if isinstance(v, dict) and len(v) == 1 else v


def inner(row):
    """The value of the one component of a row of a query."""
    return list(row["fields"][0]["value"].values())[0]


def text_of(path):
    with open(path) as f:
        return f.read()


def order(app):
    return value(app.exec(ORDER))


def wait_order(app, predicate, what):
    return value(app.wait_for(ORDER, lambda out: predicate(value(out)), what=what))


def rows(app):
    """The rows of the hierarchy by the path of their entity: the row entity and whether the
    entity has children."""
    return {inner(r)["e"]: (r["entity"], inner(r)["kids"])
            for r in parse_value(app.exec("query box.editor.TreeRow"))}


def wait_row(app, path):
    app.wait_for("query box.editor.TreeRow", lambda out: any(
        inner(r)["e"] == path for r in parse_value(out)), what="the row of %s" % path)
    return rows(app)[path]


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


def button(app, label):
    """The button of the inspector with a label."""
    out = app.wait_for("query box.toolkit.Button", lambda out: any(
        inner(r)["label"] == label and ".inspector." in r["entity"] for r in parse_value(out)),
        what="the button %s" % label)
    for r in parse_value(out):
        if inner(r)["label"] == label and ".inspector." in r["entity"]:
            return r["entity"]
    return None


def wait_script(app, what):
    """Wait until the script editor shows post.flecs."""
    app.wait_for('eval "box.editor.state.source.path()"',
                 lambda out: value(out) == POST_SCRIPT, what=what)
    app.wait_for('eval "box.editor.state.script_text"',
                 lambda out: value(out) == text_of(POST),
                 what="the code of post.flecs")
    app.check(value(app.exec('eval "box.editor.state.tab_right"')) == "script",
              "the script tab is not shown")


def test_templates_have_no_children_in_the_scene(app):
    post = wait_row(app, "Post")
    fence = wait_row(app, "Fence")
    app.check(not post[1], "the row of Post has children")
    app.check(not fence[1], "the row of Fence has children")
    icon = value(app.exec("get %s.glyph.glyph box.toolkit.Icon.name" % post[0]))
    app.check(icon == "template", "the icon of Post is %s" % icon)

    app.exec("edit.expand Post")
    app.wait_input()
    shown = order(app)
    app.check(shown.index("Post") + 1 == shown.index("Fence"), "expanding Post shows %s" % shown)


def test_engine_shows_members_of_template(app):
    wait_row(app, "Post")
    app.exec("edit.toggle_engine")
    app.wait_for("query box.editor.TreeRow", lambda out: any(
        inner(r)["e"] == "Post" and inner(r)["kids"] for r in parse_value(out)),
        what="the children of Post with the engine shown")
    app.exec("edit.expand Post")
    shown = wait_order(app, lambda o: "Post.height" in o, "the member height of Post")
    app.check(shown.index("Post.height") == shown.index("Post") + 1,
              "the member is not under Post: %s" % shown)


def test_search_leaves_out_members(app):
    wait_row(app, "Post")
    app.exec("edit.filter height")
    app.wait_for("query box.editor.TreeRow", lambda out: not any(
        inner(r)["e"] == "Post" for r in parse_value(out)), what="the rows of the search")
    app.check("Post.height" not in rows(app), "the search shows the member height")
    app.exec("edit.toggle_engine")
    wait_row(app, "Post.height")


def test_instance_expands_to_parts(app):
    app.exec("edit.expand gate")
    wait_order(app, lambda o: "gate.left" in o, "the instances of gate")
    app.exec("edit.expand gate.left")
    shown = wait_order(app, lambda o: "gate.left.cap" in o, "the parts of gate.left")
    at = shown.index("gate.left")
    app.check(shown[at + 1:at + 4] == ["gate.left.pole", "gate.left.cap", "gate.right"],
              "the parts of gate.left show as %s" % shown)
    icon = value(app.exec("get %s.glyph.glyph box.toolkit.Icon.name" % rows(app)["gate.left"][0]))
    app.check(icon == "instance", "the icon of gate.left is %s" % icon)


def test_template_component_expands_to_parts(app):
    app.exec("edit.expand fence")
    shown = wait_order(app, lambda o: "fence.rail_2" in o, "the parts of fence")
    at = shown.index("fence")
    app.check(shown[at + 1:at + 6] == ["fence.pole", "fence.cap", "fence.rail_0", "fence.rail_1",
                                       "fence.rail_2"], "the parts of fence show as %s" % shown)


def test_part_opens_script_of_template(app):
    app.exec("edit.select gate.left.pole")
    click(app, button(app, "Part of Post"))
    wait_script(app, "the script of Post from its part")


def test_instance_opens_script_of_template(app):
    app.exec("edit.select gate.left")
    click(app, button(app, "Post"))
    wait_script(app, "the script of Post from its instance")


def test_edit_script_of_template(app):
    app.exec("edit.edit_script Post")
    wait_script(app, "the script of Post")
    app.exec("edit.edit_script Fence")
    wait_script(app, "the script of Fence")


def test_template_asset_opens_script(app):
    app.exec("edit.browse_kind template")
    out = app.wait_for("query box.editor.AssetTile", lambda out: any(
        inner(r)["asset"]["path"] == "Post" for r in parse_value(out)),
        what="the tile of Post")
    tile = [r["entity"] for r in parse_value(out) if inner(r)["asset"]["path"] == "Post"][0]
    click(app, tile, "right")
    menu = app.wait_for("query box.editor.MenuRow", lambda out: any(
        inner(r)["item"]["label"] == "Open Script" for r in parse_value(out)),
        what="the menu of Post")
    click(app, [r["entity"] for r in parse_value(menu)
                if inner(r)["item"]["label"] == "Open Script"][0])
    wait_script(app, "the script of Post from the asset browser")


def test_paste_instance_of_template(app):
    app.exec("edit.select gate.left")
    app.exec("edit.copy")
    app.exec("edit.paste")
    children = parse_value(app.exec("ls gate")) or []
    app.check("gate.left_2" in children, "the paste made no gate.left_2: %s" % children)
    pasted = value(app.exec("script_source gate.left_2"))
    app.check(pasted == "Post left_2(height: 3)", "the statement of gate.left_2 is %r" % pasted)
    app.check(value(app.exec('eval "box.editor.state.active.path()"')) == "gate.left_2",
              "the paste did not select gate.left_2")
