// The TexBlocks node: the courses of blocks of box_gen_blocks of texture/graph_gen.c.
//
// The cuts of the course of the texel are made again rather than sorted: the block starts at
// the largest cut at or before u, the last in index order among equal cuts as the stable sort
// keeps them; its id comes from its rank among the cuts and its tone from its index.
//
// Before the first cut the block is the last one with its end one past the first cut, as that
// has it. Lengths are in widths of the image.

fn box_tex_blocks_mix(v: u32) -> u32 {
    var x = v;
    x ^= x >> 16u;
    x *= 0x7feb352du;
    x ^= x >> 15u;
    x *= 0x846ca68bu;
    x ^= x >> 16u;
    return x;
}

fn box_tex_blocks_hash(h: u32, v: u32) -> u32 {
    return box_tex_blocks_mix(h ^ box_tex_blocks_mix(v + 0x9e3779b9u));
}

fn box_tex_blocks_unit(h: u32) -> f32 {
    return f32(h >> 8u) / 16777216.0;
}

fn box_tex_blocks_cut(hk: u32, b: i32, n: i32, jitter: f32, shift: f32) -> f32 {
    let r = box_tex_blocks_unit(box_tex_blocks_hash(hk, u32(b)));
    let cut = (f32(b) + (r * 2.0 - 1.0) * jitter + shift) / f32(n);
    return cut - floor(cut);
}

fn box_tex_blocks(p: array<vec4u, 4>, i: array<vec4f, 4>, coords: vec4f) -> vec4f {
    let counts = bitcast<vec4i>(p[0]);
    let shape = bitcast<vec4f>(p[1]);
    let courses = clamp(counts.x, 1, 4096);
    let n = clamp(counts.y, 1, 4096);
    let tones = clamp(counts.z, 0, 4096);
    let tone_order = counts.w;
    let gap = shape.x;
    let jitter = shape.y;
    let softness = shape.w;
    let at = i[0];
    var seed = box_tex_blocks_hash(0x5bd1e995u, p[2].x);
    seed = box_tex_blocks_hash(seed, p[2].y);
    seed = box_tex_blocks_hash(seed, 1u);
    let size = vec2f(box_texgraph_stage.size);
    let v = (at.y - floor(at.y)) * f32(courses);
    let u = at.x - floor(at.x);
    let k = min(i32(floor(v)), courses - 1);
    let dy = min(v - f32(k), f32(k + 1) - v) * size.y / (f32(courses) * size.x);
    let hk = box_tex_blocks_hash(seed, u32(k));
    let shift = select(0.0, shape.z, (k % 2) == 1);
    var start = -1.0;
    var start_b = -1;
    var end = 2.0;
    var lo = 2.0;
    var hi = -1.0;
    var hi_b = 0;
    for (var b = 0; b < n; b ++) {
        let c = box_tex_blocks_cut(hk, b, n, jitter, shift);
        if (c <= u && c >= start) {
            start = c;
            start_b = b;
        }
        if (c > u) {
            end = min(end, c);
        }
        if (c >= hi) {
            hi = c;
            hi_b = b;
        }
        lo = min(lo, c);
    }
    var cut = start;
    if (start_b < 0) {
        cut = hi;
        start = hi - 1.0;
        start_b = hi_b;
        end = lo + 1.0;
    } else if (end > 1.5) {
        end = lo + 1.0;
    }
    var rank = 0;
    for (var b = 0; b < n; b ++) {
        let c = box_tex_blocks_cut(hk, b, n, jitter, shift);
        if (c < cut || (c == cut && b < start_b)) {
            rank ++;
        }
    }
    let hid = box_tex_blocks_hash(hk ^ 0xa511e9b3u, 1u);
    let htone = box_tex_blocks_hash(hk ^ 0x3c6ef372u, 2u);
    let hrandom = box_tex_blocks_hash(hk ^ 0x85ebca6bu, 3u);
    let id = box_tex_blocks_unit(box_tex_blocks_hash(hid, u32(rank)));
    let random = box_tex_blocks_unit(box_tex_blocks_hash(hrandom, u32(rank)));
    var tone = 0;
    if (tones > 0) {
        if (tone_order == 1) {
            tone = (k + start_b) % tones;
        } else if (tone_order == 2) {
            tone = k % tones;
        } else if (tone_order == 3) {
            tone = start_b % tones;
        } else {
            let r = box_tex_blocks_unit(box_tex_blocks_hash(htone, u32(start_b)));
            tone = min(i32(floor(r * f32(tones))), tones - 1);
        }
    }
    let d = min(min(u - start, end - u), dy);
    let half = 0.5 * gap;
    let bevel = select(1.3 * gap, softness, softness >= 0.0);
    var mask = select(0.0, 1.0, d >= half);
    if (bevel > 0.0) {
        mask = smoothstep(half, half + bevel, d);
    }
    let level = select(0.0, f32(tone) / f32(max(tones - 1, 1)), tones > 1);
    return vec4f(mask, id, level, random);
}
