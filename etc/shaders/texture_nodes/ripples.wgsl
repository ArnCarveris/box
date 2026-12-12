// The TexRipples node: the rings of raindrops in a periodic lattice of cells.
//
// Each cell has one drop per lifetime at its own phase, at a new place every cycle, falling when
// a random value of the cycle is below the density. The rings of the cells in reach add up.
//
// A ring is a crest between two troughs that widens and fades as it ages.

fn box_tex_ripples_hash(cell: vec2i, seed: u32) -> u32 {
    return box_texgraph_hash(box_texgraph_hash2(bitcast<vec2u>(cell)) ^
        box_texgraph_hash(seed + 0x7f4a7c15u));
}

fn box_tex_ripples_random(h: u32, k: u32) -> f32 {
    return box_texgraph_random(box_texgraph_hash(h ^ (k * 0x9e3779b9u)));
}

fn box_tex_ripples_ring(d: f32, radius: f32, width: f32, age: f32) -> f32 {
    let x = (d - radius) / width;
    if (abs(x) >= 1.0) {
        return 0.0;
    }
    let w = 1.0 - x * x;
    let fade = (1.0 - age) * (1.0 - age) * smoothstep(0.0, 0.05, age);
    return w * w * cos(x * 1.5 * BOX_TEXGRAPH_PI) * fade;
}

fn box_tex_ripples(p: array<vec4u, 4>, i: array<vec4f, 4>, coords: vec4f) -> vec4f {
    let count = f32(max(bitcast<i32>(p[0].x), 1));
    let speed = max(bitcast<f32>(p[0].y), 0.0);
    let lifetime = max(bitcast<f32>(p[0].z), 0.01);
    let width = max(bitcast<f32>(p[0].w), 1e-3);
    let seed = p[1].x;
    let time = i[1].x;
    let density = clamp(i[2].x, 0.0, 1.0);
    if (density <= 0.0) {
        return vec4f(0.0);
    }

    let size = vec2f(box_texgraph_stage.size);
    let gx = clamp(floor(sqrt(count * size.x / size.y) + 0.5), 1.0, 4096.0);
    let gy = clamp(floor(count / gx + 0.5), 1.0, 4096.0);
    let ratio = sqrt((size.x / gx) / (size.y / gy));
    let weight = vec2f(ratio, 1.0 / ratio);
    let period = vec2i(i32(gx), i32(gy));
    let q = i[0].xy * vec2f(gx, gy);
    let base = vec2i(floor(q));
    let extent = (speed * lifetime + 2.0 * width) * max(ratio, 1.0 / ratio);
    let reach = i32(clamp(ceil(extent), 1.0, 3.0));
    var h = 0.0;
    for (var y = -reach; y <= reach; y ++) {
        for (var x = -reach; x <= reach; x ++) {
            let c = base + vec2i(x, y);
            let cell = ((c % period) + period) % period;
            let hc = box_tex_ripples_hash(cell, seed);
            let cycle = time / lifetime + box_tex_ripples_random(hc, 0u);
            let n = floor(cycle);
            let age = cycle - n;
            let hd = box_texgraph_hash(hc ^ box_texgraph_hash(bitcast<u32>(i32(n))));
            if (box_tex_ripples_random(hd, 1u) >= density) {
                continue;
            }

            let at = vec2f(c) + vec2f(box_tex_ripples_random(hd, 2u),
                box_tex_ripples_random(hd, 3u));
            let d = length((q - at) * weight);
            h += box_tex_ripples_ring(d, speed * lifetime * age, width * (1.0 + age), age);
        }
    }

    return vec4f(h, 0.0, 0.0, 0.0);
}
