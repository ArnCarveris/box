import io
import sys
import tempfile
import unittest
from contextlib import redirect_stderr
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


if __name__ == "__main__":
    boxtools.report.main("publish", [PublishTests])
