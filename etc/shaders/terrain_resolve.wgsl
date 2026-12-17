// The resolve of the biome of a Terrain on the GPU (gpu_terrain_resolve.c), per tile and per
// level, the same algorithm as the CPU reference (src/terrain/resolve.c). Each pass renders a
// rectangle of its target with a viewport, so the position of a fragment is its texel.
//
// fs_stack composites the rule images by the ops into the weights of 16 palette slices, 16 bytes
// per texel of a layer of an rgba32uint array; a pass reads at most 14 images and continues the
// weights of the pass before. The layers of an area composite into weights of their own, which
// its composite op folds into the weights below by the coverage of the area. fs_pins finds the pin of every corner of the window, fs_palette the
// four ids of every cell, fs_weights the weights of the texels of the cells in the control atlas
// and fs_deficit the largest deficit of each cell.
//
// The window is the cells of the tile grown by a cell and a texel: geo.y intervals a cell, geo.z
// cells across the tile, the first corner of the tile at texel geo.y + 1.
#include "include/fullscreen.wgsl"

struct Resolve {
    geo: vec4u,             // texels of the window, intervals of a cell, cells, palette slices
    run: vec4u,             // layer written by fs_stack, ops, 1 to continue, fallback slice
    out: vec4u,             // corner of the rectangle written, images of the pass, 1 for the last
    pad: vec4u,
    global_ids: array<vec4u, 4>,
    ops: array<vec4u, 32>,  // 128 ops: weight index, slice << 8, blend << 16, kind << 20, area << 24
    keep: array<vec4u, 8>,  // slices kept below each of 16 areas, two words each
};

@group(0) @binding(0) var<uniform> r: Resolve;
@group(0) @binding(1) var state: texture_2d_array<u32>;
@group(0) @binding(2) var pins: texture_2d<u32>;
@group(0) @binding(3) var ids: texture_2d<f32>;
@group(0) @binding(4) var rule0: texture_2d<f32>;
@group(0) @binding(5) var rule1: texture_2d<f32>;
@group(0) @binding(6) var rule2: texture_2d<f32>;
@group(0) @binding(7) var rule3: texture_2d<f32>;
@group(0) @binding(8) var rule4: texture_2d<f32>;
@group(0) @binding(9) var rule5: texture_2d<f32>;
@group(0) @binding(10) var rule6: texture_2d<f32>;
@group(0) @binding(11) var rule7: texture_2d<f32>;
@group(0) @binding(12) var rule8: texture_2d<f32>;
@group(0) @binding(13) var rule9: texture_2d<f32>;
@group(0) @binding(14) var rule10: texture_2d<f32>;
@group(0) @binding(15) var rule11: texture_2d<f32>;
@group(0) @binding(16) var rule12: texture_2d<f32>;
@group(0) @binding(17) var rule13: texture_2d<f32>;


const NO_ID: u32 = 255u;
const BLEND_ADD: u32 = 1u;
const BLEND_MULTIPLY: u32 = 2u;
const BLEND_MAX: u32 = 3u;
const AREA_ADD: u32 = 1u;
const AREA_MULTIPLY: u32 = 2u;
const OP_AREA_LAYER: u32 = 1u;
const OP_COMPOSITE: u32 = 2u;

// Layers of the state that hold the palette slices.
fn state_layers() -> u32 {
    return min((r.geo.w + 15u) / 16u, 4u);
}

// The bytes of the weights of a texel of the state, a palette slice each.
fn state_bytes(p: vec2i) -> array<u32, 64> {
    var b: array<u32, 64>;
    for (var k = 0u; k < state_layers(); k++) {
        let q = textureLoad(state, p, k, 0);
        for (var c = 0u; c < 4u; c++) {
            for (var j = 0u; j < 4u; j++) {
                b[16u * k + 4u * c + j] = (q[c] >> (8u * j)) & 0xFFu;
            }
        }
    }
    return b;
}

// The byte of the weight of one palette slice at a texel of the state.
fn state_byte(p: vec2i, slice: u32) -> u32 {
    let q = textureLoad(state, p, min(slice / 16u, 3u), 0);
    return (q[(slice % 16u) / 4u] >> (8u * (slice % 4u))) & 0xFFu;
}

fn rule_texel(i: u32, p: vec2i) -> vec4f {
    switch i {
        case 0u: { return textureLoad(rule0, p, 0); }
        case 1u: { return textureLoad(rule1, p, 0); }
        case 2u: { return textureLoad(rule2, p, 0); }
        case 3u: { return textureLoad(rule3, p, 0); }
        case 4u: { return textureLoad(rule4, p, 0); }
        case 5u: { return textureLoad(rule5, p, 0); }
        case 6u: { return textureLoad(rule6, p, 0); }
        case 7u: { return textureLoad(rule7, p, 0); }
        case 8u: { return textureLoad(rule8, p, 0); }
        case 9u: { return textureLoad(rule9, p, 0); }
        case 10u: { return textureLoad(rule10, p, 0); }
        case 11u: { return textureLoad(rule11, p, 0); }
        case 12u: { return textureLoad(rule12, p, 0); }
        default: { return textureLoad(rule13, p, 0); }
    }
}

// Composite a weight onto weights by a BiomeBlend.
fn stack_blend(w: ptr<function, array<f32, 64>>, slice: u32, blend: u32, value: f32) {
    if (blend == BLEND_ADD) {
        (*w)[slice] += value;
    } else if (blend == BLEND_MULTIPLY) {
        (*w)[slice] *= value;
    } else if (blend == BLEND_MAX) {
        (*w)[slice] = max((*w)[slice], value);
    } else {
        for (var m = 0u; m < r.geo.w; m++) {
            (*w)[m] *= 1.0 - value;
        }
        (*w)[slice] += value;
    }
}

// Normalize weights to sum to 1, the whole weight to the fallback where they sum to 0.
fn stack_normalize(w: ptr<function, array<f32, 64>>) {
    var sum = 0.0;
    for (var m = 0u; m < r.geo.w; m++) {
        sum += (*w)[m];
    }
    for (var m = 0u; m < r.geo.w; m++) {
        if (sum > 1e-6) {
            (*w)[m] = (*w)[m] / sum;
        } else {
            (*w)[m] = select(0.0, 1.0, m == r.run.w);
        }
    }
}

// Composite the weights a of the biome of an area onto w by its coverage c, as the CPU
// reference does (box_terrain_stack_composite), and clear a.
fn stack_composite(w: ptr<function, array<f32, 64>>, a: ptr<function, array<f32, 64>>,
        op: u32, c: f32) {
    let first = min((op >> 8u) & 0xFFu, r.geo.w - 1u);
    let mode = (op >> 16u) & 0xFu;
    let area = (op >> 24u) & 0xFu;
    let keep = vec2u(r.keep[area / 2u][2u * (area % 2u)], r.keep[area / 2u][2u * (area % 2u) + 1u]);
    stack_normalize(w);
    var sum = 0.0;
    for (var m = 0u; m < r.geo.w; m++) {
        sum += (*a)[m];
    }
    if (sum > 1.0) {
        for (var m = 0u; m < r.geo.w; m++) {
            (*a)[m] /= sum;
        }
    }
    sum = min(sum, 1.0);
    if (mode == AREA_ADD) {
        for (var m = 0u; m < r.geo.w; m++) {
            (*w)[m] += c * (*a)[m];
        }
    } else if (mode == AREA_MULTIPLY) {
        for (var m = 0u; m < r.geo.w; m++) {
            (*w)[m] *= 1.0 - c * (*a)[m];
        }
    } else {
        var rest = 0.0;
        for (var m = 0u; m < r.geo.w; m++) {
            let kept = ((keep[m / 32u] >> (m % 32u)) & 1u) == 1u;
            rest += select((*w)[m], 0.0, kept);
            (*w)[m] = (1.0 - c) * (*w)[m] + c * ((*a)[m] + select(0.0, (1.0 - sum) * (*w)[m], kept));
        }
        (*w)[first] += c * (1.0 - sum) * rest;
    }
    stack_normalize(w);
    for (var m = 0u; m < r.geo.w; m++) {
        (*a)[m] = 0.0;
    }
}

@fragment fn fs_stack(v: FullscreenOut) -> @location(0) vec4u {
    let p = vec2i(floor(v.pos.xy)) - vec2i(r.out.xy);
    var w: array<f32, 64>;
    var a: array<f32, 64>;
    if (r.run.z != 0u) {
        let b = state_bytes(p);
        for (var m = 0u; m < r.geo.w; m++) {
            w[m] = f32(b[m]) / 255.0;
        }
    }
    var inputs: array<vec4f, 14>;
    for (var i = 0u; i < min(r.out.z, 14u); i++) {
        inputs[i] = rule_texel(i, p);
    }
    for (var k = 0u; k < r.run.y; k++) {
        let op = r.ops[k / 4u][k % 4u];
        let input = op & 0xFFu;
        let slice = (op >> 8u) & 0xFFu;
        let blend = (op >> 16u) & 0xFu;
        let kind = (op >> 20u) & 0x3u;
        let value = clamp(inputs[min(input / 4u, 13u)][input % 4u], 0.0, 1.0);
        if (kind == OP_COMPOSITE) {
            stack_composite(&w, &a, op, value);
        } else if (slice < r.geo.w) {
            if (kind == OP_AREA_LAYER) {
                stack_blend(&a, slice, blend, value);
            } else {
                stack_blend(&w, slice, blend, value);
            }
        }
    }
    var sum = 0.0;
    for (var m = 0u; m < r.geo.w; m++) {
        sum += w[m];
    }
    let last = r.out.w != 0u;
    for (var m = 0u; m < r.geo.w; m++) {
        if (sum > 1e-6) {
            w[m] = w[m] / sum;
        } else if (last) {
            w[m] = select(0.0, 1.0, m == r.run.w);
        }
    }
    let g = 16u * r.run.x;
    return vec4u(
        pack4x8unorm(vec4f(w[g], w[g + 1u], w[g + 2u], w[g + 3u])),
        pack4x8unorm(vec4f(w[g + 4u], w[g + 5u], w[g + 6u], w[g + 7u])),
        pack4x8unorm(vec4f(w[g + 8u], w[g + 9u], w[g + 10u], w[g + 11u])),
        pack4x8unorm(vec4f(w[g + 12u], w[g + 13u], w[g + 14u], w[g + 15u])));
}

// Texel of the window of the first corner of the tile.
fn window_origin() -> i32 {
    return i32(r.geo.y) + 1;
}

@fragment fn fs_pins(v: FullscreenOut) -> @location(0) vec4u {
    let c = vec2i(floor(v.pos.xy)) - vec2i(r.out.xy) - vec2i(1);
    let center = vec2i(window_origin()) + c * i32(r.geo.y);
    var sums: array<u32, 64>;
    for (var dz = -1; dz <= 1; dz++) {
        for (var dx = -1; dx <= 1; dx++) {
            let b = state_bytes(center + vec2i(dx, dz));
            for (var m = 0u; m < r.geo.w; m++) {
                sums[m] += b[m];
            }
        }
    }
    var pin = r.run.w;
    var best = 0u;
    for (var m = 0u; m < r.geo.w; m++) {
        if (sums[m] > best) {
            best = sums[m];
            pin = m;
        }
    }
    return vec4u(pin, 0u, 0u, 0u);
}

// The pin of a corner, from -1 to cells + 1.
fn pin_at(c: vec2i) -> u32 {
    return textureLoad(pins, c + vec2i(1), 0).x;
}

@fragment fn fs_palette(v: FullscreenOut) -> @location(0) vec4f {
    let k = vec2i(floor(v.pos.xy)) - vec2i(r.out.xy) - vec2i(1);
    var chosen = array<u32, 4>(NO_ID, NO_ID, NO_ID, NO_ID);
    var used = 0u;
    for (var i = 0; i < 4; i++) {
        let pin = pin_at(k + vec2i(i % 2, i / 2));
        var seen = false;
        for (var j = 0u; j < used; j++) {
            seen = seen || chosen[j] == pin;
        }
        if (!seen) {
            chosen[used] = pin;
            used += 1u;
        }
    }
    var sums: array<u32, 64>;
    let first = vec2i(window_origin()) + k * i32(r.geo.y);
    for (var z = 0; z <= i32(r.geo.y); z++) {
        for (var x = 0; x <= i32(r.geo.y); x++) {
            let b = state_bytes(first + vec2i(x, z));
            for (var m = 0u; m < r.geo.w; m++) {
                sums[m] += b[m];
            }
        }
    }
    for (var j = 0u; j < used; j++) {
        sums[chosen[j]] = 0u;
    }
    while (used < 4u) {
        var best = 0u;
        var pick = NO_ID;
        for (var m = 0u; m < r.geo.w; m++) {
            if (sums[m] > best) {
                best = sums[m];
                pick = m;
            }
        }
        if (pick == NO_ID) {
            break;
        }
        sums[pick] = 0u;
        chosen[used] = pick;
        used += 1u;
    }
    for (var i = 1; i < 4; i++) {
        var j = i;
        while (j > 0 && chosen[j - 1] > chosen[j]) {
            let swap = chosen[j];
            chosen[j] = chosen[j - 1];
            chosen[j - 1] = swap;
            j -= 1;
        }
    }
    for (var j = 0u; j < used; j++) {
        let lane = chosen[j];
        let word = r.global_ids[lane / 16u][(lane / 4u) % 4u];
        chosen[j] = (word >> (8u * (lane % 4u))) & 255u;
    }
    return vec4f(f32(chosen[0]), f32(chosen[1]), f32(chosen[2]), f32(chosen[3])) / 255.0;
}

// The ids of a cell, from -1 to cells.
fn ids_at(k: vec2i) -> vec4u {
    return vec4u(round(textureLoad(ids, k + vec2i(1), 0) * 255.0));
}

// Whether a slice is alive at a corner: in the ids of the four cells around it.
fn alive(c: vec2i, slice: u32) -> bool {
    var found = 0u;
    for (var i = 0; i < 4; i++) {
        let q = ids_at(c + vec2i(i % 2 - 1, i / 2 - 1));
        found += select(0u, 1u, any(q == vec4u(slice)));
    }
    return found == 4u;
}

// The weights of a texel of a cell, in the order of its ids, and its deficit.
struct CellTexel {
    w: vec4f,
    deficit: f32,
};

fn cell_texel(k: vec2i, t: vec2i) -> CellTexel {
    let q = ids_at(k);
    let cell = f32(r.geo.y);
    let p = vec2i(window_origin()) + k * i32(r.geo.y) + t;
    let u = f32(t.x) / cell;
    let v = f32(t.y) / cell;
    let b = array<f32, 4>((1.0 - u) * (1.0 - v), u * (1.0 - v), (1.0 - u) * v, u * v);
    var kept = vec4f(0.0);
    var share = vec4f(0.0);
    var deficit = 1.0;
    for (var s = 0u; s < 4u; s++) {
        if (q[s] == NO_ID) {
            continue;
        }
        let mask = (1u << (q[s] % 32u)) - 1u;
        let lane = countOneBits(r.pad[q[s] / 32u] & mask) +
            select(0u, countOneBits(r.pad.x), q[s] >= 32u);
        var support = 0.0;
        for (var c = 0; c < 4; c++) {
            let corner = k + vec2i(c % 2, c / 2);
            support += select(0.0, b[c], alive(corner, q[s]));
            share[s] += select(0.0, b[c], pin_at(corner) == lane);
        }
        kept[s] = f32(state_byte(p, lane)) / 255.0 * support;
        deficit -= kept[s];
    }
    return CellTexel(kept + deficit * share, deficit);
}

@fragment fn fs_weights(v: FullscreenOut) -> @location(0) vec4f {
    let side = i32(r.geo.y) + 1;
    let l = vec2i(floor(v.pos.xy)) - vec2i(r.out.xy);
    let e = cell_texel(l / side, l % side);
    var q = vec3i(floor(vec3f(0.5) + 255.0 * clamp(e.w.xyz, vec3f(0.0), vec3f(1.0))));
    let total = q.x + q.y + q.z;
    if (total > 255) {
        var largest = 0;
        for (var i = 1; i < 3; i++) {
            if (q[i] > q[largest]) {
                largest = i;
            }
        }
        q[largest] -= total - 255;
    }
    return vec4f(vec3f(q) / 255.0, 1.0);
}

@fragment fn fs_deficit(v: FullscreenOut) -> @location(0) vec4f {
    let k = vec2i(floor(v.pos.xy)) - vec2i(r.out.xy);
    var worst = 0.0;
    for (var z = 0; z <= i32(r.geo.y); z++) {
        for (var x = 0; x <= i32(r.geo.y); x++) {
            worst = max(worst, cell_texel(k, vec2i(x, z)).deficit);
        }
    }
    return vec4f(worst, 0.0, 0.0, 1.0);
}
