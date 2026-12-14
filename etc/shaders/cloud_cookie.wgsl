// The cookie of the clouds of a CloudLayer (include/cookie.wgsl, gpu_cookie.c): the optical depth
// of its clouds, tau h^2 of the height h of the clouds over the shape and the weather of the
// layer, over a square window of the layer that follows the camera, as a share of the depth of
// the highest clouds split in a high and a low byte, which filter apart and add up to it. The
// window repeats: the texel of the layer at texel t of the window is the one congruent to t
// modulo the edge within the window, so a texel keeps its place as the window moves and a move
// bakes the texels that enter it. A dispatch writes a region of a level, repeating over it; the
// threads past the region write texels of the level as they are.
#include "include/cloud_shape.wgsl"

struct CloudCookie {
    // x: threshold, y: softness, z: texels per repeat of the shape
    shape: vec4f,
    // xy: texel of the layer at the start of the window, zw: first texel of the region
    window: vec4i,
};

@group(0) @binding(0) var<uniform> cookie: CloudCookie;
@group(0) @binding(1) var shape: texture_2d<f32>;
@group(0) @binding(2) var shape_sampler: sampler;
@group(0) @binding(3) var level: texture_storage_2d<rgba8unorm, write>;
@group(0) @binding(4) var above: texture_2d<f32>;

// Level of the weather of the layer: a texel of the window is far below its smallest level, so
// the weather takes that level, as cloud_weather does for a footprint that small.
const CLOUD_COOKIE_WEATHER_LOD: f32 = 5.0;

// The texel of a level a thread of a region writes.
fn cookie_texel(id: vec2u, size: vec2i) -> vec2i {
    return (cookie.window.zw + vec2i(id)) % size;
}

// Store a share of the highest optical depth as its high and low byte.
fn cookie_store(at: vec2i, depth: f32) {
    let scaled = saturate(depth) * 255.0;
    let high = floor(scaled);
    textureStore(level, at, vec4f(high / 255.0, scaled - high, 0.0, 1.0));
}

// The share a texel of the level above stores.
fn cookie_load(at: vec2i) -> f32 {
    let v = textureLoad(above, at, 0);
    return v.x + v.y / 255.0;
}

@compute @workgroup_size(8, 8, 1)
fn bake(@builtin(global_invocation_id) id: vec3u) {
    let size = vec2i(textureDimensions(level));
    let at = cookie_texel(id.xy, size);
    let start = cookie.window.xy;
    let texel = start + ((at - start) % size + size) % size;
    let uv = (vec2f(texel) + 0.5) / cookie.shape.z;
    let t = textureSampleLevel(shape, shape_sampler, uv, 0.0).r +
        textureSampleLevel(shape, shape_sampler, CLOUD_WEATHER_M * uv,
            CLOUD_COOKIE_WEATHER_LOD).r - 0.5;
    let h = cloud_height(t, cookie.shape.x, cookie.shape.y) / CLOUD_H_MAX;
    cookie_store(at, h * h);
}

@compute @workgroup_size(8, 8, 1)
fn mip(@builtin(global_invocation_id) id: vec3u) {
    let at = cookie_texel(id.xy, vec2i(textureDimensions(level)));
    let p = at * 2;
    let sum = cookie_load(p) + cookie_load(p + vec2i(1, 0)) + cookie_load(p + vec2i(0, 1)) +
        cookie_load(p + vec2i(1, 1));
    cookie_store(at, sum * 0.25);
}
