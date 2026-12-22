fn box_terrain_heights_at(t: texture_2d<f32>, q: vec2i) -> f32 {
    let last = vec2i(textureDimensions(t, 0)) - vec2i(1);
    return textureLoad(t, clamp(q, vec2i(0), last), 0).r;
}

fn box_terrain_heights(p: array<vec4u, 4>, i: array<vec4f, 4>, coords: vec4f, window: u32,
    t: texture_2d<f32>) -> vec4f {
    let extent = max(bitcast<vec2f>(p[0].xy), vec2f(1e-6));
    let o = bitcast<vec2f>(box_texgraph_params[window].xy);
    let s = (o + coords.xy) * (vec2f(textureDimensions(t, 0)) - 1.0) / extent;
    let r = round(s);
    if (all(abs(s - r) < vec2f(1e-3))) {
        return vec4f(box_terrain_heights_at(t, vec2i(r)), 0.0, 0.0, 0.0);
    }
    let b = floor(s);
    let f = s - b;
    let q = vec2i(b);
    let a0 = box_terrain_heights_at(t, q);
    let a1 = box_terrain_heights_at(t, q + vec2i(1, 0));
    let a2 = box_terrain_heights_at(t, q + vec2i(0, 1));
    let a3 = box_terrain_heights_at(t, q + vec2i(1, 1));
    return vec4f(mix(mix(a0, a1, f.x), mix(a2, a3, f.x), f.y), 0.0, 0.0, 0.0);
}
