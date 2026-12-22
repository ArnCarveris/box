import json

from box_client import parse_value

APP = "apps/boxrun"
ARGS = ["--fail-on-error", "test/assets/ui/toolkit/standalone.flecs"]

ROOT = "hud.root"


def exists(app, path):
    return app.exec('eval "%s.lookup(\\"%s\\") != 0"' % (ROOT, path)) == "true"


def test_widgets_without_editor(app):
    app.wait_for("query box.ui.FocusScope", lambda out: ROOT in out, what="the widgets")
    app.wait_for('eval "%s.lookup(\\"right.scroll_area\\") != 0"' % ROOT, "true",
                 what="the scroll area")
    app.wait_input()
    app.check(app.exec('eval "box.lookup(\\"editor\\") != 0"') == "false", "the editor is loaded")
    for path in ("left.label", "left.buttons.button", "left.field", "left.number_field",
                 "left.choice", "left.color_field", "left.foldout", "splitter",
                 "right.picker.sv_plane", "right.picker.hue_bar"):
        app.check(exists(app, path), "there is no %s" % path)


FIELD = ROOT + ".left.alpha_field"


def value(out):
    v = parse_value(out)
    return next(iter(v.values())) if isinstance(v, dict) and len(v) == 1 else v


def state(app, member):
    return value(app.exec('eval "%s[box.toolkit.ColorField.mut].%s"' % (FIELD, member)))


def shown(app, channel):
    return value(app.exec("get %s.picker.channels.%s box.toolkit.NumberField.value" %
                          (FIELD, channel)))


def click(app, entity):
    p = value(app.exec("get %s box.transform.WorldTransform.position" % entity))
    s = value(app.exec('eval "box.picking.project(hud_view, {%g, %g, 0})"' % (p["x"], p["y"])))
    app.exec("mouse_click left [%d, %d]" % (round(s["x"]), round(s["y"])))
    app.wait_input()


def retype(app, field, text):
    click(app, field)
    focus = "box.ui.FocusStatus[box.ui.FocusStatus].focused"
    app.wait_for("eval " + json.dumps('%s != 0 ? %s.path() : ""' % (focus, focus)),
                 lambda out: value(out).startswith(field), what="the focused %s" % field)
    app.exec("key_press End")
    for _ in range(12):
        app.exec("key_press Backspace")
    app.exec("key_type %s" % json.dumps(text))
    app.exec("key_press Enter")
    app.wait_input()


def open_picker(app):
    app.wait_for('eval "%s.lookup(\\"right.scroll_area\\") != 0"' % ROOT, "true",
                 what="the widgets")
    app.wait_input()
    click(app, FIELD)
    app.wait_for('eval "%s.lookup(\\"picker.channels.c2\\") != 0"' % FIELD, "true",
                 what="the open color picker")
    app.wait_input()


def switch(app, space):
    click(app, "%s.picker.modes.spaces.%s" % (FIELD, space.lower()))
    app.wait_for('eval "%s[box.toolkit.ColorField.mut].space"' % FIELD,
                 lambda out: value(out) == space, what="the %s channels" % space)
    app.wait_input()


def test_color_channels_keep_their_values(app):
    open_picker(app)
    app.check(state(app, "space") == "HSL", "the picker does not start in HSL")
    retype(app, FIELD + ".picker.channels.c2", "37.5")
    app.wait_for("get %s.picker.channels.c2 box.toolkit.NumberField.value" % FIELD,
                 lambda out: value(out) == "37.5", what="the typed lightness")
    retype(app, FIELD + ".picker.channels.c1", "12.3")
    app.wait_for("get %s.picker.channels.c1 box.toolkit.NumberField.value" % FIELD,
                 lambda out: value(out) == "12.3", what="the typed saturation")
    hsl = (shown(app, "c0"), shown(app, "c1"), shown(app, "c2"))
    switch(app, "HSB")
    hue = shown(app, "c0")
    retype(app, FIELD + ".picker.channels.c1", "0")
    retype(app, FIELD + ".picker.channels.c1", "55.5")
    app.wait_for("get %s.picker.channels.c1 box.toolkit.NumberField.value" % FIELD,
                 lambda out: value(out) == "55.5", what="the typed HSB saturation")
    app.check(shown(app, "c0") == hue, "the hue changed with the saturation")
    switch(app, "RGB")
    switch(app, "HSB")
    app.check(shown(app, "c0") == hue and shown(app, "c1") == "55.5",
              "the HSB channels drifted over RGB")
    hsb = (shown(app, "c0"), shown(app, "c1"), shown(app, "c2"))
    switch(app, "HSL")
    switch(app, "HSB")
    app.check((shown(app, "c0"), shown(app, "c1"), shown(app, "c2")) == hsb,
              "the HSB channels drifted over HSL")
    app.check(hsl[0] == hue, "the hue of HSB is not that of HSL")


def test_color_rgb_and_alpha(app):
    open_picker(app)
    switch(app, "RGB")
    retype(app, FIELD + ".picker.channels.c1", "77")
    app.wait_for('eval "%s[box.toolkit.ColorField.mut].current.g"' % FIELD,
                 lambda out: value(out) == 77, what="the typed green")
    retype(app, FIELD + ".picker.channels.a", "64")
    app.wait_for('eval "%s[box.toolkit.ColorField.mut].current.a"' % FIELD,
                 lambda out: value(out) == 64, what="the typed alpha")
    switch(app, "HSB")
    app.check(shown(app, "a") == "25.1", "the alpha in percent is %s" % shown(app, "a"))


def test_color_hex(app):
    open_picker(app)
    hex_field = FIELD + ".picker.values.hex_field"
    retype(app, hex_field, "#336699")
    app.wait_for('eval "%s[box.toolkit.ColorField.mut].current"' % FIELD,
                 lambda out: value(out) == {"r": 51, "g": 102, "b": 153, "a": 128},
                 what="the typed color with its alpha kept")
    retype(app, hex_field, "#33669940")
    app.wait_for('eval "%s[box.toolkit.ColorField.mut].current.a"' % FIELD,
                 lambda out: value(out) == 64, what="the typed alpha")
    retype(app, hex_field, "#zz")
    app.check(state(app, "current") == {"r": 51, "g": 102, "b": 153, "a": 64},
              "an invalid color changed the color")
