struct Window {
    geo: vec4u,
    offsets: vec4u,
    atlas: vec4u,
    run: vec4u,
    global_ids: array<vec4u, 4>,
};

struct Resolve {
    job: Window,
    ops: array<vec4u, 32>,
    keep: array<vec4u, 8>,
};

@group(0) @binding(0) var<uniform> r: Resolve;
@group(0) @binding(1) var<storage, read_write> data: array<u32>;
@group(0) @binding(2) var<storage, read_write> deficits: array<u32>;
@group(0) @binding(3) var atlas: texture_storage_2d<rgba8unorm, write>;
@group(0) @binding(18) var<storage, read> jobs: array<Window>;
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

fn words(w: Window) -> u32 {
    return (w.geo.w + 3u) / 4u;
}

fn address(w: Window, p: vec2u) -> u32 {
    return w.offsets.x + (p.y * w.geo.x + p.x) * words(w);
}

fn unpack(q: u32) -> vec4u {
    return (vec4u(q) >> vec4u(0u, 8u, 16u, 24u)) & vec4u(255u);
}

fn material(w: Window, lane: u32) -> u32 {
    if (lane == NO_ID) { return NO_ID; }
    let word = w.global_ids[lane / 16u][(lane / 4u) % 4u];
    return (word >> (8u * (lane % 4u))) & 255u;
}

fn weight_sum(v: vec4f) -> f32 {
    return v.x + v.y + v.z + v.w;
}

fn normalized_weights(v: vec4f, fallback: vec4f) -> vec4f {
    let sum = weight_sum(v);
    if (sum > 1e-6) {
        return v / sum;
    }
    return fallback;
}

fn blend_weights(v: vec4f, slice: u32, blend: u32, value: f32) -> vec4f {
    var result = v;
    if (blend == BLEND_ADD) {
        result[slice] += value;
    } else if (blend == BLEND_MULTIPLY) {
        result[slice] *= value;
    } else if (blend == BLEND_MAX) {
        result[slice] = max(v[slice], value);
    } else {
        result *= 1.0 - value;
        result[slice] += value;
    }
    return result;
}

fn composite_weights(below: vec4f, overlay: vec4f, op: u32, coverage: f32) -> vec4f {
    let sum = weight_sum(overlay);
    let a = overlay / max(1.0, sum);
    let mode = (op >> 16u) & 15u;
    if (mode == AREA_ADD) {
        return below + coverage * a;
    }
    if (mode == AREA_MULTIPLY) {
        return below * (vec4f(1.0) - coverage * a);
    }
    let area = (op >> 24u) & 15u;
    let keep = r.keep[area / 2u][2u * (area % 2u)];
    let kept = (vec4u(keep) & vec4u(1u, 2u, 4u, 8u)) != vec4u(0u);
    let gap = max(0.0, 1.0 - sum);
    let rest = weight_sum(select(below, vec4f(0.0), kept));
    var result = (1.0 - coverage) * below +
        coverage * (a + select(vec4f(0.0), gap * below, kept));
    result[(op >> 8u) & 255u] += coverage * gap * rest;
    return result;
}

@compute @workgroup_size(8, 8)
fn cs_stack4(@builtin(global_invocation_id) gid: vec3u) {
    let j = r.job;
    if (any(gid.xy >= j.geo.xx)) { return; }
    let base = address(j, gid.xy);
    var fallback = vec4f(0.0);
    fallback[j.run.w] = 1.0;
    var weights = vec4f(0.0);
    var overlay = vec4f(0.0);
    if (j.run.z != 0u) {
        weights = unpack4x8unorm(data[base]);
    }
    var prev = 255u;
    var texel = vec4f(0.0);
    for (var k = 0u; k < j.run.y; k++) {
        let op = r.ops[k / 4u][k % 4u];
        let input = op & 255u;
        let slice = (op >> 8u) & 255u;
        let blend = (op >> 16u) & 15u;
        let kind = (op >> 20u) & 3u;
        if (input / 4u != prev) {
            prev = input / 4u;
            texel = rule_texel(prev, vec2i(gid.xy));
        }
        let value = saturate(texel[input % 4u]);
        if (kind == OP_COMPOSITE) {
            let below = normalized_weights(weights, fallback);
            weights = normalized_weights(composite_weights(below, overlay, op, value), fallback);
            overlay = vec4f(0.0);
        } else if (kind == OP_AREA_LAYER) {
            overlay = blend_weights(overlay, slice, blend, value);
        } else {
            weights = blend_weights(weights, slice, blend, value);
        }
    }
    let empty = select(vec4f(0.0), fallback, j.run.x != 0u);
    data[base] = pack4x8unorm(normalized_weights(weights, empty));
}

fn block_total(m: mat4x4f) -> f32 {
    var sum = weight_sum(m[0]);
    sum += m[1].x;
    sum += m[1].y;
    sum += m[1].z;
    sum += m[1].w;
    sum += m[2].x;
    sum += m[2].y;
    sum += m[2].z;
    sum += m[2].w;
    sum += m[3].x;
    sum += m[3].y;
    sum += m[3].z;
    sum += m[3].w;
    return sum;
}

fn block_divide(m: mat4x4f, divisor: f32) -> mat4x4f {
    return mat4x4f(m[0] / divisor, m[1] / divisor, m[2] / divisor, m[3] / divisor);
}

fn block_normalize(m: mat4x4f, fallback: mat4x4f) -> mat4x4f {
    let sum = block_total(m);
    if (sum > 1e-6) {
        return block_divide(m, sum);
    }
    return fallback;
}

fn block_blend(m: mat4x4f, slice: u32, blend: u32, value: f32) -> mat4x4f {
    var v = m;
    var op = blend;
    if (blend == 0u) {
        v *= 1.0 - value;
        op = BLEND_ADD;
    }
    let i = slice % 4u;
    switch slice / 4u {
        case 0u: { v[0] = blend_weights(v[0], i, op, value); }
        case 1u: { v[1] = blend_weights(v[1], i, op, value); }
        case 2u: { v[2] = blend_weights(v[2], i, op, value); }
        default: { v[3] = blend_weights(v[3], i, op, value); }
    }
    return v;
}

fn block_keep(column: vec4f, mask: u32) -> vec4f {
    let kept = (vec4u(mask) & vec4u(1u, 2u, 4u, 8u)) != vec4u(0u);
    return select(vec4f(0.0), column, kept);
}

fn block_composite(below: mat4x4f, overlay: mat4x4f, op: u32, coverage: f32) -> mat4x4f {
    let total = block_total(overlay);
    let a = block_divide(overlay, max(1.0, total));
    let mode = (op >> 16u) & 15u;
    if (mode == AREA_ADD) {
        return below + coverage * a;
    }
    if (mode == AREA_MULTIPLY) {
        let v = coverage * a;
        return mat4x4f(below[0] * (vec4f(1.0) - v[0]), below[1] * (vec4f(1.0) - v[1]),
            below[2] * (vec4f(1.0) - v[2]), below[3] * (vec4f(1.0) - v[3]));
    }
    let area = (op >> 24u) & 15u;
    let mask = r.keep[area / 2u][2u * (area % 2u)];
    let kept = mat4x4f(block_keep(below[0], mask), block_keep(below[1], mask >> 4u),
        block_keep(below[2], mask >> 8u), block_keep(below[3], mask >> 12u));
    let gap = max(0.0, 1.0 - total);
    let result = (1.0 - coverage) * below + coverage * (a + gap * kept);
    return block_blend(result, (op >> 8u) & 255u, BLEND_ADD,
        coverage * gap * block_total(below - kept));
}

@compute @workgroup_size(8, 8)
fn cs_stack16(@builtin(global_invocation_id) gid: vec3u) {
    let j = r.job;
    if (any(gid.xy >= j.geo.xx)) { return; }
    let base = address(j, gid.xy);
    let n = words(j);
    let fallback = block_blend(mat4x4f(), j.run.w, BLEND_ADD, 1.0);
    var weights = mat4x4f();
    var overlay = mat4x4f();
    if (j.run.z != 0u) {
        weights[0] = unpack4x8unorm(data[base]);
        weights[1] = unpack4x8unorm(data[base + 1u]);
        if (n > 2u) { weights[2] = unpack4x8unorm(data[base + 2u]); }
        if (n > 3u) { weights[3] = unpack4x8unorm(data[base + 3u]); }
    }
    var prev = 255u;
    var texel = vec4f(0.0);
    for (var k = 0u; k < j.run.y; k++) {
        let op = r.ops[k / 4u][k % 4u];
        let input = op & 255u;
        let slice = (op >> 8u) & 255u;
        let blend = (op >> 16u) & 15u;
        let kind = (op >> 20u) & 3u;
        if (input / 4u != prev) {
            prev = input / 4u;
            texel = rule_texel(prev, vec2i(gid.xy));
        }
        let value = saturate(texel[input % 4u]);
        if (kind == OP_COMPOSITE) {
            let below = block_normalize(weights, fallback);
            weights = block_normalize(block_composite(below, overlay, op, value), fallback);
            overlay = mat4x4f();
        } else if (kind == OP_AREA_LAYER) {
            overlay = block_blend(overlay, slice, blend, value);
        } else {
            weights = block_blend(weights, slice, blend, value);
        }
    }
    let packed = block_normalize(weights, f32(j.run.x) * fallback);
    data[base] = pack4x8unorm(packed[0]);
    data[base + 1u] = pack4x8unorm(packed[1]);
    if (n > 2u) { data[base + 2u] = pack4x8unorm(packed[2]); }
    if (n > 3u) { data[base + 3u] = pack4x8unorm(packed[3]); }
}

var<workgroup> mix_weights: array<vec4f, 1024>;

fn stack_index(base: u32, word: u32) -> u32 {
    return base + word * 32u;
}

fn stack_blend(w: u32, slice: u32, blend: u32, value: f32) {
    let group = slice / 4u;
    let index = stack_index(w, group);
    if (blend == 0u) {
        for (var i = 0u; i < words(r.job); i++) {
            if (i != group) {
                mix_weights[stack_index(w, i)] *= 1.0 - value;
            }
        }
    }
    mix_weights[index] = blend_weights(mix_weights[index], slice % 4u, blend, value);
}

fn stack_sum(w: u32) -> f32 {
    var sum = 0.0;
    for (var i = 0u; i < words(r.job); i++) {
        let v = mix_weights[stack_index(w, i)];
        sum += v.x;
        sum += v.y;
        sum += v.z;
        sum += v.w;
    }
    return sum;
}

fn stack_scaled(v: vec4f, sum: f32, word: u32, fallback: u32) -> vec4f {
    if (sum > 1e-6) {
        return v / sum;
    }
    let lanes = vec4u(4u * word) + vec4u(0u, 1u, 2u, 3u);
    return select(vec4f(0.0), vec4f(1.0), lanes == vec4u(fallback));
}

fn stack_composite(w: u32, a: u32, op: u32, coverage: f32) {
    let first = min((op >> 8u) & 255u, r.job.geo.w - 1u);
    let mode = (op >> 16u) & 15u;
    let area = (op >> 24u) & 15u;
    let mask = r.keep[area / 2u];
    let offset = 2u * (area % 2u);
    let total = stack_sum(w);
    let sum = stack_sum(a);
    let gap = max(0.0, 1.0 - sum);
    var rest = 0.0;
    for (var i = 0u; i < words(r.job); i++) {
        let b = stack_index(w, i);
        let t = stack_index(a, i);
        let below = stack_scaled(mix_weights[b], total, i, r.job.run.w);
        let overlay = mix_weights[t] / max(1.0, sum);
        if (mode == AREA_ADD) {
            mix_weights[b] = below + coverage * overlay;
        } else if (mode == AREA_MULTIPLY) {
            mix_weights[b] = below * (vec4f(1.0) - coverage * overlay);
        } else {
            let keep = mask[offset + i / 8u] >> (i % 8u * 4u);
            let kept = (vec4u(keep) & vec4u(1u, 2u, 4u, 8u)) != vec4u(0u);
            let other = select(below, vec4f(0.0), kept);
            rest += other.x;
            rest += other.y;
            rest += other.z;
            rest += other.w;
            mix_weights[b] = (1.0 - coverage) * below +
                coverage * (overlay + select(vec4f(0.0), gap * below, kept));
        }
        mix_weights[t] = vec4f(0.0);
    }
    mix_weights[stack_index(w, first / 4u)][first % 4u] += coverage * gap * rest;
    let result = stack_sum(w);
    for (var i = 0u; i < words(r.job); i++) {
        let b = stack_index(w, i);
        mix_weights[b] = stack_scaled(mix_weights[b], result, i, r.job.run.w);
    }
}

@compute @workgroup_size(8, 4)
fn cs_stack(@builtin(global_invocation_id) gid: vec3u, @builtin(local_invocation_index) w: u32) {
    let j = r.job;
    if (any(gid.xy >= j.geo.xx)) { return; }
    let p = vec2i(gid.xy);
    let a = w + 512u;
    let base = address(j, gid.xy);
    if (j.run.z != 0u) {
        for (var i = 0u; i < words(j); i++) {
            mix_weights[stack_index(w, i)] = unpack4x8unorm(data[base + i]);
        }
    }
    var prev = 255u;
    var input_value = vec4f(0.0);
    for (var k = 0u; k < j.run.y; k++) {
        let op = r.ops[k / 4u][k % 4u];
        let input = op & 255u;
        let slice = (op >> 8u) & 255u;
        let blend = (op >> 16u) & 15u;
        let kind = (op >> 20u) & 3u;
        if (input / 4u != prev) {
            prev = input / 4u;
            input_value = rule_texel(prev, p);
        }
        let value = clamp(input_value[input % 4u], 0.0, 1.0);
        if (kind == OP_COMPOSITE) {
            stack_composite(w, a, op, value);
        } else {
            stack_blend(select(w, a, kind == OP_AREA_LAYER), slice, blend, value);
        }
    }
    let sum = stack_sum(w);
    let fallback = select(NO_ID, j.run.w, j.run.x != 0u);
    for (var i = 0u; i < words(j); i++) {
        let v = stack_scaled(mix_weights[stack_index(w, i)], sum, i, fallback);
        data[base + i] = pack4x8unorm(v);
    }
}

fn pin_index(w: Window, c: vec2u) -> u32 {
    return w.offsets.y + c.y * (w.geo.z + 3u) + c.x;
}

fn cell_index(w: Window, c: vec2u) -> u32 {
    return w.offsets.z + c.y * (w.geo.z + 2u) + c.x;
}

fn corner(i: u32) -> vec2u {
    return vec2u(i % 2u, i / 2u);
}

@compute @workgroup_size(8, 8)
fn cs_pins(@builtin(global_invocation_id) gid: vec3u) {
    let w = jobs[gid.z];
    if (w.geo.w == 1u || any(gid.xy >= vec2u(w.geo.z + 3u))) { return; }
    let first = gid.xy * w.geo.y;
    var pin = w.run.w;
    var best = 0u;
    for (var i = 0u; i < words(w); i++) {
        var sum = vec4u(0u);
        for (var t = 0u; t < 9u; t++) {
            sum += unpack(data[address(w, first + vec2u(t % 3u, t / 3u)) + i]);
        }
        for (var k = 0u; k < 4u; k++) {
            if (sum[k] > best) {
                best = sum[k];
                pin = 4u * i + k;
            }
        }
    }
    data[pin_index(w, gid.xy)] = pin;
}

var<workgroup> totals: array<vec4u, 64>;

@compute @workgroup_size(64)
fn cs_palette(@builtin(workgroup_id) gid: vec3u, @builtin(local_invocation_index) id: u32) {
    let w = jobs[gid.z];
    let c = gid.xy;
    if (w.geo.w == 1u || any(c >= vec2u(w.geo.z + 2u))) { return; }
    let side = w.geo.y + 1u;
    let first = c * w.geo.y + vec2u(1u);
    let count = words(w);
    let threads = 64u / count;
    let word = id % count;
    var sum = vec4u(0u);
    if (id < threads * count) {
        for (var t = id / count; t < side * side; t += threads) {
            sum += unpack(data[address(w, first + vec2u(t % side, t / side)) + word]);
        }
    }
    totals[id] = sum;
    workgroupBarrier();
    if (id < count) {
        for (var i = id + count; i < threads * count; i += count) {
            sum += totals[i];
        }
        totals[id] = sum;
    }
    workgroupBarrier();
    if (id != 0u) { return; }
    var chosen = vec4u(NO_ID);
    var used = 0u;
    for (var i = 0u; i < 4u; i++) {
        let pin = data[pin_index(w, c + corner(i))];
        if (all(chosen != vec4u(pin))) {
            chosen[used] = pin;
            used++;
            totals[pin / 4u][pin % 4u] = 0u;
        }
    }
    while (used < 4u) {
        var best = 0u;
        var pick = NO_ID;
        for (var m = 0u; m < w.geo.w; m++) {
            let value = totals[m / 4u][m % 4u];
            if (value > best) {
                best = value;
                pick = m;
            }
        }
        if (pick == NO_ID) { break; }
        totals[pick / 4u][pick % 4u] = 0u;
        chosen[used] = pick;
        used++;
    }
    for (var i = 1u; i < used; i++) {
        var k = i;
        while (k > 0u && chosen[k - 1u] > chosen[k]) {
            let swap = chosen[k];
            chosen[k] = chosen[k - 1u];
            chosen[k - 1u] = swap;
            k--;
        }
    }
    data[cell_index(w, c)] = chosen.x | (chosen.y << 8u) | (chosen.z << 16u) | (chosen.w << 24u);
}

var<workgroup> supports: array<vec4f, 4>;
var<workgroup> shares: array<vec4f, 4>;
var<workgroup> worst: atomic<u32>;

fn quantize(value: vec4f) -> vec4f {
    var q = vec3i(floor(vec3f(0.5) + 255.0 * clamp(value.xyz, vec3f(0.0), vec3f(1.0))));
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

@compute @workgroup_size(64)
fn cs_weights(@builtin(workgroup_id) gid: vec3u, @builtin(local_invocation_index) id: u32) {
    let w = jobs[gid.z];
    let k = gid.xy;
    if (any(k >= w.geo.zz)) { return; }
    let side = w.geo.y + 1u;
    let fine = w.offsets.w != 0xffffffffu;
    var lanes = vec4u(0u, NO_ID, NO_ID, NO_ID);
    if (w.geo.w > 1u) {
        lanes = unpack(data[cell_index(w, k + vec2u(1u))]);
        if (id < 4u) {
            let c = k + corner(id);
            var alive = lanes != vec4u(NO_ID);
            for (var i = 0u; i < 4u; i++) {
                let q = unpack(data[cell_index(w, c + corner(i))]);
                for (var s = 0u; s < 4u; s++) {
                    alive[s] = alive[s] && any(q == vec4u(lanes[s]));
                }
            }
            supports[id] = select(vec4f(0.0), vec4f(1.0), alive);
            let pin = data[pin_index(w, c + vec2u(1u))];
            shares[id] = select(vec4f(0.0), vec4f(1.0), lanes == vec4u(pin));
        }
    }
    if (id == 0u) {
        let ids = vec4u(material(w, lanes.x), material(w, lanes.y),
            material(w, lanes.z), material(w, lanes.w));
        textureStore(atlas, w.atlas.zw + k, vec4f(ids) / 255.0);
    }
    workgroupBarrier();
    var maximum = 0.0;
    for (var i = id; i < side * side; i += 64u) {
        let t = vec2u(i % side, i / side);
        var value = vec4f(1.0, 0.0, 0.0, 1.0);
        if (w.geo.w > 1u) {
            let p = (k + vec2u(1u)) * w.geo.y + vec2u(1u) + t;
            let uv = vec2f(t) / f32(w.geo.y);
            let b = vec4f(1.0 - uv.x, uv.x, 1.0 - uv.x, uv.x) *
                vec4f(1.0 - uv.y, 1.0 - uv.y, uv.y, uv.y);
            var support = vec4f(0.0);
            var share = vec4f(0.0);
            for (var j = 0u; j < 4u; j++) {
                support += b[j] * supports[j];
                share += b[j] * shares[j];
            }
            var kept = vec4f(0.0);
            var deficit = 1.0;
            for (var j = 0u; j < 4u; j++) {
                let m = lanes[j];
                if (m != NO_ID) {
                    let byte = unpack(data[address(w, p) + m / 4u])[m % 4u];
                    kept[j] = f32(byte) / 255.0 * support[j];
                    deficit -= kept[j];
                }
            }
            maximum = max(maximum, deficit);
            value = quantize(kept + deficit * share);
        }
        textureStore(atlas, w.atlas.xy + k * side + t, value);
    }
    if (fine) {
        atomicMax(&worst, bitcast<u32>(maximum));
    }
    workgroupBarrier();
    if (fine && id == 0u) {
        let d = bitcast<f32>(atomicLoad(&worst));
        deficits[w.offsets.w + k.y * w.geo.z + k.x] = pack4x8unorm(vec4f(d, 0.0, 0.0, 0.0));
    }
}
