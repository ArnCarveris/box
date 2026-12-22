// Hex tiling of a texture that repeats (Mikkelsen, "Practical Real-Time Hex-Tiling", JCGT 2022):
// a point of the plane samples the texture at the three corners of the triangle of a grid of
// equilateral triangles it is in, each corner moving the texture by a random offset and turning
// it by a random angle about the corner, and the samples blend by the barycentric weights of the
// point raised to HEX_SHARPNESS and weighed by their luminance, so a patch around a corner shows
// its sample alone and the patches meet in narrow seams that keep the contrast of the texture.
#pragma once

#include "math.wgsl"

// Repeats of the texture between neighbouring corners of the grid.
const HEX_SPACING: f32 = 0.5;

// Power of the barycentric weights of a point, and how far the luminance of a sample weighs it.
const HEX_SHARPNESS: f32 = 7.0;
const HEX_LUMINANCE: f32 = 0.6;

// Share of the sharpened weights taken off each before they are normalized again, so a corner
// whose weight falls under it is not sampled and its weight still fades out without a jump.
const HEX_SKIP: f32 = 0.08;

const HEX_LUMA: vec3f = vec3f(0.299, 0.587, 0.114);

// The corners of the triangle of a point: where each samples the texture, the cosine and sine
// of its turn, a hash of each and the barycentric weights of the point raised to HEX_SHARPNESS,
// less HEX_SKIP and normalized, 0 for a corner the point does not sample. A corner moves the
// texture by p' = turn * (p - center) + center + offset.
struct HexTiles {
    at: array<vec2f, 3>,
    turn: array<vec2f, 3>,
    id: vec3u,
    w: vec3f,
};

fn hex_hash(v: vec2i) -> u32 {
    return hash_lowbias32((bitcast<u32>(v.x) * 0x8da6b343u) ^ (bitcast<u32>(v.y) * 0xd8163841u) ^
        0x5bd1e995u);
}

// v turned by the angle whose cosine and sine are turn.
fn hex_turn(v: vec2f, turn: vec2f) -> vec2f {
    return vec2f(turn.x * v.x - turn.y * v.y, turn.y * v.x + turn.x * v.y);
}

// The corners of p, in repeats of the texture: each moves the texture by up to tiling of a
// repeat and turns it by up to rotation times tiling of half a turn.
fn hex_tiles(p: vec2f, tiling: f32, rotation: f32) -> HexTiles {
    let st = p / HEX_SPACING;
    let skewed = vec2f(st.x - st.y * 0.57735027, st.y * 1.15470054);
    let base = vec2i(floor(skewed));
    let f = skewed - floor(skewed);
    let z = 1.0 - f.x - f.y;
    let s = select(0, 1, z < 0.0);
    let s2 = 2.0 * f32(s) - 1.0;
    let w = max(vec3f(-z * s2, f32(s) - f.y * s2, f32(s) - f.x * s2), vec3f(0.0));
    let corners = array<vec2i, 3>(base + vec2i(s, s), base + vec2i(s, 1 - s),
        base + vec2i(1 - s, s));
    let sharp = pow(w, vec3f(HEX_SHARPNESS));
    let kept = max(sharp / (sharp.x + sharp.y + sharp.z) - vec3f(HEX_SKIP), vec3f(0.0));
    var o: HexTiles;
    o.w = kept / (kept.x + kept.y + kept.z);
    for (var k = 0u; k < 3u; k++) {
        let v = corners[k];
        let h = hex_hash(v);
        let center = vec2f(f32(v.x) + 0.5 * f32(v.y), 0.8660254 * f32(v.y)) * HEX_SPACING;
        let angle = (f32(h & 0xffffu) / 65535.0 * 2.0 - 1.0) * PI * rotation * tiling;
        let offset = vec2f(f32((h >> 16u) & 0xffu), f32(h >> 24u)) / 256.0 * tiling;
        o.turn[k] = vec2f(cos(angle), sin(angle));
        o.at[k] = hex_turn(p - center, o.turn[k]) + center + offset;
        o.id[k] = hash_lowbias32(h);
    }
    return o;
}

// The weights of the samples of the corners whose luminances are l, which sum to 1.
fn hex_weights(t: HexTiles, l: vec3f) -> vec3f {
    let w = t.w * mix(vec3f(1.0), l, HEX_LUMINANCE);
    return w / max(w.x + w.y + w.z, 1e-6);
}

// A tangent space normal whose y points toward smaller v, sampled where a corner whose turn is
// turn moved the texture, in the frame of the plane.
fn hex_normal(n: vec3f, turn: vec2f) -> vec3f {
    return vec3f(hex_turn(n.xy, turn), n.z);
}
