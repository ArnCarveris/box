import io
import sys
import tempfile
import unittest
from contextlib import redirect_stderr, redirect_stdout
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parent))
import boxtools.report
from publish import __main__ as publish


class PublishTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        config = patch.multiple(publish, ROOT=tmp.name, embedded=lambda: ())
        config.start()
        self.addCleanup(config.stop)

    def write(self, path, text=""):
        file = self.root / path
        file.parent.mkdir(parents=True, exist_ok=True)
        file.write_text(text)

    def test_only_package_texture_caches_for_scene_scripts(self):
        self.write("town.flecs", "include town/ground\ninclude shared/stone\n")
        self.write("town/ground.flecs")
        self.write("shared/stone.flecs")
        self.write("town/terrain.png")
        self.write("town/texture_cache/ground/abc.png")
        self.write("town/texture_cache/ground/hash")
        self.write("shared/texture_cache/stone/def.png")
        self.write("town/texture_cache/_gm_v9/abc.png")
        self.write("town/texture_cache/old_ground/abc.png")

        files, missing = publish.collect("town.flecs")

        self.assertEqual(missing, [])
        self.assertCountEqual(files, [
            "town.flecs", "town/ground.flecs", "shared/stone.flecs", "town/terrain.png",
            "town/texture_cache/ground/abc.png", "town/texture_cache/ground/hash",
            "shared/texture_cache/stone/def.png"
        ])

    def test_reject_required_asset_hidden_by_jekyll(self):
        self.write("town.flecs", '"etc/_draft/terrain.png"')
        self.write("etc/_draft/terrain.png")
        error = io.StringIO()
        with redirect_stderr(error), self.assertRaises(SystemExit):
            publish.collect("town.flecs")
        self.assertIn("etc/_draft/terrain.png", error.getvalue())

    def test_skip_private_files_during_scene_walk(self):
        self.write("town.flecs")
        self.write("town/_draft/terrain.png")
        self.write("town/_preview.png")
        self.write("town/stone.flecs")
        self.write("town/texture_cache/stone/_backup.png")
        self.write("town/texture_cache/stone/backup/abc.png")
        self.assertEqual(publish.collect("town.flecs"), (["town.flecs", "town/stone.flecs"], []))

    def init_site(self):
        self.site = self.root / "site"
        self.write("site/games/box/loader.js")
        self.write("etc/scenes/town.flecs", "include town/stone\n")
        self.write("etc/scenes/town/stone.flecs", "stone {}\n")
        self.git("init", "-q", "-b", "master")
        self.git("config", "user.name", "Publisher")
        self.git("config", "user.email", "publisher@example.org")
        self.git("config", "commit.gpgsign", "false")
        self.git("add", "games")
        self.git("commit", "-qm", "Add loader")

    def git(self, *args):
        return publish.git(self.site, *args)

    def run_publish(self, *args):
        argv = ["publish", str(self.root / "etc/scenes/town"), "--site", str(self.site), *args]
        with patch.object(sys, "argv", argv), redirect_stdout(io.StringIO()):
            publish.main()

    def test_republish_removes_stale_caches_and_commits_only_changes(self):
        self.init_site()
        cache = "etc/scenes/town/texture_cache/stone"
        self.write(cache + "/hash", "7a73d885e239761c")
        self.write(cache + "/abc.png")
        self.git("switch", "-qc", "other")
        self.run_publish("--no-engine")
        self.assertEqual(self.git("branch", "--show-current"), "master")
        self.assertEqual(self.git("log", "-1", "--format=%s"), "Add town")
        self.assertEqual(self.git("rev-parse", "other"), self.git("rev-parse", "HEAD^"))
        game = self.site / "games/town"
        self.assertTrue((game / cache / "abc.png").is_file())
        self.write("etc/scenes/town/stone.flecs", "stone { rock }\n")
        self.run_publish("--no-engine")
        self.assertEqual(self.git("log", "-1", "--format=%s"), "Republish town")
        self.assertFalse((game / cache).exists())
        self.assertNotIn("abc.png", (game / "index.html").read_text())
        self.assertTrue((self.root / cache / "abc.png").is_file())
        head = self.git("rev-parse", "HEAD")
        self.run_publish("--no-engine")
        self.assertEqual(self.git("rev-parse", "HEAD"), head)
        self.assertEqual(self.git("status", "--porcelain"), "")

    def test_publish_engine_and_scene_in_one_commit(self):
        self.init_site()
        self.write("boxweb.js", "engine")
        self.write("boxweb.wasm", "wasm")
        artifacts = self.root / "boxweb.js", self.root / "boxweb.wasm"
        with patch.object(publish, "engine_artefacts", return_value=artifacts):
            self.run_publish("--no-build", "--name", "village")
        self.assertEqual(self.git("rev-list", "--count", "HEAD"), "2")
        self.assertEqual(self.git("show", "HEAD:games/box/boxweb.js"), "engine")
        self.assertIn("town.flecs", self.git("show", "HEAD:games/village/index.html"))
        self.assertEqual(self.git("status", "--porcelain"), "")

    def test_dirty_site_is_left_untouched(self):
        self.init_site()
        self.write("site/games/town/etc/notes", "local")
        head = self.git("rev-parse", "HEAD")
        with redirect_stderr(io.StringIO()), self.assertRaises(SystemExit):
            self.run_publish("--no-engine")
        self.assertEqual(self.git("rev-parse", "HEAD"), head)
        self.assertEqual((self.site / "games/town/etc/notes").read_text(), "local")
        self.assertFalse((self.site / "games/town/index.html").exists())

    def test_missing_script_stops_before_publish(self):
        self.init_site()
        self.write("etc/scenes/town.flecs", "include absent\n")
        with redirect_stderr(io.StringIO()), self.assertRaises(SystemExit):
            self.run_publish("--no-engine")
        self.assertEqual(self.git("status", "--porcelain"), "")
        self.assertFalse((self.site / "games/town").exists())


if __name__ == "__main__":
    boxtools.report.main("publish", [PublishTests])
