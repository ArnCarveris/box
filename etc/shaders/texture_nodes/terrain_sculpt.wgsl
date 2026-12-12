// The node of a tile of the height deltas of a terrain sculpt: the delta at the texel, bilinear
// between the deltas of the tile, 0 outside it. Parameters (spacing, range). The window element
// is the origin of the window in deltas from the first delta of the tile. A delta is 16 bits over
// red (high) and green (low), 32768 for 0, range / 32768 meters a step. The serial parameter
// only changes with the pixels, so the graphs that read them evaluate again.

fn box_terrain_sculpt_delta(t: texture_2d<f32>, q: vec2i, range: f32) -> f32 {
    if (any(q < vec2i(0)) || any(q >= vec2i(textureDimensions(t, 0)))) {
        return 0.0;
    }
    let c = textureLoad(t, q, 0);
    let v = round(c.r * 255.0) * 256.0 + round(c.g * 255.0);
    return (v - 32768.0) / 32768.0 * range;
}

fn box_terrain_sculpt(p: array<vec4u, 4>, i: array<vec4f, 4>, coords: vec4f, window: u32,
    t: texture_2d<f32>) -> vec4f {
    let spacing = bitcast<f32>(p[0].x);
    let range = bitcast<f32>(p[0].y);
    let o = bitcast<vec2f>(box_texgraph_params[window].xy);
    let s = o + coords.xy / spacing;
    let r = round(s);
    if (all(abs(s - r) < vec2f(1e-3))) {
        return vec4f(box_terrain_sculpt_delta(t, vec2i(r), range), 0.0, 0.0, 0.0);
    }
    let b = floor(s);
    let f = s - b;
    let q = vec2i(b);
    let a0 = box_terrain_sculpt_delta(t, q, range);
    let a1 = box_terrain_sculpt_delta(t, q + vec2i(1, 0), range);
    let a2 = box_terrain_sculpt_delta(t, q + vec2i(0, 1), range);
    let a3 = box_terrain_sculpt_delta(t, q + vec2i(1, 1), range);
    return vec4f(mix(mix(a0, a1, f.x), mix(a2, a3, f.x), f.y), 0.0, 0.0, 0.0);
}
