// The TexAreaDistance node: the signed distance in meters to a shape on the ground, negative
// inside. Parameters (kind, width, range, angle), (half, 0, 0), then the array header. The array
// is (reference point, inside, 0), (center, 0, 0), then (start, end) of each segment of the
// outline near the window (box_texture_area_pack). On the world the points are relative to the
// origin of the window. Whether a texel is inside a polygon is whether the reference point is,
// flipped by each segment that crosses the line from the texel to it.

const BOX_TEX_AREA_FAR: f32 = 1e6;

fn box_tex_area_cross(a: vec2f, b: vec2f) -> f32 {
    return a.x * b.y - a.y * b.x;
}

fn box_tex_area_segment_sq(p: vec2f, a: vec2f, b: vec2f) -> f32 {
    let pa = p - a;
    let ba = b - a;
    let h = clamp(dot(pa, ba) / max(dot(ba, ba), 1e-12), 0.0, 1.0);
    let e = pa - ba * h;
    return dot(e, e);
}

// Whether the segment from a to b crosses the segment from p to r
fn box_tex_area_crosses(p: vec2f, r: vec2f, a: vec2f, b: vec2f) -> bool {
    let d = r - p;
    let sa = box_tex_area_cross(d, a - p) >= 0.0;
    let sb = box_tex_area_cross(d, b - p) >= 0.0;
    if (sa == sb) {
        return false;
    }
    let e = b - a;
    return (box_tex_area_cross(e, p - a) >= 0.0) != (box_tex_area_cross(e, r - a) >= 0.0);
}

// Distance to an ellipse of half sizes h at q along its axes, negative inside
fn box_tex_area_ellipse(q: vec2f, h: vec2f) -> f32 {
    let r = max(h, vec2f(1e-4));
    let p = abs(q);
    let k = (r.x * r.x - r.y * r.y);
    var t = vec2f(0.70710678);
    for (var i = 0; i < 4; i ++) {
        let x = r * t;
        let e = vec2f(k * t.x * t.x * t.x / r.x, -k * t.y * t.y * t.y / r.y);
        let rr = length(x - e);
        let qq = length(p - e);
        if (qq < 1e-6) {
            break;
        }
        t = clamp(((p - e) * rr / qq + e) / r, vec2f(0.0), vec2f(1.0));
        t = t / max(length(t), 1e-9);
    }
    let d = length(p - r * t);
    let n = p / r;
    return select(d, -d, dot(n, n) < 1.0);
}

fn box_tex_area_distance(p: array<vec4u, 4>, i: array<vec4f, 4>, coords: vec4f) -> vec4f {
    let kind = p[0].x;
    let width = bitcast<f32>(p[0].y);
    let range = bitcast<f32>(p[0].z);
    let angle = bitcast<f32>(p[0].w) * BOX_TEXGRAPH_PI / 180.0;
    let half = bitcast<vec2f>(p[1].xy);
    let first = p[2].x;
    let count = p[2].y;
    let pos = coords.xy;
    var d = BOX_TEX_AREA_FAR * BOX_TEX_AREA_FAR;
    if (count < 2u) {
        return vec4f(range, 0.0, 0.0, 0.0);
    }
    let head = box_texgraph_params[first];
    let center = bitcast<vec2f>(box_texgraph_params[first + 1u].xy);
    if (head.w == 1u) {
        var scale = 1.0;
        var a = bitcast<vec4f>(box_texgraph_params[first + 2u]);
        for (var k = 3u; k < count; k ++) {
            let b = bitcast<vec4f>(box_texgraph_params[first + k]);
            let ab = b.xy - a.xy;
            let t = clamp(dot(pos - a.xy, ab) / max(dot(ab, ab), 1e-12), 0.0, 1.0);
            let e = pos - a.xy - t * ab;
            let dist = dot(e, e);
            if (b.w == 0.0 && dist < d) {
                d = dist;
                scale = mix(a.z, b.z, t);
            }
            a = b;
        }
        d = sqrt(d) - 0.5 * width * scale;
    } else if (kind >= 2u) {
        let axis = vec2f(cos(angle), sin(angle));
        let r = pos - center;
        let q = vec2f(dot(r, axis), r.y * axis.x - r.x * axis.y);
        if (kind == 2u) {
            d = box_tex_area_ellipse(q, half);
        } else {
            let e = abs(q) - half;
            d = length(max(e, vec2f(0.0))) + min(max(e.x, e.y), 0.0);
        }
        if (width > 0.0) {
            d = abs(d) - 0.5 * width;
        }
    } else {
        let reference = bitcast<vec2f>(head.xy);
        var inside = head.z == 1u;
        for (var k = 2u; k < count; k ++) {
            let s = bitcast<vec4f>(box_texgraph_params[first + k]);
            d = min(d, box_tex_area_segment_sq(pos, s.xy, s.zw));
            if (kind == 0u && box_tex_area_crosses(pos, reference, s.xy, s.zw)) {
                inside = !inside;
            }
        }
        d = sqrt(d);
        if (width > 0.0) {
            d = d - 0.5 * width;
        } else if (kind == 0u && inside) {
            d = -d;
        }
    }
    return vec4f(clamp(d, -range, range), 0.0, 0.0, 0.0);
}
