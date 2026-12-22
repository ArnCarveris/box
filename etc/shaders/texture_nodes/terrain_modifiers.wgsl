const BOX_TERRAIN_MODS_FAR: f32 = 1e6;

fn box_terrain_mods_cross(a: vec2f, b: vec2f) -> f32 {
    return a.x * b.y - a.y * b.x;
}

fn box_terrain_mods_segment_sq(p: vec2f, a: vec2f, b: vec2f) -> f32 {
    let pa = p - a;
    let ba = b - a;
    let h = clamp(dot(pa, ba) / max(dot(ba, ba), 1e-12), 0.0, 1.0);
    let e = pa - ba * h;
    return dot(e, e);
}

fn box_terrain_mods_crosses(p: vec2f, r: vec2f, a: vec2f, b: vec2f) -> bool {
    let d = r - p;
    let sa = box_terrain_mods_cross(d, a - p) >= 0.0;
    let sb = box_terrain_mods_cross(d, b - p) >= 0.0;
    if (sa == sb) {
        return false;
    }
    let e = b - a;
    return (box_terrain_mods_cross(e, p - a) >= 0.0) != (box_terrain_mods_cross(e, r - a) >= 0.0);
}

fn box_terrain_mods_ellipse(q: vec2f, h: vec2f) -> f32 {
    let r = max(h, vec2f(1e-4));
    let p = abs(q);
    let k = (r.x * r.x - r.y * r.y);
    var t = vec2f(0.70710678);
    for (var i = 0; i < 4; i ++) {
        let x = r * t;
        let e = vec2f(k * t.x * t.x * t.x / r.x, -k * t.y * t.y * t.y / r.y);
        let rr = length(x - e);
        let qq = length(p - e);
        if (qq < 1e-6) {
            break;
        }
        t = clamp(((p - e) * rr / qq + e) / r, vec2f(0.0), vec2f(1.0));
        t = t / max(length(t), 1e-9);
    }
    let d = length(p - r * t);
    let n = p / r;
    return select(d, -d, dot(n, n) < 1.0);
}

fn box_terrain_mods_distance(at: u32, count: u32, kind: u32, shape: vec4f, half: vec2f,
    pos: vec2f) -> f32 {
    let width = shape.x;
    let range = shape.y;
    let angle = shape.z * BOX_TEXGRAPH_PI / 180.0;
    var d = BOX_TERRAIN_MODS_FAR * BOX_TERRAIN_MODS_FAR;
    if (count < 2u) {
        return range;
    }
    let head = box_texgraph_params[at];
    let center = bitcast<vec2f>(box_texgraph_params[at + 1u].xy);
    if (head.w == 1u) {
        var scale = 1.0;
        var a = bitcast<vec4f>(box_texgraph_params[at + 2u]);
        for (var k = 3u; k < count; k ++) {
            let b = bitcast<vec4f>(box_texgraph_params[at + k]);
            let ab = b.xy - a.xy;
            let t = clamp(dot(pos - a.xy, ab) / max(dot(ab, ab), 1e-12), 0.0, 1.0);
            let e = pos - a.xy - t * ab;
            let dist = dot(e, e);
            if (b.w == 0.0 && dist < d) {
                d = dist;
                scale = mix(a.z, b.z, t);
            }
            a = b;
        }
        d = sqrt(d) / scale - 0.5 * width;
    } else if (kind >= 2u) {
        let axis = vec2f(cos(angle), sin(angle));
        let r = pos - center;
        let q = vec2f(dot(r, axis), r.y * axis.x - r.x * axis.y);
        if (kind == 2u) {
            d = box_terrain_mods_ellipse(q, half);
        } else {
            let e = abs(q) - half;
            d = length(max(e, vec2f(0.0))) + min(max(e.x, e.y), 0.0);
        }
        if (width > 0.0) {
            d = abs(d) - 0.5 * width;
        }
    } else {
        let reference = bitcast<vec2f>(head.xy);
        var inside = head.z == 1u;
        for (var k = 2u; k < count; k ++) {
            let s = bitcast<vec4f>(box_texgraph_params[at + k]);
            d = min(d, box_terrain_mods_segment_sq(pos, s.xy, s.zw));
            if (kind == 0u && box_terrain_mods_crosses(pos, reference, s.xy, s.zw)) {
                inside = !inside;
            }
        }
        d = sqrt(d);
        if (width > 0.0) {
            d = d - 0.5 * width;
        } else if (kind == 0u && inside) {
            d = -d;
        }
    }
    return clamp(d, -range, range);
}

fn box_terrain_mods_path_at(pos: vec2f, s: vec4f, v: vec4f, d: ptr<function, f32>) -> f32 {
    let pa = pos - s.xy;
    let ba = s.zw - s.xy;
    let h = clamp(dot(pa, ba) / max(dot(ba, ba), 1e-12), 0.0, 1.0);
    *d = length(pa - ba * h);
    return mix(v.x, v.y, h);
}

fn box_terrain_mods_path(at: u32, count: u32, blend: f32, pos: vec2f) -> f32 {
    var best = 1e30;
    var d = 0.0;
    if (count == 0u) {
        return 0.0;
    }
    for (var k = 0u; k < count; k ++) {
        let s = bitcast<vec4f>(box_texgraph_params[at + 2u * k]);
        let v = bitcast<vec4f>(box_texgraph_params[at + 2u * k + 1u]);
        box_terrain_mods_path_at(pos, s, v, &d);
        best = min(best, d);
    }
    var sum = 0.0;
    var weight = 0.0;
    for (var k = 0u; k < count; k ++) {
        let s = bitcast<vec4f>(box_texgraph_params[at + 2u * k]);
        let v = bitcast<vec4f>(box_texgraph_params[at + 2u * k + 1u]);
        let value = box_terrain_mods_path_at(pos, s, v, &d);
        var w = select(0.0, 1.0, d <= best);
        if (blend > 0.0) {
            w = max(1.0 - (d - best) / blend, 0.0);
            w = w * w;
        }
        sum += w * value;
        weight += w;
    }
    return sum / max(weight, 1e-12);
}

fn box_terrain_mods_grad(h: u32, d: vec4f) -> f32 {
    let s = vec3f(select(1.0, -1.0, (h & 1u) != 0u), select(1.0, -1.0, (h & 2u) != 0u),
        select(1.0, -1.0, (h & 4u) != 0u));
    switch (h >> 3u) & 3u {
        case 0u: { return dot(s, d.yzw); }
        case 1u: { return dot(s, d.xzw); }
        case 2u: { return dot(s, d.xyw); }
        default: { return dot(s, d.xyz); }
    }
}

fn box_terrain_mods_hash(seed: u32, c: vec3i) -> u32 {
    return box_texgraph_hash(seed ^ box_texgraph_hash(bitcast<u32>(c.x) ^ box_texgraph_hash(
        bitcast<u32>(c.y) ^ box_texgraph_hash(bitcast<u32>(c.z) ^ box_texgraph_hash(0u)))));
}

fn box_terrain_mods_gradient(seed: u32, p: vec2f, shift: vec2i) -> f32 {
    let b = floor(p);
    let i = vec2i(b);
    let f = p - b;
    let u = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);
    var v: array<f32, 4>;
    for (var c = 0; c < 4; c ++) {
        let o = vec2i(c & 1, c >> 1);
        let h = box_terrain_mods_hash(seed, vec3i(i + o + shift, 0));
        v[c] = box_terrain_mods_grad(h, vec4f(f - vec2f(o), 0.0, 0.0));
    }
    return mix(mix(v[0], v[1], u.x), mix(v[2], v[3], u.x), u.y);
}

fn box_terrain_mods_noise(at: u32, seed: u32, frequency: f32, pos: vec2f) -> f32 {
    let hashed = box_texgraph_hash(seed);
    var f = frequency;
    var amp = 1.0;
    var norm = 0.0;
    var sum = 0.0;
    for (var o = 0u; o < 2u; o ++) {
        let w = box_texgraph_params[at + o];
        let q = pos * f + bitcast<vec2f>(w.zw);
        let s = box_texgraph_hash(hashed ^ box_texgraph_hash(o + 0x68e31da4u));
        sum += amp * clamp(box_terrain_mods_gradient(s, q, bitcast<vec2i>(w.xy)), -1.0, 1.0);
        norm += amp;
        amp *= 0.5;
        f *= 2.0;
    }
    return clamp(0.5 + 0.5 * sum / norm, 0.0, 1.0);
}

fn box_terrain_mods_weight(d: f32, falloff: f32, strength: f32) -> f32 {
    var s = select(0.0, 1.0, d >= 0.0);
    if (falloff != 0.0) {
        let t = clamp(d / falloff, 0.0, 1.0);
        s = t * t * (3.0 - 2.0 * t);
    }
    return strength - strength * s;
}

fn box_terrain_modifiers(p: array<vec4u, 4>, i: array<vec4f, 4>, coords: vec4f, window: u32)
    -> vec4f {
    let first = p[1].x;
    let end = first + p[1].y;
    let pos = coords.xy + bitcast<vec2f>(box_texgraph_params[window].xy);
    let source = i[1];
    let src = source.x;
    var h = i[0].x;
    var at = first;
    for (var n = 0u; n < 1024u && at < end; n ++) {
        let w0 = box_texgraph_params[at];
        let w1 = bitcast<vec4f>(box_texgraph_params[at + 1u]);
        let w2 = bitcast<vec4f>(box_texgraph_params[at + 2u]);
        let w3 = bitcast<vec4f>(box_texgraph_params[at + 3u]);
        let w4 = box_texgraph_params[at + 4u];
        let op = w0.x & 15u;
        let limit = (w0.x >> 4u) & 15u;
        let kind = (w0.x >> 8u) & 15u;
        let flags = w0.x >> 12u;
        let strength = select(w1.x, w1.x * source.y, (flags & 16u) != 0u);
        let value = w1.y;
        let falloff = w1.z;
        let bank = w1.w;
        if (op == 4u) {
            h = h + src * strength;
        } else {
            var d = box_terrain_mods_distance(at + 7u, w0.z, kind, w2, w3.xy, pos);
            var fall = falloff;
            var lim = value;
            if (op == 0u && bank > 0.0) {
                fall += bitcast<f32>(w4.y);
            }
            if (d - w3.z >= fall) {
                at += max(w0.y, 1u);
                continue;
            }
            if (op == 0u) {
                var goal = value;
                if ((flags & 8u) != 0u) {
                    goal = value + src;
                }
                if ((flags & 1u) != 0u) {
                    goal = box_terrain_mods_path(at + 7u + w0.z, w0.w, w2.w, pos);
                }
                lim = goal;
                if (limit == 1u) {
                    lim = min(h, goal);
                } else if (limit == 2u) {
                    lim = max(h, goal);
                }
                if (bank > 0.0) {
                    fall = clamp(abs(lim - h) * bank, falloff, falloff + bitcast<f32>(w4.y));
                }
            }
            if ((flags & 4u) != 0u && d + w3.z > 0.0 && d - w3.z < fall) {
                let n = box_terrain_mods_noise(at + 5u, w4.x, w3.w, pos);
                d = d + 2.0 * w3.z * n - w3.z;
            }
            if (op == 0u) {
                h = mix(h, lim, box_terrain_mods_weight(d, fall, strength));
            } else if (op == 1u) {
                h = h + box_terrain_mods_weight(d, falloff, strength) * value;
            } else if (op == 2u) {
                h = mix(h, src, box_terrain_mods_weight(d, falloff, strength));
            } else if (op == 3u) {
                let s = src * value;
                let k = box_terrain_mods_weight(d, falloff, strength);
                if ((flags & 2u) != 0u) {
                    h = mix(h, s, k);
                } else {
                    h = h + s * k;
                }
            }
        }
        at += max(w0.y, 1u);
    }
    return vec4f(h, 0.0, 0.0, 0.0);
}
