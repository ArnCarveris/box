#!/usr/bin/env python3
"""Unit tests for noise_texture.py. Run with: python3 tools/test_noise_texture.py [--json report.json]"""
import os
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import boxtools.png
import boxtools.report
import noise_texture

ROOT = boxtools.ROOT
TEST_TEXTURE = os.path.join(ROOT, "test", "assets", "textures", "cloud_noise_256.png")


def read_gray(path):
    """The rows of a grayscale PNG."""
    return boxtools.png.read(path)[3]


def max_step(a, b):
    """Largest absolute difference between the texels of two equally long rows."""
    return max(abs(x - y) for x, y in zip(a, b))


class NoiseTextureTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.dir = tempfile.TemporaryDirectory()
        cls.path = os.path.join(cls.dir.name, "noise.png")
        noise_texture.generate(cls.path, size=128, frequency=4, octaves=5, seed=7)
        cls.rows = read_gray(cls.path)

    @classmethod
    def tearDownClass(cls):
        cls.dir.cleanup()

    def test_size(self):
        self.assertEqual(len(self.rows), 128)
        self.assertTrue(all(len(row) == 128 for row in self.rows))

    def test_left_right_wrap(self):
        columns = list(zip(*self.rows))
        inside = max(max_step(columns[x], columns[x + 1]) for x in range(len(columns) - 1))
        self.assertLessEqual(max_step(columns[-1], columns[0]), inside)

    def test_top_bottom_wrap(self):
        rows = self.rows
        inside = max(max_step(rows[y], rows[y + 1]) for y in range(len(rows) - 1))
        self.assertLessEqual(max_step(rows[-1], rows[0]), inside)

    def test_wrap_mean_step(self):
        """The mean difference across the wraps is like the one between neighbours inside."""
        rows = self.rows
        n = len(rows)

        def mean_step(a, b):
            return sum(abs(x - y) for x, y in zip(a, b)) / len(a)

        inside = sum(mean_step(rows[y], rows[y + 1]) for y in range(n - 1)) / (n - 1)
        self.assertLess(mean_step(rows[-1], rows[0]), 2.0 * inside + 1.0)
        columns = list(zip(*rows))
        inside = sum(mean_step(columns[x], columns[x + 1]) for x in range(n - 1)) / (n - 1)
        self.assertLess(mean_step(columns[-1], columns[0]), 2.0 * inside + 1.0)

    def test_deterministic(self):
        again = os.path.join(self.dir.name, "again.png")
        noise_texture.generate(again, size=128, frequency=4, octaves=5, seed=7)
        with open(self.path, "rb") as a, open(again, "rb") as b:
            self.assertEqual(a.read(), b.read())

    def test_seed_changes_output(self):
        other = os.path.join(self.dir.name, "other.png")
        noise_texture.generate(other, size=128, frequency=4, octaves=5, seed=8)
        self.assertNotEqual(read_gray(other), self.rows)

    def test_histogram_centered(self):
        texels = sorted(b for row in self.rows for b in row)
        n = len(texels)
        self.assertLessEqual(abs(texels[n // 2] - 127.5), 1.0)
        self.assertLessEqual(abs(sum(texels) / n - 127.5), 4.0)
        low = sum(1 for b in texels if b == 0) / n
        high = sum(1 for b in texels if b == 255) / n
        # About 1% clipped at each end.
        self.assertGreater(low, 0.007)
        self.assertLess(low, 0.015)
        self.assertGreater(high, 0.007)
        self.assertLess(high, 0.015)
        # Spans most of 0..255: the 5th and 95th percentiles are well apart.
        self.assertLess(texels[int(0.05 * n)], 80)
        self.assertGreater(texels[int(0.95 * n)], 175)

    def test_threshold_half_covers_half(self):
        texels = [b for row in self.rows for b in row]
        below = sum(1 for b in texels if b < 128) / len(texels)
        self.assertAlmostEqual(below, 0.5, delta=0.02)

    def test_threshold_coverage(self):
        """A threshold t covers about a t fraction: a little less below 0.5, more above."""
        texels = [b for row in self.rows for b in row]
        for t, low, high in ((0.25, 0.1, 0.25), (0.75, 0.75, 0.9)):
            below = sum(1 for b in texels if b < t * 255) / len(texels)
            self.assertGreaterEqual(below, low, t)
            self.assertLessEqual(below, high, t)

    def test_png_roundtrip(self):
        rows = [bytes((x * 7 + y * 13) & 0xFF for x in range(9)) for y in range(5)]
        path = os.path.join(self.dir.name, "roundtrip.png")
        boxtools.png.write(path, 9, 5, rows, channels=1, sub=True)
        self.assertEqual(read_gray(path), rows)

    def test_main_writes_file(self):
        path = os.path.join(self.dir.name, "main.png")
        noise_texture.main([path, "--size", "32", "--frequency", "2", "--octaves", "3",
                            "--seed", "3"])
        rows = read_gray(path)
        self.assertEqual((len(rows), len(rows[0])), (32, 32))

    def test_test_asset_matches_tool(self):
        """test/assets/textures/cloud_noise_256.png is what the command in the header writes."""
        path = os.path.join(self.dir.name, "cloud_noise_256.png")
        noise_texture.generate(path, size=256)
        self.assertEqual(read_gray(path), read_gray(TEST_TEXTURE))

    def test_test_asset_wraps(self):
        rows = read_gray(TEST_TEXTURE)
        self.assertEqual((len(rows), len(rows[0])), (256, 256))
        inside = max(max_step(rows[y], rows[y + 1]) for y in range(len(rows) - 1))
        self.assertLessEqual(max_step(rows[-1], rows[0]), inside)
        columns = list(zip(*rows))
        inside = max(max_step(columns[x], columns[x + 1]) for x in range(len(columns) - 1))
        self.assertLessEqual(max_step(columns[-1], columns[0]), inside)


if __name__ == "__main__":
    boxtools.report.main("noise_texture", [NoiseTextureTests])
