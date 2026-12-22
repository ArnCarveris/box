// The line of the outline of a view (gpu_outline.c), blended over its image: around the shape
// the mask covers (red), in the active color next to an active mesh (green), at the hidden
// opacity where no part of the shape near the pixel is in front of the depth of the view (blue).
#include "include/fullscreen.wgsl"
#include "include/tile.wgsl"

// color, current: the colors of the line, linear with straight alpha; params: x the width of the
// line in pixels, y its opacity where the shape is hidden, z the pixels it looks at to each side.
struct Outline {
    color: vec4f,
    current: vec4f,
    params: vec4f,
};

@group(0) @binding(0) var<uniform> outline: Outline;

@group(0) @binding(1) var mask: texture_2d<f32>;

@group(0) @binding(2) var tiles: texture_2d<f32>;

@group(0) @binding(3) var mask_sampler: sampler;

const tile_size = 16;

@fragment fn fs_tiles(f: FullscreenOut) -> @location(0) f32 {
    let start = vec2i(f.pos.xy) * tile_size;
    let texel = 1.0 / vec2f(textureDimensions(mask));
    var covered = 0.0;
    var empty = 0.0;
    for (var y = 1; y < tile_size; y += 4) {
        for (var x = 1; x < tile_size; x += 4) {
            let uv = vec2f(start + vec2i(x, y)) * texel;
            let a = textureSampleLevel(mask, mask_sampler, uv, 0.0).r;
            let b = textureSampleLevel(mask, mask_sampler, uv, 0.0, vec2i(2, 0)).r;
            let c = textureSampleLevel(mask, mask_sampler, uv, 0.0, vec2i(0, 2)).r;
            let d = textureSampleLevel(mask, mask_sampler, uv, 0.0, vec2i(2, 2)).r;
            covered = max(covered, max(max(a, b), max(c, d)));
            empty = max(empty, 1.0 - min(min(a, b), min(c, d)));
        }
    }
    return select(select(0.0, 0.5, covered > 0.0), 1.0, empty == 0.0);
}

@vertex fn vs_line(@builtin(vertex_index) index: u32) -> FullscreenOut {
    let size = vec2i(textureDimensions(tiles));
    let i = i32(index / 6u);
    let p = vec2i(i % size.x, i / size.x);
    let center = textureLoad(tiles, p, 0).r;
    var occupied = center;
    if (center == 0.0) {
        for (var y = -1; y <= 1; y++) {
            for (var x = -1; x <= 1; x++) {
                let q = clamp(p + vec2i(x, y), vec2i(0), size - 1);
                occupied = max(occupied, textureLoad(tiles, q, 0).r);
            }
        }
    }
    let pixels = vec2f(textureDimensions(mask));
    return tile_quad(index % 6u, vec2u(p), f32(tile_size), pixels, occupied != 0.0 && center < 1.0);
}

// A pixel outside the shape is on the line when a pixel of the shape is within the width, with
// an edge one pixel wide that fades out between the width and one pixel past it.
@fragment fn fs(f: FullscreenOut) -> @location(0) vec4f {
    let p = vec2i(f.pos.xy);
    let size = vec2i(textureDimensions(mask));
    let reach = i32(outline.params.z);
    let lo = max(p - vec2i(reach), vec2i(0)) / tile_size;
    let hi = min(p + vec2i(reach), size - vec2i(1)) / tile_size;
    if (textureLoad(tiles, lo, 0).r == 0.0 &&
        textureLoad(tiles, hi, 0).r == 0.0 &&
        textureLoad(tiles, vec2i(lo.x, hi.y), 0).r == 0.0 &&
        textureLoad(tiles, vec2i(hi.x, lo.y), 0).r == 0.0) {
        discard;
    }
    if (textureLoad(mask, p, 0).r > 0.5) {
        discard;
    }

    let width = outline.params.x;
    let limit = (width + 1.0) * (width + 1.0);
    var nearest = limit;
    var front = 0.0;
    var current = 0.0;
    for (var y = -reach; y <= reach; y++) {
        for (var x = -reach; x <= reach; x++) {
            let q = p + vec2i(x, y);
            let d = f32(x * x + y * y);
            if (any(q < vec2i(0)) || any(q >= size) || d >= limit) {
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

    let coverage = clamp(width + 1.0 - sqrt(nearest), 0.0, 1.0);
    if (coverage <= 0.0) {
        discard;
    }

    let color = select(outline.color, outline.current, current > 0.5);
    let alpha = color.a * coverage * select(outline.params.y, 1.0, front > 0.5);
    return vec4f(color.rgb * alpha, alpha);
}
