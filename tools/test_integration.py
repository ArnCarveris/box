#!/usr/bin/env python3
"""Unit tests for the scene frames of integration.py. Run with:
python3 tools/test_integration.py [--json report.json]"""
import argparse
import os
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import boxtools.report
import integration


class SceneFramesTests(unittest.TestCase):
    def test_default(self):
        args = argparse.Namespace(frames=None)
        self.assertEqual(integration.scene_frames("camera {}\n", args),
                         integration.DEFAULT_FRAMES)

    def test_scene_line(self):
        args = argparse.Namespace(frames=None)
        self.assertEqual(integration.scene_frames("// A scene\n// frames: 168\n", args), 168)

    def test_option_overrides_scene_line(self):
        args = argparse.Namespace(frames=30)
        self.assertEqual(integration.scene_frames("// frames: 168\n", args), 30)

    def test_line_in_text_ignored(self):
        args = argparse.Namespace(frames=None)
        self.assertEqual(integration.scene_frames("// it runs frames: 168 of them\n", args),
                         integration.DEFAULT_FRAMES)


if __name__ == "__main__":
    boxtools.report.main("integration", [SceneFramesTests])
