// Depth of field: a gather bokeh at half resolution from the depth of the view.
//
// fs_prefilter halves the image with a Karis weighted average of each 2x2 block, so a bright
// pixel flickers no more than its neighbors as it moves, and stores the signed circle of
// confusion (CoC) of the block in alpha: the nearest one when any pixel is in front of the focus,
// else the sharpest far one, so a sharp pixel never spreads into the far field. fs_dilate_x and
// fs_dilate_y take the max of the near CoC of the pixels that can reach a pixel, the radius the
// near field gathers over, so a blurred foreground spreads over the sharp pixels behind it.
//
// circle_of_confusion is the one function that turns a pixel into its CoC, by mode: depth_coc
// by its view depth, or tilt_coc by its distance to the sharp band of a tilt shift. A tilt shift
// is far on both sides of the band, so it never reads depth and its near field stays off.
#include "include/effect.wgsl"

struct Dof {
    grid: vec4f,
    // z = (x + y * d) / (z * d + w), the view depth of a reversed Z depth d
    depth: vec4f,
    // focus distance, focus range, near transition, far transition
    focus: vec4f,
    // x: largest radius in half resolution pixels, y: 1 when the near field blurs, z: CoC of a
    // pixel without geometry
    params: vec4f,
    // x: normalized image y of the band center, y: half height of the band, z: transition, all
    // in units of the image height; w: 1 for a tilt shift
    tilt: vec4f,
    // x, y: sin and cos of the band angle, the normal of the band, z: width over height
    tilt_normal: vec4f,
};

@group(0) @binding(2) var<uniform> dof: Dof;
@group(0) @binding(3) var depth_texture: texture_depth_2d;
@group(0) @binding(4) var aux_texture: texture_2d<f32>;
@group(0) @binding(8) var near_texture: texture_2d<f32>;
@group(0) @binding(9) var blur_tiles: texture_2d<f32>;

const TAPS: i32 = 48;
// cos and sin of the golden angle, the turn from one tap to the next
const GOLDEN_TURN = vec2f(-0.7373689, 0.6754903);

// Distance from the camera along its forward axis of a reversed Z depth above 0.
fn view_depth(d: f32) -> f32 {
    return (dof.depth.x + dof.depth.y * d) / max(dof.depth.z * d + dof.depth.w, 1e-20);
}

// Signed CoC of a view depth: -1 in front of the focus at the largest blur, 0 sharp, +1 behind.
fn depth_coc(z: f32) -> f32 {
    let half_range = dof.focus.y * 0.5;
    let near_edge = dof.focus.x - half_range;
    let far_edge = dof.focus.x + half_range;
    if (z < near_edge) {
        if (dof.params.y < 0.5) {
            return 0.0;
        }

        let t = select(1.0, (near_edge - z) / max(dof.focus.z, 1e-20), dof.focus.z > 0.0);
        return -min(t, 1.0);
    }

    if (z > far_edge) {
        let t = select(1.0, (z - far_edge) / max(dof.focus.w, 1e-20), dof.focus.w > 0.0);
        return min(t, 1.0);
    }

    return 0.0;
}

// CoC of a tilt shift of the pixel at uv: 0 in the band, up to 1 past the transition.
fn tilt_coc(uv: vec2f) -> f32 {
    let p = vec2f((uv.x - 0.5) * dof.tilt_normal.z, uv.y - dof.tilt.x);
    let dist = abs(dot(p, dof.tilt_normal.xy));
    if (dof.tilt.z <= 0.0) {
        return select(0.0, 1.0, dist > dof.tilt.y);
    }

    let t = saturate((dist - dof.tilt.y) / dof.tilt.z);
    return t * t * (3.0 - 2.0 * t);
}

// Signed CoC of the full resolution pixel p at uv; depth 0, a pixel without geometry, is far.
fn circle_of_confusion(p: vec2i, uv: vec2f) -> f32 {
    if (dof.tilt.w > 0.5) {
        return tilt_coc(uv);
    }

    let d = textureLoad(depth_texture, p, 0);
    if (d <= 0.0) {
        return dof.params.z;
    }

    return depth_coc(view_depth(d));
}

@fragment fn fs_mark(v: FullscreenOut) -> @location(0) vec4f {
    let edge = i32(dof.grid.w) * 2;
    let start = vec2i(v.pos.xy) * edge;
    let size = vec2i(textureDimensions(input_texture));
    if (dof.tilt.w > 0.5) {
        let a = (vec2f(start) + 0.5) / vec2f(size);
        let b = (vec2f(min(start + edge, size)) - 0.5) / vec2f(size);
        let coc = max(max(tilt_coc(a), tilt_coc(b)),
            max(tilt_coc(vec2f(a.x, b.y)), tilt_coc(vec2f(b.x, a.y))));
        return vec4f(0.0, select(0.0, 1.0, coc > 0.0), 0.0, 0.0);
    }

    var zmin = vec4f(1.0);
    var zmax = vec4f(0.0);
    let unit = 1.0 / vec2f(size);
    for (var y = 1; y < edge; y += 4) {
        for (var x = 1; x < edge; x += 4) {
            let uv = vec2f(start + vec2i(x, y)) * unit;
            let a = textureGather(depth_texture, input_sampler, uv);
            let b = textureGather(depth_texture, input_sampler, uv, vec2i(2, 0));
            let c = textureGather(depth_texture, input_sampler, uv, vec2i(0, 2));
            let d = textureGather(depth_texture, input_sampler, uv, vec2i(2, 2));
            zmin = min(zmin, min(min(a, b), min(c, d)));
            zmax = max(zmax, max(max(a, b), max(c, d)));
        }
    }
    let lo = min(min(zmin.x, zmin.y), min(zmin.z, zmin.w));
    let hi = max(max(zmax.x, zmax.y), max(zmax.z, zmax.w));
    let near = hi > 0.0 && depth_coc(view_depth(hi)) < 0.0;
    let far = lo <= 0.0 || depth_coc(view_depth(lo)) > 0.0;
    return vec4f(select(vec2f(0.0), vec2f(1.0), vec2<bool>(near, far)), 0.0, 0.0);
}

@fragment fn fs_expand(v: FullscreenOut) -> @location(0) vec4f {
    let size = vec2i(textureDimensions(input_texture));
    let n = i32(dof.grid.z / dof.grid.w);
    let p = vec2i(v.pos.xy) * n;
    let reach = i32(ceil((ceil(dof.params.x) + 2.0) / dof.grid.w));
    let wide = reach > 4;
    let r = select(reach, 1, wide || dof.params.y < 0.5);
    var mask = vec2f(0.0);
    for (var y = -r; y < n + r; y++) {
        for (var x = -r; x < n + r; x++) {
            let q = clamp(p + vec2i(x, y), vec2i(0), size - 1);
            let m = textureLoad(input_texture, q, 0).xy;
            mask.x = max(mask.x, m.x);
            if (min(x, y) >= -1 && max(x, y) <= n) {
                mask.y = max(mask.y, m.y);
            }
        }
    }
    return vec4f(select(mask.x, dof.params.y, wide), mask.y, 0.0, 0.0);
}

fn blur_quad(i: u32, index: u32, field: vec2f) -> FullscreenOut {
    let cols = textureDimensions(blur_tiles).x;
    let tile = vec2u(index % cols, index / cols);
    let mask = textureLoad(blur_tiles, tile, 0).xy;
    let corner = vec2f(select(0.0, 1.0, i == 2u || i == 3u || i == 5u),
        select(0.0, 1.0, i == 1u || i >= 4u));
    let uv = (vec2f(tile) + corner) * dof.grid.z / dof.grid.xy;
    var o: FullscreenOut;
    let pos = select(vec2f(0.0), uv, dot(field, mask) > 0.0);
    o.pos = vec4f(pos * vec2f(2.0, -2.0) + vec2f(-1.0, 1.0), 0.0, 1.0);
    o.uv = uv;
    return o;
}

@vertex fn vs_blur(@builtin(vertex_index) index: u32) -> FullscreenOut {
    return blur_quad(index % 6u, index / 6u, vec2f(1.0));
}

@vertex fn vs_near(@builtin(vertex_index) index: u32) -> FullscreenOut {
    return blur_quad(index % 6u, index / 6u, vec2f(1.0, 0.0));
}

@vertex fn vs_far(@builtin(vertex_index) index: u32) -> FullscreenOut {
    return blur_quad(index % 6u, index / 6u, vec2f(0.0, 1.0));
}

@fragment fn fs_prefilter(v: FullscreenOut) -> @location(0) vec4f {
    let size = vec2i(textureDimensions(input_texture));
    let full = vec2f(size);
    let base = vec2i(v.pos.xy) * 2;
    var color = vec3f(0.0);
    var weight = 0.0;
    var nearest = 0.0;
    var sharpest = 1.0;
    for (var i = 0; i < 4; i++) {
        let p = min(base + vec2i(i & 1, i >> 1u), size - 1);
        let c = max(textureLoad(input_texture, p, 0).rgb, vec3f(0.0));
        let coc = circle_of_confusion(p, (vec2f(p) + 0.5) / full);
        let w = 1.0 / (1.0 + luminance(c));
        color += c * w;
        weight += w;
        nearest = min(nearest, coc);
        sharpest = min(sharpest, max(coc, 0.0));
    }

    return vec4f(color / weight, select(sharpest, nearest, nearest < 0.0));
}

// Largest near CoC along one axis of the pixels whose blur reaches this pixel.
fn dilate(p: vec2i, axis: vec2i, from_alpha: bool) -> vec4f {
    let size = vec2i(textureDimensions(input_texture));
    let radius = dof.params.x;
    let r = i32(ceil(radius));
    var result = 0.0;
    for (var i = -r; i <= r; i++) {
        let q = clamp(p + axis * i, vec2i(0), size - 1);
        let s = textureLoad(input_texture, q, 0);
        let n = select(s.r, max(-s.a, 0.0), from_alpha);
        if (n * radius + 1.0 >= f32(abs(i))) {
            result = max(result, n);
        }
    }

    return vec4f(result, 0.0, 0.0, 1.0);
}

@fragment fn fs_dilate_x(v: FullscreenOut) -> @location(0) vec4f {
    return dilate(vec2i(v.pos.xy), vec2i(1, 0), true);
}

@fragment fn fs_dilate_y(v: FullscreenOut) -> @location(0) vec4f {
    return dilate(vec2i(v.pos.xy), vec2i(0, 1), false);
}

// Offset of tap i of a disc of radius 1, a golden angle spiral of uniform density. dir is the
// direction of the tap, turned by the golden angle for the next one, so a tap needs no sin or cos.
fn tap(i: i32, dir: ptr<function, vec2f>) -> vec2f {
    let d = *dir;
    let t = GOLDEN_TURN;
    *dir = vec2f(d.x * t.x - d.y * t.y, d.x * t.y + d.y * t.x);
    return d * sqrt((f32(i) + 0.5) / f32(TAPS));
}

// Texel of the half image under a tap: the nearest one, so the CoC of a tap is exact.
fn tap_texel(p: vec2f, o: vec2f) -> vec4f {
    let size = vec2i(textureDimensions(input_texture));
    return textureLoad(input_texture, clamp(vec2i(floor(p + o)), vec2i(0), size - 1), 0);
}

// The far field: rgb the blurred color, alpha the far CoC of the pixel.
@fragment fn fs_gather_far(v: FullscreenOut) -> @location(0) vec4f {
    let center = textureLoad(input_texture, vec2i(v.pos.xy), 0);
    let c0 = max(center.a, 0.0);
    let radius = c0 * dof.params.x;
    if (radius < 0.5) {
        return vec4f(center.rgb, c0);
    }

    var sum = center.rgb;
    var weight = 1.0;
    var dir = vec2f(1.0, 0.0);
    for (var i = 0; i < TAPS; i++) {
        let o = tap(i, &dir) * radius;
        let s = tap_texel(v.pos.xy, o);
        let c = min(max(s.a, 0.0), c0);
        let w = select(0.0, saturate(c * dof.params.x - length(o) + 0.5), c > 0.0);
        sum += s.rgb * w;
        weight += w;
    }

    return vec4f(sum / weight, c0);
}

// The near field, premultiplied by its coverage.
@fragment fn fs_gather_near(v: FullscreenOut) -> @location(0) vec4f {
    let p = vec2i(v.pos.xy);
    let radius = textureLoad(aux_texture, p, 0).r * dof.params.x;
    if (radius < 0.5) {
        return vec4f(0.0);
    }

    let own = max(-textureLoad(input_texture, p, 0).a, 0.0) * dof.params.x;
    var sum = vec3f(0.0);
    var weight = 0.0;
    var dir = vec2f(1.0, 0.0);
    for (var i = 0; i < TAPS; i++) {
        let o = tap(i, &dir) * radius;
        let s = tap_texel(v.pos.xy, o);
        let n = max(-s.a, 0.0);
        let w = select(0.0, saturate(n * dof.params.x - length(o) + 0.5), n > 0.0);
        sum += s.rgb * w;
        weight += w;
    }

    let alpha = saturate(max(2.0 * weight / f32(TAPS), own - 0.5));
    return vec4f(sum / max(weight, 1e-4) * alpha, alpha);
}

fn median3(a: vec4f, b: vec4f, c: vec4f) -> vec4f {
    return max(min(a, b), min(max(a, b), c));
}

fn sorted_row(x: vec3i, y: i32) -> mat3x4f {
    let a = textureLoad(input_texture, vec2i(x.x, y), 0);
    let b = textureLoad(input_texture, vec2i(x.y, y), 0);
    let c = textureLoad(input_texture, vec2i(x.z, y), 0);
    return mat3x4f(min(min(a, b), c), median3(a, b, c), max(max(a, b), c));
}

// Median of each channel of the 3x3 pixels around a pixel.
@fragment fn fs_post(v: FullscreenOut) -> @location(0) vec4f {
    let size = vec2i(textureDimensions(input_texture));
    let p = vec2i(v.pos.xy);
    let x = vec3i(max(p.x - 1, 0), p.x, min(p.x + 1, size.x - 1));
    let a = sorted_row(x, max(p.y - 1, 0));
    let b = sorted_row(x, p.y);
    let c = sorted_row(x, min(p.y + 1, size.y - 1));
    return median3(max(max(a[0], b[0]), c[0]), median3(a[1], b[1], c[1]),
        min(min(a[2], b[2]), c[2]));
}

fn far_layer(v: FullscreenOut) -> vec4f {
    let p = vec2i(v.pos.xy);
    let coc = circle_of_confusion(p, v.uv);
    let w = saturate(coc * dof.params.x * 2.0 - 0.5);
    if (w <= 0.0) {
        return vec4f(0.0);
    }

    let size = vec2i(textureDimensions(aux_texture));
    let pos = v.uv * vec2f(size) - 0.5;
    let base = floor(pos);
    let f = pos - base;
    var sum = vec3f(0.0);
    var weight = 0.0;
    for (var i = 0; i < 4; i++) {
        let o = vec2i(i & 1, i >> 1u);
        let s = textureLoad(aux_texture, clamp(vec2i(base) + o, vec2i(0), size - 1), 0);
        let bx = select(1.0 - f.x, f.x, o.x == 1);
        let by = select(1.0 - f.y, f.y, o.y == 1);
        let tw = bx * by * saturate(s.a * dof.params.x * 2.0);
        sum += s.rgb * tw;
        weight += tw;
    }

    let opacity = select(0.0, w, weight > 1e-4);
    return vec4f(sum * (opacity / max(weight, 1e-6)), opacity);
}

@fragment fn fs_far_layer(v: FullscreenOut) -> @location(0) vec4f {
    return far_layer(v);
}

@fragment fn fs_near_layer(v: FullscreenOut) -> @location(0) vec4f {
    return textureSampleLevel(near_texture, input_sampler, v.uv, 0.0);
}

@fragment fn fs_composite(v: FullscreenOut) -> @location(0) vec4f {
    let src = textureLoad(input_texture, vec2i(v.pos.xy), 0);
    let layer = far_layer(v);
    let far = vec4f(layer.rgb + src.rgb * (1.0 - layer.a), src.a);
    if (dof.params.y < 0.5) {
        return far;
    }

    let near = textureSampleLevel(near_texture, input_sampler, v.uv, 0.0);
    return near + far * (1.0 - near.a);
}
