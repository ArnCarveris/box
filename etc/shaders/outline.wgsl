// The line of the outline of a view (gpu_outline.c), blended over its image: around the shape
// the mask covers (red), in the active color next to an active mesh (green), at the hidden
// opacity where no part of the shape near the pixel is in front of the depth of the view (blue).
#include "include/fullscreen.wgsl"

// color, current: the colors of the line, linear with straight alpha; params: x the width of the
// line in pixels, y its opacity where the shape is hidden, z the pixels it looks at to each side.
struct Outline {
    color: vec4f,
    current: vec4f,
    params: vec4f,
};

@group(0) @binding(0) var<uniform> outline: Outline;

@group(0) @binding(1) var mask: texture_2d<f32>;

// A pixel outside the shape is on the line when a pixel of the shape is within the width, with
// an edge one pixel wide that fades out between the width and one pixel past it.
@fragment fn fs(f: FullscreenOut) -> @location(0) vec4f {
    let p = vec2i(f.pos.xy);
    let size = vec2i(textureDimensions(mask));
    if (textureLoad(mask, p, 0).r > 0.5) {
        discard;
    }

    let width = outline.params.x;
    let reach = i32(outline.params.z);
    var nearest = width + 1.0;
    var front = 0.0;
    var current = 0.0;
    for (var y = -reach; y <= reach; y++) {
        for (var x = -reach; x <= reach; x++) {
            let q = p + vec2i(x, y);
            let d = length(vec2f(f32(x), f32(y)));
            if (any(q < vec2i(0)) || any(q >= size) || d >= width + 1.0) {
                continue;
            }

            let m = textureLoad(mask, q, 0);
            if (m.r > 0.5) {
                nearest = min(nearest, d);
                front = max(front, m.b);
                current = max(current, m.g);
            }
        }
    }

    let coverage = clamp(width + 1.0 - nearest, 0.0, 1.0);
    if (coverage <= 0.0) {
        discard;
    }

    let color = select(outline.color, outline.current, current > 0.5);
    let alpha = color.a * coverage * select(outline.params.y, 1.0, front > 0.5);
    return vec4f(color.rgb * alpha, alpha);
}
