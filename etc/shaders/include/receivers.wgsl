// Receiver masks of the cascades of a view (gpu_receivers.c): a bit per texel of a cascade that
// holds a surface the view draws, or that a filter of a shadow lookup of one reads.
#pragma once

// Texels of the receiver mask of a cascade along each axis, a bit each.
const RECEIVER_TEXELS: u32 = 256u;

// Words of a row of a receiver mask.
const RECEIVER_ROW: u32 = 8u;

// Words of the receiver mask of a cascade.
const RECEIVER_WORDS: u32 = 2048u;

// Words of a row of the receivers texture, which holds the masks one after the other.
const RECEIVER_STRIDE: u32 = 64u;

// The surfaces of a view that receive the shadows of its cascades, and where its receiver masks
// go: receivers_blocks and receivers_wide set the bits of the texels of a mask that hold a
// surface the view drew, or that a filter of the shadow lookup of one reads, receivers_store
// copies the masks of the view into the receivers texture.
struct Receivers {
    // World space to the light space of each cascade.
    cascades: array<mat4x4f, 4>,
    // Clip space of the view to the light space of each cascade, before the divide by w.
    clip: array<mat4x4f, 4>,
    // Plane of the view depth that shadow_factor measures the shadow distance along.
    plane: vec4f,
    // That plane in clip space of the view: its distance before the divide by w.
    plane_clip: vec4f,
    // Row of the w of a world position from a clip space position of the view.
    world_w: vec4f,
    // x: cascades, y: first word of the masks of the view in receiver_masks, z: first row of
    // its masks in the receivers texture, w: the shadow distance as bits, past which nothing is
    // shadowed.
    info: vec4u,
    // Texels each mask grows by around a surface: the reach of the filter and the normal offset.
    grow: vec4u,
    // 1 for a cascade that keeps its render and adds the casters of the texels its mask in
    // receiver_kept does not hold yet, 0 for one that renders, whose mask replaces that one.
    kept: vec4u,
    // Clip depth of each cascade per half extent, as shadow_depth of the view.
    depth: vec4f,
    // x: margin of the boxes of the cascades, y: the band a lookup blends into the next cascade
    // over, as shadow_edge of the view.
    edge: vec4f,
    // Half extents of each cascade a position can be off from the edge of its box and still
    // have a lookup pick it: a mask texel for the precision of a position from a depth, plus the
    // reach of the lookups behind a surface of a diffuse transmission.
    slack: vec4f,
    // Half extents of each cascade per world unit, the most along any of its axes.
    scale: vec4f,
};

// Texels of a receiver mask a span of light space x and y covers, clamped to the mask.
fn receiver_texels(lo: vec2f, hi: vec2f) -> vec4i {
    let n = f32(RECEIVER_TEXELS);
    let a = clamp(floor((lo * 0.5 + 0.5) * n), vec2f(0.0), vec2f(n - 1.0));
    let b = clamp(floor((hi * 0.5 + 0.5) * n), vec2f(0.0), vec2f(n - 1.0));
    return vec4i(vec2i(a), vec2i(b));
}

// Bits of a word of a row of a receiver mask that lie in the span from texel x0 to x1.
fn receiver_bits(word: u32, x0: u32, x1: u32) -> u32 {
    var result = 0xffffffffu;
    if (word == x0 / 32u) {
        result &= 0xffffffffu << (x0 % 32u);
    }

    if (word == x1 / 32u) {
        result &= 0xffffffffu >> (31u - x1 % 32u);
    }

    return result;
}
