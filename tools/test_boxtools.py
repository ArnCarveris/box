#!/usr/bin/env python3
"""Unit tests for the bake3 paths of boxtools.bake. Run with:
python3 tools/test_boxtools.py [--json report.json]"""
import os
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import boxtools.report
from boxtools import ROOT, bake


class BakeTests(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.TemporaryDirectory()
        self.home = os.path.join(self.dir.name, "bakehome")
        os.makedirs(self.home)
        self.environ = {"HOME": self.dir.name, "BAKE_HOME": self.home}

    def tearDown(self):
        self.dir.cleanup()

    def write_settings(self, text):
        with open(os.path.join(self.home, "bake.json"), "w") as f:
            f.write(text)

    def test_home_default(self):
        self.assertEqual(bake.home({"HOME": "/h"}), "/h/bake3")

    def test_home_absolute(self):
        self.assertEqual(bake.home(self.environ), self.home)

    def test_home_relative_to_cwd(self):
        cwd = os.path.join(self.dir.name, "a", "b")
        os.makedirs(cwd)
        self.assertEqual(bake.home({"BAKE_HOME": "env"}, cwd),
                         os.path.join(cwd, "env"))

    def test_home_relative_outermost_ancestor(self):
        cwd = os.path.join(self.dir.name, "a", "b")
        os.makedirs(cwd)
        os.makedirs(os.path.join(self.dir.name, "a", "env"))
        self.assertEqual(bake.home({"BAKE_HOME": "env"}, cwd),
                         os.path.join(self.dir.name, "a", "env"))

    def test_home_local_env_uses_global_home(self):
        environ = {"BAKE_LOCAL_ENV": "1", "BAKE_HOME": "/local", "BAKE_GLOBAL_HOME": "/global"}
        self.assertEqual(bake.home(environ), "/global")

    def test_no_settings(self):
        self.assertIsNone(bake.output_dir("box", self.environ))

    def test_settings_without_output_dir(self):
        self.write_settings('{"colors": false}')
        self.assertIsNone(bake.output_dir("box", self.environ))

    def test_output_dir_id_underscore(self):
        self.write_settings('{"output_dir": "/tmp/out/${id underscore}"}')
        self.assertEqual(bake.output_dir("foo.bar/baz", self.environ),
                         "/tmp/out/foo_bar_baz")

    def test_output_dir_id(self):
        self.write_settings('{"output_dir": "/tmp/out/${id}"}')
        self.assertEqual(bake.output_dir("foo.bar", self.environ), "/tmp/out/foo.bar")

    def test_output_dir_env(self):
        self.environ["OUT"] = "/scratch"
        self.write_settings('{"output_dir": "${env OUT}/${id}"}')
        self.assertEqual(bake.output_dir("box", self.environ), "/scratch/box")

    def test_output_dir_tilde(self):
        self.write_settings('{"output_dir": "~/out/${id}"}')
        self.assertEqual(bake.output_dir("box", self.environ),
                         os.path.join(self.dir.name, "out", "box"))

    def test_output_dir_relative_to_settings(self):
        self.write_settings('{"output_dir": "out/${id}"}')
        self.assertEqual(bake.output_dir("box", self.environ),
                         os.path.join(self.home, "out", "box"))

    def test_settings_with_comments(self):
        self.write_settings('{\n  // redirected\n  "output_dir": "/tmp/a//${id}" /* x */\n}')
        self.assertEqual(bake.output_dir("box", self.environ), "/tmp/a/box")

    def assert_settings_error(self, text, fragment):
        self.write_settings(text)
        with self.assertRaises(bake.SettingsError) as ctx:
            bake.output_dir("box", self.environ)
        message = str(ctx.exception)
        self.assertIn(os.path.join(self.home, "bake.json"), message)
        self.assertIn(fragment, message)

    def test_unparsable_settings(self):
        self.assert_settings_error('{"output_dir": ', "cannot parse")

    def test_settings_not_object(self):
        self.assert_settings_error('[]', "expected a JSON object")

    def test_output_dir_not_string(self):
        self.assert_settings_error('{"output_dir": 3}', "non-empty string")

    def test_unsupported_expression(self):
        self.assert_settings_error('{"output_dir": "/tmp/${name}"}', "unsupported expression")

    def test_unsupported_id_modifier(self):
        self.assert_settings_error('{"output_dir": "/tmp/${id upper}"}', "unsupported expression")

    def test_unset_env(self):
        self.assert_settings_error('{"output_dir": "/tmp/${env NOPE}/${id}"}', "NOPE")

    def test_unterminated_expression(self):
        self.assert_settings_error('{"output_dir": "/tmp/${id"}', "unterminated")

    def test_output_dir_without_id(self):
        self.assert_settings_error('{"output_dir": "/tmp/out"}', "${id}")

    def test_local_env_dirs_default(self):
        dirs = bake.local_env_dirs(None, self.environ)
        self.assertEqual(dirs[0], os.path.join(ROOT, ".bake", "local_env"))

    def test_local_env_dirs_output_dir(self):
        self.write_settings('{"output_dir": "%s/${id underscore}"}' % self.dir.name)
        dirs = bake.local_env_dirs("review", self.environ)
        self.assertEqual(dirs[0], os.path.join(self.dir.name, "box", "local_env", "review"))

    def test_app_binary_in_output_dir(self):
        self.write_settings('{"output_dir": "%s/${id underscore}"}' % self.dir.name)
        dirs = bake.local_env_dirs(None, self.environ)
        build = os.path.join(dirs[0], "build", "oreelse", "x64-Linux-debug")
        os.makedirs(build)
        open(os.path.join(build, "oreelse"), "w").close()
        binary, searched = bake.app_binary("apps/oreelse", None, dirs)
        self.assertEqual(binary, os.path.join(build, "oreelse"))
        self.assertEqual(searched[0], os.path.join(dirs[0], "build", "oreelse", "*-debug"))

    def test_app_binary_missing_lists_searched(self):
        dirs = [os.path.join(self.dir.name, "x"), os.path.join(self.dir.name, "y")]
        binary, searched = bake.app_binary("oreelse", "release", dirs)
        self.assertIsNone(binary)
        self.assertEqual(searched, [os.path.join(d, "build", "oreelse", "*-release")
                                    for d in dirs])

    def test_local_env_flag(self):
        self.assertEqual(bake.local_env_flag(), "--local-env")
        self.assertEqual(bake.local_env_flag("review"), "--local-env=review")

    def test_web_bin_in_local_env(self):
        dirs = [os.path.join(self.dir.name, "x"), os.path.join(self.dir.name, "y")]
        folder = os.path.join(dirs[1], "wasm32-Emscripten", "release", "bin")
        os.makedirs(folder)
        open(os.path.join(folder, "boxweb.wasm"), "w").close()
        found, searched = bake.web_bin("release", dirs, "boxweb.wasm")
        self.assertEqual(found, folder)
        self.assertEqual(searched[1], folder)

    def test_web_bin_missing_lists_searched(self):
        dirs = [os.path.join(self.dir.name, "x")]
        found, searched = bake.web_bin(None, dirs, "boxrun.html")
        self.assertIsNone(found)
        self.assertEqual(searched, [os.path.join(dirs[0], "wasm32-Emscripten", "debug", "bin")])


if __name__ == "__main__":
    boxtools.report.main("boxtools", [BakeTests])
