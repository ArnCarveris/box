"""The search of the hierarchy of the editor in a scene with many named entities: it shows at most
a hundred hits under their ancestors with the count of matches, and settles in a bounded time.

Every case runs in a fresh apps/boxrun process that opens the editor (--edit) on
test/assets/scenes/editor_search.flecs (named from the repository root). Its roots are window,
camera, view and group_0 to group_49, each group with the children item_0 to item_39.
"""
import time

from box_client import parse_value

APP = "apps/boxrun"
ARGS = ["--edit", "test/assets/scenes/editor_search.flecs"]

ORDER = 'eval "box.editor.tree_order().map((e) -> { e.path() })"'
LIST = "box.editor.ui.screen.body.left.dock.body.hierarchy.list.rows"

LIMIT = 100
SECONDS = 10


def paths(out):
    value = parse_value(out)
    return list(value.values())[0] if isinstance(value, dict) else value


def wait_order(app, predicate, what):
    return paths(app.wait_for(ORDER, lambda out: predicate(paths(out)), what=what))


def search(app, text, predicate, what):
    """Type a filter, wait until the rows hold predicate and return them with the seconds it took."""
    start = time.time()
    app.exec("edit.filter %s" % text)
    shown = wait_order(app, predicate, what)
    return shown, time.time() - start


def matches(app):
    """The text of the count of matches under the rows of a search, None without one."""
    if app.exec('eval "box.editor.lookup(\\"ui.screen.body.left.dock.body.hierarchy.list.rows'
                '.more\\") != 0"') != "true":
        return None
    return parse_value(app.exec("get %s.more.count box.toolkit.Label.text" % LIST))


def hit_rows(app):
    """The paths of the rows of the hits, which are not context rows."""
    rows = [r["fields"][0]["value"]["box.editor.TreeRow"]
            for r in parse_value(app.exec("query box.editor.TreeRow"))]
    return [r["e"] for r in rows if not r["context"]]


def test_search_caps_hits(app):
    wait_order(app, lambda o: "group_49" in o, "the row of group_49")
    shown, seconds = search(app, "item", lambda o: len([p for p in o if ".item_" in p]) == LIMIT,
                            "a hundred hits")
    app.check(seconds < SECONDS, "the search took %.1f s" % seconds)
    app.wait_frames(10)
    shown = wait_order(app, lambda o: True, "the rows")
    hits = hit_rows(app)
    app.check(len(hits) == LIMIT and all(".item_" in p for p in hits),
              "the search shows %d hits" % len(hits))
    app.check(all(p.split(".")[0] in shown for p in hits), "a hit is not under its group")
    app.check(matches(app) == "%d+ matches" % LIMIT, "the count of matches is %r" % matches(app))


def test_search_shows_hits_below_the_limit(app):
    wait_order(app, lambda o: "group_49" in o, "the row of group_49")
    shown, seconds = search(app, "item_7", lambda o: len(o) == 100,
                            "item_7 of the fifty groups under their group")
    app.check(seconds < SECONDS, "the search took %.1f s" % seconds)
    app.check(sorted(shown) == sorted(["group_%d" % g for g in range(50)] +
                                      ["group_%d.item_7" % g for g in range(50)]),
              "the rows are %s" % shown)
    app.check(matches(app) is None, "the rows show a count of matches: %r" % matches(app))


def test_search_with_engine_caps_hits(app):
    wait_order(app, lambda o: "group_49" in o, "the row of group_49")
    app.exec("edit.toggle_engine")
    wait_order(app, lambda o: "flecs" in o, "the row of flecs")
    shown, seconds = search(app, "a", lambda o: len(o) > 0 and "group_49" not in o,
                            "the hits of a")
    app.check(seconds < SECONDS, "the search took %.1f s" % seconds)
    app.wait_for(ORDER, lambda out: matches(app) == "%d+ matches" % LIMIT,
                 what="the count of matches")
    hits = hit_rows(app)
    app.check(len(hits) == LIMIT, "the search shows %d hits" % len(hits))
    app.check(all("a" in p.split(".")[-1].lower() for p in hits), "a hit does not match a")


def test_search_follows_a_reparented_hit(app):
    wait_order(app, lambda o: "group_49" in o, "the row of group_49")
    app.exec("mv group_3.item_7 group_3.unique_hit")
    search(app, "unique", lambda o: sorted(o) == ["group_3", "group_3.unique_hit"],
           "the hit under group_3")
    app.exec("mv group_3.unique_hit group_4.unique_hit")
    wait_order(app, lambda o: sorted(o) == ["group_4", "group_4.unique_hit"],
               "the hit under group_4")
