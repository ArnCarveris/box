"""Authoring particle effects in the editor over the shell endpoints: Create > Particles makes an
emitter that plays in the viewport while the game clock is paused, the inspector edits its
members, the curve and gradient editors add, move and remove keys with the mouse, each as one
undo step that the scene script keeps, a saved scene loads with the same keys, and Stop puts back
what the game changed.

Every case runs in a fresh apps/boxrun process that opens the editor (--edit) on
test/assets/scenes/editor_particles.flecs (named from the repository root), which declares its
own 1280x720 window Surface, the ground and a chimney with an Emitter, a size curve and a color
gradient. Cases that save open a copy of it in a folder of their own that they make under
test/integration/out and remove again.
"""
import json
import os
import shutil
import tempfile

from box_client import Failure, parse_value

APP = "apps/boxrun"
SCENE = "test/assets/scenes/editor_particles.flecs"
ARGS = ["--edit", SCENE]

REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(
    __file__)))))

UNDO = 'eval "box.editor.state.undo.count()"'
CODE = 'eval "box.editor.script_code(box.editor.state.scene)"'
CURVES = "box.particle.Curves"
EMITTER = "box.particle.Emitter"
PREVIEW = 'eval "box.particle.Preview[box.particle.Preview].enabled"'
PAUSED = 'eval "box.types.GameClock[box.types.GameClock].paused"'
LIVE = 'eval "box.particle.Stats[box.particle.Stats].particles"'
PAD = 7


def value(out):
    v = parse_value(out)
    return next(iter(v.values())) if isinstance(v, dict) and len(v) == 1 else v


def code(app):
    return value(app.exec(CODE))


def run(app, cmd):
    out = app.exec(cmd)
    app.wait_input()
    return out


def steps(app):
    return value(app.exec(UNDO))


def keys(app, member, function="box.curve.keys"):
    expr = '%s(chimney, %s, "%s", "keys")' % (function, CURVES, member)
    return value(app.exec("eval " + json.dumps(expr))) or []


def gradient_keys(app, member):
    return keys(app, member, "box.particle.gradient_keys")


def editor_of(app, template, member):
    """The curve or gradient editor of a member of the Curves of the chimney in the inspector."""
    def find(out):
        for r in parse_value(out) or []:
            v = r["fields"][0]["value"]["box.editor.%s" % template]
            if v["e"] == "chimney" and v["member"] == member:
                return r["entity"]
        return None

    run(app, "edit.select chimney")
    return find(app.wait_for("query box.editor.%s" % template, find,
                             what="the %s of %s" % (template, member)))


def screen(app, entity, x, y):
    """Where a point of an element, from its center and up, is in the window."""
    p = value(app.exec("get %s box.transform.WorldTransform.position" % entity))
    s = value(app.exec('eval "box.picking.project(box.editor.ui.view, {%g, %g, 0})"' %
                       (p["x"] + x, p["y"] + y)))
    return round(s["x"]), round(s["y"])


def reveal(app, entity):
    """Scroll the inspector until an element of it is in view, and return its size."""
    size = value(app.exec("get %s box.layout.Bounds" % entity))
    for _ in range(30):
        x, y = screen(app, entity, 0, 0)
        top, bottom = y - size["height"] / 2, y + size["height"] / 2
        if top > 110 and bottom < 650:
            break
        app.exec("mouse_move [%d, 400]" % x)
        app.exec("mouse_scroll 0 %d" % (-1 if bottom >= 650 else 1))
        app.wait_input()
    return value(app.exec("get %s box.layout.Bounds" % entity))


def curve_point(t, v, rng, size):
    """Where a key is drawn in a curve editor of a size over a range, from its center and up."""
    lo, hi, span = rng
    return ((t / span - 0.5) * (size["width"] - PAD * 2),
            ((v - lo) / (hi - lo) - 0.5) * (size["height"] - PAD * 2))


def curve_range(values, fallback):
    lo, hi = min(fallback, 0, *values), max(fallback, 1, *values)
    pad = (hi - lo) * 0.08
    return lo - pad, hi + pad, 1


def fails(app, cmd, message):
    try:
        out = app.exec(cmd)
    except Failure as e:
        app.check(message in (e.output or ""), "%s failed without saying '%s': %s" %
                  (cmd, message, e.output))
        return
    app.fail("%s did not fail, it returned %s" % (cmd, out), cmd, out)


def near(a, b, tolerance=0.04):
    return abs(a - b) <= tolerance


def project(app):
    out = os.path.join(REPO, "test", "integration", "out")
    os.makedirs(out, exist_ok=True)
    folder = os.path.relpath(tempfile.mkdtemp(prefix="editor_particles_", dir=out), REPO)
    shutil.copy(os.path.join(REPO, SCENE), os.path.join(REPO, folder, "scene.flecs"))
    open_scene(app, folder + "/scene.flecs")
    return folder


def open_scene(app, path):
    app.exec("edit.open_scene %s" % path)
    app.wait_for('eval "box.editor.state.scene_file"', json.dumps(path), what="the open %s" % path)
    app.wait_for('eval "box.editor.state.scene != 0"', "true", what="the loaded scene")


def test_create_particles_plays_while_paused(app):
    before = steps(app)
    run(app, "edit.create_kind particles")
    app.wait_for(UNDO, str(before + 1), what="one undo step for Create Particles")
    path = value(app.exec('eval "box.editor.state.active.path()"'))
    app.check(path.startswith("particles"), "the new entity is %s" % path)
    app.wait_for("get %s %s.rate" % (path, EMITTER), "6", what="the rate of the new emitter")
    for c in ["box.particle.Forces", CURVES, "box.particle.Appearance"]:
        app.check(app.exec("get %s %s" % (path, c)) not in ("", "null"),
                  "the new emitter has no %s" % c)
    source = value(app.exec("script_source %s" % path))
    app.check(any(line.lstrip().startswith("Emitter: {") for line in source.splitlines()),
              "the new particle entity has no Emitter: %s" % source)
    app.wait_for(PAUSED, "true", what="the paused game clock")
    app.wait_for(PREVIEW, "true", what="the particle preview")
    app.wait_for(LIVE, lambda out: int(out) > 0, what="live particles while the game is paused")


def test_particle_sections_have_icon_and_editors(app):
    icon = value(app.exec('eval "box.editor.component_icon(\\"%s\\")"' % EMITTER))
    app.check(icon == "particles", "the icon of the Emitter section is %s" % icon)
    rows = value(app.exec('eval "box.editor.prop_rows(%s)"' % EMITTER))
    lifetime = [r for r in rows if r["path"] == "lifetime"]
    app.check(len(lifetime) == 1 and lifetime[0]["kind"] == "parts" and
              lifetime[0]["parts"] == ["min", "max"], "the lifetime row is %s" % lifetime)
    rows = value(app.exec('eval "box.editor.prop_rows(%s)"' % CURVES))
    kinds = {r["path"]: r["kind"] for r in rows}
    app.check(kinds.get("size") == "curve" and kinds.get("color") == "gradient",
              "the rows of Curves are %s" % kinds)
    editor_of(app, "CurveGraph", "size")
    editor_of(app, "GradientBar", "color")


def test_edit_emitter_fields(app):
    run(app, "edit.select chimney")
    before = steps(app)
    run(app, 'edit.set chimney %s "rate" "25"' % EMITTER)
    run(app, 'edit.set chimney %s "lifetime.max" "3"' % EMITTER)
    run(app, 'edit.set chimney %s "shape" "EmitterSphere"' % EMITTER)
    run(app, "edit.add_named chimney box.particle.Forces")
    app.wait_for(UNDO, str(before + 4), what="one undo step for each edit")
    app.wait_for("get chimney %s.rate" % EMITTER, "25", what="the new rate")
    app.wait_for("get chimney %s.lifetime.max" % EMITTER, "3", what="the new lifetime")
    app.wait_for("get chimney %s.shape" % EMITTER, '"EmitterSphere"', what="the new shape")
    text = code(app)
    for part in ["rate: 25", "EmitterSphere", "Forces"]:
        app.check(part in text, "the scene does not write %s: %s" % (part, text))
    run(app, "edit.undo")
    app.wait_for('eval "chimney.has(box.particle.Forces)"', "false", what="the undone Forces")


def test_curve_keys_with_mouse_and_undo(app):
    graph = editor_of(app, "CurveGraph", "size")
    size = reveal(app, graph)
    rng = curve_range([1, 2], 1)
    before = steps(app)

    x, y = screen(app, graph, *curve_point(0.5, 0.5, rng, size))
    app.exec("mouse_click left [%d, %d]" % (x, y))
    app.exec("mouse_click left [%d, %d]" % (x, y))
    app.wait_input()
    app.wait_for(UNDO, str(before + 1), what="one undo step for the added key")
    k = keys(app, "size")
    app.check(len(k) == 3 and near(k[1]["time"], 0.5) and near(k[1]["value"], 0.5),
              "the keys after a double click are %s" % k)

    x2, y2 = screen(app, graph, *curve_point(0.25, 1.5, rng, size))
    app.exec("mouse_drag left [%d, %d] [%d, %d] 10" % (x, y, x2, y2))
    app.wait_input()
    app.wait_for(UNDO, str(before + 2), what="one undo step for the dragged key")
    k = keys(app, "size")
    app.check(len(k) == 3 and near(k[1]["time"], 0.25) and near(k[1]["value"], 1.5),
              "the keys after a drag are %s" % k)
    app.check(value(app.exec('eval "box.editor.state.curve_index"')) == 1,
              "the dragged key is not the key of the inspector")

    app.exec("mouse_click right [%d, %d]" % (x2, y2))
    app.wait_input()
    app.wait_for(UNDO, str(before + 3), what="one undo step for the removed key")
    app.check(len(keys(app, "size")) == 2, "the keys after a right click are %s" %
              keys(app, "size"))

    run(app, "edit.undo")
    app.wait_for("eval " + json.dumps('box.curve.keys(chimney, %s, "size", "keys").count()' %
                                      CURVES), "3", what="the undone removal")
    k = keys(app, "size")
    app.check(near(k[1]["time"], 0.25) and near(k[1]["value"], 1.5), "the keys are %s" % k)
    run(app, "edit.undo")
    app.wait_for("eval " + json.dumps('box.curve.keys(chimney, %s, "size", "keys")[1].time' %
                                      CURVES), lambda out: near(float(out), 0.5),
                 what="the undone drag")
    run(app, "edit.undo")
    app.wait_for("eval " + json.dumps('box.curve.keys(chimney, %s, "size", "keys").count()' %
                                      CURVES), "2", what="the undone key")


def test_gradient_keys_with_mouse(app):
    bar = editor_of(app, "GradientBar", "color")
    size = reveal(app, bar)
    before = steps(app)
    top = size["height"] / 2 - 9

    x, y = screen(app, bar, *curve_point(0.5, 0, (0, 1, 1), size))
    app.exec("mouse_click left [%d, %d]" % (x, y))
    app.exec("mouse_click left [%d, %d]" % (x, y))
    app.wait_input()
    app.wait_for(UNDO, str(before + 1), what="one undo step for the added color")
    k = gradient_keys(app, "color")
    app.check(len(k) == 3 and near(k[1]["time"], 0.5), "the colors are %s" % k)

    x1, y1 = screen(app, bar, curve_point(0.5, 0, (0, 1, 1), size)[0], -top)
    x2, _ = screen(app, bar, curve_point(0.75, 0, (0, 1, 1), size)[0], -top)
    app.exec("mouse_drag left [%d, %d] [%d, %d] 10" % (x1, y1, x2, y1))
    app.wait_input()
    app.wait_for(UNDO, str(before + 2), what="one undo step for the dragged color")
    k = gradient_keys(app, "color")
    app.check(near(k[1]["time"], 0.75), "the colors after a drag are %s" % k)

    app.exec("mouse_click right [%d, %d]" % (x2, y1))
    app.wait_input()
    app.wait_for(UNDO, str(before + 3), what="one undo step for the removed color")
    app.check(len(gradient_keys(app, "color")) == 2, "the colors are %s" %
              gradient_keys(app, "color"))


def test_key_commands_and_presets(app):
    run(app, "edit.select chimney")
    before = steps(app)
    run(app, 'edit.curve_add chimney %s "opacity" keys 0.5 0.25' % CURVES)
    run(app, 'edit.curve_move chimney %s "opacity" keys 0 0.4 0.75' % CURVES)
    run(app, 'edit.curve_preset chimney %s "spin" "Fade In and Out"' % CURVES)
    run(app, 'edit.gradient_move chimney %s "color" keys 1 0.6' % CURVES)
    run(app, 'edit.curve_remove chimney %s "size" keys 0' % CURVES)
    app.wait_for(UNDO, str(before + 5), what="one undo step for each command")
    k = keys(app, "opacity")
    app.check(len(k) == 1 and near(k[0]["time"], 0.4) and near(k[0]["value"], 0.75),
              "the opacity keys are %s" % k)
    app.check([round(x["value"], 3) for x in keys(app, "spin")] == [0, 1, 1, 0],
              "the spin keys are %s" % keys(app, "spin"))
    app.check(near(gradient_keys(app, "color")[1]["time"], 0.6), "the colors are %s" %
              gradient_keys(app, "color"))
    fails(app, 'edit.curve_add chimney %s "rate" keys 0.5 1' % EMITTER, "has no keys")
    fails(app, 'edit.curve_preset chimney %s "size" "Wobble"' % CURVES, "Unknown preset")


def test_curves_save_and_load(app):
    folder = project(app)
    try:
        run(app, "edit.select chimney")
        run(app, 'edit.curve_add chimney %s "size" keys 0.5 3' % CURVES)
        run(app, 'edit.curve_preset chimney %s "opacity" "Fade In and Out"' % CURVES)
        run(app, 'edit.gradient_add chimney %s "color" keys 0.25' % CURVES)
        run(app, 'edit.set chimney %s "rate" "12"' % EMITTER)
        app.check(len(gradient_keys(app, "color")) == 3, "the colors after editing the size "
                  "are %s" % gradient_keys(app, "color"))
        before = app.exec("get chimney %s" % CURVES)
        run(app, "edit.save")
        with open(os.path.join(REPO, folder, "scene.flecs")) as f:
            saved = f.read()
        app.check("{0.5, 3}" in saved or "value: 3" in saved,
                  "the saved scene has no added key: %s" % saved)
        for line in saved.split("\n"):
            app.check(len(line) <= 100, "a saved line is longer than 100 columns: %s" % line)
        for default in ["in: 0", "out: 0", "max_keys", "kind: CurveLinear", "null"]:
            app.check(default not in saved, "the saved scene writes %s: %s" % (default, saved))

        run(app, "edit.select window")
        open_scene(app, folder + "/scene.flecs")
        app.wait_for("get chimney %s" % CURVES, before, what="the Curves of the loaded scene")
        app.wait_for("get chimney %s.rate" % EMITTER, "12", what="the rate of the loaded scene")
    finally:
        shutil.rmtree(os.path.join(REPO, folder), ignore_errors=True)


def test_play_and_stop_restore_emitter(app):
    app.wait_for(PREVIEW, "true", what="the particle preview")
    run(app, "edit.play")
    app.wait_for(PAUSED, "false", what="the running game clock")
    app.wait_for(PREVIEW, "false", what="no particle preview while the game plays")
    app.wait_for(LIVE, lambda out: int(out) > 0, what="live particles while the game plays")
    app.exec("set chimney %s {max: 64, rate: 99, lifetime: {1, 2}}" % EMITTER)
    app.wait_for("get chimney %s.rate" % EMITTER, "99", what="the rate the game set")
    run(app, "edit.stop")
    app.wait_for("get chimney %s.rate" % EMITTER, "10", what="the rate after Stop")
    app.wait_for(PAUSED, "true", what="the paused game clock after Stop")
    app.wait_for(PREVIEW, "true", what="the particle preview after Stop")
