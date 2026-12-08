"""The asset browser of the editor over the shell endpoints: only the rows in view of its grid or
list are made, a scroll shows the rows at the new offset and drops those scrolled past, and a row
that stays in view keeps its tiles and their pictures, which load once.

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
TILE_PITCH = 100
ROW_PITCH = 23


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


def in_view(app):
    """The numbers of the images in the rows that the offset of the browser shows."""
    g = inner(grid(app))
    width = value(app.exec("get %s box.layout.Bounds.width" % area(app)))
    columns = 1 if g["row"] else max(int((width - 16) // 96), 1)
    pitch = ROW_PITCH if g["row"] else TILE_PITCH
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
    app.check(before == max(int((width - 16) // 96), 1),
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


def test_list_fits_panel(app):
    open_images(app, as_list=True)
    check_fits(app)


def test_scroll_shows_rows_at_offset(app):
    open_images(app)
    scroll(app, -2)
    app.wait_for("get %s box.layout.Content.y" % area(app), lambda out: float(value(out)) > 0,
                 what="an offset after the scroll")
    shown = wait_tiles(app, "the tiles of the rows at the offset")
    app.check(shown[0] > 0, "the grid shows the first row after a scroll down")


def test_row_in_view_keeps_tiles_and_pictures(app):
    open_images(app)
    before = tiles(app)
    for n, entity in before.items():
        app.wait_for("get %s box.texture.Status.state" % picture(entity),
                     lambda out: value(out) == "LoadReady", what="the picture of image %d" % n)
        app.exec("set %s box.editor.AssetTile.mut {dragged: 3}" % entity)

    revisions = {n: status(app, e)["revision"] for n, e in before.items()}
    scroll(app, -2)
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
    check_rows_in_order(app, TILE_PITCH)
    scroll(app, -100)
    app.wait_for("get %s box.layout.Content" % area(app),
                 lambda out: value(out)["max_y"] > 0 and value(out)["y"] == value(out)["max_y"],
                 what="the offset at the end")
    wait_tiles(app, "the tiles of the last rows")
    check_rows_in_order(app, TILE_PITCH)
    end = content(app)["y"]
    scroll(app, 1)
    app.wait_for("get %s box.layout.Content.y" % area(app), lambda out: float(value(out)) < end,
                 what="an offset after the scroll up")
    wait_tiles(app, "the tiles after the scroll up")
    check_rows_in_order(app, TILE_PITCH)
    scroll(app, 2)
    wait_tiles(app, "the tiles after the second scroll up")
    check_rows_in_order(app, TILE_PITCH)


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
