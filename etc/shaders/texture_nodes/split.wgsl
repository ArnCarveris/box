// The TexSplit node: one channel of its input

fn box_tex_split(p: array<vec4u, 4>, i: array<vec4f, 4>, coords: vec4f) -> vec4f {
    let v = i[0];
    switch bitcast<i32>(p[0].x) {
        case 1: { return vec4f(v.y, 0.0, 0.0, 0.0); }
        case 2: { return vec4f(v.z, 0.0, 0.0, 0.0); }
        case 3: { return vec4f(v.w, 0.0, 0.0, 0.0); }
        default: { return vec4f(v.x, 0.0, 0.0, 0.0); }
    }
}
