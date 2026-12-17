// The pointwise steps of the effect chain of a view: the composite of a bloom, the adapted
// exposure, a tone map, color grading and vignette, at most one of each, in any order.
// The resolve pass (resolve.wgsl) applies them to its image in one pass; an auto exposure that
// reads the image as of its place in the chain applies the steps before it to what it reads
// (exposure.wgsl).
#pragma once
#include "math.wgsl"
#include "color.wgsl"
#include "grading.wgsl"
#include "vignette.wgsl"
#include "exposure.wgsl"

struct Post {
    bloom: f32,
    steps: u32,
    measure_steps: u32,
    grading: Grading,
    vignette: Vignette,
};

const POST_BLOOM: u32 = 1u;
const POST_EXPOSURE: u32 = 2u;
const POST_PBR_NEUTRAL: u32 = 3u;
const POST_TONY: u32 = 4u;
const POST_GRADING: u32 = 5u;
const POST_VIGNETTE: u32 = 6u;

@group(0) @binding(16) var<uniform> post: Post;
// Linear clamp sampler of the bloom, the LUTs of the tone map and the grading
@group(0) @binding(17) var post_sampler: sampler;
// The first mip of the bloom
@group(0) @binding(18) var post_glow: texture_2d<f32>;
@group(0) @binding(19) var<storage, read> post_exposure: Exposure;
// The Tony McMapface LUT (etc/luts/tony_mc_mapface.dds)
@group(0) @binding(20) var tony_lut: texture_3d<f32>;

// Khronos PBR Neutral: colors below the shoulder keep their value, brighter ones roll off to
// white with their hue and desaturate as they approach it.
fn pbr_neutral(color: vec3f) -> vec3f {
    let start = 0.8 - 0.04;
    let desaturation = 0.15;
    let low = min(color.r, min(color.g, color.b));
    let offset = select(0.04, low - 6.25 * low * low, low < 0.08);
    var c = color - vec3f(offset);
    let peak = max(c.r, max(c.g, c.b));
    if (peak < start) {
        return c;
    }

    let d = 1.0 - start;
    let new_peak = 1.0 - d * d / (peak + d - start);
    c *= new_peak / peak;
    let g = 1.0 - 1.0 / (desaturation * (peak - new_peak) + 1.0);
    return mix(c, vec3f(new_peak), g);
}

// Tony McMapface (Tomasz Stachowiak, MIT): the LUT sampled at c / (c + 1), inset by half a
// texel so 0 and 1 land on the centers of the first and last texels, plus a dither of up to
// half an 8 bit step against banding.
fn tony_mc_mapface(color: vec3f, pixel: vec2f) -> vec3f {
    let encoded = color / (color + vec3f(1.0));
    let dims = vec3f(textureDimensions(tony_lut));
    let uv = clamp(encoded * ((dims - vec3f(1.0)) / dims) + (vec3f(0.5) / dims),
        vec3f(0.0), vec3f(1.0));
    let mapped = textureSampleLevel(tony_lut, post_sampler, uv, 0.0).rgb;
    let dither = (interleaved_gradient_noise(floor(pixel)) - 0.5) / 255.0;
    return clamp(mapped + vec3f(dither), vec3f(0.0), vec3f(1.0));
}

// Cubic B-spline of an image from 4 bilinear taps, smooth across texels however much it is
// upscaled.
fn bspline(t: texture_2d<f32>, uv: vec2f) -> vec3f {
    let size = vec2f(textureDimensions(t, 0));
    let p = uv * size - 0.5;
    let i = floor(p);
    let f = p - i;
    let r = 1.0 - f;
    let w0 = r * r * r / 6.0;
    let w3 = f * f * f / 6.0;
    let w1 = 2.0 / 3.0 - 0.5 * f * f * (2.0 - f);
    let w2 = 1.0 - w0 - w1 - w3;
    let g0 = w0 + w1;
    let g1 = w2 + w3;
    let lo = (i - 0.5 + w1 / g0) / size;
    let hi = (i + 1.5 + w3 / g1) / size;
    var sum = textureSampleLevel(t, post_sampler, vec2f(lo.x, lo.y), 0.0).rgb * g0.x * g0.y;
    sum += textureSampleLevel(t, post_sampler, vec2f(hi.x, lo.y), 0.0).rgb * g1.x * g0.y;
    sum += textureSampleLevel(t, post_sampler, vec2f(lo.x, hi.y), 0.0).rgb * g0.x * g1.y;
    sum += textureSampleLevel(t, post_sampler, vec2f(hi.x, hi.y), 0.0).rgb * g1.x * g1.y;
    return sum;
}

// A color of the image at a pixel, its center and uv, after the steps. Without steps the color
// is copied, its negative channels clamped to 0 as a tone map clamps them.
fn post_apply(color: vec4f, pixel: vec2f, uv: vec2f, steps: u32) -> vec4f {
    if (steps == 0u) {
        return vec4f(max(color.rgb, vec3f(0.0)), color.a);
    }
    var c = color.rgb;
    var remaining = steps;
    while (remaining != 0u) {
        let start = remaining;
        if ((remaining & 15u) == POST_BLOOM) {
            c = c + bspline(post_glow, uv) * post.bloom;
            remaining >>= 4u;
        }
        if ((remaining & 15u) == POST_EXPOSURE) {
            c = max(c, vec3f(0.0)) * post_exposure.scale;
            remaining >>= 4u;
        }
        if ((remaining & 15u) == POST_PBR_NEUTRAL) {
            c = pbr_neutral(max(c, vec3f(0.0)));
            remaining >>= 4u;
        }
        if ((remaining & 15u) == POST_TONY) {
            c = tony_mc_mapface(max(c, vec3f(0.0)), pixel);
            remaining >>= 4u;
        }
        if ((remaining & 15u) == POST_GRADING) {
            c = grade(post.grading, c);
            remaining >>= 4u;
        }
        if ((remaining & 15u) == POST_VIGNETTE) {
            c = vignette_apply(post.vignette, c, uv);
            remaining >>= 4u;
        }
        if (remaining == start) {
            break;
        }
    }
    return vec4f(c, color.a);
}
