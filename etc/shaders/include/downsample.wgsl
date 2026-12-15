// The 13 tap downsample of Jimenez (Next Generation Post Processing in Call of Duty: Advanced
// Warfare), shared by bloom and the transmission snapshot.
#pragma once

// The 13 tap filter of a texture around uv, its taps stride (one source texel in uv) and twice
// stride apart, through a linear sampler. no_negative clamps every tap to 0 or above before it
// is weighed, so a negative texel cannot darken its neighbors.
fn downsample13(t: texture_2d<f32>, s: sampler, uv: vec2f, stride: vec2f,
    no_negative: bool) -> vec3f
{
    let a = downsample13_tap(t, s, uv + vec2f(-2.0, 2.0) * stride, no_negative);
    let b = downsample13_tap(t, s, uv + vec2f(0.0, 2.0) * stride, no_negative);
    let c = downsample13_tap(t, s, uv + vec2f(2.0, 2.0) * stride, no_negative);
    let d = downsample13_tap(t, s, uv + vec2f(-2.0, 0.0) * stride, no_negative);
    let e = downsample13_tap(t, s, uv, no_negative);
    let f = downsample13_tap(t, s, uv + vec2f(2.0, 0.0) * stride, no_negative);
    let g = downsample13_tap(t, s, uv + vec2f(-2.0, -2.0) * stride, no_negative);
    let h = downsample13_tap(t, s, uv + vec2f(0.0, -2.0) * stride, no_negative);
    let i = downsample13_tap(t, s, uv + vec2f(2.0, -2.0) * stride, no_negative);
    let j = downsample13_tap(t, s, uv + vec2f(-1.0, 1.0) * stride, no_negative);
    let k = downsample13_tap(t, s, uv + vec2f(1.0, 1.0) * stride, no_negative);
    let l = downsample13_tap(t, s, uv + vec2f(-1.0, -1.0) * stride, no_negative);
    let m = downsample13_tap(t, s, uv + vec2f(1.0, -1.0) * stride, no_negative);
    return (a + c + g + i) * 0.03125 + (b + d + f + h) * 0.0625 + (e + j + k + l + m) * 0.125;
}

// One tap of downsample13.
fn downsample13_tap(t: texture_2d<f32>, s: sampler, uv: vec2f, no_negative: bool) -> vec3f {
    let c = textureSampleLevel(t, s, uv, 0.0).rgb;
    return select(c, max(c, vec3f(0.0)), no_negative);
}
