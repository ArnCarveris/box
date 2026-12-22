#pragma once
#include "fullscreen_triangle.wgsl"

fn tile_quad(i: u32, tile: vec2u, span: f32, size: vec2f, visible: bool) -> FullscreenOut {
    let corner = vec2f(select(0.0, 1.0, i == 2u || i == 3u || i == 5u),
        select(0.0, 1.0, i == 1u || i >= 4u));
    let uv = (vec2f(tile) + corner) * span / size;
    var o: FullscreenOut;
    let pos = select(vec2f(0.0), uv, visible);
    o.pos = vec4f(pos * vec2f(2.0, -2.0) + vec2f(-1.0, 1.0), 0.0, 1.0);
    o.uv = uv;
    return o;
}
