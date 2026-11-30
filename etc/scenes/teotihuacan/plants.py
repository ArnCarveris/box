#!/usr/bin/env python3
import math
import os
import random

OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "plants.flecs")


class Mesh:
    def __init__(self):
        self.parts = {}
        self.part = "leaf"

    def tri(self, a, b, c, color):
        vertices, indices = self.parts.setdefault(self.part, ([], []))
        for p in (a, b, c):
            indices.append(len(vertices))
            vertices.append(p)

    def quad(self, a, b, c, d, color):
        self.tri(a, b, c, color)
        self.tri(a, c, d, color)

    def tube(self, a, b, ra, rb, sides, color):
        ax = sub(b, a)
        n = norm(ax)
        u = norm(cross(n, (0.3, 0.1, 0.9)))
        v = cross(n, u)
        ring_a = []
        ring_b = []
        for i in range(sides):
            t = i * 2 * math.pi / sides
            d = add(scale(u, math.cos(t)), scale(v, math.sin(t)))
            ring_a.append(add(a, scale(d, ra)))
            ring_b.append(add(b, scale(d, rb)))
        for i in range(sides):
            j = (i + 1) % sides
            self.quad(ring_a[i], ring_a[j], ring_b[j], ring_b[i], color)

    def blob(self, center, radius, squash, color, rng, tone=0.12):
        t = (1 + 5 ** 0.5) / 2
        points = [(-1, t, 0), (1, t, 0), (-1, -t, 0), (1, -t, 0), (0, -1, t), (0, 1, t), (0, -1, -t),
                  (0, 1, -t), (t, 0, -1), (t, 0, 1), (-t, 0, -1), (-t, 0, 1)]
        faces = [(0, 11, 5), (0, 5, 1), (0, 1, 7), (0, 7, 10), (0, 10, 11), (1, 5, 9), (5, 11, 4),
                 (11, 10, 2), (10, 7, 6), (7, 1, 8), (3, 9, 4), (3, 4, 2), (3, 2, 6), (3, 6, 8),
                 (3, 8, 9), (4, 9, 5), (2, 4, 11), (6, 2, 10), (8, 6, 7), (9, 8, 1)]
        points = [norm(p) for p in points]
        points = [scale(p, 1 + (rng.random() - 0.5) * 0.3) for p in points]
        for f in faces:
            a, b, c = [add(center, (points[i][0] * radius, points[i][1] * radius * squash,
                                    points[i][2] * radius)) for i in f]
            self.tri(a, b, c, color)

    def write_part(self, f, indent, part, color, extra):
        vertices, indices = self.parts[part]
        pad = " " * indent
        f.write(pad + "Mesh3: {\n" + pad + "  vertices: [\n")
        rows = ["{%.3f, %.3f, %.3f}" % v for v in vertices]
        for i in range(0, len(rows), 6):
            f.write(pad + "    " + ", ".join(rows[i:i + 6]) + ("," if i + 6 < len(rows) else "") + "\n")
        f.write(pad + "  ],\n" + pad + "  indices: [\n")
        idx = [str(i) for i in indices]
        for i in range(0, len(idx), 30):
            f.write(pad + "    " + ", ".join(idx[i:i + 30]) + ("," if i + 30 < len(idx) else "") + "\n")
        f.write(pad + "  ]\n" + pad + "}\n")
        f.write(pad + "Rgb: {%d, %d, %d}\n" % color)
        for line in extra:
            f.write(pad + line + "\n")

    def write(self, f, name, colors, extra):
        parts = sorted(self.parts.keys(), reverse=True)
        f.write("  prefab %s {\n" % name)
        self.write_part(f, 4, parts[0], colors[parts[0]], extra)
        for part in parts[1:]:
            f.write("\n    %s {\n      Position: {0, 0, 0}\n" % part)
            self.write_part(f, 6, part, colors[part], extra)
            f.write("    }\n")
        f.write("  }\n\n")


def add(a, b):
    return (a[0] + b[0], a[1] + b[1], a[2] + b[2])


def sub(a, b):
    return (a[0] - b[0], a[1] - b[1], a[2] - b[2])


def scale(a, k):
    return (a[0] * k, a[1] * k, a[2] * k)


def cross(a, b):
    return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])


def norm(a):
    length = math.sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2])
    return (a[0] / length, a[1] / length, a[2] / length)


def leaf(m, base, direction, up, length, width, droop, color, rng, steps=3):
    side = norm(cross(direction, up))
    prev_l = add(base, scale(side, -width * 0.5))
    prev_r = add(base, scale(side, width * 0.5))
    for i in range(1, steps + 1):
        t = i / steps
        along = add(scale(direction, length * t), scale(up, length * (t * (1 - droop * t))))
        w = width * (1 - t) * (0.55 + 0.45 * (1 - t)) if i < steps else 0
        center = add(base, along)
        k = 1 + (rng.random() - 0.5) * 0.2
        shade = tuple(max(0, min(255, int(c * k))) for c in color)
        if w > 0:
            cur_l = add(center, scale(side, -w * 0.5))
            cur_r = add(center, scale(side, w * 0.5))
            m.quad(prev_l, prev_r, cur_r, cur_l, shade)
            prev_l, prev_r = cur_l, cur_r
        else:
            m.tri(prev_l, prev_r, center, shade)


def agave(seed):
    rng = random.Random(seed)
    m = Mesh()
    for ring, (count, tilt, length) in enumerate(((7, 0.35, 0.95), (6, 0.9, 1.15), (5, 1.6, 1.0))):
        for i in range(count):
            a = i * 2 * math.pi / count + ring * 0.5 + rng.random() * 0.3
            d = (math.cos(a) * math.cos(tilt), 0, math.sin(a) * math.cos(tilt))
            k = length * (0.85 + rng.random() * 0.3)
            leaf(m, (math.cos(a) * 0.06, 0.05, math.sin(a) * 0.06), d, (0, math.sin(tilt), 0), k, 0.22, 0.28,
                 (104, 142, 124), rng)
    return m


def nopal(seed):
    rng = random.Random(seed)
    m = Mesh()

    def pad(center, yaw, w, h, depth):
        right = (math.cos(yaw), 0, math.sin(yaw))
        ring = []
        for i in range(8):
            t = i * 2 * math.pi / 8
            ring.append(add(center, add(scale(right, math.cos(t) * w * 0.5), (0, math.sin(t) * h * 0.5, 0))))
        k = 1 + (rng.random() - 0.5) * 0.25
        shade = (int(92 * k), int(140 * k), int(78 * k))
        for i in range(8):
            m.tri(center, ring[i], ring[(i + 1) % 8], shade)
        top = add(center, (0, h * 0.5, 0))
        if depth > 0:
            for s in range(1 + int(rng.random() * 2)):
                off = (rng.random() - 0.5) * w * 0.7
                c = add(top, add(scale(right, off), (0, h * 0.36, 0)))
                pad(c, yaw + (rng.random() - 0.5) * 1.6, w * 0.82, h * 0.86, depth - 1)
        elif rng.random() < 0.6:
            f = add(top, (0, 0.05, 0))
            m.tri(add(f, scale(right, -0.05)), add(f, scale(right, 0.05)), add(f, (0, 0.1, 0)), (176, 48, 70))

    for i in range(3):
        a = i * 2.1 + rng.random()
        pad((math.cos(a) * 0.25, 0.3, math.sin(a) * 0.25), a + 1.2, 0.42, 0.6, 3)
    return m


def maize(seed):
    rng = random.Random(seed)
    m = Mesh()
    for stalk in range(3):
        a0 = stalk * 2.1 + rng.random()
        base = (math.cos(a0) * 0.22, 0, math.sin(a0) * 0.22)
        h = 1.7 + rng.random() * 0.5
        m.tube(base, add(base, (0, h, 0)), 0.022, 0.012, 3, (126, 150, 70))
        for i in range(6):
            a = i * 2.4 + rng.random()
            y = 0.3 + i * (h - 0.5) / 6
            d = (math.cos(a) * 0.75, 0, math.sin(a) * 0.75)
            leaf(m, add(base, (0, y, 0)), d, (0, 0.6, 0), 0.75, 0.09, 0.9, (86, 138, 58), rng)
        m.tube(add(base, (0, h, 0)), add(base, (0, h + 0.22, 0)), 0.03, 0.005, 3, (196, 170, 96))
    return m


def shrub(seed):
    rng = random.Random(seed)
    m = Mesh()
    for i in range(4):
        a = i * 1.7 + rng.random()
        r = 0.45 + rng.random() * 0.3
        m.blob((math.cos(a) * 0.4, 0.4 + rng.random() * 0.3, math.sin(a) * 0.4), r, 0.75, (96, 118, 66), rng)
    return m


def reeds(seed):
    rng = random.Random(seed)
    m = Mesh()
    for i in range(14):
        a = rng.random() * 6.28
        r = rng.random() * 0.5
        d = (math.cos(a) * 0.18, 0, math.sin(a) * 0.18)
        leaf(m, (math.cos(a) * r, 0, math.sin(a) * r), d, (0, 1, 0), 1.2 + rng.random() * 0.8, 0.07, 0.1,
             (120, 150, 72), rng, steps=2)
    return m


def rows(f, name, items, fmt, per_row):
    f.write("      %s: [\n" % name)
    out = [fmt % v for v in items]
    for i in range(0, len(out), per_row):
        f.write("        " + ", ".join(out[i:i + per_row]) + ("," if i + per_row < len(out) else "") + "\n")
    f.write("      ]")


def cloth(f, name, w, h, nx, ny, kind, sway):
    vertices = []
    normals = []
    uvs = []
    data = []
    indices = []
    for side in (1, -1):
        base = len(vertices)
        for j in range(ny + 1):
            for i in range(nx + 1):
                u = i / nx
                v = j / ny
                if kind == "canopy":
                    vertices.append(((u - 0.5) * w, -0.18 * math.sin(u * math.pi) * math.sin(v * math.pi), (v - 0.5) * h))
                    n = norm((0.18 * math.pi / w * math.cos(u * math.pi) * math.sin(v * math.pi), 1,
                              0.18 * math.pi / h * math.sin(u * math.pi) * math.cos(v * math.pi)))
                    weight = math.sin(v * math.pi)
                else:
                    vertices.append((u * w, -v * h, 0))
                    n = (0, 0, 1)
                    weight = min(1, 2.4 * v) if kind == "banner" else 0.7 * u
                normals.append(scale(n, side))
                uvs.append((u, v))
                data.append((0, 0, 0, 0.499 * weight))
        for j in range(ny):
            for i in range(nx):
                a = base + j * (nx + 1) + i
                b = a + 1
                c = a + nx + 1
                d = c + 1
                indices += [a, c, b, b, c, d] if side > 0 else [a, b, c, b, d, c]
    f.write("  prefab %s {\n    Mesh3: {\n" % name)
    rows(f, "vertices", vertices, "{%.3f, %.3f, %.3f}", 6)
    f.write(",\n")
    rows(f, "normals", normals, "{%.3f, %.3f, %.3f}", 6)
    f.write(",\n")
    rows(f, "uvs", uvs, "{%.3f, %.3f}", 8)
    f.write(",\n")
    rows(f, "data0", data, "{%d, %d, %d, %.3f}", 8)
    f.write(",\n")
    rows(f, "indices", indices, "%d", 30)
    f.write("\n    }\n    WindSway: {%s, pivots: true}\n  }\n\n" % sway)


LEAVES = ["BackFaceMode: {BackFacePlain}", "PbrMaterial: {roughness: 0.9}"]
WOOD = (92, 72, 54)


def main():
    with open(OUT, "w") as f:
        f.write("using flecs.script\nusing box.transform\nusing box.geometry\nusing box.material\n\nassets {\n")
        for i in range(3):
            agave(10 + i).write(f, "TeoAgave%d" % i, {"leaf": (96 + i * 6, 138, 122 - i * 6)}, LEAVES)
            nopal(20 + i).write(f, "TeoNopal%d" % i, {"leaf": (88 + i * 8, 136, 74)}, LEAVES)
        for i in range(2):
            sway = LEAVES + ["WindSway: {bend: 0.02, height: 2, flutter: 0.02}"]
            maize(30 + i).write(f, "TeoMaize%d" % i, {"leaf": (92 + i * 14, 138, 56)}, sway)
            shrub(40 + i).write(f, "TeoShrub%d" % i, {"leaf": (98 + i * 12, 116, 64)}, LEAVES)
            reeds(80 + i).write(f, "TeoReeds%d" % i, {"leaf": (122 + i * 12, 148, 70)}, sway)
        cloth(f, "TeoBannerMesh", 0.9, 2.6, 3, 8, "banner", "bend: 0, flutter: 0.16, flutter_frequency: 1.6")
        cloth(f, "TeoPennantMesh", 1.8, 0.7, 6, 2, "pennant", "bend: 0, flutter: 0.2, flutter_frequency: 2.4")
        cloth(f, "TeoCanopyMesh", 1, 1, 6, 6, "canopy", "bend: 0, flutter: 0.05, flutter_frequency: 1.2")
        f.write("}\n")


if __name__ == "__main__":
    main()
