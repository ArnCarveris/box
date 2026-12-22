// Ids and random values of GPU placement on pairs of 32 bit words, as src/pcg/ids.c computes them
// on the CPU.

fn pcg_mix(value: u32) -> u32 {
    var v = value;
    v = v ^ (v >> 16u);
    v = v * 0x7feb352du;
    v = v ^ (v >> 15u);
    v = v * 0x846ca68bu;
    v = v ^ (v >> 16u);
    return v;
}

// Hash of an id and two words: the id of what derives from it
fn pcg_hash(id: vec2u, a: u32, b: u32) -> vec2u {
    let h1 = pcg_mix(id.x + pcg_mix(id.y ^ 0x9e3779b9u));
    let h2 = pcg_mix(h1 ^ pcg_mix(a + 0x85ebca6bu));
    let lo = pcg_mix(h2 ^ pcg_mix(b + 0xc2b2ae35u));
    let hi = pcg_mix(lo ^ id.y ^ pcg_mix(a * 0x27d4eb2fu + b));
    return vec2u(lo, hi);
}

// A value in [0, 1) of a hash
fn pcg_unit(h: vec2u) -> f32 {
    return f32(h.x >> 8u) / 16777216.0;
}

// A value in [0, 1) of an id for what a salt names
fn pcg_random(id: vec2u, salt: u32) -> f32 {
    return pcg_unit(pcg_hash(id, salt, 0x5bd1e995u));
}

// Hash of a cell of a lattice for what a salt names
fn pcg_cell(seed: u32, ix: i32, iz: i32, salt: u32) -> vec2u {
    return pcg_hash(vec2u(seed, salt), bitcast<u32>(ix), bitcast<u32>(iz));
}
