#!/usr/bin/env python3
"""Writes the RGBA image the TextureNodesImage tests in test/gpu/render sample.

The image is committed next to this script; run it again only to change it:
python3 test/assets/textures/graph/gen_image.py. The first row is the top, at v = 0.

image_8x4.png  8 x 4, opaque, every texel another color: the texel of column x and row y is
               (16 + 32 x, 32 + 64 y, 255 - 24 (x + y), 255), which the tests compute too
"""
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "..", "..", "tools"))

import boxtools.png  # noqa: E402


def main():
    path = os.path.join(HERE, "image_8x4.png")
    rows = [bytes(c for x in range(8)
                  for c in (16 + 32 * x, 32 + 64 * y, 255 - 24 * (x + y), 255))
            for y in range(4)]
    boxtools.png.write(path, 8, 4, rows, channels=4)
    print("%s %d bytes" % (os.path.basename(path), os.path.getsize(path)))


main()
