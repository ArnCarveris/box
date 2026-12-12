// The node of the painted masks of a TerrainPaint: the four masks at the texel, bilinear between
// the texels of its tiles, 0 outside them. Parameters (columns, rows, per_row) of the table of the
// tiles at the top of the image, a texel per tile with its slot plus one over red (high) and green
// (low), and the texels of the tiles below it in rows of per_row tiles. The window element is the
// origin of the window in texels from the first texel of the first tile of the table. The serial
// parameter only changes with the pixels, so the graphs that read them evaluate again.

fn box_terrain_paint_texel(t: texture_2d<f32>, q: vec2i, size: vec3i) -> vec4f {
    let tile = vec2i(floor(vec2f(q) / 64.0));
    if (any(tile < vec2i(0)) || tile.x >= size.x || tile.y >= size.y) {
        return vec4f(0.0);
    }
    let e = textureLoad(t, tile, 0);
    let slot = i32(round(e.r * 255.0)) * 256 + i32(round(e.g * 255.0));
    if (slot == 0) {
        return vec4f(0.0);
    }
    let s = slot - 1;
    let at = vec2i((s % size.z) * 64, size.y + (s / size.z) * 64) + q - tile * 64;
    return textureLoad(t, at, 0);
}

fn box_terrain_paint(p: array<vec4u, 4>, i: array<vec4f, 4>, coords: vec4f, window: u32,
    t: texture_2d<f32>) -> vec4f {
    let size = bitcast<vec3i>(p[0].xyz);
    let o = bitcast<vec2f>(box_texgraph_params[window].xy);
    let s = o + coords.xy * 2.0;
    let r = round(s);
    if (all(abs(s - r) < vec2f(1e-3))) {
        return box_terrain_paint_texel(t, vec2i(r), size);
    }
    let b = floor(s);
    let f = s - b;
    let q = vec2i(b);
    let a0 = box_terrain_paint_texel(t, q, size);
    let a1 = box_terrain_paint_texel(t, q + vec2i(1, 0), size);
    let a2 = box_terrain_paint_texel(t, q + vec2i(0, 1), size);
    let a3 = box_terrain_paint_texel(t, q + vec2i(1, 1), size);
    return mix(mix(a0, a1, f.x), mix(a2, a3, f.x), f.y);
}
