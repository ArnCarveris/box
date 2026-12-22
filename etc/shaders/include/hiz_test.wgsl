// The occlusion test of a rectangle of the screen against the depth pyramid of a view
// (gpu_hiz.c), shared by the cull of the views (cull.wgsl) and the placement of grass blades
// (grass_place.wgsl). The includer declares pyramid, the farthest depths (reversed Z) of the
// levels of the pyramid.
#pragma once

// Whether a rectangle of the screen (uv) whose nearest depth (the largest with reversed Z) is
// given is behind a depth pyramid of size hiz.xy with hiz.z levels: the finest level whose texels
// are a third of the rectangle covers it with at most four by four texels, and it is hidden when
// its nearest depth is farther than the farthest they hold. A rectangle in front of the near
// plane, or a pyramid without levels, hides nothing.
fn hiz_hidden(lo: vec2f, hi: vec2f, depth: f32, hiz: vec4u) -> bool {
    let a = clamp(lo, vec2f(0.0), vec2f(1.0));
    let b = clamp(hi, vec2f(0.0), vec2f(1.0));
    if (depth >= 1.0 || any(b < a) || hiz.z == 0u) {
        return false;
    }

    let size = vec2f(hiz.xy);
    let span = max((b.x - a.x) * size.x, (b.y - a.y) * size.y);
    let level = min(u32(max(ceil(log2(span / 3.0)), 0.0)), hiz.z - 1u);
    let dims = max(hiz.xy >> vec2u(level), vec2u(1u));
    let ta = min(vec2u(a * vec2f(dims)), dims - 1u);
    let tb = min(vec2u(b * vec2f(dims)), dims - 1u);
    if (any(tb - ta > vec2u(3u))) {
        return false;
    }

    for (var y = ta.y; y <= tb.y; y++) {
        for (var x = ta.x; x <= tb.x; x++) {
            if (depth >= textureLoad(pyramid, vec2u(x, y), i32(level)).r) {
                return false;
            }
        }
    }

    return true;
}
