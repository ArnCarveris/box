#!/usr/bin/env python3
"""Unit tests for the member paths of box_client.py, and an end to end check of them with
apps/boxrun on test/assets/scenes/counter_template.flecs when a built boxrun is found (bake3
build apps/boxrun --local-env). Run with: python3 tools/test_box_client.py [--json report.json]"""
import os
import sys
import tempfile
import time
import types
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import box_client
import boxtools.guard
import boxtools.png
import boxtools.report
from boxtools import bake

COUNTER_SCENE = "test/assets/scenes/counter_template.flecs"
GUARD_WAIT = 300
GUARD_PAUSE = 5


class FakeApp(box_client.App):
    """An App whose run answers from a table of command lines instead of a process: a value, or
    the error output of a failed command for an Exception."""

    def __init__(self, replies):
        super().__init__("boxrun")
        self.replies = replies
        self.ran = []

    def run(self, cmd):
        self.ran.append(cmd)
        reply = self.replies.get(cmd, Exception("unresolved identifier '%s'" % cmd))
        if isinstance(reply, Exception):
            self.last_output = str(reply)
            self.fail("the command failed (400)", cmd, str(reply))
        return reply


class MemberPathTests(unittest.TestCase):
    def test_get_template_mut(self):
        app = FakeApp({
            "get counter Counter": Exception("unresolved identifier 'Counter'"),
            "get counter Counter.mut": {"count": 0},
        })
        self.assertEqual(app.exec("get counter Counter.mut.count"), "0")

    def test_set_template_mut_unknown_member(self):
        # The first split sets the mut as a member of the template, which it is not
        app = FakeApp({
            "set counter Counter {mut: {count: 5}}":
                Exception("unknown member 'mut' for type 'Counter'"),
            "set counter Counter.mut {count: 5}": None,
        })
        self.assertEqual(app.exec("set counter Counter.mut.count 5"), "")
        self.assertEqual(app.ran, ["set counter Counter {mut: {count: 5}}",
                                   "set counter Counter.mut {count: 5}"])

    def test_set_template_mut_cannot_resolve_member(self):
        app = FakeApp({
            "set counter Counter {mut: {count: 5}}": Exception("cannot resolve member"),
            "set counter Counter.mut {count: 5}": None,
        })
        self.assertEqual(app.exec("set counter Counter.mut.count 5"), "")
        self.assertEqual(app.ran[-1], "set counter Counter.mut {count: 5}")

    def test_set_unrelated_error_raised(self):
        app = FakeApp({
            "set counter Counter {mut: {count: 5}}": Exception("invalid value for i32"),
            "set counter Counter.mut {count: 5}": None,
        })
        with self.assertRaises(box_client.Failure) as e:
            app.exec("set counter Counter.mut.count 5")
        self.assertEqual(e.exception.output, "invalid value for i32")
        self.assertEqual(app.ran, ["set counter Counter {mut: {count: 5}}"])

    def test_set_no_split_raises_first(self):
        app = FakeApp({
            "set counter Counter {mut: {count: 5}}":
                Exception("unknown member 'mut' for type 'Counter'"),
            "set counter Counter.mut {count: 5}": Exception("unresolved identifier 'mut'"),
        })
        with self.assertRaises(box_client.Failure) as e:
            app.exec("set counter Counter.mut.count 5")
        self.assertEqual(e.exception.command, "set counter Counter {mut: {count: 5}}")


class PacedApp(box_client.App):
    def __init__(self, step, ready_after):
        super().__init__("boxrun")
        self.session = 1
        self.frames = 0
        self.step = step
        self.ready_after = ready_after
        self.polls = 0
        with tempfile.TemporaryDirectory() as folder:
            path = os.path.join(folder, "capture.png")
            boxtools.png.write(path, 2, 1, [bytes([255, 0, 0, 0, 255, 0])])
            with open(path, "rb") as f:
                self.png = f.read()

    def run(self, cmd):
        self.frames += self.step
        if cmd == "get $ box.app.Status.frame":
            return self.frames
        if cmd == "capture":
            return {"name": "capture_0"}
        self.polls += 1
        return self.ready_after is not None and self.polls >= self.ready_after

    def request(self, path, params=None, binary=False, method="GET", data=None):
        self.frames += self.step
        self.polls += 1
        ready = self.ready_after is not None and self.polls >= self.ready_after
        return 200, self.png if ready else b""


class WaitTests(unittest.TestCase):
    def test_capture_arrives_after_many_frames(self):
        app = PacedApp(step=50, ready_after=5)
        width, height, rows = app.capture()
        self.assertEqual((width, height), (2, 1))
        self.assertEqual(rows[0], bytes([255, 0, 0, 0, 255, 0]))
        self.assertGreater(app.frames, box_client.WAIT_FRAMES)

    def test_capture_fails_once_frames_and_seconds_are_spent(self):
        app = PacedApp(step=1, ready_after=None)
        start = time.monotonic()
        with self.assertRaises(box_client.Failure) as e:
            app.capture(frames=60, seconds=0.2)
        self.assertIn("capture_0 did not arrive", str(e.exception))
        self.assertGreater(app.frames, 60)
        self.assertGreaterEqual(time.monotonic() - start, 0.2)

    def test_wait_for_holds_after_many_frames(self):
        app = PacedApp(step=50, ready_after=5)
        self.assertEqual(app.wait_for("probe", "true"), "true")
        self.assertGreater(app.frames, box_client.WAIT_FRAMES)

    def test_wait_for_fails_once_frames_and_seconds_are_spent(self):
        app = PacedApp(step=1, ready_after=None)
        start = time.monotonic()
        with self.assertRaises(box_client.Failure) as e:
            app.wait_for("probe", "true", frames=60, seconds=0.2, what="the probe")
        self.assertIn("expected the probe within 60 frames and 0.2 s", str(e.exception))
        self.assertGreater(app.frames, 60)
        self.assertGreaterEqual(time.monotonic() - start, 0.2)


def boxrun_binary():
    try:
        return bake.app_binary("apps/boxrun", None, bake.local_env_dirs())[0]
    except Exception:
        return None


@unittest.skipUnless(boxrun_binary(), "no built apps/boxrun (bake3 build apps/boxrun --local-env)")
class BoxrunTests(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.TemporaryDirectory()
        self.addCleanup(self.dir.cleanup)
        self.app = box_client.App(boxrun_binary(), [COUNTER_SCENE],
                                  log=os.path.join(self.dir.name, "boxrun.log"))
        self.addCleanup(self.app.kill)

        def attempt():
            try:
                return False, self.app.start()
            except box_client.Refused as e:
                return True, e

        run = {"refusals": 0, "load_wait": 0}
        budget = types.SimpleNamespace(load_budget=GUARD_WAIT)
        if boxtools.guard.retry(attempt, run, budget, GUARD_PAUSE)[0]:
            self.skipTest("the load guard refused boxrun for %d s" % GUARD_WAIT)

    def test_set_template_mut(self):
        self.assertEqual(self.app.exec("get counter Counter.mut.count"), "0")
        self.app.exec("set counter Counter.mut.count 5")
        self.assertEqual(self.app.exec("get counter Counter.mut.count"), "5")

    def test_set_unrelated_error_raised(self):
        # The second split, Counter.mut, resolves; its error is raised, not the first one
        with self.assertRaises(box_client.Failure) as e:
            self.app.exec("set counter Counter.mut.count \"five\"")
        self.assertEqual(e.exception.command, 'set counter Counter.mut {count: "five"}')
        self.assertIn("failed to cast value", e.exception.output)


if __name__ == "__main__":
    boxtools.report.main("box_client", [MemberPathTests, WaitTests, BoxrunTests])
