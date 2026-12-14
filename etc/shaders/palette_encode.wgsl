#include "include/fullscreen.wgsl"

@group(0) @binding(0) var source: texture_2d<f32>;

const BC7_WEIGHTS = array<u32, 16>(0u, 4u, 9u, 13u, 17u, 21u, 26u, 30u, 34u, 38u, 43u, 47u, 51u,
    55u, 60u, 64u);
const ASTC_WEIGHTS4 = array<u32, 4>(0u, 21u, 43u, 64u);
const ASTC_WEIGHTS8 = array<u32, 8>(0u, 9u, 18u, 27u, 37u, 46u, 55u, 64u);

struct Bits {
    w: array<u32, 4>,
};

fn put(b: ptr<function, Bits>, at: u32, count: u32, value: u32) {
    let word = at / 32u;
    let offset = at % 32u;
    let v = select(value & ((1u << count) - 1u), value, count >= 32u);
    (*b).w[word] |= v << offset;
    if (offset + count > 32u) {
        (*b).w[word + 1u] |= v >> (32u - offset);
    }
}

fn put_reversed(b: ptr<function, Bits>, at: u32, count: u32, value: u32) {
    for (var j = 0u; j < count; j++) {
        put(b, 127u - (at + j), 1u, (value >> j) & 1u);
    }
}

fn bits_out(b: Bits) -> vec4u {
    return vec4u(b.w[0], b.w[1], b.w[2], b.w[3]);
}

fn texture_block(t: texture_2d<f32>, p: vec4f) -> array<vec4f, 16> {
    let size = vec2i(textureDimensions(t));
    let base = vec2i(floor(p.xy)) * 4;
    var o: array<vec4f, 16>;
    for (var i = 0; i < 16; i++) {
        let at = min(base + vec2i(i % 4, i / 4), size - 1);
        o[i] = round(clamp(textureLoad(t, at, 0), vec4f(0.0), vec4f(1.0)) * 255.0);
    }
    return o;
}

fn block_texels(p: vec4f) -> array<vec4f, 16> {
    return texture_block(source, p);
}

fn principal_axis(t: array<vec4f, 16>, mask: vec4f, mean: vec4f) -> vec4f {
    var c0 = vec4f(0.0);
    var c1 = vec4f(0.0);
    var c2 = vec4f(0.0);
    var c3 = vec4f(0.0);
    var lo = vec4f(255.0);
    var hi = vec4f(0.0);
    for (var i = 0; i < 16; i++) {
        let d = (t[i] - mean) * mask;
        c0 += d * d.x;
        c1 += d * d.y;
        c2 += d * d.z;
        c3 += d * d.w;
        lo = min(lo, t[i] * mask);
        hi = max(hi, t[i] * mask);
    }
    var axis = hi - lo;
    if (dot(axis, axis) < 1e-6) {
        return vec4f(0.0);
    }
    for (var k = 0; k < 8; k++) {
        let n = c0 * axis.x + c1 * axis.y + c2 * axis.z + c3 * axis.w;
        let len = length(n);
        if (len < 1e-6) {
            break;
        }
        axis = n / len;
    }
    return normalize(axis);
}

fn line_fit(t: array<vec4f, 16>, mask: vec4f) -> array<vec4f, 2> {
    var mean = vec4f(0.0);
    for (var i = 0; i < 16; i++) {
        mean += t[i] * mask;
    }
    mean /= 16.0;
    let axis = principal_axis(t, mask, mean);
    var tmin = 0.0;
    var tmax = 0.0;
    for (var i = 0; i < 16; i++) {
        let s = dot(t[i] * mask - mean, axis);
        tmin = min(tmin, s);
        tmax = max(tmax, s);
    }
    var o: array<vec4f, 2>;
    o[0] = clamp(mean + axis * tmin, vec4f(0.0), vec4f(255.0));
    o[1] = clamp(mean + axis * tmax, vec4f(0.0), vec4f(255.0));
    return o;
}

fn dist2(a: vec4f, b: vec4f, mask: vec4f) -> f32 {
    let d = (a - b) * mask;
    return dot(d, d);
}

fn bc4(v: array<f32, 16>) -> vec2u {
    var lo = 255.0;
    var hi = 0.0;
    for (var i = 0; i < 16; i++) {
        lo = min(lo, v[i]);
        hi = max(hi, v[i]);
    }
    let a0 = u32(hi);
    let a1 = u32(lo);
    var b: Bits;
    put(&b, 0u, 8u, a0);
    put(&b, 8u, 8u, a1);
    if (a0 > a1) {
        var levels: array<f32, 8>;
        levels[0] = f32(a0);
        levels[1] = f32(a1);
        for (var k = 2u; k < 8u; k++) {
            levels[k] = f32(((8u - k) * a0 + (k - 1u) * a1) / 7u);
        }
        for (var i = 0u; i < 16u; i++) {
            var best = 0u;
            var err = 1e9;
            for (var k = 0u; k < 8u; k++) {
                let e = abs(levels[k] - v[i]);
                if (e < err) {
                    err = e;
                    best = k;
                }
            }
            put(&b, 16u + 3u * i, 3u, best);
        }
    }
    return vec2u(b.w[0], b.w[1]);
}

fn refine(t: array<vec4f, 16>, mask: vec4f, w: array<f32, 16>, e: array<vec4f, 2>)
    -> array<vec4f, 2> {
    var a = 0.0;
    var b = 0.0;
    var c = 0.0;
    var x0 = vec4f(0.0);
    var x1 = vec4f(0.0);
    for (var i = 0; i < 16; i++) {
        let v = 1.0 - w[i];
        a += v * v;
        b += v * w[i];
        c += w[i] * w[i];
        x0 += t[i] * v;
        x1 += t[i] * w[i];
    }
    let det = a * c - b * b;
    if (abs(det) < 1e-4) {
        return e;
    }
    var o: array<vec4f, 2>;
    o[0] = clamp((x0 * c - x1 * b) / det, vec4f(0.0), vec4f(255.0)) * mask;
    o[1] = clamp((x1 * a - x0 * b) / det, vec4f(0.0), vec4f(255.0)) * mask;
    return o;
}

fn rgb565(c: vec4f) -> u32 {
    let q = vec3u(round(c.xyz * vec3f(31.0, 63.0, 31.0) / 255.0));
    return (q.x << 11u) | (q.y << 5u) | q.z;
}

fn rgb565_color(c: u32) -> vec4f {
    let r = (c >> 11u) & 31u;
    let g = (c >> 5u) & 63u;
    let b = c & 31u;
    return vec4f(f32((r << 3u) | (r >> 2u)), f32((g << 2u) | (g >> 4u)),
        f32((b << 3u) | (b >> 2u)), 0.0);
}

struct Bc1 {
    c0: u32,
    c1: u32,
    idx: array<u32, 16>,
    w: array<f32, 16>,
    err: f32,
};

fn bc1_fit(t: array<vec4f, 16>, e: array<vec4f, 2>) -> Bc1 {
    let mask = vec4f(1.0, 1.0, 1.0, 0.0);
    var o: Bc1;
    o.c0 = rgb565(e[1]);
    o.c1 = rgb565(e[0]);
    if (o.c0 < o.c1) {
        let s = o.c0;
        o.c0 = o.c1;
        o.c1 = s;
    }
    let p0 = rgb565_color(o.c0);
    let p1 = rgb565_color(o.c1);
    var palette: array<vec4f, 4>;
    palette[0] = p0;
    palette[1] = p1;
    palette[2] = floor((2.0 * p0 + p1) / 3.0);
    palette[3] = floor((p0 + 2.0 * p1) / 3.0);
    var weights = array<f32, 4>(0.0, 1.0, 1.0 / 3.0, 2.0 / 3.0);
    let levels = select(4u, 1u, o.c0 == o.c1);
    for (var i = 0u; i < 16u; i++) {
        var best = 0u;
        var err = 1e9;
        for (var k = 0u; k < levels; k++) {
            let d = dist2(palette[k], t[i], mask);
            if (d < err) {
                err = d;
                best = k;
            }
        }
        o.idx[i] = best;
        o.w[i] = weights[best];
        o.err += err;
    }
    return o;
}

fn bc1(t: array<vec4f, 16>) -> vec2u {
    let mask = vec4f(1.0, 1.0, 1.0, 0.0);
    let first = bc1_fit(t, line_fit(t, mask));
    var e: array<vec4f, 2>;
    e[0] = rgb565_color(first.c0);
    e[1] = rgb565_color(first.c1);
    let refined = refine(t, mask, first.w, e);
    var r: array<vec4f, 2>;
    r[0] = refined[1];
    r[1] = refined[0];
    let second = bc1_fit(t, r);
    var o = first;
    if (second.err < first.err) {
        o = second;
    }
    var b: Bits;
    put(&b, 0u, 16u, o.c0);
    put(&b, 16u, 16u, o.c1);
    for (var i = 0u; i < 16u; i++) {
        put(&b, 32u + 2u * i, 2u, o.idx[i]);
    }
    return vec2u(b.w[0], b.w[1]);
}

fn bc7_endpoint(v: vec4f) -> vec4u {
    var best = vec4u(0u);
    var err = 1e9;
    for (var p = 0u; p < 2u; p++) {
        let q = vec4u(clamp(round((v - f32(p)) / 2.0), vec4f(0.0), vec4f(127.0)));
        let d = vec4f((q << vec4u(1u)) | vec4u(p)) - v;
        let e = dot(d, d);
        if (e < err) {
            err = e;
            best = (q << vec4u(1u)) | vec4u(p);
        }
    }
    return best;
}

struct Bc7 {
    e0: vec4u,
    e1: vec4u,
    idx: array<u32, 16>,
    w: array<f32, 16>,
    err: f32,
};

fn bc7_fit(t: array<vec4f, 16>, e: array<vec4f, 2>) -> Bc7 {
    var o: Bc7;
    var weights = BC7_WEIGHTS;
    o.e0 = bc7_endpoint(e[0]);
    o.e1 = bc7_endpoint(e[1]);
    for (var i = 0u; i < 16u; i++) {
        var best = 0u;
        var err = 1e9;
        for (var k = 0u; k < 16u; k++) {
            let w = weights[k];
            let c = vec4f((o.e0 * (64u - w) + o.e1 * w + vec4u(32u)) >> vec4u(6u));
            let d = dist2(c, t[i], vec4f(1.0));
            if (d < err) {
                err = d;
                best = k;
            }
        }
        o.idx[i] = best;
        o.w[i] = f32(weights[best]) / 64.0;
        o.err += err;
    }
    return o;
}

fn encode_bc7(t: array<vec4f, 16>) -> vec4u {
    let first = bc7_fit(t, line_fit(t, vec4f(1.0)));
    var e: array<vec4f, 2>;
    e[0] = vec4f(first.e0);
    e[1] = vec4f(first.e1);
    let second = bc7_fit(t, refine(t, vec4f(1.0), first.w, e));
    var o = first;
    if (second.err < first.err) {
        o = second;
    }
    var e0 = o.e0;
    var e1 = o.e1;
    var idx = o.idx;
    if (idx[0] >= 8u) {
        let s = e0;
        e0 = e1;
        e1 = s;
        for (var i = 0u; i < 16u; i++) {
            idx[i] = 15u - idx[i];
        }
    }
    var b: Bits;
    put(&b, 0u, 7u, 64u);
    for (var c = 0u; c < 4u; c++) {
        put(&b, 7u + 14u * c, 7u, e0[c] >> 1u);
        put(&b, 14u + 14u * c, 7u, e1[c] >> 1u);
    }
    put(&b, 63u, 1u, e0.x & 1u);
    put(&b, 64u, 1u, e1.x & 1u);
    put(&b, 65u, 3u, idx[0]);
    for (var i = 1u; i < 16u; i++) {
        put(&b, 68u + 4u * (i - 1u), 4u, idx[i]);
    }
    return bits_out(b);
}

fn encode_bc3(t: array<vec4f, 16>) -> vec4u {
    var a: array<f32, 16>;
    for (var i = 0; i < 16; i++) {
        a[i] = t[i].w;
    }
    let alpha = bc4(a);
    let color = bc1(t);
    return vec4u(alpha, color);
}

fn encode_bc5(t: array<vec4f, 16>) -> vec4u {
    var r: array<f32, 16>;
    var g: array<f32, 16>;
    for (var i = 0; i < 16; i++) {
        r[i] = t[i].x;
        g[i] = t[i].y;
    }
    return vec4u(bc4(r), bc4(g));
}

fn astc_interpolate(e0: vec4f, e1: vec4f, w: u32) -> vec4f {
    return floor((e0 * f32(64u - w) + e1 * f32(w) + 32.0) / 64.0);
}

fn astc_weight(e0: vec4f, e1: vec4f, t: vec4f, mask: vec4f, levels: u32) -> u32 {
    var w4 = ASTC_WEIGHTS4;
    var w8 = ASTC_WEIGHTS8;
    var best = 0u;
    var err = 1e9;
    for (var k = 0u; k < levels; k++) {
        let w = select(w4[k & 3u], w8[k], levels == 8u);
        let d = dist2(astc_interpolate(e0, e1, w), t, mask);
        if (d < err) {
            err = d;
            best = k;
        }
    }
    return best;
}

struct Astc {
    e0: vec4f,
    e1: vec4f,
    idx: array<u32, 16>,
    w: array<f32, 16>,
    err: f32,
};

fn astc_fit(t: array<vec4f, 16>, mask: vec4f, levels: u32, e: array<vec4f, 2>) -> Astc {
    var w4 = ASTC_WEIGHTS4;
    var w8 = ASTC_WEIGHTS8;
    var o: Astc;
    o.e0 = round(e[0]);
    o.e1 = round(e[1]);
    if (o.e1.x + o.e1.y + o.e1.z < o.e0.x + o.e0.y + o.e0.z) {
        let s = o.e0;
        o.e0 = o.e1;
        o.e1 = s;
    }
    for (var i = 0u; i < 16u; i++) {
        let k = astc_weight(o.e0, o.e1, t[i], mask, levels);
        let w = select(w4[k & 3u], w8[k], levels == 8u);
        o.idx[i] = k;
        o.w[i] = f32(w) / 64.0;
        o.err += dist2(astc_interpolate(o.e0, o.e1, w), t[i], mask);
    }
    return o;
}

fn astc_direct(t: array<vec4f, 16>, mask: vec4f, mode: u32, cem: u32, levels: u32,
    weight_bits: u32) -> vec4u {
    let first = astc_fit(t, mask, levels, line_fit(t, mask));
    var e: array<vec4f, 2>;
    e[0] = first.e0;
    e[1] = first.e1;
    let second = astc_fit(t, mask, levels, refine(t, mask, first.w, e));
    var o = first;
    if (second.err < first.err) {
        o = second;
    }
    let values = select(3u, 4u, mask.w > 0.0);
    var b: Bits;
    put(&b, 0u, 11u, mode);
    put(&b, 13u, 4u, cem);
    for (var c = 0u; c < values; c++) {
        put(&b, 17u + 16u * c, 8u, u32(o.e0[c]));
        put(&b, 25u + 16u * c, 8u, u32(o.e1[c]));
    }
    for (var i = 0u; i < 16u; i++) {
        put_reversed(&b, weight_bits * i, weight_bits, o.idx[i]);
    }
    return bits_out(b);
}

fn encode_astc_rgb(t: array<vec4f, 16>) -> vec4u {
    return astc_direct(t, vec4f(1.0, 1.0, 1.0, 0.0), 83u, 8u, 8u, 3u);
}

fn encode_astc_rgba(t: array<vec4f, 16>) -> vec4u {
    return astc_direct(t, vec4f(1.0), 66u, 12u, 4u, 2u);
}

fn encode_astc_la(t: array<vec4f, 16>) -> vec4u {
    var lo = vec2f(255.0);
    var hi = vec2f(0.0);
    for (var i = 0; i < 16; i++) {
        lo = min(lo, t[i].xy);
        hi = max(hi, t[i].xy);
    }
    let e0 = vec4f(lo.x, lo.x, lo.x, lo.y);
    let e1 = vec4f(hi.x, hi.x, hi.x, hi.y);
    var b: Bits;
    put(&b, 0u, 11u, 1090u);
    put(&b, 13u, 4u, 4u);
    put(&b, 17u, 8u, u32(lo.x));
    put(&b, 25u, 8u, u32(hi.x));
    put(&b, 33u, 8u, u32(lo.y));
    put(&b, 41u, 8u, u32(hi.y));
    put(&b, 62u, 2u, 3u);
    for (var i = 0u; i < 16u; i++) {
        let l = vec4f(t[i].x, t[i].x, t[i].x, t[i].y);
        let wl = astc_weight(e0, e1, l, vec4f(1.0, 0.0, 0.0, 0.0), 4u);
        let wa = astc_weight(e0, e1, l, vec4f(0.0, 0.0, 0.0, 1.0), 4u);
        put_reversed(&b, 4u * i, 2u, wl);
        put_reversed(&b, 4u * i + 2u, 2u, wa);
    }
    return bits_out(b);
}

@fragment fn fs_bc7(f: FullscreenOut) -> @location(0) vec4u {
    return encode_bc7(block_texels(f.pos));
}

@fragment fn fs_bc3(f: FullscreenOut) -> @location(0) vec4u {
    return encode_bc3(block_texels(f.pos));
}

@fragment fn fs_bc5(f: FullscreenOut) -> @location(0) vec4u {
    return encode_bc5(block_texels(f.pos));
}

@fragment fn fs_astc_rgb(f: FullscreenOut) -> @location(0) vec4u {
    return encode_astc_rgb(block_texels(f.pos));
}

@fragment fn fs_astc_rgba(f: FullscreenOut) -> @location(0) vec4u {
    return encode_astc_rgba(block_texels(f.pos));
}

@fragment fn fs_astc_la(f: FullscreenOut) -> @location(0) vec4u {
    return encode_astc_la(block_texels(f.pos));
}

override PAGE_BLOCKS: u32 = 1u;
override PAGE_COLUMNS: u32 = 1u;
override BLOCK_STRIDE: u32 = 1u;
override MAP_BLOCKS: u32 = 1u;

@group(0) @binding(1) var<storage, read_write> blocks: array<vec4u>;
@group(0) @binding(2) var source_normal: texture_2d<f32>;
@group(0) @binding(3) var source_ormh: texture_2d<f32>;

fn page_block(id: vec3u) -> vec4f {
    let page = id.z / 3u;
    let b = vec2u(page % PAGE_COLUMNS, page / PAGE_COLUMNS) * PAGE_BLOCKS + id.xy;
    return vec4f(vec2f(b), 0.0, 1.0);
}

fn block_at(id: vec3u) -> u32 {
    let b = vec2u(page_block(id).xy);
    return id.z % 3u * MAP_BLOCKS + b.y * BLOCK_STRIDE + b.x;
}

@compute @workgroup_size(8, 8)
fn cs_bc(@builtin(global_invocation_id) id: vec3u) {
    if (any(id.xy >= vec2u(PAGE_BLOCKS))) {
        return;
    }
    let p = page_block(id);
    switch (id.z % 3u) {
        case 0u: { blocks[block_at(id)] = encode_bc7(texture_block(source, p)); }
        case 1u: { blocks[block_at(id)] = encode_bc5(texture_block(source_normal, p)); }
        default: { blocks[block_at(id)] = encode_bc3(texture_block(source_ormh, p)); }
    }
}

@compute @workgroup_size(8, 8)
fn cs_astc(@builtin(global_invocation_id) id: vec3u) {
    if (any(id.xy >= vec2u(PAGE_BLOCKS))) {
        return;
    }
    let p = page_block(id);
    switch (id.z % 3u) {
        case 0u: { blocks[block_at(id)] = encode_astc_rgb(texture_block(source, p)); }
        case 1u: { blocks[block_at(id)] = encode_astc_la(texture_block(source_normal, p)); }
        default: { blocks[block_at(id)] = encode_astc_rgba(texture_block(source_ormh, p)); }
    }
}

@fragment fn fs_decode(f: FullscreenOut) -> @location(0) vec4f {
    return textureLoad(source, vec2i(floor(f.pos.xy)), 0);
}
