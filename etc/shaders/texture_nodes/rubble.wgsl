fn box_tex_rubble_mix(v: u32) -> u32 {
    var x = v;
    x ^= x >> 16u;
    x *= 0x7feb352du;
    x ^= x >> 15u;
    x *= 0x846ca68bu;
    x ^= x >> 16u;
    return x;
}

fn box_tex_rubble_hash(h: u32, v: u32) -> u32 {
    return box_tex_rubble_mix(h ^ box_tex_rubble_mix(v + 0x9e3779b9u));
}

fn box_tex_rubble_unit(h: u32) -> f32 {
    return f32(h >> 8u) / 16777216.0;
}

fn box_tex_rubble_weight(seed: u32, c: i32, variation: f32) -> f32 {
    let hc = box_tex_rubble_hash(seed, u32(c));
    let r = box_tex_rubble_unit(box_tex_rubble_hash(hc, 0u));
    return max(1.0 + variation * (2.0 * r - 1.0), 0.05);
}

fn box_tex_rubble_wrap(j: i32, n: i32) -> u32 {
    return u32(((j % n) + n) % n);
}

fn box_tex_rubble_cut(hcut: u32, j: i32, n: i32, variation: f32) -> f32 {
    let r = box_tex_rubble_unit(box_tex_rubble_hash(hcut, box_tex_rubble_wrap(j, n)));
    return f32(j) + 0.45 * variation * (2.0 * r - 1.0);
}

fn box_tex_rubble_open(hmerge: u32, j: i32, n: i32, merge: f32) -> bool {
    return box_tex_rubble_unit(box_tex_rubble_hash(hmerge, box_tex_rubble_wrap(j, n))) < merge;
}

fn box_tex_rubble(p: array<vec4u, 4>, i: array<vec4f, 4>, coords: vec4f) -> vec4f {
    let counts = bitcast<vec4i>(p[0]);
    let shape = bitcast<vec4f>(p[1]);
    let joint = bitcast<vec2f>(p[2].xy);
    let courses = clamp(counts.x, 1, 256);
    let n = clamp(counts.y, 1, 256);
    let course_variation = clamp(shape.x, 0.0, 1.0);
    let length_variation = clamp(shape.y, 0.0, 1.0);
    let split = clamp(shape.z, 0.0, 1.0);
    let merge = clamp(shape.w, 0.0, 1.0);
    let gap = max(joint.x, 0.0);
    let radius = max(joint.y, 0.0);
    let size = vec2f(box_texgraph_stage.size);
    let aspect = size.y / size.x;
    let seed = box_tex_rubble_hash(0x5bd1e995u, p[0].z);
    let course_seed = box_tex_rubble_hash(seed, 1u);
    let at = i[0];
    let u = at.x - floor(at.x);
    let v = at.y - floor(at.y);

    var total = 0.0;
    for (var c = 0; c < courses; c ++) {
        total += box_tex_rubble_weight(course_seed, c, course_variation);
    }

    let goal = v * total;
    var acc = 0.0;
    var k = courses - 1;
    var w = 0.0;
    for (var c = 0; c < courses; c ++) {
        w = box_tex_rubble_weight(course_seed, c, course_variation);
        if (goal < acc + w || c == courses - 1) {
            k = c;
            break;
        }
        acc += w;
    }

    var y0 = acc / total;
    var y1 = (acc + w) / total;
    let hc = box_tex_rubble_hash(course_seed, u32(k));
    let shift = box_tex_rubble_unit(box_tex_rubble_hash(hc, 1u));
    let hcut = box_tex_rubble_hash(hc, 2u);
    let hmerge = box_tex_rubble_hash(hc, 3u);
    let s = (u - shift - floor(u - shift)) * f32(n);
    let j = min(i32(floor(s)), n - 1);
    var a = j;
    if (s < box_tex_rubble_cut(hcut, j, n, length_variation)) {
        a = j - 1;
    } else if (s >= box_tex_rubble_cut(hcut, j + 1, n, length_variation)) {
        a = j + 1;
    }

    var b = a + 1;
    var ring = true;
    for (var t = 0; t < n; t ++) {
        if (!box_tex_rubble_open(hmerge, a, n, merge)) {
            ring = false;
            break;
        }
        a --;
    }

    var key = u32(n);
    var x0 = 0.0;
    var x1 = f32(n);
    if (!ring) {
        for (var t = 0; t < n; t ++) {
            if (!box_tex_rubble_open(hmerge, b, n, merge)) {
                break;
            }
            b ++;
        }
        key = box_tex_rubble_wrap(a, n);
        x0 = box_tex_rubble_cut(hcut, a, n, length_variation);
        x1 = box_tex_rubble_cut(hcut, b, n, length_variation);
    }

    let hstone = box_tex_rubble_hash(box_tex_rubble_hash(hc, 4u), key);
    var part = 0u;
    if (box_tex_rubble_unit(box_tex_rubble_hash(hstone, 0u)) < split) {
        let at_t = 0.35 + 0.3 * box_tex_rubble_unit(box_tex_rubble_hash(hstone, 1u));
        let mid = y0 + at_t * (y1 - y0);
        let lower = v >= mid;
        part = select(1u, 3u, lower);
        if (lower) {
            y0 = mid;
        } else {
            y1 = mid;
        }
        let hpart = box_tex_rubble_hash(hstone, 2u + part);
        if (!ring && box_tex_rubble_unit(box_tex_rubble_hash(hpart, 0u)) < split) {
            let f = 0.3 + 0.4 * box_tex_rubble_unit(box_tex_rubble_hash(hpart, 1u));
            let cut = x0 + f * (x1 - x0);
            if (s >= cut) {
                x0 = cut;
                part += 1u;
            } else {
                x1 = cut;
            }
        }
    }

    let hid = box_tex_rubble_hash(box_tex_rubble_hash(box_tex_rubble_hash(seed, 2u), u32(k)),
        key);
    let hrandom = box_tex_rubble_hash(box_tex_rubble_hash(box_tex_rubble_hash(seed, 3u),
        u32(k)), key);
    let id = box_tex_rubble_unit(box_tex_rubble_hash(hid, part));
    let random = box_tex_rubble_unit(box_tex_rubble_hash(hrandom, part));

        let left = (x0 - s) / f32(n);
    let right = (x1 - s) / f32(n);
    let top = (y0 - v) * aspect;
    let bottom = (y1 - v) * aspect;
    let inset = 0.5 * gap;
    var extent = vec2f(max(0.5 * (right - left) - inset, 0.0),
        max(0.5 * (bottom - top) - inset, 0.0));
    var q = vec2f(-0.5 * (left + right), -0.5 * (top + bottom));
    if (ring) {
        extent.x = 1e6;
        q.x = 0.0;
    }

    if (counts.w == 1) {
        let width = select(max(right - left - gap, 0.0), 1.0, ring);
        return vec4f((s - x0) / (x1 - x0), (v - y0) / (y1 - y0), width,
            max(bottom - top - gap, 0.0));
    }

    let r = min(radius, min(extent.x, extent.y));
    let d = abs(q) - (extent - r);
    let sd = length(max(d, vec2f(0.0))) + min(max(d.x, d.y), 0.0) - r;
    let edge = -sd;
    let mask = clamp(0.5 + edge * size.x, 0.0, 1.0);
    return vec4f(edge, id, mask, random);
}
