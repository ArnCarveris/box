// The node of the gate of a terrain anchor: from the 3 by 3 authored heights around its point the
// height of the center, the slope in degrees, and 1 where the ranges and the random value of the
// element keep it, else 0. Parameters (height range, slope range, gate) as TerrainGateNode holds.

fn box_terrain_gate_range(r: vec4f, v: f32) -> f32 {
    if (r.w == 0.0) {
        return 1.0;
    }
    var d = 0.0;
    if (v < r.x) {
        d = r.x - v;
    } else if (v > r.y) {
        d = v - r.y;
    }
    if (d <= 0.0) {
        return 1.0;
    }
    if (r.z > 0.0) {
        return max(1.0 - d / r.z, 0.0);
    }
    return 0.0;
}

fn box_terrain_gate(p: array<vec4u, 4>, i: array<vec4f, 4>, coords: vec4f,
    t: texture_2d<f32>) -> vec4f {
    let height = bitcast<vec4f>(p[0]);
    let slope = bitcast<vec4f>(p[1]);
    let gate = bitcast<vec4f>(p[2]);
    let last = vec2i(textureDimensions(t, 0)) - vec2i(1);
    let c = last / 2;
    let h = textureLoad(t, c, 0).r;
    let x0 = textureLoad(t, clamp(c - vec2i(1, 0), vec2i(0), last), 0).r;
    let x1 = textureLoad(t, clamp(c + vec2i(1, 0), vec2i(0), last), 0).r;
    let z0 = textureLoad(t, clamp(c - vec2i(0, 1), vec2i(0), last), 0).r;
    let z1 = textureLoad(t, clamp(c + vec2i(0, 1), vec2i(0), last), 0).r;
    let s = max(gate.z, 1e-6);
    let n = normalize(vec3f(-(x1 - x0) / (2.0 * s), 1.0, -(z1 - z0) / (2.0 * s)));
    let degrees = acos(clamp(n.y, -1.0, 1.0)) * 180.0 / BOX_TEXGRAPH_PI;
    let w = gate.x * box_terrain_gate_range(height, h) * box_terrain_gate_range(slope, degrees);
    let keep = w >= 1.0 || (w > 0.0 && gate.y < w);
    return vec4f(h, select(0.0, 1.0, keep), degrees, 0.0);
}
