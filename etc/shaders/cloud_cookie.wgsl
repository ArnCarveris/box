// The cookie of the clouds of a CloudLayer (include/cookie.wgsl, gpu_cookie.c): the optical depth
// of its clouds, tau h^2 of the height h of the clouds over the shape and the weather of the
// layer, over a square window of the layer that holds what the views that read it see, as a
// share of the depth of the highest clouds. The window repeats: the texel of the layer at texel t of the window is the
// one congruent to t modulo the edge within the window, so a texel keeps its place as the window
// moves and a move bakes the texels that enter it. bake draws the texels of the first level, mip
// every level above from the four texels of the one below at twice its position.
#include "include/cloud_shape.wgsl"
#include "include/fullscreen.wgsl"

struct CloudCookie {
    // x: threshold, y: softness, z: texels per repeat of the shape
    shape: vec4f,
    // xy: texel of the layer at the start of the window, z: texels along an edge of the window
    window: vec4i,
};

@group(0) @binding(0) var<uniform> cookie: CloudCookie;
@group(0) @binding(1) var shape: texture_2d<f32>;
@group(0) @binding(2) var shape_sampler: sampler;
@group(0) @binding(3) var above: texture_2d<f32>;

// Level of the weather of the layer: a texel of the window is far below its smallest level, so
// the weather takes that level, as cloud_weather does for a footprint that small.
const CLOUD_COOKIE_WEATHER_LOD: f32 = 5.0;

@fragment fn bake(in: FullscreenOut) -> @location(0) vec4f {
    let size = cookie.window.z;
    let at = vec2i(in.pos.xy);
    let start = cookie.window.xy;
    let texel = start + ((at - start) % size + size) % size;
    let uv = (vec2f(texel) + 0.5) / cookie.shape.z;
    let t = textureSampleLevel(shape, shape_sampler, uv, 0.0).r +
        textureSampleLevel(shape, shape_sampler, CLOUD_WEATHER_M * uv,
            CLOUD_COOKIE_WEATHER_LOD).r - 0.5;
    let h = cloud_height(t, cookie.shape.x, cookie.shape.y) / CLOUD_H_MAX;
    return vec4f(h * h, 0.0, 0.0, 1.0);
}

@fragment fn mip(in: FullscreenOut) -> @location(0) vec4f {
    let p = vec2i(in.pos.xy) * 2;
    let sum = textureLoad(above, p, 0).x + textureLoad(above, p + vec2i(1, 0), 0).x +
        textureLoad(above, p + vec2i(0, 1), 0).x + textureLoad(above, p + vec2i(1, 1), 0).x;
    return vec4f(sum * 0.25, 0.0, 0.0, 1.0);
}
