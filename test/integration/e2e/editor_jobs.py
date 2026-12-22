"""The jobs of the editor over the shell endpoints: while generated textures are in flight the
status bar shows how many of their jobs finished of how many were submitted and goes away when
they are done, a click on it shows the Jobs tab, which lists the kind of work with its counts and
the entities it works for, and a click on a job that failed selects the entity it failed for.

Every case runs in a fresh apps/boxrun process that opens the editor (--edit) on
test/assets/jobs/jobs.flecs (named from the repository root) without waiting for loads
(--async-loads). Its textures heavy.gen_0 to heavy.gen_15 start at 16 pixels, and a case makes
them 2048 pixels wide so their generation stays in flight; broken is a texture without a file.
"""
import re

from box_client import Failure, parse_value

APP = "apps/boxrun"
ARGS = ["--edit", "--async-loads", "test/assets/jobs/jobs.flecs"]

GENS = 16
GENERATE = "Generating textures"
LOAD = "Loading textures"
PROGRESS = re.compile(r'^"(\d+)/(\d+)"$')


def rows(app, component):
    """The entities and values of a component by a query."""
    return [(r["entity"], list(r["fields"][0]["value"].values())[0])
            for r in parse_value(app.exec("query %s" % component))]


def group(app, name):
    for _, v in rows(app, "box.task.JobGroup"):
        if v["name"] == name:
            return v
    return None


def indicator(app):
    found = rows(app, "box.editor.JobsIndicator")
    app.check(len(found) == 1, "there are %d jobs indicators" % len(found))
    return found[0][0]


def text_of(app, entity):
    """The text of a label, None when there is no such label."""
    try:
        return app.exec("get %s box.text.Text.value" % entity)
    except Failure:
        return None


def progress(app):
    """The finished and submitted jobs the status bar shows, None when it shows none."""
    m = PROGRESS.match(text_of(app, indicator(app) + ".progress") or "")
    return (int(m.group(1)), int(m.group(2))) if m else None


def center(app, entity):
    p = parse_value(app.exec("get %s box.transform.WorldTransform.position" % entity))
    point = parse_value(app.exec('eval "box.picking.project(box.editor.ui.view, {%g, %g, 0})"' %
                                 (p["x"], p["y"])))
    point = point.get("ScreenPoint", point)
    return int(point["x"]), int(point["y"])


def ready(app):
    app.wait_for("query box.editor.JobsIndicator", lambda out: len(parse_value(out)) == 1,
                 what="the status bar")
    app.wait_for("query box.task.JobGroup",
                 lambda out: (group(app, GENERATE) or {}).get("state") == "JobFinished",
                 what="the first generation of the textures")
    app.wait_for("get $ box.app.Status.frame", lambda out: progress(app) is None,
                 what="the editor without jobs in flight", seconds=60)


def generate(app):
    for i in range(GENS):
        app.exec("set heavy.gen_%d box.texture.Gen.width 2048" % i)


def test_status_bar_counts_jobs(app):
    ready(app)
    app.check(progress(app) is None, "the status bar shows jobs before any are in flight")
    generate(app)
    app.wait_for("get $ box.app.Status.frame",
                 lambda out: (progress(app) or (0, 0))[1] >= GENS,
                 what="the jobs in flight in the status bar")
    done, total = progress(app)
    app.check(done < total, "the status bar shows %d/%d while jobs are in flight" % (done, total))
    v = group(app, GENERATE)
    app.check(v["state"] == "JobRunning", "the generation is %s" % v["state"])
    app.check(v["submitted"] == GENS, "the generation counts %d jobs" % v["submitted"])
    app.capture("running", "box.editor.ui.camera")
    app.wait_for("query box.task.JobGroup",
                 lambda out: group(app, GENERATE)["state"] == "JobFinished",
                 what="the generation finished", seconds=120, frames=100000)
    v = group(app, GENERATE)
    app.check(v["finished"] == GENS and v["failed"] == 0,
              "the generation ended with %d finished, %d failed" % (v["finished"], v["failed"]))
    app.wait_for("get $ box.app.Status.frame", lambda out: progress(app) is None,
                 what="the status bar without jobs")


def test_status_bar_click_shows_jobs_tab(app):
    ready(app)
    app.exec("edit.tab assets")
    app.wait_for('eval "box.editor.state.tab_bottom"', '"assets"')
    generate(app)
    app.wait_for("get $ box.app.Status.frame", lambda out: progress(app) is not None,
                 what="the jobs in flight in the status bar")
    app.exec("mouse_click left [%d, %d]" % center(app, indicator(app)))
    app.wait_input()
    app.wait_for('eval "box.editor.state.tab_bottom"', '"jobs"', what="the Jobs tab")


def generation_row(app):
    """The rows of the panel of the generation, None when it shows none."""
    for e, v in rows(app, "box.editor.JobGroupRows"):
        if app.exec("get %s box.task.JobGroup.name" % v["g"]) == '"%s"' % GENERATE:
            return e
    return None


def test_jobs_tab_lists_work(app):
    ready(app)
    app.exec("edit.panel_show jobs")
    app.wait_for("query box.editor.JobsPanel", lambda out: len(parse_value(out)) == 1,
                 what="the Jobs panel")
    generate(app)
    app.wait_for("get $ box.app.Status.frame", lambda out: generation_row(app) and progress(app),
                 what="the running generation in the panel")
    entity = generation_row(app)
    app.expect("get %s.head.caption box.text.Text.value" % entity, '"%s"' % GENERATE)
    count = app.exec("get %s.head.count box.text.Text.value" % entity)
    app.check(PROGRESS.match(count) and int(PROGRESS.match(count).group(2)) == GENS,
              "the generation shows %s" % count)
    app.wait_for("query box.editor.JobRow", lambda out: len(parse_value(out)) > 0,
                 what="the textures the generation works for")
    for _, v in rows(app, "box.task.Job"):
        app.check(str(v["target"]).startswith("heavy.gen_"),
                  "a job of the generation works for %s" % v["target"])
    app.capture("panel", "box.editor.ui.camera")
    app.wait_for("get %s.head.count box.text.Text.value" % entity,
                 '"%d/%d"' % (GENS, GENS), what="the generation finished in the panel",
                 seconds=120, frames=100000)
    app.wait_for("get $ box.app.Status.frame", lambda out: progress(app) is None,
                 what="the status bar without jobs", seconds=60)
    panel = rows(app, "box.editor.JobsPanel")[0][0]
    app.wait_for("get $ box.app.Status.frame",
                 lambda out: text_of(app, panel + ".list.empty.hint") == '"No jobs"',
                 what="the panel without jobs, with %s" % [
                     (v["name"], v["state"]) for _, v in rows(app, "box.task.JobGroup")])


def test_click_failed_job_selects_target(app):
    ready(app)
    app.exec("edit.panel_show jobs")
    app.exec("set broken box.texture.Path {path: \"test/assets/jobs/missing.png\"}")
    row = app.wait_for("query box.editor.JobRow", lambda out: len(parse_value(out)) == 1,
                       what="the job that failed")
    entity = parse_value(row)[0]["entity"]
    job = list(parse_value(row)[0]["fields"][0]["value"].values())[0]["job"]
    app.expect("get %s box.task.Job.state" % job, '"JobFailed"')
    app.check("missing.png" in app.exec("get %s box.task.Job.error" % job),
              "the job does not say why it failed")
    app.check(group(app, LOAD)["failed"] == 1, "the load does not count the failure")
    app.exec("mouse_click left [%d, %d]" % center(app, entity))
    app.wait_input()
    app.wait_for('eval "box.editor.state.active.path()"', '"broken"',
                 what="the texture selected")
    app.check("missing.png" in app.exec("logs error"), "the failed load logged no error")
    app.quit()
