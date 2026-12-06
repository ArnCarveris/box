// The TexFootprint node: (coverage, height, distance, base) of the shapes of the node at the
// texel. A shape is two elements (box_texture_footprint_pack): (center, half) and (bits, height,
// rim, base), the bits holding the angle as a fraction of a turn in 0..15, the plateau in
// 16..23, the kind in 24..25, the profile in 26..27 and contact in 28. On the world the centers
// are relative to an origin, the window element the origin of the window less it. The distance
// stops at the range of the node above 0, where the base is 0.

const BOX_TEX_FOOTPRINT_FAR: f32 = 1e6;

// Signed distance to the outline of a shape at q along its axes, ellipses approximated
fn box_tex_footprint_sd(kind: u32, q: vec2f, half: vec2f) -> f32 {
    if (kind == 1u) {
        let r = max(half, vec2f(1e-4));
        let k0 = length(q / r);
        let k1 = length(q / (r * r));
        if (k1 < 1e-8) {
            return -min(r.x, r.y);
        }
        return k0 * (k0 - 1.0) / k1;
    }
    let d = abs(q) - half;
    return length(max(d, vec2f(0.0))) + min(max(d.x, d.y), 0.0);
}

// Top of a shape above the base of its object at q along its axes
fn box_tex_footprint_top(bits: u32, q: vec2f, half: vec2f, height: f32, rim: f32) -> f32 {
    let profile = (bits >> 26u) & 3u;
    if (profile == 0u) {
        return height;
    }
    let n = q / max(half, vec2f(1e-4));
    var d = max(abs(n.x), abs(n.y));
    if (((bits >> 24u) & 3u) == 1u) {
        d = length(n);
    }
    if (profile == 1u) {
        let s = clamp(d, 0.0, 1.0);
        return rim + (height - rim) * sqrt(max(1.0 - s * s, 0.0));
    }
    let plateau = f32((bits >> 16u) & 0xffu) / 255.0;
    let s = clamp((d - plateau) / max(1.0 - plateau, 1e-4), 0.0, 1.0);
    return mix(height, rim, s);
}

fn box_tex_footprint(p: array<vec4u, 4>, i: array<vec4f, 4>, coords: vec4f, window: u32)
    -> vec4f {
    let range = bitcast<f32>(p[0].x);
    let first = p[1].x;
    let count = p[1].y;
    var pos = coords.xy;
    var texel = 1.0 / box_texgraph_unit();
    if (box_texgraph_stage.domain == 2u) {
        pos += bitcast<vec2f>(box_texgraph_params[window].xy);
        texel = min(box_texgraph_stage.world.x, box_texgraph_stage.world.y);
    }
    var best = BOX_TEX_FOOTPRINT_FAR;
    var base = 0.0;
    var top = 0.0;
    for (var k = 0u; k < count; k ++) {
        let a = bitcast<vec4f>(box_texgraph_params[first + 2u * k]);
        let b = box_texgraph_params[first + 2u * k + 1u];
        let angle = f32(b.x & 0xffffu) / 65536.0 * 2.0 * BOX_TEXGRAPH_PI;
        let axis = vec2f(cos(angle), sin(angle));
        let r = pos - a.xy;
        let q = vec2f(dot(r, axis), r.y * axis.x - r.x * axis.y);
        let sd = box_tex_footprint_sd((b.x >> 24u) & 3u, q, a.zw);
        if (((b.x >> 28u) & 1u) == 1u && sd < best) {
            best = sd;
            base = bitcast<f32>(b.w);
        }
        if (sd <= 0.0) {
            let h = box_tex_footprint_top(b.x, q, a.zw, bitcast<f32>(b.y), bitcast<f32>(b.z));
            top = max(top, h);
        }
    }
    if (range > 0.0 && best >= range) {
        best = range;
        base = 0.0;
    }
    let coverage = clamp(0.5 - best / texel, 0.0, 1.0);
    return vec4f(coverage, top, best, base);
}
