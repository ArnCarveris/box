// The grid of kinds of a TileTerrain (box.tiles) as fs_blend of mesh.wgsl draws it: the
// cell of the dual grid of the kind grid a fragment is in, the variants of the transition atlases
// of its at most four kinds and their weights (blend_tiles). Included by mesh_blend.wgsl after
// BlendFragment, whose slice, cell, f, tx, ty and edge it fills.
#pragma once

fn tile_kind(p: vec2i, size: vec2i) -> u32 {
    let k = u32(round(textureLoad(blend_mask, clamp(p, vec2i(0), size - vec2i(1)), 0).r * 255.0));
    return select(0u, min(k, blending.count - 1u), (blending.flags & BLEND_MASKED) != 0u);
}

fn tile_hash(c: vec2i) -> u32 {
    var h = (bitcast<u32>(c.x) * 0x8da6b343u) ^ (bitcast<u32>(c.y) * 0xd8163841u);
    h = (h ^ (h >> 15u)) * 0x2c1b3c6du;
    h = (h ^ (h >> 12u)) * 0x297a2d39u;
    return h ^ (h >> 15u);
}

fn tile_sort(k: vec4u) -> vec4u {
    let a = vec4u(min(k.x, k.y), max(k.x, k.y), min(k.z, k.w), max(k.z, k.w));
    let b = vec4u(min(a.x, a.z), min(a.y, a.w), max(a.x, a.z), max(a.y, a.w));
    return vec4u(b.x, min(b.y, b.z), max(b.y, b.z), b.w);
}

fn tile_variant(k: vec4u, q: u32, h: u32, extended: bool) -> u32 {
    let m = select(0u, 1u, k.x >= q) | select(0u, 2u, k.y >= q) | select(0u, 4u, k.z >= q) |
        select(0u, 8u, k.w >= q);
    return select(m, 16u + ((h >> 1u) & 15u), m == 15u && extended && (h & 1u) != 0u);
}

fn tile_at(b: BlendFragment, v: u32, cols: f32) -> vec2f {
    let cell = vec2f(f32((v % 4u) + 4u * (v / 16u)), f32((v / 4u) % 4u));
    return (cell + b.f) / vec2f(cols, 4.0);
}

fn tile_cols() -> f32 {
    let dims = vec2f(textureDimensions(blend_albedo));
    return select(4.0, 8.0, dims.x >= dims.y * 1.5);
}

// The cell of the dual grid of the kind grid a fragment of a TileTerrain is in: the slices and
// variants of its at most four kinds, lowest first, the place of the fragment in the cell kept
// from its edges by half the footprint of a pixel, and the gradients of the atlases, their mip
// levels capped so each stays within its cell. Returns the kinds.
fn blend_tiles_cell(o: ptr<function, BlendFragment>) -> u32 {
    let size = vec2i(textureDimensions(blend_mask));
    let p = (*o).uv * vec2f(size) - 0.5;
    let c = vec2i(floor(p));
    let k = vec4u(tile_kind(c, size), tile_kind(c + vec2i(1, 0), size),
        tile_kind(c + vec2i(0, 1), size), tile_kind(c + vec2i(1, 1), size));
    let cols = tile_cols();
    let cell = f32(textureDimensions(blend_albedo).y) * 0.25;
    let gx = (*o).gx * vec2f(size);
    let gy = (*o).gy * vec2f(size);
    let reach = max(max(length(gx), length(gy)) * cell, 1e-6);
    let lod = clamp(log2(reach), 0.0, max(log2(cell) - 1.0, 0.0));
    let squeeze = min(exp2(lod) / reach, 1.0);
    let edge = min(0.5 * reach * squeeze / cell, 0.25);
    (*o).f = clamp(p - floor(p), vec2f(edge), vec2f(1.0 - edge));
    (*o).tx = gx * squeeze / vec2f(cols, 4.0);
    (*o).ty = gy * squeeze / vec2f(cols, 4.0);
    (*o).edge = edge;
    let s = tile_sort(k);
    let h = tile_hash(c);
    var n = 0u;
    for (var j = 0u; j < 4u; j++) {
        if (j > 0u && s[j] == s[j - 1u]) {
            continue;
        }
        (*o).slice[n] = s[j];
        (*o).cell[n] = tile_variant(k, s[j], h, cols > 4.0);
        n++;
    }
    return n;
}

fn blend_tiles(o: ptr<function, BlendFragment>) {
    let n = blend_tiles_cell(o);
    let cols = tile_cols();
    var color = vec3f(0.0);
    var w = vec4f(0.0);
    for (var j = 0u; j < n; j++) {
        let a = textureSampleGrad(blend_albedo, material_sampler, tile_at(*o, (*o).cell[j], cols),
            (*o).slice[j], (*o).tx, (*o).ty);
        let alpha = select(a.a, 1.0, j == 0u);
        color = mix(color, a.rgb, alpha);
        w = w * (1.0 - alpha);
        w[j] = alpha;
    }
    (*o).w = w;
    (*o).albedo = vec4f(color, 1.0);
}
