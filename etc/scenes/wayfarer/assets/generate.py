#!/usr/bin/env python3
import math
import os

import numpy as np
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
ICONS = os.path.join(HERE, "icons")
RNG = np.random.default_rng(2291)


def write(path, text):
    with open(os.path.join(HERE, path), "w") as f:
        f.write(text)


def svg(w, h, body, defs=""):
    return ('<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 %d %d" width="%d" height="%d">'
            '<defs>%s</defs>%s</svg>\n' % (w, h, w, h, defs, body))


def polar(cx, cy, r, a):
    return cx + r * math.cos(a), cy + r * math.sin(a)


def tick(cx, cy, r0, r1, a, width, opacity=1):
    x0, y0 = polar(cx, cy, r0, a)
    x1, y1 = polar(cx, cy, r1, a)
    return ('<line x1="%.2f" y1="%.2f" x2="%.2f" y2="%.2f" stroke="#fff" stroke-width="%.2f" '
            'opacity="%.3f"/>' % (x0, y0, x1, y1, width, opacity))


def ring(cx, cy, r, width, opacity=1, dash=None):
    d = ' stroke-dasharray="%s"' % dash if dash else ""
    return ('<circle cx="%.2f" cy="%.2f" r="%.2f" fill="none" stroke="#fff" stroke-width="%.2f" '
            'opacity="%.3f"%s/>' % (cx, cy, r, width, opacity, d))


def arc(cx, cy, r, a0, a1, width, opacity=1, cap="butt"):
    x0, y0 = polar(cx, cy, r, a0)
    x1, y1 = polar(cx, cy, r, a1)
    large = 1 if a1 - a0 > math.pi else 0
    return ('<path d="M%.2f %.2f A%.2f %.2f 0 %d 1 %.2f %.2f" fill="none" stroke="#fff" '
            'stroke-width="%.2f" stroke-linecap="%s" opacity="%.3f"/>'
            % (x0, y0, r, r, large, x1, y1, width, cap, opacity))


def band(cx, cy, r0, r1, a0, a1, fill="#fff", opacity=1):
    p0, p1 = polar(cx, cy, r1, a0), polar(cx, cy, r1, a1)
    p2, p3 = polar(cx, cy, r0, a1), polar(cx, cy, r0, a0)
    large = 1 if a1 - a0 > math.pi else 0
    return ('<path d="M%.2f %.2f A%.2f %.2f 0 %d 1 %.2f %.2f L%.2f %.2f A%.2f %.2f 0 %d 0 %.2f %.2f Z" '
            'fill="%s" opacity="%.3f"/>' % (p0[0], p0[1], r1, r1, large, p1[0], p1[1], p2[0], p2[1],
                                            r0, r0, large, p3[0], p3[1], fill, opacity))


def poly(points, fill="#fff", opacity=1, stroke=None, width=1):
    s = ' stroke="%s" stroke-width="%.2f" stroke-linejoin="round"' % (stroke, width) if stroke else ""
    return '<polygon points="%s" fill="%s" opacity="%.3f"%s/>' % (
        " ".join("%.2f,%.2f" % p for p in points), fill, opacity, s)


def path(d, fill="none", stroke="#fff", width=1, opacity=1):
    return ('<path d="%s" fill="%s" stroke="%s" stroke-width="%.2f" stroke-linejoin="round" '
            'stroke-linecap="round" opacity="%.3f"/>' % (d, fill, stroke, width, opacity))


def corona():
    c, b = 256, []
    rng = np.random.default_rng(5)
    for i in range(72):
        a = i / 72 * math.tau + rng.random() * .05
        length = 70 + rng.random() ** 2 * 170
        width = .8 + rng.random() * 2.2
        b.append(tick(c, c, 40, min(250, 40 + length), a, width, .15 + rng.random() * .45))
    return svg(512, 512, "".join(b))


def dashes():
    c, b = 256, []
    for i in range(64):
        a0 = i / 64 * math.tau
        b.append(arc(c, c, 248, a0, a0 + math.tau / 64 * .55, 3, .9))
    for i in range(4):
        a0 = i / 4 * math.tau - .18
        b.append(arc(c, c, 238, a0, a0 + .36, 4, 1))
    return svg(512, 512, "".join(b))


def reticle():
    c, b = 128, []
    for i in range(4):
        a = i * math.pi / 2 + math.pi / 4
        b.append(arc(c, c, 110, a - .42, a + .42, 7, 1))
        x0, y0 = polar(c, c, 96, a)
        x1, y1 = polar(c, c, 124, a)
        b.append('<line x1="%.1f" y1="%.1f" x2="%.1f" y2="%.1f" stroke="#fff" stroke-width="5"/>' %
                 (x0, y0, x1, y1))
    return svg(256, 256, "".join(b))


def station():
    c, b = 128, []
    hexa = [polar(c, c, 46, i * math.pi / 3 + math.pi / 6) for i in range(6)]
    b.append(ring(c, c, 92, 6, .9))
    b.append(ring(c, c, 104, 2, .5, "6 10"))
    for i in range(3):
        a = i * math.tau / 3 - math.pi / 2
        x0, y0 = polar(c, c, 46, a)
        x1, y1 = polar(c, c, 92, a)
        b.append('<line x1="%.1f" y1="%.1f" x2="%.1f" y2="%.1f" stroke="#fff" stroke-width="9"/>' %
                 (x0, y0, x1, y1))
    b.append(poly(hexa, opacity=1))
    b.append(poly([polar(c, c, 22, i * math.pi / 3) for i in range(6)], fill="#000", opacity=.55))
    return svg(256, 256, "".join(b))


def gate():
    c, b = 128, []
    b.append(ring(c, c, 78, 13, 1))
    b.append(ring(c, c, 60, 2.5, .6))
    for i in range(4):
        a = i * math.pi / 2 + math.pi / 4
        p = [polar(c, c, 70, a - .2), polar(c, c, 116, a - .1), polar(c, c, 116, a + .1),
             polar(c, c, 70, a + .2)]
        b.append(poly(p))
    for i in range(16):
        a0 = i / 16 * math.tau
        b.append(arc(c, c, 48, a0, a0 + .2, 3, .7))
    return svg(256, 256, "".join(b))


def derelict():
    b = [path("M60 150 L110 84 L150 70 L176 96 L160 120 L196 160 L160 186 L132 160 L100 190 Z",
              fill="#fff", stroke="#fff", width=4),
         path("M110 84 L132 160 M150 70 L160 120", stroke="#000", width=5, opacity=.55),
         path("M40 120 L64 112 M200 90 L216 76 M188 200 L208 214 M70 196 L52 210", width=5, opacity=.8)]
    return svg(256, 256, "".join(b))


def anomaly():
    c, b = 128, []
    for k in range(3):
        pts = []
        for i in range(80):
            t = i / 79
            r = 10 + t * 100
            a = k * math.tau / 3 + t * 4.2
            pts.append(polar(c, c, r, a))
        d = "M" + " L".join("%.1f %.1f" % p for p in pts)
        b.append(path(d, width=7 - k * 1.2, opacity=.95 - k * .15))
    b.append('<circle cx="128" cy="128" r="14" fill="#fff"/>')
    return svg(256, 256, "".join(b))


def hex_grid():
    b = []
    r = 40
    w = math.sqrt(3) * r
    for row in range(-1, 9):
        for col in range(-1, 9):
            cx = col * w + (row % 2) * w / 2
            cy = row * r * 1.5
            pts = [polar(cx, cy, r, i * math.pi / 3 + math.pi / 6) for i in range(6)]
            b.append(poly(pts, fill="none", stroke="#fff", width=1, opacity=.5))
    size_w, size_h = int(w * 4), int(r * 6)
    return ('<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 %d %d" width="%d" height="%d">%s</svg>\n'
            % (size_w, size_h, size_w * 2, size_h * 2, "".join(b)))


def fbm(width, height, base, octaves, seed, gain=.55):
    rng = np.random.default_rng(seed)
    total = np.zeros((height, width), np.float32)
    amp, norm, cells = 1.0, 0.0, base
    for _ in range(octaves):
        grid = rng.random((max(2, int(cells * height / width)) + 2, cells + 2), dtype=np.float32)
        layer = np.asarray(Image.fromarray(grid).resize((width, height), Image.BICUBIC), np.float32)
        total += layer * amp
        norm += amp
        amp *= gain
        cells *= 2
    return total / norm


def warp(field, dx, dy, amount):
    h, w = field.shape
    ys, xs = np.mgrid[0:h, 0:w]
    sx = np.clip(xs + (dx - .5) * amount, 0, w - 1).astype(np.int32)
    sy = np.clip(ys + (dy - .5) * amount, 0, h - 1).astype(np.int32)
    return field[sy, sx]


def smooth(a, b, x):
    t = np.clip((x - a) / (b - a), 0, 1)
    return t * t * (3 - 2 * t)


def nebula():
    w, h = 1920, 1080
    dx = fbm(w, h, 4, 5, 31)
    dy = fbm(w, h, 4, 5, 32)
    base = warp(fbm(w, h, 3, 7, 41), dx, dy, 1000)
    wisps = warp(fbm(w, h, 6, 7, 42), dy, dx, 700)
    dust = warp(fbm(w, h, 5, 6, 43), dx, dy, 400)
    ys, xs = np.mgrid[0:h, 0:w].astype(np.float32)
    nx, ny = xs / w - .5, (ys / h - .5) * h / w
    river = np.exp(-((ny - nx * .42 + .02) ** 2) * 22)
    cloud = smooth(.46, .86, base) * (.12 + .95 * river)
    veil = smooth(.48, .78, wisps) * (.2 + .9 * river)
    lanes = smooth(.55, .7, dust)
    img = np.zeros((h, w, 3), np.float32)
    img[..., 0] = .006
    img[..., 1] = .014
    img[..., 2] = .030
    img += cloud[..., None] * np.array([.02, .16, .24], np.float32)
    img += veil[..., None] * np.array([.22, .06, .30], np.float32) * .5
    img += (cloud * veil)[..., None] * np.array([.10, .55, .55], np.float32) * .6
    img *= (1 - lanes * .65)[..., None]
    rng = np.random.default_rng(91)
    count = 7000
    px = rng.integers(0, w, count)
    py = rng.integers(0, h, count)
    bright = rng.random(count) ** 6
    tint = np.stack([.75 + .25 * rng.random(count), .85 + .15 * rng.random(count), .95 + .05 * rng.random(count)], 1)
    for i in range(count):
        img[py[i], px[i]] += tint[i] * (.08 + bright[i] * .9)
    for i in rng.integers(0, count, 120):
        x, y, v = px[i], py[i], .3 + .7 * rng.random()
        radius = rng.integers(3, 7)
        x0, x1, y0, y1 = max(x - radius, 0), min(x + radius + 1, w), max(y - radius, 0), min(y + radius + 1, h)
        gy, gx = np.mgrid[y0:y1, x0:x1]
        d2 = (gx - x) ** 2 + (gy - y) ** 2
        img[y0:y1, x0:x1] += (np.exp(-d2 / (radius * .5) ** 2) * v)[..., None] * tint[i]
    img *= .34
    img = np.clip(img, 0, 1) ** (1 / 2.2)
    img += (RNG.random(img.shape, dtype=np.float32) - .5) * 1.6 / 255
    out = (np.clip(img, 0, 1) * 255 + .5).astype(np.uint8)
    Image.fromarray(out).save(os.path.join(HERE, "nebula.jpg"), quality=88, optimize=True)


def halo():
    n = 256
    ys, xs = np.mgrid[0:n, 0:n].astype(np.float32)
    d = np.sqrt((xs - n / 2 + .5) ** 2 + (ys - n / 2 + .5) ** 2) / (n / 2)
    falloff = np.clip(1 - d, 0, 1) ** 2.4
    falloff = falloff * .75 + np.exp(-d * d * 22) * .25
    v = (falloff * 255 + RNG.random(falloff.shape) * .9).clip(0, 255).astype(np.uint8)
    rgba = np.dstack([np.full_like(v, 255), np.full_like(v, 255), np.full_like(v, 255), v])
    Image.fromarray(rgba, "RGBA").save(os.path.join(HERE, "halo.png"), optimize=True)


def cloud():
    n = 256
    f = fbm(n, n, 3, 5, 77)
    ys, xs = np.mgrid[0:n, 0:n].astype(np.float32)
    d = np.sqrt((xs - n / 2) ** 2 + (ys - n / 2) ** 2) / (n / 2)
    mask = np.clip(1 - d, 0, 1) ** 1.6
    v = smooth(.3, .85, f * .6 + mask * .55) * mask
    a = (v * 255 + RNG.random(v.shape) * .9).clip(0, 255).astype(np.uint8)
    w = np.full_like(a, 255)
    Image.fromarray(np.dstack([w, w, w, a]), "RGBA").save(os.path.join(HERE, "cloud.png"), optimize=True)


def vignette():
    w, h = 480, 270
    ys, xs = np.mgrid[0:h, 0:w].astype(np.float32)
    nx, ny = (xs + .5) / w * 2 - 1, (ys + .5) / h * 2 - 1
    d = np.sqrt(nx * nx * .85 + ny * ny * 1.05)
    v = smooth(.6, 1.35, d) ** 1.3 * .9
    a = (v * 255 + RNG.random(v.shape) * .9).clip(0, 255).astype(np.uint8)
    z = np.zeros_like(a)
    Image.fromarray(np.dstack([z, z, z, a]), "RGBA").save(os.path.join(HERE, "vignette.png"), optimize=True)



def ring_ticks():
    c = 256
    body = ""
    for i in range(120):
        a = i * math.pi * 2 / 120
        major = i % 10 == 0
        body += tick(c, c, 236 if major else 244, 254, a, 3 if major else 1.6, 1 if major else 0.6)
    body += ring(c, c, 226, 1.5, 0.5)
    body += ring(c, c, 220, 1, 0.25, dash="4 8")
    return svg(512, 512, body)


def membrane():
    size = 512
    yy, xx = np.mgrid[0:size, 0:size].astype(np.float32)
    u = (xx + 0.5) / size * 2 - 1
    v = (yy + 0.5) / size * 2 - 1
    r = np.sqrt(u * u + v * v)
    rng = np.random.default_rng(77)
    pts = []
    for ring_r, count in ((0.0, 1), (0.22, 7), (0.42, 13), (0.6, 19), (0.75, 25), (0.86, 31), (0.97, 37)):
        for i in range(count):
            a = (i + rng.uniform(-0.3, 0.3)) / count * math.tau + ring_r * 3
            rr = ring_r + rng.uniform(-0.03, 0.03)
            pts.append((rr * math.cos(a), rr * math.sin(a)))
    pts = np.array(pts, np.float32)
    d = np.sqrt((u[..., None] - pts[:, 0]) ** 2 + (v[..., None] - pts[:, 1]) ** 2)
    d.sort(axis=-1)
    gap = d[..., 1] - d[..., 0]
    cells = np.exp(-(gap / 0.012) ** 2)
    body = np.clip(r / 0.9, 0, 1) ** 4 * (r < 0.9)
    rim = np.exp(-((r - 0.9) / 0.016) ** 2)
    outer = np.exp(-np.maximum(r - 0.9, 0) / 0.035) * (r >= 0.9)
    cells *= (0.25 + 0.75 * np.clip(r / 0.9, 0, 1) ** 2) * (r < 0.905)
    ang = np.arctan2(v, u)
    glint = np.clip(1 - np.abs(ang + 2.2) / 0.7, 0, 1) ** 2 * np.exp(-((r - 0.84) / 0.05) ** 2)
    a = np.clip(body * 0.4 + rim * 0.85 + outer * 0.35 + cells * 0.3 + glint * 0.45, 0, 1)
    img = np.zeros((size, size, 4), np.uint8)
    img[..., 0:3] = 255
    img[..., 3] = (a * 255).astype(np.uint8)
    Image.fromarray(img, "RGBA").save(os.path.join(HERE, "membrane.png"))


def lens():
    size = 512
    yy, xx = np.mgrid[0:size, 0:size].astype(np.float32)
    u = (xx + 0.5) / size * 2 - 1
    v = (yy + 0.5) / size * 2 - 1
    r = np.sqrt(u * u + v * v)
    inside = np.clip((0.94 - r) / 0.01, 0, 1)
    depth = 0.55 + 0.45 * np.clip(r / 0.94, 0, 1) ** 2
    base = np.stack([6 * depth, 12 * depth, 22 * depth], -1)
    rim = np.exp(-((r - 0.93) / 0.018) ** 2)
    ang = np.arctan2(v, u)
    spec = np.clip(1 - np.abs(ang + 2.3) / 0.75, 0, 1) ** 1.5 * np.exp(-((r - 0.8) / 0.07) ** 2)
    low = np.clip(1 - np.abs(ang - 0.9) / 0.9, 0, 1) * np.exp(-((r - 0.86) / 0.05) ** 2)
    col = base + rim[..., None] * np.array([120, 150, 170]) + spec[..., None] * np.array([150, 170, 190]) \
        + low[..., None] * np.array([40, 55, 70])
    a = np.clip(inside * 0.86 + rim * 0.9, 0, 1)
    img = np.zeros((size, size, 4), np.uint8)
    img[..., 0:3] = np.clip(col, 0, 255).astype(np.uint8)
    img[..., 3] = (a * 255).astype(np.uint8)
    Image.fromarray(img, "RGBA").save(os.path.join(HERE, "lens.png"))


def main():
    os.makedirs(ICONS, exist_ok=True)
    write("corona.svg", corona())
    write("dashes.svg", dashes())
    write("reticle.svg", reticle())
    write("hex_grid.svg", hex_grid())
    write("icons/station.svg", station())
    write("icons/gate.svg", gate())
    write("icons/derelict.svg", derelict())
    write("icons/anomaly.svg", anomaly())
    write("ring_ticks.svg", ring_ticks())
    membrane()
    lens()
    nebula()
    halo()
    cloud()
    vignette()


if __name__ == "__main__":
    main()
