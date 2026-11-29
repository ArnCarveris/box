#!/usr/bin/env python3
import math
import os

from PIL import Image, ImageDraw, ImageFilter

OUT = os.path.dirname(os.path.abspath(__file__))
SS = 2

RED = (156, 44, 32)
DARK = (112, 30, 26)
PINK = (222, 150, 128)
OCHRE = (216, 168, 72)
GREEN = (58, 142, 104)
BLUE = (72, 128, 156)
WHITE = (240, 232, 214)
BLACK = (44, 32, 28)


class Canvas:
    def __init__(self, w, h, bg):
        self.w = w
        self.h = h
        self.image = Image.new("RGB", (w * SS, h * SS), bg)
        self.draw = ImageDraw.Draw(self.image)

    def s(self, v):
        return [c * SS for c in v]

    def rect(self, box, fill, outline=None, width=2):
        self.draw.rectangle(self.s(box), fill=fill, outline=outline, width=width * SS)

    def round(self, box, radius, fill, outline=None, width=2):
        self.draw.rounded_rectangle(self.s(box), radius * SS, fill=fill, outline=outline, width=width * SS)

    def circle(self, x, y, r, fill, outline=BLACK, width=2):
        self.draw.ellipse(self.s([x - r, y - r, x + r, y + r]), fill=fill, outline=outline, width=width * SS)

    def ring(self, x, y, r, fill, inner, core=None):
        self.circle(x, y, r, fill)
        self.circle(x, y, r * 0.55, inner)
        if core:
            self.circle(x, y, r * 0.2, core, outline=None)

    def line(self, points, fill, width):
        flat = [c * SS for p in points for c in p]
        self.draw.line(flat, fill=fill, width=width * SS, joint="curve")

    def polygon(self, points, fill, outline=BLACK):
        self.draw.polygon([(x * SS, y * SS) for x, y in points], fill=fill, outline=outline)

    def save(self, name, wear=True):
        image = self.image.resize((self.w, self.h), Image.LANCZOS)
        if wear:
            noise = Image.effect_noise((self.w, self.h), 26).filter(ImageFilter.GaussianBlur(1.2))
            tint = Image.merge("RGB", [noise, noise, noise])
            image = Image.blend(image, Image.eval(tint, lambda v: min(255, v + 60)), 0.14)
        image.save(os.path.join(OUT, name))


def border(c, y, h, tone=OCHRE, dots=GREEN):
    c.rect([0, y, c.w, y + h], tone, outline=BLACK)
    n = c.w // (h * 2)
    for i in range(n):
        c.ring((i + 0.5) * c.w / n, y + h / 2, h * 0.34, dots, WHITE)


def star(c, x, y, r, fill):
    points = []
    for i in range(10):
        a = math.pi / 2 + i * math.pi / 5
        k = r if i % 2 == 0 else r * 0.45
        points.append((x + math.cos(a) * k, y - math.sin(a) * k))
    c.polygon(points, fill)
    c.circle(x, y, r * 0.22, WHITE)


def shell(c, x, y, r):
    c.draw.pieslice(c.s([x - r, y - r, x + r, y + r]), 180, 360, fill=WHITE, outline=BLACK, width=2 * SS)
    for i in range(1, 5):
        a = math.pi * i / 5
        c.line([(x, y), (x - math.cos(a) * r, y - math.sin(a) * r)], BLACK, 1)


def serpent():
    c = Canvas(1024, 256, RED)
    border(c, 0, 30)
    border(c, 226, 30)
    body = []
    for i in range(0, 1025, 4):
        body.append((i, 128 + math.sin(i / 1024 * math.pi * 4) * 44))
    c.line(body, BLACK, 50)
    c.line(body, GREEN, 44)
    c.line(body, OCHRE, 12)
    for i in range(0, 1024, 32):
        x, y = i, 128 + math.sin(i / 1024 * math.pi * 4) * 44
        slope = math.cos(i / 1024 * math.pi * 4)
        c.line([(x - 6, y - 24 - slope * 4), (x + 10, y - 44 - slope * 4)], GREEN, 6)
        c.line([(x - 6, y + 24 - slope * 4), (x + 10, y + 44 - slope * 4)], BLUE, 6)
    for i in range(4):
        x = 128 + i * 256
        up = i % 2 == 0
        shell(c, x, 196 if up else 84, 22)
        c.ring(x + 128, 76 if up else 180, 15, GREEN, WHITE, RED)
    c.save("mural_serpent.png")


def water():
    c = Canvas(1024, 256, BLUE)
    border(c, 0, 26, RED, OCHRE)
    border(c, 230, 26, RED, OCHRE)
    for row in range(2):
        y = 92 + row * 76
        wave = []
        for i in range(0, 1025, 4):
            wave.append((i, y + math.sin(i / 1024 * math.pi * 16 + row * 1.6) * 12))
        c.line(wave, BLACK, 12)
        c.line(wave, WHITE, 8)
    for i in range(8):
        x = 64 + i * 128
        if i % 2 == 0:
            star(c, x, 128, 30, OCHRE)
        else:
            c.ring(x, 128, 22, GREEN, WHITE, BLACK)
        c.polygon([(x + 64, 60), (x + 72, 80), (x + 64, 88), (x + 56, 80)], WHITE)
        c.polygon([(x + 64, 176), (x + 72, 196), (x + 64, 204), (x + 56, 196)], WHITE)
    c.save("mural_water.png")


def fret():
    c = Canvas(1024, 256, WHITE)
    c.rect([0, 0, 1024, 256], WHITE)
    border(c, 0, 28, RED, OCHRE)
    border(c, 228, 28, RED, OCHRE)
    n = 8
    w = 1024 / n
    for i in range(n):
        x = i * w
        tone = RED if i % 2 == 0 else GREEN
        steps = [(x + 8, 216), (x + 8, 176), (x + 36, 176), (x + 36, 136), (x + 64, 136), (x + 64, 96),
                 (x + 92, 96), (x + 92, 56), (x + w - 8, 56), (x + w - 8, 216)]
        c.polygon(steps, tone)
        c.line([(x + 62, 190), (x + 100, 190), (x + 100, 150), (x + 82, 150), (x + 82, 170)], WHITE, 7)
    c.save("mural_fret.png")


def storm_god():
    c = Canvas(512, 512, RED)
    c.rect([0, 0, 512, 512], RED)
    c.rect([10, 10, 502, 502], None, outline=OCHRE, width=10)
    for i in range(9):
        c.ring(40 + i * 54, 40, 15, GREEN, WHITE)
        c.ring(40 + i * 54, 472, 15, GREEN, WHITE)
    for i in range(7):
        x = 106 + i * 50
        c.polygon([(x - 18, 150), (x, 70 - (3 - abs(i - 3)) * 8), (x + 18, 150)], GREEN if i % 2 else BLUE)
    c.round([86, 140, 426, 190], 10, OCHRE, outline=BLACK, width=3)
    for i in range(5):
        c.ring(126 + i * 65, 165, 16, WHITE, RED)
    c.round([110, 190, 402, 400], 30, PINK, outline=BLACK, width=3)
    for x in (190, 322):
        c.circle(x, 262, 50, WHITE, width=3)
        c.circle(x, 262, 34, BLUE, width=3)
        c.circle(x, 262, 13, BLACK, outline=None)
    c.polygon([(256, 250), (282, 322), (230, 322)], OCHRE)
    c.round([150, 334, 362, 372], 16, DARK, outline=BLACK, width=3)
    for i in range(5):
        x = 176 + i * 40
        c.polygon([(x - 13, 366), (x + 13, 366), (x + 6, 420), (x - 6, 420)], WHITE)
    for x in (64, 448):
        c.ring(x, 280, 32, OCHRE, GREEN, WHITE)
        c.polygon([(x - 16, 318), (x + 16, 318), (x + 8, 400), (x - 8, 400)], GREEN)
    c.save("mural_storm_god.png")


def birds():
    c = Canvas(1024, 256, DARK)
    border(c, 0, 28, OCHRE, RED)
    border(c, 228, 28, OCHRE, RED)
    for i in range(4):
        x = 128 + i * 256
        tone = GREEN if i % 2 == 0 else OCHRE
        c.draw.ellipse(c.s([x - 62, 96, x + 40, 176]), fill=tone, outline=BLACK, width=3 * SS)
        c.circle(x + 52, 104, 28, tone, width=3)
        c.circle(x + 60, 98, 9, WHITE)
        c.circle(x + 62, 98, 3, BLACK, outline=None)
        c.polygon([(x + 76, 104), (x + 112, 114), (x + 76, 122)], OCHRE if i % 2 == 0 else WHITE)
        for k in range(4):
            c.line([(x - 50, 120 + k * 12), (x - 110, 96 + k * 26)], PINK if k % 2 else BLUE, 8)
        for k in range(3):
            c.line([(x - 26 + k * 22, 112), (x - 12 + k * 22, 156)], BLACK, 2)
        c.line([(x - 4, 174), (x - 8, 204)], OCHRE, 6)
        c.line([(x + 14, 174), (x + 18, 204)], OCHRE, 6)
        c.ring(x + 128, 70, 13, PINK, WHITE)
        c.ring(x + 128, 190, 13, PINK, WHITE)
        c.line([(x + 128, 96), (x + 128, 164)], PINK, 6)
    c.save("mural_birds.png")


def discs(name, bg, ring, core):
    c = Canvas(1024, 256, bg)
    c.rect([0, 0, 1024, 22], WHITE, outline=BLACK)
    c.rect([0, 234, 1024, 256], WHITE, outline=BLACK)
    c.rect([0, 26, 1024, 34], ring)
    c.rect([0, 222, 1024, 230], ring)
    for i in range(4):
        x = 128 + i * 256
        c.circle(x, 128, 70, ring, width=3)
        c.circle(x, 128, 50, WHITE, width=3)
        c.circle(x, 128, 30, core, width=3)
        c.circle(x, 128, 10, WHITE, outline=None)
        for k in range(4):
            a = math.pi / 4 + k * math.pi / 2
            px = x + math.cos(a) * 84
            py = 128 + math.sin(a) * 84
            c.polygon([(px - 9, py), (px, py - 9), (px + 9, py), (px, py + 9)], WHITE)
        c.polygon([(x + 128, 70), (x + 146, 128), (x + 128, 186), (x + 110, 128)], ring)
        c.circle(x + 128, 128, 9, WHITE)
    c.save(name)


def jaguars():
    c = Canvas(1024, 256, RED)
    border(c, 0, 28, OCHRE, GREEN)
    border(c, 228, 28, OCHRE, GREEN)
    for i in range(4):
        x = 128 + i * 256
        tone = OCHRE if i % 2 == 0 else PINK
        c.draw.ellipse(c.s([x - 78, 92, x + 44, 156]), fill=tone, outline=BLACK, width=3 * SS)
        c.circle(x + 60, 100, 32, tone, width=3)
        c.polygon([(x + 40, 76), (x + 48, 54), (x + 62, 72)], tone)
        c.polygon([(x + 66, 70), (x + 80, 52), (x + 86, 76)], tone)
        c.circle(x + 68, 94, 8, WHITE)
        c.circle(x + 70, 94, 3, BLACK, outline=None)
        c.rect([x + 70, 108, x + 96, 120], WHITE, outline=BLACK)
        for k in range(3):
            c.polygon([(x + 74 + k * 8, 120), (x + 78 + k * 8, 132), (x + 82 + k * 8, 120)], WHITE)
        for k in range(4):
            lx = x - 60 + k * 30
            c.rect([lx, 150, lx + 12, 196], tone, outline=BLACK)
            c.rect([lx - 4, 190, lx + 18, 200], WHITE, outline=BLACK)
        tail = [(x - 76, 118), (x - 104, 100), (x - 112, 74), (x - 98, 58)]
        c.line(tail, BLACK, 14)
        c.line(tail, tone, 9)
        for k in range(7):
            sx = x - 56 + (k % 4) * 26 + (k // 4) * 12
            sy = 108 + (k // 4) * 24
            c.circle(sx, sy, 7, BLACK, outline=None)
            c.circle(sx, sy, 3, tone, outline=None)
        c.ring(x + 128, 74, 13, GREEN, WHITE)
        c.polygon([(x + 128, 110), (x + 140, 150), (x + 128, 190), (x + 116, 150)], GREEN)
    c.save("mural_jaguar.png")


def volute(c, x, y, r, tone, flip=1):
    pts = []
    for i in range(40):
        a = i / 39 * math.pi * 2.6
        k = r * (1 - i / 52)
        pts.append((x + flip * math.cos(a) * k, y - math.sin(a) * k))
    c.line(pts, BLACK, 13)
    c.line(pts, tone, 8)


def frieze_scroll():
    c = Canvas(1024, 256, RED)
    c.rect([0, 0, 1024, 256], RED)
    border(c, 0, 30, OCHRE, RED)
    border(c, 226, 30, OCHRE, RED)
    for i in range(8):
        x = 64 + i * 128
        tone = PINK if i % 2 == 0 else OCHRE
        volute(c, x, 128, 58, tone, 1 if i % 2 == 0 else -1)
        c.ring(x + 64, 64, 12, GREEN, WHITE)
        c.ring(x + 64, 192, 12, GREEN, WHITE)
    c.save("frieze_scroll.png")


def frieze_drops():
    c = Canvas(1024, 256, BLUE)
    c.rect([0, 0, 1024, 256], BLUE)
    border(c, 0, 26, RED, WHITE)
    border(c, 230, 26, RED, WHITE)
    wave = [(x, 128 + math.sin(x / 1024 * math.pi * 16) * 34) for x in range(0, 1025, 8)]
    c.line(wave, BLACK, 26)
    c.line(wave, GREEN, 20)
    c.line(wave, WHITE, 5)
    for i in range(8):
        x = 32 + i * 128
        up = i % 2 == 0
        y = 176 if up else 80
        c.draw.ellipse(c.s([x - 22, y - 13, x + 22, y + 13]), fill=WHITE, outline=BLACK, width=3 * SS)
        c.circle(x, y, 8, BLACK, outline=None)
        x2 = x + 64
        y2 = 84 if up else 172
        c.polygon([(x2, y2 - 22), (x2 + 13, y2 + 8), (x2, y2 + 20), (x2 - 13, y2 + 8)], OCHRE)
    c.save("frieze_drops.png")


def dado():
    c = Canvas(1024, 256, DARK)
    c.rect([0, 0, 1024, 256], DARK)
    c.rect([0, 0, 1024, 16], PINK, outline=BLACK)
    c.rect([0, 22, 1024, 30], RED)
    c.rect([0, 240, 1024, 256], (70, 22, 20))
    for i in range(8):
        x = 64 + i * 128
        if i % 2 == 0:
            for k in range(4):
                a = math.pi / 4 + k * math.pi / 2
                px = x + math.cos(a) * 30
                py = 132 + math.sin(a) * 30
                c.circle(px, py, 24, RED, outline=PINK, width=3)
            c.circle(x, 132, 16, PINK, outline=BLACK, width=2)
            c.circle(x, 132, 6, DARK, outline=None)
        else:
            c.polygon([(x - 34, 196), (x - 34, 150), (x - 12, 150), (x - 12, 104), (x + 12, 104), (x + 12, 150),
                       (x + 34, 150), (x + 34, 196)], RED, outline=PINK)
            c.polygon([(x, 60), (x + 14, 84), (x, 100), (x - 14, 84)], PINK)
        c.line([(x + 64, 44), (x + 64, 226)], RED, 4)
    c.save("dado_red.png")


def procession():
    c = Canvas(1024, 512, DARK)
    c.rect([0, 0, 1024, 512], DARK)
    border(c, 0, 40, OCHRE, GREEN)
    border(c, 472, 40, OCHRE, GREEN)
    c.rect([0, 44, 1024, 56], PINK)
    c.rect([0, 456, 1024, 468], PINK)
    for i in range(4):
        x = 128 + i * 256
        robe = (OCHRE, PINK, WHITE, GREEN)[i]
        c.polygon([(x - 50, 430), (x - 34, 250), (x + 34, 250), (x + 56, 430)], robe)
        for k in range(4):
            c.line([(x - 44 + k * 4, 300 + k * 36), (x + 44 + k * 3, 300 + k * 36)], RED, 6)
        c.rect([x - 56, 424, x + 62, 444], WHITE, outline=BLACK)
        c.rect([x - 30, 444, x - 6, 458], PINK, outline=BLACK)
        c.rect([x + 12, 444, x + 40, 458], PINK, outline=BLACK)
        c.circle(x + 6, 214, 38, PINK, width=3)
        c.circle(x + 22, 208, 9, WHITE)
        c.circle(x + 24, 208, 3, BLACK, outline=None)
        c.ring(x - 22, 222, 12, GREEN, WHITE)
        c.rect([x - 36, 166, x + 48, 186], OCHRE, outline=BLACK)
        for k in range(7):
            a = math.pi * (0.92 - k * 0.11)
            fx = x - 10 + math.cos(a) * 96
            fy = 176 - math.sin(a) * 96
            c.line([(x - 10 + math.cos(a) * 14, 172 - math.sin(a) * 14), (fx, fy)], BLACK, 16)
            c.line([(x - 10 + math.cos(a) * 14, 172 - math.sin(a) * 14), (fx, fy)], GREEN if k % 2 == 0 else BLUE, 10)
        c.line([(x + 30, 290), (x + 84, 300), (x + 96, 280)], BLACK, 16)
        c.line([(x + 30, 290), (x + 84, 300), (x + 96, 280)], PINK, 10)
        c.rect([x + 82, 300, x + 110, 352], OCHRE, outline=BLACK)
        volute(c, x + 86, 196, 26, WHITE)
        star(c, x + 128, 110, 22, WHITE)
        c.polygon([(x + 128, 380), (x + 142, 410), (x + 128, 440), (x + 114, 410)], GREEN)
    c.save("mural_procession.png")


def pottery():
    c = Canvas(256, 256, (196, 112, 64))
    c.rect([0, 0, 256, 256], (196, 112, 64))
    for y in (70, 78, 150, 158):
        c.rect([0, y, 256, y + 3], (150, 78, 44))
    for i in range(8):
        c.line([(i * 32 + 4, 96), (i * 32 + 16, 132), (i * 32 + 28, 96)], (150, 78, 44), 3)
    c.save("pot_orange.png")

    c = Canvas(256, 256, (232, 222, 200))
    c.rect([0, 0, 256, 256], (232, 222, 200))
    c.rect([0, 40, 256, 60], RED, outline=BLACK)
    c.rect([0, 150, 256, 170], RED, outline=BLACK)
    c.rect([0, 64, 256, 146], (64, 150, 140))
    for i in range(4):
        x = 32 + i * 64
        c.circle(x, 105, 24, WHITE, width=2)
        c.circle(x, 105, 12, RED, width=2)
        c.polygon([(x + 32, 80), (x + 42, 105), (x + 32, 130), (x + 22, 105)], OCHRE)
    c.rect([0, 176, 256, 182], BLACK)
    c.save("pot_painted.png")

    c = Canvas(256, 256, (88, 58, 44))
    c.rect([0, 0, 256, 256], (88, 58, 44))
    c.rect([0, 120, 256, 150], (140, 52, 36))
    for i in range(16):
        c.rect([i * 16 + 2, 80, i * 16 + 8, 112], (60, 38, 30))
    c.rect([0, 154, 256, 158], (200, 170, 130))
    c.save("pot_brown.png")


def cloth():
    for name, a, b in (("cloth_red.png", (170, 52, 40), WHITE), ("cloth_ochre.png", (212, 166, 76), DARK),
                       ("cloth_blue.png", (72, 118, 150), WHITE)):
        c = Canvas(256, 256, a)
        c.rect([0, 0, 256, 256], a)
        for i in range(8):
            c.rect([0, i * 32 + 12, 256, i * 32 + 18], b)
        c.rect([0, 0, 256, 10], b)
        c.rect([0, 246, 256, 256], b)
        c.save(name)


if __name__ == "__main__":
    serpent()
    water()
    fret()
    storm_god()
    birds()
    jaguars()
    discs("mural_discs_red.png", RED, GREEN, RED)
    discs("mural_discs_ochre.png", OCHRE, RED, GREEN)
    cloth()
    pottery()
    frieze_scroll()
    frieze_drops()
    dado()
    procession()
