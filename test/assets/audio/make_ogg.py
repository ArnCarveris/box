#!/usr/bin/env python3
"""Writes the Ogg Vorbis files of the Stream tests (test/cpu/audio) and of the browser check
test/integration/web/audio_stream.mjs into this folder.

Usage: python3 test/assets/audio/make_ogg.py

The signals are sines the tests compute again, encoded with tools/ogg_vorbis.py and a codebook
that holds the tone without loss beyond the quantizer:

- one mode of short blocks of 256 frames (both block sizes 256), the window of the spec;
- floor 1 without partitions, a flat floor whose level is the step of the quantizer;
- residue 1 in partitions of 16 bins with two classes, silent or coded, and a codebook of
  4096 entries of 12 bits that holds the integers -2048..2047, without a dead zone;
- the forward MDCT that the inverse MDCT of the decoders inverts, so the quantizer is the only
  loss: a sample is within about 2.5e-3 of the tone.

The granule positions are exact: packet k ends at sample k * 128 and the last page ends at the
length of the tone, so a decoder returns exactly the frames of the tone and a loop of a tone of
whole periods has no seam. corrupt.ogg is an Ogg page that holds no Vorbis stream.

The files are checked in; run the script again after a change and commit what it writes.
"""
import math
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "..", "tools"))
import ogg_vorbis  # noqa: E402

BOOK = ogg_vorbis.Codebook.fixed(4096, 12)


def ogg(name, signal, rate, serial):
    data, _, _ = ogg_vorbis.encode(signal, rate, None, serial, BOOK, 0, b"box make_ogg.py")
    with open(os.path.join(HERE, name), "wb") as f:
        f.write(data)


def sine(frequency, rate, frames, level):
    return [level * math.sin(2 * math.pi * frequency * i / rate) for i in range(frames)]


def main():
    # 120 whole periods of 480 Hz in 0.25 s, so the loop has no seam
    ogg("tone.ogg", sine(480, 48000, 12000, 0.5), 48000, 0x626f7801)
    # 120 periods of 960 Hz in 0.125 s, the other path of change_path
    ogg("tone_960.ogg", sine(960, 48000, 6000, 0.25), 48000, 0x626f7802)
    # An Ogg page whose packet is no Vorbis header
    junk = bytes((i * 37 + 11) & 0xFF for i in range(30))
    with open(os.path.join(HERE, "corrupt.ogg"), "wb") as f:
        f.write(ogg_vorbis.page([junk], 0, 0, 2, 0x626f7803) + bytes(range(256)) * 4)


if __name__ == "__main__":
    main()
