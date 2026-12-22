fn box_tex_hash_mix(v: u32) -> u32 {
    var x = v;
    x ^= x >> 16u;
    x *= 0x7feb352du;
    x ^= x >> 15u;
    x *= 0x846ca68bu;
    x ^= x >> 16u;
    return x;
}

fn box_tex_hash_step(h: u32, v: u32) -> u32 {
    return box_tex_hash_mix(h ^ box_tex_hash_mix(v + 0x9e3779b9u));
}

fn box_tex_hash_bits(x: f32) -> u32 {
    return select(bitcast<u32>(x), 0u, x == 0.0);
}

fn box_tex_hash_unit(h: u32) -> f32 {
    return f32(h >> 8u) / 16777216.0;
}

fn box_tex_hash(p: array<vec4u, 4>, i: array<vec4f, 4>, coords: vec4f) -> vec4f {
    let scalar = (p[0].y & 1u) != 0u;
    let x = i[0];
    var h = box_tex_hash_step(0x68617368u, p[0].x);
    h = box_tex_hash_step(h, box_tex_hash_bits(x.x));
    if (!scalar) {
        h = box_tex_hash_step(h, box_tex_hash_bits(x.y));
        h = box_tex_hash_step(h, box_tex_hash_bits(x.z));
        h = box_tex_hash_step(h, box_tex_hash_bits(x.w));
    }
    return vec4f(box_tex_hash_unit(box_tex_hash_step(h, 0u)),
        box_tex_hash_unit(box_tex_hash_step(h, 1u)),
        box_tex_hash_unit(box_tex_hash_step(h, 2u)),
        box_tex_hash_unit(box_tex_hash_step(h, 3u)));
}
