"""The asset browser of the editor over the shell endpoints: only the rows in view of its grid or
list are made, a scroll shows the rows at the new offset and drops those scrolled past, and a row
that stays in view keeps its tiles and their pictures, which load once. Its scroll bar shows only
while the pointer is over the strip along the right edge or drags the thumb.

Every case runs in a fresh apps/boxrun process that opens the editor (--edit) on
test/assets/editor/scenes/scripted.flecs (named from the repository root) and browses
test/assets/editor/images, which holds the 60 images icon_00.svg to icon_59.svg.
"""
import math

from box_client import parse_value

APP = "apps/boxrun"
ARGS = ["--edit", "test/assets/editor/scenes/scripted.flecs"]

ROOT = "test/assets/editor"
IMAGES = ROOT + "/images"
COUNT = 60
THUMB = 96
PAD = 4
CAPTION = 16
GAP = 4
ROW_PITCH = 23
STEP = 44


def value(out):
    v = parse_value(out)
    return list(v.values())[0] if isinstance(v, dict) and len(v) == 1 else v


def inner(row):
    """The value of the one component of a row of a query."""
    return list(row["fields"][0]["value"].values())[0]


def center(app, entity):
    p = parse_value(app.exec("get %s box.transform.WorldTransform.position" % entity))
    point = parse_value(app.exec('eval "box.picking.project(box.editor.ui.view, {%g, %g, 0})"' %
                                 (p["x"], p["y"])))
    point = point.get("ScreenPoint", point)
    return int(point["x"]), int(point["y"])


def open_images(app, as_list=False):
    app.exec("edit.asset_root %s" % ROOT)
    app.exec("edit.browse %s" % IMAGES)
    app.exec("edit.asset_view %s" % ("true" if as_list else "false"))
    app.wait_input()
    app.wait_for("query box.editor.AssetTile", lambda out: any(
        inner(r)["asset"]["path"] == IMAGES + "/icon_00.svg" for r in parse_value(out)),
        what="the tile of icon_00.svg")
    return wait_tiles(app, "the tiles of the first rows")


def grid(app):
    return parse_value(app.exec("query box.editor.AssetGrid"))[0]


def area(app):
    """The scroll area of the grid."""
    return grid(app)["entity"].rsplit(".", 1)[0]


def tiles(app):
    """The tiles of the browser by the number of their image."""
    return {int(inner(r)["asset"]["name"][5:7]): r["entity"]
            for r in parse_value(app.exec("query box.editor.AssetTile"))}


def content(app):
    return value(app.exec("get %s box.layout.Content" % area(app)))


def geometry(app):
    """The columns of the browser, the width of the picture of a tile and the rows' pitch."""
    if inner(grid(app))["row"]:
        return 1, 0, ROW_PITCH
    width = value(app.exec("get %s box.layout.Bounds.width" % area(app))) - 16
    columns = max(int((width + GAP) // (THUMB + PAD * 2 + GAP)), 1)
    size = max(math.floor((width - (columns - 1) * GAP) / columns) - PAD * 2, 24)
    return columns, size, size + CAPTION + PAD * 2 + 2 + GAP


def in_view(app):
    """The numbers of the images in the rows that the offset of the browser shows."""
    columns, _, pitch = geometry(app)
    rows = math.ceil(COUNT / columns)
    height = value(app.exec("get %s box.layout.Bounds.height" % area(app)))
    first = min(int(content(app)["y"] // pitch), rows - 1)
    shown = min(math.ceil(height / pitch) + 1, rows - first)
    return list(range(first * columns, min((first + shown) * columns, COUNT)))


def wait_tiles(app, what):
    """Wait until the tiles of the browser are those of the rows in view, return their numbers."""
    app.wait_for("query box.editor.AssetTile",
                 lambda out: sorted(int(inner(r)["asset"]["name"][5:7])
                                    for r in parse_value(out)) == in_view(app), what=what)
    return sorted(tiles(app))


def scroll(app, notches):
    """Turn the wheel over the browser, down for a negative number of notches."""
    x, y = center(app, area(app))
    app.exec("mouse_move [%d, %d]" % (x, y))
    app.exec("mouse_scroll 0 %g" % notches)
    app.wait_input()


def picture(entity):
    return entity + ".tile_picture.checker.picture.texture"


def status(app, entity):
    return value(app.exec("get %s box.texture.Status" % picture(entity)))


def test_grid_makes_rows_in_view(app):
    shown = open_images(app)
    app.check(shown[0] == 0, "the first tile is image %d" % shown[0])
    app.check(len(shown) < COUNT, "every row of the grid is made, not only those in view")
    app.check(content(app)["y"] == 0, "the grid does not start at the top")


def right_edge(app, entity):
    x = parse_value(app.exec("get %s box.transform.WorldTransform.position" % entity))["x"]
    return x + value(app.exec("get %s box.layout.Bounds.width" % entity)) / 2


def check_fits(app):
    """Check that the browser and its tiles end within the part of the panel left of the dock on
    the right of the workspace."""
    main = area(app).rsplit(".", 1)[0]
    end = right_edge(app, main)
    app.check(right_edge(app, area(app)) <= end + 0.5,
              "the browser ends at %g, past its panel at %g" % (right_edge(app, area(app)), end))
    for n, entity in tiles(app).items():
        app.check(right_edge(app, entity) <= end + 0.5,
                  "the tile of image %d ends at %g, past its panel at %g" %
                  (n, right_edge(app, entity), end))


def test_grid_fits_panel(app):
    open_images(app)
    check_fits(app)
    width = value(app.exec("get %s box.layout.Bounds.width" % area(app)))
    columns = lambda: len([n for n in tiles(app) if n < COUNT and
                           tiles(app)[n].rsplit(".", 2)[1] == "line_0"])
    before = columns()
    app.check(before == geometry(app)[0],
              "the first row has %d tiles in a browser %g wide" % (before, width))
    app.exec("edit.resize right -200")
    app.wait_for("get %s box.layout.Bounds.width" % area(app),
                 lambda out: float(value(out)) < width - 150, what="a narrower browser")
    wait_tiles(app, "the tiles of the narrower browser")
    check_fits(app)
    app.check(columns() < before, "the narrower browser shows as many columns: %d" % columns())
    app.exec("edit.resize right 300")
    app.wait_for("get %s box.layout.Bounds.width" % area(app),
                 lambda out: float(value(out)) > width + 50, what="a wider browser")
    wait_tiles(app, "the tiles of the wider browser")
    check_fits(app)
    app.check(columns() > before, "the wider browser shows as many columns: %d" % columns())


def box_of(app, entity):
    """The left, top, right and bottom edges of an entity, y up."""
    p = parse_value(app.exec("get %s box.transform.WorldTransform.position" % entity))
    b = value(app.exec("get %s box.layout.Bounds" % entity))
    return (p["x"] - b["width"] / 2, p["y"] + b["height"] / 2,
            p["x"] + b["width"] / 2, p["y"] - b["height"] / 2)


def test_tiles_fill_rows(app):
    open_images(app)
    columns, size, pitch = geometry(app)
    shown = tiles(app)
    line = sorted(n for n in shown if shown[n].rsplit(".", 2)[1] == "line_0")
    app.check(columns > 1 and len(line) == columns,
              "the first row has %d tiles, not %d" % (len(line), columns))
    app.check(THUMB <= size <= THUMB + 32, "the pictures are %g wide" % size)

    boxes = [box_of(app, shown[n]) for n in line]
    for n, b in zip(line, boxes):
        pic = box_of(app, shown[n] + ".tile_picture")
        width = pic[2] - pic[0]
        app.check(abs(width - size) < 0.5 and abs(pic[1] - pic[3] - size) < 0.5,
                  "the picture of image %d is %g by %g, not %g" % (n, width, pic[1] - pic[3], size))
        app.check(width >= (b[2] - b[0]) * 0.9,
                  "the picture of image %d fills %g of its tile %g wide" % (n, width, b[2] - b[0]))
        caption = box_of(app, shown[n] + ".caption")
        app.check(0 <= pic[3] - caption[1] <= 3,
                  "the caption of image %d is %g below its picture" % (n, pic[3] - caption[1]))
        app.check(caption[3] >= b[3] - 0.5, "the caption of image %d leaves its tile" % n)

    for a, b in zip(boxes, boxes[1:]):
        app.check(abs(b[0] - a[2] - GAP) < 0.5, "the tiles are %g apart" % (b[0] - a[2]))

    g = box_of(app, grid(app)["entity"])
    app.check(abs(boxes[0][0] - g[0] - 8) < 0.5, "the first tile starts %g into the grid" %
              (boxes[0][0] - g[0]))
    app.check(0 <= g[2] - 8 - boxes[-1][2] < columns,
              "the row ends %g before the end of the grid" % (g[2] - 8 - boxes[-1][2]))
    check_rows_in_order(app, pitch)


def test_list_fits_panel(app):
    open_images(app, as_list=True)
    check_fits(app)


def past_row(app):
    """The notches down that scroll the first row out of view."""
    return -math.ceil(geometry(app)[2] / STEP)


def test_scroll_shows_rows_at_offset(app):
    open_images(app)
    scroll(app, past_row(app))
    app.wait_for("get %s box.layout.Content.y" % area(app), lambda out: float(value(out)) > 0,
                 what="an offset after the scroll")
    shown = wait_tiles(app, "the tiles of the rows at the offset")
    app.check(shown[0] > 0, "the grid shows the first row after a scroll down")


def test_wheel_events_of_a_frame_add_up(app):
    open_images(app)
    hierarchy = parse_value(app.exec("query box.editor.HierarchyPanel"))[0]["entity"]
    step = value(app.exec("get %s.list box.toolkit.ScrollArea.step" % hierarchy))
    app.check(value(app.exec("get %s box.toolkit.ScrollArea.step" % area(app))) == step,
              "a notch scrolls the browser another distance than the hierarchy")
    x, y = center(app, area(app))
    app.exec("mouse_move [%d, %d]" % (x, y))
    app.wait_input()
    app.exec("; ".join(["mouse_scroll 0 -1"] * 3))
    app.wait_input()
    most = content(app)["max_y"]
    app.check(most > 3 * step, "the browser scrolls only %g" % most)
    app.wait_for("get %s box.layout.Content.y" % area(app),
                 lambda out: float(value(out)) == 3 * step,
                 what="three notches of a frame scrolled %g" % (3 * step))
    app.exec("; ".join(["mouse_scroll 0 1"] * 2))
    app.wait_input()
    app.wait_for("get %s box.layout.Content.y" % area(app),
                 lambda out: float(value(out)) == step,
                 what="two notches back of a frame scrolled to %g" % step)


def viewport_corner(app):
    r = value(app.exec('eval "box.editor.state.rects[0]"'))
    return int(r["x"] + r["w"] * 0.1), int(r["y"] + r["h"] * 0.1)


def test_choose_and_drag_tile_after_scroll(app):
    open_images(app)
    scroll(app, past_row(app))
    app.wait_for("get %s box.layout.Content.y" % area(app), lambda out: float(value(out)) > 0,
                 what="an offset after the scroll")
    shown = wait_tiles(app, "the tiles of the rows at the offset")
    view = box_of(app, area(app))
    seen = [n for n in shown if view[3] < sum(box_of(app, tiles(app)[n])[1::2]) / 2 < view[1]]
    app.check(seen and seen[0] > 0, "no row after the first is in view: %s" % shown)
    n = seen[len(seen) // 2]
    path = IMAGES + "/icon_%02d.svg" % n
    app.exec("mouse_click left [%d, %d]" % center(app, tiles(app)[n]))
    app.wait_input()
    app.wait_for('eval "box.editor.state.asset"', lambda out: value(out) == path,
                 what="the image of the tile clicked after the scroll")
    footer = area(app).rsplit(".", 1)[0] + ".footer"
    app.check(value(app.exec("get %s.count box.text.Text.value" % footer)) == "%d items" % COUNT,
              "the footer does not count %d items" % COUNT)
    app.check(value(app.exec("get %s.chosen box.text.Text.value" % footer)) == "·  " + path,
              "the footer does not show %s" % path)
    app.check(sorted(tiles(app)) == shown, "the click changed the tiles in view")

    start = center(app, tiles(app)[n])
    app.exec("mouse_drag left [%d, %d] [%d, %d] 10" % (start + viewport_corner(app)))
    app.wait_input()
    app.wait_for('eval "box.editor.state.status"',
                 lambda out: value(out) == "Drop icon_%02d.svg on a shape" % n,
                 what="the drop of the image dragged after the scroll")
    app.check(value(app.exec('eval "box.editor.state.drag_asset"')) == "", "the drag did not end")


def test_row_in_view_keeps_tiles_and_pictures(app):
    open_images(app)
    before = tiles(app)
    for n, entity in before.items():
        app.wait_for("get %s box.texture.Status.state" % picture(entity),
                     lambda out: value(out) == "LoadReady", what="the picture of image %d" % n)
        app.exec("set %s box.editor.AssetTile.mut {dragged: 3}" % entity)

    revisions = {n: status(app, e)["revision"] for n, e in before.items()}
    scroll(app, past_row(app))
    app.wait_for("get %s box.layout.Content.y" % area(app), lambda out: float(value(out)) > 0,
                 what="an offset after the scroll")
    shown = wait_tiles(app, "the tiles of the rows at the offset")
    after = tiles(app)
    kept = [n for n in shown if n in before]
    app.check(kept, "no row stayed in view: %s, then %s" % (sorted(before), shown))
    app.check(any(n not in shown for n in before), "no row left the view: %s" % shown)
    for n in kept:
        app.check(after[n] == before[n], "image %d moved from %s to %s" % (n, before[n], after[n]))
        mut = value(app.exec("get %s box.editor.AssetTile.mut" % after[n]))
        app.check(mut["dragged"] == 3, "the tile of image %d was made again" % n)
        s = status(app, after[n])
        app.check(s["state"] == "LoadReady" and s["revision"] == revisions[n],
                  "the picture of image %d loaded again: %s" % (n, s))


def test_scroll_to_end_shows_last_row(app):
    open_images(app)
    scroll(app, -100)
    app.wait_for("get %s box.layout.Content" % area(app),
                 lambda out: value(out)["max_y"] > 0 and value(out)["y"] == value(out)["max_y"],
                 what="the offset at the end")
    shown = wait_tiles(app, "the tiles of the last rows")
    app.check(COUNT - 1 in shown, "the last image is not shown at the end: %s" % shown)
    app.check(0 not in shown, "the first row is kept at the end: %s" % shown)

    end = content(app)["y"]
    scroll(app, -5)
    app.wait_frames(5)
    app.check(content(app)["y"] == end, "a scroll past the end moved the offset")
    app.check(wait_tiles(app, "the tiles of the last rows") == shown,
              "a scroll past the end changed the tiles")


def test_scroll_back_to_top(app):
    first = open_images(app)
    scroll(app, -100)
    app.wait_for("get %s box.layout.Content.y" % area(app), lambda out: float(value(out)) > 0,
                 what="an offset after the scroll")
    scroll(app, 100)
    app.wait_for("get %s box.layout.Content.y" % area(app), lambda out: float(value(out)) == 0,
                 what="the offset back at the top")
    app.check(wait_tiles(app, "the tiles of the first rows") == first,
              "the first rows show other tiles after scrolling back")


def test_list_scroll_keeps_rows_in_view(app):
    open_images(app, as_list=True)
    app.check(inner(grid(app))["row"], "the browser does not show a list")
    before = tiles(app)
    for entity in before.values():
        app.exec("set %s box.editor.AssetTile.mut {dragged: 3}" % entity)

    scroll(app, -1)
    app.wait_for("get %s box.layout.Content.y" % area(app), lambda out: float(value(out)) > 0,
                 what="an offset after the scroll")
    shown = wait_tiles(app, "the rows at the offset")
    after = tiles(app)
    kept = [n for n in shown if n in before]
    app.check(kept and shown[0] > 0, "the list did not move a row: %s" % shown)
    for n in kept:
        app.check(after[n] == before[n], "image %d moved from %s to %s" % (n, before[n], after[n]))
        mut = value(app.exec("get %s box.editor.AssetTile.mut" % after[n]))
        app.check(mut["dragged"] == 3, "the row of image %d was made again" % n)


def line_positions(app):
    """The height of each row of the grid by its row, y up."""
    g = grid(app)["entity"]
    result = {}
    for r in parse_value(app.exec("query box.editor.AssetTile")):
        line = r["entity"].rsplit(".", 1)[0]
        n = int(line.rsplit("_", 1)[1])
        if n not in result:
            p = parse_value(app.exec("get %s box.transform.WorldTransform.position" % line))
            result[n] = p["y"]
    app.check(all(e.startswith(g + ".line_") for e in
                  [r["entity"] for r in parse_value(app.exec("query box.editor.AssetTile"))]),
              "a tile is not in a row of the grid")
    return result


def check_rows_in_order(app, pitch):
    ys = line_positions(app)
    rows = sorted(ys)
    for a, b in zip(rows, rows[1:]):
        app.check(b == a + 1, "the rows in view are not consecutive: %s" % rows)
        app.check(abs(ys[a] - ys[b] - pitch) < 0.5,
                  "row %d is %g below row %d, not %g" % (b, ys[a] - ys[b], a, pitch))


def test_scroll_places_rows_in_order(app):
    open_images(app)
    check_rows_in_order(app, geometry(app)[2])
    scroll(app, -100)
    app.wait_for("get %s box.layout.Content" % area(app),
                 lambda out: value(out)["max_y"] > 0 and value(out)["y"] == value(out)["max_y"],
                 what="the offset at the end")
    wait_tiles(app, "the tiles of the last rows")
    check_rows_in_order(app, geometry(app)[2])
    end = content(app)["y"]
    scroll(app, 1)
    app.wait_for("get %s box.layout.Content.y" % area(app), lambda out: float(value(out)) < end,
                 what="an offset after the scroll up")
    wait_tiles(app, "the tiles after the scroll up")
    check_rows_in_order(app, geometry(app)[2])
    scroll(app, 2)
    wait_tiles(app, "the tiles after the second scroll up")
    check_rows_in_order(app, geometry(app)[2])


def test_list_scroll_places_rows_in_order(app):
    open_images(app, as_list=True)
    scroll(app, -10)
    app.wait_for("get %s box.layout.Content.y" % area(app), lambda out: float(value(out)) > 0,
                 what="an offset after the scroll")
    wait_tiles(app, "the rows at the offset")
    check_rows_in_order(app, ROW_PITCH)
    scroll(app, 3)
    wait_tiles(app, "the rows after the scroll up")
    check_rows_in_order(app, ROW_PITCH)


STRIP = 12


def bounds(app):
    return value(app.exec("get %s box.layout.Bounds" % area(app)))


def strip_point(app, down, inset=4):
    """The point in the strip of the scroll bar of the browser, down points below its top."""
    x, y = center(app, area(app))
    b = bounds(app)
    return int(x + b["width"] / 2 - inset), int(y - b["height"] / 2 + down)


def middle_point(app):
    return center(app, area(app))


def bar_shown(app):
    return app.exec('eval "%s.lookup(\\"scrollbar.knob\\") != 0"' % area(app)) == "true"


def wait_bar(app, shown, what):
    app.wait_for('eval "%s.lookup(\\"scrollbar.knob\\") != 0"' % area(app),
                 "true" if shown else "false", what=what)


def thumb(app):
    """The distance of the thumb of the scroll bar from the top of the browser and its length."""
    h = bounds(app)["height"]
    c = content(app)
    length = min(max(h * h / max(c["height"], 1), 24), h)
    top = (h - length) * min(max(c["y"] / c["max_y"], 0), 1) if c["max_y"] > 0 else 0
    return top, length


def move(app, point):
    app.exec("mouse_move [%d, %d]" % point)
    app.wait_input()


def test_bar_shows_over_strip(app):
    open_images(app)
    app.check(not bar_shown(app), "the scroll bar shows before the pointer is over the browser")
    move(app, middle_point(app))
    app.wait_frames(5)
    app.check(not bar_shown(app), "the scroll bar shows with the pointer over the content")
    move(app, strip_point(app, 40))
    wait_bar(app, True, "the scroll bar with the pointer over the strip")
    move(app, strip_point(app, 40, inset=STRIP + 6))
    wait_bar(app, False, "no scroll bar with the pointer left of the strip")
    move(app, strip_point(app, 40))
    wait_bar(app, True, "the scroll bar with the pointer back over the strip")
    move(app, (5, 5))
    wait_bar(app, False, "no scroll bar with the pointer out of the browser")


def test_bar_thumb_drag_scrolls(app):
    open_images(app)
    top, length = thumb(app)
    start = strip_point(app, top + length / 2)
    move(app, start)
    wait_bar(app, True, "the scroll bar over the strip")
    h = bounds(app)["height"]
    most = content(app)["max_y"]
    app.exec("mouse_button left true")
    app.wait_input()
    end = (start[0] - 40, int(start[1] + (h - length) / 2))
    app.exec("mouse_sweep [%d, %d] [%d, %d]" % (start[0], start[1], end[0], end[1]))
    app.wait_input()
    app.check(bar_shown(app), "the scroll bar hid during a drag that left the strip")
    app.wait_for("get %s box.layout.Content.y" % area(app),
                 lambda out: abs(float(value(out)) - most / 2) < most * 0.05,
                 what="the offset halfway after dragging the thumb halfway")
    app.exec("mouse_button left false")
    app.wait_input()
    wait_bar(app, False, "no scroll bar after the drag ended outside the strip")
    y = content(app)["y"]
    move(app, middle_point(app))
    app.wait_frames(3)
    app.check(content(app)["y"] == y, "the offset moved after the drag ended")
    wait_tiles(app, "the tiles of the rows at the dragged offset")


def test_bar_track_press_pages(app):
    open_images(app)
    h = bounds(app)["height"]
    most = content(app)["max_y"]
    move(app, strip_point(app, h - 6))
    wait_bar(app, True, "the scroll bar over the strip")
    app.exec("mouse_click left")
    app.wait_input()
    app.wait_for("get %s box.layout.Content.y" % area(app),
                 lambda out: abs(float(value(out)) - min(h, most)) < 0.5,
                 what="the offset a page down after a press below the thumb")
    top, length = thumb(app)
    app.check(top > 6, "the thumb did not move down: %g" % top)
    move(app, strip_point(app, 3))
    app.exec("mouse_click left")
    app.wait_input()
    app.wait_for("get %s box.layout.Content.y" % area(app), lambda out: float(value(out)) == 0,
                 what="the offset back at the top after a press above the thumb")


def test_bar_press_does_not_reach_content(app):
    open_images(app, as_list=True)
    rows = tiles(app)
    first = rows[min(rows)]
    x, y = center(app, first)
    move(app, (x, y))
    app.wait_frames(3)
    click_at = strip_point(app, 0)
    point = (click_at[0], y)
    move(app, point)
    wait_bar(app, True, "the scroll bar over the strip")
    app.exec("mouse_click left")
    app.wait_input()
    app.wait_frames(3)
    app.check(value(app.exec('eval "box.editor.state.asset"')) == "",
              "a press on the scroll bar selected the asset under it")
    move(app, (x - 40, y))
    app.exec("mouse_click left")
    app.wait_input()
    app.wait_for('eval "box.editor.state.asset"',
                 lambda out: value(out) == IMAGES + "/icon_%02d.svg" % min(rows),
                 what="the asset of the row clicked left of the scroll bar")


def test_no_bar_when_content_fits(app):
    app.exec("edit.asset_root %s" % ROOT)
    app.exec("edit.browse %s/scenes/scripted" % ROOT)
    app.exec("edit.asset_view false")
    app.wait_input()
    app.wait_for("query box.editor.AssetTile", lambda out: len(parse_value(out)) > 0,
                 what="the tiles of the scripted folder")
    app.check(content(app)["max_y"] == 0, "the scripted folder does not fit the browser")
    move(app, strip_point(app, 20))
    app.wait_frames(5)
    app.check(not bar_shown(app), "a scroll bar shows over content that fits")
    app.exec("mouse_click left")
    app.wait_input()
    app.check(content(app)["y"] == 0, "a press on the strip scrolled content that fits")
